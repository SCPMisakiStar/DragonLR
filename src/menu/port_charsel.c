#include "common.h"
#include "menu/menu_a.h"
#include "menu/port_charsel.h"
#include "menu/port_screen.h"
#include "menu/menu_g.h"
#include "menu/menu_d.h"
#include "menu/tbo_art.h"
#include "sys/pad.h"
#include "menu/dragonlr_modern_roster.h"
#include "menu/dragonlr_roster_grid.h"
#include "port_menu_markers.h"

#ifdef PORT
#include "battle/col_c.h"
/*
 * The character select drawn as a roster on the left, the fighter in the middle and its details on the right.
 *
 * Both original selects (one-on-one and team) provide their own current selection state. This file replaces only
 * presentation; the game's input, update, resource and battle-setup logic remains in menu_c_e.c / menu_e_b.c.
 * The original menu primitives are hidden/restored by DragonLR's 0x35/0x36 markers; modern 2D uses 0x37/0x38.
 *
 * The preview is DragonLRModernRoster: two independently loaded model slots, animation 7 looping on each, with
 * one shared orbit camera framing both players and independent model yaw. It deliberately does not initialise a
 * stage, ambience, stage effects, or secondary hair/clothing simulation. The game's portrait is the fallback while
 * a model is not ready or when the selected cell has no fighter model.
 *
 * BT3_SELECT_CLASSIC=1 or select_classic = 1: the game's own screen.
 *
 * (No characters outside ASCII in this file: the ptr32 step breaks on them. Use \x escapes.)
 */

#include <stdio.h>
#include <stdlib.h>
/* (as port/src/port_host.h, which the game's sources do not see: left out of the game's state) */
#ifdef __APPLE__
#define PORT_HOST __attribute__((section("__DATA,__porthst")))
#else
#define PORT_HOST __attribute__((section(".porthst")))
#endif

extern int Port_ModernMenusEnabled(void);
extern int Port_Setting(const char *name, int def);
extern int Port_NetSession(void);
extern int Port_PageAspectMilli(void);
extern s32 ChrTbl_GetCost(s32 chara);
extern f32 sinf(f32), cosf(f32);
extern s32 ChrTbl_WrapCostume(s32 chara, s32 *costume);
#define MCHR_COLS DRAGONLR_ROSTER_GRID_COLUMNS
#define MCHR_RANDOM 0xA1
#define MCHR_LOCKED 0xA2
#define MCHR_CUSTOM 0xA3
#define MCHR_EMPTY 0xA4

/* (sys/loading.h and sys/sprite.h have these, with a gProgress of another type than the menus') */
#define LOAD_SPR_DRAW 1
#define LOAD_SPR_END 2
typedef struct CsSprite {
    s32 flags, x0, y0, x1, y1, u0, v0, u1, v1, tex, r, g, b, a;
} CsSprite; /* LoadSprite: 0x38 bytes */
extern void Sprite_DrawList(void *res, s32 x, s32 y, CsSprite *list);


#define CS_VIS_ROWS DRAGONLR_ROSTER_GRID_COMPACT_ROWS
#define CS_SHARED_VIS_ROWS DRAGONLR_ROSTER_GRID_SHARED_ROWS
#define CS_WAIT 10 /* frames the cursor rests on a fighter before its model is read */

/* Host variables: what one machine shows (its own side, its timers) is not part of the game's state. */
static PORT_HOST s32 sOn;       /* the new screen is in use */
static PORT_HOST s32 s3D;       /* modern 3D preview is available */
static PORT_HOST s32 sPreviewReady;
static PORT_HOST s32 sTick;
static PORT_HOST s32 sSplit;    /* two preview sides: the screen in two halves */
static PORT_HOST s32 sVsCpu;    /* the second side is a CPU, not a second human cursor */
static PORT_HOST s32 sNow;      /* the half being drawn */
static PORT_HOST s32 sTopRowOf[2];
static PORT_HOST s32 sLastMovedPlayer;
static PORT_HOST s32 sLastCursorRow[2], sLastCursorCol[2];
static PORT_HOST s32 sWantChara[2], sWantCostume[2], sShownChara[2], sShownCostume[2];
static PORT_HOST s32 sWantDamaged[2], sShownDamaged[2];
static PORT_HOST s32 sRest[2];
static PORT_HOST CsView sViews[2];
/* the roster's place: set for each half */
static PORT_HOST f32 CS_CELL_H = 47.0f, CS_GAP = 3.0f, CS_GRID_X = 10.0f, CS_GRID_Y = 62.0f;
static PORT_HOST s32 sInScene;
static PORT_HOST CsView sV;
static PORT_HOST f32 sYawOf[2];
static PORT_HOST f32 sLegacyLeft[PAD_COUNT][2];
static PORT_HOST f32 sLegacyRawLeft[PAD_COUNT][2];
static PORT_HOST s32 sLegacyLeftMuted;

static s32 Cs_CursorSides(void) {
    /* VS CPU has a second selection cursor too; only its input is controlled by the game. */
    return sSplit ? 2 : 1;
}
static PORT_HOST f32 sTabOf[2];  /* the personalization tab: 0 out of the screen, 1 in */
static PORT_HOST f32 sItemOf[2]; /* the item panel */
static PORT_HOST s32 sRed;           /* what is drawn now is the rival's: the blue goes red */
static PORT_HOST f32 sFormOf[2]; /* the list of forms: 0 closed, 1 open */
static PORT_HOST s32 sFormCell[2]; /* the roster's cell that list is of */
static PORT_HOST f32 sAlpha = 1.0f;
static PORT_HOST f32 sShift;  /* what is drawn now is this far to the right */

static const char *Cs_Words(s32 id) {
    enum { LANGS = 3 };
    static const char *const kWords[][LANGS] = {
        { "Player 1", "Jogador 1", "Jugador 1" },
        { "Player 2", "Jogador 2", "Jugador 2" },
        { "CPU", "CPU", "CPU" },
        { "Choose your fighter", "Escolha seu lutador", "Elige tu luchador" },
        { "Transformations", "Transforma\xC3\xA7\xC3\xB5" "es", "Transformaciones" },
        { "Costume", "Traje", "Traje" },
        { "Customization", "Personaliza\xC3\xA7\xC3\xA3o", "Personalizaci\xC3\xB3n" },
        { "Normal", "Normal", "Normal" },
        { "Customization 1", "Personaliza\xC3\xA7\xC3\xA3o 1", "Personalizaci\xC3\xB3n 1" },
        { "Customization 2", "Personaliza\xC3\xA7\xC3\xA3o 2", "Personalizaci\xC3\xB3n 2" },
        { "Customization 3", "Personaliza\xC3\xA7\xC3\xA3o 3", "Personalizaci\xC3\xB3n 3" },
        { "Battle cost", "Custo em batalha", "Coste en batalla" },
        { "Confirm", "Confirmar", "Confirmar" },
        { "Back", "Voltar", "Volver" },
        { "Random", "Aleat\xC3\xB3rio", "Aleatorio" },
        { "Locked", "Bloqueado", "Bloqueado" },
        { "Saved characters", "Personagens salvos", "Personajes guardados" },
        { "Right stick: rotate", "Anal\xC3\xB3gico direito: girar", "Stick derecho: girar" },
        { "Items", "Itens", "Objetos" },
        { "Empty", "Vazio", "Vac\xC3\xADo" },
        { "Team", "Time", "Equipo" },
        { "Ready!", "Pronto!", "\xC2\xA1Listo!" },
        { "End", "Fim", "Fin" },
        { "Character type", "Tipo de personagem", "Tipo de personaje" },
    };
    s32 lang = Port_Setting("dr_lang", 0);

    return kWords[id][lang >= 0 && lang < LANGS ? lang : 0];
}
enum { W_P1, W_P2, W_CPU, W_CHOOSE, W_FORMS, W_COSTUME, W_CUSTOM, W_NORMAL, W_C1, W_C2, W_C3, W_COST, W_OK, W_BACK,
       W_RANDOM, W_LOCKED, W_SAVED, W_ROTATE, W_ITEMS, W_EMPTY, W_TEAM, W_READY, W_END, W_TYPE };

/* The side a screen is about online (this machine's); otherwise the one its caller worked out. */
s32 PortCharSel_NetSide(s32 fallback) {
    return fallback;
}

/* Line n of one of the game's text files as UTF-8; its tags left out. */
static void Cs_Line(char *out, s32 cap, u32 *file, s32 n) {
    u32 ofs;
    u16 *str;
    s32 len = 0;
    s32 tag = 0;

    out[0] = 0;
    if (file == NULL || n < 0 || (u32)n + 1 >= file[1] >> 2) {
        return;
    }
    ofs = file[n + 1] >> 2 << 2;
    if (ofs == 0 || ofs >= 0x200000) {
        return;
    }
    str = (u16 *)((u8 *)file + ofs);
    if (str[0] != 0xFEFF) {
        return;
    }
    for (str++; *str != 0 && len < cap - 4; str++) {
        u32 c = *str;

        if (c == '<') {
            tag = 1;
        } else if (c == '>') {
            tag = 0;
        } else if (tag) {
        } else if (c == '\n' || c == '\r') {
            out[len++] = ' ';
        } else if (c < 0x80) {
            out[len++] = (char)c;
        } else if (c < 0x800) {
            out[len++] = (char)(0xC0 | (c >> 6));
            out[len++] = (char)(0x80 | (c & 0x3F));
        } else {
            out[len++] = (char)(0xE0 | (c >> 12));
            out[len++] = (char)(0x80 | ((c >> 6) & 0x3F));
            out[len++] = (char)(0x80 | (c & 0x3F));
        }
    }
    out[len] = 0;
}

