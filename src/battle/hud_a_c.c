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
extern void BtlText_DrawEntryName(s32 x, s32 y, s32 n, s32 align, f32 alpha);
extern s32 Font_GetCmdCount(void);
extern void Font_Flush(s32 font);
extern void Font_PrintAt(s32 x, s32 y, u16 *str);
extern void Font_PushStyle(void);
extern void Font_PopStyle(void);
extern void Font_SetScale(f32 scale);
extern void Font_SetFlags(s32 flags);
extern void Font_SetColorRGBA(s32 r, s32 g, s32 b, s32 a);
extern void Font_SetShadowMode(s32 mode);
extern void Font_SetShadowColorRGBA(s32 r, s32 g, s32 b, s32 a);

/* Plain HUD sprites are used for the modern panel's translucent backing. */
extern void HudSprite_Show(HudSprite *spr, s32 show);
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
static u16 sHudSkillFallbackButtons[5][2] = {
    { 'O',0 }, { 'O',0 }, { 'T',0 }, { 'T',0 }, { 'T',0 }
};
/* Directional modifiers remain visible, but the redundant L1 prefix is omitted. */
static u16 sHudSkillDirection[5][5] = {
    { 0 }, { 'U','P',0 }, { 0 }, { 'U','P',0 }, { 'D','O','W','N',0 }
};

