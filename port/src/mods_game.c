/*
 * Script mods, the game's side (the scripts themselves: port/src/gs/mods.c; docs/port/mods.md). Once per blank on the
 * game's thread this file reads what the scripts are given of a fight beyond the gauges (fight_panels.c reads those):
 * where each fighter is. And it is where the camera hook in src/battle/btl_cam.c (BtlCam_UpdateView) comes in: the
 * pose the game gives the battle view each frame is handed to the scripts' on_camera and the pose they return is
 * the one built and drawn.
 *
 * That pose is only drawn: nothing of the fight reads it back (include/battle/btl_char_cam.h: only
 * BtlCharApi_GetCamPose reads ChrCam.pos / rot; stick movement goes by ChrCam.yaw), and the game builds the view
 * from the fighter camera again at the start of the next frame. The other readers of the view are drawing, effects
 * and sound (include/battle/btl_cam.h). Blanks run again after a rollback, and self-check runs (BT3_SYNCTEST), get
 * the game's pose as it is. Cuts (techniques, transformations), fixed and frozen cameras are not handed over.
 *
 * Nothing here draws a game random number or writes anything but that view. This file's variables are not game
 * state (port/tools/make_state.py).
 */
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>


#ifdef __ANDROID__
#include <jni.h>
#include <SDL3/SDL_system.h>
#endif

#include "gs/mods.h"
#include "plat_settings.h"
#include "port_addr.h"

#if (defined(__x86_64__) || defined(__aarch64__)) && defined(__clang__)
#undef __ptr32 /* the Windows headers of mingw define these two away */
#undef __uptr
#define GAME_PTR *__ptr32 __uptr
#else
#define GAME_PTR *
#endif

extern int gPortResim; /* gs/state.c: blanks being run again */
extern void GAME_PTR gBtlChars;
extern void GAME_PTR gBtlSeq;
extern void GAME_PTR BtlChar_FindByObjId(int objId);
extern void GAME_PTR BtlChar_FindBySide(int side);
extern int BtlChar_TestFlag(void GAME_PTR chr, unsigned n);
extern int ChrCam_IsCutActive(void GAME_PTR chr);
extern int Battle_IsSplitScreen(void);
extern int Battle_GetStage(void);

#define CHR_POSE 0x10        /* include/battle/btl_act_a.h: the pose block; pos at +0x00 */
#define POSE_YAW 0x94        /* ... heading yaw */
#define CHR_CAM_TARGET 0x450 /* include/battle/btl_char_cam.h: ChrCam target */

static ModsGame sGame;
static ModsCam sCam;
static int sCamOut;
static float sCamObstacle[2] = {1.0f, 1.0f};
static float sCamObstacleFrame = 1.0f;

static void rdf(float *out, uint8_t GAME_PTR p, int off, int n) {
    int i;
    uint32_t v;

    for (i = 0; i < n; i++) { /* (the bits as they are: no float operation in this software-float file) */
        v = *(uint32_t GAME_PTR)(p + off + i * 4);
        memcpy(&out[i], &v, 4);
    }
}

/* n floats at a game address (Port_Ptr) <-> here, as bits */
static void rda(float *out, uint32_t addr, int n) {
    memcpy(out, Port_Ptr(addr), (size_t)n * 4);
}
static void wra(uint32_t addr, const float *in, int n) {
    memcpy(Port_Ptr(addr), in, (size_t)n * 4);
}

void PortMods_GameTick(void) {
    int side;
    float target[3];
    uint8_t GAME_PTR chr;

    if (gPortResim) {
        return;
    }
    memset(&sGame, 0, sizeof(sGame));
    if (gBtlChars != NULL && gBtlSeq != NULL) {
        for (side = 0; side < 2; side++) {
            chr = (uint8_t GAME_PTR)BtlChar_FindBySide(side);
            if (chr != NULL) {
                sGame.f[side].found = 1;
                rdf(sGame.f[side].pos, chr, CHR_POSE, 3);
                rdf(&sGame.f[side].yaw, chr, CHR_POSE + POSE_YAW, 1);
                rdf(target, chr, CHR_CAM_TARGET, 3);
                sGame.f[side].height = target[1] > sGame.f[side].pos[1]
                    ? (target[1] - sGame.f[side].pos[1]) / 0.7f
                    : (sGame.f[side].pos[1] - target[1]) / 0.7f;
                if (sGame.f[side].height < 1.0f) sGame.f[side].height = 1.0f;
            }
        }
        sGame.battle = sGame.f[0].found && sGame.f[1].found;
        sGame.stage = sGame.battle ? Battle_GetStage() : -1;
        sGame.split = sGame.battle && Battle_IsSplitScreen();
    }
    if (!sGame.battle) {
        sCamObstacle[0] = sCamObstacle[1] = 1.0f;
    }
    /* Both camera callbacks in this frame receive the same previous-frame obstruction decision. */
    sCamObstacleFrame = sCamObstacle[0] < sCamObstacle[1] ? sCamObstacle[0] : sCamObstacle[1];
    Mods_Tick();
}

