#include "common.h"
#include "menu/dragonlr_roster_state.h"

static s32 DragonLRRosterState_CellSelectable(const DragonLRRosterState *state, s32 index) {
    s32 id;

    if (state == NULL || state->cells == NULL || index < 0 || index >= state->cellCount) {
        return 0;
    }
    id = state->cells[index].id;
    /* TeamSel keeps the original RANDOM cell; the 1v1 compact roster does not. */
    return id >= 0 && (id <= MCHR_RANDOM || id == MCHR_CUSTOM);
}

static s32 DragonLRRosterState_FirstSelectable(const DragonLRRosterState *state) {
    s32 i;

    for (i = 0; i < state->cellCount; i++) {
        if (DragonLRRosterState_CellSelectable(state, i)) {
            return i;
        }
    }
    return -1;
}

static void DragonLRRosterState_UpdateViewport(DragonLRRosterState *state) {
    s32 index;
    s32 row;

    if (state == NULL || state->lastMovedPlayer < 0 ||
        state->lastMovedPlayer >= CHARSEL_SIDES) {
        return;
    }
    index = state->player[state->lastMovedPlayer].cursorIndex;
    if (index < 0) {
        return;
    }
    row = index / DRAGONLR_ROSTER_GRID_COLUMNS;
    DragonLRRosterGrid_KeepVisible(&state->topRow, row, state->rowCount, state->visibleRows);
}

void DragonLRRosterState_Init(DragonLRRosterState *state, const MChrCell *cells,
                              s32 cellCount, s32 visibleRows) {
    s32 first;
    s32 i;

    if (state == NULL) {
        return;
    }
    memset(state, 0, sizeof(*state));
    state->cells = cells;
    state->cellCount = cellCount > 0 ? cellCount : 0;
    state->rowCount = DragonLRRosterGrid_RowCount(state->cellCount,
                                                   DRAGONLR_ROSTER_GRID_COLUMNS);
    state->visibleRows = visibleRows > 0 ? visibleRows : 1;
    state->lastMovedPlayer = 0;
    first = DragonLRRosterState_FirstSelectable(state);
    for (i = 0; i < CHARSEL_SIDES; i++) {
        state->player[i].cursorIndex = first;
        state->player[i].confirmed = 0;
    }
    state->initialized = 1;
    DragonLRRosterState_UpdateViewport(state);
}

s32 DragonLRRosterState_SetCursor(DragonLRRosterState *state, s32 player, s32 cellIndex) {
    if (state == NULL || !state->initialized || player < 0 || player >= CHARSEL_SIDES ||
        !DragonLRRosterState_CellSelectable(state, cellIndex)) {
        return 0;
    }
    state->player[player].cursorIndex = cellIndex;
    state->lastMovedPlayer = player;
    DragonLRRosterState_UpdateViewport(state);
    return 1;
}

static s32 DragonLRRosterState_FindHorizontal(const DragonLRRosterState *state,
                                               s32 row, s32 column, s32 step) {
    s32 i;

    for (i = 1; i < DRAGONLR_ROSTER_GRID_COLUMNS; i++) {
        s32 next = column + step * i;
        s32 index;

        while (next < 0) {
            next += DRAGONLR_ROSTER_GRID_COLUMNS;
        }
        while (next >= DRAGONLR_ROSTER_GRID_COLUMNS) {
            next -= DRAGONLR_ROSTER_GRID_COLUMNS;
        }
        index = DragonLRRosterGrid_CellIndex(row, next, DRAGONLR_ROSTER_GRID_COLUMNS);

        if (DragonLRRosterState_CellSelectable(state, index)) {
            return index;
        }
    }
    return -1;
}

static s32 DragonLRRosterState_FindVertical(const DragonLRRosterState *state,
                                             s32 row, s32 column, s32 step) {
    s32 r;

    for (r = 1; r <= state->rowCount; r++) {
        s32 nextRow = row + step * r;
        s32 index;
        s32 found;

        while (nextRow < 0) {
            nextRow += state->rowCount;
        }
        while (nextRow >= state->rowCount) {
            nextRow -= state->rowCount;
        }
        index = DragonLRRosterGrid_CellIndex(nextRow, column,
                                              DRAGONLR_ROSTER_GRID_COLUMNS);

        if (DragonLRRosterState_CellSelectable(state, index)) {
            return index;
        }
        found = DragonLRRosterState_FindHorizontal(state, nextRow, column, 1);
        if (found >= 0) {
            return found;
        }
    }
    return -1;
}

