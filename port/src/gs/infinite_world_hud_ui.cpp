// Native first-stage renderer for the Infinite World HUD.
// It reads only the immutable FpState snapshot; game memory is never touched on the render thread.
// The original Lua renderer remains the default compatibility path until full visual parity is verified.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "imgui.h"
#include "fight_panels.h"
#include "ui.h"

extern "C" {
extern volatile int gUiPresentX, gUiPresentY, gUiPresentW, gUiPresentH;
int Port_HudSwap(void);
void Port_InfiniteWorldHudChanged(void);
void Port_InfiniteWorldHudBoomRequest(int side,int volume);
int Port_InfiniteWorldHudNativeActive(void);
}
extern ImFont *Ui_FontBold(void);
extern "C" const char *MenuTranslation_Locale(void);
bool FightPanels_Art(const char *path, int chara, int costume, SDL_GPUTexture **tex, float *hx, float *hy,
                     float *hs, float *fx, float *fy);
void ModsUi_Band(ImDrawList *dl,const ImVec2 *top,const ImVec2 *bottom,const ImU32 *topColours,const ImU32 *bottomColours,int count);
void ModsUi_PortraitFace(ImDrawList *dl, SDL_GPUTexture *tex, float fx, float fy, float faceX, float faceY, float pw,
                        bool flip, const float *win, const float *fade, int band, ImU32 tint);

