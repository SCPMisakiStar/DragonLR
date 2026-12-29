/* The Modern HUD's design and animation, free of any drawing library (port/src/gs/modern_hud_ui.cpp draws it with ImGui;
   port/tests/modern_hud/ tests it with a recording sink). It is the layout and the animation of the script mod
   Efecto/modern_hud.lua (the BT4decomp port's "HUD Style: Modern"), written natively: the same numbers, the same
   order of drawing, the same animation, from what fight_panels.c reads of the fight (FpState). It reads no game memory
   and draws no random number.
   Coordinates: the layout is in units of the picture's height / 940 ("design units"), from the side's own edge toward
   the middle; View maps them to window pixels (u pixels a unit), mirrored on the right side. Colours: 0xRRGGBBAA. */
#ifndef PORT_MODERN_HUD_LAYOUT_H
#define PORT_MODERN_HUD_LAYOUT_H

#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "fight_panels.h"

namespace modernhud {

typedef unsigned Rgba;
const float kRefH = 940.0f;
const float kPi = 3.14159265f;

inline float clamp01(float v) { return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }
inline float fmin2(float a, float b) { return a < b ? a : b; }
inline float fmax2(float a, float b) { return a > b ? a : b; }

/* ------------------------------------------------------------------------------------------------- the layout */
const float kBarX0 = 341, kBarX1 = 741;
const float kPipX = 214, kPipStep = 19.5f, kPipW = 14.5f, kPipH = 17, kPipY = 21;
const float kKiX = 196, kKiStep = 70, kKiW = 67;
const float kFaceX = 100, kFaceY = 92, kArtW = 236;

/* each health bar's colour by how many are left counting the one being spent (1 = the last): dark, light */
const float kBar[7][2][3] = {
    {{232, 52, 40}, {255, 128, 92}},   {{245, 132, 20}, {255, 196, 90}},  {{236, 202, 30}, {255, 240, 130}},
    {{40, 200, 70}, {170, 255, 130}},  {{30, 196, 180}, {150, 255, 236}}, {{40, 140, 245}, {150, 210, 255}},
    {{150, 90, 245}, {214, 180, 255}},
};
const float kOutline[4] = {0, 0, 0, 0.9f};   /* every part's outline */
const float kLost[4] = {228, 28, 28, 0.95f}; /* health and ki just lost, before it runs down */
const float kMp[2][3] = {{130, 210, 255}, {40, 110, 255}};              /* powered-up fill */
const float kKiBorder[3] = {235, 235, 235};                                /* white empty-cell frame */                                  /* permanent gold frame */
const float kKiBack[3] = {115, 115, 115};                                      /* grey empty-cell interior */                                          /* black empty-cell interior */
const float kKiFill[2][3] = {{220, 165, 35}, {190, 125, 15}};                /* brighter, more vivid gold normal ki fill */
const float kKi[2][2][3] = {{{255, 222, 84}, {240, 168, 10}}, {{255, 170, 60}, {255, 96, 30}}}; /* original Max Power/Powered Up palette */
const float kStatColour[4][3] = {{232, 70, 52}, {70, 200, 255}, {120, 150, 255}, {255, 210, 60}};
const char *const kStatShort[4] = {"ATK", "SPD", "DEF", "KI"};
const char *const kMsgLabel[5] = {"combo-counter/0/0", "combo-max-power/0/0", "combo-lock-on/0/0", "combo-first-attack/0/0", "combo-boost/0/0"};
const char *const kMsgEnglish[5] = {"Counter!", "MAX POWER!", "Lock on", "First Attack!", "BOOST!"};
const float kMsgColour[5][3] = {{255, 120, 30}, {40, 160, 255}, {255, 170, 30}, {235, 70, 40}, {255, 140, 20}};

/* Every row follows the health line's curve. Keep its two outer endpoints fixed,
   but invert the bow around the straight line joining the first reserve to the bar's end. */
inline float curve(float x) {
    const float x0 = kPipX, x1 = kBarX1;
    const float y0 = 20.0f + 0.000105f * (x0 - 150.0f) * (x0 - 150.0f);
    const float y1 = 20.0f + 0.000105f * (x1 - 150.0f) * (x1 - 150.0f);
    const float t = (x - x0) / (x1 - x0);
    const float chord = y0 + (y1 - y0) * t;
    return chord + 0.000105f * (x - x0) * (x1 - x);
}

/* ------------------------------------------------------------------------------------------------- the view */
struct View {
    bool right;
    float u, ox, oy, W;
    float dx, dy;
    float sx, sy;
    float X(float x) const { return ox + (right ? W - x * u * sx : x * u * sx) + dx; }
    float Y(float y) const { return oy + y * u * sy + dy; }
};

/* ------------------------------------------------------------------------------------------------- the animation */
struct Anim {
    bool init;
    int key;
    double frameAt, hitAt, kiAt;
    float trail, lastHp, ki, kiTrail, lastKi, blast, mp, mpMode;
    uint8_t kiGlowMask; /* cells that have begun charging keep their halo until emptied */
    float stat[4];
    bool up[4];
    bool hitSeqSet, comboOn, dmgToSet, msgSeqSet, msgOn;
    unsigned hitSeq, msgSeq;
    double comboAt, comboOutAt, popAt, dmgAt, msgAt;
    int hits, msg;
    float dmgFrom, dmgTo, dmgFor;
    Anim() { reset(); }
    void reset() {
        memset(this, 0, sizeof(*this));
        frameAt = -1.0; hitAt = kiAt = -1e9; comboAt = comboOutAt = popAt = dmgAt = msgAt = -1e9;
    }
};

/* what one side's drawing is given (from FpSide) */
struct SideIn {
    int active, chara, hp, hpMax, ki, kiMax, blast, blastMax, maxPower;
    bool poweredUp;
    int status[4];        /* 1 raised, -1 lowered, 0 as it was: attack, speed, defence, ki */
    int hudHits, hudDamage;
    unsigned hitSeq, msgSeq;
    int msg;
};
inline SideIn side_in(const FpSide &f) {
    SideIn in;
    memset(&in, 0, sizeof(in));
    in.active = f.active;
    in.ki = f.ki; in.kiMax = f.kiMax; in.blast = f.blast; in.blastMax = f.blastMax; in.maxPower = f.maxPower;
    in.poweredUp = f.poweredUp != 0;
    if (f.active >= 0 && f.active < FP_MEMBERS) {
        in.chara = f.m[f.active].chara; in.hp = f.m[f.active].hp; in.hpMax = f.m[f.active].hpMax;
    }
    for (int k = 0; k < 4; k++) {
        in.status[k] = (f.statMask >> k & 1) ? ((f.statUp >> k & 1) ? 1 : -1) : 0; /* (as mods.c gives them) */
    }
    in.hudHits = f.hudHits; in.hudDamage = f.hudDamage; in.hitSeq = f.hitSeq; in.msg = f.msg; in.msgSeq = f.msgSeq;
    return in;
}

/* the damage the plate shows: counting from the old value to the new */
inline float shown_damage(const Anim &an, double now) {
    const float t = an.dmgFor > 0.0f ? clamp01((float)((now - an.dmgAt) / an.dmgFor)) : 1.0f;
    return an.dmgFrom + (an.dmgTo - an.dmgFrom) * t;
}
/* "12,345" ("12.345" with a dot), or the plain number below 1000 */
inline void damage_text(char *out, int size, int dmg, bool dot) {
    if (dmg >= 1000) {
        snprintf(out, (size_t)size, "%d%c%03d", dmg / 1000, dot ? '.' : ',', dmg % 1000);
    } else {
        snprintf(out, (size_t)size, "%d", dmg);
    }
}

struct Timer { bool set; int value; bool clock; };

struct Strip { float top[2 * 100], bot[2 * 100]; Rgba ct[100], cb[100]; int n; };

/* a Sink draws, in window pixels:
     band(top, bot, ct, cb, n)   two lines of n points (x, y pairs) and a colour at each: a strip, smooth edges
     path(pts, n, c, th, closed), poly(pts, n, c) (convex, filled), disc(x, y, r, c), glow(x, y, r, inner, mid)
     portrait(side, x, y, w, flip, window[4], fade[4], tint)  the fighter's portrait placed by its face
     text(x, y, s, size, c, align, TextOpts)  align 0 left, 1 centre, 2 right; y is the top, or the baseline */
struct TextOpts {
    bool grad; Rgba bottom;    /* the fill shaded from the colour to this */
    Rgba outline; float outlineSize; /* alpha 0: none; pixels */
    float lean; bool baseline;
    int follow;                /* 1: x is a gap after the end of the text drawn before; -1: before its start */
    float fit;                 /* a width in pixels to fit in (0: any) */
    TextOpts() : grad(false), bottom(0), outline(0), outlineSize(0), lean(0), baseline(false), follow(0), fit(0) {}
};

struct Offsets {
    float portraitX, portraitY, stocksX, stocksY, healthX, healthY, kiX, kiY, statsX, statsY, comboX, comboY, timerX, timerY;
    float portraitScale, stocksScale, healthScale, kiScale, statsScale, comboScale, timerScale;
    float portraitAlpha, stocksAlpha, healthAlpha, kiAlpha, statsAlpha, comboAlpha, timerAlpha;
    float portraitWidth, portraitHeight, stocksWidth, stocksHeight, healthWidth, healthHeight, kiWidth, kiHeight, statsWidth, statsHeight, comboWidth, comboHeight, timerWidth, timerHeight;
    uint32_t portraitColor, stocksColor, healthColor, kiColor, statsColor, comboColor, timerColor;
    Offsets() : portraitX(0), portraitY(0), stocksX(0), stocksY(0), healthX(0), healthY(0), kiX(0), kiY(0), statsX(0), statsY(0), comboX(0), comboY(0), timerX(0), timerY(0), portraitScale(1), stocksScale(1), healthScale(1), kiScale(1), statsScale(1), comboScale(1), timerScale(1), portraitAlpha(1), stocksAlpha(1), healthAlpha(1), kiAlpha(1), statsAlpha(1), comboAlpha(1), timerAlpha(1), portraitWidth(1), portraitHeight(1), stocksWidth(1), stocksHeight(1), healthWidth(1), healthHeight(1), kiWidth(1), kiHeight(1), statsWidth(1), statsHeight(1), comboWidth(1), comboHeight(1), timerWidth(1), timerHeight(1), portraitColor(0xFFFFFFFFu), stocksColor(0xFFFFFFFFu), healthColor(0xFFFFFFFFu), kiColor(0xFFFFFFFFu), statsColor(0xFFFFFFFFu), comboColor(0xFFFFFFFFu), timerColor(0xFFFFFFFFu) {}
};

template <class Sink>
struct Painter {
    Sink &s;
    float u, ox, oy, W;
    float A;
    float tintR, tintG, tintB;
    double now;
    Painter(Sink &sink, float u_, float ox_, float oy_, float W_, float A_, double now_) : s(sink), u(u_), ox(ox_), oy(oy_), W(W_), A(A_), tintR(1.0f), tintG(1.0f), tintB(1.0f), now(now_) {}

