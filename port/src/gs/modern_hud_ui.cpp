// The Modern HUD, native: the fight's gauges, faces, timer and combo counter drawn over the picture in place of the
// game's own (design and animation of Efecto/modern_hud.lua, in modern_hud_layout.h). Drawn on the render thread into
// ImGui's background list (ui.cpp calls ModernHud_Draw between bars_draw and SkillPanel_Draw), from the copy of the
// fight that fight_panels.c reads on the game's thread (PortPanels_Read). It only reads: nothing here touches the game's
// memory, and no script mod is involved.
//
// The game's own pieces it stands in for are left out of the picture by a mask (fight_panels.c Port_ModernHudHidden,
// read by gs_draw.c next to the script mods' Mods_HudHidden): the gauges while the HUD is on, the timer and the combo
// counter only when this draws its own. Announcements and technique names are not among them.
//
// Reused, not repeated: the portraits are FightPanels_Art's (the fight panels' decoder and cache); the strip, the soft shade and the
// portrait placed by its face are mods_ui.cpp's (ModsUi_Band, ModsUi_Glow, ModsUi_PortraitFace).
//
// Fonts: as skill_panel_ui.cpp: ImGui may refuse a font size that is not baked while its atlas is locked, so the lettering is
// asked for at a few fixed sizes (kBases), baked by ModernHud_FontWarm() between two frames (before ImGui::NewFrame), and every
// string is drawn at one of them and scaled as vertices.
#include <float.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include "imgui.h"
#include "imgui_internal.h" // (ShadeVertsLinearColorGradientKeepAlpha)
#include "fight_panels.h"
#include "ui.h"
#include "modern_hud_layout.h"

extern "C" int Port_HudSwap(void);
extern "C" int Port_GameplayModern(void);
extern "C" int Hud_GetModernVisibility(void); // battle/hud_a.c: original HUD visibility and replay mode
extern "C" void Port_SettingSave(const char *name, int value);
extern "C" void Port_SettingsWrite(void);
extern "C" void Port_ModernHudChanged(void);               // fight_panels.c: the mask is worked out again at the next blank
extern "C" const char *MenuTranslation_Text(const char *id); // gs/menu_translation.c: a label in the menus' language
extern "C" const char *MenuTranslation_Locale(void);
ImFont *Ui_FontBold(void);                                  // ui.cpp: the game's lettering (NULL: the window's own)
bool FightPanels_Art(const char *path, int chara, int costume, SDL_GPUTexture **tex, float *hx, float *hy, float *hs, float *fx,
                     float *fy);                            // fight_panels_ui.cpp
// gs/mods_ui.cpp: the pieces the script mods' HUD is drawn with, in window pixels
void ModsUi_Band(ImDrawList *dl, const ImVec2 *top, const ImVec2 *bot, const ImU32 *ct, const ImU32 *cb, int n);
void ModsUi_Glow(ImDrawList *dl, ImVec2 c, float r, ImU32 inner, ImU32 mid);
void ModsUi_PortraitFace(ImDrawList *dl, SDL_GPUTexture *tex, float fx, float fy, float faceX, float faceY, float pw, bool flip,
                         const float *win, const float *fade, int band, ImU32 tint);
void ModsUi_PortraitFaceDiamond(ImDrawList *dl, SDL_GPUTexture *tex, float fx, float fy, float faceX, float faceY, float pw, bool flip,
                                const float *win, const float *fade, int band, ImU32 tint, const float *diamond);

using namespace modernhud;

static const float kBases[] = {16.0f, 24.0f, 32.0f, 48.0f, 64.0f, 96.0f, 128.0f};
static bool sWarm;

