#ifndef MENU_DRAGONLR_MODERN_ROSTER_H
#define MENU_DRAGONLR_MODERN_ROSTER_H

#include "types.h"

/* Minimal 3D preview used by the modern character roster. */
s32 DragonLRModernRoster_PreviewInit(void);
void DragonLRModernRoster_PreviewSetCharacter(s32 chara, s32 costume, s32 damaged);
void DragonLRModernRoster_PreviewUpdate(void);
void DragonLRModernRoster_PreviewDraw(void);
void DragonLRModernRoster_PreviewTerm(void);

#endif
