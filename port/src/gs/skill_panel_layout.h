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
enum { BTN_CIRCLE, BTN_TRIANGLE, BTN_R1 };
enum { DIR_NONE, DIR_UP, DIR_DOWN };
enum { ALIGN_LEFT, ALIGN_CENTER, ALIGN_RIGHT };

struct Row {
    const char *name;
    int kind, button, dir;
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

/* A slanted plate: its top shifted by lean, mirrored with X (the Lua's `plate`). */
template <class Sink>
void plate(Sink &s, bool left, float W, float x, float y, float w, float h, float lean, unsigned colour) {
    #define SP_X(v) (left ? (v) : W - (v))
    const float p[8] = {SP_X(x + lean), y, SP_X(x + w + lean), y, SP_X(x + w), y + h, SP_X(x), y + h};
    #undef SP_X
    s.poly(p, 4, colour);
}

/* A button icon (the Lua's `icon`): a grey disc with a ring and a mark, or the left stick with an arrow; R1 is a
   grey pill with its name. (cx, cy) is already mirrored. */
template <class Sink>
void icon(Sink &s, float cx, float cy, float r, int what, int dir, bool usable) {
    const unsigned icon = usable ? ICON : muted(ICON);
    const unsigned ring = usable ? ICON_RING : muted(ICON_RING);
    const unsigned mark = usable ? ICON_MARK : muted(ICON_MARK);
    if (what == BTN_R1) {
        s.pill(cx, cy, r * 2.7f, r * 1.8f, icon, ring, 1.0f);
        s.text(cx, cy - r * 0.5f, "R1", mark, r * 1.05f, ALIGN_CENTER, 0.0f, 0, 0.0f);
        return;
    }
    s.disc(cx, cy, r, icon);
    s.circle(cx, cy, r, ring, 1.0f);
    if (what == BTN_CIRCLE) {
        s.circle(cx, cy, r * 0.45f, mark, 1.6f);
    } else if (what == BTN_TRIANGLE) {
        const float a = r * 0.5f;
        const float p[6] = {cx, cy - a, cx - a, cy + a * 0.75f, cx + a, cy + a * 0.75f};
        s.path(p, 3, mark, 1.6f, true);
    } else { /* the left stick, with an arrow before it */
        s.text(cx, cy - r * 0.55f, "L", mark, r * 1.1f, ALIGN_CENTER, 0.0f, 0, 0.0f);
        const float ay = dir == DIR_UP ? cy - r * 1.1f : cy + r * 1.1f;
        const float tip = dir == DIR_UP ? ay - r * 0.35f : ay + r * 0.35f;
        const float p[6] = {cx - r * 0.4f, ay, cx + r * 0.4f, ay, cx, tip};
        s.poly(p, 3, mark);
    }
}

/* One side's list (the Lua's `list`). t: its slide; sc: the size setting (1 = 100 %); W: the picture's width. */
template <class Sink>
void list(Sink &s, const FpSide &f, bool left, float t, float sc, float W, bool buttons) {
    Row rows[FP_MOVES];
    const int n = rows_of(f, rows);
    #define SP_X(v) (left ? (v) : W - (v))
    const float step = 31.0f * sc;
    const float y0 = HUD_H - 16.0f - (float)n * step; /* the last row ends 16 above the bottom */
    const float off = (1.0f - t) * -210.0f * sc;      /* slides in from the screen's edge */
    for (int i = 0; i < n; i++) {
        const Row &m = rows[i];
        const float y = y0 + (float)i * step;
        const bool ki = m.kind != KIND_SKILL; /* specials and the ultimate pay in ki bars */
        const float x = 16.0f + 12.0f * sc + 24.0f * sc + off + (ki ? 10.0f * sc : 0.0f);
        const float cost = ki ? (float)m.cost / 20000.0f : (float)m.cost / 100000.0f;
        plate(s, left, W, x - 2.0f * sc, y - 2.0f * sc, 196.0f * sc, 25.0f * sc, 11.0f * sc,
              m.usable ? (m.kind == KIND_ULTIMATE ? ULTIMATE_EDGE : PLATE_EDGE)
                       : muted(m.kind == KIND_ULTIMATE ? ULTIMATE_EDGE : PLATE_EDGE));
        plate(s, left, W, x, y, 192.0f * sc, 21.0f * sc, 10.0f * sc,
              m.usable ? PLATE : muted(PLATE));
        s.text(SP_X(x + 14.0f * sc), y + 3.0f * sc, m.name, m.usable ? (ki ? SPECIAL : TEXT) : TEXT_OFF, 13.0f * sc,
               left ? ALIGN_LEFT : ALIGN_RIGHT, 160.0f * sc, 0, 0.0f);
        if (ki) { /* ki cost: one segment a bar */
            const int bars = (int)fmaxf(1.0f, floorf(cost + 0.5f));
            for (int k = 1; k <= bars; k++) {
                const float sx = x + 16.0f * sc + (float)(k - 1) * 24.0f * sc;
                plate(s, left, W, sx, y + 23.0f * sc, 21.0f * sc, 4.0f * sc, 2.0f * sc, m.usable ? (f.ki >= k * 20000 ? KI_ON : KI_OFF) : muted(KI_OFF));
            }
        } else { /* blast stocks: the number at the plate's end */
            char num[16];
            snprintf(num, sizeof(num), "%d", (int)floorf(cost + 0.5f));
             s.text(SP_X(x + 183.0f * sc), y - 4.0f * sc, num, m.usable ? TEXT : TEXT_OFF, 24.0f * sc, ALIGN_CENTER, 0.0f,
                   m.usable ? DIGIT_OUTLINE : muted(DIGIT_OUTLINE), 0.12f);
        }
        if (buttons) { /* the button, and the stick's direction before it */
            const float bx = x - 13.0f * sc;
            icon(s, SP_X(bx), y + 10.5f * sc, 9.5f * sc, m.button, DIR_NONE, m.usable);
            if (m.dir != DIR_NONE) {
                icon(s, SP_X(bx - 23.0f * sc), y + 10.5f * sc, 9.5f * sc, -1, m.dir, m.usable);
            }
        }
    }
    #undef SP_X
}

} /* namespace skillpanel */

#endif