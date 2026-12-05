/*
 * Independent drawing for DragonLR's modern shared character roster.
 *
 * This file deliberately does not use the old character selector's movie clips,
 * sprite sheets, cursor code, layout code, or drawing helpers. It only follows
 * the measured 7-column / 14-row cell proportions on the original 512x448 frame.
 */
#include "common.h"
#include "menu/dragonlr_roster_draw.h"
#include "menu/dragonlr_roster_grid.h"
#include "menu/dragonlr_roster_view.h"
#include "menu/menu_f.h"
#include "menu/menu_g.h"
#include "menu/menu_d.h"
/* sys/loading.h has its own Progress view of gProgress; menu_d.h reaches
   menu_a.h and declares the same address as MenuProgress. Rename only the
   loading header declaration to keep the two local type views from colliding. */
#define gProgress gLoadingProgress
#include "sys/loading.h"
#undef gProgress
/* menu_a.h declares Sprite_DrawPicture with a generic resource pointer;
   sys/sprite.h has the more precise SpriteRes pointer. This renderer only
   needs Sprite_DrawList, so give the unused declaration a private name. */
#define Sprite_DrawPicture Sprite_DrawPicture_SysSprite
#include "sys/sprite.h"
#undef Sprite_DrawPicture
#include "battle/col_c.h"
#include <stdio.h>

extern void Font_PrintAsciiAt(s32 x, s32 y, char *str);
extern void Font_PrintAt(s32 x, s32 y, u16 *str);
extern FontStyle gFontStyle;
extern int Port_PageAspectMilli(void);

#define DRAGONLR_ROSTER_DRAW_WIDTH 512.0f
#define DRAGONLR_ROSTER_DRAW_HEIGHT 448.0f
#define DRAGONLR_ROSTER_DRAW_GAP 1.5f
#define DRAGONLR_ROSTER_DRAW_MAX_SPRITES 512

/* One shared scratch list: the menu renderer is called once per frame. */
static LoadSprite sRosterDrawSprites[DRAGONLR_ROSTER_DRAW_MAX_SPRITES];

typedef struct DragonLRRosterDrawLayout {
    f32 cellWidth;
    f32 cellHeight;
    f32 gap;
    f32 gridX;
    f32 gridY;
    f32 gridWidth;
    f32 gridHeight;
    f32 visibleRows;
    f32 pageX;
    f32 pageScale;
} DragonLRRosterDrawLayout;

static void DragonLRRosterDraw_AddRect(s32 *count, f32 x0, f32 y0, f32 x1, f32 y1,
                                       s32 red, s32 green, s32 blue, s32 alpha) {
    LoadSprite *sprite;

    if (count == NULL || *count >= DRAGONLR_ROSTER_DRAW_MAX_SPRITES - 1 ||
        x1 <= x0 || y1 <= y0 || alpha <= 0) {
        return;
    }

    sprite = &sRosterDrawSprites[(*count)++];
    sprite->flags = LOAD_SPR_CLEAR;
    sprite->x0 = (s32)x0;
    sprite->y0 = (s32)y0;
    sprite->x1 = (s32)x1;
    sprite->y1 = (s32)y1;
    sprite->u0 = 0;
    sprite->v0 = 0;
    sprite->u1 = 0;
    sprite->v1 = 0;
    sprite->tex = 0;
    sprite->r = red;
    sprite->g = green;
    sprite->b = blue;
    sprite->a = alpha;
}

static void DragonLRRosterDraw_AddFrame(s32 *count, f32 x0, f32 y0, f32 x1, f32 y1,
                                        f32 thickness, s32 red, s32 green, s32 blue) {
    DragonLRRosterDraw_AddRect(count, x0, y0, x1, y0 + thickness,
                               red, green, blue, 0xFF);
    DragonLRRosterDraw_AddRect(count, x0, y1 - thickness, x1, y1,
                               red, green, blue, 0xFF);
    DragonLRRosterDraw_AddRect(count, x0, y0 + thickness, x0 + thickness, y1 - thickness,
                               red, green, blue, 0xFF);
    DragonLRRosterDraw_AddRect(count, x1 - thickness, y0 + thickness, x1, y1 - thickness,
                               red, green, blue, 0xFF);
}

static void DragonLRRosterDraw_MakeLayout(const DragonLRRosterView *view,
                                          DragonLRRosterDrawLayout *layout) {
    f32 rows;
    f32 aspect;
    f32 baseGap;
    f32 baseCellWidth;
    f32 baseGridWidth;
    f32 baseGridX;

    rows = view->visibleRows > 0
        ? (f32)view->visibleRows
        : (f32)DRAGONLR_ROSTER_GRID_SHARED_ROWS;

    /* Compose the roster on a centered 4:3 page, like the port's own menu screens.
       The renderer may widen menu coordinates for 16:9; pre-compensate X only so
       the roster keeps its physical proportions at every supported aspect ratio. */
    aspect = (f32)Port_PageAspectMilli() / 1000.0f;
    layout->pageScale = aspect > 0.0f ? (4.0f / 3.0f) / aspect : 1.0f;
    if (layout->pageScale > 1.0f) {
        layout->pageScale = 1.0f;
    }
    layout->pageX = (DRAGONLR_ROSTER_DRAW_WIDTH *
                     (1.0f - layout->pageScale)) * 0.5f;

    baseGap = DRAGONLR_ROSTER_DRAW_GAP;
    layout->visibleRows = rows;
    layout->gridHeight = DRAGONLR_ROSTER_DRAW_HEIGHT;
    layout->gridY = 0.0f;
    layout->cellHeight = layout->gridHeight / rows - baseGap;
    /* Keep the cell square on the final display, not merely in the stretched menu coordinates. */
    baseCellWidth = layout->cellHeight;
    baseGridWidth = (baseCellWidth + baseGap) *
                    (f32)view->gridColumns + baseGap;
    baseGridX = (DRAGONLR_ROSTER_DRAW_WIDTH - baseGridWidth) * 0.5f;

    layout->gap = baseGap * layout->pageScale;
    layout->cellWidth = baseCellWidth * layout->pageScale;
    layout->gridWidth = baseGridWidth * layout->pageScale;
    layout->gridX = layout->pageX + baseGridX * layout->pageScale;
}

static void DragonLRRosterDraw_CellLabel(s32 id, s32 x, s32 y) {
    char label[12];

    if (id == MCHR_CUSTOM) {
        snprintf(label, sizeof(label), "CUSTOM");
    } else if (id == MCHR_LOCKED) {
        snprintf(label, sizeof(label), "LOCK");
    } else {
        return;
    }
    Font_PrintAsciiAt(x, y, label);
}