/* ---- shapes, in the window's 512 x 448 (the whole window, whatever its shape) ---- */

/* (worked out once a frame: these screens ask for it some hundreds of times, in soft floats on many phones) */
static PORT_HOST f32 sAcrossPerDown = 1.0f;
static PORT_HOST s32 sNarrow; /* no room for roster, fighter and details side by side: the details go under the roster */

static void Cs_MeasureWindow(void) {
    s32 aspect = Port_PageAspectMilli();

    sAcrossPerDown = (512.0f / 448.0f) * 1000.0f / (f32)aspect;
    sNarrow = aspect < 1900;
}

static f32 Cs_UnitsAcross(f32 unitsDown) { /* so many units across are as long as this many down */
    return unitsDown * sAcrossPerDown;
}

static u32 Cs_A(u32 c) {
    return (c & 0xFFFFFF) | ((u32)((f32)(c >> 24) * sAlpha) << 24);
}

static void Cs_Rect(f32 x0, f32 y0, f32 x1, f32 y1, u32 top, u32 bottom) {
    top = Cs_A(top);
    bottom = Cs_A(bottom);
    Ps_ScreenQuad(x0 + sShift, y0, x1 + sShift, y0, x0 + sShift, y1, x1 + sShift, y1, top, top, bottom, bottom);
}

/* A plate with a slanted right end, lit along its top. */
static void Cs_Plate(f32 x0, f32 y0, f32 x1, f32 y1, u32 top, u32 bottom) {
    f32 cut = Cs_UnitsAcross((y1 - y0) * 0.45f);
    u32 t = Cs_A(top);
    u32 b = Cs_A(bottom);

    Ps_ScreenQuad(x0 + sShift, y0, x1 + sShift, y0, x0 + sShift, y1, x1 - cut + sShift, y1, t, t, b, b);
    Cs_Rect(x0, y0, x1 - cut * 0.1f, y0 + 1.2f, Ps_Rgba(255, 255, 255, 0x38), Ps_Rgba(255, 255, 255, 0x10));
}

static void Cs_Frame(f32 x0, f32 y0, f32 x1, f32 y1, f32 t, u32 c) {
    f32 tx = Cs_UnitsAcross(t);

    Cs_Rect(x0, y0, x1, y0 + t, c, c);
    Cs_Rect(x0, y1 - t, x1, y1, c, c);
    Cs_Rect(x0, y0, x0 + tx, y1, c, c);
    Cs_Rect(x1 - tx, y0, x1, y1, c, c);
}

/* Between two colours; t from 0 to 256. */
static u32 Cs_Mix(u32 a, u32 b, s32 t) {
    u32 out = 0;
    s32 k;

    for (k = 0; k < 32; k += 8) {
        s32 x = (s32)((a >> k) & 0xFF);
        s32 y = (s32)((b >> k) & 0xFF);

        out |= (u32)(x + ((y - x) * t >> 8)) << k;
    }
    return out;
}

/* The look of these screens: a panel of blue glass with round corners and a line of light around it. Some thirty flat
   quads, no texture. */
static void Cs_Glass(f32 x0, f32 y0, f32 x1, f32 y1, f32 r, u32 top, u32 bottom, u32 line) {
    static const f32 kBend = 0.29f;
    static const f32 kDir[12][2] = { { -1.0f, 0.0f }, { -0.7f, -0.7f }, { 0.0f, -1.0f }, { 0.0f, -1.0f }, { 0.7f, -0.7f }, { 1.0f, 0.0f },
                                     { 1.0f, 0.0f }, { 0.7f, 0.7f }, { 0.0f, 1.0f }, { 0.0f, 1.0f }, { -0.7f, 0.7f }, { -1.0f, 0.0f } };
    f32 unit = sAcrossPerDown;
    f32 rx = r * unit;
    u32 soft;
    f32 xs[12];
    f32 ys[12];
    f32 levelY[6];
    f32 levelX[6];
    f32 tall = y1 - y0;
    u32 off;
    s32 i;

    x0 += sShift;
    x1 += sShift;
    xs[0] = x0; ys[0] = y0 + r;
    xs[1] = x0 + rx * kBend; ys[1] = y0 + r * kBend;
    xs[2] = x0 + rx; ys[2] = y0;
    xs[3] = x1 - rx; ys[3] = y0;
    xs[4] = x1 - rx * kBend; ys[4] = y0 + r * kBend;
    xs[5] = x1; ys[5] = y0 + r;
    xs[6] = x1; ys[6] = y1 - r;
    xs[7] = x1 - rx * kBend; ys[7] = y1 - r * kBend;
    xs[8] = x1 - rx; ys[8] = y1;
    xs[9] = x0 + rx; ys[9] = y1;
    xs[10] = x0 + rx * kBend; ys[10] = y1 - r * kBend;
    xs[11] = x0; ys[11] = y1 - r;
    levelY[0] = y0; levelX[0] = rx;
    levelY[1] = y0 + r * kBend; levelX[1] = rx * kBend;
    levelY[2] = y0 + r; levelX[2] = 0.0f;
    levelY[3] = y1 - r; levelX[3] = 0.0f;
    levelY[4] = y1 - r * kBend; levelX[4] = rx * kBend;
    levelY[5] = y1; levelX[5] = rx;
    top = Cs_A(top);
    bottom = Cs_A(bottom);
    line = Cs_A(line);
    off = line & 0xFFFFFF;
    soft = Cs_Mix(off, line, 115);
    for (i = 0; i < 5; i++) {
        u32 c0 = Cs_Mix(top, bottom, (s32)((levelY[i] - y0) * 256.0f / tall));
        u32 c1 = Cs_Mix(top, bottom, (s32)((levelY[i + 1] - y0) * 256.0f / tall));

        Ps_ScreenQuad(x0 + levelX[i], levelY[i], x1 - levelX[i], levelY[i], x0 + levelX[i + 1], levelY[i + 1], x1 - levelX[i + 1], levelY[i + 1], c0, c0, c1, c1);
    }
    for (i = 0; i < 12; i++) {
        s32 n = (i + 1) % 12;
        f32 ax = xs[i] + kDir[i][0] * unit * 3.5f;
        f32 ay = ys[i] + kDir[i][1] * 3.5f;
        f32 bx = xs[n] + kDir[n][0] * unit * 3.5f;
        f32 by = ys[n] + kDir[n][1] * 3.5f;
        f32 cx = xs[i] + kDir[i][0] * unit * 1.1f;
        f32 cy = ys[i] + kDir[i][1] * 1.1f;
        f32 dx = xs[n] + kDir[n][0] * unit * 1.1f;
        f32 dy = ys[n] + kDir[n][1] * 1.1f;

        /* the soft light going out, then the line itself */
        Ps_ScreenQuad(xs[i], ys[i], xs[n], ys[n], ax, ay, bx, by, soft, soft, off, off);
        Ps_ScreenQuad(xs[i], ys[i], xs[n], ys[n], cx, cy, dx, dy, line, line, line, line);
    }
}

#define CS_GLASS_TOP Ps_Rgba(0x58, 0x60, 0x70, 0x58)
#define CS_GLASS_LOW Ps_Rgba(0x18, 0x1C, 0x26, 0x70)
#define CS_GLASS_LINE Ps_Rgba(0xC0, 0xC8, 0xD8, 0x78)
#define CS_GLASS_GOLD Ps_Rgba(0xFF, 0xD0, 0x50, 0x80)

/* Text placed in window units, drawn with BT3's own font queue. */
static f32 Cs_PageX(f32 x) {
    return (x - Ps_X(0.0f)) * 512.0f / (Ps_X(512.0f) - Ps_X(0.0f));
}
static f32 Cs_PageY(f32 y) {
    return (y - Ps_Y(0.0f)) * 448.0f / (Ps_Y(448.0f) - Ps_Y(0.0f));
}

/* Font_PrintAsciiAt uses the game's original glyph sheet. Its input is ASCII, so fold common UTF-8
   Latin accents to their base letters rather than passing multibyte sequences as separate glyphs. */
static void Cs_FontAscii(char *out, s32 cap, const char *in) {
    s32 n = 0;
    while (*in != 0 && n < cap - 1) {
        const unsigned char *p = (const unsigned char *)in;
        if (p[0] < 0x80) {
            out[n++] = (char)p[0];
            in++;
        } else if (p[0] == 0xC3 && p[1] != 0) {
            unsigned c = p[1];
            char mapped = '?';
            if (c >= 0x80 && c <= 0xBF) {
                /* Latin-1 code points U+00C0..U+00FF in UTF-8 C3 xx. */
                static const char kMap[64] = {
                    'A','A','A','A','A','A','A','C','E','E','E','E','I','I','I','I',
                    'D','N','O','O','O','O','O','x','O','U','U','U','U','Y','P','s',
                    'a','a','a','a','a','a','a','c','e','e','e','e','i','i','i','i',
                    'd','n','o','o','o','o','o','/','o','u','u','u','u','y','p','y'
                };
                mapped = kMap[c - 0x80];
            }
            out[n++] = mapped;
            in += 2;
        } else if (p[0] == 0xC2 && p[1] != 0) {
            out[n++] = p[1] == 0xA1 ? '!' : p[1] == 0xBF ? '?' : '?';
            in += 2;
        } else {
            out[n++] = '?';
            in++;
            while (((unsigned char)*in & 0xC0) == 0x80) in++;
        }
    }
    out[n] = 0;
}

