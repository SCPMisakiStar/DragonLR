#include "common.h"
#include "battle/hud_a.h"
#include "battle/btl_tech_a.h"
#include "battle/btl_char_get.h"
#include "battle/hud_e.h"
#include "sys/heap.h"
#include "sys/mathf.h"

/*
 * HUD caption part. Source range 0x21BCA0-0x21C0E0.
 *
 * Two sprites from the fifth HUD sheet: texture 0 at the top of the screen (240, 19), and texture 1 at the
 * bottom left (0, 386) whose alpha pulses. Hud_Draw draws this part in the attract demo (battle mode 7) and,
 * with replay HUD mode 0, during a replay; the pulsing sprite is left out while a replay is played.
 *
 * Nodes: 0 root (child 1, no callbacks); 1 holds sprites 1 and 2 (HudCaption_Update / HudCaption_Draw).
 * Sprite 0 is allocated and never used.
 */

extern void *memset(void *dst, s32 c, u32 n);
extern s32 BtlGame_IsReplay(void); /* returns gBtlGameReplayActive */


/* The skill script pointer lives at battle object +0xBC (same field used by HudCombo_DrawText). */
typedef struct HudSkillPanelObj {
    u8 unk0[0xBC];
    void *skillScript;
} HudSkillPanelObj;

extern void BtlMenu_SetScript2(void *script);
extern u16 *BtlText_FindEntry(s32 n);
extern s32 Font_GetCmdCount(void);
extern void Font_Flush(s32 font);
extern void Font_PrintAt(s32 x, s32 y, u16 *str);
extern void Font_PushStyle(void);
extern void Font_PopStyle(void);
extern void Font_SetScale(f32 scale);
extern void Font_SetAlign(s32 align);
extern void Font_SetFlags(s32 flags);
extern void Font_SetColorRGBA(s32 r, s32 g, s32 b, s32 a);
extern void Font_SetShadowMode(s32 mode);
extern void Font_SetShadowColorRGBA(s32 r, s32 g, s32 b, s32 a);

/* Plain HUD sprites are used for the modern panel's translucent backing. */
extern void HudSprite_Show(HudSprite *spr, s32 show);
extern void HudSprite_SetColor(HudSprite *spr, s32 r, s32 g, s32 b, s32 a);
extern void HudSprite_InitPlain(HudSprite *spr, s32 r, s32 g, s32 b, s32 a);
extern void HudSprite_SetRect(HudSprite *spr, s32 x0, s32 x1, s32 y0, s32 y1);
extern void HudSprite_Move(HudSprite *spr, s32 dx, s32 dy);
extern void HudSprite_Draw(HudSprite *spr, HudRes *res, s32 additive);
extern void HudSprite_DrawAt(HudSprite *spr, HudRes *res, s32 additive, s32 tbp, s32 cbp);
extern void HudPrompt_ApplyIcon(HudESprite *spr, HudPromptIcon *icon);
extern void HudPrompt_ClearIconMark(s32 tex);
extern s32 BtlCharApi_GetButtonIcon(BtlTechChr *chr, s32 cmd);

#ifdef PORT
extern int Port_HudSwap(void);
extern void Port_GsMarker(s32 marker);
/* Same widescreen marker values used by the native combo HUD (hud_c_b.c). */
#define PORT_2D_LEFT 0x10
#define PORT_2D_RIGHT 0x11
#define HUD_SKILL_SCREEN(side) ((side) ^ Port_HudSwap())
#else
#define HUD_SKILL_SCREEN(side) (side)
#endif

