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


static void team_text(ImDrawList *dl, ImVec2 at, const char *text, float px, ImU32 colour, bool centered) {
    ImFont *font = game_font();
    if (font == NULL || !sWarm || text == NULL || text[0] == '\0' || px <= 0.0f) return;
    const float base = base_for(px);
    const ImVec2 measured = font->CalcTextSizeA(base, FLT_MAX, 0.0f, text);
    const float scale = px / base;
    if (centered) at.x -= measured.x * scale * 0.5f;
    const int first = dl->VtxBuffer.Size;
    dl->AddText(font, base, at, colour, text);
    if (scale != 1.0f) {
        for (int i = first; i < dl->VtxBuffer.Size; i++) {
            dl->VtxBuffer[i].pos.x = at.x + (dl->VtxBuffer[i].pos.x - at.x) * scale;
            dl->VtxBuffer[i].pos.y = at.y + (dl->VtxBuffer[i].pos.y - at.y) * scale;
        }
    }
}

static void team_button_icon(ImDrawList *dl, int slot, ImVec2 c, float u, ImU32 colour) {
    const float r = 7.0f * u;
    if (slot == 0) {
        ImVec2 p[3] = {{c.x, c.y-r}, {c.x+r, c.y+r*0.75f}, {c.x-r, c.y+r*0.75f}};
        dl->AddTriangleFilled(p[0], p[1], p[2], colour);
    } else if (slot == 1) {
        dl->AddCircleFilled(c, r, colour, 24);
    } else if (slot == 2) {
        dl->AddLine(ImVec2(c.x-r, c.y-r), ImVec2(c.x+r, c.y+r), colour, 3.0f*u);
        dl->AddLine(ImVec2(c.x+r, c.y-r), ImVec2(c.x-r, c.y+r), colour, 3.0f*u);
    } else {
        dl->AddRectFilled(ImVec2(c.x-r, c.y-r), ImVec2(c.x+r, c.y+r), colour, 1.0f*u);
    }
}

static void team_capsule(ImDrawList *dl, ImVec2 p, float w, float h, float fraction,
                         const char *label, const char *value, float u, ImU32 accent) {
    fraction = fraction < 0.0f ? 0.0f : fraction > 1.0f ? 1.0f : fraction;
    const ImVec2 q(p.x + w, p.y + h);
    dl->AddRectFilled(p, q, IM_COL32(5, 12, 26, 232), h * 0.5f);
    dl->AddRect(p, q, IM_COL32(130, 190, 235, 210), h * 0.5f, 0, 1.5f*u);
    const float barX = p.x + 7.0f*u, barY = p.y + h - 7.0f*u;
    const float barW = w - 14.0f*u, barH = 3.0f*u;
    dl->AddRectFilled(ImVec2(barX, barY), ImVec2(barX + barW, barY + barH), IM_COL32(36, 48, 66, 240), barH);
    if (fraction > 0.0f) {
        dl->AddRectFilled(ImVec2(barX, barY), ImVec2(barX + barW*fraction, barY + barH), accent, barH);
    }
    team_text(dl, ImVec2(p.x + 9.0f*u, p.y + 3.0f*u), label, 12.0f*u, IM_COL32(215, 230, 245, 255), false);
    team_text(dl, ImVec2(p.x + w - 9.0f*u, p.y + 3.0f*u), value, 12.0f*u, IM_COL32(255, 255, 255, 255), false);
}

static void team_slot(ImDrawList *dl, const FpSide &side, int memberIndex, int slot,
                     ImVec2 center, float size, float u, bool flip) {
    const ImVec2 lo(center.x - size*0.5f, center.y - size*0.5f);
    const ImVec2 hi(center.x + size*0.5f, center.y + size*0.5f);
    const ImU32 border = IM_COL32(115, 205, 255, 245);
    dl->AddRectFilled(lo, hi, IM_COL32(4, 12, 28, 225), 9.0f*u);
    dl->AddRect(lo, hi, border, 9.0f*u, 0, 2.0f*u);

    if (memberIndex >= 0 && memberIndex < FP_MEMBERS) {
        const FpMember &m = side.m[memberIndex];
        if (m.present && m.path[0] != '\0') {
            SDL_GPUTexture *tex = NULL;
            float hx, hy, hs, fx, fy;
            if (FightPanels_Art(m.path, m.chara, m.costume, &tex, &hx, &hy, &hs, &fx, &fy)) {
                const float win[4] = {lo.x + 4.0f*u, lo.y + 4.0f*u, hi.x - 4.0f*u, hi.y - 4.0f*u};
                const float fade[4] = {center.x, center.y, size*0.20f, size*0.52f};
                const bool defeated = m.hp <= 0;
                ModsUi_PortraitFace(dl, tex, fx, fy, center.x, center.y, size*0.88f, flip,
                                    win, fade, 0,
                                    defeated ? IM_COL32(135, 140, 150, 205) : IM_COL32(255, 255, 255, 255));
                if (defeated) {
                    dl->AddRectFilled(ImVec2(lo.x+3.0f*u, lo.y+3.0f*u),
                                      ImVec2(hi.x-3.0f*u, hi.y-3.0f*u),
                                      IM_COL32(12, 16, 24, 105), 7.0f*u);
                }
            }
        }
    }
    team_button_icon(dl, slot, ImVec2(hi.x - 12.0f*u, hi.y - 12.0f*u), u,
                     IM_COL32(255, 255, 255, 245));
}

