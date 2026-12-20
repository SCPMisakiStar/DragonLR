// Script mods (gs/mods.c) and the native Infinite World announcement, drawn over the game's picture into ImGui's
// background list (ui.cpp, each frame). Also owns the settings window's Mods tab and its script/native options.
#include <float.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>
#include "imgui.h"
#include "imgui_internal.h" // (ShadeVertsLinearColorGradientKeepAlpha)
#include "fight_panels.h"
#include "mods.h"
#include "ui.h"
#include "infinite_world_announcement_art.h"

ImFont *Ui_FontBold(void); // ui.cpp: the first of the game's fonts (NULL: the window's own)
SDL_GPUTexture *Ui_Texture(uint8_t *pix, uint32_t w, uint32_t h); // ui.cpp (takes pix)
void Ui_TextureFree(SDL_GPUTexture *tex);
extern "C" void Port_SettingSave(const char *name, int value);
extern "C" void Port_SettingsWrite(void);
extern "C" void Port_InfiniteWorldHudChanged(void);
bool FightPanels_Art(const char *path, int chara, int costume, SDL_GPUTexture **tex, float *hx, float *hy, float *hs, float *fx,
                     float *fy); // fight_panels_ui.cpp
#define ART_W 256.0f
#define ART_H 512.0f

static ModsHud sDraw; // (the copy drawn: large, so not on the stack)