/* Fallback labels are only used if the native controller icon sheet is unavailable. */
static u16 sHudSkillFallbackButtons[4][3] = {
    { 'O',0,0 }, { 'X',0,0 }, { 'T',0,0 }, { 'S',0,0 }
};
/* Button-bit indices used by the native prompt icon lookup. */
static const s32 sHudSkillButtonBits[4] = { 0, 1, 2, 3 };
/* Small frame-based transitions; HudSkillPanel_Draw is called once per rendered HUD frame. */
#define HUD_SKILL_PANEL_ANIM_STEPS 8
#define HUD_SKILL_PANEL_HOLD_FRAMES 90
#define HUD_SKILL_PANEL_EXIT_FRAMES 12
#define HUD_SKILL_PANEL_ROW_EXIT_DISTANCE 200
static s32 sHudSkillPanelAnim[2];
static s32 sHudSkillPanelAvailability[2][5];
static s32 sHudSkillPanelLastUsed[2] = { -1, -1 };
static s32 sHudSkillPanelUseTimer[2];
/* Prevent the full list from flashing back while the panel exits after a used skill. */
static s32 sHudSkillPanelAutoExit[2];
/* After a technique is accepted, keep the panel hidden until L1 is released and its exit finishes. */
static s32 sHudSkillPanelInputLock[2];
/* Per-player phase for the Ultimate's small electric flashes. */
static s32 sHudSkillPanelLightningPhase[2];

void HudSkillPanel_NotifyUse(void *fighter, s32 slot) {
#ifdef PORT
    s32 side;

    if (slot < 0 || slot >= 5) {
        return;
    }
    for (side = 0; side < 2; side++) {
        if ((void *)BtlChar_FindBySide(side) == fighter &&
            BtlCtrl_IsModernSkillPanelVisible(side)) {
            sHudSkillPanelLastUsed[side] = slot;
            sHudSkillPanelUseTimer[side] = HUD_SKILL_PANEL_HOLD_FRAMES;
            sHudSkillPanelInputLock[side] = 1;
            break;
        }
    }
#else
    (void)fighter;
    (void)slot;
#endif
}

/* Draw one controller icon using the same icon sheet and definitions as the native HUD prompts. */
static s32 HudSkillPanel_DrawButtonIcon(BtlTechChr *chr, s32 command, s32 x, s32 y, s32 alpha) {
#ifdef PORT
    HudESprite iconSpr;
    HudPromptIcon icon;
    s32 iconId;

    if (gHudPrompt == NULL || gHudPrompt->iconRes == NULL) {
        return 0;
    }
    iconId = BtlCharApi_GetButtonIcon(chr, command);
    if (iconId < 0) {
        return 0;
    }
    icon.icon = iconId;
    icon.frame = 0;
    icon.timer = 0;
    icon.mode = 0;
    icon.last = 0;
    icon.restart = 0;

    memset(&iconSpr, 0, sizeof(iconSpr));
    HudPrompt_ApplyIcon(&iconSpr, &icon);
    /*
     * HudPrompt_ApplyIcon sets the texture and UVs, but deliberately leaves
     * the sprite color untouched. Since this temporary sprite was zeroed,
     * its alpha stayed at 0 and made every icon invisible. Give it the same
     * white tint as the native HUD, applying the row's current alpha.
     */
    HudSprite_SetColor((HudSprite *)&iconSpr, 0x80, 0x80, 0x80, alpha);
    /* Scale the native icon with the panel's 10% size increase. */
    HudSprite_SetRect((HudSprite *)&iconSpr, 0, 20, 0, 20);
    HudSprite_Move((HudSprite *)&iconSpr, x, y);
    HudSprite_Show((HudSprite *)&iconSpr, 1);
    HudPrompt_ClearIconMark(iconSpr.tex);
    HudSprite_DrawAt((HudSprite *)&iconSpr, (HudRes *)gHudPrompt->iconRes, 0, 0x2A80, 0x2C90);
    return 1;
#else
    (void)chr;
    (void)command;
    (void)x;
    (void)y;
    (void)alpha;
    return 0;
#endif
}

/* Draw the R1 command as a compact native-HUD badge, without an external texture. */
static void HudSkillPanel_DrawR1Badge(s32 x, s32 y, s32 alpha) {
#ifdef PORT
    static const s32 widths[3] = { 17, 23, 23 };
    static const s32 heights[3] = { 3, 12, 3 };
    HudSprite strip;
    s32 band;
    s32 bandY = y;

    /* Compact dark R1 badge: no outer grey rim, with a subtle rounded silhouette. */
    for (band = 0; band < 3; band++) {
        s32 bandX = x + (23 - widths[band]) / 2;
        HudSprite_InitPlain(&strip, 22, 22, 24, alpha);
        HudSprite_SetRect(&strip, 0, widths[band], 0, heights[band]);
        HudSprite_Move(&strip, bandX, bandY);
        HudSprite_Show(&strip, 1);
        HudSprite_Draw(&strip, gHud->res[0], 0);
        bandY += heights[band];
    }

    {
        s32 font = Font_GetCmdCount();
        static u16 label[3] = { 'R', '1', 0 };
        Font_PushStyle();
        Font_SetFlags(1);
        Font_SetScale(0.638f);
        Font_SetAlign(1);
        Font_SetColorRGBA(255, 255, 255, alpha);
        Font_SetShadowMode(2);
        Font_SetShadowColorRGBA(0, 0, 0, alpha);
        Font_PrintAt(x + 11, y + 2, label);
        Font_PopStyle();
        Font_Flush(font);
    }
#else
    (void)x;
    (void)y;
    (void)alpha;
#endif
}

