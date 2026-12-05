#include "common.h"
#include "menu/dragonlr_roster_view.h"
#include "menu/menu_d.h"
#include "menu/menu_e.h"
#include "menu/menu_f.h"
#include "menu/menu_g.h"
#include "menu/dragonlr_roster_state.h"
#include "menu/dragonlr_roster_grid.h"

extern s32 ChrTbl_GetCost(s32 chara);


static void DragonLRRosterView_Clear(DragonLRRosterView *view)
{
    s32 side;
    s32 member;

    *view = (DragonLRRosterView){0};
    view->activeSide = -1;
    view->lastMovedSide = -1;
    view->dpMax = 0;

    for (side = 0; side < 2; side++) {
        view->side[side].cursorIndex = -1;
        view->side[side].activeMember = -1;
        view->side[side].character = -1;
        view->side[side].candidateCost = -1;
        view->side[side].canSelectCandidate = -1;

        for (member = 0; member < DRAGONLR_ROSTER_MEMBER_MAX; member++) {
            view->side[side].members[member].character = -1;
            view->side[side].members[member].cost = -1;
            view->side[side].members[member].gridIndex = -1;
        }
    }
}

void DragonLRRosterView_FromCharSel(DragonLRRosterView *view, const CharSel *selector,
                                    const DragonLRRosterState *gridState)
{
    s32 side;

    if (view == NULL) {
        return;
    }

    DragonLRRosterView_Clear(view);
    if (selector == NULL) {
        return;
    }

    view->mode = DRAGONLR_ROSTER_MODE_1V1;
    view->gridColumns = DRAGONLR_ROSTER_GRID_COLUMNS;
    view->players = selector->players;
    view->activeSide = selector->players == 1 ? -1 : selector->turn;
    view->phase = (selector->flags & CHARSEL_STAGE_PHASE)
        ? (selector->stage != NULL && selector->stage->state == CHARSEL_ST_BGM
            ? DRAGONLR_ROSTER_PHASE_MUSIC : DRAGONLR_ROSTER_PHASE_STAGE)
        : DRAGONLR_ROSTER_PHASE_CHARACTERS;
    view->chipPack = selector->chipPack;
    view->nameText = selector->nameText;
    view->formText = selector->formText;
    if (gridState != NULL && gridState->initialized) {
        view->visibleRows = gridState->visibleRows;
        view->topRow = gridState->topRow;
        view->lastMovedSide = gridState->lastMovedPlayer;
        view->side[0].cells = (const DragonLRRosterCellView *)gridState->cells;
        view->side[1].cells = (const DragonLRRosterCellView *)gridState->cells;
        view->side[0].cellCount = gridState->cellCount;
        view->side[1].cellCount = gridState->cellCount;
        view->side[0].rowCount = gridState->rowCount;
        view->side[1].rowCount = gridState->rowCount;
        view->side[0].cursorIndex = DragonLRRosterState_GetCursor(gridState, 0);
        view->side[1].cursorIndex = DragonLRRosterState_GetCursor(gridState, 1);
        view->side[0].cursorConfirmed = DragonLRRosterState_IsConfirmed(gridState, 0);
        view->side[1].cursorConfirmed = DragonLRRosterState_IsConfirmed(gridState, 1);
    }

    for (side = 0; side < 2; side++) {
        const CharSelSide *source = selector->side[side];
        DragonLRRosterSideView *target = &view->side[side];

        if (source == NULL) {
            continue;
        }

        target->state = source->state;
        target->gridColumns = MCHR_COLS;
        if (gridState == NULL || !gridState->initialized) {
            target->cursorIndex = source->row * MCHR_COLS + source->col;
        }
        target->activeMember = side;
        target->visibleRows = gridState != NULL && gridState->initialized
            ? gridState->visibleRows : selector->rows[side];
        target->topRow = gridState != NULL && gridState->initialized
            ? gridState->topRow : 0;
        target->memberCount = source->state == CHARSEL_ST_DONE ? 1 : 0;
        target->character = source->chara;
        target->form = source->form;
        target->costume = source->colorPlate;
        target->itemSet = source->customPlate;
        target->teamCost = 0;
        if (gridState == NULL || !gridState->initialized) {
            target->cells = (const DragonLRRosterCellView *)selector->cells[side];
            target->cellCount = selector->cellCount[side];
            target->rowCount = selector->rows[side];
            target->cursorConfirmed = source->state == CHARSEL_ST_DONE;
            if (selector->rows[side] > view->visibleRows) {
                view->visibleRows = selector->rows[side];
            }
        }
        target->colorCount = selector->colorCount[side];
        target->items = source->items.id;

        target->members[0].character = source->picked;
        target->members[0].form = source->form;
        target->members[0].costume = source->colorPlate;
        target->members[0].itemSet = source->customPlate;
        target->members[0].confirmed = source->state == CHARSEL_ST_DONE;
        target->members[0].gridIndex = source->picked >= 0
            ? source->row * MCHR_COLS + source->col : -1;
        target->members[0].items = source->items.id;
    }
}