namespace {
static const float kRefW = 375.0f, kRefH = 281.0f;
static const float kHead[][2] = {{27,22},{55,22},{70,50},{63,53.5f},{54,57.8f},{44,60.2f},{36,60.8f},
    {28,60.6f},{20,59.5f},{13,57.2f},{9,54},{7,50.5f},{8.5f,46.5f},{13,38},{19,30},{24,25.3f}};
static const float kWindow[][2] = {{29,25.5f},{54,25.5f},{50,46},{40,50},{22,50.5f},{13,45.5f}};
static const float kHealthSlot[][2] = {{53.8f,26.6f},{163,26.6f},{161.8f,33.8f},{52.4f,33.8f}};
static int setting(const char *key, int def) { return Port_Setting(key, def); }
static float clamp01(float v) { return v < 0.f ? 0.f : v > 1.f ? 1.f : v; }
static ImU32 colour(int r, int g, int b, float a, float opacity) {
    int alpha = (int)(255.f * clamp01(a * opacity) + .5f);
    return IM_COL32(r < 0 ? 0 : r > 255 ? 255 : r, g < 0 ? 0 : g > 255 ? 255 : g,
                    b < 0 ? 0 : b > 255 ? 255 : b, alpha);
}
static float text_width(ImFont *font,float size,const char *text) {
    return font&&text?font->CalcTextSizeA(size,FLT_MAX,0.f,text).x:0.f;
}
static float text_height(ImFont *font,float size,const char *text) {
    return font&&text?font->CalcTextSizeA(size,FLT_MAX,0.f,text).y:size;
}
static void shade_text_vertices(ImDrawList *dl,int first,ImU32 top,ImU32 bottom,float lean) {
    const int last=dl->VtxBuffer.Size;
    if(last<=first)return;
    float y0=1e9f,y1=-1e9f;
    for(int i=first;i<last;i++){y0=std::min(y0,dl->VtxBuffer[i].pos.y);y1=std::max(y1,dl->VtxBuffer[i].pos.y);}
    const float inv=1.f/std::max(.001f,y1-y0);
    const int tr=(top>>IM_COL32_R_SHIFT)&255,tg=(top>>IM_COL32_G_SHIFT)&255,tb=(top>>IM_COL32_B_SHIFT)&255,ta=(top>>IM_COL32_A_SHIFT)&255;
    const int br=(bottom>>IM_COL32_R_SHIFT)&255,bg=(bottom>>IM_COL32_G_SHIFT)&255,bb=(bottom>>IM_COL32_B_SHIFT)&255,ba=(bottom>>IM_COL32_A_SHIFT)&255;
    for(int i=first;i<last;i++){
        ImDrawVert &v=dl->VtxBuffer[i];
        const float t=clamp01((v.pos.y-y0)*inv);
        const int r=(int)(tr+(br-tr)*t+.5f),g=(int)(tg+(bg-tg)*t+.5f),b=(int)(tb+(bb-tb)*t+.5f),a=(int)(ta+(ba-ta)*t+.5f);
        v.col=IM_COL32(r,g,b,a);
        v.pos.x+=(y1-v.pos.y)*lean;
    }
}
static void outlined_gradient_text(ImDrawList *dl,ImFont *font,float size,ImVec2 at,const char *text,
                                   ImU32 top,ImU32 bottom,ImU32 outline,float outlineSize,float lean=.16f) {
    if(!dl||!font||!text||!text[0])return;
    const float r=std::max(.65f,outlineSize);
    static const float dirs[8][2]={{-1,0},{1,0},{0,-1},{0,1},{-.7071f,-.7071f},{.7071f,-.7071f},{-.7071f,.7071f},{.7071f,.7071f}};
    for(int i=0;i<8;i++){
        const int first=dl->VtxBuffer.Size;
        dl->AddText(font,size,ImVec2(at.x+dirs[i][0]*r,at.y+dirs[i][1]*r),outline,text);
        shade_text_vertices(dl,first,outline,outline,lean);
    }
    const int first=dl->VtxBuffer.Size;
    dl->AddText(font,size,at,IM_COL32(255,255,255,255),text);
    shade_text_vertices(dl,first,top,bottom,lean);
}
struct View {
    ImDrawList *dl;
    float ox, oy, scale, opacity;
    bool right;
    bool transformed;
    float cx,cy,dx,dy,angle;
    View(ImDrawList *list,float x,float y,float s,float a,bool mirror)
        :dl(list),ox(x),oy(y),scale(s),opacity(a),right(mirror),
         transformed(false),cx(0),cy(0),dx(0),dy(0),angle(0){}
    ImVec2 p(float x, float y) const {
        if(transformed){
            const float rx=x-cx,ry=y-cy,cs=std::cos(angle),sn=std::sin(angle);
            x=cx+dx+rx*cs-ry*sn;
            y=cy+dy+rx*sn+ry*cs;
        }
        return ImVec2(ox + (right ? kRefW - x : x) * scale, oy + y * scale);
    }
    void polygon(const float (*xy)[2], int n, ImU32 c) const {
        ImVec2 points[32];
        if (n > 32) n = 32;
        for (int i=0;i<n;i++) points[i]=p(xy[i][0],xy[i][1]);
        if (right) std::reverse(points, points+n);
        dl->AddConvexPolyFilled(points,n,c);
    }
    void line(float x1,float y1,float x2,float y2,ImU32 c,float w=1.f) const {
        dl->AddLine(p(x1,y1),p(x2,y2),c,w*scale);
    }
    void rect(float x,float y,float w,float h,ImU32 c,float rounding=0.f) const {
        if(transformed){
            const float q[4][2]={{x,y},{x+w,y},{x+w,y+h},{x,y+h}};
            polygon(q,4,c);
        }else{
            ImVec2 a=p(x,y),b=p(x+w,y+h);
            dl->AddRectFilled(ImVec2(std::min(a.x,b.x),std::min(a.y,b.y)),
                              ImVec2(std::max(a.x,b.x),std::max(a.y,b.y)),c,rounding*scale);
        }
    }
};
static void scan_x(const float (*poly)[2],int n,float y,float *lo,float *hi) {
    *lo=1e9f; *hi=-1e9f;
    for(int i=0;i<n;i++){
        const float xa=poly[i][0],ya=poly[i][1],xb=poly[(i+1)%n][0],yb=poly[(i+1)%n][1];
        if(std::fabs(yb-ya)<1e-5f){if(std::fabs(y-ya)<1e-4f){*lo=std::min(*lo,std::min(xa,xb));*hi=std::max(*hi,std::max(xa,xb));}}
        else if((ya<=y&&yb>=y)||(yb<=y&&ya>=y)){const float xx=xa+(xb-xa)*(y-ya)/(yb-ya);*lo=std::min(*lo,xx);*hi=std::max(*hi,xx);}
    }
}
static void steel_rgb(float y,int *r,int *g,int *b) {
    static const float stops[][4]={{22,206,214,222},{23.8f,184,196,208},{25.5f,128,154,172},
        {37.5f,92,124,143},{50,82,114,132},{61,68,98,114}};
    int i=0;while(i<4&&y>stops[i+1][0])++i;
    const float t=clamp01((y-stops[i][0])/(stops[i+1][0]-stops[i][0]));
    *r=(int)(stops[i][1]+(stops[i+1][1]-stops[i][1])*t+.5f);
    *g=(int)(stops[i][2]+(stops[i+1][2]-stops[i][2])*t+.5f);
    *b=(int)(stops[i][3]+(stops[i+1][3]-stops[i][3])*t+.5f);
}
static void draw_steel_poly(const View &v,const float (*poly)[2],int n) {
    float y0=1e9f,y1=-1e9f;
    for(int i=0;i<n;i++){y0=std::min(y0,poly[i][1]);y1=std::max(y1,poly[i][1]);}
    for(float y=y0;y<y1;y+=.65f){float lo,hi;scan_x(poly,n,y,&lo,&hi);if(lo<=hi){int r,g,b;steel_rgb(y,&r,&g,&b);v.rect(lo,y,hi-lo,.72f,colour(r,g,b,1,v.opacity));}}
}
static void draw_head_frame(const View &v) {
    for(float y=22.0f;y<60.8f;y+=.65f){
        float lo,hi,wl,wh;scan_x(kHead,16,y,&lo,&hi);scan_x(kWindow,6,y,&wl,&wh);
        int r,g,b;steel_rgb(y,&r,&g,&b);const ImU32 steel=colour(r,g,b,1,v.opacity);
        if(lo<=hi){if(wl>wh)v.rect(lo,y,hi-lo,.72f,steel);else{if(wl>lo)v.rect(lo,y,wl-lo,.72f,steel);if(hi>wh)v.rect(wh,y,hi-wh,.72f,steel);}}
    }
    for(int i=0;i<16;i++)v.line(kHead[i][0],kHead[i][1],kHead[(i+1)%16][0],kHead[(i+1)%16][1],colour(24,40,50,.95f,v.opacity),.85f);
    for(int i=0;i<6;i++)v.line(kWindow[i][0],kWindow[i][1],kWindow[(i+1)%6][0],kWindow[(i+1)%6][1],colour(200,208,218,.95f,v.opacity),.8f);
}
static float health_slot_x(float u,float y) {
    const float t=clamp01((y-26.6f)/7.2f);
    const float left=53.8f+(52.4f-53.8f)*t,right=163.f+(161.8f-163.f)*t;
    return left+(right-left)*u;
}
static void draw_health_span(const View &v,float a,float b,ImU32 top,ImU32 bottom) {
    if(b-a<.001f)return;
    const float x0=health_slot_x(a,26.6f),x1=health_slot_x(b,26.6f);
    const float x2=health_slot_x(b,33.8f),x3=health_slot_x(a,33.8f);
    const ImVec2 upper[2]={v.p(x0,26.6f),v.p(x1,26.6f)};
    const ImVec2 lower[2]={v.p(x3,33.8f),v.p(x2,33.8f)};
    const ImU32 upperColours[2]={top,top},lowerColours[2]={bottom,bottom};
    ModsUi_Band(v.dl,upper,lower,upperColours,lowerColours,2);
}
static void draw_portrait(const View &v,const FpSide &s,bool enabled,int zoom,float hp,double deathAge) {
    const FpMember *m=s.active>=0&&s.active<FP_MEMBERS?&s.m[s.active]:NULL;
    if(!enabled||!m||!m->present)return;
    SDL_GPUTexture *tex=NULL;float hx,hy,hs,fx,fy;
    if(!FightPanels_Art(m->path,m->chara,m->costume,&tex,&hx,&hy,&hs,&fx,&fy)||!tex)return;
    const ImVec2 a=v.p(13,25.5f),b=v.p(54,50.5f);
    const float win[4]={std::min(a.x,b.x),std::min(a.y,b.y),std::max(a.x,b.x),std::max(a.y,b.y)};
    float shakeX=0.f,shakeY=0.f;
    if(hp<=0.f&&deathAge>=0.0&&deathAge<.6){
        const float fade=1.f-(float)deathAge/.6f;
        shakeX=std::sin((float)deathAge*75.f)*fade*1.7f;
        shakeY=std::sin((float)deathAge*57.f+1.f)*fade;
    }
    const ImVec2 center=v.p(33.f+shakeX,36.f+shakeY);
    const float fade[4]={center.x,center.y,8.f*v.scale,25.f*v.scale};
    const double now=ImGui::GetTime();
    const float beatPhase=(float)std::fmod(now,1.0);
    const float beat=beatPhase<.09f?std::sin(beatPhase/.09f*1.5707963f):std::exp(-(beatPhase-.09f)/.22f);
    const float lowPulse=hp>0.f&&hp<=10000.f?clamp01(beat):0.f;
    const float tint=hp>0.f&&hp<=10000.f?1.f-.686f*lowPulse:1.f;
    const int bandIndex=hp<=0.f?1:0;
    ModsUi_PortraitFace(v.dl,tex,fx,fy,center.x,center.y,40.f*v.scale*(float)zoom/100.f,
                        v.right,win,fade,bandIndex,colour(255,(int)(255*tint),(int)(255*tint),1,v.opacity));
    if(lowPulse>.001f){
        const float red[6][2]={{29,25.5f},{54,25.5f},{50,46},{40,50},{22,50.5f},{13,45.5f}};
        v.polygon(red,6,colour(255,20,10,.26f*lowPulse,v.opacity));
    }
}
static void draw_team_tray_base(const View &v,const FpSide &s,bool right) {
    if(!setting("iw_hud_team",1)||s.count<2) return;
    const float dx=(float)setting("iw_hud_team_x",-62);
    const float dy=(float)setting("iw_hud_team_y",9);
    const float tray[4][2]={{164+dx,53+dy},{272+dx,53+dy},{269+dx,71+dy},{164+dx,73+dy}};
    v.polygon(tray,4,colour(58,84,100,1,v.opacity));
    for(int i=0;i<4;i++) v.line(tray[i][0],tray[i][1],tray[(i+1)%4][0],tray[(i+1)%4][1],colour(24,40,50,.95f,v.opacity),.8f);
    const float tx=(float)setting("iw_hud_team_tag_x",-50);
    const float ty=(float)setting("iw_hud_team_tag_y",6);
    const float x0=277+tx,x1=343+tx,y0=38+ty,y1=52+ty;
    v.rect(x0,y0,x1-x0,y1-y0,colour(8,17,27,1,v.opacity),1.f);
    const float charge=clamp01((float)s.switchGauge/100000.f);
    if(charge>0) v.rect(x0+1,y0+1,(x1-x0-2)*charge,y1-y0-2,
                        charge>=.999f?colour(255,205,60,1,v.opacity):colour(38,138,255,1,v.opacity),.5f);
    for(int i=1;i<5;i++) v.line(x0+(x1-x0)*i/5.f,y0+1,x0+(x1-x0)*i/5.f,y1-1,colour(3,10,18,.8f,v.opacity),.6f);
}
static void draw_team_cards(const View &v,const FpSide &s) {
    if(!setting("iw_hud_team",1)||s.count<2) return;
    const float dx=(float)setting("iw_hud_team_x",-62);
    const float dy=(float)setting("iw_hud_team_y",9);
    const int count=std::min(FP_MEMBERS,s.count);
    for(int i=0;i<count;i++){
        const FpMember &m=s.m[i];
        const float x=171+dx+i*19.5f,y=56+dy,size=13.f;
        v.rect(x,y,size,size,colour(8,14,30,.95f,v.opacity),1.f);
        if(m.present){
            SDL_GPUTexture *tex=NULL;float hx,hy,hs,fx,fy;
            if(FightPanels_Art(m.path,m.chara,m.costume,&tex,&hx,&hy,&hs,&fx,&fy)&&tex){
                ImVec2 a=v.p(x,y),b=v.p(x+size,y+size);
                const float win[4]={std::min(a.x,b.x),std::min(a.y,b.y),std::max(a.x,b.x),std::max(a.y,b.y)};
                const float fade[4]={(a.x+b.x)*.5f,(a.y+b.y)*.5f,0.f,size*v.scale};
                ModsUi_PortraitFace(v.dl,tex,fx,fy,(a.x+b.x)*.5f,(a.y+b.y)*.5f,size*v.scale,
                                    v.right,win,fade,0,colour(255,255,255,1,v.opacity));
            }
        }
        const bool active=i==s.active,next=i==s.next,dead=m.present&&m.hp<=0;
        const ImU32 edge=active?colour(110,230,255,1,v.opacity):next?colour(255,220,70,1,v.opacity):
                         dead?colour(90,96,110,.9f,v.opacity):colour(160,175,195,.85f,v.opacity);
        ImVec2 a=v.p(x,y),b=v.p(x+size,y+size);
        v.dl->AddRect(ImVec2(std::min(a.x,b.x),a.y),ImVec2(std::max(a.x,b.x),b.y),edge,0,0,(active||next)?1.3f*v.scale:.8f*v.scale);
        v.rect(x,y+14,size,2,colour(6,24,20,1,v.opacity));
        if(m.present&&m.hp>0) v.rect(x,y+14,size*clamp01((float)m.hp/(float)(m.hpMax>0?m.hpMax:10000)),2,colour(40,205,55,1,v.opacity));
    }
}
struct HudSideAnim {
    bool init;
    int key;
    float hpTrail,lastHp,kiTrail,lastKi,blast;
    double at,hpHitAt,kiHitAt,deathAt;
    bool hitSeqSet,msgSeqSet,comboOn;
    unsigned hitSeq,msgSeq;
    double comboAt,comboOutAt,popAt,msgAt,damageAt;
    int hits,msg;
    float damage,damageFrom,damageTo;
    double damageDuration;
    bool boomSent;
    float expTrail;
};
static HudSideAnim sHudAnim[2];
static void update_anim(HudSideAnim &a,const FpSide &s,double now) {
    const int active=s.active>=0&&s.active<FP_MEMBERS?s.active:0;
    const int chara=s.m[active].chara;
    const int key=(active<<16)|(chara+1);
    const float hp=(float)std::max(0,s.m[active].hp),ki=(float)std::max(0,s.ki);
    const float dt=a.at>0?std::max(0.f,std::min(.1f,(float)(now-a.at))):0.f;
    if(!a.init||a.key!=key){
        a=HudSideAnim{};a.init=true;a.key=key;a.hpTrail=a.lastHp=hp;a.kiTrail=a.lastKi=ki;
        a.blast=(float)s.blast;a.at=now;a.hpHitAt=a.kiHitAt=-1000;a.deathAt=-1;a.damageFrom=a.damageTo=(float)s.hudDamage;a.damageDuration=.6;return;
    }
    if(hp<a.lastHp)a.hpHitAt=now;
    if(ki<a.lastKi)a.kiHitAt=now;
    if(hp<=0&&a.lastHp>0){a.deathAt=now;a.expTrail=a.hpTrail;a.boomSent=false;}
    if(hp>0){a.deathAt=-1;a.boomSent=false;}
    if(hp<a.hpTrail-.5f){
        if(now-a.hpHitAt>.45)a.hpTrail=std::max(hp,a.hpTrail-std::max(2500.f,(a.hpTrail-hp)*3.f)*dt);
    }else a.hpTrail=hp;
    if(ki<a.kiTrail-.5f){
        if(now-a.kiHitAt>.5)a.kiTrail=std::max(ki,a.kiTrail-std::max(12000.f,(a.kiTrail-ki)*3.f)*dt);
    }else a.kiTrail=ki;
    a.blast+=(float(s.blast)-a.blast)*clamp01(dt*10.f);
    if(!a.hitSeqSet){a.hitSeqSet=true;a.hitSeq=s.hitSeq;}
    else if(a.hitSeq!=s.hitSeq){
        a.hitSeq=s.hitSeq;
        if(s.hudHits>=2){if(!a.comboOn)a.comboAt=now;a.comboOn=true;a.hits=s.hudHits;a.popAt=now;}
        else if(a.comboOn){a.comboOn=false;a.comboOutAt=now;}
    }
    if(!a.msgSeqSet){a.msgSeqSet=true;a.msgSeq=s.msgSeq;}
    else if(a.msgSeq!=s.msgSeq){a.msgSeq=s.msgSeq;a.msg=s.msg>=0&&s.msg<5?s.msg:0;a.msgAt=now;}
    if(s.hudDamage>=0&&s.hudDamage!=a.damageTo){
        const float t=a.damageDuration>0?clamp01((float)((now-a.damageAt)/a.damageDuration)):1.f;
        const float shown=a.damageFrom+(a.damageTo-a.damageFrom)*(t*t*(3.f-2.f*t));
        a.damageFrom=(a.comboOn&&s.hudDamage>a.damageTo)?shown:0.f;
        a.damageTo=(float)s.hudDamage;
        const float diff=a.damageTo-a.damageFrom;
        a.damageDuration=diff>6000.f?std::min(1.5f,diff/9500.f):.6f;
        a.damageAt=now;
    }
    a.lastHp=hp;a.lastKi=ki;a.at=now;
}
static float noise01(float seed);
static void draw_health_explosion(const View &v,const HudSideAnim &anim,double t,bool fromPortrait) {
    if(t<0.0||t>1.25)return;
    const float flash=clamp01(1.f-(float)t/.22f);
    const ImVec2 flashCenter=v.p(107.5f,30.f);
    if(flash>.001f){
        v.dl->AddCircleFilled(flashCenter,(20.f+30.f*(1.f-flash))*v.scale,
            colour(255,190,90,.35f*flash,v.opacity),32);
        v.dl->AddCircle(flashCenter,(9.f+34.f*(1.f-flash))*v.scale,
            colour(255,245,210,.7f*flash,v.opacity),32,2.2f*v.scale);
    }
    const float edge=fromPortrait?0.f:1.f;
    const float remnant=clamp01(anim.expTrail/70000.f);
    for(int col=0;col<18;col++){
        const float ua=(float)col/18.f,ub=(float)(col+1)/18.f,uc=(ua+ub)*.5f;
        const float delay=std::fabs(uc-edge)*.30f;
        const float age=(float)t-delay;
        if(age<0.f||age>.95f)continue;
        for(int row=0;row<2;row++){
            const float y0=26.6f+row*3.6f,y1=y0+3.6f;
            const ImVec2 p0=v.p(health_slot_x(ua,y0),y0);
            const ImVec2 p1=v.p(health_slot_x(ub,y0),y0);
            const ImVec2 p2=v.p(health_slot_x(ub,y1),y1);
            const ImVec2 p3=v.p(health_slot_x(ua,y1),y1);
            const ImVec2 center((p0.x+p1.x+p2.x+p3.x)*.25f,(p0.y+p1.y+p2.y+p3.y)*.25f);
            const float moveX=(uc-edge)*92.f*age*v.scale*(v.right?-1.f:1.f);
            const float moveY=-54.f*age*v.scale+245.f*age*age*v.scale;
            const float angle=(noise01((float)(col*7+row*31+1))-.5f)*4.2f*age;
            const float cs=std::cos(angle),sn=std::sin(angle);
            const float fade=age>.62f?clamp01((.95f-age)/.33f):1.f;
            const bool glowing=fromPortrait?uc<remnant:uc>1.f-remnant;
            const int red=glowing?255:218;
            const int green=glowing?218:88+(int)(42.f*noise01((float)(col+row*19)));
            const int blue=glowing?125:34;
            const ImVec2 src[4]={p0,p1,p2,p3};ImVec2 q[4];
            for(int k=0;k<4;k++){
                const float dx=src[k].x-center.x,dy=src[k].y-center.y;
                q[k]=ImVec2(center.x+dx*cs-dy*sn+moveX,center.y+dx*sn+dy*cs+moveY);
            }
            v.dl->AddConvexPolyFilled(q,4,colour(red,green,blue,fade,v.opacity));
            if(age<.18f&&glowing){
                v.dl->AddConvexPolyFilled(q,4,colour(255,250,220,.25f*(1.f-age/.18f),v.opacity));
            }
        }
    }
    for(int i=0;i<26;i++){
        const float seed=(float)(i+1),delay=noise01(seed+17.f)*.16f,age=(float)t-delay;
        if(age<0.f||age>.72f)continue;
        const float angle=noise01(seed+3.f)*6.2831853f;
        const float speed=65.f+noise01(seed+5.f)*175.f;
        const float px=107.5f+std::cos(angle)*speed*age;
        const float py=30.f+std::sin(angle)*speed*age+210.f*age*age;
        const float tail=.035f*(1.f-age/.72f);
        v.line(px-std::cos(angle)*speed*tail,py-std::sin(angle)*speed*tail,
               px,py,colour(255,170+(int)(70*noise01(seed+9.f)),105,1.f-age/.72f,v.opacity),1.4f*v.scale);
    }
}
static float noise01(float seed) {
    const float v=std::sin(seed*12.9898f+78.233f)*43758.5453f;
    return v-std::floor(v);
}
static void draw_lightning(const View &v,double now,bool strong) {
    const int tick=(int)std::floor(now*20.0);
    const float pulse=.9f+.1f*std::sin((float)now*13.f);
    const ImVec2 glow=v.p(80,41);
    v.dl->AddCircleFilled(glow,(strong?44.f:34.f)*v.scale*pulse,colour(90,190,255,.18f,v.opacity),32);
    const float paths[3][4][2]={
        {{49.7f,22},{169,22},{165,37.5f},{109.8f,37.5f}},
        {{49.7f,22},{27,22},{13,38},{7,50.5f}},
        {{52.5f,33},{146,33},{137,50},{49,50}}
    };
    for(int p=0;p<3;p++){
        ImVec2 prev=v.p(paths[p][0][0],paths[p][0][1]);
        for(int i=1;i<=20;i++){
            const float t=i/20.f;
            const int seg=(int)(t*3.f);const float local=t*3.f-seg;
            const int a=std::min(2,seg),b=a+1;
            float x=paths[p][a][0]+(paths[p][b][0]-paths[p][a][0])*local;
            float y=paths[p][a][1]+(paths[p][b][1]-paths[p][a][1])*local;
            const float jitter=(i==20?0.f:(noise01((float)(tick*17+p*1000+i*13))-.5f)*5.f);
            x+=jitter*.35f;y-=jitter;
            const ImVec2 next=v.p(x,y);
            v.dl->AddLine(prev,next,colour(110,205,255,.42f,v.opacity),3.2f*v.scale);
            v.dl->AddLine(prev,next,colour(255,255,255,.8f,v.opacity),.9f*v.scale);
            prev=next;
        }
    }
}
static View frame_piece_view(const View &base,float cx,float cy,float vx,float vy,float spin,float delay,double t) {
    View out=base;
    const float age=(float)t-delay;
    if(age<0.f){out.opacity=base.opacity;return out;}
    const float k=clamp01(1.f-age/1.15f);
    out.transformed=true;out.cx=cx;out.cy=cy;
    out.dx=vx*age;out.dy=vy*age+280.f*age*age;
    out.angle=spin*(base.right?-1.f:1.f)*age;out.opacity*=age>.6325f?k:1.f;
    return out;
}
static void draw_frame_sparks(const View &v,float x,float y,double age,int seed) {
    if(age<0.0||age>.6)return;
    for(int i=0;i<8;i++){
        const float sd=(float)(seed+i*5);
        const float life=.4f+noise01(sd)*.45f;
        if(age>=life)continue;
        const float a=noise01(sd+1.f)*6.2831853f;
        const float speed=60.f+noise01(sd+2.f)*170.f;
        const float vx=std::cos(a)*speed,vy=std::sin(a)*speed;
        const float px=x+vx*(float)age,py=y+vy*(float)age+180.f*(float)age*(float)age;
        const float qx=px-vx*.045f,qy=py-(vy+360.f*(float)age)*.045f;
        const float k=(float)age/life;
        v.line(qx,qy,px,py,colour(255,(int)(250-180*k),(int)(200-180*k),1-k*k,v.opacity),(2.4f-1.4f*k));
    }
}
static void draw_exploding_side(const View &base,const FpSide &s,bool right,double t,double now) {
    if(t<0.0||t>1.5)return;
    const float dir=right?-1.f:1.f;
    if(t<.3){
        const float k=1.f-(float)t/.3f;
        const ImVec2 center=base.p(38,42);
        base.dl->AddCircleFilled(center,95.f*base.scale*(1.2f-.5f*k),
            colour(255,250,225,.9f*k,base.opacity),48);
    }
    if(t<.7){
        const float k=(float)t/.7f;
        base.dl->AddCircle(base.p(38,42),(10.f+150.f*k)*base.scale,
            colour(255,215,130,1.f-k,base.opacity),48,(4.5f-3.5f*k)*base.scale);
    }
    // Each structural piece follows the original Lua FR velocity, spin and delay.
    View head=frame_piece_view(base,38,42,-70,-150,-5.5f,0,t);
    draw_head_frame(head);
    draw_frame_sparks(base,38,42,t,317);
    View window=frame_piece_view(base,38,38,20,-190,0,.02f,t);
    const float aperture[6][2]={{29,25.5f},{54,25.5f},{50,46},{40,50},{22,50.5f},{13,45.5f}};
    window.polygon(aperture,6,colour(14,16,68,1,window.opacity));
    draw_portrait(window,s,setting("iw_hud_portraits",1)!=0,setting("iw_hud_portrait_zoom",90),0,t+1.25);
    draw_frame_sparks(base,38,38,t-.02,329);
    View blast=frame_piece_view(base,32,55,-90,40,7,.05f,t);
    for(int i=0;i<3;i++){
        const float x0=13.f+i*18.5f,x1=x0+18.5f;
        blast.line(x0,54.2f+i*.7f,x1,55.2f+i*.7f,colour(10,52,30,1,blast.opacity),3.f);
        blast.line(x0,54.2f+i*.7f,x1,55.2f+i*.7f,colour(90,230,120,.9f,blast.opacity),1.5f);
    }
    draw_frame_sparks(base,32,55,t-.05,341);
    View top=frame_piece_view(base,110,30,110,-170,3.5f,.08f,t);
    const float topPoly[4][2]={{54.3f,24},{168.4f,24},{165,37.5f},{51.7f,37.5f}};
    draw_steel_poly(top,topPoly,4);
    top.line(49.7f,22,169,22,colour(214,221,229,1,top.opacity),3.2f);
    draw_frame_sparks(base,110,30,t-.08,353);
    View kiPlate=frame_piece_view(base,80,42,50,70,-4.5f,.10f,t);
    const float kiPoly[5][2]={{52.5f,33},{146,33},{143.5f,42.5f},{137,50},{49,50}};
    draw_steel_poly(kiPlate,kiPoly,5);
    draw_frame_sparks(base,80,42,t-.10,365);
    View cells=frame_piece_view(base,146,25,140,-210,9,.14f,t);
    const int left=s.m[s.active>=0&&s.active<FP_MEMBERS?s.active:0].hp>0?
        std::min(7,(s.m[s.active>=0&&s.active<FP_MEMBERS?s.active:0].hp+9999)/10000):0;
    for(int i=0;i<7;i++)cells.rect(132.6f+i*4.55f,23.1f,3.f,2.5f,
        colour(i<left?(i==0?235:i==1?245:80):8,i<left?(i==0?60:i==1?215:205):12,
                i<left?(i==0?45:i==1?40:100):12,1,cells.opacity),.35f);
    draw_frame_sparks(base,146,25,t-.14,377);
    for(int i=0;i<10;i++){
        const bool blue=i>=5;const int j=blue?i-5:i;
        const float x=blue?108.3f+j*6.7f:62.f+j*8.9f;
        const float h=blue?7.125f:12.5f,w=blue?5.8f:7.f,lean=2.4f*h/12.5f;
        const float cx=x+(lean+w)*.5f,cy=34.3f+h*.5f;
        const float vx=(noise01((float)(i*3+1))-.5f)*220.f;
        const float vy=-(60.f+noise01((float)(i*3+2))*170.f);
        const float spin=(noise01((float)(i*3+3))-.5f)*18.f;
        View cell=frame_piece_view(base,cx,cy,vx,vy,spin,.04f+.025f*i,t);
        const float poly[4][2]={{x+lean,34.3f},{x+w+lean,34.3f},{x+w,34.3f+h},{x,34.3f+h}};
        cell.polygon(poly,4,colour(245,225,20,1,cell.opacity));
        draw_frame_sparks(base,cx,cy,t-(.04+.025*i),390+i*9);
    }
    if(setting("iw_hud_extras",1)){
        View extras=frame_piece_view(base,143.5f,44.3f,0,110,6,.12f,t);
        const int cols[4][3]={{232,70,52},{70,200,255},{120,150,255},{255,210,60}};
        for(int i=0;i<4;i++){
            const int st=(s.statMask&(1<<i))?((s.statUp&(1<<i))?1:-1):0;
            const float x=122.5f+i*10.9f;
            extras.rect(x,38.8f,9.4f,10.2f,colour(8,16,36,.85f,extras.opacity));
            extras.line(x,38.8f,x+9.4f,38.8f,colour(cols[i][0],cols[i][1],cols[i][2],st?1:.25f,extras.opacity),.8f);
        }
        draw_frame_sparks(base,143.5f,44.3f,t-.12,455);
    }
    if(setting("iw_hud_team",1)&&s.count>=2){
        View tray=frame_piece_view(base,80,80,-30,130,0,.06f,t);
        draw_team_tray_base(tray,s,right);
        draw_team_cards(tray,s);
        draw_frame_sparks(base,80,80,t-.06,477);
    }
}
static void draw_side(const FpState &state,int sideIndex,bool right,float ox,float oy,float scale,float opacity,double now) {
    const FpSide &s=state.side[sideIndex];
    if (!s.found) return;
    update_anim(sHudAnim[sideIndex],s,now);
    HudSideAnim &anim=sHudAnim[sideIndex];
    const double deathAge=anim.deathAt>=0?now-anim.deathAt:-1;
    if(deathAge>=1.25&&!anim.boomSent){
        anim.boomSent=true;
        if(setting("iw_hud_boom",1))Port_InfiniteWorldHudBoomRequest(sideIndex,setting("iw_hud_boom_vol",80));
    }
    const float frameFade=deathAge>1.25?1.f-clamp01((float)(deathAge-1.25)/1.15):1.f;
    opacity*=frameFade;
    View v(ImGui::GetBackgroundDrawList(),ox,oy,scale,opacity,right);
    View trayView=v;
    draw_team_tray_base(trayView,s,right);
    const int lift=setting("iw_hud_lift",11);
    v.oy -= lift*scale;
    const bool portraits=setting("iw_hud_portraits",1)!=0;
    // Portrait window first; the steel is scan-filled around its exact polygonal aperture.
    const float aperture[6][2]={{29,25.5f},{54,25.5f},{50,46},{40,50},{22,50.5f},{13,45.5f}};
    v.polygon(aperture,6,colour(right?70:14,right?22:16,right?60:68,1,opacity));
    draw_portrait(v,s,portraits,setting("iw_hud_portrait_zoom",90),
                  s.active>=0&&s.active<FP_MEMBERS?s.m[s.active].hp:0,deathAge);
    draw_head_frame(v);
    // Metallic top plate and its highlight.
    const float top[4][2]={{54.3f,24},{168.4f,24},{165,37.5f},{51.7f,37.5f}};
    draw_steel_poly(v,top,4);
    v.line(49.7f,22,169,22,colour(214,221,229,1,opacity),3.2f);
    v.line(169,22,165,37.5f,colour(24,40,50,.95f,opacity),.9f);
    v.line(55,24.8f,166.8f,24.8f,colour(238,244,250,.42f,opacity),.55f);
    const float kiPlate[5][2]={{52.5f,33},{146,33},{143.5f,42.5f},{137,50},{49,50}};
    draw_steel_poly(v,kiPlate,5);
    // Health track, trail and seven reserves.
    const float hp=s.active>=0&&s.active<FP_MEMBERS?std::max(0,s.m[s.active].hp):0;
    const int reserves=hp>0?std::min(7,static_cast<int>((hp+9999.f)/10000.f)):0;
    const float fraction=hp>0?clamp01((hp-(reserves-1)*10000)/10000.f):0.f;
    const float trailFraction=hp>0?clamp01((anim.hpTrail-(reserves-1)*10000)/10000.f):0.f;
    const bool fromPortrait=setting("iw_hud_drain",1)!=0;
    const int leftKind=reserves;
    const ImU32 slot=leftKind==1?colour(52,12,12,1,opacity):leftKind==2?colour(52,44,8,1,opacity):colour(10,45,30,1,opacity);
    v.polygon(kHealthSlot,4,slot);
    if(setting("iw_hud_trail",1)&&trailFraction>fraction+.001f){
        const float a=fromPortrait?fraction:1.f-trailFraction;
        const float b=fromPortrait?trailFraction:1.f-fraction;
        const ImU32 trailTop=leftKind==1?colour(255,235,220,.96f,opacity):colour(230,60,30,.96f,opacity);
        const ImU32 trailBottom=leftKind==1?colour(200,100,80,.96f,opacity):colour(150,20,10,.96f,opacity);
        draw_health_span(v,a,b,trailTop,trailBottom);
    }
    const float a=fromPortrait?0.f:1.f-fraction;
    const float b=fromPortrait?fraction:1.f;
    const float pulse=leftKind==1?.82f+.18f*std::sin((float)now*10):1.f;
    const ImU32 hpColour=leftKind==1?colour(232,44,32,pulse,opacity):
                         leftKind==2?colour(245,210,25,1,opacity):colour(20,180,35,1,opacity);
    draw_health_span(v,a,b,hpColour,hpColour);
    if(deathAge>=0) draw_health_explosion(v,anim,deathAge,setting("iw_hud_drain",1)==1);
    if(deathAge>=1.25){
        draw_exploding_side(v,s,right,deathAge-1.25,now);
        return;
    }
    for(int i=0;i<7;i++){
        const float x=132.6f+i*4.55f;
        v.rect(x,23.1f,3.f,2.5f,colour(i<reserves?(i==0?235:i==1?245:80):8,
            i<reserves?(i==0?60:i==1?215:205):12,i<reserves?(i==0?45:i==1?40:100):12,1,opacity),.35f);
    }
    // Blast stock curve.
    const float blastMax=s.blastMax>0?(float)s.blastMax:100000.f;
    const float blast=clamp01((float)s.blast/blastMax);
    for(int i=0;i<3;i++){
        float x0=13.f+i*18.5f,x1=x0+18.5f;
        v.line(x0,54.2f+i*.7f,x1,55.2f+i*.7f,colour(10,52,30,1,opacity),3.f);
        v.line(x0,54.2f+i*.7f,x0+(x1-x0)*blast,54.2f+i*.7f+(1.f*.7f)*blast,
               colour(90,230,120,1,opacity),2.f);
    }
    // Ten independently filled Ki cells: five yellow, five blue max-power cells.
    const float kiMax=s.kiMax>0?(float)s.kiMax:100000.f;
    const float normal=s.poweredUp?1.f:clamp01((float)s.ki/kiMax);
    const float blue=clamp01((float)s.maxPower/30000.f);
    for(int i=0;i<10;i++){
        const bool isBlue=i>=5; const int j=isBlue?i-5:i;
        const float x=isBlue?108.3f+j*6.7f:62.f+j*8.9f;
        const float h=isBlue?7.125f:12.5f, w=isBlue?5.8f:7.f;
        const float lean=2.4f*h/12.5f, y0=34.3f, y1=y0+h;
        const float fill=clamp01((isBlue?blue:normal)*5.f-j);
        const float trailFill=(!isBlue&&!s.poweredUp)?clamp01((anim.kiTrail/kiMax)*5.f-j):fill;
        const float outer[4][2]={{x+lean,y0},{x+w+lean,y0},{x+w,y1},{x,y1}};
        v.polygon(outer,4,colour(6,8,16,1,opacity));
        if(trailFill>fill+.001f){
            const float ty=y1-h*trailFill,tx=x+lean*trailFill;
            const float trail[4][2]={{tx,ty},{tx+w,ty},{x+w,y1},{x,y1}};
            v.polygon(trail,4,colour(230,40,30,.95f,opacity));
        }
        if(fill>.001f){
            const float fy=y1-h*fill,fx=x+lean*fill;
            const float pulse=(!isBlue&&!s.poweredUp&&normal>=.999f)?.9f+.1f*std::sin((float)now*9.f):1.f;
            const ImU32 topCol=isBlue||s.poweredUp?colour((int)(120*pulse),(int)(215*pulse),255,1,opacity):colour((int)(255*pulse),(int)(252*pulse),(int)(40*pulse),1,opacity);
            const ImU32 botCol=isBlue||s.poweredUp?colour(40,125,255,1,opacity):colour(240,232,10,1,opacity);
            const float filled[4][2]={{fx,fy},{fx+w,fy},{x+w,y1},{x,y1}};
            v.polygon(filled,4,topCol);v.line(fx,fy,fx+w,fy,botCol,.65f);
            if(s.chargeHeld&&!s.poweredUp&&fill<.999f&&!isBlue){
                const float phase=std::fmod((float)now*1.7f-j*.13f+10.f,1.f);
                const float fa=phase*fill,fb=std::min(fill,fa+.22f);
                if(fb>fa){
                    const float sy1=y1-h*fb,sy0=y1-h*fa,sx1=x+lean*fb,sx0=x+lean*fa;
                    const float shimmer[4][2]={{sx1,sy1},{sx1+w,sy1},{sx0+w,sy0},{sx0,sy0}};
                    v.polygon(shimmer,4,colour(255,255,255,.45f*std::sin(phase*3.14159f),opacity));
                }
            }
        }
        v.line(x+lean,y0,x+w+lean,y0,colour(4,6,10,.9f,opacity),.65f);
        v.line(x+w+lean,y0,x+w,y1,colour(4,6,10,.9f,opacity),.65f);
        v.line(x+w,y1,x,y1,colour(4,6,10,.9f,opacity),.65f);
        v.line(x,y1,x+lean,y0,colour(4,6,10,.9f,opacity),.65f);
    }
    if(setting("iw_hud_lightning",1)){
        const bool fullKi=s.ki>=kiMax-1;
        if(s.poweredUp||(fullKi&&s.chargeHeld&&s.maxPower>0)) draw_lightning(v,now,true);
    }
    // Status modifiers: four slanted cells with the same directional arrows as the Lua HUD.
    if(setting("iw_hud_extras",1)){
        const int cols[4][3]={{232,70,52},{70,200,255},{120,150,255},{255,210,60}};
        const char *letters[4]={"A","S","D","K"};
        ImFont *font=Ui_FontBold();
        for(int i=0;i<4;i++){
            const int st=(s.statMask&(1<<i))?((s.statUp&(1<<i))?1:-1):0;
            const float x=122.5f+i*10.9f,w=9.4f,y0=38.8f,y1=49.0f;
            const float cell[4][2]={{x+1.2f,y0},{x+w+1.2f,y0},{x+w,y1},{x,y1}};
            v.polygon(cell,4,colour(8,16,36,st?.88f:.55f,opacity));
            const ImU32 border=colour(cols[i][0],cols[i][1],cols[i][2],st?.95f:.25f,opacity);
            v.line(x+1.2f,y0,x+w+1.2f,y0,border,.8f);
            v.line(x+w+1.2f,y0,x+w,y1,border,.8f);
            v.line(x+w,y1,x,y1,border,.8f);
            v.line(x,y1,x+1.2f,y0,border,.8f);
            if(font){
                const float fs=6.6f*scale;
                const ImVec2 center=v.p(x+w*.5f+.5f,y1-2.2f);
                const float tw=text_width(font,fs,letters[i]);
                v.dl->AddText(font,fs,ImVec2(center.x-tw*.5f,center.y-fs),
                    colour(st?255:150,st?255:160,st?255:175,st?1.f:.55f,opacity),letters[i]);
            }
            if(st){
                const bool up=st>0;const float ax=x+w-1.2f,ay=up?y0+2.2f:y1-2.2f,d=up?-1.f:1.f;
                const float arrow[3][2]={{ax,ay+d*1.7f},{ax+1.7f,ay-d*1.3f},{ax-1.7f,ay-d*1.3f}};
                v.polygon(arrow,3,colour(up?92:255,up?255:75,up?122:58,1,opacity));
            }
        }
    }
    draw_team_cards(trayView,s);
    // Infinite World combo counter, damage and short event notices.
    if(setting("iw_hud_combo",1)){
        ImFont *font=Ui_FontBold();
        if(font){
            const HudSideAnim &a=anim;
            const float u=scale*281.f/448.f;
            const float sx=(float)setting("iw_hud_combo_x",0)*281.f/448.f;
            const float sy=(float)setting("iw_hud_combo_y",0)*281.f/448.f;
            const float edge=7.f+sx;
            const char *locale=MenuTranslation_Locale();
            const bool spanish=locale&&std::strncmp(locale,"es",2)==0;
            const bool portuguese=locale&&std::strncmp(locale,"pt",2)==0;
            const float in=a.comboOn?clamp01((float)((now-a.comboAt)/.15)):
                1.f-clamp01((float)((now-a.comboOutAt)/.25));
            if(in>.001f){
                const float slide=(1.f-in)*40.f;
                const float pop=1.f+.22f*(1.f-clamp01((float)((now-a.popAt)/.18)));
                char hits[16];std::snprintf(hits,sizeof(hits),"%d",std::min(999,a.hits));
                const char *hitsWord=spanish?"¡GOLPES!":(portuguese?"GOLPES!":"HITS!");
                const float numberSize=27.f*u*pop,wordSize=19.5f*u;
                const float numberW=text_width(font,numberSize,hits),wordW=text_width(font,wordSize,hitsWord);
                const float numberH=text_height(font,numberSize,hits),wordH=text_height(font,wordSize,hitsWord);
                const float gap=2.5f*u;
                const ImVec2 anchor=v.p(right?edge+slide:edge-slide,(151.5f+21.3f+sy)*281.f/448.f);
                const float groupW=numberW+gap+wordW;
                const float left=right?anchor.x-groupW:anchor.x;
                const float outlineN=numberSize*.09f,outlineW=wordSize*.09f;
                const ImU32 nLine=colour(86,34,0,in,opacity),wLine=colour(10,18,70,in,opacity);
                if(right){
                    outlined_gradient_text(v.dl,font,wordSize,ImVec2(left,anchor.y-wordH),hitsWord,colour(236,246,255,in,opacity),colour(104,156,236,in,opacity),wLine,outlineW);
                    outlined_gradient_text(v.dl,font,numberSize,ImVec2(left+wordW+gap,anchor.y-numberH),hits,colour(255,236,130,in,opacity),colour(255,140,18,in,opacity),nLine,outlineN);
                }else{
                    outlined_gradient_text(v.dl,font,numberSize,ImVec2(left,anchor.y-numberH),hits,colour(255,236,130,in,opacity),colour(255,140,18,in,opacity),nLine,outlineN);
                    outlined_gradient_text(v.dl,font,wordSize,ImVec2(left+numberW+gap,anchor.y-wordH),hitsWord,colour(236,246,255,in,opacity),colour(104,156,236,in,opacity),wLine,outlineW);
                }
                if(a.damageTo>0.f){
                    const float age=a.damageDuration>0?clamp01((float)((now-a.damageAt)/a.damageDuration)):1.f;
                    const float dmg=a.damageFrom+(a.damageTo-a.damageFrom)*(age*age*(3.f-2.f*age));
                    char raw[24],spaced[48];std::snprintf(raw,sizeof(raw),"%d",(int)std::min(99999.f,dmg+.5f));
                    size_t n=0;for(size_t i=0;raw[i]&&n+2<sizeof(spaced);i++){spaced[n++]=raw[i];if(raw[i+1])spaced[n++]=' ';}spaced[n]='\\0';
                    const char *damageWord=spanish?"DAÑO":(portuguese?"DANO":"DAMAGE");
                    const float digitsSize=22.f*u,damageWordSize=20.f*u;
                    const float digitsW=text_width(font,digitsSize,spaced),damageWordW=text_width(font,damageWordSize,damageWord);
                    const float digitsH=text_height(font,digitsSize,spaced),damageWordH=text_height(font,damageWordSize,damageWord);
                    const ImVec2 da=v.p(right?edge+slide:edge-slide,(151.5f+41.7f+sy)*281.f/448.f);
                    const float total=digitsW+gap+damageWordW,dx=right?da.x-total:da.x;
                    const ImU32 dLine=colour(82,30,0,in,opacity),kLine=colour(0,40,50,in,opacity);
                    if(right){
                        outlined_gradient_text(v.dl,font,digitsSize,ImVec2(dx,da.y-digitsH),spaced,colour(255,204,84,in,opacity),colour(238,108,14,in,opacity),dLine,digitsSize*.09f);
                        outlined_gradient_text(v.dl,font,damageWordSize,ImVec2(dx+digitsW+gap,da.y-damageWordH),damageWord,colour(206,255,250,in,opacity),colour(86,206,198,in,opacity),kLine,damageWordSize*.09f);
                    }else{
                        outlined_gradient_text(v.dl,font,damageWordSize,ImVec2(dx,da.y-damageWordH),damageWord,colour(206,255,250,in,opacity),colour(86,206,198,in,opacity),kLine,damageWordSize*.09f);
                        outlined_gradient_text(v.dl,font,digitsSize,ImVec2(dx+damageWordW+gap,da.y-digitsH),spaced,colour(255,204,84,in,opacity),colour(238,108,14,in,opacity),dLine,digitsSize*.09f);
                    }
                }
            }
            const double msgAge=now-a.msgAt;
            if(a.msgAt>0&&msgAge<1.4){
                const float fade=msgAge<.1?clamp01((float)(msgAge/.1)):msgAge>1.3?clamp01((float)((1.4-msgAge)/.1)):1.f;
                static const char *es[5]={"¡CONTRAATAQUE!","¡PODER MÁXIMO!","FIJAR OBJETIVO","¡PRIMER ATAQUE!","¡IMPULSO!"};
                static const char *pt[5]={"CONTRA-ATAQUE!","PODER MÁXIMO!","FIXAR ALVO","PRIMEIRO ATAQUE!","IMPULSO!"};
                static const char *en[5]={"COUNTER!","MAX POWER!","LOCK ON","FIRST ATTACK!","BOOST!"};
                const int k=a.msg>=0&&a.msg<5?a.msg:0;
                const char *msg=spanish?es[k]:(locale&&std::strncmp(locale,"pt",2)==0?pt[k]:en[k]);
                const float ms=21.f*u;
                const float fit=190.f*u;
                const float textSize=std::min(ms,ms*fit/std::max(fit,text_width(font,ms,msg)));
                const float slide=(1.f-clamp01((float)(msgAge/.1)))*30.f;
                const ImVec2 ma=v.p(right?edge+slide:edge-slide,(151.5f+68.8f+sy)*281.f/448.f);
                const float width=text_width(font,textSize,msg);
                const ImVec2 pos(right?ImVec2(ma.x-width,ma.y-text_height(font,textSize,msg)):
                                   ImVec2(ma.x,ma.y-text_height(font,textSize,msg)));
                outlined_gradient_text(v.dl,font,textSize,pos,msg,colour(240,246,255,fade,opacity),
                              colour(118,160,236,fade,opacity),colour(8,16,60,fade,opacity),textSize*.09f);
            }
        }
    }
}

} // namespace

