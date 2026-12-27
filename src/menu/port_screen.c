#include "common.h"
#include "menu/menu_a.h"
#include "menu/menu_e.h"
#include "sys/pad.h"
#include "menu/port_screen.h"

#ifdef PORT
/*
 * PC only: the progress mode of the port's own screens (include/menu/port_screen.h, docs/port/menus.md). The game
 * has no mode to spare for a new screen, so the screens run in one that Progress_Main (menu_a_b.c) hands to
 * PortScreen_Main; gPortScreen says which. A screen reads what it needs itself: the windows of the game's menus come
 * from the versus mode's archive (gMenuArc5, as Duel_Main reads it).
 */

s32 gPortScreen;

/* ---------------------------------------------------------------------------------------------- how a screen draws
   The kit every screen of the port's own draws with (it began as Tenkaichi Budokai Online's, menu/port_tbo.c): the
   shapes, the pictures of tbo/ui, the lines of letters, the pad's buttons and their prompts, on a page of the game's
   512 x 448 units in the middle of the window. */
#include "menu/tbo_art.h"
#include "menu/tbo_sizes.h"

extern f32 cosf(f32 x);
extern f32 sinf(f32 x);

extern u64 *Dma_BeginDirect(void);
extern void Dma_EndDirect(u64 *end);

/* A colour for the shapes and the letters' tints: 0..255 a channel. */
u32 Ps_Rgba(s32 r, s32 g, s32 b, s32 a) {
    return (u32)r | ((u32)g << 8) | ((u32)b << 16) | ((u32)a << 24);
}

/* Any four-cornered plain shape, in the screen's 512 x 448 (corners in the order of a strip: top left, top right,
   bottom left, bottom right); the radar is drawn of these. */
void Ps_ScreenQuad(f32 x0, f32 y0, f32 x1, f32 y1, f32 x2, f32 y2, f32 x3, f32 y3, u32 c0, u32 c1, u32 c2, u32 c3) {
    u64 *p = Dma_BeginDirect();

    p[0] = 4 | (1ULL << 15) | (1ULL << 60);
    p[1] = 0xE;
    p += 2;
    p[0] = 0x01BF000001FF0000ULL;
    p[1] = 0x40;
    p += 2;
    p[0] = 0x44;
    p[1] = 0x42;
    p += 2;
    p[0] = 0x30000;
    p[1] = 0x47;
    p += 2;
    p[0] = 0x4C;
    p[1] = 0x00;
    p += 2;
    p[0] = 4 | (1ULL << 15) | (1ULL << 58) | (2ULL << 60);
    p[1] = 0x51;
    p += 2;
    p[0] = (u64)c0 | (0x3F800000ULL << 32);
    p[1] = (u64)((s32)(x0 * 16.0f) + 0x7000) | ((u64)((s32)(y0 * 16.0f) + 0x7200) << 16);
    p += 2;
    p[0] = (u64)c1 | (0x3F800000ULL << 32);
    p[1] = (u64)((s32)(x1 * 16.0f) + 0x7000) | ((u64)((s32)(y1 * 16.0f) + 0x7200) << 16);
    p += 2;
    p[0] = (u64)c2 | (0x3F800000ULL << 32);
    p[1] = (u64)((s32)(x2 * 16.0f) + 0x7000) | ((u64)((s32)(y2 * 16.0f) + 0x7200) << 16);
    p += 2;
    p[0] = (u64)c3 | (0x3F800000ULL << 32);
    p[1] = (u64)((s32)(x3 * 16.0f) + 0x7000) | ((u64)((s32)(y3 * 16.0f) + 0x7200) << 16);
    p += 2;
    Dma_EndDirect(p);
}

extern int Port_TrLine(const char *original, char *out, int size); /* port/src/gs/menu_translation.c */

/* (`src` in the chosen language when it is a line of the menus' translation file: the pieces a line is put together
   from, with Ps_Cat; a whole line is translated where it is drawn, port/src/gs/tbo_text.c) */
void Ps_Copy(char *dst, const char *src, s32 max) {
    static char tr[512];
    s32 i;

    if (src != dst && src != tr && Port_TrLine(src, tr, sizeof(tr))) {
        src = tr;
    }
    for (i = 0; i < max - 1 && src[i] != 0; i++) {
        dst[i] = src[i];
    }
    dst[i] = 0;
}

/* `src` after what `dst` (`max` bytes) holds. (No sprintf "%s" in this file: the game's code has 32-bit pointers,
   and one passed through sprintf's "..." can reach the C library with garbage in its upper half.) */
void Ps_Cat(char *dst, const char *src, s32 max) {
    s32 n = 0;

    while (n < max - 1 && dst[n] != 0) {
        n++;
    }
    Ps_Copy(dst + n, src, max - n);
}

s32 Ps_Len(const char *s) {
    s32 n = 0;

    while (s[n] != 0) {
        n++;
    }
    return n;
}

s32 Ps_Move(s32 *cur, s32 count) {
    Pad *pad = &gPad[0];
    s32 was = *cur;

    if (pad->gameRepeat & (PADG_DOWN | PADG_DOWN2)) {
        *cur = (*cur + 1) % count;
    } else if (pad->gameRepeat & (PADG_UP | PADG_UP2)) {
        *cur = (*cur + count - 1) % count;
    }
    if (*cur != was) {
        Snd_PlaySe(1, 0);
    }
    return *cur != was;
}

s32 Ps_Side(void) {
    Pad *pad = &gPad[0];

    if (pad->gameRepeat & (PADG_RIGHT | PADG_RIGHT2)) {
        return 1;
    }
    if (pad->gameRepeat & (PADG_LEFT | PADG_LEFT2)) {
        return -1;
    }
    return 0;
}

s32 Ps_Wrap(s32 v, s32 lo, s32 hi) {
    return v < lo ? hi : v > hi ? lo : v;
}

/* ---------------------------------------------------------------------------------------------- the pictures */
/* Everything on these screens is drawn from tbo/ui/*.png at the pictures' own resolution (include/menu/tbo_art.h:
   the renderer reads them, port/src/gs/gs_draw.c tbo_texture), on a 4:3 page in the middle of the window so that
   nothing is stretched on a wide one; the tournament grounds fill the whole window behind it. Positions below are
   in the game's 512 x 448 units of that page (a unit is 7:6 wide, hence the 0.857s). */