// Gameplay modern owns the Modern HUD; the remaining settings only customize its appearance: opacity (30..100), timer (1),
// modern_hud_combo (1), modern_hud_portraits (1).
static int sLoaded, sOpacity = 100, sTimer = 1, sCombo = 1, sPortraits = 1;
static void load(void) {
    if (!sLoaded) {
        sLoaded = 1;
        sOpacity = Port_Setting("modern_hud_opacity", 100);
        sOpacity = sOpacity < 30 ? 30 : sOpacity > 100 ? 100 : sOpacity;
        sTimer = Port_Setting("modern_hud_timer", 1) != 0;
        sCombo = Port_Setting("modern_hud_combo", 1) != 0;
        sPortraits = Port_Setting("modern_hud_portraits", 1) != 0;
    }
}

static ImFont *game_font(void) {
    ImFont *f = Ui_FontBold();
    ImGuiIO &io = ImGui::GetIO();
    return f != NULL ? f : (io.Fonts->Fonts.Size > 0 ? io.Fonts->Fonts[0] : NULL);
}

// Called by ui.cpp between two frames, before ImGui::NewFrame (the atlas is not locked there): bakes the sizes.
void ModernHud_FontWarm(void) {
    ImFont *f = game_font();
    sWarm = false;
    if (f == NULL) {
        return;
    }
    sWarm = true;
    for (float b : kBases) {
        sWarm = sWarm && f->GetFontBaked(b) != NULL;
    }
}

