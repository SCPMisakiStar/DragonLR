/*
 * Script mods (docs/port/mods.md): a folder `mods` next to the game (or the one $BT3_MODS names), one folder per mod
 * with a `mod.lua` in it. Each script runs in a Lua state of its own on the game's thread and returns a table:
 *
 *     return {
 *         name = "My mod", version = "1.0", author = "me", description = "...",
 *         settings = { { id = "size", label = "Size", type = "slider", min = 0, max = 100, default = 50 } },
 *         on_frame  = function(game) end,        -- once per blank (60 a second)
 *         on_hud    = function(hud, game) end,   -- draw over the game's picture
 *         on_camera = function(cam, game) end,   -- change the fight camera as it is shown
 *     }
 *
 * What a script can do is what this file gives it: read the fight (port/src/fight_panels.c, port/src/mods_game.c),
 * draw shapes and text over the picture (gs/mods_ui.cpp draws them), change the camera pose, and remap physical
 * controller input onto the game's native battle actions. Input remapping is a narrow, declarative path; scripts
 * cannot write arbitrary game memory, draw the game's random numbers or reach a file: Lua has no io, os, package
 * or debug library (gs/mods_lua.c). Input bindings are evaluated by the native battle-input path, not by script
 * callbacks, so they remain deterministic for a given sampled controller state. Blanks rolled back by netplay are
 * still not delivered to script callbacks.
 *
 * A script that fails (an error, more than its share of time or memory) is stopped and the reason shown in the
 * settings window's Mods tab, where each mod is switched on and off and its settings are changed. Those are kept in
 * bt3_mods.txt (or the file $BT3_MODS_SETTINGS names) as `folder=1` and `folder.setting=value` lines.
 *
 * Nothing in this file is game state (port/tools/make_state.py).
 */
#include <dirent.h>
#include <math.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#if defined(__ANDROID__)
#include <jni.h>
#include <SDL3/SDL_system.h>
#endif

#include "../../third_party/lua/lua.h"
#include "../../third_party/lua/lauxlib.h"
#include "../../third_party/lua/lualib.h"
#include "environment.h"
#include "fight_panels.h"
#include "battle/eft_c.h"
#include "battle/btl_input.h"
#include "sys/pad.h"
#include "mods.h"

extern unsigned gPortVBlanks;                     /* plat_stub.c */
extern int Port_AspectMilli(void), Port_SetAspectMilli(int); /* plat_stub.c */
extern int Port_Setting(const char *name, int def); /* plat_settings.c */
extern volatile int gUiPresentW, gUiPresentH;     /* gs_draw.c: the game's picture in the window */
extern int Port_NetSession(void), Port_NetActive(void); /* gs/net.c */
extern int Port_HudSwap(void);                    /* gs/net.c: this copy shows the HUD's sides swapped */
extern const char *MenuTranslation_Text(const char *id); /* gs/menu_translation.c: a label in the menus' language */
extern const char *MenuTranslation_Locale(void);

#define MOD_MEMORY ((size_t)64 << 20)     /* a script's Lua memory */
#define MOD_FILE_MAX ((long)4 << 20)      /* the largest script file read */
#define HOOK_STEP 1000                    /* the count hook's period, in Lua instructions */
#define BUDGET_LOAD 200000                /* steps for loading a script (200 million instructions) */
#define BUDGET_CALL 20000                 /* steps for one call (20 million) */

typedef struct Mod {
    lua_State *L;
    size_t mem;
    long steps, budget;
    int table;      /* registry reference of the table the script returned */
    int game;       /* ... of the last blank's game table */
    int dead;
} Mod;

static Mod sMod[MODS_MAX];
static ModsInfo sInfo[MODS_MAX];
static int sCount;
static int sLoaded;
static pthread_mutex_t sLock = PTHREAD_MUTEX_INITIALIZER;
static volatile int sReload, sDirty;
static int sCurrent = -1;          /* the mod whose script is running (its HUD calls, its log lines) */
static int sSplitRequest;
static int sPortraitRequest; /* portrait orientation requested by an enabled mod this blank */
static int sPortraitLandscapeAspect = -1; /* preserve the player's landscape shape across battle rotation */

static int runs(int i, int hook);
static int call(int i, int nargs, int nres);
/* Android touch zones are registered by Lua and fed from the UI thread through a bounded queue. */
#define MODS_TOUCH_ZONES 32
#define MODS_TOUCH_QUEUE 256
#define MODS_TOUCH_POINTERS 16
#define MODS_TOUCH_BUTTONS 16
#define MODS_TOUCH_AXES 6
enum { TOUCH_TAP, TOUCH_HOLD, TOUCH_DRAG, TOUCH_SWIPE, TOUCH_VERTICAL, TOUCH_HORIZONTAL, TOUCH_JOYSTICK };
typedef struct TouchZone {
    int used, owner, gesture, priority;
    char id[48];
    float x, y, w, h, deadzone;
    int begin_ref, move_ref, end_ref, cancel_ref, swipe_ref, joystick_ref, hold_ref, double_tap_ref;
    unsigned long long tap_ms;
    float tap_x, tap_y;
} TouchZone;
typedef struct TouchEvent { int action, pointer; float x, y; unsigned long long ms; } TouchEvent;
typedef struct TouchPointer { int used, pointer, zone, held; float sx, sy, x, y; unsigned long long ms; } TouchPointer;
static TouchZone sTouchZones[MODS_TOUCH_ZONES];
static TouchEvent sTouchQueue[MODS_TOUCH_QUEUE];
static TouchPointer sTouchPointers[MODS_TOUCH_POINTERS];
static unsigned sTouchRead, sTouchWrite;
static pthread_mutex_t sTouchLock = PTHREAD_MUTEX_INITIALIZER;
static void (*sTouchOutput)(int, int, int);
static unsigned char sTouchButtons[MODS_MAX][MODS_TOUCH_BUTTONS];
static int sTouchAxes[MODS_MAX][MODS_TOUCH_AXES];
static unsigned char sTouchAxisSet[MODS_MAX][MODS_TOUCH_AXES];

void Mods_TouchSetOutput(void (*output)(int, int, int)) { sTouchOutput = output; }
static int touch_button(const char *n) {
    static const char *names[] = {"cross","circle","square","triangle","back","guide","start","left_stick","right_stick","l1","r1","dpad_up","dpad_down","dpad_left","dpad_right","misc"};
    int i; for(i=0;i<MODS_TOUCH_BUTTONS;i++) if(!strcmp(n,names[i])) return i; return -1;
}
static int touch_axis(const char *n) {
    static const char *names[] = {"left_x","left_y","right_x","right_y","l2","r2"};
    int i; for(i=0;i<MODS_TOUCH_AXES;i++) if(!strcmp(n,names[i])) return i; return -1;
}
static void touch_emit(int kind, int index) {
    int i, value=0;
    if(kind==0) { for(i=0;i<sCount;i++) value |= sTouchButtons[i][index]!=0; }
    else { int set=0; for(i=0;i<sCount;i++) if(sTouchAxisSet[i][index]) { value=sTouchAxes[i][index]; set=1; }
        if(sTouchOutput) sTouchOutput(set ? 1 : 2,index,value); return; }
    if(sTouchOutput) sTouchOutput(kind,index,value);
}
static void touch_release_owner(int owner) {
    int i;
    for(i=0;i<MODS_TOUCH_BUTTONS;i++) if(sTouchButtons[owner][i]) { sTouchButtons[owner][i]=0; touch_emit(0,i); }
    for(i=0;i<MODS_TOUCH_AXES;i++) if(sTouchAxisSet[owner][i]) { sTouchAxes[owner][i]=0; sTouchAxisSet[owner][i]=0; touch_emit(1,i); }
    pthread_mutex_lock(&sTouchLock);
    for(i=0;i<MODS_TOUCH_POINTERS;i++) if(sTouchPointers[i].used && sTouchPointers[i].zone<MODS_TOUCH_ZONES &&
        sTouchZones[sTouchPointers[i].zone].used && sTouchZones[sTouchPointers[i].zone].owner==owner)
        memset(&sTouchPointers[i],0,sizeof(sTouchPointers[i]));
    pthread_mutex_unlock(&sTouchLock);
}
static void touch_remove_owner_zones(int owner) {
    int i,k,refs[8];
    pthread_mutex_lock(&sTouchLock);
    for(i=0;i<MODS_TOUCH_ZONES;i++) if(sTouchZones[i].used && sTouchZones[i].owner==owner) {
        TouchZone *z=&sTouchZones[i];
        refs[0]=z->begin_ref;refs[1]=z->move_ref;refs[2]=z->end_ref;refs[3]=z->cancel_ref;
        refs[4]=z->swipe_ref;refs[5]=z->joystick_ref;refs[6]=z->hold_ref;refs[7]=z->double_tap_ref;
        if(sMod[owner].L) for(k=0;k<8;k++) if(refs[k]!=LUA_NOREF) luaL_unref(sMod[owner].L,LUA_REGISTRYINDEX,refs[k]);
        memset(z,0,sizeof(*z));
    }
    pthread_mutex_unlock(&sTouchLock);
}
static int l_touch_input_set(lua_State *L) {
    int owner=(int)lua_tointeger(L,lua_upvalueindex(1)), b=touch_button(luaL_checkstring(L,1));
    if(b<0) return luaL_error(L,"input.set: unknown gamepad button");
    sTouchButtons[owner][b]=(unsigned char)lua_toboolean(L,2); touch_emit(0,b); return 0;
}
static int l_touch_input_axis(lua_State *L) {
    int owner=(int)lua_tointeger(L,lua_upvalueindex(1)), a=touch_axis(luaL_checkstring(L,1));
    double v=luaL_checknumber(L,2);
    if(a<0 || !isfinite(v)) return luaL_error(L,"input.axis: invalid axis or value");
    if(v < -1) v=-1; if(v > 1) v=1;
    sTouchAxes[owner][a]=(int)(v*32767.0); sTouchAxisSet[owner][a]=1; touch_emit(1,a); return 0;
}
static int l_touch_create(lua_State *L) {
    int owner=(int)lua_tointeger(L,lua_upvalueindex(1)), i, slot=-1;
    TouchZone z; const char *id,*g;
    memset(&z,0,sizeof(z)); z.owner=owner;
    z.begin_ref=z.move_ref=z.end_ref=z.cancel_ref=z.swipe_ref=z.joystick_ref=z.hold_ref=z.double_tap_ref=LUA_NOREF;
    lua_getfield(L,1,"id"); id=luaL_checkstring(L,-1);
    if(!*id || strlen(id)>=sizeof(z.id)) return luaL_error(L,"touch zone id must be 1..47 characters");
    snprintf(z.id,sizeof(z.id),"%s",id); lua_pop(L,1);
    lua_getfield(L,1,"area");
    if(!lua_istable(L,-1)) return luaL_error(L,"touch.create needs area={x,y,width,height}");
    lua_getfield(L,-1,"x"); z.x=(float)luaL_checknumber(L,-1); lua_pop(L,1);
    lua_getfield(L,-1,"y"); z.y=(float)luaL_checknumber(L,-1); lua_pop(L,1);
    lua_getfield(L,-1,"width"); z.w=(float)luaL_checknumber(L,-1); lua_pop(L,1);
    lua_getfield(L,-1,"height"); z.h=(float)luaL_checknumber(L,-1); lua_pop(L,2);
    if(!isfinite(z.x)||!isfinite(z.y)||!isfinite(z.w)||!isfinite(z.h)||z.x<0||z.y<0||z.w<=0||z.h<=0||z.x+z.w>1||z.y+z.h>1)
        return luaL_error(L,"touch area must fit normalized coordinates 0..1");
    lua_getfield(L,1,"gesture"); g=lua_isstring(L,-1)?lua_tostring(L,-1):"drag";
    if(!strcmp(g,"tap")) z.gesture=TOUCH_TAP; else if(!strcmp(g,"hold")) z.gesture=TOUCH_HOLD;
    else if(!strcmp(g,"drag")) z.gesture=TOUCH_DRAG; else if(!strcmp(g,"swipe")) z.gesture=TOUCH_SWIPE;
    else if(!strcmp(g,"vertical_drag")) z.gesture=TOUCH_VERTICAL; else if(!strcmp(g,"horizontal_drag")) z.gesture=TOUCH_HORIZONTAL;
    else if(!strcmp(g,"joystick")) z.gesture=TOUCH_JOYSTICK; else return luaL_error(L,"unknown touch gesture");
    lua_pop(L,1);
    lua_getfield(L,1,"deadzone"); z.deadzone=lua_isnumber(L,-1)?(float)lua_tonumber(L,-1):0.12f; lua_pop(L,1);
    lua_getfield(L,1,"priority"); z.priority=(int)luaL_optinteger(L,-1,0); lua_pop(L,1);
    if(!isfinite(z.deadzone)||z.deadzone<0||z.deadzone>=1) return luaL_error(L,"deadzone must be 0..1");
#define GET_TOUCH_REF(field,key) do { lua_getfield(L,1,key); if(lua_isfunction(L,-1)) z.field=luaL_ref(L,LUA_REGISTRYINDEX); else lua_pop(L,1); } while(0)
    GET_TOUCH_REF(begin_ref,"on_begin"); GET_TOUCH_REF(move_ref,"on_move"); GET_TOUCH_REF(end_ref,"on_end");
    GET_TOUCH_REF(cancel_ref,"on_cancel"); GET_TOUCH_REF(swipe_ref,"on_swipe"); GET_TOUCH_REF(joystick_ref,"on_joystick");
    GET_TOUCH_REF(hold_ref,"on_hold"); GET_TOUCH_REF(double_tap_ref,"on_double_tap");
#undef GET_TOUCH_REF
    z.used=1; pthread_mutex_lock(&sTouchLock);
    for(i=0;i<MODS_TOUCH_ZONES;i++) {
        if(sTouchZones[i].used && sTouchZones[i].owner==owner && !strcmp(sTouchZones[i].id,z.id)) { slot=i; break; }
        if(!sTouchZones[i].used && slot<0) slot=i;
    }
    if(slot>=0) sTouchZones[slot]=z;
    pthread_mutex_unlock(&sTouchLock);
    if(slot<0) return luaL_error(L,"maximum number of touch zones reached");
    lua_pushboolean(L,1); return 1;
}
static int l_touch_remove(lua_State *L) {
    int owner=(int)lua_tointeger(L,lua_upvalueindex(1)),i,k,refs[8]; const char *id=luaL_checkstring(L,1);
    pthread_mutex_lock(&sTouchLock);
    for(i=0;i<MODS_TOUCH_ZONES;i++) if(sTouchZones[i].used && sTouchZones[i].owner==owner && !strcmp(sTouchZones[i].id,id)) {
        TouchZone *z=&sTouchZones[i];
        refs[0]=z->begin_ref;refs[1]=z->move_ref;refs[2]=z->end_ref;refs[3]=z->cancel_ref;refs[4]=z->swipe_ref;refs[5]=z->joystick_ref;refs[6]=z->hold_ref;refs[7]=z->double_tap_ref;
        for(k=0;k<8;k++) if(refs[k]!=LUA_NOREF) luaL_unref(L,LUA_REGISTRYINDEX,refs[k]);
        { int p; for(p=0;p<MODS_TOUCH_POINTERS;p++) if(sTouchPointers[p].used && sTouchPointers[p].zone==i) memset(&sTouchPointers[p],0,sizeof(sTouchPointers[p])); }
        memset(z,0,sizeof(*z));
    }
    pthread_mutex_unlock(&sTouchLock); return 0;
}
static int l_touch_clear(lua_State *L) { int owner=(int)lua_tointeger(L,lua_upvalueindex(1)); touch_release_owner(owner); touch_remove_owner_zones(owner); return 0; }
int Mods_TouchShouldCapture(int pointer,float x,float y) {
    int i,yes=0; pthread_mutex_lock(&sTouchLock);
    for(i=0;i<MODS_TOUCH_POINTERS;i++) if(sTouchPointers[i].used && sTouchPointers[i].pointer==pointer) { yes=1; break; }
    if(!yes) {
        unsigned q=sTouchRead;
        int pending=0;
        while(q!=sTouchWrite) {
            TouchEvent *queued=&sTouchQueue[q];
            if(queued->pointer==pointer) {
                if(queued->action==0) pending=1;
                else if(queued->action==1 || queued->action==3) pending=0;
            }
            q=(q+1u)%MODS_TOUCH_QUEUE;
        }
        yes=pending;
    }
    if(!yes) for(i=0;i<MODS_TOUCH_ZONES;i++) { TouchZone *z=&sTouchZones[i];
        if(z->used && z->owner<sCount && sInfo[z->owner].enabled && !sMod[z->owner].dead &&
           x>=z->x && y>=z->y && x<=z->x+z->w && y<=z->y+z->h) { yes=1; break; }
    }
    pthread_mutex_unlock(&sTouchLock); return yes;
}
void Mods_TouchEvent(int action,int pointer,float x,float y,unsigned long long ms) {
    unsigned next; pthread_mutex_lock(&sTouchLock); next=(sTouchWrite+1u)%MODS_TOUCH_QUEUE;
    if(next!=sTouchRead) { TouchEvent *e=&sTouchQueue[sTouchWrite]; e->action=action;e->pointer=pointer;e->x=x;e->y=y;e->ms=ms;sTouchWrite=next; }
    pthread_mutex_unlock(&sTouchLock);
}
static void touch_call(int owner,int ref,int n,float a,float b,float c,float d,int pointer) {
    lua_State *L; if(ref==LUA_NOREF || owner>=sCount || sMod[owner].dead || !sInfo[owner].enabled || (L=sMod[owner].L)==NULL) return;
    lua_rawgeti(L,LUA_REGISTRYINDEX,ref);
    if(n>0) lua_pushnumber(L,a); if(n>1) lua_pushnumber(L,b); if(n>2) lua_pushnumber(L,c); if(n>3) lua_pushnumber(L,d); if(n>4) lua_pushinteger(L,pointer);
    call(owner,n,0); lua_settop(L,0);
}
static void touch_dispatch(void) {
    TouchEvent e;
    for(;;) {
        TouchPointer *p=NULL; TouchZone *z=NULL; int i,slot=-1;
        pthread_mutex_lock(&sTouchLock);
        if(sTouchRead==sTouchWrite) { pthread_mutex_unlock(&sTouchLock); break; }
        e=sTouchQueue[sTouchRead];sTouchRead=(sTouchRead+1u)%MODS_TOUCH_QUEUE;
        for(i=0;i<MODS_TOUCH_POINTERS;i++) if(sTouchPointers[i].used && sTouchPointers[i].pointer==e.pointer) {p=&sTouchPointers[i];break;}
        if(e.action==0 && !p) {
            int best=-2147483647;
            for(i=0;i<MODS_TOUCH_ZONES;i++) { TouchZone *c=&sTouchZones[i];
                if(c->used && c->owner<sCount && sInfo[c->owner].enabled && !sMod[c->owner].dead &&
                   e.x>=c->x && e.y>=c->y && e.x<=c->x+c->w && e.y<=c->y+c->h && c->priority>=best) {best=c->priority;slot=i;}
            }
            if(slot>=0) for(i=0;i<MODS_TOUCH_POINTERS;i++) if(!sTouchPointers[i].used) {p=&sTouchPointers[i];break;}
            if(p && slot>=0) {memset(p,0,sizeof(*p));p->used=1;p->pointer=e.pointer;p->zone=slot;p->sx=p->x=e.x;p->sy=p->y=e.y;p->ms=e.ms;}
        }
        if(p && p->zone<MODS_TOUCH_ZONES && sTouchZones[p->zone].used) z=&sTouchZones[p->zone];
        pthread_mutex_unlock(&sTouchLock);
        if(!p||!z||z->owner>=sCount||!sInfo[z->owner].enabled||sMod[z->owner].dead) continue;
        if(e.action==0) touch_call(z->owner,z->begin_ref,5,e.x,e.y,0,0,e.pointer);
        else if(e.action==2) {
            float dx=e.x-p->x,dy=e.y-p->y;
            touch_call(z->owner,z->move_ref,5,e.x,e.y,dx,dy,e.pointer);
            if(z->gesture==TOUCH_JOYSTICK||z->gesture==TOUCH_VERTICAL||z->gesture==TOUCH_HORIZONTAL) {
                float vx=e.x-p->sx,vy=e.y-p->sy,mag=sqrtf(vx*vx+vy*vy);
                if(mag<z->deadzone) vx=vy=0;
                else if(z->gesture==TOUCH_VERTICAL) {vx=0;vy=(vy>0?1:-1)*fminf(1,(fabsf(vy)-z->deadzone)/(1-z->deadzone));}
                else if(z->gesture==TOUCH_HORIZONTAL) {vy=0;vx=(vx>0?1:-1)*fminf(1,(fabsf(vx)-z->deadzone)/(1-z->deadzone));}
                else {float scale=fminf(1,(mag-z->deadzone)/(1-z->deadzone))/mag;vx*=scale;vy*=scale;}
                touch_call(z->owner,z->joystick_ref,5,vx,vy,0,0,e.pointer);
            }
            p->x=e.x;p->y=e.y;
        } else if(e.action==1) {
            float dx=e.x-p->sx,dy=e.y-p->sy,dist=sqrtf(dx*dx+dy*dy);
            unsigned long long duration=e.ms>=p->ms?e.ms-p->ms:0;
            touch_call(z->owner,z->end_ref,5,e.x,e.y,dx,dy,e.pointer);
            /* on_swipe is available alongside joystick/drag callbacks, so quick flicks retain direction. */
            if(z->swipe_ref!=LUA_NOREF && dist>=0.08f)
                touch_call(z->owner,z->swipe_ref,5,dx,dy,dist,(float)duration,e.pointer);
            /* Two short taps in the same part of a zone become one double-tap callback. */
            if(z->double_tap_ref!=LUA_NOREF) {
                if(dist<=0.035f && duration<=300) {
                    float tx=e.x-z->tap_x,ty=e.y-z->tap_y;
                    if(z->tap_ms && e.ms>=z->tap_ms && e.ms-z->tap_ms<=360 &&
                       tx*tx+ty*ty<=0.0064f) {
                        touch_call(z->owner,z->double_tap_ref,5,e.x,e.y,dist,(float)duration,e.pointer);
                        z->tap_ms=0;
                    } else {
                        z->tap_ms=e.ms; z->tap_x=e.x; z->tap_y=e.y;
                    }
                } else if(dist>0.035f) z->tap_ms=0;
            }
            pthread_mutex_lock(&sTouchLock); memset(p,0,sizeof(*p)); pthread_mutex_unlock(&sTouchLock);
        } else if(e.action==3) { touch_call(z->owner,z->cancel_ref,5,p->x,p->y,0,0,e.pointer); pthread_mutex_lock(&sTouchLock); memset(p,0,sizeof(*p)); pthread_mutex_unlock(&sTouchLock); }
    }
}
static void touch_holds(unsigned long long now) {
    int i; for(i=0;i<MODS_TOUCH_POINTERS;i++) {TouchPointer *p=&sTouchPointers[i];
        if(p->used&&!p->held&&now>=p->ms+450&&p->zone<MODS_TOUCH_ZONES) {TouchZone *z=&sTouchZones[p->zone];
            if(z->used&&z->hold_ref!=LUA_NOREF) {p->held=1;touch_call(z->owner,z->hold_ref,5,p->x,p->y,0,0,p->pointer);}
        }
    }
}