static void Cs_FontText(f32 x, f32 y, char *s, f32 scale, f32 width, s32 align, u32 color) {
    extern void Font_PrintAsciiAt(s32 x, s32 y, char *str);
    extern s32 Font_GetWidthAscii(char *str);
    extern FontStyle gFontStyle;
    FontStyle saved = gFontStyle;
    char ascii[256];
    f32 px = Cs_PageX(x + sShift);
    f32 py = Cs_PageY(y);
    f32 textWidth;

    Cs_FontAscii(ascii, sizeof(ascii), s);
    if (ascii[0] == 0) return;

    /* Character names and form labels can be wider than the two-player side columns.
       Measure at the font's native scale, then shrink only as much as needed to keep
       the complete line inside its assigned column instead of clipping its right edge. */
    gFontStyle.scaleX = 1.0f;
    gFontStyle.scaleY = 1.0f;
    gFontStyle.scale = 1.0f;
    textWidth = (f32)Font_GetWidthAscii(ascii);
    if (width > 8.0f && textWidth * scale > width - 8.0f) {
        scale *= (width - 8.0f) / (textWidth * scale);
    }

    gFontStyle.scaleX = 1.0f;
    gFontStyle.scaleY = 1.0f;
    gFontStyle.scale = scale;
    gFontStyle.align = (u32)align;
    gFontStyle.color = Cs_A(color);
    gFontStyle.shadowMode = FONT_SHADOW_DROP;
    gFontStyle.shadowColor = Cs_A(Ps_Rgba(0x06, 0x12, 0x38, 0x80));
    gFontStyle.shadowDx = 1;
    gFontStyle.shadowDy = 1;
    if (width > 0.0f) {
        f32 half = width * 0.5f;
        f32 left = align == 1 ? x - half : align == 2 ? x - width : x;
        f32 right = align == 1 ? x + half : align == 2 ? x : x + width;
        gFontStyle.clipX0 = (u16)Cs_PageX(left + sShift);
        gFontStyle.clipX1 = (u16)Cs_PageX(right + sShift);
    }
    Font_PrintAsciiAt((s32)px, (s32)py, ascii);
    gFontStyle = saved;
}

static void Cs_Text(f32 x, f32 y, char *s, f32 scale, f32 width, s32 align, u32 top, u32 bottom) {
    (void)bottom; /* BT3's original font is a single-colour glyph sheet, not a generated gradient. */
    Cs_FontText(x, y, s, scale, width, align, top);
}

/* Keep the title hierarchy, using the original game's font and a warm tint instead of generated TTF artwork. */
static void Cs_Title(f32 x, f32 y, char *s, f32 scale, f32 width, s32 align) {
    Cs_FontText(x, y, s, scale, width, align, Ps_Rgba(0xFF, 0xE8, 0xA0, 0x80));
}

/* A texture of the game's, or a part of it: u, v in texels; the sprite in window units. */
static void Cs_Tex(MTexRes *res, f32 x0, f32 y0, f32 x1, f32 y1, s32 u0, s32 v0, s32 u1, s32 v1, s32 grey, s32 alpha) {
    CsSprite list[2];

    if (res == NULL || res->tex == NULL) {
        return;
    }
    list[0].flags = LOAD_SPR_DRAW;
    list[0].x0 = (s32)(x0 + sShift);
    list[0].y0 = (s32)y0;
    list[0].x1 = (s32)(x1 + sShift);
    list[0].y1 = (s32)y1;
    list[0].u0 = u0;
    list[0].v0 = v0;
    list[0].u1 = u1;
    list[0].v1 = v1;
    list[0].tex = 0;
    list[0].r = grey;
    list[0].g = grey;
    list[0].b = grey;
    list[0].a = alpha;
    list[1].flags = LOAD_SPR_END;
    list[1].a = 0;
    Sprite_DrawList(res, 0, 0, list);
}

/* A roster chip: the disc's chips hold their picture in 48 x 41 of their 64 x 64 (x 8..55, y 11..51). */
static void Cs_ChipAlpha(s32 id, f32 x0, f32 y0, f32 x1, f32 y1, s32 grey, s32 alpha) {
    Cs_Tex((MTexRes *)MPACK_AT(sV.chipPack, id + 1), x0, y0, x1, y1, 8, 11, 56, 52, grey, alpha);
}

static void Cs_Chip(s32 id, f32 x0, f32 y0, f32 x1, f32 y1, s32 grey) {
    Cs_ChipAlpha(id, x0, y0, x1, y1, grey, 0x80);
}

/* ---- the parts of the screen ---- */

/* reds: 0 all blue, 1 all red, 2 the rival's half red */
/* Once: the sines the round things take, kept apart from the game's state. */
enum { CS_SIDES = 32 };
static PORT_HOST f32 sRoundC[CS_SIDES + 1], sRoundS[CS_SIDES + 1];
static PORT_HOST s32 sRoundReady;

static void Cs_RoundInit(void) {
    s32 i;

    if (sRoundReady) {
        return;
    }
    sRoundReady = 1;
    for (i = 0; i <= CS_SIDES; i++) {
        f32 a = (f32)i * (6.2831853f / CS_SIDES);

        sRoundC[i] = cosf(a);
        sRoundS[i] = sinf(a);
    }
}

static void Cs_Ellipse(f32 cx, f32 cy, f32 rx, f32 ry, u32 mid, u32 edge);

static void Cs_Backdrop(f32 cx, s32 reds) {
    (void)reds;

    /* Neutral charcoal backdrop; player colors are reserved for the selection cursors. */
    Cs_Rect(0.0f, 0.0f, 512.0f, 448.0f,
            Ps_Rgba(0x18, 0x1B, 0x23, 0x80),
            Ps_Rgba(0x05, 0x07, 0x0B, 0x80));
    Cs_Ellipse(cx, 215.0f, 168.0f, 190.0f,
               Cs_A(Ps_Rgba(0xA8, 0xB4, 0xCC, 0x12)),
               Cs_A(Ps_Rgba(0xA8, 0xB4, 0xCC, 0x00)));
    Cs_Rect(0.0f, 340.0f, 512.0f, 448.0f,
            Ps_Rgba(0x04, 0x08, 0x20, 0x00),
            Ps_Rgba(0x04, 0x08, 0x20, 0x38));
}

/* A filled ellipse, the colour going from its middle to its edge. */
static void Cs_Ellipse(f32 cx, f32 cy, f32 rx, f32 ry, u32 mid, u32 edge) {
    s32 i;

    for (i = 0; i < CS_SIDES; i++) {
        Ps_ScreenQuad(cx, cy, cx, cy, cx + sRoundC[i] * rx, cy + sRoundS[i] * ry, cx + sRoundC[i + 1] * rx, cy + sRoundS[i + 1] * ry, mid, mid, edge, edge);
    }
}

/* The round pedestal: its side, its top, a gold rim, marks that turn with the fighter, and a soft shadow. */
static void Cs_Pedestal(s32 side) {
    (void)side; /* The minimal preview does not add stage-dependent pedestal effects. */
}

static void Cs_Portrait(f32 middle, f32 height) {
    MTexRes *res = sV.face;
    u64 tex0;
    s32 w;
    s32 h;
    f32 across;

    if (!sV.faceReady || res == NULL || res->tex == NULL) {
        return;
    }
    tex0 = *(u64 *)(res->tex + 0x30); /* the entry's GS TEX0: its size */
    w = 1 << (s32)((tex0 >> 26) & 0xF);
    h = 1 << (s32)((tex0 >> 30) & 0xF);
    across = Cs_UnitsAcross(height) * (f32)w / (f32)h;
    Cs_Tex(res, middle - across * 0.5f, 34.0f, middle + across * 0.5f, 34.0f + height, 0, 0, w, h, 0x80, (s32)(sV.faceAlpha * 128.0f));
}

static void Cs_GridLegacy(void) {
    s32 custom = sV.showCustom;
    CsCell *cells = custom ? sV.custom : sV.cells;
    s32 count = custom ? sV.customCount : sV.cellCount;
    s32 rows = DragonLRRosterGrid_RowCount(count, MCHR_COLS);
    s32 col = custom ? sV.customCol : sV.col;
    s32 row = custom ? sV.customRow : sV.row;
    f32 cellW = Cs_UnitsAcross(CS_CELL_H) * 48.0f / 41.0f;
    f32 gapW = Cs_UnitsAcross(CS_GAP);
    f32 panelR = CS_GRID_X + (cellW + gapW) * MCHR_COLS + gapW;
    u32 pulse;
    s32 r;
    s32 c;

    DragonLRRosterGrid_KeepVisible(&sTopRowOf[sNow], row, rows, CS_VIS_ROWS);
    for (r = 0; r < CS_VIS_ROWS; r++) {
        for (c = 0; c < MCHR_COLS; c++) {
            s32 at = DragonLRRosterGrid_CellIndex(r + sTopRowOf[sNow], c, MCHR_COLS);
            f32 x0 = CS_GRID_X + gapW + c * (cellW + gapW);
            f32 y0 = CS_GRID_Y + r * (CS_CELL_H + CS_GAP);

            if (at >= count || cells[at].id == MCHR_EMPTY) {
                continue;
            }
            Cs_Chip(cells[at].id, x0, y0, x0 + cellW, y0 + CS_CELL_H, 0x80);
            Cs_Frame(x0, y0, x0 + cellW, y0 + CS_CELL_H, 1.25f,
                      Ps_Rgba(0xB8, 0x96, 0x52, 0x78));
        }
    }
        /* the cursor over the chips, and how far down the list is */
    if (DragonLRRosterGrid_RowVisible(row, sTopRowOf[sNow], CS_VIS_ROWS)) {
        f32 x0 = CS_GRID_X + gapW + col * (cellW + gapW);
        f32 y0 = CS_GRID_Y + (row - sTopRowOf[sNow]) * (CS_CELL_H + CS_GAP);
        s32 glow = 0x50 + ((sTick & 31) < 16 ? (sTick & 31) : 31 - (sTick & 31)) * 3;

        pulse = Ps_Rgba(0xFF, 0xD8, 0x30, 0x80);
        Cs_Rect(x0, y0, x0 + cellW, y0 + CS_CELL_H, Ps_Rgba(0xFF, 0xE8, 0x80, glow / 4), Ps_Rgba(0xFF, 0xE8, 0x80, 0));
        Cs_Frame(x0 - 1.0f, y0 - 1.0f, x0 + cellW + 1.0f, y0 + CS_CELL_H + 1.0f, 3.0f, pulse);
    }
    if (sSplit && sV.done) {
        f32 tall = (CS_CELL_H + CS_GAP) * CS_VIS_ROWS;

        Cs_Rect(CS_GRID_X - gapW, CS_GRID_Y - CS_GAP, panelR, CS_GRID_Y + tall + CS_GAP, Ps_Rgba(0x02, 0x08, 0x20, 0x58), Ps_Rgba(0x02, 0x08, 0x20, 0x58));
        Cs_Title((CS_GRID_X + panelR) * 0.5f, CS_GRID_Y + tall * 0.5f - 24.0f, (char *)Cs_Words(W_READY), 1.2f, panelR - CS_GRID_X, 1);
    }
    if (rows > CS_VIS_ROWS) {
        f32 top = CS_GRID_Y;
        f32 tall = (CS_CELL_H + CS_GAP) * CS_VIS_ROWS;
        f32 x = panelR + gapW;
        f32 w = Cs_UnitsAcross(4.0f);

        Cs_Rect(x, top, x + w, top + tall, Ps_Rgba(0, 0, 0, 0x30), Ps_Rgba(0, 0, 0, 0x30));
        Cs_Rect(x, top + tall * sTopRowOf[sNow] / rows, x + w, top + tall * (sTopRowOf[sNow] + CS_VIS_ROWS) / rows,
                Ps_Rgba(0xFF, 0xFF, 0xFF, 0x70), Ps_Rgba(0xFF, 0xFF, 0xFF, 0x70));
    }
}