static ImU32 c32(Rgba c) {
    return IM_COL32((c >> 24) & 0xFF, (c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF);
}
static float base_for(float px) {
    for (float b : kBases) {
        if (b >= px) {
            return b;
        }
    }
    return kBases[sizeof(kBases) / sizeof(kBases[0]) - 1];
}

struct ImSink {
    ImDrawList *dl;
    ImFont *font;          // NULL: no text
    const FpState *fp;     // for the portraits' files
    float textL, textR;    // the text drawn last, for one placed after or before it

    void band(const float *top, const float *bot, const Rgba *ct, const Rgba *cb, int n) {
        ImVec2 t[100], b[100];
        ImU32 a[100], c[100];
        n = n > 100 ? 100 : n;
        for (int i = 0; i < n; i++) {
            t[i] = ImVec2(top[2 * i], top[2 * i + 1]);
            b[i] = ImVec2(bot[2 * i], bot[2 * i + 1]);
            a[i] = c32(ct[i]);
            c[i] = c32(cb[i]);
        }
        ModsUi_Band(dl, t, b, a, c, n);
    }
    void path(const float *xy, int n, Rgba c, float th, bool closed) {
        ImVec2 p[200];
        n = n > 200 ? 200 : n;
        for (int i = 0; i < n; i++) {
            p[i] = ImVec2(xy[2 * i], xy[2 * i + 1]);
        }
        dl->AddPolyline(p, n, c32(c), closed ? ImDrawFlags_Closed : 0, th);
    }
    void poly(const float *xy, int n, Rgba c) {
        ImVec2 p[8];
        float area = 0.0f;
        n = n > 8 ? 8 : n;
        for (int i = 0; i < n; i++) {
            p[i] = ImVec2(xy[2 * i], xy[2 * i + 1]);
        }
        for (int i = 0; i < n; i++) {
            const ImVec2 &a = p[i], &b = p[(i + 1) % n];
            area += a.x * b.y - b.x * a.y;
        }
        for (int i = 0; area < 0.0f && i < n / 2; i++) { // (clockwise on the screen, as the fill wants it, on both sides)
            ImVec2 t = p[i];
            p[i] = p[n - 1 - i];
            p[n - 1 - i] = t;
        }
        dl->AddConvexPolyFilled(p, n, c32(c));
    }
    void glow(float x, float y, float r, Rgba inner, Rgba mid) { ModsUi_Glow(dl, ImVec2(x, y), r, c32(inner), c32(mid)); }
    void portrait(int side, float x, float y, float w, bool flip, const float *win, const float *fade, Rgba tint) {
        const FpSide &s = fp->side[side];
        const int m = s.active;
        SDL_GPUTexture *tex;
        float hx, hy, hs, fx, fy;
        if (m < 0 || m >= FP_MEMBERS || !s.m[m].present ||
            !FightPanels_Art(s.m[m].path, s.m[m].chara, s.m[m].costume, &tex, &hx, &hy, &hs, &fx, &fy)) {
            return;
        }
        ModsUi_PortraitFace(dl, tex, fx, fy, x, y, w, flip, win, fade, 0, c32(tint));
    }

    // One string at a baked size, scaled about `at` to its size.
    void put(ImVec2 at, const char *s, ImU32 c, float base, float f) {
        const int v0 = dl->VtxBuffer.Size;
        dl->AddText(font, base, at, c, s);
        if (f != 1.0f) {
            for (int i = v0; i < dl->VtxBuffer.Size; i++) {
                dl->VtxBuffer[i].pos.x = at.x + (dl->VtxBuffer[i].pos.x - at.x) * f;
                dl->VtxBuffer[i].pos.y = at.y + (dl->VtxBuffer[i].pos.y - at.y) * f;
            }
        }
    }
    void text(float x, float y, const char *s, float size, Rgba color, int align, const TextOpts &o) {
        if (font == NULL || !sWarm || size <= 0.0f) {
            return;
        }
        const float base = base_for(size);
        const ImVec2 tb = font->CalcTextSizeA(base, FLT_MAX, 0.0f, s); // (a baked size: nothing is baked here)
        float f = size / base, w = tb.x * f;
        if (o.fit > 0.0f && w > o.fit && w > 0.0f) { // fit: smaller, to the width given
            f *= o.fit / w;
        }
        const ImVec2 ts(tb.x * f, tb.y * f);
        ImVec2 a(x, y);
        if (o.follow > 0) {
            a.x = textR + x;
        } else if (o.follow < 0) {
            a.x = textL - x - ts.x;
        } else {
            a.x -= align == 1 ? ts.x * 0.5f : align == 2 ? ts.x : 0.0f;
        }
        if (o.baseline) {
            a.y -= ts.y * 0.78f;
        }
        textL = a.x;
        textR = a.x + ts.x;
        const int v0 = dl->VtxBuffer.Size;
        if ((o.outline & 0xFF) != 0) { // the outline: the text drawn all round itself
            const float r = o.outlineSize > 0.0f ? o.outlineSize : 1.0f;
            for (int d = 0; d < 16; d++) {
                const float ang = (float)d * 0.3926991f;
                put(ImVec2(a.x + cosf(ang) * r, a.y + sinf(ang) * r), s, c32(o.outline), base, f);
            }
        }
        const int v1 = dl->VtxBuffer.Size;
        if (o.grad) { // the fill shaded top to bottom, its alpha the top colour's
            put(a, s, IM_COL32(255, 255, 255, color & 0xFF), base, f);
            ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, v1, dl->VtxBuffer.Size, ImVec2(a.x, a.y + ts.y * 0.25f),
                                                          ImVec2(a.x, a.y + ts.y * 0.8f), c32(color), c32(o.bottom));
        } else {
            put(a, s, c32(color), base, f);
        }
        if (o.lean != 0.0f) { // leaning: x moves with the height over the baseline
            const float bl = a.y + ts.y * 0.78f;
            for (int i = v0; i < dl->VtxBuffer.Size; i++) {
                dl->VtxBuffer[i].pos.x -= o.lean * (dl->VtxBuffer[i].pos.y - bl);
            }
        }
    }
};

static Hud sHud;      // (large: not on the stack)
static FpState sSt;
static char sHits[32], sDamage[32], sMsg[5][48];
static bool sLabelsDot;