/* Brighter, denser lightning arcs across the Ultimate gradient while it is usable. */
static void HudSkillPanel_DrawUltimateLightning(s32 x, s32 y, s32 alpha, s32 phase) {
#ifdef PORT
    /* Five independent jagged bolts, each built from five visible segments. */
    static const s32 dx[5] = { 0, 5, 1, 7, 3 };
    static const s32 dy[5] = { 0, 3, 7, 10, 14 };
    static const s32 widths[5] = { 4, 5, 4, 5, 4 };
    static const s32 heights[5] = { 5, 4, 5, 4, 5 };
    HudSprite spark;
    s32 bolt;

    for (bolt = 0; bolt < 5; bolt++) {
        s32 segment;
        s32 travel = (phase * (bolt % 2 ? 2 : 1) + bolt * 13) % 34;
        s32 bx = x + 20 + bolt * 34 + travel - 17;
        s32 by = y + ((bolt * 3 + phase / 3) % 5) - 2;
        s32 pulse = 190 + ((phase + bolt * 3) % 6) * 11;
        s32 boltAlpha = (alpha * pulse) / 255;

        for (segment = 0; segment < 5; segment++) {
            HudSprite_InitPlain(&spark, 245, 252, 255, boltAlpha);
            HudSprite_SetRect(&spark, 0, widths[segment], 0, heights[segment]);
            HudSprite_Move(&spark, bx + dx[segment], by + dy[segment]);
            HudSprite_Show(&spark, 1);
            HudSprite_Draw(&spark, gHud->res[0], 0);
        }

        /* Short side branch makes the bolt read as electricity, not a dotted line. */
        if ((phase + bolt * 2) % 3 != 0) {
            HudSprite_InitPlain(&spark, 205, 235, 255, (boltAlpha * 3) / 4);
            HudSprite_SetRect(&spark, 0, 3, 0, 5);
            HudSprite_Move(&spark, bx + 4, by + 5);
            HudSprite_Show(&spark, 1);
            HudSprite_Draw(&spark, gHud->res[0], 0);
        }
    }
#else
    (void)x;
    (void)y;
    (void)alpha;
    (void)phase;
#endif
}