static ImU32 col(unsigned c) {
    return IM_COL32((c >> 24) & 0xFF, (c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF);
}

// ------------------------------------------------------------------------------------------------------ pictures
// The scripts' pictures (bt3.image) as textures, made the first time each is drawn; all let go when the scripts are
// loaded again (Mods_ImageGen).
struct ModImage {
    SDL_GPUTexture *tex;
    bool tried;
};
static ModImage sImg[257];
static unsigned sImgGen;

static SDL_GPUTexture *image(int id) {
    if (Mods_ImageGen() != sImgGen) {
        for (ModImage &m : sImg) {
            Ui_TextureFree(m.tex);
            m = ModImage{};
        }
        sImgGen = Mods_ImageGen();
    }
    if (id < 1 || id > 256) {
        return NULL;
    }
    ModImage &m = sImg[id];
    if (!m.tried) {
        char path[400];
        m.tried = true;
        if (Mods_ImagePath(id, path, sizeof(path)) == NULL) {
            return NULL;
        }
        SDL_Surface *s = SDL_LoadPNG(path), *rgba = s != NULL ? SDL_ConvertSurface(s, SDL_PIXELFORMAT_RGBA32) : NULL;
        if (s != NULL) {
            SDL_DestroySurface(s);
        }
        if (rgba == NULL || rgba->w <= 0 || rgba->h <= 0 || rgba->w > 4096 || rgba->h > 4096) {
            fprintf(stderr, "bt3: mods: picture %s cannot be read%s\n", path, rgba != NULL ? " (larger than 4096)" : "");
            if (rgba != NULL) {
                SDL_DestroySurface(rgba);
            }
            return NULL;
        }
        uint8_t *pix = (uint8_t *)malloc((size_t)rgba->w * rgba->h * 4);
        for (int y = 0; pix != NULL && y < rgba->h; y++) {
            memcpy(pix + (size_t)y * rgba->w * 4, (const uint8_t *)rgba->pixels + (size_t)y * rgba->pitch, (size_t)rgba->w * 4);
        }
        m.tex = pix != NULL ? Ui_Texture(pix, (uint32_t)rgba->w, (uint32_t)rgba->h) : NULL; // (takes pix)
        SDL_DestroySurface(rgba);
    }
    return m.tex;
}

static void picture(ImDrawList *dl, SDL_GPUTexture *tex, ImVec2 a, ImVec2 b, float u0, float v0, float u1, float v1, bool flip,
                    ImU32 tint) {
    if (flip) {
        float t = u0;
        u0 = u1;
        u1 = t;
    }
    dl->AddImage(ImTextureRef((ImTextureID)(intptr_t)tex), a, b, ImVec2(u0, v0), ImVec2(u1, v1), tint);
}

// --------------------------------------------------------------------------------------------------------- drawing
// The text drawn last (window pixels), for a text placed after or before it (MODS_F_AFTER / MODS_F_BEFORE).


// ------------------------------------------------------------------------------------------------ Native Infinite World announcement
// This is the native replacement for examples/mods/infinite_world_announcement/mod.lua.
// It reads the stable FpState snapshot only; it never accesses game memory from the render thread.
namespace {
struct IwBanner {
    bool active;
    int side, kind, amount;
    double started, lastUpdate, duration;
    char name[64];
};
static FpState sIwState;
static IwBanner sIwBanner[2];
static unsigned sIwSequence[2];
static bool sIwSeen[2];
static bool sIwWasEnabled;
static bool sIwEnabled;
static bool sIwTechniqueListEnabled;
static bool sIwArtTried;
static SDL_GPUTexture *sIwPanel, *sIwRibbon, *sIwCapsules;

static int iw_setting(const char *name, int def, int lo, int hi) {
    int v = Port_Setting(name, def);
    return v < lo ? lo : v > hi ? hi : v;
}

static float iw_clamp(float v, float lo, float hi) {
    return v < lo ? lo : v > hi ? hi : v;
}

static unsigned iw_utf8_length(const char *s) {
    unsigned n = 0;
    if (s != NULL) {
        for (const unsigned char *p = (const unsigned char *)s; *p != 0; ++p) {
            if ((*p & 0xC0u) != 0x80u) ++n;
        }
    }
    return n;
}

static SDL_GPUTexture *iw_texture(const unsigned char *png, size_t size) {
    SDL_IOStream *io = SDL_IOFromConstMem(png, size);
    SDL_Surface *surface = io != NULL ? SDL_LoadPNG_IO(io, true) : NULL;
    if (surface == NULL) {
        return NULL;
    }
    SDL_Surface *rgba = SDL_ConvertSurface(surface, SDL_PIXELFORMAT_RGBA32);
    SDL_DestroySurface(surface);
    if (rgba == NULL) {
        return NULL;
    }
    if (rgba->w <= 0 || rgba->h <= 0 || rgba->w > 4096 || rgba->h > 4096) {
        SDL_DestroySurface(rgba);
        return NULL;
    }
    const size_t bytes = (size_t)rgba->w * (size_t)rgba->h * 4u;
    uint8_t *pixels = (uint8_t *)malloc(bytes);
    for (int y = 0; pixels != NULL && y < rgba->h; ++y) {
        memcpy(pixels + (size_t)y * (size_t)rgba->w * 4u,
               (const uint8_t *)rgba->pixels + (size_t)y * (size_t)rgba->pitch,
               (size_t)rgba->w * 4u);
    }
    SDL_GPUTexture *texture = pixels != NULL ? Ui_Texture(pixels, (uint32_t)rgba->w, (uint32_t)rgba->h) : NULL;
    SDL_DestroySurface(rgba);
    return texture;
}

static void iw_art_load(void) {
    if (sIwArtTried) return;
    sIwArtTried = true;
    sIwPanel = iw_texture(kIwBlackPanelPng, kIwBlackPanelPngSize);
    sIwRibbon = iw_texture(kIwGoldRibbonPng, kIwGoldRibbonPngSize);
    sIwCapsules = iw_texture(kIwCapsulesPng, kIwCapsulesPngSize);
}

static void iw_start_banner(int side, const FpSide &fighter, double now) {
    if (fighter.moveId < 0 || fighter.moveKind < 0 || fighter.moveKind > 3) return;

    IwBanner &b = sIwBanner[side];
    memset(&b, 0, sizeof(b));
    b.side = side;
    b.kind = fighter.moveKind;
    b.started = b.lastUpdate = now;
    b.duration = (double)iw_setting("iw_announcement_duration", 18, 8, 35) / 10.0;

    const char *name = NULL;
    if (b.kind == 3) {
        name = fighter.formName[0] != '\0' ? fighter.formName : NULL;
    } else {
        for (int i = 0; i < FP_MOVES; ++i) {
            if (fighter.moves[i].id == fighter.moveId && fighter.moves[i].name[0] != '\0') {
                name = fighter.moves[i].name;
                break;
            }
        }
    }
    if (name != NULL && name[0] != '\0') {
        snprintf(b.name, sizeof(b.name), "%s", name);
    } else {
        snprintf(b.name, sizeof(b.name), "%s #%d",
                 b.kind == 3 ? "FORMA" : b.kind == 0 ? "HABILIDAD" : "TÉCNICA",
                 fighter.moveId);
    }

    int cost = 0, unit = 1;
    if (b.kind == 0 && fighter.moveSlot >= 0 && fighter.moveSlot < 2) {
        cost = fighter.moves[fighter.moveSlot].cost;
        unit = 100000;
    } else if ((b.kind == 1 || b.kind == 2) && fighter.moveSlot >= 2 && fighter.moveSlot < FP_MOVES) {
        cost = fighter.moves[fighter.moveSlot].cost;
        unit = 20000;
    }
    b.amount = b.kind == 3 || cost <= 0 ? 0 : (cost + unit - 1) / unit;
    b.active = b.duration > 0.0;
}

static bool iw_any_banner(void) {
    return sIwBanner[0].active || sIwBanner[1].active;
}

static void iw_reset(void) {
    memset(sIwBanner, 0, sizeof(sIwBanner));
    memset(sIwSequence, 0, sizeof(sIwSequence));
    memset(sIwSeen, 0, sizeof(sIwSeen));
    sIwWasEnabled = false;
}

static void iw_update(void) {
    const bool modeOn = Port_Setting("iw_mode_on", 0) != 0;
    sIwEnabled = modeOn && Port_Setting("iw_announcement_on", 1) != 0;
    sIwTechniqueListEnabled = modeOn && Port_Setting("iw_technique_list_on", 1) != 0;
    Mods_NativeTechniqueHiddenSet(sIwEnabled ? 1 : 0);
    if (!PortPanels_Read(&sIwState)) return;
    // FpState.battle uses the same two BtlChar_FindBySide checks as the Lua API's game.battle.
    if (!sIwState.battle) {
        iw_reset();
        return;
    }

    const double now = (double)SDL_GetTicks() / 1000.0;
    if (!sIwEnabled) {
        for (int side = 0; side < 2; ++side) {
            sIwSequence[side] = sIwState.side[side].moveSeq;
            sIwSeen[side] = true;
            sIwBanner[side].active = false;
        }
        sIwWasEnabled = false;
        return;
    }
    if (!sIwWasEnabled) {
        // Like a freshly loaded Lua mod: establish the current sequence without announcing an action already in progress.
        for (int side = 0; side < 2; ++side) {
            sIwSequence[side] = sIwState.side[side].moveSeq;
            sIwSeen[side] = true;
            sIwBanner[side].active = false;
        }
        sIwWasEnabled = true;
        return;
    }

    for (int side = 0; side < 2; ++side) {
        const FpSide &fighter = sIwState.side[side];
        if (!sIwSeen[side]) {
            sIwSequence[side] = fighter.moveSeq;
            sIwSeen[side] = true;
        } else if (sIwSequence[side] != fighter.moveSeq) {
            sIwSequence[side] = fighter.moveSeq;
            iw_start_banner(side, fighter, now);
        }

        IwBanner &b = sIwBanner[side];
        if (!b.active) continue;
        if (!sIwState.gauges) {
            // Match the Lua mod: pause the banner while the game's HUD is hidden.
            b.started += now - b.lastUpdate;
        } else if (now - b.started >= b.duration) {
            b.active = false;
        }
        b.lastUpdate = now;
    }
}

static ImU32 iw_alpha(unsigned colour, float alpha) {
    unsigned a = (unsigned)((colour & 0xFFu) * iw_clamp(alpha, 0.0f, 1.0f));
    return col((colour & 0xFFFFFF00u) | a);
}

static void iw_sliced(ImDrawList *dl, SDL_GPUTexture *tex, float ox, float oy, float k,
                     float x, float y, float width, float height, float sourceWidth,
                     float capWidth, float scale, bool mirrored, ImU32 tint) {
    if (tex == NULL || width <= 0.0f || height <= 0.0f) return;
    const float cap = capWidth * scale;
    const float middle = fmaxf(0.0f, width - cap * 2.0f);
    const float capUv = capWidth / sourceWidth;
    const float leftU0 = mirrored ? 1.0f - capUv : 0.0f;
    const float leftU1 = mirrored ? 1.0f : capUv;
    const float rightU0 = mirrored ? 0.0f : 1.0f - capUv;
    const float rightU1 = mirrored ? capUv : 1.0f;
    auto P = [&](float px, float py) { return ImVec2(ox + px * k, oy + py * k); };

    picture(dl, tex, P(x, y), P(x + cap, y + height), leftU0, 0.0f, leftU1, 1.0f, mirrored, tint);
    picture(dl, tex, P(x + cap, y), P(x + cap + middle, y + height),
            capUv, 0.0f, 1.0f - capUv, 1.0f, mirrored, tint);
    picture(dl, tex, P(x + cap + middle, y), P(x + width, y + height),
            rightU0, 0.0f, rightU1, 1.0f, mirrored, tint);
}

static void iw_text(ImDrawList *dl, ImFont *font, float fontSize, const char *text,
                    float anchorX, float y, bool right, float shadowOffsetX, float outlineRadius,
                    ImU32 white, ImU32 shadow) {
    if (font == NULL || text == NULL || text[0] == '\0' || fontSize <= 0.0f) return;
    const char *end = text + strlen(text);
    const float width = font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, text, end).x;
    const float x = right ? anchorX - width : anchorX;
    if (outlineRadius > 0.0f) {
        for (int d = 0; d < 8; ++d) {
            const float angle = (float)d * 0.785398163f;
            dl->AddText(font, fontSize,
                        ImVec2(x + cosf(angle) * outlineRadius, y + sinf(angle) * outlineRadius),
                        shadow, text, end);
        }
    }
    dl->AddText(font, fontSize, ImVec2(x + shadowOffsetX, y + fontSize * 0.035f), shadow, text, end);
    dl->AddText(font, fontSize, ImVec2(x, y), white, text, end);
}

static void iw_draw_banner(ImDrawList *dl, ImFont *font, const IwBanner &banner) {
    const double now = (double)SDL_GetTicks() / 1000.0;
    const double elapsed = now - banner.started;
    const double duration = banner.duration;
    if (!banner.active || elapsed < 0.0 || elapsed >= duration) return;

    const float fadeIn = (float)iw_setting("iw_announcement_fade_in", 10, 0, 40) / 100.0f;
    const float fadeOut = (float)iw_setting("iw_announcement_fade_out", 20, 0, 60) / 100.0f;
    float alpha = 1.0f;
    if (fadeIn > 0.0f && elapsed < fadeIn) alpha = iw_clamp((float)(elapsed / fadeIn), 0.0f, 1.0f);
    const double fadeStart = fmax((double)fadeIn, duration - (double)fadeOut);
    if (fadeOut > 0.0f && elapsed > fadeStart) {
        alpha *= 1.0f - iw_clamp((float)((elapsed - fadeStart) / fadeOut), 0.0f, 1.0f);
    }

    const float k = (float)gUiPresentH / 448.0f;
    const float ox = (float)gUiPresentX, oy = (float)gUiPresentY;
    const float hudW = 448.0f * (float)gUiPresentW / (float)gUiPresentH;
    const float scale = (236.0f / 927.0f) *
                        ((float)iw_setting("iw_announcement_scale", 60, 30, 100) / 100.0f);
    const float capsuleSize = 298.0f * scale;
    const float panelYOffset = 105.0f * scale;
    const float panelH = 145.0f * scale;
    const float ribbonH = 84.0f * scale;
    const float textSize = (float)iw_setting("iw_announcement_text_size", 15, 14, 25);

    const float textWidth = (float)iw_utf8_length(banner.name) * textSize * 0.62f;
    const float panelW = fmaxf(927.0f * scale, textWidth + 70.0f * scale);
    const float ribbonW = panelW + 7.0f * scale;
    const float panelOffset = 184.0f * scale;
    const float groupW = fmaxf(capsuleSize, panelOffset + panelW);
    const float groupH = fmaxf(capsuleSize, panelYOffset + panelH);
    const bool mirrored = banner.side == 1;
    const float xPercent = (float)iw_setting("iw_announcement_x", 3, 0, 100) / 100.0f;
    const float yPercent = (float)iw_setting("iw_announcement_y", 85, 0, 100) / 100.0f;
    const float x = (hudW - groupW) * (mirrored ? 1.0f - xPercent : xPercent);
    const float y = (448.0f - groupH) * yPercent;

    const ImU32 white = iw_alpha(0xFFFFFFFFu, alpha);
    const ImU32 shadow = iw_alpha(0x000000E8u, alpha);
    auto P = [&](float px, float py) { return ImVec2(ox + px * k, oy + py * k); };

    const float capsuleX = x + (mirrored ? groupW - capsuleSize : 0.0f);
    const float panelX = x + (mirrored ? groupW - panelOffset - panelW : panelOffset);
    const float panelY = y + panelYOffset;
    const float ribbonX = panelX + (mirrored ? panelW - ribbonW : 0.0f);
    const float ribbonY = y + 169.0f * scale;

    // Back to front: dark panel, gold ribbon, then the capsule atlas.
    if (sIwPanel != NULL) {
        iw_sliced(dl, sIwPanel, ox, oy, k, panelX, panelY, panelW, panelH,
                  927.0f, 112.0f, scale, mirrored, white);
    } else {
        dl->AddRectFilled(P(panelX, panelY), P(panelX + panelW, panelY + panelH), iw_alpha(0x101010E8u, alpha));
    }
    if (sIwRibbon != NULL) {
        iw_sliced(dl, sIwRibbon, ox, oy, k, ribbonX, ribbonY, ribbonW, ribbonH,
                  934.0f, 112.0f, scale, mirrored, white);
    } else {
        dl->AddRectFilled(P(ribbonX, ribbonY), P(ribbonX + ribbonW, ribbonY + ribbonH), iw_alpha(0xD5A62AFF, alpha));
    }

    float u0 = 0.0f, v0 = 0.0f, u1 = 0.5f, v1 = 0.5f;
    if (banner.kind == 0) { u0 = 0.0f; v0 = 0.5f; u1 = 0.5f; v1 = 1.0f; }
    else if (banner.kind == 1) { u0 = 0.5f; v0 = 0.0f; u1 = 1.0f; v1 = 0.5f; }
    else if (banner.kind == 2) { u0 = 0.0f; v0 = 0.0f; u1 = 0.5f; v1 = 0.5f; }
    else if (banner.kind == 3) { u0 = 0.5f; v0 = 0.5f; u1 = 1.0f; v1 = 1.0f; }
    if (sIwCapsules != NULL) {
        picture(dl, sIwCapsules, P(capsuleX, y), P(capsuleX + capsuleSize, y + capsuleSize),
                u0, v0, u1, v1, mirrored, white);
    }

    char number[16];
    snprintf(number, sizeof(number), "%d", banner.amount);
    const float numberX = mirrored ? panelX + panelW - 8.0f : panelX + 8.0f;
    const float nameX = mirrored ? panelX + panelW - 31.0f : panelX + 31.0f;
    const float textY = panelY + 2.0f;
    const bool right = mirrored;
    iw_text(dl, font, 21.0f * k, number, ox + numberX * k, oy + (textY - 1.0f) * k,
            right, (mirrored ? 1.0f : -1.0f) * k, 2.0f * k, white, shadow);
    iw_text(dl, font, textSize * k, banner.name, ox + nameX * k, oy + textY * k,
            right, (mirrored ? 1.0f : -1.0f) * k, 1.5f * k, white, shadow);
}

static void iw_text_fit(ImDrawList *dl, ImFont *font, float fontSize, const char *text,
                        float anchorX, float y, bool right, float maxWidth,
                        float shadowOffsetX, float outlineRadius, ImU32 colour, ImU32 shadow) {
    if (font == NULL || text == NULL || text[0] == '\0') return;
    const char *end = text + strlen(text);
    const float width = font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, text, end).x;
    if (maxWidth > 0.0f && width > maxWidth && width > 0.0f) {
        fontSize *= maxWidth / width;
    }
    iw_text(dl, font, fontSize, text, anchorX, y, right, shadowOffsetX, outlineRadius, colour, shadow);
}