    /* Keep the two side HUDs inside their half of the available width. The layout is authored
       for a 16:9 picture; narrower pictures (notably 4:3) compress horizontal coordinates only. */
    float horizontal_fit(float extent = 741.0f) const {
        if (u <= 0.0f || extent <= 0.0f) return 1.0f;
        const float halfWidthInDesignUnits = W / (2.0f * u);
        return halfWidthInDesignUnits < extent ? halfWidthInDesignUnits / extent : 1.0f;
    }
    View view(bool right, float dx = 0.0f, float dy = 0.0f, float sx = 1.0f, float sy = 1.0f) const { View v; v.right = right; v.u = u; v.ox = ox; v.oy = oy; v.W = W; v.dx = dx; v.dy = dy; v.sx = sx * horizontal_fit(); v.sy = sy; return v; }
    void set_tint(uint32_t c) { tintR = (float)((c >> 16) & 255u) / 255.0f; tintG = (float)((c >> 8) & 255u) / 255.0f; tintB = (float)(c & 255u) / 255.0f; }

    Rgba rgba(float r, float g, float b, float a) const {
        r *= tintR; g *= tintG; b *= tintB;
        int al = (int)floorf(255.0f * a * A + 0.5f);
        al = al < 0 ? 0 : al > 255 ? 255 : al;
        return ((unsigned)floorf(r) << 24) | ((unsigned)floorf(g) << 16) | ((unsigned)floorf(b) << 8) | (unsigned)al;
    }
    Rgba col(const float *c, float k, float a) const { return rgba(fmin2(255.0f, c[0] * k), fmin2(255.0f, c[1] * k), fmin2(255.0f, c[2] * k), a); }
    static Rgba mix(Rgba a, Rgba b, float t) {
        unsigned r = 0;
        for (int sh = 0; sh < 32; sh += 8) {
            const float x = (float)((a >> sh) & 255u), y = (float)((b >> sh) & 255u);
            r |= ((unsigned)floorf(x + (y - x) * t + 0.5f) & 255u) << sh;
        }
        return r;
    }
    Rgba outlineC() const { return rgba(kOutline[0], kOutline[1], kOutline[2], kOutline[3]); }
    Rgba lostC() const { return rgba(kLost[0], kLost[1], kLost[2], kLost[3]); }

    /* A strip along the curve from x0 to x1: its top `off` under the curve, th0 thick at x0 and th1 at x1, the top edge
       running cutL / cutR further than the bottom at the ends (their slant). Colours c0 -> c1 across (along x from gx0
       to gx1) when `across`, else top c0, bottom c1. */
    void strip(Strip &st, const View &v, float x0, float x1, float off, float th0, float th1, float cutL, float cutR, Rgba c0, Rgba c1,
               bool across = false, float gx0 = 0.0f, float gx1 = 0.0f, bool draw = true) {
        int n = (int)ceilf((x1 - x0) / 10.0f);
        n = n < 1 ? 1 : n > 95 ? 95 : n;
        for (int i = 0; i <= n; i++) {
            const float t = (float)i / (float)n;
            const float xb = x0 + (x1 - x0) * t, xt = x0 + cutL + (x1 + cutR - x0 - cutL) * t, th = th0 + (th1 - th0) * t;
            st.top[2 * i] = v.X(xt); st.top[2 * i + 1] = v.Y(curve(xt) + off);
            st.bot[2 * i] = v.X(xb); st.bot[2 * i + 1] = v.Y(curve(xb) + off + th);
            if (across) {
                const float g = gx1 > gx0 ? clamp01((xb - gx0) / (gx1 - gx0)) : 0.0f;
                st.ct[i] = st.cb[i] = mix(c0, c1, g);
            } else {
                st.ct[i] = c0; st.cb[i] = c1;
            }
        }
        st.n = n + 1;
        if (draw) {
            s.band(st.top, st.bot, st.ct, st.cb, st.n);
        }
    }
    /* A steady 12-layer gold edge based on the character-change panel, fitted to a ki cell. */
    void gold_edge_glow(const Strip &st) {
        const int last = st.n - 1;
        float shape[8] = {
            st.top[0], st.top[1],
            st.top[2 * last], st.top[2 * last + 1],
            st.bot[2 * last], st.bot[2 * last + 1],
            st.bot[0], st.bot[1]
        };
        float center[2] = {0.0f, 0.0f};
        for (int i = 0; i < 4; i++) { center[0] += shape[2 * i] * 0.25f; center[1] += shape[2 * i + 1] * 0.25f; }
        const float halfW = (shape[2] - shape[0]) * 0.5f;
        const float halfH = (shape[7] - shape[1]) * 0.5f;
        /* Fixed halo: at most 0.9 units outwards per side, leaving room inside the 3-unit gap
           between neighbouring ki cells. The vertical spread gives it visible thickness. */
        for (int layer = 12; layer >= 1; layer--) {
            const float t = (float)layer / 12.0f;
            const float growX = 1.0f + 0.9f * t / halfW;
            const float growY = 1.0f + 3.0f * t / halfH;
            float expanded[8];
            for (int i = 0; i < 4; i++) {
                expanded[2 * i] = center[0] + (shape[2 * i] - center[0]) * growX;
                expanded[2 * i + 1] = center[1] + (shape[2 * i + 1] - center[1]) * growY;
            }
            const float alpha = 0.025f + 0.0075f * (float)layer;
            s.poly(expanded, 4, rgba(255, 205, 60, alpha));
        }
    }

    void gold_edge_line(const Strip &st) {
        const int last = st.n - 1;
        const float shape[8] = {
            st.top[0], st.top[1],
            st.top[2 * last], st.top[2 * last + 1],
            st.bot[2 * last], st.bot[2 * last + 1],
            st.bot[0], st.bot[1]
        };
        s.path(shape, 4, rgba(255, 215, 105, 190.0f / 255.0f), 1.25f * u, true);
    }