// the labels in the menus' language, upper case for the two words (ASCII, as the script's :upper())
static void labels(Labels *lb) {
    static int age = 0; // (looked up again once a second: a language chosen in the window shows soon)
    if (age++ % 60 != 0 && sHits[0] != '\0') {
        lb->dot = sLabelsDot; lb->hits = sHits; lb->damage = sDamage;
        for (int i = 0; i < 5; i++) { lb->msg[i] = sMsg[i]; }
        return;
    }
    const char *loc = MenuTranslation_Locale();
    lb->dot = sLabelsDot = loc != NULL && (strcmp(loc, "es") == 0 || strcmp(loc, "pt") == 0);
    const char *h = MenuTranslation_Text("combo-hits/0/0");
    snprintf(sHits, sizeof(sHits), "%s", h != NULL ? h : "HITS");
    for (char *p = sHits; *p; p++) {
        if ((unsigned char)*p < 0x80) { *p = (char)toupper((unsigned char)*p); }
    }
    snprintf(sDamage, sizeof(sDamage), "%s", lb->dot ? "DA\xC3\x91O" : "DAMAGE");
    lb->hits = sHits;
    lb->damage = sDamage;
    for (int i = 0; i < 5; i++) {
        const char *t = MenuTranslation_Text(kMsgLabel[i]);
        snprintf(sMsg[i], sizeof(sMsg[i]), "%s", t != NULL ? t : kMsgEnglish[i]);
        lb->msg[i] = sMsg[i];
    }
}

// Does it have something to show (ui.cpp builds a frame for it: without this it would never be drawn).
bool ModernHud_Active(void) {
    load();
    const int hudVisibility = Hud_GetModernVisibility();
    if (!Port_GameplayModern() || hudVisibility == 0) {
        return false;
    }
    // The native HUD can remain visible through a story victory scene after the fighters stop being readable.
    // Keep the last valid modern HUD state while the game's gauge visibility flag is still on.
    if ((hudVisibility & 1) != 0 && sHud.haveLast) {
        return true;
    }
    if (!PortPanels_Read(&sSt)) {
        return sHud.wasOn;
    }
    return visible(sHud, sSt, ImGui::GetTime());
}



static void team_text(ImDrawList *dl, ImVec2 at, const char *text, float px, ImU32 colour, bool rightAlign) {
    ImFont *font = game_font();
    if (font == NULL || !sWarm || text == NULL || text[0] == '\0' || px <= 0.0f) return;
    const float base = base_for(px);
    const ImVec2 measured = font->CalcTextSizeA(base, FLT_MAX, 0.0f, text);
    const float scale = px / base;
    if (rightAlign) at.x -= measured.x * scale;
    const int first = dl->VtxBuffer.Size;
    dl->AddText(font, base, at, colour, text);
    if (scale != 1.0f) {
        for (int i = first; i < dl->VtxBuffer.Size; i++) {
            dl->VtxBuffer[i].pos.x = at.x + (dl->VtxBuffer[i].pos.x - at.x) * scale;
            dl->VtxBuffer[i].pos.y = at.y + (dl->VtxBuffer[i].pos.y - at.y) * scale;
        }
    }
}

static void team_pill_shape(ImDrawList *dl, ImVec2 center, float length, float thickness,
                            float angle, ImU32 colour, float outlineWidth) {
    const float dx = cosf(angle), dy = sinf(angle);
    const float nx = -dy, ny = dx;
    const float radius = thickness * 0.5f;
    const float straight = (length - thickness) * 0.5f;
    const ImVec2 a(center.x - dx * straight, center.y - dy * straight);
    const ImVec2 b(center.x + dx * straight, center.y + dy * straight);
    ImVec2 pts[22];
    int n = 0;
    for (int i = 0; i <= 10; i++) {
        const float t = 1.570796327f + 3.141592654f * (float)i / 10.0f;
        pts[n++] = ImVec2(a.x + cosf(angle + t) * radius, a.y + sinf(angle + t) * radius);
    }
    for (int i = 0; i <= 10; i++) {
        const float t = -1.570796327f + 3.141592654f * (float)i / 10.0f;
        pts[n++] = ImVec2(b.x + cosf(angle + t) * radius, b.y + sinf(angle + t) * radius);
    }
    dl->AddConvexPolyFilled(pts, n, colour);
    if (outlineWidth > 0.0f)
        dl->AddPolyline(pts, n, IM_COL32(255, 255, 255, 245), ImDrawFlags_Closed, outlineWidth);
}