static void iw_draw_technique_side(ImDrawList *dl, ImFont *uiFont, ImFont *gameFont,
                                   const FpSide &fighter, int side, float hudW,
                                   float ox, float oy, float k) {
    int count = 0;
    for (int i = 0; i < FP_MOVES; ++i) {
        if (fighter.moves[i].name[0] != '\0') ++count;
    }
    if (count == 0) return;

    const float margin = 14.0f;
    const float panelW = fminf(232.0f, hudW * 0.34f);
    const float rowH = 23.0f;
    const float panelH = 31.0f + (float)count * rowH + 8.0f;
    const float x = side == 0 ? margin : hudW - panelW - margin;
    const float y = 448.0f - panelH - 18.0f;
    const bool right = side == 1;
    const float tx = right ? x + panelW - 10.0f : x + 10.0f;
    auto P = [&](float px, float py) { return ImVec2(ox + px * k, oy + py * k); };

    dl->AddRectFilled(P(x, y), P(x + panelW, y + panelH), iw_alpha(0x101827E8u, 1.0f), 5.0f * k);
    dl->AddRect(P(x, y), P(x + panelW, y + panelH), iw_alpha(0x63B9F0FFu, 1.0f), 5.0f * k, 0, 1.5f * k);
    dl->AddRectFilled(P(x, y), P(x + panelW, y + 25.0f), iw_alpha(0x263B58F2u, 1.0f), 5.0f * k);

    char title[32];
    snprintf(title, sizeof(title), "TÉCNICAS · J%d", side + 1);
    iw_text_fit(dl, uiFont, 14.0f * k, title, ox + tx * k, oy + (y + 5.0f) * k,
                right, (panelW - 20.0f) * k, 0.0f, 0.0f,
                iw_alpha(0xF4F7FFFFu, 1.0f), iw_alpha(0x00000000u, 1.0f));

    int row = 0;
    for (int i = 0; i < FP_MOVES; ++i) {
        const FpMove &move = fighter.moves[i];
        if (move.name[0] == '\0') continue;

        const char *kind = i == 4 ? "ULT" : i >= 2 ? "ESP" : "HAB";
        const char *button = i >= 2 ? "△" : "○";
        const unsigned kindColour = i == 4 ? 0xFF8D8DFFu : i >= 2 ? 0xFFD27AFFu : 0x75D6A0FFu;
        const bool usable = i < 2 ? fighter.blast >= move.cost : fighter.ki >= move.cost;
        const unsigned nameColour = usable ? 0xF4F7FFFFu : 0x7D8795FFu;
        char label[160];
        snprintf(label, sizeof(label), "%s  %s  %s", kind, button, move.name);

        const float rowY = y + 30.0f + (float)row * rowH;
        iw_text_fit(dl, gameFont, 11.0f * k, label, ox + tx * k, oy + rowY * k,
                    right, (panelW - 20.0f) * k, 0.0f, 1.0f * k,
                    iw_alpha(nameColour, 1.0f), iw_alpha(0x000000B0u, 1.0f));
        const float barX = right ? x + panelW - 4.0f : x + 2.0f;
        dl->AddRectFilled(P(barX, rowY + 4.0f), P(barX + 2.0f, rowY + 17.0f),
                          iw_alpha(kindColour, 1.0f));
        ++row;
    }
}

static void iw_draw_technique_list(ImDrawList *dl, ImFont *uiFont, ImFont *gameFont) {
    const float k = (float)gUiPresentH / 448.0f;
    const float ox = (float)gUiPresentX, oy = (float)gUiPresentY;
    const float hudW = 448.0f * (float)gUiPresentW / (float)gUiPresentH;
    for (int side = 0; side < 2; ++side) {
        iw_draw_technique_side(dl, uiFont, gameFont, sIwState.side[side], side, hudW, ox, oy, k);
    }
}

} // namespace

bool ModsUi_InfiniteWorldActive(void) {
    iw_update();
    return sIwState.gauges && (iw_any_banner() || sIwTechniqueListEnabled);
}

void ModsUi_InfiniteWorld_FontWarm(void) {
    if ((!sIwEnabled || !iw_any_banner()) && !sIwTechniqueListEnabled) return;
    if (gUiPresentW <= 0 || gUiPresentH <= 0) return;
    ImGuiIO &io = ImGui::GetIO();
    ImFont *fallback = io.FontDefault != NULL ? io.FontDefault : (io.Fonts->Fonts.Size > 0 ? io.Fonts->Fonts[0] : NULL);
    ImFont *gameFont = Ui_FontBold() != NULL ? Ui_FontBold() : fallback;
    ImFont *uiFont = fallback;
    const float k = (float)gUiPresentH / 448.0f;
    if (sIwEnabled && iw_any_banner() && gameFont != NULL) {
        for (float size = 14.0f; size <= 25.0f; size += 1.0f) {
            (void)gameFont->GetFontBaked(size * k);
        }
        (void)gameFont->GetFontBaked(21.0f * k);
    }
    if (sIwTechniqueListEnabled) {
        const float hudW = 448.0f * (float)gUiPresentW / (float)gUiPresentH;
        const float maxWidth = (fminf(232.0f, hudW * 0.34f) - 20.0f) * k;
        if (gameFont != NULL) {
            (void)gameFont->GetFontBaked(11.0f * k);
            for (int side = 0; side < 2; ++side) {
                for (int i = 0; i < FP_MOVES; ++i) {
                    const FpMove &move = sIwState.side[side].moves[i];
                    if (move.name[0] == '\0') continue;
                    const char *kind = i == 4 ? "ULT" : i >= 2 ? "ESP" : "HAB";
                    const char *button = i >= 2 ? "△" : "○";
                    char label[160];
                    snprintf(label, sizeof(label), "%s  %s  %s", kind, button, move.name);
                    const float base = 11.0f * k;
                    const float width = gameFont->CalcTextSizeA(base, FLT_MAX, 0.0f, label).x;
                    if (width > maxWidth && width > 0.0f) {
                        (void)gameFont->GetFontBaked(base * maxWidth / width);
                    }
                }
            }
        }
        if (uiFont != NULL) {
            const float base = 14.0f * k;
            (void)uiFont->GetFontBaked(base);
            const float width = uiFont->CalcTextSizeA(base, FLT_MAX, 0.0f, "TÉCNICAS · J1").x;
            if (width > maxWidth && width > 0.0f) {
                (void)uiFont->GetFontBaked(base * maxWidth / width);
            }
        }
    }
}