    /* Max Power: animated electrical paths stay attached to both ends of the blue fill.
       Their travelling waves move along the charged portion as the right endpoint advances. */
    void draw_max_power_particles(const View &v, float x0, float x1, float progress) {
        if (progress <= 0.015f || x1 <= x0) return;
        const float span = x1 - x0;
        const float centerY = 50.0f;
        const float pulse = 0.78f + 0.22f * sinf((float)now * 13.0f);
        const float fractions[7] = {0.0f, 0.16f, 0.33f, 0.50f, 0.67f, 0.84f, 1.0f};

        /* Each bolt spans the whole blue line. Only its interior points move:
           both ends remain locked to the beginning and the current charge tip. */
        for (int i = 0; i < 4; ++i) {
            const float phase = (float)now * (8.0f + (float)i * 1.35f) + (float)i * 1.73f;
            const float direction = (i & 1) ? -1.0f : 1.0f;
            float pts[14];
            for (int p = 0; p < 7; ++p) {
                const float t = fractions[p];
                const float x = x0 + span * t;
                float yOffset = 0.0f;
                if (p > 0 && p < 6) {
                    const float travelling = phase - t * 10.5f;
                    const float envelope = 0.65f + 0.35f * sinf(t * 3.14159265f);
                    yOffset = direction * envelope *
                        (2.7f * sinf(travelling) + 0.8f * sinf(travelling * 1.9f + (float)i));
                }
                pts[2 * p] = v.X(x);
                pts[2 * p + 1] = v.Y(curve(x) + centerY + yOffset);
            }
            s.path(pts, 7, rgba(25, 125, 255, 0.88f * pulse), 4.8f * u, false);
            s.path(pts, 7, rgba(125, 215, 255, 0.98f * pulse), 2.1f * u, false);
            s.path(pts, 7, rgba(245, 252, 255, pulse), 0.95f * u, false);
        }

        /* Both attachment points sparkle; the right one follows the growing fill. */
        const float startX = v.X(x0), startY = v.Y(curve(x0) + centerY);
        const float tipX = v.X(x1), tipY = v.Y(curve(x1) + centerY);
        s.glow(startX, startY, 8.0f * u, rgba(210, 245, 255, 0.82f * pulse),
               rgba(55, 155, 255, 0.58f * pulse));
        s.glow(tipX, tipY, 13.0f * u, rgba(210, 245, 255, 0.95f * pulse),
               rgba(55, 155, 255, 0.72f * pulse));
        s.glow(tipX, tipY, 7.0f * u, rgba(255, 255, 255, 0.95f * pulse),
               rgba(135, 220, 255, 0.58f * pulse));
        s.disc(startX, startY, 1.8f * u, rgba(220, 245, 255, 0.92f * pulse));
        s.disc(tipX, tipY, 2.7f * u, rgba(255, 255, 255, pulse));
        s.disc(tipX, tipY, 1.25f * u, rgba(255, 255, 255, 1.0f));
    }

    /* Powered Up has a white-gold flash at the retreating end of its fill.
       It deliberately has no electrical paths: violet sparks remain independent. */
    void draw_powered_up_tip(const View &v, float tipX) {
        const float tipY = curve(tipX) + 49.0f;
        const float pulse = 0.76f + 0.24f * sinf((float)now * 14.0f);
        const float px = v.X(tipX), py = v.Y(tipY);
        s.glow(px, py, 12.0f * u, rgba(255, 245, 205, 0.92f * pulse),
               rgba(255, 185, 55, 0.62f * pulse));
        s.glow(px, py, 6.5f * u, rgba(255, 255, 255, 0.98f * pulse),
               rgba(255, 220, 125, 0.70f * pulse));
        s.disc(px, py, 2.5f * u, rgba(255, 255, 255, pulse));
        s.disc(px, py, 1.1f * u, rgba(255, 255, 255, 1.0f));
    }

    /* Powered Up gets its own violet atmosphere and drifting white/violet motes.
       The aura hugs both long edges; sparks orbit the full five-section silhouette. */
    void draw_powered_up_aura(const View &v, float x0, float x1, const float *heights) {
        /* A broader, layered violet aura makes the full silhouette stand out from the background. */
        for (int i = 0; i <= 16; ++i) {
            const float t = (float)i / 16.0f;
            const float x = x0 + (x1 - x0) * t;
            const float scaled = t * 5.0f;
            const int section = scaled >= 4.0f ? 4 : (int)scaled;
            const float local = section == 4 ? 0.0f : scaled - (float)section;
            const float h0 = heights[section];
            const float h1 = section < 4 ? heights[section + 1] : heights[section];
            const float height = h0 + (h1 - h0) * local;
            const float y = curve(x) + 44.0f;
            const float wobble = 2.4f * sinf((float)now * 2.6f + t * 9.0f);
            s.glow(v.X(x), v.Y(y - 3.0f + wobble), 16.0f * u,
                   rgba(210, 135, 255, 0.48f), rgba(130, 45, 235, 0.22f));
            s.glow(v.X(x), v.Y(y + height + 3.0f + wobble), 15.0f * u,
                   rgba(195, 110, 255, 0.42f), rgba(115, 35, 220, 0.18f));
        }
    }

    /* Powered Up: intermittent, clearly visible violet-white lightning bolts
       appear at changing positions along the whole five-section bar. */
    void draw_powered_up_lightning(const View &v, float x0, float x1, const float *heights) {
        if (x1 <= x0) return;
        const int tick = (int)floor(now * 5.5);
        for (int i = 0; i < 8; ++i) {
            /* A stable hash per time slice makes each bolt jump to a new random-looking
               position and shape without introducing nondeterministic game state. */
            const float seed = (float)(tick * 17 + i * 31);
            const float r0 = 0.5f + 0.5f * sinf(seed * 12.9898f + 0.7f);
            const float r1 = 0.5f + 0.5f * sinf(seed * 7.233f + 2.1f);
            const float r2 = 0.5f + 0.5f * sinf(seed * 19.731f + 4.3f);
            const float t = 0.035f + 0.93f * r0;
            const float x = x0 + (x1 - x0) * t;
            const float scaled = t * 5.0f;
            const int section = scaled >= 4.0f ? 4 : (int)scaled;
            const float local = section == 4 ? 0.0f : scaled - (float)section;
            const float h0 = heights[section];
            const float h1 = section < 4 ? heights[section + 1] : heights[section];
            const float height = h0 + (h1 - h0) * local;
            const float side = (i & 1) ? -1.0f : 1.0f;
            const float length = 9.0f + 9.0f * r1;
            const float sway = (r2 - 0.5f) * 9.0f;
            const float baseY = curve(x) + 44.0f + (side < 0.0f ? height : 0.0f);
            const float pts[10] = {
                v.X(x), v.Y(baseY),
                v.X(x + sway * 0.22f), v.Y(baseY + side * length * 0.32f),
                v.X(x - sway * 0.38f), v.Y(baseY + side * length * 0.61f),
                v.X(x + sway), v.Y(baseY + side * length * 0.82f),
                v.X(x + sway * 0.72f), v.Y(baseY + side * length)
            };
            const float pulse = 0.72f + 0.28f * sinf((float)now * 18.0f + i * 2.4f);
            s.path(pts, 5, rgba(125, 55, 220, 0.90f * pulse), 5.2f * u, false);
            s.path(pts, 5, rgba(220, 165, 255, 0.98f * pulse), 2.7f * u, false);
            s.path(pts, 5, rgba(235, 205, 255, 0.98f * pulse), 1.15f * u, false);
            const float bx = v.X(x), by = v.Y(baseY);
            s.glow(bx, by, 7.0f * u, rgba(235, 195, 255, 0.72f * pulse),
                   rgba(155, 75, 245, 0.38f * pulse));
        }
    }

    void draw_powered_up_sparks(const View &v, float x0, float x1, const float *heights) {
        for (int i = 0; i < 28; ++i) {
            const float phase = (float)fmod(now * (0.13 + 0.018 * (i % 5)) + i * 0.137, 1.0);
            const float x = x0 + 2.0f + (x1 - x0 - 4.0f) * phase;
            const float edge = (i & 1) ? -1.0f : 1.0f;
            const float t = (x - x0) / (x1 - x0);
            const float scaled = t * 5.0f;
            const int section = scaled >= 4.0f ? 4 : (int)scaled;
            const float local = section == 4 ? 0.0f : scaled - (float)section;
            const float h0 = heights[section];
            const float h1 = section < 4 ? heights[section + 1] : heights[section];
            const float height = h0 + (h1 - h0) * local;
            const float drift = 3.5f + 4.0f * sinf((float)now * 3.1f + i * 1.7f);
            const float y = curve(x) + 44.0f + (edge > 0.0f ? 0.0f : height)
                          + edge * drift;
            const float px = v.X(x), py = v.Y(y);
            const float pulse = 0.45f + 0.55f * (0.5f + 0.5f * sinf((float)now * 6.0f + i * 2.4f));
            const float radius = (i % 4 == 0 ? 2.5f : 1.55f) * u;
            const Rgba colour = (i % 3 == 0)
                ? rgba(255, 255, 255, pulse)
                : rgba(220, 165, 255, 0.95f * pulse);
            s.glow(px, py, (i % 4 == 0 ? 9.0f : 6.5f) * u,
                   rgba(220, 155, 255, 0.48f * pulse), rgba(145, 65, 235, 0.20f * pulse));
            s.disc(px, py, radius, colour);
        }
    }