/* Portrait uses the same very tall aspect for the 3D projection and the presentation rectangle.
   Remember the original aspect once so leaving a battle restores the exact landscape layout. */
static int render_mode_is_main(void) {
    return Port_Setting("render_mode", 1) == 0;
}

/* These bundled modules are built around the portrait camera/HUD presentation.
   Keep them dormant in Main mode without changing the player's saved mod toggles. */
static int portrait_only_mod(const char *folder) {
    return strcmp(folder, "dragon_legends_camera") == 0 ||
           strcmp(folder, "dragon_legends_hud") == 0 ||
           strcmp(folder, "dragon_legends_hud_visual") == 0;
}

/* Bridge Lua's portrait request to GameActivity; Java changes orientation on the UI thread. */
void PortMods_AndroidOrientation(int portrait) {
#if defined(__ANDROID__)
    JNIEnv *env = SDL_GetAndroidJNIEnv();
    jobject activity = (jobject)SDL_GetAndroidActivity();
    jclass cls;
    jmethodID method;
    if (env == NULL || activity == NULL) return;
    cls = (*env)->GetObjectClass(env, activity);
    method = cls != NULL ? (*env)->GetMethodID(env, cls, "requestBattlePortrait", "(Z)V") : NULL;
    if (method != NULL) {
        (*env)->CallVoidMethod(env, activity, method, portrait ? JNI_TRUE : JNI_FALSE);
    }
    if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    if (cls != NULL) (*env)->DeleteLocalRef(env, cls);
#else
    (void)portrait;
#endif
}

static void mods_portrait_apply(int portrait) {
    if (render_mode_is_main()) {
        portrait = 0; /* Main always keeps the native landscape presentation. */
    }
    if (sPortraitLandscapeAspect < 0) {
        sPortraitLandscapeAspect = Port_AspectMilli();
    }
    Port_SetAspectMilli(portrait ? 450 : sPortraitLandscapeAspect); /* 450:1000 = 9:20 portrait (20:9 phone display rotated) */
    PortMods_AndroidOrientation(portrait);
}

/* Declarative battle-input bindings. A binding replaces one native action with a physical button,
   optionally qualified by a direction. Mods are resolved in folder order; the last enabled mod wins. */
#define MODS_INPUT_ACTIONS 30
#define MODS_INPUT_NATIVE_ACTIONS 115 /* BtlInput_TestAction IDs 0..114 */
typedef struct ModsInputBinding {
    unsigned button;
    int direction;
    int set;
} ModsInputBinding;
static ModsInputBinding sInputBinding[MODS_MAX][MODS_INPUT_ACTIONS];
static ModsInputBinding sNativeInputBinding[MODS_MAX][MODS_INPUT_NATIVE_ACTIONS];

enum {
    MODS_DIR_NONE, MODS_DIR_UP, MODS_DIR_DOWN, MODS_DIR_LEFT, MODS_DIR_RIGHT,
    MODS_DIR_FORWARD, MODS_DIR_BACK
};
static const char *const sInputActionName[MODS_INPUT_ACTIONS] = {
    "rush", "dash", "guard", "blast", "charge", "ascend", "descend", "lockon",
    "up", "down", "left", "right", "forward", "back",
    "right_stick_up", "right_stick_down", "right_stick_left", "right_stick_right",
    "circle", "cross", "triangle", "square", "blast1", "blast2", "ultimate", "skill1", "skill2",
    "r3", "select", "team_switch"
};
static const unsigned sInputActionMask[MODS_INPUT_ACTIONS] = {
    BTLB_RUSH, BTLB_DASH, BTLB_GUARD, BTLB_BLAST, BTLB_CHARGE, BTLB_ASCEND, BTLB_DESCEND, BTLB_LOCKON,
    BTLB_UP, BTLB_DOWN, BTLB_LEFT, BTLB_RIGHT, BTLB_LEFT | BTLB_RIGHT, BTLB_LEFT | BTLB_RIGHT,
    BTLB_RS_UP, BTLB_RS_DOWN, BTLB_RS_LEFT, BTLB_RS_RIGHT,
    BTLB_CIRCLE, BTLB_CROSS, BTLB_TRIANGLE, BTLB_SQUARE,
    BTLB_CHARGE | BTLB_BLAST,
    BTLB_CHARGE | BTLB_BLAST | BTLB_UP,
    BTLB_CHARGE | BTLB_BLAST | BTLB_DOWN,
    BTLB_CHARGE | BTLB_GUARD,
    BTLB_CHARGE | BTLB_GUARD | BTLB_UP,
    BTLB_R3, BTLB_SELECT, BTLB_TEAM_SWITCH
};

static int input_action(const char *name) {
    int i;
    if (strcmp(name, "move_forward") == 0) return 12;
    if (strcmp(name, "move_back") == 0) return 13;
    if (strcmp(name, "ki_blast") == 0) return 3;
    if (strcmp(name, "ki_charge") == 0) return 4;
    if (strcmp(name, "rush_attack") == 0) return 0;
    for (i = 0; i < MODS_INPUT_ACTIONS; i++) {
        if (strcmp(name, sInputActionName[i]) == 0) return i;
    }
    return -1;
}

static unsigned input_button(const char *name) {
    static const struct { const char *name; unsigned mask; } map[] = {
        {"circle", PAD_CIRCLE}, {"cross", PAD_CROSS}, {"triangle", PAD_TRIANGLE}, {"square", PAD_SQUARE},
        {"l1", PAD_L1}, {"l2", PAD_L2}, {"r1", PAD_R1}, {"r2", PAD_R2},
        {"dpad_up", PAD_UP}, {"dpad_down", PAD_DOWN}, {"dpad_left", PAD_LEFT}, {"dpad_right", PAD_RIGHT},
        {"left_stick_up", PAD_LSTICK_UP}, {"left_stick_down", PAD_LSTICK_DOWN},
        {"left_stick_left", PAD_LSTICK_LEFT}, {"left_stick_right", PAD_LSTICK_RIGHT},
        {"right_stick_up", PAD_RSTICK_UP}, {"right_stick_down", PAD_RSTICK_DOWN},
        {"right_stick_left", PAD_RSTICK_LEFT}, {"right_stick_right", PAD_RSTICK_RIGHT},
        {"l3", PAD_L3}, {"r3", PAD_R3}, {"start", PAD_START}, {"select", PAD_SELECT}
    };
    unsigned i;
    for (i = 0; i < sizeof(map) / sizeof(map[0]); i++) {
        if (strcmp(name, map[i].name) == 0) return map[i].mask;
    }
    return 0;
}

static int input_direction(const char *name) {
    if (name == NULL || name[0] == '\0' || strcmp(name, "none") == 0) return MODS_DIR_NONE;
    if (strcmp(name, "up") == 0) return MODS_DIR_UP;
    if (strcmp(name, "down") == 0) return MODS_DIR_DOWN;
    if (strcmp(name, "left") == 0) return MODS_DIR_LEFT;
    if (strcmp(name, "right") == 0) return MODS_DIR_RIGHT;
    if (strcmp(name, "forward") == 0) return MODS_DIR_FORWARD;
    if (strcmp(name, "back") == 0) return MODS_DIR_BACK;
    return -1;
}