void ModsUi_InfiniteWorld_Draw(void) {
    if ((!sIwEnabled && !sIwTechniqueListEnabled) ||
        !sIwState.battle || !sIwState.gauges || gUiPresentW <= 0 || gUiPresentH <= 0) {
        return;
    }
    if (sIwEnabled) iw_art_load();
    ImGuiIO &io = ImGui::GetIO();
    ImFont *uiFont = io.FontDefault != NULL ? io.FontDefault : ImGui::GetFont();
    ImFont *gameFont = Ui_FontBold() != NULL ? Ui_FontBold() : uiFont;
    ImDrawList *dl = ImGui::GetBackgroundDrawList();
    dl->PushClipRect(ImVec2((float)gUiPresentX, (float)gUiPresentY),
                     ImVec2((float)(gUiPresentX + gUiPresentW), (float)(gUiPresentY + gUiPresentH)), true);
    if (sIwTechniqueListEnabled) iw_draw_technique_list(dl, uiFont, gameFont);
    if (sIwEnabled) {
        for (int side = 0; side < 2; ++side) {
            if (sIwBanner[side].active) iw_draw_banner(dl, gameFont, sIwBanner[side]);
        }
    }
    dl->PopClipRect();
}


static float sTextL, sTextR;

static void text(ImDrawList *dl, ImFont *font, const ModsCmd &c, float k, float ox, ImVec2 a) {
    if (c.at + c.n > sDraw.chars) {
        return;
    }
    const char *s = sDraw.text + c.at, *e = s + c.n;
    float size = c.f[2] * k;
    ImVec2 ts = font->CalcTextSizeA(size, FLT_MAX, 0.0f, s, e);
    if (c.f[6] > 0.0f && ts.x > c.f[6] * k && ts.x > 0.0f) { // fit: smaller, to the width given
        size *= c.f[6] * k / ts.x;
        ts = font->CalcTextSizeA(size, FLT_MAX, 0.0f, s, e);
    }
    if (c.flags & MODS_F_AFTER) {
        a.x = sTextR + c.f[0] * k;
    } else if (c.flags & MODS_F_BEFORE) {
        a.x = sTextL - c.f[0] * k - ts.x;
    } else {
        a.x -= c.align == 1 ? ts.x * 0.5f : c.align == 2 ? ts.x : 0.0f;
    }
    (void)ox;
    if (c.flags & MODS_F_BASELINE) {
        a.y -= ts.y * 0.78f;
    }
    sTextL = a.x;
    sTextR = a.x + ts.x;
    int v0 = dl->VtxBuffer.Size;
    if ((c.color3 & 0xFF) != 0) {
        dl->AddText(font, size, ImVec2(a.x + c.f[4] * k, a.y + c.f[5] * k), col(c.color3), s, e);
    }
    if ((c.color2 & 0xFF) != 0) { // the outline: the text drawn all round itself
        float o = (c.f[3] > 0.0f ? c.f[3] : 1.0f) * k;
        for (int d = 0; d < 16; d++) {
            float ang = (float)d * 0.3926991f;
            dl->AddText(font, size, ImVec2(a.x + cosf(ang) * o, a.y + sinf(ang) * o), col(c.color2), s, e);
        }
    }
    int v1 = dl->VtxBuffer.Size;
    if (c.flags & MODS_F_GRAD) { // the fill shaded top to bottom, its alpha the top colour's
        dl->AddText(font, size, a, IM_COL32(255, 255, 255, c.color & 0xFF), s, e);
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, v1, dl->VtxBuffer.Size, ImVec2(a.x, a.y + ts.y * 0.25f), ImVec2(a.x, a.y + ts.y * 0.8f),
                                                      col(c.color), col(c.color4));
    } else {
        dl->AddText(font, size, a, col(c.color), s, e);
    }
    if (c.f[7] != 0.0f) { // leaning: x moves with the height over the baseline
        const float base = a.y + ts.y * 0.78f;
        for (int i = v0; i < dl->VtxBuffer.Size; i++) {
            dl->VtxBuffer[i].pos.x -= c.f[7] * (dl->VtxBuffer[i].pos.y - base);
        }
    }
}

// A strip between two lines of points with a colour at each, filled as quads, with a one-pixel fade outside every
// edge so that slanted and curved edges are smooth.
static void band(ImDrawList *dl, const ImVec2 *top, const ImVec2 *bot, const ImU32 *ct, const ImU32 *cb, int n) {
    if (n < 2) {
        return;
    }
    const ImVec2 uv = dl->_Data->TexUvWhitePixel;
    dl->PrimReserve((n - 1) * 6 * 3 + 12, n * 4 + 8);
    unsigned base = dl->_VtxCurrentIdx;
    for (int i = 0; i < n; i++) {
        dl->PrimWriteVtx(top[i], uv, ct[i]);
        dl->PrimWriteVtx(bot[i], uv, cb[i]);
    }
    for (int i = 0; i < n; i++) { // the fade: one pixel out, along the line from the bottom to the top
        ImVec2 d(top[i].x - bot[i].x, top[i].y - bot[i].y);
        float l = sqrtf(d.x * d.x + d.y * d.y);
        d = l > 0.0f ? ImVec2(d.x / l, d.y / l) : ImVec2(0.0f, -1.0f);
        dl->PrimWriteVtx(ImVec2(top[i].x + d.x, top[i].y + d.y), uv, ct[i] & ~IM_COL32_A_MASK);
        dl->PrimWriteVtx(ImVec2(bot[i].x - d.x, bot[i].y - d.y), uv, cb[i] & ~IM_COL32_A_MASK);
    }
    for (int e = 0; e < 2; e++) { // the two ends, one pixel out along the strip
        int i = e == 0 ? 0 : n - 1, j = e == 0 ? 1 : n - 2;
        ImVec2 d(top[i].x - top[j].x, top[i].y - top[j].y);
        float l = sqrtf(d.x * d.x + d.y * d.y);
        d = l > 0.0f ? ImVec2(d.x / l, d.y / l) : ImVec2(1.0f, 0.0f);
        dl->PrimWriteVtx(top[i], uv, ct[i]);
        dl->PrimWriteVtx(bot[i], uv, cb[i]);
        dl->PrimWriteVtx(ImVec2(top[i].x + d.x, top[i].y + d.y), uv, ct[i] & ~IM_COL32_A_MASK);
        dl->PrimWriteVtx(ImVec2(bot[i].x + d.x, bot[i].y + d.y), uv, cb[i] & ~IM_COL32_A_MASK);
    }
    auto quad = [&](int a, int b, int c, int d) {
        dl->PrimWriteIdx((ImDrawIdx)(base + a)); dl->PrimWriteIdx((ImDrawIdx)(base + b)); dl->PrimWriteIdx((ImDrawIdx)(base + c));
        dl->PrimWriteIdx((ImDrawIdx)(base + a)); dl->PrimWriteIdx((ImDrawIdx)(base + c)); dl->PrimWriteIdx((ImDrawIdx)(base + d));
    };
    const int fo = n * 2, eo = n * 4;
    for (int i = 0; i + 1 < n; i++) {
        quad(i * 2, (i + 1) * 2, (i + 1) * 2 + 1, i * 2 + 1);                    // the strip
        quad(fo + i * 2, fo + (i + 1) * 2, (i + 1) * 2, i * 2);                   // the fade over the top
        quad(i * 2 + 1, (i + 1) * 2 + 1, fo + (i + 1) * 2 + 1, fo + i * 2 + 1);   // and under the bottom
    }
    quad(eo + 0, eo + 2, eo + 3, eo + 1); // the ends
    quad(eo + 4, eo + 6, eo + 7, eo + 5);
}

