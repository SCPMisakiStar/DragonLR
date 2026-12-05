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
    const DragonLRRosterSideView *gridSide = &view->side[0];
    s32 spriteCount = 0;
    s32 side;
    s32 row;
    s32 col;

    /* One shared vertical roster in the center; each player's information and
       active submenu stay in that player's own side panel. */
    DragonLRRosterDraw_AddRect(&spriteCount, 0.0f, 0.0f, 512.0f, 448.0f,
                               7, 10, 18, 0xF4);
    DragonLRRosterDraw_AddFrame(&spriteCount, 158.0f, 8.0f, 354.0f, 440.0f,
                                1.5f, 184, 150, 82);
    for (side = 0; side < 2; side++) {
        f32 panelX = side == 0 ? 3.0f : 356.0f;
        f32 panelRight = panelX + 153.0f;
        DragonLRRosterDraw_AddRect(&spriteCount, panelX, 8.0f, panelRight,
                                   440.0f, 10, 15, 27, 0xE8);
        DragonLRRosterDraw_AddFrame(&spriteCount, panelX, 8.0f, panelRight,
                                    440.0f, 1.3f,
                                    side == 0 ? 80 : 184,
                                    side == 0 ? 170 : 150,
                                    side == 0 ? 240 : 82);
    }
    sRosterDrawSprites[spriteCount].flags = LOAD_SPR_END;
    sRosterDrawSprites[spriteCount].a = 0;
    Sprite_DrawList(NULL, 0, 0, sRosterDrawSprites);
    spriteCount = 0;

    for (side = 0; side < 2; side++) {
        const DragonLRRosterSideView *sv = &view->side[side];
        f32 panelX = side == 0 ? 3.0f : 356.0f;
        f32 panelRight = panelX + 153.0f;
        f32 panelCenter = (panelX + panelRight) * 0.5f;
        f32 memberX = panelX + 8.0f;
        f32 memberCell = 24.0f;
        f32 memberGap = 4.0f;
        s32 member;
        s32 formIndex;

        gFontStyle.scaleX = 0.70f;
        gFontStyle.scaleY = 0.70f;
        gFontStyle.align = FONT_ALIGN_CENTER;
        gFontStyle.color = 0xFFFFD080;
        Font_PrintAsciiAt((s32)panelCenter, 25,
                          side == 0 ? "JUGADOR 1" : "JUGADOR 2");

        if (sv->character >= 0 && sv->character < MCHR_RANDOM) {
            u16 *name = DragonLRRosterDraw_GetTextLine((void *)view->nameText,
                                                       sv->character);
            u16 *subtitle = DragonLRRosterDraw_GetTextLine((void *)view->formText,
                                                           sv->character);
            gFontStyle.scaleX = 0.47f;
            gFontStyle.scaleY = 0.47f;
            gFontStyle.color = 0xFFFFFFFF;
            if (name != NULL) {
                Font_PrintAt((s32)panelCenter, 48, name);
            }
            if (subtitle != NULL) {
                gFontStyle.scaleX = 0.34f;
                gFontStyle.scaleY = 0.34f;
                gFontStyle.color = 0xFFFFD080;
                Font_PrintAt((s32)panelCenter, 64, subtitle);
            }
        }

        if (view->mode == DRAGONLR_ROSTER_MODE_DP) {
            char dpText[32];
            snprintf(dpText, sizeof(dpText), "DP %d / %d",
                     sv->teamCost, view->dpMax);
            gFontStyle.scaleX = 0.43f;
            gFontStyle.scaleY = 0.43f;
            gFontStyle.align = FONT_ALIGN_CENTER;
            gFontStyle.color = sv->teamCost > view->dpMax
                ? 0xFFFF8080 : 0xFFFFFFFF;
            Font_PrintAsciiAt((s32)panelCenter, 82, dpText);
        } else {
            char countText[32];
            snprintf(countText, sizeof(countText), "%d / %d",
                     sv->memberCount, DRAGONLR_ROSTER_MEMBER_MAX);
            gFontStyle.scaleX = 0.43f;
            gFontStyle.scaleY = 0.43f;
            gFontStyle.align = FONT_ALIGN_CENTER;
            gFontStyle.color = 0xFFFFFFFF;
            Font_PrintAsciiAt((s32)panelCenter, 82, countText);
        }

        /* Side-local submenus: the shared roster remains in the center. */
        if (sv->state == TEAMSEL_ST_FORM && sv->formCount > 0) {
            f32 formCell = 17.0f;
            f32 formGap = 2.0f;
            f32 totalWidth = sv->formCount * formCell +
                             (sv->formCount - 1) * formGap;
            f32 formX = panelX + (153.0f - totalWidth) * 0.5f;

            gFontStyle.scaleX = 0.43f;
            gFontStyle.scaleY = 0.43f;
            gFontStyle.align = FONT_ALIGN_CENTER;
            gFontStyle.color = 0xFFFFD080;
            Font_PrintAsciiAt((s32)panelCenter, 112, "TRANSFORMACIONES");
            for (formIndex = 0; formIndex < sv->formCount; formIndex++) {
                s32 id = sv->forms[formIndex];
                f32 x = formX + formIndex * (formCell + formGap);
                f32 y = 128.0f;
                if (id >= 0 && id < MCHR_RANDOM) {
                    DragonLRRosterDraw_DrawThumbnail(view, id, x, y,
                                                      formCell, formCell);
                }
                DragonLRRosterDraw_AddFrame(&spriteCount, x, y,
                    x + formCell, y + formCell, formIndex == sv->form ? 1.8f : 0.7f,
                    side == 0 ? 100 : 255, side == 0 ? 210 : 190,
                    side == 0 ? 255 : 110);
            }
            gFontStyle.scaleX = 0.34f;
            gFontStyle.scaleY = 0.34f;
            gFontStyle.color = 0xFFFFFFFF;
            Font_PrintAsciiAt((s32)panelCenter, 158, "IZQ/DER: CAMBIAR");
            Font_PrintAsciiAt((s32)panelCenter, 172, "X: ELEGIR  TRIANGULO: VOLVER");
        } else if (sv->state == TEAMSEL_ST_PLATE) {
            s32 option;
            s32 count = sv->plateCount > 4 ? 4 : sv->plateCount;
            f32 optionCell = 27.0f;
            f32 optionGap = 3.0f;
            f32 totalWidth;
            f32 optionX;

            if (count < 1) count = 1;
            totalWidth = count * optionCell + (count - 1) * optionGap;
            optionX = panelX + (153.0f - totalWidth) * 0.5f;
            gFontStyle.scaleX = 0.43f;
            gFontStyle.scaleY = 0.43f;
            gFontStyle.align = FONT_ALIGN_CENTER;
            gFontStyle.color = 0xFFFFD080;
            Font_PrintAsciiAt((s32)panelCenter, 112, "CONJUNTOS");
            for (option = 0; option < count; option++) {
                f32 x = optionX + option * (optionCell + optionGap);
                f32 y = 128.0f;
                DragonLRRosterDraw_AddFrame(&spriteCount, x, y,
                    x + optionCell, y + optionCell,
                    option == sv->itemSet ? 1.8f : 0.7f,
                    side == 0 ? 100 : 255, side == 0 ? 210 : 190,
                    side == 0 ? 255 : 110);
                gFontStyle.scaleX = 0.48f;
                gFontStyle.scaleY = 0.48f;
                gFontStyle.color = 0xFFFFFFFF;
                {
                    char number[4];
                    snprintf(number, sizeof(number), "%d", option);
                    Font_PrintAsciiAt((s32)(x + optionCell * 0.5f),
                                      (s32)(y + 17.0f), number);
                }
            }
            gFontStyle.scaleX = 0.33f;
            gFontStyle.scaleY = 0.33f;
            gFontStyle.color = 0xFFFFFFFF;
            Font_PrintAsciiAt((s32)panelCenter, 164,
                              sv->itemSet == 0 ? "SIN OBJETOS" : "CON OBJETOS");
            Font_PrintAsciiAt((s32)panelCenter, 180, "ARR/ABA: CAMBIAR");
            Font_PrintAsciiAt((s32)panelCenter, 194, "X: TRAJES  TRIANGULO: VOLVER");
            if (sv->itemSet > 0) {
                Font_PrintAsciiAt((s32)panelCenter, 208, "CENTRO: VER OBJETOS");
            }
        } else if (sv->state == TEAMSEL_ST_COLOR) {
            s32 count = sv->colorCount;
            s32 first = 0;
            s32 visible = count > 5 ? 5 : count;
            s32 option;
            f32 optionCell = 21.0f;
            f32 optionGap = 3.0f;
            f32 totalWidth;
            f32 optionX;

            if (visible < 0) visible = 0;
            if (count > visible) {
                first = sv->costume - visible / 2;
                if (first < 0) first = 0;
                if (first > count - visible) first = count - visible;
            }
            totalWidth = visible * optionCell +
                         (visible > 0 ? visible - 1 : 0) * optionGap;
            optionX = panelX + (153.0f - totalWidth) * 0.5f;
            gFontStyle.scaleX = 0.43f;
            gFontStyle.scaleY = 0.43f;
            gFontStyle.align = FONT_ALIGN_CENTER;
            gFontStyle.color = 0xFFFFD080;
            Font_PrintAsciiAt((s32)panelCenter, 112, "TRAJES");
            for (option = 0; option < visible; option++) {
                s32 costume = first + option;
                f32 x = optionX + option * (optionCell + optionGap);
                f32 y = 130.0f;
                DragonLRRosterDraw_AddFrame(&spriteCount, x, y,
                    x + optionCell, y + optionCell,
                    costume == sv->costume ? 1.8f : 0.7f,
                    side == 0 ? 100 : 255, side == 0 ? 210 : 190,
                    side == 0 ? 255 : 110);
                {
                    char number[4];
                    snprintf(number, sizeof(number), "%d", costume + 1);
                    gFontStyle.scaleX = 0.48f;
                    gFontStyle.scaleY = 0.48f;
                    gFontStyle.color = 0xFFFFFFFF;
                    Font_PrintAsciiAt((s32)(x + optionCell * 0.5f),
                                      (s32)(y + 14.0f), number);
                }
            }
            gFontStyle.scaleX = 0.34f;
            gFontStyle.scaleY = 0.34f;
            gFontStyle.color = 0xFFFFFFFF;
            {
                char costumeText[24];
                snprintf(costumeText, sizeof(costumeText), "%d / %d",
                         sv->costume + 1, count);
                Font_PrintAsciiAt((s32)panelCenter, 166, costumeText);
            }
            Font_PrintAsciiAt((s32)panelCenter, 184, "IZQ/DER: CAMBIAR");
            Font_PrintAsciiAt((s32)panelCenter, 198, "X: ELEGIR  TRIANGULO: VOLVER");
        } else if (sv->state == TEAMSEL_ST_CUSTOM) {
            gFontStyle.scaleX = 0.43f;
            gFontStyle.scaleY = 0.43f;
            gFontStyle.align = FONT_ALIGN_CENTER;
            gFontStyle.color = 0xFFFFD080;
            Font_PrintAsciiAt((s32)panelCenter, 112, "PERSONAJES GUARDADOS");
            if (sv->character >= 0 && sv->character < MCHR_RANDOM) {
                DragonLRRosterDraw_DrawThumbnail(view, sv->character,
                    panelCenter - 25.0f, 132.0f, 50.0f, 50.0f);
                DragonLRRosterDraw_AddFrame(&spriteCount,
                    panelCenter - 25.0f, 132.0f, panelCenter + 25.0f,
                    182.0f, 1.5f, side == 0 ? 100 : 255,
                    side == 0 ? 210 : 190, side == 0 ? 255 : 110);
            }
            gFontStyle.scaleX = 0.34f;
            gFontStyle.scaleY = 0.34f;
            gFontStyle.color = 0xFFFFFFFF;
            Font_PrintAsciiAt((s32)panelCenter, 202, "IZQ/DER: CAMBIAR");
            Font_PrintAsciiAt((s32)panelCenter, 216, "X: ELEGIR  TRIANGULO: VOLVER");
        } else if (sv->state == TEAMSEL_ST_PANEL && sv->panelItemIds != NULL) {
            s32 itemRow;
            gFontStyle.scaleX = 0.42f;
            gFontStyle.scaleY = 0.42f;
            gFontStyle.align = FONT_ALIGN_CENTER;
            gFontStyle.color = 0xFFFFD080;
            Font_PrintAsciiAt((s32)panelCenter, 112, "OBJETOS EQUIPADOS");
            {
                char capacityText[32];
                snprintf(capacityText, sizeof(capacityText), "%d / %d ESPACIOS",
                         sv->panelUsed, sv->panelLimit);
                gFontStyle.scaleX = 0.32f;
                gFontStyle.scaleY = 0.32f;
                gFontStyle.color = 0xFFFFFFFF;
                Font_PrintAsciiAt((s32)panelCenter, 128, capacityText);
            }
            gFontStyle.align = side == 0 ? FONT_ALIGN_LEFT : FONT_ALIGN_RIGHT;
            for (itemRow = 0; itemRow < ITEMPANEL_ROWS; itemRow++) {
                char fallback[24] = { 0 };
                u16 *itemName = NULL;
                const char *asciiName = NULL;
                f32 y = 146.0f + itemRow * 12.0f;
                s32 x = side == 0 ? (s32)(panelX + 8.0f) : (s32)(panelRight - 8.0f);
                if (itemRow == ITEMPANEL_BACK) {
                    asciiName = "VOLVER";
                } else if (itemRow < sv->panelCount && sv->panelItemIds[itemRow] > 0) {
                    itemName = DragonLRRosterDraw_GetItemTextLine(
                        sv->itemNameText, sv->panelItemIds[itemRow] - 1);
                    if (itemName == NULL) {
                        snprintf(fallback, sizeof(fallback), "OBJETO %d",
                                 sv->panelItemIds[itemRow]);
                    }
                } else if (itemRow < sv->panelCount) {
                    asciiName = "VACIO";
                } else {
                    asciiName = "-";
                }
                if (sv->panelCursor == itemRow) {
                    DragonLRRosterDraw_AddFrame(&spriteCount, panelX + 5.0f,
                        y - 9.0f, panelRight - 5.0f, y + 2.0f, 1.0f,
                        side == 0 ? 100 : 255, side == 0 ? 210 : 190,
                        side == 0 ? 255 : 110);
                }
                gFontStyle.scaleX = 0.30f;
                gFontStyle.scaleY = 0.30f;
                gFontStyle.color = 0xFFFFFFFF;
                if (itemName != NULL) {
                    Font_PrintAt(x, (s32)y, itemName);
                } else {
                    if (asciiName == NULL && fallback[0] != '\0') asciiName = fallback;
                    if (asciiName != NULL) Font_PrintAsciiAt(x, (s32)y, (char *)asciiName);
                }
            }
            gFontStyle.align = FONT_ALIGN_CENTER;
            gFontStyle.scaleX = 0.30f;
            gFontStyle.scaleY = 0.30f;
            Font_PrintAsciiAt((s32)panelCenter, 270, "X: DETALLES");
            Font_PrintAsciiAt((s32)panelCenter, 284, "TRIANGULO: VOLVER");
        }

        gFontStyle.scaleX = 0.42f;
        gFontStyle.scaleY = 0.42f;
        gFontStyle.align = FONT_ALIGN_CENTER;
        gFontStyle.color = 0xFFFFD080;
        Font_PrintAsciiAt((s32)panelCenter, 310, "INTEGRANTES");

        for (member = 0; member < DRAGONLR_ROSTER_MEMBER_MAX; member++) {
            const DragonLRRosterMemberView *mv = &sv->members[member];
            f32 x = memberX + member * (memberCell + memberGap);
            f32 y = 326.0f;
            if (mv->character >= 0 && mv->character < MCHR_RANDOM) {
                DragonLRRosterDraw_DrawThumbnail(view, mv->character, x, y,
                                                  memberCell, memberCell);
            }
            DragonLRRosterDraw_AddFrame(&spriteCount, x, y, x + memberCell,
                y + memberCell, sv->state == TEAMSEL_ST_TEAM &&
                sv->activeMember == member ? 1.8f : 0.7f,
                side == 0 ? 100 : 255, side == 0 ? 210 : 190,
                side == 0 ? 255 : 110);
            gFontStyle.scaleX = 0.32f;
            gFontStyle.scaleY = 0.32f;
            gFontStyle.color = 0xFFFFFFFF;
            Font_PrintAsciiAt((s32)(x + memberCell * 0.5f), 358,
                              mv->confirmed ? "OK" : "-");
        }

        if (sv->finishTeamSlot || sv->state == TEAMSEL_ST_DONE) {
            gFontStyle.scaleX = 0.42f;
            gFontStyle.scaleY = 0.42f;
            gFontStyle.color = 0xFFFFD080;
            Font_PrintAsciiAt((s32)panelCenter, 386, "EQUIPO LISTO");
        }
    }

    /* Draw the shared roster once, with one viewport followed by two cursors. */
    gFontStyle.scaleX = 0.55f;
    gFontStyle.scaleY = 0.55f;
    gFontStyle.align = FONT_ALIGN_CENTER;
    gFontStyle.color = 0xFFFFD080;
    Font_PrintAsciiAt(256, 27, "PERSONAJES");

    if (gridSide->cells != NULL) {
        f32 gridX = 168.0f;
        f32 gridY = 52.0f;
        f32 cell = 24.0f;
        f32 gap = 1.0f;

        for (row = 0; row < view->visibleRows; row++) {
            s32 sourceRow = view->topRow + row;
            for (col = 0; col < view->gridColumns; col++) {
                s32 index = DragonLRRosterGrid_CellIndex(sourceRow, col,
                                                          view->gridColumns);
                f32 x = gridX + col * (cell + gap);
                f32 y = gridY + row * (cell + gap);
                s32 id;
                if (index < 0 || index >= gridSide->cellCount) continue;
                id = gridSide->cells[index].id;
                if (id == MCHR_EMPTY) continue;
                if (id >= 0 && id < MCHR_RANDOM) {
                    DragonLRRosterDraw_DrawThumbnail(view, id, x, y, cell, cell);
                }
                DragonLRRosterDraw_AddFrame(&spriteCount, x, y, x + cell,
                    y + cell, 0.65f, 184, 150, 82);
                if (id == MCHR_CUSTOM || id == MCHR_LOCKED) {
                    DragonLRRosterDraw_CellLabel(id, (s32)(x + cell * 0.5f),
                                                  (s32)(y + 8.0f));
                }
            }
        }

        for (side = 0; side < 2; side++) {
            const DragonLRRosterSideView *sv = &view->side[side];
            s32 cursor = sv->cursorIndex;
            s32 cursorRow = cursor / view->gridColumns - view->topRow;
            s32 cursorCol = cursor % view->gridColumns;
            if (cursor >= 0 && cursorRow >= 0 &&
                cursorRow < view->visibleRows) {
                f32 x = gridX + cursorCol * (cell + gap);
                f32 y = gridY + cursorRow * (cell + gap);
                DragonLRRosterDraw_AddRect(&spriteCount, x, y, x + cell,
                    y + cell, side == 0 ? 80 : 240,
                    side == 0 ? 190 : 170, side == 0 ? 255 : 90, 0x28);
                DragonLRRosterDraw_AddFrame(&spriteCount,
                    x + (side == 0 ? -1.5f : 1.5f),
                    y + (side == 0 ? -1.5f : 1.5f),
                    x + cell + (side == 0 ? -1.5f : 1.5f),
                    y + cell + (side == 0 ? -1.5f : 1.5f),
                    1.8f, side == 0 ? 100 : 255,
                    side == 0 ? 210 : 190, side == 0 ? 255 : 110);
            }
        }
    }

    if (spriteCount > 0) {
        sRosterDrawSprites[spriteCount].flags = LOAD_SPR_END;
        sRosterDrawSprites[spriteCount].a = 0;
        Sprite_DrawList(NULL, 0, 0, sRosterDrawSprites);
    }

    if (view->mode == DRAGONLR_ROSTER_MODE_DP && gridSide->cells != NULL) {
        f32 gridX = 168.0f;
        f32 gridY = 52.0f;
        f32 cell = 24.0f;
        f32 gap = 1.0f;
        gFontStyle.scaleX = 0.31f;
        gFontStyle.scaleY = 0.31f;
        gFontStyle.align = FONT_ALIGN_CENTER;
        gFontStyle.color = 0xFFFFFFD0;
        gFontStyle.shadowMode = FONT_SHADOW_DROP;
        gFontStyle.shadowColor = 0xC0000000;
        gFontStyle.shadowDx = 1;
        gFontStyle.shadowDy = 1;
        for (row = 0; row < view->visibleRows; row++) {
            s32 sourceRow = view->topRow + row;
            for (col = 0; col < view->gridColumns; col++) {
                s32 index = DragonLRRosterGrid_CellIndex(sourceRow, col,
                                                          view->gridColumns);
                char costLabel[4];
                f32 x = gridX + col * (cell + gap);
                f32 y = gridY + row * (cell + gap);
                if (index < 0 || index >= gridSide->cellCount || index >= 165 ||
                    gridSide->cellCosts[index] < 0) continue;
                snprintf(costLabel, sizeof(costLabel), "%d",
                         gridSide->cellCosts[index]);
                Font_PrintAsciiAt((s32)(x + cell * 0.5f),
                                  (s32)(y + cell - 6.0f), costLabel);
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
                                  state0 == TEAMSEL_ST_PANEL_HELP ||
                                  state0 == TEAMSEL_ST_CUSTOM ||
                                  state0 == TEAMSEL_ST_TEAM ||
                                  state0 == TEAMSEL_ST_DONE;
            s32 state1Supported = state1 == TEAMSEL_ST_GRID ||
                                  state1 == TEAMSEL_ST_FORM ||
                                  state1 == TEAMSEL_ST_PLATE ||
                                  state1 == TEAMSEL_ST_COLOR ||
                                  state1 == TEAMSEL_ST_PANEL ||
                                  state1 == TEAMSEL_ST_PANEL_HELP ||
                                  state1 == TEAMSEL_ST_CUSTOM ||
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