extern int Port_PageAspectMilli(void); /* port/src/plat_stub.c: the shape the menus are shown in (4:3 with "4:3 in menus", else the window's), width / height * 1000 */

static f32 sPsPx, sPsPy, sPsPw = 512.0f, sPsPh = 448.0f; /* the page on the screen, set once a frame */
static f32 sPsShift; /* a page coming in (Tb_PageIn): what it draws is moved this far right (from the left, as the hub's bars come) */
static s32 sPsRaw; /* 1: the page is the GS's own 512 x 448 and the letters are not narrowed (a screen the renderer already shows at its true shape) */
static s32 sPsSharpText; /* glyphs are already antialiased by the TrueType rasterizer: do not soften them again */
static s32 sPsAlign;                                      /* 0 a line starts at its x, 1 is centred on it, 2 ends there */

/* A screen drawn in the GS's own coordinates, like a Flash movie's clips (menu_x_c.c's MISC row among the Options
   plates): no page of its own, letters at the width the renderer already gives that screen. 0 gives the page back. */
void Ps_PageGs(s32 on) {
    sPsRaw = on != 0;
    if (on) {
        sPsPx = 0.0f;
        sPsPy = 0.0f;
        sPsPw = 512.0f;
        sPsPh = 448.0f;
        sPsShift = 0.0f;
    }
}

void Ps_PageSet(void) {
    /* The GS viewport follows the device aspect ratio. Keep this menu's 512x448
       design at its original 4:3 display shape inside that viewport: scale X
       uniformly against the wider viewport and centre the page. This prevents
       backgrounds, panels, text and button art from being stretched on 16:9,
       21:9 and other non-4:3 displays. Y remains at the native page scale. */
    f32 aspect = (f32)Port_PageAspectMilli();
    f32 horizontal = aspect > 0.0f ? 1333.333f / aspect : 1.0f;

    if (horizontal > 1.0f) {
        horizontal = 1.0f;
    }
    if (horizontal < 0.25f) {
        horizontal = 0.25f;
    }

    sPsRaw = 0;
    sPsPw = 512.0f * horizontal;
    sPsPh = 448.0f;
    sPsPx = (512.0f - sPsPw) * 0.5f;
    sPsPy = 0.0f;
}


void Ps_SetShift(f32 x) {
    sPsShift = x;
}

f32 Ps_X(f32 x) {
    return sPsPx + (x + sPsShift) * sPsPw / 512.0f;
}


/* Visible viewport edges in page coordinates. The virtual page grows with the device aspect ratio. */
f32 Ps_Left(void) {
    return -sPsPx * 512.0f / sPsPw;
}

f32 Ps_Right(void) {
    return Ps_Left() + 512.0f * 512.0f / sPsPw;
}

f32 Ps_Top(void) {
    return -sPsPy * 448.0f / sPsPh;
}

f32 Ps_Bottom(void) {
    return Ps_Top() + 448.0f * 448.0f / sPsPh;
}

f32 Ps_Y(f32 y) {
    return sPsPy + y * sPsPh / 448.0f;
}

/* 0..1 of the picture as a UV coordinate: 1024 texels in 1/16ths, held to the register's 14 bits */
u32 Ps_Uv(f32 t) {
    s32 v = (s32)(t * 1024.0f * 16.0f);

    return v < 0 ? 0 : v > 0x3FFF ? 0x3FFF : (u32)v;
}

/* A picture's part (u, v in 0..1) over a box of the SCREEN, tinted (0x80 per channel = as it is). */
void Ps_SpriteScreen(s32 id, f32 x0, f32 y0, f32 x1, f32 y1, f32 u0, f32 v0, f32 u1, f32 v1, u32 tint, s32 alpha) {
    u64 *p;

    if (alpha <= 0 || x1 <= x0 || y1 <= y0) {
        return;
    }
    if (alpha > 0x80) {
        alpha = 0x80;
    }
    p = Dma_BeginDirect();
    p[0] = 4 | (1ULL << 15) | (1ULL << 60); /* A+D x 4 */
    p[1] = 0xE;
    p += 2;
    p[0] = 0x44;
    p[1] = 0x42; /* ALPHA_1: blended by the source's alpha */
    p += 2;
    p[0] = 0x60;
    p[1] = sPsSharpText ? 0 : 0x14; /* TEX1_1: nearest for antialiased glyphs, bilinear for artwork */
    p += 2;
    p[0] = 0x30000;
    p[1] = 0x47; /* TEST_1: no alpha test, depth always passes */
    p += 2;
    p[0] = 5;
    p[1] = 0x08; /* CLAMP_1: clamped both ways */
    p += 2;
    p[0] = 1 | (1ULL << 15) | (1ULL << 58) | (8ULL << 60);
    p[1] = 0x535306E1; /* RGBAQ, (A+D: nothing), TEX0_1, PRIM, UV, XYZ2, UV, XYZ2 */
    p += 2;
    p[0] = (u64)(tint & 0xFFFFFF) | ((u64)alpha << 24);
    p[1] = 0;
    p += 2;
    /* TEX0: base 1, width 1, format TBO_PSM, 1024 x 1024, the texture's alpha, modulated, the picture's number where
       the palette address goes */
    p[0] = 1ULL | (1ULL << 14) | ((u64)TBO_PSM << 20) | (10ULL << 26) | (10ULL << 30) | (1ULL << 34) | ((u64)(id & 0x3FFF) << 37);
    p[1] = 0x156; /* PRIM: sprite, textured, blended, UV */
    p += 2;
    p[0] = (u64)Ps_Uv(u0) | ((u64)Ps_Uv(v0) << 16);
    p[1] = (u64)((s32)(x0 * 16.0f) + 0x7000) | ((u64)((s32)(y0 * 16.0f) + 0x7200) << 16);
    p += 2;
    p[0] = (u64)Ps_Uv(u1) | ((u64)Ps_Uv(v1) << 16);
    p[1] = (u64)((s32)(x1 * 16.0f) + 0x7000) | ((u64)((s32)(y1 * 16.0f) + 0x7200) << 16);
    p += 2;
    Dma_EndDirect(p);
}