static void team_capsule(ImDrawList *dl, ImVec2 center, float length, float thickness, float fraction,
                         float angle, float u, bool defeated) {
    fraction = fraction < 0.0f ? 0.0f : fraction > 1.0f ? 1.0f : fraction;
    const ImU32 dark = IM_COL32(0, 0, 0, 255);
    const ImU32 fill = IM_COL32(255, 255, 255, defeated ? 65 : 255);
    team_pill_shape(dl, center, length + 3.0f*u, thickness + 3.0f*u, angle, dark, 0.0f);
    team_pill_shape(dl, center, length, thickness, angle, IM_COL32(5, 8, 14, 255), 1.5f*u);
    if (fraction > 0.0f && !defeated) {
        const float innerLength = length - thickness * 0.18f;
        const float filledLength = thickness * 0.82f + (innerLength - thickness * 0.82f) * fraction;
        const float shift = -(innerLength - filledLength) * 0.5f;
        const ImVec2 start(center.x - cosf(angle) * innerLength * 0.5f,
                           center.y - sinf(angle) * innerLength * 0.5f);
        const ImVec2 filledCenter(start.x + cosf(angle) * (filledLength * 0.5f),
                                  start.y + sinf(angle) * (filledLength * 0.5f));
        (void)shift;
        team_pill_shape(dl, filledCenter, filledLength, thickness * 0.62f, angle, fill, 0.0f);
    }
}

static void team_arrow_shape(ImDrawList *dl, ImVec2 c, float radius, float width,
                              float startAngle, float endAngle, float u, ImVec2 offset,
                              ImU32 fill, ImU32 outline) {
    // A single filled ribbon with an integrated arrow head (not a line plus a separate triangle).
    const int segments = 28;
    const float headBase = endAngle - 0.34f;
    const float headAngle = endAngle;
    const float headLength = 11.0f*u;
    const float headWidth = 8.0f*u;
    ImVec2 points[64];
    int count = 0;
    for (int i = 0; i <= segments; i++) {
        const float a = startAngle + (headBase - startAngle) * (float)i / (float)segments;
        const float r = radius + width * 0.5f;
        points[count++] = ImVec2(c.x + cosf(a)*r + offset.x, c.y + sinf(a)*r + offset.y);
    }
    const float ex = c.x + cosf(headBase)*radius;
    const float ey = c.y + sinf(headBase)*radius;
    const float tx = -sinf(headAngle), ty = cosf(headAngle);
    const float nx = -ty, ny = tx;
    const ImVec2 tip(ex + tx*headLength + offset.x, ey + ty*headLength + offset.y);
    points[count++] = ImVec2(ex + nx*headWidth + offset.x, ey + ny*headWidth + offset.y);
    points[count++] = tip;
    points[count++] = ImVec2(ex - nx*headWidth + offset.x, ey - ny*headWidth + offset.y);
    for (int i = segments; i >= 0; i--) {
        const float a = startAngle + (headBase - startAngle) * (float)i / (float)segments;
        const float r = radius - width * 0.5f;
        points[count++] = ImVec2(c.x + cosf(a)*r + offset.x, c.y + sinf(a)*r + offset.y);
    }
    dl->AddConvexPolyFilled(points, count, fill);
    dl->AddPolyline(points, count, outline, ImDrawFlags_Closed, 1.4f*u);
}