/* Draw the shared roster once for both players. */
static void Cs_GridSharedTiles(void) {
    CsCell *cells = sViews[0].showCustom ? sViews[0].custom : sViews[0].cells;
    s32 count = sViews[0].showCustom ? sViews[0].customCount : sViews[0].cellCount;
    s32 rows = DragonLRRosterGrid_RowCount(count, MCHR_COLS);
    s32 followRow = sViews[sLastMovedPlayer].showCustom
        ? sViews[sLastMovedPlayer].customRow : sViews[sLastMovedPlayer].row;
    f32 cellW = Cs_UnitsAcross(CS_CELL_H) * 48.0f / 41.0f;
    f32 gapW = Cs_UnitsAcross(CS_GAP);
    f32 panelR = CS_GRID_X + (cellW + gapW) * MCHR_COLS + gapW;
    f32 tall = (CS_CELL_H + CS_GAP) * CS_SHARED_VIS_ROWS;
    s32 r;
    s32 c;

    DragonLRRosterGrid_KeepVisible(&sTopRowOf[0], followRow, rows, CS_SHARED_VIS_ROWS);

    for (r = 0; r < CS_SHARED_VIS_ROWS; r++) {
        for (c = 0; c < MCHR_COLS; c++) {
            s32 at = DragonLRRosterGrid_CellIndex(r + sTopRowOf[0], c, MCHR_COLS);
            f32 x0 = CS_GRID_X + gapW + c * (cellW + gapW);
            f32 y0 = CS_GRID_Y + r * (CS_CELL_H + CS_GAP);

            if (at >= count || cells[at].id == MCHR_EMPTY) {
                continue;
            }
            Cs_Chip(cells[at].id, x0, y0, x0 + cellW, y0 + CS_CELL_H, 0x80);
            Cs_Frame(x0, y0, x0 + cellW, y0 + CS_CELL_H, 1.25f,
                      Ps_Rgba(0xB8, 0x96, 0x52, 0x78));
        }
    }

    if (rows > CS_SHARED_VIS_ROWS) {
        f32 x = panelR + gapW;
        f32 w = Cs_UnitsAcross(3.0f);

        Cs_Rect(x, CS_GRID_Y, x + w, CS_GRID_Y + tall,
                Ps_Rgba(0, 0, 0, 0x30), Ps_Rgba(0, 0, 0, 0x30));
        Cs_Rect(x, CS_GRID_Y + tall * (f32)sTopRowOf[0] / (f32)rows,
                x + w, CS_GRID_Y + tall * (f32)(sTopRowOf[0] + CS_SHARED_VIS_ROWS) / (f32)rows,
                Ps_Rgba(0xFF, 0xFF, 0xFF, 0x70), Ps_Rgba(0xFF, 0xFF, 0xFF, 0x70));
    }
}

/* Each player keeps an independent cursor over the shared roster. */
static void Cs_GridSharedCursor(s32 side) {
    CsView *view = &sViews[side];
    s32 col = view->showCustom ? view->customCol : view->col;
    s32 row = view->showCustom ? view->customRow : view->row;
    f32 cellW = Cs_UnitsAcross(CS_CELL_H) * 48.0f / 41.0f;
    f32 gapW = Cs_UnitsAcross(CS_GAP);

    if (row >= sTopRowOf[0] && row < sTopRowOf[0] + CS_SHARED_VIS_ROWS) {
        f32 x0 = CS_GRID_X + gapW + col * (cellW + gapW);
        f32 y0 = CS_GRID_Y + (row - sTopRowOf[0]) * (CS_CELL_H + CS_GAP);
        s32 glow = 0x50 + ((sTick & 31) < 16 ? (sTick & 31) : 31 - (sTick & 31)) * 3;
        u32 cursor = side == 0
            ? Ps_Rgba(0x70, 0xD8, 0xFF, 0x90)
            : Ps_Rgba(0xF0, 0x38, 0x38, 0x90);
        u32 fill = side == 0
            ? Ps_Rgba(0x70, 0xD8, 0xFF, glow / 4)
            : Ps_Rgba(0xF0, 0x38, 0x38, glow / 4);

        Cs_Rect(x0, y0, x0 + cellW, y0 + CS_CELL_H,
                fill, Ps_Rgba(0xFF, 0xFF, 0xFF, 0));
        Cs_Frame(x0 - 1.0f, y0 - 1.0f, x0 + cellW + 1.0f,
                 y0 + CS_CELL_H + 1.0f, 2.0f, cursor);
    }
}


static f32 Cs_Heading(f32 x0, f32 x1, f32 y, s32 word) {
    Cs_Plate(x0, y, x1, y + 19.0f, sRed ? Ps_Rgba(0x70, 0x10, 0x14, 0x78) : Ps_Rgba(0x0C, 0x2C, 0x70, 0x78),
             sRed ? Ps_Rgba(0x4C, 0x08, 0x0C, 0x60) : Ps_Rgba(0x06, 0x1C, 0x4C, 0x60));
    Cs_Rect(x0, y, x0 + Cs_UnitsAcross(3.0f), y + 19.0f, Ps_Rgba(0xFF, 0xC8, 0x40, 0x80), Ps_Rgba(0xE0, 0x80, 0x10, 0x80));
    Cs_Text(x0 + Cs_UnitsAcross(8.0f), y - 3.0f, (char *)Cs_Words(word), 0.58f, x1 - x0 - 10.0f, 0,
            Ps_Rgba(0xFF, 0xEC, 0xA8, 0x80), Ps_Rgba(0xFF, 0xC0, 0x50, 0x80));
    return y + 23.0f;
}

/* The list of forms has two rows only where it has the room for them: six or seven on the screen of one. */
s32 PortCharSel_FormRowSize(s32 count, s32 split, s32 team) {
    return !split && !team && count >= 6 ? (count + 1) / 2 : count;
}

s32 PortCharSel_FormOtherRow(s32 count, s32 form, s32 split, s32 team) {
    s32 size = PortCharSel_FormRowSize(count, split, team);
    s32 other;

    if (size >= count || form < 0 || form >= count) {
        return -1;
    }
    other = form < size ? form + size : form - size;
    return other < count ? other : count - 1;
}

/* The height of the chips, for that many in a row, so that they fit in the room there is.
   unit: how many units across a chip is for each unit of its height; gapW: the gap across, gapH: down. */
#define CS_FORM_TALL 36.0f
static f32 Cs_FormFit(s32 n, s32 perRow, f32 width, f32 room, f32 unit, f32 gapW, f32 gapH) {
    s32 rows = (n + perRow - 1) / perRow;
    f32 byWidth = (width - gapW * (f32)(perRow - 1)) / (f32)perRow / unit;
    f32 byRoom = (room - gapH * (f32)(rows - 1)) / (f32)rows;
    f32 tall = byWidth < byRoom ? byWidth : byRoom;

    return tall < CS_FORM_TALL ? tall : CS_FORM_TALL;
}

