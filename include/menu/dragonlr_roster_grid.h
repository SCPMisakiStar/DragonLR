#ifndef MENU_DRAGONLR_ROSTER_GRID_H
#define MENU_DRAGONLR_ROSTER_GRID_H

#include "common.h"

/*
 * Reusable grid core for DragonLR's modern character roster.
 * It owns only grid dimensions, row/index math and vertical viewport tracking.
 * Drawing, character data, cursors, transformations and confirmation stay outside.
 *
 * The viewport size is supplied by the caller, so the same 7-column grid can
 * show a compact set of rows or a larger shared view without changing its data.
 */
#define DRAGONLR_ROSTER_GRID_COLUMNS 7
#define DRAGONLR_ROSTER_GRID_COMPACT_ROWS 6
#define DRAGONLR_ROSTER_GRID_SHARED_ROWS 14

static s32 DragonLRRosterGrid_RowCount(s32 cellCount, s32 columns) {
    if (cellCount <= 0 || columns <= 0) {
        return 0;
    }
    return (cellCount + columns - 1) / columns;
}

static void DragonLRRosterGrid_KeepVisible(s32 *topRow, s32 activeRow,
                                            s32 totalRows, s32 visibleRows) {
    if (topRow == NULL || visibleRows <= 0) {
        return;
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
    return row * columns + column;
}

static s32 DragonLRRosterGrid_RowVisible(s32 row, s32 topRow, s32 visibleRows) {
    return row >= topRow && row < topRow + visibleRows;
}

#endif