/* The same over a box of the page. */
void Ps_Sprite(s32 id, f32 x0, f32 y0, f32 x1, f32 y1, f32 u0, f32 v0, f32 u1, f32 v1, u32 tint, s32 alpha) {
    Ps_SpriteScreen(id, Ps_X(x0), Ps_Y(y0), Ps_X(x1), Ps_Y(y1), u0, v0, u1, v1, tint, alpha);
}


f32 Ps_PicW(s32 id) {
    return (f32)sTboSize[id][0];
}

f32 Ps_PicH(s32 id) {
    return (f32)sTboSize[id][1];
}


/* A picture standing on `feet`, centred on cx, `height` units tall (its own shape kept). */
void Ps_Stand(s32 id, f32 cx, f32 feet, f32 height, s32 alpha) {
    f32 w = height * Ps_PicW(id) / Ps_PicH(id) * 0.857f;

    Ps_Sprite(id, cx - w * 0.5f, feet - height, cx + w * 0.5f, feet, 0.0f, 0.0f, 1.0f, 1.0f, PS_PLAIN, alpha);
}

/* A picture centred on (cx, cy), `height` units tall. */
void Ps_Icon(s32 id, f32 cx, f32 cy, f32 height, s32 alpha) {
    Ps_Stand(id, cx, cy + height * 0.5f, height, alpha);
}


/* A piece of the kit as a bar: its round ends keep their shape, its middle stretches. */
void Ps_Pill(s32 id, f32 x0, f32 y0, f32 x1, f32 y1, s32 alpha) {
    f32 w = Ps_PicW(id);
    f32 h = Ps_PicH(id);
    f32 c = (f32)sTboSize[id][2];
    f32 cap = c * (y1 - y0) / h * 0.857f;
    f32 cu = c / w;

    if (cap * 2.0f > x1 - x0) {
        cap = (x1 - x0) * 0.5f;
    }
    Ps_Sprite(id, x0, y0, x0 + cap, y1, 0.0f, 0.0f, cu, 1.0f, PS_PLAIN, alpha);
    Ps_Sprite(id, x0 + cap, y0, x1 - cap, y1, cu, 0.0f, 1.0f - cu, 1.0f, PS_PLAIN, alpha);
    Ps_Sprite(id, x1 - cap, y0, x1, y1, 1.0f - cu, 0.0f, 1.0f, 1.0f, PS_PLAIN, alpha);
}

/* A piece of the kit as a box: its corners keep their shape, its sides and middle stretch. (kit_window's inside is
   made one teal when it is read: port/src/gs/gs_draw.c, tbo_texture.) */

void Ps_Panel(s32 id, f32 x0, f32 y0, f32 x1, f32 y1, s32 alpha) {
    f32 w = Ps_PicW(id);
    f32 h = Ps_PicH(id);
    f32 c = (f32)sTboSize[id][2];
    f32 cy = c * 0.22f;
    f32 cx;
    f32 us[4];
    f32 vs[4];
    f32 xs[4];
    f32 ys[4];
    s32 i;
    s32 j;

    if (cy > (y1 - y0) * 0.34f) {
        cy = (y1 - y0) * 0.34f;
    }
    cx = cy * 0.857f;
    us[0] = 0.0f;
    us[1] = c / w;
    us[2] = 1.0f - c / w;
    us[3] = 1.0f;
    vs[0] = 0.0f;
    vs[1] = c / h;
    vs[2] = 1.0f - c / h;
    vs[3] = 1.0f;
    xs[0] = x0;
    xs[1] = x0 + cx;
    xs[2] = x1 - cx;
    xs[3] = x1;
    ys[0] = y0;
    ys[1] = y0 + cy;
    ys[2] = y1 - cy;
    ys[3] = y1;
    for (j = 0; j < 3; j++) {
        for (i = 0; i < 3; i++) {
            Ps_Sprite(id, xs[i], ys[j], xs[i + 1], ys[j + 1], us[i], vs[j], us[i + 1], vs[j + 1], PS_PLAIN, alpha);
        }
    }
}

/* The shapes of the radar, on the page. */
void Ps_Quad(f32 x0, f32 y0, f32 x1, f32 y1, f32 x2, f32 y2, f32 x3, f32 y3, u32 c0, u32 c1, u32 c2, u32 c3) {
    Ps_ScreenQuad(Ps_X(x0), Ps_Y(y0), Ps_X(x1), Ps_Y(y1), Ps_X(x2), Ps_Y(y2), Ps_X(x3), Ps_Y(y3), c0, c1, c2, c3);
}

void Ps_Rect(f32 x0, f32 y0, f32 x1, f32 y1, u32 top, u32 bottom) {
    Ps_Quad(x0, y0, x1, y0, x0, y1, x1, y1, top, top, bottom, bottom);
}

/* ---- the letters: lines written with the TrueType fonts of the font list (port/src/gs/tbo_text.c): the headings
   and buttons in the Menu font, the hosts' talk in the Dialogue / UI font (F1 > UI; on "Original" the first font of
   fonts.tsv for each) ---- */
extern int PortTbo_TextId(const char *text, int kind);      /* a line's number for Ps_Sprite, -1: not written */
extern int PortTbo_TextInfo(int id, int what);              /* its measures, in thousandths of its capitals */
extern int PortTbo_TextMeasure(const char *text, int kind); /* how far the pen goes, without keeping it */

void Ps_Align(s32 align) {
    sPsAlign = align;
}


/* Across, a letter's share of the page: the page is stretched to the picture's width, so with the menu layout
   "Widescreen" in a wider picture the letters are narrowed by as much, and keep their shape (plat_stub.c) */
extern float Port_MenuTextNarrow(void);
static f32 ps_narrow(void) {
    return sPsRaw ? 1.0f : Port_MenuTextNarrow();
}