    void outline(const Strip &st, Rgba c, float th) {
        float pts[2 * 200];
        int k = 0;
        for (int i = 0; i < st.n; i++) { pts[k++] = st.top[2 * i]; pts[k++] = st.top[2 * i + 1]; }
        for (int i = st.n - 1; i >= 0; i--) { pts[k++] = st.bot[2 * i]; pts[k++] = st.bot[2 * i + 1]; }
        s.path(pts, k / 2, c, th * u, true);
    }
    /* a four-cornered plate (clockwise from top left) with a colour at each corner; points in pixels */
    void plate(const float *a, const float *b, const float *c, const float *d, Rgba ca, Rgba cb, Rgba cc, Rgba cd) {
        const float top[4] = {a[0], a[1], b[0], b[1]}, bot[4] = {d[0], d[1], c[0], c[1]};
        const Rgba ct[2] = {ca, cb}, cbt[2] = {cd, cc};
        s.band(top, bot, ct, cbt, 2);
    }

    /* text leaning forward, outlined, its fill shaded top to bottom; x is where it starts on the side (it runs toward the
       middle of the screen: right-aligned on the right side) */
    void text_fx(const View &v, const char *t, float x, float baseY, float size, Rgba top, Rgba bot, Rgba line, float lineK, bool follow) {
        TextOpts o;
        o.grad = true; o.bottom = bot; o.outline = line; o.outlineSize = size * u * (lineK > 0.0f ? lineK : 0.08f);
        o.lean = 0.16f; o.baseline = true; o.follow = follow ? (v.right ? -1 : 1) : 0;
        s.text(follow ? x * u : v.X(x), v.Y(baseY), t, size * u, top, v.right ? 2 : 0, o);
    }
    void number(const View &v, const char *t, float x, float y, float size) {
        TextOpts o;
        o.grad = true; o.bottom = rgba(169, 226, 255, 1); o.outline = rgba(4, 10, 28, 0.95f); o.outlineSize = size * u * 0.06f;
        o.lean = 0.16f; o.baseline = true;
        s.text(v.X(x), v.Y(y), t, size * u, rgba(255, 255, 255, 1), 1, o);
    }

    /* the blade round the blast number: an arc, lit up to t */
    template <class F>
    void blade(Strip &st, const View &v, float t, F colours) {
        const float cx = 60, cy = 236, r = 64, a0 = -kPi / 2 - 0.25f, a1 = 0.15f;
        const int n = 36;
        for (int i = 0; i <= n; i++) {
            const float k = (float)i / n * t, a = a0 + (a1 - a0) * k, w = 1.2f + 8.0f * sinf(kPi * fmin2(1.0f, k * 1.1f));
            st.top[2 * i] = v.X(cx + cosf(a) * r); st.top[2 * i + 1] = v.Y(cy + sinf(a) * r);
            st.bot[2 * i] = v.X(cx + cosf(a) * (r - w)); st.bot[2 * i + 1] = v.Y(cy + sinf(a) * (r - w));
            st.ct[i] = st.cb[i] = colours((float)i / n * t);
        }
        st.n = n + 1;
        s.band(st.top, st.bot, st.ct, st.cb, st.n);
    }

    void draw_stats(const View &v, const SideIn &f, Anim &an, float dt) {
        int n = 0;
        for (int k = 0; k < 4; k++) {
            const int st = f.status[k];
            const bool on = st != 0;
            an.stat[k] += ((on ? 1.0f : 0.0f) - an.stat[k]) * clamp01(dt * 10.0f);
            if (an.stat[k] < 0.02f) {
                continue;
            }
            if (on) {
                an.up[k] = st > 0; /* (while it fades out: the way it was) */
            }
            const bool up = an.up[k];
            const float a = an.stat[k];
            const float x = 204.0f + (float)n * 40.0f, sz = 30.0f;
            const float y = curve(x + 15.0f) + 64.0f;
            n++;
            const float keep = A;
            A = A * a;
            const float p0[2] = {v.X(x + 6), v.Y(y)}, p1[2] = {v.X(x + sz + 6), v.Y(y)}, p2[2] = {v.X(x + sz), v.Y(y + sz)}, p3[2] = {v.X(x), v.Y(y + sz)};
            const Rgba back = rgba(6, 14, 34, 0.8f);
            plate(p0, p1, p2, p3, back, back, back, back);
            const float quad[8] = {p0[0], p0[1], p1[0], p1[1], p2[0], p2[1], p3[0], p3[1]};
            s.path(quad, 4, col(kStatColour[k], 1, up ? 0.9f : 0.45f), 1.4f * u, true);
            const float ts = 20.0f * u;
            TextOpts o;
            o.outline = rgba(4, 10, 28, 0.9f); o.outlineSize = 1.2f * u; o.fit = (sz - 6) * u;
            s.text(v.X(x + 3 + sz / 2), v.Y(y + sz / 2) - ts * 0.5f, kStatShort[k], ts, up ? rgba(255, 255, 255, 1) : rgba(150, 150, 160, 0.9f), 1, o);
            /* the arrow at the chip's corner: up green, down red */
            const float ax = v.X(x + sz + 2), ay = v.Y(y + (up ? 5 : sz - 5)), ar = 6 * u;
            const float tri[6] = {ax, up ? ay - ar : ay + ar, ax + ar, up ? ay + ar * 0.7f : ay - ar * 0.7f, ax - ar, up ? ay + ar * 0.7f : ay - ar * 0.7f};
            s.poly(tri, 3, up ? rgba(92, 255, 122, 1) : rgba(255, 75, 58, 1));
            s.path(tri, 3, rgba(4, 10, 28, 0.9f), 1.5f * u, true);
            A = keep;
        }
    }