static void draw_team_selector(ImDrawList *dl, const FpState &state, float x, float y,
                               float w, float h, float u, bool swap) {
    int openCount = 0;
    for (int viewSide = 0; viewSide < 2; viewSide++) {
        const int sideIndex = swap ? (viewSide ^ 1) : viewSide;
        if (state.side[sideIndex].selectorOpen) openCount++;
    }
    if (openCount == 0) return;

    for (int viewSide = 0; viewSide < 2; viewSide++) {
        const int sideIndex = swap ? (viewSide ^ 1) : viewSide;
        const FpSide &side = state.side[sideIndex];
        if (!side.selectorOpen) continue;

        const float scale = u * (openCount > 1 ? 0.72f : 1.0f);
        const float cx = x + w * (openCount > 1 ? (viewSide == 0 ? 0.27f : 0.73f) : 0.5f);
        const float cy = y + h * 0.405f;
        const float card = 78.0f * scale;
        const float spread = 88.0f * scale;
        const ImVec2 positions[4] = {
            ImVec2(cx, cy - spread), ImVec2(cx + spread, cy),
            ImVec2(cx, cy + spread), ImVec2(cx - spread, cy)
        };

        // Map the four controls to the four reserve slots in the same order used by input handling.
        int reserve[4] = {-1, -1, -1, -1};
        int n = 0;
        for (int i = 0; i < side.count && i < FP_MEMBERS && n < 4; i++) {
            if (i == side.active) continue;
            reserve[n++] = i;
        }

        // A subdued centre plate keeps the four positions visually tied together.
        const float hub = 38.0f * scale;
        dl->AddCircleFilled(ImVec2(cx, cy), hub, IM_COL32(5, 13, 30, 225), 48);
        dl->AddCircle(ImVec2(cx, cy), hub, IM_COL32(120, 195, 245, 220), 48, 1.6f*scale);
        team_text(dl, ImVec2(cx, cy - 7.0f*scale), "TEAM", 13.0f*scale,
                  IM_COL32(235, 245, 255, 255), true);

        for (int slot = 0; slot < 4; slot++) {
            team_slot(dl, side, reserve[slot], slot, positions[slot], card, scale, viewSide == 1);
        }

        const FpMember *active = side.active >= 0 && side.active < FP_MEMBERS ? &side.m[side.active] : NULL;
        const float hp = active != NULL && active->hpMax > 0
                             ? (float)active->hp / (float)active->hpMax : 0.0f;
        const float charge = (float)side.switchGauge / 100000.0f;
        char healthValue[16], chargeValue[16];
        snprintf(healthValue, sizeof(healthValue), "%d%%", (int)(hp < 0 ? 0 : hp > 1 ? 100 : hp * 100.0f + 0.5f));
        snprintf(chargeValue, sizeof(chargeValue), "%s", charge >= 1.0f ? "READY" : "CHARGING");
        const float capW = 132.0f * scale, capH = 29.0f * scale, gap = 8.0f * scale;
        const float capY = cy + spread + card*0.5f + 13.0f*scale;
        const float total = capW*2.0f + gap;
        const float capX = cx - total*0.5f;
        team_capsule(dl, ImVec2(capX, capY), capW, capH, charge, "SWITCH", chargeValue,
                     scale, charge >= 1.0f ? IM_COL32(75, 230, 150, 255) : IM_COL32(75, 170, 255, 255));
        team_capsule(dl, ImVec2(capX + capW + gap, capY), capW, capH, hp, "HEALTH", healthValue,
                     scale, IM_COL32(70, 220, 125, 255));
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
