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
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>
#include "imgui.h"
#include "imgui_internal.h" // (ImDrawList::_Data, _VtxCurrentIdx: the Ultimate's flame is a strip, as mods_ui.cpp's band)
#include "fight_panels.h"
#include "ui.h"
#include "skill_panel_layout.h"
#include "skill_panel_art.h"

extern "C" int Port_HudSwap(void);
extern "C" int Port_GameplayModern(void);   // gs/net.c
extern "C" int Port_GameplayModernControls(void); // gs/plat_settings.c
extern "C" int Port_NetActive(void);
extern "C" int Port_NetSession(void);
extern "C" int Port_NetMe(void);     // this copy's side, 0 or 1
ImFont *Ui_FontBold(void);           // ui.cpp: the game's lettering (NULL: the window's own)
SDL_GPUTexture *Ui_Texture(uint8_t *pix, uint32_t w, uint32_t h); // ui.cpp: shared texture creation for both render back ends

using namespace skillpanel;

static const float kBases[6] = {8.0f, 12.0f, 16.0f, 32.0f, 64.0f, 128.0f};
static bool sWarm;
static float sSlide[2];  // per side, independent
static float sFx[2];     // per side: the Ultimate's energy effect, 0 = the row as it was .. 1 = the whole flame
static FlameStyle sStyle;
static int sFxOn = 1;
static double sLast = -1.0;

static SDL_GPUTexture *sSkillBtnSquare, *sSkillBtnCircle, *sSkillBtnTriangle;
static bool sSkillArtTried;

static SDL_GPUTexture *skill_art_texture(const unsigned char *png, size_t size) {
    SDL_Surface *surface = SDL_LoadPNG_IO(SDL_IOFromConstMem(png, size), true);
    if (surface == NULL) return NULL;
    SDL_Surface *rgba = SDL_ConvertSurface(surface, SDL_PIXELFORMAT_RGBA32);
    SDL_DestroySurface(surface);
    if (rgba == NULL) return NULL;
    const size_t bytes = (size_t)rgba->w * (size_t)rgba->h * 4;
    uint8_t *pixels = (uint8_t *)malloc(bytes);
    for (int y = 0; pixels != NULL && y < rgba->h; y++) {
        memcpy(pixels + (size_t)y * (size_t)rgba->w * 4,
               (const uint8_t *)rgba->pixels + (size_t)y * (size_t)rgba->pitch,
               (size_t)rgba->w * 4);
    }
    SDL_GPUTexture *texture = pixels != NULL ? Ui_Texture(pixels, (uint32_t)rgba->w, (uint32_t)rgba->h) : NULL;
    SDL_DestroySurface(rgba);
    return texture;
}

static void skill_art_load(void) {
    if (sSkillArtTried) return;
    sSkillArtTried = true;
    sSkillBtnSquare = skill_art_texture(kSkillBtnSquarePng, sizeof(kSkillBtnSquarePng));
    sSkillBtnCircle = skill_art_texture(kSkillBtnCirclePng, sizeof(kSkillBtnCirclePng));
    sSkillBtnTriangle = skill_art_texture(kSkillBtnTrianglePng, sizeof(kSkillBtnTrianglePng));
}

