#ifndef MENU_DRAGONLR_MODERN_ROSTER_H
#define MENU_DRAGONLR_MODERN_ROSTER_H

#include "types.h"

/* Two player previews share one scene and orbit camera; model loads are independent. */
s32 DragonLRModernRoster_PreviewInit(void);
void DragonLRModernRoster_PreviewSetMode(s32 split);
void DragonLRModernRoster_PreviewSetStage(s32 stage);
void DragonLRModernRoster_PreviewSetCharacter(s32 side, s32 chara, s32 costume, s32 damaged);
void DragonLRModernRoster_PreviewSetPlacement(s32 side, f32 screenX, f32 yaw, f32 scale, f32 yOffset);
void DragonLRModernRoster_PreviewUpdate(void);
void DragonLRModernRoster_PreviewDraw(void);
s32 DragonLRModernRoster_PreviewVisible(s32 side);
s32 DragonLRModernRoster_PreviewGetNodePositions(s32 side, s32 *nodeIds,
                                                        f32 *screenX, f32 *screenY,
                                                        s32 capacity);
void DragonLRModernRoster_PreviewTerm(void);

#endif