/* Character chips are already loaded and relocated by CharSel_Init. Each
   character id selects one small sprite resource in the original chip pack. */
static void DragonLRRosterDraw_DrawThumbnail(const DragonLRRosterView *view,
                                              s32 id, f32 x, f32 y,
                                              f32 width, f32 height) {
    SpriteRes *res;
    LoadSprite sprites[2];
    LoadSprite *sprite = &sprites[0];
    u64 tex0;
    s32 texWidth;
    s32 texHeight;
    f32 drawWidth;
    f32 drawHeight;
    f32 drawX;
    f32 drawY;

    if (view == NULL || view->chipPack == NULL ||
        id < 0 || id >= MCHR_RANDOM) {
        return;
    }

    res = (SpriteRes *)MPACK_AT((u32 *)view->chipPack, id + 1);
    if (res == NULL || res->tex == NULL) {
        return;
    }

    /* Read the source texture's dimensions from GS TEX0 (TW / TH). */
    tex0 = res->tex[0].tex0;
    texWidth = 1 << ((tex0 >> 26) & 0x0F);
    texHeight = 1 << ((tex0 >> 30) & 0x0F);
    if (texWidth <= 0 || texHeight <= 0) {
        return;
    }

    /* The portrait occupies only the original 48x41 chip area inside
       its 64x64 texture; size the visible crop, not the padded texture. */
    if (texWidth < 56 || texHeight < 52) {
        return;
    }
    /* The classic selector stretches the original 48x41 portrait crop to the cell bounds. */
    drawWidth = width;
    drawHeight = height;
    drawX = x;
    drawY = y;

    memset(sprites, 0, sizeof(sprites));
    sprite->flags = LOAD_SPR_DRAW;
    sprite->x0 = (s32)drawX;
    sprite->y0 = (s32)drawY;
    sprite->x1 = (s32)(drawX + drawWidth);
    sprite->y1 = (s32)(drawY + drawHeight);
    /* Use a centered 41x41 square crop; preserve the established color/alpha modulation. */
    sprite->u0 = 11;
    sprite->v0 = 11;
    sprite->u1 = 52;
    sprite->v1 = 52;
    sprite->tex = 0;
    sprite->r = 0x80;
    sprite->g = 0x80;
    sprite->b = 0x80;
    sprite->a = 0x80;
    sprites[1].flags = LOAD_SPR_END;

    /* A one-entry list is enough: each fighter has its own source texture. */
    Sprite_DrawList(res, 0, 0, sprites);
}

static void DragonLRRosterDraw_DrawCells(const DragonLRRosterView *view,
                                          const DragonLRRosterDrawLayout *layout,
                                          s32 *spriteCount) {
    s32 visibleRow;
    s32 column;

    for (visibleRow = 0; visibleRow < (s32)layout->visibleRows; visibleRow++) {
        s32 row = view->topRow + visibleRow;

        for (column = 0; column < view->gridColumns; column++) {
            s32 index = DragonLRRosterGrid_CellIndex(row, column,
                                                      view->gridColumns);
            s32 id;
            f32 x;
            f32 y;
        
            if (index < 0 || index >= view->side[0].cellCount) {
                continue;
            }
            id = view->side[0].cells[index].id;
            if (id == MCHR_EMPTY) {
                continue;
            }

            x = layout->gridX + layout->gap +
                (f32)column * (layout->cellWidth + layout->gap);
            y = layout->gridY + (f32)visibleRow * (layout->cellHeight + layout->gap);

            /* Transparent cell: retain only the classic thin gold outline. */
            DragonLRRosterDraw_AddFrame(spriteCount, x, y,
                x + layout->cellWidth, y + layout->cellHeight,
                1.25f, 184, 150, 82);

        }
    }
}

static void DragonLRRosterDraw_DrawThumbnails(const DragonLRRosterView *view,
                                               const DragonLRRosterDrawLayout *layout) {
    s32 visibleRow;
    s32 column;

    for (visibleRow = 0; visibleRow < (s32)layout->visibleRows; visibleRow++) {
        s32 row = view->topRow + visibleRow;

        for (column = 0; column < view->gridColumns; column++) {
            s32 index = DragonLRRosterGrid_CellIndex(row, column, view->gridColumns);
            s32 id;
            f32 x;
            f32 y;

            if (index < 0 || index >= view->side[0].cellCount) {
                continue;
            }
            id = view->side[0].cells[index].id;
            if (id < 0 || id >= MCHR_RANDOM) {
                continue;
            }

            x = layout->gridX + layout->gap +
                (f32)column * (layout->cellWidth + layout->gap);
            y = layout->gridY + (f32)visibleRow * (layout->cellHeight + layout->gap);
            DragonLRRosterDraw_DrawThumbnail(view, id, x, y,
                layout->cellWidth, layout->cellHeight);
        }
    }
}

static void DragonLRRosterDraw_DrawLabels(const DragonLRRosterView *view,
                                           const DragonLRRosterDrawLayout *layout) {
    s32 visibleRow;
    s32 column;

    for (visibleRow = 0; visibleRow < (s32)layout->visibleRows; visibleRow++) {
        s32 row = view->topRow + visibleRow;

        for (column = 0; column < view->gridColumns; column++) {
            s32 index = DragonLRRosterGrid_CellIndex(row, column, view->gridColumns);
            s32 id;
            f32 x;
            f32 y;

            if (index < 0 || index >= view->side[0].cellCount) {
                continue;
            }
            id = view->side[0].cells[index].id;
            if (id == MCHR_EMPTY || id == MCHR_RANDOM) {
                continue;
            }
            x = layout->gridX + layout->gap +
                (f32)column * (layout->cellWidth + layout->gap);
            y = layout->gridY + (f32)visibleRow * (layout->cellHeight + layout->gap);
            DragonLRRosterDraw_CellLabel(id,
                (s32)(x + layout->cellWidth * 0.5f),
                (s32)(y + (layout->cellHeight - 10.0f) * 0.5f));
        }
    }
}