s32 DragonLRRosterState_Move(DragonLRRosterState *state, s32 player, s32 direction) {
    s32 current;
    s32 row;
    s32 column;
    s32 next = -1;

    if (state == NULL || !state->initialized || player < 0 || player >= CHARSEL_SIDES ||
        state->player[player].confirmed || state->rowCount <= 0) {
        return 0;
    }
    current = state->player[player].cursorIndex;
    if (!DragonLRRosterState_CellSelectable(state, current)) {
        return 0;
    }
    row = current / DRAGONLR_ROSTER_GRID_COLUMNS;
    column = current % DRAGONLR_ROSTER_GRID_COLUMNS;

    switch (direction) {
    case DRAGONLR_ROSTER_MOVE_LEFT:
        next = DragonLRRosterState_FindHorizontal(state, row, column, -1);
        break;
    case DRAGONLR_ROSTER_MOVE_RIGHT:
        next = DragonLRRosterState_FindHorizontal(state, row, column, 1);
        break;
    case DRAGONLR_ROSTER_MOVE_UP:
        next = DragonLRRosterState_FindVertical(state, row, column, -1);
        break;
    case DRAGONLR_ROSTER_MOVE_DOWN:
        next = DragonLRRosterState_FindVertical(state, row, column, 1);
        break;
    default:
        return 0;
    }
    if (next < 0 || next == current) {
        return 0;
    }
    state->player[player].cursorIndex = next;
    state->lastMovedPlayer = player;
    DragonLRRosterState_UpdateViewport(state);
    return 1;
}

s32 DragonLRRosterState_GetCursor(const DragonLRRosterState *state, s32 player) {
    if (state == NULL || !state->initialized || player < 0 || player >= CHARSEL_SIDES) {
        return -1;
    }
    return state->player[player].cursorIndex;
}

s32 DragonLRRosterState_GetTopRow(const DragonLRRosterState *state) {
    if (state == NULL || !state->initialized) {
        return 0;
    }
    return state->topRow;
}

void DragonLRRosterState_SetConfirmed(DragonLRRosterState *state, s32 player, s32 confirmed) {
    if (state == NULL || !state->initialized || player < 0 || player >= CHARSEL_SIDES) {
        return;
    }
    state->player[player].confirmed = confirmed != 0;
}

s32 DragonLRRosterState_IsConfirmed(const DragonLRRosterState *state, s32 player) {
    if (state == NULL || !state->initialized || player < 0 || player >= CHARSEL_SIDES) {
        return 0;
    }
    return state->player[player].confirmed;
}

s32 DragonLRRosterState_IsCellVisible(const DragonLRRosterState *state, s32 cellIndex) {
    s32 row;
    s32 visibleRow;
    s32 column;

    if (state == NULL || !state->initialized || cellIndex < 0 || cellIndex >= state->cellCount) {
        return 0;
    }
    row = cellIndex / DRAGONLR_ROSTER_GRID_COLUMNS;
    visibleRow = row - state->topRow;
    column = cellIndex % DRAGONLR_ROSTER_GRID_COLUMNS;
    return DragonLRRosterGrid_VisibleCellIndex(visibleRow, column, state->topRow,
                                                state->cellCount, state->visibleRows,
                                                DRAGONLR_ROSTER_GRID_COLUMNS) == cellIndex;
}

s32 DragonLRRosterState_GetCellRect(const DragonLRRosterState *state, s32 cellIndex,
                                    f32 originX, f32 originY, f32 cellWidth, f32 cellHeight,
                                    f32 gapX, f32 gapY, DragonLRRosterGridRect *rect) {
    if (state == NULL || !state->initialized) {
        return 0;
    }
    return DragonLRRosterGrid_GetCellRect(cellIndex, state->cellCount, state->topRow,
                                           state->visibleRows, DRAGONLR_ROSTER_GRID_COLUMNS,
                                           originX, originY, cellWidth, cellHeight,
                                           gapX, gapY, rect);
}