int PortMods_Read(ModsGame *out) {
    memcpy(out, &sGame, sizeof(*out));
    return sGame.battle;
}

int PortMods_CamGet(ModsCam *out) {
    memcpy(out, &sCam, sizeof(*out));
    return 1;
}

void PortMods_CamSet(const ModsCam *cam) {
    memcpy(sCam.pos, cam->pos, sizeof(sCam.pos));
    memcpy(sCam.rot, cam->rot, sizeof(sCam.rot));
    sCam.zoom = cam->zoom;
    sCam.collide = cam->collide;
    sCamOut = 1;
}

void PortMods_CamObstacleSet(int side, float fraction) {
    if (side >= 0 && side < 2) {
        sCamObstacle[side] = fraction < 0.0f ? 0.0f : fraction > 1.0f ? 1.0f : fraction;
    }
}

/* From BtlCam_UpdateView (src/battle/btl_cam.c): `pos` and `rot` are the addresses of the view's pose in game
   memory, just copied from the side's fighter camera. */
/* What the scripts asked of this side's camera besides its pose, for src/battle/btl_cam.c: the zoom (thousandths,
   1000 the game's) and whether the pose is to be kept out of the stage. The game's values when no mod changed it. */
static int sZoom[2] = {1000, 1000}, sCollide[2];
int Port_ModsCamZoom(int side) {
    return side >= 0 && side < 2 ? sZoom[side] : 1000;
}
int Port_ModsCamCollide(int side) {
    return side >= 0 && side < 2 ? sCollide[side] : 0;
}


/* Native Remaster camera. This is a C translation of examples/mods/modern_camera/mod.lua.
   It only changes the view copy; fighter state and the camera used by gameplay remain untouched. */
extern int Port_Setting(const char *name, int def);
extern int Port_GameplayModern(void);

#define NC_CHR_ACTIVE 0x994
#define NC_CHR_MEMBERS 0x9A4
#define NC_MEMBER_SIZE 0xA4
#define NC_MEMBER_GAUGE 0x40

typedef struct NativeCameraState {
    int have;
    float clock, hp, foeHp;
    float shake, shakeAmp, push, pushAmp;
    float pos[3], rot[3], gamePos[3], gameYaw, roll;
} NativeCameraState;

static NativeCameraState sNativeCam[2];

static float nc_clamp(float v, float lo, float hi) {
    return v < lo ? lo : v > hi ? hi : v;
}
static float nc_wrap(float a) {
    const float pi = 3.14159265358979323846f;
    while (a > pi) a -= 2.0f * pi;
    while (a < -pi) a += 2.0f * pi;
    return a;
}
static float nc_len3(const float v[3]) {
    return sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
}
static void nc_rotation(const float r[3], float out[3][3]) {
    const float sx = sinf(r[0]), cx = cosf(r[0]);
    const float sz = sinf(r[2]), cz = cosf(r[2]);
    const float sy = sinf(r[1]), cy = cosf(r[1]);
    const float t[3][3] = {
        {cz, -sz * cx, sz * sx},
        {sz, cz * cx, -cz * sx},
        {0.0f, sx, cx}
    };
    int j;
    for (j = 0; j < 3; j++) {
        out[0][j] = cy * t[0][j] + sy * t[2][j];
        out[1][j] = t[1][j];
        out[2][j] = -sy * t[0][j] + cy * t[2][j];
    }
}
static void nc_view_dir(const float pos[3], const float rot[3], const float p[3], float out[3]) {
    float m[3][3], d[3], len;
    int j;
    nc_rotation(rot, m);
    for (j = 0; j < 3; j++) d[j] = p[j] - pos[j];
    for (j = 0; j < 3; j++) out[j] = d[0] * m[0][j] + d[1] * m[1][j] + d[2] * m[2][j];
    len = nc_len3(out);
    if (len > 0.0f) for (j = 0; j < 3; j++) out[j] /= len;
}
static void nc_reaim(const float pos[3], float rot[3], const float p[3], float want) {
    int i;
    for (i = 0; i < 4; i++) {
        float d0[3], d1[3], shifted[3] = {rot[0] + 0.002f, rot[1], rot[2]};
        float slope;
        nc_view_dir(pos, rot, p, d0);
        nc_view_dir(pos, shifted, p, d1);
        slope = (d1[1] - d0[1]) / 0.002f;
        if (fabsf(slope) < 1.0e-4f) return;
        rot[0] -= (d0[1] - want) / slope;
    }
}
static float nc_wobble(float t, float seed) {
    return sinf(t * 47.0f + seed) * 0.6f + sinf(t * 83.0f + seed * 2.3f) * 0.4f;
}
static float nc_hp(uint8_t GAME_PTR chr) {
    int active;
    uint8_t GAME_PTR member;
    if (chr == NULL) return -1.0f;
    active = *(int GAME_PTR)(chr + NC_CHR_ACTIVE);
    if (active < 0 || active >= 5) return -1.0f;
    member = chr + NC_CHR_MEMBERS + active * NC_MEMBER_SIZE;
    return (float)*(int GAME_PTR)(member + NC_MEMBER_GAUGE);
}
static void nc_reset(NativeCameraState *s) {
    memset(s, 0, sizeof(*s));
}