static void DragonLRRosterDraw_DrawCursor(const DragonLRRosterView *view,
                                           const DragonLRRosterDrawLayout *layout,
                                           s32 side, s32 *spriteCount,
                                           s32 sameCell) {
    DragonLRRosterGridRect rect;
    s32 index;
    f32 inset;

    index = view->side[side].cursorIndex;
    if (index < 0 || index >= view->side[0].cellCount) {
        return;
    }
    {
        s32 row = index / view->gridColumns - view->topRow;
        s32 column = index % view->gridColumns;
        if (row < 0 || row >= view->visibleRows) {
            return;
        }
        rect.x = layout->gridX + layout->gap + (f32)column * (layout->cellWidth + layout->gap);
        rect.y = layout->gridY + (f32)row * (layout->cellHeight + layout->gap);
        rect.width = layout->cellWidth;
        rect.height = layout->cellHeight;
    }

    /* Match the classic selector: a translucent player-color fill plus a bright outer frame. */
    inset = sameCell ? (side == 0 ? 0.5f : 2.5f) : 1.0f;
    if (side == 0) {
        DragonLRRosterDraw_AddRect(spriteCount, rect.x, rect.y,
            rect.x + rect.width, rect.y + rect.height, 0x70, 0xD8, 0xFF, 0x24);
        DragonLRRosterDraw_AddFrame(spriteCount,
            rect.x - inset, rect.y - inset,
            rect.x + rect.width + inset, rect.y + rect.height + inset,
            2.0f, 0x70, 0xD8, 0xFF);
    } else {
        DragonLRRosterDraw_AddRect(spriteCount, rect.x, rect.y,
            rect.x + rect.width, rect.y + rect.height, 0xF0, 0x38, 0x38, 0x24);
        DragonLRRosterDraw_AddFrame(spriteCount,
            rect.x - inset, rect.y - inset,
            rect.x + rect.width + inset, rect.y + rect.height + inset,
            2.0f, 0xF0, 0x38, 0x38);
    }
}

/* The character text resources use the same offset table as TextBox:
   line n begins at text + (((u32 *)text)[n + 1] & ~3).
   Keep the original UTF-16 string intact so Font_PrintAt can process glyphs and tags. */
static u16 *DragonLRRosterDraw_GetTextLine(void *resource, s32 line) {
    u32 *file = (u32 *)resource;
    u32 offset;

    if (file == NULL || line < 0 || line >= MCHR_RANDOM) {
        return NULL;
    }

    offset = file[line + 1] & ~3u;
    if (offset == 0) {
        return NULL;
    }

    return (u16 *)((u8 *)file + offset);
}

/* Item ids use the same offset-table text format, with a larger line range
   than the character-name resources. The ids come from the game's item set. */
static u16 *DragonLRRosterDraw_GetItemTextLine(void *resource, s32 line) {
    u32 *file = (u32 *)resource;
    u32 offset;

    if (file == NULL || line < 0 || line >= 0x400) {
        return NULL;
    }

    offset = file[line + 1] & ~3u;
    if (offset == 0) {
        return NULL;
    }

    return (u16 *)((u8 *)file + offset);
}

/* Keep the old selector's title/subtitle positions on the 512x448 menu frame. */
static s32 DragonLRRosterDraw_CustomizationSide(const DragonLRRosterView *view) {
    s32 side;

    if (view == NULL) {
        return -1;
    }
    for (side = 0; side < CHARSEL_SIDES; side++) {
        if (view->side[side].state == CHARSEL_ST_CUSTOM) {
            return side;
        }
    }
    return -1;
}

static void DragonLRRosterDraw_DrawCustomizationPanel(const DragonLRRosterView *view,
                                                       const DragonLRRosterDrawLayout *layout,
                                                       s32 side, s32 *spriteCount) {
    f32 scale = layout->pageScale;
    f32 left = layout->pageX + 126.0f * scale;
    f32 right = layout->pageX + 386.0f * scale;
    f32 top = 126.0f;
    f32 bottom = 322.0f;
    f32 rowTop = 177.0f;
    s32 selected = view->side[side].itemSet;
    s32 i;

    DragonLRRosterDraw_AddRect(spriteCount, layout->pageX, 0.0f,
        layout->pageX + DRAGONLR_ROSTER_DRAW_WIDTH * scale,
        DRAGONLR_ROSTER_DRAW_HEIGHT, 8, 10, 16, 0xA8);
    DragonLRRosterDraw_AddRect(spriteCount, left, top, right, bottom,
        16, 20, 30, 0xF0);
    DragonLRRosterDraw_AddFrame(spriteCount, left, top, right, bottom,
        2.0f, 184, 150, 82);

    for (i = 0; i < 4; i++) {
        f32 y = rowTop + (f32)i * 31.0f;
        if (i == selected) {
            DragonLRRosterDraw_AddRect(spriteCount, left + 12.0f * scale, y,
                right - 12.0f * scale, y + 25.0f, 82, 112, 150, 0xD8);
            DragonLRRosterDraw_AddFrame(spriteCount, left + 12.0f * scale, y,
                right - 12.0f * scale, y + 25.0f, 1.0f, 112, 190, 240);
        }
    }
}

static void DragonLRRosterDraw_DrawCharacterDetails(const DragonLRRosterView *view,
                                                    const DragonLRRosterDrawLayout *layout) {
    s32 side;

    if (view == NULL || view->nameText == NULL || view->formText == NULL) {
        return;
    }

    for (side = 0; side < CHARSEL_SIDES; side++) {
        s32 cursorIndex;
        s32 chara;
        s32 x;
        u16 *name;
        u16 *subtitle;

        /* Read the live roster cursor, not CharSelSide->chara, which is only
           updated when the player confirms the character. */
        cursorIndex = view->side[side].cursorIndex;
        if (cursorIndex < 0 || cursorIndex >= view->side[0].cellCount) {
            continue;
        }
        if (view->side[side].state == CHARSEL_ST_FORM ||
            view->side[side].state == CHARSEL_ST_DONE ||
            view->side[side].state == CHARSEL_ST_COLOR ||
            view->side[side].state == CHARSEL_ST_CUSTOM) {
            chara = view->side[side].character;
        } else {
            chara = view->side[side].cells[cursorIndex].id;
        }
        if (chara < 0 || chara >= MCHR_RANDOM) {
            continue;
        }

        name = DragonLRRosterDraw_GetTextLine((void *)view->nameText, chara);
        subtitle = DragonLRRosterDraw_GetTextLine((void *)view->formText, chara);
        x = (s32)(layout->pageX +
            (side == 0 ? 8.0f : 504.0f) * layout->pageScale);

        gFontStyle.scaleX = 0.78f * layout->pageScale;
        gFontStyle.scaleY = 0.78f;
        gFontStyle.scale = 1.0f;
        gFontStyle.color = 0xFFFFFFFF;
        gFontStyle.align = side == 0 ? FONT_ALIGN_LEFT : FONT_ALIGN_RIGHT;
        gFontStyle.shadowMode = FONT_SHADOW_DROP;
        gFontStyle.shadowColor = 0xC0000000;
        gFontStyle.shadowDx = 1;
        gFontStyle.shadowDy = 1;
        gFontStyle.clipX0 = (u16)layout->pageX;
        gFontStyle.clipY0 = 0;
        gFontStyle.clipX1 = (u16)(layout->pageX +
            DRAGONLR_ROSTER_DRAW_WIDTH * layout->pageScale);
        gFontStyle.clipY1 = (u16)DRAGONLR_ROSTER_DRAW_HEIGHT;
        if (name != NULL) {
            Font_PrintAt(x, 317, name);
        }

        if (subtitle != NULL) {
            gFontStyle.scaleX = 0.58f * layout->pageScale;
            gFontStyle.scaleY = 0.58f;
            gFontStyle.color = 0xFFFFD080;
            Font_PrintAt(x, 352, subtitle);
        }
    }
}