static int input_direction_down(unsigned raw, int direction, int leftForward) {
    unsigned left = PAD_LEFT | PAD_LSTICK_LEFT;
    unsigned right = PAD_RIGHT | PAD_LSTICK_RIGHT;
    switch (direction) {
        case MODS_DIR_NONE: return 1;
        case MODS_DIR_UP: return (raw & (PAD_UP | PAD_LSTICK_UP)) != 0;
        case MODS_DIR_DOWN: return (raw & (PAD_DOWN | PAD_LSTICK_DOWN)) != 0;
        case MODS_DIR_LEFT: return (raw & left) != 0;
        case MODS_DIR_RIGHT: return (raw & right) != 0;
        case MODS_DIR_FORWARD: return leftForward ? (raw & left) != 0 : (raw & right) != 0;
        case MODS_DIR_BACK: return leftForward ? (raw & right) != 0 : (raw & left) != 0;
    }
    return 0;
}

static unsigned input_action_value(int action, int leftForward) {
    if (action == 12) return leftForward ? BTLB_LEFT : BTLB_RIGHT;
    if (action == 13) return leftForward ? BTLB_RIGHT : BTLB_LEFT;
    return sInputActionMask[action];
}

/* Composite technique channels share their modifier bits with ordinary actions.
   Overriding Blast 1/2 or a skill replaces only its face-button trigger; CHARGE
   and direction remain available to their own bindings and to normal gameplay. */
static unsigned input_action_clear_value(int action, int leftForward) {
    if (action == 12 || action == 13) return BTLB_LEFT | BTLB_RIGHT;
    if (action >= 22 && action <= 24) return BTLB_BLAST;
    if (action >= 25 && action <= 26) return BTLB_GUARD;
    return input_action_value(action, leftForward);
}

static unsigned input_apply_bindings(unsigned raw, int leftForward, unsigned buttons) {
    ModsInputBinding *active[MODS_INPUT_ACTIONS] = { NULL };
    unsigned clearMask = 0;
    int action, mod;

    /* Resolve every action first. Clear all overridden native bits together, then
       compose the new actions. This matters when two commands share CHARGE/BLAST
       bits (for example Blast 1 and Ultimate) or deliberately use one physical chord. */
    for (action = 0; action < MODS_INPUT_ACTIONS; action++) {
        for (mod = 0; mod < sCount; mod++) {
            if (sMod[mod].L != NULL && !sMod[mod].dead && sInfo[mod].enabled &&
                sInputBinding[mod][action].set) {
                active[action] = &sInputBinding[mod][action];
            }
        }
        if (active[action] != NULL) {
            clearMask |= input_action_clear_value(action, leftForward);
        }
    }
    buttons &= ~clearMask;

    for (action = 0; action < MODS_INPUT_ACTIONS; action++) {
        ModsInputBinding *binding = active[action];
        if (binding != NULL && (raw & binding->button) == binding->button &&
            input_direction_down(raw, binding->direction, leftForward)) {
            buttons |= input_action_value(action, leftForward);
        }
    }

    /* Keep the game's duplicated/derived record bits in sync with remapped
       logical actions. The stock mask table derives these from the same raw key. */
    if (clearMask & (BTLB_GUARD | BTLB_DASH | BTLB_BLAST | BTLB_RUSH)) {
        const unsigned face = BTLB_GUARD | BTLB_DASH | BTLB_BLAST | BTLB_RUSH;
        buttons &= ~BTLB_ANY_FACE;
        if (buttons & face) buttons |= BTLB_ANY_FACE;
    }
    if (clearMask & BTLB_BLAST) {
        buttons &= ~BTLB_BLAST2;
        if (buttons & BTLB_BLAST) buttons |= BTLB_BLAST2;
    }
    if (clearMask & BTLB_RS_UP) {
        buttons &= ~BTLB_RS_UP2;
        if (buttons & BTLB_RS_UP) buttons |= BTLB_RS_UP2;
    }
    if (clearMask & BTLB_RS_DOWN) {
        buttons &= ~BTLB_RS_DOWN2;
        if (buttons & BTLB_RS_DOWN) buttons |= BTLB_RS_DOWN2;
    }
    return buttons;
}

/* Override one of the engine's native BtlInput_TestAction queries. This is the
   low-level escape hatch for actions not covered by the named logical channels. */
int Mods_InputTestAction(unsigned rawHeld, int leftForward, int action, int *result) {
    ModsInputBinding *binding = NULL;
    int mod;
    if (result == NULL || action <= 0 || action >= MODS_INPUT_NATIVE_ACTIONS) return 0;
    Mods_Lock();
    for (mod = 0; mod < sCount; mod++) {
        if (sMod[mod].L != NULL && !sMod[mod].dead && sInfo[mod].enabled &&
            sNativeInputBinding[mod][action].set) {
            binding = &sNativeInputBinding[mod][action];
        }
    }
    if (binding != NULL) {
        *result = (rawHeld & binding->button) == binding->button &&
                  input_direction_down(rawHeld, binding->direction, leftForward);
    }
    Mods_Unlock();
    return binding != NULL;
}

/* Called by the native battle-input sampler. The previous record already contains last
   frame's translated logical actions, so the game's normal edge detection stays authoritative. */
void Mods_InputRemap(unsigned rawHeld, int leftForward, unsigned *buttons) {
    int any = 0, i, a;
    if (buttons == NULL) return;
    Mods_Lock();
    for (i = 0; i < sCount && !any; i++) {
        if (sMod[i].L == NULL || sMod[i].dead || !sInfo[i].enabled) continue;
        for (a = 0; a < MODS_INPUT_ACTIONS; a++) {
            if (sInputBinding[i][a].set) { any = 1; break; }
        }
    }
    if (any) *buttons = input_apply_bindings(rawHeld, leftForward, *buttons);
    Mods_Unlock();
}

extern void *PortMa_Start(const char *path, int loop);
extern void PortMa_Stop(void *handle);
extern void PortMa_SetModVolume(void *handle, float gain);
extern int PortMa_AtEnd(void *handle);
#define MOD_AUDIO_SLOTS 4
typedef struct ModAudioSlot { void *handle; char id[24]; char path[512]; int loop; } ModAudioSlot;
static ModAudioSlot sAudio[MODS_MAX][MOD_AUDIO_SLOTS];

static int audio_slot(int mod, const char *id) {
    int k;
    for (k = 0; k < MOD_AUDIO_SLOTS; k++)
        if (sAudio[mod][k].handle != NULL && strcmp(sAudio[mod][k].id, id) == 0) return k;
    for (k = 0; k < MOD_AUDIO_SLOTS; k++) if (sAudio[mod][k].handle == NULL) return k;
    return -1;
}
static void audio_stop_slot(int mod, int slot) {
    if (sAudio[mod][slot].handle != NULL) PortMa_Stop(sAudio[mod][slot].handle);
    memset(&sAudio[mod][slot], 0, sizeof(sAudio[mod][slot]));
}
static void audio_stop_all(int mod) {
    int k;
    for (k = 0; k < MOD_AUDIO_SLOTS; k++) audio_stop_slot(mod, k);
}
static void audio_tick(int mod) {
    int k;
    for (k = 0; k < MOD_AUDIO_SLOTS; k++)
        if (sAudio[mod][k].handle != NULL && !sAudio[mod][k].loop &&
            PortMa_AtEnd(sAudio[mod][k].handle)) audio_stop_slot(mod, k);
}

/* the HUD the scripts draw during a blank, and the copy the render thread reads */
static ModsHud sBuild, sHud;
static volatile unsigned sHudSeq;

void Mods_Lock(void) { pthread_mutex_lock(&sLock); }
void Mods_Unlock(void) { pthread_mutex_unlock(&sLock); }
int Mods_Count(void) { return sCount; }
ModsInfo *Mods_Info(int i) { return i >= 0 && i < sCount ? &sInfo[i] : NULL; }
void Mods_SettingChanged(void) { sDirty = 1; }
void Mods_ReloadAsk(void) { sReload = 1; }

const char *Mods_Folder(void) {
    const char *p = getenv("BT3_MODS");
    return p != NULL && p[0] != '\0' ? p : "mods";
}

static const char *settings_path(void) {
    const char *p = getenv("BT3_MODS_SETTINGS");
    return p == NULL ? "bt3_mods.txt" : p[0] == '\0' ? NULL : p;
}

static void say(int i, const char *fmt, ...) {
    va_list ap;

    fprintf(stderr, i >= 0 ? "bt3: mod %s: " : "bt3: mods: ", i >= 0 ? sInfo[i].folder : "");
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
}

/* A script stopped: why, in the window and in the log. */
static void fail(int i, const char *why) {
    Mods_Lock();
    snprintf(sInfo[i].error, sizeof(sInfo[i].error), "%s", why != NULL ? why : "error");
    Mods_Unlock();
    sMod[i].dead = 1;
    say(i, "stopped: %s", sInfo[i].error);
}

/* ------------------------------------------------------------------------------------------- memory and time */

static void *mod_alloc(void *ud, void *ptr, size_t osize, size_t nsize) {
    Mod *m = (Mod *)ud;
    size_t old = ptr != NULL ? osize : 0;

    if (nsize == 0) {
        free(ptr);
        m->mem -= old;
        return NULL;
    }
    if (nsize > old && m->mem - old + nsize > MOD_MEMORY) {
        return NULL; /* (Lua raises "not enough memory") */
    }
    ptr = realloc(ptr, nsize);
    if (ptr != NULL) {
        m->mem = m->mem - old + nsize;
    }
    return ptr;
}

static void count_hook(lua_State *L, lua_Debug *ar) {
    Mod *m;

    (void)ar;
    lua_getallocf(L, (void **)&m);
    if (++m->steps > m->budget) {
        luaL_error(L, "the script took too long (an endless loop?)");
    }
}

/* Calls the function on the stack below its nargs arguments, with the time a call has. 0 = it failed. */
static int call(int i, int nargs, int nres) {
    Mod *m = &sMod[i];
    int prev = sCurrent;

    m->steps = 0;
    m->budget = BUDGET_CALL;
    sCurrent = i;
    if (lua_pcall(m->L, nargs, nres, 0) != LUA_OK) {
        sCurrent = prev;
        fail(i, lua_tostring(m->L, -1));
        lua_pop(m->L, 1);
        return 0;
    }
    sCurrent = prev;
    return 1;
}

/* --------------------------------------------------------------------------------------- what scripts are given */

static int l_print(lua_State *L) {
    char line[512];
    size_t at = 0;
    int n = lua_gettop(L), k;

    line[0] = '\0';
    for (k = 1; k <= n && at < sizeof(line) - 1; k++) {
        const char *s = luaL_tolstring(L, k, NULL);
        at += (size_t)snprintf(line + at, sizeof(line) - at, "%s%s", k > 1 ? " " : "", s);
        lua_pop(L, 1);
    }
    say(sCurrent, "%s", line);
    return 0;
}

static ModsSetting *find_setting(int i, const char *id) {
    int k;

    for (k = 0; k < sInfo[i].settings; k++) {
        if (strcmp(sInfo[i].set[k].id, id) == 0) {
            return &sInfo[i].set[k];
        }
    }
    return NULL;
}

/* bt3.setting(id): a toggle's boolean, a slider's number, a choice's position (1 = the first) */
/* bt3.input.bind(action, button) or bt3.input.bind(action, {button=..., direction=...}).
   The declaration is recorded for this mod and takes effect only while the mod is enabled. */
static unsigned input_button_list(lua_State *L, int index) {
    unsigned result = 0;
    int n, k;
    if (lua_isstring(L, index)) {
        return input_button(lua_tostring(L, index));
    }
    luaL_checktype(L, index, LUA_TTABLE);
    n = (int)lua_rawlen(L, index);
    for (k = 1; k <= n; k++) {
        const char *name;
        unsigned bit;
        lua_rawgeti(L, index, k);
        name = luaL_checkstring(L, -1);
        bit = input_button(name);
        if (bit == 0) {
            luaL_error(L, "input.bind: unknown physical button '%s'", name);
            return 0;
        }
        lua_pop(L, 1);
        result |= bit;
    }
    return result;
}

/* bt3.input.bind(action, button | {button=..., buttons={...}, direction=...}).
   Bindings belong to the declaring mod and disappear when it is disabled or unloaded. */
static int l_input_bind(lua_State *L) {
    int i = (int)lua_tointeger(L, lua_upvalueindex(1));
    const char *actionName = luaL_checkstring(L, 1);
    int action = input_action(actionName);
    unsigned button = 0;
    int direction = MODS_DIR_NONE;

    if (i < 0 || i >= MODS_MAX || action < 0) {
        return luaL_error(L, "input.bind: unknown action '%s'", actionName);
    }
    if (lua_type(L, 2) == LUA_TSTRING) {
        const char *source = lua_tostring(L, 2);
        button = input_button(source);
        if (button == 0) direction = input_direction(source);
    } else if (lua_istable(L, 2)) {
        lua_getfield(L, 2, "buttons");
        if (!lua_isnil(L, -1)) {
            button = input_button_list(L, -1);
        } else {
            lua_pop(L, 1);
            lua_getfield(L, 2, "button");
            if (!lua_isnil(L, -1)) button = input_button_list(L, -1);
        }
        lua_pop(L, 1);
        lua_getfield(L, 2, "direction");
        if (lua_isstring(L, -1)) direction = input_direction(lua_tostring(L, -1));
        lua_pop(L, 1);
    } else {
        return luaL_error(L, "input.bind: expected a button name or binding table");
    }
    if ((button == 0 && direction == MODS_DIR_NONE) || direction < 0) {
        return luaL_error(L, "input.bind: use a valid button, buttons list, or direction");
    }
    sInputBinding[i][action].button = button;
    sInputBinding[i][action].direction = direction;
    sInputBinding[i][action].set = 1;
    return 0;
}

static int l_input_unbind(lua_State *L) {
    int i = (int)lua_tointeger(L, lua_upvalueindex(1));
    const char *name = luaL_checkstring(L, 1);
    int action = input_action(name);
    if (i < 0 || i >= MODS_MAX || action < 0) {
        return luaL_error(L, "input.unbind: unknown action '%s'", name);
    }
    memset(&sInputBinding[i][action], 0, sizeof(sInputBinding[i][action]));
    return 0;
}

static int l_input_bind_action(lua_State *L) {
    int i = (int)lua_tointeger(L, lua_upvalueindex(1));
    int action = (int)luaL_checkinteger(L, 1);
    unsigned button = 0;
    int direction = MODS_DIR_NONE;
    if (i < 0 || i >= MODS_MAX || action <= 0 || action >= MODS_INPUT_NATIVE_ACTIONS) {
        return luaL_error(L, "input.bind_action: native action id must be 1..114");
    }
    if (lua_type(L, 2) == LUA_TSTRING) {
        const char *source = lua_tostring(L, 2);
        button = input_button(source);
        if (button == 0) direction = input_direction(source);
    } else if (lua_istable(L, 2)) {
        lua_getfield(L, 2, "buttons");
        if (!lua_isnil(L, -1)) {
            button = input_button_list(L, -1);
        } else {
            lua_pop(L, 1);
            lua_getfield(L, 2, "button");
            if (!lua_isnil(L, -1)) button = input_button_list(L, -1);
        }
        lua_pop(L, 1);
        lua_getfield(L, 2, "direction");
        if (lua_isstring(L, -1)) direction = input_direction(lua_tostring(L, -1));
        lua_pop(L, 1);
    } else {
        return luaL_error(L, "input.bind_action: expected a button name or binding table");
    }
    if ((button == 0 && direction == MODS_DIR_NONE) || direction < 0) {
        return luaL_error(L, "input.bind_action: use a valid button, buttons list, or direction");
    }
    sNativeInputBinding[i][action].button = button;
    sNativeInputBinding[i][action].direction = direction;
    sNativeInputBinding[i][action].set = 1;
    return 0;
}