// Gameplay modern owns whether the panel is shown; these settings customize its size, trigger and appearance.
// The Ultimate's effect: skill_panel_fx (1; 0 = off), skill_panel_fx_quality (0 light, 1 full; by default light on
// Android), and as percentages of the designed values skill_panel_fx_length, _speed, _intensity (100 each).
// The colours, the times and the shape are in skill_panel_layout.h (flame_style).
static int sOn = -1, sSize = 100, sAlways, sButtons = 1;
static bool enabled(void) {
    if (sOn < 0) {
        sOn = Port_GameplayModern() != 0;
        sSize = Port_Setting("skill_panel_size", 100);
        sSize = sSize < 50 ? 50 : sSize > 150 ? 150 : sSize;
        sAlways = Port_Setting("skill_panel_always", 0) != 0;
        sButtons = Port_Setting("skill_panel_buttons", 1) != 0;
        const char *plat = SDL_GetPlatform();
        const int q = Port_Setting("skill_panel_fx_quality", plat != NULL && strcmp(plat, "Android") == 0 ? 0 : 1);
        sStyle = flame_style(q != 0);
        sStyle.length *= (float)Port_Setting("skill_panel_fx_length", 100) / 100.0f;
        sStyle.speed *= (float)Port_Setting("skill_panel_fx_speed", 100) / 100.0f;
        sStyle.intensity *= (float)Port_Setting("skill_panel_fx_intensity", 100) / 100.0f;
        sFxOn = Port_Setting("skill_panel_fx", 1) != 0;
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
    float best = kBases[0];
    float distance = fabsf(px - best);
    for (float b : kBases) {
        const float candidate = fabsf(px - b);
        if (candidate < distance) {
            best = b;
            distance = candidate;
        }
    }
    return best;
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
        ImVec2 p[FL_MAX_PTS];
        n = n > FL_MAX_PTS ? FL_MAX_PTS : n;
        for (int i = 0; i < n; i++) {
            p[i] = P(xy[i * 2], xy[i * 2 + 1]);
        }
        dl->AddPolyline(p, n, col(c), closed ? ImDrawFlags_Closed : 0, th * k);
    }
    // A triangle mesh with a colour per vertex (the flame's body), the way mods_ui.cpp's band is made.
    void mesh(const float *xy, const unsigned *cols, int nv, const unsigned short *idx, int ni) {
        const ImVec2 uv = dl->_Data->TexUvWhitePixel;
        dl->PrimReserve(ni, nv);
        const unsigned base = dl->_VtxCurrentIdx;
        for (int i = 0; i < nv; i++) {
            dl->PrimWriteVtx(P(xy[i * 2], xy[i * 2 + 1]), uv, col(cols[i]));
        }
        for (int i = 0; i < ni; i++) {
            dl->PrimWriteIdx((ImDrawIdx)(base + idx[i]));
        }
    }
    // A clip rectangle in HUD units (inside the picture's: the one SkillPanel_Draw pushed), and back.
    void clip(float x0, float y0, float x1, float y1) { dl->PushClipRect(P(x0, y0), P(x1, y1), true); }
    void unclip() { dl->PopClipRect(); }
    void circle(float x, float y, float r, unsigned c, float th) { dl->AddCircle(P(x, y), r * k, col(c), 0, th * k); }
    void disc(float x, float y, float r, unsigned c) { dl->AddCircleFilled(P(x, y), r * k, col(c), 0); }
    void image(int which, float x0, float y0, float x1, float y1, bool usable) {
        SDL_GPUTexture *tex = which == ART_SQUARE ? sSkillBtnSquare :
                              which == ART_CIRCLE ? sSkillBtnCircle : sSkillBtnTriangle;
        if (tex != NULL) {
            const float cx = (x0 + x1) * 0.5f;
            const float cy = (y0 + y1) * 0.5f;
            const float innerRadius = (x1 - x0 < y1 - y0 ? x1 - x0 : y1 - y0) * 0.39f;
            // White backing shows through the transparent center of each modern button icon.
            dl->AddCircleFilled(P(cx, cy), innerRadius * k, IM_COL32(255, 255, 255, 255), 48);
            const ImU32 tint = usable ? IM_COL32(255, 255, 255, 255) : IM_COL32(148, 148, 148, 255);
            dl->AddImage(ImTextureRef((ImTextureID)(intptr_t)tex), P(x0, y0), P(x1, y1),
                         ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f), tint);
        }
    }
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
        if (side_shown(sSt.side[s], online, me, s) && (sSt.side[s].panelHeld || sAlways)) {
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
    skill_art_load(); // render-thread texture creation, shared by the two mirrored panels
    float dt = sLast < 0.0 ? 0.0f : (float)(now - sLast);
    sLast = now;
    if (gUiPresentW <= 0 || gUiPresentH <= 0 || !PortPanels_Read(&sSt) || !sSt.battle || !sSt.gauges) {
        sSlide[0] = sSlide[1] = 0.0f; // (no fight, or its gauges not shown: the panel starts out again next time)
        sFx[0] = sFx[1] = 0.0f;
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
    const float sc = (float)sSize / 100.0f * 0.90f; // Slightly more compact default presentation.
    const bool swapped = Port_HudSwap() != 0;
    const float tw = (float)fmod(now, 65536.0); // (the effect's time: wrapped, to keep a float's precision)
    s.dl->PushClipRect(ImVec2(s.ox, s.oy), ImVec2(s.ox + (float)gUiPresentW, s.oy + (float)gUiPresentH), true);
    for (int side = 0; side < 2; side++) {
        const FpSide &f = sSt.side[side];
        if (!side_shown(f, online, me, side)) {
            sSlide[side] = sFx[side] = 0.0f;
            continue;
        }
        sSlide[side] = slide_step(sSlide[side], (f.panelHeld || sAlways) ? 1.0f : 0.0f, dt);
        if (sSlide[side] > 0.0f) { // the left side is player 1's unless this copy shows the sides swapped
            // The Ultimate's effect follows the Ki being full, only while the panel is out: it starts again, growing, each
            // time the panel comes in.
            sFx[side] = sFxOn ? fx_step(sFx[side], max_mode_active(f), dt, sStyle.attack, sStyle.release) : 0.0f;
            list(s, f, (side == 0) != swapped, sSlide[side], sc, W, sButtons != 0, sFx[side], tw, side, &sStyle,
                 Port_GameplayModernControls() != 0);
        } else {
            sFx[side] = 0.0f;
        }
    }
    s.dl->PopClipRect();
}