/* One row of a list, or a cell of a row. */
static void Cs_Choice(f32 a, f32 b, f32 y, f32 tall, char *text, s32 lit, s32 active, f32 scale) {
    Cs_Plate(a, y, b, y + tall, lit ? Ps_Rgba(0xFF, 0xD0, 0x40, 0x80) : sRed ? Ps_Rgba(0xA4, 0x18, 0x1C, 0x70) : Ps_Rgba(0x16, 0x4C, 0xA4, 0x70),
             lit ? Ps_Rgba(0xE0, 0x80, 0x10, 0x80) : sRed ? Ps_Rgba(0x68, 0x0C, 0x10, 0x70) : Ps_Rgba(0x08, 0x28, 0x68, 0x70));
    if (lit && active) {
        s32 glow = (sTick & 31) < 16 ? (sTick & 31) : 31 - (sTick & 31);

        Cs_Rect(a, y, b, y + 2.0f, Ps_Rgba(255, 255, 255, 0x50 + glow * 3), Ps_Rgba(255, 255, 255, 0x50 + glow * 3));
        Cs_Rect(a, y + tall - 2.0f, b, y + tall, Ps_Rgba(255, 255, 255, 0x50 + glow * 3), Ps_Rgba(255, 255, 255, 0x50 + glow * 3));
    }
    Cs_Text((a + b) * 0.5f, y + tall * 0.5f - PS_CELL_UNITS * scale * 0.5f, text, scale, b - a - 6.0f, 1,
            Ps_Rgba(255, 255, 255, 0x80), lit ? Ps_Rgba(0xFF, 0xF4, 0xD0, 0x80) : Ps_Rgba(0xC8, 0xDC, 0xFF, 0x80));
}

static void Cs_Details(f32 x0, f32 x1, f32 y, f32 tabY) {
    s32 chara = sV.chara;
    s32 stack = sSplit || sNarrow; /* the details under the roster */
    f32 tx = stack && sNow == 0 ? x0 : x1; /* the words at the outer side of a half */
    s32 al = stack && sNow == 0 ? 0 : 2;
    f32 small = stack ? 0.8f : 1.0f;
    f32 formAnchorY = stack ? 8.0f : y;
    char name[128];
    char form[128];
    char line[64];
    s32 who;
    s32 want = sV.tabWant || sV.done;

    /* the panel of who it is; then the one of what follows, as far down as it goes (the same sums as below) */
    {
        f32 pad = Cs_UnitsAcross(4.0f);
        f32 nameEnd = y + (17.0f + 35.0f + 20.0f) * small;
        f32 end = nameEnd + 6.0f + 21.0f * small;
        s32 at = sV.col + sV.row * MCHR_COLS;

        if (sV.isTeam) {
            end += 23.0f + 34.0f + 6.0f + (sV.dpMax > 0 ? 18.0f : 0.0f) + 22.0f;
        }
        /* (stretches as the list of forms opens, and back) */
        if (sFormOf[sNow] > 0.0f && !sV.showCustom && sV.col >= 0 && sV.row >= 0 && at < sV.cellCount) {
            CsCell *cell = &sV.cells[at];

            if (cell->formCount > 0 && cell->id != MCHR_RANDOM && cell->id != MCHR_LOCKED && cell->id != MCHR_EMPTY) {
                s32 n = cell->formCount < 7 ? cell->formCount : 7;
                s32 per = PortCharSel_FormRowSize(n, sSplit, sV.isTeam);
                f32 topY = end + 23.0f;
                f32 chip = Cs_FormFit(n, per, x1 - x0, (stack ? 444.0f : 253.0f) - topY, sAcrossPerDown * 48.0f / 41.0f, Cs_UnitsAcross(3.0f), 3.0f);
                s32 rows = (n + per - 1) / per;
                f32 open = topY + (f32)rows * chip + (f32)(rows - 1) * 3.0f + 6.0f;
                f32 t = sFormOf[sNow];

                end += (open - end) * t * t * (3.0f - 2.0f * t);
            }
        }
    }
    /* The player/CPU label is intentionally omitted. The character name is shown
       above the roster, centered in that player's screen half. */
    name[0] = form[0] = 0;
    if (chara == MCHR_RANDOM) {
        Ps_Copy(name, Cs_Words(W_RANDOM), sizeof(name));
    } else if (chara == MCHR_LOCKED) {
        Ps_Copy(name, Cs_Words(W_LOCKED), sizeof(name));
    } else if (chara == MCHR_CUSTOM) {
        Ps_Copy(name, Cs_Words(W_SAVED), sizeof(name));
    } else if (chara >= 0 && chara < MCHR_RANDOM) {
        Cs_Line(name, sizeof(name), (u32 *)sV.nameText, chara);
        Cs_Line(form, sizeof(form), (u32 *)sV.formText, chara);
    }
    {
        f32 nameX = stack ? (sSplit ? (sNow == 0 ? 128.0f : 384.0f) : 256.0f) : (x0 + x1) * 0.5f;
        f32 nameY = formAnchorY;
        f32 nameWidth = stack ? (sSplit ? 220.0f : 300.0f) : (x1 - x0);

        /* Keep the character, form and individual DP cost in one centered, readable text group. */
        Cs_Title(nameX, nameY, name, 1.2f, nameWidth, 1);
        if (form[0] != 0) {
            Cs_Text(nameX, nameY + 11.0f, form, 0.72f, nameWidth, 1,
                    Ps_Rgba(0xFF, 0xEC, 0xA8, 0x80), Ps_Rgba(0xFF, 0xC0, 0x50, 0x80));
        }
        if (chara >= 0 && chara < MCHR_RANDOM) {
            snprintf(line, sizeof(line), "%s: %d DP", Cs_Words(W_COST), (int)ChrTbl_GetCost(chara));
            Cs_Text(nameX, nameY + 20.0f, line, 0.68f, nameWidth, 1,
                    Ps_Rgba(255, 255, 255, 0x80), Ps_Rgba(0xD8, 0xE8, 0xFF, 0x80));
        }
    }
    /* Preserve the existing vertical space reserved for the team and forms sections below. */
    y += 35.0f * small;
    y += 20.0f * small + 6.0f;
    y += 21.0f * small;

    /* a team's fighters, the one being chosen lit */
    if (sV.isTeam) {
        f32 tall = 34.0f;
        f32 w = Cs_UnitsAcross(tall) * 48.0f / 41.0f;
        s32 i;

        /* The team heading is omitted; keep its vertical allocation for the existing layout. */
        y += 23.0f;
                for (i = 0; i < CS_TEAM_MAX; i++) {
            f32 a = x0 + i * (w + Cs_UnitsAcross(3.0f));

            Cs_Rect(a, y, a + w, y + tall, Ps_Rgba(0x06, 0x1C, 0x4C, 0x60), Ps_Rgba(0x06, 0x1C, 0x4C, 0x40));
            if (sV.teamChara[i] >= 0 && sV.teamChara[i] < MCHR_RANDOM) {
                Cs_Chip(sV.teamChara[i], a, y, a + w, y + tall, 0x80);
            }
            if (i == sV.cur) {
                Cs_Frame(a - 1.0f, y - 1.0f, a + w + 1.0f, y + tall + 1.0f, 2.0f,
                         sV.teamActive ? Ps_Rgba(0xFF, 0xFF, 0xFF, 0x80) : Ps_Rgba(0xFF, 0xD8, 0x30, 0x80));
            }
        }
                y += tall + 6.0f;
        /* the game's own End plate (cursor past the last slot): X there closes the team */
        {
            f32 b = x0 + CS_TEAM_MAX * w + (CS_TEAM_MAX - 1) * Cs_UnitsAcross(3.0f);

            Cs_Choice(x0, b < x1 ? b : x1, y, 18.0f, (char *)Cs_Words(W_END), sV.cur >= CS_TEAM_MAX, sV.teamActive, 0.5f);
            y += 22.0f;
        }
        if (sV.dpMax > 0) {
            snprintf(line, sizeof(line), "%s: %d / %d DP", Cs_Words(W_COST), (int)sV.cost, (int)sV.dpMax);
            Cs_Text(tx, y - 2.0f, line, 0.56f, x1 - x0, al, Ps_Rgba(0xFF, 0xEC, 0xA8, 0x80), Ps_Rgba(0xFF, 0xC0, 0x50, 0x80));
            y += 18.0f;
        }
    }

    /* The forms of the cell under the cursor: only once it is chosen (the game's own step, with its sound), opening
       from the first chip. Their room is kept while closed, so nothing below moves as they open. */
    {
        CsCell *cell = NULL;
        s32 at = sV.col + sV.row * MCHR_COLS;
        s32 open;

        if (!sV.showCustom && sV.col >= 0 && sV.row >= 0 && at < sV.cellCount) {
            cell = &sV.cells[at];
            if (cell->formCount <= 0 || cell->id == MCHR_RANDOM || cell->id == MCHR_LOCKED || cell->id == MCHR_EMPTY) {
                cell = NULL;
            }
        }
        /* (two teams on one screen have no room for it but in its own step) */
        open = cell != NULL && (sV.formActive || (!(stack && sV.isTeam) && (sV.tabWant || sV.done)));
        if (cell == NULL || (!open && at != sFormCell[sNow])) {
            sFormOf[sNow] = 0.0f; /* the list closing is not to show another fighter's forms */
        }
        sFormCell[sNow] = at;
        sFormOf[sNow] += open ? 0.16f : -0.25f;
        if (sFormOf[sNow] < 0.0f) {
            sFormOf[sNow] = 0.0f;
        } else if (sFormOf[sNow] > 1.0f) {
            sFormOf[sNow] = 1.0f;
        }
        if (cell != NULL && !(stack && sV.isTeam && !open && sFormOf[sNow] <= 0.0f)) {
            s32 n = cell->formCount < 7 ? cell->formCount : 7;
            f32 gapW = Cs_UnitsAcross(3.0f);
            f32 t = sFormOf[sNow];
            s32 perRow;
            s32 rows;
            s32 i;
            f32 tall;
            f32 w;
            f32 fitTop = y + 23.0f;
            f32 top;
            s32 moveUnderCost = !sNarrow || (sSplit && !sViews[0].showCustom && !sViews[1].showCustom);

            /* Size the thumbnails from their original available area, then place them below
               the individual DP line in the free side columns. The shared split roster leaves
               those columns clear; narrow single-player layouts keep the lower position. */
            perRow = PortCharSel_FormRowSize(n, sSplit, sV.isTeam);
            tall = Cs_FormFit(n, perRow, x1 - x0, (stack ? 444.0f : 253.0f) - fitTop, Cs_UnitsAcross(1.0f) * 48.0f / 41.0f, gapW, 3.0f);
            w = Cs_UnitsAcross(tall) * 48.0f / 41.0f;
            top = moveUnderCost ? formAnchorY + 34.0f : fitTop;
            rows = (n + perRow - 1) / perRow;
            if (t > 0.0f) {
                sAlpha = t * t * (3.0f - 2.0f * t);
                /* No FORMS heading or enclosing forms panel; keep only the selected-chip outline. */
                                for (i = 0; i < n; i++) {
                    /* one after the other */
                    f32 p = (t * (f32)(n + 2) - (f32)i) * 0.5f;
                    f32 a;
                    f32 b = top + (f32)(i / perRow) * (tall + 3.0f);

                    if (p <= 0.0f) {
                        continue;
                    }
                    p = p > 1.0f ? 1.0f : p * p * (3.0f - 2.0f * p);
                    a = x0 + (f32)(i % perRow) * (w + gapW) * p;
                    Cs_ChipAlpha(cell->form[i], a, b, a + w, b + tall, cell->form[i] == chara ? 0x80 : 0x50, (s32)(128.0f * p));
                    if (cell->form[i] == chara) {
                        sAlpha = p;
                        Cs_Frame(a - 1.0f, b - 1.0f, a + w + 1.0f, b + tall + 1.0f, 2.0f,
                                 sV.formActive ? Ps_Rgba(0xFF, 0xFF, 0xFF, 0x80) : Ps_Rgba(0xFF, 0xD8, 0x30, 0x80));
                        sAlpha = t * t * (3.0f - 2.0f * t);
                    }
                }
                                sAlpha = 1.0f;
            }
            y = top + (f32)rows * tall + (f32)(rows - 1) * 3.0f + 8.0f;
        }
    }

    /* Costume and personalization panels are separate steps. The Potara data window replaces
       the three personalization choices immediately when X opens it. */
    sTabOf[sNow] += ((want ? 1.0f : 0.0f) - sTabOf[sNow]) * 0.2f;
    if (sV.colorActive && sTabOf[sNow] > 0.01f) {
        f32 t = sTabOf[sNow];
        f32 e = t * t * (3.0f - 2.0f * t);
        s32 i;

        if (tabY > 0.0f) {
            y = tabY;
        }
        sShift = (1.0f - e) * (x1 - x0 + 14.0f) * (stack && sNow == 0 ? -1.0f : 1.0f);
        sAlpha = e;

        {
            char digit[2];

            /* Keep the indicators outside the shared roster: almost 100 screen units away from its edge. */
            f32 cx = sNow == 0 ? 30.0f : 482.0f;
            f32 cy = 341.0f;

            /* Keep the four directional marks on the diamond's four points. The arrow artwork's
               aspect ratio is preserved and all four fade in with the diamond. */
            {
                f32 arrowH = 33.0f;
                f32 arrowW = arrowH * Ps_PicW(TBO_ROSTER_ARROW) / Ps_PicH(TBO_ROSTER_ARROW) * 0.857f;
                f32 arrowR = 48.0f;
                f32 ax = cx;
                f32 ay = cy;
                s32 alpha = (s32)(0x80 * e);

                Ps_Sprite(TBO_ROSTER_COLOR, cx - 29.0f, cy - 29.0f,
                          cx + 29.0f, cy + 29.0f,
                          0.0f, 0.0f, 1.0f, 1.0f, PS_PLAIN, alpha);
                Ps_SpriteRotated(TBO_ROSTER_ARROW, ax - arrowR, ay, arrowW, arrowH,
                                 3.1415927f, PS_PLAIN, alpha);
                Ps_SpriteRotated(TBO_ROSTER_ARROW, ax, ay - arrowR, arrowW, arrowH,
                                 -1.5707963f, PS_PLAIN, alpha);
                Ps_SpriteRotated(TBO_ROSTER_ARROW, ax + arrowR, ay, arrowW, arrowH,
                                 0.0f, PS_PLAIN, alpha);
                Ps_SpriteRotated(TBO_ROSTER_ARROW, ax, ay + arrowR, arrowW, arrowH,
                                 1.5707963f, PS_PLAIN, alpha);
            }
            digit[0] = (char)('1' + sV.color);
            digit[1] = 0;
            Cs_Text(cx, cy - 9.0f, digit, 0.95f, 40.0f, 1,
                    Ps_Rgba(255, 255, 255, 0x80), Ps_Rgba(0xC8, 0xDC, 0xFF, 0x80));

            /* The damaged-costume option remains directly below the diamond; active artwork follows the input state. */
            {
                f32 damagedW = 130.0f;
                f32 x0 = cx - damagedW * 0.5f;
                f32 x1 = cx + damagedW * 0.5f;
                Ps_Sprite(sV.damaged ? TBO_ROSTER_DAMAGED_ACTIVE : TBO_ROSTER_DAMAGED,
                          x0, cy + 38.0f, x1, cy + 62.6f,
                          0.0f, 0.0f, 1.0f, 1.0f, PS_PLAIN, (s32)(0x80 * e));
            }
        }
        sShift = 0.0f;
        sAlpha = 1.0f;
    }
    if (sV.plateActive && sTabOf[sNow] > 0.01f) {
        f32 t = sTabOf[sNow];
        f32 e = t * t * (3.0f - 2.0f * t);
        /* The three narrow choices stay at the outer top corners, leaving the roster and costume
           selector visible in the middle. Each player's list belongs to that player's half. */
        f32 panelX = sNow == 0 ? 4.0f : 346.0f;
        f32 panelW = 162.0f;
        f32 panelY = 14.5f;
        f32 rowH = 16.0f;
        f32 rowStep = 21.5f;
        f32 arrowH = 14.0f;
        f32 arrowW = arrowH * Ps_PicW(TBO_ROSTER_CUSTOM_ARROW) / Ps_PicH(TBO_ROSTER_CUSTOM_ARROW);
        s32 i;

        /* Slide in from the outside edge without shifting the costume selector underneath. */
        sShift = (1.0f - e) * (panelW + 14.0f) * (sNow == 0 ? -1.0f : 1.0f);
        sAlpha = e;

        for (i = 0; i < sV.plateCount && i < 3; i++) {
            f32 rowY = panelY + rowStep * (f32)i;
            f32 centerY = rowY + rowH * 0.5f;
            s32 selected = i == sV.plate;

            Ps_Sprite(selected ? TBO_ROSTER_CUSTOM_ACTIVE : TBO_ROSTER_CUSTOM_IDLE,
                      panelX, rowY, panelX + panelW, rowY + rowH,
                      0.0f, 0.0f, 1.0f, 1.0f, PS_PLAIN, (s32)(0x80 * e));
            Cs_Text(panelX + panelW * 0.5f, centerY - 3.0f,
                    (char *)Cs_Words(W_C1 + i), 0.34f, panelW - 12.0f, 1,
                    Ps_Rgba(255, 255, 255, 0x80),
                    selected ? Ps_Rgba(0xFF, 0xE8, 0xA0, 0x80) : Ps_Rgba(0xC8, 0xDC, 0xFF, 0x80));

            if (selected) {
                /* The pointer faces the roster: rightwards on the left, leftwards on the right. */
                f32 arrowX = sNow == 0 ? panelX + panelW + 2.0f + arrowW * 0.5f
                                       : panelX - 2.0f - arrowW * 0.5f;
                Ps_SpriteRotated(TBO_ROSTER_CUSTOM_ARROW, arrowX, centerY,
                                 arrowW, arrowH, sNow == 0 ? 3.1415927f : 0.0f,
                                 PS_PLAIN, (s32)(0x80 * e));
            }
        }
        sShift = 0.0f;
        sAlpha = 1.0f;
    }
}