f32 Ps_TextWidth(char *str, f32 scale) {
    return (f32)PortTbo_TextMeasure(str, 0) / 1000.0f * PS_CELL_UNITS * scale * PS_CAP_OF_CELL * PS_UNIT_X * ps_narrow();
}

/* Where a line of `scale` starts (its y) for its capitals to be centred on `middle`. */
f32 Ps_TextTop(f32 middle, f32 scale) {
    f32 cell = PS_CELL_UNITS * scale;

    return middle - cell * (PS_BASE_OF_CELL - PS_CAP_OF_CELL * 0.5f);
}

/* Colour of Ps_Rgba (0..255 per channel) as a tint of the white letters (0x80 = as they are). */
u32 Ps_Tint(u32 c) {
    return ((c & 0xFF) >> 1) | ((((c >> 8) & 0xFF) >> 1) << 8) | ((((c >> 16) & 0xFF) >> 1) << 16);
}

u32 Ps_Mix(u32 a, u32 b, f32 t) {
    s32 k;
    u32 out = 0;

    for (k = 0; k < 24; k += 8) {
        f32 ca = (f32)((a >> k) & 0xFF);
        f32 cb = (f32)((b >> k) & 0xFF);

        out |= (u32)(ca + (cb - ca) * t) << k;
    }
    return out;
}

/* A line's picture (the line filled above, outlined below) over the page: the pen starting at x, the baseline at
   `base`, capitals `cap` units high, squeezed across by `fit`. bands 0: the outline in `line`; else the fill from
   `top` to `bottom` in that many bands. */
void Ps_Line(s32 id, f32 x, f32 base, f32 cap, f32 fit, u32 top, u32 bottom, u32 line, s32 bands, s32 alpha) {
    f32 ky = cap / 1000.0f;
    f32 kx = ky * fit * PS_UNIT_X * ps_narrow();
    f32 x0 = x - (f32)PortTbo_TextInfo(id, 4) * kx;
    f32 x1 = x0 + (f32)PortTbo_TextInfo(id, 1) * kx;
    f32 y0 = base - (f32)PortTbo_TextInfo(id, 3) * ky;
    f32 h = (f32)PortTbo_TextInfo(id, 2) * ky;
    s32 band;

    sPsSharpText = 1;
    if (bands == 0) {
        Ps_Sprite(id, x0, y0, x1, y0 + h, 0.0f, 0.5f, 1.0f, 1.0f, Ps_Tint(line), alpha);
        sPsSharpText = 0;
        return;
    }
    for (band = 0; band < bands; band++) {
        f32 t0 = (f32)band / (f32)bands;
        f32 t1 = (f32)(band + 1) / (f32)bands;

        Ps_Sprite(id, x0, y0 + h * t0, x1, y0 + h * t1, 0.0f, t0 * 0.5f, 1.0f, t1 * 0.5f,
                  Ps_Tint(Ps_Mix(top, bottom, ((f32)band + 0.5f) / (f32)bands)), alpha);
    }
    sPsSharpText = 0;
}

/* A line of letters with independent horizontal and vertical size, and an optional outer border. */
void Ps_TextExOuterXY(f32 x, f32 y, char *str, f32 scaleX, f32 scaleY, f32 width,
                      u32 top, u32 bottom, u32 line, u32 outer, f32 outerWidth) {
    f32 cell = PS_CELL_UNITS * scaleY;
    f32 cap = cell * PS_CAP_OF_CELL;
    f32 fit = 1.0f;
    f32 lineFit;
    f32 w;
    s32 alpha = (s32)((top >> 24) & 0xFF);
    s32 id;

    if (str[0] == 0 || (id = PortTbo_TextId(str, 0)) < 0) {
        return;
    }
    w = (f32)PortTbo_TextInfo(id, 0) / 1000.0f * PS_CELL_UNITS * scaleX * PS_CAP_OF_CELL * PS_UNIT_X * ps_narrow();
    if (width > 0.0f && w > width) {
        fit = width / w;
        if (fit < 0.6f) {
            fit = 0.6f;
        }
        w *= fit;
    }
    if (sPsAlign == 1) {
        x -= w * 0.5f;
    } else if (sPsAlign == 2) {
        x -= w;
    }
    lineFit = scaleX == scaleY ? fit : fit * scaleX / scaleY;
    if (outerWidth > 0.0f) {
        static const f32 offset[8][2] = {
            {-1.0f, 0.0f}, {1.0f, 0.0f}, {0.0f, -1.0f}, {0.0f, 1.0f},
            {-0.707f, -0.707f}, {0.707f, -0.707f}, {-0.707f, 0.707f}, {0.707f, 0.707f}
        };
        s32 i;
        for (i = 0; i < 8; i++) {
            Ps_Line(id, x + offset[i][0] * outerWidth,
                    y + cell * PS_BASE_OF_CELL + offset[i][1] * outerWidth,
                    cap, lineFit, top, bottom, outer, 0, alpha);
        }
    }
    Ps_Line(id, x, y + cell * PS_BASE_OF_CELL, cap, lineFit, top, bottom, line, 0, alpha); /* the outline under the fill */
    Ps_Line(id, x, y + cell * PS_BASE_OF_CELL, cap, lineFit, top, bottom, line, 3, alpha);
}

/* A line of letters with an optional second border outside its dark outline. */
void Ps_TextExOuter(f32 x, f32 y, char *str, f32 scale, f32 width, u32 top, u32 bottom,
                    u32 line, u32 outer, f32 outerWidth) {
    Ps_TextExOuterXY(x, y, str, scale, scale, width, top, bottom, line, outer, outerWidth);
}

/* A line of letters: filled from `top` to `bottom` (a gradient), outlined in `line`; squeezed to `width` if it is
   wider (0: no limit). The alpha is the top colour's. */
void Ps_TextEx(f32 x, f32 y, char *str, f32 scale, f32 width, u32 top, u32 bottom, u32 line) {
    Ps_TextExOuter(x, y, str, scale, width, top, bottom, line, 0, 0.0f);
}

/* A heading in the main menu's heading style (gold to red, a brown bevelled outline, a light rim: one picture in
   its own colours), its capitals as Ps_TextEx's of that scale; squeezed to `width` if it is wider (0: no limit). */