/* Returns 1 when it changed the camera pose. */
static int native_camera_apply(ModsCam *cam, uint8_t GAME_PTR chr) {
    NativeCameraState *s = &sNativeCam[cam->side];
    uint8_t GAME_PTR foeChr = (uint8_t GAME_PTR)BtlChar_FindBySide(cam->side ^ 1);
    const float hp = nc_hp(chr), foeHp = nc_hp(foeChr);
    const int lag = nc_clamp((float)Port_Setting("remaster_cam_lag", 50), 0.0f, 100.0f);
    const int tilt = nc_clamp((float)Port_Setting("remaster_cam_tilt", 50), 0.0f, 100.0f);
    const int react = nc_clamp((float)Port_Setting("remaster_cam_react", 60), 0.0f, 100.0f);
    const int distSet = nc_clamp((float)Port_Setting("remaster_cam_distance", 0), -50.0f, 50.0f);
    const int heightSet = nc_clamp((float)Port_Setting("remaster_cam_height", 0), -50.0f, 50.0f);
    const int zoom = nc_clamp((float)Port_Setting("remaster_cam_zoom", 100), 70.0f, 100.0f);
    float pos[3], rot[3], target[3], d[3], want[3], wrot[3], before[3], dist, push = 0.0f, shake = 0.0f;
    float yawRate, roll, k, kr, t, a, b, matrix[3][3], out[3], orot[3];
    int i;

    if (cam->cut) {
        nc_reset(s);
        return 0;
    }
    memcpy(pos, cam->pos, sizeof(pos));
    memcpy(rot, cam->rot, sizeof(rot));
    memcpy(target, cam->target, sizeof(target));
    s->clock += 1.0f;

    if (s->have && hp >= 0.0f && s->hp >= 0.0f && hp < s->hp) {
        const float damage = s->hp - hp;
        s->shake = 1.0f;
        s->shakeAmp = fminf(1.0f, 0.35f + damage / 4000.0f);
        s->push = 1.0f;
        s->pushAmp = fminf(1.0f, 0.4f + damage / 5000.0f);
    } else if (s->have && foeHp >= 0.0f && s->foeHp >= 0.0f && foeHp < s->foeHp) {
        const float damage = s->foeHp - foeHp;
        if (s->shake < 0.5f) {
            s->shake = 1.0f;
            s->shakeAmp = fminf(0.5f, 0.15f + damage / 8000.0f);
        }
        s->push = 1.0f;
        s->pushAmp = fminf(0.6f, 0.25f + damage / 8000.0f);
    }
    s->hp = hp;
    s->foeHp = foeHp;

    for (i = 0; i < 3; i++) d[i] = pos[i] - target[i];
    dist = nc_len3(d);
    nc_view_dir(pos, rot, target, before);
    memcpy(wrot, rot, sizeof(wrot));
    {
        const float scale = 1.0f + (float)distSet / 100.0f;
        for (i = 0; i < 3; i++) want[i] = target[i] + d[i] * scale;
        want[1] -= dist * ((float)heightSet / 100.0f) * 0.6f;
        if (distSet != 0 || heightSet != 0) nc_reaim(want, wrot, target, before[1]);
        rot[0] = wrot[0];
    }

    if (s->have) {
        float jump[3];
        for (i = 0; i < 3; i++) jump[i] = want[i] - s->gamePos[i];
        if (nc_len3(jump) > dist * 0.9f + 1.0f || fabsf(nc_wrap(rot[1] - s->gameYaw)) > 0.9f) {
            s->have = 0;
        }
    }
    yawRate = s->have ? nc_wrap(rot[1] - s->gameYaw) : 0.0f;
    memcpy(s->gamePos, want, sizeof(want));
    s->gameYaw = rot[1];
    roll = nc_clamp(-yawRate * 1.6f, -0.07f, 0.07f) * ((float)tilt / 50.0f);
    s->roll += (roll - s->roll) * 0.12f;

    if (!s->have) {
        memcpy(s->pos, want, sizeof(want));
        memcpy(s->rot, rot, sizeof(rot));
        s->have = 1;
    } else {
        k = 1.0f - ((float)lag / 100.0f) * 0.82f;
        kr = fminf(1.0f, k * 1.25f);
        for (i = 0; i < 3; i++) {
            s->pos[i] += (want[i] - s->pos[i]) * k;
            s->rot[i] = nc_wrap(s->rot[i] + nc_wrap(rot[i] - s->rot[i]) * kr);
        }
    }

    if (s->push > 0.0f) {
        push = s->pushAmp * s->push * s->push * 0.08f * ((float)react / 60.0f);
        s->push = fmaxf(0.0f, s->push - 1.0f / 8.0f);
    }
    if (s->shake > 0.0f) {
        shake = s->shakeAmp * s->shake * ((float)react / 60.0f);
        s->shake = fmaxf(0.0f, s->shake - 1.0f / 9.0f);
    }
    memcpy(orot, s->rot, sizeof(orot));
    for (i = 0; i < 3; i++) out[i] = s->pos[i] + (target[i] - s->pos[i]) * push;
    orot[2] = nc_wrap(orot[2] + s->roll);
    if (shake > 0.0f) {
        t = s->clock / 30.0f;
        a = nc_wobble(t, 1.0f) * shake * dist * 0.012f;
        b = nc_wobble(t, 4.0f) * shake * dist * 0.012f;
        nc_rotation(orot, matrix);
        for (i = 0; i < 3; i++) out[i] += matrix[i][0] * a + matrix[i][1] * b;
        orot[2] = nc_wrap(orot[2] + nc_wobble(t, 7.0f) * shake * 0.012f);
    }
    memcpy(cam->pos, out, sizeof(out));
    memcpy(cam->rot, orot, sizeof(orot));
    cam->zoom = (float)zoom / 100.0f;
    cam->collide = 1;
    return 1;
}