static int l_input_unbind_action(lua_State *L) {
    int i = (int)lua_tointeger(L, lua_upvalueindex(1));
    int action = (int)luaL_checkinteger(L, 1);
    if (i < 0 || i >= MODS_MAX || action <= 0 || action >= MODS_INPUT_NATIVE_ACTIONS) {
        return luaL_error(L, "input.unbind_action: native action id must be 1..114");
    }
    memset(&sNativeInputBinding[i][action], 0, sizeof(sNativeInputBinding[i][action]));
    return 0;
}

static int l_input_clear(lua_State *L) {
    int i = (int)lua_tointeger(L, lua_upvalueindex(1));
    if (i >= 0 && i < MODS_MAX) {
        memset(sInputBinding[i], 0, sizeof(sInputBinding[i]));
        memset(sNativeInputBinding[i], 0, sizeof(sNativeInputBinding[i]));
    }
    return 0;
}

static int sSplitLeftSide; /* which fighter's view belongs on the left: 0 or 1 */

static int l_portrait(lua_State *L) {
    if (lua_type(L, 1) != LUA_TBOOLEAN) return luaL_error(L, "bt3.portrait expects true or false");
    sPortraitRequest = lua_toboolean(L, 1);
    return 0;
}

static int l_split_screen(lua_State *L) {
    int enabled;
    if (lua_type(L, 1) != LUA_TBOOLEAN) {
        return luaL_error(L, "bt3.split_screen expects true or false");
    }
    enabled = lua_toboolean(L, 1);
    if (enabled && (Port_NetSession() || Port_NetActive())) enabled = 0;
    if (!lua_isnoneornil(L, 2)) {
        lua_Integer side = luaL_checkinteger(L, 2);
        if (side != 1 && side != 2) {
            return luaL_error(L, "bt3.split_screen left side must be 1 or 2");
        }
        sSplitLeftSide = (int)side - 1;
    }
    sSplitRequest = enabled;
    return 0;
}

int Mods_SplitScreenRequest(void) { return sSplitRequest; }
int Mods_SplitScreenLeftSide(void) { return sSplitLeftSide; }

static int l_setting(lua_State *L) {
    const char *id = luaL_checkstring(L, 1);
    int i = (int)lua_tointeger(L, lua_upvalueindex(1));
    ModsSetting *s = find_setting(i, id);

    if (s == NULL) {
        return luaL_error(L, "no setting \"%s\" (the table's settings list names them)", id);
    }
    if (s->kind == MODS_SET_TOGGLE) {
        lua_pushboolean(L, s->value != 0.0);
    } else if (s->kind == MODS_SET_CHOICE) {
        lua_pushinteger(L, (lua_Integer)s->value + 1);
    } else {
        lua_pushnumber(L, s->value);
    }
    return 1;
}

static int byte_of(lua_State *L, int k, lua_Number def) {
    lua_Number v = luaL_optnumber(L, k, def);
    return v < 0 ? 0 : v > 255 ? 255 : (int)v;
}

/* bt3.rgba(r, g, b [, a]): 0..255 each, the colour as the HUD calls take it (0xRRGGBBAA) */
static int l_rgba(lua_State *L) {
    unsigned c = (unsigned)byte_of(L, 1, 0) << 24 | (unsigned)byte_of(L, 2, 0) << 16 | (unsigned)byte_of(L, 3, 0) << 8 |
                 (unsigned)byte_of(L, 4, 255);
    lua_pushinteger(L, (lua_Integer)c);
    return 1;
}

/* bt3.label(id): one of the game's labels in the menus' language (port/translations/labels: "combo-hits/0/0"), or
   nil; bt3.locale(): that language ("en", "es", ...) */
static int l_label(lua_State *L) {
    const char *t = MenuTranslation_Text(luaL_checkstring(L, 1));
    if (t == NULL) {
        lua_pushnil(L);
    } else {
        lua_pushstring(L, t);
    }
    return 1;
}
static int l_locale(lua_State *L) {
    const char *t = MenuTranslation_Locale();
    lua_pushstring(L, t != NULL ? t : "en");
    return 1;
}

/* require(name): another .lua file of the mod's folder ("a.b" = a/b.lua), run once, its result kept */
static int l_require(lua_State *L) {
    const char *name = luaL_checkstring(L, 1);
    int i = (int)lua_tointeger(L, lua_upvalueindex(1));
    char path[512], rel[160];
    size_t k;

    for (k = 0; name[k] != '\0' && k < sizeof(rel) - 5; k++) {
        char c = name[k];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.')) {
            return luaL_error(L, "require: \"%s\": a module name is letters, digits, '_' and '.'", name);
        }
        rel[k] = c == '.' ? '/' : c;
    }
    rel[k] = '\0';
    lua_getfield(L, LUA_REGISTRYINDEX, "bt3_modules");
    lua_getfield(L, -1, name);
    if (!lua_isnil(L, -1)) {
        return 1;
    }
    lua_pop(L, 1);
    snprintf(path, sizeof(path), "%s/%s/%s.lua", Mods_Folder(), sInfo[i].folder, rel);
    {
        FILE *fp = fopen(path, "rb");
        long size;
        char *text;
        int r;

        if (fp == NULL) {
            return luaL_error(L, "require: no file %s", path);
        }
        fseek(fp, 0, SEEK_END);
        size = ftell(fp);
        fseek(fp, 0, SEEK_SET);
        if (size < 0 || size > MOD_FILE_MAX || (text = (char *)malloc((size_t)size + 1)) == NULL) {
            fclose(fp);
            return luaL_error(L, "require: %s cannot be read", path);
        }
        size = (long)fread(text, 1, (size_t)size, fp);
        fclose(fp);
        lua_pushfstring(L, "@%s/%s.lua", sInfo[i].folder, rel);
        r = luaL_loadbufferx(L, text, (size_t)size, lua_tostring(L, -1), "t"); /* (text only: no compiled chunks) */
        free(text);
        lua_remove(L, -2);
        if (r != LUA_OK) {
            return lua_error(L);
        }
    }
    lua_call(L, 0, 1);
    if (lua_isnil(L, -1)) {
        lua_pop(L, 1);
        lua_pushboolean(L, 1);
    }
    lua_pushvalue(L, -1);
    lua_setfield(L, -3, name);
    return 1;
}

/* A path relative to the mod's folder, from a script: letters, digits, '_', '-', '.' and '/', no "..", no leading '/'. */
static int safe_rel(const char *name) {
    size_t k;
    if (name[0] == '\0' || name[0] == '/' || strstr(name, "..") != NULL) {
        return 0;
    }
    for (k = 0; name[k] != '\0'; k++) {
        char c = name[k];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.' || c == '/')) {
            return 0;
        }
    }
    return k < 200;
}

/* ---------------------------------------------------------------------------------------------------- the HUD */

static int sHideBuild;              /* the game's HUD pieces the scripts stood in for during this blank */
static volatile int sHide;          /* ... during the last one (gs_draw.c leaves them out) */

/* the pictures scripts asked for (bt3.image): their files, for the render thread */
#define MODS_IMAGES 256
static struct { char path[400]; } sImg[MODS_IMAGES];
static int sImgCount;
static volatile unsigned sImgGen = 1;

int Mods_HudHidden(void) { return sHide; }
/* bt3.look: built during a blank's scripts like the shapes, the last blank's kept for the renderer (game's thread) */
static const ModsLook kLookNone = {0, 0, 0, 0, 0, 0, 0xFFECD6FFu};
static ModsLook sLookBuild = {0, 0, 0, 0, 0, 0, 0xFFECD6FFu}, sLook = {0, 0, 0, 0, 0, 0, 0xFFECD6FFu};
const ModsLook *Mods_Look(void) { return &sLook; }
unsigned Mods_ImageGen(void) { return sImgGen; }

const char *Mods_ImagePath(int id, char *out, int size) {
    const char *r = NULL;
    Mods_Lock();
    if (id >= 1 && id <= sImgCount) {
        snprintf(out, (size_t)size, "%s", sImg[id - 1].path);
        r = out;
    }
    Mods_Unlock();
    return r;
}

static ModsCmd *hud_cmd(int kind) {
    ModsCmd *c;

    if (sBuild.count >= MODS_HUD_CMDS) {
        return NULL; /* (the rest of this blank's shapes are not drawn) */
    }
    c = &sBuild.cmd[sBuild.count++];
    memset(c, 0, sizeof(*c));
    c->kind = (unsigned char)kind;
    return c;
}

static unsigned colour(lua_State *L, int k) {
    return (unsigned)luaL_optinteger(L, k, 0xFFFFFFFF);
}

static float num(lua_State *L, int k) { return (float)luaL_checknumber(L, k); }
static float opt(lua_State *L, int k, double def) { return (float)luaL_optnumber(L, k, def); }

/* options table at index k: its field `name` as a number / a colour, or def */
static float opt_num(lua_State *L, int k, const char *name, double def) {
    double v = def;
    if (lua_istable(L, k)) {
        lua_getfield(L, k, name);
        if (lua_type(L, -1) == LUA_TNUMBER) {
            v = lua_tonumber(L, -1);
        }
        lua_pop(L, 1);
    }
    return (float)v;
}
static unsigned opt_col(lua_State *L, int k, const char *name, unsigned def) {
    unsigned v = def;
    if (lua_istable(L, k)) {
        lua_getfield(L, k, name);
        if (lua_isinteger(L, -1)) {
            v = (unsigned)lua_tointeger(L, -1);
        }
        lua_pop(L, 1);
    }
    return v;
}
static int opt_bool(lua_State *L, int k, const char *name) {
    int v = 0;
    if (lua_istable(L, k)) {
        lua_getfield(L, k, name);
        v = lua_toboolean(L, -1);
        lua_pop(L, 1);
    }
    return v;
}
static const char *opt_str(lua_State *L, int k, const char *name, const char *def) {
    const char *v = def;
    if (lua_istable(L, k)) {
        lua_getfield(L, k, name);
        if (lua_type(L, -1) == LUA_TSTRING) {
            v = lua_tostring(L, -1); /* (the table keeps the string alive) */
        }
        lua_pop(L, 1);
    }
    return v;
}

/* bt3.image(file): a PNG of the mod's folder for hud.image; returns its number, width and height (nil and why when
   it cannot be read). Loaded on the render thread when first drawn. */
static int l_image(lua_State *L) {
    const char *name = luaL_checkstring(L, 1);
    int i = (int)lua_tointeger(L, lua_upvalueindex(1)), k, id = 0;
    char path[400];
    unsigned char head[24];
    FILE *fp;
    unsigned w, h;

    if (!safe_rel(name)) {
        return luaL_error(L, "bt3.image: \"%s\": a path in the mod's folder (letters, digits, _ - . /)", name);
    }
    snprintf(path, sizeof(path), "%s/%s/%s", Mods_Folder(), sInfo[i].folder, name);
    fp = fopen(path, "rb");
    if (fp == NULL || fread(head, 1, sizeof(head), fp) != sizeof(head) || memcmp(head, "\x89PNG\r\n\x1a\n", 8) != 0 ||
        memcmp(head + 12, "IHDR", 4) != 0) {
        if (fp != NULL) {
            fclose(fp);
        }
        lua_pushnil(L);
        lua_pushfstring(L, "%s: not a PNG file", path);
        return 2;
    }
    fclose(fp);
    w = (unsigned)head[16] << 24 | (unsigned)head[17] << 16 | (unsigned)head[18] << 8 | head[19];
    h = (unsigned)head[20] << 24 | (unsigned)head[21] << 16 | (unsigned)head[22] << 8 | head[23];
    Mods_Lock();
    for (k = 0; k < sImgCount && id == 0; k++) {
        id = strcmp(sImg[k].path, path) == 0 ? k + 1 : 0;
    }
    if (id == 0 && sImgCount < MODS_IMAGES) {
        snprintf(sImg[sImgCount].path, sizeof(sImg[0].path), "%s", path);
        id = ++sImgCount;
    }
    Mods_Unlock();
    if (id == 0) {
        return luaL_error(L, "bt3.image: more than %d pictures", MODS_IMAGES);
    }
    lua_pushinteger(L, id);
    lua_pushinteger(L, (lua_Integer)w);
    lua_pushinteger(L, (lua_Integer)h);
    return 3;
}

/* Audio files are resolved strictly inside the calling mod's folder. */
static int l_audio(lua_State *L) {
    const char *id = luaL_checkstring(L, 1), *name = luaL_checkstring(L, 2);
    int loop = lua_toboolean(L, 3), mod = (int)lua_tointeger(L, lua_upvalueindex(1)), k;
    float volume = (float)luaL_optnumber(L, 4, 1.0);
    char path[512];
    size_t n;
    if (id[0] == '\0' || strlen(id) >= sizeof(sAudio[0][0].id)) return luaL_error(L, "bt3.audio: id must be 1-23 characters");
    for (n = 0; id[n] != '\0'; n++) {
        char ch = id[n];
        if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
              (ch >= '0' && ch <= '9') || ch == '_' || ch == '-')) return luaL_error(L, "bt3.audio: invalid id");
    }
    if (!safe_rel(name) || !(strstr(name, ".wav") || strstr(name, ".mp3") || strstr(name, ".flac")))
        return luaL_error(L, "bt3.audio: use WAV, MP3 or FLAC inside the mod folder");
    if (!isfinite(volume)) volume = 1.0f;
    if (volume < 0.0f) volume = 0.0f;
    if (volume > 1.0f) volume = 1.0f;
    if (snprintf(path, sizeof(path), "%s/%s/%s", Mods_Folder(), sInfo[mod].folder, name) >= (int)sizeof(path)) {
        lua_pushboolean(L, 0); return 1;
    }
    k = audio_slot(mod, id);
    if (k < 0) { lua_pushboolean(L, 0); return 1; }
    if (sAudio[mod][k].handle != NULL && strcmp(sAudio[mod][k].path, path) == 0 &&
        sAudio[mod][k].loop == loop && (loop || !PortMa_AtEnd(sAudio[mod][k].handle))) {
        PortMa_SetModVolume(sAudio[mod][k].handle, volume);
        lua_pushboolean(L, 1); return 1;
    }
    audio_stop_slot(mod, k);
    sAudio[mod][k].handle = PortMa_Start(path, loop);
    if (sAudio[mod][k].handle == NULL) { lua_pushboolean(L, 0); return 1; }
    snprintf(sAudio[mod][k].id, sizeof(sAudio[mod][k].id), "%s", id);
    snprintf(sAudio[mod][k].path, sizeof(sAudio[mod][k].path), "%s", path);
    sAudio[mod][k].loop = loop;
    PortMa_SetModVolume(sAudio[mod][k].handle, volume);
    lua_pushboolean(L, 1); return 1;
}
static int l_audio_stop(lua_State *L) {
    int mod = (int)lua_tointeger(L, lua_upvalueindex(1)), k;
    if (lua_gettop(L) == 0) audio_stop_all(mod);
    else {
        const char *id = luaL_checkstring(L, 1);
        for (k = 0; k < MOD_AUDIO_SLOTS; k++)
            if (sAudio[mod][k].handle != NULL && strcmp(sAudio[mod][k].id, id) == 0) audio_stop_slot(mod, k);
    }
    return 0;
}