static void DragonLRRosterDraw_DrawTeam(const DragonLRRosterView *view) {
    FontStyle savedFontStyle = gFontStyle;
    s32 spriteCount = 0;
    s32 side;

    /* Team mode has two genuinely independent character grids. Keep each one
       in its own half of the 512x448 page rather than reusing the duel grid. */
    DragonLRRosterDraw_AddRect(&spriteCount, 0.0f, 0.0f, 512.0f, 448.0f,
                               7, 10, 18, 0xF4);
    sRosterDrawSprites[spriteCount].flags = LOAD_SPR_END;
    sRosterDrawSprites[spriteCount].a = 0;
    Sprite_DrawList(NULL, 0, 0, sRosterDrawSprites);
    spriteCount = 0;

    for (side = 0; side < 2; side++) {
        const DragonLRRosterSideView *sv = &view->side[side];
        f32 panelX = side == 0 ? 4.0f : 260.0f;
        f32 panelRight = panelX + 248.0f;
        f32 gridX = panelX + 13.0f;
        f32 gridY = 122.0f;
        f32 cell = 29.0f;
        f32 gap = 2.0f;
        f32 memberY = 260.0f;
        f32 memberX = panelX + 10.0f;
        f32 memberCell = 41.0f;
        f32 memberGap = 4.0f;
        s32 row;
        s32 col;
        s32 member;
        s32 formIndex;

        DragonLRRosterDraw_AddFrame(&spriteCount, panelX, 24.0f, panelRight,
                                    424.0f, 1.5f,
                                    side == 0 ? 80 : 184,
                                    side == 0 ? 170 : 150,
                                    side == 0 ? 240 : 82);

        gFontStyle.scaleX = 0.82f;
        gFontStyle.scaleY = 0.82f;
        gFontStyle.scale = 1.0f;
        gFontStyle.align = FONT_ALIGN_CENTER;
        gFontStyle.shadowMode = FONT_SHADOW_DROP;
        gFontStyle.shadowColor = 0xC0000000;
        gFontStyle.color = 0xFFFFFFFF;
        Font_PrintAsciiAt((s32)(panelX + 124.0f), 48,
                          side == 0 ? "TEAM 1" : "TEAM 2");

        /* Character currently under this side's cursor. */
        if (sv->character >= 0 && sv->character < MCHR_RANDOM) {
            u16 *name = DragonLRRosterDraw_GetTextLine((void *)view->nameText,
                                                       sv->character);
            u16 *subtitle = DragonLRRosterDraw_GetTextLine((void *)view->formText,
                                                           sv->character);
            gFontStyle.scaleX = 0.58f;
            gFontStyle.scaleY = 0.58f;
            if (name != NULL) {
                Font_PrintAt((s32)(panelX + 124.0f), 76, name);
            }
            if (subtitle != NULL) {
                gFontStyle.scaleX = 0.42f;
                gFontStyle.scaleY = 0.42f;
                Font_PrintAt((s32)(panelX + 124.0f), 96, subtitle);
            }
        }

        if (sv->state == TEAMSEL_ST_FORM && sv->formCount > 0) {
            f32 formCell = 30.0f;
            f32 formGap = 3.0f;
            f32 totalWidth = sv->formCount * formCell +
                             (sv->formCount - 1) * formGap;
            f32 formX = panelX + (248.0f - totalWidth) * 0.5f;

            gFontStyle.scaleX = 0.54f;
            gFontStyle.scaleY = 0.54f;
            gFontStyle.align = FONT_ALIGN_CENTER;
            gFontStyle.color = 0xFFFFD080;
            Font_PrintAsciiAt((s32)(panelX + 124.0f), 116,
                              "TRANSFORMACIONES");

            for (formIndex = 0; formIndex < sv->formCount; formIndex++) {
                s32 id = sv->forms[formIndex];
                f32 x = formX + formIndex * (formCell + formGap);
                f32 y = 137.0f;

                if (id >= 0 && id < MCHR_RANDOM) {
                    DragonLRRosterDraw_DrawThumbnail(view, id, x, y,
                                                      formCell, formCell);
                }
                if (formIndex == sv->form) {
                    DragonLRRosterDraw_AddRect(&spriteCount, x, y,
                        x + formCell, y + formCell,
                        side == 0 ? 80 : 240,
                        side == 0 ? 190 : 170,
                        side == 0 ? 255 : 90, 0x30);
                    DragonLRRosterDraw_AddFrame(&spriteCount, x - 2.0f, y - 2.0f,
                        x + formCell + 2.0f, y + formCell + 2.0f,
                        2.0f,
                        side == 0 ? 100 : 255,
                        side == 0 ? 210 : 190,
                        side == 0 ? 255 : 110);
                } else {
                    DragonLRRosterDraw_AddFrame(&spriteCount, x, y,
                        x + formCell, y + formCell, 0.9f, 184, 150, 82);
                }
            }

            gFontStyle.scaleX = 0.42f;
            gFontStyle.scaleY = 0.42f;
            gFontStyle.color = 0xFFFFFFFF;
            Font_PrintAsciiAt((s32)(panelX + 124.0f), 180,
                              "IZQ/DER: CAMBIAR  X: ELEGIR  TRIANGULO: VOLVER");
        } else if (sv->state == TEAMSEL_ST_PLATE) {
            s32 visiblePlates = sv->plateCount;
            s32 plateIndex;
            f32 optionCell = 34.0f;
            f32 optionGap = 7.0f;
            f32 totalWidth;
            f32 optionX;

            if (visiblePlates < 1) {
                visiblePlates = 1;
            }
            totalWidth = visiblePlates * optionCell +
                         (visiblePlates - 1) * optionGap;
            optionX = panelX + (248.0f - totalWidth) * 0.5f;

            gFontStyle.scaleX = 0.54f;
            gFontStyle.scaleY = 0.54f;
            gFontStyle.align = FONT_ALIGN_CENTER;
            gFontStyle.color = 0xFFFFD080;
            Font_PrintAsciiAt((s32)(panelX + 124.0f), 116,
                              "CONJUNTOS DE OBJETOS");

            for (plateIndex = 0; plateIndex < visiblePlates; plateIndex++) {
                f32 x = optionX + plateIndex * (optionCell + optionGap);
                f32 y = 137.0f;
                if (plateIndex == sv->itemSet) {
                    DragonLRRosterDraw_AddRect(&spriteCount, x, y,
                        x + optionCell, y + optionCell,
                        side == 0 ? 80 : 240,
                        side == 0 ? 190 : 170,
                        side == 0 ? 255 : 90, 0x30);
                    DragonLRRosterDraw_AddFrame(&spriteCount, x - 2.0f, y - 2.0f,
                        x + optionCell + 2.0f, y + optionCell + 2.0f,
                        2.0f,
                        side == 0 ? 100 : 255,
                        side == 0 ? 210 : 190,
                        side == 0 ? 255 : 110);
                } else {
                    DragonLRRosterDraw_AddFrame(&spriteCount, x, y,
                        x + optionCell, y + optionCell, 0.9f, 184, 150, 82);
                }
                gFontStyle.scaleX = 0.52f;
                gFontStyle.scaleY = 0.52f;
                gFontStyle.color = 0xFFFFFFFF;
                {
                    char plateNumber[4];
                    snprintf(plateNumber, sizeof(plateNumber), "%d", plateIndex);
                    Font_PrintAsciiAt((s32)(x + optionCell * 0.5f),
                                      (s32)(y + 12.0f), plateNumber);
                }
                gFontStyle.scaleX = 0.32f;
                gFontStyle.scaleY = 0.32f;
                Font_PrintAsciiAt((s32)(x + optionCell * 0.5f),
                                  (s32)(y + 27.0f),
                                  plateIndex == 0 ? "NORMAL" : "OBJ");
            }

            {
                char plateText[40];
                if (sv->itemSet == 0) {
                    snprintf(plateText, sizeof(plateText), "SIN OBJETOS");
                } else {
                    snprintf(plateText, sizeof(plateText), "CONJUNTO %d / %d",
                             sv->itemSet, sv->plateCount - 1);
                }
                gFontStyle.scaleX = 0.46f;
                gFontStyle.scaleY = 0.46f;
                gFontStyle.color = 0xFFFFFFFF;
                Font_PrintAsciiAt((s32)(panelX + 124.0f), 181, plateText);
            }
            gFontStyle.scaleX = 0.38f;
            gFontStyle.scaleY = 0.38f;
            gFontStyle.color = 0xFFFFFFFF;
            Font_PrintAsciiAt((s32)(panelX + 124.0f), 198,
                              "ARR/ABA: CAMBIAR  X: TRAJES");
            Font_PrintAsciiAt((s32)(panelX + 124.0f), 213,
                              "HACIA CENTRO: VER OBJETOS  TRIANGULO: VOLVER");
        } else if (sv->state == TEAMSEL_ST_COLOR) {
            s32 visibleColors = sv->colorCount;
            s32 firstColor = 0;
            s32 colorIndex;
            f32 optionCell = 29.0f;
            f32 optionGap = 5.0f;
            f32 totalWidth;
            f32 optionX;

            /* Show a compact window around the selected costume. */
            if (visibleColors > 7) {
                visibleColors = 7;
                firstColor = sv->costume - 3;
                if (firstColor < 0) {
                    firstColor = 0;
                }
                if (firstColor > sv->colorCount - visibleColors) {
                    firstColor = sv->colorCount - visibleColors;
                }
            }
            if (visibleColors < 0) {
                visibleColors = 0;
            }
            totalWidth = visibleColors * optionCell +
                         (visibleColors > 0 ? visibleColors - 1 : 0) * optionGap;
            optionX = panelX + (248.0f - totalWidth) * 0.5f;

            gFontStyle.scaleX = 0.54f;
            gFontStyle.scaleY = 0.54f;
            gFontStyle.align = FONT_ALIGN_CENTER;
            gFontStyle.color = 0xFFFFD080;
            Font_PrintAsciiAt((s32)(panelX + 124.0f), 116, "TRAJES");

            for (colorIndex = 0; colorIndex < visibleColors; colorIndex++) {
                s32 costumeIndex = firstColor + colorIndex;
                f32 x = optionX + colorIndex * (optionCell + optionGap);
                f32 y = 137.0f;

                if (costumeIndex == sv->costume) {
                    DragonLRRosterDraw_AddRect(&spriteCount, x, y,
                        x + optionCell, y + optionCell,
                        side == 0 ? 80 : 240,
                        side == 0 ? 190 : 170,
                        side == 0 ? 255 : 90, 0x30);
                    DragonLRRosterDraw_AddFrame(&spriteCount, x - 2.0f, y - 2.0f,
                        x + optionCell + 2.0f, y + optionCell + 2.0f,
                        2.0f,
                        side == 0 ? 100 : 255,
                        side == 0 ? 210 : 190,
                        side == 0 ? 255 : 110);
                } else {
                    DragonLRRosterDraw_AddFrame(&spriteCount, x, y,
                        x + optionCell, y + optionCell, 0.9f, 184, 150, 82);
                }
                {
                    char number[4];
                    snprintf(number, sizeof(number), "%d", costumeIndex + 1);
                    gFontStyle.scaleX = 0.72f;
                    gFontStyle.scaleY = 0.72f;
                    gFontStyle.color = 0xFFFFFFFF;
                    Font_PrintAsciiAt((s32)(x + optionCell * 0.5f),
                                      (s32)(y + 10.0f), number);
                }
            }

            {
                char costumeText[32];
                snprintf(costumeText, sizeof(costumeText), "TRAJE %d / %d",
                         sv->costume + 1, sv->colorCount);
                gFontStyle.scaleX = 0.46f;
                gFontStyle.scaleY = 0.46f;
                gFontStyle.color = 0xFFFFFFFF;
                Font_PrintAsciiAt((s32)(panelX + 124.0f), 174, costumeText);
            }
            gFontStyle.scaleX = 0.42f;
            gFontStyle.scaleY = 0.42f;
            gFontStyle.color = 0xFFFFFFFF;
            Font_PrintAsciiAt((s32)(panelX + 124.0f), 192,
                              "IZQ/DER: CAMBIAR  X: ELEGIR  TRIANGULO: VOLVER");
        } else if (sv->state == TEAMSEL_ST_PANEL && sv->panelItemIds != NULL) {
            f32 panelTop = 112.0f;
            f32 panelBottom = 250.0f;
            s32 itemRow;

            /* Cover the character reel with a modern item list while keeping
               the original ItemPanel_Input and TeamSel state machine active. */
            DragonLRRosterDraw_AddRect(&spriteCount, panelX + 7.0f, panelTop,
                                       panelRight - 7.0f, panelBottom,
                                       9, 15, 27, 0xF8);
            DragonLRRosterDraw_AddFrame(&spriteCount, panelX + 7.0f, panelTop,
                                        panelRight - 7.0f, panelBottom, 1.5f,
                                        side == 0 ? 80 : 184,
                                        side == 0 ? 170 : 150,
                                        side == 0 ? 240 : 82);

            gFontStyle.scaleX = 0.48f;
            gFontStyle.scaleY = 0.48f;
            gFontStyle.align = FONT_ALIGN_CENTER;
            gFontStyle.color = 0xFFFFD080;
            Font_PrintAsciiAt((s32)(panelX + 124.0f), 124, "OBJETOS EQUIPADOS");

            {
                char capacityText[40];
                snprintf(capacityText, sizeof(capacityText), "ESPACIOS %d / %d",
                         sv->panelUsed, sv->panelLimit);
                gFontStyle.scaleX = 0.36f;
                gFontStyle.scaleY = 0.36f;
                gFontStyle.color = 0xFFCFD8E8;
                Font_PrintAsciiAt((s32)(panelX + 124.0f), 137, capacityText);
            }

            gFontStyle.align = FONT_ALIGN_LEFT;
            for (itemRow = 0; itemRow < ITEMPANEL_ROWS; itemRow++) {
                f32 rowTop = 145.0f + (f32)itemRow * 11.0f;
                char fallbackName[32] = { 0 };
                u16 *itemName = NULL;
                const char *asciiName = NULL;

                if (sv->panelCursor == itemRow) {
                    DragonLRRosterDraw_AddRect(&spriteCount, panelX + 15.0f,
                        rowTop - 1.0f, panelRight - 15.0f, rowTop + 10.0f,
                        side == 0 ? 50 : 110, side == 0 ? 105 : 75,
                        side == 0 ? 170 : 45, 0xA0);
                    DragonLRRosterDraw_AddFrame(&spriteCount, panelX + 15.0f,
                        rowTop - 1.0f, panelRight - 15.0f, rowTop + 10.0f,
                        0.8f, side == 0 ? 100 : 255,
                        side == 0 ? 210 : 190, side == 0 ? 255 : 110);
                }

                gFontStyle.scaleX = 0.36f;
                gFontStyle.scaleY = 0.36f;
                gFontStyle.color = itemRow == ITEMPANEL_BACK
                    ? 0xFFFFD080 : 0xFFFFFFFF;
                if (itemRow == ITEMPANEL_BACK) {
                    asciiName = "VOLVER";
                } else if (itemRow < sv->panelCount) {
                    s32 itemId = sv->panelItemIds[itemRow];
                    if (itemId > 0) {
                        itemName = DragonLRRosterDraw_GetItemTextLine(
                            sv->itemNameText, itemId - 1);
                        if (itemName == NULL) {
                            snprintf(fallbackName, sizeof(fallbackName),
                                     "OBJETO %d", itemId);
                        }
                    } else {
                        asciiName = "VACIO";
                    }
                } else {
                    asciiName = "-";
                }

                if (itemName != NULL) {
                    Font_PrintAt((s32)(panelX + 23.0f), (s32)(rowTop + 7.0f),
                                 itemName);
                } else {
                    if (asciiName == NULL && fallbackName[0] != '\0') {
                        asciiName = fallbackName;
                    }
                    if (asciiName != NULL) {
                        Font_PrintAsciiAt((s32)(panelX + 23.0f),
                                          (s32)(rowTop + 7.0f),
                                          (char *)asciiName);
                    }
                }
            }

            gFontStyle.scaleX = 0.32f;
            gFontStyle.scaleY = 0.32f;
            gFontStyle.align = FONT_ALIGN_CENTER;
            gFontStyle.color = 0xFFFFFFFF;
            Font_PrintAsciiAt((s32)(panelX + 124.0f), 244,
                              "ARR/ABA: MOVER  X: DETALLES  TRIANGULO/CENTRO: VOLVER");
        } else {
            /* Each side gets its own viewport, cells and scroll position. */
            for (row = 0; row < sv->visibleRows; row++) {
                s32 sourceRow = sv->topRow + row;
                for (col = 0; col < sv->gridColumns; col++) {
                    s32 index = DragonLRRosterGrid_CellIndex(sourceRow, col,
                                                              sv->gridColumns);
                    s32 id;
                    f32 x = gridX + (f32)col * (cell + gap);
                    f32 y = gridY + (f32)row * (cell + gap);
                    if (index < 0 || index >= sv->cellCount || sv->cells == NULL) {
                        continue;
                    }
                    id = sv->cells[index].id;
                    if (id == MCHR_EMPTY) {
                        continue;
                    }
                    if (id >= 0 && id < MCHR_RANDOM) {
                        DragonLRRosterDraw_DrawThumbnail(view, id, x, y, cell, cell);
                    }
                    DragonLRRosterDraw_AddFrame(&spriteCount, x, y, x + cell, y + cell,
                                                0.9f, 184, 150, 82);
                    if (id == MCHR_CUSTOM || id == MCHR_LOCKED) {
                        DragonLRRosterDraw_CellLabel(id, (s32)(x + cell * 0.5f),
                                                      (s32)(y + 10.0f));
                    }
                }
            }
        }

        /* The grid cursor is shown only while editing a character. In TEAM
           state the cursor belongs to the selected-member strip instead. */
        if (sv->state != TEAMSEL_ST_TEAM && sv->state != TEAMSEL_ST_DONE &&
            sv->state != TEAMSEL_ST_FORM && sv->state != TEAMSEL_ST_COLOR &&
            sv->cursorIndex >= 0 && sv->gridColumns > 0) {
            s32 cursorRow = sv->cursorIndex / sv->gridColumns - sv->topRow;
            s32 cursorCol = sv->cursorIndex % sv->gridColumns;
            if (cursorRow >= 0 && cursorRow < sv->visibleRows) {
                f32 x = gridX + (f32)cursorCol * (cell + gap);
                f32 y = gridY + (f32)cursorRow * (cell + gap);
                DragonLRRosterDraw_AddRect(&spriteCount, x, y, x + cell, y + cell,
                                           side == 0 ? 80 : 240,
                                           side == 0 ? 190 : 170,
                                           side == 0 ? 255 : 90, 0x28);
                DragonLRRosterDraw_AddFrame(&spriteCount, x - 1.5f, y - 1.5f,
                                            x + cell + 1.5f, y + cell + 1.5f,
                                            2.0f,
                                            side == 0 ? 100 : 255,
                                            side == 0 ? 210 : 190,
                                            side == 0 ? 255 : 110);
            }
        }

        gFontStyle.scaleX = 0.52f;
        gFontStyle.scaleY = 0.52f;
        gFontStyle.color = 0xFFFFD080;
        Font_PrintAsciiAt((s32)(panelX + 124.0f), 226, "INTEGRANTES");

        for (member = 0; member < DRAGONLR_ROSTER_MEMBER_MAX; member++) {
            const DragonLRRosterMemberView *mv = &sv->members[member];
            f32 x = memberX + (f32)member * (memberCell + memberGap);
            f32 y = memberY;
            if (mv->character >= 0 && mv->character < MCHR_RANDOM) {
                DragonLRRosterDraw_DrawThumbnail(view, mv->character, x, y,
                                                  memberCell, memberCell);
            }
            DragonLRRosterDraw_AddFrame(&spriteCount, x, y,
                                        x + memberCell, y + memberCell,
                                        1.0f, 184, 150, 82);
            if (sv->state == TEAMSEL_ST_TEAM && sv->activeMember == member) {
                DragonLRRosterDraw_AddFrame(&spriteCount, x - 2.0f, y - 2.0f,
                                            x + memberCell + 2.0f,
                                            y + memberCell + 2.0f, 2.0f,
                                            side == 0 ? 100 : 255,
                                            side == 0 ? 210 : 190,
                                            side == 0 ? 255 : 110);
            }
            gFontStyle.scaleX = 0.42f;
            gFontStyle.scaleY = 0.42f;
            gFontStyle.color = 0xFFFFFFFF;
            Font_PrintAsciiAt((s32)(x + memberCell * 0.5f), 309,
                              member < sv->memberCount ? "OK" : "-");
        }

        gFontStyle.scaleX = 0.58f;
        gFontStyle.scaleY = 0.58f;
        gFontStyle.color = 0xFFFFFFFF;
        if (view->mode == DRAGONLR_ROSTER_MODE_DP) {
            char spentText[16];
            char limitText[16];
            s32 statusColor = sv->teamCost > view->dpMax
                ? 0xFFFF8080 : 0xFFFFFFFF;

            /* Keep spent points and the DP cap in a dedicated, high-visibility
               status strip above the character grid, rather than burying them
               below the team-member portraits. */
            DragonLRRosterDraw_AddRect(&spriteCount, panelX + 12.0f, 70.0f,
                                       panelRight - 12.0f, 118.0f,
                                       12, 19, 32, 0xF0);
            DragonLRRosterDraw_AddFrame(&spriteCount, panelX + 12.0f, 70.0f,
                                        panelRight - 12.0f, 118.0f, 1.2f,
                                        side == 0 ? 80 : 184,
                                        side == 0 ? 170 : 150,
                                        side == 0 ? 240 : 82);

            snprintf(spentText, sizeof(spentText), "%d", sv->teamCost);
            snprintf(limitText, sizeof(limitText), "%d", view->dpMax);
            gFontStyle.scaleX = 0.38f;
            gFontStyle.scaleY = 0.38f;
            gFontStyle.align = FONT_ALIGN_CENTER;
            gFontStyle.color = 0xFFFFD080;
            Font_PrintAsciiAt((s32)(panelX + 70.0f), 83, "DP GASTADOS");
            Font_PrintAsciiAt((s32)(panelX + 178.0f), 83, "LIMITE DP");

            gFontStyle.scaleX = 0.72f;
            gFontStyle.scaleY = 0.72f;
            gFontStyle.color = statusColor;
            Font_PrintAsciiAt((s32)(panelX + 70.0f), 104, spentText);
            gFontStyle.color = 0xFFFFFFFF;
            Font_PrintAsciiAt((s32)(panelX + 178.0f), 104, limitText);

            if (sv->canSelectCandidate == 0) {
                gFontStyle.scaleX = 0.34f;
                gFontStyle.scaleY = 0.34f;
                gFontStyle.color = 0xFFFF8080;
                Font_PrintAsciiAt((s32)(panelX + 124.0f), 114,
                                  "COSTO EXCEDIDO");
            }
        } else {
            char countText[32];
            snprintf(countText, sizeof(countText), "%d / %d",
                     sv->memberCount, DRAGONLR_ROSTER_MEMBER_MAX);
            Font_PrintAsciiAt((s32)(panelX + 124.0f), 354, countText);
        }

        if (sv->finishTeamSlot) {
            gFontStyle.color = 0xFFFFD080;
            Font_PrintAsciiAt((s32)(panelX + 124.0f), 390, "EQUIPO LISTO");
        }
    }

    if (spriteCount > 0) {
        sRosterDrawSprites[spriteCount].flags = LOAD_SPR_END;
        sRosterDrawSprites[spriteCount].a = 0;
        Sprite_DrawList(NULL, 0, 0, sRosterDrawSprites);
    }

    /* DP cost badges are drawn after the thumbnail/frame sprites so they
       remain legible on top of each character portrait. */
    if (view->mode == DRAGONLR_ROSTER_MODE_DP) {
        for (side = 0; side < 2; side++) {
            const DragonLRRosterSideView *sv = &view->side[side];
            f32 panelX = side == 0 ? 4.0f : 260.0f;
            f32 gridX = panelX + 13.0f;
            f32 gridY = 122.0f;
            f32 cell = 29.0f;
            f32 gap = 2.0f;
            s32 row;
            s32 col;

            if (sv->state != TEAMSEL_ST_GRID || sv->cells == NULL) {
                continue;
            }
            gFontStyle.scaleX = 0.38f;
            gFontStyle.scaleY = 0.38f;
            gFontStyle.align = FONT_ALIGN_CENTER;
            gFontStyle.color = 0xFFFFFFD0;
            gFontStyle.shadowMode = FONT_SHADOW_DROP;
            gFontStyle.shadowColor = 0xC0000000;
            gFontStyle.shadowDx = 1;
            gFontStyle.shadowDy = 1;
            for (row = 0; row < sv->visibleRows; row++) {
                s32 sourceRow = sv->topRow + row;
                for (col = 0; col < sv->gridColumns; col++) {
                    s32 index = DragonLRRosterGrid_CellIndex(sourceRow, col,
                                                              sv->gridColumns);
                    f32 x = gridX + (f32)col * (cell + gap);
                    f32 y = gridY + (f32)row * (cell + gap);
                    char costLabel[4];

                    if (index < 0 || index >= sv->cellCount || index >= 165 ||
                        sv->cellCosts[index] < 0) {
                        continue;
                    }
                    snprintf(costLabel, sizeof(costLabel), "%d",
                             sv->cellCosts[index]);
                    Font_PrintAsciiAt((s32)(x + cell * 0.5f),
                                      (s32)(y + cell - 7.0f), costLabel);
                }
            }
        }
    }
    gFontStyle = savedFontStyle;
}