// A soft round shade: `inner` at the middle, `mid` at 45 % of the radius, nothing at the radius (pixels).
static void glow(ImDrawList *dl, ImVec2 c, float r, ImU32 inner, ImU32 mid) {
    const int seg = 48;
    const ImVec2 uv = dl->_Data->TexUvWhitePixel;
    dl->PrimReserve(seg * 9, 1 + seg * 2);
    unsigned base = dl->_VtxCurrentIdx;
    dl->PrimWriteVtx(c, uv, inner);
    for (int i = 0; i < seg; i++) {
        float a = 6.2831853f * i / seg;
        dl->PrimWriteVtx(ImVec2(c.x + cosf(a) * r * 0.45f, c.y + sinf(a) * r * 0.45f), uv, mid);
    }
    for (int i = 0; i < seg; i++) {
        float a = 6.2831853f * i / seg;
        dl->PrimWriteVtx(ImVec2(c.x + cosf(a) * r, c.y + sinf(a) * r), uv, mid & ~IM_COL32_A_MASK);
    }
    for (int i = 0; i < seg; i++) {
        int j = (i + 1) % seg;
        dl->PrimWriteIdx((ImDrawIdx)base); dl->PrimWriteIdx((ImDrawIdx)(base + 1 + i)); dl->PrimWriteIdx((ImDrawIdx)(base + 1 + j));
        dl->PrimWriteIdx((ImDrawIdx)(base + 1 + i)); dl->PrimWriteIdx((ImDrawIdx)(base + 1 + seg + i)); dl->PrimWriteIdx((ImDrawIdx)(base + 1 + seg + j));
        dl->PrimWriteIdx((ImDrawIdx)(base + 1 + i)); dl->PrimWriteIdx((ImDrawIdx)(base + 1 + seg + j)); dl->PrimWriteIdx((ImDrawIdx)(base + 1 + j));
    }
}

static float clamp01(float v) { return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }

// A portrait placed by its face (MODS_F_FACE): a grid over the window whose points fade with their distance from the
// fade's middle, so that it is cut softly round (the PC's modern HUD did it this way).
static void portrait_face(ImDrawList *dl, SDL_GPUTexture *tex, const ModsCmd &c, float k, float ox, float oy, float fx, float fy,
                          float band, ImU32 tint, const float *diamond = NULL, const float *circle = NULL) {
    const float pw = c.f[2], ph = c.f[2] * 2.0f; // HUD units; the portrait is 1 x 2
    bool flip = (c.flags & MODS_F_FLIP) != 0;
    float fu = fx / ART_W, fv = fy / ART_H;
    const float left = c.f[0] - (flip ? 1.0f - fu : fu) * pw, top = c.f[1] - fv * ph;
    const float wx0 = c.f[4], wy0 = c.f[5], wx1 = c.f[6], wy1 = c.f[7];
    const float mx = c.f[8], my = c.f[9], r0 = c.f[10], r1 = c.f[11];
    const int gx = (diamond != NULL || circle != NULL) ? 48 : 24, gy = (diamond != NULL || circle != NULL) ? 48 : 24;
    int alpha = (int)(tint >> IM_COL32_A_SHIFT) & 0xFF;
    dl->PushTexture(ImTextureRef((ImTextureID)(intptr_t)tex));
    dl->PrimReserve(gx * gy * 6, (gx + 1) * (gy + 1));
    unsigned base = dl->_VtxCurrentIdx;
    for (int j = 0; j <= gy; j++) {
        for (int i = 0; i <= gx; i++) {
            float x = wx0 + (wx1 - wx0) * i / gx, y = wy0 + (wy1 - wy0) * j / gy;
            float a = 1.0f;
            if (diamond != NULL) {
                // A true per-vertex alpha mask: pixels outside |x-cx| + |y-cy| <= radius vanish.
                const float edge = 1.25f;
                const float distance = fabsf(x - diamond[0]) + fabsf(y - diamond[1]);
                a *= clamp01((diamond[2] - distance + edge) / edge);
            } else if (circle != NULL) {
                // Smooth circular alpha mask for transformation portraits.
                const float edge = 1.25f;
                const float dx = x - circle[0], dy = y - circle[1];
                const float distance = sqrtf(dx * dx + dy * dy);
                a *= clamp01((circle[2] - distance + edge) / edge);
            }
            if (r1 > r0) {
                float d = sqrtf((x - mx) * (x - mx) + (y - my) * (y - my)), t = clamp01((d - r0) / (r1 - r0));
                a = t < 0.55f ? 1.0f - 0.15f * t / 0.55f : 0.85f * (1.0f - (t - 0.55f) / 0.45f);
            }
            float uu = (x - left) / pw, vv = (y - top) / ph;
            if (uu < 0.0f || uu > 1.0f || vv < 0.0f || vv > 1.0f) {
                a = 0.0f;
            }
            uu = clamp01(uu);
            vv = clamp01(vv);
            if (flip) {
                uu = 1.0f - uu;
            }
            dl->PrimWriteVtx(ImVec2(ox + x * k, oy + y * k), ImVec2(uu, (band + vv) / 3.0f), (tint & ~IM_COL32_A_MASK) | ((ImU32)(alpha * a) << IM_COL32_A_SHIFT));
        }
    }
    for (int j = 0; j < gy; j++) {
        for (int i = 0; i < gx; i++) {
            unsigned a = base + j * (gx + 1) + i, b = a + 1, cc = a + gx + 1, d = cc + 1;
            dl->PrimWriteIdx((ImDrawIdx)a); dl->PrimWriteIdx((ImDrawIdx)b); dl->PrimWriteIdx((ImDrawIdx)d);
            dl->PrimWriteIdx((ImDrawIdx)a); dl->PrimWriteIdx((ImDrawIdx)d); dl->PrimWriteIdx((ImDrawIdx)cc);
        }
    }
    dl->PopTexture();
}

// Shared primitives used by the native Modern HUD; the Lua HUD renderer remains unchanged.
void ModsUi_Band(ImDrawList *dl, const ImVec2 *top, const ImVec2 *bot, const ImU32 *ct, const ImU32 *cb, int n) { band(dl, top, bot, ct, cb, n); }
void ModsUi_Glow(ImDrawList *dl, ImVec2 c, float r, ImU32 inner, ImU32 mid) { glow(dl, c, r, inner, mid); }
void ModsUi_PortraitFace(ImDrawList *dl, SDL_GPUTexture *tex, float fx, float fy, float faceX, float faceY, float pw, bool flip,
                         const float *win, const float *fade, int bandIndex, ImU32 tint) {
    ModsCmd c; memset(&c, 0, sizeof(c));
    c.f[0] = faceX; c.f[1] = faceY; c.f[2] = pw;
    c.f[4] = win[0]; c.f[5] = win[1]; c.f[6] = win[2]; c.f[7] = win[3];
    c.f[8] = fade[0]; c.f[9] = fade[1]; c.f[10] = fade[2]; c.f[11] = fade[3];
    c.flags = flip ? MODS_F_FLIP : 0;
    portrait_face(dl, tex, c, 1.0f, 0.0f, 0.0f, fx, fy, (float)(bandIndex < 0 ? 0 : bandIndex > 2 ? 2 : bandIndex), tint);
}

void ModsUi_PortraitFaceDiamond(ImDrawList *dl, SDL_GPUTexture *tex, float fx, float fy, float faceX, float faceY, float pw, bool flip,
                                const float *win, const float *fade, int bandIndex, ImU32 tint, const float *diamond) {
    ModsCmd c; memset(&c, 0, sizeof(c));
    c.f[0] = faceX; c.f[1] = faceY; c.f[2] = pw;
    c.f[4] = win[0]; c.f[5] = win[1]; c.f[6] = win[2]; c.f[7] = win[3];
    c.f[8] = fade[0]; c.f[9] = fade[1]; c.f[10] = fade[2]; c.f[11] = fade[3];
    c.flags = flip ? MODS_F_FLIP : 0;
    portrait_face(dl, tex, c, 1.0f, 0.0f, 0.0f, fx, fy,
                  (float)(bandIndex < 0 ? 0 : bandIndex > 2 ? 2 : bandIndex), tint, diamond);
}

void ModsUi_PortraitFaceCircle(ImDrawList *dl, SDL_GPUTexture *tex, float fx, float fy, float faceX, float faceY, float pw, bool flip,
                              const float *win, const float *fade, int bandIndex, ImU32 tint, const float *circle) {
    ModsCmd c; memset(&c, 0, sizeof(c));
    c.f[0] = faceX; c.f[1] = faceY; c.f[2] = pw;
    c.f[4] = win[0]; c.f[5] = win[1]; c.f[6] = win[2]; c.f[7] = win[3];
    c.f[8] = fade[0]; c.f[9] = fade[1]; c.f[10] = fade[2]; c.f[11] = fade[3];
    c.flags = flip ? MODS_F_FLIP : 0;
    portrait_face(dl, tex, c, 1.0f, 0.0f, 0.0f, fx, fy,
                  (float)(bandIndex < 0 ? 0 : bandIndex > 2 ? 2 : bandIndex), tint, NULL, circle);
}

