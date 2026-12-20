/*
 * Script mods and native presentation cameras, the game's side (Lua scripts: port/src/gs/mods.c; docs/port/mods.md).
 * Once per blank on the game's thread this file reads what the scripts and native camera need beyond the gauges
 * (fight_panels.c reads those): where each fighter is. The camera hook in src/battle/btl_cam.c (BtlCam_UpdateView)
 * hands the view pose to optional Lua camera hooks and the native Infinite World 2D camera before it is drawn.
 *
 * That pose is only drawn: nothing of the fight reads it back (include/battle/btl_char_cam.h: only
 * BtlCharApi_GetCamPose reads ChrCam.pos / rot; stick movement goes by ChrCam.yaw), and the game builds the view
 * from the fighter camera again at the start of the next frame. The other readers of the view are drawing, effects
 * and sound (include/battle/btl_cam.h). Blanks run again after a rollback, and self-check runs (BT3_SYNCTEST), get
 * the game's pose as it is. Cuts, fixed and frozen cameras are flagged in ModsCam.cut; the native 2D camera follows
 * its explicit cinematic/grab settings before changing those views.
 *
 * Nothing here draws a game random number or writes anything but that view. This file's variables are not game
 * state (port/tools/make_state.py).
 */
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>


#include "gs/mods.h"
#include "gs/fight_panels.h"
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
extern int Port_NetSession(void), Port_NetActive(void);
extern volatile int gUiPresentW, gUiPresentH;

#define CHR_POSE 0x10        /* include/battle/btl_act_a.h: the pose block; pos at +0x00 */
#define POSE_YAW 0x94        /* ... heading yaw */
#define CHR_CAM_TARGET 0x450 /* include/battle/btl_char_cam.h: ChrCam target */

static ModsGame sGame;
static ModsCam sCam;
static int sCamOut;
static float sCamAspect = 16.0f / 9.0f;
static int sObstacle[2];
static int s2dEnabled, s2dSplitRequest, s2dSplitLeftSide;
static int s2dApplied[2];
static void native_2d_split_tick(void);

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

void PortMods_CameraAspect(float aspect) {
    if (isfinite(aspect) && aspect > 0.5f && aspect < 5.0f) sCamAspect = aspect;
}

void PortMods_GameTick(void) {
    int side;
    uint8_t GAME_PTR chr;

    if (gPortResim) {
        return;
    }
    s2dEnabled = Port_Setting("iw_mode_on", 0) != 0 && Port_Setting("iw_camera_2d_on", 1) != 0;
    memset(&sGame, 0, sizeof(sGame));
    if (gBtlChars != NULL && gBtlSeq != NULL) {
        for (side = 0; side < 2; side++) {
            chr = (uint8_t GAME_PTR)BtlChar_FindBySide(side);
            if (chr != NULL) {
                sGame.f[side].found = 1;
                rdf(sGame.f[side].pos, chr, CHR_POSE, 3);
                {   /* Match the camera mod's own height estimate: target is normally 0.7 fighter-heights above pos. */
                    float target[3];
                    rdf(target, chr, CHR_CAM_TARGET, 3);
                    sGame.f[side].height = fabsf(target[1] - sGame.f[side].pos[1]) / 0.7f;
                    if (!isfinite(sGame.f[side].height) || sGame.f[side].height < 0.5f || sGame.f[side].height > 100.0f) {
                        sGame.f[side].height = 1.0f;
                    }
                }
                rdf(&sGame.f[side].yaw, chr, CHR_POSE + POSE_YAW, 1);
            }
        }
        sGame.battle = sGame.f[0].found && sGame.f[1].found;
        sGame.stage = sGame.battle ? Battle_GetStage() : -1;
        sGame.split = sGame.battle && Battle_IsSplitScreen();
    }
    Mods_Tick();
    native_2d_split_tick();
}

int PortMods_Read(ModsGame *out) {
    memcpy(out, &sGame, sizeof(*out));
    return sGame.battle;
}