/* Small frame-based transitions; HudSkillPanel_Draw is called once per rendered HUD frame. */
#define HUD_SKILL_PANEL_ANIM_STEPS 8
static s32 sHudSkillPanelAnim[2];
static s32 sHudSkillPanelAvailability[2][5];
static s32 sHudSkillPanelLastUsed[2] = { -1, -1 };
static s32 sHudSkillPanelUseTimer[2];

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
            sHudSkillPanelUseTimer[side] = 24;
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
    iconSpr.a = (u8)((iconSpr.a * alpha) / 0x80);
    /* Fit the native 32px icon into the panel's compact 18px command row. */
    HudSprite_SetRect((HudSprite *)&iconSpr, 0, 18, 0, 18);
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
        s32 visible = BtlCtrl_IsModernSkillPanelVisible(side);
        s32 anim = sHudSkillPanelAnim[side];
        s32 textAlpha;
        s32 screenRight;
        s32 x;
        s32 y;
        s32 i;
        s32 font;

        if (visible) {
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
        if (anim == 0) {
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
         * Anchor the panel's visible content to the logical 512x448 HUD frame.
         * The row strip spans x+8..x+188 and the final icon ends at y+120.
         * During the slide-in, move it inward by at most the animation distance;
         * at full visibility it touches the corresponding screen edges.
         */
        screenRight = HUD_SKILL_SCREEN(side);
        x = screenRight ? (512 - 188) : -8;
        y = (448 - 120) + (HUD_SKILL_PANEL_ANIM_STEPS - anim);

        BtlMenu_SetScript2(obj->skillScript);
        for (i = 0; i < 5; i++) {
            s32 available = BtlCtrl_CanUseSkillPanelEntry(side, i);
            s32 availAnim = sHudSkillPanelAvailability[side][i];
            s32 rowY = y + 29 + i * 18;
            s32 rowColor;
            s32 rowAlpha = textAlpha;

            if (available) {
                availAnim += 2;
            } else {
                availAnim -= 2;
            }
            if (availAnim < 0) availAnim = 0;
            if (availAnim > HUD_SKILL_PANEL_ANIM_STEPS) availAnim = HUD_SKILL_PANEL_ANIM_STEPS;
            sHudSkillPanelAvailability[side][i] = availAnim;
            rowColor = 128 + (127 * availAnim) / HUD_SKILL_PANEL_ANIM_STEPS;

            /*
             * Keep most of the row dark and solid, with a short, subtle fade
             * only on the edge facing the center of the screen. Mirror it for
             * the opposite player so the outer edge stays dark on both sides.
             */
            {
                static const s32 fadeToCenter[9] = {
                    0x20, 0x30, 0x40, 0x50, 0x58, 0x58, 0x58, 0x58, 0x58
                };
                HudSprite rowBg;
                s32 segment;
                for (segment = 0; segment < 9; segment++) {
                    s32 alphaIndex = screenRight ? segment : (8 - segment);
                    s32 alpha = (fadeToCenter[alphaIndex] * anim) / HUD_SKILL_PANEL_ANIM_STEPS;
                    HudSprite_InitPlain(&rowBg, 28, 31, 39, alpha);
                    HudSprite_SetRect(&rowBg, 0, 20, 0, 16);
                    HudSprite_Move(&rowBg, x + 8 + segment * 20, rowY - 1);
                    HudSprite_Show(&rowBg, 1);
                    HudSprite_Draw(&rowBg, gHud->res[0], 0);
                }
            }

            /* Brief gold flash confirms the slot that actually entered the action queue. */
            if (sHudSkillPanelLastUsed[side] == i && sHudSkillPanelUseTimer[side] > 0) {
                HudSprite rowHighlight;
                s32 pulseAlpha = (0x20 * anim) / HUD_SKILL_PANEL_ANIM_STEPS;
                pulseAlpha += (sHudSkillPanelUseTimer[side] & 3) * 4;
                HudSprite_InitPlain(&rowHighlight, 0xB0, 0x82, 0x36, pulseAlpha);
                HudSprite_SetRect(&rowHighlight, 0, 180, 0, 16);
                HudSprite_Move(&rowHighlight, x + 8, rowY - 1);
                HudSprite_Show(&rowHighlight, 1);
                HudSprite_Draw(&rowHighlight, gHud->res[0], 0);
            }

            /*
             * Mirror the row contents: the button stays on the outer screen edge,
             * while the skill name is anchored beside it toward the center.
             * side 0 is the left player panel; side 1 is the right player panel,
             * after applying the configured HUD swap.
             */
            {
                s32 hasDirection = sHudSkillDirection[i][0] != 0;
                s32 iconX = screenRight ? x + 170 : x + 8;
                /*
                 * Keep the text close to the command. Directional rows reserve a
                 * small slot between the name and the icon for UP/DOWN.
                 */
                s32 nameX = screenRight
                    ? (hasDirection ? x + 132 : x + 166)
                    : (hasDirection ? x + 58 : x + 42);
                s32 nameAlign = screenRight ? 1 : 0;
                s32 directionX = screenRight ? x + 148 : x + 40;

                /*
                 * Entry-name text uses the port's side-specific widescreen marker,
                 * just like the native combo-name renderer. Without it, the text
                 * can be shifted far away from the HUD row on widescreen layouts.
                 */
                Port_GsMarker(screenRight ? PORT_2D_RIGHT : PORT_2D_LEFT);
                /*
                 * BtlText_DrawEntryName inherits the active font style. Tint that
                 * style from neutral grey to the panel's blue as the entry becomes
                 * usable, keeping unavailable names visible instead of hiding them.
                 */
                font = Font_GetCmdCount();
                Font_PushStyle();
                Font_SetColorRGBA(
                    136 - (40 * availAnim) / HUD_SKILL_PANEL_ANIM_STEPS,
                    136 + (24 * availAnim) / HUD_SKILL_PANEL_ANIM_STEPS,
                    136 + (119 * availAnim) / HUD_SKILL_PANEL_ANIM_STEPS,
                    rowAlpha);
                BtlText_DrawEntryName(nameX, rowY, i, nameAlign,
                                      ((f32)anim / HUD_SKILL_PANEL_ANIM_STEPS));
                Font_PopStyle();
                Font_Flush(font);

                if (hasDirection) {
                    font = Font_GetCmdCount();
                    Font_PushStyle();
                    Font_SetFlags(1);
                    Font_SetScale(0.42f);
                    Font_SetColorRGBA(rowColor, rowColor, rowColor, rowAlpha);
                    Font_SetShadowMode(2);
                    Font_SetShadowColorRGBA(0, 0, 0, (0x70 * anim) / HUD_SKILL_PANEL_ANIM_STEPS);
                    Font_PrintAt(directionX, rowY + 2, sHudSkillDirection[i]);
                    Font_PopStyle();
                    Font_Flush(font);
                }

                if (!HudSkillPanel_DrawButtonIcon(chr, i < 2 ? 2 : 3,
                                                   iconX, rowY + 1,
                                                   (rowAlpha * rowColor) / 255)) {
                    font = Font_GetCmdCount();
                    Font_PushStyle();
                    Font_SetFlags(1);
                    Font_SetScale(0.60f);
                    Font_SetColorRGBA(rowColor, rowColor, rowColor, rowAlpha);
                    Font_SetShadowMode(2);
                    Font_SetShadowColorRGBA(0, 0, 0, (0x70 * anim) / HUD_SKILL_PANEL_ANIM_STEPS);
                    Font_PrintAt(screenRight ? x + 166 : x + 12, rowY,
                                 sHudSkillFallbackButtons[i]);
                    Font_PopStyle();
                    Font_Flush(font);
                }
            }
        }
    }
#endif
}

/* The caption work. Defined here: this object's .sdata (0x2FEB44). */
HudCaption *gHudCaption = NULL;

extern void HudSprite_Show(HudSprite *spr, s32 show);
extern void HudSprite_SetColor(HudSprite *spr, s32 r, s32 g, s32 b, s32 a);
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