void DragonLRRosterView_FromTeamSel(DragonLRRosterView *view, const TeamSel *selector,
                                    const DragonLRRosterState *gridState)
{
    s32 side;
    s32 member;
    s32 formIndex;

    if (view == NULL) {
        return;
    }

    DragonLRRosterView_Clear(view);
    if (selector == NULL) {
        return;
    }

    view->gridColumns = DRAGONLR_ROSTER_GRID_COLUMNS;
    view->mode = selector->battleType == 2
        ? DRAGONLR_ROSTER_MODE_DP
        : DRAGONLR_ROSTER_MODE_TEAM;
    view->players = selector->players;
    view->dpMax = selector->dpMax;
    view->chipPack = selector->chipPack;
    view->nameText = selector->nameText;
    view->formText = selector->formText;
    view->activeSide = selector->players == TEAMSEL_PLAYERS_TWO ? -1 : selector->base;
    view->lastMovedSide = view->activeSide;
    if (gridState != NULL && gridState->initialized) {
        view->visibleRows = gridState->visibleRows;
        view->topRow = gridState->topRow;
        view->lastMovedSide = gridState->lastMovedPlayer;
    }
    view->phase = (selector->flags & TEAMSEL_STAGE)
        ? (selector->stage != NULL && selector->stage->state == TEAMSEL_STAGE_BGM
            ? DRAGONLR_ROSTER_PHASE_MUSIC : DRAGONLR_ROSTER_PHASE_STAGE)
        : DRAGONLR_ROSTER_PHASE_CHARACTERS;

    for (side = 0; side < 2; side++) {
        const TeamSelSide *source = selector->side[side];
        DragonLRRosterSideView *target = &view->side[side];
        const TsMember *active = NULL;

        if (source == NULL) {
            continue;
        }

        target->state = source->state;
        target->gridColumns = TS_COLS;
        /* TeamSel's original two-row reel now feeds the shared 14-row viewport. */
        target->visibleRows = selector->rows[side] < 2 ? selector->rows[side] : 2;
        target->cursorConfirmed = source->cur < source->memberCount;
        target->activeMember = source->cur;
        target->finishTeamSlot = source->cur == TS_CUR_MENU;
        target->memberCount = source->memberCount;
        target->character = source->chara;
        target->teamCost = source->cost;
        target->cells = gridState != NULL && gridState->initialized
            ? (const DragonLRRosterCellView *)gridState->cells
            : (const DragonLRRosterCellView *)selector->cells[side];
        target->cellCount = gridState != NULL && gridState->initialized
            ? gridState->cellCount : selector->cellCount[side];
        target->rowCount = gridState != NULL && gridState->initialized
            ? gridState->rowCount : selector->rows[side];
        if (gridState != NULL && gridState->initialized) {
            target->cursorIndex = DragonLRRosterState_GetCursor(gridState, side);
            target->topRow = gridState->topRow;
            target->visibleRows = gridState->visibleRows;
        }
        if (view->mode == DRAGONLR_ROSTER_MODE_DP && selector->cells[side] != NULL) {
            s32 cellIndex;
            for (cellIndex = 0; cellIndex < target->cellCount && cellIndex < 165; cellIndex++) {
                s32 chara = selector->cells[side][cellIndex].id;
                target->cellCosts[cellIndex] = chara >= 0 && chara < TS_RANDOM
                    ? ChrTbl_GetCost(chara) : -1;
            }
        }
        if (target->visibleRows > view->visibleRows) {
            view->visibleRows = target->visibleRows;
        }
        if (source->cur >= 0 && source->cur < TS_MEMBER_MAX) {
            s32 activeRow = source->member[source->cur].row;
            if (gridState == NULL || !gridState->initialized) {
                target->cursorIndex = activeRow * TS_COLS + source->member[source->cur].col;
                target->topRow = activeRow >= target->visibleRows
                    ? activeRow - target->visibleRows + 1 : 0;
                if (target->topRow > target->rowCount - target->visibleRows) {
                    target->topRow = target->rowCount - target->visibleRows;
                }
                if (target->topRow < 0) {
                    target->topRow = 0;
                }
                if (view->activeSide == side) {
                    view->topRow = target->topRow;
                }
            }
        }
        target->colorCount = selector->colorCount[side];
        target->plateCount = selector->plateCount[side];

        if ((source->state == TEAMSEL_ST_PANEL ||
             source->state == TEAMSEL_ST_PANEL_HELP) &&
            gItemPanel[side] != NULL) {
            const ItemPanel *panel = gItemPanel[side];
            target->panelItemIds = panel->item.id;
            target->itemNameText = panel->text[2];
            target->panelCursor = panel->cursor;
            target->panelCount = panel->count;
            target->panelLimit = panel->limit;
            target->panelUsed = panel->used;
        }

        if (source->cur >= 0 && source->cur < TS_MEMBER_MAX) {
            active = &source->member[source->cur];
            target->cursorIndex = active->row * TS_COLS + active->col;
            target->form = active->form;
            target->costume = active->color;
            target->itemSet = active->plate;
            target->items = active->items.id;

            /* While the original selector is on the form reel, expose the
               available forms as neutral presentation data. Custom fighters
               use the separate custom-character grid. */
            if (source->state == TEAMSEL_ST_FORM) {
                const TsCell *formCell = NULL;
                s32 formCellIndex;

                if (source->flags & TEAMSEL_SIDE_CUSTOM) {
                    formCellIndex = active->customCol +
                                    active->customRow * TS_COLS;
                    if (formCellIndex >= 0 && formCellIndex < TS_CUSTOM_MAX) {
                        formCell = &selector->custom[side][formCellIndex];
                    }
                } else {
                    formCellIndex = active->col + active->row * TS_COLS;
                    if (selector->cells[side] != NULL &&
                        formCellIndex >= 0 &&
                        formCellIndex < selector->cellCount[side]) {
                        formCell = &selector->cells[side][formCellIndex];
                    }
                }

                if (formCell != NULL) {
                    target->formCount = formCell->formCount;
                    if (target->formCount > 7) {
                        target->formCount = 7;
                    }
                    for (formIndex = 0; formIndex < target->formCount; formIndex++) {
                        target->forms[formIndex] = formCell->form[formIndex];
                    }
                }
            }
        }

        if (view->mode == DRAGONLR_ROSTER_MODE_DP && source->chara >= 0) {
            target->canSelectCandidate = TeamSel_FitsDp(side, source->chara);
        }

        for (member = 0; member < TS_MEMBER_MAX; member++) {
            const TsMember *from = &source->member[member];
            DragonLRRosterMemberView *to = &target->members[member];

            to->character = from->chara;
            to->form = from->form;
            to->costume = from->color;
            to->itemSet = from->plate;
            to->items = from->items.id;
            to->confirmed = member < source->memberCount && from->chara >= 0;
            to->gridIndex = from->chara >= 0
                ? from->row * TS_COLS + from->col : -1;
        }
    }
}
