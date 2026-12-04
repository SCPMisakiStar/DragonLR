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
extern FontStyle gFontStyle;
extern CharSel *gCharSel;

#define DRAGONLR_ROSTER_DRAW_WIDTH 512.0f
#define DRAGONLR_ROSTER_DRAW_HEIGHT 448.0f
#define DRAGONLR_ROSTER_DRAW_GAP 1.5f
#define DRAGONLR_ROSTER_DRAW_MAX_SPRITES 216

/* One shared scratch list: the menu renderer is called once per frame. */
static LoadSprite sRosterDrawSprites[DRAGONLR_ROSTER_DRAW_MAX_SPRITES];

typedef struct DragonLRRosterDrawLayout {
    f32 cellWidth;
    f32 cellHeight;
    f32 gap;
    f32 gridX;
    f32 gridWidth;
    f32 visibleRows;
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

static void DragonLRRosterDraw_MakeLayout(const DragonLRRosterState *state,
                                          DragonLRRosterDrawLayout *layout) {
    f32 rows;

    rows = state->visibleRows > 0
        ? (f32)state->visibleRows
        : (f32)DRAGONLR_ROSTER_GRID_SHARED_ROWS;
    layout->gap = DRAGONLR_ROSTER_DRAW_GAP;
    layout->visibleRows = rows;
    layout->cellHeight = DRAGONLR_ROSTER_DRAW_HEIGHT / rows - layout->gap;
    layout->cellWidth = layout->cellHeight * (48.0f / 41.0f);
    layout->gridWidth = (layout->cellWidth + layout->gap) *
                        (f32)DRAGONLR_ROSTER_GRID_COLUMNS + layout->gap;
    layout->gridX = (DRAGONLR_ROSTER_DRAW_WIDTH - layout->gridWidth) * 0.5f;
}

static void DragonLRRosterDraw_CellLabel(s32 id, s32 x, s32 y) {
    char label[12];

    if (id == MCHR_CUSTOM) {
        snprintf(label, sizeof(label), "CUSTOM");
    } else if (id == MCHR_LOCKED) {
        snprintf(label, sizeof(label), "LOCK");
    } else {
        snprintf(label, sizeof(label), "%03d", (int)id);
    }
    Font_PrintAsciiAt(x, y, label);
}

static void DragonLRRosterDraw_DrawCells(const DragonLRRosterState *state,
                                          const DragonLRRosterDrawLayout *layout,
                                          s32 *spriteCount) {
    s32 visibleRow;
    s32 column;

    for (visibleRow = 0; visibleRow < (s32)layout->visibleRows; visibleRow++) {
        s32 row = state->topRow + visibleRow;

        for (column = 0; column < DRAGONLR_ROSTER_GRID_COLUMNS; column++) {
            s32 index = DragonLRRosterGrid_CellIndex(row, column,
                                                      DRAGONLR_ROSTER_GRID_COLUMNS);
            s32 id;
            f32 x;
            f32 y;
        
            if (index < 0 || index >= state->cellCount) {
                continue;
            }
            id = state->cells[index].id;
            if (id == MCHR_EMPTY || id == MCHR_RANDOM) {
                continue;
            }

            x = layout->gridX + layout->gap +
                (f32)column * (layout->cellWidth + layout->gap);
            y = (f32)visibleRow * (layout->cellHeight + layout->gap);

            if (id == MCHR_CUSTOM) {
                DragonLRRosterDraw_AddRect(spriteCount, x, y,
                    x + layout->cellWidth, y + layout->cellHeight,
                    54, 39, 19, 0xE8);
                DragonLRRosterDraw_AddRect(spriteCount, x, y,
                    x + layout->cellWidth, y + 1.5f,
                    255, 190, 70, 0xFF);
            } else if (id == MCHR_LOCKED) {
                DragonLRRosterDraw_AddRect(spriteCount, x, y,
                    x + layout->cellWidth, y + layout->cellHeight,
                    42, 48, 58, 0xE0);
                DragonLRRosterDraw_AddRect(spriteCount, x, y,
                    x + layout->cellWidth, y + 1.5f,
                    112, 124, 138, 0xFF);
            } else {
                DragonLRRosterDraw_AddRect(spriteCount, x, y,
                    x + layout->cellWidth, y + layout->cellHeight,
                    17, 34, 53, 0xE8);
                DragonLRRosterDraw_AddRect(spriteCount, x, y,
                    x + layout->cellWidth, y + 1.5f,
                    65, 119, 151, 0xD0);
            }

        }
    }
}

static void DragonLRRosterDraw_DrawLabels(const DragonLRRosterState *state,
                                           const DragonLRRosterDrawLayout *layout) {
    s32 visibleRow;
    s32 column;

    for (visibleRow = 0; visibleRow < (s32)layout->visibleRows; visibleRow++) {
        s32 row = state->topRow + visibleRow;

        for (column = 0; column < DRAGONLR_ROSTER_GRID_COLUMNS; column++) {
            s32 index = DragonLRRosterGrid_CellIndex(row, column,
                                                      DRAGONLR_ROSTER_GRID_COLUMNS);
            s32 id;
            f32 x;
            f32 y;

            if (index < 0 || index >= state->cellCount) {
                continue;
            }
            id = state->cells[index].id;
            if (id == MCHR_EMPTY || id == MCHR_RANDOM) {
                continue;
            }
            x = layout->gridX + layout->gap +
                (f32)column * (layout->cellWidth + layout->gap);
            y = (f32)visibleRow * (layout->cellHeight + layout->gap);
            DragonLRRosterDraw_CellLabel(id,
                (s32)(x + layout->cellWidth * 0.5f),
                (s32)(y + (layout->cellHeight - 10.0f) * 0.5f));
        }
    }
}

static void DragonLRRosterDraw_DrawCursor(const DragonLRRosterState *state,
                                           const DragonLRRosterDrawLayout *layout,
                                           s32 side, s32 *spriteCount,
                                           s32 sameCell) {
    DragonLRRosterGridRect rect;
    s32 index;
    f32 inset;

    index = DragonLRRosterState_GetCursor(state, side);
    if (index < 0 ||
        !DragonLRRosterState_GetCellRect(state, index,
            layout->gridX + layout->gap, 0.0f,
            layout->cellWidth, layout->cellHeight,
            layout->gap, layout->gap, &rect)) {
        return;
    }

    /* If both players point at one cell, show two nested, distinguishable frames. */
    inset = sameCell ? (side == 0 ? 0.5f : 2.5f) : 1.0f;
    if (side == 0) {
        DragonLRRosterDraw_AddFrame(spriteCount,
            rect.x - inset, rect.y - inset,
            rect.x + rect.width + inset, rect.y + rect.height + inset,
            1.5f, 75, 215, 255);
    } else {
        DragonLRRosterDraw_AddFrame(spriteCount,
            rect.x - inset, rect.y - inset,
            rect.x + rect.width + inset, rect.y + rect.height + inset,
            1.5f, 255, 83, 101);
    }
}

static void DragonLRRosterDraw_DrawScrollbar(const DragonLRRosterState *state,
                                               const DragonLRRosterDrawLayout *layout,
                                               s32 *spriteCount) {
    f32 trackX;
    f32 trackWidth;
    f32 trackHeight;
    f32 thumbHeight;
    f32 thumbY;
    s32 maxTop;

    if (state->rowCount <= (s32)layout->visibleRows) {
        return;
    }

    trackX = layout->gridX + layout->gridWidth + layout->gap;
    trackWidth = 3.5f;
    trackHeight = DRAGONLR_ROSTER_DRAW_HEIGHT;
    thumbHeight = trackHeight * layout->visibleRows / (f32)state->rowCount;
    if (thumbHeight < 14.0f) {
        thumbHeight = 14.0f;
    }
    maxTop = state->rowCount - (s32)layout->visibleRows;
    thumbY = maxTop > 0
        ? (trackHeight - thumbHeight) * (f32)state->topRow / (f32)maxTop
        : 0.0f;

    DragonLRRosterDraw_AddRect(spriteCount, trackX, 0.0f,
        trackX + trackWidth, trackHeight, 18, 27, 39, 0xD0);
    DragonLRRosterDraw_AddRect(spriteCount, trackX, thumbY,
        trackX + trackWidth, thumbY + thumbHeight, 205, 218, 230, 0xF0);
}


/* Read one UTF-16 line from the character-name resources. The modern roster only
   prints the Latin glyphs supported by Font_PrintAsciiAt; other code points are
   replaced with '?' rather than being passed as malformed byte sequences. */
static void DragonLRRosterDraw_ReadTextLine(char *out, s32 capacity, void *resource, s32 line) {
    u32 *file = (u32 *)resource;
    u32 offset;
    u16 *text;
    s32 length = 0;
    s32 inTag = 0;

    if (out == NULL || capacity <= 0) {
        return;
    }
    out[0] = 0;
    if (file == NULL || line < 0 || (u32)(line + 1) >= (file[1] >> 2)) {
        return;
    }

    offset = (file[line + 1] >> 2) << 2;
    if (offset == 0 || offset >= 0x200000) {
        return;
    }

    text = (u16 *)((u8 *)file + offset);
    if (text[0] != 0xFEFF) {
        return;
    }

    for (text++; *text != 0 && length < capacity - 1; text++) {
        u32 ch = *text;

        if (ch == '<') {
            inTag = 1;
            continue;
        }
        if (ch == '>') {
            inTag = 0;
            continue;
        }
        if (inTag) {
            continue;
        }
        if (ch >= 0xD800 && ch <= 0xDBFF) {
            if (text[1] >= 0xDC00 && text[1] <= 0xDFFF) {
                text++;
            }
            out[length++] = '?';
        } else if (ch >= 0xDC00 && ch <= 0xDFFF) {
            out[length++] = '?';
        } else if (ch >= 0x20 && ch <= 0x7E) {
            out[length++] = (char)ch;
        } else if (ch >= 0x80) {
            out[length++] = '?';
        }
    }
    out[length] = 0;
}

/* The old selector's split layout placed each player's name at the outer
   lower corners. Keep only those title/subtitle coordinates: x=8/504,
   title y=317, subtitle y=352 on the 512x448 menu frame. */
static void DragonLRRosterDraw_DrawCharacterDetails(const DragonLRRosterState *state) {
    s32 side;

    if (gCharSel == NULL || gCharSel->nameText == NULL || gCharSel->formText == NULL) {
        return;
    }

    for (side = 0; side < CHARSEL_SIDES; side++) {
        s32 index = DragonLRRosterState_GetCursor(state, side);
        s32 chara;
        s32 x;
        char name[128];
        char subtitle[128];

        if (index < 0 || index >= state->cellCount) {
            continue;
        }
        chara = state->cells[index].id;
        if (chara < 0 || chara >= MCHR_RANDOM) {
            continue;
        }

        DragonLRRosterDraw_ReadTextLine(name, sizeof(name), gCharSel->nameText, chara);
        DragonLRRosterDraw_ReadTextLine(subtitle, sizeof(subtitle), gCharSel->formText, chara);
        if (name[0] == 0) {
            continue;
        }

        x = side == 0 ? 8 : 504;
        gFontStyle.scaleX = 0.78f;
        gFontStyle.scaleY = 0.78f;
        gFontStyle.scale = 1.0f;
        gFontStyle.color = 0xFFFFFFFF;
        gFontStyle.align = side == 0 ? FONT_ALIGN_LEFT : FONT_ALIGN_RIGHT;
        gFontStyle.shadowMode = FONT_SHADOW_DROP;
        gFontStyle.shadowColor = 0xC0000000;
        gFontStyle.shadowDx = 1;
        gFontStyle.shadowDy = 1;
        gFontStyle.clipX0 = 0;
        gFontStyle.clipY0 = 0;
        gFontStyle.clipX1 = (u16)DRAGONLR_ROSTER_DRAW_WIDTH;
        gFontStyle.clipY1 = (u16)DRAGONLR_ROSTER_DRAW_HEIGHT;
        Font_PrintAsciiAt(x, 317, name);

        if (subtitle[0] != 0) {
            gFontStyle.scaleX = 0.58f;
            gFontStyle.scaleY = 0.58f;
            gFontStyle.color = 0xFFFFD080;
            Font_PrintAsciiAt(x, 352, subtitle);
        }
    }
}

void DragonLRRosterDraw_Draw(const DragonLRRosterState *state) {
    DragonLRRosterDrawLayout layout;
    FontStyle savedFontStyle;
    s32 spriteCount = 0;
    s32 cursor0;
    s32 cursor1;

    if (state == NULL || !state->initialized || state->cells == NULL ||
        state->cellCount <= 0 || state->visibleRows <= 0) {
        return;
    }

    DragonLRRosterDraw_MakeLayout(state, &layout);

    /* A subdued backing plate separates the new grid from the scene behind it. */
    DragonLRRosterDraw_AddRect(&spriteCount,
        layout.gridX, 0.0f,
        layout.gridX + layout.gridWidth, DRAGONLR_ROSTER_DRAW_HEIGHT,
        5, 12, 23, 0xA0);

    DragonLRRosterDraw_DrawCells(state, &layout, &spriteCount);
    DragonLRRosterDraw_DrawScrollbar(state, &layout, &spriteCount);

    cursor0 = DragonLRRosterState_GetCursor(state, 0);
    cursor1 = DragonLRRosterState_GetCursor(state, 1);
    DragonLRRosterDraw_DrawCursor(state, &layout, 0, &spriteCount,
                                  cursor0 >= 0 && cursor0 == cursor1);
    DragonLRRosterDraw_DrawCursor(state, &layout, 1, &spriteCount,
                                  cursor1 >= 0 && cursor0 == cursor1);

    if (spriteCount > 0) {
        sRosterDrawSprites[spriteCount].flags = LOAD_SPR_END;
        sRosterDrawSprites[spriteCount].a = 0;
        Sprite_DrawList(NULL, 0, 0, sRosterDrawSprites);
    }

    savedFontStyle = gFontStyle;
    gFontStyle.scaleX = 0.58f;
    gFontStyle.scaleY = 0.58f;
    gFontStyle.scale = 1.0f;
    gFontStyle.color = 0xFFFFFFFF;
    gFontStyle.align = FONT_ALIGN_CENTER;
    gFontStyle.shadowMode = FONT_SHADOW_DROP;
    gFontStyle.shadowColor = 0xC0000000;
    gFontStyle.shadowDx = 1;
    gFontStyle.shadowDy = 1;
    gFontStyle.clipX0 = 0;
    gFontStyle.clipY0 = 0;
    gFontStyle.clipX1 = (u16)DRAGONLR_ROSTER_DRAW_WIDTH;
    gFontStyle.clipY1 = (u16)DRAGONLR_ROSTER_DRAW_HEIGHT;
    DragonLRRosterDraw_DrawLabels(state, &layout);
    DragonLRRosterDraw_DrawCharacterDetails(state);
    gFontStyle = savedFontStyle;
}
