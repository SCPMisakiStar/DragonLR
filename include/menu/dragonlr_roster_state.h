#ifndef MENU_DRAGONLR_ROSTER_STATE_H
#define MENU_DRAGONLR_ROSTER_STATE_H

#include "menu/menu_d.h"
#include "menu/dragonlr_roster_grid.h"

/* Input directions accepted by DragonLRRosterState_Move. */
#define DRAGONLR_ROSTER_MOVE_LEFT  0
#define DRAGONLR_ROSTER_MOVE_RIGHT 1
#define DRAGONLR_ROSTER_MOVE_UP    2
#define DRAGONLR_ROSTER_MOVE_DOWN  3

typedef struct DragonLRRosterPlayerState {
    s32 cursorIndex; /* index in the one shared character list */
    s32 confirmed;   /* this player's choice is locked */
} DragonLRRosterPlayerState;

/*
 * Selection state for the modern shared roster.
 * Character data is shared; only the two player cursors/confirmation states differ.
 * The viewport is shared and follows the player who moved most recently.
 */
typedef struct DragonLRRosterState {
    const MChrCell *cells;
    s32 cellCount;
    s32 rowCount;
    s32 visibleRows;
    s32 topRow;
    s32 lastMovedPlayer;
    DragonLRRosterPlayerState player[CHARSEL_SIDES];
    s32 initialized;
} DragonLRRosterState;

void DragonLRRosterState_Init(DragonLRRosterState *state, const MChrCell *cells,
                              s32 cellCount, s32 visibleRows);
s32 DragonLRRosterState_SetCursor(DragonLRRosterState *state, s32 player, s32 cellIndex);
s32 DragonLRRosterState_Move(DragonLRRosterState *state, s32 player, s32 direction);
s32 DragonLRRosterState_GetCursor(const DragonLRRosterState *state, s32 player);
void DragonLRRosterState_SetConfirmed(DragonLRRosterState *state, s32 player, s32 confirmed);
s32 DragonLRRosterState_IsConfirmed(const DragonLRRosterState *state, s32 player);
s32 DragonLRRosterState_GetTopRow(const DragonLRRosterState *state);
s32 DragonLRRosterState_IsCellVisible(const DragonLRRosterState *state, s32 cellIndex);
s32 DragonLRRosterState_GetCellRect(const DragonLRRosterState *state, s32 cellIndex,
                                    f32 originX, f32 originY, f32 cellWidth, f32 cellHeight,
                                    f32 gapX, f32 gapY, DragonLRRosterGridRect *rect);

#endif