static int l_hud_rect(lua_State *L) {
    ModsCmd *c = hud_cmd(MODS_CMD_RECT);
    if (c != NULL) {
        c->f[0] = num(L, 1); c->f[1] = num(L, 2); c->f[2] = num(L, 3); c->f[3] = num(L, 4);
        c->color = colour(L, 5);
        c->f[4] = opt(L, 6, 1.0);
        c->f[5] = opt(L, 7, 0.0);
    }
    return 0;
}

static int l_hud_fill(lua_State *L) {
    ModsCmd *c = hud_cmd(MODS_CMD_FILL);
    if (c != NULL) {
        c->f[0] = num(L, 1); c->f[1] = num(L, 2); c->f[2] = num(L, 3); c->f[3] = num(L, 4);
        c->color = colour(L, 5);
        c->f[4] = opt(L, 6, 0.0);
    }
    return 0;
}

static int l_hud_line(lua_State *L) {
    ModsCmd *c = hud_cmd(MODS_CMD_LINE);
    if (c != NULL) {
        c->f[0] = num(L, 1); c->f[1] = num(L, 2); c->f[2] = num(L, 3); c->f[3] = num(L, 4);
        c->color = colour(L, 5);
        c->f[4] = opt(L, 6, 1.0);
    }
    return 0;
}

static int l_hud_circle(lua_State *L) {
    ModsCmd *c = hud_cmd(MODS_CMD_CIRCLE);
    if (c != NULL) {
        c->f[0] = num(L, 1); c->f[1] = num(L, 2); c->f[2] = num(L, 3);
        c->color = colour(L, 4);
        c->f[3] = opt(L, 5, 1.0);
    }
    return 0;
}

static int l_hud_disc(lua_State *L) {
    ModsCmd *c = hud_cmd(MODS_CMD_DISC);
    if (c != NULL) {
        c->f[0] = num(L, 1); c->f[1] = num(L, 2); c->f[2] = num(L, 3);
        c->color = colour(L, 4);
    }
    return 0;
}

static int l_hud_gradient(lua_State *L) {
    ModsCmd *c = hud_cmd(MODS_CMD_GRADIENT);
    if (c != NULL) {
        c->f[0] = num(L, 1); c->f[1] = num(L, 2); c->f[2] = num(L, 3); c->f[3] = num(L, 4);
        c->color = colour(L, 5);
        c->color2 = (unsigned)luaL_optinteger(L, 6, c->color);
        c->color3 = (unsigned)luaL_optinteger(L, 7, c->color2);
        c->color4 = (unsigned)luaL_optinteger(L, 8, c->color);
    }
    return 0;
}

/* How many points a list {x1, y1, x2, y2, ...} or {{x, y}, ...} at index k has. */
static int count_points(lua_State *L, int k) {
    int n, pairs;

    luaL_checktype(L, k, LUA_TTABLE);
    n = (int)lua_rawlen(L, k);
    lua_rawgeti(L, k, 1);
    pairs = lua_istable(L, -1);
    lua_pop(L, 1);
    return pairs ? n : n / 2;
}

/* The first n points of the list at index k appended to the blank's points (room was checked). */
static void put_points(lua_State *L, int k, int n) {
    int i, pairs;

    lua_rawgeti(L, k, 1);
    pairs = lua_istable(L, -1);
    lua_pop(L, 1);
    for (i = 0; i < n; i++) {
        float *p = &sBuild.pts[(sBuild.points + (unsigned)i) * 2];
        if (pairs) {
            lua_rawgeti(L, k, i + 1);
            lua_rawgeti(L, -1, 1);
            lua_rawgeti(L, -2, 2);
            p[0] = (float)lua_tonumber(L, -2);
            p[1] = (float)lua_tonumber(L, -1);
            lua_pop(L, 3);
        } else {
            lua_rawgeti(L, k, i * 2 + 1);
            lua_rawgeti(L, k, i * 2 + 2);
            p[0] = (float)lua_tonumber(L, -2);
            p[1] = (float)lua_tonumber(L, -1);
            lua_pop(L, 2);
        }
    }
    sBuild.points += (unsigned)n;
}

/* The points of the list at index k into the blank's points, for command c. 0 = too few, or no room. */
static int take_points(lua_State *L, int k, ModsCmd *c) {
    int n = count_points(L, k);

    if (n < 2 || sBuild.points + (unsigned)n > MODS_HUD_POINTS) {
        return 0;
    }
    c->at = sBuild.points;
    c->n = (unsigned)n;
    put_points(L, k, n);
    return 1;
}

/* n colours from index k (one colour for all, or a list) into the blank's colours; their first index, -1 no room. */
static int take_colours(lua_State *L, int k, int n) {
    int i, at = (int)sBuild.colours;
    unsigned last = 0xFFFFFFFFu;

    if (sBuild.colours + (unsigned)n > MODS_HUD_POINTS) {
        return -1;
    }
    for (i = 0; i < n; i++) {
        if (lua_istable(L, k)) {
            lua_rawgeti(L, k, i + 1);
            last = lua_isinteger(L, -1) ? (unsigned)lua_tointeger(L, -1) : last; /* (a short list: its last colour on) */
            lua_pop(L, 1);
        } else {
            last = (unsigned)luaL_optinteger(L, k, 0xFFFFFFFF);
        }
        sBuild.cols[sBuild.colours++] = last;
    }
    return at;
}

/* hud.band(top, bottom, colours_top [, colours_bottom]): the strip between two lines of points (as many each), with a
   colour for each point (one colour for all, or a list), its edges smoothed: brush strokes, curved bars, plates. */
static int l_hud_band(lua_State *L) {
    int n = count_points(L, 1), nb = count_points(L, 2);
    ModsCmd *c;

    n = n < nb ? n : nb;
    if (n < 2 || sBuild.points + (unsigned)n * 2 > MODS_HUD_POINTS || sBuild.colours + (unsigned)n * 2 > MODS_HUD_POINTS ||
        (c = hud_cmd(MODS_CMD_BAND)) == NULL) {
        return 0;
    }
    c->at = sBuild.points;
    c->n = (unsigned)n;
    put_points(L, 1, n);
    put_points(L, 2, n);
    c->i0 = take_colours(L, 3, n);
    take_colours(L, lua_isnoneornil(L, 4) ? 3 : 4, n);
    return 0;
}

/* hud.glow(x, y, radius, colour_middle [, colour_half_way]): a soft round shade fading out at the radius */
static int l_hud_glow(lua_State *L) {
    ModsCmd *c = hud_cmd(MODS_CMD_GLOW);
    if (c != NULL) {
        c->f[0] = num(L, 1); c->f[1] = num(L, 2); c->f[2] = num(L, 3);
        c->color = colour(L, 4);
        c->color2 = (unsigned)luaL_optinteger(L, 5, c->color);
    }
    return 0;
}

static int l_hud_poly(lua_State *L) {
    ModsCmd *c = hud_cmd(MODS_CMD_POLY);
    if (c != NULL) {
        c->color = colour(L, 2);
        if (!take_points(L, 1, c)) {
            sBuild.count--;
        }
    }
    return 0;
}

static int l_hud_path(lua_State *L) {
    ModsCmd *c = hud_cmd(MODS_CMD_PATH);
    if (c != NULL) {
        c->color = colour(L, 2);
        c->f[0] = opt(L, 3, 1.0);
        c->flags = lua_toboolean(L, 4) ? MODS_F_CLOSED : 0;
        if (!take_points(L, 1, c)) {
            sBuild.count--;
        }
    }
    return 0;
}

/* hud.text(x, y, text [, colour [, size [, align [, options]]]]): size in HUD units (16 by default); align "left",
   "center", "right" (x is the text's left edge, middle or right edge); options: outline (a colour), outline_size,
   shadow (a colour), shadow_x, shadow_y, font ("game" or "ui"), fit (a width: the text is made smaller to fit in),
   bottom (a colour: the fill shaded from `colour` at the top to this), lean (slant: 0.16 leans forward), baseline
   (y is the baseline), after / before (true: x is a gap after the end, or before the start, of the text drawn just
   before this one: words laid out after a number whose width is not known) */
static int l_hud_text(lua_State *L) {
    size_t n;
    const char *s = luaL_checklstring(L, 3, &n);
    const char *align = luaL_optstring(L, 6, "left");
    ModsCmd *c;

    if (n > 1024) {
        n = 1024;
    }
    if (sBuild.chars + n > MODS_HUD_CHARS || (c = hud_cmd(MODS_CMD_TEXT)) == NULL) {
        return 0;
    }
    c->f[0] = num(L, 1);
    c->f[1] = num(L, 2);
    c->color = colour(L, 4);
    c->f[2] = opt(L, 5, 16.0);
    c->align = (unsigned char)(align[0] == 'c' ? 1 : align[0] == 'r' ? 2 : 0);
    c->color2 = opt_col(L, 7, "outline", 0);
    c->f[3] = opt_num(L, 7, "outline_size", 1.0);
    c->color3 = opt_col(L, 7, "shadow", 0);
    c->f[4] = opt_num(L, 7, "shadow_x", 1.5);
    c->f[5] = opt_num(L, 7, "shadow_y", 1.5);
    c->f[6] = opt_num(L, 7, "fit", 0.0);
    c->font = strcmp(opt_str(L, 7, "font", "game"), "ui") == 0 ? 1 : 0;
    c->f[7] = opt_num(L, 7, "lean", 0.0);
    if (lua_istable(L, 7)) {
        lua_getfield(L, 7, "bottom");
        if (lua_isinteger(L, -1)) {
            c->color4 = (unsigned)lua_tointeger(L, -1);
            c->flags |= MODS_F_GRAD;
        }
        lua_pop(L, 1);
    }
    c->flags |= (opt_bool(L, 7, "after") ? MODS_F_AFTER : 0) | (opt_bool(L, 7, "before") ? MODS_F_BEFORE : 0) |
                (opt_bool(L, 7, "baseline") ? MODS_F_BASELINE : 0);
    c->at = sBuild.chars;
    c->n = (unsigned)n;
    memcpy(sBuild.text + sBuild.chars, s, n);
    sBuild.chars += (unsigned)n;
    return 0;
}

/* hud.image(image, x, y, w, h [, options]): a picture of bt3.image; options: u0, v0, u1, v1 (the part of it, 0..1),
   tint (a colour), flip (mirrored left to right) */
static int l_hud_image(lua_State *L) {
    ModsCmd *c = hud_cmd(MODS_CMD_IMAGE);
    if (c != NULL) {
        c->i0 = (int)luaL_checkinteger(L, 1);
        c->f[0] = num(L, 2); c->f[1] = num(L, 3); c->f[2] = num(L, 4); c->f[3] = num(L, 5);
        c->f[4] = opt_num(L, 6, "u0", 0); c->f[5] = opt_num(L, 6, "v0", 0);
        c->f[6] = opt_num(L, 6, "u1", 1); c->f[7] = opt_num(L, 6, "v1", 1);
        c->color = opt_col(L, 6, "tint", 0xFFFFFFFFu);
        c->flags = opt_bool(L, 6, "flip") ? MODS_F_FLIP : 0;
    }
    return 0;
}

/* hud.portrait(side, x, y, w, h [, options]): a fighter's large portrait (the character select's, 256 x 512);
   options: member (1 = the first; the one fighting by default), band ("colour", "grey", "white": its shape in
   white, for glows and shadows), u0, v0, u1, v1 (the part of it, 0..1), head (a zoom: a square about the head
   instead, 1 = the head's own size), tint, flip. With face = true the portrait is placed by its face instead: (x, y)
   is where the face goes, w the portrait's width (h is not used: it is twice as high); window = {x0, y0, x1, y1} is
   the part of the picture it is drawn in (by default the portrait's own rectangle) and fade = {x, y, r0, r1} fades it
   out from that point between the two radii (a soft round cut). */
static int l_hud_portrait(lua_State *L) {
    int side = (int)luaL_checkinteger(L, 1);
    const char *band;
    ModsCmd *c;

    if (side < 1 || side > 2 || (c = hud_cmd(MODS_CMD_PORTRAIT)) == NULL) {
        return 0;
    }
    c->i0 = side - 1;
    c->i1 = (int)opt_num(L, 6, "member", 0) - 1;
    band = opt_str(L, 6, "band", "colour");
    c->i2 = band[0] == 'g' ? 1 : band[0] == 'w' || band[0] == 's' ? 2 : 0;
    c->f[0] = num(L, 2); c->f[1] = num(L, 3); c->f[2] = num(L, 4); c->f[3] = num(L, 5);
    c->f[4] = opt_num(L, 6, "u0", 0); c->f[5] = opt_num(L, 6, "v0", 0);
    c->f[6] = opt_num(L, 6, "u1", 1); c->f[7] = opt_num(L, 6, "v1", 1);
    if (opt_num(L, 6, "head", 0) > 0) {
        c->flags |= MODS_F_HEAD;
        c->f[4] = opt_num(L, 6, "head", 1);
    }
    c->color = opt_col(L, 6, "tint", 0xFFFFFFFFu);
    c->flags |= opt_bool(L, 6, "flip") ? MODS_F_FLIP : 0;
    if (opt_bool(L, 6, "face")) {
        static const char *const wk[] = {"x0", "y0", "x1", "y1"}, *const fk[] = {"x", "y", "r0", "r1"};
        int j;
        c->flags = (unsigned char)((c->flags & ~MODS_F_HEAD) | MODS_F_FACE);
        c->f[4] = c->f[0] - c->f[2]; /* (the window by default: a portrait's width all round the face) */
        c->f[5] = c->f[1] - c->f[2];
        c->f[6] = c->f[0] + c->f[2];
        c->f[7] = c->f[1] + c->f[2] * 2.0f;
        c->f[8] = c->f[9] = c->f[10] = c->f[11] = 0.0f;
        lua_getfield(L, 6, "window");
        for (j = 0; j < 4 && lua_istable(L, -1); j++) {
            c->f[4 + j] = opt_num(L, lua_gettop(L), wk[j], c->f[4 + j]);
        }
        lua_pop(L, 1);
        lua_getfield(L, 6, "fade");
        for (j = 0; j < 4 && lua_istable(L, -1); j++) {
            c->f[8 + j] = opt_num(L, lua_gettop(L), fk[j], 0.0);
        }
        lua_pop(L, 1);
    }
    return 0;
}