/* The items of a set, in the screen's own look (the panel's movie still runs behind, not shown: its input is the
   game's). */
static void Cs_Items(s32 side) {
    ItemPanel *p = gItemPanel[side];
    s32 want = (p->flags & ITEMPANEL_SHOWN) && !(p->flags & ITEMPANEL_CLOSING);
    /* Keep the data card entirely in the outer 120-unit columns in split mode.
       Its height follows the 992:800 artwork ratio instead of stretching. */
    f32 panelW = sSplit ? 120.0f : 400.0f;
    f32 panelH = sSplit ? (120.0f * 800.0f / 992.0f) : 322.6f;
    f32 cx = sSplit ? (side ? 452.0f : 60.0f) : 256.0f;
    f32 x0 = cx - panelW * 0.5f;
    f32 x1 = cx + panelW * 0.5f;
    f32 y0 = sSplit ? 14.0f : 62.0f;
    f32 rowTop;
    f32 rowStep;
    f32 textScale = sSplit ? 0.29f : 0.68f;
    f32 e;
    s32 i;
    char line[96];

    sItemOf[side] += ((want ? 1.0f : 0.0f) - sItemOf[side]) * 0.2f;
    if (sItemOf[side] <= 0.01f) {
        return;
    }
    e = sItemOf[side] * sItemOf[side] * (3.0f - 2.0f * sItemOf[side]);
    sAlpha = e;
    sShift = (1.0f - e) * (panelW + 14.0f) * (sSplit && side == 0 ? -1.0f : 1.0f);

    /* The new art owns the panel and all seven Potara rows. The eighth slot is the character type, not Back. */
    Ps_Sprite(TBO_ROSTER_DATA, x0 + sShift, y0, x1 + sShift, y0 + panelH,
              0.0f, 0.0f, 1.0f, 1.0f, PS_PLAIN, (s32)(0x80 * e));

    Cs_Text(cx + sShift, y0 + panelH * 0.105f,
            (char *)Cs_Words(W_NORMAL + (p->set >= 0 && p->set <= 3 ? p->set : 0)),
            sSplit ? 0.35f : 0.68f, panelW * 0.72f, 1,
            Ps_Rgba(0xFF, 0xEC, 0xA8, 0x80), Ps_Rgba(0xFF, 0xC0, 0x50, 0x80));
    snprintf(line, sizeof(line), "%d / %d", (int)p->used, (int)p->limit);
    Cs_Text(x1 - 7.0f + sShift, y0 + panelH * 0.105f, line, sSplit ? 0.28f : 0.56f,
            0.0f, 2, Ps_Rgba(0xFF, 0xEC, 0xA8, 0x80), Ps_Rgba(0xFF, 0xC0, 0x50, 0x80));

    rowTop = y0 + panelH * 0.245f;
    rowStep = panelH * 0.094f;
    for (i = 0; i < 7; i++) {
        s32 id = p->item.id[i];
        s32 lit = p->cursor == i;
        s32 usable = i < p->count;
        f32 rowY = rowTop + (f32)i * rowStep;

        line[0] = 0;
        if (id != 0) {
            Cs_Line(line, sizeof(line), (u32 *)p->text[2], id - 1);
        } else if (usable) {
            Ps_Copy(line, Cs_Words(W_EMPTY), sizeof(line));
        }
        if (lit && usable) {
            f32 markH = 7.0f;
            f32 markW = markH * Ps_PicW(TBO_ROSTER_CUSTOM_ARROW) / Ps_PicH(TBO_ROSTER_CUSTOM_ARROW);
            Ps_SpriteRotated(TBO_ROSTER_CUSTOM_ARROW, x0 + 8.0f + markW * 0.5f + sShift,
                             rowY, markW, markH, 0.0f, PS_PLAIN, (s32)(0x80 * e));
        }
        Cs_Text(x0 + 18.0f + sShift, rowY, line, textScale,
                panelW - 40.0f, 0, Ps_Rgba(255, 255, 255, (s32)(0x80 * e)),
                Ps_Rgba(0xC8, 0xDC, 0xFF, (s32)(0x80 * e)));
        if (id != 0 && usable) {
            s32 cost = p->items[id - 1].slots;
            s32 n;
            for (n = 0; n < cost && n < 7; n++) {
                f32 px = x1 - 15.0f - n * (sSplit ? 4.0f : 8.0f);
                f32 pip = sSplit ? 2.2f : 5.0f;
                Cs_Rect(px + sShift, rowY - pip * 0.5f, px + pip + sShift, rowY + pip * 0.5f,
                        Ps_Rgba(0xFF, 0xE4, 0x90, (s32)(0x80 * e)),
                        Ps_Rgba(0xE0, 0x90, 0x20, (s32)(0x80 * e)));
            }
        }
    }

    /* The separate lower plate in datos.png is reserved for the fighter's type. */
    Cs_Text(cx + sShift, y0 + panelH * 0.925f, (char *)Cs_Words(W_TYPE),
            sSplit ? 0.26f : 0.46f, panelW * 0.72f, 1,
            Ps_Rgba(0xFF, 0xEC, 0xA8, (s32)(0x80 * e)),
            Ps_Rgba(0xC8, 0xDC, 0xFF, (s32)(0x80 * e)));

    sShift = 0.0f;
    sAlpha = 1.0f;
}