extern "C" void InfiniteWorldHud_FontWarm(void) {
    if (!Port_InfiniteWorldHudNativeActive() || gUiPresentH <= 0) return;
    ImFont *font = Ui_FontBold();
    if (!font) return;
    const float scale = (float)gUiPresentH / kRefH;
    (void)font->GetFontBaked(7.0f * scale);
    (void)font->GetFontBaked(9.5f * scale);
    (void)font->GetFontBaked(12.3f * scale);
    (void)font->GetFontBaked(14.0f * scale);
    (void)font->GetFontBaked(15.0f * scale);
    (void)font->GetFontBaked(17.0f * scale);
}
extern "C" int Port_InfiniteWorldHudNativeActive(void) {
    return setting("iw_mode_on",0) && setting("iw_hud_on",1) && setting("iw_hud_native_on",0);
}
extern "C" void InfiniteWorldHud_Draw(void) {
    if(!Port_InfiniteWorldHudNativeActive()||gUiPresentW<=0||gUiPresentH<=0) {
        sHudAnim[0]=HudSideAnim{};sHudAnim[1]=HudSideAnim{};return;
    }
    FpState state;
    if(!PortPanels_Read(&state)||!state.battle||!state.gauges||state.mode==7) {
        sHudAnim[0]=HudSideAnim{};sHudAnim[1]=HudSideAnim{};return;
    }
    const float scale=(float)gUiPresentH/kRefH;
    const float ox=(float)gUiPresentX+((float)gUiPresentW-kRefW*scale)*.5f;
    const float oy=(float)gUiPresentY;
    const float opacity=(float)setting("iw_hud_opacity",100)/100.f;
    const bool swap=Port_HudSwap()!=0;
    ImDrawList *dl=ImGui::GetBackgroundDrawList();
    dl->PushClipRect(ImVec2((float)gUiPresentX,(float)gUiPresentY),
                     ImVec2((float)(gUiPresentX+gUiPresentW),(float)(gUiPresentY+gUiPresentH)),true);
    const double now=ImGui::GetTime();
    draw_side(state,swap?1:0,false,ox,oy,scale,opacity,now);
    draw_side(state,swap?0:1,true,ox,oy,scale,opacity,now);
    if(setting("iw_hud_timer",1)){
        const float cx=ox+187.5f*scale,cy=oy+(30.f-setting("iw_hud_lift",11)+setting("iw_hud_timer_y",0)*.25f)*scale,r=17.8f*scale;
        dl->AddCircleFilled(ImVec2(cx,cy),r,colour(24,40,110,1,opacity),48);
        dl->AddCircle(ImVec2(cx,cy),r*.92f,colour(164,188,230,1,opacity),48,1.2f*scale);
        ImFont *font=Ui_FontBold();
        if(font){
            char time[16];
            const int value=state.timerSet&&state.timer>=0?state.timer:-1;
            if(value<0) std::snprintf(time,sizeof(time),"∞");
            else std::snprintf(time,sizeof(time),"%d",value);
            const float size=15.f*scale;
            ImVec2 ts=font->CalcTextSizeA(size,FLT_MAX,0,time);
            dl->AddText(font,size,ImVec2(cx-ts.x*.5f,cy-ts.y*.5f),colour(106,247,255,1,opacity),time);
        }
    }
    dl->PopClipRect();
}