static void team_arrows(ImDrawList *dl, ImVec2 c, float r, float u) {
    // Two opposing, broad curved arrows, shaped as in the supplied reference icon.
    const ImU32 shadow = IM_COL32(0, 0, 0, 225);
    const ImU32 outline = IM_COL32(35, 39, 47, 235);
    const ImU32 white = IM_COL32(250, 251, 255, 255);
    const float width = 7.0f*u;
    const float upperStart = 3.48f;
    const float upperEnd = 6.02f;
    const float lowerStart = 0.34f;
    const float lowerEnd = 2.88f;
    team_arrow_shape(dl, c, r, width, upperStart, upperEnd, u, ImVec2(1.5f*u, 2.0f*u), shadow, shadow);
    team_arrow_shape(dl, c, r, width, lowerStart, lowerEnd, u, ImVec2(1.5f*u, 2.0f*u), shadow, shadow);
    team_arrow_shape(dl, c, r, width, upperStart, upperEnd, u, ImVec2(0.0f, 0.0f), white, outline);
    team_arrow_shape(dl, c, r, width, lowerStart, lowerEnd, u, ImVec2(0.0f, 0.0f), white, outline);
}
static void team_slot(ImDrawList *dl, const FpSide &side, int memberIndex,
                      ImVec2 center, float half, float u, bool flip) {
    const ImVec2 top(center.x, center.y - half);
    const ImVec2 right(center.x + half, center.y);
    const ImVec2 bottom(center.x, center.y + half);
    const ImVec2 left(center.x - half, center.y);
    const ImVec2 diamond[4] = {top, right, bottom, left};
    const ImU32 dark = IM_COL32(3, 5, 9, 250);
    dl->AddConvexPolyFilled(diamond, 4, dark);

    bool defeated = false;
    float hp = 0.0f;
    if (memberIndex >= 0 && memberIndex < FP_MEMBERS) {
        const FpMember &m = side.m[memberIndex];
        defeated = m.hp <= 0;
        hp = m.hpMax > 0 ? (float)m.hp / (float)m.hpMax : 0.0f;
        if (m.present && m.path[0] != '\0') {
            SDL_GPUTexture *tex = NULL;
            float hx, hy, hs, fx, fy;
            if (FightPanels_Art(m.path, m.chara, m.costume, &tex, &hx, &hy, &hs, &fx, &fy)) {
                const float win[4] = {center.x-half+2.0f*u, center.y-half+2.0f*u,
                                      center.x+half-2.0f*u, center.y+half-2.0f*u};
                const float fade[4] = {center.x, center.y, half*0.34f, half*0.92f};
                const float mask[3] = {center.x, center.y, half};
                ModsUi_PortraitFaceDiamond(dl, tex, fx, fy, center.x, center.y, half*2.0f*0.96f, flip,
                                          win, fade, 0,
                                          defeated ? IM_COL32(125, 130, 138, 210) : IM_COL32(255, 255, 255, 255), mask);
            }
        }
    }

    // The portrait itself is alpha-clipped to the diamond; no square corners are drawn.

    // Rounded diamond frame, matching the reference's broad, softened metallic corners.
    ImVec2 rounded[28];
    int roundedCount = 0;
    const float cornerRadius = half * 0.23f;
    for (int corner = 0; corner < 4; corner++) {
        const ImVec2 prev = diamond[(corner + 3) % 4];
        const ImVec2 cur = diamond[corner];
        const ImVec2 next = diamond[(corner + 1) % 4];
        const ImVec2 start(cur.x + (prev.x - cur.x) * (cornerRadius / half),
                           cur.y + (prev.y - cur.y) * (cornerRadius / half));
        const ImVec2 end(cur.x + (next.x - cur.x) * (cornerRadius / half),
                         cur.y + (next.y - cur.y) * (cornerRadius / half));
        for (int step = 0; step <= 6; step++) {
            const float t = (float)step / 6.0f, q = 1.0f - t;
            rounded[roundedCount++] = ImVec2(q*q*start.x + 2.0f*q*t*cur.x + t*t*end.x,
                                              q*q*start.y + 2.0f*q*t*cur.y + t*t*end.y);
        }
    }
    dl->AddPolyline(rounded, roundedCount, IM_COL32(0, 0, 0, 255), ImDrawFlags_Closed, 8.0f*u);
    dl->AddPolyline(rounded, roundedCount, IM_COL32(255, 255, 255, 255), ImDrawFlags_Closed, 5.0f*u);
    dl->AddPolyline(rounded, roundedCount, IM_COL32(190, 198, 210, 235), ImDrawFlags_Closed, 1.0f*u);

    // The black inset capsule is integrated into the lower-left diagonal frame and filled by this fighter's HP.
    const ImVec2 lifeCenter((left.x + bottom.x) * 0.5f, (left.y + bottom.y) * 0.5f);
    team_capsule(dl, lifeCenter, half*0.76f, 9.0f*u, hp, 0.785398163f, u, defeated);
}