void ModsUi_Draw(void) {
    if (gUiPresentW <= 0 || gUiPresentH <= 0 || !Mods_HudRead(&sDraw)) {
        return;
    }
    static FpState fp;
    bool haveFp = PortPanels_Read(&fp) && fp.battle;
    ImDrawList *dl = ImGui::GetBackgroundDrawList();
    float k = (float)gUiPresentH / MODS_HUD_H; // HUD units -> window pixels
    // (a picture that changed shape since the scripts drew: their layout keeps its own width, centred)
    float ox = (float)gUiPresentX + ((float)gUiPresentW - sDraw.w * k) * 0.5f, oy = (float)gUiPresentY;
    ImFont *game = Ui_FontBold() != NULL ? Ui_FontBold() : ImGui::GetFont(), *ui = ImGui::GetFont();
    ImVec2 c0((float)gUiPresentX, oy), c1((float)(gUiPresentX + gUiPresentW), oy + (float)gUiPresentH);
    int clips = 0;
    auto P = [&](float x, float y) { return ImVec2(ox + x * k, oy + y * k); };
    static ImVec2 pts[MODS_HUD_POINTS];

    dl->PushClipRect(c0, c1, true);
    for (int i = 0; i < sDraw.count; i++) {
        const ModsCmd &c = sDraw.cmd[i];
        ImVec2 a = P(c.f[0], c.f[1]);
        ImVec2 b(a.x + c.f[2] * k, a.y + c.f[3] * k);
        ImU32 cc = col(c.color);
        switch (c.kind) {
        case MODS_CMD_RECT:
            dl->AddRect(a, b, cc, c.f[5] * k, 0, c.f[4] > 0.0f ? c.f[4] * k : 1.0f);
            break;
        case MODS_CMD_FILL:
            dl->AddRectFilled(a, b, cc, c.f[4] > 0.0f ? c.f[4] * k : 0.0f);
            break;
        case MODS_CMD_LINE:
            dl->AddLine(a, P(c.f[2], c.f[3]), cc, c.f[4] > 0.0f ? c.f[4] * k : 1.0f);
            break;
        case MODS_CMD_CIRCLE:
            dl->AddCircle(a, c.f[2] * k, cc, 0, c.f[3] > 0.0f ? c.f[3] * k : 1.0f);
            break;
        case MODS_CMD_DISC:
            dl->AddCircleFilled(a, c.f[2] * k, cc, 0);
            break;
        case MODS_CMD_GRADIENT:
            dl->AddRectFilledMultiColor(a, b, cc, col(c.color2), col(c.color3), col(c.color4));
            break;
        case MODS_CMD_TEXT:
            text(dl, c.font == 1 ? ui : game, c, k, ox, a);
            break;
        case MODS_CMD_POLY:
        case MODS_CMD_PATH: {
            if (c.at + c.n > sDraw.points || c.n < 2) {
                break;
            }
            for (unsigned j = 0; j < c.n; j++) {
                pts[j] = P(sDraw.pts[(c.at + j) * 2], sDraw.pts[(c.at + j) * 2 + 1]);
            }
            if (c.kind == MODS_CMD_POLY) {
                dl->AddConvexPolyFilled(pts, (int)c.n, cc);
            } else {
                dl->AddPolyline(pts, (int)c.n, cc, (c.flags & MODS_F_CLOSED) ? ImDrawFlags_Closed : 0, c.f[0] > 0.0f ? c.f[0] * k : 1.0f);
            }
            break;
        }
        case MODS_CMD_IMAGE: {
            SDL_GPUTexture *tex = image(c.i0);
            if (tex != NULL) {
                picture(dl, tex, a, b, c.f[4], c.f[5], c.f[6], c.f[7], (c.flags & MODS_F_FLIP) != 0, cc);
            }
            break;
        }
        case MODS_CMD_PORTRAIT: {
            if (!haveFp || c.i0 < 0 || c.i0 > 1) {
                break;
            }
            const FpSide &s = fp.side[c.i0];
            int m = c.i1 >= 0 ? c.i1 : s.active;
            SDL_GPUTexture *tex;
            float hx, hy, hs, fx, fy;
            if (m < 0 || m >= FP_MEMBERS || !s.m[m].present ||
                !FightPanels_Art(s.m[m].path, s.m[m].chara, s.m[m].costume, &tex, &hx, &hy, &hs, &fx, &fy)) {
                break;
            }
            if (c.flags & MODS_F_FACE) {
                portrait_face(dl, tex, c, k, ox, oy, fx, fy, (float)(c.i2 < 0 ? 0 : c.i2 > 2 ? 2 : c.i2), cc);
                break;
            }
            float u0 = c.f[4], v0 = c.f[5], u1 = c.f[6], v1 = c.f[7];
            if (c.flags & MODS_F_HEAD) { // a part about the head, the rectangle's shape, zoom f4 (1: the head's size)
                float side = hs * (c.f[4] > 0.0f ? c.f[4] : 1.0f), aspect = c.f[3] > 0.0f && c.f[2] > 0.0f ? c.f[3] / c.f[2] : 1.0f;
                float cx = hx + hs * 0.5f, cy = hy + hs * 0.5f;
                u0 = (cx - side * 0.5f) / ART_W;
                u1 = (cx + side * 0.5f) / ART_W;
                v0 = (cy - side * aspect * 0.5f) / ART_H;
                v1 = (cy + side * aspect * 0.5f) / ART_H;
            }
            v0 = v0 < 0.0f ? 0.0f : v0 > 1.0f ? 1.0f : v0; // (inside the band: the next one is another picture)
            v1 = v1 < 0.0f ? 0.0f : v1 > 1.0f ? 1.0f : v1;
            float band = (float)(c.i2 < 0 ? 0 : c.i2 > 2 ? 2 : c.i2);
            picture(dl, tex, a, b, u0, (band + v0) / 3.0f, u1, (band + v1) / 3.0f, (c.flags & MODS_F_FLIP) != 0, cc);
            break;
        }
        case MODS_CMD_BAND: {
            if (c.at + c.n * 2 > sDraw.points || c.i0 < 0 || (unsigned)c.i0 + c.n * 2 > sDraw.colours || c.n < 2 || c.n > 4096) {
                break;
            }
            static ImVec2 top[4096], bot[4096];
            static ImU32 ct[4096], cb[4096];
            for (unsigned j = 0; j < c.n; j++) {
                top[j] = P(sDraw.pts[(c.at + j) * 2], sDraw.pts[(c.at + j) * 2 + 1]);
                bot[j] = P(sDraw.pts[(c.at + c.n + j) * 2], sDraw.pts[(c.at + c.n + j) * 2 + 1]);
                ct[j] = col(sDraw.cols[c.i0 + j]);
                cb[j] = col(sDraw.cols[c.i0 + c.n + j]);
            }
            band(dl, top, bot, ct, cb, (int)c.n);
            break;
        }
        case MODS_CMD_GLOW:
            glow(dl, a, c.f[2] * k, cc, col(c.color2));
            break;
        case MODS_CMD_CLIP: {
            ImVec2 q0(a.x > c0.x ? a.x : c0.x, a.y > c0.y ? a.y : c0.y), q1(b.x < c1.x ? b.x : c1.x, b.y < c1.y ? b.y : c1.y);
            if (clips < 32) {
                dl->PushClipRect(q0, q1, true);
                clips++;
            }
            break;
        }
        case MODS_CMD_UNCLIP:
            if (clips > 0) {
                dl->PopClipRect();
                clips--;
            }
            break;
        }
    }
    while (clips-- > 0) {
        dl->PopClipRect();
    }
    dl->PopClipRect();
}