static int l_hud_clip(lua_State *L) {
    ModsCmd *c = hud_cmd(MODS_CMD_CLIP);
    if (c != NULL) {
        c->f[0] = num(L, 1); c->f[1] = num(L, 2); c->f[2] = num(L, 3); c->f[3] = num(L, 4);
    }
    return 0;
}

static int l_hud_unclip(lua_State *L) {
    (void)L;
    hud_cmd(MODS_CMD_UNCLIP);
    return 0;
}

/* hud.hide_game(...): leave selected native HUD scopes out of the picture this blank. Asked every blank. */
static int l_hud_hide_game(lua_State *L) {
    int n = lua_gettop(L), k;
    for (k = 1; k <= n; k++) {
        const char *s = luaL_checkstring(L, k);
        sHideBuild |= strcmp(s, "gauges") == 0 ? 1 : strcmp(s, "timer") == 0 ? 2 : strcmp(s, "combo") == 0 ? 4 : strcmp(s, "team") == 0 ? 8 : strcmp(s, "prompt") == 0 ? 16 : strcmp(s, "notice") == 0 ? 32 : strcmp(s, "caption") == 0 ? 64 : strcmp(s, "skill_panel") == 0 ? 128 : strcmp(s, "technique") == 0 ? 256 : strcmp(s, "all") == 0 ? 511 : 0;
    }
    return 0;
}

/* bt3.environment publishes a local screen-space environment snapshot. */
static float environment_number(lua_State *L, int table, const char *key, float fallback) {
    float value;
    lua_getfield(L, table, key);
    if (lua_isnil(L, -1)) { lua_pop(L, 1); return fallback; }
    value = (float)luaL_checknumber(L, -1);
    lua_pop(L, 1);
    if (!isfinite(value)) luaL_error(L, "bt3.environment: %s must be finite", key);
    return value;
}
static void environment_rgb(lua_State *L, int table, const char *key, float out[3]) {
    static const char *const names[] = {"r", "g", "b"};
    int i;
    lua_getfield(L, table, key);
    if (lua_isnil(L, -1)) { lua_pop(L, 1); return; }
    luaL_checktype(L, -1, LUA_TTABLE);
    for (i = 0; i < 3; i++) out[i] = environment_number(L, lua_gettop(L), names[i], out[i]);
    lua_pop(L, 1);
}
static void environment_vec3(lua_State *L, int table, const char *key, float out[3]) {
    static const char *const names[] = {"x", "y", "z"};
    int i;
    lua_getfield(L, table, key);
    if (lua_isnil(L, -1)) { lua_pop(L, 1); return; }
    luaL_checktype(L, -1, LUA_TTABLE);
    for (i = 0; i < 3; i++) out[i] = environment_number(L, lua_gettop(L), names[i], out[i]);
    lua_pop(L, 1);
}
static void environment_vec2(lua_State *L, int table, const char *key, float out[2]) {
    static const char *const names[] = {"x", "y"};
    int i;
    lua_getfield(L, table, key);
    if (lua_isnil(L, -1)) { lua_pop(L, 1); return; }
    luaL_checktype(L, -1, LUA_TTABLE);
    for (i = 0; i < 2; i++) out[i] = environment_number(L, lua_gettop(L), names[i], out[i]);
    lua_pop(L, 1);
}
static int l_environment(lua_State *L) {
    PortEnvironmentState state;
    int table = lua_absindex(L, 1);
    const char *weather;
    luaL_checktype(L, table, LUA_TTABLE);
    PortEnvironment_Read(&state);
    state.enabled = 1;
    state.time_hours = environment_number(L, table, "time", state.time_hours);
    environment_rgb(L, table, "ambient", state.ambient);
    environment_rgb(L, table, "sun_color", state.sun_color);
    environment_vec3(L, table, "sun_direction", state.sun_direction);
    environment_vec2(L, table, "wind", state.wind);
    state.weather_intensity = environment_number(L, table, "intensity", state.weather_intensity);
    state.ripple_rate = environment_number(L, table, "ripple_rate", state.ripple_rate);
    lua_getfield(L, table, "enabled");
    if (!lua_isnil(L, -1)) { luaL_checktype(L, -1, LUA_TBOOLEAN); state.enabled = lua_toboolean(L, -1); }
    lua_pop(L, 1);
    lua_getfield(L, table, "native_rain_control");
    if (!lua_isnil(L, -1)) { luaL_checktype(L, -1, LUA_TBOOLEAN); state.native_rain_control = lua_toboolean(L, -1); }
    lua_pop(L, 1);
    lua_getfield(L, table, "native_rain_enabled");
    if (!lua_isnil(L, -1)) { luaL_checktype(L, -1, LUA_TBOOLEAN); state.native_rain_enabled = lua_toboolean(L, -1); }
    lua_pop(L, 1);
    state.native_rain_intensity = environment_number(L, table, "native_rain_intensity",
        state.native_rain_enabled ? 1.0f : 0.0f);
    lua_getfield(L, table, "fog");
    if (!lua_isnil(L, -1)) {
        int fog = lua_absindex(L, -1);
        luaL_checktype(L, fog, LUA_TTABLE);
        environment_rgb(L, fog, "color", state.fog_color);
        state.fog_start = environment_number(L, fog, "start", state.fog_start);
        state.fog_end = environment_number(L, fog, "finish", state.fog_end);
        state.fog_density = environment_number(L, fog, "density", state.fog_density);
    }
    lua_pop(L, 1);
    lua_getfield(L, table, "weather");
    if (!lua_isnil(L, -1)) {
        weather = luaL_checkstring(L, -1);
        if (strcmp(weather, "clear") == 0) state.weather = PORT_ENV_WEATHER_CLEAR;
        else if (strcmp(weather, "cloudy") == 0) state.weather = PORT_ENV_WEATHER_CLOUDY;
        else if (strcmp(weather, "rain") == 0) state.weather = PORT_ENV_WEATHER_RAIN;
        else if (strcmp(weather, "storm") == 0) state.weather = PORT_ENV_WEATHER_STORM;
        else if (strcmp(weather, "snow") == 0) state.weather = PORT_ENV_WEATHER_SNOW;
        else { lua_pop(L, 1); return luaL_error(L, "bt3.environment: unknown weather value"); }
    }
    lua_pop(L, 1);
    if (Port_NetSession() || Port_NetActive()) state.enabled = 0;
    lua_pushboolean(L, PortEnvironment_Set(&state));
    return 1;
}

/* bt3.look{shading = 0..100, rim = 0..100, rim_color = 0xRRGGBBAA, vivid, ambient, energy, energy_light}: how the
   renderer draws the fight's picture this blank (mods.h ModsLook). Asked again every blank, like the shapes: a mod
   switched off or stopped leaves the picture as the game draws it. Fields left out are not changed; with several
   mods each one is the strongest asked for. Only the picture changes, never the fight. */
static int l_look(lua_State *L) {
    static const char *const keys[] = {"shading", "rim", "vivid", "ambient", "energy", "energy_light"};
    int *const out[] = {&sLookBuild.shading, &sLookBuild.rim, &sLookBuild.vivid, &sLookBuild.ambient,
                        &sLookBuild.energy, &sLookBuild.energy_light};
    int k;

    luaL_checktype(L, 1, LUA_TTABLE);
    for (k = 0; k < 6; k++) {
        lua_getfield(L, 1, keys[k]);
        if (!lua_isnil(L, -1)) {
            lua_Number v = luaL_checknumber(L, -1);
            int n = !(v > 0) ? 0 : v > 100 ? 100 : (int)(v + 0.5); /* (NaN: 0) */
            if (n > *out[k]) {
                *out[k] = n;
            }
        }
        lua_pop(L, 1);
    }
    lua_getfield(L, 1, "rim_color");
    if (!lua_isnil(L, -1)) {
        sLookBuild.rim_color = (unsigned)luaL_checkinteger(L, -1);
    }
    lua_pop(L, 1);
    return 0;
}

static float hud_width(void) {
    int w = gUiPresentW, h = gUiPresentH;
    return w > 0 && h > 0 ? MODS_HUD_H * (float)w / (float)h : MODS_HUD_H * 4.0f / 3.0f;
}

static void push_hud(lua_State *L) {
    static const luaL_Reg fns[] = {{"rect", l_hud_rect}, {"fill", l_hud_fill}, {"line", l_hud_line}, {"circle", l_hud_circle},
                                   {"disc", l_hud_disc}, {"gradient", l_hud_gradient}, {"poly", l_hud_poly},
                                   {"path", l_hud_path}, {"text", l_hud_text}, {"image", l_hud_image},
                                   {"portrait", l_hud_portrait}, {"clip", l_hud_clip}, {"unclip", l_hud_unclip},
                                   {"band", l_hud_band}, {"glow", l_hud_glow},
                                   {"hide_game", l_hud_hide_game}, {NULL, NULL}};
    lua_getfield(L, LUA_REGISTRYINDEX, "bt3_hud");
    if (lua_isnil(L, -1)) {
        lua_pop(L, 1);
        luaL_newlib(L, fns);
        lua_pushvalue(L, -1);
        lua_setfield(L, LUA_REGISTRYINDEX, "bt3_hud");
    }
    lua_pushnumber(L, hud_width());
    lua_setfield(L, -2, "w");
    lua_pushnumber(L, MODS_HUD_H);
    lua_setfield(L, -2, "h");
}

int Mods_HudRead(ModsHud *out) {
    unsigned a, b;
    int tries, n;

    for (tries = 0; tries < 64; tries++) {
        a = __atomic_load_n(&sHudSeq, __ATOMIC_ACQUIRE);
        if (a & 1) {
            continue;
        }
        out->w = sHud.w;
        n = sHud.count;
        out->chars = sHud.chars;
        out->points = sHud.points;
        out->colours = sHud.colours;
        if (n < 0 || n > MODS_HUD_CMDS || out->chars > MODS_HUD_CHARS || out->points > MODS_HUD_POINTS || out->colours > MODS_HUD_POINTS) {
            continue;
        }
        out->count = n;
        memcpy(out->cmd, sHud.cmd, (size_t)n * sizeof(ModsCmd));
        memcpy(out->text, sHud.text, out->chars);
        memcpy(out->pts, sHud.pts, (size_t)out->points * 2 * sizeof(float));
        memcpy(out->cols, sHud.cols, (size_t)out->colours * sizeof(unsigned));
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        b = __atomic_load_n(&sHudSeq, __ATOMIC_ACQUIRE);
        if (a == b) {
            return n > 0;
        }
    }
    return 0;
}

int Mods_HudActive(void) {
    return __atomic_load_n(&sHud.count, __ATOMIC_ACQUIRE) > 0;
}

static void hud_publish(void) {
    __atomic_add_fetch(&sHudSeq, 1, __ATOMIC_ACQ_REL);
    sHud.w = sBuild.w;
    sHud.count = sBuild.count;
    sHud.chars = sBuild.chars;
    sHud.points = sBuild.points;
    sHud.colours = sBuild.colours;
    memcpy(sHud.cmd, sBuild.cmd, (size_t)sBuild.count * sizeof(ModsCmd));
    memcpy(sHud.text, sBuild.text, sBuild.chars);
    memcpy(sHud.pts, sBuild.pts, (size_t)sBuild.points * 2 * sizeof(float));
    memcpy(sHud.cols, sBuild.cols, (size_t)sBuild.colours * sizeof(unsigned));
    __atomic_add_fetch(&sHudSeq, 1, __ATOMIC_ACQ_REL);
    sHide = sHideBuild;
    sLook = sLookBuild;
}

static void hud_begin(void) {
    sBuild.count = 0;
    sBuild.chars = 0;
    sBuild.points = 0;
    sBuild.colours = 0;
    sBuild.w = hud_width();
    sHideBuild = 0;
    sLookBuild = kLookNone;
}

/* ------------------------------------------------------------------------------------------------ the game table */

static void set_num(lua_State *L, const char *k, double v) { lua_pushnumber(L, v); lua_setfield(L, -2, k); }
static void set_int(lua_State *L, const char *k, long long v) { lua_pushinteger(L, (lua_Integer)v); lua_setfield(L, -2, k); }
static void set_bool(lua_State *L, const char *k, int v) { lua_pushboolean(L, v); lua_setfield(L, -2, k); }

static void set_vec(lua_State *L, const char *k, const float *v) {
    lua_createtable(L, 0, 3);
    set_num(L, "x", v[0]);
    set_num(L, "y", v[1]);
    set_num(L, "z", v[2]);
    lua_setfield(L, -2, k);
}

/* The fighters table, with everything a side has (the heavy part of the game table: about a hundred fields a side).
   Built only when a script reads game.fighters (see game_index), from the copy of that blank's state. */
static void push_fighters(lua_State *L, const FpState *fp, const ModsGame *g) {
    int side, k;

    lua_createtable(L, 2, 0);
    for (side = 0; side < 2 && fp->battle && g->battle; side++) {
        const FpSide *s = &fp->side[side];
        const ModsFighter *f = &g->f[side];
        lua_createtable(L, 0, 24);
        set_int(L, "side", side + 1);
        set_int(L, "active", s->active + 1);
        set_int(L, "count", s->count);
        set_int(L, "switch_gauge", s->switchGauge); /* native member-switch charge: 0..100000 */
        if (s->next >= 0) {
            set_int(L, "next", s->next + 1);
        }
        if (s->active >= 0 && s->active < FP_MEMBERS) {
            set_int(L, "chara", s->m[s->active].chara);
            set_int(L, "costume", s->m[s->active].costume);
            set_int(L, "hp", s->m[s->active].hp);
            set_int(L, "hp_max", s->m[s->active].hpMax);
        }
        set_int(L, "ki", s->ki);
        set_int(L, "ki_max", s->kiMax);
        set_int(L, "blast", s->blast);
        set_int(L, "blast_max", s->blastMax);
        set_int(L, "max_power", s->maxPower);
        set_bool(L, "powered_up", s->poweredUp);
        set_int(L, "combo_hits", s->comboHits);
        set_int(L, "combo_damage", s->comboDamage);
        set_int(L, "hud_hits", s->hudHits);
        set_int(L, "hud_damage", s->hudDamage);
        set_int(L, "hit_seq", s->hitSeq);
        set_int(L, "message", s->msg);
        set_int(L, "message_seq", s->msgSeq);
        set_int(L, "action_id", s->action);
        set_int(L, "technique_id", s->techniqueId);
        set_int(L, "technique_slot", s->techniqueSlot);
        set_int(L, "technique_seq", s->techniqueSeq);
        set_int(L, "move_id", s->moveId);
        set_int(L, "move_slot", s->moveSlot);
        set_int(L, "move_kind", s->moveKind);
        set_int(L, "move_seq", s->moveSeq);
        lua_pushstring(L, s->formName);
        lua_setfield(L, -2, "form_name");
        set_bool(L, "charging", s->action == 0x37);   /* (ki charge: action 0x37) */
        set_bool(L, "charge_held", s->chargeHeld);    /* (the charge button held) */
        set_bool(L, "cpu", s->cpu);                   /* (played by the computer) */
        {   /* the moves: 1, 2 the skills (Blast 1), 3, 4 the techniques (Blast 2), 5 the ultimate; buttons with the
               charge button held (src/battle/btl_input.c, inputs 113, 114, 108..110) */
            static const char *const kind[FP_MOVES] = {"skill", "skill", "special", "special", "ultimate"};
            static const char *const button[FP_MOVES] = {"circle", "circle", "triangle", "triangle", "triangle"};
            static const char *const dir[FP_MOVES] = {"", "up", "", "up", "down"};
            lua_createtable(L, FP_MOVES, 0);
            for (k = 0; k < FP_MOVES; k++) {
                const FpMove *mv = &s->moves[k];
                lua_createtable(L, 0, 6);
                lua_pushstring(L, mv->name);
                lua_setfield(L, -2, "name");
                lua_pushstring(L, kind[k]);
                lua_setfield(L, -2, "kind");
                lua_pushstring(L, button[k]);
                lua_setfield(L, -2, "button");
                lua_pushstring(L, dir[k]);
                lua_setfield(L, -2, "direction");
                set_int(L, "cost", mv->cost); /* (skills: 100000 a stock; techniques: 20000 a ki bar) */
                set_int(L, "id", mv->id);
                set_bool(L, "usable", mv->name[0] != '\0' && (k < 2 ? s->blast >= mv->cost : s->ki >= mv->cost));
                lua_rawseti(L, -2, k + 1);
            }
            lua_setfield(L, -2, "moves");
        }
        lua_createtable(L, 0, 4); /* status: -1 lowered, 1 raised, 0 as it was */
        {
            static const char *const names[] = {"attack", "speed", "defence", "ki"};
            for (k = 0; k < 4; k++) {
                set_int(L, names[k], (s->statMask >> k & 1) ? ((s->statUp >> k & 1) ? 1 : -1) : 0);
            }
        }
        lua_setfield(L, -2, "status");
        set_vec(L, "pos", f->pos);
        set_num(L, "yaw", f->yaw);
        set_num(L, "height", f->height);
        lua_createtable(L, s->count, 0);
        for (k = 0; k < s->count && k < FP_MEMBERS; k++) {
            lua_createtable(L, 0, 5);
            set_bool(L, "present", s->m[k].present);
            set_int(L, "chara", s->m[k].chara);
            set_int(L, "costume", s->m[k].costume);
            set_int(L, "hp", s->m[k].hp);
            set_int(L, "hp_max", s->m[k].hpMax);
            lua_rawseti(L, -2, k + 1);
        }
        lua_setfield(L, -2, "members");
        lua_rawseti(L, -2, side + 1);
    }
}