static void draw_switch_charge(ImDrawList *dl, const FpSide &side, float x, float y,
                               float w, float u, bool rightSide) {
    const float fraction = side.switchGauge < 0 ? 0.0f :
                           side.switchGauge > 100000 ? 1.0f : (float)side.switchGauge / 100000.0f;
    const float h = 9.0f*u;
    const ImU32 white = IM_COL32(255, 255, 255, 245);
    const ImU32 dark = IM_COL32(4, 7, 12, 225);
    const ImU32 shadow = IM_COL32(0, 0, 0, 210);
    const float labelY = y - 17.0f*u;
    team_text(dl, ImVec2(rightSide ? x+w : x, labelY), "CAMBIO", 12.0f*u, white, rightSide);
    const ImVec2 a(x, y), b(x+w, y+h);
    dl->AddRectFilled(ImVec2(a.x-2.0f*u, a.y-2.0f*u), ImVec2(b.x+2.0f*u, b.y+2.0f*u), shadow, h*0.5f);
    dl->AddRectFilled(a, b, dark, h*0.5f);
    if (fraction > 0.0f) {
        dl->AddRectFilled(a, ImVec2(x+w*fraction, y+h), white, h*0.5f);
    }
    dl->AddRect(a, b, white, h*0.5f, 0, 1.5f*u);
}

static void draw_team_selector(ImDrawList *dl, const FpState &state, float x, float y,
                               float w, float h, float u, bool swap) {
    for (int viewSide = 0; viewSide < 2; viewSide++) {
        const int sideIndex = swap ? (viewSide ^ 1) : viewSide;
        const FpSide &side = state.side[sideIndex];
        if (!side.selectorOpen) continue;

        // Match the selector's overall footprint to the skill panel (about 250 HUD units).
        // Both players keep their own side even when both selectors are open.
        const float scale = u * (250.0f / 356.0f);
        const float cx = viewSide == 0 ? x + 130.0f*u : x + w - 130.0f*u;
        const float cy = y + 420.0f*u;
        const float half = 66.0f * scale;
        const float spread = 112.0f * scale;
        const ImVec2 positions[4] = {
            ImVec2(cx, cy - spread), ImVec2(cx + spread, cy),
            ImVec2(cx, cy + spread), ImVec2(cx - spread, cy)
        };

        // The order matches the input mapping: Triangle, Circle, Cross, Square.
        int reserve[4] = {-1, -1, -1, -1};
        int n = 0;
        for (int i = 0; i < side.count && i < FP_MEMBERS && n < 4; i++) {
            if (i == side.active) continue;
            reserve[n++] = i;
        }

        team_arrows(dl, ImVec2(cx, cy), 20.0f*scale, scale);
        for (int slot = 0; slot < 4; slot++) {
            team_slot(dl, side, reserve[slot], positions[slot], half, scale, viewSide == 1);
        }
    }
}

