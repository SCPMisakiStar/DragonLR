/*
 * Graphics Synthesizer, the capture side of the GPU back ends (gs_gpu.c: Vulkan, gs_gl.c: OpenGL).
 *
 * gs_core.c still decodes what the game sends and keeps GS memory; this file takes over at "a primitive with
 * the current GS registers": it records every primitive of the frame as a GsDraw (what to draw, where, with
 * which texture and which pipeline), decodes GS memory into ordinary RGBA textures and keeps them cached.
 * The back end replays the list at the end of the frame.
 *   render targets   one per GS frame-buffer address in use, GS_W x GS_H GS pixels at SCALE times the PS2's
 *                    resolution; the shared table holds the GS state, each back end its attachments
 *   textures         GS memory decoded to ordinary RGBA textures, cached by TEX0 / TEXA and the upload
 *                    generation of the pages they occupy; a frame buffer used as a texture is sampled directly
 *   blending         the GS equation ((A - B) * C >> 7) + D mapped onto blend factors, as a key of pure GS
 *                    state bits the back end turns into its own blend state
 *   alpha            1.0 = 0x80, so that "source alpha" blending needs no extra scaling
 * Not handled yet: a target sampled while it is being drawn to, region clamp / repeat, destination-alpha tests,
 * frame-buffer masks, 16-bit targets' precision.
 */
#include <pthread.h>
#include "../port_thread.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <SDL3/SDL.h>   /* the one window both back ends share */
#include "gs_internal.h"
#include "gs_draw.h"
#include "ui.h"         /* PortVideo and the window helpers */
#include "gs_texpack.h" /* texture packs (replacement textures) */
#include "../../include/plat_device.h"
#include "menu_text.h"  /* editable labels in the original menu texture slots */
#include "menu_labels.h"      /* European menu art and native language selector pictures */
#include "mods.h"             /* the look script mods ask for (bt3.look) */
#include "environment.h"      /* native environment state published by Lua mods */
#include <math.h>

/* Stage-name overlay: defined here (C) so both the renderer (gs_gpu.c) and the game's menu (menu_c_e.c) can
   reach them without C++ name mangling. Where they mean is in ui.h. */
volatile int gUiPresentX, gUiPresentY, gUiPresentW, gUiPresentH;
volatile int gUiNameX, gUiNameY, gUiNameW, gUiNameH;
volatile int gUiNameIdx = -1;
volatile int gUiNameReady;
volatile int gUiSongX, gUiSongY, gUiSongW, gUiSongH;
volatile int gUiSongIdx = -1;
volatile int gUiSongReady;
volatile int gUiSongLit; /* the added song's name is the one of the open music list (the game's second name style) */

extern int Port_Setting(const char *name, int def); /* plat_settings.c: the saved settings */
extern void Port_SettingSave(const char *name, int value);
extern int Port_IsWide(void);   /* plat_stub.c */
extern unsigned long long Port_BlankNs(void); /* plat_stub.c: 16.68 ms, less in an online session at 120% */
extern int Port_AspectMilli(void);
extern void Port_SetAspectMilli(int milli), Port_AudioRefresh(void), Port_SettingsWrite(void);
extern int gPortMenuMode;       /* headless.c: the menus are running */
extern int Port_MenusWide(void); /* plat_stub.c: the menu layout "Widescreen" */
extern int Port_PageAspectMilli(void); /* plat_stub.c: the shape of the page shown now (4:3 in the menus if asked for) */
extern int gPortMusicPercent, gPortSePercent, gPortVoicePercent, gPortStagePercent;

static void gs_texpack_apply_device_budget(void);

/* One coherent environment snapshot per emulated frame. The lock is not taken for every primitive. */
static PortEnvironmentState sEnvironmentFrameState;
static unsigned sEnvironmentFrame = ~0u;
static int sEnvironmentLoggedEnabled = -1;
static int sEnvironmentLoggedWeather = -1;
static void environment_uniform(Vu0Uniform *u) {
    if (sEnvironmentFrame != gGsFrame) {
        PortEnvironment_Read(&sEnvironmentFrameState);
        sEnvironmentFrame = gGsFrame;
        if (sEnvironmentLoggedEnabled != (sEnvironmentFrameState.enabled != 0) ||
            sEnvironmentLoggedWeather != (int)sEnvironmentFrameState.weather) {
            fprintf(stderr, "bt3: renderer environment %s (weather=%d, intensity=%.2f, time=%.2f)\n",
                    sEnvironmentFrameState.enabled ? "active" : "inactive",
                    (int)sEnvironmentFrameState.weather,
                    sEnvironmentFrameState.weather_intensity,
                    sEnvironmentFrameState.time_hours);
            sEnvironmentLoggedEnabled = sEnvironmentFrameState.enabled != 0;
            sEnvironmentLoggedWeather = (int)sEnvironmentFrameState.weather;
        }
    }
    memcpy(u->environment, sEnvironmentFrameState.ambient, 3 * sizeof(float));
    memcpy(u->fogColor, sEnvironmentFrameState.fog_color, 3 * sizeof(float));
    u->environment[3] = sEnvironmentFrameState.enabled ? 1.0f : 0.0f;
    /* Alpha enables overcast grading and suppresses projected shadows.
       Deep night uses the same shader flag so shadows disappear from 22:00 to 04:00
       even when the weather is clear. */
    u->fogColor[3] = sEnvironmentFrameState.enabled &&
        (sEnvironmentFrameState.weather == PORT_ENV_WEATHER_CLOUDY ||
         sEnvironmentFrameState.weather == PORT_ENV_WEATHER_RAIN ||
         sEnvironmentFrameState.weather == PORT_ENV_WEATHER_STORM ||
         sEnvironmentFrameState.weather == PORT_ENV_WEATHER_SNOW ||
         sEnvironmentFrameState.time_hours >= 22.0f ||
         sEnvironmentFrameState.time_hours < 4.0f) ? 1.0f : 0.0f;
    u->fogRange[0] = sEnvironmentFrameState.fog_start;
    u->fogRange[1] = sEnvironmentFrameState.fog_end;
    u->fogRange[2] = sEnvironmentFrameState.fog_density;
    u->fogRange[3] = sEnvironmentFrameState.enabled ? 1.0f : 0.0f;
    memcpy(u->sunColor, sEnvironmentFrameState.sun_color, 3 * sizeof(float));
    memcpy(u->sunDirection, sEnvironmentFrameState.sun_direction, 3 * sizeof(float));
    u->sunColor[3] = sEnvironmentFrameState.enabled ? 1.0f : 0.0f;
    u->sunDirection[3] = 0.0f;
}

/* Shared visual-particle budget. 100 keeps the original rate; lower values evenly
 * thin visual-only spawn requests without touching gameplay or simulation RNG. */
int Port_FxAllowSpawn(void) {
    /* Refresh once per emulated frame: the in-game slider can change this value
       while playing, without putting a settings lock on every particle request. */
    static int quality = -1;
    static unsigned int qualityFrame = ~0u;
    static unsigned int sequence;
    unsigned int slot;

    if (qualityFrame != gGsFrame) {
        quality = Port_Setting("fx_reduction", 100);
        if (quality < 0) quality = 0;
        if (quality > 100) quality = 100;
        qualityFrame = gGsFrame;
    }
    if (quality == 0) return 0;
    if (quality == 100) return 1;
    slot = sequence++ % 100;
    return slot < (unsigned int)quality;
}


static GsBackend *sBackend;

static int gs_verts_reserve(uint32_t needed);
static int gs_vu_verts_reserve(uint32_t needed);
static int gs_vu_idx_reserve(uint32_t needed);
static int gs_vu_uni_reserve(uint32_t needed);
static int gs_draws_reserve(uint32_t needed);

/* Pool request origin: 0 GS cache, 1 CLUT, 2 texture pack, 3 other. */
unsigned gDrawPoolCreateKind;

/* Android drivers can become unstable when hundreds of new GPU images are allocated in one frame.
   Spread first-use texture creation across frames; a skipped texture is not cached and is retried next frame. */
static int mobile_texture_create_budget(uint32_t w, uint32_t h, int format, int levels, unsigned kind) {
    static unsigned frame = ~0u, made, deferred;
    static uint64_t used;
    static unsigned limitCount, limitMB;
    uint64_t bytes = 0;
    uint32_t lw = w, lh = h;
    int level;
    if (kind != 0 && kind != 2) return 1; /* leave tiny CLUT and auxiliary textures alone */
    if (frame != gGsFrame) {
        const char *countEnv = getenv("BT3_TEX_CREATE_FRAME_COUNT");
        const char *mbEnv = getenv("BT3_TEX_CREATE_FRAME_MB");
        frame = gGsFrame;
        made = 0;
        deferred = 0;
        used = 0;
        if (limitCount == 0) {
            int n = countEnv != NULL ? atoi(countEnv) : 32;
            limitCount = (unsigned)(n < 1 ? 1 : n > 256 ? 256 : n);
        }
        if (limitMB == 0) {
            int n = mbEnv != NULL ? atoi(mbEnv) : 16;
            limitMB = (unsigned)(n < 1 ? 1 : n > 256 ? 256 : n);
        }
    }
    for (level = 0; level < (levels > 0 ? levels : 1); level++) {
        uint64_t levelBytes;
        if (format == 1) {
            levelBytes = (uint64_t)((lw + 3) / 4) * ((lh + 3) / 4) * 8;
        } else if (format == 2 || format == 3) {
            levelBytes = (uint64_t)((lw + 3) / 4) * ((lh + 3) / 4) * 16;
        } else {
            levelBytes = (uint64_t)lw * lh * 4;
        }
        if (bytes > UINT64_MAX - levelBytes) return 0;
        bytes += levelBytes;
        lw = lw > 1 ? lw / 2 : 1;
        lh = lh > 1 ? lh / 2 : 1;
    }
    if (made != 0 && (made >= limitCount || used + bytes > (uint64_t)limitMB * 1024 * 1024)) {
        deferred++;
#if defined(__ANDROID__)
        if (deferred == 1 || (deferred & 15u) == 0) {
            fprintf(stderr, "[media][texture-budget] defer frame=%u count=%u kind=%u size=%ux%u format=%d levels=%d made=%u/%u used=%llu request=%llu limit=%llu deferred=%u\n",
                    gGsFrame, deferred, kind, w, h, format, levels, made, limitCount,
                    (unsigned long long)used, (unsigned long long)bytes,
                    (unsigned long long)((uint64_t)limitMB * 1024 * 1024), deferred);
        }
#endif
        return 0;
    }
    made++;
    used += bytes;
    return 1;
}

static GsTex backend_tex_create_raw(uint32_t w, uint32_t h, int format, int levels, unsigned kind) {
    GsTex tex;
    gDrawPoolCreateKind = kind;
    tex = sBackend->texCreate(w, h, format, levels);
    gDrawPoolCreateKind = 0;
    if (tex == 0) {
        static unsigned failures;
        if (failures++ < 16 || (failures % 64u) == 0) {
            fprintf(stderr, "[media][texture] backend create failed size=%ux%u format=%d levels=%d kind=%u frame=%u\n",
                    w, h, format, levels, kind, gGsFrame);
        }
    }
    return tex;
}

static GsTex backend_tex_create(uint32_t w, uint32_t h, int format, int levels, unsigned kind) {
    if (!mobile_texture_create_budget(w, h, format, levels, kind)) return 0;
    return backend_tex_create_raw(w, h, format, levels, kind);
}

#if defined(__ANDROID__)
static void texture_fallback_log(const char *reason, uint64_t tex0, uint32_t w, uint32_t h, uint32_t bits) {
    static unsigned count;
    count++;
    if (count <= 64 || (count & 127u) == 0) {
        fprintf(stderr, "[media][texture] fallback=white reason=%s frame=%u tex0=%016llX size=%ux%u bits=%u count=%u\n",
                reason, gGsFrame, (unsigned long long)tex0, w, h, bits, count);
    }
}
#else
static void texture_fallback_log(const char *reason, uint64_t tex0, uint32_t w, uint32_t h, uint32_t bits) {
    (void)reason; (void)tex0; (void)w; (void)h; (void)bits;
}
#endif

/* Camera-relative weather billboards. Their vertices are reconstructed through the inverse
   stage projection, then submitted through the normal VU4 pipeline so the scene depth buffer
   rejects particles hidden by fighters and scenery. */
#define ENV_PARTICLE_MAX 512
#define ENV_PARTICLE_VIEWS 4
typedef struct EnvParticle {
    float x, y, depth, phase;
} EnvParticle;
typedef struct EnvGlassDrop {
    float x, y, speed, width, phase;
} EnvGlassDrop;
typedef struct EnvParticleView {
    int target;
    int scissor[4];
    int uniform;
    uint32_t draw_index;
    float inverse[16];
} EnvParticleView;
static EnvParticle sEnvParticles[ENV_PARTICLE_MAX];
#define ENV_GLASS_DROP_COUNT 10
static EnvGlassDrop sEnvGlassDrops[ENV_GLASS_DROP_COUNT];
static int sEnvGlassDropsReady;
static int sEnvParticlesReady;
static uint64_t sEnvParticlesLastNs;
static uint32_t sEnvParticleRandom = 0x6D2B79F5u;

#define ENV_RIPPLE_MAX 24
#define ENV_RIPPLE_TRI_MAX 128
#define ENV_RIPPLE_VIEWS 4
typedef struct EnvRipple { float x, y, z, age, life, size; unsigned flip; int active; } EnvRipple;
typedef struct EnvRippleView {
    float triangles[ENV_RIPPLE_TRI_MAX][9];
    int triangleCount;
    float camera[3];
    uint64_t queryNs, lastNs;
    float spawnAccumulator;
    EnvRipple ripples[ENV_RIPPLE_MAX];
} EnvRippleView;
static EnvRippleView sEnvRippleViews[ENV_RIPPLE_VIEWS];
static GsTex sEnvRippleTexture;
static GsBackend *sEnvRippleBackend;
static uint32_t sEnvRippleRandom = 0xA341316Cu;
extern int StgRain_Collect(float x, float y, float z, float radius, int maxTriangles, float *outTriangles);
static float env_ripple_random(void) {
    sEnvRippleRandom = sEnvRippleRandom * 1664525u + 1013904223u;
    return (float)(sEnvRippleRandom >> 8) * (1.0f / 16777216.0f);
}

static float env_particle_random(void) {
    sEnvParticleRandom = sEnvParticleRandom * 1664525u + 1013904223u;
    return (float)(sEnvParticleRandom >> 8) * (1.0f / 16777216.0f);
}

/* Invert a column-major 4x4 matrix (the same layout GLSL reads). */
static int env_matrix_inverse(const float *m, float out[16]) {
    double a[4][8];
    int r, col, k;
    for (r = 0; r < 4; r++) {
        for (col = 0; col < 4; col++) a[r][col] = m[col * 4 + r];
        for (col = 0; col < 4; col++) a[r][col + 4] = r == col ? 1.0 : 0.0;
    }
    for (col = 0; col < 4; col++) {
        int pivot = col;
        double best = fabs(a[col][col]);
        for (r = col + 1; r < 4; r++) {
            double v = fabs(a[r][col]);
            if (v > best) best = v, pivot = r;
        }
        if (best < 1.0e-10) return 0;
        if (pivot != col) {
            for (k = 0; k < 8; k++) {
                double v = a[col][k]; a[col][k] = a[pivot][k]; a[pivot][k] = v;
            }
        }
        {
            double d = a[col][col];
            for (k = 0; k < 8; k++) a[col][k] /= d;
        }
        for (r = 0; r < 4; r++) {
            double d;
            if (r == col) continue;
            d = a[r][col];
            for (k = 0; k < 8; k++) a[r][k] -= d * a[col][k];
        }
    }
    for (r = 0; r < 4; r++) {
        for (col = 0; col < 4; col++) out[col * 4 + r] = (float)a[r][col + 4];
    }
    return 1;
}

/* Convert a desired scene pixel and normalized depth back to a world-space VU4 vertex. */
static int env_particle_vertex(const float inverse[16], const Vu0Uniform *u, float px, float py, float depth,
                               float red, float green, float blue, float alpha, float *out) {
    float tx = 512.0f * (u->target[0] > 0.0f ? u->target[0] : 1.0f);
    float zmax = fabsf(u->misc[2]);
    float s[4], p[4];
    int r;
    if (tx <= 0.0f || zmax < 1.0f) return 0;
    s[0] = px + u->misc[0];
    s[1] = py + u->misc[1];
    s[2] = depth * zmax;
    s[3] = 1.0f;
    for (r = 0; r < 4; r++) {
        p[r] = inverse[r] * s[0] + inverse[4 + r] * s[1] + inverse[8 + r] * s[2] + inverse[12 + r] * s[3];
    }
    if (!isfinite(p[3]) || fabsf(p[3]) < 1.0e-6f) return 0;
    out[0] = p[0] / p[3]; out[1] = p[1] / p[3]; out[2] = p[2] / p[3]; out[3] = 1.0f;
    out[4] = red; out[5] = green; out[6] = blue; out[7] = alpha;
    out[8] = 0.0f; out[9] = 0.0f; out[10] = 1.0f; out[11] = 0.0f;
    return isfinite(out[0]) && isfinite(out[1]) && isfinite(out[2]);
}

static void env_particle_quad(const float inverse[16], const Vu0Uniform *u, float *vertices,
                              float x0, float y0, float x1, float y1, float depth,
                              float red, float green, float blue, float alpha) {
    const float xy[6][2] = {
        {x0, y0}, {x1, y0}, {x1, y1},
        {x0, y0}, {x1, y1}, {x0, y1}
    };
    int i;
    for (i = 0; i < 6; i++) {
        if (!env_particle_vertex(inverse, u, xy[i][0], xy[i][1], depth, red, green, blue, alpha,
                                 vertices + i * 12)) {
            memset(vertices + i * 12, 0, 12 * sizeof(float));
        }
    }
}

static void env_glass_drop_quad(const float inverse[16], const Vu0Uniform *u, float *vertices,
                                float cx, float cy, float width, float height, float depth,
                                float red, float green, float blue, float alpha) {
    const float xy[6][2] = {
        {cx, cy - height * 0.5f}, {cx - width * 0.5f, cy}, {cx + width * 0.5f, cy},
        {cx - width * 0.5f, cy}, {cx, cy + height * 0.5f}, {cx + width * 0.5f, cy}
    };
    int i;
    for (i = 0; i < 6; i++) {
        if (!env_particle_vertex(inverse, u, xy[i][0], xy[i][1], depth, red, green, blue, alpha,
                                 vertices + i * 12)) {
            memset(vertices + i * 12, 0, 12 * sizeof(float));
        }
    }
}

static void environment_particles_append(void) {
    PortEnvironmentState env;
    EnvParticleView views[ENV_PARTICLE_VIEWS];
    GsDraw particleDraws[ENV_PARTICLE_VIEWS];
    GsDraw glassDraws[ENV_PARTICLE_VIEWS];
    Vu0Uniform particleUniforms[ENV_PARTICLE_VIEWS];
    Vu0Uniform glassUniforms[ENV_PARTICLE_VIEWS];
    uint64_t now = SDL_GetTicksNS();
    float dt;
    int particleCount, viewCount = 0, i, j, lastWorld = -1, insertAt;
    uint32_t verticesPerView, indicesPerView;
    int isSnow, sceneEnabled, glassEnabled, glassSnow, glassCount, particleQuality;

    if (sBackend == NULL || !PortEnvironment_Read(&env) || !env.enabled ||
        env.weather != PORT_ENV_WEATHER_SNOW || env.weather_intensity < 0.05f || gGsMainFbp < 0) {
        return;
    }

    isSnow = env.weather == PORT_ENV_WEATHER_SNOW;
    sceneEnabled = isSnow ? Port_Setting("snow_particles", 1) : Port_Setting("rain_particles", 1);
    glassSnow = isSnow;
    glassEnabled = Port_Setting(isSnow ? "snow_glass_flakes" : "rain_glass_drops", isSnow ? 0 : 1);
    glassCount = glassEnabled ? (isSnow ? 8 : ENV_GLASS_DROP_COUNT) : 0;
    particleQuality = Port_Setting("weather_particle_quality", 100);
    if (particleQuality < 25) particleQuality = 25;
    if (particleQuality > 100) particleQuality = 100;
    /* Thin only visual particles; weather simulation and gameplay remain untouched. */
    particleCount = sceneEnabled ? (isSnow ? (int)(96.0f + env.weather_intensity * 64.0f) :
                    env.weather == PORT_ENV_WEATHER_STORM ? (int)(280.0f + env.weather_intensity * 160.0f) :
                    (int)(180.0f + env.weather_intensity * 120.0f)) : 0;
    particleCount = particleCount * particleQuality / 100;
    if (particleCount > ENV_PARTICLE_MAX) particleCount = ENV_PARTICLE_MAX;
    if (particleCount < 1 && !glassEnabled) return;

    if (sEnvParticlesLastNs == 0 || now < sEnvParticlesLastNs) dt = 0.0f;
    else dt = (float)(now - sEnvParticlesLastNs) / 1000000000.0f;
    sEnvParticlesLastNs = now;
    if (dt > 0.05f) dt = 0.05f;
    if (glassEnabled) {
        int p;
        if (!sEnvGlassDropsReady) {
            for (p = 0; p < ENV_GLASS_DROP_COUNT; p++) {
                sEnvGlassDrops[p].x = 0.04f + env_particle_random() * 0.92f;
                sEnvGlassDrops[p].y = env_particle_random();
                sEnvGlassDrops[p].speed = 0.035f + env_particle_random() * 0.075f;
                sEnvGlassDrops[p].width = 2.0f + env_particle_random() * 2.4f;
                sEnvGlassDrops[p].phase = env_particle_random() * 6.2831853f;
            }
            sEnvGlassDropsReady = 1;
        }
        for (p = 0; p < glassCount; p++) {
            EnvGlassDrop *drop = &sEnvGlassDrops[p];
            drop->y += dt * drop->speed * (glassSnow ? 0.22f : (0.65f + env.weather_intensity * 0.7f));
            drop->x += dt * (env.wind[0] * (glassSnow ? 0.018f : 0.008f)
                + (glassSnow ? sinf((float)(now / 1000000000ull) * 0.65f + drop->phase) * 0.006f : 0.0f));
            if (drop->y > 1.04f || drop->x < -0.02f || drop->x > 1.02f) {
                drop->x = 0.03f + env_particle_random() * 0.94f;
                drop->y = -0.04f - env_particle_random() * 0.35f;
                drop->speed = 0.035f + env_particle_random() * 0.075f;
                drop->width = 2.0f + env_particle_random() * 2.4f;
                drop->phase = env_particle_random() * 6.2831853f;
            }
        }
    }
    if (particleCount > 0 && !sEnvParticlesReady) {
        for (i = 0; i < ENV_PARTICLE_MAX; i++) {
            sEnvParticles[i].x = env_particle_random();
            sEnvParticles[i].y = env_particle_random();
            sEnvParticles[i].depth = 0.18f + env_particle_random() * 0.76f;
            sEnvParticles[i].phase = env_particle_random() * 6.2831853f;
        }
        sEnvParticlesReady = 1;
    }
    for (i = 0; i < particleCount; i++) {
        EnvParticle *p = &sEnvParticles[i];
        float drift = env.wind[0] * (isSnow ? 0.085f : 0.24f);
        if (isSnow) {
            p->y += dt * (0.10f + p->depth * 0.16f);
            p->x += dt * (drift + sinf((float)(now / 1000000000.0) * 0.8f + p->phase) * 0.025f);
        } else {
            p->y += dt * (0.48f + p->depth * 0.56f);
            p->x += dt * drift;
        }
        if (p->y > 1.06f) {
            p->y = -0.04f;
            p->x = env_particle_random();
        }
        if (p->x < -0.05f) p->x += 1.10f;
        if (p->x > 1.05f) p->x -= 1.10f;
    }

    for (i = 0; i < (int)gsDrawCount; i++) {
        const GsDraw *d = &gsDraws[i];
        if (d->target < 0 || d->target >= gsTargetCount || gsTargets[d->target].fbp != (uint32_t)gGsMainFbp) continue;
        if (d->vu != 0) lastWorld = i;
        if (d->vu != 2 || d->uniform < 0 || (uint32_t)d->uniform >= gsVuUniCount ||
            d->scissor[2] <= 0 || d->scissor[3] <= 0) continue;
        for (j = 0; j < viewCount; j++) {
            if (views[j].target == d->target && memcmp(views[j].scissor, d->scissor, sizeof(d->scissor)) == 0) break;
        }
        if (j == viewCount && viewCount < ENV_PARTICLE_VIEWS) {
            views[j].target = d->target;
            memcpy(views[j].scissor, d->scissor, sizeof(d->scissor));
            views[j].uniform = d->uniform;
            views[j].draw_index = (uint32_t)i;
            viewCount++;
        } else if (j < viewCount) {
            views[j].uniform = d->uniform;
            views[j].draw_index = (uint32_t)i;
        }
    }
    if (viewCount == 0 || lastWorld < 0) return;

    verticesPerView = (uint32_t)(particleCount + glassCount) * 6u;
    indicesPerView = verticesPerView;
    {
        uint32_t extraDraws = (uint32_t)viewCount * ((particleCount > 0 ? 1u : 0u) + (glassEnabled ? 1u : 0u));
        uint64_t drawsNeeded = (uint64_t)gsDrawCount + extraDraws;
        uint64_t uniformsNeeded = (uint64_t)gsVuUniCount + extraDraws;
        uint64_t verticesNeeded = (uint64_t)gsVuVertCount + (uint64_t)verticesPerView * (uint32_t)viewCount;
        uint64_t indicesNeeded = (uint64_t)gsVuIdxCount + (uint64_t)indicesPerView * (uint32_t)viewCount;
        if (drawsNeeded > MAX_DRAWS || uniformsNeeded > MAX_VU_UNIFORMS ||
            verticesNeeded > MAX_VU_VERTS || indicesNeeded > MAX_VU_IDX ||
            !gs_draws_reserve((uint32_t)drawsNeeded) ||
            !gs_vu_uni_reserve((uint32_t)uniformsNeeded) ||
            !gs_vu_verts_reserve((uint32_t)verticesNeeded) ||
            !gs_vu_idx_reserve((uint32_t)indicesNeeded)) return;
    }

    for (i = 0; i < viewCount; i++) {
        const Vu0Uniform *camera = &gsVuUni[views[i].uniform];
        Vu0Uniform baseUniform;
        Vu0Uniform *u = &baseUniform;
        float inv[16];
        int x0 = (int)floorf(views[i].scissor[0] / SCALE), y0 = (int)floorf(views[i].scissor[1] / SCALE);
        int width = (int)ceilf(views[i].scissor[2] / SCALE), height = (int)ceilf(views[i].scissor[3] / SCALE);
        /* Rain is neutral silver-grey, not saturated cyan. Low alpha keeps each
           streak translucent; snow retains its cooler, brighter appearance. */
        float red = isSnow ? 232.0f : 218.0f, green = isSnow ? 242.0f : 222.0f;
        float blue = isSnow ? 255.0f : 228.0f;
        float alpha = isSnow ? 116.0f : (env.weather == PORT_ENV_WEATHER_STORM ? 52.0f : 42.0f);
        if (width <= 0 || height <= 0 || !env_matrix_inverse(camera->screen, inv)) return;
        *u = *camera;
        u->environment[3] = 0.0f; /* particles retain their own weather colour */
        u->fogRange[3] = 0.0f;
        u->fogColor[3] = 0.0f; /* particles keep their authored weather colour */
        u->sunColor[3] = 0.0f;
        for (j = 0; j < 3; j++) u->sunColor[j] = 0.0f;
        for (j = 0; j < 3; j++) u->sunDirection[j] = 0.0f;

        if (particleCount > 0) {
            uint32_t firstVertex = gsVuVertCount;
            uint32_t firstIndex = gsVuIdxCount;
            int p;
            for (p = 0; p < particleCount; p++) {
                const EnvParticle *particle = &sEnvParticles[p];
                float px = (float)x0 + particle->x * (float)width;
                float py = (float)y0 + particle->y * (float)height;
                /* Vary rain streak width/length subtly per particle. The phase is
                   seeded once, so this adds no per-frame random-number work. */
                float variation = 0.72f + (particle->phase / 6.2831853f) * 0.56f;
                float size = isSnow ? 1.2f + particle->depth * 2.8f :
                             (0.22f + particle->depth * 0.38f) * variation;
                float length = isSnow ? size : (7.0f + particle->depth * 15.0f) * variation;
                float skew = isSnow ? 0.0f : env.wind[0] * length * 0.50f;
                float particleAlpha = isSnow ? alpha : alpha * (0.78f + particle->depth * 0.30f);
                float *v = &gsVuVerts[(size_t)gsVuVertCount * 12];
                if (isSnow) {
                    /* Snow uses a compact diamond silhouette, not rain-like streaks. */
                    env_glass_drop_quad(inv, u, v, px, py, size * 1.15f, size * 1.65f,
                                        particle->depth, red, green, blue, particleAlpha);
                } else {
                    env_particle_quad(inv, u, v, px - size, py - length * 0.5f,
                                      px + size + skew, py + length * 0.5f, particle->depth,
                                      red, green, blue, particleAlpha);
                }
                for (j = 0; j < 6; j++) gsVuIdx[gsVuIdxCount++] = gsVuVertCount + (uint32_t)j;
                gsVuVertCount += 6;
            }
            memset(&particleDraws[i], 0, sizeof(particleDraws[i]));
            particleDraws[i].vu = 2;
            particleDraws[i].uniform = (int)gsVuUniCount + i;
            particleDraws[i].first = firstIndex;
            particleDraws[i].count = gsVuIdxCount - firstIndex;
            particleDraws[i].target = views[i].target;
            particleDraws[i].tex = gsWhite;
            particleDraws[i].sampler = 0;
            particleDraws[i].pipeline = sBackend->pipeGet(69u | (2u << 10) | (15u << 16) | (2u << 20) | (1u << 23));
            if (particleDraws[i].pipeline < 0) return;
            memcpy(particleDraws[i].scissor, views[i].scissor, sizeof(particleDraws[i].scissor));
            particleUniforms[i] = *u;
            (void)firstVertex;
        }
        if (glassEnabled) {
            uint32_t firstIndex = gsVuIdxCount;
            int p;
            for (p = 0; p < glassCount; p++) {
                const EnvGlassDrop *drop = &sEnvGlassDrops[p];
                float px = (float)x0 + drop->x * (float)width;
                float py = (float)y0 + drop->y * (float)height;
                float pulse = 0.82f + 0.18f * sinf(drop->phase + (float)(now / 1000000000.0) * 0.7f);
                float dropHeight = glassSnow ? drop->width * 1.55f : drop->width * (2.2f + drop->speed * 8.0f);
                float *v = &gsVuVerts[(size_t)gsVuVertCount * 12];
                env_glass_drop_quad(inv, u, v, px, py, drop->width, dropHeight, 0.995f,
                                    glassSnow ? 238.0f : 224.0f,
                                    glassSnow ? 244.0f : 232.0f,
                                    255.0f, (glassSnow ? 30.0f : 42.0f) * pulse);
                for (j = 0; j < 6; j++) gsVuIdx[gsVuIdxCount++] = gsVuVertCount + (uint32_t)j;
                gsVuVertCount += 6;
            }
            memset(&glassDraws[i], 0, sizeof(glassDraws[i]));
            glassDraws[i].vu = 2;
            glassDraws[i].uniform = (int)gsVuUniCount + (particleCount > 0 ? viewCount : 0) + i;
            glassDraws[i].first = firstIndex;
            glassDraws[i].count = gsVuIdxCount - firstIndex;
            glassDraws[i].target = views[i].target;
            glassDraws[i].tex = gsWhite;
            glassDraws[i].sampler = 0;
            /* Depth mode 1 is always: these sparse drops sit on the camera glass,
               independently of the scene depth buffer. */
            glassDraws[i].pipeline = sBackend->pipeGet(69u | (1u << 10) | (15u << 16) | (2u << 20) | (1u << 23));
            if (glassDraws[i].pipeline < 0) return;
            memcpy(glassDraws[i].scissor, views[i].scissor, sizeof(glassDraws[i].scissor));
            glassUniforms[i] = *u;
        }
    }

    insertAt = lastWorld + 1;
    if (insertAt < 0 || insertAt > (int)gsDrawCount) return;
    {
        uint32_t extraDraws = (uint32_t)viewCount * ((particleCount > 0 ? 1u : 0u) + (glassEnabled ? 1u : 0u));
        memmove(&gsDraws[insertAt + extraDraws], &gsDraws[insertAt],
                (gsDrawCount - (uint32_t)insertAt) * sizeof(GsDraw));
        if (particleCount > 0) {
            for (i = 0; i < viewCount; i++) {
                gsVuUni[gsVuUniCount++] = particleUniforms[i];
                gsDraws[insertAt + i] = particleDraws[i];
                gsTargets[particleDraws[i].target].draws++;
                gsTargets[particleDraws[i].target].gen = gGsPageGen[gsTargets[particleDraws[i].target].fbp & 511];
            }
        }
        if (glassEnabled) {
            for (i = 0; i < viewCount; i++) {
                gsVuUni[gsVuUniCount++] = glassUniforms[i];
                gsDraws[insertAt + (particleCount > 0 ? viewCount : 0) + i] = glassDraws[i];
                gsTargets[glassDraws[i].target].draws++;
                gsTargets[glassDraws[i].target].gen = gGsPageGen[gsTargets[glassDraws[i].target].fbp & 511];
            }
        }
        gsDrawCount += extraDraws;
    }
}


/* Texture-pack cache entries borrowed by Vulkan remain pinned until a backend frameEnd has copied
   their bytes into its transfer buffer. If this small bookkeeping allocation fails, uploads fall
   back to the original owned-copy path instead. */
static int *sPackPins;
static unsigned sPackPinCount, sPackPinCap;

static int pack_pin_hold(int id) {
    if (sPackPinCount == sPackPinCap) {
        unsigned cap = sPackPinCap ? sPackPinCap * 2 : 32;
        int *pins = (int *)realloc(sPackPins, (size_t)cap * sizeof(int));
        if (pins == NULL) {
            return 0;
        }
        sPackPins = pins;
        sPackPinCap = cap;
    }
    sPackPins[sPackPinCount++] = id;
    return 1;
}

static void pack_pins_release(void) {
    while (sPackPinCount != 0) {
        TexPack_Release(sPackPins[--sPackPinCount]);
    }
}

static void backend_frame_end(void) {
    sBackend->frameEnd();
    /* Vulkan may retain borrowed pack pixels when its transfer buffer cannot be mapped.
       Keep their cache pins until a later frame has actually consumed the queued uploads. */
    if (sBackend->texUploadsPending() == 0) {
        pack_pins_release();
    }
}

/* The last picture again, with the overlay on it (Port_UiBanner, ui.cpp), and the window's events taken: for the
   game's thread while it waits inside a blank (the start of an online match, gs/net.c), so that the window shows
   something and does not look hung. The frame being recorded is set aside and left as it was for the blank's own
   end. At most every 1/30 s. Nothing of the game's state is touched (the renderer's memory is not part of it). */
void Gs_HoldFrame(void) {
    static uint64_t last;
    uint64_t now = SDL_GetTicksNS();
    uint32_t draws = gsDrawCount, verts = gsVertCount, vuVerts = gsVuVertCount, vuIdx = gsVuIdxCount, vuUni = gsVuUniCount;

    if (sBackend == NULL || now - last < 33000000ull) {
        return;
    }
    last = now;
    if (Gs_RenderThreaded() && !Gs_OnRenderThread() && GsGpu_BackendIsGl()) {
        return; /* (OpenGL on the render thread: its context is that thread's) */
    }
    Gs_RenderIdle(); /* (from the game's thread: the list and the back end are the render thread's while it runs one) */
    gsDrawCount = gsVertCount = gsVuVertCount = gsVuIdxCount = gsVuUniCount = 0;
    backend_frame_end();
    gsDrawCount = draws;
    gsVertCount = verts;
    gsVuVertCount = vuVerts;
    gsVuIdxCount = vuIdx;
    gsVuUniCount = vuUni;
}
static int sSmooth2d = 1; /* the setting "2D filtering" (smooth_2d; BT3_2D_SMOOTH=0/1 wins): 1 smooth */
static int sWholeFrame; /* the draw being set up shows a frame the game read back (the cross-fade) */

/* The one window both back ends share: shape (aspect), full screen and display are the renderer's, not a
   back end's, so the settings window and F11 work the same whichever back end is running. */
static SDL_Window *sWindow;
/* Called once a frame by the back ends: when the check of the game data (plat_verify.c) has found it modified, the
   window's title says so from then on, so that a screenshot of the window carries it. */
void GsGpu_TitlePoll(void) {
    extern int Port_DataState(void);
    static int done;
    if (!done && sWindow != NULL && Port_DataState() == 2) {
        SDL_SetWindowTitle(sWindow, "Tenkaichi3Decomp [modified game data]");
        done = 1;
    }
}
static int sFullscreen;
static float sWantAspect;
static int sDisplaySetting;

int gsScale = 8;
int gsPendingScale;
GsTex gsWhite;
GsDraw *gsDraws;
uint32_t gsDrawCount;
Vtx *gsVerts;
uint32_t gsVertCount;
float *gsVuVerts;
uint32_t gsVuVertCount;
uint32_t *gsVuIdx;
uint32_t gsVuIdxCount;
Vu0Uniform *gsVuUni;
uint32_t gsVuUniCount;

/* Frame recording stores grow with the actual picture, not their hard safety limits.
   Only the recording thread changes these capacities; the renderer consumes a completed
   list after the existing render-idle/thread hand-off. */
#define GS_VERTS_INITIAL 4096u
#define GS_VU_VERTS_INITIAL 4096u
#define GS_VU_IDX_INITIAL 8192u
#define GS_VU_UNIFORMS_INITIAL 256u
#define GS_DRAWS_INITIAL 1024u
static uint32_t sGsVertsCapacity, sGsVuVertsCapacity, sGsVuIdxCapacity;
static uint32_t sGsVuUniCapacity, sGsDrawsCapacity;
static Vu0Uniform *sGsVuUniStore;
static uint32_t sInterpUniformCapacity; /* interpolation's separate uniform store */

static void *gs_store_reserve(void *store, uint32_t *capacity, uint32_t needed,
                               uint32_t maximum, size_t elementSize) {
    uint32_t next;
    void *p;
    if (needed > maximum) return NULL;
    if (needed <= *capacity) return store;
    next = *capacity != 0 ? *capacity : 1u;
    while (next < needed) {
        if (next > maximum / 2u) {
            next = maximum;
            break;
        }
        next *= 2u;
    }
    if ((size_t)next > SIZE_MAX / elementSize) return NULL;
    p = realloc(store, (size_t)next * elementSize);
    if (p == NULL) return NULL;
    *capacity = next;
    return p;
}

static int gs_verts_reserve(uint32_t needed) {
    Vtx *p = (Vtx *)gs_store_reserve(gsVerts, &sGsVertsCapacity, needed, MAX_VERTS, sizeof(Vtx));
    if (p == NULL) return 0;
    gsVerts = p;
    return 1;
}
static int gs_vu_verts_reserve(uint32_t needed) {
    float *p = (float *)gs_store_reserve(gsVuVerts, &sGsVuVertsCapacity, needed, MAX_VU_VERTS, 12u * sizeof(float));
    if (p == NULL) return 0;
    gsVuVerts = p;
    return 1;
}
static int gs_vu_idx_reserve(uint32_t needed) {
    uint32_t *p = (uint32_t *)gs_store_reserve(gsVuIdx, &sGsVuIdxCapacity, needed, MAX_VU_IDX, sizeof(uint32_t));
    if (p == NULL) return 0;
    gsVuIdx = p;
    return 1;
}
static int gs_vu_uni_reserve(uint32_t needed) {
    Vu0Uniform *p;
    if (sGsVuUniStore != NULL && gsVuUni != sGsVuUniStore) {
        /* During interpolation gsVuUni points at the independently managed blend snapshot. */
        return needed <= sInterpUniformCapacity;
    }
    p = (Vu0Uniform *)gs_store_reserve(gsVuUni, &sGsVuUniCapacity, needed, MAX_VU_UNIFORMS, sizeof(Vu0Uniform));
    if (p == NULL) return 0;
    gsVuUni = p;
    sGsVuUniStore = p;
    return 1;
}
static int gs_draws_reserve(uint32_t needed) {
    GsDraw *p = (GsDraw *)gs_store_reserve(gsDraws, &sGsDrawsCapacity, needed, MAX_DRAWS, sizeof(GsDraw));
    if (p == NULL) return 0;
    gsDraws = p;
    return 1;
}

/* Shrink only at the renderer-thread memory-pressure safe point. Keep the
   normal mobile starting capacities and never discard elements still in use. */
static void *gs_store_shrink(void *store, uint32_t *capacity, uint32_t needed,
                             uint32_t minimum, size_t elementSize) {
    uint32_t target = minimum;
    void *p;
    if (store == NULL || *capacity <= minimum || needed > *capacity) return store;
    while (target < needed) {
        if (target > UINT32_MAX / 2u) return store;
        target *= 2u;
    }
    if (target >= *capacity || (size_t)target > SIZE_MAX / elementSize) return store;
    p = realloc(store, (size_t)target * elementSize);
    if (p == NULL) return store;
    *capacity = target;
    return p;
}

GsTarget gsTargets[MAX_TARGETS];
int gsTargetCount;
int gsTexCount;
unsigned gsFxOff;
int gsGlowPercent = GLOW_DEFAULT;
int gsGlarePercent = GLOW_DEFAULT;
int gsSharpBlur = 1; /* the setting "Sharp stage blur" (sharp_blur): see draw_state */
static int sGlowIsGlare; /* the glow chain under way is the sky's glare (gfxm_a.c GfxPost_DrawGlow: see below) */
static int sBlockSample; /* the draw being set up reads a work buffer at the GS's 1x (orig.x): pipeline_get, key bit 25 */
static int sTexPackOn = 1; /* the setting: use the texture pack (if one was found) */
int gsAnchor;
static int sEdgeTop; /* widescreen menus, part 18: 1, only pieces starting in the page's top 200 lines go to an edge (gs_marker.c,
                         PORT_MENU_PAGE_EDGE_TOP: Character Reference's pages of a character, their window below in the middle);
                         2, the pieces right of x 100 above line 400 against the right edge (PORT_MENU_PAGE_LIST: its list) */
static float sNudgeY; /* and this far down (PORT_MENU_LEFT_UP: up) */
static float sNudge; /* widescreen menus: moved this far across after the narrowing (PORT_MENU_CENTER_NUDGE) */
static int sFillWide; /* widescreen menus: in parts 13..15 too, pieces as wide as the 4:3 screen reaching its bottom fill (the
                          versus menu's scenery; its windows, as wide, end above it) */
static int sMenuFree; /* widescreen menus: the clip being drawn moves (markers 0x2D / 0x2E, gs_marker.c): not cut */
/* A fight's HUD in a picture wider than 4:3 (setting hud_layout, BT3_HUD=<n> for a test):
     0  the side panels at the screen's edges (as since widescreen)
     1  the same, with the health bars drawn longer, up to the timer (hud_b.c, pull request #28)
     2  everything about the middle of the screen: the 4:3 layout as it is, with the scene wider around it */
static int sHudLayout;
static unsigned sHudFrame;
static int sHudSeen;
/* 1 = the HUD's side panels were drawn within the last few frames (a few: frames left out by frame skipping). */
int GsDraw_HudShown(void) {
    return sHudSeen && gGsFrame - sHudFrame <= 6;
}
int Port_HudLayout(void) {
    return sHudLayout;
}
int gsDepthByteIsFog;
unsigned gsNative;
unsigned gsSkipped;
unsigned gGpuNewTex, gGpuNewTexPixels, gGpuNewPipes; /* created since the front end last cleared them (slow-frame report) */
unsigned gGpuTexReplaced; /* textures taken from a texture pack so far */
uint64_t gGpuTexNs, gGpuPipeNs, gGpuEndNs; /* time spent decoding textures, creating pipelines, in GsGpu_FrameEnd */
/* The same for the picture being drawn only, where it is drawn (the render thread's, or the game's): BT3_DRAW_LOG
   (gs_gpu.c, draw_log). From the start of its list (GsGpu_ListStart). */
uint64_t gDrawStartNs, gDrawTexNs, gDrawPipeNs, gDrawUpBytes, gDrawImgNs, gDrawLookNs, gDrawVuNs, gDrawXferNs;
uint64_t gDrawXferMaxNs;
uint32_t gDrawXferMaxBytes, gDrawXferMaxPsm, gDrawXferMaxW, gDrawXferMaxH;
/* VU0 preparation telemetry (BT3_DRAW_LOG); all timers are gated by the diagnostic setting. */
uint64_t gDrawVuStateNs, gDrawVuUniformNs, gDrawVuIndexNs, gDrawVuRecordNs;
unsigned gDrawVuStateCalls, gDrawVuStateSame;
unsigned gDrawVuStripMergeCandidates, gDrawVuSameStateDifferentUniform;
unsigned gDrawVu4Strips, gDrawVu4Merged;
uint64_t gDrawVu4IndicesAvoided;
uint64_t gDrawVu4StateNs, gDrawVu4UniformNs, gDrawVu4RecordNs;
unsigned gDrawVu4StateCalls;
unsigned gDrawNewTex, gDrawImgMade, gDrawImgFreed, gDrawImgPooled; /* (the last three counted in gs_gpu.c: graphics-chip images, uploads) */
/* Vulkan spare-texture pool diagnostics, reset per GS list. */
unsigned gDrawPoolRequests, gDrawPoolEligible, gDrawPoolHits, gDrawPoolMisses;
unsigned gDrawPoolOff, gDrawPoolFormat, gDrawPoolLevels, gDrawPoolSize, gDrawPoolDimensions, gDrawPoolTableFull;
unsigned gDrawPoolRefillCalls, gDrawPoolRefillMade, gDrawPoolRefillDisabled, gDrawPoolRefillBusy;
unsigned gDrawPoolRefillBudget, gDrawPoolRefillMemory, gDrawPoolRefillFailed;
uint64_t gDrawPoolRefillNs;
/* Sampled texture-cache diagnostics: one emulated frame in thirty. */
int gDrawTexProfileActive;
uint64_t gDrawTexPageHashNs, gDrawTexClutHashNs, gDrawTexBucketNs, gDrawTexBuildNs;
uint64_t gDrawTexDecodeNs, gDrawTexCreateNs, gDrawTexUploadNs;
unsigned gDrawTexPageHashCalls, gDrawTexPageHashPages, gDrawTexPageFastHits;
unsigned gDrawTexClutHits, gDrawTexClutMisses, gDrawTexClutCollisions;
unsigned gDrawTexBucketLookups, gDrawTexBucketHits, gDrawTexBucketMisses, gDrawTexBucketProbes, gDrawTexBucketMaxProbes;
int gDrawLogged; /* the picture's line is written (Smooth motion's other pictures of the list are not) */

/* Widescreen menus: whether a 2D piece is moving (sliding in or out), so that it is not cut at the 4:3 screen's
   edges: it then comes in from the edge of the wide picture. A piece is known from frame to frame by its first
   corner's texture coordinates and its size (the one of its kind in the frame: several alike, cells or letters, are taken as still); one whose left edge
   moved within the last 10 frames is moving. A still one is cut there as before: the game parks pieces just off the
   4:3 screen, which narrowed would come into sight. */
#define MOVE_SLOTS 1024
typedef struct { uint64_t key; float x0, x1; unsigned seen, moved; int count; } MovePiece;
static MovePiece sMove[MOVE_SLOTS];
static int menu_piece_moving(const Vtx *v, const Vtx *last, float x0, float x1, float h) {
    static int off = -1;
    uint64_t key = 1469598103934665603ull;
    float st[4];
    const unsigned char *b = (const unsigned char *)st;
    unsigned i, slot;
    MovePiece *m;
    if (off < 0) {
        off = getenv("BT3_MENU_MOVECLIP") != NULL; /* (testing: cut moving pieces too, as before) */
    }
    if (off) {
        return 0;
    }
    st[0] = v->s;
    st[1] = v->t;
    st[2] = last->s;
    st[3] = last->t;
    for (i = 0; i < sizeof(st); i++) {
        key = (key ^ b[i]) * 1099511628211ull;
    }

    slot = (unsigned)(key ^ (key >> 32)) & (MOVE_SLOTS - 1);
    for (i = 0; i < 8; i++, slot = (slot + 1) & (MOVE_SLOTS - 1)) {
        m = &sMove[slot];
        if (m->key == key || m->key == 0 || gGsFrame - m->seen > 30) {
            break;
        }
    }
    if (i == 8) {
        return 0;
    }
    if (m->key != key || gGsFrame - m->seen > 30) {
        m->key = key; m->x0 = x0; m->x1 = x1; m->seen = gGsFrame; m->moved = 0; m->count = 1;
        return 0;
    }
    if (m->seen == gGsFrame) { /* a second one alike in this frame: alike pieces are taken as still */
        m->count++;
        return 0;
    }
    if (m->count > 1) {
        m->count = 1;
        m->x0 = x0;
        m->x1 = x1;
        m->seen = gGsFrame;
        return 0;
    }
    if ((x0 - m->x0 > 0.25f || m->x0 - x0 > 0.25f || x1 - m->x1 > 0.25f || m->x1 - x1 > 0.25f) &&
        x0 - m->x0 < 128.0f && m->x0 - x0 < 128.0f) {
        m->moved = gGsFrame; /* (a jump of more than 128 in a frame is a piece put in its place, not sliding: the versus
                                menu's window of values, put off the 4:3 screen as the settings open) */
    }
    m->x0 = x0;
    m->x1 = x1;
    m->seen = gGsFrame;
    return m->moved != 0 && gGsFrame - m->moved <= 1; /* (as soon as it stops it is cut: parked off the screen) */
}

static int mobile_profile_on(void) {
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("BT3_MOBILE_PROFILE");
        on = e == NULL || atoi(e) != 0;
    }
    return on;
}

/* Opt-in scheduler telemetry. Worker elapsed time is summed across workers and may overlap. */
static uint64_t sDecWorkerNs, sDecCallerNs, sDecWaitNs;
static unsigned sDecWorkerJobs, sDecJobs;

void GsGpu_ListStart(void) {
    extern void GsGpu_PoolListStart(void);
    sMenuFree = 0;
    GsGpu_PoolListStart();
    gDrawPoolCreateKind = 0;
    gDrawStartNs = SDL_GetTicksNS(); /* (gs_gpu.c's clock, where it is compared) */
    gDrawTexNs = gDrawPipeNs = gDrawUpBytes = gDrawImgNs = gDrawLookNs = gDrawVuNs = gDrawXferNs = 0;
    gDrawXferMaxNs = 0;
    gDrawXferMaxBytes = gDrawXferMaxPsm = gDrawXferMaxW = gDrawXferMaxH = 0;
    gDrawVuStateNs = gDrawVuUniformNs = gDrawVuIndexNs = gDrawVuRecordNs = 0;
    gDrawVuStateCalls = gDrawVuStateSame = 0;
    gDrawVuStripMergeCandidates = gDrawVuSameStateDifferentUniform = 0;
    gDrawVu4Strips = gDrawVu4Merged = 0;
    gDrawVu4IndicesAvoided = 0;
    gDrawVu4StateNs = gDrawVu4UniformNs = gDrawVu4RecordNs = 0;
    gDrawVu4StateCalls = 0;
    gDrawNewTex = gDrawImgMade = gDrawImgFreed = gDrawImgPooled = 0;
    gDrawPoolRequests = gDrawPoolEligible = gDrawPoolHits = gDrawPoolMisses = 0;
    gDrawPoolOff = gDrawPoolFormat = gDrawPoolLevels = gDrawPoolSize = gDrawPoolDimensions = gDrawPoolTableFull = 0;
    gDrawPoolRefillCalls = gDrawPoolRefillMade = gDrawPoolRefillDisabled = gDrawPoolRefillBusy = 0;
    gDrawPoolRefillBudget = gDrawPoolRefillMemory = gDrawPoolRefillFailed = 0;
    gDrawPoolRefillNs = 0;
    gDrawTexProfileActive = (gGsFrame % 30u) == 0;
    gDrawTexPageHashNs = gDrawTexClutHashNs = gDrawTexBucketNs = gDrawTexBuildNs = 0;
    gDrawTexDecodeNs = gDrawTexCreateNs = gDrawTexUploadNs = 0;
    gDrawTexPageHashCalls = gDrawTexPageHashPages = gDrawTexPageFastHits = 0;
    { extern uint64_t gGsPageHashCacheHits, gGsPageHashCacheMisses; gGsPageHashCacheHits = gGsPageHashCacheMisses = 0; }
    gDrawTexClutHits = gDrawTexClutMisses = gDrawTexClutCollisions = 0;
    gDrawTexBucketLookups = gDrawTexBucketHits = gDrawTexBucketMisses = 0;
    gDrawTexBucketProbes = gDrawTexBucketMaxProbes = 0;
    gDrawLogged = 0;
    __atomic_store_n(&sDecWorkerNs, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&sDecCallerNs, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&sDecWaitNs, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&sDecWorkerJobs, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&sDecJobs, 0, __ATOMIC_RELAXED);
}

static uint64_t gpu_now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000u + (uint64_t)ts.tv_nsec;
}

/* GS memory -> an RGBA texture, cached by TEX0 / TEXA and the content of the pages it occupies. */
typedef struct Tex {
    uint64_t tex0, texa;
    uint32_t gen;
    GsTex tex;
    unsigned last; /* frame last used */
    int replaced;  /* 1: texture pack, 2: vector menu labels, 3: packed shared glyphs */
    int battleText; /* the source texture has Battle font artwork, even with Original selected */
    uint32_t ow, oh, rw, rh; /* then: the original's size and the replacement's */
    uint32_t amax;           /* and the largest alpha byte of the original */
    int pack;                /* a texture pack's replacement still being read (gs_texpack.c), or -1 */
    uint32_t packAlpha;      /* and the amax it will have */
    float avg[3];            /* its average colour, weighted by alpha, 0..1 (an energy light's colour is in its texture) */
} Tex;
static Tex sTex[MAX_TEX];
static uint16_t sTexBucket[TEX_BUCKETS]; /* index + 1 of a cache entry, 0 = empty (open addressing) */
static Tex *sLast; /* the entry the previous lookup returned */

/* The last texture is usually requested by several adjacent primitives. Its page
   content hash is already cached per page, but calling Gs_PageHash for every page
   on every lookup still costs time. Keep the page generations alongside the last
   aggregate hash so an unchanged texture can reuse it without hashing each page.
   The generations are checked on every fast-path hit: a VRAM write in this frame
   therefore invalidates the shortcut immediately. */
#define TEX_LAST_PAGE_MAX 512u
static uint32_t sLastPageGen[TEX_LAST_PAGE_MAX + 1];
static uint32_t sLastPageHash, sLastPageBase, sLastPageCount;
static int sLastPageValid;

static int tex_last_pages_unchanged(uint32_t base, uint32_t pages) {
    uint32_t count, first;
    base &= 511u;
    if (!sLastPageValid || pages > TEX_LAST_PAGE_MAX ||
        sLastPageBase != base || sLastPageCount != pages) {
        return 0;
    }
    count = pages + 1u;
    first = 512u - base;
    if (first > count) {
        first = count;
    }
    return memcmp(sLastPageGen, gGsPageGen + base, (size_t)first * sizeof(uint32_t)) == 0 &&
           (first == count ||
            memcmp(sLastPageGen + first, gGsPageGen, (size_t)(count - first) * sizeof(uint32_t)) == 0);
}

static void tex_last_pages_remember(uint32_t base, uint32_t pages, uint32_t hash) {
    uint32_t count, first;
    if (pages > TEX_LAST_PAGE_MAX) {
        sLastPageValid = 0;
        return;
    }
    base &= 511u;
    count = pages + 1u;
    first = 512u - base;
    if (first > count) {
        first = count;
    }
    memcpy(sLastPageGen, gGsPageGen + base, (size_t)first * sizeof(uint32_t));
    if (first < count) {
        memcpy(sLastPageGen + first, gGsPageGen, (size_t)(count - first) * sizeof(uint32_t));
    }
    sLastPageBase = base;
    sLastPageCount = pages;
    sLastPageHash = hash;
    sLastPageValid = 1;
}

/* ---- The look script mods ask for (gs/mods.c bt3.look, mods.h ModsLook). Only the picture changes, never the fight.

   Shading: the fighters' second layer (vertex program 0, layer 1; shaders/vu0.vert) looks up a small ramp texture
   by how much a point faces the light, from the fighter's shadow colour to its lit colour. The ramp is redrawn
   (toon_sharpen): wider (256 texels, so its filtering does not blur the edge), its shadow side one cool tone (toward
   blue-violet, not too dark), its lit side the ramp's lightest colour a little livelier, a soft edge of a few pixels
   between them: the look of later anime games. Its colours stay the fighter's, so it suits any model.
   Rim: the same triangles again after that layer, adding light along the silhouette (vu0.vert layer 6).
   Energy: what adds its light to a fight's picture (ki blasts, beams, sparks: Cs * alpha + Cd) drawn livelier.
   Vivid, ambient, energy light: the grade pass over the picture as the HUD begins (native effect 6, marker 0x70 of
   src/battle/hud_0.c; shaders/grade.frag, drawn by gs_gpu.c). */
static int sToonWanted; /* the texture asked for now is a fighter's shading ramp (GsGpu_DrawVu0, layer 1) */
static int sVuStateTiming = -1; /* BT3_DRAW_LOG gates per-call VU timing reads. */
static int vu_state_timing_enabled(void) {
    if (sVuStateTiming < 0) {
        const char *drawLog = getenv("BT3_DRAW_LOG");
        sVuStateTiming = drawLog != NULL ? atoi(drawLog) > 0 :
                         1;
    }
    return sVuStateTiming;
}
static float sTexAvg[3] = {1.0f, 1.0f, 1.0f}; /* (texture_get: the average colour of the texture being made) */
/* The energy lights of the frame: every additive draw of a fight is a light where it is on the screen, at its depth,
   in its colour (vertex colour times its texture's average); nearby ones merged, the GS_LIGHTS strongest kept. */
static GsLight sLights[GS_LIGHTS];
static int sLightCount, sLightSet;
static unsigned sLightFrame = ~0u, sGradeFrame = ~0u;
GsLight gsGradeLights[GS_LIGHT_SETS][GS_LIGHTS];
int gsGradeLightCount[GS_LIGHT_SETS];

static void light_add(float x0, float y0, float x1, float y1, float z, float r, float g, float b) {
    float cx = (x0 + x1) * 0.5f, cy = (y0 + y1) * 0.5f, rad = fmaxf(x1 - x0, y1 - y0) * 0.5f;
    float w = (r + g + b) / 3.0f * fminf(rad, 160.0f);
    int i, weakest = 0;
    if (sLightFrame != gGsFrame) {
        sLightFrame = gGsFrame;
        sLightCount = 0;
    }
    if (rad < 2.0f || w <= 0.02f) {
        return;
    }
    for (i = 0; i < sLightCount; i++) { /* one that overlaps on the screen and in depth: the two as one */
        GsLight *l = &sLights[i];
        float dx = l->x - cx, dy = l->y - cy;
        if (dx * dx + dy * dy < (l->rad + rad) * (l->rad + rad) * 0.36f && fabsf(l->z - z) < 0.02f) {
            float k = w / (l->w + w);
            float nx0 = fminf(l->x - l->rad, cx - rad), nx1 = fmaxf(l->x + l->rad, cx + rad);
            float ny0 = fminf(l->y - l->rad, cy - rad), ny1 = fmaxf(l->y + l->rad, cy + rad);
            l->x = (nx0 + nx1) * 0.5f;
            l->y = (ny0 + ny1) * 0.5f;
            l->rad = fmaxf(nx1 - nx0, ny1 - ny0) * 0.5f;
            l->z += (z - l->z) * k;
            l->r += (r - l->r) * k; l->g += (g - l->g) * k; l->b += (b - l->b) * k;
            l->w += w;
            return;
        }
        if (l->w < sLights[weakest].w) {
            weakest = i;
        }
    }
    if (sLightCount < GS_LIGHTS) {
        i = sLightCount++;
    } else if (sLights[weakest].w < w) {
        i = weakest;
    } else {
        return;
    }
    sLights[i].x = cx; sLights[i].y = cy; sLights[i].rad = rad; sLights[i].z = z;
    sLights[i].r = r; sLights[i].g = g; sLights[i].b = b; sLights[i].w = w;
}

/* The ramp `px` (w x h, GS RGBA) redrawn at `sharp` (1..100) into a new picture 256 wide: *ow, *oh. NULL: left as
   it is. */
static uint32_t *toon_sharpen(const uint32_t *px, uint32_t w, uint32_t h, int sharp, uint32_t *ow, uint32_t *oh) {
    static const float kCool[3] = {0.84f, 0.84f, 1.10f};
    const uint32_t W = w < 256 ? 256 : w;
    /* At widths of 256 or more, the output has the same dimensions. In that case
       each source texel maps to itself, so transform the existing row in place. */
    uint32_t *out = W == w ? (uint32_t *)px : (uint32_t *)malloc((size_t)W * h * 4), x, y;
    const float k = sharp / 100.0f;
    if (out == NULL) {
        return NULL;
    }
    for (y = 0; y < h; y++) {
        const uint8_t *row = (const uint8_t *)(px + (size_t)y * w);
        float lmin = 1e9f, lmax = -1e9f, lit[3], shade[3], ll, sl;
        uint32_t imin = 0, imax = 0;
        int ch;
        for (x = 0; x < w; x++) {
            const uint8_t *c = row + x * 4;
            float l = c[0] * 0.3f + c[1] * 0.59f + c[2] * 0.11f;
            if (l < lmin) { lmin = l; imin = x; }
            if (l > lmax) { lmax = l; imax = x; }
        }
        for (ch = 0; ch < 3; ch++) { /* the shadow tone a little over a third of the way to the lit one: its darkest
                                        alone made dark suits nearly black */
            lit[ch] = row[imax * 4 + ch];
            shade[ch] = row[imin * 4 + ch] + (lit[ch] - row[imin * 4 + ch]) * 0.38f;
        }
        ll = (lit[0] + lit[1] + lit[2]) / 3.0f;
        sl = (shade[0] + shade[1] + shade[2]) / 3.0f;
        for (x = 0; x < W; x++) {
            /* the original at this point of the wider ramp, linearly */
            float sx = ((float)x + 0.5f) * w / W - 0.5f, f, l, t, e;
            int x0 = (int)floorf(sx), x1 = x0 + 1;
            uint8_t o[4], *dst = (uint8_t *)(out + (size_t)y * W + x);
            if (W == w) {
                o[0] = row[x * 4 + 0];
                o[1] = row[x * 4 + 1];
                o[2] = row[x * 4 + 2];
                o[3] = row[x * 4 + 3];
            } else {
                f = sx - (float)x0;
                x0 = x0 < 0 ? 0 : x0 > (int)w - 1 ? (int)w - 1 : x0;
                x1 = x1 < 0 ? 0 : x1 > (int)w - 1 ? (int)w - 1 : x1;
                for (ch = 0; ch < 4; ch++) {
                    o[ch] = (uint8_t)(row[x0 * 4 + ch] + (row[x1 * 4 + ch] - row[x0 * 4 + ch]) * f + 0.5f);
                }
            }
            l = o[0] * 0.3f + o[1] * 0.59f + o[2] * 0.11f;
            t = lmax - lmin > 4.0f ? (l - lmin) / (lmax - lmin) : 0.5f;
            e = t < 0.36f ? 0.0f : t > 0.6f ? 1.0f : (t - 0.36f) / 0.24f; /* (the soft edge) */
            e = e * e * (3.0f - 2.0f * e);
            for (ch = 0; ch < 3; ch++) {
                float b = ll + (lit[ch] - ll) * 1.12f;                 /* (lit: a little more saturated) */
                float a = (sl + (shade[ch] - sl) * 1.15f) * kCool[ch]; /* (shadow: saturated, cooler) */
                float want = a + (b - a) * e;
                want = want < 0.0f ? 0.0f : want > 255.0f ? 255.0f : want;
                dst[ch] = (uint8_t)(o[ch] + (want - o[ch]) * k + 0.5f);
            }
            dst[3] = o[3];
        }
    }
    *ow = W;
    *oh = h;
    return out;
}

/* The 256-colour tables as textures, by their entries (64 slots): found by a hash, taken only if every entry is the
   same. (By the hash alone two different tables were one: the object glow's table and the glare's ramp, which differ
   only in alpha, came out the same with teen Gohan's third costume on Namek, and the glow of the fighters was drawn
   through the glare's ramp, every pixel of the stage as if it glowed: a white picture, seen by a player.) */
static struct { uint32_t hash, last, cbp, gen0, gen1; GsTex tex; } sCluts[MAX_CLUTS];
static uint32_t *sClutPx[MAX_CLUTS]; /* Allocate the 1 KiB exact-match snapshot only for occupied slots. */

static uint32_t tex_bucket(uint64_t t0, uint64_t texa, uint32_t gen) {
    uint64_t h = (t0 ^ (texa * 0x9E3779B97F4A7C15ull) ^ ((uint64_t)gen << 17)) * 0xD6E8FEB86659FD93ull;
    return (uint32_t)(h >> 40) & (TEX_BUCKETS - 1);
}

/* The Vulkan Android trim has waited for GPU idle. Drop only cache entries
   older than the normal two-second eviction window, then rebuild the open-
   addressing table so surviving textures remain reachable. */
static void gs_tex_cache_trim_idle(void) {
    unsigned keep = gGsFrame > 120u ? gGsFrame - 120u : 0u;
    int i, n = 0;
    if (sBackend == NULL || sBackend == &sGlBackend || gsTexCount <= 0) return;

    for (i = 0; i < gsTexCount; i++) {
        if (sTex[i].last >= keep) {
            if (n != i) sTex[n] = sTex[i];
            n++;
        } else {
            sBackend->texDestroy(sTex[i].tex);
        }
    }
    if (n == gsTexCount) return;

    gsTexCount = n;
    sLast = NULL;
    sLastPageValid = 0;
    memset(sTexBucket, 0, sizeof(sTexBucket));
    for (i = 0; i < gsTexCount; i++) {
        uint32_t h = tex_bucket(sTex[i].tex0, sTex[i].texa, sTex[i].gen);
        while (sTexBucket[h] != 0) {
            h = (h + 1) & (TEX_BUCKETS - 1);
        }
        sTexBucket[h] = (uint16_t)(i + 1);
    }
}

/* CLUT textures are cache-only resources. The Vulkan Android trim waits for
   GPU idle, so stale palettes can be released and their CPU snapshots cleared. */
static void gs_clut_cache_trim_idle(void) {
    unsigned keep = gGsFrame > 120u ? gGsFrame - 120u : 0u;
    int i;
    if (sBackend == NULL || sBackend == &sGlBackend) return;

    for (i = 0; i < MAX_CLUTS; i++) {
        if (sCluts[i].tex == 0 || sCluts[i].last >= keep) continue;
        sBackend->texDestroy(sCluts[i].tex);
        free(sClutPx[i]);
        sClutPx[i] = NULL;
        memset(&sCluts[i], 0, sizeof(sCluts[i]));
    }
}

/* A hash of the palette entries a texture uses (16 or 256 at `cbp`), remembered until one of the palette's pages is
   written again. The page hashes are too coarse here: a page holds up to 32 palettes, and the game rewrites some
   of them every frame (lit palettes, the fighters' palettes painted for the see-through pass), which made every
   texture with a palette in the same page count as new and be decoded again, hundreds per frame on some stages. */
static uint32_t clut_hash(uint32_t cbp, uint32_t cpsm, uint32_t count) {
    static struct { uint32_t key, gen0, gen1, hash; } memo[1024];
    uint32_t key = cbp << 5 | cpsm << 1 | (count == 256), slot = (key * 2654435761u) >> 22, h = 2166136261u, i;
    uint32_t g0 = gGsPageGen[(cbp / 32) & 511], g1 = gGsPageGen[(cbp / 32 + 1) & 511];

    if (memo[slot].key == key + 1 && memo[slot].gen0 == g0 && memo[slot].gen1 == g1) {
        if (gDrawTexProfileActive) { gDrawTexClutHits++; }
        return memo[slot].hash;
    }
    if (gDrawTexProfileActive) {
        uint64_t start = gpu_now();
        gDrawTexClutMisses++;
        if (memo[slot].key != 0 && memo[slot].key != key + 1) { gDrawTexClutCollisions++; }
        for (i = 0; i < count; i++) {
            h = (h ^ Gs_VramRead(cbp, 1, cpsm, i & 15, i >> 4)) * 16777619u;
        }
        gDrawTexClutHashNs += gpu_now() - start;
    } else {
        for (i = 0; i < count; i++) {
            h = (h ^ Gs_VramRead(cbp, 1, cpsm, i & 15, i >> 4)) * 16777619u;
        }
    }
    memo[slot].key = key + 1;
    memo[slot].gen0 = g0;
    memo[slot].gen1 = g1;
    memo[slot].hash = h;
    return h;
}

/* Tenkaichi Budokai Online: its pictures (include/menu/tbo_art.h). The game draws one as a sprite whose TEX0 has the
   reserved format TBO_PSM and the picture's number in CBP (src/menu/port_tbo.c); it is read from tbo/ui/<name>.png
   next to the program the first time and kept, at the PNG's own size, so it is drawn at full resolution and in the
   game's own order. */
#include "../../../include/menu/tbo_art.h"
static int tex_reduce_on(void) { /* large textures halved: always on in the Android build */
    return 1;
}
#define TBO_NAME(id, name) name,
static const char *const kTboNames[TBO_ART_COUNT] = {TBO_ART_LIST(TBO_NAME)};
#undef TBO_NAME
static GsTex sTboTex[TBO_ART_COUNT];
static unsigned char sTboMissing[TBO_ART_COUNT]; /* not found or not readable: not looked for again */
static GsTex sLangTex[3];
static unsigned char sLangMissing[3];

/* Makes a texture of RGBA pixels (the GS's alpha) with its smaller copies, each half the one before, averaged by
   2 x 2: these pictures are mostly shown smaller than they are (letters, the crest), and one sample of the full
   picture per pixel shimmers. Takes `px`; 0 if no texture could be had. */
static GsTex tbo_upload(uint32_t *px, uint32_t w, uint32_t h) {
    uint32_t *lv[12];
    uint32_t lw[12], lh[12], x, y;
    int levels = 1, k;
    GsTex tex;

    lv[0] = px;
    lw[0] = w;
    lh[0] = h;
    while (px != NULL && levels < 12 && (lw[levels - 1] > 1 || lh[levels - 1] > 1)) {
        uint32_t pw = lw[levels - 1], ph = lh[levels - 1], nw = pw > 1 ? pw / 2 : 1, nh = ph > 1 ? ph / 2 : 1;
        uint32_t *src = lv[levels - 1], *dst = malloc((size_t)nw * nh * 4);
        if (dst == NULL) {
            break;
        }
        for (y = 0; y < nh; y++) {
            for (x = 0; x < nw; x++) {
                uint32_t x0 = x * 2 < pw ? x * 2 : pw - 1, x1 = x * 2 + 1 < pw ? x * 2 + 1 : pw - 1;
                uint32_t y0 = y * 2 < ph ? y * 2 : ph - 1, y1 = y * 2 + 1 < ph ? y * 2 + 1 : ph - 1;
                uint32_t c[4] = {src[y0 * pw + x0], src[y0 * pw + x1], src[y1 * pw + x0], src[y1 * pw + x1]}, out = 0, ch;
                uint32_t aw = 0;
                for (k = 0; k < 4; k++) {
                    aw += c[k] >> 24;
                }
                for (ch = 0; ch < 24; ch += 8) { /* colour weighted by alpha: no dark rims round what is cut out */
                    uint32_t sum = 0;
                    for (k = 0; k < 4; k++) {
                        sum += ((c[k] >> ch) & 0xFF) * ((c[k] >> 24) + (aw == 0 ? 1 : 0));
                    }
                    out |= (aw != 0 ? sum / aw : sum / 4) << ch;
                }
                dst[y * nw + x] = out | ((aw + 2) / 4) << 24;
            }
        }
        lv[levels] = dst;
        lw[levels] = nw;
        lh[levels] = nh;
        levels++;
    }
    if (px != NULL && sBackend->texSlotsLeft() < levels) {
        for (k = 1; k < levels; k++) {
            free(lv[k]);
        }
        levels = 1;
    }
    tex = px != NULL ? backend_tex_create(w, h, GS_TEXFMT_RGBA8, levels, 3) : 0;
    if (tex == 0) {
        for (k = 0; k < levels; k++) {
            free(lv[k]);
        }
        return 0;
    }
    for (k = 0; k < levels; k++) {
        sBackend->texUpload(tex, k, lw[k], lh[k], GS_TEXFMT_RGBA8, lv[k], lw[k] * lh[k] * 4);
    }
    return tex;
}


/* One 8x8 atlas: convert its PNG alpha to the GS convention (128 = opaque), then cache on this backend. */
static GsTex environment_ripple_texture(void) {
    static const char rel[] = "Extra/DragonEnvironment/Effects/rain_ripples_loop_sheet_2048.png";
    char path[1024];
    const char *base = SDL_GetBasePath();
    SDL_Surface *png = NULL, *rgba = NULL;
    uint32_t *pixels, x, y;
    GsTex tex;
    if (sBackend == NULL || sBackend->texSlotsLeft() <= 0) return 0;
    if (sEnvRippleBackend != sBackend) { sEnvRippleTexture = 0; sEnvRippleBackend = sBackend; }
    if (sEnvRippleTexture != 0) return sEnvRippleTexture;
    if (base != NULL) {
        snprintf(path, sizeof(path), "%s%s", base, rel);
        png = SDL_LoadPNG(path);
    }
    if (png == NULL) png = SDL_LoadPNG(rel);
    if (png == NULL) {
        snprintf(path, sizeof(path), "port/android/app/src/main/assets/%s", rel);
        png = SDL_LoadPNG(path);
    }
    if (png == NULL) { fprintf(stderr, "bt3: rain ripples: missing %s\n", rel); return 0; }
    rgba = SDL_ConvertSurface(png, SDL_PIXELFORMAT_RGBA32);
    SDL_DestroySurface(png);
    if (rgba == NULL || rgba->w != 2048 || rgba->h != 2048) {
        fprintf(stderr, "bt3: rain ripples: atlas must be 2048x2048\n");
        if (rgba != NULL) SDL_DestroySurface(rgba);
        return 0;
    }
    pixels = (uint32_t *)malloc((size_t)2048 * 2048 * 4);
    if (pixels == NULL) { SDL_DestroySurface(rgba); return 0; }
    for (y = 0; y < 2048; y++) {
        const uint8_t *row = (const uint8_t *)rgba->pixels + (size_t)y * rgba->pitch;
        for (x = 0; x < 2048; x++) {
            const uint8_t *c = row + (size_t)x * 4;
            uint32_t a = ((uint32_t)c[3] * 128u + 127u) / 255u;
            pixels[(size_t)y * 2048 + x] = (uint32_t)c[0] | ((uint32_t)c[1] << 8) |
                                            ((uint32_t)c[2] << 16) | (a << 24);
        }
    }
    SDL_DestroySurface(rgba);
    tex = tbo_upload(pixels, 2048, 2048);
    if (tex != 0) { sEnvRippleTexture = tex; fprintf(stderr, "bt3: rain ripples: loaded 64-frame ground atlas\n"); }
    return tex;
}

static void environment_ripple_spawn(EnvRippleView *view) {
    int i, slot = 0;
    float b, root, a;
    const float *t;
    EnvRipple *r;
    if (view->triangleCount <= 0) return;
    for (i = 0; i < ENV_RIPPLE_MAX; i++) {
        if (!view->ripples[i].active) { slot = i; break; }
        if (view->ripples[i].age / view->ripples[i].life >
            view->ripples[slot].age / view->ripples[slot].life) slot = i;
    }
    t = view->triangles[(int)(env_ripple_random() * (float)view->triangleCount)];
    root = sqrtf(env_ripple_random()); b = env_ripple_random(); a = 1.0f - root;
    r = &view->ripples[slot];
    r->x = a*t[0] + root*(1.0f-b)*t[3] + root*b*t[6];
    r->y = a*t[1] + root*(1.0f-b)*t[4] + root*b*t[7] - 0.025f;
    r->z = a*t[2] + root*(1.0f-b)*t[5] + root*b*t[8];
    r->age = 0.0f; r->life = 0.82f + env_ripple_random()*0.38f;
    r->size = 0.85f + env_ripple_random()*1.15f;
    r->flip = (unsigned)(env_ripple_random()*4.0f); r->active = 1;
}

/* 3D impacts use actual collision triangles and the stage depth buffer, never screen-space rectangles. */
static void environment_ground_ripples_append(void) {
    PortEnvironmentState env;
    EnvParticleView views[ENV_RIPPLE_VIEWS];
    GsDraw draws[ENV_RIPPLE_VIEWS];
    Vu0Uniform uniforms[ENV_RIPPLE_VIEWS];
    uint64_t now = SDL_GetTicksNS();
    uint32_t baseVerts = gsVuVertCount, baseIndices = gsVuIdxCount;
    int viewCount = 0, lastWorld = -1, drawCount = 0, i, j, insertAt, pipeline;
    if (sBackend == NULL || !PortEnvironment_Read(&env) || !env.enabled ||
        (env.weather != PORT_ENV_WEATHER_RAIN && env.weather != PORT_ENV_WEATHER_STORM) ||
        env.weather_intensity < 0.05f || gGsMainFbp < 0) return;
    if (environment_ripple_texture() == 0) return;
    pipeline = sBackend->pipeGet(69u | (2u << 10) | (15u << 16) | (2u << 20) | (1u << 23));
    if (pipeline < 0) return;
    memset(views, 0, sizeof(views));
    for (i = 0; i < (int)gsDrawCount; i++) {
        const GsDraw *d = &gsDraws[i];
        if (d->target < 0 || d->target >= gsTargetCount ||
            gsTargets[d->target].fbp != (uint32_t)gGsMainFbp) continue;
        if (d->vu != 0) lastWorld = i;
        if (d->vu != 2 || d->uniform < 0 || (uint32_t)d->uniform >= gsVuUniCount ||
            d->scissor[2] <= 0 || d->scissor[3] <= 0) continue;
        for (j = 0; j < viewCount; j++)
            if (views[j].target == d->target &&
                memcmp(views[j].scissor, d->scissor, sizeof(d->scissor)) == 0) break;
        if (j == viewCount && viewCount < ENV_RIPPLE_VIEWS) {
            views[j].target = d->target;
            memcpy(views[j].scissor, d->scissor, sizeof(d->scissor));
            viewCount++;
        }
        if (j < viewCount) views[j].uniform = d->uniform;
    }
    if (viewCount == 0 || lastWorld < 0) return;
    for (i = 0; i < viewCount; i++) {
        EnvRippleView *state = &sEnvRippleViews[i];
        const Vu0Uniform *camera = &gsVuUni[views[i].uniform];
        Vu0Uniform u;
        float inv[16], clip[4], world[4], cx, cy, cz, dt;
        int p, k, active = 0;
        int sx = (int)floorf(views[i].scissor[0] / SCALE);
        int sy = (int)floorf(views[i].scissor[1] / SCALE);
        int sw = (int)ceilf(views[i].scissor[2] / SCALE);
        int sh = (int)ceilf(views[i].scissor[3] / SCALE);
        float depthMax = fabsf(camera->misc[2]);
        float spawnRate = env.ripple_rate * 0.01f;
        if (sw <= 0 || sh <= 0 || depthMax < 1.0f ||
            !env_matrix_inverse(camera->screen, inv)) continue;
        /* Unproject the centre of this viewport into the actual scene. The old
           inv[8..11] shortcut used only the depth-axis column, omitted viewport
           offsets and translation, and could select a completely unrelated stage
           zone for the collision query. */
        clip[0] = (float)sx + (float)sw * 0.5f + camera->misc[0];
        clip[1] = (float)sy + (float)sh * 0.5f + camera->misc[1];
        clip[2] = depthMax * 0.5f;
        clip[3] = 1.0f;
        for (k = 0; k < 4; k++) {
            world[k] = inv[k] * clip[0] + inv[4 + k] * clip[1] +
                       inv[8 + k] * clip[2] + inv[12 + k] * clip[3];
        }
        if (!isfinite(world[3]) || fabsf(world[3]) < 1.0e-6f) continue;
        cx = world[0] / world[3];
        cy = world[1] / world[3];
        cz = world[2] / world[3];
        if (!isfinite(cx) || !isfinite(cy) || !isfinite(cz)) continue;
        if (state->queryNs == 0 || now < state->queryNs || now-state->queryNs >= 500000000ull ||
            (cx-state->camera[0])*(cx-state->camera[0]) +
            (cy-state->camera[1])*(cy-state->camera[1]) +
            (cz-state->camera[2])*(cz-state->camera[2]) > 144.0f) {
            state->triangleCount = StgRain_Collect(cx,cy,cz,48.0f,ENV_RIPPLE_TRI_MAX,&state->triangles[0][0]);
            state->camera[0]=cx; state->camera[1]=cy; state->camera[2]=cz; state->queryNs=now;
        }
        dt = state->lastNs == 0 || now < state->lastNs ? 0.0f : (float)(now-state->lastNs)/1000000000.0f;
        state->lastNs=now; if (dt>0.05f) dt=0.05f;
        for (p=0;p<ENV_RIPPLE_MAX;p++) if (state->ripples[p].active) {
            state->ripples[p].age += dt;
            if (state->ripples[p].age >= state->ripples[p].life) state->ripples[p].active=0;
            else active++;
        }
        if (state->triangleCount <= 0) continue;
        if (spawnRate > 0.0f && active==0 && state->queryNs==now) {
            int initialSpawns = (int)(8.0f * spawnRate + 0.5f);
            for (p=0;p<initialSpawns;p++) environment_ripple_spawn(state);
        }
        state->spawnAccumulator += dt * (env.weather==PORT_ENV_WEATHER_STORM?27.0f:16.0f) *
                                  (0.25f+env.weather_intensity*0.75f) * spawnRate;
        while (state->spawnAccumulator>=1.0f) {
            environment_ripple_spawn(state); state->spawnAccumulator-=1.0f;
        }
        active=0;
        for (p=0;p<ENV_RIPPLE_MAX;p++) if (state->ripples[p].active) active++;
        if (active==0) continue;
        uint64_t verticesNeeded = (uint64_t)gsVuVertCount + (uint32_t)active * 6u;
        uint64_t indicesNeeded = (uint64_t)gsVuIdxCount + (uint32_t)active * 6u;
        uint64_t uniformsNeeded = (uint64_t)gsVuUniCount + (uint32_t)drawCount + 1u;
        uint64_t drawsNeeded = (uint64_t)gsDrawCount + (uint32_t)drawCount + 1u;
        if (verticesNeeded > MAX_VU_VERTS || indicesNeeded > MAX_VU_IDX ||
            uniformsNeeded > MAX_VU_UNIFORMS || drawsNeeded > MAX_DRAWS ||
            !gs_vu_verts_reserve((uint32_t)verticesNeeded) ||
            !gs_vu_idx_reserve((uint32_t)indicesNeeded) ||
            !gs_vu_uni_reserve((uint32_t)uniformsNeeded) ||
            !gs_draws_reserve((uint32_t)drawsNeeded)) {
            gsVuVertCount=baseVerts; gsVuIdxCount=baseIndices; return;
        }
        camera = &gsVuUni[views[i].uniform]; /* the reserve above may have moved the uniform store */
        u=*camera;
        {
            uint32_t first=gsVuIdxCount;
            for (p=0;p<ENV_RIPPLE_MAX;p++) {
                const EnvRipple *r=&state->ripples[p];
                float progress,half,fade,alpha,u0,u1,v0,v1,q[6][4];
                int frame,col,row,k;
                if (!r->active) continue;
                progress=r->age/r->life; if(progress<0.0f)progress=0.0f; if(progress>1.0f)progress=1.0f;
                frame=(int)(progress*64.0f); if(frame>63)frame=63;
                col=frame&7; row=frame>>3;
                u0=col*0.125f+0.00035f; u1=(col+1)*0.125f-0.00035f;
                v0=row*0.125f+0.00035f; v1=(row+1)*0.125f-0.00035f;
                if(r->flip&1u){float t=u0;u0=u1;u1=t;}
                if(r->flip&2u){float t=v0;v0=v1;v1=t;}
                half=r->size*(0.58f+0.38f*progress);
                fade=progress<0.12f?0.55f+progress*3.75f:1.0f-(progress-0.12f)*0.62f;
                if(fade<0.12f)fade=0.12f; alpha=128.0f*fade*0.82f;
                q[0][0]=r->x-half;q[0][1]=r->z-half;q[0][2]=u0;q[0][3]=v0;
                q[1][0]=r->x+half;q[1][1]=r->z-half;q[1][2]=u1;q[1][3]=v0;
                q[2][0]=r->x+half;q[2][1]=r->z+half;q[2][2]=u1;q[2][3]=v1;
                q[3][0]=r->x-half;q[3][1]=r->z-half;q[3][2]=u0;q[3][3]=v0;
                q[4][0]=r->x+half;q[4][1]=r->z+half;q[4][2]=u1;q[4][3]=v1;
                q[5][0]=r->x-half;q[5][1]=r->z+half;q[5][2]=u0;q[5][3]=v1;
                for(k=0;k<6;k++){
                    float *v=&gsVuVerts[(size_t)gsVuVertCount*12];
                    v[0]=q[k][0];v[1]=r->y;v[2]=q[k][1];v[3]=1.0f;
                    v[4]=255.0f;v[5]=255.0f;v[6]=255.0f;v[7]=alpha;
                    v[8]=q[k][2];v[9]=q[k][3];v[10]=1.0f;v[11]=0.0f;
                    gsVuIdx[gsVuIdxCount++]=gsVuVertCount++;
                }
            }
            memset(&draws[drawCount],0,sizeof(draws[drawCount]));
            draws[drawCount].vu=2; draws[drawCount].uniform=(int)gsVuUniCount+drawCount;
            draws[drawCount].first=first; draws[drawCount].count=gsVuIdxCount-first;
            draws[drawCount].target=views[i].target; draws[drawCount].tex=sEnvRippleTexture;
            draws[drawCount].sampler=1; draws[drawCount].pipeline=pipeline;
            draws[drawCount].mode[0]=1; draws[drawCount].mode[1]=0; draws[drawCount].mode[2]=1;
            memcpy(draws[drawCount].scissor,views[i].scissor,sizeof(draws[drawCount].scissor));
            uniforms[drawCount]=u; drawCount++;
        }
    }
    if(drawCount==0)return;
    insertAt=lastWorld+1;
    if(insertAt<0||insertAt>(int)gsDrawCount){gsVuVertCount=baseVerts;gsVuIdxCount=baseIndices;return;}
    memmove(&gsDraws[insertAt+drawCount],&gsDraws[insertAt],
            (gsDrawCount-(uint32_t)insertAt)*sizeof(GsDraw));
    for(i=0;i<drawCount;i++){
        gsVuUni[gsVuUniCount++]=uniforms[i]; gsDraws[insertAt+i]=draws[i];
        gsTargets[draws[i].target].draws++;
        gsTargets[draws[i].target].gen=gGsPageGen[gsTargets[draws[i].target].fbp&511];
    }
    gsDrawCount+=(uint32_t)drawCount;
}

/* The lines of letters (gs/tbo_text.c): each place's texture and what it shows; a texture drawn in this frame is
   kept until the next (the line changed under it: the old one is shown once more). */
extern uint32_t TboText_Version(uint32_t id);
extern uint32_t *TboText_Pixels(uint32_t id, uint32_t *version, uint32_t *w, uint32_t *h);
static struct {
    GsTex tex;
    uint32_t version, frame;
} sTboText[TBO_TEXT_SLOTS];

static GsTex tbo_text_texture(uint32_t id) {
    uint32_t slot = id - TBO_TEXT_BASE, version = TboText_Version(id), w, h, *px;
    GsTex tex;

    if (sTboText[slot].tex != 0 && (sTboText[slot].version == version || sTboText[slot].frame == gGsFrame)) {
        sTboText[slot].frame = gGsFrame;
        return sTboText[slot].tex;
    }
    if (sBackend->texSlotsLeft() <= 0) {
        return sTboText[slot].tex != 0 ? sTboText[slot].tex : gsWhite;
    }
    px = TboText_Pixels(id, &version, &w, &h);
    tex = px != NULL ? tbo_upload(px, w, h) : 0;
    if (tex == 0) {
        static unsigned failures;
        if (failures++ < 12) {
            fprintf(stderr, "[media][texture] menu text upload failed slot=%d size=%ux%u frame=%u\n", slot, w, h, gGsFrame);
        }
        return sTboText[slot].tex != 0 ? sTboText[slot].tex : gsWhite;
    }
    if (sTboText[slot].tex != 0) {
        sBackend->texDestroy(sTboText[slot].tex);
    }
    sTboText[slot].tex = tex;
    sTboText[slot].version = version;
    sTboText[slot].frame = gGsFrame;
    return tex;
}

static GsTex tbo_texture(uint32_t id) {
    char path[1024] = {0};
    SDL_Surface *png = NULL, *rgba = NULL;
    uint8_t *native = NULL;
    int nativeW = 0, nativeH = 0;
    uint32_t *px, w, h, x, y;
    GsTex tex;
    const char *base;
    GsTex *cached;
    unsigned char *missing;
    int languageArt = id >= TBO_LANG_BG && id <= TBO_LANG_ARROW_RIGHT;

    if (id >= TBO_TEXT_BASE && id < TBO_TEXT_BASE + TBO_TEXT_SLOTS) {
        return tbo_text_texture(id);
    }
    if (id >= TBO_ART_COUNT && !languageArt) {
        return gsWhite;
    }
    cached = languageArt ? &sLangTex[id - TBO_LANG_BG] : &sTboTex[id];
    missing = languageArt ? &sLangMissing[id - TBO_LANG_BG] : &sTboMissing[id];
    if (*missing) return gsWhite;
    if (*cached != 0) {
        return *cached;
    }
    if (sBackend->texSlotsLeft() <= 0) {
        return gsWhite; /* (no room this frame: the next one tries again) */
    }
    if (languageArt) {
        if (MenuLabels_LanguageArtPixels((int)id, &native, &nativeW, &nativeH)) {
            w = (uint32_t)nativeW;
            h = (uint32_t)nativeH;
            snprintf(path, sizeof(path), "EU disc PZS3EU0.AFS selector texture %u", (unsigned)id);
        }
    } else {
        base = SDL_GetBasePath();
        snprintf(path, sizeof(path), "%stbo/ui/%s.png", base != NULL ? base : "", kTboNames[id]);
        png = SDL_LoadPNG(path);
        if (png == NULL) {
            snprintf(path, sizeof(path), "tbo/ui/%s.png", kTboNames[id]);
            png = SDL_LoadPNG(path);
        }
        if (png == NULL) { /* a source checkout: the pictures where they are kept (port/tbo/ui) */
            snprintf(path, sizeof(path), "port/tbo/ui/%s.png", kTboNames[id]);
            png = SDL_LoadPNG(path);
        }
    }
    rgba = png != NULL ? SDL_ConvertSurface(png, SDL_PIXELFORMAT_RGBA32) : NULL;
    if (png != NULL) {
        SDL_DestroySurface(png);
    }
    if (native == NULL && rgba == NULL) {
        fprintf(stderr, "bt3: artwork: cannot read %s\n", languageArt ? "EU disc selector textures" : path);
        *missing = 1;
        return gsWhite;
    }
    if (rgba != NULL) {
        w = (uint32_t)rgba->w;
        h = (uint32_t)rgba->h;
    }
    px = malloc((size_t)w * h * 4);
    for (y = 0; px != NULL && y < h; y++) {
        const uint8_t *row = native != NULL ? native + (size_t)y * w * 4 : (const uint8_t *)rgba->pixels + (size_t)y * rgba->pitch;
        for (x = 0; x < w; x++) {
            const uint8_t *c = row + x * 4;
            uint32_t imageAlpha = c[3];
            uint32_t a;
            /* The original arrow textures use 127 for their solid pixels. Preserve the antialiased edge while
               bringing the chevron itself up to full opacity over the green selection bar. */
            if (languageArt && id != TBO_LANG_BG) {
                imageAlpha = imageAlpha * 2 > 255 ? 255 : imageAlpha * 2;
            }
            a = (imageAlpha * 128 + 127) / 255; /* the GS's alpha: 0x80 is opaque */
            px[y * w + x] = (uint32_t)c[0] | ((uint32_t)c[1] << 8) | ((uint32_t)c[2] << 16) | (a << 24);
            /* the window: its inside is bands of two teals, which fall anywhere under the lines at the sizes it is
               drawn (src/menu/port_tbo.c, Tb_Panel). Every teal pixel is the darker one; the frame (grey, nearly
               black) is not teal and stays, its round corners with it. */
            if (id == TBO_KIT_WINDOW && c[3] == 255 && c[0] < 60 && c[1] >= 60 && c[1] <= 125 && c[2] + 10 >= c[1] && c[2] <= c[1] + 15) {
                px[y * w + x] = 27u | (86u << 8) | (92u << 16) | (a << 24);
            }
        }
    }
    free(native);
    if (rgba != NULL) SDL_DestroySurface(rgba);
    tex = tbo_upload(px, w, h);
    if (tex == 0) {
        return gsWhite;
    }
    *cached = tex;
    fprintf(stderr, "bt3: artwork: %s (%ux%u)\n", path, (unsigned)w, (unsigned)h);
    return tex;
}

/* How much of a texture pack's pictures a frame takes in (BT3_PACK_FRAME_MB, 4 MB; 0: no limit). Each one in is
   copied in the frame (pack_texture) and again into the upload at its end, and the driver then takes it over: with a
   large pack (18 597 DXT5 pictures, mostly 512 x 512 and 1024 x 1024 with their smaller copies) a fight's new
   effects brought 26 to 34 MB into one frame, 13 to 23 ms of uploading and as long again handing the frame over.
   Past the budget a texture keeps the original for a frame or two more and its replacement comes in a following
   frame, the way one whose file is still being read does (pack_arrived). At least one a frame comes in. */
static int pack_budget_take(const TexPackImage *pack) {
    static unsigned frame = ~0u;
    static uint64_t used, budget = ~0ull;
    uint64_t bytes = 0;
    int level;

    if (budget == ~0ull) {
        const char *e = getenv("BT3_PACK_FRAME_MB");
        budget = (uint64_t)(e != NULL ? atoi(e) : 4) * 1024 * 1024;
    }
    if (frame != gGsFrame) {
        frame = gGsFrame;
        used = 0;
    }
    for (level = 0; level < pack->levels; level++) {
        bytes += pack->bytes[level];
    }
    if (budget != 0 && used != 0 && used + bytes > budget) {
        return 0;
    }
    used += bytes;
    return 1;
}

/* Upload a pack's mip levels. Vulkan borrows the cache bytes until frameEnd copies them to
   its transfer buffer; OpenGL consumes them synchronously. On bookkeeping OOM, retain the
   original owned-copy path rather than risking a dangling cache pointer. */
static GsTex pack_texture(const TexPackImage *pack, int id, int *held, int budgetReserved) {
    uint8_t *copies[TEXPACK_MAX_LEVELS] = {0};
    GsTex tex;
    int level;
    *held = 0;
    if (pack->levels <= 0 || pack->levels > TEXPACK_MAX_LEVELS ||
        sBackend->texSlotsLeft() < pack->levels) {
        return 0;
    }
    tex = budgetReserved ? backend_tex_create_raw(pack->w, pack->h, pack->format & 3, pack->levels, 2) : backend_tex_create(pack->w, pack->h, pack->format & 3, pack->levels, 2);
    if (tex == 0) return 0;

    /* OpenGL consumes client pixels before texUploadBorrowed returns. It needs neither the
       Vulkan frame pin nor emergency copies if pin bookkeeping is out of memory. The caller's
       TexPack_GetPinned reference remains held throughout these synchronous uploads. */
    if (GsGpu_BackendIsGl()) {
        for (level = 0; level < pack->levels; level++) {
            uint32_t lw = pack->w >> level ? pack->w >> level : 1, lh = pack->h >> level ? pack->h >> level : 1;
            (void)sBackend->texUploadBorrowed(tex, level, lw, lh, pack->format & 3, pack->data[level], pack->bytes[level]);
        }
        return tex;
    }

    *held = pack_pin_hold(id);
    if (!*held) {
        /* Allocate every fallback copy before queueing any level: a partial OOM must not leave
           uploads pointing at a texture that the caller is about to discard. */
        for (level = 0; level < pack->levels; level++) {
            copies[level] = (uint8_t *)malloc(pack->bytes[level]);
            if (copies[level] == NULL) {
                int n;
                for (n = 0; n < level; n++) free(copies[n]);
                sBackend->texDestroy(tex);
                return 0;
            }
            memcpy(copies[level], pack->data[level], pack->bytes[level]);
        }
    }
    for (level = 0; level < pack->levels; level++) {
        uint32_t lw = pack->w >> level ? pack->w >> level : 1, lh = pack->h >> level ? pack->h >> level : 1;
        if (*held) {
            (void)sBackend->texUploadBorrowed(tex, level, lw, lh, pack->format & 3, pack->data[level], pack->bytes[level]);
        } else {
            (void)sBackend->texUpload(tex, level, lw, lh, pack->format & 3, copies[level], pack->bytes[level]);
        }
    }
    return tex;
}

/* A texture made from the original while its replacement was still being read: once the file is in, it is made
   again from that, at its first use in a frame. The one it replaces may still be in the lists of the frames before
   (Smooth motion draws the last one again while the game makes the next): it is released a few frames later. */
static void pack_arrived(Tex *c) {
    static struct { GsTex tex; unsigned frame; } old[256];
    static unsigned oldHead, oldTail;
    TexPackImage pack;
    GsTex tex;
    int got;

    while (oldTail != oldHead && old[oldTail & 255].frame + 4 <= gGsFrame) {
        sBackend->texDestroy(old[oldTail++ & 255].tex);
    }
    got = TexPack_GetPinned(c->pack, &pack);
    if (got < 0 || !sTexPackOn) {
        if (got > 0) { TexPack_Release(c->pack); }
        c->pack = -1;
        return;
    }
    if (got > 0 && !sBackend->texFormatSupported(pack.format & 3)) {
        TexPack_Release(c->pack);
        c->pack = -1; /* this backend cannot sample the pack format; keep the original GS texture */
        return;
    }
    if (got == 0 || oldHead - oldTail == 256 || sBackend->texSlotsLeft() < pack.levels || !pack_budget_take(&pack)) {
        if (got > 0) { TexPack_Release(c->pack); }
        return; /* (not yet: asked again at the next frame's first use) */
    }
    {
        int held = 0;
        tex = pack_texture(&pack, c->pack, &held, 0);
        if (!held) { TexPack_Release(c->pack); }
    }
    if (tex == 0) {
        return;
    }
    old[oldHead & 255].tex = c->tex;
    old[oldHead++ & 255].frame = gGsFrame;
    c->tex = tex;
    c->replaced = 1;
    c->rw = pack.w;
    c->rh = pack.h;
    c->amax = c->packAlpha;
    c->pack = -1;
    gGpuTexReplaced++;
}

/* Decoding a texture's rows: a large one is shared among worker threads (and the caller), which only read GS memory
   while the caller waits, so nothing after it changes. When a fight's first effects come, one frame decodes 10 to
   100 new textures; on one thread that was 20 to 30 ms of the frame. BT3_TEX_THREADS=<n>: that many workers (0: none;
   by default the logical processors less two, at most 7). */
typedef struct TexDecode {
    uint32_t tbp, tbw, psm, bits, tw, th;
    const uint32_t *lut; /* a palette's colours by index (bits <= 8) */
    uint32_t *px;
} TexDecode;

static void tex_decode_rows(const TexDecode *d, uint32_t y0, uint32_t y1) {
    uint32_t x, y;
    static int verify = -1;
    if (verify < 0) { verify = getenv("BT3_TEX_VERIFY") != NULL; } /* (checks the row reader against Gs_VramRead pixel by pixel) */
    for (y = y0; y < y1; y++) {
        uint32_t *o = d->px + (size_t)y * d->tw;
        Gs_VramReadRow(d->tbp, d->tbw, d->psm, 0, y, d->tw, o); /* (the stored bits; expanded below, in place) */
        if (verify) {
            for (x = 0; x < d->tw; x++) {
                if (o[x] != Gs_VramRead(d->tbp, d->tbw, d->psm, x, y)) {
                    fprintf(stderr, "tex-verify: MISMATCH psm %02X (%u,%u)\n", (unsigned)d->psm, (unsigned)x, (unsigned)y);
                    break;
                }
            }
        }
        /* (alpha is kept as the GS has it, 0x80 = opaque, up to 0xFF: the shader rescales it. Values above 0x80
           matter: the see-through pass gives palettes alpha 0xF9 to write an id) */
        if (d->bits > 8) {
            for (x = 0; x < d->tw; x++) { o[x] = Gs_Expand(o[x], d->psm); }
        } else if (d->bits == 8) {
            for (x = 0; x < d->tw; x++) { o[x] = d->lut[o[x] & 0xFF]; }
        } else {
            for (x = 0; x < d->tw; x++) { o[x] = d->lut[o[x] & 0xF]; }
        }
    }
}

#define TEX_DECODE_CHUNK 16 /* rows taken at a time */
static pthread_mutex_t sDecLock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t sDecWake = PTHREAD_COND_INITIALIZER, sDecDone = PTHREAD_COND_INITIALIZER;
static const TexDecode *sDecJob;
static unsigned sDecGen, sDecNext, sDecBusy;
static int sDecWorkers = -1;
static void tex_decode_share(const TexDecode *d) { /* takes chunks of rows until there are none left */
    for (;;) {
        uint32_t y0 = __atomic_fetch_add(&sDecNext, TEX_DECODE_CHUNK, __ATOMIC_RELAXED);
        if (y0 >= d->th) {
            return;
        }
        tex_decode_rows(d, y0, y0 + TEX_DECODE_CHUNK < d->th ? y0 + TEX_DECODE_CHUNK : d->th);
    }
}

static void *tex_decode_worker(void *arg) {
    unsigned seen = 0;
    char name[16];
    snprintf(name, sizeof(name), "bt3-tex-%u", (unsigned)(uintptr_t)arg);
    Port_ThreadName(name);
    for (;;) {
        const TexDecode *d;
        pthread_mutex_lock(&sDecLock);
        while (sDecGen == seen) {
            pthread_cond_wait(&sDecWake, &sDecLock);
        }
        seen = sDecGen;
        d = sDecJob;
        pthread_mutex_unlock(&sDecLock);
        {
            uint64_t t0 = mobile_profile_on() ? gpu_now() : 0;
            tex_decode_share(d);
            if (t0 != 0) {
                __atomic_fetch_add(&sDecWorkerNs, gpu_now() - t0, __ATOMIC_RELAXED);
                __atomic_fetch_add(&sDecWorkerJobs, 1u, __ATOMIC_RELAXED);
            }
        }
        pthread_mutex_lock(&sDecLock);
        if (--sDecBusy == 0) {
            pthread_cond_signal(&sDecDone);
        }
        pthread_mutex_unlock(&sDecLock);
    }
    return NULL;
}

static void tex_decode(const TexDecode *d) {
    if (mobile_profile_on()) {
        __atomic_fetch_add(&sDecJobs, 1u, __ATOMIC_RELAXED);
    }
    if (sDecWorkers < 0) {
        const char *e = getenv("BT3_TEX_THREADS");
        int n = e != NULL ? atoi(e) : SDL_GetNumLogicalCPUCores() - 2, i;
        /* Leave CPU headroom for the game and render threads on mobile SoCs. The caller also decodes rows. */
        if (e == NULL && n > 3) { n = 3; }
        sDecWorkers = n < 0 ? 0 : n > 7 ? 7 : n;
        for (i = 0; i < sDecWorkers; i++) {
            pthread_t t;
            if (pthread_create(&t, NULL, tex_decode_worker, (void *)(uintptr_t)i) != 0) {
                sDecWorkers = i;
                break;
            }
            pthread_detach(t);
        }
    }
    if (sDecWorkers == 0 || d->tw * d->th < 16384) { /* (a small one: waking the workers would cost more) */
        uint64_t t0 = mobile_profile_on() ? gpu_now() : 0;
        tex_decode_rows(d, 0, d->th);
        if (t0 != 0) {
            __atomic_fetch_add(&sDecCallerNs, gpu_now() - t0, __ATOMIC_RELAXED);
        }
        return;
    }
    pthread_mutex_lock(&sDecLock);
    sDecJob = d;
    __atomic_store_n(&sDecNext, 0, __ATOMIC_RELAXED);
    sDecBusy = (unsigned)sDecWorkers;
    sDecGen++;
    pthread_cond_broadcast(&sDecWake);
    pthread_mutex_unlock(&sDecLock);
    {
        uint64_t t0 = mobile_profile_on() ? gpu_now() : 0;
        tex_decode_share(d);
        if (t0 != 0) {
            __atomic_fetch_add(&sDecCallerNs, gpu_now() - t0, __ATOMIC_RELAXED);
        }
    }
    pthread_mutex_lock(&sDecLock);
    {
        uint64_t waitStart = mobile_profile_on() ? gpu_now() : 0;
        while (sDecBusy != 0) {
            pthread_cond_wait(&sDecDone, &sDecLock);
        }
        if (waitStart != 0) {
            __atomic_fetch_add(&sDecWaitNs, gpu_now() - waitStart, __ATOMIC_RELAXED);
        }
    }
    pthread_mutex_unlock(&sDecLock);
}

/* GS memory -> an RGBA texture for the current TEX0 (alpha as stored: 0x80 is opaque). The back end makes
   the texture and takes the decoded pixels (freed after it has uploaded them). */
static GsTex texture_get(int ctx) {
    uint64_t t0 = gGs.tex0[ctx] & 0x1FFFFFFFFFFFFFFFull, texa = gGs.texa;
    uint32_t tbp = t0 & 0x3FFF, tbw = (t0 >> 14) & 0x3F, psm = (t0 >> 20) & 0x3F, tw = 1u << ((t0 >> 26) & 15), th = 1u << ((t0 >> 30) & 15);
    uint32_t cbp = (t0 >> 37) & 0x3FFF, cpsm = (t0 >> 51) & 15;
    uint32_t bits = (uint32_t)Gs_PsmBits(psm), gen = 0, pageHash = 0, pages, i, x, y, *px;
    int pageHashFast = 0;
    Tex *t;
    uint64_t tex_t0;
    TexPackImage pack;
    uint32_t packMaxAlpha = 255, rw = tw, rh = th;
    int replaced = 0, menuText = 0, sharedText = 0, battleText = 0, packWait = -1, packId = -1, packHeld = 0;

    if (tw > 1024) { tw = 1024; }
    if (th > 1024) { th = 1024; }
    rw = tw; rh = th;
    pages = ((tbw ? tbw : 1) * 64 * th * (bits == 24 ? 32 : bits) / 8 + 8191) / 8192;
    /* `gen` identifies the CONTENT: a hash over the pages the texture and its palette occupy.
       For adjacent draws of the same texture, unchanged page generations prove that
       the previous aggregate is still valid; otherwise hash every page as before. */
    if (sLast != NULL && sLast->tex0 == t0 && sLast->texa == texa &&
        tex_last_pages_unchanged(tbp / 32, pages)) {
        pageHash = sLastPageHash;
        pageHashFast = 1;
        if (gDrawTexProfileActive) { gDrawTexPageFastHits++; }
    } else {
        uint64_t hashStart = gDrawTexProfileActive ? gpu_now() : 0;
        for (i = 0; i <= pages; i++) {
            pageHash = (pageHash ^ Gs_PageHash(tbp / 32 + i)) * 16777619u + i;
        }
        if (gDrawTexProfileActive) {
            gDrawTexPageHashCalls++;
            gDrawTexPageHashPages += pages + 1u;
            gDrawTexPageHashNs += gpu_now() - hashStart;
        }
    }
    gen = pageHash;
    if (bits <= 8) {
        gen = (gen ^ clut_hash(cbp, cpsm, bits == 8 ? 256 : 16)) * 16777619u;
    }
    /* Font replacements follow their settings and resolution. A new label catalog also refreshes cached Battle
       texture identities when the artwork is still on "Original". */
    gen ^= MenuText_TexKey((int)tw, (int)th, bits <= 8, (int)tbp, (int)cbp, MenuText_RasterScale((int)ceilf(SCALE)));
    gen ^= bits <= 8 ? MenuLabels_ArtKey() : 0; /* the chosen language's menu art ready: decoded again */
    int toonSharp = sToonWanted ? Mods_Look()->shading : 0; /* (a fighter's shading ramp, redrawn: its own copy) */
    if (toonSharp > 0) { gen ^= 0x70017000u + (uint32_t)toonSharp * 0x9E3779B1u; }
    if (sTexPackOn && TexPack_Count() != 0) {
        gen ^= 0x5BD1E995u; /* with the pack and without it are different textures: switching it takes effect at once */
    }
    if (sLast != NULL && sLast->tex0 == t0 && sLast->texa == texa && sLast->gen == gen) {
        if (sLast->pack >= 0 && sLast->last != gGsFrame) {
            pack_arrived(sLast);
        }
        sLast->last = gGsFrame;
        if (!pageHashFast) {
            tex_last_pages_remember(tbp / 32, pages, pageHash);
        }
        return sLast->tex; /* the common case: the same texture as the previous primitive */
    }
    {
        uint64_t bucketStart = gDrawTexProfileActive ? gpu_now() : 0;
        uint32_t h = tex_bucket(t0, texa, gen), probes = 0;
        if (gDrawTexProfileActive) { gDrawTexBucketLookups++; }
        while (sTexBucket[h] != 0) {
            Tex *c = &sTex[sTexBucket[h] - 1];
            probes++;
            if (c->tex0 == t0 && c->texa == texa && c->gen == gen) {
                if (gDrawTexProfileActive) {
                    gDrawTexBucketHits++;
                    gDrawTexBucketProbes += probes;
                    if (probes > gDrawTexBucketMaxProbes) gDrawTexBucketMaxProbes = probes;
                    gDrawTexBucketNs += gpu_now() - bucketStart;
                }
                if (c->pack >= 0 && c->last != gGsFrame) {
                    pack_arrived(c);
                }
                c->last = gGsFrame;
                sLast = c;
                tex_last_pages_remember(tbp / 32, pages, pageHash);
                return c->tex;
            }
            h = (h + 1) & (TEX_BUCKETS - 1);
        }
        if (gDrawTexProfileActive) {
            gDrawTexBucketMisses++;
            gDrawTexBucketProbes += probes + 1u;
            if (probes + 1u > gDrawTexBucketMaxProbes) gDrawTexBucketMaxProbes = probes + 1u;
            gDrawTexBucketNs += gpu_now() - bucketStart;
        }
    }
    if (sBackend->texSlotsLeft() <= 0) {
        texture_fallback_log("backend_slots", t0, tw, th, bits);
        return gsWhite;
    }
    if (gsTexCount == MAX_TEX) {
        /* full: drop everything not used for two seconds (or, failing that, not used this frame) in one sweep */
        unsigned keep = gGsFrame > 120 ? gGsFrame - 120 : 0;
        int pass, n;
        for (pass = 0; pass < 2 && gsTexCount == MAX_TEX; pass++, keep = gGsFrame) {
            for (n = 0, i = 0; i < (uint32_t)gsTexCount; i++) {
                if (sTex[i].last >= keep) {
                    sTex[n++] = sTex[i];
                } else {
                    sBackend->texDestroy(sTex[i].tex);
                }
            }
            gsTexCount = n;
        }
        sLast = NULL;
        memset(sTexBucket, 0, sizeof(sTexBucket));
        for (i = 0; i < (uint32_t)gsTexCount; i++) {
            uint32_t h = tex_bucket(sTex[i].tex0, sTex[i].texa, sTex[i].gen);
            while (sTexBucket[h] != 0) {
                h = (h + 1) & (TEX_BUCKETS - 1);
            }
            sTexBucket[h] = (uint16_t)(i + 1);
        }
        if (gsTexCount == MAX_TEX) {
            texture_fallback_log("cache_full", t0, tw, th, bits);
            return gsWhite; /* this one frame uses more textures than the cache holds */
        }
    }
    tex_t0 = gpu_now();
    /* a texture pack's replacement for this texture, if there is one (gs_texpack.c) */
    if (sTexPackOn && TexPack_Count() != 0) {
        int id = TexPack_Lookup(tbp, tbw, psm, tw, th, (uint32_t)((t0 >> 34) & 1), cbp, cpsm, &packMaxAlpha);
        int got = id >= 0 ? TexPack_GetPinned(id, &pack) : -1;
        int formatSupported = got > 0 ? sBackend->texFormatSupported(pack.format & 3) : 0;
        if (got > 0 && formatSupported && sBackend->texSlotsLeft() >= pack.levels && pack_budget_take(&pack)) {
            replaced = 1;
            packId = id;
            rw = pack.w;
            rh = pack.h;
        } else {
            if (got > 0) { TexPack_Release(id); }
            /* Keep retrying while the file is loading or this frame lacks capacity. An unsupported
               compressed format is permanent for this backend: use the original GS texture instead. */
            if (got == 0 || (got > 0 && formatSupported)) {
                packWait = id;
            }
        }
    }
    /* Reserve the GPU allocation budget before decoding or allocating CPU pixels. If a pack replacement
       cannot fit this frame, keep its ID pending and try the original texture under the same budget. */
    if (replaced && !mobile_texture_create_budget(rw, rh, pack.format & 3, pack.levels, 2)) {
        TexPack_Release(packId);
        packWait = packId;
        replaced = 0;
        packId = -1;
        rw = tw;
        rh = th;
    }
    if (!replaced && !mobile_texture_create_budget(rw, rh, GS_TEXFMT_RGBA8, 1, 0)) {
        texture_fallback_log("create_budget", t0, tw, th, bits);
        return gsWhite;
    }
    if (replaced) gGpuTexReplaced++;
    /* A texture pack still uses the game's source pixels to identify Battle text for widescreen geometry. */
    px = !replaced || MenuText_MayHaveBattleTexture((int)tw, (int)th, bits <= 8) ?
         malloc((size_t)tw * th * 4) : NULL;
    if (!replaced && px == NULL) {
        texture_fallback_log("cpu_alloc", t0, tw, th, bits);
        return gsWhite;
    }
    {   /* a palette's colours read and expanded once, by the index as stored (8-bit: the GS's order of the 256 entries
           undone), instead of again for every pixel: most of a fight's effects are 4- and 8-bit */
        uint32_t lut[256];
        if (px != NULL && bits <= 8) {
            for (i = 0; i < (bits == 8 ? 256u : 16u); i++) {
                if (bits == 8) {
                    uint32_t n = (i & 0xE7) | ((i & 8) << 1) | ((i & 0x10) >> 1);
                    lut[i] = Gs_Expand(Gs_VramRead(cbp, 1, cpsm, n & 15, n >> 4), cpsm);
                } else {
                    lut[i] = Gs_Expand(Gs_VramRead(cbp, 1, cpsm, i & 7, i >> 3), cpsm);
                }
            }
        }
        if (px != NULL) {
            TexDecode d = {tbp, tbw, psm, bits, tw, th, lut, px};
            if (gDrawTexProfileActive) {
                uint64_t decodeStart = gpu_now();
                tex_decode(&d);
                gDrawTexDecodeNs += gpu_now() - decodeStart;
            } else {
                tex_decode(&d);
            }
            {   /* its average colour, by alpha (every 4th texel is plenty): the colour of an energy light */
                double sr = 0.0, sg = 0.0, sb = 0.0, sa = 0.0;
                uint32_t n;
                for (n = 0; n < tw * th; n += 4) {
                    uint32_t c = px[n];
                    double a = (double)(c >> 24);
                    sr += (c & 0xFF) * a; sg += ((c >> 8) & 0xFF) * a; sb += ((c >> 16) & 0xFF) * a; sa += a;
                }
                sTexAvg[0] = sa > 0.0 ? (float)(sr / sa / 255.0) : 1.0f;
                sTexAvg[1] = sa > 0.0 ? (float)(sg / sa / 255.0) : 1.0f;
                sTexAvg[2] = sa > 0.0 ? (float)(sb / sa / 255.0) : 1.0f;
            }
        }
    }
    if (px != NULL && !replaced && bits <= 8) {
        MenuLabels_ArtSwap((unsigned char *)px, (int)tw, (int)th); /* the European picture, in the chosen language */
    }
    if (px != NULL) {
        MenuText_NewTexture(); /* (its label hash is worked out once, for this check and MenuText_Render below) */
        battleText = MenuText_IsBattleTexture((const uint8_t *)px, (int)tw, (int)th, bits <= 8);
    }
    if (replaced) {
        free(px);
        px = NULL;
    }
    if (!replaced && px != NULL) {
        int mw, mh;
        uint64_t font_t0 = gpu_now();
        int textScale = MenuText_RasterScale((int)ceilf(SCALE));
        uint8_t *text = MenuText_RenderGlyphs((uint8_t *)px, (int)tw, (int)th, (int)tbp, (int)cbp, textScale, &mw, &mh);
        sharedText = text != NULL;
        if (text == NULL) { text = MenuText_Render((uint8_t *)px, (int)tw, (int)th, bits <= 8, textScale, &mw, &mh); }
        if (text != NULL) {
            free(px);
            px = (uint32_t *)text;
            rw = (uint32_t)mw; rh = (uint32_t)mh;
            menuText = 1;
        }
        if (getenv("BT3_FONT_LOG") != NULL) { /* what a font setting costs: every decoded texture, and the time the text took */
            fprintf(stderr, "font: frame %u: %ux%u %s %.3f ms\n", gGsFrame, (unsigned)tw, (unsigned)th, text != NULL ? "drawn" : "left",
                    (double)(gpu_now() - font_t0) / 1e6);
        }
    }
    if (toonSharp > 0 && !replaced && !menuText && px != NULL) {
        uint32_t sw = 0, sh = 0;
        uint32_t *sharp = toon_sharpen(px, tw, th, toonSharp, &sw, &sh);
        if (sharp != NULL) {
            if (sharp != px) { free(px); }
            px = sharp;
            rw = sw;
            rh = sh;
        }
    }
    if (!replaced && !menuText && px != NULL && rw >= 512 && rh >= 512 && (rw & 1) == 0 && (rh & 1) == 0 &&
        tex_reduce_on()) {
        /* opt-in (default off): textures of 512 px and over are halved with a 2x2 average (a quarter of the memory and upload);
           the shader reads textureSize, so the size change is transparent, at the cost of some sharpness */
        uint32_t hw = rw / 2, hh = rh / 2, x, y;
        /* Compact into the existing allocation. Ascending rows and columns ensure each output
           pixel only overwrites source pixels already consumed by this 2x2 average. */
        for (y = 0; y < hh; y++) {
            for (x = 0; x < hw; x++) {
                const uint8_t *a = (const uint8_t *)&px[(2 * y) * rw + 2 * x];
                const uint8_t *b = (const uint8_t *)&px[(2 * y + 1) * rw + 2 * x];
                uint8_t *o = (uint8_t *)&px[y * hw + x];
                uint8_t c0 = (uint8_t)((a[0] + a[4] + b[0] + b[4] + 2) >> 2);
                uint8_t c1 = (uint8_t)((a[1] + a[5] + b[1] + b[5] + 2) >> 2);
                uint8_t c2 = (uint8_t)((a[2] + a[6] + b[2] + b[6] + 2) >> 2);
                uint8_t c3 = (uint8_t)((a[3] + a[7] + b[3] + b[7] + 2) >> 2);
                o[0] = c0;
                o[1] = c1;
                o[2] = c2;
                o[3] = c3;
            }
        }
        rw = hw;
        rh = hh;
    }
    gGpuTexNs += gpu_now() - tex_t0;
    gDrawTexNs += gpu_now() - tex_t0;
    if (gDrawTexProfileActive) { gDrawTexBuildNs += gpu_now() - tex_t0; }
    gDrawNewTex++;
    t = &sTex[gsTexCount];
    if (gDrawTexProfileActive) {
        uint64_t createStart = gpu_now();
        t->tex = replaced ? pack_texture(&pack, packId, &packHeld, 1) : backend_tex_create_raw(rw, rh, GS_TEXFMT_RGBA8, 1, 0);
        gDrawTexCreateNs += gpu_now() - createStart;
    } else {
        t->tex = replaced ? pack_texture(&pack, packId, &packHeld, 1) : backend_tex_create_raw(rw, rh, GS_TEXFMT_RGBA8, 1, 0);
    }
    if (replaced && !packHeld) { TexPack_Release(packId); }
    if (t->tex == 0) {
        static unsigned failures;
        if (failures++ < 16 || (failures % 64u) == 0) {
            fprintf(stderr, "[media][texture] GS texture creation failed frame=%u tex0=%016llx size=%ux%u psm=%u tbp=%u bits=%u\n",
                    gGsFrame, (unsigned long long)t0, rw, rh, psm, tbp, bits);
        }
        free(px);
        return gsWhite;
    }
    if (!replaced) {
        if (getenv("BT3_TEX_DUMP") != NULL) { /* every texture as it is decoded, raw RGBA with a small header (looking at the game's art) */
            static unsigned n;
            char name[600];
            FILE *df;
            snprintf(name, sizeof(name), "%s/tex_%05u_f%06u_%ux%u.rgba", getenv("BT3_TEX_DUMP"), n++, gGsFrame, (unsigned)rw, (unsigned)rh);
            df = fopen(name, "wb");
            if (df != NULL) {
                fwrite(px, 1, (size_t)rw * rh * 4, df);
                fclose(df);
            }
        }
        if (gDrawTexProfileActive) {
            uint64_t uploadStart = gpu_now();
            sBackend->texUpload(t->tex, 0, rw, rh, GS_TEXFMT_RGBA8, px, rw * rh * 4);
            gDrawTexUploadNs += gpu_now() - uploadStart;
        } else {
            sBackend->texUpload(t->tex, 0, rw, rh, GS_TEXFMT_RGBA8, px, rw * rh * 4);
        }
    }
    gsTexCount++;
    {
        static unsigned sMediaDecodedTextures;
        unsigned n = ++sMediaDecodedTextures;
        if (n <= 24 || (n % 120u) == 0) {
            fprintf(stderr, "[media][texture] decoded count=%u frame=%u tex0=%016llx size=%ux%u bits=%u psm=%u replaced=%d menu_text=%d battle_text=%d\n",
                    n, gGsFrame, (unsigned long long)t0, rw, rh, bits, psm, replaced, menuText, battleText);
        }
    }
    {
        uint32_t h = tex_bucket(t0, texa, gen);
        while (sTexBucket[h] != 0) {
            h = (h + 1) & (TEX_BUCKETS - 1);
        }
        sTexBucket[h] = (uint16_t)gsTexCount;
    }
    gGpuNewTex++;
    gGpuNewTexPixels += rw * rh;
    sLast = t;
    tex_last_pages_remember(tbp / 32, pages, pageHash);
    t->tex0 = t0;
    t->texa = texa;
    t->gen = gen;
    t->last = gGsFrame;
    t->replaced = replaced ? 1 : sharedText ? 3 : menuText ? 2 : 0;
    t->battleText = battleText;
    t->ow = tw;
    t->oh = th;
    t->rw = rw;
    t->rh = rh;
    t->amax = replaced ? packMaxAlpha : 255u;
    t->pack = packWait;
    t->packAlpha = packMaxAlpha;
    memcpy(t->avg, sTexAvg, sizeof(t->avg));
    sTexAvg[0] = sTexAvg[1] = sTexAvg[2] = 1.0f;
    return t->tex;
}

/* A 256-colour table at `cbp` (32-bit, the GS's index order undone) as a 256 x 1 texture; alpha as stored. */
static GsTex clut_texture(uint32_t cbp) {
    uint32_t *px, *snapshot;
    uint32_t hash = 2166136261u, i;
    uint32_t gen0 = gGsPageGen[(cbp / 32) & 511], gen1 = gGsPageGen[(cbp / 32 + 1) & 511];
    GsTex tex;
    int k, old = 0;

    /* The palette texture is requested repeatedly while its GS memory stays unchanged. Avoid
       rereading and hashing all 256 entries in that common case. The two page generations
       cover a palette that straddles an 8 KB page boundary, matching clut_hash()'s rule. */
    for (k = 0; k < MAX_CLUTS; k++) {
        if (sCluts[k].tex != 0 && sCluts[k].cbp == cbp &&
            sCluts[k].gen0 == gen0 && sCluts[k].gen1 == gen1) {
            sCluts[k].last = gGsFrame;
            return sCluts[k].tex;
        }
    }

    /* Allocate the backend-owned upload buffer up front and decode directly into it.
       Vulkan queues this allocation until its staging copy runs; OpenGL consumes and frees
       it synchronously. Keeping a separate optional snapshot preserves CLUT deduplication. */
    px = (uint32_t *)malloc(256u * sizeof(*px));
    if (px == NULL) return 0;
    for (i = 0; i < 256; i++) {
        uint32_t n = (i & 0xE7) | ((i & 8) << 1) | ((i & 0x10) >> 1);
        px[i] = Gs_VramRead(cbp, 1, 0, n & 15, n >> 4);
        hash = (hash ^ px[i] ^ (px[i] >> 16)) * 16777619u; /* (the top bits folded in: the alpha is there) */
    }
    for (k = 0; k < MAX_CLUTS; k++) {
        if (sCluts[k].tex != 0 && sClutPx[k] != NULL &&
            sCluts[k].hash == hash && memcmp(sClutPx[k], px, 256u * sizeof(*px)) == 0) {
            sCluts[k].cbp = cbp;
            sCluts[k].gen0 = gen0;
            sCluts[k].gen1 = gen1;
            sCluts[k].last = gGsFrame;
            free(px);
            return sCluts[k].tex;
        }
        if (sCluts[k].tex == 0 || sCluts[k].last < sCluts[old].last) {
            old = sCluts[k].tex == 0 && sCluts[old].tex == 0 ? old : k;
        }
    }
    if (sBackend->texSlotsLeft() <= 0 || (sCluts[old].tex != 0 && sCluts[old].last == gGsFrame)) {
        free(px);
        return 0;
    }

    /* Snapshot before texUpload: OpenGL releases px inside the call, while Vulkan retains
       ownership until its queued staging copy has consumed the data. */
    snapshot = (uint32_t *)malloc(256u * sizeof(*snapshot));
    if (snapshot != NULL) memcpy(snapshot, px, 256u * sizeof(*snapshot));
    if (sCluts[old].tex != 0) {
        sBackend->texDestroy(sCluts[old].tex);
        sCluts[old].tex = 0;
    }
    free(sClutPx[old]);
    sClutPx[old] = NULL;
    tex = backend_tex_create(256, 1, GS_TEXFMT_RGBA8, 1, 1);
    if (tex == 0) {
        free(px);
        free(snapshot);
        return 0;
    }
    if (!sBackend->texUpload(tex, 0, 256, 1, GS_TEXFMT_RGBA8, px, 256u * sizeof(*px))) {
        /* texUpload owns px even when the backend drops the request. */
        sBackend->texDestroy(tex);
        free(snapshot);
        return 0;
    }
    sCluts[old].tex = tex;
    sCluts[old].hash = hash;
    sCluts[old].cbp = cbp;
    sCluts[old].gen0 = gen0;
    sCluts[old].gen1 = gen1;
    sClutPx[old] = snapshot;
    sCluts[old].last = gGsFrame;
    return tex;
}

/* ((A - B) * C >> 7) + D as the pipeline key's blend bits: ks * Cs + kd * Cd with ks, kd from
   {0, 1, C, -C, 1 - C, 1 + C}. Each of A, B, D is source, destination or zero, so bit i of A/B decides
   which side is scaled. Returns the key of pure GS state (bits 0..8); the back end turns it back into
   blend factors. k[i]: 0 nothing, 1 one, 2 C, 3 -C, 4 1 - C, 5 1 + C; i = 0 source, 1 destination.
   Bit 9: the source is scaled by its own alpha in the shader and blended with factor one. The GS takes a source
   alpha above 0x80 as a factor above one (up to 255 / 128), but a blend factor is clamped at one by an 8-bit
   target: an additive layer at alpha 0xFF (the blinding of a Solar Flare: grey 0x80 times 0xFF, white on the PS2)
   was drawn at half. Done where only the source is scaled by As (the destination by nothing or one). */
static uint32_t blend_key(uint64_t alpha, int abe) {
    int A = alpha & 3, B = (alpha >> 2) & 3, C = (alpha >> 4) & 3, D = (alpha >> 6) & 3, k[2], i;

    if (!abe) {
        return 0;
    }
    for (i = 0; i < 2; i++) {
        int c = (A == i) - (B == i), one = D == i;
        k[i] = c == 0 ? one : c > 0 ? (one ? 5 : 2) : (one ? 4 : 3);
    }
    return 1u | (uint32_t)k[0] << 1 | (uint32_t)k[1] << 4 | (uint32_t)C << 7 |
           (uint32_t)(C == 0 && (k[0] == 2 || k[0] == 3) && k[1] <= 1) << 9;
}

/* The pipeline a draw uses: everything a pipeline depends on is in the key (the back end makes and caches
   one pipeline per key, so this is pure GS state -> an index):
   bits 0..9 blend, 10..11 depth test, 12 depth write, 13..14 topology, 16..19 colour write mask,
   20..21 vertices: 0 GS vertices, 1 program 0, 2 program 4, 3 program 6, 22 full-screen table pass,
   23 the fragment shader without its own depth output, 24 flat-shadow stencil mask, 25 that shader with the GS's
   1x sampling of a work buffer (gswb.frag). */
extern uint64_t gPipeCacheHits, gPipeCacheMisses;

static int pipeline_get(int ctx, int topo, int vu, int shadow) {
    uint64_t test = gGs.test[ctx], zb = gGs.zbuf[ctx];
    int zte = (test >> 16) & 1, ztst = (test >> 17) & 3, zwrite = !((zb >> 32) & 1);
    uint32_t bkey, key, wmask, m = (uint32_t)(gGs.frame[ctx] >> 32);

    bkey = blend_key(gGs.alpha[ctx], (int)((gGs.prim >> 6) & 1));
    if (!zte) {
        ztst = 1;
    }
    /* FRAME.FBMSK, in the whole-channel forms ordinary drawing uses (alpha only, everything but alpha, ...):
       a channel whose eight mask bits are all set is not written. Partial masks are not representable. */
    wmask = ((m & 0xFF) != 0xFF ? GS_CC_R : 0) | ((m & 0xFF00) != 0xFF00 ? GS_CC_G : 0) |
            ((m & 0xFF0000) != 0xFF0000 ? GS_CC_B : 0) | ((m & 0xFF000000u) != 0xFF000000u ? GS_CC_A : 0);
    key = bkey | (uint32_t)ztst << 10 | (uint32_t)zwrite << 12 | (uint32_t)topo << 13 | wmask << 16 | (uint32_t)vu << 20 |
          (uint32_t)shadow << 24;
    {   /* Bit 23: the fragment shader without its own depth output (gsnz.frag; see the end of gs.frag for why
           writing depth in the shader costs). Taken where it changes nothing: a draw that does not write depth
           and tests with "greater or equal" (or not at all). What is in the depth buffer was written through
           the other shader, so it is whole numbers; and z >= N is the same as floor(z) >= N for a whole N.
           ("Greater" is not the same: N + 0.5 > N but floor(N + 0.5) > N is not. Those keep the full shader, and
           so does everything that writes depth.) Measured on an integrated chip at 2x in a fight: 112 pictures a
           second before the depth output existed (0.1.24), 82 with it on every draw (0.1.25 to 0.1.30), and
           with this rule see docs/port/README.md. BT3_NZ=0: every draw with the full shader again (to compare). */
        static int nz = -1;
        if (nz < 0) { nz = getenv("BT3_NZ") != NULL ? atoi(getenv("BT3_NZ")) : 1; }
        if (nz && !zwrite && ztst != 3 && vu != 4) {
            key |= 1u << 23;
            /* Bit 25: gswb.frag, which is gsnz.frag with the glow chain's sampling. Those draws (sprites between
               work buffers) write no depth and test "always", so they always qualify for 23. */
            if (sBlockSample && vu == 0) {
                key |= 1u << 25;
            }
        }
    }
    if (vu == 4) { /* asked for by depth_clut: the table pass, which only depends on blending and the write mask */
        key = bkey | wmask << 16 | 1u << 22;
    }
    {
        /* The back end finds a pipeline by going through all it has made (some hundreds) and is asked once for
           every primitive: 6% of a fight frame's processor time in a profile. The answer is remembered here by
           key. A pipeline keeps its number for the whole run (they are only ever added), so nothing goes stale. */
        /* 16K entries, four-way set associative: four keys share each of 4096 buckets. This keeps the same
           128 KiB footprint as the old direct-mapped cache while avoiding needless misses when common pipeline
           keys hash to the same slot. A miss still falls back to the backend's authoritative lookup. */
        static struct { uint32_t key; int idx; } cache[16384]; /* idx + 1; 0 = empty */
        uint32_t base = ((key * 2654435761u) >> 20) << 2;
        uint32_t victim = base | ((key >> 12) & 3u);
        int i, empty = -1, way;
        for (way = 0; way < 4; way++) {
            uint32_t slot = base + (uint32_t)way;
            if (cache[slot].idx != 0 && cache[slot].key == key) {
                gPipeCacheHits++;
                return cache[slot].idx - 1;
            }
            if (empty < 0 && cache[slot].idx == 0) {
                empty = (int)slot;
            }
        }
        gPipeCacheMisses++;
        i = sBackend->pipeGet(key);
        if (i >= 0) {
            uint32_t slot = empty >= 0 ? (uint32_t)empty : victim;
            cache[slot].key = key;
            cache[slot].idx = i + 1;
        }
        return i;
    }
}

/* The glow's work buffers at the PS2's own resolution (gfxm_a.c GfxPost_DrawGlow: the 256 x 256 page 0x150, 128 x 128
   0x170 and the two 64 x 64 pages 0x1F6 and 0x1F8, which the sky's glare, the object glow and the blur of distant
   things go through). The chain shrinks the picture into them, blurs it by sampling half a texel to the side and
   adds it back: at the internal resolution half a GS texel is several texels, the filter blended only the two
   nearest and each step just moved the picture (the glow as a sharp copy of the character beside it). Drawn one
   texel per GS pixel, in the top left corner of the target's texture (positions and scissor not scaled up,
   texture coordinates scaled down), the filter is the GS's own, and those passes have SCALE x SCALE fewer pixels
   than at the internal resolution. The picture they come from and go back to stays at it. BT3_GLOW_NATIVE=0: at
   the internal resolution, as before (the glow's sampling in gswb.frag then). */
static int target_lowres(uint32_t fbp) {
    static int on = -1;
    if (on < 0) { on = getenv("BT3_GLOW_NATIVE") != NULL ? atoi(getenv("BT3_GLOW_NATIVE")) : 1; }
    return on && SCALE > 1 && (fbp == 0x150 || fbp == 0x170 || fbp == 0x1F6 || fbp == 0x1F8);
}
/* Only while the glow chain runs: GfxPost_DrawGlow marks its start and end in the display list (markers 0x20 and
   0x21, GsGpu_Native). The same pages hold other things between two glows, at the internal resolution as ever:
   the fighters' shadow picture (0x150, drawn by vertex program 0 and laid on the stage), the screen as the lens
   flare, the heat haze and the water wobble take it, the stage's blur. (All four pages at 1x for the whole frame
   took those down to the PS2's resolution as well.) The blur of distant things (stg_b.c StgFog_Draw) has the same
   markers: it is the picture copied at half size into 0x150 and stretched back over it, and with the copy at the
   internal resolution nothing was blurred (at 6x a twelfth of the detail taken out of distant scenery, at 1x more
   than half; reported 2026-10-21). */
static int sInGlowChain;
static int lowres_now(int t) {
    return sInGlowChain && t >= 0 && target_lowres(gsTargets[t].fbp);
}

/* The shared target table's entry for a frame-buffer address. The attachments are the back end's: a new
   slot asks it to make them (GsBackend.targetEnsure), an evicted one to release them (targetDrop). */
int GsDraw_TargetGet(uint32_t fbp, int create) {
    int i, slot = -1;

    for (i = 0; i < gsTargetCount; i++) {
        if (gsTargets[i].fbp == fbp) {
            gsTargets[i].last = gGsFrame;
            return i;
        }
        if (create && slot < 0 && gsTargets[i].fbp == UINT32_MAX) {
            slot = i; /* A previous allocation failed; reuse the empty slot. */
        }
    }
    if (!create) {
        return -1;
    }
    if (slot < 0 && gsTargetCount < MAX_TARGETS) {
        slot = gsTargetCount;
    }
    if (slot < 0) {
        /* Every buffer address the game has ever drawn to holds three large textures. The menus and each stage
           use their own set, so one that has not been touched for two seconds gives its slot to the new one. */
        for (i = 0; i < gsTargetCount; i++) {
            if (gsTargets[i].last + 120 < gGsFrame && (slot < 0 || gsTargets[i].last < gsTargets[slot].last)) {
                slot = i;
            }
        }
        if (slot < 0) {
            return -1;
        }
        sBackend->targetDrop(slot);
        gsTargets[slot].fbp = UINT32_MAX;
    }
    if (!sBackend->targetEnsure(slot)) {
        gsTargets[slot].fbp = UINT32_MAX;
        return -1;
    }
    gsTargets[slot].fbp = fbp;
    gsTargets[slot].cleared = 0;
    gsTargets[slot].draws = 0;
    gsTargets[slot].stale = 0;
    gsTargets[slot].gen = 0;
    gsTargets[slot].last = gGsFrame;
    if (slot == gsTargetCount) {
        gsTargetCount++;
    }
    return slot;
}

static int pipeline_get(int ctx, int topo, int vu, int shadow);

/* GfxPost_DrawDepthClut as one full-screen pass (the game sends 16 strips; they become one draw). */
static void depth_clut(int ctx) {
    uint64_t sc = gGs.scissor[ctx];
    uint32_t wm = (uint32_t)(gGs.frame[ctx] >> 32);
    GsDraw d, *last;

    if (!gs_draws_reserve(gsDrawCount + 1u)) return;
    last = gsDrawCount ? &gsDraws[gsDrawCount - 1] : NULL;
    memset(&d, 0, sizeof(d));
    d.native = 3;
    d.src = gsDepthByteIsFog ? 0 : 1;
    d.target = GsDraw_TargetGet((uint32_t)(gGs.frame[ctx] & 0x1FF), 0);
    /* switched off by the user: the passes that colour the picture (the ones that only write alpha feed the glow) */
    if (d.target < 0 || ((gsFxOff & 4) && d.src == 0 && wm != 0x00FFFFFFu)) {
        return;
    }
    {
        uint32_t cbp = (uint32_t)((gGs.tex0[ctx] >> 37) & 0x3FFF);
        if (cbp == 0x3E8C) {
            return; /* the outline's own passes: the outline is drawn natively at its marker (outline.frag) */
        }
        if (cbp == 0x3E94 && (gsFxOff & 2)) {
            return; /* the see-through tint, switched off */
        }
    }
    d.tex = clut_texture((uint32_t)((gGs.tex0[ctx] >> 37) & 0x3FFF));
    if (d.tex == 0) {
        return;
    }
    d.pipeline = pipeline_get(ctx, 0, 4, 0);
    d.blendc = (float)((gGs.alpha[ctx] >> 32) & 0xFF) / 128.0f;
    d.misc[0] = ((gGs.zbuf[ctx] >> 24) & 15) == 0 ? 4294967295.0f : ((gGs.zbuf[ctx] >> 24) & 15) == 1 ? 16777215.0f : 65535.0f;
    d.scissor[0] = (int)floorf((float)(sc & 0x7FF) * SCALE);
    d.scissor[1] = (int)floorf((float)((sc >> 32) & 0x7FF) * SCALE);
    d.scissor[2] = (int)ceilf((float)(((sc >> 16) & 0x7FF) + 1) * SCALE) - d.scissor[0];
    d.scissor[3] = (int)ceilf((float)(((sc >> 48) & 0x7FF) + 1) * SCALE) - d.scissor[1];
    if (last != NULL && last->native == 3 && last->tex == d.tex && last->target == d.target && last->pipeline == d.pipeline && last->src == d.src) {
        return; /* the next strip of the same pass */
    }
    gsDraws[gsDrawCount++] = d;
}

static int draw_state(int ctx, int topo, int sprite, int vu, GsDraw *d, float *us, float *vs) {
    uint64_t prim = gGs.prim, t0 = gGs.tex0[ctx], test = gGs.test[ctx], cl = gGs.clamp[ctx], sc = gGs.scissor[ctx];
    int tme = (prim >> 4) & 1, src;
    float tw = (float)(1u << ((t0 >> 26) & 15)), th = (float)(1u << ((t0 >> 30) & 15));

    *us = *vs = 1.0f;
    /* Passes that only make sense on the PS2's memory layout are not drawn here: they belong to full-screen
       effects that get native versions (see docs/port/README.md). Dropped:
         - drawing through a 16-bit view of the frame buffer (the "channel shuffle" between halves of a pixel),
         - drawing INTO the depth buffer's memory as if it were a picture,
         - sampling the depth buffer's memory, or the top byte of a buffer as an 8-bit index (PSMT8H / T4HL / T4HH). */
    {
        uint32_t fpsm = (uint32_t)((gGs.frame[ctx] >> 24) & 0x3F), fbp = (uint32_t)(gGs.frame[ctx] & 0x1FF), zbp = (uint32_t)(gGs.zbuf[ctx] & 0x1FF);
        uint32_t tpsm = (uint32_t)((t0 >> 20) & 0x3F), tbp = (uint32_t)(t0 & 0x3FFF);
        sWholeFrame = tme && tpsm == 1 && sprite && tbp / 32 == zbp; /* the cross-fade's picture (below) */
        if (Gs_PsmBits(fpsm) != 16 && fbp == zbp && tme) {
            /* The two passes that fill the depth page's spare byte: from the frame's top byte through the fog
               ramp (GfxDepthFog_Draw), or a plain copy of the frame's alpha (GfxPost_CopyAlphaToDepth). */
            gsDepthByteIsFog = tpsm == 0x1B;
            if (tpsm != 0x1B) { /* the copy of the ids: taken now, read by the passes that follow */
                GsDraw c, *last;
                memset(&c, 0, sizeof(c));
                c.native = 4;
                c.target = GsDraw_TargetGet(tbp / 32, 0);
                last = gsDrawCount ? &gsDraws[gsDrawCount - 1] : NULL;
                if (c.target >= 0 && !(last != NULL && last->native == 4) &&
                    gs_draws_reserve(gsDrawCount + 1u)) {
                    gsDraws[gsDrawCount++] = c;
                }
            }
        }
        if (Gs_PsmBits(fpsm) == 16 || fbp == zbp) {
            if (fbp != zbp && fbp != (uint32_t)gGsMainFbp) {
                /* A work buffer drawn through a 16-bit view (the outline's edge image): not drawable here, but
                   the game has now written the buffer, so whatever samples it next means this buffer and not the
                   stage textures that share its address. Without this the outline's later passes read those
                   textures as its mask whenever nothing else had drawn into the buffer since the last upload
                   (split screen: blocks of noise over the picture). */
                int t = GsDraw_TargetGet(fbp, 1);
                if (t >= 0) {
                    gsTargets[t].stale = 1;
                    gsTargets[t].cleared = 1;
                    gsTargets[t].gen = gGsPageGen[fbp & 511];
                }
            }
            gsSkipped++;
            return 0;
        }
        if (tme && sprite && tpsm == 0x1B && tbp / 32 == zbp) {
            depth_clut(ctx); /* that byte through a table over the screen: a native pass */
            gsSkipped++;
            return 0;
        }
        /* (Not the cross-fade of a fight's scenes: the frame the game read back is uploaded over the depth page as a
           24-bit picture and drawn from there over the new shot, stg_b.c ScrXfade_Draw. That is a picture like any
           other, taken from GS memory; the passes dropped here read the page as depth or as one of its bytes.) */
        if (tme && tpsm != TBO_PSM && !(tpsm == 1 && sprite && tbp / 32 == zbp) &&
            ((tpsm & 0x30) == 0x30 || tbp / 32 == zbp || tpsm == 0x1B || tpsm == 0x24 || tpsm == 0x2C)) {
            int t = GsDraw_TargetGet(fbp, 0);
            if (t >= 0 && fbp != (uint32_t)gGsMainFbp) {
                gsTargets[t].stale = 1; /* a work buffer missed a pass */
            }
            gsSkipped++;
            return 0;
        }
    }
    memset(d, 0, sizeof(*d));
    d->target = GsDraw_TargetGet((uint32_t)(gGs.frame[ctx] & 0x1FF), 1);
    if (d->target < 0) {
        return 0;
    }
    d->tex = gsWhite;
    if (!tme && sprite) {
        gsTargets[d->target].stale = 0; /* cleared by the game: what is drawn into it from here on is real */
    }
    if (tme && ((t0 >> 20) & 0x3F) == TBO_PSM) {
        d->tex = tbo_texture((uint32_t)((t0 >> 37) & 0x3FFF)); /* a Tenkaichi Budokai Online picture (above texture_get) */
    } else if (tme) {
        int kept = 0;
        src = GsDraw_TargetGet((uint32_t)((t0 & 0x3FFF) / 32), 0);
        if (sWholeFrame) { /* the cross-fade's picture: the frame kept on the card (GsGpu_Snapshot), if there is one */
            int sn = GsDraw_TargetGet(0x1FF, 0);
            if (sn >= 0 && gsTargets[sn].cleared && sn != d->target) {
                src = sn;
                kept = 1;
            }
        }
        /* a frame buffer used as a texture: only if nothing was uploaded over it since it was drawn */
        if (src >= 0 && (kept || ((t0 & 0x1F) == 0 && gsTargets[src].cleared && gsTargets[src].gen == gGsPageGen[gsTargets[src].fbp & 511]))) {
            uint32_t tp = (uint32_t)((t0 >> 20) & 0x3F);
            if (gsTargets[src].stale) {
                /* The buffer was meant to hold a copy or a step of an effect that was dropped; what it holds now
                   is whatever was drawn there before (seen as blocks of noise over the picture). */
                gsSkipped++;
                return 0;
            }
            /* One buffer drawn into another is how the game builds its screen effects: the glare and the object
               glow (the picture shrunk by its alpha into the 256 x 256 work buffer, down to 64 x 64, blurred
               between two buffers, added back), the blur by depth, the pan blur, the haze. They are ordinary
               textured sprites and strips and are drawn as such. Not drawable: a buffer sampled while it is the
               target, and a buffer read in another pixel format than it was drawn in (the 16-bit views). */
            /* The user's switches act on the pass that puts a work buffer back over the picture: added (the
               glare and the object glow, blend "source + destination") or mixed in by the destination's alpha
               (the blur of distant things). */
            if (sprite && (uint32_t)(gGs.frame[ctx] & 0x1FF) == (uint32_t)gGsMainFbp && ((prim >> 6) & 1) &&
                ((((gGs.alpha[ctx] & 0xFF) == 0x68) && (gsFxOff & 8)) || (((gGs.alpha[ctx] & 0xFF) == 0x54) && (gsFxOff & 16)))) {
                gsSkipped++;
                return 0;
            }
            if (src == d->target || tp > 1) {
                if (d->target != src && (uint32_t)(gGs.frame[ctx] & 0x1FF) != (uint32_t)gGsMainFbp) {
                    gsTargets[d->target].stale = 1; /* a work buffer missed a pass */
                }
                gsSkipped++;
                return 0;
            }
            d->tex = sBackend->targetColor(src);
            d->tex_is_target = 1;
            /* A work buffer (not the picture itself) read with the bilinear filter: the steps of the glow chain
               shrink, blur and add it back by sampling half a texel to the side, which averages two texels. At a
               higher internal resolution half a GS texel is several texels, the filter blends only the two nearest
               (nearly the same colour), and each step just moved the picture: the glow came out as a sharp copy of
               the character beside it (Super Saiyan hair, reported). orig.x = SCALE: gs.frag samples it as the GS
               would at 1x, each GS texel the average of its block. (The picture's own copies, the cross-fade, stay
               sharp: their source is the picture.) Only between work buffers: the passes that lay one over the whole
               picture (the glow added back, the distance blur) read a buffer that is already smooth, and sixteen
               reads for every pixel of the picture took a fight at 2x on an integrated chip from 124 pictures a
               second to 90. */
            static int block = -1; /* BT3_GLOW_BLOCK=0: read as any texture (to compare) */
            if (block < 0) { block = getenv("BT3_GLOW_BLOCK") != NULL ? atoi(getenv("BT3_GLOW_BLOCK")) : 1; }
            /* Outside the glow chain (whose pages are at 1x then: target_lowres) only with "Sharp stage blur" off:
               the stage's blur and the passes like it between work buffers, as the PS2 samples them. On (the
               default), they are sampled at the internal resolution as before 0.1.38: crisper than the console,
               the look of other emulators' upscaling, which players know and preferred (reported). */
            /* And the picture shrunk into such a page while it is at the PS2's resolution (the blur of distant
               things: stg_b.c StgFog_Draw): a filtered read between two of the picture's own texels took a sixth of a
               GS pixel's worth of it at 6x, the leaves' detail came through as hard dots and the copy stretched back
               showed them as squares. Read as the GS reads it at 1x, each GS texel the average of its block. */
            int shrink = lowres_now(d->target) && gsTargets[src].fbp == (uint32_t)gGsMainFbp;
            if (block && SCALE > 1 && ((gGs.tex1[ctx] >> 5) & 1) &&
                (shrink || (!(gsSharpBlur && !sInGlowChain) && gsTargets[src].fbp != (uint32_t)gGsMainFbp &&
                            (uint32_t)(gGs.frame[ctx] & 0x1FF) != (uint32_t)gGsMainFbp))) {
                d->orig[0] = (float)SCALE;
                sBlockSample = 1;

            }
            {
                /* The buffer is a corner of a larger texture here, so the GS's own edge handling has to be done
                   by hand: CLAMP gives the texel range per axis (0 repeat and 1 clamp: the texture's size; 2 and
                   3: the region MINU..MAXU). Sampling is held inside it, or the blur steps pull in whatever lies
                   next to the buffer (seen as a box with an edge in the glare). */
                int wms = (int)(cl & 3), wmt = (int)((cl >> 2) & 3);
                float u0 = 0.0f, u1 = tw - 1.0f, v0 = 0.0f, v1 = th - 1.0f;
                if (wms >= 2) { u0 = (float)((cl >> 4) & 0x3FF); u1 = (float)((cl >> 14) & 0x3FF); }
                if (wmt >= 2) { v0 = (float)((cl >> 24) & 0x3FF); v1 = (float)((cl >> 34) & 0x3FF); }
                d->rect[0] = (u0 + 0.5f) / (float)GS_W;
                d->rect[1] = (v0 + 0.5f) / (float)GS_H;
                d->rect[2] = (u1 + 0.5f) / (float)GS_W;
                d->rect[3] = (v1 + 0.5f) / (float)GS_H;
            }
            *us = tw / (float)GS_W;
            *vs = th / (float)GS_H;
            if (lowres_now(src)) { /* (its picture is in the corner: one texel per GS pixel) */
                int k;
                for (k = 0; k < 4; k++) {
                    d->rect[k] /= (float)SCALE;
                }
                *us /= (float)SCALE;
                *vs /= (float)SCALE;
                d->orig[0] = 0.0f;
                sBlockSample = 0;
            }
        } else {
            uint64_t tg0 = gpu_now();
            d->tex = texture_get(ctx);
            gDrawLookNs += gpu_now() - tg0; /* (BT3_DRAW_LOG: all of the texture lookups, the new ones' work in it) */
        }
    }
    d->sampler = (int)((gGs.tex1[ctx] >> 5) & 1) | ((cl & 3) ? 2 : 0) | (((cl >> 2) & 3) ? 4 : 0);
    /* A replacement is several times the original's size: with the nearest-texel sampling the game asks for on
       its text and 2D art (right for a texture drawn 1:1) it is shown smaller than it is, and its edges come out
       jagged. Replacements are always sampled with filtering. */
    if (d->tex != 0 && sLast != NULL && sLast->tex == d->tex && sLast->replaced) {
        d->sampler |= 1 | 8; /* (GsGpu_Draw takes the 8 off again for 2D art) */
    }
    d->pipeline = pipeline_get(ctx, topo, vu, 0);
    sBlockSample = 0;
    d->mode[0] = !tme ? 0 : d->tex_is_target ? 2 : 1; /* 2: a frame buffer as texture, its alpha is already rescaled */
    /* (BT3_TEX_ALPHA=0 switches the replacement's alpha treatment off, for telling which one a fault comes from) */
    if (d->mode[0] == 1 && sLast != NULL && sLast->tex == d->tex && sLast->replaced == 1 &&
        !(getenv("BT3_TEX_ALPHA") != NULL && atoi(getenv("BT3_TEX_ALPHA")) == 0)) {
        d->mode[0] = 3; /* a texture pack's replacement: the alpha test allows for its filtered, compressed alpha (gs.frag) */
        d->orig[2] = (float)sLast->amax / 128.0f; /* its alpha is kept at or below the original's largest (1.0 = 0x80) */
    }
    d->mode[1] = (int32_t)((t0 >> 35) & 3);
    d->mode[2] = (int32_t)((t0 >> 34) & 1);
    d->mode[3] = (test & 1) && ((test >> 12) & 3) == 0 ? (int32_t)((test >> 1) & 7) + 1 : 0;
    d->misc[0] = (float)((test >> 4) & 0xFF);
    d->misc[1] = ((test >> 14) & 1) ? (float)(1 + (int)((test >> 15) & 1)) : 0.0f; /* DATE, DATM */
    d->misc[2] = (float)(gGs.fba[ctx] & 1);
    d->blendc = (float)((gGs.alpha[ctx] >> 32) & 0xFF) / 128.0f;
    {
        float ts = lowres_now(d->target) ? 1.0f : SCALE;
        d->scissor[0] = (int)floorf((float)(sc & 0x7FF) * ts);
        d->scissor[1] = (int)floorf((float)((sc >> 32) & 0x7FF) * ts);
        d->scissor[2] = (int)ceilf((float)(((sc >> 16) & 0x7FF) + 1) * ts) - d->scissor[0];
        d->scissor[3] = (int)ceilf((float)(((sc >> 48) & 0x7FF) + 1) * ts) - d->scissor[1];
    }
    return 1;
}

#define GS_Z_LEAD 2.0 /* depth steps: see put() */
/* BT3_DEPTH_FRAC=1: depth as before the whole-number rule (fractions kept, nothing rounded), to compare. */
static int depth_frac(void) {
    static int v = -1;
    if (v < 0) { v = getenv("BT3_DEPTH_FRAC") != NULL; }
    return v;
}

float gsZMax = 16777215.0f; /* the depth buffer's largest value, as the frame's draws had it (the fragment shader rounds with it) */

static void put(const GsVertex *v, float x, float y, float s, float t, float q, uint8_t r, uint8_t g, uint8_t b, uint8_t a, float zmax) {
    Vtx *o = &gsVerts[gsVertCount++];
    o->x = x;
    o->y = y;
    /* The whole number plus a half (see gs.frag; the vertex programs do the same), and GS_Z_LEAD steps towards the
       eye. What the game transforms itself and lays onto scenery of a vertex program (a waterfall on its rock) is
       in front of it by less than a step: on the console both come out as the same whole number, or the fall's
       one higher. Here the rock's number is computed by the GPU and can come out one higher than the console's,
       this pixel and not that one, differently every picture while the camera moves: found by the user as the
       fall blinking sideways in motion (the part it had been missing came and went). With the lead the fall
       wins wherever the two are within those steps. (Not past the nearest depth there is.) */
    o->z = (float)(((double)v->z + (depth_frac() ? 0.0 : 0.5 + ((double)v->z + GS_Z_LEAD < (double)zmax ? GS_Z_LEAD : 0.0))) / zmax);
    gsZMax = depth_frac() ? 0.0f : zmax;
    o->r = r; o->g = g; o->b = b; o->a = a;
    o->s = s; o->t = t; o->q = q;
}

/* ---- the wall at the edge of the map, as the game hands it over (see interp_wall) ---- */
typedef struct WallMesh {
    const void *key;      /* the game's mesh (one per fighter and kind) */
    int second, culled, nq;
    float S[16], cam[3];  /* the view's world-to-screen matrix and camera position of the tick */
    float v[24][16];      /* EftBoundVtx: position (4), -, s t (4), colour (4) */
    int idx[15][4];
} WallMesh;
#define WALL_MAX 8
/* The last patches handed over, oldest overwritten. Not "this tick's and the one before's": the game hands them
   over while it builds its list, a vertical blank before that list is shown, so a tick's patches come in before
   the previous tick's real picture is out. Which are a picture's is told by the view's matrix (interp_wall). */
#define WALL_RING 32
static WallMesh sWallRing[WALL_RING];
static uint32_t sWallSeq; /* patches handed over so far */
/* With the render thread (BT3_GS_THREAD) the game hands patches over while the thread may be reading them for the
   tick before's in-between pictures: one patch is written, and the ring read, under this lock. */
static pthread_mutex_t sWallLock = PTHREAD_MUTEX_INITIALIZER;
static uint64_t sWallTex0; /* TEX0 of the wall's texture: the triangles drawn with it are the wall's */
static float sWallUs = 1.0f, sWallVs = 1.0f;
extern int gsInterp;

/* From the game (src/battle/eft_g.c, EftBound_DrawMesh / EftBound_DrawMeshCulled), each time it draws a wall mesh:
   the 24 points before anything is cut off, the quads, the view's matrix. */
void Port_WallMesh(const void *key, int second, int culled, const float *screen, const float *cam, const float *vtx, int quadCount,
                   const void *quads, unsigned long long tex0) {
    WallMesh *m;
    int i;

    if (GS_NO_PICTURE || gsInterp <= 0 || quadCount <= 0 || quadCount > 15) {
        return;
    }
    if (getenv("BT3_INTERP_WALLLOG") != NULL && atoi(getenv("BT3_INTERP_WALLLOG")) > 2) {
        extern unsigned gPortVBlanks;
        fprintf(stderr, "wall: hook at frame %u blank %u: key %p second %d culled %d m0 %.4f (have %d)\n", gGsFrame, gPortVBlanks, key, second, culled, screen[0], (int)sWallSeq);
    }
    pthread_mutex_lock(&sWallLock);
    sWallTex0 = tex0;
    m = &sWallRing[sWallSeq++ % WALL_RING];
    m->key = key;
    m->second = second != 0;
    m->culled = culled;
    m->nq = quadCount;
    memcpy(m->S, screen, sizeof(m->S));
    memcpy(m->cam, cam, sizeof(m->cam));
    memcpy(m->v, vtx, sizeof(m->v));
    for (i = 0; i < quadCount; i++) {
        memcpy(m->idx[i], (const uint8_t *)quads + i * 0x20, sizeof(m->idx[i])); /* EftBoundQuad: four vertex numbers, a normal */
    }
    pthread_mutex_unlock(&sWallLock);
}

/* Two draws can be merged into one call when everything they need is the same. `scissor` is compared as
   four ints (the scissor a draw has recorded). */
static int same_state(const GsDraw *a, const GsDraw *b) {
    return !a->native && a->vu == b->vu && a->wall == b->wall && a->target == b->target && a->tex == b->tex && a->sampler == b->sampler && a->pipeline == b->pipeline &&
           memcmp(a->mode, b->mode, sizeof(a->mode)) == 0 && a->misc[0] == b->misc[0] && a->misc[1] == b->misc[1] &&
           a->misc[2] == b->misc[2] && a->misc[3] == b->misc[3] && a->blendc == b->blendc &&
           memcmp(a->rect, b->rect, sizeof(a->rect)) == 0 && memcmp(a->orig, b->orig, sizeof(a->orig)) == 0 &&
           memcmp(a->scissor, b->scissor, sizeof(a->scissor)) == 0;
}

/* A draw that tests the alpha already in the frame buffer (TEST.DATE: the fill of a HUD bar cut to length by a
   mask, a word shown through a band, and also some of the stage's own layers): at the start of a run of such
   draws, a copy of the alpha bytes is taken for them to read. Called by every way a primitive can be recorded;
   left out of the vertex-program paths at first, the stage's layers tested against the copy the HUD had made the
   frame before, and showed a strip of different-looking scenery where an announcement's band had been. */
static void date_snapshot(const GsDraw *d) {
    GsDraw *prev = gsDrawCount ? &gsDraws[gsDrawCount - 1] : NULL;
    GsDraw c;

    if (d->misc[1] == 0.0f || (prev != NULL && !prev->native && prev->misc[1] != 0.0f && prev->target == d->target)) {
        return;
    }
    memset(&c, 0, sizeof(c));
    c.native = 5;
    c.target = d->target;
    if (gs_draws_reserve(gsDrawCount + 1u)) {
        gsDraws[gsDrawCount++] = c;
    }
}

/* The part of the buffer the draws after snapshot `k` (a native 5) read the copied alpha in: the box around the run
   of alpha-testing draws that follows it, in the buffer's own pixels, a little wider. A back end copies only that.
   (The whole buffer was copied each time: nine times a frame for a fight's HUD, whose pieces are small. On an
   integrated graphics chip at 3x those copies were a quarter of the frame's time: 45 pictures a second with them,
   62 without. Measured 2026-10-12.) A draw whose place is worked out by a vertex program is not known here: it
   counts as its scissor. (Until 0.1.38 it meant the whole buffer, 2048 x 2048 at 2x, four times in a fight frame:
   on an integrated chip at 2x 128 pictures a second, 138 with the scissor.) Returns 0 when there is nothing to copy. */
int GsDraw_DateRegion(uint32_t k, int *rx, int *ry, int *rw, int *rh) {
    const GsDraw *c = &gsDraws[k];
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    int W = GS_W * SCALE, H = GS_H * SCALE, ix0, iy0, ix1, iy1, whole = 0, any = 0;
    uint32_t i, j;

    for (i = k + 1; i < gsDrawCount; i++) {
        const GsDraw *d = &gsDraws[i];
        if (d->native || d->misc[1] == 0.0f || d->target != c->target) {
            break;
        }
        any = 1;
        if (d->vu || d->wall) {
            /* placed by a vertex program (or drawn anew between pictures): where is not known here, but nothing of
               it lands outside its scissor, which is the screen's rectangle for a fight's layers */
            float s = (float)SCALE;
            if (d->scissor[2] <= 0 || d->scissor[3] <= 0) {
                continue; /* (draws nothing) */
            }
            if ((float)d->scissor[0] / s < x0) { x0 = (float)d->scissor[0] / s; }
            if ((float)d->scissor[1] / s < y0) { y0 = (float)d->scissor[1] / s; }
            if ((float)(d->scissor[0] + d->scissor[2]) / s > x1) { x1 = (float)(d->scissor[0] + d->scissor[2]) / s; }
            if ((float)(d->scissor[1] + d->scissor[3]) / s > y1) { y1 = (float)(d->scissor[1] + d->scissor[3]) / s; }
            continue;
        }
        for (j = 0; j < d->count; j++) {
            const Vtx *v = &gsVerts[d->first + j];
            if (!(v->x == v->x) || !(v->y == v->y)) { /* not a number: do not trust the box */
                whole = 1;
                break;
            }
            if (v->x < x0) { x0 = v->x; }
            if (v->x > x1) { x1 = v->x; }
            if (v->y < y0) { y0 = v->y; }
            if (v->y > y1) { y1 = v->y; }
        }
    }
    if (!any) {
        return 0;
    }
    {
        static int all = -1; /* BT3_DATE_WHOLE=1: the whole buffer every time, as it was (to compare pictures) */
        if (all < 0) {
            all = getenv("BT3_DATE_WHOLE") != NULL;
        }
        whole = whole || all;
    }
    if (whole || x1 < x0 || y1 < y0) {
        *rx = 0, *ry = 0, *rw = W, *rh = H;
        return 1;
    }
    x0 = (x0 - 2.0f) * (float)SCALE, y0 = (y0 - 2.0f) * (float)SCALE;
    x1 = (x1 + 2.0f) * (float)SCALE, y1 = (y1 + 2.0f) * (float)SCALE;
    ix0 = x0 < 0.0f ? 0 : x0 > (float)W ? W : (int)x0;
    iy0 = y0 < 0.0f ? 0 : y0 > (float)H ? H : (int)y0;
    ix1 = x1 < 0.0f ? 0 : x1 > (float)W ? W : (int)x1 + 1;
    iy1 = y1 < 0.0f ? 0 : y1 > (float)H ? H : (int)y1 + 1;
    if (ix1 > W) { ix1 = W; }
    if (iy1 > H) { iy1 = H; }
    if (ix1 <= ix0 || iy1 <= iy0) {
        return 0; /* the run is off the buffer: nothing reads the copy */
    }
    *rx = ix0, *ry = iy0, *rw = ix1 - ix0, *rh = iy1 - iy0;
    return 1;
}

/* Gs_StateBack (gs_core.c) moved every page's upload generation on by `delta`, so that nothing decoded from the
   pages in between is taken for them. The buffers the game draws into keep their standing: one that was drawn
   since the last upload over it still is. */
void GsGpu_PagesMoved(uint32_t delta) {
    int i;
    for (i = 0; i < gsTargetCount; i++) {
        if (gsTargets[i].gen != 0) { /* (0: its page was never uploaded to, and stays 0) */
            gsTargets[i].gen += delta;
        }
    }
}

/* The game's HUD pieces being drawn (markers 0x72 .. 0x77, src/battle/hud_a.c): bit 0 the gauges with the faces,
   1 the timer, 2 the combo counter. The ones a script mod stands in for (hud.hide_game, gs/mods.c Mods_HudHidden) are
   left out of the picture; the game builds and runs its HUD as ever. */
/* BT3_TEX_2D / BT3_TEX_GRID, read once (they were looked up on every 2D draw). */
static int sEnvTexInit, sEnvTex2dOff, sEnvTexGrid;
static int sHudScope;
extern int Mods_HudHidden(void);
extern int Port_ModernHudHidden(void);

void GsGpu_Draw(int type, int ctx, const GsVertex *v) {
    if (sHudScope != 0 && (sHudScope & (Mods_HudHidden() | Port_ModernHudHidden())) != 0) { /* a script mod draws this piece of the HUD instead */
        return;
    }
    if (GS_NO_PICTURE) { /* a frame that is only being re-run, or one that is skipped: nothing is drawn */
        return;
    }
    uint64_t prim = gGs.prim, t0 = gGs.tex0[ctx];
    int fst = (prim >> 8) & 1, gouraud = (prim >> 3) & 1, n = type == 6 ? 2 : type == 3 ? 3 : type == 1 ? 2 : 1;
    float tw = (float)(1u << ((t0 >> 26) & 15)), th = (float)(1u << ((t0 >> 30) & 15)), us, vs;
    float zmax = ((gGs.zbuf[ctx] >> 24) & 15) == 0 ? 4294967295.0f : ((gGs.zbuf[ctx] >> 24) & 15) == 1 ? 16777215.0f : 65535.0f;
    float s[3], t[3], q[3];
    const GsVertex *flat = &v[n - 1];
    GsDraw d, *last;
    int i, packed2d = 0;

    if (!gs_verts_reserve(gsVertCount + 6u) || !gs_draws_reserve(gsDrawCount + 2u)) {
        return;
    }
    if (!draw_state(ctx, type == 1 ? 1 : type == 0 ? 2 : 0, type == 6, 0, &d, &us, &vs)) {
        return;
    }
    int battleText = !d.tex_is_target && sLast != NULL && sLast->tex == d.tex && sLast->battleText;
    int tbo = (prim >> 4) & 1 && ((t0 >> 20) & 0x3F) == TBO_PSM; /* a Tenkaichi Budokai Online picture */
    if (type == 6 || fst) {
        d.sampler &= 7; /* 2D art: never the smaller copies of a replacement */
    }
    if (tbo) {
        d.sampler |= 1 | 8; /* filtered, with its smaller copies, sampled per output pixel (not per GS pixel) */
    }
    if ((type == 6 || fst) && !d.tex_is_target && !tbo) {
        /* 2D art: sprites, and triangles with whole-texel coordinates (the logo, HUD pieces drawn as quads):
           texture coordinates per GS pixel (gs.frag). Not for a texture pack's replacement: that has several
           texels per GS pixel, and sampling it once per GS pixel would show it at the original's resolution. */
        /* The setting "2D filtering" (sSmooth2d): the game's own 2D art is sampled at every output pixel too, inside
           the piece's rectangle of its sheet (gs.frag has the rule for it, another than the replacement's). Off,
           a GS pixel of 2D art is one block of output pixels, as on the console. */
        if ((sSmooth2d && d.tex != gsWhite) ||
            (sLast != NULL && sLast->tex == d.tex && sLast->replaced && !(sEnvTexInit || (sEnvTexInit = 1, sEnvTex2dOff = getenv("BT3_TEX_2D") != NULL && atoi(getenv("BT3_TEX_2D")) == 0, sEnvTexGrid = getenv("BT3_TEX_GRID") != NULL && atoi(getenv("BT3_TEX_GRID")) != 0, 1), sEnvTex2dOff))) {
            packed2d = 1; /* its rectangle is worked out below, from the vertices */
        } else {
            d.misc[3] = (float)SCALE;
        }
    }
    date_snapshot(&d);
    for (i = 0; i < n; i++) {
        if (fst) {
            s[i] = (float)v[i].u / 16.0f / tw * us;
            t[i] = (float)v[i].v / 16.0f / th * vs;
            q[i] = 1.0f;
        } else {
            s[i] = v[i].s * us;
            t[i] = v[i].t * vs;
            q[i] = v[i].q != 0.0f ? v[i].q : 1.0f;
        }
    }
    if (packed2d) {
        /* A texture pack's replacement as 2D art: sampled per output pixel (it has several texels per original
           texel), but only inside the rectangle of the sheet this piece shows on the console: the original texels
           from the one its first GS pixel takes to the one its last GS pixel takes. Without the limit the
           filtering reaches the neighbouring picture of the sheet (lines along HUD panels). */
        int lo[2] = {0, 0}, hi[2] = {0, 0}, k, axis;
        for (axis = 0; axis < 2; axis++) {
            float size = axis ? th : tw, pmin = 0, pmax = 0, cmin = 0, cmax = 0, cAtMin = 0, cAtMax = 0, step, first, lastc;
            for (k = 0; k < n; k++) {
                /* (a sprite's coordinates are both divided by the SECOND vertex's Q, as below) */
                float pos = axis ? v[k].y : v[k].x, c = (axis ? t[k] : s[k]) / (type == 6 ? q[1] : q[k]) * size;
                if (k == 0 || pos < pmin) { pmin = pos; cAtMin = c; }
                if (k == 0 || pos > pmax) { pmax = pos; cAtMax = c; }
                if (k == 0 || c < cmin) { cmin = c; }
                if (k == 0 || c > cmax) { cmax = c; }
            }
            step = pmax > pmin ? (cmax - cmin) / (pmax - pmin) : 0.0f; /* texels per GS pixel */
            first = cAtMax >= cAtMin ? cmin : cmin + step;             /* lowest coordinate a GS pixel takes */
            lastc = cAtMax >= cAtMin ? cmax - step : cmax;             /* highest */
            lo[axis] = (int)floorf(first + 1.0f / 64.0f);
            /* A mirrored piece (coordinates falling along the screen) starts exactly ON the boundary to the next
               picture of the sheet (16.0 down to 8.0): one GS pixel's worth on the console, but the filtered
               replacement blends that neighbour in over a visible stretch when the piece is drawn enlarged
               (a strip of the yellow layer at the end of the second player's health bar). The boundary itself
               does not count as inside. */
            hi[axis] = (int)floorf(lastc + (cAtMax >= cAtMin ? 1.0f / 64.0f : -1.0f / 64.0f)) + 1;
            if (hi[axis] <= lo[axis]) {
                hi[axis] = lo[axis] + 1;
            }
        }
        d.misc[3] = -(float)SCALE;
        d.rect[0] = (float)lo[0] / tw;
        d.rect[1] = (float)lo[1] / th;
        d.rect[2] = (float)hi[0] / tw;
        d.rect[3] = (float)hi[1] / th;
        d.orig[0] = tw;
        d.orig[1] = th;
        /* A replacement follows its piece smoothly whatever "2D filtering" says: sharp means the game's own art as
           blocks of a GS pixel, which a replacement of several texels per GS pixel is not; held to the GS's grid
           its letters stepped one after the other while a piece glided (BT3_TEX_GRID=1: the grid rule, to compare). */
        d.orig[3] = (sEnvTexInit || (sEnvTexInit = 1, sEnvTex2dOff = getenv("BT3_TEX_2D") != NULL && atoi(getenv("BT3_TEX_2D")) == 0, sEnvTexGrid = getenv("BT3_TEX_GRID") != NULL && atoi(getenv("BT3_TEX_GRID")) != 0, 1), sEnvTexGrid) ? 0.0f : 1.0f;
    }
    if (type == 3 && sWallTex0 != 0 && t0 == sWallTex0) { /* the wall at the edge of the map (Port_WallMesh) */
        d.wall = 1;
        sWallUs = us;
        sWallVs = vs;
    }
    d.first = gsVertCount;
    if (type == 6) { /* sprite: two corners, flat colour and depth of the second vertex */
        const GsVertex *a = &v[0], *b = &v[1];
        put(b, a->x, a->y, s[0], t[0], 1.0f, b->r, b->g, b->b, b->a, zmax);
        put(b, b->x, a->y, s[1], t[0], 1.0f, b->r, b->g, b->b, b->a, zmax);
        put(b, a->x, b->y, s[0], t[1], 1.0f, b->r, b->g, b->b, b->a, zmax);
        put(b, b->x, a->y, s[1], t[0], 1.0f, b->r, b->g, b->b, b->a, zmax);
        put(b, b->x, b->y, s[1], t[1], 1.0f, b->r, b->g, b->b, b->a, zmax);
        put(b, a->x, b->y, s[0], t[1], 1.0f, b->r, b->g, b->b, b->a, zmax);
        if (!fst) { /* a sprite's texture coordinates are not divided by Q per pixel: do it here */
            for (i = 0; i < 6; i++) {
                gsVerts[d.first + i].s /= q[1];
                gsVerts[d.first + i].t /= q[1];
            }
        }
        if (fst && !d.tex_is_target && sLast != NULL && sLast->tex == d.tex && sLast->replaced == 3) {
            float rect[8];
            int tbp = (int)(t0 & 0x3FFF), cbp = (int)((t0 >> 37) & 0x3FFF);
            if (MenuText_MapGlyph(tbp, cbp, (int)tw, (int)th,
                                  v[0].u/16.0f, v[0].v/16.0f, v[1].u/16.0f, v[1].v/16.0f, rect)) {
                float originalHeight = (v[1].v-v[0].v)/16.0f;
                float yScale = (v[1].y-v[0].y)/originalHeight;
                float y0 = v[0].y - rect[4]*yScale, y1 = v[1].y + rect[5]*yScale;
                int k;
                /* The extra space changes only the drawn quad. Font_DrawGlyph still returns the original
                   advance, so wrapping, alignment and the following character's position are unchanged. */
                for (k = 0; k < 6; k++) {
                    Vtx *o = &gsVerts[d.first+k];
                    int right = k == 1 || k == 3 || k == 4, bottom = k == 2 || k == 4 || k == 5;
                    o->y = bottom ? y1 : y0;
                    o->s = (rect[0]+0.5f+(right ? rect[2] : 0))/rect[6];
                    o->t = (rect[1]+0.5f+(bottom ? rect[3] : 0))/rect[7];
                }
                d.rect[0]=rect[0]/rect[6]; d.rect[1]=rect[1]/rect[7];
                d.rect[2]=(rect[0]+rect[2])/rect[6]; d.rect[3]=(rect[1]+rect[3])/rect[7];
                d.orig[0]=rect[6]; d.orig[1]=rect[7]; d.orig[3]=1.0f; d.misc[3]=-(float)SCALE;
            }
        }
    } else {
        for (i = 0; i < n; i++) {
            const GsVertex *c = gouraud ? &v[i] : flat;
            put(&v[i], v[i].x, v[i].y, s[i], t[i], q[i], c->r, c->g, c->b, c->a, zmax);
        }
    }
    if (d.tex_is_target && type == 6 && v[1].x != v[0].x && v[1].y != v[0].y) {
        /* The GS evaluates texture coordinates at whole pixel positions, a GPU at pixel centres, half a pixel
           later. For one buffer drawn into another that half pixel is not cosmetic: the blur steps of the glow
           chain sample one texel apart on purpose (each step should average two texels and move the picture
           back and forth by half a texel); evaluated at pixel centres they do not blur and move it a whole texel
           every round, which showed as a displaced copy of the scenery in the sky. The coordinates are taken
           half a pixel back instead. (Moving the sprite itself left its first row and column undrawn: a line
           of the wrong brightness along the top of the picture.) */
        float ds = 0.5f * (gsVerts[d.first + 1].s - gsVerts[d.first].s) / (v[1].x - v[0].x);
        float dt = 0.5f * (gsVerts[d.first + 2].t - gsVerts[d.first].t) / (v[1].y - v[0].y);
        uint32_t k;
        for (k = d.first; k < gsVertCount; k++) {
            gsVerts[k].s -= ds;
            gsVerts[k].t -= dt;
        }
        /* Which of the two the chain is. The sky's glare and the glow of characters and objects are the same chain
           (GfxPost_DrawGlow), run once each; it tints its way back up from 64 x 64 into the 128 x 128 page (0x170)
           with its last argument: the glare's level as a grey with alpha 0, the object glow 0x80808080. The page's
           last sprite before the pass that adds the chain to the picture is that one. */
        if ((uint32_t)(gGs.frame[ctx] & 0x1FF) == 0x170) {
            sGlowIsGlare = v[1].a == 0;
        }
        /* the user's strength for the glare and the glow: the pass that adds the blurred buffer to the picture */
        if ((uint32_t)(gGs.frame[ctx] & 0x1FF) == (uint32_t)gGsMainFbp && ((gGs.prim >> 6) & 1) && (gGs.alpha[ctx] & 0xFF) == 0x68) {
            int pc = sGlowIsGlare ? gsGlarePercent : gsGlowPercent;
            for (k = d.first; pc != 100 && k < gsVertCount; k++) {
                gsVerts[k].r = (uint8_t)(gsVerts[k].r * pc / 100 > 255 ? 255 : gsVerts[k].r * pc / 100);
                gsVerts[k].g = (uint8_t)(gsVerts[k].g * pc / 100 > 255 ? 255 : gsVerts[k].g * pc / 100);
                gsVerts[k].b = (uint8_t)(gsVerts[k].b * pc / 100 > 255 ? 255 : gsVerts[k].b * pc / 100);
            }
        }
    }
    {   /* the look a script mod asked for (bt3.look): a fight's draws that add light (Cs * (As, Ad or FIX) + Cd: ki
           blasts, beams, sparks, flashes), not the HUD's and not the menus' */
        const ModsLook *lk = Mods_Look();
        uint64_t a = gGs.alpha[ctx];
        if ((lk->energy > 0 || lk->energy_light > 0) && !gPortMenuMode && gsAnchor == 0 && ((gGs.prim >> 6) & 1) &&
            d.tex != gsWhite && (a & 3) == 0 && ((a >> 2) & 3) == 2 && ((a >> 6) & 3) == 1) {
            uint32_t k;
            if (lk->energy_light > 0 && !d.tex_is_target && gsTargets[d.target].fbp == (uint32_t)gGsMainFbp) {
                /* a light of the frame, for the grade pass */
                float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f, z = 0.0f, r = 0.0f, g = 0.0f, b = 0.0f, nv = 0.0f;
                const float *ta = sLast != NULL && sLast->tex == d.tex ? sLast->avg : NULL;
                for (k = d.first; k < gsVertCount; k++) {
                    const Vtx *w = &gsVerts[k];
                    float al = fminf(2.0f, w->a / 128.0f);
                    x0 = fminf(x0, w->x); x1 = fmaxf(x1, w->x); y0 = fminf(y0, w->y); y1 = fmaxf(y1, w->y);
                    z += w->z;
                    r += w->r / 255.0f * al; g += w->g / 255.0f * al; b += w->b / 255.0f * al;
                    nv += 1.0f;
                }
                if (nv > 0.0f && x1 - x0 < 900.0f) { /* (not a full-screen flash: that is no light in a place) */
                    r /= nv; g /= nv; b /= nv;
                    if (ta != NULL) { r *= ta[0]; g *= ta[1]; b *= ta[2]; }
                    light_add(x0, y0, x1, y1, z / nv * gsZMax / 65536.0f, r * 2.0f, g * 2.0f, b * 2.0f);
                }
            }
            if (lk->energy > 0) { /* livelier and stronger: it feeds the glow more too */
                float m = 1.0f + 0.55f * lk->energy / 100.0f, sat = 1.0f + 0.35f * lk->energy / 100.0f;
                for (k = d.first; k < gsVertCount; k++) {
                    float r = gsVerts[k].r, g = gsVerts[k].g, b = gsVerts[k].b, l = (r + g + b) / 3.0f;
                    r = l + (r - l) * sat; g = l + (g - l) * sat; b = l + (b - l) * sat;
                    gsVerts[k].r = (uint8_t)fminf(255.0f, fmaxf(0.0f, r * m));
                    gsVerts[k].g = (uint8_t)fminf(255.0f, fmaxf(0.0f, g * m));
                    gsVerts[k].b = (uint8_t)fminf(255.0f, fmaxf(0.0f, b * m));
                }
            }
        }
    }
    /* A piece of a side panel of the HUD (a health bar, a portrait) that can be seen was drawn: the frame it was
       in. What the overlay shows with the HUD (the players' names of an online fight, ui.cpp) asks through
       GsDraw_HudShown, and is not there in an intro or wherever else the game leaves the HUD out. */
    if ((gsAnchor == 1 || gsAnchor == 2 || gsAnchor == 5 || gsAnchor == 6) && (type == 6 || fst) && v[type == 6 ? 1 : 0].a != 0) {
        if (gGsFrame - sHudFrame > 6 || !sHudSeen) { /* BT3_HUD_LOG (testing): when the HUD comes back */
            static int log = -1;
            if (log < 0) { log = getenv("BT3_HUD_LOG") != NULL; }
            if (log) { fprintf(stderr, "hud: drawn from frame %u (last at %u)\n", gGsFrame, sHudSeen ? sHudFrame : 0); }
        }
        sHudFrame = gGsFrame;
        sHudSeen = 1;
    }
    /* (Not the cross-fade's picture: it is the whole frame as it was shown, wide view and all, drawn back over the
       whole frame in strips. Each strip is narrower than the screen, so the rule below took it for a piece of 2D
       art and the old shot was drawn at three quarters of the width over the new one: seen by the user.) */
    if (Port_IsWide() && (!gPortMenuMode || ((gsAnchor == 9 || (gsAnchor >= 11 && gsAnchor <= 19) || gsAnchor == 21) && Port_MenusWide()) || (gsAnchor == 7 && Port_PageAspectMilli() > 1340) ||
                          (battleText && Port_PageAspectMilli() > 1340)) &&
        !sWholeFrame && !d.tex_is_target && !tbo && (type == 6 || fst || battleText || gsAnchor == 8 || (gPortMenuMode && gsAnchor >= 9)) &&
        gsTargets[d.target].fbp == (uint32_t)gGsMainFbp) {
        /* Widescreen. The 3D scene is projected for a 16:9 picture by the game itself; 2D art is laid out for
           4:3 and would come out a third too wide. Each 2D piece is narrowed to 3/4 about a fixed point:
             (not in the menus: their pages are shown whole, stretched to the width; see Port_WideFactor)
             - in a fight, the left edge, the right edge or the middle for the HUD's left panel, right panel and
               centre parts (markers from the HUD code), so the panels sit at the screen's edges;
             - any other 2D piece, the middle of the screen (see below).
           Only what is drawn into the picture itself: the work buffers of the effects and of the shadow are
           filled with 2D rectangles too, and narrowing those left unfilled bands and stripes in them.
           Left alone: full-screen fills and fades (untextured, full height), and in a fight sprites as wide as
           the screen (flashes, speed lines) and 2D triangles outside the HUD. Battle text is kept in proportion
           even when its atlas piece is almost as wide as the screen. The announcement's mask, streak and rotated
           pieces use the same scale as its word, so their alpha and additive passes remain aligned. */
        float x0 = gsVerts[d.first].x, x1 = x0, y0 = gsVerts[d.first].y, y1 = y0, pivot = -1.0f;
        uint32_t k;
        for (k = d.first; k < gsVertCount; k++) {
            if (gsVerts[k].x < x0) { x0 = gsVerts[k].x; }
            if (gsVerts[k].x > x1) { x1 = gsVerts[k].x; }
            if (gsVerts[k].y < y0) { y0 = gsVerts[k].y; }
            if (gsVerts[k].y > y1) { y1 = gsVerts[k].y; }
        }
        if (type == 6 && !d.mode[0] && y1 - y0 >= 400.0f && !battleText) {
            pivot = -1.0f;
        } else if ((gsAnchor == 9 || gsAnchor == 11 || gsAnchor == 12 || gsAnchor == 16 || gsAnchor == 17 || gsAnchor == 18 ||
                    (gsAnchor >= 13 && gsAnchor <= 15 && (!d.mode[0] || (sFillWide && y1 >= 447.5f) || (y0 <= 0.5f && y1 >= 447.5f)))) && x0 <= 0.5f && x1 >= 511.5f) {
            /* (in the parts that keep the 4:3 screen's full-width pieces at their true shape, 13..15, one covering the
               whole screen, all its height too, still fills: a popup's dimming of what is behind it) */
            /* (in a widescreen menu page, a piece as wide as the whole 4:3 screen is scenery or a tint over all of
               it: it fills the width; untextured (a fade, a tint), in a part that keeps such pieces too as well.
               A menu's untextured pieces narrower than that, a plate's plain body, keep their shape as its art does) */
            pivot = -1.0f;
        } else if (gsAnchor == 9 || (gsAnchor >= 11 && gsAnchor <= 19) || gsAnchor == 21) {
            /* A menu screen converted for widescreen (Port_MenuPage, gs_marker.c): each part at its true shape about
               the middle, the left edge or the right edge, the long bars too (some of a bar's pieces are wider than
               480, some not: they have to stay together). What fills the width is marked 10 and not narrowed. */
            pivot = gsAnchor == 11 || gsAnchor == 14 ? 0.0f : gsAnchor == 12 || gsAnchor == 15 ? 512.0f : 256.0f;
            if (gsAnchor == 21) { /* (a split page: the edge of the half the piece is in) */
                pivot = x0 < 250.0f ? 0.0f : 512.0f; /* (by where it starts: a panel's pieces start in its half) */
            }
            int corner = gsAnchor == 16 || gsAnchor == 17 || gsAnchor == 18 || (gsAnchor == 13 && x1 - x0 <= 260.0f && y1 <= 140.0f);
            /* (13, character select: only a sprite the size of a corner's cloud, not the big pictures from the top) */
            if (gsAnchor == 18 && sEdgeTop == 1 && x0 >= 200.0f && x1 >= 511.5f && y1 - y0 >= 440.0f) {
                /* (a character's page: the dark veil over the right of the 4:3 screen, the whole height, behind the introduction and the commentary: from the picture's right edge, against the left
                   edge at its true shape, to the right edge, the picture left bright as on the 4:3 screen. Before the corner clouds' rule below,
                   which took it while it fades in) */
                float from = 256.0f * 1333.333f / (float)Port_AspectMilli();
                for (k = d.first; k < gsVertCount; k++) {
                    gsVerts[k].x = from + (gsVerts[k].x - x0) * (512.0f - from) / (x1 - x0);
                }
                pivot = -1.0f;
            } else if ((corner && y0 <= 8.0f && x0 >= 256.0f && x1 >= 511.5f) ||
                (gsAnchor == 17 && y1 <= 114.0f && x0 >= 256.0f)) {
                /* (17: the counters' frames and icons end by line 113; an item explanation's count badge, a page piece
                   just below them at 117, stays with its window) */
                pivot = 512.0f; /* (a page's piece from the top edge, in the right half against the edge: the corner's clouds;
                                   17: any in the top 120 lines starting in the right half, the shop's counters with their
                                   icons and frames) */
            } else if (gsAnchor == 17 && y1 - y0 > 100.0f) {
                pivot = -1.0f; /* (17, the item shop: its room, scenery in big pieces, fills the width; its list's rows,
                                  tabs and price bar, short pieces, keep their true shape in the middle with their text) */
            } else if (gsAnchor == 18 && sEdgeTop == 1 && y1 <= 70.0f && (x0 <= 0.5f || x1 >= 511.5f)) {
                pivot = -1.0f; /* (a character's page: the two halves of the band behind its title, across the width; they
                                  parted at its middle, the more the wider the picture) */
            } else if (gsAnchor == 18 && sEdgeTop == 1 && y0 >= 200.0f) {
                pivot = 256.0f;
            } else if (gsAnchor == 18 && sEdgeTop == 2 && x0 >= 100.0f && y1 <= 400.0f) {
                pivot = 512.0f; /* (Character Reference's list: its window, body, scroll bar and frame, together) */
            } else if (gsAnchor == 18 && x1 >= 511.5f && x0 >= 200.0f) {
                pivot = 512.0f; /* (18: a page's piece cut off at the right edge: a frame whose art is cut there) */
            } else if (gsAnchor == 18 && x0 <= 0.5f && x1 <= 312.0f) {
                pivot = 0.0f;
            } else if (corner && y0 <= 8.0f && x1 <= 256.0f && x0 <= 0.5f) {
                pivot = 0.0f;
            }
            if (gsAnchor == 11 && x0 >= 256.0f && x1 >= 511.5f) {
                pivot = 512.0f; /* (a piece of a left column that lies in the right half against its edge: there) */
            } else if (gsAnchor == 12 && x1 <= 256.0f && x0 <= 0.5f) {
                pivot = 0.0f;
            }
        } else if (x1 - x0 >= 480.0f && gsAnchor != 5 && gsAnchor != 6 && gsAnchor != 8 && !battleText) {
            /* Other screen-wide flashes and speed lines still reach the edges. Announcement bands and streaks
               follow their word's width so the mask and additive layers stay together. */
            pivot = -1.0f;
        } else if (gsAnchor == 7) {
            /* Loading animations keep their left margin and sprite proportions, even in menu mode.
               Scattered items already have their positions spread over the wider page by loading.c. */
            pivot = 0.0f;
        } else if (gsAnchor != 0) {
            pivot = (gsAnchor == 1 || gsAnchor == 5) ? 0.0f : (gsAnchor == 2 || gsAnchor == 6) ? 512.0f : 256.0f;
            if (sHudLayout == 2) {
                pivot = 256.0f;
            } else
            if (gsAnchor == 4) { /* a part without a fixed side (captions: technique names): the side it is on */
                float cx = (x0 + x1) * 0.5f;
                pivot = x1 <= 300.0f || cx < 180.0f ? 0.0f : x0 >= 212.0f || cx > 332.0f ? 512.0f : 256.0f;
            }
        } else {
            /* 2D outside the HUD (the pause menu, messages): one page about the middle of the screen. (Narrowing
               each piece about its own middle pulled panels apart and spread the letters of the text.) A marker
               the game places over a fighter is pulled a little towards the middle by this: known, not handled.
               Sprites as wide as the screen (flashes, speed lines) are left alone. */
            pivot = 256.0f;
        }
        if (pivot >= 0.0f) {
            float narrow = 1333.333f / (float)Port_AspectMilli(); /* 3/4 at 16:9, 9/16 at 21:9 */
            for (k = d.first; k < gsVertCount; k++) {
                gsVerts[k].x = pivot + (gsVerts[k].x - pivot) * narrow + sNudge;
                gsVerts[k].y += sNudgeY;
            }
            static int noclip = -1;
            if (noclip < 0) {
                noclip = getenv("BT3_MENU_NOCLIP") != NULL;
            }
            if ((gsAnchor == 9 || (gsAnchor >= 11 && gsAnchor <= 19) || gsAnchor == 21) && (d.scissor[0] > 0 || d.scissor[0] + d.scissor[2] < 512 * SCALE)) {
                /* The game's own clipping window (a roster's bar, which cells scroll through) is in the 4:3 screen's
                   positions: it is narrowed about the same point as the piece, or the cells moved out of it and were
                   cut while scrolling (the more, the wider the picture) */
                float a = (float)d.scissor[0] / (float)SCALE, b = (float)(d.scissor[0] + d.scissor[2]) / (float)SCALE;
                a = pivot + (a - pivot) * narrow;
                b = pivot + (b - pivot) * narrow;
                d.scissor[0] = (int)(a * (float)SCALE);
                d.scissor[2] = (int)(b * (float)SCALE + 0.5f) - d.scissor[0];
            }
            if ((gsAnchor == 9 || (gsAnchor >= 11 && gsAnchor <= 19) || gsAnchor == 21) && !noclip && !(gsAnchor == 13 && y1 - y0 >= 300.0f) && gsAnchor != 19 &&
                !sMenuFree && !menu_piece_moving(&gsVerts[d.first], &gsVerts[gsVertCount - 1], x0, x1, y1 - y0)) {
                /* and what lies beyond the page's edge (plates sliding in) stays out of sight, as on the 4:3 screen.
                   Not character select's big pictures (13, taller than 300): they slide outwards when a stage is
                   chosen, and are not parked off the screen. */
                int lo = (int)((pivot - pivot * narrow) * (float)SCALE), hi = (int)((pivot + (512.0f - pivot) * narrow) * (float)SCALE + 0.5f);
                int r = d.scissor[0] + d.scissor[2];
                d.scissor[0] = d.scissor[0] > lo ? d.scissor[0] : lo;
                d.scissor[2] = (r < hi ? r : hi) - d.scissor[0];
                if (d.scissor[2] < 0) {
                    d.scissor[2] = 0;
                }
            }
        }
    }
    d.count = gsVertCount - d.first;
    if (lowres_now(d.target)) { /* into a work buffer at the PS2's resolution: its corner (target_lowres) */
        uint32_t k;
        for (k = d.first; k < gsVertCount; k++) {
            gsVerts[k].x /= (float)SCALE;
            gsVerts[k].y /= (float)SCALE;
        }
        if (d.misc[3] > 0.0f) {
            d.misc[3] = 1.0f; /* (one output pixel per GS pixel there) */
        }
    }
    gsTargets[d.target].draws++;
    gsTargets[d.target].gen = gGsPageGen[gsTargets[d.target].fbp & 511];
    last = gsDrawCount ? &gsDraws[gsDrawCount - 1] : NULL;
    if (last != NULL && same_state(last, &d)) {
        last->count += d.count; /* same state as the previous primitive: one draw call */
    } else {
        gsDraws[gsDrawCount++] = d;
    }
}

/* Vertex program 6 as a shader: one strip of the ground under a fighter, textured with the shadow page (see
   shaders/vu6.vert). Vertices: four quadwords each (position with an integer "no draw" flag in w, normal, colour
   as floats, a slot the original fills with s, t). A flagged vertex means: the triangle that ends here is not
   drawn (it only joins two real triangles of the strip). */
void GsGpu_DrawVu6(int ctx, const float *vertices, uint32_t count, const float *consts) {
    if (GS_NO_PICTURE) { /* a frame that is only being re-run, or one that is skipped: nothing is drawn */
        return;
    }
    Vu0Uniform u;
    GsDraw d, *last;
    float us, vs;
    uint32_t i, base, out, flag;
    float *dst;

    if (count < 3 || (uint64_t)gsVuVertCount + count > MAX_VU_VERTS ||
        (uint64_t)gsVuIdxCount + (uint64_t)(count - 2u) * 3u > MAX_VU_IDX ||
        !gs_vu_verts_reserve(gsVuVertCount + count) ||
        !gs_vu_idx_reserve(gsVuIdxCount + (count - 2u) * 3u) ||
        !gs_vu_uni_reserve(gsVuUniCount + 1u) || !gs_draws_reserve(gsDrawCount + 2u)) {
        return;
    }
    if (!draw_state(ctx, 0, 0, 3, &d, &us, &vs)) {
        return;
    }
    memset(&u, 0, sizeof(u));
    environment_uniform(&u);
    memcpy(u.boneA, &consts[0x0C * 4], 64);  /* world -> shadow camera */
    u.pivotA[0] = consts[0x10 * 4];          /* texture scale */
    u.pivotB[0] = us;
    u.pivotB[1] = vs;
    memcpy(u.screen, &consts[0], 64);
    u.misc[0] = (float)(gGs.xyoffset[ctx] & 0xFFFF) / 16.0f;
    u.misc[1] = (float)((gGs.xyoffset[ctx] >> 32) & 0xFFFF) / 16.0f;
    u.misc[2] = ((gGs.zbuf[ctx] >> 24) & 15) == 0 ? 4294967295.0f : ((gGs.zbuf[ctx] >> 24) & 15) == 1 ? 16777215.0f : 65535.0f;
    if (depth_frac()) { u.misc[2] = -u.misc[2]; }
    d.vu = 3;
    d.first = gsVuIdxCount;
    base = gsVuVertCount;
    out = d.first;
    for (i = 0; i + 2 < count; i++) { /* strip -> triangles, without the flagged ones */
        memcpy(&flag, &vertices[(i + 2) * 16 + 3], 4);
        if (flag & 0xFFFF) {
            continue;
        }
        gsVuIdx[out++] = base + i;
        gsVuIdx[out++] = base + i + 1;
        gsVuIdx[out++] = base + i + 2;
    }
    gsVuIdxCount = out;
    d.count = out - d.first;
    if (d.count == 0) {
        return;
    }
    date_snapshot(&d);
    dst = &gsVuVerts[gsVuVertCount * 12];
    for (i = 0; i < count; i++, dst += 12) {
        memcpy(dst, &vertices[i * 16], 16);          /* position */
        memcpy(dst + 4, &vertices[i * 16 + 8], 16);  /* colour */
        memset(dst + 8, 0, 16);
    }
    gsVuVertCount += count;
    gsTargets[d.target].draws++;
    gsTargets[d.target].gen = gGsPageGen[gsTargets[d.target].fbp & 511];
    u.target[0] = lowres_now(d.target) ? (float)SCALE : 1.0f; /* (a work buffer at the PS2's resolution: target_lowres) */
    last = gsDrawCount ? &gsDraws[gsDrawCount - 1] : NULL;
    if (last != NULL && same_state(last, &d) && memcmp(&gsVuUni[last->uniform], &u, sizeof(u)) == 0) {
        last->count += d.count;
        return;
    }
    d.uniform = (int)gsVuUniCount;
    gsVuUni[gsVuUniCount++] = u;
    gsDraws[gsDrawCount++] = d;
}

/* Vertex program 4 as a shader: one strip of stage geometry (see shaders/vu4.vert). Vertices: position, colour
   (0..255 floats), texture coordinates, 48 bytes; the screen matrix is VU memory 0..3. */
void GsGpu_DrawVu4(int ctx, const float *vertices, uint32_t count, const float *consts) {
    if (GS_NO_PICTURE) { /* a frame that is only being re-run, or one that is skipped: nothing is drawn */
        return;
    }
    Vu0Uniform u;
    GsDraw d, *last;
    float us, vs;
    uint32_t base;
    int measureState = vu_state_timing_enabled();
    uint64_t phaseStart = measureState ? SDL_GetTicksNS() : 0;

    if (count < 3 || (uint64_t)gsVuVertCount + count > MAX_VU_VERTS ||
        !gs_vu_verts_reserve(gsVuVertCount + count) ||
        !gs_vu_uni_reserve(gsVuUniCount + 1u) || !gs_draws_reserve(gsDrawCount + 2u)) {
        return;
    }
    /* Program 4 emits one independent triangle strip per batch (gs_vu1.c: hle_program4).
       Keep that strip topology instead of expanding every triangle into three indices. */
    if (!draw_state(ctx, 2, 0, 2, &d, &us, &vs)) {
        return;
    }
    if (measureState) {
        gDrawVu4StateNs += SDL_GetTicksNS() - phaseStart;
        gDrawVu4StateCalls++;
        phaseStart = SDL_GetTicksNS();
    }
    date_snapshot(&d);
    memset(&u, 0, sizeof(u));
    environment_uniform(&u);
    memcpy(u.screen, &consts[0], 64);
    u.misc[0] = (float)(gGs.xyoffset[ctx] & 0xFFFF) / 16.0f;
    u.misc[1] = (float)((gGs.xyoffset[ctx] >> 32) & 0xFFFF) / 16.0f;
    u.misc[2] = ((gGs.zbuf[ctx] >> 24) & 15) == 0 ? 4294967295.0f : ((gGs.zbuf[ctx] >> 24) & 15) == 1 ? 16777215.0f : 65535.0f;
    if (depth_frac()) { u.misc[2] = -u.misc[2]; }
    d.vu = 2;
    base = gsVuVertCount;
    d.first = base;
    d.count = count;
    u.target[0] = lowres_now(d.target) ? (float)SCALE : 1.0f; /* (a work buffer at the PS2's resolution: target_lowres) */
    if (measureState) {
        gDrawVu4UniformNs += SDL_GetTicksNS() - phaseStart;
        phaseStart = SDL_GetTicksNS();
    }
    gsTargets[d.target].draws++;
    gsTargets[d.target].gen = gGsPageGen[gsTargets[d.target].fbp & 511];
    gDrawVu4Strips++;
    gDrawVu4IndicesAvoided += (uint64_t)(count - 2u) * 3u;
    last = gsDrawCount ? &gsDraws[gsDrawCount - 1] : NULL;
    if (last != NULL && same_state(last, &d) && memcmp(&gsVuUni[last->uniform], &u, sizeof(u)) == 0 &&
        last->first + last->count == base) {
        /* Join compatible strips with degenerate vertices. The bridge length preserves strip winding parity. */
        uint32_t bridge = (last->count & 1u) ? 4u : 3u;
        if ((uint64_t)gsVuVertCount + bridge + count - 1u <= MAX_VU_VERTS &&
        gs_vu_verts_reserve(gsVuVertCount + bridge + count - 1u)) {
            float *dst = &gsVuVerts[gsVuVertCount * 12];
            memcpy(dst, &gsVuVerts[(last->first + last->count - 1u) * 12], 48);
            memcpy(dst + 12, vertices, 48);
            memcpy(dst + 24, vertices, 48);
            if (bridge == 4u) { memcpy(dst + 36, vertices, 48); }
            memcpy(dst + bridge * 12, vertices + 12, (count - 1u) * 48);
            gsVuVertCount += bridge + count - 1u;
            last->count += bridge + count - 1u;
            gDrawVu4Merged++;
            if (measureState) { gDrawVu4RecordNs += SDL_GetTicksNS() - phaseStart; }
            return;
        }
    }
    memcpy(&gsVuVerts[base * 12], vertices, count * 48);
    gsVuVertCount += count;
    d.uniform = (int)gsVuUniCount;
    gsVuUni[gsVuUniCount++] = u;
    gsDraws[gsDrawCount++] = d;
    if (measureState) { gDrawVu4RecordNs += SDL_GetTicksNS() - phaseStart; }
}

/* Vertex program 0 as a shader: ordinary strips can be submitted directly; flagged debris keeps the indexed path. */
void GsGpu_DrawVu0(int layer, int ctx, const float *vertices, uint32_t count, const float *consts) {
    if (GS_NO_PICTURE) { /* a frame that is only being re-run, or one that is skipped: nothing is drawn */
        return;
    }
    Vu0Uniform u;
    GsDraw d, *last;
    float us, vs;
    uint32_t i, base, out;
    uint64_t stateStart = 0, phaseStart = 0;
    int stateReady, measureState, strip = layer != 4;

    if (count < 3 || (uint64_t)gsVuVertCount + count > MAX_VU_VERTS ||
        (!strip && (uint64_t)gsVuIdxCount + (uint64_t)(count - 2u) * 3u > MAX_VU_IDX) ||
        !gs_vu_verts_reserve(gsVuVertCount + count) ||
        (!strip && !gs_vu_idx_reserve(gsVuIdxCount + (count - 2u) * 3u)) ||
        !gs_vu_uni_reserve(gsVuUniCount + 2u) || !gs_draws_reserve(gsDrawCount + 3u)) {
        return;
    }
    measureState = vu_state_timing_enabled();
    sToonWanted = layer == 1; /* (the shading ramp: toon_sharpen) */
    if (measureState) {
        stateStart = SDL_GetTicksNS();
    }
    if (measureState) {
        gDrawVuStateCalls++;
    }
    stateReady = draw_state(ctx, strip ? 2 : 0, 0, 1, &d, &us, &vs);
    if (measureState) {
        gDrawVuStateNs += SDL_GetTicksNS() - stateStart;
    }
    if (!stateReady) {
        sToonWanted = 0;
        return;
    }
    sToonWanted = 0;
    if (layer == 2 && d.misc[1] == 1.0f && d.misc[2] != 0.0f) {
        /* TEST.DATE rejects pixels marked by FBA. Stencil also rejects overlap within this
           draw run, which a single snapshot of the alpha buffer cannot see. */
        d.pipeline = pipeline_get(ctx, strip ? 2 : 0, 1, 1);
    }
    if (measureState) { phaseStart = SDL_GetTicksNS(); }
    memcpy(u.boneA, &consts[0], 64);
    memcpy(u.boneB, &consts[16], 64);
    memcpy(u.pivotA, &consts[32], 16);
    memcpy(u.pivotB, &consts[36], 16);
    memcpy(u.screen, &consts[56], 64);
    u.light[0] = consts[40]; u.light[1] = consts[44]; u.light[2] = consts[48]; u.light[3] = consts[52];
    memcpy(u.color0, &consts[88], 16);
    memcpy(u.color1, &consts[92], 16);
    u.misc[0] = (float)(gGs.xyoffset[ctx] & 0xFFFF) / 16.0f;
    u.misc[1] = (float)((gGs.xyoffset[ctx] >> 32) & 0xFFFF) / 16.0f;
    u.misc[2] = ((gGs.zbuf[ctx] >> 24) & 15) == 0 ? 4294967295.0f : ((gGs.zbuf[ctx] >> 24) & 15) == 1 ? 16777215.0f : 65535.0f;
    if (depth_frac()) { u.misc[2] = -u.misc[2]; }
    u.misc[3] = (float)layer;
    u.light2[0] = consts[41]; u.light2[1] = consts[45]; u.light2[2] = consts[49]; u.light2[3] = consts[53];
    environment_uniform(&u);
    if (measureState) { gDrawVuUniformNs += SDL_GetTicksNS() - phaseStart; }
    if (measureState) { phaseStart = SDL_GetTicksNS(); }
    d.vu = 1;
    base = gsVuVertCount;
    if (strip) {
        /* The source is already a triangle strip. Keep its vertices once and let the GPU assemble triangles. */
        d.first = base;
        d.count = count;
    } else {
        d.first = gsVuIdxCount;
        out = d.first;
        if (layer == 4) { /* debris: a flagged vertex does not complete a triangle */
            for (i = 0; i + 2 < count; i++) {
                uint32_t flag;
                memcpy(&flag, &vertices[(i + 2) * 12 + 3], 4);
                if (flag & 0xFFFF) {
                    continue;
                }
                gsVuIdx[out++] = base + i;
                gsVuIdx[out++] = base + i + 1;
                gsVuIdx[out++] = base + i + 2;
            }
        } else {
            /* The indexed fallback preserves the original triangle-list path. */
            for (i = 0; i + 2 < count; i++) {
                gsVuIdx[out++] = base + i;
                gsVuIdx[out++] = base + i + 1;
                gsVuIdx[out++] = base + i + 2;
            }
        }
        gsVuIdxCount = out;
        d.count = out - d.first;
        if (d.count == 0) {
            return; /* a debris batch with every triangle flagged: no geometry or alpha snapshot to submit */
        }
    }
    if (measureState) { gDrawVuIndexNs += SDL_GetTicksNS() - phaseStart; phaseStart = SDL_GetTicksNS(); }
    date_snapshot(&d);
    gsTargets[d.target].draws++;
    gsTargets[d.target].gen = gGsPageGen[gsTargets[d.target].fbp & 511];
    u.target[1] = u.target[2] = u.target[3] = 0.0f; /* (was uninitialised: the merge compare below read it) */
    u.target[0] = lowres_now(d.target) ? (float)SCALE : 1.0f; /* (a work buffer at the PS2's resolution: target_lowres) */
    last = gsDrawCount ? &gsDraws[gsDrawCount - 1] : NULL;
    if (last != NULL && last->vu == 1 && same_state(last, &d)) {
        if (memcmp(&gsVuUni[last->uniform], &u, sizeof(u)) == 0) {
            if (strip) {
                gDrawVuStripMergeCandidates++;
                if (last->first + last->count == base) {
                    uint32_t bridge = (last->count & 1u) ? 4u : 3u;
                    if ((uint64_t)gsVuVertCount + bridge + count - 1u <= MAX_VU_VERTS &&
                        gs_vu_verts_reserve(gsVuVertCount + bridge + count - 1u)) {
                        float *dst = &gsVuVerts[gsVuVertCount * 12];
                        memcpy(dst, &gsVuVerts[(last->first + last->count - 1u) * 12], 48);
                        memcpy(dst + 12, vertices, 48);
                        memcpy(dst + 24, vertices, 48);
                        if (bridge == 4u) { memcpy(dst + 36, vertices, 48); }
                        memcpy(dst + bridge * 12, vertices + 12, (count - 1u) * 48);
                        gsVuVertCount += bridge + count - 1u;
                        last->count += bridge + count - 1u;
                        gDrawVuStateSame++;
                        if (measureState) { gDrawVuRecordNs += SDL_GetTicksNS() - phaseStart; }
                        return;
                    }
                }
            } else {
                gDrawVuStateSame++;
                last->count += d.count;
                memcpy(&gsVuVerts[gsVuVertCount * 12], vertices, count * 48);
                gsVuVertCount += count;
                if (measureState) { gDrawVuRecordNs += SDL_GetTicksNS() - phaseStart; }
                return;
            }
        } else {
            gDrawVuSameStateDifferentUniform++;
        }
    }
    memcpy(&gsVuVerts[gsVuVertCount * 12], vertices, count * 48);
    gsVuVertCount += count;
    d.uniform = (int)gsVuUniCount;
    gsVuUni[gsVuUniCount++] = u;
    gsDraws[gsDrawCount++] = d;
    if (measureState) { gDrawVuRecordNs += SDL_GetTicksNS() - phaseStart; }
    /* A script mod's rim light (bt3.look): after a fighter's shading layer, in the picture itself, the same triangles
       again (layer 6 of shaders/vu0.vert): light added along the edges of the silhouette, more on the side facing
       the light, nothing written to depth. */
    if (Mods_Look()->rim > 0 && layer == 1 && gsTargets[d.target].fbp == (uint32_t)gGsMainFbp &&
        gs_draws_reserve(gsDrawCount + 1u) && gs_vu_uni_reserve(gsVuUniCount + 1u)) {
        const ModsLook *lk = Mods_Look();
        GsDraw r = d;
        uint64_t alpha = gGs.alpha[ctx], prim = gGs.prim, zbuf = gGs.zbuf[ctx];
        gGs.alpha[ctx] = (alpha & ~0xFFull) | 0x48; /* Cs * As + Cd */
        gGs.prim = prim | (1ull << 6);              /* (blending on) */
        gGs.zbuf[ctx] = zbuf | (1ull << 32);        /* (depth not written) */
        r.pipeline = pipeline_get(ctx, strip ? 2 : 0, 1, 0);
        gGs.alpha[ctx] = alpha;
        gGs.prim = prim;
        gGs.zbuf[ctx] = zbuf;
        r.tex = gsWhite;
        r.mode[0] = 0; /* untextured: the colour the shader gives */
        r.mode[3] = 0; /* no alpha test */
        r.misc[1] = 0.0f;
        u.misc[3] = 6.0f;
        u.light2[0] = (float)(lk->rim_color >> 24 & 0xFF);
        u.light2[1] = (float)(lk->rim_color >> 16 & 0xFF);
        u.light2[2] = (float)(lk->rim_color >> 8 & 0xFF);
        u.light2[3] = lk->rim / 100.0f * 1.4f;
        r.uniform = (int)gsVuUniCount;
        gsVuUni[gsVuUniCount++] = u;
        gsDraws[gsDrawCount++] = r;
    }
}

/* The game uploaded pixels straight into a display buffer (a movie frame). Remembers the place in the frame's
   draw order; the pixels are taken from GS memory at the end of the frame (frame_end). */
/* The frame the game reads back for its cross-fade, kept on the card at the resolution it was drawn in: a target of
   its own (an address no frame buffer of the game has), which the cross-fade's draws then take as their texture
   (draw_state). Read back and uploaded again as the game does it, the old shot came out at the PS2's 512 x 448,
   blocky over the new one (seen by the user as pixelated outlines in an intro). 0 = not kept (the game's own
   way is used). */
#define SNAP_FBP 0x1FF
int GsGpu_Snapshot(uint32_t fbp) {
    int src = GsDraw_TargetGet(fbp, 0), dst;
    if (src < 0 || !gsTargets[src].cleared) {
        src = gGsMainFbp >= 0 ? GsDraw_TargetGet((uint32_t)gGsMainFbp, 0) : -1;
    }
    if (sBackend == NULL || sBackend->targetCopy == NULL || src < 0 || !gsTargets[src].cleared) {
        return 0;
    }
    dst = GsDraw_TargetGet(SNAP_FBP, 1);
    if (dst < 0 || dst == src) {
        return 0;
    }
    sBackend->targetCopy(src, dst);
    gsTargets[dst].cleared = 1;
    gsTargets[dst].stale = 0;
    gsTargets[dst].gen = gGsPageGen[SNAP_FBP & 511];
    return 1;
}

/* The picture of the frame buffer at `fbp` as the GS has it, 512 x 448 RGBA (the game reads the shown frame back
   for its cross-fade: Gs_StoreImage in gs_core.c). The buffer asked for, or else the frame's own. */
int GsGpu_ReadFrame(uint32_t fbp, uint8_t *rgba) {
    int t = GsDraw_TargetGet(fbp, 0);
    if (t < 0 || !gsTargets[t].cleared) {
        t = gGsMainFbp >= 0 ? GsDraw_TargetGet((uint32_t)gGsMainFbp, 0) : -1;
    }
    if (sBackend == NULL || sBackend->targetRead == NULL || t < 0 || !gsTargets[t].cleared) {
        return 0;
    }
    return sBackend->targetRead(t, rgba);
}

void GsGpu_FbUpload(int second) {
    if (GS_NO_PICTURE) { /* a frame that is only being re-run, or one that is skipped: nothing is drawn */
        return;
    }
    GsDraw d;

    if (!gs_draws_reserve(gsDrawCount + 1u)) return;
    memset(&d, 0, sizeof(d));
    d.native = 100 + (second != 0);
    d.target = GsDraw_TargetGet(second ? 0x70 : 0, 1);
    if (d.target >= 0) {
        gsDraws[gsDrawCount++] = d;
    }
}

/* A script mod's vivid colours, ambient shadows and energy light (bt3.look): native effect 6, a pass over the fight's
   picture before its HUD (shaders/grade.frag); only the back end of SDL's GPU API draws it (gs_gpu.c). */
static void grade_add(void) {
    const ModsLook *lk = Mods_Look();
    GsDraw g;
    float k = lk->vivid / 100.0f;
    int ls;

    if ((lk->vivid <= 0 && lk->ambient <= 0 && lk->energy_light <= 0) || sBackend != &sVulkanBackend ||
        sGradeFrame == gGsFrame || gGsMainFbp < 0 || !gs_draws_reserve(gsDrawCount + 1u)) {
        return;
    }
    memset(&g, 0, sizeof(g));
    g.native = 6;
    g.target = GsDraw_TargetGet((uint32_t)gGsMainFbp, 0);
    if (g.target < 0) {
        return;
    }
    g.misc[0] = 1.0f + 0.30f * k;            /* saturation */
    g.misc[1] = 0.35f * k;                   /* vibrance */
    g.misc[2] = 1.0f + 0.10f * k;            /* contrast */
    g.misc[3] = lk->vivid > 0 ? 1.0f : 0.0f; /* strength (0: the colours as they are) */
    {   /* the ambient shadows: strength, and the ring they look in (10 PS2 pixels, as wide at any shape) */
        static int debug = -1;
        int zpsm = (int)((gGs.zbuf[0] >> 24) & 15);
        if (debug < 0) { debug = getenv("BT3_AO_DEBUG") != NULL ? atoi(getenv("BT3_AO_DEBUG")) : 0; }
        g.orig[0] = lk->ambient / 100.0f * 0.85f;
        g.orig[1] = 10.0f / 512.0f * 1333.333f / (float)Port_PageAspectMilli();
        g.orig[2] = 10.0f / 448.0f;
        g.orig[3] = (float)debug;
        g.blendc = (zpsm == 0 ? 4294967295.0f : zpsm == 1 ? 16777215.0f : 65535.0f) / 65536.0f; /* (depth's maximum) */
    }
    g.rect[0] = -0.4f; g.rect[1] = -0.2f; g.rect[2] = 0.9f; /* the shadows' tint: toward blue-violet */
    g.rect[3] = (float)Port_PageAspectMilli() / 1000.0f * 448.0f / 512.0f; /* a GS pixel's width over its height */
    g.mode[0] = lk->vivid / 2;  /* the balance: half of the scene's colour cast out, with the vivid colours */
    g.mode[1] = lk->energy_light;
    ls = sLightSet++ % GS_LIGHT_SETS; /* the frame's lights, as a set of their own for the pass */
    gsGradeLightCount[ls] = sLightFrame == gGsFrame ? sLightCount : 0;
    memcpy(gsGradeLights[ls], sLights, sizeof(sLights));
    g.src = ls;
    sLightCount = 0;
    gsDraws[gsDrawCount++] = g;
    sGradeFrame = gGsFrame;
}

void GsGpu_Native(int effect) {
    if (GS_NO_PICTURE) { /* a frame that is only being re-run, or one that is skipped: nothing is drawn */
        return;
    }
    if (effect == 0x70) { /* the fight's HUD begins (src/battle/hud_0.c): the picture graded first, once a frame */
        grade_add();
        return;
    }
    if (effect >= 0x72 && effect <= 0x77) {
        int bit = 1 << ((effect - 0x72) >> 1);
        sHudScope = (effect & 1) == 0 ? sHudScope | bit : sHudScope & ~bit;
        return;
    }
    uint64_t sc = gGs.scissor[0];
    GsDraw d;

    /* 1 = outline. 2 (the see-through tint) is drawn by the generic table pass now (depth_clut), from the game's
       own table. */
    if (effect >= 0x22 && effect <= 0x2C) { /* widescreen menus: centre / fill / left / right; centre, left, right, bars too; page; top; edge */
        gsAnchor = effect - 0x22 + 9;
        sEdgeTop = 0;
        sFillWide = 0;
        sNudge = 0.0f;
        sNudgeY = 0.0f;
        return;
    }
    if (effect >= 0x15 && effect <= 0x18) {
        /* 5/6: extended life bar; 7: loading page; 8: an announcement and all its effect layers. */
        gsAnchor = effect - 0x10;
        return;
    }
    if (effect >= 0x10 && effect <= 0x14) {
        gsAnchor = effect == 0x13 ? 0 : effect == 0x14 ? 4 : effect - 0x0F; /* 1 left, 2 right, 3 centre, 4 by position */
        return;
    }
    if (effect == 0x20 || effect == 0x21) { /* the glow chain begins / ends (target_lowres) */
        sInGlowChain = effect == 0x20;
        return;
    }
    if (effect == 0x2F) { /* widescreen menus: a split page (gs_marker.c, PORT_MENU_SPLIT) */
        gsAnchor = 21;
        return;
    }
    if (effect == 0x34) { /* widescreen menus: LEFT_ALL moved up (gs_marker.c, PORT_MENU_LEFT_UP) */
        gsAnchor = 14;
        sNudge = 0.0f;
        sNudgeY = -24.0f; /* (Sim Dragon: the health bar level with the Z points counter's digits) */
        return;
    }
    if (effect == 0x33) { /* widescreen menus: CENTER_ALL moved 18 to the right (gs_marker.c, PORT_MENU_CENTER_NUDGE) */
        gsAnchor = 13;
        sNudge = 18.0f;
        sNudgeY = 0.0f;
        return;
    }
    if (effect == 0x32) { /* widescreen menus: in this part too, a piece as wide as the 4:3 screen fills (gs_marker.c) */
        sFillWide = 1;
        return;
    }
    if (effect == 0x30 || effect == 0x31) { /* widescreen menus: PORT_MENU_PAGE_EDGE, the lower part of the page in the
                                                middle (0x30) / the page's list window against the right edge (0x31) */
        gsAnchor = 18;
        sEdgeTop = effect == 0x30 ? 1 : 2;
        return;
    }
    if (effect == 0x2D || effect == 0x2E) {
        sMenuFree = effect == 0x2D;
        return;
    }
    if (effect != 1 || (gsFxOff & 1) || !gs_draws_reserve(gsDrawCount + 1u)) {
        return;
    }
    gsNative++;
    memset(&d, 0, sizeof(d));
    d.native = effect;
    d.target = GsDraw_TargetGet((uint32_t)(gGs.frame[0] & 0x1FF), 0);
    if (d.target < 0) {
        return;
    }
    d.scissor[0] = (int)floorf((float)(sc & 0x7FF) * SCALE);
    d.scissor[1] = (int)floorf((float)((sc >> 32) & 0x7FF) * SCALE);
    d.scissor[2] = (int)ceilf((float)(((sc >> 16) & 0x7FF) + 1) * SCALE) - d.scissor[0];
    d.scissor[3] = (int)ceilf((float)(((sc >> 48) & 0x7FF) + 1) * SCALE) - d.scissor[1];
    gsDraws[gsDrawCount++] = d;
}

/* A new resolution multiplier: every render target is dropped and made again at the new size when the game next
   draws to it. Buffers that carry something over from the previous frame start empty for one frame. */
static void scale_apply(void) {
    if (gsPendingScale == 0 || gsPendingScale == gsScale) {
        gsPendingScale = 0;
        return;
    }
    gsScale = gsPendingScale; /* the back end's attachments and copies are rebuilt to this size */
    gsPendingScale = 0;
    sBackend->scaleChanged();
    gsTargetCount = 0;
    fprintf(stderr, "bt3: internal resolution %.2fx (%d x %d)\n", SCALE, (int)(512 * SCALE), (int)(448 * SCALE));
}

/* The list of menu labels is made in a thread at start when it is not there (menu_labels.c, menu_text.c). What it
   made is taken into use here, between two frames: the settings window and the texture cache see the fonts for the
   menus appear at no other moment. Not under an online session: it waits until that is over. */
static void menu_labels_apply(void) {
    extern int Port_NetSession(void); /* net.c */
    if (!Port_NetSession()) {
        MenuText_Poll();
    }
}

/* ------------------------------------------------------------------------------------------- the one window */
/* Created (with SDL's video subsystem) before the device / the GL context, so both back ends show the same window.
   On Android the window is the whole display (GameActivity hides the system bars); what stays the user's choice
   is the aspect ratio of the picture inside it. `opengl` requests a window a GL context can be made current on. */
SDL_Window *GsDraw_WindowCreate(int opengl) {
    extern int Port_AspectMilli(void);
    float want = (float)Port_AspectMilli() / 1000.0f;
    SDL_PropertiesID props;

    if (!SDL_Init(SDL_INIT_VIDEO)) {
        fprintf(stderr, "bt3: SDL_Init: %s\n", SDL_GetError());
        return NULL;
    }
    props = SDL_CreateProperties();
    sDisplaySetting = 0; /* one display: the phone's */
    sFullscreen = 1;
    sWantAspect = want;
    SDL_SetStringProperty(props, SDL_PROP_WINDOW_CREATE_TITLE_STRING, "Tenkaichi3Decomp");
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, 1280);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, 720); /* (ignored: fullscreen takes the display's size) */
    SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_RESIZABLE_BOOLEAN, true);
    if (opengl) {
        SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_OPENGL_BOOLEAN, true);
    }
    SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_FULLSCREEN_BOOLEAN, true);
    sWindow = SDL_CreateWindowWithProperties(props);
    SDL_DestroyProperties(props);
    fprintf(stderr, "bt3: internal resolution %.2fx (%d x %d)\n", SCALE, (int)(512 * SCALE), (int)(448 * SCALE));
    return sWindow;
}

SDL_Window *GsDraw_Window(void) { return sWindow; }

void GsDraw_WindowDestroy(void) {
    if (sWindow != NULL) {
        SDL_DestroyWindow(sWindow);
        sWindow = NULL;
    }
    sFullscreen = 0;
}

void GsDraw_WindowShape(void) {
    float want = (float)Port_AspectMilli() / 1000.0f;
    sWantAspect = want;
    /* (the window is always the whole display on Android: only the picture's shape inside it changes) */
}

/* ------------------------------------------------------------------------------------------- the settings window
   F1 opens it (ui.cpp, Dear ImGui). What the user changes there reaches the renderer through these two: the
   scale, the effects switched off and the glow are shared state; the shape, the full screen and the display
   are the window's. */
/* For the game's code: whether an effect of the settings window is switched off (the bits of fx_off). Asked by the
   one effect that is left out where the game draws it and not here: the blur while the view turns (32,
   src/sys/gfxm_a.c StgPanBlur_Draw), which is several passes through work buffers. */
int Port_FxOff(int bit) {
    return (gsFxOff & (unsigned)bit) != 0;
}

void GsGpu_GetSettings(PortVideo *v) {
    v->scale = gsPendingScale ? gsPendingScale : gsScale;
    v->aspectMilli = Port_AspectMilli();
    v->fullscreen = sFullscreen;
    v->fxOff = (int)gsFxOff;
    v->glow = gsGlowPercent;
    v->glare = gsGlarePercent;
    v->sharpBlur = gsSharpBlur;
    v->music = gPortMusicPercent;
    v->effects = gPortSePercent;
    v->voices = gPortVoicePercent;
    v->stage = gPortStagePercent;
    v->display = sDisplaySetting;
    v->texPack = sTexPackOn;
    v->texPackCount = TexPack_Count();
    v->menuFont = MenuText_GetFont();
    v->battleFont = MenuText_GetBattleFont();
    v->textFont = MenuText_GetSharedFont();
    v->smooth2d = sSmooth2d;
    v->vsync = Port_Setting("vsync", 0) != 0;
    v->frameSkip = GsDraw_FrameSkip();
    v->hudLayout = sHudLayout;
}

/* Applies what differs from the current state, all of it at once, and keeps it for the next run. */
void GsGpu_SetSettings(const PortVideo *v) {
    PortVideo now;
    GsGpu_GetSettings(&now);
    if (v->scale != now.scale) {
        gsPendingScale = v->scale < 1 ? 1 : v->scale > 32 ? 32 : v->scale; /* quarter steps through 4x, then original 5x..8x */
    }
    if (v->aspectMilli != now.aspectMilli) {
        Port_SetAspectMilli(v->aspectMilli);
        GsDraw_WindowShape();
    }
    gsFxOff = (unsigned)v->fxOff & 255;
    gsGlowPercent = v->glow;
    gsGlarePercent = v->glare;
    gsSharpBlur = v->sharpBlur;
    if (v->music != now.music || v->effects != now.effects || v->voices != now.voices || v->stage != now.stage) { /* (the streams that are playing follow at once) */
        gPortMusicPercent = v->music;
        gPortSePercent = v->effects;
        gPortVoicePercent = v->voices;
        gPortStagePercent = v->stage;
        Port_AudioRefresh();
    }
    if (v->hudLayout != now.hudLayout) {
        sHudLayout = v->hudLayout < 0 || v->hudLayout > 2 ? 0 : v->hudLayout;
    }
    if (v->frameSkip != now.frameSkip) {
        GsDraw_FrameSkipSet(v->frameSkip);
    }
    if (v->vsync != now.vsync) { /* (whichever back end draws) */
        GsGpu_Vsync(v->vsync);
        GsGl_Vsync(v->vsync);
        Port_SettingSave("vsync", v->vsync);
    }
    sDisplaySetting = v->display;
    sTexPackOn = v->texPack != 0;
    MenuText_SetFont(v->menuFont);
    MenuText_SetBattleFont(v->battleFont);
    MenuText_SetSharedFont(v->textFont);
    Port_SettingSave("battle_font_id", MenuText_BattleFontIdToSave());
    Port_SettingSave("text_font_id", MenuText_FontId(MenuText_GetSharedFont()));
    Port_SettingSave("menu_font_id", MenuText_FontIdToSave());
    sSmooth2d = v->smooth2d != 0;
    Port_SettingSave("smooth_2d", sSmooth2d);
    Port_SettingSave("texture_pack", sTexPackOn);
    Port_SettingSave("scale_q", gsPendingScale ? gsPendingScale : gsScale);
    Port_SettingSave("scale", (gsPendingScale ? gsPendingScale : gsScale) / 4);
    Port_SettingSave("aspect_milli", Port_AspectMilli());
    Port_SettingSave("fullscreen", sFullscreen);
    Port_SettingSave("fx_off", (int)gsFxOff);
    Port_SettingSave("glow", gsGlowPercent);
    Port_SettingSave("glare", gsGlarePercent);
    Port_SettingSave("sharp_blur", gsSharpBlur);
    Port_SettingSave("music", gPortMusicPercent);
    Port_SettingSave("effects", gPortSePercent);
    Port_SettingSave("voices", gPortVoicePercent);
    Port_SettingSave("hud_layout", sHudLayout);
    Port_SettingSave("stage_sounds", gPortStagePercent);
    Port_SettingSave("display", sDisplaySetting);
    Port_SettingsWrite();
}

static void gs_interp_stores_destroy(void);

static void gs_gpu_recording_stores_destroy(void) {
    free(gsVerts); gsVerts = NULL; sGsVertsCapacity = 0;
    free(gsVuVerts); gsVuVerts = NULL; sGsVuVertsCapacity = 0;
    free(gsVuIdx); gsVuIdx = NULL; sGsVuIdxCapacity = 0;
    /* gsVuUni may temporarily point at the interpolation blend buffer.
       The original allocation is owned exclusively by sGsVuUniStore. */
    free(sGsVuUniStore != NULL ? sGsVuUniStore : gsVuUni);
    sGsVuUniStore = NULL;
    gsVuUni = NULL; sGsVuUniCapacity = 0;
    free(gsDraws); gsDraws = NULL; sGsDrawsCapacity = 0;
    sInterpUniformCapacity = 0;
    gsVertCount = gsVuVertCount = gsVuIdxCount = gsVuUniCount = gsDrawCount = 0;
    gsWhite = 0;
}

int GsGpu_Init(void) {
    const char *api = getenv("BT3_GPU_API");
    GsBackend *sb;
    int usedFallback = 0;

    if (getenv("BT3_SCALE_Q") != NULL) {
        gsScale = atoi(getenv("BT3_SCALE_Q"));
    } else if (getenv("BT3_SCALE") != NULL) {
        gsScale = atoi(getenv("BT3_SCALE")) * 4; /* legacy whole-number override */
    } else {
        int savedQuarterScale = Port_Setting("scale_q", 0);
        gsScale = savedQuarterScale != 0 ? savedQuarterScale : Port_Setting("scale", 1) * 4;
    }
    gsScale = gsScale < 1 ? 1 : gsScale > 32 ? 32 : gsScale;
    gsPendingScale = 0;
    if (!gs_verts_reserve(GS_VERTS_INITIAL) ||
        !gs_vu_verts_reserve(GS_VU_VERTS_INITIAL) ||
        !gs_vu_idx_reserve(GS_VU_IDX_INITIAL) ||
        !gs_vu_uni_reserve(GS_VU_UNIFORMS_INITIAL) ||
        !gs_draws_reserve(GS_DRAWS_INITIAL)) {
        gs_gpu_recording_stores_destroy();
        return 0; /* Do not start either backend with an incomplete frame-recording store. */
    }
    sGsVuUniStore = gsVuUni;
    /* BT3_GPU_API=vulkan|gl|auto picks the back end. Both are complete renderers of the same list, so a
       picture from either should be the same (see the frame-by-frame compare in the port's docs). */
    if (api == NULL || strcmp(api, "auto") == 0) {
        /* Automatic (the default) prefers Vulkan, then falls back to OpenGL if this device cannot start it.
           Explicit settings still choose their requested renderer first and retain the same fallback. */
        int choice = Port_Setting("gpu_api", 2);
        sb = choice == 1 ? &sGlBackend : &sVulkanBackend;
        api = NULL;
    } else if (strcmp(api, "vk") == 0 || strcmp(api, "vulkan") == 0) {
        sb = &sVulkanBackend;
    } else if (strcmp(api, "gl") == 0 || strcmp(api, "opengl") == 0) {
        sb = &sGlBackend;
    } else {
        fprintf(stderr, "bt3: unknown BT3_GPU_API=%s (try vulkan, gl or auto)\n", api);
        gs_gpu_recording_stores_destroy();
        return 0;
    }
    sBackend = sb;
    if (!sb->init()) {
        /* Roll back partial backend state before another renderer tries to create the shared window. */
        GsBackend *other = sb == &sVulkanBackend ? &sGlBackend : &sVulkanBackend;
        sb->destroy();
        sBackend = NULL;
        fprintf(stderr, "bt3: the %s renderer could not start; trying %s\n", sb == &sVulkanBackend ? "Vulkan" : "OpenGL",
                other == &sVulkanBackend ? "Vulkan" : "OpenGL");
        sb = other;
        sBackend = sb;
        usedFallback = 1;
        if (!sb->init()) {
            sb->destroy();
            sBackend = NULL;
            gs_gpu_recording_stores_destroy();
            return 0;
        }
    }
    fprintf(stderr, "bt3: renderer backend selected: %s; result=%s\n",
            strcmp(sb->name, "opengl") == 0 ? "OpenGL" : strcmp(sb->name, "vulkan") == 0 ? "Vulkan" : sb->name,
            usedFallback ? "fallback after requested backend failed" : "requested/default backend");
    gsWhite = sb->whiteTex();
    gsFxOff = (unsigned)(Port_Setting("fx_off", 0)) & 255;
    /* Launcher reduction presets progressively disable optional renderer filter categories.
       This is not a global particle-emitter throttle. */
    if (getenv("BT3_FX_OFF") == NULL) {
        int reduction = Port_Setting("fx_reduction", 100);
        if (reduction < 0) reduction = 0;
        if (reduction > 100) reduction = 100;
        if (reduction <= 0) gsFxOff |= 0x7F;
        else if (reduction <= 25) gsFxOff |= 0x7C;
        else if (reduction <= 50) gsFxOff |= 0x38;
        else if (reduction <= 75) gsFxOff |= 0x10;
    }
    gsGlowPercent = Port_Setting("glow", GLOW_DEFAULT);
    /* (one strength for both until 2026-10-21: a saved "glow" is the glare's too until it has its own) */
    gsGlarePercent = Port_Setting("glare", gsGlowPercent);
    gsSharpBlur = (Port_Setting("sharp_blur", 1)) != 0;
    MenuText_SetFontId(Port_Setting("menu_font_id", 0));
    MenuText_SetBattleFontId(Port_Setting("battle_font_id", 0));
    MenuText_SetSharedFontId(Port_Setting("text_font_id", 0));
    sTexPackOn = Port_Setting("texture_pack", 1) != 0;
    sSmooth2d = Port_Setting("smooth_2d", 1) != 0;
    gPortMusicPercent = Port_Setting("music", 100);
    gPortSePercent = Port_Setting("effects", 100);

    sHudLayout = Port_Setting("hud_layout", 0);
    sHudLayout = sHudLayout < 0 || sHudLayout > 2 ? 0 : sHudLayout;
    gPortVoicePercent = Port_Setting("voices", gPortSePercent); /* (one slider before 0.1.30: what it was set to) */
    gPortStagePercent = Port_Setting("stage_sounds", gPortSePercent);
    /* Apply the phone budget before the first replacement texture can be decoded. */
    gs_texpack_apply_device_budget();
    TexPack_Init();
    return 1;
}

/* Idempotent backend shutdown. The caller must already be on the thread that owns
   the SDL GPU device or current OpenGL context (gs_core.c enforces this). */
void GsGpu_Quit(void) {
    GsBackend *backend = sBackend;
    if (backend != NULL) {
        sBackend = NULL;
        backend->destroy();
    }
    /* The backend is idle and gone: borrowed pack pixels are no longer in flight. */
    pack_pins_release();
    free(sPackPins);
    sPackPins = NULL;
    sPackPinCount = sPackPinCap = 0;
    if (backend != NULL) {
        TexPack_TrimUnpinned();
    }
    gs_interp_stores_destroy();

    /* GPU handles are invalid after backend destruction. Clear every CPU-side
       lookup table so no stale handle or borrowed pack id survives shutdown. */
    memset(sTex, 0, sizeof(sTex));
    memset(sTexBucket, 0, sizeof(sTexBucket));
    gsTexCount = 0;
    sLast = NULL;
    for (int i = 0; i < MAX_CLUTS; i++) {
        free(sClutPx[i]);
        sClutPx[i] = NULL;
    }
    memset(sCluts, 0, sizeof(sCluts));
    memset(sTboTex, 0, sizeof(sTboTex));
    memset(sTboMissing, 0, sizeof(sTboMissing));
    memset(sLangTex, 0, sizeof(sLangTex));
    memset(sLangMissing, 0, sizeof(sLangMissing));
    memset(sLastPageGen, 0, sizeof(sLastPageGen));
    sLastPageHash = sLastPageBase = sLastPageCount = 0;
    sLastPageValid = 0;
    sTexAvg[0] = sTexAvg[1] = sTexAvg[2] = 1.0f;
    sEnvRippleTexture = 0;
    sEnvRippleBackend = NULL;

    gs_gpu_recording_stores_destroy();
}

/* ---------------------------------------------------------------------------------- in-between pictures
 * The game computes 30 pictures a second (every loop waits for two vertical blanks). With BT3_INTERP=1 (setting
 * "interp") the renderer shows one more between each two: when the game has finished picture n, the list of n is
 * first replayed with the vertex programs' matrices (bones, pivots, the screen matrix: Vu0Uniform) half way from
 * those of n - 1, and the real n follows one vertical blank later (GsGpu_InterpFlush, from Port_VBlank). The
 * game itself is untouched: same simulation, same inputs, same online play. The cost is that picture n is seen
 * one vertical blank (16.7 ms) later than without.
 *
 * PROTOTYPE. Blended: what the vertex programs draw (fighters, stage, shadows, debris). Not blended: what the
 * game transforms itself (effects, HUD, 2D), which stays that of picture n. A draw of n is paired with the draw
 * of n - 1 at the same place in the list if it is the same kind of draw (signature below); a pair whose model
 * would jump far on screen (a camera cut, a teleport) is not blended, and when most are like that no in-between
 * picture is shown at all. */
int gsInterp = -1;
static uint32_t *sInterpBlkView, *sInterpPrevBlkView; /* the view each block is drawn in (a number made of its draws' scissor rectangle) */
static float (*sInterpPrevRep)[3];
static uint8_t *sInterpFollow; /* the block is scenery that goes with the camera (the far backdrop) */
static double sInterpCamNow[3], sInterpCamWas[3]; /* where the camera stands, this picture and the previous one */
static double sInterpSceneWas[16];                /* the scenery's screen matrix of the previous picture */
static int sInterpHaveCam;
static uint16_t *sInterpKind, *sInterpPrevKind; /* which vertex program and layer each block is drawn with */
static uint16_t sInterpBucket2[4096], *sInterpChain2, *sInterpChain;
static uint8_t *sInterpUsed;
static int16_t *sInterpPair;
static float sInterpCamMove; /* GS pixels the camera alone moved the scenery in view this tick (the middle value) */
static float (*sInterpRep)[3]; /* the first vertex of each block's mesh (model space) */
/* The camera's change of this picture (interp_build): previous clip position = sInterpD * this clip position, for
   anything that stands still in the world; and the numbers that turn GS pixels into that clip space. */
static float sInterpD[16], sInterpOffX, sInterpOffY, sInterpZMax;
static int sInterpHaveD;
static Vu0Uniform *sInterpPrev, *sInterpBlend;
static uint32_t *sInterpPrevSig, *sInterpSig;
static uint32_t sInterpPrevCount;
/* The two pictures and their signatures only need room for the larger of
   the current and previous uniform lists. Grow them together so their
   capacities cannot diverge; keep the previous picture if allocation fails. */
static int interp_uniform_reserve(uint32_t count) {
    Vu0Uniform *prev, *blend;
    uint32_t *prevSig, *sig;
    size_t uniforms, signatures;

    if (count == 0) {
        count = 1;
    }
    if (count <= sInterpUniformCapacity) {
        return 1;
    }
    uniforms = (size_t)count * sizeof(Vu0Uniform);
    signatures = (size_t)count * sizeof(uint32_t);
    prev = (Vu0Uniform *)malloc(uniforms);
    blend = (Vu0Uniform *)malloc(uniforms);
    prevSig = (uint32_t *)malloc(signatures);
    sig = (uint32_t *)malloc(signatures);
    if (prev == NULL || blend == NULL || prevSig == NULL || sig == NULL) {
        free(prev);
        free(blend);
        free(prevSig);
        free(sig);
        return 0;
    }
    if (sInterpPrevCount != 0 && sInterpPrev != NULL && sInterpPrevSig != NULL) {
        memcpy(prev, sInterpPrev, (size_t)sInterpPrevCount * sizeof(Vu0Uniform));
        memcpy(prevSig, sInterpPrevSig, (size_t)sInterpPrevCount * sizeof(uint32_t));
    }
    free(sInterpPrev);
    free(sInterpBlend);
    free(sInterpPrevSig);
    free(sInterpSig);
    sInterpPrev = prev;
    sInterpBlend = blend;
    sInterpPrevSig = prevSig;
    sInterpSig = sig;
    sInterpUniformCapacity = count;
    return 1;
}

static uint32_t sInterpAuxCapacity;

/* Per-uniform interpolation metadata follows the live scene size. The previous-picture
   metadata is copied before replacing the old storage; current-picture scratch is rebuilt. */
static int interp_aux_reserve(uint32_t count) {
    uint32_t *blkView, *prevBlkView;
    float (*prevRep)[3], (*rep)[3];
    uint8_t *follow, *used;
    uint16_t *kind, *prevKind, *chain, *chain2;
    int16_t *pair;
    size_t u32bytes, repbytes, u16bytes, i16bytes;

    if (count == 0) {
        count = 1;
    }
    if (count <= sInterpAuxCapacity) {
        return 1;
    }
    u32bytes = (size_t)count * sizeof(uint32_t);
    repbytes = (size_t)count * sizeof(float[3]);
    u16bytes = (size_t)count * sizeof(uint16_t);
    i16bytes = (size_t)count * sizeof(int16_t);
    blkView = (uint32_t *)malloc(u32bytes);
    prevBlkView = (uint32_t *)malloc(u32bytes);
    prevRep = (float (*)[3])malloc(repbytes);
    rep = (float (*)[3])malloc(repbytes);
    follow = (uint8_t *)malloc((size_t)count);
    used = (uint8_t *)malloc((size_t)count);
    kind = (uint16_t *)malloc(u16bytes);
    prevKind = (uint16_t *)malloc(u16bytes);
    chain = (uint16_t *)malloc(u16bytes);
    chain2 = (uint16_t *)malloc(u16bytes);
    pair = (int16_t *)malloc(i16bytes);
    if (blkView == NULL || prevBlkView == NULL || prevRep == NULL || rep == NULL ||
        follow == NULL || used == NULL || kind == NULL || prevKind == NULL ||
        chain == NULL || chain2 == NULL || pair == NULL) {
        free(blkView); free(prevBlkView); free(prevRep); free(rep);
        free(follow); free(used); free(kind); free(prevKind);
        free(chain); free(chain2); free(pair);
        return 0;
    }
    if (sInterpPrevCount != 0 && sInterpPrevCount <= sInterpAuxCapacity &&
        sInterpPrevBlkView != NULL && sInterpPrevRep != NULL && sInterpPrevKind != NULL) {
        memcpy(prevBlkView, sInterpPrevBlkView, (size_t)sInterpPrevCount * sizeof(uint32_t));
        memcpy(prevRep, sInterpPrevRep, (size_t)sInterpPrevCount * sizeof(float[3]));
        memcpy(prevKind, sInterpPrevKind, (size_t)sInterpPrevCount * sizeof(uint16_t));
    }
    free(sInterpBlkView); free(sInterpPrevBlkView);
    free(sInterpPrevRep); free(sInterpRep); free(sInterpFollow);
    free(sInterpKind); free(sInterpPrevKind);
    free(sInterpChain); free(sInterpChain2); free(sInterpUsed); free(sInterpPair);
    sInterpBlkView = blkView; sInterpPrevBlkView = prevBlkView;
    sInterpPrevRep = prevRep; sInterpRep = rep; sInterpFollow = follow;
    sInterpKind = kind; sInterpPrevKind = prevKind;
    sInterpChain = chain; sInterpChain2 = chain2;
    sInterpUsed = used; sInterpPair = pair;
    sInterpAuxCapacity = count;
    return 1;
}


/* Shrink the interpolation metadata as a transaction: all arrays in each group
   share one capacity, and the previous-picture snapshot must survive the trim. */
static void interp_uniform_trim(void) {
    uint32_t capacity = sInterpPrevCount != 0 ? sInterpPrevCount : 1u;
    Vu0Uniform *prev, *blend;
    uint32_t *prevSig, *sig;
    size_t uniformBytes, signatureBytes;

    if (capacity >= sInterpUniformCapacity) return;
    if (sInterpPrevCount > sInterpUniformCapacity ||
        (sInterpPrevCount != 0 && (sInterpPrev == NULL || sInterpPrevSig == NULL))) return;
    uniformBytes = (size_t)capacity * sizeof(Vu0Uniform);
    signatureBytes = (size_t)capacity * sizeof(uint32_t);
    prev = (Vu0Uniform *)malloc(uniformBytes);
    blend = (Vu0Uniform *)malloc(uniformBytes);
    prevSig = (uint32_t *)malloc(signatureBytes);
    sig = (uint32_t *)malloc(signatureBytes);
    if (prev == NULL || blend == NULL || prevSig == NULL || sig == NULL) {
        free(prev); free(blend); free(prevSig); free(sig);
        return;
    }
    if (sInterpPrevCount != 0) {
        memcpy(prev, sInterpPrev, (size_t)sInterpPrevCount * sizeof(Vu0Uniform));
        memcpy(prevSig, sInterpPrevSig, (size_t)sInterpPrevCount * sizeof(uint32_t));
    }
    free(sInterpPrev); free(sInterpBlend); free(sInterpPrevSig); free(sInterpSig);
    sInterpPrev = prev; sInterpBlend = blend;
    sInterpPrevSig = prevSig; sInterpSig = sig;
    sInterpUniformCapacity = capacity;
}

static void interp_aux_trim(void) {
    uint32_t capacity = sInterpPrevCount != 0 ? sInterpPrevCount : 1u;
    uint32_t *blkView, *prevBlkView;
    float (*prevRep)[3], (*rep)[3];
    uint8_t *follow, *used;
    uint16_t *kind, *prevKind, *chain, *chain2;
    int16_t *pair;
    size_t u32bytes, repbytes, u16bytes, i16bytes;

    if (capacity >= sInterpAuxCapacity) return;
    if (sInterpPrevCount > sInterpAuxCapacity ||
        (sInterpPrevCount != 0 &&
         (sInterpPrevBlkView == NULL || sInterpPrevRep == NULL || sInterpPrevKind == NULL))) return;
    u32bytes = (size_t)capacity * sizeof(uint32_t);
    repbytes = (size_t)capacity * sizeof(float[3]);
    u16bytes = (size_t)capacity * sizeof(uint16_t);
    i16bytes = (size_t)capacity * sizeof(int16_t);
    blkView = (uint32_t *)malloc(u32bytes);
    prevBlkView = (uint32_t *)malloc(u32bytes);
    prevRep = (float (*)[3])malloc(repbytes);
    rep = (float (*)[3])malloc(repbytes);
    follow = (uint8_t *)malloc((size_t)capacity);
    used = (uint8_t *)malloc((size_t)capacity);
    kind = (uint16_t *)malloc(u16bytes);
    prevKind = (uint16_t *)malloc(u16bytes);
    chain = (uint16_t *)malloc(u16bytes);
    chain2 = (uint16_t *)malloc(u16bytes);
    pair = (int16_t *)malloc(i16bytes);
    if (blkView == NULL || prevBlkView == NULL || prevRep == NULL || rep == NULL ||
        follow == NULL || used == NULL || kind == NULL || prevKind == NULL ||
        chain == NULL || chain2 == NULL || pair == NULL) {
        free(blkView); free(prevBlkView); free(prevRep); free(rep);
        free(follow); free(used); free(kind); free(prevKind);
        free(chain); free(chain2); free(pair);
        return;
    }
    if (sInterpPrevCount != 0) {
        memcpy(prevBlkView, sInterpPrevBlkView, (size_t)sInterpPrevCount * sizeof(uint32_t));
        memcpy(prevRep, sInterpPrevRep, (size_t)sInterpPrevCount * sizeof(float[3]));
        memcpy(prevKind, sInterpPrevKind, (size_t)sInterpPrevCount * sizeof(uint16_t));
    }
    free(sInterpBlkView); free(sInterpPrevBlkView);
    free(sInterpPrevRep); free(sInterpRep); free(sInterpFollow);
    free(sInterpKind); free(sInterpPrevKind);
    free(sInterpChain); free(sInterpChain2); free(sInterpUsed); free(sInterpPair);
    sInterpBlkView = blkView; sInterpPrevBlkView = prevBlkView;
    sInterpPrevRep = prevRep; sInterpRep = rep; sInterpFollow = follow;
    sInterpKind = kind; sInterpPrevKind = prevKind;
    sInterpChain = chain; sInterpChain2 = chain2;
    sInterpUsed = used; sInterpPair = pair;
    sInterpAuxCapacity = capacity;
}

static int sInterpNext;  /* the tick's next picture still to be shown (2..sInterpSteps), 0 = none */
static int sInterpRepeat; /* the tick could not be blended (a camera cut): its pictures are its own, shown again */
static int sInterpSteps = 2;
static unsigned sInterpLastBlank;
static uint64_t sInterpTickNs = 33366700ull; /* how long the tick being shown lasts */
static unsigned gInterpTicks;
static uint64_t sInterpBlendShown, sInterpBlendTook; /* when the in-between picture was handed to the screen; how long replaying its list took */
static struct { uint32_t verts, vuVerts, vuIdx, vuUni, draws; int anchor; unsigned skipped, native; unsigned tdraws[MAX_TARGETS]; } sInterpSaved;
unsigned gInterpShown, gInterpSkipped; /* in-between pictures shown / left out since the start */
static unsigned gInterpCuts, gInterpStatic, gInterpNotMutual;
static unsigned gInterpFollowed, gInterpThrough; /* ticks left without in-between pictures because the camera's way crossed the scenery */
static unsigned gInterpPaired, gInterpUnpaired, gInterpCamera; /* blocks blended / without a partner / of those, moved by the camera's change (BT3_INTERP_LOG) */

#define INTERP_SCISSOR_ID(d) ((((uint32_t)(d)->scissor[0] * 73856093u) ^ ((uint32_t)(d)->scissor[1] * 19349663u) ^ ((uint32_t)(d)->scissor[2] * 83492791u) ^ ((uint32_t)(d)->scissor[3] * 2971215073u)) | 1u)
/* What a uniform block draws, as a number that is the same in the next picture: the kind of each of its draws and
   the first vertices of each (they are in model space: the same mesh has the same numbers every frame, wherever it
   stands in the list; the stage's pieces come and go with what the camera sees, so the place in the list is no
   identity). */
static void interp_signatures(uint32_t *sig) {
    uint32_t n, k, j;

    memset(sig, 0, gsVuUniCount * sizeof(uint32_t));
    memset(sInterpBlkView, 0, gsVuUniCount * sizeof(uint32_t));
    memset(sInterpKind, 0, gsVuUniCount * sizeof(uint16_t));
    memset(sInterpRep, 0, gsVuUniCount * sizeof(sInterpRep[0]));
    for (n = 0; n < gsDrawCount; n++) {
        const GsDraw *d = &gsDraws[n];
        if (d->vu != 0 && d->uniform >= 0 && (uint32_t)d->uniform < gsVuUniCount) {
            uint32_t h = d->count * 2654435761u ^ (uint32_t)d->vu << 28; /* (not its texture or pipeline: a layer's texture can change every frame) */
            if (sig[d->uniform] == 0 && d->count != 0 && d->first < gsVuIdxCount && gsVuIdx[d->first] < gsVuVertCount) {
                memcpy(sInterpRep[d->uniform], &gsVuVerts[gsVuIdx[d->first] * 12], 3 * sizeof(float)); /* a point of the mesh */
            }
            for (k = 0; k < 4 && k < d->count; k++) {
                uint32_t v = d->first + k < gsVuIdxCount ? gsVuIdx[d->first + k] : gsVuVertCount;
                if (v < gsVuVertCount) {
                    const uint32_t *w = (const uint32_t *)&gsVuVerts[v * 12];
                    for (j = 0; j < 12; j++) {
                        h = (h ^ w[j]) * 16777619u;
                    }
                }
            }
            sig[d->uniform] = (sig[d->uniform] * 31u + h) | 1u;
            sInterpKind[d->uniform] = (uint16_t)(d->vu * 64 + ((int)gsVuUni[d->uniform].misc[3] & 63));
            sInterpBlkView[d->uniform] = INTERP_SCISSOR_ID(d);
            if (d->vu == 3) {
                /* The ground under a fighter that carries its shadow (vertex program 6): its vertices are the piece
                   of ground the fighter stands over, new numbers every picture, so the vertices are no identity.
                   All of them count as the same kind; which fighter's it is, the nearest matrices decide. */
                sig[d->uniform] = 0x53484457u;
            }
        }
    }
}

/* Where the model's pivot lands on the GS screen (pixels), 0 if behind the eye. */
static int interp_screen_pos(const Vu0Uniform *u, float *x, float *y) {
    float p[4], s[4];
    int i;

    for (i = 0; i < 4; i++) { /* boneA * (0 - pivotA, 1) */
        p[i] = -(u->boneA[i] * u->pivotA[0] + u->boneA[4 + i] * u->pivotA[1] + u->boneA[8 + i] * u->pivotA[2]) + u->boneA[12 + i];
    }
    for (i = 0; i < 4; i++) {
        s[i] = u->screen[i] * p[0] + u->screen[4 + i] * p[1] + u->screen[8 + i] * p[2] + u->screen[12 + i];
    }
    if (!(s[3] > 0.0001f) && !(s[3] < -0.0001f)) {
        return 0;
    }
    *x = s[0] / s[3];
    *y = s[1] / s[3];
    return s[3] > 0.0f ? 1 : -1;
}

/* The camera's change, the part for the picture being built, applied to a screen matrix: in double precision. */
static void interp_camera_screen(const float *screen, float *o);

/* 4x4 matrices as the uniform block has them (columns). */
static void interp_mul(const float *a, const float *b, float *o) {
    int c, r;

    for (c = 0; c < 4; c++) {
        for (r = 0; r < 4; r++) {
            o[c * 4 + r] = a[r] * b[c * 4] + a[4 + r] * b[c * 4 + 1] + a[8 + r] * b[c * 4 + 2] + a[12 + r] * b[c * 4 + 3];
        }
    }
}

static int interp_inverse(const float *m, float *o) {
    double a[4][8];
    int i, j, k;

    for (i = 0; i < 4; i++) {
        for (j = 0; j < 4; j++) {
            a[i][j] = m[j * 4 + i];
            a[i][4 + j] = i == j;
        }
    }
    for (i = 0; i < 4; i++) {
        int piv = i;
        double d;
        for (k = i + 1; k < 4; k++) {
            if (fabs(a[k][i]) > fabs(a[piv][i])) { piv = k; }
        }
        if (fabs(a[piv][i]) < 1e-12) {
            return 0;
        }
        if (piv != i) {
            for (j = 0; j < 8; j++) { double x = a[i][j]; a[i][j] = a[piv][j]; a[piv][j] = x; }
        }
        d = a[i][i];
        for (j = 0; j < 8; j++) { a[i][j] /= d; }
        for (k = 0; k < 4; k++) {
            if (k != i) {
                d = a[k][i];
                for (j = 0; j < 8; j++) { a[k][j] -= d * a[i][j]; }
            }
        }
    }
    for (i = 0; i < 4; i++) {
        for (j = 0; j < 4; j++) {
            o[j * 4 + i] = (float)a[i][4 + j];
        }
    }
    return 1;
}

/* Fills sInterpBlend for the frame just recorded; 0 = no in-between picture for this one.
   Each block of this picture is paired with the block of the previous picture that draws the same mesh; of several
   that do (a piece of scenery used more than once) the one whose matrices are nearest. */
static uint16_t sInterpBucket[4096];
/* The previous picture's block each of this picture's was paired with, -1 none. */

/* A point of the block's mesh (model space) in clip space: screen matrix * bone * (point - pivot). (A real point of
   the mesh, not the pivot or the origin: for scenery and for the sky's dome those can be beside or behind the eye,
   where a position on the screen means nothing.) */
static void interp_clip_pos(const Vu0Uniform *u, const float *v, float *s) {
    float p[4], m[3];
    int i;

    for (i = 0; i < 3; i++) {
        m[i] = v[i] - u->pivotA[i];
    }
    for (i = 0; i < 4; i++) {
        p[i] = u->boneA[i] * m[0] + u->boneA[4 + i] * m[1] + u->boneA[8 + i] * m[2] + u->boneA[12 + i];
    }
    for (i = 0; i < 4; i++) {
        s[i] = u->screen[i] * p[0] + u->screen[4 + i] * p[1] + u->screen[8 + i] * p[2] + u->screen[12 + i];
    }
}

/* The camera's change in parts: sInterpRoot[0] = its square root (half of the move), [1] = a quarter, [2] = an eighth.
   The picture a fraction of a tick before this one is then (the product of some of these) * this picture's screen
   matrix: the camera half way along its turn. (Half way between the two MATRICES is something else: a camera that
   turned by a good angle in one tick gives a picture that is too small half way, the average of two rotations
   being shorter than either. The scenery shrank in the in-between pictures of every fast turn; the sky came away
   from the edge of the screen and the cleared picture showed as a grey veil.) */
static double sInterpRoot[3][16];
static int sInterpRoots; /* they could be worked out */
static double sInterpDd[16], sInterpDtD[16]; /* the camera's change, and the part of it used for the picture being built, in double precision */
static float sInterpDt[16]; /* the camera's change over the part of the tick still to come at the picture being built */
static int sInterpHaveDt;

static int interp_inverse_d(const double *m, double *o) {
    double a[4][8];
    int i, j, k;

    for (i = 0; i < 4; i++) {
        for (j = 0; j < 4; j++) {
            a[i][j] = m[j * 4 + i];
            a[i][4 + j] = i == j;
        }
    }
    for (i = 0; i < 4; i++) {
        int piv = i;
        double d;
        for (k = i + 1; k < 4; k++) {
            if (fabs(a[k][i]) > fabs(a[piv][i])) { piv = k; }
        }
        if (fabs(a[piv][i]) < 1e-300) {
            return 0;
        }
        if (piv != i) {
            for (j = 0; j < 8; j++) { double x = a[i][j]; a[i][j] = a[piv][j]; a[piv][j] = x; }
        }
        d = a[i][i];
        for (j = 0; j < 8; j++) { a[i][j] /= d; }
        for (k = 0; k < 4; k++) {
            if (k != i) {
                d = a[k][i];
                for (j = 0; j < 8; j++) { a[k][j] -= d * a[i][j]; }
            }
        }
    }
    for (i = 0; i < 4; i++) {
        for (j = 0; j < 4; j++) {
            o[j * 4 + i] = a[i][4 + j];
        }
    }
    return 1;
}

static void interp_mul_d(const double *a, const double *b, double *o) {
    int c, r;

    for (c = 0; c < 4; c++) {
        for (r = 0; r < 4; r++) {
            o[c * 4 + r] = a[r] * b[c * 4] + a[4 + r] * b[c * 4 + 1] + a[8 + r] * b[c * 4 + 2] + a[12 + r] * b[c * 4 + 3];
        }
    }
}

/* The square root of a matrix (Denman and Beavers' iteration): the matrix that, applied twice, is `a`. For the
   camera's change that is half of the camera's move. 0 = it did not settle (a turn of half a circle has none). */
static int interp_sqrt_d(const double *a, double *out) {
    double y[16], z[16], yi[16], zi[16], chk[16], err = 0.0, mag = 0.0;
    int i, it;

    memcpy(y, a, sizeof(y));
    for (i = 0; i < 16; i++) {
        z[i] = i % 5 == 0;
    }
    for (it = 0; it < 24; it++) {
        if (!interp_inverse_d(y, yi) || !interp_inverse_d(z, zi)) {
            return 0;
        }
        for (i = 0; i < 16; i++) {
            y[i] = 0.5 * (y[i] + zi[i]);
            z[i] = 0.5 * (z[i] + yi[i]);
        }
    }
    interp_mul_d(y, y, chk);
    for (i = 0; i < 16; i++) {
        err += fabs(chk[i] - a[i]);
        mag += fabs(a[i]);
        if (!(y[i] == y[i])) {
            return 0;
        }
    }
    if (!(err <= mag * 1e-6)) {
        return 0;
    }
    memcpy(out, y, sizeof(y));
    return 1;
}

static void interp_camera_screen(const float *screen, float *o) {
    double sc[16], r[16];
    int k;

    for (k = 0; k < 16; k++) {
        sc[k] = screen[k];
    }
    interp_mul_d(sInterpDtD, sc, r);
    for (k = 0; k < 16; k++) {
        o[k] = (float)r[k];
    }
}

/* Where the camera of a screen matrix stands in the world: the one point that it sends to "at the eye" (no x, no y,
   no w). 0 = it cannot be said. */
static int interp_camera_centre(const double *screen, double *c) {
    double inv[16];

    if (!interp_inverse_d(screen, inv) || fabs(inv[11]) < 1e-300) {
        return 0;
    }
    c[0] = inv[8] / inv[11];
    c[1] = inv[9] / inv[11];
    c[2] = inv[10] / inv[11];
    return c[0] == c[0] && c[1] == c[1] && c[2] == c[2];
}

/* A bone half way: the average of the two matrices, with each axis given back its length (the average of two
   directions is shorter than either), and, for a bone that holds the place as seen from the camera, the place
   moved around the camera and not through the chord. */
static void interp_bone(const float *p, const float *c, float t, int around, float *o) {
    int col, k;

    for (k = 0; k < 16; k++) {
        o[k] = p[k] + (c[k] - p[k]) * t;
    }
    for (col = 0; col < (around ? 4 : 3); col++) {
        const float *a = &p[col * 4], *b = &c[col * 4];
        float *m = &o[col * 4];
        float la = sqrtf(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]), lb = sqrtf(b[0] * b[0] + b[1] * b[1] + b[2] * b[2]);
        float lm = sqrtf(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]), want = la + (lb - la) * t;
        if (lm > 1e-12f && la > 1e-12f && lb > 1e-12f && lm > 0.3f * want) {
            float f = want / lm;
            m[0] *= f;
            m[1] *= f;
            m[2] *= f;
        }
    }
}

/* (of the view being worked on: interp_build_view) */
static uint32_t jumped, nscreens;
static float D[16];
static const float *screens[16];
static int agreed, bonesInView;
static uint32_t sInterpView; /* the view being worked on: the scissor id of its draws */
static int sInterpWasCut;
#define INTERP_CUT 300.0f /* GS pixels the scenery may move in a tick by the camera alone; more is a cut */

/* A vertex of a VU draw by its place in the draw's run of indices, or NULL when the run or the index it holds lies
   outside what was recorded. (The camera-motion probes below read thousands of these on the render thread; a draw
   whose indices were not valid once ended the app with SIGSEGV at a scene change, so every read is checked and the
   first few bad ones are logged, never hidden.) */
static const float *interp_vu_vertex(const GsDraw *d, uint32_t k) {
    static unsigned bad;
    uint32_t at = d->first + k, v;

    if (d->first <= gsVuIdxCount && k < gsVuIdxCount - d->first && (v = gsVuIdx[at]) < gsVuVertCount) {
        return &gsVuVerts[(size_t)v * 12];
    }
    if (++bad <= 8 || (bad % 256u) == 0) {
        fprintf(stderr, "[interp] draw index outside the recorded lists: first %u + %u of %u indices, %u vertices (frame %u, count %u)\n",
                d->first, k, gsVuIdxCount, gsVuVertCount, gGsFrame, bad);
    }
    return NULL;
}

static int interp_build_view(float t, int first) {
    uint32_t i, paired = 0;
    float inv[16], chk[16];

    if (!first) {
        goto blend; /* (who goes with whom and how the camera moved was worked out for the tick's first picture) */
    }
    jumped = 0;
    agreed = 0;
    memset(sInterpBucket, 0xFF, sizeof(sInterpBucket));
    memset(sInterpUsed, 0, sInterpPrevCount);
    for (i = sInterpPrevCount; i-- > 0;) { /* (backwards: each chain lists its blocks in the order of the list) */
        uint32_t b = sInterpPrevSig[i] * 2654435761u >> 20;
        sInterpChain[i] = sInterpBucket[b];
        sInterpBucket[b] = (uint16_t)i;
    }
    /* 1. Each block's partner: the block of the previous picture that draws the same mesh. */
    for (i = 0; i < gsVuUniCount; i++) {
        if (sInterpBlkView[i] != sInterpView) { continue; } /* (one view at a time) */
        const Vu0Uniform *c = &gsVuUni[i];
        const float *cf = (const float *)c;
        float bestDist = 0.0f, bestDist2 = 0.0f;
        int k, best = -1;
        uint16_t j;

        sInterpBlend[i] = *c;
        sInterpPair[i] = -1;
        if (sInterpSig[i] == 0) {
            continue;
        }
        for (j = sInterpBucket[sInterpSig[i] * 2654435761u >> 20]; j != 0xFFFF; j = sInterpChain[j]) {
            /* (a shadow's strips are several blocks with one fighter's matrices, and their number changes with
               the ground: each takes the nearest of the previous picture, used before or not) */
            if (sInterpPrevSig[j] == sInterpSig[i] && sInterpPrevBlkView[j] == sInterpView && (!sInterpUsed[j] || sInterpSig[i] == 0x53484457u)) {
                /* Nearest first by where the mesh stands (bones and pivots), and only among equals by the screen
                   matrix. One sum over both let the camera decide: the sky is the same slice of a dome many times
                   over, and while the camera turned, the slice NEXT to a slice had the nearer screen matrix. */
                const float *pf = (const float *)&sInterpPrev[j];
                float dist = 0.0f, dist2 = 0.0f;
                for (k = 0; k < 40; k++) { /* bones, pivots */
                    dist += fabsf(pf[k] - cf[k]);
                }
                for (k = 40; k < 56; k++) { /* screen matrix */
                    dist2 += fabsf(pf[k] - cf[k]);
                }
                if (best < 0 || dist < bestDist || (dist == bestDist && dist2 < bestDist2)) {
                    best = j;
                    bestDist = dist;
                    bestDist2 = dist2;
                }
            }
        }
        if (best >= 0) {
            sInterpUsed[best] = 1;
            sInterpPair[i] = (int16_t)best;
        }
    }
    /* 1b. A second chance for a block without a partner. What a piece of scenery draws changes with what the camera
       sees of it (its strips are culled one by one), and then its vertices do not name it. Where it stands does: the
       block of the previous picture with the same program, layer and the very same bones is the same piece, or one
       that stands exactly like it, which blends to the same thing. For what stands nearly as before (the dome of
       the sky follows the camera) the nearest such block. (Left without partners, the backdrop was placed by the
       camera's change, which does not fit what follows the camera: it slid aside and the cleared picture showed
       through as a grey veil.) */
    {
        memset(sInterpBucket2, 0xFF, sizeof(sInterpBucket2));
        for (i = sInterpPrevCount; i-- > 0;) {
            const uint32_t *w = (const uint32_t *)sInterpPrev[i].boneA;
            uint32_t h = sInterpPrevKind[i], k2;
            for (k2 = 0; k2 < 40; k2++) {
                h = (h ^ w[k2]) * 16777619u;
            }
            h = h * 2654435761u >> 20;
            sInterpChain2[i] = sInterpBucket2[h];
            sInterpBucket2[h] = (uint16_t)i;
        }
        for (i = 0; i < gsVuUniCount; i++) {
        if (sInterpBlkView[i] != sInterpView) { continue; } /* (one view at a time) */
            const Vu0Uniform *c = &gsVuUni[i];
            const uint32_t *w = (const uint32_t *)c->boneA;
            const float *cf = (const float *)c;
            uint32_t h = sInterpKind[i], k2, j2;
            uint16_t j;
            float bestDist = 0.0f, mag = 0.0f;
            int best = -1;

            /* (not the scenery's program: it has no bones, so "stands the same" says nothing there; see 1c) */
            if (sInterpPair[i] >= 0 || sInterpSig[i] == 0 || sInterpSig[i] == 0x53484457u || (sInterpKind[i] >> 6) == 2) {
                continue;
            }
            for (k2 = 0; k2 < 40; k2++) {
                h = (h ^ w[k2]) * 16777619u;
            }
            for (j = sInterpBucket2[h * 2654435761u >> 20]; j != 0xFFFF; j = sInterpChain2[j]) {
                if (sInterpPrevKind[j] == sInterpKind[i] && sInterpPrevBlkView[j] == sInterpView && memcmp(sInterpPrev[j].boneA, c->boneA, 40 * sizeof(float)) == 0) {
                    best = j;
                    break;
                }
            }
            if (best < 0) {
                for (k2 = 0; k2 < 40; k2++) {
                    mag += fabsf(cf[k2]);
                }
                for (j2 = 0; j2 < sInterpPrevCount; j2++) {
                    const float *pf = (const float *)&sInterpPrev[j2];
                    float dist = 0.0f;
                    if (sInterpUsed[j2] || sInterpPrevKind[j2] != sInterpKind[i] || sInterpPrevBlkView[j2] != sInterpView) {
                        continue;
                    }
                    for (k2 = 0; k2 < 40 && dist <= mag * 0.05f; k2++) {
                        dist += fabsf(pf[k2] - cf[k2]);
                    }
                    if (dist <= mag * 0.05f && (best < 0 || dist < bestDist)) {
                        best = (int)j2;
                        bestDist = dist;
                    }
                }
            }
            if (first && best < 0 && i < 14 && getenv("BT3_INTERP_JUMPS") != NULL && (int)gGsFrame == atoi(getenv("BT3_INTERP_JUMPS"))) {
                float nd = 1e30f; int nj = -1, same = 0;
                for (j2 = 0; j2 < sInterpPrevCount; j2++) {
                    const float *pf = (const float *)&sInterpPrev[j2]; float dist = 0.0f;
                    if (sInterpPrevKind[j2] != sInterpKind[i]) { continue; }
                    same++;
                    for (k2 = 0; k2 < 40; k2++) { dist += fabsf(pf[k2] - cf[k2]); }
                    if (dist < nd) { nd = dist; nj = (int)j2; }
                }
                fprintf(stderr, "no partner for block %u: kind %u, %d of that kind before, nearest %d at distance %.3f (size %.3f), used %d; bone row3 %.2f %.2f %.2f; before %.2f %.2f %.2f\n", i, sInterpKind[i], same, nj, nd, mag,
                        nj >= 0 ? sInterpUsed[nj] : -1, c->boneA[12], c->boneA[13], c->boneA[14], nj >= 0 ? sInterpPrev[nj].boneA[12] : 0.0f, nj >= 0 ? sInterpPrev[nj].boneA[13] : 0.0f, nj >= 0 ? sInterpPrev[nj].boneA[14] : 0.0f);
            }
            if (best >= 0) {
                sInterpUsed[best] = 1;
                sInterpPair[i] = (int16_t)best;
            }
        }
    }
    /* 2. The camera's change. For an object standing still, screen matrix = camera * model, so (previous screen) =
       D * (this screen) with one D for all of them: D = previous * inverse(this) of any still object (a pair whose
       bones did not change). Taken from one such pair and accepted when another agrees; a few are tried. */
    {
        int tries = 0;
        uint32_t a, b;

        for (a = 0; a < gsVuUniCount && !agreed && tries < 8; a++) {
        if (sInterpBlkView[a] != sInterpView) { continue; } /* (one view at a time) */
            const Vu0Uniform *c = &gsVuUni[a], *q;
            if (sInterpPair[a] < 0) {
                continue;
            }
            q = &sInterpPrev[sInterpPair[a]];
            if (memcmp(c->boneA, q->boneA, 40 * sizeof(float)) != 0 || !interp_inverse(c->screen, inv)) {
                continue;
            }
            interp_mul(q->screen, inv, D);
            tries++;
            for (b = a + 1; b < gsVuUniCount; b++) {
        if (sInterpBlkView[b] != sInterpView) { continue; } /* (one view at a time) */
                const Vu0Uniform *c2 = &gsVuUni[b], *q2;
                float err = 0.0f, mag = 0.0f;
                int k;
                if (sInterpPair[b] < 0) {
                    continue;
                }
                q2 = &sInterpPrev[sInterpPair[b]];
                if (memcmp(c2->boneA, q2->boneA, 40 * sizeof(float)) != 0) {
                    continue;
                }
                interp_mul(D, c2->screen, chk);
                for (k = 0; k < 16; k++) {
                    err += fabsf(chk[k] - q2->screen[k]);
                    mag += fabsf(q2->screen[k]);
                }
                if (err <= mag * 0.002f) {
                    agreed = 1;
                    {
                        /* The same once more in double precision, and that is the one used. A screen matrix is badly
                           conditioned (a projection), and its inverse in single precision is good to a part in a
                           thousand at best: enough to tell that two pieces share a camera, not enough to draw with.
                           (Scenery placed with it had corners near the eye on the wrong side of it: sheets over the
                           whole screen, a grey veil.) */
                        double sc[16], sp[16], si[16], dd[16];
                        int k3;
                        for (k3 = 0; k3 < 16; k3++) {
                            sc[k3] = c->screen[k3];
                            sp[k3] = q->screen[k3];
                        }
                        memcpy(sInterpSceneWas, sp, sizeof(sp));
                        sInterpHaveCam = interp_camera_centre(sc, sInterpCamNow) && interp_camera_centre(sp, sInterpCamWas);
                        if (interp_inverse_d(sc, si)) {
                            interp_mul_d(sp, si, dd);
                            for (k3 = 0; k3 < 16; k3++) {
                                sInterpDd[k3] = dd[k3];
                                D[k3] = (float)dd[k3];
                            }
                        } else {
                            for (k3 = 0; k3 < 16; k3++) {
                                sInterpDd[k3] = D[k3];
                            }
                        }
                    }
                    memcpy(sInterpD, D, sizeof(D));
                    sInterpOffX = c->misc[0];
                    sInterpOffY = c->misc[1];
                    sInterpZMax = c->misc[2];
                }
                break; /* (one witness per candidate) */
            }
        }
        sInterpHaveD = agreed && sInterpZMax > 0.0f;
        sInterpRoots = 0;
        if (agreed) {
            sInterpRoots = interp_sqrt_d(sInterpDd, sInterpRoot[0]) && interp_sqrt_d(sInterpRoot[0], sInterpRoot[1]) && interp_sqrt_d(sInterpRoot[1], sInterpRoot[2]);
        }
    }
    /* 2b. Scenery that goes with the camera. The far backdrop is drawn with the scenery's own screen matrix, but its
       vertices are made anew in every picture, around where the camera stands: it has no partner by its vertices,
       and the camera's change, which is right for what stands still, moves it out from around the camera (the
       camera looked at it from outside: a dark sheet over the whole picture, seen whenever it was "placed by the
       camera"). It is known by this: the previous picture has a block of the same kind whose first vertex is this
       one's, less the way the camera went. */
    memset(sInterpFollow, 0, gsVuUniCount);
    if (agreed && sInterpHaveCam) {
        float d[3], dl;
        d[0] = (float)(sInterpCamNow[0] - sInterpCamWas[0]);
        d[1] = (float)(sInterpCamNow[1] - sInterpCamWas[1]);
        d[2] = (float)(sInterpCamNow[2] - sInterpCamWas[2]);
        dl = fabsf(d[0]) + fabsf(d[1]) + fabsf(d[2]);
        for (i = 0; i < gsVuUniCount && dl > 1e-4f; i++) {
        if (sInterpBlkView[i] != sInterpView) { continue; } /* (one view at a time) */
            uint32_t j2;
            const float *r = sInterpRep[i];
            if (sInterpPair[i] >= 0 || sInterpSig[i] == 0 || (sInterpKind[i] >> 6) != 2) {
                continue;
            }
            if (i < 30 && getenv("BT3_INTERP_JUMPS") != NULL && (int)gGsFrame == atoi(getenv("BT3_INTERP_JUMPS"))) {
                float be = 1e30f; int bj = -1, cand = 0;
                for (j2 = 0; j2 < sInterpPrevCount; j2++) {
                    const float *q = sInterpPrevRep[j2]; float e;
                    if (sInterpPrevKind[j2] != sInterpKind[i]) { continue; }
                    cand += !sInterpUsed[j2];
                    e = fabsf(r[0] - q[0] - d[0]) + fabsf(r[1] - q[1] - d[1]) + fabsf(r[2] - q[2] - d[2]);
                    if (e < be) { be = e; bj = (int)j2; }
                }
                fprintf(stderr, "follow? block %u first vertex %.3f %.3f %.3f; camera went %.4f %.4f %.4f; %d free blocks of the kind before; nearest (any) %d off by %.4f, its vertex %.3f %.3f %.3f, used %d\n", i, r[0], r[1], r[2], d[0], d[1], d[2], cand, bj, be,
                        bj >= 0 ? sInterpPrevRep[bj][0] : 0.0f, bj >= 0 ? sInterpPrevRep[bj][1] : 0.0f, bj >= 0 ? sInterpPrevRep[bj][2] : 0.0f, bj >= 0 ? sInterpUsed[bj] : -1);
            }
            for (j2 = 0; j2 < sInterpPrevCount; j2++) {
                const float *q = sInterpPrevRep[j2];
                float e;
                if (sInterpUsed[j2] || sInterpPrevKind[j2] != sInterpKind[i] || sInterpPrevBlkView[j2] != sInterpView) {
                    continue;
                }
                e = fabsf(r[0] - q[0] - d[0]) + fabsf(r[1] - q[1] - d[1]) + fabsf(r[2] - q[2] - d[2]);
                if (e < 0.02f * dl + 1e-3f * (fabsf(r[0]) + fabsf(r[1]) + fabsf(r[2])) && e < 0.5f * dl) {
                    sInterpFollow[i] = 1;
                    break;
                }
            }
        }
    }
    /* 3. What moved too far to be the same thing a tick later. With the camera's change known, "far" is measured
       after taking the camera out: where the block's pivot would have been if only the camera had moved, against
       where its partner really was. (Measured on the screen as it is, a fast turn of the camera made everything
       "jump": nothing was blended while spinning, which showed as hitches and as things out of step.) A camera that
       itself moved the scenery by most of the screen is a cut: no in-between pictures for this tick. */
    {
        uint32_t still = 0, far = 0, nmove = 0, movN = 0, movBig = 0;
        static float move[256];
        float cam = 0.0f;

        /* how far the camera alone moved the scenery on the screen, typically: the middle of what the still blocks
           in view moved */
        for (i = 0; agreed && i < gsVuUniCount && nmove < 256; i++) {
        if (sInterpBlkView[i] != sInterpView) { continue; } /* (one view at a time) */
            const Vu0Uniform *c = &gsVuUni[i], *q;
            float sc[4], sp[4];
            if (sInterpPair[i] < 0) {
                continue;
            }
            q = &sInterpPrev[sInterpPair[i]];
            if (memcmp(c->boneA, q->boneA, 40 * sizeof(float)) != 0) {
                continue;
            }
            interp_clip_pos(c, sInterpRep[i], sc);
            interp_clip_pos(q, sInterpRep[i], sp);
            if (sc[3] > 1.0f && sp[3] > 1.0f && fabsf(sc[0] / sc[3]) < 4096.0f && fabsf(sc[1] / sc[3]) < 4096.0f) {
                float dx = fabsf(sc[0] / sc[3] - sp[0] / sp[3]), dy = fabsf(sc[1] / sc[3] - sp[1] / sp[3]);
                move[nmove++] = dx > dy ? dx : dy;
            }
        }
        /* The same from the scenery's own vertices: a few hundred of them, those in view now, and where the camera's
           change says they were. (The first vertex of each piece, as above, is seldom in view: with nothing to go
           by, the fighters were asked whether a tick is a cut, and one that dashed past the camera said yes.) */
        if (agreed) {
            uint32_t n2, total = 0, stepV;
            for (n2 = 0; n2 < gsDrawCount; n2++) {
                total += gsDraws[n2].vu == 2 && gsDraws[n2].uniform >= 0 && (uint32_t)gsDraws[n2].uniform < gsVuUniCount && sInterpBlkView[gsDraws[n2].uniform] == sInterpView ? gsDraws[n2].count : 0;
            }
            stepV = total / 400 ? total / 400 : 1;
            nmove = 0;
            for (n2 = 0; n2 < gsDrawCount; n2++) {
                const GsDraw *d = &gsDraws[n2];
                const Vu0Uniform *c;
                uint32_t k2;
                if (d->vu != 2 || d->uniform < 0 || (uint32_t)d->uniform >= gsVuUniCount || sInterpBlkView[d->uniform] != sInterpView) {
                    continue;
                }
                c = &gsVuUni[d->uniform];
                for (k2 = (n2 * 7) % stepV; k2 < d->count; k2 += stepV) {
                    const float *v = interp_vu_vertex(d, k2);
                    float sc[4], sp[4], x, y;
                    int k3;
                    if (v == NULL) {
                        continue;
                    }
                    for (k3 = 0; k3 < 4; k3++) {
                        sc[k3] = c->screen[k3] * v[0] + c->screen[4 + k3] * v[1] + c->screen[8 + k3] * v[2] + c->screen[12 + k3];
                    }
                    if (!(sc[3] > 1.0f)) {
                        continue;
                    }
                    x = sc[0] / sc[3] - c->misc[0];
                    y = sc[1] / sc[3] - c->misc[1];
                    if (x < 0.0f || x > 640.0f || y < 0.0f || y > 448.0f) {
                        continue;
                    }
                    for (k3 = 0; k3 < 4; k3++) {
                        sp[k3] = D[k3] * sc[0] + D[4 + k3] * sc[1] + D[8 + k3] * sc[2] + D[12 + k3] * sc[3];
                    }
                    still++;
                    if (!(sp[3] > 1.0f)) {
                        far++;
                    } else {
                        float dx = fabsf(sc[0] / sc[3] - sp[0] / sp[3]), dy = fabsf(sc[1] / sc[3] - sp[1] / sp[3]);
                        far += dx > INTERP_CUT || dy > INTERP_CUT;
                        if (nmove < 256) {
                            move[nmove++] = dx > dy ? dx : dy;
                        }
                    }
                }
            }
        }
        if (nmove != 0) {
            uint32_t a2, b2;
            for (a2 = 1; a2 < nmove; a2++) { /* (insertion sort: at most 256) */
                float v = move[a2];
                for (b2 = a2; b2 > 0 && move[b2 - 1] > v; b2--) { move[b2] = move[b2 - 1]; }
                move[b2] = v;
            }
            cam = move[nmove / 2];
        }
        sInterpCamMove = cam;

        for (i = 0; i < gsVuUniCount; i++) {
        if (sInterpBlkView[i] != sInterpView) { continue; } /* (one view at a time) */
            const Vu0Uniform *c = &gsVuUni[i], *q;
            float sc[4], sp[4], pr[4];
            int k, bad = 0;

            if (sInterpPair[i] < 0) {
                continue;
            }
            q = &sInterpPrev[sInterpPair[i]];
            interp_clip_pos(c, sInterpRep[i], sc);
            interp_clip_pos(q, sInterpRep[i], sp);
            /* (The camera's change D cannot be applied to a fighter's position: the fighters are drawn through
               another projection than the scenery, and D is in the scenery's. Tried: it put them far away.) What
               moves on its own is judged on the screen as it is, with room for what the camera does to the picture:
               a fighter the camera swings past moves as far as the scenery behind it. */
            memcpy(pr, sc, sizeof(pr));
            (void)k;
            if (memcmp(c->boneA, q->boneA, 40 * sizeof(float)) == 0) {
                /* It stands where it stood: it did not jump, whatever the numbers say (the origin of a piece of
                   scenery can be anywhere, also beside or behind the eye, where a position on the screen is a
                   quotient of two small numbers). Those in view now tell how far the camera moved the scenery: one
                   that was behind the eye a tick ago, or most of a screen away, speaks for a cut. */

            } else if (sInterpSig[i] != 0x53484457u && c->misc[3] <= 1.0f && sc[3] > 1.0f) {
                /* a part of a fighter: did it go far, or to quite another distance? */
                movN++;
                movBig += !(sp[3] > 1.0f) || fabsf(sc[0] / sc[3] - sp[0] / sp[3]) > 160.0f || fabsf(sc[1] / sc[3] - sp[1] / sp[3]) > 120.0f || sc[3] > sp[3] * 1.7f || sp[3] > sc[3] * 1.7f;
            }
            if (memcmp(c->boneA, q->boneA, 40 * sizeof(float)) == 0) {
            } else if (sp[3] > 1.0f && pr[3] > 1.0f && sc[3] > 1.0f && sInterpSig[i] != 0x53484457u) {
                /* (a point behind the eye in either picture is not judged: what is there is not seen) */
                /* Most of the screen in one tick. (It was a third of it: a fighter close to the camera that dashes
                   off moves further than that, was taken for a jump with all its parts, and, being half of all
                   blocks, made the whole tick go without in-between pictures: a hitch of everything at each such
                   moment. A short teleport is now blended, as one picture half way.) */
                bad = fabsf(sp[0] / sp[3] - pr[0] / pr[3]) > 350.0f + 1.5f * cam || fabsf(sp[1] / sp[3] - pr[1] / pr[3]) > 300.0f + 1.5f * cam;
            }
            if (bad && first && getenv("BT3_INTERP_JUMPS") != NULL && (int)gGsFrame == atoi(getenv("BT3_INTERP_JUMPS"))) {
                fprintf(stderr, "jump block %u layer %.0f now %.0f,%.0f w %.1f; was %.0f,%.0f w %.1f; by the camera alone %.0f,%.0f w %.1f; pivot %.1f %.1f %.1f point %.1f %.1f %.1f\n", i, c->misc[3],
                        sc[0] / sc[3], sc[1] / sc[3], sc[3], sp[0] / sp[3], sp[1] / sp[3], sp[3], pr[0] / pr[3], pr[1] / pr[3], pr[3], c->pivotA[0], c->pivotA[1], c->pivotA[2],
                        sInterpRep[i][0], sInterpRep[i][1], sInterpRep[i][2]);
            }
            if (bad) {
                sInterpPair[i] = -1;
                jumped++;
            }
        }
        /* A cut: the scenery in view says so; where there is none to ask (a transformation's or an ultimate's own
           scenes before a backdrop), the fighters do. (With scenery in view the fighters are not asked: one that
           dashes past the camera goes far and to another distance in one tick, and that is no cut.) */
        if (getenv("BT3_INTERP_CUTLOG") != NULL) {
            fprintf(stderr, "cut? frame %u: agreed %d, still in view %u, far %u, camera move %.0f; fighter parts %u, big %u; blocks %u, paired %u\n", gGsFrame, agreed, still, far, cam, movN, movBig, gsVuUniCount,
                    (unsigned)0);
        }
        /* (also: the scenery as a whole went by more than a third of the screen, which no turn of the camera does
           in a thirtieth of a second, the pieces in view or not; and nearly every part of the fighters went far
           while the scenery is no witness or moved a good deal too: the shots of a transformation or an ultimate
           with a little scenery in a corner) */
        if ((still >= 8 ? far * 2 > still || cam > 250.0f : movN >= 6 && movBig * 2 > movN) ||
            (movN >= 6 && movBig * 10 >= movN * 9 && cam > 120.0f)) {
            gInterpCuts++;
            sInterpWasCut = 1;
            return 0;
        }
    }
    /* Do the bones of what moves hold places as seen from the camera (the fighters' do: their screen matrix is the
       same in every picture, the camera is in their bones)? Then a place half way is taken around the camera. */
    bonesInView = 0;
    {
        uint32_t same = 0, other = 0;
        for (i = 0; agreed && i < gsVuUniCount; i++) {
        if (sInterpBlkView[i] != sInterpView) { continue; } /* (one view at a time) */
            const Vu0Uniform *c = &gsVuUni[i], *q;
            if (sInterpPair[i] < 0 || sInterpSig[i] == 0x53484457u || c->misc[3] > 1.0f) {
                continue;
            }
            q = &sInterpPrev[sInterpPair[i]];
            if (memcmp(c->boneA, q->boneA, 16 * sizeof(float)) != 0) {
                if (memcmp(c->screen, q->screen, 64) == 0) { same++; } else { other++; }
            }
        }
        bonesInView = same > 8 && same > other * 4 && sInterpCamMove > 0.5f;
    }
    /* The screen matrices the standing scenery is drawn with (a stage uses one or a few for all its pieces): what
       the camera's change may be applied to. */
    nscreens = 0;
    for (i = 0; agreed && i < gsVuUniCount && nscreens < 16; i++) {
        if (sInterpBlkView[i] != sInterpView) { continue; } /* (one view at a time) */
        const Vu0Uniform *c = &gsVuUni[i];
        uint32_t k2;
        if (sInterpPair[i] < 0 || memcmp(c->boneA, sInterpPrev[sInterpPair[i]].boneA, 40 * sizeof(float)) != 0) {
            continue;
        }
        for (k2 = 0; k2 < nscreens && memcmp(screens[k2], c->screen, 64) != 0; k2++) {
        }
        if (k2 == nscreens) {
            screens[nscreens++] = c->screen;
        }
    }
    /* 3b. Does the camera go THROUGH the scenery between the two pictures? Its two places are both good, but the
       straight way between them need not be: over a rise of the ground, or past the corner of a rock, the camera of
       an in-between picture stands inside the ground and looks at it from below, a dark sheet over the whole picture
       (seen in a low fly-by: the pictures a quarter and nine tenths of the way were right, those between were not).
       So: if the way from the previous place to this one crosses a triangle of the scenery, the tick gets no
       in-between pictures. */
    if (agreed && sInterpHaveCam && getenv("BT3_INTERP_THROUGH") == NULL) {
        float a0[3], d0[3], lo3[3], hi3[3], len;
        uint32_t n2;
        int k3, hit = 0;

        for (k3 = 0; k3 < 3; k3++) {
            a0[k3] = (float)sInterpCamWas[k3];
            d0[k3] = (float)(sInterpCamNow[k3] - sInterpCamWas[k3]);
            lo3[k3] = (a0[k3] < a0[k3] + d0[k3] ? a0[k3] : a0[k3] + d0[k3]) - 0.01f;
            hi3[k3] = (a0[k3] > a0[k3] + d0[k3] ? a0[k3] : a0[k3] + d0[k3]) + 0.01f;
        }
        len = fabsf(d0[0]) + fabsf(d0[1]) + fabsf(d0[2]);
        for (n2 = 0; len > 0.05f && n2 < gsDrawCount && !hit; n2++) {
            const GsDraw *d = &gsDraws[n2];
            uint32_t k2, tri;
            if (d->vu != 2 || d->uniform < 0 || (uint32_t)d->uniform >= gsVuUniCount || sInterpBlkView[d->uniform] != sInterpView) {
                continue;
            }
            for (k2 = 0; k2 < nscreens && memcmp(screens[k2], gsVuUni[d->uniform].screen, 64) != 0; k2++) {
            }
            if (k2 == nscreens) {
                continue;
            }
            for (tri = 0; tri + 3 <= d->count && !hit; tri += 3) {
                const float *v0 = interp_vu_vertex(d, tri), *v1 = interp_vu_vertex(d, tri + 1), *v2 = interp_vu_vertex(d, tri + 2);
                float e1[3], e2[3], pv[3], tv[3], qv[3], det, u, v, tt;
                int out = 0;
                if (v0 == NULL || v1 == NULL || v2 == NULL) {
                    continue;
                }
                for (k3 = 0; k3 < 3 && !out; k3++) { /* the triangle's box against the way's box */
                    out = (v0[k3] < lo3[k3] && v1[k3] < lo3[k3] && v2[k3] < lo3[k3]) || (v0[k3] > hi3[k3] && v1[k3] > hi3[k3] && v2[k3] > hi3[k3]);
                }
                if (out) {
                    continue;
                }
                for (k3 = 0; k3 < 3; k3++) {
                    e1[k3] = v1[k3] - v0[k3];
                    e2[k3] = v2[k3] - v0[k3];
                    tv[k3] = a0[k3] - v0[k3];
                }
                pv[0] = d0[1] * e2[2] - d0[2] * e2[1];
                pv[1] = d0[2] * e2[0] - d0[0] * e2[2];
                pv[2] = d0[0] * e2[1] - d0[1] * e2[0];
                det = e1[0] * pv[0] + e1[1] * pv[1] + e1[2] * pv[2];
                if (fabsf(det) < 1e-12f) {
                    continue;
                }
                u = (tv[0] * pv[0] + tv[1] * pv[1] + tv[2] * pv[2]) / det;
                if (u < 0.0f || u > 1.0f) {
                    continue;
                }
                qv[0] = tv[1] * e1[2] - tv[2] * e1[1];
                qv[1] = tv[2] * e1[0] - tv[0] * e1[2];
                qv[2] = tv[0] * e1[1] - tv[1] * e1[0];
                v = (d0[0] * qv[0] + d0[1] * qv[1] + d0[2] * qv[2]) / det;
                if (v < 0.0f || u + v > 1.0f) {
                    continue;
                }
                tt = (e2[0] * qv[0] + e2[1] * qv[1] + e2[2] * qv[2]) / det;
                hit = tt > 0.0f && tt < 1.0f;
            }
        }
        if (hit) {
            gInterpThrough++;
            sInterpWasCut = 1;
            return 0;
        }
    }
    /* 4. The blend. */
blend:
    sInterpHaveDt = 0;
    if (agreed && sInterpRoots && getenv("BT3_INTERP_LINEAR") == NULL) {
        /* the camera's change over the rest of the tick, 1 - t of it, from its halves, quarters and eighths */
        float left = (1.0f - t) * 8.0f;
        int m = (int)(left + 0.5f), bit;
        if (m >= 1 && m <= 7 && fabsf(left - (float)m) < 0.01f) {
            double acc[16], tmp[16];
            int k, have = 0;
            for (bit = 0; bit < 3; bit++) {
                if (m & (4 >> bit)) {
                    if (!have) {
                        memcpy(acc, sInterpRoot[bit], sizeof(acc));
                        have = 1;
                    } else {
                        interp_mul_d(acc, sInterpRoot[bit], tmp);
                        memcpy(acc, tmp, sizeof(acc));
                    }
                }
            }
            for (k = 0; k < 16; k++) {
                sInterpDt[k] = (float)acc[k];
                sInterpDtD[k] = acc[k];
            }
            sInterpHaveDt = 1;
        }
    }
    for (i = 0; i < gsVuUniCount; i++) {
        if (sInterpBlkView[i] != sInterpView) { continue; } /* (one view at a time) */
        const Vu0Uniform *c = &gsVuUni[i];
        Vu0Uniform *o = &sInterpBlend[i];
        int k, scenery = 0, part = 0;

        if (agreed) {
            uint32_t k2;
            for (k2 = 0; k2 < nscreens && memcmp(screens[k2], c->screen, 64) != 0; k2++) {
            }
            scenery = k2 < nscreens;
        }

        if (first && i >= 10 && i <= 42 && getenv("BT3_INTERP_JUMPS") != NULL && (int)gGsFrame == atoi(getenv("BT3_INTERP_JUMPS"))) {
            const Vu0Uniform *q = sInterpPair[i] >= 0 ? &sInterpPrev[sInterpPair[i]] : NULL;
            float sc[4], sp[4] = {0, 0, 0, 0};
            uint32_t n2, tris = 0; int pipe = -1, target = -1;
            for (n2 = 0; n2 < gsDrawCount; n2++) {
                if (gsDraws[n2].vu != 0 && (uint32_t)gsDraws[n2].uniform == i) { tris += gsDraws[n2].count / 3; pipe = gsDraws[n2].pipeline; target = gsDraws[n2].target; }
            }
            interp_clip_pos(c, sInterpRep[i], sc);
            if (q != NULL) { interp_clip_pos(q, sInterpRep[i], sp); }
            for (n2 = 0; n2 < gsDrawCount; n2++) {
                if (gsDraws[n2].vu != 0 && (uint32_t)gsDraws[n2].uniform == i) {
                    const float *v0 = &gsVuVerts[gsVuIdx[gsDraws[n2].first] * 12], *v1 = &gsVuVerts[gsVuIdx[gsDraws[n2].first + gsDraws[n2].count - 1] * 12];
                    fprintf(stderr, "  block %u draw %u: %u indices, tex %lx target-tex %d sampler %d mode %d %d %d %d misc %.1f %.1f %.1f %.1f blendc %.2f | v0 %.2f %.2f %.2f %.3f col %.0f %.0f %.0f %.0f | vlast %.2f %.2f %.2f %.3f\n", i, n2, gsDraws[n2].count,
                            (unsigned long)gsDraws[n2].tex, gsDraws[n2].tex_is_target, gsDraws[n2].sampler, gsDraws[n2].mode[0], gsDraws[n2].mode[1], gsDraws[n2].mode[2], gsDraws[n2].mode[3],
                            gsDraws[n2].misc[0], gsDraws[n2].misc[1], gsDraws[n2].misc[2], gsDraws[n2].misc[3], gsDraws[n2].blendc, v0[0], v0[1], v0[2], v0[3], v0[4], v0[5], v0[6], v0[7], v1[0], v1[1], v1[2], v1[3]);
                    break;
                }
            }
            fprintf(stderr, "block %u kind %u sig %08x pair %d scenery %d tris %u pipe %d target %d | now %.0f,%.0f w %.2f | was %.0f,%.0f w %.2f | colour %.0f %.0f %.0f %.0f\n", i, sInterpKind[i], sInterpSig[i], sInterpPair[i], scenery, tris, pipe, target,
                    sc[0] / sc[3], sc[1] / sc[3], sc[3], q ? sp[0] / sp[3] : 0.0f, q ? sp[1] / sp[3] : 0.0f, sp[3], c->color0[0], c->color0[1], c->color0[2], c->color0[3]);
        }
        if (getenv("BT3_INTERP_ONE") != NULL) { /* testing: leave the blocks from..to as picture n has them */
            int lo2 = 0, hi2 = -1;
            sscanf(getenv("BT3_INTERP_ONE"), "%d-%d", &lo2, &hi2);
            if ((int)i >= lo2 && (int)i <= hi2 && getenv("BT3_INTERP_PART") == NULL) {
                continue;
            }
            part = (int)i >= lo2 && (int)i <= hi2 ? atoi(getenv("BT3_INTERP_PART")) : 0;
        }
        if (getenv("BT3_INTERP_SKIP") != NULL) { /* testing: leave a kind of block as picture n has it */
            int what = atoi(getenv("BT3_INTERP_SKIP"));
            if ((what == 1 && sInterpSig[i] == 0x53484457u) || (what == 2 && c->misc[3] == 2.0f) || (what == 3 && c->misc[3] <= 1.0f && sInterpSig[i] != 0x53484457u) ||
                (what == 4 && c->misc[3] >= 3.0f)) {
                continue;
            }
            if ((what == 5 || what == 6) && sInterpPair[i] >= 0 && c->misc[3] <= 1.0f && sInterpSig[i] != 0x53484457u &&
                (what == 6) == (memcmp(c->boneA, sInterpPrev[sInterpPair[i]].boneA, 40 * sizeof(float)) == 0)) {
                continue;
            }
            if (what == 7 && sInterpPair[i] < 0) {
                continue;
            }
        }
        if (sInterpFollow[i]) {
            /* with the camera: the scenery's matrix of this in-between picture, and the piece moved to where that
               picture's camera stands */
            double m[16], ct[3], dd3[3], col[4];
            int ok;
            if (sInterpHaveDt) {
                double sc[16];
                for (k = 0; k < 16; k++) { sc[k] = c->screen[k]; }
                interp_mul_d(sInterpDtD, sc, m);
            } else {
                for (k = 0; k < 16; k++) { m[k] = sInterpSceneWas[k] + ((double)c->screen[k] - sInterpSceneWas[k]) * t; }
            }
            ok = interp_camera_centre(m, ct);
            if (ok) {
                dd3[0] = ct[0] - sInterpCamNow[0];
                dd3[1] = ct[1] - sInterpCamNow[1];
                dd3[2] = ct[2] - sInterpCamNow[2];
                for (k = 0; k < 4; k++) {
                    col[k] = m[k] * dd3[0] + m[4 + k] * dd3[1] + m[8 + k] * dd3[2] + m[12 + k];
                }
                for (k = 0; k < 12; k++) { o->screen[k] = (float)m[k]; }
                for (k = 0; k < 4; k++) { o->screen[12 + k] = (float)col[k]; }
                gInterpFollowed++;
            }
            continue;
        }
        if (sInterpPair[i] >= 0) {
            const Vu0Uniform *q = &sInterpPrev[sInterpPair[i]];
            const float *pf = (const float *)q, *cf = (const float *)c;
            float *of = (float *)o;
            /* boneA, boneB, pivotA, pivotB, screen: the first 56 floats; colours and misc stay picture n's. The four
               after them are a fighter's light direction, which turns with it, and for the scenery's program
               something else: how bright the piece is drawn. A piece of scenery paired with another one that stands
               like it (the second chance above) got the average of two brightnesses: the grey veil over a whole
               in-between picture, whenever the pieces on screen changed. */
            for (k = 0; k < ((sInterpKind[i] >> 6) == 1 && c->misc[3] <= 1.0f ? 60 : 56); k++) {
                of[k] = pf[k] + (cf[k] - pf[k]) * t;
            }
            if (memcmp(c->boneA, q->boneA, 40 * sizeof(float)) == 0) {
                /* it stands as it stood: its bones are this picture's to the last bit (pieces of scenery laid over
                   each other must come out at exactly the same depth) */
                memcpy(o->boneA, c->boneA, 40 * sizeof(float));
            } else if (sInterpSig[i] != 0x53484457u && (c->misc[3] <= 1.0f || c->misc[3] == 5.0f)) { /* (a model's two bones: not the shadow's and other programs' use of these slots) */
                /* Layer 5 is the reflection of a shiny model (program 1's second texture), drawn over the same
                   triangles as its layer 0. With the plain average of the matrices above, its triangles were a
                   little smaller and elsewhere than the layer's under it, in the in-between pictures only: the
                   two fought for the depth and the shine came and went with every picture (Perfect Cell's black
                   parts; seen by the user, reproduced from a recording). Both go the same way now. */
                int around = bonesInView && !scenery && memcmp(c->screen, q->screen, 64) == 0;
                interp_bone(q->boneA, c->boneA, t, around, o->boneA);
                interp_bone(q->boneB, c->boneB, t, around, o->boneB);
            }
            if (scenery && sInterpHaveDt) {
                interp_camera_screen(c->screen, o->screen); /* the camera part of the way, not the matrices' average */
            }
            paired++;
        } else if (agreed && sInterpSig[i] != 0) {
            /* No partner (a piece of scenery that came into view, a mesh whose strips changed, something that
               jumped): it would stand ahead of its blended neighbours, a seam. What moved for it is at least the
               camera. Only for what is drawn with the scenery's own screen matrix: the camera's change is in that
               projection, and a block in another one (a fighter's, an effect's) comes out anywhere. (Seen: a grey
               veil over a whole in-between picture as a fighter flew past the camera.) */
            if (!scenery) {
                continue;
            }
            if (first && getenv("BT3_INTERP_JUMPS") != NULL && (int)gGsFrame == atoi(getenv("BT3_INTERP_JUMPS"))) {
                uint32_t n2, tris = 0, draws = 0;
                int vu = 0, pipe = 0;
                for (n2 = 0; n2 < gsDrawCount; n2++) {
                    if (gsDraws[n2].vu != 0 && (uint32_t)gsDraws[n2].uniform == i) { tris += gsDraws[n2].count / 3; draws++; vu = gsDraws[n2].vu; pipe = gsDraws[n2].pipeline; }
                }
                fprintf(stderr, "camera-placed block %u: program kind %d, layer %.0f, %u draws, %u triangles, pipeline %d, colour %.0f %.0f %.0f %.0f, bone moves %d\n", i, vu, c->misc[3], draws, tris, pipe,
                        c->color0[0], c->color0[1], c->color0[2], c->color0[3], c->boneA[12] != 0.0f || c->boneA[13] != 0.0f);
            }
            if (getenv("BT3_INTERP_ONE") != NULL && (int)i == atoi(getenv("BT3_INTERP_ONE"))) {
                continue;
            }
            if (sInterpHaveDt) {
                interp_camera_screen(c->screen, o->screen);
            } else {
                interp_mul(D, c->screen, chk);
                for (k = 0; k < 16; k++) {
                    o->screen[k] = chk[k] + (c->screen[k] - chk[k]) * t;
                }
            }
            gInterpCamera++;
        }
        if (part == 1) { /* testing: only the screen matrix of these blocks is blended */
            memcpy(o->boneA, c->boneA, 40 * sizeof(float));
            memcpy(o->light, c->light, 16);
        } else if (part == 2) { /* only bones and pivots */
            memcpy(o->screen, c->screen, 64);
            memcpy(o->light, c->light, 16);
        } else if (part == 3) { /* only the four after the screen matrix */
            memcpy(o->boneA, c->boneA, 40 * sizeof(float));
            memcpy(o->screen, c->screen, 64);
        }
    }
    if (first && getenv("BT3_INTERP_FRAMES") != NULL) { /* testing: one line per picture */
        static FILE *fp;
        extern unsigned gPortVBlanks;
        if (fp == NULL) { fp = fopen(getenv("BT3_INTERP_FRAMES"), "w"); }
        if (fp != NULL) {
            fprintf(fp, "%u %u blocks %u paired %u jumped %u previous %u camera %d\n", gPortVBlanks, gGsFrame, gsVuUniCount, paired, jumped, sInterpPrevCount, agreed * 100 + (int)nscreens);
            { uint32_t f2 = 0, i2; for (i2 = 0; i2 < gsVuUniCount; i2++) { f2 += sInterpFollow[i2]; } fprintf(fp, "  follow %u\n", f2); }
        }
    }
    gInterpPaired += paired;
    gInterpUnpaired += gsVuUniCount - paired;
    /* (Whether the tick is a cut was decided from the still scenery above. Only where there is none, a fighter alone
       before a backdrop, do many jumps mean one.) */
    return paired != 0 && (agreed || jumped * 2 <= paired);
}

/* The views of the picture: split screen has two, each with its own camera, and the rendering of a fighter's shadow
   is one of its own. A view is told by the scissor rectangle its draws are made with. Everything above is done for
   one view at a time (sInterpView), with what it found about that view's camera kept from the tick's first picture
   to its later ones. (Done for the picture as a whole, the second view of a split screen was given the first
   view's camera: none of what depends on the camera worked in it.) */
#define INTERP_MAX_VIEWS 8
typedef struct InterpViewState {
    uint32_t id;
    int ok, cut, scenery;
    float D[16], offX, offY, zMax, Dt[16], camMove;
    double root[3][16], Dd[16], DtD[16], camNow[3], camWas[3], sceneWas[16];
    int haveD, roots, haveDt, haveCam, agreed, bonesInView;
    uint32_t jumped, nscreens;
    const float *screens[16];
} InterpViewState;
static InterpViewState sInterpViews[INTERP_MAX_VIEWS];
static int sInterpViewCount, sInterpViewLoaded = -1;

static void interp_view_save(InterpViewState *v) {
    memcpy(v->D, D, sizeof(D));
    v->offX = sInterpOffX; v->offY = sInterpOffY; v->zMax = sInterpZMax; v->camMove = sInterpCamMove;
    memcpy(v->Dt, sInterpDt, sizeof(v->Dt));
    memcpy(v->root, sInterpRoot, sizeof(v->root));
    memcpy(v->Dd, sInterpDd, sizeof(v->Dd));
    memcpy(v->DtD, sInterpDtD, sizeof(v->DtD));
    memcpy(v->camNow, sInterpCamNow, sizeof(v->camNow));
    memcpy(v->camWas, sInterpCamWas, sizeof(v->camWas));
    memcpy(v->sceneWas, sInterpSceneWas, sizeof(v->sceneWas));
    v->haveD = sInterpHaveD; v->roots = sInterpRoots; v->haveDt = sInterpHaveDt; v->haveCam = sInterpHaveCam;
    v->agreed = agreed; v->bonesInView = bonesInView; v->jumped = jumped; v->nscreens = nscreens;
    memcpy(v->screens, screens, sizeof(v->screens));
}

static void interp_view_load(const InterpViewState *v) {
    memcpy(D, v->D, sizeof(D));
    memcpy(sInterpD, v->D, sizeof(sInterpD));
    sInterpOffX = v->offX; sInterpOffY = v->offY; sInterpZMax = v->zMax; sInterpCamMove = v->camMove;
    memcpy(sInterpDt, v->Dt, sizeof(v->Dt));
    memcpy(sInterpRoot, v->root, sizeof(v->root));
    memcpy(sInterpDd, v->Dd, sizeof(v->Dd));
    memcpy(sInterpDtD, v->DtD, sizeof(v->DtD));
    memcpy(sInterpCamNow, v->camNow, sizeof(v->camNow));
    memcpy(sInterpCamWas, v->camWas, sizeof(v->camWas));
    memcpy(sInterpSceneWas, v->sceneWas, sizeof(v->sceneWas));
    sInterpHaveD = v->haveD; sInterpRoots = v->roots; sInterpHaveDt = v->haveDt; sInterpHaveCam = v->haveCam;
    agreed = v->agreed; bonesInView = v->bonesInView; jumped = v->jumped; nscreens = v->nscreens;
    memcpy(screens, v->screens, sizeof(v->screens));
}

/* For the pieces (interp_build_verts): what is known of the camera of view `id`. 0 = the view has no in-between
   picture this tick (a cut in it): its pieces stay this picture's. */
static int interp_view_select(uint32_t id) {
    int k;

    if (sInterpViewLoaded >= 0 && sInterpViews[sInterpViewLoaded].id == id) {
        return !sInterpViews[sInterpViewLoaded].cut;
    }
    for (k = 0; k < sInterpViewCount; k++) {
        if (sInterpViews[k].id == id) {
            interp_view_load(&sInterpViews[k]);
            sInterpViewLoaded = k;
            return !sInterpViews[k].cut;
        }
    }
    /* a view without any block of a vertex program (the HUD's rectangle): no camera */
    sInterpHaveD = sInterpHaveDt = sInterpRoots = sInterpHaveCam = 0;
    sInterpCamMove = 0.0f;
    sInterpViewLoaded = -1;
    return 1;
}

static int interp_build(float t, int first) {
    uint32_t i;
    int k, okAny = 0, cutAny = 0, okScenery = 0;

    if (gsVuUniCount == 0 || sInterpPrevCount == 0) {
        return 0;
    }
    memcpy(sInterpBlend, gsVuUni, gsVuUniCount * sizeof(Vu0Uniform));
    if (first) {
        sInterpViewCount = 0;
        for (i = 0; i < gsVuUniCount; i++) {
            if (sInterpSig[i] == 0) {
                continue;
            }
            for (k = 0; k < sInterpViewCount && sInterpViews[k].id != sInterpBlkView[i]; k++) {
            }
            if (k == sInterpViewCount) {
                if (sInterpViewCount == INTERP_MAX_VIEWS) {
                    sInterpBlkView[i] = sInterpViews[0].id; /* (more views than there is room for: with the first) */
                    k = 0;
                } else {
                    memset(&sInterpViews[k], 0, sizeof(sInterpViews[k]));
                    sInterpViews[k].id = sInterpBlkView[i];
                    sInterpViewCount++;
                }
            }
            sInterpViews[k].scenery |= (sInterpKind[i] >> 6) == 2;
        }
    }
    for (k = 0; k < sInterpViewCount; k++) {
        InterpViewState *v = &sInterpViews[k];
        sInterpView = v->id;
        if (first) {
            sInterpWasCut = 0;
            sInterpHaveD = sInterpHaveDt = sInterpRoots = sInterpHaveCam = 0;
            sInterpCamMove = 0.0f;
            v->ok = interp_build_view(t, 1);
            v->cut = sInterpWasCut;
            interp_view_save(v);
        } else if (v->ok) {
            interp_view_load(v);
            interp_build_view(t, 0);
            interp_view_save(v);
        }
        okAny |= v->ok;
        cutAny |= v->cut;
        okScenery |= v->ok && v->scenery;
    }
    sInterpViewLoaded = -1;
    /* a cut where no view with scenery goes on: no in-between picture at all (the shots of a transformation) */
    return okAny && !(cutAny && !okScenery);
}

/* ---- the primitives the game transformed itself (effects, beams, dust, the HUD): Vtx in GS pixels ----
 * They have no matrix to blend, so their vertices are: each triangle of this picture is paired with a triangle of
 * the previous picture that is drawn the same way (texture, pipeline, target) and lies nearest, looked for around
 * the same place in the run of such triangles (particles keep their order while others are born and die). A
 * triangle whose nearest partner is far away keeps this picture's position (a beam's tip, a new spark, a cut).
 * 2D art (sprites with whole-texel coordinates: HUD, text) must also show the same piece of its texture, or a
 * changing text would slide from the old letters' places. */
typedef struct InterpPrim {
    uint32_t sig, first; /* first: index of its first vertex */
    uint32_t kind;       /* sig without the number of triangles: how it is drawn */
    uint32_t base;       /* kind without the texture (interp_kinds_follow) */
    uint32_t view;       /* the view it is drawn in (INTERP_SCISSOR_ID) */
    uint8_t flat2d, tris; /* tris: how many triangles the piece has (a quad: 2) */
} InterpPrim;
#define INTERP_PIECE_MAX 16 /* triangles of one piece (a longer strip is cut into several) */
#define INTERP_MAX_PRIMS (MAX_VERTS / 3)
#define INTERP_WINDOW 48      /* triangles before and after the same place in the run */
#define INTERP_FAR 90.0f      /* GS pixels a vertex may move in a tick and still be blended */
#define INTERP_FAR_2D 5.0f    /* the same for 2D art (HUD, text) */
static Vtx *sInterpPrevVerts, *sInterpBlendVerts;
static uint32_t sInterpPrevVertsCapacity, sInterpBlendVertsCapacity;
static InterpPrim *sInterpPrevPrims, *sInterpPrims;
static uint32_t sInterpPrevPrimCapacity, sInterpPrimCapacity;
static uint32_t sInterpPrevPrimCount, sInterpPrimCount, sInterpPrevVertCount;
static uint8_t *sInterpPrimUsed;
static uint32_t sInterpPrimUsedCapacity;
static unsigned gInterpTris, gInterpTrisBlended, gInterpTrisCamera;

/* The previous picture only needs its actual vertex count. The working picture
   also needs room for the wall geometry appended by interp_wall_into_locked(). */
static int interp_prim_reserve(InterpPrim **buffer, uint32_t *capacity, uint32_t count) {
    InterpPrim *p;
    uint32_t next;
    if (count > INTERP_MAX_PRIMS) return 0;
    if (count <= *capacity) return 1;
    next = *capacity ? *capacity : 64u;
    while (next < count) {
        if (next > INTERP_MAX_PRIMS / 2u) { next = INTERP_MAX_PRIMS; break; }
        next *= 2u;
    }
    p = (InterpPrim *)realloc(*buffer, (size_t)next * sizeof(InterpPrim));
    if (p == NULL) return 0;
    *buffer = p;
    *capacity = next;
    return 1;
}

static void *interp_buffer_shrink(void *buffer, uint32_t *capacity, uint32_t needed, size_t itemSize) {
    void *p;
    if (buffer == NULL) return NULL;
    if (needed == 0) needed = 1;
    if (needed >= *capacity) return buffer;
    p = realloc(buffer, (size_t)needed * itemSize);
    if (p != NULL) *capacity = needed;
    return p != NULL ? p : buffer;
}

static int interp_vertex_reserve(Vtx **buffer, uint32_t *capacity, uint32_t count) {
    Vtx *p;
    if (count == 0) {
        count = 1;
    }
    if (count > MAX_VERTS) {
        return 0;
    }
    if (count <= *capacity) {
        return 1;
    }
    p = (Vtx *)realloc(*buffer, (size_t)count * sizeof(Vtx));
    if (p == NULL) {
        return 0;
    }
    *buffer = p;
    *capacity = count;
    return 1;
}

/* A clipped source triangle can become an eight-corner polygon after the five
   wall clipping planes, hence at most six output triangles (18 vertices).
   Each wall quad is submitted as two source triangles. The wall path can emit
   a ring entry in up to four distinct views, so account for all four. Count
   every retained entry conservatively to keep the destination safely sized. */
static uint32_t interp_wall_vertex_reserve_locked(void) {
    uint32_t available, first, i;
    uint64_t extra = 0;
    available = sWallSeq < WALL_RING ? sWallSeq : WALL_RING;
    first = sWallSeq - available;
    for (i = 0; i < available; i++) {
        const WallMesh *m = &sWallRing[(first + i) % WALL_RING];
        if (m->nq > 0 && m->nq <= 15) {
            extra += (uint64_t)(uint32_t)m->nq * 144u;
        }
    }
    if (gsVertCount >= MAX_VERTS) {
        return 0;
    }
    if (extra > (uint64_t)(MAX_VERTS - gsVertCount)) {
        extra = MAX_VERTS - gsVertCount;
    }
    return (uint32_t)extra;
}

static uint32_t interp_wall_vertex_reserve(void) {
    uint32_t extra;
    pthread_mutex_lock(&sWallLock);
    extra = interp_wall_vertex_reserve_locked();
    pthread_mutex_unlock(&sWallLock);
    return extra;
}

/* Where a vertex the game transformed itself was one picture earlier if the thing it belongs to stood still: back to
   clip space (its q is 1 / w), through the camera's change, and to pixels again. 0 = it cannot be said. */
static int interp_reproject_with(const float *D, const Vtx *v, float *x, float *y, float *z) {
    float w, c[4], p[4], zs, zadd;
    int i;

    if (!(v->q > 1e-20f) || !(v->q < 1e20f)) {
        return 0;
    }
    /* The depth the game gave the corner: what put() stored is that plus a half and the lead (GS_Z_LEAD). Taken as
       it is, a far corner (depth about 1000 of 16 million, where one step is a long way) was put back in the world
       well in front of where it is, and the camera's sideways movement then moved it too far: a distant waterfall
       jumped sideways in every in-between picture (found by the user). */
    zadd = depth_frac() ? 0.0f : 0.5f;
    zs = v->z * sInterpZMax - zadd;
    if (getenv("BT3_INTERP_ZRAW") != NULL) { /* (testing: the stored depth as it is, the fault this corrects) */
        zs += zadd;
        zadd = 0.0f;
    } else if (!depth_frac() && zs < sInterpZMax - (float)GS_Z_LEAD) {
        zs -= (float)GS_Z_LEAD;
        zadd += (float)GS_Z_LEAD;
    }
    w = 1.0f / v->q;
    c[0] = (v->x + sInterpOffX) * w;
    c[1] = (v->y + sInterpOffY) * w;
    c[2] = zs * w;
    c[3] = w;
    for (i = 0; i < 4; i++) {
        p[i] = D[i] * c[0] + D[4 + i] * c[1] + D[8 + i] * c[2] + D[12 + i] * c[3];
    }
    if (!(p[3] > w * 0.05f)) { /* behind the eye then, or nearly */
        return 0;
    }
    *x = p[0] / p[3] - sInterpOffX;
    *y = p[1] / p[3] - sInterpOffY;
    *z = (p[2] / p[3] + zadd) / sInterpZMax; /* (stored the way put() stores it) */
    return 1;
}

static int interp_reproject(const Vtx *v, float *x, float *y, float *z) {
    return interp_reproject_with(sInterpD, v, x, y, z);
}

static int sInterpTrust; /* the piece is of a kind known to stand still in the world: no further questions */
/* Moves a piece by the camera's change. 0 = not possible (it keeps this picture's place). */
static int interp_piece_camera(const InterpPrim *c, float t) {
    const Vtx *cv = &gsVerts[c->first];
    Vtx *ov = &sInterpBlendVerts[c->first];
    float x[INTERP_PIECE_MAX * 3], y[INTERP_PIECE_MAX * 3], z[INTERP_PIECE_MAX * 3];
    int k, nv = c->tris * 3;

    if (!sInterpTrust) {   /* Not what faces the screen flat (every corner at the same depth: a banner, a flash, a sprite of the HUD
           drawn with perspective numbers): that is laid onto the screen, not standing in the world. (The "Fight!"
           banner slid down with the camera.) */
        float q0 = cv[0].q, q1 = q0;
        for (k = 1; k < nv; k++) {
            if (cv[k].q < q0) { q0 = cv[k].q; }
            if (cv[k].q > q1) { q1 = cv[k].q; }
        }
        if (!(q1 - q0 > q1 * 1e-4f)) {
            return 0;
        }
    }
    for (k = 0; k < nv; k++) {
        if (!interp_reproject(&cv[k], &x[k], &y[k], &z[k]) || fabsf(x[k] - cv[k].x) > 40.0f + 3.0f * sInterpCamMove || fabsf(y[k] - cv[k].y) > 40.0f + 3.0f * sInterpCamMove) {
            return 0;
        }
    }
    if (!sInterpTrust) {
        /* Is that where such a thing was? The camera's change is in the scenery's projection; a piece drawn through
           another one (what belongs to a fighter: its dust, its aura, the dark sheet of a close-up) comes out
           anywhere, also over the whole screen (seen: a grey veil over one in-between picture). So the previous
           picture must have had a piece drawn the same way roughly where this one is said to have been. (Roughly:
           the sky's panels are cut off at the screen's edge differently in every picture.) */
        float x0 = x[0], x1 = x0, y0 = y[0], y1 = y0, area;
        uint32_t j;
        int found = 0;

        for (k = 1; k < nv; k++) {
            if (x[k] < x0) { x0 = x[k]; } if (x[k] > x1) { x1 = x[k]; }
            if (y[k] < y0) { y0 = y[k]; } if (y[k] > y1) { y1 = y[k]; }
        }
        area = (x1 - x0) * (y1 - y0);
        for (j = 0; j < sInterpPrevPrimCount && !found; j++) {
            const InterpPrim *q = &sInterpPrevPrims[j];
            const Vtx *pv;
            float a0, a1, b0, b1, ix, iy, parea;
            int n2, m;
            if (q->kind != c->kind) {
                continue;
            }
            pv = &sInterpPrevVerts[q->first];
            n2 = q->tris * 3;
            a0 = a1 = pv[0].x;
            b0 = b1 = pv[0].y;
            for (m = 1; m < n2; m++) {
                if (pv[m].x < a0) { a0 = pv[m].x; } if (pv[m].x > a1) { a1 = pv[m].x; }
                if (pv[m].y < b0) { b0 = pv[m].y; } if (pv[m].y > b1) { b1 = pv[m].y; }
            }
            ix = (x1 < a1 ? x1 : a1) - (x0 > a0 ? x0 : a0);
            iy = (y1 < b1 ? y1 : b1) - (y0 > b0 ? y0 : b0);
            parea = (a1 - a0) * (b1 - b0);
            /* the two cover much the same part of the screen (a sheet of dust near the camera overlaps anything) */
            found = ix > 0.0f && iy > 0.0f && ix * iy > 0.35f * (area > parea ? area : parea);
        }
        if (!found) {
            return 0;
        }
    }
    for (k = 0; k < nv; k++) {
        float xt, yt, zt;
        if (sInterpHaveDt && interp_reproject_with(sInterpDt, &cv[k], &xt, &yt, &zt)) {
            ov[k].x = xt; /* where the camera, part of its way, sees the corner */
            ov[k].y = yt;
            ov[k].z = zt;
        } else {
            ov[k].x = x[k] + (cv[k].x - x[k]) * t;
            ov[k].y = y[k] + (cv[k].y - y[k]) * t;
            ov[k].z = z[k] + (cv[k].z - z[k]) * t;
        }
    }
    return 1;
}
static unsigned gInterpWhy[5]; /* no like-drawn triangle before; all too far; 2D with another piece of texture; standing still; (spare) */

static int interp_prim_cmp(const void *a, const void *b) {
    const InterpPrim *x = a, *y = b;
    return x->sig != y->sig ? (x->sig < y->sig ? -1 : 1) : x->first < y->first ? -1 : x->first > y->first;
}

/* The triangles of the recorded frame's own-transformed draws, sorted by how they are drawn and then by order. */
static int interp_prims(InterpPrim **out, uint32_t *capacity, uint32_t *result) {
    uint32_t n, k, count = 0;

    for (n = 0; n < gsDrawCount; n++) {
        const GsDraw *d = &gsDraws[n];
        uint32_t role;

        /* Not the passes that draw one buffer into another (the glow's and the explosions' smaller copies, the
           blur): their rectangles are in the coordinates of whichever buffer they fill, and a rectangle of one pass
           blended with that of another is a square of garbage. They stay this picture's. */
        if (d->vu != 0 || d->native != 0 || d->count % 3 != 0 || d->tex_is_target) {
            continue;
        }
        /* Which buffer it draws into, in a way that is the same next picture: the game shows its two frame buffers
           in turn, so "the picture's own buffer" is one role; any other buffer is itself. */
        role = d->target >= 0 && d->target < gsTargetCount && gGsMainFbp >= 0 && gsTargets[d->target].fbp == (uint32_t)gGsMainFbp
                   ? 0u : 1u + (d->target >= 0 && d->target < gsTargetCount ? gsTargets[d->target].fbp : 0x3FFu);
        /* The unit that is paired and moved is a PIECE: triangles that follow each other and share an edge (the two
           halves of a sprite or of a puff of smoke, a strip). Paired one triangle at a time, the halves of a quad
           found different partners and the quad came apart into wedges (seen in every explosion). */
        for (k = 0; k + 3 <= d->count && count < INTERP_MAX_PRIMS;) {
            uint32_t tris = 1;
            while (k + (tris + 1) * 3 <= d->count && tris < INTERP_PIECE_MAX) {
                const Vtx *a = &gsVerts[d->first + k + (tris - 1) * 3], *b = a + 3;
                int shared = 0, x, y;
                for (x = 0; x < 3; x++) {
                    for (y = 0; y < 3; y++) {
                        if (a[x].x == b[y].x && a[x].y == b[y].y) {
                            shared++;
                            break;
                        }
                    }
                }
                if (shared < 2) {
                    break;
                }
                tris++;
            }
            if (!interp_prim_reserve(out, capacity, count + 1u)) return 0;
            (*out)[count].view = INTERP_SCISSOR_ID(d);
            (*out)[count].sig = ((uint32_t)d->tex * 2654435761u) ^ ((uint32_t)d->pipeline * 40503u) ^ (role * 0x9E3779B1u) ^ (tris * 0x85EBCA6Bu) ^ ((*out)[count].view * 0xC2B2AE35u);
            (*out)[count].kind = ((uint32_t)d->tex * 2654435761u) ^ ((uint32_t)d->pipeline * 40503u) ^ (role * 0x9E3779B1u) ^ ((*out)[count].view * 0xC2B2AE35u);
            (*out)[count].base = ((uint32_t)d->pipeline * 40503u) ^ (role * 0x9E3779B1u) ^ ((*out)[count].view * 0xC2B2AE35u);
            (*out)[count].first = d->first + k;
            (*out)[count].flat2d = d->misc[3] != 0.0f;
            (*out)[count].tris = (uint8_t)tris;
            count++;
            k += tris * 3;
        }
    }
    if (count > 1) qsort(*out, count, sizeof(InterpPrim), interp_prim_cmp);
    *result = count;
    return 1;
}

/* Which kinds of piece stand still in the world, asked corner by corner and once a tick: a kind does if most of a
   sample of its corners, taken back by the camera's change, lie on corners of the same kind in the previous picture.
   (Asked piece by piece it missed what is cut into pieces differently in every picture: the sheets of a waterfall,
   long strips that are cut at the screen's edge. Their pieces were paired by nearness with other parts of the
   sheet and the fall was pinched or grew a wedge in the in-between pictures.) */
#define INTERP_MAX_KINDS 512
static struct { uint32_t kind, count, seen, tested, landed; uint8_t flat, isStatic; } sInterpKinds[INTERP_MAX_KINDS];
static uint32_t sInterpKindCount;
static uint32_t *sInterpPrevByKind;
static uint32_t sInterpPrevByKindCapacity;

/* Keep only the previous-picture index entries that this scene actually needs.
   The interpolation primitive limit remains unchanged. */
static int interp_bykind_reserve(uint32_t count) {
    uint32_t *p;
    if (count <= sInterpPrevByKindCapacity) {
        return 1;
    }
    p = (uint32_t *)realloc(sInterpPrevByKind, (size_t)count * sizeof(uint32_t));
    if (p == NULL) {
        return 0;
    }
    sInterpPrevByKind = p;
    sInterpPrevByKindCapacity = count;
    return 1;
}

static int interp_bykind_cmp(const void *a, const void *b) {
    uint32_t x = sInterpPrevPrims[*(const uint32_t *)a].kind, y = sInterpPrevPrims[*(const uint32_t *)b].kind;
    return x < y ? -1 : x > y;
}

static int interp_kind_find(uint32_t kind, int add) {
    uint32_t k;

    for (k = 0; k < sInterpKindCount; k++) {
        if (sInterpKinds[k].kind == kind) {
            return (int)k;
        }
    }
    if (!add || sInterpKindCount == INTERP_MAX_KINDS) {
        return -1;
    }
    memset(&sInterpKinds[sInterpKindCount], 0, sizeof(sInterpKinds[0]));
    sInterpKinds[sInterpKindCount].kind = kind;
    return (int)sInterpKindCount++;
}

/* A surface whose texture is another one this tick (a waterfall's water is a few pictures shown in turn; a texture
   put into GS memory again) is a kind that was not there a tick ago, and the kind it was is gone. Nothing of it was
   found in the previous picture then, so all of it stayed where this tick has it while the scenery around it was
   drawn part of the way: a distant waterfall a camera's step to the side for one in-between picture in about
   twenty-five (found by the user, on a video of his screen). The previous picture's pieces of the kind that is
   gone are given the new kind's name, where the two are drawn the same way but for the texture. */
static void interp_kinds_follow(void) {
    enum { MAXK = 512 };
    static uint32_t ck[MAXK], cb[MAXK], pk[MAXK], pb[MAXK];
    uint32_t nc = 0, np = 0, i, j, changed = 0;

    for (i = 0; i < sInterpPrimCount; i++) {
        for (j = 0; j < nc && ck[j] != sInterpPrims[i].kind; j++) {
        }
        if (j == nc && nc < MAXK) {
            ck[nc] = sInterpPrims[i].kind;
            cb[nc++] = sInterpPrims[i].base;
        }
    }
    for (i = 0; i < sInterpPrevPrimCount; i++) {
        for (j = 0; j < np && pk[j] != sInterpPrevPrims[i].kind; j++) {
        }
        if (j == np && np < MAXK) {
            pk[np] = sInterpPrevPrims[i].kind;
            pb[np++] = sInterpPrevPrims[i].base;
        }
    }
    for (i = 0; i < nc; i++) {
        uint32_t take = np, a;
        for (j = 0; j < np && pk[j] != ck[i]; j++) {
        }
        if (j < np) {
            continue; /* it was there */
        }
        for (j = 0; j < np; j++) { /* one that is gone, drawn the same way; only if there is exactly one such */
            if (pb[j] != cb[i]) {
                continue;
            }
            for (a = 0; a < nc && ck[a] != pk[j]; a++) {
            }
            if (a < nc) {
                continue; /* (still there) */
            }
            if (take != np) {
                take = np + 1;
                break;
            }
            take = j;
        }
        if (take < np) {
            for (a = 0; a < sInterpPrevPrimCount; a++) {
                if (sInterpPrevPrims[a].kind == pk[take]) {
                    sInterpPrevPrims[a].kind = ck[i];
                    sInterpPrevPrims[a].sig = ck[i] ^ ((uint32_t)sInterpPrevPrims[a].tris * 0x85EBCA6Bu);
                }
            }
            pk[take] = ck[i];
            changed = 1;
        }
    }
    if (changed) {
        qsort(sInterpPrevPrims, sInterpPrevPrimCount, sizeof(InterpPrim), interp_prim_cmp);
    }
}

static void interp_static_kinds(void) {
    uint32_t i, j;

    sInterpKindCount = 0;
    if (sInterpPrevPrimCount == 0) {
        return;
    }
    if (!interp_bykind_reserve(sInterpPrevPrimCount)) {
        return; /* This classification is optional; the normal interpolation path remains available. */
    }
    for (i = 0; i < sInterpPrevPrimCount; i++) {
        sInterpPrevByKind[i] = i;
    }
    qsort(sInterpPrevByKind, sInterpPrevPrimCount, sizeof(uint32_t), interp_bykind_cmp);
    for (i = 0; i < sInterpPrimCount; i++) {
        int e = interp_kind_find(sInterpPrims[i].kind, 1);
        if (e >= 0) {
            sInterpKinds[e].count++;
            sInterpKinds[e].flat |= sInterpPrims[i].flat2d;
        }
    }
    for (i = 0; i < sInterpPrimCount; i++) {
        const InterpPrim *c = &sInterpPrims[i];
        int e = interp_kind_find(c->kind, 0), k, nv = c->tris * 3;
        uint32_t stride, a, b;
        if (e < 0 || sInterpKinds[e].flat) {
            continue;
        }
        if (!interp_view_select(c->view) || !sInterpHaveD) { /* (its view's camera; none, or a cut there: not asked) */
            continue;
        }
        stride = sInterpKinds[e].count / 16 + 1;
        if (sInterpKinds[e].seen++ % stride != 0) {
            continue;
        }
        /* the previous picture's pieces of the kind: a range of the list sorted by kind */
        a = 0;
        b = sInterpPrevPrimCount;
        while (a < b) {
            uint32_t m = (a + b) / 2;
            if (sInterpPrevPrims[sInterpPrevByKind[m]].kind < c->kind) { a = m + 1; } else { b = m; }
        }
        for (k = 0; k < nv; k += 2) { /* (every other corner) */
            const Vtx *cv = &gsVerts[c->first + k];
            float px, py, pz;
            int found = 0;
            if (!interp_reproject(cv, &px, &py, &pz)) {
                continue;
            }
            sInterpKinds[e].tested++;
            for (j = a; j < sInterpPrevPrimCount && !found; j++) {
                const InterpPrim *q = &sInterpPrevPrims[sInterpPrevByKind[j]];
                const Vtx *pv = &sInterpPrevVerts[q->first];
                int m, n2 = q->tris * 3;
                if (q->kind != c->kind) {
                    break;
                }
                for (m = 0; m < n2; m++) {
                    if (fabsf(pv[m].x - px) <= 1.0f && fabsf(pv[m].y - py) <= 1.0f) {
                        found = 1;
                        break;
                    }
                }
            }
            sInterpKinds[e].landed += found;
        }
    }
    for (i = 0; i < sInterpKindCount; i++) {
        sInterpKinds[i].isStatic = sInterpKinds[i].tested >= 2 && sInterpKinds[i].landed * 10 >= sInterpKinds[i].tested * 6;
    }
}

/* ---- the wall at the edge of the map in an in-between picture ------------------------------------------------
 * The wall is not scenery: the game builds it anew every tick as a patch of 6 x 4 points on the map's cylinder,
 * centred on the fighter's bearing and height (EftBound_BuildWall), with a texture that is laid out in the world
 * and scrolls, and cuts its triangles off at the edges of the view before the GS gets them. As pieces moved by the
 * camera's change it tore: the patch travels with the fighter, and its cut pieces are different ones every tick
 * (two attempts on the pieces, "none moves if one cannot" and "all move if most can", both looked worse). So the
 * game hands over the patch itself (Port_WallMesh), and an in-between picture gets the patch part of the way
 * between the two ticks' (points, texture coordinates, colours), seen by the camera part of its way: the tick's
 * own wall triangles are taken out of that picture and these put in their place.
 * The points go through the tick's own world-to-screen matrix and then the camera's change for the part of the
 * way (sInterpDt), which is how every other piece of scenery gets there. Only the plane in front of the eye is
 * cut here; the screen's edges are the GPU's. */
static struct { uint32_t draw, first, count; } sWallPatch[WALL_MAX];
static int sWallPatches;

typedef struct WallPt { float p[4], s, t, col[4]; } WallPt;

static void wall_lerp_pt(WallPt *o, const WallPt *a, const WallPt *b, float k) {
    int i;
    for (i = 0; i < 4; i++) {
        o->p[i] = a->p[i] + (b->p[i] - a->p[i]) * k;
        o->col[i] = a->col[i] + (b->col[i] - a->col[i]) * k;
    }
    o->s = a->s + (b->s - a->s) * k;
    o->t = a->t + (b->t - a->t) * k;
}

/* One triangle of the patch (already at its part of the way, in the world): through the matrices, cut at the eye's
   plane, written as up to two triangles. Returns the vertices written. */
static uint32_t wall_tri(Vtx *out, uint32_t room, const WallMesh *m, const WallPt *w3, float wNear, const float *Dt, float zBias) {
    WallPt in[3], poly[9];
    int i, k, n = 0;
    uint32_t made = 0;
    float fs = (float)(int)w3[0].s, ft = (float)(int)w3[0].t; /* (the game takes the first corner's whole repeats off all three) */

    for (i = 0; i < 3; i++) {
        float c[4];
        in[i] = w3[i];
        in[i].s -= fs;
        in[i].t -= ft;
        for (k = 0; k < 4; k++) {
            c[k] = m->S[k] * w3[i].p[0] + m->S[4 + k] * w3[i].p[1] + m->S[8 + k] * w3[i].p[2] + m->S[12 + k];
        }
        for (k = 0; k < 4; k++) {
            in[i].p[k] = Dt[k] * c[0] + Dt[4 + k] * c[1] + Dt[8 + k] * c[2] + Dt[12 + k] * c[3];
        }
    }
    /* Cut as the game cuts it (EftGfx_DrawPolyScaledZ: five planes, before the division): at the eye's plane and
       at the edges of the view with its margin (seen in what reaches the GS: x from -29.69 to 541.69, y from -26
       to 474). Not only for the eye's plane: the GS shades a triangle straight across the screen, so where the
       corners are decides the colours in between. Left whole, with corners far outside, the wall came out a
       little brighter towards the top than the game's own (the test BT3_INTERP_WALLTEST showed it). */
    n = 3;
    memcpy(poly, in, sizeof(in));
    for (k = 0; k < 5 && n >= 3; k++) {
        WallPt next[9];
        float dist[9];
        int m2 = 0;
        for (i = 0; i < n; i++) {
            const float *q = poly[i].p;
            dist[i] = k == 0 ? q[3] - wNear :
                      k == 1 ? q[0] - (sInterpOffX - 29.69f) * q[3] :
                      k == 2 ? (sInterpOffX + 541.69f) * q[3] - q[0] :
                      k == 3 ? q[1] - (sInterpOffY - 26.0f) * q[3] : (sInterpOffY + 474.0f) * q[3] - q[1];
        }
        for (i = 0; i < n; i++) {
            int j = (i + 1) % n;
            if (dist[i] >= 0.0f) {
                next[m2++] = poly[i];
            }
            if ((dist[i] >= 0.0f) != (dist[j] >= 0.0f)) {
                wall_lerp_pt(&next[m2++], &poly[i], &poly[j], dist[i] / (dist[i] - dist[j]));
            }
        }
        n = m2;
        memcpy(poly, next, sizeof(WallPt) * (size_t)n);
    }
    for (i = 2; i < n && made + 3 <= room; i++) {
        const WallPt *tri[3] = {&poly[0], &poly[i - 1], &poly[i]};
        for (k = 0; k < 3; k++) {
            const WallPt *v = tri[k];
            Vtx *o = &out[made++];
            float q = 1.0f / v->p[3], z = v->p[2] * q;
            int ch;
            uint8_t bytes[4];
            z += zBias + (float)GS_Z_LEAD; /* (the lead every piece the game transforms itself has: put()) */
            z = z < 0.0f ? 0.0f : z > sInterpZMax - 1.0f ? sInterpZMax - 1.0f : z;
            for (ch = 0; ch < 4; ch++) {
                float cc = v->col[ch] < 0.0f ? 0.0f : v->col[ch] > 255.0f ? 255.0f : v->col[ch];
                bytes[ch] = (uint8_t)cc;
            }
            o->x = v->p[0] * q - sInterpOffX;
            o->y = v->p[1] * q - sInterpOffY;
            o->z = (floorf(z) + 0.5f) / sInterpZMax;
            o->s = v->s * q * sWallUs;
            o->t = v->t * q * sWallVs;
            o->q = q;
            o->r = bytes[0]; o->g = bytes[1]; o->b = bytes[2]; o->a = bytes[3];
        }
    }
    return made;
}

static void interp_wall_restore(void) {
    while (sWallPatches > 0) {
        sWallPatches--;
        gsDraws[sWallPatch[sWallPatches].draw].first = sWallPatch[sWallPatches].first;
        gsDraws[sWallPatch[sWallPatches].draw].count = sWallPatch[sWallPatches].count;
    }
    /* (not the vertex count: the back end has emptied the lists, and the tick's own counts are put back for its
       real picture by interp_counts_restore; a count left here read as "the game has drawn already" and the tick's
       real picture and its being remembered were dropped) */
}

static void interp_wall_into(float t, Vtx *buf, int test);

static void interp_wall(float t) {
    interp_wall_into(t, sInterpBlendVerts, getenv("BT3_INTERP_WALLTEST") != NULL);
}

/* The tick's real picture, while in-between pictures are shown: its wall drawn the same way, at the tick itself. */
static void interp_wall_real(void) {
    if (getenv("BT3_INTERP_WALLGAME") == NULL) { /* (the switch: the game's own triangles in the real picture, to compare) */
        interp_wall_into(1.0f, gsVerts, 1);
    }
}

static void interp_wall_into_locked(float t, Vtx *buf, int test);
static void interp_wall_into(float t, Vtx *buf, int test) {
    pthread_mutex_lock(&sWallLock);
    if (buf == sInterpBlendVerts) {
        uint32_t extra = interp_wall_vertex_reserve_locked();
        uint32_t needed = gsVertCount + extra;
        if (!interp_vertex_reserve(&sInterpBlendVerts, &sInterpBlendVertsCapacity, needed)) {
            pthread_mutex_unlock(&sWallLock);
            return; /* Keep the already-built scene; wall interpolation is optional. */
        }
        buf = sInterpBlendVerts; /* realloc may have moved the working buffer. */
    }
    interp_wall_into_locked(t, buf, test);
    pthread_mutex_unlock(&sWallLock);
}
static void interp_wall_into_locked(float t, Vtx *buf, int test) {
    static const float kSame[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    /* BT3_INTERP_WALLTEST=1 (with BT3_INTERP_ONLY): the patch as it is at the tick itself, seen by the tick's own
       camera. The picture must then be the game's own picture of the tick: the test that what is drawn here is
       what the game draws. */
    const float *Dt = test ? kSame : sInterpDt;
    uint32_t ids[4], n;
    int idx0[4], nids = 0, k, i;

    if (test) {
        t = 1.0f;
    }

    sWallPatches = 0;
    if (getenv("BT3_INTERP_WALLLOG") != NULL && sWallSeq != 0) {
        uint32_t wd = 0, wv = 0;
        for (n = 0; n < gsDrawCount; n++) {
            if (gsDraws[n].wall) { wd++; wv += gsDraws[n].count; }
        }
        fprintf(stderr, "wall: frame %u: %d patches handed over so far, %u draws with %u vertices are the wall's (tex0 %llx)\n", gGsFrame, (int)sWallSeq, wd, wv, (unsigned long long)sWallTex0);
    }
    if (sWallSeq == 0 || getenv("BT3_INTERP_NOWALL") != NULL) {
        return;
    }
    for (n = 0; n < gsDrawCount; n++) { /* the views the wall is drawn in, the left one first */
        const GsDraw *d = &gsDraws[n];
        uint32_t id;
        if (!d->wall || d->vu || d->native || d->count < 3) {
            continue;
        }
        id = INTERP_SCISSOR_ID(d);
        for (k = 0; k < nids && ids[k] != id; k++) {
        }
        if (k == nids && nids < 4) {
            for (i = nids; i > 0 && gsDraws[idx0[i - 1]].scissor[0] > d->scissor[0]; i--) {
                ids[i] = ids[i - 1];
                idx0[i] = idx0[i - 1];
            }
            ids[i] = id;
            idx0[i] = (int)n;
            nids++;
        }
    }
    for (k = 0; k < nids; k++) {
        Vtx *out = &buf[gsVertCount];
        uint32_t room = MAX_VERTS - gsVertCount, made = 0;
        float wNear = 0.0f;
        int mi, first = -1, used = 0;

        if (!interp_view_select(ids[k]) || (!sInterpHaveDt && !test)) {
            continue; /* a cut, or no camera known: the wall stays this tick's */
        }
        for (n = 0; n < gsDrawCount; n++) { /* how near the game lets it come to the eye: the nearest corner it drew */
            const GsDraw *d = &gsDraws[n];
            uint32_t j;
            if (d->wall && !d->vu && !d->native && INTERP_SCISSOR_ID(d) == ids[k]) {
                for (j = 0; j < d->count; j++) {
                    float w = gsVerts[d->first + j].q > 0.0f ? 1.0f / gsVerts[d->first + j].q : 0.0f;
                    if (w > 0.0f && (wNear == 0.0f || w < wNear)) {
                        wNear = w;
                    }
                }
            }
        }
        if (!(wNear > 0.0f)) {
            continue;
        }
        for (mi = 0; mi < WALL_RING && mi < (int)sWallSeq; mi++) { /* from the newest back */
            const WallMesh *m = &sWallRing[(sWallSeq - 1 - (uint32_t)mi) % WALL_RING], *p = m;
            float cam[3];
            int q, c, pi;
            /* The game hands the patch over once per camera it draws for (both, in a two-player battle, also when
               only one view is shown): this picture's are those with the matrix its scenery is drawn with. Each
               once (the newest). */
            for (pi = 0; pi < (int)nscreens && memcmp(screens[pi], m->S, sizeof(m->S)) != 0; pi++) {
            }
            if (pi == (int)nscreens) {
                continue;
            }
            for (pi = 0; pi < mi; pi++) {
                const WallMesh *o = &sWallRing[(sWallSeq - 1 - (uint32_t)pi) % WALL_RING];
                if (o->key == m->key && o->culled == m->culled && memcmp(o->S, m->S, sizeof(m->S)) == 0) {
                    break;
                }
            }
            if (pi < mi) {
                continue;
            }
            used++;
            /* the same patch a tick before: the one handed over last before this one for the same camera */
            for (pi = mi + 1; pi < WALL_RING && pi < (int)sWallSeq; pi++) {
                const WallMesh *o = &sWallRing[(sWallSeq - 1 - (uint32_t)pi) % WALL_RING];
                if (o->key == m->key && o->second == m->second && o->culled == m->culled) {
                    p = o;
                    break;
                }
            }
            for (c = 0; c < 3; c++) {
                cam[c] = p->cam[c] + (m->cam[c] - p->cam[c]) * t;
            }
            for (q = 0; q < m->nq; q++) {
                WallPt w[4];
                int j;
                for (j = 0; j < 4; j++) {
                    int vi = m->idx[q][j];
                    const float *a, *b;
                    float as, at;
                    if (vi < 0 || vi >= 24) {
                        break;
                    }
                    a = p->v[vi];
                    b = m->v[vi];
                    as = a[8];
                    at = a[9];
                    /* (the texture's scroll starts again at a whole repeat: the same place, one further) */
                    if (b[8] - as > 0.5f) { as += 1.0f; } else if (b[8] - as < -0.5f) { as -= 1.0f; }
                    if (b[9] - at > 0.5f) { at += 1.0f; } else if (b[9] - at < -0.5f) { at -= 1.0f; }
                    for (c = 0; c < 3; c++) {
                        w[j].p[c] = a[c] + (b[c] - a[c]) * t;
                    }
                    w[j].p[3] = 1.0f;
                    w[j].s = as + (b[8] - as) * t;
                    w[j].t = at + (b[9] - at) * t;
                    for (c = 0; c < 4; c++) {
                        w[j].col[c] = a[12 + c] + (b[12 + c] - a[12 + c]) * t;
                    }
                }
                if (j < 4) {
                    continue;
                }
                if (m->culled) { /* only the quads that face the camera, as the game decides it */
                    float e1[3], e2[3], nrm[3], dv[3];
                    for (c = 0; c < 3; c++) {
                        e1[c] = w[1].p[c] - w[0].p[c];
                        e2[c] = w[2].p[c] - w[1].p[c];
                        dv[c] = w[1].p[c] - cam[c];
                    }
                    nrm[0] = e2[1] * e1[2] - e2[2] * e1[1];
                    nrm[1] = e2[2] * e1[0] - e2[0] * e1[2];
                    nrm[2] = e2[0] * e1[1] - e2[1] * e1[0];
                    if (!(nrm[0] * dv[0] + nrm[1] * dv[1] + nrm[2] * dv[2] < 0.0f)) {
                        continue;
                    }
                }
                {
                    WallPt ta[3] = {w[0], w[1], w[2]}, tb[3] = {w[2], w[1], w[3]};
                    /* Two fighters at the same stretch of the wall: two patches in one surface. In the game, which
                       of them a pixel shows over the other falls to the last bit of its depth, triangle by triangle;
                       drawn here the bits fall differently and the wall changed its shade in triangles from the real
                       picture to the in-between one. So each patch is drawn a few depth steps in front of the one
                       before it (every later one is then drawn over the earlier, everywhere), and the tick's real
                       picture gets the wall drawn this way too (interp_wall_real), so that the pictures agree. */
                    made += wall_tri(out + made, room - made, m, ta, wNear, Dt, 4.0f * (float)(WALL_RING - mi));
                    made += wall_tri(out + made, room - made, m, tb, wNear, Dt, 4.0f * (float)(WALL_RING - mi));
                }
            }
        }
        if (getenv("BT3_INTERP_WALLLOG") != NULL) {
            fprintf(stderr, "wall: frame %u view %d of %d: %d patches are this view's, %u vertices made, nearest w %.2f\n", gGsFrame, k, nids, used, made, wNear);
        }
        if (used == 0) {
            continue; /* none of the patches is this view's: its wall stays this tick's */
        }
        /* the tick's own wall triangles of this view give way: the first of its draws takes the new ones, the
           others (and the first, if there is nothing to show) are drawn as nothing */
        for (n = 0; n < gsDrawCount; n++) {
            GsDraw *d = &gsDraws[n];
            uint32_t j;
            if (!d->wall || d->vu || d->native || d->count < 3 || INTERP_SCISSOR_ID(d) != ids[k]) {
                continue;
            }
            if (first < 0 && made > 0 && sWallPatches < WALL_MAX) {
                first = (int)n;
                sWallPatch[sWallPatches].draw = n;
                sWallPatch[sWallPatches].first = d->first;
                sWallPatch[sWallPatches].count = d->count;
                sWallPatches++;
                d->first = gsVertCount;
                d->count = made;
                gsVertCount += made;
                continue;
            }
            for (j = 1; j < d->count; j++) {
                buf[d->first + j] = buf[d->first];
            }
        }
    }
}

static int interp_prim_used_reserve(uint32_t count) {
    uint8_t *p;
    if (count == 0) {
        count = 1; /* Keep memset's destination valid even for an empty previous picture. */
    }
    if (count <= sInterpPrimUsedCapacity) {
        return 1;
    }
    p = (uint8_t *)realloc(sInterpPrimUsed, (size_t)count);
    if (p == NULL) {
        return 0;
    }
    sInterpPrimUsed = p;
    sInterpPrimUsedCapacity = count;
    return 1;
}

static void interp_build_verts(float t) {
    uint32_t i, lo = 0;
    int staticKind = 0;
    static unsigned forFrame = ~0u;

    memcpy(sInterpBlendVerts, gsVerts, gsVertCount * sizeof(Vtx));
    if (!interp_prim_used_reserve(sInterpPrevPrimCount)) {
        return; /* Keep the current geometry; only the optional vertex matching is skipped. */
    }
    if (forFrame != gGsFrame) {
        forFrame = gGsFrame;
        interp_kinds_follow();
        interp_static_kinds();
    }

    memset(sInterpPrimUsed, 0, sInterpPrevPrimCount);
    for (i = 0; i < sInterpPrimCount;) {
        uint32_t sig = sInterpPrims[i].sig, end = i, pEnd, r;

        while (end < sInterpPrimCount && sInterpPrims[end].sig == sig) { end++; }
        while (lo < sInterpPrevPrimCount && sInterpPrevPrims[lo].sig < sig) { lo++; }
        pEnd = lo;
        while (pEnd < sInterpPrevPrimCount && sInterpPrevPrims[pEnd].sig == sig) { pEnd++; }
        if (!interp_view_select(sInterpPrims[i].view)) { /* a cut in this piece's view: it stays this picture's */
            i = end;
            lo = pEnd;
            continue;
        }
        gInterpTris += end - i;
        /* Is this kind of piece something that stands still in the world (the translucent wall at the edge of the
           map, drawn as a grid of like tiles; marks on the ground)? Then every piece of it goes by the camera's
           change, exactly. (Paired by nearness, a tile of the wall found its neighbour, and as the tiles shown
           change with where the fighters are, parts of the wall stood a tile off in the in-between pictures: a break
           across it that came and went.) It is known by this: taken back by the camera's change, the pieces land
           on pieces of the previous picture, corner for corner. Only asked while the camera moves: when it stands,
           everything would pass. */
        staticKind = 0;
        if (pEnd > lo && !sInterpPrims[i].flat2d && sInterpHaveD) { /* (also while the camera stands: what lands then did not move) */
            uint32_t stepS = (end - i) / 24 ? (end - i) / 24 : 1, tested = 0, okS = 0, rs, j;
            for (rs = 0; rs < end - i; rs += stepS) {
                const InterpPrim *c = &sInterpPrims[i + rs];
                const Vtx *cv = &gsVerts[c->first];
                float px[INTERP_PIECE_MAX * 3], py[INTERP_PIECE_MAX * 3], pz;
                int k, nv = c->tris * 3, can = 1, found = 0;
                for (k = 0; k < nv && can; k++) {
                    can = interp_reproject(&cv[k], &px[k], &py[k], &pz);
                }
                if (!can) {
                    continue;
                }
                tested++;
                for (j = lo; j < pEnd && !found; j++) {
                    const Vtx *pv = &sInterpPrevVerts[sInterpPrevPrims[j].first];
                    for (k = 0; k < nv; k++) {
                        if (fabsf(pv[k].x - px[k]) > 1.0f || fabsf(pv[k].y - py[k]) > 1.0f) {
                            break;
                        }
                    }
                    found = k == nv;
                }
                okS += found;
            }
            /* (half of them is enough: the tiles of the wall that are shown change from picture to picture, and
               the new ones have nothing to land on) */
            staticKind = okS >= 1 && okS * 2 >= tested;
            if (getenv("BT3_INTERP_DUMP") != NULL && (int)gGsFrame == atoi(getenv("BT3_INTERP_DUMP"))) {
                const InterpPrim *c = &sInterpPrims[i];
                const Vtx *cv = &gsVerts[c->first];
                float bx = 0.0f, by = 0.0f, bz = 0.0f, bd = 1e9f;
                int can = interp_reproject(&cv[0], &bx, &by, &bz);
                for (j = lo; j < pEnd; j++) {
                    const Vtx *pv = &sInterpPrevVerts[sInterpPrevPrims[j].first];
                    float dd = fabsf(pv[0].x - bx) + fabsf(pv[0].y - by);
                    if (dd < bd) { bd = dd; }
                }
                fprintf(stderr, "kind %08x tris %d: %u now, %u before; tested %u, landed %u; first corner %.1f,%.1f q %.5f -> by the camera %.1f,%.1f (%d), nearest first corner before %.1f away\n", c->kind, c->tris, end - i, pEnd - lo, tested, okS,
                        cv[0].x, cv[0].y, cv[0].q, bx, by, can, bd);
            }
        }
        {
            int e = interp_kind_find(sInterpPrims[i].kind, 0);
            int byCorners = e >= 0 && sInterpKinds[e].isStatic;
            if (getenv("BT3_INTERP_DUMP") != NULL && (int)gGsFrame == atoi(getenv("BT3_INTERP_DUMP")) && e >= 0) {
                fprintf(stderr, "  kind %08x by corners: %u pieces, %u corners tested, %u landed -> %d (by pieces %d)\n", sInterpPrims[i].kind, sInterpKinds[e].count, sInterpKinds[e].tested, sInterpKinds[e].landed, byCorners, staticKind);
            }
            if (byCorners && !staticKind) {
                /* all of them, also those with nothing like them before */
                uint32_t r3;
                sInterpTrust = 1;
                for (r3 = 0; r3 < end - i; r3++) {
                    if (interp_piece_camera(&sInterpPrims[i + r3], t)) {
                        gInterpTrisCamera++;
                        gInterpStatic++;
                    }
                }
                sInterpTrust = 0;
                i = end;
                lo = pEnd;
                continue;
            }
        }
        if (pEnd == lo) {
            gInterpWhy[0] += end - i;
            for (r = 0; sInterpHaveD && r < end - i; r++) {
                if (!sInterpPrims[i + r].flat2d && interp_piece_camera(&sInterpPrims[i + r], t)) {
                    gInterpTrisCamera++;
                }
            }
        }
        for (r = 0; pEnd > lo && r < end - i; r++) {
            const InterpPrim *c = &sInterpPrims[i + r];
            const Vtx *cv = &gsVerts[c->first];
            /* the same place in the previous run, counted from the nearer end (births and deaths happen at one) */
            uint32_t n = end - i, m = pEnd - lo;
            uint32_t at = r < n / 2 || n > m + r ? (r < m ? r : m - 1) : m - (n - r);
            uint32_t from = at > INTERP_WINDOW ? at - INTERP_WINDOW : 0, to = at + INTERP_WINDOW + 1 < m ? at + INTERP_WINDOW + 1 : m, j;
            int best = -1, k, sawFar = 0, sawUv = 0, nv = c->tris * 3, big = 0;
            float bestD = 0.0f, ex[INTERP_PIECE_MAX * 3], ey[INTERP_PIECE_MAX * 3];

            if (staticKind) {
                sInterpTrust = 1;
                if (interp_piece_camera(c, t)) {
                    gInterpTrisCamera++;
                    gInterpStatic++;
                }
                sInterpTrust = 0;
                continue;
            }

            /* Big pieces and pieces cut off at the edge of the screen are scenery the game transforms itself (the
               sky's panels): cut differently every picture, so "the nearest like piece" is another panel or another
               cut of it, and panels blended towards different partners leave streaks between them. They stand still
               in the world: the camera's change says exactly where each of their corners was. */
            if (!c->flat2d && sInterpHaveD) {
                float x0 = cv[0].x, x1 = x0, y0 = cv[0].y, y1 = y0;
                for (k = 1; k < nv; k++) {
                    if (cv[k].x < x0) { x0 = cv[k].x; } if (cv[k].x > x1) { x1 = cv[k].x; }
                    if (cv[k].y < y0) { y0 = cv[k].y; } if (cv[k].y > y1) { y1 = cv[k].y; }
                }
                if (x0 < -8.0f || y0 < -8.0f || x1 > 520.0f || y1 > 456.0f || (x1 - x0) * (y1 - y0) > 6000.0f) {
                    int okc = interp_piece_camera(c, t);
                    if (getenv("BT3_INTERP_DUMP") != NULL && (int)gGsFrame == atoi(getenv("BT3_INTERP_DUMP"))) {
                        fprintf(stderr, "big piece kind %08x tris %d at %.0f,%.0f..%.0f,%.0f q %.5f..%.5f: by the camera %d\n", c->kind, c->tris, x0, y0, x1, y1, cv[0].q, cv[nv - 1].q, okc);
                    }
                    if (okc) {
                        gInterpTrisCamera++;
                        continue;
                    }
                }
            }

            /* How far a partner may be: with room for what the camera does to the picture (while it turns fast,
               everything is far on the screen, and nothing was blended). Not by taking the camera's change out of
               each corner: effects that belong to a fighter are in the fighters' projection, which that change does
               not fit. */
            {
                float bx0 = cv[0].x, bx1 = bx0, by0 = cv[0].y, by1 = by0;
                for (k = 0; k < nv; k++) {
                    ex[k] = cv[k].x;
                    ey[k] = cv[k].y;
                    if (cv[k].x < bx0) { bx0 = cv[k].x; } if (cv[k].x > bx1) { bx1 = cv[k].x; }
                    if (cv[k].y < by0) { by0 = cv[k].y; } if (cv[k].y > by1) { by1 = cv[k].y; }
                }
                big = (bx1 - bx0) * (by1 - by0) > 25000.0f;
            }
            for (j = from; j < to; j++) {
                const Vtx *pv;
                float d = 0.0f, far = 0.0f;
                if (sInterpPrimUsed[lo + j]) {
                    continue;
                }
                pv = &sInterpPrevVerts[sInterpPrevPrims[lo + j].first];
                if (!big) { /* (or the partner is such a sheet) */
                    float bx0 = pv[0].x, bx1 = bx0, by0 = pv[0].y, by1 = by0;
                    for (k = 1; k < nv; k++) {
                        if (pv[k].x < bx0) { bx0 = pv[k].x; } if (pv[k].x > bx1) { bx1 = pv[k].x; }
                        if (pv[k].y < by0) { by0 = pv[k].y; } if (pv[k].y > by1) { by1 = pv[k].y; }
                    }
                    if ((bx1 - bx0) * (by1 - by0) > 25000.0f) {
                        continue;
                    }
                }
                for (k = 0; k < nv; k++) {
                    float dx = fabsf(pv[k].x - ex[k]), dy = fabsf(pv[k].y - ey[k]);
                    d += dx + dy;
                    if (dx > far) { far = dx; }
                    if (dy > far) { far = dy; }
                }
                /* 2D art moves only a little or not at all: the digits of a number that changes are the same few
                   glyphs in new places, and the nearest "same glyph" is a different digit of the old number (the
                   damage counter lost digits in the in-between pictures) */
                /* A piece that covers a large part of the screen (a sheet of dust or a flash near the camera) is
                   blended only if it hardly moved: half way between two such sheets is a veil over everything. */
                if (far > (c->flat2d ? INTERP_FAR_2D : big ? 12.0f : INTERP_FAR + 1.5f * sInterpCamMove)) {
                    sawFar = 1;
                    continue;
                }
                if (c->flat2d && (fabsf(pv[0].s - cv[0].s) > 0.01f || fabsf(pv[0].t - cv[0].t) > 0.01f || fabsf(pv[2].s - cv[2].s) > 0.01f ||
                                  fabsf(pv[2].t - cv[2].t) > 0.01f)) {
                    sawUv = 1;
                    continue;
                }
                if (best < 0 || d < bestD) {
                    best = (int)j;
                    bestD = d;

                }
            }
            if (best >= 0 && bestD > 4.0f * (float)nv) {
                /* The partner must want this piece too: if another piece of this picture lies clearly nearer to it,
                   it is that one's, and this piece has none (a tile of the sea that came into view, or one cut off
                   at the screen's edge into another number of triangles: paired with a tile some way off, it stood
                   half way to it for one picture, a blue square on the beach). */
                const Vtx *pv = &sInterpPrevVerts[sInterpPrevPrims[lo + best].first];
                uint32_t n = end - i, r0 = r > INTERP_WINDOW ? r - INTERP_WINDOW : 0, r1 = r + INTERP_WINDOW + 1 < n ? r + INTERP_WINDOW + 1 : n, r2;
                for (r2 = r0; r2 < r1; r2++) {
                    const Vtx *ov2 = &gsVerts[sInterpPrims[i + r2].first];
                    float d2 = 0.0f;
                    if (r2 == r) {
                        continue;
                    }
                    for (k = 0; k < nv && d2 < bestD * 0.6f; k++) {
                        d2 += fabsf(pv[k].x - ov2[k].x) + fabsf(pv[k].y - ov2[k].y);
                    }
                    if (d2 < bestD * 0.6f) {
                        best = -1;
                        gInterpNotMutual++;
                        break;
                    }
                }
            }
            if (best >= 0) {
                const Vtx *pv = &sInterpPrevVerts[sInterpPrevPrims[lo + best].first];
                Vtx *ov = &sInterpBlendVerts[c->first];
                sInterpPrimUsed[lo + best] = 1;
                if (bestD != 0.0f && getenv("BT3_INTERP_DUMP") != NULL && (int)gGsFrame == atoi(getenv("BT3_INTERP_DUMP"))) {
                    float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f, px0 = 1e9f, px1 = -1e9f, py0 = 1e9f, py1 = -1e9f;
                    for (k = 0; k < nv; k++) {
                        if (cv[k].x < x0) { x0 = cv[k].x; } if (cv[k].x > x1) { x1 = cv[k].x; }
                        if (cv[k].y < y0) { y0 = cv[k].y; } if (cv[k].y > y1) { y1 = cv[k].y; }
                        if (pv[k].x < px0) { px0 = pv[k].x; } if (pv[k].x > px1) { px1 = pv[k].x; }
                        if (pv[k].y < py0) { py0 = pv[k].y; } if (pv[k].y > py1) { py1 = pv[k].y; }
                    }
                    fprintf(stderr, "piece sig %08x tris %d flat %d rank %u/%u<-%u/%u now %.0f,%.0f..%.0f,%.0f before %.0f,%.0f..%.0f,%.0f d %.0f\n", c->sig, c->tris, c->flat2d,
                            r, end - i, (unsigned)best, pEnd - lo, x0, y0, x1, y1, px0, py0, px1, py1, bestD);
                }
                bestD = 0.0f;
                for (k = 0; k < nv; k++) {
                    bestD += fabsf(pv[k].x - cv[k].x) + fabsf(pv[k].y - cv[k].y);
                }
                if (bestD != 0.0f) {
                    for (k = 0; k < nv; k++) {
                        ov[k].x = pv[k].x + (cv[k].x - pv[k].x) * t;
                        ov[k].y = pv[k].y + (cv[k].y - pv[k].y) * t;
                        ov[k].z = pv[k].z + (cv[k].z - pv[k].z) * t;
                        /* (the texture coordinates stay this picture's: a puff of an explosion shows another cell of
                           its animated texture every picture, and half way between two cells is a square of both) */
                    }
                    gInterpTrisBlended++;
                } else {
                    gInterpWhy[3]++;
                }
            } else {
                gInterpWhy[sawUv ? 2 : sawFar ? 1 : 4]++;
                /* no partner (new, or too fast): at least the camera's change is known */
                if (!c->flat2d && sInterpHaveD && interp_piece_camera(c, t)) {
                    gInterpTrisCamera++;
                }
            }
        }
        i = end;
        lo = pEnd;
    }
}

static void interp_remember(void) {
    {
        InterpPrim *swap = sInterpPrevPrims;
        uint32_t capacity = sInterpPrevPrimCapacity;
        sInterpPrevPrims = sInterpPrims;
        sInterpPrevPrimCapacity = sInterpPrimCapacity;
        sInterpPrims = swap;
        sInterpPrimCapacity = capacity;
        sInterpPrevPrimCount = sInterpPrimCount;
        memcpy(sInterpPrevVerts, gsVerts, gsVertCount * sizeof(Vtx));
        sInterpPrevVertCount = gsVertCount;
    }
    memcpy(sInterpPrev, gsVuUni, gsVuUniCount * sizeof(Vu0Uniform));
    memcpy(sInterpPrevSig, sInterpSig, gsVuUniCount * sizeof(uint32_t));
    memcpy(sInterpPrevKind, sInterpKind, gsVuUniCount * sizeof(uint16_t));
    memcpy(sInterpPrevBlkView, sInterpBlkView, gsVuUniCount * sizeof(uint32_t));
    memcpy(sInterpPrevRep, sInterpRep, gsVuUniCount * sizeof(sInterpRep[0]));
    sInterpPrevCount = gsVuUniCount;
}

/* BT3_PRESENT_LOG=<file>: one line per picture shown: time in microseconds, kind (B in-between, R the real one
   after it, S a picture shown alone), the vertical blank count. For measuring how evenly the pictures come. */
static void interp_present_log(char kind) {
    static FILE *fp;
    static int tried;
    extern unsigned gPortVBlanks;

    if (!tried) {
        tried = 1;
        fp = getenv("BT3_PRESENT_LOG") != NULL ? fopen(getenv("BT3_PRESENT_LOG"), "w") : NULL;
        if (fp != NULL) {
            setvbuf(fp, NULL, _IOLBF, 0); /* (whole lines: a run that is ended from outside keeps what it had) */
        }
    }
    if (fp != NULL) {
        fprintf(fp, "%llu %c %u\n", (unsigned long long)(gpu_now() / 1000ull), kind, gPortVBlanks);
    }
}

/* How many pictures a tick is shown as: 1 = the game's own (30 a second), 2 = one in-between picture (60), 4 = three
   (120), 8 = seven (240). The setting "interp" is 0..3. */
static int interp_steps(void) {
    return gsInterp <= 0 ? 1 : gsInterp == 1 ? 2 : gsInterp == 2 ? 4 : 8;
}

static void interp_counts_restore(void) {
    int i;

    gsVertCount = sInterpSaved.verts;
    gsVuVertCount = sInterpSaved.vuVerts;
    gsVuIdxCount = sInterpSaved.vuIdx;
    gsVuUniCount = sInterpSaved.vuUni;
    gsDrawCount = sInterpSaved.draws;
    gsAnchor = sInterpSaved.anchor;
    gsSkipped = sInterpSaved.skipped;
    gsNative = sInterpSaved.native;
    for (i = 0; i < gsTargetCount && i < MAX_TARGETS; i++) {
        gsTargets[i].draws = sInterpSaved.tdraws[i];
    }
}

/* A machine that cannot show the asked number of pictures in the time of a tick gets fewer of them, or none: each
   in-between picture costs what a real one does, so asking for more than fit made the whole game run slowly (on
   an integrated GPU at 8x and "240": a picture every 186 ms, the fight at an eighth of its speed), and every
   in-between picture, its faults included, then stood for that long. sInterpCostNs: what showing one picture
   takes, smoothed; sInterpCap: the most pictures a 33 ms tick may have now (8, 4, 2 or 1). */
static uint64_t sInterpCostNs;
static int sInterpCap = 8;
/* The phone's thermal state (Android's PowerManager: 0 none .. 3 severe .. 6 shutdown), told through
   Port_AndroidThermal. With the setting thermal_guard (default on) "Smooth motion" gives way before the phone throttles
   the whole game: at 2 (moderate) at most 2 in-between pictures a tick, from 3 (severe) none. The setting itself is not
   changed, and the pictures come back as the phone cools. */
static volatile int sThermalStatus;
int Port_AndroidThermal(int status) {
    if (status != sThermalStatus) {
        fprintf(stderr, "bt3: thermal status %d -> %d\n", sThermalStatus, status);
    }
    sThermalStatus = status;
    return 1;
}
static int thermal_cap(void) {
    int s = sThermalStatus;
    if (s <= 1 || Port_Setting("thermal_guard", 1) == 0) {
        return 8;
    }
    return s == 2 ? 2 : 1;
}

static void interp_cost(uint64_t ns) {
    static int said;
    int was = sInterpCap;

    {   /* Not the first pictures of a run: they create the pipelines and load what the first screens need, and
           took long enough on any machine to switch the in-between pictures off for a moment and say so (seen in
           the user's log on a fast graphics card: "shows a picture in 12.0 ms" at the logos). */
        static unsigned seen;
        if (seen < 300) {
            seen++;
            return;
        }
    }
    if (ns > 100000000ull) { /* (one long pause, a load or a stall, does not count for more than this) */
        ns = 100000000ull;
    }
    sInterpCostNs = sInterpCostNs == 0 ? ns : (sInterpCostNs * 7 + ns) / 8;
    if (getenv("BT3_INTERP_NOCAP") != NULL) {
        return;
    }
    /* down when the pictures take more than 70% of the tick (the rest is the game's own work), up again when one
       step more would take less than half of it */
    while (sInterpCap > 1 && sInterpCostNs * (uint64_t)sInterpCap > 33366700ull * 7 / 10) {
        sInterpCap /= 2;
    }
    if (sInterpCap == was && sInterpCap < 8 && sInterpCostNs * (uint64_t)sInterpCap * 2 < 33366700ull / 2) {
        sInterpCap *= 2;
    }
    if (sInterpCap < was && sInterpCap < interp_steps() && !said) {
        said = 1;
        fprintf(stderr, "bt3: smooth motion: this machine shows a picture in %.1f ms; fewer in-between pictures are shown while that lasts\n",
                (double)sInterpCostNs / 1000000.0);
    }
}

/* Shows picture `step` of the tick's sInterpSteps: the list replayed `step / steps` of the way from the previous
   tick; the last one is the tick itself. The recorded list has to be in place (interp_counts_restore). */
static void interp_show(int step) {
    if (sInterpRepeat) {
        /* A tick the in-between pictures could not be made for (a camera cut, a new scene): its own picture again, at
           the moments they would have been shown. The same picture as before (the eye sees the cut either way), but
           pictures keep coming at the same rate: a frame counter's lows, and a display that follows the pictures'
           rate (G-Sync, FreeSync), no longer see a tick's worth of nothing at every cut. */
        uint64_t t0 = gpu_now();
        backend_frame_end();
        interp_cost(gpu_now() - t0);
        interp_present_log(step < sInterpSteps ? 'D' : 'R');
        if (step >= sInterpSteps) {
            sInterpRepeat = 0;
        }
        return;
    }
    if (step < sInterpSteps) {
        Vu0Uniform *real = gsVuUni;
        Vtx *realVerts = gsVerts;
        float t = getenv("BT3_INTERP_T") != NULL ? (float)atof(getenv("BT3_INTERP_T")) : (float)step / (float)sInterpSteps;

        if (step > 1) {
            interp_build(t, 0); /* (the first was built to decide whether the tick can be blended at all) */
        }
        if (getenv("BT3_INTERP_STEPLOG") != NULL) {
            fprintf(stderr, "step %d of %d, t %.3f, frame %u\n", step, sInterpSteps, t, gGsFrame);
        }
        if (getenv("BT3_INTERP_3D") == NULL) { /* (BT3_INTERP_3D=1: the vertex programs' draws only, as the first prototype) */
            interp_build_verts(t);
            interp_wall(t);
            gsVerts = sInterpBlendVerts;
        }
        gsVuUni = sInterpBlend;
        if (getenv("BT3_INTERP_REALONLY") == NULL) { /* (testing: only the ticks' real pictures are shown, numbered as without in-between pictures) */
            uint64_t t0 = gpu_now();
            environment_ground_ripples_append();
            backend_frame_end();
            interp_cost(gpu_now() - t0);
        } else {
            gsVertCount = gsVuVertCount = gsVuIdxCount = gsVuUniCount = gsDrawCount = 0; /* (as the back end leaves them) */
        }
        interp_wall_restore();
        gsVuUni = real;
        gsVerts = realVerts;
        interp_present_log('B');
        gInterpShown++;
    } else {
        interp_remember(); /* (only now: the in-between pictures were built from the previous tick's copy) */
        interp_wall_real();
        {
            uint64_t t0 = gpu_now();
            environment_ground_ripples_append();
            backend_frame_end();
            interp_cost(gpu_now() - t0);
        }
        interp_wall_restore();
        interp_present_log('R');
        scale_apply();
        menu_labels_apply();
    }
}

/* The tick's pictures after the first. They are due at even distances over the tick (33.4 ms / steps), counted from
   when the first was shown: that is when the game had finished computing the tick, a millisecond or two after a
   vertical blank, so "at the next blank" came too early (measured with one in-between picture: 15 ms after it, then
   18 ms to the next). Called from Port_VBlank before it waits for the blank (`ahead` = what may be waited for here:
   the pictures that fall before the blank) and after (those at it).
   all = 1: the game is back with a new tick: what is left is dropped, except the tick's real picture. */
/* The next of the tick's pictures (the in-between ones, then the real one). 0: BT3_INTERP_ONLY ended them there. */
static int interp_show_next(void) {
    if (sInterpNext == sInterpSteps && getenv("BT3_INTERP_ONLY") != NULL) {
        sInterpNext = 0; /* testing: only in-between pictures are shown (so a screenshot holds one) */
        sInterpRepeat = 0;
        interp_counts_restore();
        interp_remember();
        gsVertCount = gsVuVertCount = gsVuIdxCount = gsVuUniCount = gsDrawCount = 0;
        return 0;
    }
    interp_counts_restore();
    {
        int step = sInterpNext;
        sInterpNext = step == sInterpSteps ? 0 : step + 1;
        interp_show(step);
    }
    return 1;
}

/* When the tick's next picture is due. */
static uint64_t interp_due(void) {
    uint64_t due = sInterpBlendShown + (uint64_t)(sInterpNext - 1) * (sInterpTickNs / (uint64_t)sInterpSteps);
    return due > sInterpBlendTook ? due - sInterpBlendTook : 0; /* (replaying the list takes that long again) */
}

/* With the render thread (BT3_GS_THREAD) the tick's pictures after the first are its: it shows each when it is due,
   right after the list, while the game computes the next tick (the game's thread does not call the pump then).
   When the game hands its next list over early, GsGpu_InterpHurry: the real picture at once, as the pump's `all`. */
static volatile int sInterpHurry;
void GsGpu_InterpHurry(int on) { /* (1 from the game's thread; 0 by the render thread as it starts a list: a hurry is for
                                    the list it is running, not one that comes after it) */
    __atomic_store_n(&sInterpHurry, on, __ATOMIC_RELEASE);
}
void GsGpu_InterpRun(void) {
    extern void PortInput_Pump(void); /* gs_input.c: the window's events (the window is this thread's) */
    while (sInterpNext != 0 && sBackend != NULL) {
        uint64_t due = interp_due(), now;
        if (getenv("BT3_UNCAPPED") == NULL) {
            while ((now = gpu_now()) < due && !__atomic_load_n(&sInterpHurry, __ATOMIC_ACQUIRE)) {
                SDL_DelayPrecise(due - now < 1000000ull ? due - now : 1000000ull); /* (a millisecond at a time: a hurry is seen) */
                PortInput_Pump();
            }
        }
        if (__atomic_load_n(&sInterpHurry, __ATOMIC_ACQUIRE)) {
            sInterpNext = sInterpSteps; /* the game is back with its next tick: what is left is dropped, but the real picture */
        }
        if (!interp_show_next()) {
            break;
        }
    }
    __atomic_store_n(&sInterpHurry, 0, __ATOMIC_RELEASE);
}

void GsGpu_InterpPump(int ahead_ms, int all) {
    if (sInterpNext == 0 || sBackend == NULL || (Gs_RenderThreaded() && !Gs_OnRenderThread())) {
        return; /* (with the render thread the pictures are its: GsGpu_InterpRun) */
    }
    if (gsDrawCount != 0 || gsVertCount != 0 || gsVuUniCount != 0) {
        /* the game drew before the tick's pictures were shown: its new draws would be mixed into the kept list */
        static int said;
        if (!said) {
            said = 1;
            fprintf(stderr, "bt3: interp: draws recorded before the tick's pictures were shown; they are dropped\n");
        }
        sInterpNext = 0;
        return;
    }
    while (sInterpNext != 0) {
        uint64_t due = interp_due(), now = gpu_now();

        if (all) {
            sInterpNext = sInterpSteps;
        } else if (getenv("BT3_UNCAPPED") == NULL) {
            if (ahead_ms < 0) {
                /* before a vertical blank: only a picture that is shown and done with before the blank is due,
                   so that the blank (the game's clock: input, sound) is never made late */
                extern int Port_VBlankUsLeft(void);
                uint64_t left = (uint64_t)Port_VBlankUsLeft() * 1000ull, wait = now < due ? due - now : 0;
                if (wait + sInterpBlendTook + 700000ull > left) {
                    return;
                }
            } else if (now < due && due - now > (uint64_t)ahead_ms * 1000000ull) {
                return; /* not yet: at the next blank */
            }
            if (now < due) {
                SDL_DelayPrecise(due - now);
            }
        }
        if (!interp_show_next()) {
            return;
        }
    }
}

static void gs_frame_stores_trim(void);

static void gs_texpack_apply_device_budget(void) {
    PortDeviceInfo deviceInfo;
    PortMemoryBudget memoryBudget;
    if (Port_DeviceInfoGet(&deviceInfo) &&
        Port_MemoryBudgetGet(&deviceInfo, &memoryBudget) &&
        memoryBudget.cache_bytes <= (uint64_t)(size_t)-1) {
        TexPack_SetBudget((size_t)memoryBudget.cache_bytes);
    }
}

/* Route Android memory trimming to the active renderer. The back end owns the
   thread-affine resources and performs the trim on the renderer thread. */
void GsGpu_AndroidTrimTransientMemory(void) {
    if (sBackend == NULL) {
        return;
    }
    if (sBackend == &sGlBackend) {
        extern void GsGl_AndroidTrimTransientMemory(void);
        GsGl_AndroidTrimTransientMemory();
    } else {
        extern void GsVk_AndroidTrimTransientMemory(void);
        GsVk_AndroidTrimTransientMemory();
    }
    /* Vulkan's trim above flushes presentation and waits for GPU idle.
       OpenGL's trim does not provide that guarantee, so keep its cache intact. */
    if (sBackend != &sGlBackend) {
        gs_tex_cache_trim_idle();
        gs_clut_cache_trim_idle();
    }
    /* A prior trim may have run before the renderer consumed borrowed texture-pack
       uploads. Once the backend is idle, release those pins and the decoded CPU cache. */
    if (sBackend->texUploadsPending() == 0) {
        pack_pins_release();
        TexPack_TrimUnpinned();
        gs_texpack_apply_device_budget();
        free(sPackPins);
        sPackPins = NULL;
        sPackPinCap = 0;
    }
    gs_frame_stores_trim();
}

/* Called on the backend owner after GPU idle. In single-threaded Android mode,
   the request is deferred until the game thread completes its current frame. */
static void gs_frame_stores_trim(void) {
    if ((Gs_RenderThreaded() && !Gs_OnRenderThread()) || sInterpNext != 0 ||
        gsVertCount != 0 || gsVuVertCount != 0 || gsVuIdxCount != 0 ||
        gsVuUniCount != 0 || gsDrawCount != 0 ||
        (sInterpBlendVerts != NULL && gsVerts == sInterpBlendVerts) ||
        (sGsVuUniStore != NULL && gsVuUni != sGsVuUniStore)) {
        return;
    }

    gsVerts = (Vtx *)gs_store_shrink(gsVerts, &sGsVertsCapacity, gsVertCount,
                                     GS_VERTS_INITIAL, sizeof(Vtx));
    gsVuVerts = (float *)gs_store_shrink(gsVuVerts, &sGsVuVertsCapacity, gsVuVertCount,
                                         GS_VU_VERTS_INITIAL, 12u * sizeof(float));
    gsVuIdx = (uint32_t *)gs_store_shrink(gsVuIdx, &sGsVuIdxCapacity, gsVuIdxCount,
                                          GS_VU_IDX_INITIAL, sizeof(uint32_t));
    gsVuUni = (Vu0Uniform *)gs_store_shrink(gsVuUni, &sGsVuUniCapacity, gsVuUniCount,
                                            GS_VU_UNIFORMS_INITIAL, sizeof(Vu0Uniform));
    sGsVuUniStore = gsVuUni;
    gsDraws = (GsDraw *)gs_store_shrink(gsDraws, &sGsDrawsCapacity, gsDrawCount,
                                        GS_DRAWS_INITIAL, sizeof(GsDraw));
    /* Keep the previous vertex snapshot for the next tick, but release excess
       capacity. The blend buffer is scratch and is rebuilt before use. */
    sInterpPrevVerts = (Vtx *)interp_buffer_shrink(
        sInterpPrevVerts, &sInterpPrevVertsCapacity, sInterpPrevVertCount, sizeof(Vtx));
    sInterpBlendVerts = (Vtx *)interp_buffer_shrink(
        sInterpBlendVerts, &sInterpBlendVertsCapacity, 1u, sizeof(Vtx));
    /* Preserve the previous snapshot; the work buffer is rebuilt next tick. */
    sInterpPrevPrims = (InterpPrim *)interp_buffer_shrink(sInterpPrevPrims, &sInterpPrevPrimCapacity, sInterpPrevPrimCount, sizeof(InterpPrim));
    sInterpPrims = (InterpPrim *)interp_buffer_shrink(sInterpPrims, &sInterpPrimCapacity, 1u, sizeof(InterpPrim));
    sInterpPrimUsed = (uint8_t *)interp_buffer_shrink(sInterpPrimUsed, &sInterpPrimUsedCapacity, sInterpPrevPrimCount, sizeof(uint8_t));
    sInterpPrevByKind = (uint32_t *)interp_buffer_shrink(sInterpPrevByKind, &sInterpPrevByKindCapacity, sInterpPrevPrimCount, sizeof(uint32_t));
    /* Metadata snapshots remain valid; scratch arrays are rebuilt on the next tick. */
    interp_uniform_trim();
    interp_aux_trim();
}

/* All interpolation allocations belong to gs_draw.c. Called only after the
   render thread has completed its final list and the backend is idle. */
static void gs_interp_stores_destroy(void) {
    /* The active vertex pointer can temporarily alias the interpolation workspace. */
    if (gsVerts == sInterpBlendVerts) {
        gsVerts = NULL;
        sGsVertsCapacity = 0;
    }
    free(sInterpPrev); sInterpPrev = NULL;
    free(sInterpBlend); sInterpBlend = NULL;
    free(sInterpPrevSig); sInterpPrevSig = NULL;
    free(sInterpSig); sInterpSig = NULL;
    sInterpUniformCapacity = 0;

    free(sInterpBlkView); sInterpBlkView = NULL;
    free(sInterpPrevBlkView); sInterpPrevBlkView = NULL;
    free(sInterpPrevRep); sInterpPrevRep = NULL;
    free(sInterpRep); sInterpRep = NULL;
    free(sInterpFollow); sInterpFollow = NULL;
    free(sInterpKind); sInterpKind = NULL;
    free(sInterpPrevKind); sInterpPrevKind = NULL;
    free(sInterpChain); sInterpChain = NULL;
    free(sInterpChain2); sInterpChain2 = NULL;
    free(sInterpUsed); sInterpUsed = NULL;
    free(sInterpPair); sInterpPair = NULL;
    sInterpAuxCapacity = 0;

    free(sInterpPrevVerts); sInterpPrevVerts = NULL;
    free(sInterpBlendVerts); sInterpBlendVerts = NULL;
    sInterpPrevVertsCapacity = sInterpBlendVertsCapacity = 0;
    free(sInterpPrevPrims); sInterpPrevPrims = NULL;
    free(sInterpPrims); sInterpPrims = NULL;
    sInterpPrevPrimCapacity = sInterpPrimCapacity = 0;
    free(sInterpPrimUsed); sInterpPrimUsed = NULL;
    sInterpPrimUsedCapacity = 0;
    free(sInterpPrevByKind); sInterpPrevByKind = NULL;
    sInterpPrevByKindCapacity = 0;

    sInterpPrevCount = sInterpPrevVertCount = 0;
    sInterpPrevPrimCount = sInterpPrimCount = 0;
    sInterpNext = sInterpRepeat = sInterpHaveCam = sInterpHaveD = 0;
}

int GsGpu_BackendIsGl(void) {
    return sBackend == &sGlBackend;
}

void GsGpu_InterpFlush(void) { /* (the name Port_VBlank knew it by) */
    GsGpu_InterpPump(6, 0);
}

/* ---- frame skipping ------------------------------------------------------------------------------------------
 * The game advances one step per picture and knows no other clock, so a machine that needs longer than a tick
 * to show a picture ran the game itself slowly. When the game is more than a vertical blank behind its grid as a
 * picture is finished, the NEXT tick is computed without being drawn (its drawing is left out the way a re-run
 * frame's is: GS_NO_PICTURE) and nothing is shown for it; the grid (plat_stub.c: a blank that is already due is
 * not waited for) then catches up. At most kSkipMax ticks in a row, so that something is shown at least every
 * fifth tick; a machine too slow for that slows down as before. Setting "frame_skip" (F1, Video), on by default except on Android.
 * Only helps where the showing is what takes the time (a weak graphics chip), not the computing. */
int gsSkipFrame;
static int sSkipOn = -1, sSkipRun;
static unsigned sSkipped; /* (BT3_GS_VERBOSE) */

int GsDraw_FrameSkip(void) {
    if (sSkipOn < 0) {
#if defined(__ANDROID__)
        const int defaultSkip = 0;
#else
        const int defaultSkip = 1;
#endif
        sSkipOn = Port_Setting("frame_skip", defaultSkip) != 0;
    }
    return sSkipOn;
}

void GsDraw_FrameSkipSet(int on) {
    sSkipOn = on != 0;
    Port_SettingSave("frame_skip", sSkipOn);
}

static void skip_decide(void) {
    extern int Port_PaceBehindUs(void);        /* plat_stub.c */
    extern volatile int gPortNetWindowClose;   /* (any picture the settings or online window waits for is shown) */
    extern int gPortOverlayOpen;
    int behind = Port_PaceBehindUs();
    int skip = GsDraw_FrameSkip() && getenv("BT3_UNCAPPED") == NULL && getenv("BT3_SHOT") == NULL && !gPortOverlayOpen &&
               behind > (int)(Port_BlankNs() / 1000ull) && sSkipRun < 4;

    if (getenv("BT3_SKIP_FORCE") != NULL) { /* testing: every other tick is left out, whatever the clock says */
        skip = sSkipRun == 0;
    }

    (void)gPortNetWindowClose;
    sSkipRun = skip ? sSkipRun + 1 : 0;
    sSkipped += (unsigned)skip;
    gsSkipFrame = skip;
    if (getenv("BT3_GS_VERBOSE") != NULL && gGsFrame % 120 == 0 && sSkipped != 0) {
        fprintf(stderr, "skip: %u ticks were not shown in the last 120 pictures (the game was %d.%d ms behind just now)\n", sSkipped, behind / 1000, behind / 100 % 10);
        sSkipped = 0;
    }
}

void GsGpu_FrameEnd(void) {
    sInGlowChain = 0; /* (a chain is always within one frame) */
    if (gPortResim) { /* a frame that is only being re-run: nothing was recorded, nothing is shown */
        return;
    }
    if (gsSkipFrame) {
        /* A skipped tick: nothing was recorded. The tick before's last pictures, if any are still waiting, are
           shown now (its real one); nothing can be blended over the gap, so the next tick has no in-between
           picture. */
        if (sInterpNext != 0) {
            GsGpu_InterpPump(0, 1);
        }
        sInterpPrevCount = 0;
        sInterpPrevPrimCount = 0;
        gsVertCount = gsVuVertCount = gsVuIdxCount = gsVuUniCount = gsDrawCount = 0;
        skip_decide();
        return;
    }
    uint64_t t0 = gpu_now();
    if (sBackend != NULL) {
        int i;

        if (sInterpNext != 0) { /* (pictures still waiting: the game did not reach its vertical blanks in between) */
            uint32_t verts = gsVertCount, vuVerts = gsVuVertCount, vuIdx = gsVuIdxCount, vuUni = gsVuUniCount, draws = gsDrawCount;
            /* cannot happen in the order the game works in (the list of the new tick is complete here); if it does,
               the old tick's pictures are gone with its list */
            if (verts != 0 || vuVerts != 0 || vuIdx != 0 || vuUni != 0 || draws != 0) {
                sInterpNext = 0;
            }
        }
        if (gsInterp < 0) {
            gsInterp = Port_Setting("interp", 0);
            gsInterp = gsInterp < 0 ? 0 : gsInterp > 3 ? 3 : gsInterp;
        }
        /* Smooth-motion storage is optional and allocated on demand. This also
           covers enabling interpolation later through the F9 runtime toggle.
           Uniform snapshots grow with the larger live picture, not the global maximum. */
        if (gsInterp > 0) {
            uint32_t needed = gsVuUniCount > sInterpPrevCount ? gsVuUniCount : sInterpPrevCount;
            if (needed <= MAX_VU_UNIFORMS - ENV_RIPPLE_VIEWS) needed += ENV_RIPPLE_VIEWS;
            else needed = MAX_VU_UNIFORMS;
            if (!interp_uniform_reserve(needed) || !interp_aux_reserve(needed)) {
                gsInterp = 0;
            }
            if (gsInterp > 0) {
                uint32_t prevNeeded = gsVertCount > sInterpPrevVertCount ? gsVertCount : sInterpPrevVertCount;
                uint32_t blendNeeded = gsVertCount + interp_wall_vertex_reserve();
                if (!interp_vertex_reserve(&sInterpPrevVerts, &sInterpPrevVertsCapacity, prevNeeded) ||
                    !interp_vertex_reserve(&sInterpBlendVerts, &sInterpBlendVertsCapacity, blendNeeded)) {
                    gsInterp = 0;
                }
            }
        }
        {
            /* A scene the game shows at 60 a second (one vertical blank per picture: menus, the character select) has
               half the time per tick and needs half the pictures: none at "60", one at "120". How many blanks this
               tick will last is taken from the last one. */
            extern unsigned gPortVBlanks;
            unsigned blanks = gPortVBlanks - sInterpLastBlank;
            sInterpLastBlank = gPortVBlanks;
            blanks = blanks < 1 ? 1 : blanks > 2 ? 2 : blanks;
            {
                int cap = sInterpCap < thermal_cap() ? sInterpCap : thermal_cap();
                sInterpSteps = (interp_steps() < cap ? interp_steps() : cap) * (int)blanks / 2;
            }
            sInterpTickNs = (uint64_t)blanks * Port_BlankNs();
        }
        if (gsInterp > 0) {
            interp_signatures(sInterpSig);
            if (!interp_prims(&sInterpPrims, &sInterpPrimCapacity, &sInterpPrimCount)) {
                gsInterp = 0;
                sInterpPrimCount = 0;
            }
        }
        if (gsInterp > 0 && sInterpSteps > 1 && interp_build(getenv("BT3_INTERP_T") != NULL ? (float)atof(getenv("BT3_INTERP_T")) : 1.0f / (float)sInterpSteps, 1)) {
            uint64_t before;

            sInterpSaved.verts = gsVertCount;
            sInterpSaved.vuVerts = gsVuVertCount;
            sInterpSaved.vuIdx = gsVuIdxCount;
            sInterpSaved.vuUni = gsVuUniCount;
            sInterpSaved.draws = gsDrawCount;
            sInterpSaved.anchor = gsAnchor;
            sInterpSaved.skipped = gsSkipped;
            sInterpSaved.native = gsNative;
            for (i = 0; i < gsTargetCount && i < MAX_TARGETS; i++) {
                sInterpSaved.tdraws[i] = gsTargets[i].draws;
            }
            before = gpu_now();
            sInterpRepeat = 0; /* (a blendable tick: its pictures are blends) */
            interp_show(1); /* the first in-between picture; the others and the real one follow (GsGpu_InterpPump) */
            sInterpBlendShown = gpu_now();
            sInterpBlendTook = sInterpBlendShown - before;
            if (sInterpBlendTook > 4000000ull) {
                sInterpBlendTook = 4000000ull;
            }
            sInterpNext = 2;
            if (getenv("BT3_INTERP_LOG") != NULL && (gInterpTicks++ % 300) == 299) {
                fprintf(stderr, "interp: %u in-between pictures shown, %u ticks without; blocks: %u blended, %u not\n", gInterpShown, gInterpSkipped, gInterpPaired, gInterpUnpaired);
                fprintf(stderr, "interp:   of those without a partner, %u moved with the camera\n", gInterpCamera);
                fprintf(stderr, "interp:   effects and 2D: %u triangles, %u moved, %u still; not paired: %u new kind, %u too far, %u other texture piece, %u none free\n",
                        gInterpTris, gInterpTrisBlended, gInterpWhy[3], gInterpWhy[0], gInterpWhy[1], gInterpWhy[2], gInterpWhy[4]);
                fprintf(stderr, "interp:   pieces moved by the camera's change: %u, of them of kinds that stand still: %u\n", gInterpTrisCamera, gInterpStatic);
                gInterpStatic = 0;
                fprintf(stderr, "interp:   ticks where the camera's way went through the scenery: %u; cuts: %u\n", gInterpThrough, gInterpCuts);
                gInterpTrisCamera = 0;
                memset(gInterpWhy, 0, sizeof(gInterpWhy));
                gInterpPaired = gInterpUnpaired = gInterpCamera = gInterpTris = gInterpTrisBlended = 0;
            }
        } else {
            uint64_t t1;
            /* Smooth motion on and the tick due more than one picture, but not blendable (a cut): its picture is shown
               now and again at the in-between pictures' moments (sInterpRepeat), from the same list, kept as an
               in-between tick keeps it. Not where nothing is shown (BT3_INTERP_REALONLY, a run without pictures). */
            int repeat = gsInterp > 0 && sInterpSteps > 1 && !GS_NO_PICTURE && gsDrawCount != 0 && getenv("BT3_INTERP_REALONLY") == NULL &&
                         getenv("BT3_INTERP_NOREPEAT") == NULL;
            if (gsInterp > 0) {
                interp_remember();
                gInterpSkipped++;
            }
            if (repeat) {
                sInterpSaved.verts = gsVertCount;
                sInterpSaved.vuVerts = gsVuVertCount;
                sInterpSaved.vuIdx = gsVuIdxCount;
                sInterpSaved.vuUni = gsVuUniCount;
                sInterpSaved.draws = gsDrawCount;
                sInterpSaved.anchor = gsAnchor;
                sInterpSaved.skipped = gsSkipped;
                sInterpSaved.native = gsNative;
                for (i = 0; i < gsTargetCount && i < MAX_TARGETS; i++) {
                    sInterpSaved.tdraws[i] = gsTargets[i].draws;
                }
            }
            if (gsInterp == 0) environment_particles_append();
            environment_ground_ripples_append();
            t1 = gpu_now();
            backend_frame_end();
            interp_cost(gpu_now() - t1);
            interp_present_log('S');
            scale_apply();
            menu_labels_apply();
            if (repeat) {
                sInterpBlendShown = gpu_now();
                sInterpBlendTook = sInterpBlendShown - t1 < 4000000ull ? sInterpBlendShown - t1 : 4000000ull;
                sInterpRepeat = 1;
                sInterpNext = 2;
            }
        }
    }
    gGpuEndNs += gpu_now() - t0;
    if (mobile_profile_on() && gGsFrame != 0 && gGsFrame % 60u == 0) {
        fprintf(stderr, "mobile-decode: frame %u; configured workers %d; decode jobs %u; worker jobs %u; worker elapsed sum %.2f ms (overlap possible); caller elapsed %.2f ms; caller wait for workers %.2f ms\n",
                gGsFrame, sDecWorkers, __atomic_load_n(&sDecJobs, __ATOMIC_RELAXED),
                __atomic_load_n(&sDecWorkerJobs, __ATOMIC_RELAXED),
                (double)__atomic_load_n(&sDecWorkerNs, __ATOMIC_RELAXED) / 1e6,
                (double)__atomic_load_n(&sDecCallerNs, __ATOMIC_RELAXED) / 1e6,
                (double)__atomic_load_n(&sDecWaitNs, __ATOMIC_RELAXED) / 1e6);
    }
    skip_decide();
    /* On devices without a dedicated renderer thread, consume memory-pressure work
       only after this frame has finished and the game thread owns the backend. */
    {
        extern int Gs_AndroidTakeTransientMemoryTrimRequest(void);
        if (Gs_AndroidTakeTransientMemoryTrimRequest()) {
            GsGpu_AndroidTrimTransientMemory();
        }
    }
}
