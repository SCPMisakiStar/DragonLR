#ifndef MENU_DRAGONLR_ROSTER_TEAM_H
#define MENU_DRAGONLR_ROSTER_TEAM_H

#include "types.h"

struct DragonLRRosterState;

void DragonLRRosterTeam_Init(const void *cells, s32 cellCount, s32 visibleRows);
void DragonLRRosterTeam_SetCursor(s32 side, s32 cellIndex);
s32 DragonLRRosterTeam_Move(s32 side, s32 direction);
s32 DragonLRRosterTeam_GetCursor(s32 side);
const struct DragonLRRosterState *DragonLRRosterTeam_GetState(void);

#endif
