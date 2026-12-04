#ifndef MENU_DRAGONLR_ROSTER_DRAW_H
#define MENU_DRAGONLR_ROSTER_DRAW_H

#include "menu/dragonlr_roster_state.h"

#include "menu/dragonlr_roster_view.h"

/* Draw the shared roster from selector-neutral presentation data. */
void DragonLRRosterDraw_Draw(const DragonLRRosterState *state,
                             const DragonLRRosterView *view);

#endif
