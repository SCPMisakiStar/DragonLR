// The skill panel (design and slide copied from the Lua mod mods/skill_list, plus a fifth row for the ultimate): while a
// player holds the charge button, their moves slide in at the bottom corner of their side. Drawn on the render thread
// into ImGui's background list over the picture (ui.cpp calls SkillPanel_Draw next to ModsUi_Draw), from the copy of the
// fight that fight_panels.c reads on the game's thread (PortPanels_Read). It only reads: nothing here touches the
// game's memory, and no script mod is involved. Layout and animation: skill_panel_layout.h.
//
// Fonts: ImGui may refuse a font size that is not baked yet while its atlas is locked ("Cannot use dynamic font size
// with a locked ImFontAtlas!"). So this file asks the font for four fixed sizes only (kBases), baked by
// SkillPanel_FontWarm() between two frames (before ImGui::NewFrame), and every string is drawn at one of those and
// scaled as vertices. It never asks for any other size, in the frame or out of it.
#include <float.h>
#include <math.h>
#include <stdint.h>
#include <string.h>
#include "imgui.h"
#include "fight_panels.h"
#include "ui.h"
#include "skill_panel_layout.h"

extern "C" int Port_HudSwap(void);   // gs/net.c
extern "C" int Port_NetActive(void);
extern "C" int Port_NetSession(void);
extern "C" int Port_NetMe(void);     // this copy's side, 0 or 1
ImFont *Ui_FontBold(void);           // ui.cpp: the game's lettering (NULL: the window's own)

using namespace skillpanel;

static const float kBases[4] = {16.0f, 32.0f, 64.0f, 128.0f};
static bool sWarm;
static float sSlide[2];  // per side, independent
static double sLast = -1.0;

// Settings (read once): skill_panel (1), skill_panel_size (percent, 100), skill_panel_always (0), skill_panel_buttons (1).
static int sOn = -1, sSize = 100, sAlways, sButtons = 1;
static bool enabled(void) {
    if (sOn < 0) {
        sOn = Port_Setting("skill_panel", 1) != 0;
        sSize = Port_Setting("skill_panel_size", 100);
        sSize = sSize < 50 ? 50 : sSize > 150 ? 150 : sSize;
        sAlways = Port_Setting("skill_panel_always", 0) != 0;
        sButtons = Port_Setting("skill_panel_buttons", 1) != 0;
    }
    return sOn != 0;
}

static ImFont *game_font(void) {
    ImFont *f = Ui_FontBold();
    ImGuiIO &io = ImGui::GetIO();
    return f != NULL ? f : (io.Fonts->Fonts.Size > 0 ? io.Fonts->Fonts[0] : NULL);
}