    void draw_combo(const View &v, const SideIn &f, Anim &an, const char *wordHits, const char *wordDamage, const char *const *msgs, bool dot) {
        if (!an.hitSeqSet || f.hitSeq != an.hitSeq) {
            an.hitSeq = f.hitSeq; an.hitSeqSet = true;
            if (f.hudHits >= 2) {
                if (!an.comboOn) { an.comboAt = now; }
                an.comboOn = true; an.hits = f.hudHits; an.popAt = now;
            } else if (an.comboOn) {
                an.comboOn = false; an.comboOutAt = now;
            }
        }
        if (f.hudDamage >= 0 && (!an.dmgToSet || (float)f.hudDamage != an.dmgTo)) {
            const float shown = shown_damage(an, now);
            an.dmgFrom = (an.comboOn && (float)f.hudDamage > an.dmgTo) ? shown : 0.0f; /* (as the game: a new combo counts from 0) */
            an.dmgTo = (float)f.hudDamage; an.dmgToSet = true; an.dmgAt = now;
            const float diff = an.dmgTo - an.dmgFrom;
            an.dmgFor = diff > 6000.0f ? fmin2(1.5f, diff / 9500.0f) : 0.6f;
        }
        if (!an.msgSeqSet || f.msgSeq != an.msgSeq) {
            if (an.msgSeqSet) {
                an.msg = (f.msg >= 0 && f.msg < 5) ? f.msg : 0;
                an.msgAt = now; an.msgOn = true;
            }
            an.msgSeq = f.msgSeq; an.msgSeqSet = true;
        }
        const float inK = an.comboOn ? clamp01((float)((now - an.comboAt) / 0.15)) : 1.0f - clamp01((float)((now - an.comboOutAt) / 0.25));
        const float msgT = (float)(now - an.msgAt);
        const bool msgOn = an.msgOn && msgT < 1.4f;
        if (inK <= 0.0f && !msgOn) {
            return;
        }
        const float x0 = 214, y0 = 188;
        const float keep = A;
        if (inK > 0.0f) {
            A = keep * inK;
            const float slide = (1.0f - inK) * -40.0f; /* (slides in from its edge, and out back to it) */
            const float pop = 1.0f + 0.18f * (1.0f - clamp01((float)((now - an.popAt) / 0.18)));
            char num[16];
            snprintf(num, sizeof(num), "%d", an.hits > 999 ? 999 : an.hits);
            /* Compact two-line counter: metallic hits, a galaxy-like divider, then damage only. */
            text_fx(v, num, x0 + 24 + slide, y0 + 38, 47.0f * pop, rgba(245, 247, 255, 1), rgba(132, 145, 174, 1), rgba(8, 12, 30, 0.95f), 0.055f, false);
            text_fx(v, wordHits, 7, y0 + 35, 30.0f, rgba(245, 248, 255, 1), rgba(174, 190, 220, 1), rgba(8, 12, 30, 0.95f), 0.045f, true);

            /* Nebula divider: overlapping, softly coloured clouds with a faint
               irregular stellar core. Keep it inside the existing divider band. */
            const float lineY = v.Y(y0 + 48);
            const float lineL = x0 + slide + 41.0f, lineW = 150.0f;
            const float phase = (float)now;
            for (int i = 0; i <= 26; ++i) {
                const float t = (float)i / 26.0f;
                const float x = lineL + lineW * t;
                const float wave = sinf(t * 17.0f + phase * 0.72f) * 3.0f
                                 + sinf(t * 31.0f - phase * 0.43f) * 1.6f;
                const float y = v.Y(y0 + 48.0f + wave);
                const float px = v.X(x);
                const float envelope = 0.55f + 0.45f * sinf(t * 3.1415926f);
                const float pulse = 0.82f + 0.18f * sinf(phase * 1.8f + t * 13.0f);
                const float cloud = envelope * pulse;
                const float radius = (14.0f + 6.0f * (0.5f + 0.5f * sinf(t * 23.0f + 1.0f))) * u;
                s.glow(px, y, radius * 1.65f,
                       rgba(65, 55, 190, 0.26f * cloud), rgba(35, 20, 105, 0.0f));
                s.glow(px, y, radius,
                       rgba(80, 145, 255, 0.42f * cloud), rgba(90, 55, 205, 0.0f));
                s.glow(px, y, radius * 0.48f,
                       rgba(155, 205, 255, 0.48f * cloud), rgba(125, 105, 245, 0.0f));
                /* Secondary offset wisps add depth without widening the divider. */
                const float wisp = 0.5f + 0.5f * sinf(t * 39.0f - phase * 0.91f);
                s.glow(v.X(x + 1.8f * sinf(phase + t * 8.0f)),
                       v.Y(y0 + 48.0f + wave + (wisp - 0.5f) * 8.0f),
                       radius * (0.72f + 0.22f * wisp),
                       rgba(105, 85, 235, 0.22f * cloud),
                       rgba(55, 35, 155, 0.0f));
            }
            /* A thin, broken-looking core prevents the cloud from reading as a bar. */
            for (int i = 0; i < 13; ++i) {
                const float t = (float)i / 12.0f;
                const float x = lineL + lineW * t;
                const float wave = sinf(t * 17.0f + phase * 0.72f) * 2.5f
                                 + sinf(t * 31.0f - phase * 0.43f) * 1.4f;
                const float px = v.X(x);
                const float py = v.Y(y0 + 48.0f + wave);
                if ((i % 3) != 1) {
                    const float core[4] = {px - 5.0f * u, py, px + 5.0f * u, py};
                    s.path(core, 2, rgba(180, 215, 255, 0.315f), 0.75f * u, false);
                }
            }
            /* Tiny stars and brighter knots scattered through the nebula. */
            for (int i = 0; i < 11; ++i) {
                const float seed = (float)(i * 37 + 11);
                const float t = 0.06f + 0.88f * (0.5f + 0.5f * sinf(seed * 1.73f));
                const float x = lineL + lineW * t;
                const float y = y0 + 48.0f + sinf(t * 17.0f + phase * 0.72f) * 3.0f
                              + sinf(t * 31.0f - phase * 0.43f) * 1.6f
                              + sinf(seed * 2.31f) * 5.0f;
                const float px = v.X(x), py = v.Y(y);
                const float twinkle = 0.55f + 0.45f * sinf(phase * 3.2f + seed);
                const float radius = (i % 4 == 0 ? 1.35f : 0.7f) * u;
                s.glow(px, py, (i % 4 == 0 ? 7.0f : 4.0f) * u,
                       rgba(125, 185, 255, 0.36f * twinkle), rgba(90, 80, 220, 0.0f));
                s.disc(px, py, radius, rgba(225, 240, 255, 0.66f * twinkle));
            }
            const float flareX = v.X(lineL + lineW * 0.5f);
            s.glow(flareX, lineY, 20.0f * u, rgba(155, 195, 255, 0.315f),
                   rgba(95, 85, 230, 0.0f));
            s.disc(flareX, lineY, 1.4f * u, rgba(245, 250, 255, 0.66f));

            if (an.dmgTo > 0.0f) {
                int dmg = (int)floorf(shown_damage(an, now) + 0.5f);
                dmg = dmg > 99999 ? 99999 : dmg;
                char t[24];
                damage_text(t, sizeof(t), dmg, dot);
                TextOpts damageOpts;
                damageOpts.grad = true;
                damageOpts.bottom = rgba(125, 145, 180, 1);
                damageOpts.outline = rgba(5, 9, 24, 0.98f);
                damageOpts.outlineSize = 2.0f * u;
                damageOpts.lean = 0.10f;
                damageOpts.baseline = true;
                s.text(v.X(x0 + 116 + slide), v.Y(y0 + 82), t, 50.0f * u, rgba(246, 248, 255, 1), 1, damageOpts);
            }
        }
        if (msgOn) { /* the event banner: in 0.1 s, held 1.2 s, out 0.1 s (as the game's) */
            const float a = msgT < 0.1f ? msgT / 0.1f : msgT > 1.3f ? (1.4f - msgT) / 0.1f : 1.0f;
            A = keep * clamp01(a);
            const float slide = (1.0f - clamp01(msgT / 0.1f)) * -30.0f;
            const float by = y0 + 98, bw = 250;
            const float *c = kMsgColour[an.msg];
            const float p0[2] = {v.X(x0 + 10 + slide), v.Y(by)}, p1[2] = {v.X(x0 + bw + slide), v.Y(by)}, p2[2] = {v.X(x0 + bw - 10 + slide), v.Y(by + 34)}, p3[2] = {v.X(x0 + slide), v.Y(by + 34)};
            plate(p0, p1, p2, p3, col(c, 1, 0.95f), col(c, 1, 0), col(c, 1, 0), col(c, 1, 0.95f));
            text_fx(v, msgs[an.msg], x0 + 18 + slide, by + 26, 25.0f, rgba(255, 255, 255, 1), rgba(255, 241, 200, 1), rgba(30, 8, 4, 0.9f), 0.0f, false);
        }
        A = keep;
    }

    void draw_timer(const Timer &timer, float cxPx, float dyPx, float scale = 1.0f, float alpha = 1.0f, float width = 1.0f, float height = 1.0f, uint32_t color = 0xFFFFFFFFu) {
        if (!timer.set) {
            return;
        }
        const float baseU = u, baseA = A, keepR = tintR, keepG = tintG, keepB = tintB;
        u = baseU * (scale > 0.0f ? scale : 1.0f); A = baseA * clamp01(alpha); set_tint(color);
        const float ux = u * (width > 0.0f ? width : 1.0f), uy = u * (height > 0.0f ? height : 1.0f);
        /* (the Lua draws at hud.w / 2 and 6 / 62 units from the top: here pixels from the picture's centre line) */
        /* The Modern HUD timer is text-only: no panel, outline, shadow or blue underline. */
        const float cx = cxPx, h = 62 * uy, top = oy + dyPx + 6 * uy;
        if (timer.clock && timer.value < 0) { /* no limit: a lemniscate, leaning as the numbers do */
            float pts[2 * 64];
            const float rx = 34 * ux, ry = 34 * uy;
            for (int i = 0; i < 64; i++) {
                const float t = 2 * kPi * (float)i / 64.0f, dd = 1.0f + sinf(t) * sinf(t);
                const float x = rx * cosf(t) / dd, y = ry * sinf(t) * cosf(t) / dd * 1.25f;
                pts[2 * i] = cx + x - 0.16f * y; pts[2 * i + 1] = top + h * 0.5f + y;
            }
            s.path(pts, 64, rgba(4, 10, 28, 0.95f), 12 * fmin2(ux, uy), true);
            s.path(pts, 64, rgba(225, 245, 255, 1), 5 * fmin2(ux, uy), true);
            u = baseU; A = baseA; tintR = keepR; tintG = keepG; tintB = keepB;
            return;
        }
        const int t = timer.value > 999 ? 999 : timer.value < 0 ? 0 : timer.value;
        char num[16];
        snprintf(num, sizeof(num), "%d", t);
        TextOpts o;
        o.grad = false; o.outline = rgba(0, 0, 0, 1);
        o.outlineSize = 52 * fmin2(ux, uy) * 0.08f; o.lean = 0.16f; o.baseline = true;
        s.text(cx, oy + dyPx + 56 * uy, num, 52 * fmin2(ux, uy), rgba(255, 255, 255, 1), 1, o);
        u = baseU; A = baseA; tintR = keepR; tintG = keepG; tintB = keepB;
    }