static void setting_ui(ModsSetting &s) {
    double v = s.value;
    bool changed = false;

    if (s.kind == MODS_SET_TOGGLE) {
        bool on = v != 0.0;
        if (ImGui::Checkbox(s.label, &on)) {
            v = on ? 1.0 : 0.0;
            changed = true;
        }
    } else if (s.kind == MODS_SET_CHOICE) {
        int at = (int)v;
        const char *names[8];
        for (int k = 0; k < s.choices; k++) {
            names[k] = s.choice[k];
        }
        if (ImGui::Combo(s.label, &at, names, s.choices)) {
            v = at;
            changed = true;
        }
    } else if (s.step > 0.0 && s.max > s.min) {
        // A slider with a step moves by whole steps: its position is the step's number, its text the value. (Moving
        // a value by one and rounding it back to a step, as before, kept it where it was: the keyboard and the
        // controller move a slider by one.)
        int steps = (int)floor((s.max - s.min) / s.step + 0.5), at = (int)floor((v - s.min) / s.step + 0.5);
        bool whole = floor(s.step) == s.step && floor(s.min) == s.min;
        char shown[32];
        snprintf(shown, sizeof(shown), whole ? "%.0f" : "%.2f", s.min + at * s.step);
        if (ImGui::SliderInt(s.label, &at, 0, steps, shown)) {
            at = at < 0 ? 0 : at > steps ? steps : at;
            v = s.min + at * s.step;
            changed = true;
        }
    } else {
        float fv = (float)v;
        if (ImGui::SliderFloat(s.label, &fv, (float)s.min, (float)s.max, "%.2f")) {
            v = fv;
            changed = true;
        }
    }
    if (s.tip[0] != '\0') {
        ImGui::SetItemTooltip("%s", s.tip);
    }
    if (changed) {
        s.value = v < s.min ? s.min : v > s.max ? s.max : v;
        Mods_SettingChanged();
    }
}


static void iw_setting_slider(const char *label, const char *key, int def, int lo, int hi) {
    int value = iw_setting(key, def, lo, hi);
    if (ImGui::SliderInt(label, &value, lo, hi)) {
        Port_SettingSave(key, value);
        Port_SettingsWrite();
    }
}

static void infinite_world_settings(void) {
    ImGui::Separator();
    ImGui::TextWrapped("Modo Infinite World");
    bool modeOn = Port_Setting("iw_mode_on", 0) != 0;
    if (ImGui::Checkbox("Activar Modo Infinite World", &modeOn)) {
        Port_SettingSave("iw_mode_on", modeOn ? 1 : 0);
        Port_SettingsWrite();
        Port_InfiniteWorldHudChanged();
    }
    ImGui::SetItemTooltip("Control maestro de las funciones Infinite World: HUD, anuncios, cartel de técnicas y cámara 2D. Los ajustes individuales se conservan al desactivarlo.");
    ImGui::Separator();
    ImGui::BeginDisabled(!modeOn);
    ImGui::TextWrapped("HUD Infinite World");
    bool hudOn = Port_Setting("iw_hud_on", 1) != 0;
    if (ImGui::Checkbox("Activar HUD Infinite World", &hudOn)) {
        Port_SettingSave("iw_hud_on", hudOn ? 1 : 0);
        Port_SettingsWrite();
        Port_InfiniteWorldHudChanged();
    }
    ImGui::SetItemTooltip("Activa o desactiva el HUD Infinite World. El renderizador Lua se conserva como modo compatible.");
    bool nativeHud = Port_Setting("iw_hud_native_on", 0) != 0;
    if (ImGui::Checkbox("Usar renderizador nativo (experimental)", &nativeHud)) {
        Port_SettingSave("iw_hud_native_on", nativeHud ? 1 : 0);
        Port_SettingsWrite();
        Port_InfiniteWorldHudChanged();
    }
    ImGui::SetItemTooltip("Activa la primera etapa del renderer C++ en lugar del HUD Lua. Todavía no incluye todos los efectos y animaciones del original; desactívalo para volver al HUD Lua completo.");
    ImGui::TextDisabled("El mod HUD_Infinite_World debe permanecer habilitado para usar el modo compatible Lua.");
    if (ImGui::TreeNode("Ajustes del HUD Infinite World")) {
        iw_setting_slider("Opacidad (%)", "iw_hud_opacity", 100, 30, 100);
        iw_setting_slider("Subir el HUD", "iw_hud_lift", 11, 0, 16);
        bool timer = Port_Setting("iw_hud_timer", 1) != 0;
        if (ImGui::Checkbox("Tiempo en el emblema", &timer)) {
            Port_SettingSave("iw_hud_timer", timer ? 1 : 0);
            Port_SettingsWrite();
            Port_InfiniteWorldHudChanged();
        }
        iw_setting_slider("Reloj: ajuste vertical", "iw_hud_timer_y", 0, -8, 8);

        bool portraits = Port_Setting("iw_hud_portraits", 1) != 0;
        if (ImGui::Checkbox("Mostrar retratos", &portraits)) {
            Port_SettingSave("iw_hud_portraits", portraits ? 1 : 0);
            Port_SettingsWrite();
        }
        iw_setting_slider("Tamaño del retrato (%)", "iw_hud_portrait_zoom", 90, 60, 150);
        int drain = Port_Setting("iw_hud_drain", 1);
        const char *drainModes[] = {"Desde el centro", "Desde el retrato"};
        if (ImGui::Combo("La vida se vacía", &drain, drainModes, 2)) {
            Port_SettingSave("iw_hud_drain", drain);
            Port_SettingsWrite();
        }
        bool trail = Port_Setting("iw_hud_trail", 1) != 0;
        if (ImGui::Checkbox("Mostrar rastro del daño", &trail)) {
            Port_SettingSave("iw_hud_trail", trail ? 1 : 0);
            Port_SettingsWrite();
        }
        bool boom = Port_Setting("iw_hud_boom", 1) != 0;
        if (ImGui::Checkbox("Sonido de explosión del marco", &boom)) {
            Port_SettingSave("iw_hud_boom", boom ? 1 : 0);
            Port_SettingsWrite();
        }
        iw_setting_slider("Volumen de explosión (%)", "iw_hud_boom_vol", 80, 0, 100);

        bool combo = Port_Setting("iw_hud_combo", 1) != 0;
        if (ImGui::Checkbox("Contador de golpes", &combo)) {
            Port_SettingSave("iw_hud_combo", combo ? 1 : 0);
            Port_SettingsWrite();
            Port_InfiniteWorldHudChanged();
        }
        iw_setting_slider("Contador: horizontal", "iw_hud_combo_x", 0, -120, 240);
        iw_setting_slider("Contador: vertical", "iw_hud_combo_y", 0, -150, 250);
        bool lightning = Port_Setting("iw_hud_lightning", 1) != 0;
        if (ImGui::Checkbox("Rayos con el Ki azul", &lightning)) {
            Port_SettingSave("iw_hud_lightning", lightning ? 1 : 0);
            Port_SettingsWrite();
        }
        bool extras = Port_Setting("iw_hud_extras", 1) != 0;
        if (ImGui::Checkbox("Modificadores de estado", &extras)) {
            Port_SettingSave("iw_hud_extras", extras ? 1 : 0);
            Port_SettingsWrite();
        }
        bool team = Port_Setting("iw_hud_team", 1) != 0;
        if (ImGui::Checkbox("Equipo (Tag / 5VS5)", &team)) {
            Port_SettingSave("iw_hud_team", team ? 1 : 0);
            Port_SettingsWrite();
        }
        iw_setting_slider("Personajes: posición horizontal", "iw_hud_team_x", -62, -100, 100);
        iw_setting_slider("Personajes: posición vertical", "iw_hud_team_y", 9, -80, 80);
        iw_setting_slider("Barra Tag: posición horizontal", "iw_hud_team_tag_x", -50, -100, 100);
        iw_setting_slider("Barra Tag: posición vertical", "iw_hud_team_tag_y", 6, -80, 80);
        ImGui::TreePop();
    }
    ImGui::Separator();
    ImGui::TextWrapped("Anuncios Infinite World (nativo)");
    bool on = Port_Setting("iw_announcement_on", 1) != 0;
    if (ImGui::Checkbox("Activar anuncios de técnicas y transformaciones", &on)) {
        Port_SettingSave("iw_announcement_on", on ? 1 : 0);
        Port_SettingsWrite();
    }
    ImGui::SetItemTooltip("Reemplaza el anuncio Lua infinite_world_announcement. Se controla desde el Modo Infinite World.");
    if (on) {
        ImGui::TextDisabled("Desactiva el mod Lua infinite_world_announcement para evitar dibujar ambos anuncios.");
        iw_setting_slider("Posición horizontal J1 (%)", "iw_announcement_x", 3, 0, 100);
        ImGui::SetItemTooltip("El anuncio del Jugador 2 se coloca en espejo al lado opuesto.");
        iw_setting_slider("Posición vertical (%)", "iw_announcement_y", 85, 0, 100);
        iw_setting_slider("Escala (%)", "iw_announcement_scale", 60, 30, 100);
        iw_setting_slider("Tamaño del texto", "iw_announcement_text_size", 15, 14, 25);
        iw_setting_slider("Duración (décimas)", "iw_announcement_duration", 18, 8, 35);
        iw_setting_slider("Entrada (centésimas)", "iw_announcement_fade_in", 10, 0, 40);
        iw_setting_slider("Salida (centésimas)", "iw_announcement_fade_out", 20, 0, 60);
        if (ImGui::Button("Restablecer valores")) {
            Port_SettingSave("iw_announcement_x", 3);
            Port_SettingSave("iw_announcement_y", 85);
            Port_SettingSave("iw_announcement_scale", 60);
            Port_SettingSave("iw_announcement_text_size", 15);
            Port_SettingSave("iw_announcement_duration", 18);
            Port_SettingSave("iw_announcement_fade_in", 10);
            Port_SettingSave("iw_announcement_fade_out", 20);
            Port_SettingsWrite();
        }
    }
    bool listOn = Port_Setting("iw_technique_list_on", 1) != 0;
    if (ImGui::Checkbox("Activar cartel de técnicas disponibles", &listOn)) {
        Port_SettingSave("iw_technique_list_on", listOn ? 1 : 0);
        Port_SettingsWrite();
    }
    ImGui::SetItemTooltip("Muestra las técnicas y su disponibilidad para ambos luchadores. Desactiva el mod Lua technique_banner para evitar duplicados.");
    ImGui::Separator();
}