void Ps_Heading(f32 x, f32 y, char *str, f32 scale, f32 width, s32 alpha) {
    f32 cell = PS_CELL_UNITS * scale;
    f32 cap = cell * PS_CAP_OF_CELL;
    f32 ky = cap / 1000.0f;
    f32 kx;
    f32 fit = 1.0f;
    f32 w;
    f32 x0;
    f32 y0;
    s32 id;

    if (str[0] == 0 || (id = PortTbo_TextId(str, 2)) < 0) {
        return;
    }
    w = (f32)PortTbo_TextInfo(id, 0) / 1000.0f * cap * PS_UNIT_X * ps_narrow();
    if (width > 0.0f && w > width) {
        fit = width / w;
        if (fit < 0.6f) {
            fit = 0.6f;
        }
        w *= fit;
    }
    if (sPsAlign == 1) {
        x -= w * 0.5f;
    } else if (sPsAlign == 2) {
        x -= w;
    }
    kx = ky * fit * PS_UNIT_X * ps_narrow();
    x0 = x - (f32)PortTbo_TextInfo(id, 4) * kx;
    y0 = y + cell * PS_BASE_OF_CELL - (f32)PortTbo_TextInfo(id, 3) * ky;
    sPsSharpText = 1;
    Ps_Sprite(id, x0, y0, x0 + (f32)PortTbo_TextInfo(id, 1) * kx, y0 + (f32)PortTbo_TextInfo(id, 2) * ky, 0.0f, 0.0f, 1.0f, 1.0f,
              Ps_Tint(0xFFFFFF), alpha);
    sPsSharpText = 0;
}

/* ---- the talk box's letters: capitals 11.5 units high, the baseline 18.25 down (about the size of the main
   menu's own), white with a thin dark edge ---- */

f32 Ps_MsgWidth(char *str, f32 scale) {
    return (f32)PortTbo_TextMeasure(str, 1) / 1000.0f * PS_MSG_CAP * scale * PS_UNIT_X * ps_narrow();
}

void Ps_Msg(f32 x, f32 y, char *str, f32 scale, s32 alpha) {
    s32 id;

    if (str[0] == 0 || (id = PortTbo_TextId(str, 1)) < 0) {
        return;
    }
    Ps_Line(id, x, y + PS_MSG_BASE * scale, PS_MSG_CAP * scale, 1.0f, 0, 0, Ps_Rgba(16, 20, 40, 255), 0, alpha);
    Ps_Line(id, x, y + PS_MSG_BASE * scale, PS_MSG_CAP * scale, 1.0f, Ps_Rgba(255, 255, 255, 255),
            Ps_Rgba(255, 255, 255, 255), 0, 1, alpha);
}

/* ---- the pad's buttons ---- */
/* kind: 0 cross, 1 square, 2 triangle, 3 left / right, 4 circle, 7 START */
s32 Ps_ButtonPic(s32 kind) {
    switch (kind) {
    case 1:
        return TBO_BTN_SQUARE;
    case 2:
        return TBO_BTN_TRIANGLE;
    case 3:
        return TBO_BTN_LEFTRIGHT;
    case 4:
        return TBO_BTN_CIRCLE;
    case 7:
        return TBO_BTN_START;
    }
    return TBO_BTN_CROSS;
}

f32 Ps_ButtonW(s32 kind, f32 size) {
    s32 id = Ps_ButtonPic(kind);

    return size * Ps_PicW(id) / Ps_PicH(id) * 0.857f;
}

void Ps_Button(s32 kind, f32 cx, f32 cy, f32 size) {
    Ps_Icon(Ps_ButtonPic(kind), cx, cy, size, 0x80);
}

/* The buttons the screen that is up answers to, at the foot of the hosts' box (bottom right, as in the mockups). */
#define PS_PROMPTS 6
static s32 sPsPromptKind[PS_PROMPTS];
static char *sPsPromptLabel[PS_PROMPTS];
static s32 sPsPromptCount;

void Ps_PromptsClear(void) {
    sPsPromptCount = 0;
}

void Ps_Prompt(s32 kind, char *label) {
    if (sPsPromptCount < PS_PROMPTS) {
        sPsPromptKind[sPsPromptCount] = kind;
        sPsPromptLabel[sPsPromptCount++] = label;
    }
}

f32 Ps_PromptX(s32 k) { /* where prompt k starts: laid from the right edge leftwards */
    f32 x = 470.0f;
    s32 i;

    for (i = sPsPromptCount - 1; i >= k; i--) {
        x -= Ps_MsgWidth(sPsPromptLabel[i], 1.0f) + Ps_ButtonW(sPsPromptKind[i], 19.0f) + 16.0f;
    }
    return x;
}

void Ps_PromptsDraw(void) {
    s32 k;

    for (k = 0; k < sPsPromptCount; k++) {
        f32 bw = Ps_ButtonW(sPsPromptKind[k], 19.0f);
        f32 x = Ps_PromptX(k);

        Ps_Button(sPsPromptKind[k], x + bw * 0.5f, 425.0f, 19.0f);
        Ps_Msg(x + bw + 5.0f, 425.0f - (PS_MSG_BASE - PS_MSG_CAP * 0.5f), sPsPromptLabel[k], 1.0f, 0x80); /* its capitals beside the button's middle */
    }
}