// Called by ui.cpp between two frames, before ImGui::NewFrame (the atlas is not locked there): bakes the sizes.
void SkillPanel_FontWarm(void) {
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

static ImU32 col(unsigned c) {
    return IM_COL32((c >> 24) & 0xFF, (c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF);
}

static float base_for(float px) {
    for (float b : kBases) {
        if (b >= px) {
            return b;
        }
    }
    return kBases[3];
}

struct ImSink {
    ImDrawList *dl;
    ImFont *font;  // NULL: no text
    float k, ox, oy;
    ImVec2 P(float x, float y) const { return ImVec2(ox + x * k, oy + y * k); }

    void poly(const float *xy, int n, unsigned c) {
        ImVec2 p[8];
        float area = 0.0f;
        for (int i = 0; i < n; i++) {
            p[i] = P(xy[i * 2], xy[i * 2 + 1]);
        }
        for (int i = 0; i < n; i++) {
            const ImVec2 &a = p[i], &b = p[(i + 1) % n];
            area += a.x * b.y - b.x * a.y;
        }
        if (area < 0.0f) { // (clockwise on the screen, as the fill wants it, on both sides)
            for (int i = 0; i < n / 2; i++) {
                ImVec2 t = p[i];
                p[i] = p[n - 1 - i];
                p[n - 1 - i] = t;
            }
        }
        dl->AddConvexPolyFilled(p, n, col(c));
    }
    void path(const float *xy, int n, unsigned c, float th, bool closed) {
        ImVec2 p[8];
        for (int i = 0; i < n; i++) {
            p[i] = P(xy[i * 2], xy[i * 2 + 1]);
        }
        dl->AddPolyline(p, n, col(c), closed ? ImDrawFlags_Closed : 0, th * k);
    }
    void circle(float x, float y, float r, unsigned c, float th) { dl->AddCircle(P(x, y), r * k, col(c), 0, th * k); }
    void disc(float x, float y, float r, unsigned c) { dl->AddCircleFilled(P(x, y), r * k, col(c), 0); }
    void pill(float cx, float cy, float w, float h, unsigned fill, unsigned ring, float th) {
        ImVec2 a = P(cx - w * 0.5f, cy - h * 0.5f), b = P(cx + w * 0.5f, cy + h * 0.5f);
        dl->AddRectFilled(a, b, col(fill), h * 0.5f * k);
        dl->AddRect(a, b, col(ring), h * 0.5f * k, 0, th * k);
    }

    // One string at a baked size, scaled about `at` to px.
    void put(ImVec2 at, const char *s, unsigned c, float base, float f) {
        int v0 = dl->VtxBuffer.Size;
        dl->AddText(font, base, at, col(c), s);
        if (f != 1.0f) {
            for (int i = v0; i < dl->VtxBuffer.Size; i++) {
                dl->VtxBuffer[i].pos.x = at.x + (dl->VtxBuffer[i].pos.x - at.x) * f;
                dl->VtxBuffer[i].pos.y = at.y + (dl->VtxBuffer[i].pos.y - at.y) * f;
            }
        }
    }

    // The Lua's hud.text: x, y the top left (align: of x); size in HUD units; fit: the width to fit in (0: any).
    void text(float x, float y, const char *s, unsigned c, float size, int align, float fit, unsigned outline, float lean) {
        if (font == NULL || !sWarm || size <= 0.0f) {
            return;
        }
        float px = size * k, base = base_for(px);
        ImVec2 tb = font->CalcTextSizeA(base, FLT_MAX, 0.0f, s); // (a baked size: nothing is baked here)
        float f = px / base, w = tb.x * f;
        if (fit > 0.0f && w > fit * k && w > 0.0f) {
            f *= fit * k / w;
            w = fit * k;
        }
        ImVec2 ts(tb.x * f, tb.y * f), a = P(x, y);
        a.x -= align == ALIGN_CENTER ? ts.x * 0.5f : align == ALIGN_RIGHT ? ts.x : 0.0f;
        int v0 = dl->VtxBuffer.Size;
        if ((outline & 0xFF) != 0) { // the text drawn all round itself, a HUD unit out
            for (int d = 0; d < 16; d++) {
                float ang = (float)d * 0.3926991f;
                put(ImVec2(a.x + cosf(ang) * k, a.y + sinf(ang) * k), s, outline, base, f);
            }
        }
        put(a, s, c, base, f);
        if (lean != 0.0f) { // x moves with the height over the baseline
            const float bl = a.y + ts.y * 0.78f;
            for (int i = v0; i < dl->VtxBuffer.Size; i++) {
                dl->VtxBuffer[i].pos.x -= lean * (dl->VtxBuffer[i].pos.y - bl);
            }
        }
    }
};

static FpState sSt; // (large: not on the stack)

static void online_me(int *online, int *me) {
    *online = Port_NetSession() || Port_NetActive();
    *me = *online ? Port_NetMe() + 1 : 0;
}

// Does the panel have something to show (ui.cpp builds a frame for it: without this it would never be drawn).
bool SkillPanel_Active(void) {
    if (!enabled()) {
        return false;
    }
    if (sSlide[0] > 0.0f || sSlide[1] > 0.0f) {
        return true;
    }
    if (!PortPanels_Read(&sSt) || !sSt.battle || !sSt.gauges) {
        return false;
    }
    int online, me;
    online_me(&online, &me);
    for (int s = 0; s < 2; s++) {
        if (side_shown(sSt.side[s], online, me, s) && (sSt.side[s].chargeHeld || sAlways)) {
            return true;
        }
    }
    return false;
}

void SkillPanel_Draw(void) {
    if (!enabled()) {
        return;
    }
    double now = ImGui::GetTime();
    float dt = sLast < 0.0 ? 0.0f : (float)(now - sLast);
    sLast = now;
    if (gUiPresentW <= 0 || gUiPresentH <= 0 || !PortPanels_Read(&sSt) || !sSt.battle || !sSt.gauges) {
        sSlide[0] = sSlide[1] = 0.0f; // (no fight, or its gauges not shown: the panel starts out again next time)
        return;
    }
    int online, me;
    online_me(&online, &me);
    ImSink s;
    s.dl = ImGui::GetBackgroundDrawList();
    s.font = game_font();
    s.k = (float)gUiPresentH / HUD_H;
    s.ox = (float)gUiPresentX;
    s.oy = (float)gUiPresentY;
    const float W = HUD_H * (float)gUiPresentW / (float)gUiPresentH; // the same width the mods are given (hud.w)
    const float sc = (float)sSize / 100.0f;
    const bool swapped = Port_HudSwap() != 0;
    s.dl->PushClipRect(ImVec2(s.ox, s.oy), ImVec2(s.ox + (float)gUiPresentW, s.oy + (float)gUiPresentH), true);
    for (int side = 0; side < 2; side++) {
        const FpSide &f = sSt.side[side];
        if (!side_shown(f, online, me, side)) {
            sSlide[side] = 0.0f;
            continue;
        }
        sSlide[side] = slide_step(sSlide[side], (f.chargeHeld || sAlways) ? 1.0f : 0.0f, dt);
        if (sSlide[side] > 0.0f) { // the left side is player 1's unless this copy shows the sides swapped
            list(s, f, (side == 0) != swapped, sSlide[side], sc, W, sButtons != 0);
        }
    }
    s.dl->PopClipRect();
}