typedef struct GameSnap { FpState fp; ModsGame g; } GameSnap;
static GameSnap sSnap[MODS_MAX];

/* game.fighters on first use: built, kept in the table (the next reads do not come here). */
static int game_index(lua_State *L) {
    Mod *m;
    const char *k = lua_type(L, 2) == LUA_TSTRING ? lua_tostring(L, 2) : NULL;

    if (k == NULL || strcmp(k, "fighters") != 0) {
        return 0;
    }
    lua_getallocf(L, (void **)&m);
    push_fighters(L, &sSnap[m - sMod].fp, &sSnap[m - sMod].g);
    lua_pushvalue(L, -1);
    lua_setfield(L, 1, "fighters"); /* (the table has no metatable write guard: a plain set) */
    return 1;
}

static void push_game(lua_State *L, const FpState *fp, const ModsGame *g) {
    int side, k;

    lua_createtable(L, 0, 9);
    set_int(L, "frame", gPortVBlanks);
    {   /* seconds since start, on the host's clock: for animations (game.frame counts the game's blanks) */
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        set_num(L, "time", (double)ts.tv_sec + ts.tv_nsec / 1e9);
    }
    set_bool(L, "battle", fp->battle && g->battle);
    if (fp->battle && g->battle) set_int(L, "stage", g->stage);
    set_bool(L, "battle_panels", fp->battle);
    set_bool(L, "battle_fighters", g->battle);
    set_bool(L, "hud_shown", fp->gauges);
    set_bool(L, "online", Port_NetSession() || Port_NetActive());
    if (Port_NetSession() || Port_NetActive()) { /* the side this copy plays (1 the host, 2 the one who joined) */
        extern int Port_NetMe(void);
        set_int(L, "me", Port_NetMe() + 1);
    }
    set_bool(L, "split", g->split);
    set_bool(L, "swapped", Port_HudSwap());
    if (fp->battle && fp->timerSet) {
        lua_createtable(L, 0, 2);
        set_int(L, "value", fp->timer);
        set_bool(L, "clock", fp->timerClock);
        lua_setfield(L, -2, "timer");
    }
    {   /* fighters: built when read (game_index); the state of this blank is kept for it */
        Mod *m;
        lua_getallocf(L, (void **)&m);
        sSnap[m - sMod].fp = *fp;
        sSnap[m - sMod].g = *g;
        if (luaL_newmetatable(L, "bt3.game")) {
            lua_pushcfunction(L, game_index);
            lua_setfield(L, -2, "__index");
        }
        lua_setmetatable(L, -2);
    }
}

/* ------------------------------------------------------------------------------------------------ loading */

static char *read_file(const char *path, long *size) {
    FILE *fp = fopen(path, "rb");
    char *text = NULL;

    if (fp == NULL) {
        return NULL;
    }
    fseek(fp, 0, SEEK_END);
    *size = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (*size >= 0 && *size <= MOD_FILE_MAX && (text = (char *)malloc((size_t)*size + 1)) != NULL) {
        *size = (long)fread(text, 1, (size_t)*size, fp);
        text[*size] = '\0';
    }
    fclose(fp);
    return text;
}

static void copy_field(lua_State *L, int t, const char *k, char *out, size_t size) {
    lua_getfield(L, t, k);
    if (lua_type(L, -1) == LUA_TSTRING || lua_type(L, -1) == LUA_TNUMBER) {
        snprintf(out, size, "%s", lua_tostring(L, -1));
    }
    lua_pop(L, 1);
}

static double num_field(lua_State *L, int t, const char *k, double def) {
    double v = def;
    lua_getfield(L, t, k);
    if (lua_type(L, -1) == LUA_TNUMBER) {
        v = lua_tonumber(L, -1);
    } else if (lua_type(L, -1) == LUA_TBOOLEAN) {
        v = lua_toboolean(L, -1);
    }
    lua_pop(L, 1);
    return v;
}