void Ps_Text(f32 x, f32 y, char *s, f32 scale, f32 width, s32 style) {
    switch (style) {
    case 1: /* gold: under the cursor */
        Ps_TextEx(x, y, s, scale, width, Ps_Rgba(0xFF, 0xEC, 0xB8, 0x80), Ps_Rgba(0xFF, 0x94, 0x30, 0x80), Ps_Rgba(0x5C, 0x24, 0x08, 0x80));
        break;
    case 2: /* a heading: as the lines (gold is the cursor's alone, as in the game's menus) */
        Ps_TextEx(x, y, s, scale, width, Ps_Rgba(0xFF, 0xFF, 0xFF, 0x80), Ps_Rgba(0xE4, 0xD8, 0xFF, 0x80), Ps_Rgba(0x40, 0x14, 0x64, 0x80));
        break;
    case 3: /* cyan: a value */
        Ps_TextEx(x, y, s, scale, width, Ps_Rgba(0xD0, 0xFC, 0xFF, 0x80), Ps_Rgba(0x70, 0xE0, 0xFF, 0x80), Ps_Rgba(0x08, 0x28, 0x50, 0x80));
        break;
    case 4: /* grey: not open yet */
        Ps_TextEx(x, y, s, scale, width, Ps_Rgba(0xC8, 0xC8, 0xD4, 0x80), Ps_Rgba(0x98, 0x98, 0xAC, 0x80), Ps_Rgba(0x30, 0x30, 0x44, 0x80));
        break;
    case 5: /* green: online */
        Ps_TextEx(x, y, s, scale, width, Ps_Rgba(0xD8, 0xFF, 0xC0, 0x80), Ps_Rgba(0x60, 0xE8, 0x50, 0x80), Ps_Rgba(0x08, 0x40, 0x10, 0x80));
        break;
    default:
        Ps_TextEx(x, y, s, scale, width, Ps_Rgba(0xFF, 0xFF, 0xFF, 0x80), Ps_Rgba(0xE4, 0xD8, 0xFF, 0x80), Ps_Rgba(0x40, 0x14, 0x64, 0x80));
        break;
    }
}

/* A filled circle, as a fan of quads. */
void Ps_Disc(f32 cx, f32 cy, f32 r, u32 mid, u32 edge) {
    s32 k;
    f32 rx = r * 0.857f; /* (a round thing is this much narrower in the screen's pixels) */

    for (k = 0; k < 32; k++) {
        f32 a0 = (f32)k * 6.2831853f / 32.0f;
        f32 a1 = (f32)(k + 1) * 6.2831853f / 32.0f;

        Ps_Quad(cx, cy, cx, cy, cx + cosf(a0) * rx, cy + sinf(a0) * r, cx + cosf(a1) * rx, cy + sinf(a1) * r, mid, mid, edge, edge);
    }
}