/* ---- what menu_c_e.c calls ---- */

/* Right after the screen's Init. allow: this game and this moment take the new screen at all (not a fight's practice
   roster, which runs inside a fight on every peer). */
void PortCharSel_Begin(s32 allow) {
    s32 i;

    sOn = allow && Port_ModernMenusEnabled();
    s3D = sOn;
    sLastMovedPlayer = 0;
    sPreviewReady = 0;
    sTick = 0;
    sSplit = 0;
    sVsCpu = 0;
    sInScene = 0;
    for (i = 0; i < 2; i++) {
        sTopRowOf[i] = 0;
        sLastCursorRow[i] = -1;
        sLastCursorCol[i] = -1;
        sWantChara[i] = sWantCostume[i] = sShownChara[i] = sShownCostume[i] = -1;
        sWantDamaged[i] = sShownDamaged[i] = 0;
        sRest[i] = 0;
        sYawOf[i] = 0.0f;
        sTabOf[i] = 0.0f;
        sItemOf[i] = 0.0f;
        sFormOf[i] = 0.0f;
        sFormCell[i] = -1;
    }
}
s32 PortCharSel_Enabled(void) {
    return sOn;
}
/* Right before the screen's Term (and before the battle is set up). */
void PortCharSel_End(void) {
    sInScene = 0;
    if (sPreviewReady) {
        DragonLRModernRoster_PreviewTerm();
    }
    sPreviewReady = 0;
    s3D = 0;
    sOn = 0;
    sSplit = 0;
    sVsCpu = 0;
}

/* A session was left with the screen up: the game's state goes back to before it (Port_SessionReturn), past the End
   of the screen, and what is here is the machine's, not put back with it. Only that is cleared: the state that
   comes back has its own idea of the 3D view. */
void PortCharSel_Abandon(void) {
    if (sPreviewReady) {
        DragonLRModernRoster_PreviewTerm();
    }
    sPreviewReady = 0;
    s3D = 0;
    sOn = 0;
    sSplit = 0;
    sVsCpu = 0;
    sInScene = 0;
}

/* Non-zero: the screen's Draw shows this one instead of its own (asked with the screen in its stage choice or leaving). */
s32 PortCharSel_Shown(s32 stagePhase) {
    return sOn && !stagePhase;
}

/* The legacy selector can read either stick representation for preview rotation. Preserve navigation's
   already-derived button word, but hide both left-stick vectors only while its update runs. */
void PortCharSel_LegacyLeftStickMute(s32 mute) {
    s32 i;

    if (mute) {
        if (!sOn || sLegacyLeftMuted) return;
        for (i = 0; i < PAD_COUNT; i++) {
            sLegacyRawLeft[i][0] = gPad[i].left[0];
            sLegacyRawLeft[i][1] = gPad[i].left[1];
            sLegacyLeft[i][0] = gPad[i].gameLeft[0];
            sLegacyLeft[i][1] = gPad[i].gameLeft[1];
            gPad[i].left[0] = 0.0f;
            gPad[i].left[1] = 0.0f;
            gPad[i].gameLeft[0] = 0.0f;
            gPad[i].gameLeft[1] = 0.0f;
        }
        sLegacyLeftMuted = 1;
    } else if (sLegacyLeftMuted) {
        for (i = 0; i < PAD_COUNT; i++) {
            gPad[i].left[0] = sLegacyRawLeft[i][0];
            gPad[i].left[1] = sLegacyRawLeft[i][1];
            gPad[i].gameLeft[0] = sLegacyLeft[i][0];
            gPad[i].gameLeft[1] = sLegacyLeft[i][1];
        }
        sLegacyLeftMuted = 0;
    }
}

void PortCharSel_MuteOn(void) {
    Port_MenuModernHideOriginal(1);
}

/* Once a frame, before the screen is drawn: what it shows now, which models are wanted, and the 3D view on or off. */
void PortCharSel_Frame(const CsView *view, s32 split, s32 stagePhase) {
    s32 scene = s3D && (stagePhase || PortCharSel_Shown(stagePhase));
s32 nextSplit = split != 0;
s32 i;

sSplit = nextSplit;
    sVsCpu = view[0].vsCpu;
    sViews[0] = view[0];
    if (sSplit) {
        sViews[1] = view[1];
    }
    /* The shared roster viewport follows whichever player moved most recently. */
    for (i = 0; i < Cs_CursorSides(); i++) {
        s32 row = sViews[i].showCustom ? sViews[i].customRow : sViews[i].row;
        s32 col = sViews[i].showCustom ? sViews[i].customCol : sViews[i].col;

        if (sLastCursorRow[i] >= 0 &&
            (row != sLastCursorRow[i] || col != sLastCursorCol[i])) {
            sLastMovedPlayer = i;
        }
        sLastCursorRow[i] = row;
        sLastCursorCol[i] = col;
    }
    sV = sViews[0];
    sNow = 0;
    sTick++;
    sInScene = scene;
    if (!scene) {
        return;
    }
    if (s3D && !sPreviewReady) {
        sPreviewReady = DragonLRModernRoster_PreviewInit();
        s3D = sPreviewReady;
    }
    if (s3D) {
        DragonLRModernRoster_PreviewSetMode(sSplit);
    }
    for (i = 0; i < (sSplit ? 2 : 1); i++) {
        if (sViews[i].chara != sWantChara[i] || sViews[i].color != sWantCostume[i]) {
            sWantChara[i] = sViews[i].chara;
            sWantCostume[i] = sViews[i].color;
            sRest[i] = 0;
        }
        if (sViews[i].damaged != sWantDamaged[i]) {
            sWantDamaged[i] = sViews[i].damaged;
            sShownDamaged[i] = sViews[i].damaged;
        }
        if (sRest[i] < CS_WAIT) {
            sRest[i]++;
        }
        if (sRest[i] >= CS_WAIT) {
            sShownChara[i] = sWantChara[i];
            /* (the cursor keeps the last fighter's costume: a number this one may not have, whose file is empty) */
            sShownCostume[i] = sWantCostume[i];
            if (sWantChara[i] >= 0 && sWantChara[i] < MCHR_RANDOM) {
                ChrTbl_WrapCostume(sWantChara[i], &sShownCostume[i]);
            } else {
                sShownChara[i] = -1;
            }
        }
        if (s3D) {
            DragonLRModernRoster_PreviewSetCharacter(i, sShownChara[i], sShownCostume[i], sShownDamaged[i]);
        }
    }
}