static void iw_setting_slider_step(const char *label, const char *key, int def,
                                    int minValue, int maxValue, int step) {
    int value = iw_setting(key, def, minValue, maxValue);
    int slider = (value - minValue + step / 2) / step;
    const int maxSlider = (maxValue - minValue) / step;
    if (ImGui::SliderInt(label, &slider, 0, maxSlider)) {
        Port_SettingSave(key, minValue + slider * step);
        Port_SettingsWrite();
    }
}

static void native_camera_2d_settings(void) {
    bool on = Port_Setting("iw_camera_2d_on", 1) != 0;
    if (ImGui::Checkbox("Activar cámara 2D (nativa)", &on)) {
        Port_SettingSave("iw_camera_2d_on", on ? 1 : 0);
        Port_SettingsWrite();
    }
    ImGui::SetItemTooltip("Reemplaza la cámara 2D del mod Lua camara_2d_eventos. Se controla desde el Modo Infinite World.");
    if (on && ImGui::TreeNode("Ajustes de cámara 2D")) {
        ImGui::TextDisabled("El encuadre sólo modifica la cámara de presentación; no altera posiciones ni controles.");
        iw_setting_slider("Ocupación horizontal (%)", "iw_camera_2d_fill", 70, 40, 95);
        iw_setting_slider("Distancia mínima (%)", "iw_camera_2d_near", 100, 40, 160);
        iw_setting_slider_step("Distancia máxima (%)", "iw_camera_2d_far", 3000, 200, 6000, 100);
        iw_setting_slider("Altura de encuadre (%)", "iw_camera_2d_height", 0, -50, 50);
        iw_setting_slider("Suavidad (%)", "iw_camera_2d_smooth", 60, 0, 100);
        iw_setting_slider("Orientación de J1 (1 libre, 2 izquierda, 3 derecha)", "iw_camera_2d_sides", 1, 1, 3);
        iw_setting_slider_step("Separación para dividir (%)", "iw_camera_2d_split_far", 4100, 500, 10000, 100);
        iw_setting_slider_step("Separación para unir (%)", "iw_camera_2d_split_near", 4000, 300, 9500, 100);
        iw_setting_slider_step("Zoom en pantalla dividida (%)", "iw_camera_2d_split_zoom", 100, 25, 100, 5);

        bool flip = Port_Setting("iw_camera_2d_flip", 0) != 0;
        if (ImGui::Checkbox("Invertir orientación", &flip)) {
            Port_SettingSave("iw_camera_2d_flip", flip ? 1 : 0);
            Port_SettingsWrite();
        }
        bool collide = Port_Setting("iw_camera_2d_collide", 1) != 0;
        if (ImGui::Checkbox("Colisión con obstáculos", &collide)) {
            Port_SettingSave("iw_camera_2d_collide", collide ? 1 : 0);
            Port_SettingsWrite();
        }
        bool cinematic = Port_Setting("iw_camera_2d_cinematic", 1) != 0;
        if (ImGui::Checkbox("Mantener cámara 2D en cinemáticas", &cinematic)) {
            Port_SettingSave("iw_camera_2d_cinematic", cinematic ? 1 : 0);
            Port_SettingsWrite();
        }
        bool grab = Port_Setting("iw_camera_2d_grab", 1) != 0;
        if (ImGui::Checkbox("Mantener cámara 2D en agarres", &grab)) {
            Port_SettingSave("iw_camera_2d_grab", grab ? 1 : 0);
            Port_SettingsWrite();
        }
        if (ImGui::Button("Restablecer cámara 2D")) {
            Port_SettingSave("iw_camera_2d_fill", 70);
            Port_SettingSave("iw_camera_2d_near", 100);
            Port_SettingSave("iw_camera_2d_far", 3000);
            Port_SettingSave("iw_camera_2d_height", 0);
            Port_SettingSave("iw_camera_2d_smooth", 60);
            Port_SettingSave("iw_camera_2d_sides", 1);
            Port_SettingSave("iw_camera_2d_split_far", 4100);
            Port_SettingSave("iw_camera_2d_split_near", 4000);
            Port_SettingSave("iw_camera_2d_split_zoom", 100);
            Port_SettingSave("iw_camera_2d_flip", 0);
            Port_SettingSave("iw_camera_2d_collide", 1);
            Port_SettingSave("iw_camera_2d_cinematic", 1);
            Port_SettingSave("iw_camera_2d_grab", 1);
            Port_SettingsWrite();
        }
        ImGui::TreePop();
    }
    ImGui::Separator();
}

void ModsUi_Tab(void) {
    ImGui::TextWrapped("Script mods: Lua scripts in the folder \"%s\" next to the game, one folder per mod with a mod.lua "
                       "in it. They can draw over the picture and change how the fight camera is shown; they cannot "
                       "change a fight, so they can be used online. See docs/port/mods.md.", Mods_Folder());
    if (ImGui::Button("Reload the scripts")) {
        Mods_ReloadAsk();
    }
    ImGui::SetItemTooltip("Loads every mod again from its folder (after adding one, or after changing a script).");
    infinite_world_settings();
    native_camera_2d_settings();
    ImGui::EndDisabled();
    Mods_Lock();
    int n = Mods_Count();
    if (n == 0) {
        ImGui::TextDisabled("No mods found.");
    }
    for (int i = 0; i < n; i++) {
        ModsInfo *m = Mods_Info(i);
        ImGui::PushID(i);
        char head[200];
        snprintf(head, sizeof(head), "%s%s%s###mod", m->name, m->version[0] != '\0' ? "  " : "", m->version);
        bool open = ImGui::CollapsingHeader(head, ImGuiTreeNodeFlags_AllowOverlap | ImGuiTreeNodeFlags_DefaultOpen);
        ImGui::SameLine(ImGui::GetContentRegionAvail().x - ImGui::GetFrameHeight() * 3.0f);
        bool on = m->enabled != 0;
        if (ImGui::Checkbox("On", &on)) {
            m->enabled = on;
            Mods_SettingChanged();
        }
        if (m->error[0] != '\0') {
            ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.4f, 1.0f), "Stopped: %s", m->error);
        }
        if (open) {
            ImGui::Indent();
            if (m->author[0] != '\0') {
                ImGui::TextDisabled("by %s", m->author);
            }
            if (m->about[0] != '\0') {
                ImGui::TextWrapped("%s", m->about);
            }
            ImGui::TextDisabled("Folder: %s/%s   Uses:%s%s%s", Mods_Folder(), m->folder, m->hooks & MODS_HOOK_FRAME ? " frame" : "",
                                m->hooks & MODS_HOOK_HUD ? " hud" : "", m->hooks & MODS_HOOK_CAMERA ? " camera" : "");
            if (Port_Setting("iw_mode_on", 0) && strcmp(m->folder, "camara_2d_eventos") == 0 &&
                Port_Setting("iw_camera_2d_on", 1)) {
                ImGui::TextDisabled("Sus hooks Lua están omitidos porque la cámara 2D nativa está activa.");
            }
            ImGui::BeginDisabled(!on);
            for (int k = 0; k < m->settings; k++) {
                ImGui::PushID(k);
                setting_ui(m->set[k]);
                ImGui::PopID();
            }
            if (m->settings > 0 && ImGui::Button("Defaults")) {
                for (int k = 0; k < m->settings; k++) {
                    m->set[k].value = m->set[k].def;
                }
                Mods_SettingChanged();
            }
            ImGui::EndDisabled();
            ImGui::Unindent();
        }
        ImGui::PopID();
    }
    Mods_Unlock();
}
