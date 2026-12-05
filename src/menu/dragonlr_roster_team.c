#include "common.h"
#include "menu/dragonlr_roster_team.h"
#include "menu/dragonlr_roster_state.h"

/* TeamSel and 1v1 keep their own input engines; this module owns only the
   shared vertical viewport and the two independent Team/DP cursors. */
static DragonLRRosterState sTeamGridState;

void DragonLRRosterTeam_Init(const void *cells, s32 cellCount, s32 visibleRows)
{
    DragonLRRosterState_Init(&sTeamGridState, (const MChrCell *)cells,
                             cellCount, visibleRows);
}

void DragonLRRosterTeam_SetCursor(s32 side, s32 cellIndex)
{
    (void)DragonLRRosterState_SetCursor(&sTeamGridState, side, cellIndex);
}

s32 DragonLRRosterTeam_Move(s32 side, s32 direction)
{
    return DragonLRRosterState_Move(&sTeamGridState, side, direction);
}

s32 DragonLRRosterTeam_GetCursor(s32 side)
{
    return DragonLRRosterState_GetCursor(&sTeamGridState, side);
}

const struct DragonLRRosterState *DragonLRRosterTeam_GetState(void)
{
    return &sTeamGridState;
}