void Port_ModsCamera(int side, int objId, int pos, int rot) {
    static int synctest = -1;
    uint8_t GAME_PTR chr;
    int changed = 0;

    if (side >= 0 && side < 2) {
        sZoom[side] = 1000;
        sCollide[side] = 0;
    }
    if (synctest < 0) {
        synctest = getenv("BT3_SYNCTEST") != NULL;
    }
    if (gPortResim || synctest || side < 0 || side > 1) {
        return;
    }
    chr = (uint8_t GAME_PTR)BtlChar_FindByObjId(objId);
    if (chr == NULL) {
        nc_reset(&sNativeCam[side]);
        return;
    }

    memset(&sCam, 0, sizeof(sCam));
    sCam.side = side;
    sCam.cut = ChrCam_IsCutActive(chr) || BtlChar_TestFlag(chr, 0xCC) || BtlChar_TestFlag(chr, 0xDC) ||
               BtlChar_TestFlag(chr, 0xB8) || BtlChar_TestFlag(chr, 0xCD);
    rda(sCam.pos, (uint32_t)pos, 3);
    rda(sCam.rot, (uint32_t)rot, 3);
    rdf(sCam.target, chr, CHR_CAM_TARGET, 3);
    sCam.zoom = 1.0f;
    sCam.collide = 1;

    if (Port_GameplayModern()) {
        changed = native_camera_apply(&sCam, chr);
    } else {
        nc_reset(&sNativeCam[side]);
    }

    /* Optional Lua camera mods remain available and receive the native pose as their starting point. */
    sCam.obstacle = sCamObstacleFrame;
    sCamOut = 0;
    if (Mods_WantCamera()) {
        Mods_Camera();
    }
    if (changed || sCamOut) {
        wra((uint32_t)pos, sCam.pos, 3);
        wra((uint32_t)rot, sCam.rot, 3);
        sZoom[side] = (int)(sCam.zoom * 1000.0f + 0.5f);
        sCollide[side] = sCam.collide;
    }
}

/* Apply the mod's battle-only portrait request on Android's UI thread. */
void PortMods_AndroidOrientation(int portrait) {
#ifdef __ANDROID__
    static int previous = -1;
    JNIEnv *env;
    jobject activity;
    jclass cls;
    jmethodID method;
    if (portrait != 0) portrait = 1;
    if (previous == portrait) return;
    env = (JNIEnv *)SDL_GetAndroidJNIEnv();
    activity = (jobject)SDL_GetAndroidActivity();
    if (env == NULL || activity == NULL) return;
    cls = (*env)->GetObjectClass(env, activity);
    method = cls != NULL ? (*env)->GetMethodID(env, cls, "requestBattlePortrait", "(Z)V") : NULL;
    if (method != NULL) {
        (*env)->CallVoidMethod(env, activity, method, portrait ? JNI_TRUE : JNI_FALSE);
        if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
        else previous = portrait;
    } else if ((*env)->ExceptionCheck(env)) {
        (*env)->ExceptionClear(env);
    }
    if (cls != NULL) (*env)->DeleteLocalRef(env, cls);
#else
    (void)portrait;
#endif
}