/* Local multiplayer entry: UDP host/join over Wi-Fi, hotspot, or an IP-routed VPN. */
static s32 PortMultiplayer_Run(void) {
    static char *const transports[] = {
        "Conexion IP (Wi-Fi / Hotspot / VPN)", "Bluetooth", "Volver"
    };
    static char *const hostJoin[] = { "Crear partida", "Buscar partida", "Volver" };
    static char *const keys[] = {
        "1", "2", "3", "4", "5", "6", "7", "8", "9", ".", "0",
        "Borrar", "Conectar", "Volver"
    };
    extern void Port_SessionRequest(int role, const char *address, int port);
    extern int Port_SessionCan(void);
    extern int Port_NetActive(void);
    extern int Port_NetConnecting(void);
    extern void Port_LanInstall(void);
    extern int Port_LanDiscoveryStart(void);
    extern int Port_LanDiscoveryPoll(char *address, int capacity);
    extern void Port_LanDiscoveryStop(void);
    extern void Port_SessionRequestBluetooth(int role, const char *address);
    extern int Port_BluetoothDiscoveryStart(void);
    extern void Port_BluetoothDiscoveryStop(void);
    extern int Port_BluetoothDeviceCount(void);
    extern int Port_BluetoothStatus(void);
    extern void Port_BluetoothDeviceName(int index, char *out, int capacity);
    extern void Port_BluetoothDeviceAddress(int index, char *out, int capacity);
    s32 page = 0, selected = 0, notice = -1, leaving = 0;
    s32 keySelected = 0, manualFromSearch = 0;
    s32 waitingBluetooth = 0, waitReturnPage = 1, waitGrace = 0;
    char address[16] = "";
    char foundAddress[16] = "";

    ColorFade_StartIn(0, 0, 0, 0x14);
    while (1) {
        Gfx_BeginFrame();
        Pad_Update();
        Snd_Update();
        ColorFade_Update();
        Ps_PageSet();
        Ps_PromptsClear();

        if (!leaving && !ColorFade_IsFadingOut()) {
            if (page == 6) {
                if (gPad[0].gamePressed & PADG_TRIANGLE) {
                    extern void Port_SessionCancel(void);
                    Port_SessionCancel();
                    page = waitReturnPage;
                    selected = 0;
                    waitGrace = 0;
                } else if (waitGrace > 0) {
                    waitGrace--;
                } else if (!Port_NetConnecting() && !Port_NetActive()) {
                    page = 7;
                    selected = 0;
                }
            } else if (page == 7) {
                if ((gPad[0].gamePressed & 0x200) || (gPad[0].gamePressed & 0x400)) {
                    page = waitReturnPage;
                    selected = 0;
                }
            } else if (page == 0) {
                Ps_Move(&selected, 3);
                if (gPad[0].gamePressed & 0x200) {
                    if (selected == 2) {
                        leaving = 1;
                        ColorFade_StartOut(0, 0, 0, 0x14);
                    } else if (selected == 1) {
                        page = 4;
                        selected = 0;
                        notice = -1;
                    } else {
                        page = 1;
                        selected = 0;
                        notice = -1;
                    }
                } else if (gPad[0].gamePressed & 0x400) {
                    leaving = 1;
                    ColorFade_StartOut(0, 0, 0, 0x14);
                }
            } else if (page == 1) {
                Ps_Move(&selected, 3);
                if (gPad[0].gamePressed & 0x200) {
                    if (selected == 2) {
                        page = 0;
                        selected = 0;
                    } else if (!Port_SessionCan()) {
                        notice = 2;
                    } else if (selected == 0) {
                        Port_SessionRequest(1, "", 28000);
                        waitingBluetooth = 0;
                        waitReturnPage = 1;
                        waitGrace = 60;
                        page = 6;
                        selected = 0;
                    } else {
                        Port_LanInstall();
                        (void)Port_LanDiscoveryStart();
                        page = 3;
                        selected = 0;
                        notice = -1;
                    }
                } else if (gPad[0].gamePressed & 0x400) {
                    page = 0;
                    selected = 0;
                }
            } else if (page == 4) {
                Ps_Move(&selected, 3);
                if (gPad[0].gamePressed & 0x200) {
                    if (selected == 2) {
                        page = 0;
                        selected = 1;
                    } else if (!Port_SessionCan()) {
                        notice = 2;
                    } else if (selected == 0) {
                        Port_SessionRequestBluetooth(1, "");
                        waitingBluetooth = 1;
                        waitReturnPage = 4;
                        waitGrace = 60;
                        page = 6;
                        selected = 0;
                    } else {
                        (void)Port_BluetoothDiscoveryStart();
                        page = 5;
                        selected = 0;
                        notice = -1;
                    }
                } else if (gPad[0].gamePressed & 0x400) {
                    page = 0;
                    selected = 1;
                }
            } else if (page == 5) {
                s32 deviceCount = Port_BluetoothDeviceCount();
                s32 shown = deviceCount > 6 ? 6 : deviceCount;
                Ps_Move(&selected, shown + 2);
                if (gPad[0].gamePressed & 0x200) {
                    if (selected < shown) {
                        char deviceAddress[32];
                        Port_BluetoothDeviceAddress(selected, deviceAddress, sizeof(deviceAddress));
                        Port_BluetoothDiscoveryStop();
                        if (deviceAddress[0] != '\\0') {
                            Port_SessionRequestBluetooth(2, deviceAddress);
                            waitingBluetooth = 1;
                            waitReturnPage = 4;
                            waitGrace = 60;
                            page = 6;
                            selected = 0;
                        } else {
                            notice = 4;
                        }
                    } else if (selected == shown) {
                        (void)Port_BluetoothDiscoveryStart();
                        selected = 0;
                        notice = -1;
                    } else {
                        Port_BluetoothDiscoveryStop();
                        page = 4;
                        selected = 1;
                    }
                } else if (gPad[0].gamePressed & 0x400) {
                    Port_BluetoothDiscoveryStop();
                    page = 4;
                    selected = 1;
                }
            } else if (page == 3) {
                if (Port_LanDiscoveryPoll(foundAddress, sizeof(foundAddress))) {
                    Port_LanDiscoveryStop();
                    Port_SessionRequest(2, foundAddress, 28000);
                    waitingBluetooth = 0;
                    waitReturnPage = 1;
                    waitGrace = 60;
                    page = 6;
                    selected = 0;
                } else if (gPad[0].gamePressed & PADG_SQUARE) {
                    Port_LanDiscoveryStop();
                    manualFromSearch = 1;
                    page = 2;
                    keySelected = 0;
                    address[0] = '\0';
                    notice = -1;
                } else if (gPad[0].gamePressed & PADG_CIRCLE) {
                    Port_LanDiscoveryStop();
                    page = 1;
                    selected = 1;
                }
            } else {
                Ps_Move(&keySelected, 14);
                if (gPad[0].gamePressed & 0x200) {
                    if (keySelected <= 10) {
                        int n = (int)strlen(address);
                        if (n < 15) {
                            address[n] = keys[keySelected][0];
                            address[n + 1] = '\0';
                        }
                    } else if (keySelected == 11) {
                        int n = (int)strlen(address);
                        if (n > 0) address[n - 1] = '\0';
                    } else if (keySelected == 12) {
                        if (address[0] != '\0') {
                            Port_LanDiscoveryStop();
                            Port_SessionRequest(2, address, 28000);
                            waitingBluetooth = 0;
                            waitReturnPage = 1;
                            waitGrace = 60;
                            page = 6;
                            selected = 0;
                        } else {
                            notice = 3;
                        }
                    } else {
                        if (manualFromSearch) {
                            (void)Port_LanDiscoveryStart();
                            page = 3;
                            manualFromSearch = 0;
                        } else {
                            page = 1;
                            selected = 1;
                        }
                    }
                } else if (gPad[0].gamePressed & 0x400) {
                    if (manualFromSearch) {
                        (void)Port_LanDiscoveryStart();
                        page = 3;
                        manualFromSearch = 0;
                    } else {
                        page = 1;
                        selected = 1;
                    }
                }
            }
        }

        Ps_ScreenQuad(0.0f, 0.0f, 512.0f, 0.0f, 0.0f, 448.0f, 512.0f, 448.0f,
                      Ps_Rgba(5, 10, 24, 0xA0), Ps_Rgba(5, 10, 24, 0xA0),
                      Ps_Rgba(5, 10, 24, 0xA0), Ps_Rgba(5, 10, 24, 0xA0));
        Ps_ScreenQuad(28.0f, 32.0f, 484.0f, 32.0f, 28.0f, 414.0f, 484.0f, 414.0f,
                      Ps_Rgba(14, 32, 58, 0xE0), Ps_Rgba(14, 32, 58, 0xE0),
                      Ps_Rgba(7, 16, 34, 0xE0), Ps_Rgba(7, 16, 34, 0xE0));
        Ps_Heading(256.0f, 62.0f, "Multijugador", 1.25f, 390.0f, 0x80);

        if (page == 0) {
            s32 i;
            for (i = 0; i < 3; i++) {
                Ps_Text(88.0f, 170.0f + (f32)i * 58.0f, transports[i], 1.02f, 360.0f, i == selected ? 1 : 0);
            }
            Ps_Text(256.0f, 350.0f, selected == 1
                    ? "Bluetooth Classic independiente para dos jugadores."
                    : "Wi-Fi, hotspot y VPN comparten el transporte IP.", 0.80f, 390.0f, 0);
        } else if (page == 1) {
            s32 i;
            for (i = 0; i < 3; i++) {
                Ps_Text(88.0f, 170.0f + (f32)i * 54.0f, hostJoin[i], 1.12f, 330.0f, i == selected ? 1 : 0);
            }
            Ps_Text(256.0f, 330.0f, "Puerto de partida: 28000", 0.90f, 390.0f, 3);
            if (notice == 2) {
                Ps_Text(256.0f, 365.0f, "La sesion aun no esta disponible en este arranque.", 0.76f, 390.0f, 4);
            } else {
                Ps_Text(256.0f, 365.0f, "Buscar partida detecta anfitriones automaticamente.", 0.80f, 390.0f, 0);
            }
        } else if (page == 4) {
            s32 i;
            for (i = 0; i < 3; i++) {
                Ps_Text(88.0f, 170.0f + (f32)i * 54.0f, hostJoin[i], 1.12f, 330.0f, i == selected ? 1 : 0);
            }
            Ps_Text(256.0f, 330.0f, "Bluetooth Classic / RFCOMM", 0.90f, 390.0f, 3);
            Ps_Text(256.0f, 365.0f, "El anfitrion debe permitir la visibilidad Bluetooth.", 0.78f, 390.0f, 0);
        } else if (page == 6) {
            Ps_Text(256.0f, 180.0f, "Esperando jugador...", 1.12f, 380.0f, 3);
            Ps_Text(256.0f, 235.0f, waitingBluetooth ? "Bluetooth: esperando conexion del otro dispositivo."
                    : "LAN / Wi-Fi: esperando conexion del otro dispositivo.", 0.82f, 400.0f, 0);
            Ps_Text(256.0f, 290.0f, "La partida comenzara al conectar el otro jugador.", 0.78f, 400.0f, 0);
        } else if (page == 7) {
            Ps_Text(256.0f, 175.0f, "No se pudo iniciar la conexion.", 1.00f, 390.0f, 4);
            Ps_Text(256.0f, 230.0f, waitingBluetooth ? "Comprueba Bluetooth y vuelve a intentarlo."
                    : "Comprueba la red y que el puerto 28000 este disponible.", 0.78f, 400.0f, 0);
            Ps_Text(256.0f, 320.0f, "Seleccionar o volver: regresar al menu anterior.", 0.76f, 400.0f, 0);
        } else if (page == 5) {
            s32 i, deviceCount = Port_BluetoothDeviceCount();
            s32 shown = deviceCount > 6 ? 6 : deviceCount;
            char deviceName[96];
            Ps_Text(256.0f, 125.0f, "Dispositivos Bluetooth cercanos", 1.00f, 390.0f, 3);
            if (shown == 0) {
                s32 bluetoothStatus = Port_BluetoothStatus();
                const char *message = bluetoothStatus == 1 ? "Esperando permisos de Android..."
                        : bluetoothStatus == -1 ? "No se pudo iniciar Bluetooth. Revisa permisos y ajustes."
                        : "Buscando dispositivos...";
                Ps_Text(256.0f, 205.0f, message, 0.88f, 390.0f, bluetoothStatus == -1 ? 4 : 0);
            }
            for (i = 0; i < shown; i++) {
                Port_BluetoothDeviceName(i, deviceName, sizeof(deviceName));
                Ps_Text(88.0f, 170.0f + (f32)i * 34.0f, deviceName, 0.88f, 340.0f, i == selected ? 1 : 0);
            }
            Ps_Text(88.0f, 390.0f, "Buscar de nuevo", 0.84f, 340.0f, selected == shown ? 1 : 0);
            Ps_Text(88.0f, 416.0f, "Volver", 0.84f, 340.0f, selected == shown + 1 ? 1 : 0);
            if (notice == 4) Ps_Text(256.0f, 355.0f, "No se pudo leer la direccion del dispositivo.", 0.76f, 390.0f, 4);
        } else if (page == 3) {
            Ps_Text(256.0f, 180.0f, "Buscando partidas...", 1.08f, 380.0f, 3);
            Ps_Text(256.0f, 230.0f, "Esperando a un anfitrion disponible.", 0.84f, 390.0f, 0);
            Ps_Button(1, 256.0f, 315.0f, 22.0f);
            Ps_Text(256.0f, 350.0f, "Cuadrado: introducir IP manualmente", 0.80f, 390.0f, 0);
        } else {
            s32 i;
            Ps_Text(256.0f, 112.0f, "IP del anfitrion", 1.05f, 360.0f, 3);
            Ps_Rect(92.0f, 142.0f, 420.0f, 184.0f, Ps_Rgba(2, 8, 18, 0xD0), Ps_Rgba(2, 8, 18, 0xD0));
            Ps_Text(256.0f, 151.0f, address[0] ? address : "___ . ___ . ___ . ___", 0.98f, 310.0f, 1);
            for (i = 0; i < 14; i++) {
                f32 x = 126.0f + (f32)(i % 4) * 88.0f;
                f32 y = 218.0f + (f32)(i / 4) * 43.0f;
                Ps_Text(x, y, keys[i], 0.84f, 80.0f, i == keySelected ? 1 : 0);
            }
            if (notice == 3) {
                Ps_Text(256.0f, 390.0f, "Introduce la direccion IP.", 0.80f, 380.0f, 4);
            }
        }

        if (page == 6) {
            /* The host/join screen remains visible while the asynchronous handshake runs. */
            Ps_Prompt(2, "Cancelar espera");
        } else if (page == 7) {
            Ps_Prompt(0, "Volver");
            Ps_Prompt(4, "Volver");
        } else if (page == 3) {
            Ps_Prompt(1, "IP manual");
            Ps_Prompt(4, "Cancelar");
        } else if (page == 5) {
            Ps_Prompt(0, "Conectar");
            Ps_Prompt(4, "Volver");
        } else {
            Ps_Prompt(0, "Seleccionar");
            Ps_Prompt(4, "Volver");
        }
        Ps_PromptsDraw();
        ColorFade_Draw();
        Gfx_EndFrame(1);
        Dma_Flush();
        File_Stub264D90();

        if (ColorFade_IsOutDone()) break;
    }
    return 0;
}

s32 PortScreen_Main(void) {
    s32 screen = gPortScreen;
    s32 result = 0;

    gPortScreen = PORT_SCREEN_NONE;
    if (gMenuArc5 == NULL) {
        gMenuArc5 = File_LoadSync(gProgress->baseFile, NULL, 0);
    }
    switch (screen) {
    case PORT_SCREEN_MULTIPLAYER:
        result = PortMultiplayer_Run();
        gProgress->mode = 4;
        break;
    default:
        gProgress->mode = 4;
        break;
    }
    return result;
}
#endif
