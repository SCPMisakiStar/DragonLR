#ifndef MENU_DRAGONLR_ROSTER_GRID_H
#define MENU_DRAGONLR_ROSTER_GRID_H

#include "common.h"

/*
 * Reusable grid core for DragonLR's modern character roster.
 * It owns only grid dimensions, row/index math, visible-cell geometry and
 * vertical viewport tracking. Rendering and game-specific character data
 * stay outside this module.
 *
 * The viewport size is supplied by the caller, so the same 7-column grid can
 * show a compact set of rows or a larger shared view without changing its data.
 */
#define DRAGONLR_ROSTER_GRID_COLUMNS 7
#define DRAGONLR_ROSTER_GRID_COMPACT_ROWS 6
#define DRAGONLR_ROSTER_GRID_SHARED_ROWS 14

typedef struct DragonLRRosterGridRect {
    f32 x;
    f32 y;
    f32 width;
    f32 height;
} DragonLRRosterGridRect;

static s32 DragonLRRosterGrid_RowCount(s32 cellCount, s32 columns) {
    if (cellCount <= 0 || columns <= 0) {
        return 0;
    }
    return (cellCount + columns - 1) / columns;
}

static void DragonLRRosterGrid_KeepVisible(s32 *topRow, s32 activeRow,
                                            s32 totalRows, s32 visibleRows) {
    if (topRow == NULL || visibleRows <= 0 || totalRows <= 0) {
        return;
    }
    if (activeRow < 0) {
        activeRow = 0;
    }
    if (activeRow >= totalRows) {
        activeRow = totalRows - 1;
    }
    if (activeRow < *topRow) {
        *topRow = activeRow;
    }
    if (activeRow >= *topRow + visibleRows) {
        *topRow = activeRow - visibleRows + 1;
    }
    if (*topRow > totalRows - visibleRows) {
        *topRow = totalRows - visibleRows;
    }
    if (*topRow < 0) {
        *topRow = 0;
    }
}

static s32 DragonLRRosterGrid_CellIndex(s32 row, s32 column, s32 columns) {
    if (row < 0 || column < 0 || columns <= 0 || column >= columns) {
        return -1;
    }
    return row * columns + column;
}

static s32 DragonLRRosterGrid_RowVisible(s32 row, s32 topRow, s32 visibleRows) {
    return row >= topRow && row < topRow + visibleRows;
}

/* Convert a visible viewport coordinate into the original flat cell index. */
static s32 DragonLRRosterGrid_VisibleCellIndex(s32 visibleRow, s32 column,
                                                s32 topRow, s32 cellCount,
                                                s32 visibleRows, s32 columns) {
    s32 index;

    if (visibleRow < 0 || visibleRow >= visibleRows || topRow < 0 ||
        cellCount <= 0 || columns <= 0 || column < 0 || column >= columns) {
        return -1;
    }
    index = DragonLRRosterGrid_CellIndex(topRow + visibleRow, column, columns);
    return index >= 0 && index < cellCount ? index : -1;
}

/*
 * Calculate a cell's rectangle in the viewport's coordinate space.
 * Returns 0 when the cell is outside the current viewport or arguments are invalid.
 */
static s32 DragonLRRosterGrid_GetCellRect(s32 cellIndex, s32 cellCount,
                                          s32 topRow, s32 visibleRows, s32 columns,
                                          f32 originX, f32 originY,
                                          f32 cellWidth, f32 cellHeight,
                                          f32 gapX, f32 gapY,
                                          DragonLRRosterGridRect *rect) {
    s32 row;
    s32 column;

    if (rect == NULL || cellIndex < 0 || cellIndex >= cellCount ||
        topRow < 0 || visibleRows <= 0 || columns <= 0 ||
        cellWidth <= 0.0f || cellHeight <= 0.0f) {
        return 0;
    }
    row = cellIndex / columns;
    column = cellIndex % columns;
    if (!DragonLRRosterGrid_RowVisible(row, topRow, visibleRows)) {
        return 0;
    }
    rect->x = originX + (f32)column * (cellWidth + gapX);
    rect->y = originY + (f32)(row - topRow) * (cellHeight + gapY);
    rect->width = cellWidth;
    rect->height = cellHeight;
    return 1;
}

#endif