    void draw_side(int side, bool right, const SideIn &f, Anim &an, const Offsets &offsets, bool portraits, bool gauges, bool health, bool kiGauge, bool stocks, bool stats, bool combo, const char *wordHits, const char *wordDamage,
                   const char *const *msgs, bool dot) {
        (void)side;
        View v = view(right);
        const float baseU = u;
        if (!gauges) {
            if (combo) { const float keepA = A, r = tintR, g = tintG, b = tintB; u = baseU * offsets.comboScale * 1.08f; A = keepA * offsets.comboAlpha; set_tint(offsets.comboColor); const float comboX = (right ? -offsets.comboX : offsets.comboX) * baseU; draw_combo(view(right, comboX, offsets.comboY * baseU, offsets.comboWidth * 1.08f, offsets.comboHeight * 1.08f), f, an, wordHits, wordDamage, msgs, dot); u = baseU; A = keepA; tintR = r; tintG = g; tintB = b; }
            return;
        }
        const float hpMax = f.hpMax > 0 ? (float)f.hpMax : 10000.0f;
        const float hp = fmin2(fmax2((float)f.hp, 0.0f), hpMax);
        int bars = ((int)hpMax + 9999) / 10000;
        bars = bars < 1 ? 1 : bars > 7 ? 7 : bars;
        int left = 0;
        if (hp > 0) { left = ((int)hp + 9999) / 10000; left = left > bars ? bars : left; }
        const float dt = an.frameAt >= 0.0 ? fmin2((float)(now - an.frameAt), 0.25f) : 0.0f;
        an.frameAt = now;
        const int key = (f.active << 16) | (f.chara + 1);
        if (!an.init || key != an.key) {
            an.init = true; an.key = key; an.trail = hp; an.lastHp = hp; an.ki = (float)f.ki; an.blast = (float)f.blast;
            an.kiTrail = (float)f.ki; an.lastKi = (float)f.ki; an.mp = (float)f.maxPower / 30000.0f;
            an.mpMode = (f.maxPower > 0 || f.poweredUp) ? 1.0f : 0.0f;
        }
        if (hp < an.lastHp) { an.hitAt = now; } /* (each hit of a combo keeps the white standing while it goes on) */
        an.lastHp = hp;
        if (hp < an.trail - 0.5f) {
            if (now - an.hitAt > 0.45) { /* then it runs down to the health */
                an.trail = fmax2(an.trail - fmax2(2500.0f, (an.trail - hp) * 3.0f) * dt, hp);
            }
        } else {
            an.trail = hp;
        }
        const float kiBefore = an.ki;
        an.ki = an.ki + ((float)f.ki - an.ki) * clamp01(dt * 14.0f);
        const bool kiRising = an.ki > kiBefore + 0.01f;
        /* ki spent: as health, the part just lost stands in red, then runs down to the ki. It stands as long as ki keeps
           going: a charged attack spends it in steps. */
        if ((float)f.ki < an.lastKi) { an.kiAt = now; }
        an.lastKi = (float)f.ki;
        if ((float)f.ki < an.kiTrail - 0.5f) {
            if (now - an.kiAt > 0.9) {
                an.kiTrail = fmax2(an.kiTrail - fmax2(15000.0f, (an.kiTrail - (float)f.ki) * 3.0f) * dt, (float)f.ki);
            }
        } else {
            an.kiTrail = (float)f.ki;
        }
        an.blast = an.blast + ((float)f.blast - an.blast) * clamp01(dt * 10.0f);
        an.mp = an.mp + (clamp01((float)f.maxPower / 30000.0f) - an.mp) * clamp01(dt * 14.0f);
        const float mpModeTarget = (f.maxPower > 0 || f.poweredUp) ? 1.0f : 0.0f;
        an.mpMode += (mpModeTarget - an.mpMode) * clamp01(dt * 12.0f);

        /* the corner's shade, so that the parts read over a bright sky */
        s.glow(v.X(80), v.Y(40), 620 * u, rgba(5, 12, 32, 0.55f), rgba(5, 12, 32, 0.22f));

        /* the fighter */
        if (portraits) {
            const float keepA = A, r = tintR, g = tintG, b = tintB; u = baseU * offsets.portraitScale; A = keepA * offsets.portraitAlpha; set_tint(offsets.portraitColor);
            View portraitV = view(right, offsets.portraitX * baseU, offsets.portraitY * baseU, offsets.portraitWidth, offsets.portraitHeight);
            const float wx0 = portraitV.X(0), wx1 = portraitV.X(230);
            const float win[4] = {fmin2(wx0, wx1), portraitV.Y(0), fmax2(wx0, wx1), portraitV.Y(210)};
            const float fade[4] = {portraitV.X(kFaceX + 8), portraitV.Y(kFaceY - 10), 52 * u * offsets.portraitWidth, 116 * u * offsets.portraitHeight};
            s.portrait(side, portraitV.X(kFaceX), portraitV.Y(kFaceY), kArtW * u * offsets.portraitWidth, right, win, fade, rgba(255, 255, 255, 1), offsets.portraitHeight);
            u = baseU; A = keepA; tintR = r; tintG = g; tintB = b;
        }

        Strip st;
        if (stocks) {
        const float keepA = A, r = tintR, g = tintG, b = tintB; u = baseU * offsets.stocksScale; A = keepA * offsets.stocksAlpha; set_tint(offsets.stocksColor);
        View stockV = view(right, offsets.stocksX * baseU, offsets.stocksY * baseU, offsets.stocksWidth, offsets.stocksHeight); /* independently scaled stock gauge */
        /* blast stock: the number under the fighter, the blade round it lit as the next stock fills */
        const float stock = an.blast / 100000.0f;
        const int count = (int)floorf(stock + 0.001f), most = f.blastMax / 100000;
        const float part = (count >= most && most > 0) ? 1.0f : stock - (float)count;
        const Rgba dark = rgba(6, 16, 40, 0.85f);
        blade(st, stockV, 1.0f, [dark](float) { return dark; });
        outline(st, outlineC(), 1 * u);
        if (part > 0.01f) {
            const Rgba c0 = rgba(70, 170, 255, 1), c1 = rgba(215, 250, 255, 1);
            blade(st, stockV, part, [c0, c1](float t) { return mix(c0, c1, t); });
        }
        char num[8];
        snprintf(num, sizeof(num), "%d", count < 0 ? 0 : count > 99 ? 99 : count);
        number(stockV, num, 58, 258, 66);
        u = baseU; A = keepA; tintR = r; tintG = g; tintB = b;
        }

        /* health shakes for a moment after a hit */
        const float shake = (now - an.hitAt) < 0.25 ? (1.0f - (float)(now - an.hitAt) / 0.25f) * 3.0f : 0.0f;
        View w = view(right, offsets.healthX * baseU, offsets.healthY * baseU);
        if (shake > 0.0f) {
            w = view(right, cosf((float)fmod(now, 6.2831853 / 70.0) * 70.0f) * shake * baseU * 0.4f * (right ? -1.0f : 1.0f) + offsets.healthX * baseU,
                     sinf((float)fmod(now, 6.2831853 / 90.0f) * 90.0f) * shake * baseU * 0.6f + offsets.healthY * baseU);
        }

        if (health) {
        const float keepA = A, r = tintR, g = tintG, b = tintB; u = baseU * offsets.healthScale; A = keepA * offsets.healthAlpha; set_tint(offsets.healthColor);
        /* Leave a real centre gap for the health bar's slanted end caps and outlines.
           Include the user width and horizontal offset so 4:3 cannot make the two bars overlap. */
        const float healthExtent = 741.0f * offsets.healthWidth + 24.0f +
            (offsets.healthScale > 0.0f ? fabsf(offsets.healthX) / offsets.healthScale : fabsf(offsets.healthX));
        w.u = u; w.sx = offsets.healthWidth * horizontal_fit(healthExtent); w.sy = offsets.healthHeight;
        /* the reserve bars: one pip per bar after the one being spent, each in its bar's colour */
        /* Keep all six reserve slots visible, even when this fighter has fewer than seven bars. */
        for (int i = 0; i < 6; i++) {
            const float x = kPipX + (float)i * kPipStep;
            const int n = i + 1;
            if (n < left) {
                strip(st, w, x, x + kPipW, kPipY, kPipH, kPipH, 4, 4, col(kBar[n - 1][1], 1, 1), col(kBar[n - 1][0], 1, 1));
            } else {
                strip(st, w, x, x + kPipW, kPipY, kPipH, kPipH, 4, 4, rgba(8, 18, 40, 0.85f), rgba(8, 18, 40, 0.85f));
            }
            outline(st, outlineC(), 1 * u);
        }

        /* the health bar: the bar being spent over the next one's colour, the damage just taken in red */
        const float x0 = kBarX0, x1 = kBarX1, len = x1 - x0;
        #define MH_THICK(x) (16.0f - 6.0f * ((x) - x0) / len)
        strip(st, w, x0 - 3, x1 + 3, 15, 22, 16, 10, 14, rgba(4, 10, 26, 0.9f), rgba(4, 10, 26, 0.9f));
        outline(st, outlineC(), 1.2f * u);
        const float barPart = left > 0 ? clamp01((hp - (float)(left - 1) * 10000.0f) / 10000.0f) : 0.0f;
        if (left > 1) {
            strip(st, w, x0, x1, 18, MH_THICK(x0), MH_THICK(x1), 8, 12, col(kBar[left - 2][0], 0.72f, 1), col(kBar[left - 2][1], 0.8f, 1), true, x0, x1);
        }
        const float trailPart = left > 0 ? clamp01((an.trail - (float)(left - 1) * 10000.0f) / 10000.0f) : 0.0f;
        if (trailPart > barPart + 0.002f) {
            const float xe = x0 + len * trailPart;
            strip(st, w, x0, xe, 18, MH_THICK(x0), MH_THICK(xe), 8, 8, lostC(), lostC());
        }
        if (barPart > 0.002f && left > 0) {
            const float xe = x0 + len * barPart;
            strip(st, w, x0, xe, 18, MH_THICK(x0), MH_THICK(xe), 8, 8, col(kBar[left - 1][0], 1, 1), col(kBar[left - 1][1], 1, 1), true, x0, x1);
            /* the shine along its top: its ends on the bar's own slanted ends */
            const float s0 = 5, s1 = 4, c0 = 8 * s0 / MH_THICK(x0), c1 = 8 * s1 / MH_THICK(xe);
            strip(st, w, x0 + 8 - c0, xe + 8 - c1, 18, s0, s1, c0, c1, rgba(255, 255, 255, 0.35f), rgba(255, 255, 255, 0.35f));
        }
        #undef MH_THICK
        u = baseU; A = keepA; tintR = r; tintG = g; tintB = b;
        }

        if (kiGauge) {
        const float keepA = A, r = tintR, g = tintG, b = tintB; u = baseU * offsets.kiScale; A = keepA * offsets.kiAlpha; set_tint(offsets.kiColor);
        View kiView = view(right, offsets.kiX * baseU, offsets.kiY * baseU, offsets.kiWidth, offsets.kiHeight);
        /* ki: one cell per bar, close together, along the same stroke. Then the max power gauge: charging on with full ki
           fills it, shown as blue spreading over the full cells; when it is full the powered-up mode begins and the same
           gauge is its time, running down in blue. */
        int kiBars = f.kiMax > 0 ? (f.kiMax + 19999) / 20000 : 5;
        kiBars = kiBars < 1 ? 1 : kiBars > 8 ? 8 : kiBars;
        const float ki = an.ki / 20000.0f, mpCells = an.mp * (float)kiBars;
        const bool mp = f.poweredUp; /* the powered-up state itself (FpSide::poweredUp), not "ki is full" */
        const float pulse = mp ? 0.85f + 0.15f * sinf((float)fmod(now, 6.2831853 / 8.0) * 8.0f) : 1.0f;
        const float charge = (!mp && an.mp > 0.004f) ? 0.8f + 0.2f * sinf((float)fmod(now, 6.2831853 / 14.0) * 14.0f) : 1.0f; /* (a quicker flicker while it fills) */
        const bool normalKiStyle = !mp && an.mp <= 0.004f;
        const float *m0 = kMp[0], *m1 = kMp[1];
        const float kiRowEnd = kKiX + (float)(kiBars - 1) * kKiStep + kKiW;
        const float kiRowWidth = kiRowEnd - kKiX;
        const float cellsKeepA = A;
        A *= (1.0f - an.mpMode);
        const float *oldK0 = kKi[0][0], *oldK1 = kKi[0][1];
        if (mp) { oldK0 = m0; oldK1 = m1; }
        for (int i = 0; i < kiBars; i++) {
            const float x = kKiX + (float)i * kKiStep;
            const float fill = mp ? clamp01(mpCells - (float)i) : clamp01(ki - (float)i);
            const float previousFill = mp ? fill : clamp01(kiBefore / 20000.0f - (float)i);
            const float g = mp ? 0.0f : clamp01(mpCells - (float)i);
            const bool on = fill >= 0.999f;
            if (normalKiStyle) {
                /* Gold styling applies only to ordinary ki, not to Max Power charging or Powered Up. */
                strip(st, kiView, x, x + kKiW, 44, 12, 12, 6, 6,
                      col(kKiBorder, 1.0f, 1), col(kKiBorder, 1.0f, 1), false);
                /* Once a cell starts filling, keep its halo even if charging stops part-way.
                   Clear it only when that cell is emptied; a full cell therefore stays lit too. */
                const uint8_t cellBit = (uint8_t)(1u << i);
                if (fill <= 0.001f) { an.kiGlowMask = (uint8_t)(an.kiGlowMask & (uint8_t)~cellBit); }
                else if (fill >= 0.999f || (kiRising && fill > previousFill + 0.0001f)) {
                    an.kiGlowMask = (uint8_t)(an.kiGlowMask | cellBit);
                }
                const bool goldGlow = (an.kiGlowMask & cellBit) != 0;
                if (goldGlow) { gold_edge_glow(st); }
                s.band(st.top, st.bot, st.ct, st.cb, st.n);
                outline(st, outlineC(), 1.0f * u);
                if (goldGlow) { gold_edge_line(st); }
                strip(st, kiView, x + 2.5f, x + 2.5f + (kKiW - 5), 46.5f, 7, 7, 5, 5,
                      col(kKiBack, 1.0f, 0.85f), col(kKiBack, 1.0f, 0.85f));
            } else {
                /* Keep the original appearance for Max Power charging and the active Powered Up state. */
                strip(st, kiView, x, x + kKiW, 44, 12, 12, 6, 6,
                      rgba(6, 14, 34, 0.85f), rgba(6, 14, 34, 0.85f));
                outline(st, outlineC(), ((on || g > 0.0f) ? 2.0f : 1.2f) * u);
            }
            const float lost = mp ? 0.0f : clamp01(an.kiTrail / 20000.0f - (float)i);
            if (lost > fill + 0.01f) {
                strip(st, kiView, x + 2.5f, x + 2.5f + (kKiW - 5) * lost, 46.5f, 7, 7, 5, 5, lostC(), lostC());
            }
            if (fill > 0.01f) {
                const float *f0 = normalKiStyle ? kKiFill[0] : oldK0;
                const float *f1 = normalKiStyle ? kKiFill[1] : oldK1;
                strip(st, kiView, x + 2.5f, x + 2.5f + (kKiW - 5) * fill, 46.5f, 7, 7, 5, 5,
                      col(f0, normalKiStyle ? 1.0f : pulse, 1), col(f1, normalKiStyle ? 1.0f : pulse, 1));
            }
            if (g > 0.01f) {
                strip(st, kiView, x + 2.5f, x + 2.5f + (kKiW - 5) * g, 46.5f, 7, 7, 5, 5,
                      col(m0, charge, 1), col(m1, charge, 1));
            }
        }
        A = cellsKeepA;
        if (an.mpMode > 0.001f) {
            A *= an.mpMode;
            const float progress = clamp01(an.mp);

            if (!mp) {
                /* Max Power flames sit behind the gauge; electrical arcs are still drawn over its charge line. */
                /* Max Power charging: restore the original single navy bar and centered blue line. */
                strip(st, kiView, kKiX, kiRowEnd, 44, 12, 12, 6, 6,
                      rgba(8, 27, 68, 1), rgba(5, 17, 46, 1));
                outline(st, outlineC(), 1.0f * u);
                if (progress > 0.001f) {
                    const float lineStart = kKiX + 4.0f;
                    const float lineEnd = lineStart + (kiRowWidth - 8.0f) * progress;
                    strip(st, kiView, lineStart, lineEnd, 49.0f, 2.0f, 2.0f, 0, 0,
                          rgba(130, 210, 255, 1), rgba(40, 110, 255, 1));
                    draw_max_power_particles(kiView, lineStart, lineEnd, progress);
                }
            } else {
                /* Powered Up: five connected sections that widen continuously.
                   Each section starts at the previous section's ending height. */
                const float heights[5] = {16.0f, 18.0f, 20.0f, 22.5f, 25.0f};
                const float sectorWidth = kiRowWidth / 5.0f;
                Strip sections[5];
                float contour[2 * 100];
                int contourCount = 0;

                /* The top edge stays level; the lower edge widens from one
                   section's starting height to the next height. The fifth
                   section remains at the final 25-unit thickness. */
                for (int i = 0; i < 5; ++i) {
                    const float x0 = kKiX + sectorWidth * (float)i;
                    const float x1 = (i == 4) ? kiRowEnd : kKiX + sectorWidth * (float)(i + 1);
                    const float endHeight = (i < 4) ? heights[i + 1] : heights[i];
                    strip(sections[i], kiView, x0, x1, 44.0f, heights[i], endHeight,
                          i == 0 ? 5.0f : 0.0f, i == 4 ? 5.0f : 0.0f,
                          rgba(48, 24, 82, 1), rgba(30, 14, 55, 1));
                    for (int p = (i == 0 ? 0 : 1); p < sections[i].n; ++p) {
                        contour[2 * contourCount] = sections[i].top[2 * p];
                        contour[2 * contourCount + 1] = sections[i].top[2 * p + 1];
                        ++contourCount;
                    }
                }
                /* Build one closed perimeter for the entire five-section
                   silhouette. A single path avoids seams and doubled strokes
                   where neighbouring section outlines used to meet. */
                int perimeterCount = 0;
                for (int i = 0; i < 5; ++i) {
                    const Strip &section = sections[i];
                    for (int p = (i == 0 ? 0 : 1); p < section.n; ++p) {
                        contour[2 * perimeterCount] = section.top[2 * p];
                        contour[2 * perimeterCount + 1] = section.top[2 * p + 1];
                        ++perimeterCount;
                    }
                }
                for (int i = 4; i >= 0; --i) {
                    const Strip &section = sections[i];
                    for (int p = section.n - 1; p >= (i == 4 ? 0 : 1); --p) {
                        contour[2 * perimeterCount] = section.bot[2 * p];
                        contour[2 * perimeterCount + 1] = section.bot[2 * p + 1];
                        ++perimeterCount;
                    }
                }
                draw_powered_up_aura(kiView, kKiX, kiRowEnd, heights);
                s.path(contour, perimeterCount, rgba(190, 160, 255, 1), 3.0f * u, true);

                /* Gold follows the same widening profile and stays inset inside
                   the violet frame throughout the fill animation. */
                for (int i = 0; i < 5; ++i) {
                    const float x0 = kKiX + sectorWidth * (float)i;
                    const float x1 = (i == 4) ? kiRowEnd : kKiX + sectorWidth * (float)(i + 1);
                    const float width = x1 - x0;
                    const float startHeight = heights[i];
                    const float endHeight = (i < 4) ? heights[i + 1] : heights[i];
                    const float sectorProgress = clamp01(progress * 5.0f - (float)i);
                    if (sectorProgress > 0.001f) {
                        /* Fill nearly the whole violet interior: keep only a
                           narrow safety margin so the background cannot show as
                           a conspicuous gap at the start of the first section. */
                        const float inset = 1.5f;
                        const float fillStart = x0 + inset;
                        const float fillEnd = fillStart + (width - 2.0f * inset) * sectorProgress;
                        const float t0 = (fillStart - x0) / width;
                        const float t1 = (fillEnd - x0) / width;
                        const float fillHeight0 = startHeight + (endHeight - startHeight) * t0 - 2.0f;
                        const float fillHeight1 = startHeight + (endHeight - startHeight) * t1 - 2.0f;
                        strip(st, kiView, fillStart, fillEnd, 46.0f, fillHeight0,
                              fillHeight1, 0, 0,
                              rgba(255, 205, 65, 1), rgba(220, 145, 20, 1));
                    }
                }

                /* Track the exact end of the active gold section as it drains. */
                if (progress > 0.001f) {
                    const float activeScaled = progress * 5.0f;
                    int activeSection = (int)activeScaled;
                    float sectorProgress = activeScaled - (float)activeSection;
                    if (activeSection >= 5) {
                        activeSection = 4;
                        sectorProgress = 1.0f;
                    } else if (sectorProgress < 0.001f && activeSection > 0) {
                        --activeSection;
                        sectorProgress = 1.0f;
                    }
                    const float activeX0 = kKiX + sectorWidth * (float)activeSection;
                    const float activeX1 = activeSection == 4
                        ? kiRowEnd : kKiX + sectorWidth * (float)(activeSection + 1);
                    const float tipX = activeX0 + 1.5f
                        + (activeX1 - activeX0 - 3.0f) * sectorProgress;
                    draw_powered_up_tip(kiView, tipX);
                }

                /* One filled quadrilateral per divider: unlike stroked paths,
                   this has no doubled centre line or overlapping end caps. */
                for (int i = 1; i < 5; ++i) {
                    const float x = kKiX + sectorWidth * (float)i;
                    const float topY = curve(x) + 44.0f;
                    const float joinHeight = heights[i];
                    const float xTop = kiView.X(x);
                    const float yTop = kiView.Y(topY);
                    const float xBottom = kiView.X(x);
                    const float yBottom = kiView.Y(topY + joinHeight);
                    const float dx = xBottom - xTop;
                    const float dy = yBottom - yTop;
                    const float length = sqrtf(dx * dx + dy * dy);
                    const float halfWidth = 1.0f * u;
                    const float nx = length > 0.001f ? -dy / length * halfWidth : halfWidth;
                    const float ny = length > 0.001f ? dx / length * halfWidth : 0.0f;
                    const float divider[8] = {
                        xTop + nx, yTop + ny,
                        xTop - nx, yTop - ny,
                        xBottom - nx, yBottom - ny,
                        xBottom + nx, yBottom + ny
                    };
                    s.poly(divider, 4, rgba(0, 0, 0, 1));
                }
                draw_powered_up_sparks(kiView, kKiX, kiRowEnd, heights);
                draw_powered_up_lightning(kiView, kKiX, kiRowEnd, heights);
            }
        }
        A = keepA; u = baseU; tintR = r; tintG = g; tintB = b;
        }
        if (stats) { const float keepA = A, r = tintR, g = tintG, b = tintB; u = baseU * offsets.statsScale; A = keepA * offsets.statsAlpha; set_tint(offsets.statsColor); draw_stats(view(right, offsets.statsX * baseU, offsets.statsY * baseU, offsets.statsWidth, offsets.statsHeight), f, an, dt); u = baseU; A = keepA; tintR = r; tintG = g; tintB = b; }
        if (combo) { const float keepA = A, r = tintR, g = tintG, b = tintB; u = baseU * offsets.comboScale * 1.08f; A = keepA * offsets.comboAlpha; set_tint(offsets.comboColor); const float comboX = (right ? -offsets.comboX : offsets.comboX) * baseU; draw_combo(view(right, comboX, offsets.comboY * baseU, offsets.comboWidth * 1.08f, offsets.comboHeight * 1.08f), f, an, wordHits, wordDamage, msgs, dot); u = baseU; A = keepA; tintR = r; tintG = g; tintB = b; }
    }
};

/* ------------------------------------------------------------------------------------------------- the HUD */
struct Labels {
    const char *hits, *damage;       /* HITS / DAMAGE (translated) */
    const char *msg[5];              /* the five event messages */
    bool dot;                        /* thousands with a dot (es, pt) */
};
struct Options { float opacity; bool gauges, timer, combo, portraits, health, ki, stocks, stats; Offsets offsets; };

struct Hud {
    Anim an[2];
    double enterAt, leaveAt;
    bool wasOn, haveLast;
    FpState last;
    Hud() : enterAt(0), leaveAt(-10), wasOn(false), haveLast(false) { memset(&last, 0, sizeof(last)); }
};

/* is there something to draw: the fight on with its gauges, or the last 0.2 s fading out */
inline bool visible(const Hud &h, const FpState &st, double now) {
    return (st.battle && st.gauges) || h.wasOn || (h.haveLast && now - h.leaveAt < 0.2); /* (wasOn: it has not drawn the leaving yet) */
}

/* Draws the HUD for the state given; true if it drew. cx: the picture's centre line in pixels (the timer's). */
template <class Sink>
bool draw_hud(Sink &s, Hud &h, const FpState &st, double now, float u, float ox, float oy, float W, const Options &o, const Labels &lb,
              bool swapped) {
    const bool on = st.battle && st.gauges;
    if (on && !h.wasOn) {
        h.enterAt = now;
        h.an[0].reset(); h.an[1].reset();
    }
    if (!on && h.wasOn) {
        h.leaveAt = now;
    }
    h.wasOn = on;
    const FpState *g = &st;
    float fade;
    if (on) {
        h.last = st; h.haveLast = true;
        fade = clamp01((float)((now - h.enterAt) / 0.25));
    } else if (now - h.leaveAt < 0.2 && h.haveLast) {
        g = &h.last;
        fade = 1.0f - (float)((now - h.leaveAt) / 0.2);
    } else {
        return false;
    }
    Painter<Sink> p(s, u, ox, oy, W, fade * clamp01(o.opacity), now);
    for (int place = 0; place < 2; place++) {
        const int side = place ^ (swapped ? 1 : 0);
        const FpSide &fs = g->side[side];
        if (!fs.found) {
            continue;
        }
        SideIn in = side_in(fs);
        if (!o.combo) { /* the game's counter stays: nothing of it is drawn, and no event is taken from it */
            in.hudHits = 0; in.hudDamage = -1; in.hitSeq = h.an[side].hitSeq; in.msgSeq = h.an[side].msgSeq;
        }
        if (o.gauges || o.combo) {
            p.draw_side(side, place == 1, in, h.an[side], o.offsets, o.portraits, o.gauges, o.health, o.ki, o.stocks, o.stats, o.combo, lb.hits, lb.damage, lb.msg, lb.dot);
        }
    }
    // An unlimited clock has no timer panel or infinity mark in the Modern HUD.
    const bool unlimitedClock = g->battle && g->timerSet && g->timerClock != 0 && g->timer < 0;
    if (o.timer && !unlimitedClock) {
        Timer t; t.set = g->battle && g->timerSet; t.value = g->timer; t.clock = g->timerClock != 0;
        const float timerDrop = p.horizontal_fit() < 1.0f ? 0.0f : 20.0f; /* keep clear of the health bars on narrow 4:3 layouts */
        p.draw_timer(t, ox + W * 0.5f + o.offsets.timerX * u, o.offsets.timerY * u + timerDrop, o.offsets.timerScale, o.offsets.timerAlpha, o.offsets.timerWidth, o.offsets.timerHeight, o.offsets.timerColor);
    }
    return true;
}

} /* namespace modernhud */

#endif