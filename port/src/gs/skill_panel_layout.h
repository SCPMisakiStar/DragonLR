/* The skill panel's design and animation, free of any drawing library (port/src/gs/skill_panel_ui.cpp draws it with
   ImGui; port/tests/skill_panel/ tests it with a recording sink). It is a copy of the presentation of the Lua mod
   mods/skill_list (palette, plates, rows, icons, slide), with a fifth row for the ultimate. Nothing of the game's
   logic is here: what a row shows comes from FpSide (fight_panels.h), read by fight_panels.c.
   Coordinates are HUD units: the picture is 448 high and W wide (448 * picture width / height). */
#ifndef PORT_SKILL_PANEL_LAYOUT_H
#define PORT_SKILL_PANEL_LAYOUT_H

#include <math.h>
#include <stdio.h>
#include "fight_panels.h"

namespace skillpanel {

/* the palette of mods/skill_list/mod.lua, 0xRRGGBBAA */
const unsigned PLATE = 0x16202CE6u, PLATE_EDGE = 0x2C3A4ACCu;
const unsigned TEXT = 0xFFFFFFFFu, TEXT_OFF = 0x8C939BFFu, SPECIAL = 0xE9C46AFFu;
const unsigned KI_ON = 0xF2C21BFFu, KI_OFF = 0x3B3112CCu;
const unsigned ICON = 0xD8DDE3FFu, ICON_RING = 0x5B6570FFu, ICON_MARK = 0x3A434DFFu;
/* Letter labels stay bright even on unavailable moves; a dark outline keeps them readable at phone scale. */
const unsigned ICON_LABEL = 0xFFFFFFFFu, ICON_LABEL_OUTLINE = 0x17212CFFu;
const unsigned DIGIT_OUTLINE = 0x0B1118FFu; /* the blast stock number's outline (in the Lua's call) */
const unsigned ULTIMATE_EDGE = 0xE9C46ACCu; /* new: the ultimate row's edge (SPECIAL at the edge's own alpha) */

/* Inactive rows keep their identity, but lose brightness. Alpha is preserved so the
   plate remains solid instead of letting the game image show through. */
inline unsigned muted(unsigned colour) {
    const unsigned r = ((colour >> 24) & 0xFFu) * 58u / 100u;
    const unsigned g = ((colour >> 16) & 0xFFu) * 58u / 100u;
    const unsigned b = ((colour >> 8) & 0xFFu) * 58u / 100u;
    return (r << 24) | (g << 16) | (b << 8) | (colour & 0xFFu);
}

const float HUD_H = 448.0f;

enum { KIND_SKILL, KIND_SPECIAL, KIND_ULTIMATE };
enum { BTN_CIRCLE, BTN_TRIANGLE, BTN_R1, BTN_SQUARE, BTN_L1, BTN_STICK_R };
enum { ART_SQUARE, ART_CIRCLE, ART_TRIANGLE };
enum { DIR_NONE, DIR_UP, DIR_DOWN };
enum { ALIGN_LEFT, ALIGN_CENTER, ALIGN_RIGHT };

struct Row {
    const char *name;
    int kind, button, dir, slot;
    int cost;
    bool usable;
};

/* The rows of a fighter: the moves with a name, in slot order (the same tables as mods.c's `moves`, whose buttons
   are the ones used with the charge button held; the ultimate's button is R1 here and has no stick direction). */
inline int rows_of(const FpSide &f, Row *out) {
    static const int kind[FP_MOVES] = {KIND_SKILL, KIND_SKILL, KIND_SPECIAL, KIND_SPECIAL, KIND_ULTIMATE};
    static const int button[FP_MOVES] = {BTN_CIRCLE, BTN_CIRCLE, BTN_TRIANGLE, BTN_TRIANGLE, BTN_R1};
    static const int dir[FP_MOVES] = {DIR_NONE, DIR_UP, DIR_NONE, DIR_UP, DIR_NONE};
    int n = 0;
    for (int k = 0; k < FP_MOVES; k++) {
        const FpMove &m = f.moves[k];
        if (m.name[0] == '\0') {
            continue;
        }
        Row &r = out[n++];
        r.name = m.name;
        r.slot = k;
        r.kind = kind[k];
        r.button = button[k];
        r.dir = dir[k];
        r.cost = m.cost;
        r.usable = k < 2 ? f.blast >= m.cost : f.ki >= m.cost; /* (as mods.c: can be paid for now) */
    }
    return n;
}

/* The slide of one side (0 hidden .. 1 shown). The Lua: slide = slide + (want - slide) * 0.35 once per blank (60 a
   second), snapped to 0 below 0.01. Here by time, so that any frame rate gives the same curve: a step of dt seconds
   is dt * 60 blanks' worth (exactly the Lua's at 1/60). */
inline float slide_step(float slide, float want, float dt) {
    if (!(dt > 0.0f)) {
        dt = 0.0f;
    }
    if (dt > 0.1f) {
        dt = 0.1f;
    }
    slide += (want - slide) * (1.0f - powf(0.65f, dt * 60.0f));
    return slide < 0.01f ? 0.0f : slide;
}

/* Whose list this copy shows: not the computer's; online only this copy's player (me: 1 or 2; online = 0 offline). */
inline bool side_shown(const FpSide &f, int online, int me, int side) {
    return f.found && !f.cpu && (!online || me == side + 1);
}

/* ===== The Ultimate's energy effect ===================================================================== */
/* Everything below is drawing maths, no drawing library: build_flame() fills a FlameGeom (a triangle mesh with a colour
   per vertex, polylines, discs, all in HUD units and already mirrored) and emit_flame() hands it to a Sink. It reads no
   game state and draws no random number: the jitter is a hash of (cycle, point), the scrolling a function of the time. */

/* --- What to adjust (colours 0xRRGGBBAA; lengths in HUD units at size 100 %; times in seconds) ---------------- */
struct FlameStyle {
    float length;     /* from the R1 icon toward the screen's centre (at least FL_PLATES_END + 40) */
    float width;      /* half the flame's thickness at the origin (the row is 25 high: 12.5) */
    float rise;       /* how far above the row's centre the tip ends */
    float speed;      /* scrolling speed of the edges, veins and discharges (1 = as designed) */
    float intensity;  /* opacity of the whole effect, 0..1 */
    float attack;     /* seconds from the Ki being full to the effect at full (0 -> 1) */
    float release;    /* seconds back to the original row */
    unsigned core, coreHot, edge, halo;        /* the body: its core, the core's bright pulse, its rim, its soft outline */
    unsigned vein, boltGlow, boltCore, flash;  /* light-blue veins, the discharges' glow and core, white flashes */
    unsigned spark;                            /* the glow at the R1 icon */
    int quality;      /* 0 light (phones): fewer samples and discharges; 1 full */
};
inline FlameStyle flame_style(int quality) {
    FlameStyle s;
    s.length = 320.0f; s.width = 12.5f; s.rise = 14.0f;
    s.speed = 1.0f; s.intensity = 1.0f; s.attack = 0.7f; s.release = 0.6f;
    s.core = 0x1B46E6E0u; s.coreHot = 0x4F8CFFF0u; s.edge = 0x6CC4FFB4u; s.halo = 0x3C9BFF70u;
    s.vein = 0xA6D8FFB0u; s.boltGlow = 0xFFEE7C46u; s.boltCore = 0xFFF59AFFu; s.flash = 0xFFFFFFFFu;
    s.spark = 0x7FD0FFFFu;
    s.quality = quality;
    return s;
}

/* --- MAX mode -------------------------------------------------------------------------------------------- */
/* fight_panels.c reads BtlChar_TestFlag(chr, 6) into FpSide::poweredUp. This is the actual powered-up/MAX-mode
   state; a full Ki gauge (100000) alone is not enough to activate the effect. */
inline bool max_mode_active(const FpSide &f) {
    return f.poweredUp != 0;
}

/* The effect's progress of one side (0 = the original row, 1 = the whole flame): linear in time, so that the stages
   (below) go in order on the way in and in reverse on the way out, and the same at any frame rate. */
inline float fx_step(float fx, bool want, float dt, float attack, float release) {
    if (!(dt > 0.0f)) {
        dt = 0.0f;
    }
    /* Use the full elapsed time: capping at 0.1 s made the effect lag behind real time below 10 FPS.
       A long pause may finish the transition on the next frame, which is preferable to a slow-motion catch-up. */
    const float d = dt / (want ? (attack > 0.01f ? attack : 0.01f) : (release > 0.01f ? release : 0.01f));
    fx += want ? d : -d;
    return fx < 0.0f ? 0.0f : fx > 1.0f ? 1.0f : fx;
}

inline float clamp01(float x) { return x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x; }
inline float sstep(float x) { x = clamp01(x); return x * x * (3.0f - 2.0f * x); }
/* the colour with its alpha times k */
inline unsigned fade(unsigned c, float k) {
    const float a = (float)(c & 0xFFu) * clamp01(k);
    return (c & 0xFFFFFF00u) | (unsigned)(a + 0.5f);
}
inline unsigned mixc(unsigned a, unsigned b, float k) {
    k = clamp01(k);
    unsigned out = 0;
    for (int sh = 0; sh < 32; sh += 8) {
        const float x = (float)((a >> sh) & 0xFFu), y = (float)((b >> sh) & 0xFFu);
        out |= (unsigned)(x + (y - x) * k + 0.5f) << sh;
    }
    return out;
}

/* A hash and a smooth noise over it, periodic in x with period 64: the scrolling pattern's time is wrapped at 64 cells,
   so there is no jump when it does. */
inline unsigned hash_u32(unsigned x) {
    x ^= x >> 16; x *= 0x7FEB352Du; x ^= x >> 15; x *= 0x846CA68Bu; x ^= x >> 16;
    return x;
}
inline float hash01(unsigned n) { return (float)(hash_u32(n) >> 8) * (1.0f / 16777216.0f); }
inline float noise1(float x, unsigned seed) {
    const float fl = floorf(x);
    const int i = (int)fl;
    float t = x - fl;
    t = t * t * (3.0f - 2.0f * t);
    const float a = hash01(seed * 64u + (unsigned)(i & 63)), b = hash01(seed * 64u + (unsigned)((i + 1) & 63));
    return a + (b - a) * t;
}

/* Where the plates of the rows above end, from the R1 icon's centre: the flame stays level (inside the Ultimate's own
   row) up to here and only then rises, so it never crosses the other rows. list() clips with the same number. */
const float FL_PLATES_END = 221.0f;
const int FL_MAX_N = 40;                 /* samples along the body */
const int FL_MAX_VERTS = 7 * FL_MAX_N;   /* 3 for the body + 4 for the soft outline, per sample */
const int FL_MAX_IDX = 24 * FL_MAX_N;
const int FL_MAX_LINES = 24, FL_MAX_PTS = 24, FL_MAX_DISCS = 12;
struct FlameGeom {
    float xy[2 * FL_MAX_VERTS];
    unsigned col[FL_MAX_VERTS];
    unsigned short idx[FL_MAX_IDX];
    int nv, ni;
    struct Line { float xy[2 * FL_MAX_PTS]; int n; unsigned col; float th; } line[FL_MAX_LINES];
    int nl;
    struct Disc { float x, y, r; unsigned col; bool over; } disc[FL_MAX_DISCS];
    int nd;
};

/* Builds the flame of one side at time t (seconds, wrapped by the caller) and progress fx (0..1).
   (ox, oy): the R1 icon's centre, in the unmirrored (left side) frame; left, W: the side and the picture's width.
   Stages by fx: 0.05..0.8 the length (the flame leaves the icon and reaches out), 0..0.3 its opacity, 0.55..0.9 the
   veins and discharges. The way out is the same in reverse: discharges first, then the retreat, then the row. */
inline void build_flame(FlameGeom &g, const FlameStyle &st, bool left, float W, float ox, float oy, float sc, float fx,
                        float t, int side) {
    g.nv = g.ni = g.nl = g.nd = 0;
    if (!(fx > 0.001f)) {
        return;
    }
    #define FL_MX(v) (left ? (v) : W - (v))
    const float s0 = FL_PLATES_END * sc, L = fmaxf(st.length * sc, s0 + 40.0f * sc), rise = st.rise * sc, h0 = st.width * sc;
    const float grow = sstep((fx - 0.05f) / 0.75f), vis = sstep(fx / 0.30f), bolts = sstep((fx - 0.55f) / 0.35f);
    const float Lg = L * grow, wf = 0.3f + 0.7f * grow, k = st.intensity;
    const float so = (float)side * 17.0f;
    const float tt1 = fmodf(t * st.speed * 2.2f, 64.0f), tt2 = fmodf(t * st.speed * 6.0f, 64.0f);
    const float twave = fmodf(t * st.speed * 2.3f, 6.2831853f), tpulse = fmodf(t * st.speed * 3.0f, 6.2831853f);

    /* the glow at the icon: a soft round shade under it */
    const float r0 = 9.5f * sc;
    const float sp = vis * k * (0.85f + 0.15f * sinf(t * 7.0f));
    g.disc[g.nd++] = {FL_MX(ox), oy, r0 * 1.65f, fade(st.spark, 0.13f * sp), false};
    g.disc[g.nd++] = {FL_MX(ox), oy, r0 * 1.3f, fade(st.spark, 0.22f * sp), false};
    g.disc[g.nd++] = {FL_MX(ox), oy, r0 * 1.0f, fade(st.flash, 0.30f * sp), false};
    if (Lg < 2.0f * sc) {
        return;
    }

    /* the shape: profile of the half thickness, the spine's height, both of them by the distance s */
    struct Shape {
        float L, Lg, s0, rise, h0, wf, sc;
        float prof(float u) const { return powf(1.0f - powf(u < 1.0f ? u : 1.0f, 4.5f), 0.7f); }
        float spine(float s, float oy_, float wave) const {
            const float r = s > s0 ? powf((s - s0) / (L - s0), 1.3f) : 0.0f;
            return oy_ - rise * r + wave;
        }
    } sh = {L, Lg, s0, rise, h0, wf, sc};
    #define FL_WAVE(s, u) (1.6f * sc * sstep((u) * 3.0f) * (1.0f - 0.5f * (u)) * wf * sinf((s) / sc * 0.05f - twave))

    const int N = st.quality ? FL_MAX_N : 24;
    for (int i = 0; i < N; i++) {
        const float u = (float)i / (float)(N - 1), s = u * Lg, sn = s / sc;
        const float prof = sh.prof(u), h = h0 * prof * wf;
        const float amp = 3.2f * sc * wf * sqrtf(prof);
        const float fT = ((noise1(sn * 0.11f - tt1, 0) * 2.0f - 1.0f) * 0.7f + (noise1(sn * 0.55f - tt2, 1) * 2.0f - 1.0f) * 0.65f) * amp;
        const float fB = ((noise1(sn * 0.11f - tt1 + 9.0f, 2) * 2.0f - 1.0f) * 0.7f + (noise1(sn * 0.55f - tt2 + 5.0f, 3) * 2.0f - 1.0f) * 0.65f) * amp;
        const float cy = sh.spine(s, oy, FL_WAVE(s, u)), cx = FL_MX(ox + s);
        const float top = cy - fmaxf(h + fT, 0.0f), bot = cy + fmaxf(h + fB, 0.0f);
        const float ae = clamp01(vis * k * (1.0f - 0.8f * sstep((u - 0.85f) / 0.15f))) * sstep(u / 0.07f); /* (clear at the icon: no cut edge) */
        const float pulse = 0.5f + 0.5f * sinf(sn * 0.07f - tpulse); /* a brighter band travelling to the tip */
        const unsigned core = fade(mixc(st.core, st.coreHot, pulse * 0.6f), ae);
        const unsigned edge = fade(st.edge, ae);
        const float hw = (3.5f * sc * wf + 0.5f) * sqrtf(prof);
        const int b = 3 * i, hb = 3 * N + 4 * i;
        g.xy[2 * b] = cx;      g.xy[2 * b + 1] = (top + bot) * 0.5f; g.col[b] = core;
        g.xy[2 * b + 2] = cx;  g.xy[2 * b + 3] = top;                g.col[b + 1] = edge;
        g.xy[2 * b + 4] = cx;  g.xy[2 * b + 5] = bot;                g.col[b + 2] = edge;
        g.xy[2 * hb] = cx;     g.xy[2 * hb + 1] = top - hw;          g.col[hb] = fade(st.halo, 0.0f);
        g.xy[2 * hb + 2] = cx; g.xy[2 * hb + 3] = top;               g.col[hb + 1] = fade(st.halo, ae);
        g.xy[2 * hb + 4] = cx; g.xy[2 * hb + 5] = bot;               g.col[hb + 2] = fade(st.halo, ae);
        g.xy[2 * hb + 6] = cx; g.xy[2 * hb + 7] = bot + hw;          g.col[hb + 3] = fade(st.halo, 0.0f);
    }
    g.nv = 7 * N;
    #define FL_TRI(a, b, c) (g.idx[g.ni++] = (unsigned short)(a), g.idx[g.ni++] = (unsigned short)(b), g.idx[g.ni++] = (unsigned short)(c))
    for (int i = 0; i + 1 < N; i++) { /* the soft outline first, under the body */
        const int h0i = 3 * N + 4 * i, h1i = h0i + 4;
        FL_TRI(h0i, h0i + 1, h1i); FL_TRI(h0i + 1, h1i + 1, h1i);
        FL_TRI(h0i + 2, h0i + 3, h1i + 2); FL_TRI(h0i + 3, h1i + 3, h1i + 2);
    }
    for (int i = 0; i + 1 < N; i++) {
        const int c0 = 3 * i, c1 = c0 + 3;
        FL_TRI(c0, c0 + 1, c1); FL_TRI(c0 + 1, c1 + 1, c1);
        FL_TRI(c0, c0 + 2, c1); FL_TRI(c0 + 2, c1 + 2, c1);
    }

    /* two light-blue veins inside the body, drifting to the tip */
    const float lanes[2] = {-0.32f, 0.30f};
    for (int v = 0; v < 2 && g.nl < FL_MAX_LINES; v++) {
        FlameGeom::Line &ln = g.line[g.nl++];
        const int M = st.quality ? 20 : 12;
        ln.n = M;
        ln.col = fade(st.vein, vis * k * (0.55f + 0.45f * bolts));
        ln.th = 1.0f * sc;
        for (int j = 0; j < M; j++) {
            const float u = 0.05f + 0.9f * (float)j / (float)(M - 1), s = u * Lg, sn = s / sc;
            const float hh = h0 * sh.prof(u) * wf;
            const float lat = (lanes[v] + (noise1(sn * 0.16f - tt2 * 0.8f + so + (float)v * 11.0f, 0) * 2.0f - 1.0f) * 0.35f) * hh;
            ln.xy[2 * j] = FL_MX(ox + s);
            ln.xy[2 * j + 1] = sh.spine(s, oy, FL_WAVE(s, u)) + lat;
        }
    }

    /* discharges: pulses leaving the icon, each with its own course (the hash of its cycle), to the tip */
    if (bolts > 0.02f) {
        static const float period[3] = {1.05f, 1.4f, 0.8f};
        const int B = st.quality ? 3 : 2;
        for (int j = 0; j < B; j++) {
            const float phase = t * st.speed / period[j] + (float)j * 0.37f + (float)side * 0.21f;
            const float cyc = floorf(phase), life = phase - cyc;
            const unsigned seed = hash_u32((unsigned)cyc * 7u + (unsigned)j + (unsigned)side * 131u);
            const float env = bolts * k * fminf(1.0f, life * 7.0f) * fminf(1.0f, (1.0f - life) * 3.0f);
            if (env < 0.02f || g.nl + 4 > FL_MAX_LINES || g.nd + 2 > FL_MAX_DISCS) {
                continue;
            }
            const float head = Lg * (0.04f + 0.96f * life), tail = fmaxf(0.0f, head - 0.24f * Lg);
            const float lane = (hash01(seed) * 2.0f - 1.0f) * 0.4f;
            const unsigned fl = (unsigned)floorf(t * 18.0f); /* the flicker: a slight re-jag 18 times a second */
            const int M = st.quality ? 22 : 14;
            float px[FL_MAX_PTS], py[FL_MAX_PTS], hhs[FL_MAX_PTS];
            for (int p = 0; p < M; p++) {
                const float s = tail + (head - tail) * (float)p / (float)(M - 1), u = s / Lg;
                const float hh = h0 * sh.prof(u) * wf;
                const float jag = (hash01(seed * 31u + (unsigned)p) * 2.0f - 1.0f) * 0.3f +
                                  (hash01(seed * 31u + (unsigned)p + 977u * fl) * 2.0f - 1.0f) * 0.12f;
                px[p] = FL_MX(ox + s);
                py[p] = sh.spine(s, oy, FL_WAVE(s, u)) + (lane + jag) * hh;
                hhs[p] = hh;
            }
            const float w[2] = {2.6f * sc, 1.2f * sc};
            const unsigned cols[2] = {fade(st.boltGlow, env), fade(st.boltCore, env)};
            for (int pass = 0; pass < 2; pass++) {
                FlameGeom::Line &ln = g.line[g.nl++];
                ln.n = M; ln.col = cols[pass]; ln.th = w[pass];
                for (int p = 0; p < M; p++) { ln.xy[2 * p] = px[p]; ln.xy[2 * p + 1] = py[p]; }
            }
            if (hash01(seed + 5u) > 0.35f) { /* a branch off the middle of it */
                const int kb = M / 2 + (int)(hash01(seed + 6u) * (float)M * 0.3f);
                const float dir = hash01(seed + 7u) > 0.5f ? 1.0f : -1.0f;
                const float bx[3] = {px[kb < M ? kb : M - 1], 0.0f, 0.0f};
                const float by0 = py[kb < M ? kb : M - 1];
                const float sgn = left ? 1.0f : -1.0f;
                const float x1 = bx[0] + sgn * 6.0f * sc, y1 = by0 + dir * 5.0f * sc;
                const float x2 = x1 + sgn * 5.0f * sc, y2 = y1 + dir * (4.0f + 4.0f * hash01(seed + 8u)) * sc;
                for (int pass = 0; pass < 2 && g.nl < FL_MAX_LINES; pass++) {
                    FlameGeom::Line &ln = g.line[g.nl++];
                    ln.n = 3; ln.col = fade(pass ? st.boltCore : st.boltGlow, env * 0.8f); ln.th = pass ? 0.9f * sc : 2.0f * sc;
                    ln.xy[0] = bx[0]; ln.xy[1] = by0; ln.xy[2] = x1; ln.xy[3] = y1; ln.xy[4] = x2; ln.xy[5] = y2;
                }
            }
            const float fr = (1.4f + 0.7f * hash01(seed + 9u)) * sc;
            g.disc[g.nd++] = {px[M - 1], py[M - 1], fr * 2.4f, fade(st.boltGlow, env * 0.55f), true};
            g.disc[g.nd++] = {px[M - 1], py[M - 1], fr, fade(st.flash, env), true};
            (void)hhs;
        }
    }
    /* Shorten only the part that protrudes past the Ultimate row toward the screen centre.
       Keep every point up to the plate edge unchanged; compress the overhang by a further 20 % (52 % total from the original length). */
    const float tailEdge = left ? ox + s0 : W - (ox + s0);
    for (int i = 0; i < g.nv; i++) {
        float &x = g.xy[2 * i];
        if (left ? x > tailEdge : x < tailEdge) {
            x = tailEdge + (x - tailEdge) * 0.48f;
        }
    }
    for (int i = 0; i < g.nl; i++) {
        for (int j = 0; j < g.line[i].n; j++) {
            float &x = g.line[i].xy[2 * j];
            if (left ? x > tailEdge : x < tailEdge) {
                x = tailEdge + (x - tailEdge) * 0.48f;
            }
        }
    }
    for (int i = 0; i < g.nd; i++) {
        float &x = g.disc[i].x;
        if (left ? x > tailEdge : x < tailEdge) {
            x = tailEdge + (x - tailEdge) * 0.48f;
        }
    }

    #undef FL_TRI
    #undef FL_WAVE
    #undef FL_MX
}

/* Gives it to the sink, in drawing order: the shade at the icon, the body, the lines, the flashes. */
template <class Sink>
void emit_flame(Sink &s, const FlameGeom &g) {
    for (int i = 0; i < g.nd; i++) {
        if (!g.disc[i].over) {
            s.disc(g.disc[i].x, g.disc[i].y, g.disc[i].r, g.disc[i].col);
        }
    }
    if (g.ni > 0) {
        s.mesh(g.xy, g.col, g.nv, g.idx, g.ni);
    }
    for (int i = 0; i < g.nl; i++) {
        s.path(g.line[i].xy, g.line[i].n, g.line[i].col, g.line[i].th, false);
    }
    for (int i = 0; i < g.nd; i++) {
        if (g.disc[i].over) {
            s.disc(g.disc[i].x, g.disc[i].y, g.disc[i].r, g.disc[i].col);
        }
    }
}

/* A slanted plate: its top shifted by lean, mirrored with X (the Lua's `plate`). */
template <class Sink>
void plate(Sink &s, bool left, float W, float x, float y, float w, float h, float lean, unsigned colour) {
    #define SP_X(v) (left ? (v) : W - (v))
    const float p[8] = {SP_X(x + lean), y, SP_X(x + w + lean), y, SP_X(x + w), y + h, SP_X(x), y + h};
    #undef SP_X
    s.poly(p, 4, colour);
}

/* Sparking-style energy plates: angular ends, layered body and a restrained animated-looking edge.
   Colours are selected by move class; geometry is mirrored by the same X transform as the original plates. */
struct EnergyPalette { unsigned glow, edge, body, inner, shine; };
inline EnergyPalette energy_palette(int kind) {
    if (kind == KIND_ULTIMATE) {
        return {0xD94BFF55u, 0xE77CFFFFu, 0x37104DEEu, 0x190A2BEFu, 0xF4C8FFFFu};
    }
    if (kind == KIND_SPECIAL) {
        return {0xFFCA3655u, 0xFFD45EFFu, 0x49300CEEu, 0x211606F0u, 0xFFF0A8FFu};
    }
    return {0x35CFFFFFu, 0x55DFFFFFu, 0x0B3657EEu, 0x071C32F0u, 0xC8F7FFFFu};
}
template <class Sink>
void energy_plate(Sink &s, bool left, float W, float x, float y, float w, float h,
                  float lean, const EnergyPalette &p, float opacity) {
    (void)lean;
    #define EP_X(v) (left ? (v) : W - (v))
    /* A clean rectangular plate. The dark body stays opaque; only the thin frame carries
       a restrained colour gradient from its brighter outer edge into the dark interior. */
    const float body[8] = {
        EP_X(x), y, EP_X(x + w), y,
        EP_X(x + w), y + h, EP_X(x), y + h
    };
    s.poly(body, 4, fade(p.body, opacity));

    const float frame[16] = {
        EP_X(x), y, EP_X(x + w), y,
        EP_X(x + w), y + h, EP_X(x), y + h,
        EP_X(x + 1.7f), y + 1.7f,
        EP_X(x + w - 1.7f), y + 1.7f,
        EP_X(x + w - 1.7f), y + h - 1.7f,
        EP_X(x + 1.7f), y + h - 1.7f
    };
    const unsigned colours[8] = {
        fade(p.edge, opacity * 0.58f), fade(p.edge, opacity * 0.58f),
        fade(p.edge, opacity * 0.58f), fade(p.edge, opacity * 0.58f),
        fade(p.edge, opacity * 0.12f), fade(p.edge, opacity * 0.12f),
        fade(p.edge, opacity * 0.12f), fade(p.edge, opacity * 0.12f)
    };
    static const unsigned short indices[24] = {
        0, 1, 5, 0, 5, 4,
        1, 2, 6, 1, 6, 5,
        2, 3, 7, 2, 7, 6,
        3, 0, 4, 3, 4, 7
    };
    s.mesh(frame, colours, 8, indices, 24);

    /* A very soft outer tint, not a neon outline. */
    s.path(body, 4, fade(p.glow, opacity * 0.16f), 2.0f, true);
    const float top[4] = {EP_X(x + 3.0f), y + 1.0f, EP_X(x + w - 3.0f), y + 1.0f};
    s.path(top, 2, fade(p.shine, opacity * 0.18f), 0.8f, false);
    #undef EP_X
}

/* A row is rotated as one visual unit. Button artwork is deliberately drawn by the
   original Sink, at a transformed centre, so glyphs and button symbols stay upright. */
struct RowTransform {
    float pivotX, pivotY, slope;
    void point(float x, float y, float *tx, float *ty) const {
        *tx = x - slope * (y - pivotY);
        *ty = y + slope * (x - pivotX);
    }
};
template <class Sink>
struct RowSink {
    Sink &base;
    RowTransform tr;
    void point(float x, float y, float *tx, float *ty) const { tr.point(x, y, tx, ty); }
    void poly(const float *xy, int n, unsigned c) {
        float p[16];
        for (int i = 0; i < n; i++) point(xy[2*i], xy[2*i+1], &p[2*i], &p[2*i+1]);
        base.poly(p, n, c);
    }
    void path(const float *xy, int n, unsigned c, float th, bool closed) {
        float p[2 * FL_MAX_PTS];
        n = n > FL_MAX_PTS ? FL_MAX_PTS : n;
        for (int i = 0; i < n; i++) point(xy[2*i], xy[2*i+1], &p[2*i], &p[2*i+1]);
        base.path(p, n, c, th, closed);
    }
    void mesh(const float *xy, const unsigned *cols, int nv, const unsigned short *idx, int ni) {
        /* The plate frame has eight vertices; the general cap keeps this proxy bounded. */
        float p[2 * 64];
        if (nv > 64) return;
        for (int i = 0; i < nv; i++) point(xy[2*i], xy[2*i+1], &p[2*i], &p[2*i+1]);
        base.mesh(p, cols, nv, idx, ni);
    }
    void text(float x, float y, const char *str, unsigned c, float size, int align,
              float fit, unsigned outline, float lean) {
        float tx, ty; point(x, y, &tx, &ty);
        /* ImSink's text lean shears glyph vertices around their baseline, matching
           the row's small rotation without rotating the button artwork. */
        base.text(tx, ty, str, c, size, align, fit, outline, lean + tr.slope);
    }
};

/* Modern button art uses the same PNGs as the TBO controls. L1 is the classic pill;
   the right stick keeps the same circular control language, with its direction made explicit. */
template <class Sink>
void icon(Sink &s, float cx, float cy, float r, int what, int dir, bool usable) {
    const unsigned fill = usable ? ICON : muted(ICON);
    const unsigned ring = usable ? ICON_RING : muted(ICON_RING);
    const unsigned mark = usable ? ICON_MARK : muted(ICON_MARK);
    const float labelSize = r * (13.0f / 9.5f);
    const float labelY = cy - labelSize * 0.48f;
    if (what == BTN_L1) {
        s.pill(cx, cy, r * 2.7f, r * 1.8f, fill, ring, 1.0f);
        s.text(cx, labelY, "L1", ICON_LABEL, labelSize, ALIGN_CENTER, 0.0f, ICON_LABEL_OUTLINE, 0.0f);
        return;
    }
    if (what == BTN_STICK_R) {
        s.disc(cx, cy, r, fill);
        s.circle(cx, cy, r, ring, 1.0f);
        s.text(cx, labelY, "R", ICON_LABEL, labelSize, ALIGN_CENTER, 0.0f, ICON_LABEL_OUTLINE, 0.0f);
        const float ay = dir == DIR_UP ? cy - r * 1.05f : cy + r * 1.05f;
        const float tip = dir == DIR_UP ? ay - r * 0.42f : ay + r * 0.42f;
        const float p[6] = {cx - r * 0.40f, ay, cx + r * 0.40f, ay, cx, tip};
        s.poly(p, 3, 0xFFFFFFFFu); /* keep the direction arrow clearly visible in both control profiles */
        return;
    }
    if (what == BTN_SQUARE || what == BTN_CIRCLE || what == BTN_TRIANGLE) {
        s.image(what == BTN_SQUARE ? ART_SQUARE : what == BTN_CIRCLE ? ART_CIRCLE : ART_TRIANGLE,
                cx - r, cy - r, cx + r, cy + r, usable);
        return;
    }
    if (what == BTN_R1) {
        s.pill(cx, cy, r * 2.7f, r * 1.8f, fill, ring, 1.0f);
        s.text(cx, labelY, "R1", ICON_LABEL, labelSize, ALIGN_CENTER, 0.0f, ICON_LABEL_OUTLINE, 0.0f);
        return;
    }
    s.disc(cx, cy, r, fill);
    s.circle(cx, cy, r, ring, 1.0f);
    if (what == BTN_CIRCLE) {
        s.circle(cx, cy, r * 0.45f, mark, 1.6f);
    } else if (what == BTN_TRIANGLE) {
        const float a = r * 0.5f;
        const float p[6] = {cx, cy - a, cx - a, cy + a * 0.75f, cx + a, cy + a * 0.75f};
        s.path(p, 3, mark, 1.6f, true);
    } else {
        s.text(cx, labelY, "L", ICON_LABEL, labelSize, ALIGN_CENTER, 0.0f, ICON_LABEL_OUTLINE, 0.0f);
        const float ay = dir == DIR_UP ? cy - r * 1.1f : cy + r * 1.1f;
        const float tip = dir == DIR_UP ? ay - r * 0.35f : ay + r * 0.35f;
        const float p[6] = {cx - r * 0.4f, ay, cx + r * 0.4f, ay, cx, tip};
        s.poly(p, 3, 0xFFFFFFFFu); /* the classic stick direction arrow is white too */
    }
}

/* One side's list (the Lua's `list`). t: its slide; sc: the size setting (1 = 100 %); W: the picture's width.
   fx (0..1), time, side, style: the Ultimate's energy effect (fx_step; 0 = the row as it was, and the other rows are
   the same at any fx). Sink needs, besides poly/path/circle/disc/pill/text: mesh, clip, unclip. */
template <class Sink>
void list(Sink &s, const FpSide &f, bool left, float t, float sc, float W, bool buttons, float fx = 0.0f,
          float time = 0.0f, int side = 0, const FlameStyle *style = 0, bool modernControls = false) {
    Row rows[FP_MOVES];
    const int n = rows_of(f, rows);
    #define SP_X(v) (left ? (v) : W - (v))
    const float step = 31.0f * sc;
    const bool showChanges = f.count >= 2;
    const float y0 = HUD_H - 16.0f - (float)(n + (showChanges ? 1 : 0)) * step;
    const float rowOffset = showChanges ? step : 0.0f;
    const float off = (1.0f - t) * -210.0f * sc;      /* slides in from the screen's edge */
    if (fx > 0.0f) { /* the Ultimate's flame: under every row, kept out of the rows above it by two clip rectangles */
        int iu = -1;
        for (int i = 0; i < n; i++) {
            if (rows[i].kind == KIND_ULTIMATE) {
                iu = i;
            }
        }
        if (iu >= 0) {
            const FlameStyle def = flame_style(1);
            const FlameStyle &st = style ? *style : def;
            const float yu = y0 + rowOffset + (float)iu * step;
            const float xu = 16.0f + 12.0f * sc + 24.0f * sc + off + 10.0f * sc; /* (as the row's below) */
            FlameGeom g;
            build_flame(g, st, left, W, xu - 13.0f * sc, yu + 10.5f * sc, sc, fx, time, side);
            const float xr = xu - 13.0f * sc + FL_PLATES_END * sc; /* the right end of the plates above it (= xu + 208 sc) */
            const float yb0 = yu - 5.0f * sc, yb1 = yu + 31.0f * sc, big = 4000.0f;
            if (left) { s.clip(-big, yb0, xr, yb1); } else { s.clip(W - xr, yb0, W + big, yb1); }
            emit_flame(s, g); /* inside the Ultimate's own band */
            s.unclip();
            if (left) { s.clip(xr, 0.0f, W + big, HUD_H); } else { s.clip(-big, 0.0f, W - xr, HUD_H); }
            emit_flame(s, g); /* and past the plates, where it rises into the free space */
            s.unclip();
        }
    }
    /* Match the HUD's gold switch emblem: it is only drawn for teams with 2+ members. */
    if (showChanges) {
        /* Header row: spans from the normal button-icon position to the far end of the move plates.
           It follows the same mirrored layout as the rest of each player's panel. */
        const float y = y0;
        const float x = 16.0f + 12.0f * sc + 24.0f * sc + off + 10.0f * sc;
        const EnergyPalette changesPalette = energy_palette(KIND_ULTIMATE);
        const float pivotX = SP_X(x + 83.0f * sc), pivotY = y + 10.5f * sc;
        const float slope = left ? -0.035f : 0.035f;
        RowSink<Sink> row = {s, {pivotX, pivotY, slope}};
        energy_plate(row, left, W, x - 28.0f * sc, y - 2.0f * sc, 222.0f * sc, 25.0f * sc,
                     11.0f * sc, changesPalette, t * 0.78f);
        row.text(SP_X(x + 14.0f * sc), y + 2.0f * sc, "Cambios", SPECIAL, 15.0f * sc,
                 left ? ALIGN_LEFT : ALIGN_RIGHT, 145.0f * sc, DIGIT_OUTLINE, 0.0f);
        if (buttons) {
            /* Keep the control artwork upright while moving its centre with the row. */
            float ix, iy;
            row.point(SP_X(x + 154.0f * sc), pivotY, &ix, &iy);
            icon(s, ix, iy, 9.5f * sc, BTN_L1, DIR_NONE, true);
            row.point(SP_X(x + 180.0f * sc), pivotY, &ix, &iy);
            icon(s, ix, iy, 9.5f * sc, BTN_R1, DIR_NONE, true);
        }
    }
    for (int i = 0; i < n; i++) {
        const Row &m = rows[i];
        const float y = y0 + rowOffset + (float)i * step;
        const bool ki = m.kind != KIND_SKILL; /* specials and the ultimate pay in ki bars */
        const float pf = m.kind == KIND_ULTIMATE ? sstep(fx / 0.6f) : 0.0f; /* how far its plate has given way to the flame */
        const float x = 16.0f + 12.0f * sc + 24.0f * sc + off + (ki ? 10.0f * sc : 0.0f);
        const float cost = ki ? (float)m.cost / 20000.0f : (float)m.cost / 100000.0f;
        const EnergyPalette palette = energy_palette(m.kind);
        const float plateH = m.kind == KIND_ULTIMATE ? 27.0f : 24.0f;
        const float plateY = y - (m.kind == KIND_ULTIMATE ? 3.0f : 1.5f) * sc;
        const float plateOpacity = m.usable ? 1.0f : 0.62f;
        const float pivotX = SP_X(x + 96.0f * sc), pivotY = y + 10.5f * sc;
        const float slope = left ? -0.035f : 0.035f;
        RowSink<Sink> row = {s, {pivotX, pivotY, slope}};
        energy_plate(row, left, W, x - 3.0f * sc, plateY, 198.0f * sc, plateH * sc,
                     11.0f * sc, palette, plateOpacity * (1.0f - pf));
        row.text(SP_X(x + 14.0f * sc), y + 3.0f * sc, m.name, m.usable ? (ki ? SPECIAL : TEXT) : TEXT_OFF, 13.0f * sc,
                 left ? ALIGN_LEFT : ALIGN_RIGHT, 160.0f * sc, pf > 0.02f ? fade(DIGIT_OUTLINE, 0.9f * pf) : 0u, 0.0f);
        if (ki) { /* ki cost: one segment a bar */
            const int bars = (int)fmaxf(1.0f, floorf(cost + 0.5f));
            for (int k = 1; k <= bars; k++) {
                const float sx = x + 16.0f * sc + (float)(k - 1) * 24.0f * sc;
                plate(row, left, W, sx, y + 23.0f * sc, 21.0f * sc, 4.0f * sc, 2.0f, m.usable ? (f.ki >= k * 20000 ? KI_ON : KI_OFF) : muted(KI_OFF));
            }
        } else { /* blast stocks: the number at the plate's end */
            char num[16];
            snprintf(num, sizeof(num), "%d", (int)floorf(cost + 0.5f));
             row.text(SP_X(x + 183.0f * sc), y - 4.0f * sc, num, m.usable ? TEXT : TEXT_OFF, 24.0f * sc, ALIGN_CENTER, 0.0f,
                     m.usable ? DIGIT_OUTLINE : muted(DIGIT_OUTLINE), 0.12f);
        }
        if (buttons) {
            const float bx = x - 13.0f * sc, by = y + 10.5f * sc, ir = 9.5f * sc;
            /* Transform each icon centre independently; the icon itself remains upright. */
            auto draw_icon = [&](float cx, int what, int dir) {
                float ix, iy; row.point(SP_X(cx), by, &ix, &iy);
                icon(s, ix, iy, ir, what, dir, m.usable);
            };
            if (modernControls) {
                /* Modern profile: R↑ / R↓ for skills; Triangle / Square / Circle for the other moves. */
                const int command = m.slot == 0 ? BTN_STICK_R : m.slot == 1 ? BTN_STICK_R :
                                    m.slot == 2 ? BTN_TRIANGLE : m.slot == 3 ? BTN_SQUARE : BTN_CIRCLE;
                const int direction = m.slot == 0 ? DIR_UP : m.slot == 1 ? DIR_DOWN : DIR_NONE;
                /* Keep every modern command in one vertical column.
                   Special/Ultimate rows add 10 units to the plate x; cancel that
                   offset for the icon without changing its row height. */
                draw_icon(bx - (ki ? 10.0f * sc : 0.0f), command, direction);
            } else if (m.kind == KIND_ULTIMATE) {
                /* Classic profile: L1 + Down + Triangle. */
                draw_icon(bx - 46.0f * sc, BTN_L1, DIR_NONE);
                draw_icon(bx - 23.0f * sc, -1, DIR_DOWN);
                draw_icon(bx, BTN_TRIANGLE, DIR_NONE);
            } else {
                /* Classic profile: L1 + the original button and optional direction. */
                draw_icon(bx - (m.dir != DIR_NONE ? 46.0f : 23.0f) * sc, BTN_L1, DIR_NONE);
                draw_icon(bx, m.button, DIR_NONE);
                if (m.dir != DIR_NONE) {
                    draw_icon(bx - 23.0f * sc, -1, m.dir);
                }
            }
        }
    }
    #undef SP_X
}

} /* namespace skillpanel */

#endif