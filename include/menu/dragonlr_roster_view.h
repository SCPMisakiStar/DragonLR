#ifndef MENU_DRAGONLR_ROSTER_VIEW_H
#define MENU_DRAGONLR_ROSTER_VIEW_H

#include "types.h"

/* Neutral presentation data shared by the modern roster renderer.
 * These structures describe what an original selector is currently doing;
 * they do not own input, validation, selection, or battle setup. */

#define DRAGONLR_ROSTER_MODE_1V1 0
#define DRAGONLR_ROSTER_MODE_TEAM 1
#define DRAGONLR_ROSTER_MODE_DP 2

#define DRAGONLR_ROSTER_PHASE_CHARACTERS 0
#define DRAGONLR_ROSTER_PHASE_STAGE 1
#define DRAGONLR_ROSTER_PHASE_MUSIC 2

#define DRAGONLR_ROSTER_MEMBER_MAX 5

typedef struct DragonLRRosterCellView {
    s32 id;
    s32 formCount;
    s32 form[7];
} DragonLRRosterCellView;

typedef struct DragonLRRosterMemberView {
    s32 character;
    s32 form;
    s32 costume;
    s32 itemSet;
    s32 cost;       /* -1 when the source selector does not expose a per-member cost */
    s32 confirmed;
    s32 gridIndex;
    const u16 *items;
} DragonLRRosterMemberView;

typedef struct DragonLRRosterSideView {
    s32 state;
    s32 cursorIndex;
    s32 cursorConfirmed;
    s32 gridColumns;
    s32 visibleRows;
    s32 topRow;
    s32 activeMember;
    s32 memberCount;
    s32 finishTeamSlot;
    s32 character;
    s32 form;
    s32 formCount;
    s32 forms[7];
    s32 costume;
    s32 itemSet;
    s32 teamCost;
    s32 candidateCost; /* -1 when unavailable */
    s32 canSelectCandidate; /* -1 when the source selector has no candidate validation */
    const DragonLRRosterCellView *cells;
    s32 cellCount;
    s32 cellCosts[165]; /* individual DP cost for each visible roster cell */
    s32 rowCount;
    s32 colorCount;
    s32 plateCount;
    const u16 *items;
    const u16 *panelItemIds;
    void *itemNameText;
    s32 panelCursor;
    s32 panelCount;
    s32 panelLimit;
    s32 panelUsed;
    DragonLRRosterMemberView members[DRAGONLR_ROSTER_MEMBER_MAX];
} DragonLRRosterSideView;

typedef struct DragonLRRosterView {
    s32 mode;
    s32 phase;
    s32 players;
    s32 activeSide;
    s32 gridColumns;
    s32 visibleRows;
    s32 topRow;
    s32 lastMovedSide;
    s32 dpMax;
    const void *chipPack;
    const void *nameText;
    const void *formText;
    DragonLRRosterSideView side[2];
} DragonLRRosterView;

/* Adapters only copy current selector state into a read-only presentation view. */
struct CharSel;
struct TeamSel;
struct DragonLRRosterState;
void DragonLRRosterView_FromCharSel(DragonLRRosterView *view, const struct CharSel *selector,
                                    const struct DragonLRRosterState *gridState);
void DragonLRRosterView_FromTeamSel(DragonLRRosterView *view, const struct TeamSel *selector,
                                    const struct DragonLRRosterState *gridState);

#endif