/* Draws the modern skill panel with a short slide/fade and per-entry availability transitions. */
void HudSkillPanel_Draw(void) {
#ifdef PORT
    s32 side;

    if (gHud == NULL || gHud->res[0] == NULL) {
        return;
    }

    for (side = 0; side < 2; side++) {
        HudSkillPanelObj *obj;
        BtlTechChr *chr;
        s32 held;
        s32 useTimer;
        s32 visible;
        s32 showingUsedSkill;
        s32 panelVisible;
        s32 anim;
        held = BtlCtrl_IsModernSkillPanelHeld(side);
        useTimer = sHudSkillPanelUseTimer[side];
        if (sHudSkillPanelInputLock[side] && !held && useTimer < 0 && sHudSkillPanelAnim[side] == 0) {
            sHudSkillPanelInputLock[side] = 0;
        }
        visible = !sHudSkillPanelInputLock[side] && BtlCtrl_IsModernSkillPanelVisible(side);
        showingUsedSkill = (useTimer >= 0 && sHudSkillPanelLastUsed[side] >= 0);
        panelVisible = visible || showingUsedSkill;
        anim = sHudSkillPanelAnim[side];
        s32 textAlpha;
        s32 screenRight;
        s32 x;
        s32 y;
        s32 i;
        s32 font;

        if (visible) {
            sHudSkillPanelAutoExit[side] = 0;
        }
        if (panelVisible) {
            anim += 2;
        } else {
            anim -= 2;
        }
        if (anim < 0) anim = 0;
        if (anim > HUD_SKILL_PANEL_ANIM_STEPS) anim = HUD_SKILL_PANEL_ANIM_STEPS;
        sHudSkillPanelAnim[side] = anim;

        if (sHudSkillPanelUseTimer[side] > 0) {
            sHudSkillPanelUseTimer[side]--;
        }
        useTimer = sHudSkillPanelUseTimer[side];
        showingUsedSkill = (useTimer >= 0 && sHudSkillPanelLastUsed[side] >= 0);
        if (anim == 0) {
            sHudSkillPanelAutoExit[side] = 0;
            continue;
        }
        /*
         * Once the used-row animation has finished, let the panel itself slide
         * off-screen without drawing the ordinary rows again for a frame.
         */
        if (sHudSkillPanelAutoExit[side] && !visible) {
            continue;
        }

        obj = (HudSkillPanelObj *)BtlCtrl_GetObj(side);
        chr = (BtlTechChr *)BtlChar_FindBySide(side);
        if (obj == NULL || obj->skillScript == NULL || chr == NULL) {
            sHudSkillPanelAnim[side] = 0;
            continue;
        }

        textAlpha = (0x80 * anim) / HUD_SKILL_PANEL_ANIM_STEPS;

        /*
         * Anchor the panel to its screen edge and slide it horizontally.
         * P1 enters from the right; P2 enters from the left. At anim == 0,
         * the full 188px panel is outside the viewport; at full animation
         * it reaches its normal edge-aligned position.
         */
        screenRight = HUD_SKILL_SCREEN(side);
        x = screenRight ? (512 - 207) : -9;
        x += (screenRight ? 1 : -1) *
             (207 * (HUD_SKILL_PANEL_ANIM_STEPS - anim)) /
             HUD_SKILL_PANEL_ANIM_STEPS;
        y = 448 - 132;

        BtlMenu_SetScript2(obj->skillScript);
        for (i = 0; i < 5; i++) {
            static const s32 displaySlots[5] = { 2, 3, 0, 1, 4 };
            s32 slot = displaySlots[i];
            s32 available = BtlCtrl_CanUseSkillPanelEntry(side, slot);
            s32 availAnim = sHudSkillPanelAvailability[side][slot];
            s32 rowY = y + 32 + i * 20;
            s32 rowColor;
            s32 rowAlpha = textAlpha;
            s32 rowOffset = 0;
            s32 rowFade = HUD_SKILL_PANEL_EXIT_FRAMES;
            s32 exitProgress = 0;
            s32 outward = screenRight ? 1 : -1;

            /*
             * Once a technique is queued, send every other row outward immediately.
             * Keep the selected row in place for two seconds, then send it out using
             * the same short horizontal fade.
             */
            if (showingUsedSkill) {
                if (slot != sHudSkillPanelLastUsed[side]) {
                    exitProgress = HUD_SKILL_PANEL_HOLD_FRAMES - useTimer;
                    if (exitProgress > HUD_SKILL_PANEL_EXIT_FRAMES)
                        exitProgress = HUD_SKILL_PANEL_EXIT_FRAMES;
                } else if (useTimer <= HUD_SKILL_PANEL_EXIT_FRAMES) {
                    exitProgress = HUD_SKILL_PANEL_EXIT_FRAMES - useTimer;
                }
                if (exitProgress > 0) {
                    rowOffset = outward * (HUD_SKILL_PANEL_ROW_EXIT_DISTANCE * exitProgress) /
                                HUD_SKILL_PANEL_EXIT_FRAMES;
                    rowFade = HUD_SKILL_PANEL_EXIT_FRAMES - exitProgress;
                    rowAlpha = (rowAlpha * rowFade) / HUD_SKILL_PANEL_EXIT_FRAMES;
                }
            }

            if (available) {
                availAnim += 2;
            } else {
                availAnim -= 2;
            }
            if (availAnim < 0) availAnim = 0;
            if (availAnim > HUD_SKILL_PANEL_ANIM_STEPS) availAnim = HUD_SKILL_PANEL_ANIM_STEPS;
            sHudSkillPanelAvailability[side][slot] = availAnim;
            rowColor = 128 + (127 * availAnim) / HUD_SKILL_PANEL_ANIM_STEPS;

            /*
             * Blast rows use green and Skill rows use red. Ultimate uses the
             * friend's orange-to-yellow design, drawn as a thin border plus
             * twelve color bands so no PNG alpha/texture transfer is needed.
             */
            {
                HudSprite rowBg;
                s32 alpha = (0x48 * rowAlpha) / 255;
                if (slot == 4) {
                    s32 outerX = x + 9 + rowOffset;
                    s32 outerY = rowY - 1;
                    s32 outerAlpha = (0xD0 * rowAlpha) / 255;
                    s32 strip;
                    HudSprite_InitPlain(&rowBg, 205, 205, 205, outerAlpha);
                    HudSprite_SetRect(&rowBg, 0, 198, 0, 18);
                    HudSprite_Move(&rowBg, outerX, outerY);
                    HudSprite_Show(&rowBg, 1);
                    HudSprite_Draw(&rowBg, gHud->res[0], 0);

                    for (strip = 0; strip < 12; strip++) {
                        s32 stripX = outerX + 1 + (196 * strip) / 12;
                        s32 stripRight = outerX + 1 + (196 * (strip + 1)) / 12;
                        s32 t = (strip * 255) / 11;
                        s32 red = 207 + (48 * t) / 255;
                        s32 green = 69 + (116 * t) / 255;
                        s32 blue = 12 - (2 * t) / 255;
                        HudSprite_InitPlain(&rowBg, red, green, blue, rowAlpha);
                        HudSprite_SetRect(&rowBg, 0, stripRight - stripX, 0, 16);
                        HudSprite_Move(&rowBg, stripX, outerY + 1);
                        HudSprite_Show(&rowBg, 1);
                        HudSprite_Draw(&rowBg, gHud->res[0], 0);
                    }

                    /* Only spark while the Ultimate is currently available. */
                    if (available) {
                        sHudSkillPanelLightningPhase[side]++;
                        HudSkillPanel_DrawUltimateLightning(
                            outerX + 1, outerY + 1,
                            (rowAlpha * availAnim) / HUD_SKILL_PANEL_ANIM_STEPS,
                            sHudSkillPanelLightningPhase[side]);
                    }
                } else {
                    static const s32 widths[5] = { 184, 192, 198, 192, 184 };
                    static const s32 heights[5] = { 3, 3, 6, 3, 3 };
                    s32 bgR = 28;
                    s32 bgG = 31;
                    s32 bgB = 39;
                    s32 bandY = rowY - 1;
                    s32 band;

                    if (slot == 2 || slot == 3) {
                        bgR = 22;
                        bgG = 48;
                        bgB = 29;
                    } else if (slot == 0 || slot == 1) {
                        bgR = 55;
                        bgG = 25;
                        bgB = 29;
                    }

                    for (band = 0; band < 5; band++) {
                        s32 bandX = x + 9 + ((198 - widths[band]) / 2) + rowOffset;
                        HudSprite_InitPlain(&rowBg, bgR, bgG, bgB, alpha);
                        HudSprite_SetRect(&rowBg, 0, widths[band], 0, heights[band]);
                        HudSprite_Move(&rowBg, bandX, bandY);
                        HudSprite_Show(&rowBg, 1);
                        HudSprite_Draw(&rowBg, gHud->res[0], 0);
                        bandY += heights[band];
                    }
                }
            }

            /* Brief gold flash confirms the slot that actually entered the action queue. */
            if (sHudSkillPanelLastUsed[side] == slot && sHudSkillPanelUseTimer[side] > 0) {
                static const s32 widths[5] = { 184, 192, 198, 192, 184 };
                static const s32 heights[5] = { 3, 3, 6, 3, 3 };
                HudSprite rowHighlight;
                s32 pulseAlpha = (0x38 * anim) / HUD_SKILL_PANEL_ANIM_STEPS;
                s32 band;
                s32 bandY = rowY - 1;
                pulseAlpha += (sHudSkillPanelUseTimer[side] & 7) * 3;
                pulseAlpha = (pulseAlpha * rowFade) / HUD_SKILL_PANEL_EXIT_FRAMES;
                for (band = 0; band < 5; band++) {
                    s32 bandX = x + 9 + ((198 - widths[band]) / 2) + rowOffset;
                    HudSprite_InitPlain(&rowHighlight, 0xB0, 0x82, 0x36, pulseAlpha);
                    HudSprite_SetRect(&rowHighlight, 0, widths[band], 0, heights[band]);
                    HudSprite_Move(&rowHighlight, bandX, bandY);
                    HudSprite_Show(&rowHighlight, 1);
                    HudSprite_Draw(&rowHighlight, gHud->res[0], 0);
                    bandY += heights[band];
                }
            }

            /*
             * Keep the native button at the outer edge and center the skill name
             * in the remaining row area. Draw names through Font_PrintAt so their
             * availability tint uses the same font style path as the small labels.
             */
            {
                u16 *skillName = BtlText_FindEntry(slot);
                s32 iconX = screenRight ? x + 187 : x + 9;
                s32 nameCenterX = screenRight ? x + 96 : x + 120;

                if (skillName != NULL) {
                    Port_GsMarker(screenRight ? PORT_2D_RIGHT : PORT_2D_LEFT);
                    font = Font_GetCmdCount();
                    Font_PushStyle();
                    Font_SetFlags(1);
                    Font_SetScale(0.66f);
                    Font_SetAlign(1);
                    Font_SetColorRGBA(
                        136 - (40 * availAnim) / HUD_SKILL_PANEL_ANIM_STEPS,
                        136 + (24 * availAnim) / HUD_SKILL_PANEL_ANIM_STEPS,
                        136 + (119 * availAnim) / HUD_SKILL_PANEL_ANIM_STEPS,
                        rowAlpha);
                    Font_SetShadowMode(2);
                    Font_SetShadowColorRGBA(0, 0, 0, (0x70 * anim) / HUD_SKILL_PANEL_ANIM_STEPS);
                    Font_PrintAt(nameCenterX + rowOffset, rowY, skillName);
                    Font_PopStyle();
                    Font_Flush(font);
                }

                if (slot == 4) {
                    s32 badgeX = screenRight ? x + 184 : x + 9;
                    HudSkillPanel_DrawR1Badge(badgeX + rowOffset, rowY + 2,
                                              (rowAlpha * rowColor) / 255);
                } else if (!HudSkillPanel_DrawButtonIcon(chr, sHudSkillButtonBits[slot],
                                                         iconX + rowOffset, rowY + 1,
                                                         (rowAlpha * rowColor) / 255)) {
                    font = Font_GetCmdCount();
                    Font_PushStyle();
                    Font_SetFlags(1);
                    Font_SetScale(0.60f);
                    Font_SetColorRGBA(rowColor, rowColor, rowColor, rowAlpha);
                    Font_SetShadowMode(2);
                    Font_SetShadowColorRGBA(0, 0, 0, (0x70 * anim) / HUD_SKILL_PANEL_ANIM_STEPS);
                    Font_PrintAt(screenRight ? x + 187 : x + 9, rowY,
                                 sHudSkillFallbackButtons[slot]);
                    Font_PopStyle();
                    Font_Flush(font);
                }
            }
        }
        /* Keep one fully faded frame at the end, then release the selected-row state. */
        if (showingUsedSkill && useTimer == 0) {
            sHudSkillPanelLastUsed[side] = -1;
            sHudSkillPanelUseTimer[side] = -1;
            sHudSkillPanelAutoExit[side] = !visible;
        }
    }
#endif
}

