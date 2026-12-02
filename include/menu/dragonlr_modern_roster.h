#ifndef MENU_DRAGONLR_MODERN_ROSTER_H
#define MENU_DRAGONLR_MODERN_ROSTER_H

#include "types.h"

/* Two player previews share one scene and orbit camera; model loads are independent. */
s32 DragonLRModernRoster_PreviewInit(void);
void DragonLRModernRoster_PreviewSetMode(s32 split);
void DragonLRModernRoster_PreviewSetCharacter(s32 side, s32 chara, s32 costume, s32 damaged);
void DragonLRModernRoster_PreviewSetPlacement(s32 side, f32 screenX, f32 yaw, f32 scale, f32 yOffset);
void DragonLRModernRoster_PreviewUpdate(void);
void DragonLRModernRoster_PreviewDraw(void);
s32 DragonLRModernRoster_PreviewVisible(s32 side);
/* Diagnostic measurements of the selected model's projected bounds before the fit multiplier. */
s32 DragonLRModernRoster_PreviewGetFit(s32 side, s32 *chara, f32 *width, f32 *height, f32 *factor);
s32 DragonLRModernRoster_PreviewGetOrigins(s32 side, f32 *originX, f32 *originY,
                                           f32 *rootX, f32 *rootY,
                                           f32 *bottomX, f32 *bottomY);
s32 DragonLRModernRoster_PreviewGetNodeMarkers(s32 side, s32 *nodeIds,
                                                        f32 *screenX, f32 *screenY,
                                                        s32 capacity);
s32 DragonLRModernRoster_PreviewGetScreenBounds(s32 side, f32 *left, f32 *top,
                                                 f32 *right, f32 *bottom);
void DragonLRModernRoster_PreviewTerm(void);

#endif