void ModernHud_Draw(void) {
    load();
    const int hudVisibility = Hud_GetModernVisibility();
    if (!Port_GameplayModern() || hudVisibility == 0 || gUiPresentW <= 0 || gUiPresentH <= 0 || !PortPanels_Read(&sSt)) {
        return;
    }
    // During story victory, the classic HUD may remain on-screen while the fighter data
    // temporarily disappears. Reuse the last complete state instead of fading the modern HUD out.
    const FpState *drawState = &sSt;
    if ((!sSt.battle || !sSt.gauges) && (hudVisibility & 1) != 0 && sHud.haveLast) {
        drawState = &sHud.last;
    }
    ImSink s;
    s.dl = ImGui::GetBackgroundDrawList();
    s.font = game_font();
    s.fp = drawState;
    s.textL = s.textR = 0.0f;
    Options o;
    o.opacity = (float)sOpacity / 100.0f;
    o.gauges = (hudVisibility & 1) != 0;
    o.timer = sTimer != 0 && (hudVisibility & 2) != 0;
    o.combo = sCombo != 0 && (hudVisibility & 4) != 0;
    o.portraits = sPortraits != 0;
    Labels lb;
    labels(&lb);
    // pixels a design unit: the picture's height / 940, whatever its shape (the layout is in units of its height)
    const float u = (float)gUiPresentH / kRefH;
    const ImVec2 c0((float)gUiPresentX, (float)gUiPresentY), c1((float)(gUiPresentX + gUiPresentW), (float)(gUiPresentY + gUiPresentH));
    s.dl->PushClipRect(c0, c1, true);
    draw_hud(s, sHud, *drawState, ImGui::GetTime(), u, c0.x, c0.y, (float)gUiPresentW, o, lb, Port_HudSwap() != 0);
    // The shared switch charge stays visible below each side's HUD throughout a modern team fight.
    if (drawState->battle && drawState->gauges) {
        for (int viewSide = 0; viewSide < 2; viewSide++) {
            const int sideIndex = Port_HudSwap() ? (viewSide ^ 1) : viewSide;
            const FpSide &side = drawState->side[sideIndex];
            if (!side.found || side.count < 2) continue;
            const float barW = 230.0f*u;
            const float barX = viewSide == 0 ? c0.x + 206.0f*u : c1.x - 206.0f*u - barW;
            draw_switch_charge(s.dl, side, barX, c0.y + 320.0f*u, barW, u, viewSide == 1);
        }
    }
    draw_team_selector(s.dl, *drawState, c0.x, c0.y, (float)gUiPresentW, (float)gUiPresentH, u, Port_HudSwap() != 0);
    s.dl->PopClipRect();
}

// Gameplay modern enables the Modern HUD; these settings only customize its appearance.
void ModernHud_Settings(void) {
    load();
    ImGui::TextDisabled("Modern HUD follows Gameplay modern.");
    ImGui::Indent();
    int op = sOpacity;
    if (ImGui::SliderInt("Opacity", &op, 30, 100, "%d%%")) {
        sOpacity = (op + 2) / 5 * 5;
        sOpacity = sOpacity < 30 ? 30 : sOpacity > 100 ? 100 : sOpacity;
        Port_SettingSave("modern_hud_opacity", sOpacity);
        Port_SettingsWrite();
    }
    bool t = sTimer != 0, c = sCombo != 0, p = sPortraits != 0;
    if (ImGui::Checkbox("Draw the timer", &t)) {
        sTimer = t;
        Port_SettingSave("modern_hud_timer", sTimer);
        Port_SettingsWrite();
    }
    if (ImGui::Checkbox("Draw the combo counter", &c)) {
        sCombo = c;
        Port_SettingSave("modern_hud_combo", sCombo);
        Port_SettingsWrite();
    }
    if (ImGui::Checkbox("Draw the portraits", &p)) {
        sPortraits = p;
        Port_SettingSave("modern_hud_portraits", sPortraits);
        Port_SettingsWrite();
    }
    ImGui::Unindent();
}