int PortMods_CamGet(ModsCam *out) {
    memcpy(out, &sCam, sizeof(*out));
    out->obstacle = sCam.side >= 0 && sCam.side < 2 ? sObstacle[sCam.side] : 0;
    return 1;
}

void Port_ModsCamObstacle(int side, int hit) {
    if (side >= 0 && side < 2) sObstacle[side] = hit != 0;
}

void PortMods_CamSet(const ModsCam *cam) {
    memcpy(sCam.pos, cam->pos, sizeof(sCam.pos));
    memcpy(sCam.rot, cam->rot, sizeof(sCam.rot));
    sCamOut = 1;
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
    if (side < 0 || side >= 2) return 0;
    if (!sCollide[side]) sObstacle[side] = 0;
    return sCollide[side];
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



/* Native translation of examples/mods/camara_2d_eventos. All state is presentation-only:
   the game camera pose is copied into BtlCam's view and is never written back to the fighter. */
typedef struct Native2DSideState {
    int have, split, goalYawValid;
    float goalYaw, look[3], dist, yaw, zoom;
} Native2DSideState;

typedef struct Native2DNeed {
    float A, d;
} Native2DNeed;

static Native2DSideState s2dSide[2];
static float s2dSharedYaw, s2dBaseYaw, s2dSplitYaw;
static int s2dSharedYawValid, s2dBaseYawValid, s2dSplitYawValid;
static int s2dAvoid, s2dSharedLeftSide;

#define NATIVE_2D_PI 3.14159265358979323846f
#define NATIVE_2D_TAN_V (224.0f / 433.0f)

static void native_2d_reset(void) {
    memset(s2dSide, 0, sizeof(s2dSide));
    s2dSharedYaw = s2dBaseYaw = s2dSplitYaw = 0.0f;
    s2dSharedYawValid = s2dBaseYawValid = s2dSplitYawValid = 0;
    s2dAvoid = 0;
    s2dSharedLeftSide = s2dSplitLeftSide = 0;
    s2dSplitRequest = 0;
}

static void native_2d_split_tick(void) {
    float dx, dz, sep, h1, h2, h, farPct, nearPct, yaw, rx, rz, x1, x2, margin;
    int online;
    if (!s2dEnabled || !sGame.battle || !sGame.f[0].found || !sGame.f[1].found) {
        native_2d_reset();
        return;
    }

    online = Port_NetSession() || Port_NetActive();
    s2dSplitRequest = 0;
    s2dSplitLeftSide = 0;
    if (online) return;

    dx = sGame.f[1].pos[0] - sGame.f[0].pos[0];
    dz = sGame.f[1].pos[2] - sGame.f[0].pos[2];
    sep = sqrtf(dx * dx + dz * dz);
    h1 = sGame.f[0].height > 0.0f ? sGame.f[0].height : 1.0f;
    h2 = sGame.f[1].height > 0.0f ? sGame.f[1].height : 1.0f;
    h = fmaxf((h1 + h2) * 0.5f, 1.0f);

    farPct = (float)nc_clamp((float)Port_Setting("iw_camera_2d_split_far", 4100), 500.0f, 10000.0f);
    nearPct = (float)nc_clamp((float)Port_Setting("iw_camera_2d_split_near", 4000), 300.0f, 9500.0f);
    nearPct = fminf(nearPct, farPct - 100.0f);
    s2dSplitRequest = sGame.split ? sep > h * nearPct / 100.0f : sep > h * farPct / 100.0f;

    if (s2dSplitYawValid) {
        yaw = s2dSplitYaw;
    } else if (s2dSharedYawValid) {
        yaw = s2dSharedYaw;
    } else {
        return;
    }
    rx = cosf(yaw);
    rz = -sinf(yaw);
    x1 = sGame.f[0].pos[0] * rx + sGame.f[0].pos[2] * rz;
    x2 = sGame.f[1].pos[0] * rx + sGame.f[1].pos[2] * rz;
    margin = h * 0.12f;
    if (x2 - x1 > margin) {
        s2dSharedLeftSide = 0;
    } else if (x1 - x2 > margin) {
        s2dSharedLeftSide = 1;
    }
    s2dSplitLeftSide = s2dSharedLeftSide;
}

static void native_2d_needs(const float look[3], float yaw, float fillW, float H,
                            float aspect, float oy, const float p1[3], const float p2[3],
                            Native2DNeed out[4]) {
    const float tanH = NATIVE_2D_TAN_V * aspect;
    const float rx = cosf(yaw), rz = -sinf(yaw);
    const float fx = sinf(yaw), fz = cosf(yaw);
    const float marginW = H * 0.55f, marginV = H * 0.85f;
    const float *p[2] = {p1, p2};
    int j;
    for (j = 0; j < 2; ++j) {
        const float ox = p[j][0] - look[0];
        const float oz = p[j][2] - look[2];
        const float lat = ox * rx + oz * rz;
        const float depth = ox * fx + oz * fz;
        const float vy = (p[j][1] + oy) - look[1];
        out[j * 2].A = (fabsf(lat) + marginW) / (tanH * fillW);
        out[j * 2].d = depth;
        out[j * 2 + 1].A = (fabsf(vy) + marginV) / (NATIVE_2D_TAN_V * fillW);
        out[j * 2 + 1].d = depth;
    }
}

/* Returns 1 when it changed the view pose. */
static int native_2d_camera_apply(ModsCam *cam, float projectionAspect) {
    Native2DSideState *c;
    FpState fp;
    const ModsFighter *f1, *f2, *own;
    float oy, H, gx, gy, gz, gameDist, dx, dz, sep, flip, base, goalYaw, yaw;
    float look[3], dmin, dmax, k, aspect, fillW, goal, z;
    float nearPct, farPct, heightPct, splitZoom;
    int mode, smooth, collide, grabActive = 0, i;
    Native2DNeed needs[4];

    if (!s2dEnabled || cam->side < 0 || cam->side > 1 || !sGame.battle) return 0;
    c = &s2dSide[cam->side];
    f1 = &sGame.f[0];
    f2 = &sGame.f[1];
    own = &sGame.f[cam->side];
    if (!f1->found || !f2->found || !own->found) {
        c->have = 0;
        return 0;
    }

    if (cam->cut) {
        if (PortPanels_Read(&fp)) {
            const int a1 = fp.side[0].action, a2 = fp.side[1].action;
            grabActive = (a1 >= 0xB4 && a1 <= 0xBC) || a1 == 0xBE || a1 == 0xBF ||
                         (a2 >= 0xB4 && a2 <= 0xBC) || a2 == 0xBE || a2 == 0xBF;
        }
        if ((grabActive && !Port_Setting("iw_camera_2d_grab", 1)) ||
            (!grabActive && !Port_Setting("iw_camera_2d_cinematic", 1))) {
            c->have = 0;
            return 0;
        }
    }

    if (c->split != sGame.split) {
        c->have = 0;
        c->split = sGame.split;
    }

    oy = cam->target[1] - own->pos[1];
    H = fmaxf(fabsf(oy) / 0.7f, 1.0f);
    gx = cam->pos[0] - cam->target[0];
    gy = cam->pos[1] - cam->target[1];
    gz = cam->pos[2] - cam->target[2];
    gameDist = sqrtf(gx * gx + gy * gy + gz * gz);
    dx = f2->pos[0] - f1->pos[0];
    dz = f2->pos[2] - f1->pos[2];
    sep = sqrtf(dx * dx + dz * dz);

    flip = Port_Setting("iw_camera_2d_flip", 0) ? NATIVE_2D_PI : 0.0f;
    mode = (int)nc_clamp((float)Port_Setting("iw_camera_2d_sides", 1), 1.0f, 3.0f);
    if (sep > 1.0f) {
        base = atan2f(-dz, dx) + flip;
        if (mode == 3) base += NATIVE_2D_PI;
        if (mode == 1 && s2dBaseYawValid &&
            fabsf(nc_wrap(base + NATIVE_2D_PI - s2dBaseYaw)) < fabsf(nc_wrap(base - s2dBaseYaw))) {
            base += NATIVE_2D_PI;
        }
        base = nc_wrap(base);
        if (sGame.split) {
            if (!s2dSplitYawValid) {
                s2dSplitYaw = s2dSharedYawValid ? s2dSharedYaw : base;
                s2dSplitYawValid = 1;
            }
            goalYaw = s2dSplitYaw;
        } else {
            s2dSplitYawValid = 0;
            if (sep < H * 2.8f && cam->obstacle) s2dAvoid = 1;
            else if (sep > H * 3.0f) s2dAvoid = 0;
            goalYaw = nc_wrap(base + (s2dAvoid ? NATIVE_2D_PI : 0.0f));
            s2dBaseYaw = base;
            s2dBaseYawValid = 1;
        }
        c->goalYaw = goalYaw;
        c->goalYawValid = 1;
        s2dSharedYaw = goalYaw;
        s2dSharedYawValid = 1;
    }
    if (!c->goalYawValid) return 0;
    yaw = c->goalYaw;

    /* Use the narrower of the drawable picture and the projection's real frustum. This is deliberately
       conservative: the fit calculation must never assume more horizontal room than the renderer provides. */
    aspect = gUiPresentH > 0 && gUiPresentW > 0 ? (float)gUiPresentW / (float)gUiPresentH : 16.0f / 9.0f;
    if (isfinite(projectionAspect) && projectionAspect > 0.5f) {
        aspect = fminf(aspect, projectionAspect);
    }
    aspect = nc_clamp(aspect, 0.75f, 4.0f);
    nearPct = (float)nc_clamp((float)Port_Setting("iw_camera_2d_near", 100), 40.0f, 160.0f);
    farPct = (float)nc_clamp((float)Port_Setting("iw_camera_2d_far", 3000), 200.0f, 6000.0f);
    heightPct = (float)nc_clamp((float)Port_Setting("iw_camera_2d_height", 0), -50.0f, 50.0f);
    smooth = (int)nc_clamp((float)Port_Setting("iw_camera_2d_smooth", 60), 0.0f, 100.0f);
    collide = Port_Setting("iw_camera_2d_collide", 1) != 0;
    splitZoom = (float)nc_clamp((float)Port_Setting("iw_camera_2d_split_zoom", 100), 25.0f, 100.0f);
    k = 1.0f - ((float)smooth / 100.0f) * 0.9f;
    dmin = gameDist * nearPct / 100.0f;

    if (sGame.split) {
        look[0] = own->pos[0];
        look[1] = own->pos[1] + oy - (heightPct / 100.0f) * H;
        look[2] = own->pos[2];
        if (!c->have) {
            memcpy(c->look, look, sizeof(look));
            c->dist = dmin;
            c->yaw = yaw;
            c->zoom = 1.0f;
            c->have = 1;
        } else {
            for (i = 0; i < 3; ++i) c->look[i] += (look[i] - c->look[i]) * k;
            c->dist += (dmin - c->dist) * k;
            c->yaw = nc_wrap(c->yaw + nc_wrap(yaw - c->yaw) * k);
        }
        /* In a split view each camera must fit its own complete fighter, not merely reuse the
           original game's distance. This also protects the vertical framing on narrow viewports. */
        fillW = 0.97f;
        native_2d_needs(c->look, c->yaw, fillW, H, aspect, oy, own->pos, own->pos, needs);
        goal = dmin;
        for (i = 0; i < 4; ++i) goal = fmaxf(goal, needs[i].A - needs[i].d);
        c->dist = fmaxf(c->dist, goal);
        cam->pos[0] = c->look[0] - sinf(c->yaw) * c->dist;
        cam->pos[1] = c->look[1];
        cam->pos[2] = c->look[2] - cosf(c->yaw) * c->dist;
        cam->zoom = splitZoom / 100.0f;
        cam->rot[0] = 0.0f;
        cam->rot[1] = c->yaw;
        cam->rot[2] = 0.0f;
        cam->collide = collide;
        return 1;
    }

    look[0] = (f1->pos[0] + f2->pos[0]) * 0.5f;
    look[1] = (f1->pos[1] + f2->pos[1]) * 0.5f + oy - (heightPct / 100.0f) * H;
    look[2] = (f1->pos[2] + f2->pos[2]) * 0.5f;
    dmax = dmin * farPct / 100.0f;
    fillW = (float)nc_clamp((float)Port_Setting("iw_camera_2d_fill", 70), 40.0f, 95.0f) / 100.0f;
    native_2d_needs(look, yaw, fillW, H, aspect, oy, f1->pos, f2->pos, needs);
    goal = dmin;
    for (i = 0; i < 4; ++i) goal = fmaxf(goal, needs[i].A - needs[i].d);

    if (!c->have) {
        memcpy(c->look, look, sizeof(look));
        c->dist = goal;
        c->yaw = yaw;
        c->zoom = 1.0f;
        c->have = 1;
    } else {
        for (i = 0; i < 3; ++i) c->look[i] += (look[i] - c->look[i]) * k;
        c->dist += (goal - c->dist) * k;
        c->yaw = nc_wrap(c->yaw + nc_wrap(yaw - c->yaw) * k);
    }

    native_2d_needs(c->look, c->yaw, 0.97f, H, aspect, oy, f1->pos, f2->pos, needs);
    for (i = 0; i < 4; ++i) c->dist = fmaxf(c->dist, needs[i].A - needs[i].d);
    c->dist = fmaxf(c->dist, dmin);

    z = 1.0f;
    if (c->dist > dmax) {
        c->dist = dmax;
        for (i = 0; i < 4; ++i) {
            if (needs[i].A > 0.0f) z = fminf(z, (dmax + needs[i].d) / needs[i].A);
        }
        /* Do not stop at 25%: at extreme separation that still crops the fighters.
           The automatic split-screen is the normal far-distance fallback; this is the safety margin. */
        z = nc_clamp(z, 0.01f, 1.0f);
        if (z <= 0.01001f) {
            /* If the user chose an unusually short maximum distance, keep the 1% zoom floor and
               exceed that soft distance cap only as much as required to keep both fighters visible. */
            for (i = 0; i < 4; ++i) {
                c->dist = fmaxf(c->dist, z * needs[i].A - needs[i].d);
            }
        }
    }
    if (z < c->zoom) c->zoom = z;
    else c->zoom += (z - c->zoom) * k;

    cam->pos[0] = c->look[0] - sinf(c->yaw) * c->dist;
    cam->pos[1] = c->look[1];
    cam->pos[2] = c->look[2] - cosf(c->yaw) * c->dist;
    cam->zoom = c->zoom;
    cam->rot[0] = 0.0f;
    cam->rot[1] = c->yaw;
    cam->rot[2] = 0.0f;
    cam->collide = collide;
    return 1;
}

int PortMods_2DCameraEnabled(void) { return s2dEnabled; }
int PortMods_2DCameraApplied(int side) { return side >= 0 && side < 2 ? s2dApplied[side] : 0; }
int PortMods_2DSplitRequest(void) { return s2dSplitRequest; }
int PortMods_2DSplitLeftSide(void) { return s2dSplitLeftSide; }

void Port_ModsCamera(int side, int objId, int pos, int rot) {
    static int synctest = -1;
    uint8_t GAME_PTR chr;
    int changed = 0;

    if (side >= 0 && side < 2) {
        sZoom[side] = 1000;
        sCollide[side] = 0;
        s2dApplied[side] = 0;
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
    sCam.obstacle = sObstacle[side];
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
    sCamOut = 0;
    if (Mods_WantCamera()) {
        Mods_Camera();
    }
    /* The native Infinite World camera is the final camera layer, replacing its former Lua on_camera hook. */
    if (s2dEnabled) {
        s2dApplied[side] = native_2d_camera_apply(&sCam, sCamAspect);
        changed |= s2dApplied[side];
    }
    if (changed || sCamOut) {
        wra((uint32_t)pos, sCam.pos, 3);
        wra((uint32_t)rot, sCam.rot, 3);
        sZoom[side] = (int)(sCam.zoom * 1000.0f + 0.5f);
        sCollide[side] = sCam.collide;
    }
}