void DragonLRRosterDraw_Draw(const DragonLRRosterView *view) {
    DragonLRRosterDrawLayout layout;
    FontStyle savedFontStyle;
    s32 spriteCount = 0;
    s32 cursor0;
    s32 cursor1;

    if (view == NULL) {
        return;
    }
    if (view->mode == DRAGONLR_ROSTER_MODE_TEAM ||
        view->mode == DRAGONLR_ROSTER_MODE_DP) {
        if (view->phase == DRAGONLR_ROSTER_PHASE_CHARACTERS) {
            s32 state0 = view->side[0].state;
            s32 state1 = view->side[1].state;
            s32 state0Supported = state0 == TEAMSEL_ST_GRID ||
                                  state0 == TEAMSEL_ST_FORM ||
                                  state0 == TEAMSEL_ST_PLATE ||
                                  state0 == TEAMSEL_ST_COLOR ||
                                  state0 == TEAMSEL_ST_PANEL ||
                                  state0 == TEAMSEL_ST_TEAM ||
                                  state0 == TEAMSEL_ST_DONE;
            s32 state1Supported = state1 == TEAMSEL_ST_GRID ||
                                  state1 == TEAMSEL_ST_FORM ||
                                  state1 == TEAMSEL_ST_PLATE ||
                                  state1 == TEAMSEL_ST_COLOR ||
                                  state1 == TEAMSEL_ST_PANEL ||
                                  state1 == TEAMSEL_ST_TEAM ||
                                  state1 == TEAMSEL_ST_DONE;
            if (state0Supported && state1Supported) {
                DragonLRRosterDraw_DrawTeam(view);
            }
        }
        return;
    }
    if (view->side[0].cells == NULL || view->side[0].cellCount <= 0 ||
        view->visibleRows <= 0 || view->gridColumns <= 0) {
        return;
    }

    DragonLRRosterDraw_MakeLayout(view, &layout);

    /* Draw portraits first; transparent cells and their gold frames overlay them. */
    DragonLRRosterDraw_DrawThumbnails(view, &layout);
    DragonLRRosterDraw_DrawCells(view, &layout, &spriteCount);

    cursor0 = view->side[0].cursorIndex;
    cursor1 = view->side[1].cursorIndex;
    DragonLRRosterDraw_DrawCursor(view, &layout, 0, &spriteCount,
                                  cursor0 >= 0 && cursor0 == cursor1);
    DragonLRRosterDraw_DrawCursor(view, &layout, 1, &spriteCount,
                                  cursor1 >= 0 && cursor0 == cursor1);

    {
        s32 customizationSide = DragonLRRosterDraw_CustomizationSide(view);
        if (customizationSide >= 0) {
            DragonLRRosterDraw_DrawCustomizationPanel(view, &layout, customizationSide, &spriteCount);
        }
    }

    if (spriteCount > 0) {
        sRosterDrawSprites[spriteCount].flags = LOAD_SPR_END;
        sRosterDrawSprites[spriteCount].a = 0;
        Sprite_DrawList(NULL, 0, 0, sRosterDrawSprites);
    }

    savedFontStyle = gFontStyle;
    gFontStyle.scaleX = 0.58f * layout.pageScale;
    gFontStyle.scaleY = 0.58f;
    gFontStyle.scale = 1.0f;
    gFontStyle.color = 0xFFFFFFFF;
    gFontStyle.align = FONT_ALIGN_CENTER;
    gFontStyle.shadowMode = FONT_SHADOW_DROP;
    gFontStyle.shadowColor = 0xC0000000;
    gFontStyle.shadowDx = 1;
    gFontStyle.shadowDy = 1;
    gFontStyle.clipX0 = (u16)layout.pageX;
    gFontStyle.clipY0 = 0;
    gFontStyle.clipX1 = (u16)(layout.pageX +
        DRAGONLR_ROSTER_DRAW_WIDTH * layout.pageScale);
    gFontStyle.clipY1 = (u16)DRAGONLR_ROSTER_DRAW_HEIGHT;
    {
        s32 customizationSide = DragonLRRosterDraw_CustomizationSide(view);
        if (customizationSide >= 0) {
            static char *option[4] = { "NORMAL", "PERSONALIZACION 1", "PERSONALIZACION 2", "PERSONALIZACION 3" };
            s32 i;
            gFontStyle.scaleX = 0.86f * layout.pageScale;
            gFontStyle.scaleY = 0.86f;
            gFontStyle.align = FONT_ALIGN_CENTER;
            gFontStyle.color = 0xFFFFFFFF;
            Font_PrintAsciiAt(256, 145, "PERSONALIZACION");
            gFontStyle.scaleX = 0.72f * layout.pageScale;
            gFontStyle.scaleY = 0.72f;
            for (i = 0; i < 4; i++) {
                gFontStyle.color = i == view->side[customizationSide].itemSet
                    ? 0xFFFFFFFF : 0xFFB8C0CC;
                Font_PrintAsciiAt(256, 185 + i * 31, option[i]);
            }
            gFontStyle.scaleX = 0.52f * layout.pageScale;
            gFontStyle.scaleY = 0.52f;
            gFontStyle.color = 0xFFFFD080;
            Font_PrintAsciiAt(256, 302, "X: ELEGIR   TRIANGULO: VOLVER");
        } else {
            DragonLRRosterDraw_DrawLabels(view, &layout);
            DragonLRRosterDraw_DrawCharacterDetails(view, &layout);
        }
    }
    gFontStyle = savedFontStyle;
}