/* The settings list of the table at index t into the mod's info. */
static void read_settings(int i, lua_State *L, int t) {
    ModsInfo *in = &sInfo[i];
    int n, k, c;

    lua_getfield(L, t, "settings");
    if (!lua_istable(L, -1)) {
        lua_pop(L, 1);
        return;
    }
    n = (int)lua_rawlen(L, -1);
    for (k = 1; k <= n && in->settings < MODS_SETTINGS; k++) {
        ModsSetting *s = &in->set[in->settings];
        char type[16] = "slider";
        int e;

        lua_rawgeti(L, -1, k);
        e = lua_gettop(L);
        if (!lua_istable(L, e)) {
            lua_pop(L, 1);
            continue;
        }
        memset(s, 0, sizeof(*s));
        copy_field(L, e, "id", s->id, sizeof(s->id));
        copy_field(L, e, "label", s->label, sizeof(s->label));
        copy_field(L, e, "tip", s->tip, sizeof(s->tip));
        copy_field(L, e, "type", type, sizeof(type));
        if (s->id[0] == '\0' || find_setting(i, s->id) != NULL) {
            say(i, "setting %d has no id, or the id of another", k);
            lua_pop(L, 1);
            continue;
        }
        if (s->label[0] == '\0') {
            snprintf(s->label, sizeof(s->label), "%s", s->id);
        }
        s->kind = strcmp(type, "toggle") == 0 ? MODS_SET_TOGGLE : strcmp(type, "choice") == 0 ? MODS_SET_CHOICE : MODS_SET_SLIDER;
        if (s->kind == MODS_SET_CHOICE) {
            lua_getfield(L, e, "choices");
            c = lua_istable(L, -1) ? (int)lua_rawlen(L, -1) : 0;
            for (s->choices = 0; s->choices < c && s->choices < 8; s->choices++) {
                lua_rawgeti(L, -1, s->choices + 1);
                snprintf(s->choice[s->choices], sizeof(s->choice[0]), "%s", lua_isstring(L, -1) ? lua_tostring(L, -1) : "?");
                lua_pop(L, 1);
            }
            lua_pop(L, 1);
            if (s->choices == 0) {
                snprintf(s->choice[0], sizeof(s->choice[0]), "-");
                s->choices = 1;
            }
            s->min = 0;
            s->max = s->choices - 1;
            s->step = 1;
            s->def = num_field(L, e, "default", 1) - 1;
        } else if (s->kind == MODS_SET_TOGGLE) {
            s->min = 0;
            s->max = 1;
            s->step = 1;
            s->def = num_field(L, e, "default", 0) != 0;
        } else {
            s->min = num_field(L, e, "min", 0);
            s->max = num_field(L, e, "max", 100);
            s->step = num_field(L, e, "step", 0);
            if (s->max < s->min) {
                s->max = s->min;
            }
            s->def = num_field(L, e, "default", s->min);
        }
        s->def = s->def < s->min ? s->min : s->def > s->max ? s->max : s->def;
        s->value = s->def;
        in->settings++;
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
}

/* The player's choices (bt3_mods.txt) for the mods just loaded. */
static void settings_load(void) {
    const char *path = settings_path();
    FILE *fp = path != NULL ? fopen(path, "r") : NULL;
    char line[256], key[160];
    double v;
    int i;

    while (fp != NULL && fgets(line, sizeof(line), fp) != NULL) {
        char *dot;
        if (sscanf(line, " %159[^=\n]=%lf", key, &v) != 2) {
            continue;
        }
        dot = strchr(key, '.');
        if (dot != NULL) {
            *dot++ = '\0';
        }
        for (i = 0; i < sCount; i++) {
            if (strcmp(sInfo[i].folder, key) != 0) {
                continue;
            }
            if (dot == NULL) {
                sInfo[i].enabled = v != 0.0;
            } else {
                ModsSetting *s = find_setting(i, dot);
                if (s != NULL) {
                    s->value = v < s->min ? s->min : v > s->max ? s->max : v;
                }
            }
        }
    }
    if (fp != NULL) {
        fclose(fp);
    }
}

/* Writes the choices: those of the mods loaded, and the lines of other mods kept as they were. */
static void settings_save(void) {
    const char *path = settings_path();
    FILE *fp;
    char *old = NULL, *line, *next, key[160];
    long size = 0;
    int i, k;

    if (path == NULL) {
        return;
    }
    old = read_file(path, &size);
    fp = fopen(path, "w");
    if (fp == NULL) {
        free(old);
        return;
    }
    for (line = old; line != NULL && *line != '\0'; line = next) {
        int ours = 0;
        next = strchr(line, '\n');
        if (next != NULL) {
            *next++ = '\0';
        }
        if (sscanf(line, " %159[^=.\n]", key) == 1) {
            for (i = 0; i < sCount; i++) {
                ours |= strcmp(sInfo[i].folder, key) == 0;
            }
        }
        if (!ours && line[0] != '\0') {
            fprintf(fp, "%s\n", line);
        }
    }
    free(old);
    Mods_Lock();
    say(-1, "settings saved to %s", path);
    for (i = 0; i < sCount; i++) {
        fprintf(fp, "%s=%d\n", sInfo[i].folder, sInfo[i].enabled);
        for (k = 0; k < sInfo[i].settings; k++) {
            fprintf(fp, "%s.%s=%.6g\n", sInfo[i].folder, sInfo[i].set[k].id, sInfo[i].set[k].value);
        }
    }
    Mods_Unlock();
    fclose(fp);
}

static void open_libs(lua_State *L, int i) {
    static const char *const drop[] = {"dofile", "loadfile", "load", NULL};
    int k;

    luaL_requiref(L, LUA_GNAME, luaopen_base, 1);
    luaL_requiref(L, LUA_COLIBNAME, luaopen_coroutine, 1);
    luaL_requiref(L, LUA_TABLIBNAME, luaopen_table, 1);
    luaL_requiref(L, LUA_STRLIBNAME, luaopen_string, 1);
    luaL_requiref(L, LUA_MATHLIBNAME, luaopen_math, 1);
    luaL_requiref(L, LUA_UTF8LIBNAME, luaopen_utf8, 1);
    lua_settop(L, 0);
    for (k = 0; drop[k] != NULL; k++) { /* (no other files, and no compiled chunks: those can break the interpreter) */
        lua_pushnil(L);
        lua_setglobal(L, drop[k]);
    }
    lua_getglobal(L, LUA_STRLIBNAME);
    lua_pushnil(L);
    lua_setfield(L, -2, "dump");
    lua_pop(L, 1);
    lua_pushcfunction(L, l_print);
    lua_setglobal(L, "print");
    lua_pushinteger(L, i);
    lua_pushcclosure(L, l_require, 1);
    lua_setglobal(L, "require");
    lua_newtable(L);
    lua_setfield(L, LUA_REGISTRYINDEX, "bt3_modules");

    lua_createtable(L, 0, 6);
    set_int(L, "api", 1);
    lua_pushstring(L, sInfo[i].folder);
    lua_setfield(L, -2, "folder");
    lua_pushinteger(L, i);
    lua_pushcclosure(L, l_setting, 1);
    lua_setfield(L, -2, "setting");
    lua_pushcfunction(L, l_split_screen);
    lua_setfield(L, -2, "split_screen");
    lua_pushcfunction(L, l_portrait);
    lua_setfield(L, -2, "portrait");
    lua_pushcfunction(L, l_rgba);
    lua_setfield(L, -2, "rgba");
    lua_pushinteger(L, i);
    lua_pushcclosure(L, l_image, 1);
    lua_setfield(L, -2, "image");
    lua_pushcfunction(L, l_label);
    lua_setfield(L, -2, "label");
    lua_pushcfunction(L, l_locale);
    lua_setfield(L, -2, "locale");
    lua_pushcfunction(L, l_print);
    lua_setfield(L, -2, "log");
    lua_pushinteger(L, i);
    lua_pushcclosure(L, l_audio, 1);
    lua_setfield(L, -2, "audio");
    lua_pushinteger(L, i);
    lua_pushcclosure(L, l_audio_stop, 1);
    lua_setfield(L, -2, "audio_stop");
    lua_pushcfunction(L, l_look);
    lua_setfield(L, -2, "look");
    lua_pushcfunction(L, l_environment);
    lua_setfield(L, -2, "environment");
    {
        lua_createtable(L, 0, 5);
        lua_pushinteger(L, i);
        lua_pushcclosure(L, l_input_bind, 1);
        lua_setfield(L, -2, "bind");
        lua_pushinteger(L, i);
        lua_pushcclosure(L, l_input_unbind, 1);
        lua_setfield(L, -2, "unbind");
        lua_pushinteger(L, i);
        lua_pushcclosure(L, l_input_bind_action, 1);
        lua_setfield(L, -2, "bind_action");
        lua_pushinteger(L, i);
        lua_pushcclosure(L, l_input_unbind_action, 1);
        lua_setfield(L, -2, "unbind_action");
        lua_pushinteger(L, i);
        lua_pushcclosure(L, l_input_clear, 1);
        lua_setfield(L, -2, "clear");
        lua_pushinteger(L, i); lua_pushcclosure(L, l_touch_input_set, 1); lua_setfield(L, -2, "set");
        lua_pushinteger(L, i); lua_pushcclosure(L, l_touch_input_axis, 1); lua_setfield(L, -2, "axis");
        lua_setfield(L, -2, "input");
    }
    {
        lua_createtable(L, 0, 3);
        lua_pushinteger(L, i); lua_pushcclosure(L, l_touch_create, 1); lua_setfield(L, -2, "create");
        lua_pushinteger(L, i); lua_pushcclosure(L, l_touch_remove, 1); lua_setfield(L, -2, "remove");
        lua_pushinteger(L, i); lua_pushcclosure(L, l_touch_clear, 1); lua_setfield(L, -2, "clear");
        lua_setfield(L, -2, "touch");
    }
    lua_setglobal(L, "bt3");
}

static int has_fn(lua_State *L, int t, const char *k) {
    int r;
    lua_getfield(L, t, k);
    r = lua_isfunction(L, -1);
    lua_pop(L, 1);
    return r;
}

/* Loads the script of mods/<folder> into the next slot. 1 = the slot is used (a mod, running or stopped). */
static int load_one(const char *folder) {
    int i = sCount;
    Mod *m = &sMod[i];
    ModsInfo *in = &sInfo[i];
    char path[512];
    long size = 0;
    char *text;
    int r, t;

    memset(m, 0, sizeof(*m));
    memset(in, 0, sizeof(*in));
    memset(sInputBinding[i], 0, sizeof(sInputBinding[i]));
    memset(sNativeInputBinding[i], 0, sizeof(sNativeInputBinding[i]));
    snprintf(in->folder, sizeof(in->folder), "%s", folder);
    snprintf(in->name, sizeof(in->name), "%s", folder);
    in->enabled = 0; /* (off until the player switches it on in F1 > Mods: a mod dropped in the folder does nothing by itself) */
    snprintf(path, sizeof(path), "%s/%s/mod.lua", Mods_Folder(), folder);
    text = read_file(path, &size);
    if (text == NULL) {
        return 0; /* (a folder without a script: not a script mod) */
    }
    m->table = m->game = LUA_NOREF;
    m->L = lua_newstate(mod_alloc, m);
    if (m->L == NULL) {
        free(text);
        fail(i, "no memory for its Lua");
        return 1;
    }
    open_libs(m->L, i);
    lua_sethook(m->L, count_hook, LUA_MASKCOUNT, HOOK_STEP);
    lua_pushfstring(m->L, "@%s/mod.lua", folder);
    r = luaL_loadbufferx(m->L, text, (size_t)size, lua_tostring(m->L, -1), "t");
    free(text);
    lua_remove(m->L, -2);
    if (r != LUA_OK) {
        fail(i, lua_tostring(m->L, -1));
        lua_settop(m->L, 0);
        return 1;
    }
    m->steps = 0;
    m->budget = BUDGET_LOAD;
    sCurrent = i;
    r = lua_pcall(m->L, 0, 1, 0);
    sCurrent = -1;
    if (r != LUA_OK) {
        fail(i, lua_tostring(m->L, -1));
        lua_settop(m->L, 0);
        return 1;
    }
    if (!lua_istable(m->L, -1)) {
        fail(i, "mod.lua must end with `return { ... }` (the mod's table)");
        lua_settop(m->L, 0);
        return 1;
    }
    t = lua_gettop(m->L);
    copy_field(m->L, t, "name", in->name, sizeof(in->name));
    copy_field(m->L, t, "version", in->version, sizeof(in->version));
    copy_field(m->L, t, "author", in->author, sizeof(in->author));
    copy_field(m->L, t, "description", in->about, sizeof(in->about));
    read_settings(i, m->L, t);
    in->hooks = (has_fn(m->L, t, "on_frame") ? MODS_HOOK_FRAME : 0) | (has_fn(m->L, t, "on_hud") ? MODS_HOOK_HUD : 0) |
                (has_fn(m->L, t, "on_camera") ? MODS_HOOK_CAMERA : 0);
    m->table = luaL_ref(m->L, LUA_REGISTRYINDEX);
    lua_settop(m->L, 0);
    say(i, "loaded:%s%s%s", in->hooks & MODS_HOOK_FRAME ? " on_frame" : "", in->hooks & MODS_HOOK_HUD ? " on_hud" : "",
        in->hooks & MODS_HOOK_CAMERA ? " on_camera" : "");
    return 1;
}

static int by_name(const void *a, const void *b) {
    return strcmp((const char *)a, (const char *)b);
}

static void unload_all(void) {
    int i;

    for (i = 0; i < sCount; i++) {
        audio_stop_all(i);
        touch_release_owner(i);
        touch_remove_owner_zones(i);
        if (sMod[i].L != NULL) {
            lua_close(sMod[i].L);
        }
    }
    memset(sMod, 0, sizeof(sMod));
    memset(sInputBinding, 0, sizeof(sInputBinding));
    memset(sNativeInputBinding, 0, sizeof(sNativeInputBinding));
    sCount = 0;
}

static void load_all(void) {
    static char names[MODS_MAX][64];
    DIR *d;
    struct dirent *e;
    int n = 0, i;

    Mods_Lock();
    unload_all();
    sImgCount = 0; /* (the render thread lets its pictures go: Mods_ImageGen) */
    sImgGen++;
    d = opendir(Mods_Folder());
    while (d != NULL && (e = readdir(d)) != NULL && n < MODS_MAX) {
        if (e->d_name[0] == '.' || strlen(e->d_name) >= sizeof(names[0])) {
            continue;
        }
        /* Extra is a category, not a script itself: load its child modules as Extra/<folder>. */
        if (strcmp(e->d_name, "Extra") == 0) {
            char extra_path[512];
            DIR *extra;
            struct dirent *child;
            if (snprintf(extra_path, sizeof(extra_path), "%s/Extra", Mods_Folder()) >= (int)sizeof(extra_path)) {
                continue;
            }
            extra = opendir(extra_path);
            while (extra != NULL && (child = readdir(extra)) != NULL && n < MODS_MAX) {
                if (child->d_name[0] == '.' ||
                    strlen(child->d_name) + sizeof("Extra/") > sizeof(names[0])) {
                    continue;
                }
                snprintf(names[n++], sizeof(names[0]), "Extra/%s", child->d_name);
            }
            if (extra != NULL) closedir(extra);
            continue;
        }
        snprintf(names[n++], sizeof(names[0]), "%s", e->d_name);
    }
    if (d != NULL) {
        closedir(d);
    }
    qsort(names, (size_t)n, sizeof(names[0]), by_name); /* (the same order on every machine) */
    Mods_Unlock();
    for (i = 0; i < n; i++) { /* (the lock is not held while a script runs: the window would wait for it; it sees
                                    a mod once it is loaded) */
        if (load_one(names[i])) {
            Mods_Lock();
            sCount++;
            Mods_Unlock();
        }
    }
    Mods_Lock();
    settings_load();
    Mods_Unlock();
    sLoaded = 1;
}

/* ----------------------------------------------------------------------------------------------- the hooks */

static int runs(int i, int hook) {
    if (render_mode_is_main() && portrait_only_mod(sInfo[i].folder)) {
        return 0;
    }
    return sMod[i].L != NULL && !sMod[i].dead && sInfo[i].enabled && (sInfo[i].hooks & hook) != 0;
}

/* Pushes the mod's function `name` (from its table); 0 = it has none now. */
static int push_fn(int i, const char *name) {
    lua_State *L = sMod[i].L;

    lua_rawgeti(L, LUA_REGISTRYINDEX, sMod[i].table);
    lua_getfield(L, -1, name);
    lua_remove(L, -2);
    if (!lua_isfunction(L, -1)) {
        lua_pop(L, 1);
        return 0;
    }
    return 1;
}

static void push_last_game(int i) {
    lua_State *L = sMod[i].L;

    if (sMod[i].game != LUA_NOREF) {
        lua_rawgeti(L, LUA_REGISTRYINDEX, sMod[i].game);
    } else {
        lua_newtable(L);
    }
}

/* Ruined Earth owns the original 3D rain task. Other stages may use only the cached
   Ruined Earth rain instance; stage-native snow/ash remains under the game's control. */
static void native_weather_tick(const ModsGame *game) {
    PortEnvironmentState state;

    if (game == NULL || !game->battle) {
        return;
    }
    if (Port_NetSession() || Port_NetActive()) {
        EftWeather_SetRainIntensity(game->stage == 0x0F ? 1.0f : 0.0f);
        return;
    }
    if (!PortEnvironment_Read(&state)) {
        return;
    }
    if (game->stage == 0x0F) {
        EftWeather_SetRainIntensity(state.native_rain_control ? state.native_rain_intensity : 1.0f);
    } else {
        EftWeather_SetRainIntensity(state.native_rain_control ? state.native_rain_intensity : 0.0f);
    }
}
static void mods_tick_body(void);

/* Mods_Tick with its cost measured: average and worst, in ms, every 300 blanks that ran a script. */
void Mods_Tick(void) {
    static double sum, worst;
    static int n;
    struct timespec a, b;
    double ms;

    clock_gettime(CLOCK_MONOTONIC, &a);
    mods_tick_body();
    if (sCount == 0) {
        return;
    }
    clock_gettime(CLOCK_MONOTONIC, &b);
    ms = (double)(b.tv_sec - a.tv_sec) * 1e3 + (double)(b.tv_nsec - a.tv_nsec) / 1e6;
    sum += ms;
    worst = ms > worst ? ms : worst;
    if (++n >= 300) {
        say(-1, "script time per blank: avg %.3f ms, worst %.2f ms (%d mods)", sum / n, worst, sCount);
        sum = worst = 0;
        n = 0;
    }
}

static void mods_tick_body(void) {
    FpState fp;
    ModsGame g;
    int i;

    sSplitRequest = 0; /* the active mod must request split-screen again on each blank */
    sPortraitRequest = 0; /* opt-in each blank: a disabled mod restores landscape */
    touch_dispatch();
    { struct timespec now; clock_gettime(CLOCK_MONOTONIC, &now); touch_holds((unsigned long long)now.tv_sec * 1000ULL + (unsigned long long)now.tv_nsec / 1000000ULL); }
    PortEnvironment_Reset(); /* each blank starts neutral; active mods publish from on_frame */
    if (sReload || !sLoaded) {
        sReload = 0;
        load_all();
    }
    if (sDirty) {
        sDirty = 0;
        settings_save();
    }
    if (sCount == 0) {
        if (PortMods_Read(&g)) {
            native_weather_tick(&g);
        }
        mods_portrait_apply(0);
        if (sHud.count != 0 || sHide != 0 || memcmp(&sLook, &kLookNone, sizeof(sLook)) != 0) { /* (the last mod gone: its shapes and look too) */
            hud_begin();
            hud_publish();
        }
        return;
    }
    if (!PortPanels_Read(&fp)) {
        memset(&fp, 0, sizeof(fp));
    }
    if (!PortMods_Read(&g)) {
        memset(&g, 0, sizeof(g));
        g.stage = -1;
    }
    hud_begin();
    for (i = 0; i < sCount; i++) {
        lua_State *L = sMod[i].L;
        if (L == NULL || sMod[i].dead || !sInfo[i].enabled) {
            audio_stop_all(i);
            touch_release_owner(i);
            continue;
        }
        audio_tick(i);
        push_game(L, &fp, &g);
        luaL_unref(L, LUA_REGISTRYINDEX, sMod[i].game);
        lua_pushvalue(L, -1);
        sMod[i].game = luaL_ref(L, LUA_REGISTRYINDEX);
        if (runs(i, MODS_HOOK_FRAME) && push_fn(i, "on_frame")) {
            lua_pushvalue(L, -2);
            call(i, 1, 0);
        }
        if (runs(i, MODS_HOOK_HUD) && push_fn(i, "on_hud")) {
            push_hud(L);
            lua_pushvalue(L, -3);
            call(i, 2, 0);
        }
        lua_settop(L, 0);
    }
    hud_publish();
    native_weather_tick(&g);
    mods_portrait_apply(sPortraitRequest && g.battle);
}

int Mods_WantCamera(void) {
    int i;

    if (!sLoaded) {
        return 0; /* (the first blank loads them) */
    }
    for (i = 0; i < sCount; i++) {
        if (runs(i, MODS_HOOK_CAMERA)) {
            return 1;
        }
    }
    return 0;
}

static int read_vec(lua_State *L, int t, const char *k, float *out) {
    float v[3];
    int ok = 1, j;
    static const char *const xyz[] = {"x", "y", "z"};

    lua_getfield(L, t, k);
    if (!lua_istable(L, -1)) {
        lua_pop(L, 1);
        return 0;
    }
    for (j = 0; j < 3; j++) {
        lua_getfield(L, -1, xyz[j]);
        v[j] = (float)lua_tonumber(L, -1);
        ok &= lua_type(L, -1) == LUA_TNUMBER && isfinite(v[j]) && fabsf(v[j]) < 1.0e7f;
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
    if (ok) {
        memcpy(out, v, sizeof(v));
    }
    return ok;
}

void Mods_Camera(void) {
    ModsCam cam, orig;
    int i, changed = 0;

    PortMods_CamGet(&cam);
    orig = cam;
    for (i = 0; i < sCount; i++) {
        lua_State *L = sMod[i].L;
        int t;
        if (!runs(i, MODS_HOOK_CAMERA) || !push_fn(i, "on_camera")) {
            continue;
        }
        lua_pop(L, 1);
        lua_settop(L, 0);
        lua_createtable(L, 0, 5); /* (1: the camera, kept to read back what the script changed in it) */
        t = lua_gettop(L);
        set_int(L, "side", cam.side + 1);
        set_bool(L, "cut", cam.cut);
        set_vec(L, "pos", cam.pos);
        set_vec(L, "rot", cam.rot);
        set_vec(L, "target", cam.target);
        set_num(L, "zoom", cam.zoom);
        set_bool(L, "collide", cam.collide);
        set_num(L, "obstacle", cam.obstacle);
        push_fn(i, "on_camera");
        lua_pushvalue(L, t);
        push_last_game(i);
        if (call(i, 2, 1)) { /* on_camera(cam, game): it changes cam, or returns a camera table */
            int r = lua_istable(L, -1) ? lua_gettop(L) : t;
            float p[3], q[3];
            if (read_vec(L, r, "pos", p) && read_vec(L, r, "rot", q)) {
                memcpy(cam.pos, p, sizeof(p));
                memcpy(cam.rot, q, sizeof(q));
                changed = 1;
            }
            lua_getfield(L, r, "zoom"); /* (a number 0.25..4; anything else leaves it) */
            if (lua_type(L, -1) == LUA_TNUMBER && lua_tonumber(L, -1) >= 0.25 && lua_tonumber(L, -1) <= 4.0) {
                cam.zoom = (float)lua_tonumber(L, -1);
                changed = 1;
            }
            lua_pop(L, 1);
            lua_getfield(L, r, "collide");
            if (lua_isboolean(L, -1)) {
                int collide = lua_toboolean(L, -1);
                if (cam.collide != collide) changed = 1;
                cam.collide = collide;
            }
            lua_pop(L, 1);
        }
        lua_settop(L, 0);
    }
    if (changed && memcmp(&cam, &orig, sizeof(cam)) != 0) {
        PortMods_CamSet(&cam);
    }
}