/* The caption work. Defined here: this object's .sdata (0x2FEB44). */
HudCaption *gHudCaption = NULL;

extern void HudSprite_Show(HudSprite *spr, s32 show);
extern void HudSprite_Move(HudSprite *spr, s32 dx, s32 dy);
extern void HudSprite_InitTex(HudSprite *spr, HudRes *res, s32 tex, s32 sub);
extern void HudSprite_Draw(HudSprite *spr, HudRes *res, s32 additive);

#define HUD_CAPTION_SPR_COUNT 3
#define HUD_CAPTION_NODE_COUNT 2

/* Draws the pulsing sprite (not during a replay) and the top sprite. */
void HudCaption_Draw(void) {
    if (!BtlGame_IsReplay()) {
        HudSprite_Draw(&gHudCaption->sprites[2], gHudCaption->res, 0);
    }
    HudSprite_Draw(&gHudCaption->sprites[1], gHudCaption->res, 0);
}

/* Runs the one-second ramp over and over and sets the pulsing sprite's alpha to 64 + 64 * (sin(2 pi t) + 1) / 2.
   The ramp is stepped whether or not the battle is paused. */
void HudCaption_Update(void) {
    HudSprite *spr = &gHudCaption->sprites[2];

    if (Ramp_Step(&gHudCaption->pulse)) {
        Ramp_Start(&gHudCaption->pulse, 1.0f, 0.0f, 1.0f);
    }
    HudSprite_SetColor(spr, 0xFF, 0xFF, 0xFF,
                  (u8)((Mathf_Sin(gHudCaption->pulse.value * 3.14159265f * 2.0f) + 1.0f) * 0.5f * 64.0f + 64.0f));
}