static f32 Cs_GridWidth(void) {
    return (Cs_UnitsAcross(CS_CELL_H) * 48.0f / 41.0f + Cs_UnitsAcross(CS_GAP)) * MCHR_COLS + Cs_UnitsAcross(CS_GAP);
}

/* The roster's measures: beside the fighter on a wide window; on a narrower one, or in a half, smaller with the details
   under it, and as small as it takes to leave a fighter its room (a chip is 48 across for 41 down). */
static void Cs_Place(s32 side) {
    if ((sSplit && !sViews[0].showCustom && !sViews[1].showCustom) ||
        (!sSplit && sV.isTeam && sV.vsCpu && !sV.showCustom)) {
        /* One central roster with fourteen rows filling the full 448-unit height.
           Portrait width follows its 48:41 image ratio, so enlarging the rows never distorts them. */
        CS_GAP = 1.5f;
        CS_CELL_H = 448.0f / (f32)CS_SHARED_VIS_ROWS - CS_GAP;
        CS_GRID_Y = 0.0f;
        CS_GRID_X = (512.0f - Cs_GridWidth()) * 0.5f;
    } else if (sSplit || sNarrow) {
        f32 room = sSplit ? 150.0f : 235.0f;
        f32 tall = ((room / sAcrossPerDown - 2.0f) / (f32)MCHR_COLS - 2.0f) * 41.0f / 48.0f;

        CS_CELL_H = tall < 31.0f ? tall : 31.0f;
        if (!sSplit && !sV.isTeam && tall > 36.0f) {
            CS_CELL_H = 36.0f;
        } else if (!sSplit && !sV.isTeam && tall > 31.0f) {
            CS_CELL_H = tall;
        }
        CS_GAP = 2.0f;
        CS_GRID_Y = 34.0f;
        CS_GRID_X = sSplit && side != 0 ? 506.0f - Cs_GridWidth() : 6.0f;
    } else {
        CS_CELL_H = 47.0f;
        CS_GAP = 3.0f;
        CS_GRID_Y = 62.0f;
        CS_GRID_X = 10.0f;
    }
}

/* In the screen's Draw's place. */
void PortCharSel_Draw(void) {
    f32 middle[2];
    s32 sides;
    s32 i;

    Port_MenuModernHideOriginal(0);
    Port_MenuModernWhole2D(1);
    Cs_MeasureWindow();
    Cs_RoundInit();
    /* (Always drawn, also on a blank run again: the game's own picture is off, and the list of the last such blank is
       shown. Left out it was a black picture at every rollback. The renderer discards the others.) */
    Ps_PageSet();
    sides = sSplit ? 2 : 1;
    /* each fighter in the middle of the room next to its roster */
    if (sSplit) {
        Cs_Place(0);
        middle[0] = 92.0f;
        middle[1] = 420.0f;
    } else if (sNarrow) {
        Cs_Place(0);
        middle[0] = (CS_GRID_X + Cs_GridWidth() + 512.0f) * 0.5f;
        middle[1] = 0.0f;
    } else {
        Cs_Place(0);
        middle[0] = (CS_GRID_X + Cs_GridWidth() + 502.0f - Cs_UnitsAcross(205.0f)) * 0.5f;
        middle[1] = 0.0f;
    }
    Cs_Backdrop(sSplit ? 256.0f : middle[0], sSplit ? 2 : sViews[0].side == 1 ? 1 : 0);
    if (s3D) {
        for (i = 0; i < sides; i++) {
            s32 pad = (sSplit || Port_NetSession()) ? sViews[i].side : 0;
            f32 turn = gPad[pad].right[0];

            /* The preview yaw is driven only by the right stick's horizontal axis. */
            if (turn > 0.1f || turn < -0.1f) {
                sYawOf[i] += turn * 0.06f;
                /* (the game's rotation holds only from -pi to pi: past that its matrix is no rotation at all, and the
                   fighter came out huge and bent) */
                if (sYawOf[i] > 3.14159265f) {
                    sYawOf[i] -= 6.2831853f;
                } else if (sYawOf[i] < -3.14159265f) {
                    sYawOf[i] += 6.2831853f;
                }
            }
            sRed = sViews[i].side == 1;
            Cs_Pedestal(i);
            sRed = 0;
        }
        if (sPreviewReady) {
            for (i = 0; i < sides; i++) {
                DragonLRModernRoster_PreviewSetCharacter(i, sShownChara[i], sShownCostume[i], sShownDamaged[i]);
                DragonLRModernRoster_PreviewSetPlacement(i, middle[i], sYawOf[i], sSplit ? 1.10f : 1.0f, 0.0f);
            }
            DragonLRModernRoster_PreviewSetMode(sSplit);
            DragonLRModernRoster_PreviewUpdate();
            DragonLRModernRoster_PreviewDraw();
        }
    }
    /* (nothing of the viewer's 3D yet, a fighter with no model of its own, a marker: the portrait stands in) */
    for (i = 0; i < sides; i++) {
        if (!s3D || !DragonLRModernRoster_PreviewVisible(i)) {
            sV = sViews[i];
            Cs_Portrait(middle[i], sSplit ? 230.0f : 330.0f);
        }
    }
    if (!sSplit && !sNarrow) {
        Cs_Title(CS_GRID_X, 18.0f, (char *)Cs_Words(W_CHOOSE), 0.95f, 0.0f, 0);
    }
    if ((sSplit && !sViews[0].showCustom && !sViews[1].showCustom) ||
        (!sSplit && sViews[0].isTeam && sViews[0].vsCpu && !sViews[0].showCustom)) {
        /* One shared grid; draw both selection cursors, including the CPU's. */
        sNow = 0;
        sV = sViews[0];
        sRed = 0;
        Cs_Place(0);
        Cs_GridSharedTiles();
        for (i = 0; i < Cs_CursorSides(); i++) {
            sNow = i;
            sV = sViews[i];
            sRed = 0;
            Cs_GridSharedCursor(i);
            if (sSplit && i == 1) {
                Cs_Details(334.0f, 504.0f, 300.0f, 0.0f);
            } else {
                Cs_Details(8.0f, sSplit ? 178.0f : 132.0f, 300.0f, 0.0f);
            }
        }
    } else {
        for (i = 0; i < sides; i++) {
            sNow = i;
            sV = sViews[i];
            sRed = 0;
            Cs_Place(i);
            Cs_GridLegacy();
            if (sSplit || sNarrow) {
                f32 w = Cs_GridWidth();
                Cs_Details(CS_GRID_X, CS_GRID_X + w,
                           CS_GRID_Y + (CS_CELL_H + CS_GAP) * CS_VIS_ROWS + 4.0f, CS_GRID_Y);
            } else {
                Cs_Details(502.0f - Cs_UnitsAcross(205.0f), 502.0f, 20.0f, 0.0f);
            }
        }
    }
    sRed = 0;
    sNow = 0;
    sV = sViews[0];
    if (sNarrow) {
        Cs_Place(0);
    }
    Font_FlushAll();
}
/* Draw both selected fighters on the stage selection screen. */

/* Draw both selected fighters on the stage selection screen. */
void PortCharSel_DrawStage(void) {
    f32 screenX[2] = { 80.0f, 432.0f };
    f32 stageYaw[2] = {
        -1.5707963f,
        1.5707963f
    };

    if (!sOn || !s3D || !sInScene) {
        return;
    }

    /* Keep both players visible together with fixed stage-select placement. */
    if (sPreviewReady) {
        s32 i;
        DragonLRModernRoster_PreviewSetMode(1);
        for (i = 0; i < 2; i++) {
            DragonLRModernRoster_PreviewSetCharacter(i, sShownChara[i], sShownCostume[i], sShownDamaged[i]);
            DragonLRModernRoster_PreviewSetPlacement(i, screenX[i], stageYaw[i], 1.25f, 1.20f);
        }
        DragonLRModernRoster_PreviewUpdate();
        DragonLRModernRoster_PreviewDraw();
    }
}

/* The item panel over everything (after the game's panel's movie, which is not shown). */
void PortCharSel_DrawItems(void) {
    s32 i;

    Port_MenuModernHideOriginal(0);
    Cs_MeasureWindow();
    Ps_PageSet();
    for (i = 0; i < (sSplit ? 2 : 1); i++) {
        sRed = sViews[i].side == 1;
        Cs_Items(sViews[i].side);
    }
    sRed = 0;
    /* ItemHelp_Draw follows this hook and supplies the Potara title and description text.
       Keep its artwork in a compact outer-side square, away from the shared roster. */
    for (i = 0; i < (sSplit ? 2 : 1); i++) {
        if (sViews[i].state == CHARSEL_ST_ITEMINFO) {
            f32 x0 = sSplit ? (i == 0 ? 0.0f : 392.0f) : 0.0f;
            f32 x1 = sSplit ? (i == 0 ? 120.0f : 512.0f) : 512.0f;
            f32 y0 = sSplit ? 150.0f : 0.0f;
            f32 y1 = sSplit ? 270.0f : 512.0f;

            Ps_Sprite(TBO_ROSTER_DESCRIPTION, x0, y0, x1, y1,
                      0.0f, 0.0f, 1.0f, 1.0f, PS_PLAIN, 0x80);
        }
    }
    Font_FlushAll();
}

void PortCharSel_DrawEnd(void) {
    Port_MenuModernWhole2D(0);
}
#endif