/* Builds the part; *out receives the root node. */
void HudCaption_Init(HudNode **out, HudRes *res) {
    HudSprite *spr;
    HudNode *node;

    gHudCaption = Heap_Alloc(sizeof(HudCaption), 0x20, 0, 2);
    memset(gHudCaption, 0, sizeof(HudCaption));
    gHudCaption->sprites = Heap_Alloc(HUD_CAPTION_SPR_COUNT * sizeof(HudSprite), 0x20, 0, 2);
    memset(gHudCaption->sprites, 0, HUD_CAPTION_SPR_COUNT * sizeof(HudSprite));
    gHudCaption->nodes = Heap_Alloc(HUD_CAPTION_NODE_COUNT * sizeof(HudNode), 0x20, 0, 2);
    memset(gHudCaption->nodes, 0, HUD_CAPTION_NODE_COUNT * sizeof(HudNode));
    gHudCaption->res = res;

    spr = &gHudCaption->sprites[1];
    HudSprite_InitTex(spr, res, 0, 0);
    HudSprite_Move(spr, 240, 19);
    HudSprite_Show(spr, 1);

    spr = &gHudCaption->sprites[2];
    HudSprite_InitTex(spr, res, 1, 0);
    HudSprite_Move(spr, 0, 386);
    HudSprite_Show(spr, 1);

    node = &gHudCaption->nodes[1];
    node->spriteCount = 2;
    node->x = 0;
    node->y = 0;
    node->sprites = Heap_Alloc(2 * sizeof(HudSprite *), 0x20, 0, 2);
    memset(node->sprites, 0, node->spriteCount * sizeof(HudSprite *));
    node->sprites[0] = &gHudCaption->sprites[1];
    node->sprites[1] = &gHudCaption->sprites[2];
    node->update = HudCaption_Update;
    node->draw = (void (*)(HudNode *))HudCaption_Draw;

    node = &gHudCaption->nodes[0];
    node->childCount = 1;
    node->x = 0;
    node->y = 0;
    node->children = Heap_Alloc(1 * sizeof(HudNode *), 0x20, 0, 2);
    memset(node->children, 0, node->childCount * sizeof(HudNode *));
    node->children[0] = &gHudCaption->nodes[1];
    node->update = NULL;
    node->draw = NULL;

    *out = gHudCaption->nodes;
}

/* Frees the sprites, the nodes' lists, the nodes and the work. */
void HudCaption_Term(void) {
    s32 i;

    if (gHudCaption->sprites != NULL) {
        Heap_Free(gHudCaption->sprites);
    }
    for (i = 0; i < HUD_CAPTION_NODE_COUNT; i++) {
        if (gHudCaption->nodes[i].sprites != NULL) {
            Heap_Free(gHudCaption->nodes[i].sprites);
        }
        if (gHudCaption->nodes[i].children != NULL) {
            Heap_Free(gHudCaption->nodes[i].children);
        }
    }
    if (gHudCaption->nodes != NULL) {
        Heap_Free(gHudCaption->nodes);
    }
    if (gHudCaption != NULL) {
        Heap_Free(gHudCaption);
    }
}

/* Zeroes the pulse ramp. */
void HudCaption_Reset(void) {
    memset(&gHudCaption->pulse, 0, sizeof(Ramp));
}
