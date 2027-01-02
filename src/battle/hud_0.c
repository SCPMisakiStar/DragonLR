#include "common.h"
#include "battle/hud_0.h"
#include "battle/battle.h"
#include "sys/pad.h"
#ifdef PORT
#include <stdio.h>
#endif

/*
 * Battle pause menu, part 1. Source range 0x2129C8-0x213238.
 *
 * The first three functions are the end of the battle-level wrappers of btl_tech_b.c (BtlGame_*). The rest is
 * the pause menu proper: it owns no state of its own except gPauseMenuWhich; the menu trees are data
 * (0x2C4E70-0x2C6070) and the engine that runs them is hud_0_b.c (BtlMenu_*).
 *
 * PauseMenu_Update(pad, which) is called by the battle sequence: with which = 0 from the fight state while
 * BATTLE_FLAG_PAUSE_MENU is set (the pause menu), with which = 1 from the end state in battle mode 0 (the
 * result menu). It returns 0 once the menu has closed itself (only the pause menu can: triangle / start on its
 * top level); it clears BATTLE_FLAG_PAUSE itself in that case. A picked item of type "result" ends the battle
 * through BattleResult_Set(BTL_RESULT_ABORT, reason); the reason bit is chosen by the item id:
 *
 *   id 0x0C, 0x13  0x8000      id 0x0D  0x10       id 0x0E  0x80      id 0x0F  0x08      id 0x10  0x100
 *   id 0x11        0x400       id 0x12  0x200      id 0x14  0x40 (pad 0: 0x20)            id 0x15  0x20
 *   id 0x16        nothing     id 0x17  0x1000     id 0x18, 0x19  0x10000                 id 0x1A  0x20
 *
 * (0x8000 / 0x10000 are the two restart bits, BTL_REASON_RESTART.)
 */

extern s32 gBtlGameReplayActive;
extern s32 gPauseMenuWhich;
#ifdef PORT
extern int gPortMenuTouch;
#endif

extern BtlMenu gPauseMenuVersus;
extern BtlMenu gPauseMenuResultVersus;
extern BtlMenu gPauseMenuReplayRec;
extern BtlMenu gPauseMenuResultReplayRec;
extern BtlMenu gPauseMenuReplayPlay;
extern BtlMenu gPauseMenuResultReplayPlay;
extern BtlMenu gPauseMenuMode1;
extern BtlMenu gPauseMenuResultMode1;
extern BtlMenu gPauseMenuMode2;
extern BtlMenu gPauseMenuMode3;
extern BtlMenu gPauseMenuMode4;
extern BtlMenu gPauseMenuMode5;
extern BtlMenu gPauseMenuMode6;
extern BtlMenu gPauseMenuMode7;
#ifdef PORT
/* Training (mode 8) has no stock pause tree. Reuse only the safe Continue and Skill List
   entries from the story pause menu; omit its result/quit actions, which have no mode-8
   result tree or return path. */
static BtlMenuItem sPauseMenuTrainingItems[2];
static BtlMenu sPauseMenuTraining;
#define PAUSE_MENU_OPTIONS_TEXT 0x7FFF
#define PAUSE_MENU_MUSIC_TEXT 0x7FFE
#define PAUSE_MENU_MUSIC_TEXT_BASE 0x7000
#define PAUSE_MENU_MUSIC_MAX 60
#define PAUSE_MENU_OPTIONS_ID   0x7FFF
static BtlMenuItem sPauseMenuOptionsItems[11][34];
static u16 sPauseMenuOptionsText[9];
static BtlMenuItem sPauseMusicItems[PAUSE_MENU_MUSIC_MAX];
static u16 sPauseMusicLabels[PAUSE_MENU_MUSIC_MAX][64];
static u16 sPauseMusicTitle[16];
static BtlMenu sPauseMusicMenu;
static s32 sPauseMusicCount;
extern s32 Bgm_GetCurrentId(void);
extern void Bgm_Play(s32 id);
extern s32 PortSongs_Count(void);
extern char gPortSongNames[40][64];
extern int Port_NetSession(void);
extern int MenuTranslation_Ensure(void);
extern const char *const *MenuTranslation_SongNames(void);
extern const char *MenuTranslation_Locale(void);
extern void PortSongs_Init(void);

u16 *PauseMenu_GetMusicText(s32 index) {
    if (index == PAUSE_MENU_MUSIC_TEXT) return sPauseMusicTitle;
    index -= PAUSE_MENU_MUSIC_TEXT_BASE;
    return index >= 0 && index < sPauseMusicCount ? sPauseMusicLabels[index] : sPauseMusicTitle;
}
static void PauseMenu_MusicCopyText(u16 *out, s32 capacity, const char *in) {
    s32 n = 0;
    const unsigned char *p = (const unsigned char *)(in != NULL ? in : "");
    while (*p != 0 && n + 1 < capacity) {
        unsigned cp;
        if (*p < 0x80) cp = *p++;
        else if ((*p & 0xE0) == 0xC0 && p[1]) { cp = ((*p & 31u) << 6) | (p[1] & 63u); p += 2; }
        else if ((*p & 0xF0) == 0xE0 && p[1] && p[2]) { cp = ((*p & 15u) << 12) | ((p[1] & 63u) << 6) | (p[2] & 63u); p += 3; }
        else if ((*p & 0xF8) == 0xF0 && p[1] && p[2] && p[3]) { cp = '?'; p += 4; }
        else { cp = '?'; p++; }
        out[n++] = (u16)(cp > 0xFFFFu ? '?' : cp);
    }
    out[n] = 0;
}
static s32 PauseMenu_MusicFunc(BtlMenuEvent *ev) {
    s32 i;
    if (ev->selected) {
        for (i = 0; i < ev->menu->count; i++) ev->menu->items[i].value = 0;
        ev->menu->items[ev->menu->cursor].value = 1;
        Bgm_Play(ev->arg);
    }
    return ev->selected ? 1 : 0;
}
static void PauseMenu_BuildMusicMenu(void) {
    const char *const *discNames;
    s32 i, current, added;
    if (sPauseMusicCount > 0) return;
    MenuTranslation_Ensure();
    PortSongs_Init();
    discNames = MenuTranslation_SongNames();
    sPauseMusicCount = 20;
    added = Port_NetSession() ? 0 : PortSongs_Count();
    if (added > 40) added = 40;
    sPauseMusicCount += added;
    for (i = 0; i < 20; i++)
        PauseMenu_MusicCopyText(sPauseMusicLabels[i], 64, discNames != NULL ? discNames[i] : "Track");
    for (i = 0; i < added; i++)
        PauseMenu_MusicCopyText(sPauseMusicLabels[20 + i], 64, gPortSongNames[i]);
    current = Bgm_GetCurrentId();
    for (i = 0; i < sPauseMusicCount; i++) {
        s32 fileId = i < 20 ? 0x10B16 + i : 0xD48 + 73000 + (i - 20);
        memset(&sPauseMusicItems[i], 0, sizeof(sPauseMusicItems[i]));
        sPauseMusicItems[i].text[0] = sPauseMusicItems[i].text[1] = (s16)(PAUSE_MENU_MUSIC_TEXT_BASE + i);
        sPauseMusicItems[i].id = PAUSE_MENU_MUSIC_TEXT_BASE + i;
        sPauseMusicItems[i].arg = fileId;
        sPauseMusicItems[i].func = PauseMenu_MusicFunc;
        sPauseMusicItems[i].type = BTL_MENU_ITEM_VALUE;
        if (fileId == current) sPauseMusicItems[i].value = 1;
    }
    memset(&sPauseMusicMenu, 0, sizeof(sPauseMusicMenu));
    sPauseMusicMenu.items = sPauseMusicItems;
    sPauseMusicMenu.count = sPauseMusicCount;
    sPauseMusicMenu.scale = 1.0f;
    sPauseMusicMenu.padX = 12;
    sPauseMusicMenu.padY = 12;
    sPauseMusicMenu.mode = BTL_MENU_MODE_RADIO;
    sPauseMusicMenu.open = -1;
    for (i = 0; i < sPauseMusicCount; i++) if (sPauseMusicItems[i].value) { sPauseMusicMenu.cursor = i; break; }
    {
        const char *locale = MenuTranslation_Locale();
        PauseMenu_MusicCopyText(sPauseMusicTitle, 16, locale != NULL && locale[0] == 'e' && locale[1] == 's' ? "Música" : "Music");
    }
}
static void PauseMenu_AddMusic(BtlMenu *menu, s32 slot) {
    BtlMenuItem *item;
    s32 i;
    if (menu == NULL || menu->items == NULL || menu->count <= 0 || menu->count >= 32 || slot < 0 || slot >= 11) return;
    for (i = 0; i < menu->count; i++) {
        if (menu->items[i].id == PAUSE_MENU_MUSIC_TEXT) return;
    }
    for (i = 0; i < menu->count; i++) sPauseMenuOptionsItems[slot][i] = menu->items[i];
    item = &sPauseMenuOptionsItems[slot][menu->count];
    memset(item, 0, sizeof(*item));
    item->text[0] = item->text[1] = PAUSE_MENU_MUSIC_TEXT;
    item->id = PAUSE_MENU_MUSIC_TEXT;
    item->sub = &sPauseMusicMenu;
    item->type = BTL_MENU_ITEM_VALUE;
    menu->items = sPauseMenuOptionsItems[slot];
    menu->count++;
}

extern const char *MenuTranslation_Locale(void);
extern void Port_UiOpenOptionsFromPause(void);

u16 *PauseMenu_GetOptionsText(void) {
    return sPauseMenuOptionsText;
}

static s32 PauseMenu_OptionsFunc(BtlMenuEvent *ev) {
    if (ev->selected) {
        Port_UiOpenOptionsFromPause();
        return 1;
    }
    return 0;
}

static void PauseMenu_AddOptions(BtlMenu *menu, s32 slot) {
    BtlMenuItem *item;
    s32 i;

    if (menu == NULL || menu->items == NULL || menu->count <= 0 || menu->count >= 32 ||
        slot < 0 || slot >= 11) {
        return;
    }
    for (i = 0; i < menu->count; i++) {
        if (menu->items[i].id == PAUSE_MENU_OPTIONS_ID) return;
    }
    for (i = 0; i < menu->count; i++) {
        sPauseMenuOptionsItems[slot][i] = menu->items[i];
    }
    item = &sPauseMenuOptionsItems[slot][menu->count];
    memset(item, 0, sizeof(*item));
    item->text[0] = item->text[1] = PAUSE_MENU_OPTIONS_TEXT;
    item->id = PAUSE_MENU_OPTIONS_ID;
    item->func = PauseMenu_OptionsFunc;
    item->type = BTL_MENU_ITEM_BACK;
    menu->items = sPauseMenuOptionsItems[slot];
    menu->count++;
}
#endif
/* The cursor words (BtlMenu + 0x18) of the yes / no box at 0x2C4F00 and of the CPU level menu at 0x2C5158. */
extern s32 gPauseMenuConfirmCursor[8];
extern s32 gPauseMenuCpuLevelCursor[8];

/* Local view of the battle object: only the skill-list script pointer is used. */
typedef struct PauseMenuObj {
    /* 0x00 */ u8 unk0[0xBC];
    /* 0xBC */ u16 *skillText;
} PauseMenuObj;

extern void Hud_Draw(void); /* Hud_Draw (config/symbols/hud_a.txt, not linked yet) */
extern void BtlScript_UpdateView(void);
extern s32 BtlSeq_IsFighting(void);
extern s32 Battle_GetMode(void);
extern s32 BattleReplay_IsActive(void);
extern s32 BattleReplay_IsLoaded(void);
#ifdef PORT
extern int Port_GameplayModern(void);
extern void ModernHud_SetDuelResultMenu(int visible, int count, int cursor, const u32 *labels);
extern void ModernHud_SetPauseMenu(int visible, int count, int cursor, const u32 *labels, const u32 *flags, int subCount, int subCursor, const u32 *subLabels, const u32 *subFlags);
extern s32 ModernHud_PauseMenuDrawn(void);
static s32 sModernPauseCustomVisible;
/* Root tree actually updated for the current Remaster pause session. Keep its identity stable
   across nested submenus instead of resolving it again from the current battle mode at draw time. */
static BtlMenu *sModernPauseMenuTree;
static s32 sPauseDiagLastReason = -1;
static s32 sPauseDiagLastDraw = -1;
static void PauseMenu_Diag(const char *stage, s32 reason, s32 pad, BtlMenu *menu, s32 visibleCount) {
    if (stage[0] == 'p') { if (sPauseDiagLastReason == reason) return; sPauseDiagLastReason = reason; }
    else { if (sPauseDiagLastDraw == reason) return; sPauseDiagLastDraw = reason; }
    fprintf(stderr, "bt3: pause %s reason=%d which=%d modern=%d custom=%d pad=%d menu=%p count=%d cursor=%d firstType=%d visible=%d\n",
            stage, reason, gPauseMenuWhich, Port_GameplayModern(), sModernPauseCustomVisible, pad, (void *)menu,
            menu != NULL ? menu->count : -1, menu != NULL ? menu->cursor : -1,
            menu != NULL && menu->items != NULL && menu->count > 0 ? menu->items[0].type : -1, visibleCount);
}

/* Publish the result menu using its native tree and cursor. */
static void PauseMenu_PublishModernDuelResult(BtlMenu *menu, s32 pad) {
    u32 labels[8];
    s32 visibleCount = 0, visibleCursor = -1;
    s32 labelPad = (pad >= 0 && pad <= 1) ? pad : 0;
    s32 i;

    if (menu == NULL || menu->items == NULL || menu->count <= 0 || menu->count > 8) {
        ModernHud_SetDuelResultMenu(0, 0, -1, NULL);
        return;
    }
    while (menu->open >= 0 && menu->open < menu->count && menu->items[menu->open].sub != NULL) {
        menu = menu->items[menu->open].sub;
        if (menu == NULL || menu->items == NULL || menu->count <= 0 || menu->count > 8) {
            ModernHud_SetDuelResultMenu(0, 0, -1, NULL);
            return;
        }
    }
    for (i = 0; i < menu->count; i++) {
        s32 text = menu->items[i].text[labelPad];
        if (text < 0) continue;
        if (visibleCount >= 8) break;
        labels[visibleCount] = (u32)BtlMenu_GetItemText(text);
        if (labels[visibleCount] == NULL) {
            ModernHud_SetDuelResultMenu(0, 0, -1, NULL);
            return;
        }
        if (menu->cursor == i) visibleCursor = visibleCount;
        visibleCount++;
    }
    if (visibleCount == 0) {
        ModernHud_SetDuelResultMenu(0, 0, -1, NULL);
        return;
    }
    ModernHud_SetDuelResultMenu(1, visibleCount, visibleCursor, labels);
}

/* Mirror the root menu and its open child side by side; BtlMenu_Update still owns all input and actions. */
static void PauseMenu_PublishModernPause(BtlMenu *menu, s32 pad) {
    u32 labels[32], flags[32], subLabels[64], subFlags[64];
    s32 visibleCount = 0, visibleCursor = -1, subCount = 0, subCursor = -1;
    s32 labelPad = (pad >= 0 && pad <= 1) ? pad : 0;
    BtlMenu *sub = NULL;
    s32 i;

    if (menu == NULL || menu->items == NULL || menu->count <= 0 || menu->count > 32) {
        PauseMenu_Diag("publish", 1, pad, menu, 0);
        sModernPauseCustomVisible = 0;
        ModernHud_SetPauseMenu(0, 0, -1, NULL, NULL, 0, -1, NULL, NULL);
        return;
    }
    if (menu->open >= 0 && menu->open < menu->count) sub = menu->items[menu->open].sub;
    if (BtlMenu_IsSkillList(menu) || BtlMenu_IsControls(menu) ||
        (sub != NULL && (BtlMenu_IsSkillList(sub) || BtlMenu_IsControls(sub)))) {
        PauseMenu_Diag("publish", 3, pad, sub != NULL ? sub : menu, 0);
        sModernPauseCustomVisible = 0;
        ModernHud_SetPauseMenu(0, 0, -1, NULL, NULL, 0, -1, NULL, NULL);
        return;
    }
    for (i = 0; i < menu->count; i++) {
        BtlMenuItem *item = &menu->items[i];
        s32 text = item->text[labelPad];
        if (text < 0) continue;
        if (visibleCount >= 32) break;
        labels[visibleCount] = (u32)BtlMenu_GetItemText(text);
        if (labels[visibleCount] == NULL) {
            PauseMenu_Diag("publish", 4, pad, menu, visibleCount);
            sModernPauseCustomVisible = 0;
            ModernHud_SetPauseMenu(0, 0, -1, NULL, NULL, 0, -1, NULL, NULL);
            return;
        }
        flags[visibleCount] = (item->disabled ? 1u : 0u) |
                              (item->type == BTL_MENU_ITEM_VALUE ? 2u : 0u) |
                              (item->value ? 4u : 0u);
        if (menu->cursor == i) visibleCursor = visibleCount;
        visibleCount++;
    }
    if (visibleCount == 0) {
        PauseMenu_Diag("publish", 5, pad, menu, 0);
        sModernPauseCustomVisible = 0;
        ModernHud_SetPauseMenu(0, 0, -1, NULL, NULL, 0, -1, NULL, NULL);
        return;
    }
    if (sub != NULL && sub->items != NULL && sub->count > 0 && sub->count <= 64) {
        for (i = 0; i < sub->count; i++) {
            BtlMenuItem *item = &sub->items[i];
            s32 text = item->text[labelPad];
            if (text < 0) continue;
            if (subCount >= 64) break;
            subLabels[subCount] = (u32)BtlMenu_GetItemText(text);
            if (subLabels[subCount] == NULL) {
                subCount = 0;
                break;
            }
            subFlags[subCount] = (item->disabled ? 1u : 0u) |
                                 (item->type == BTL_MENU_ITEM_VALUE ? 2u : 0u) |
                                 (item->value ? 4u : 0u);
            if (sub->cursor == i) subCursor = subCount;
            subCount++;
        }
    }
    sModernPauseCustomVisible = 1;
    PauseMenu_Diag("publish", 0, pad, menu, visibleCount);
    ModernHud_SetPauseMenu(1, visibleCount, visibleCursor, labels, flags,
                           subCount, subCursor, subCount > 0 ? subLabels : NULL,
                           subCount > 0 ? subFlags : NULL);
}
#endif
extern s32 BattleSide_GetObjId(s32 side);
extern PauseMenuObj *BtlObj_Get(s32 id);
extern void BattleResult_Set(s32 flags, s32 reason);
extern s32 Snd_PlaySe(u32 mask, s32 id);
extern void Adx_ResumeSeVoice(void);
extern void FontIcon_ResetAnim(void);
extern s32 BtlAiMgr_GetLevel(s32 side);
extern void BtlAiMgr_SetLevel(s32 side, s32 level);
extern s32 CpuLevel_ToSetting(s32 level);   /* internal CPU level -> menu difficulty 0..4, -1 when off */
extern s32 CpuLevel_FromSetting(s32 setting); /* menu difficulty 0..4 -> internal CPU level 0, 6, 13, 21, 29 */

/* Draws the battle's 2D layers: the HUD, the script's view update, then the pause menu. */
void BtlGame_Draw(void) {
#ifdef PORT
    {
        extern void Port_GsMarker(s32 effect);
        Port_GsMarker(0x70); /* the HUD begins: the picture as it is now is the fight's (a script mod's look pass) */
    }
#endif
    Hud_Draw();
#ifdef PORT
    {
        extern void Port_GsMarker(s32 effect);
        Port_GsMarker(0x13); /* PORT_2D_END: what follows is not part of the HUD */
    }
#endif
    BtlScript_UpdateView();
#ifdef PORT
    {
        extern void Port_GsMarker(s32 effect);
        Port_GsMarker(0x22); /* PORT_MENU_CENTER: centre the pause screen as ordinary 2D menu art */
    }
#endif
    PauseMenu_Draw();
#ifdef PORT
    {
        extern void Port_GsMarker(s32 effect);
        Port_GsMarker(0x13); /* restore the ordinary battle draw anchor */
    }
#endif
}

/* 1 while the battle sequence is in the fight state. */
s32 BtlGame_IsFighting(void) {
    return BtlSeq_IsFighting();
}

/* 1 when the battle is a replay being played (latched by BtlGame_Reset). */
s32 BtlGame_IsReplay(void) {
    return gBtlGameReplayActive;
}

/* Returns the menu tree for the battle: which = 0 the pause menu, 1 the result menu (modes 0 and 1 only). */
BtlMenu *PauseMenu_GetMenu(s32 which) {
    BtlMenu *menu = NULL;

    switch (which) {
    case 0:
        switch (Battle_GetMode()) {
        case 0:
            if (!BattleReplay_IsActive()) {
                menu = &gPauseMenuVersus;
            } else if (!BattleReplay_IsLoaded()) {
                menu = &gPauseMenuReplayRec;
            } else {
                menu = &gPauseMenuReplayPlay;
            }
            break;
        case 1:
            menu = &gPauseMenuMode1;
            break;
        case 2:
            menu = &gPauseMenuMode2;
            break;
        case 3:
            menu = &gPauseMenuMode3;
            break;
        case 4:
            menu = &gPauseMenuMode4;
            break;
        case 5:
            menu = &gPauseMenuMode5;
            break;
        case 6:
            menu = &gPauseMenuMode6;
            break;
        case 7:
            menu = &gPauseMenuMode7;
            break;
#ifdef PORT
        case 8:
            if (sPauseMenuTraining.count >= 4) {
                menu = &sPauseMenuTraining;
            }
            break;
#endif
        }
        break;
    case 1:
        switch (Battle_GetMode()) {
        case 0:
            if (!BattleReplay_IsActive()) {
                menu = &gPauseMenuResultVersus;
            } else if (!BattleReplay_IsLoaded()) {
                menu = &gPauseMenuResultReplayRec;
            } else {
                menu = &gPauseMenuResultReplayPlay;
            }
            break;
        case 1:
            menu = &gPauseMenuResultMode1;
            break;
        }
        break;
    }
    return menu;
}

/* Item callback of the yes / no box: when the item is confirmed, clears the values of items 1 and 0 and puts
   the box's cursor on its third line. */
s32 PauseMenu_ConfirmFunc(BtlMenuEvent *ev) {
    if (ev->selected) {
        BtlMenu *menu = PauseMenu_GetMenu(gPauseMenuWhich);

        BtlMenu_SetValue(menu, 1, 0);
        BtlMenu_SetValue(menu, 0, 0);
        gPauseMenuConfirmCursor[0] = 2;
    }
    return 0;
}

/* Item callback of the skill list: left / right change the page (wrapping), up / down move the entry cursor
   (clamped) and scroll the 7-line window. Reads the owner pad's repeat word. */
s32 PauseMenu_SkillListFunc(BtlMenuEvent *ev) {
    BtlMenuWork *work = BtlMenu_GetWork();

    if (ev->menu->state == BTL_MENU_STATE_ACTIVE) {
        BtlMenuList *list = &work->list[work->pad];
        u32 pad = gPad[work->pad].gameRepeat;
        s32 last = list->pages - 1;
        s32 page = list->page;
        s32 move;
        s32 max;
        s32 scroll;
        s32 cursor;
        s32 old;
        s32 lim;

        if (pad & PADG_RIGHT) {
            page++;
            Snd_PlaySe(1, 0);
        }
        if (pad & PADG_LEFT) {
            page--;
            Snd_PlaySe(1, 0);
        }
        if (page > last) {
            page = 0;
        }
        if (page < 0) {
            page = last;
        }
        move = 0;
        if (pad & PADG_UP) {
            move = -1;
        }
        if (pad & PADG_DOWN) {
            move++;
        }
        scroll = list->scroll[page];
        cursor = list->cursor[page];
        max = list->count[page] - 1;
        lim = scroll + 6;
        old = cursor;
        if (move != 0) {
            if (move < 0) {
                if (cursor != 0) {
                    Snd_PlaySe(1, 0);
                }
            } else {
                if (cursor != max) {
                    Snd_PlaySe(1, 0);
                }
            }
            cursor += move;
        }
        if (cursor > max) {
            cursor = max;
        }
        if (cursor < 0) {
            cursor = 0;
        }
        if (cursor < scroll) {
            scroll = cursor;
        }
        if (cursor > lim) {
            scroll = cursor - 6;
        }
        list->scroll[page] = scroll;
        list->cursor[page] = cursor;
        list->page = page;
        if (cursor != old) {
            FontIcon_ResetAnim();
        }
    }
    return 0;
}

/* Item callback of the CPU level menu: on confirm, clears its six lines and puts the cursor on the current
   level of side 1 (line 1 = off); while the menu is active, writes the cursor's level back every frame. */
s32 PauseMenu_CpuLevelFunc(BtlMenuEvent *ev) {
    s32 level;

    if (ev->selected) {
        BtlMenu *menu = PauseMenu_GetMenu(gPauseMenuWhich);

        BtlMenu_SetValue(menu, 2, 0);
        BtlMenu_SetValue(menu, 3, 0);
        BtlMenu_SetValue(menu, 4, 0);
        BtlMenu_SetValue(menu, 5, 0);
        BtlMenu_SetValue(menu, 6, 0);
        BtlMenu_SetValue(menu, 7, 0);
        BtlMenu_SetPicked(menu, 2, 0);
        BtlMenu_SetPicked(menu, 3, 0);
        BtlMenu_SetPicked(menu, 4, 0);
        BtlMenu_SetPicked(menu, 5, 0);
        BtlMenu_SetPicked(menu, 6, 0);
        BtlMenu_SetPicked(menu, 7, 0);
        level = CpuLevel_ToSetting(BtlAiMgr_GetLevel(1));
        if (level == -1) {
            gPauseMenuCpuLevelCursor[0] = 1;
        } else {
            gPauseMenuCpuLevelCursor[0] = level + 2;
        }
    }
    if (ev->menu->state == BTL_MENU_STATE_ACTIVE) {
        BtlMenu *menu = PauseMenu_GetMenu(gPauseMenuWhich);
        s32 cursor;

        BtlMenu_GetPicked(menu, 2);
        BtlMenu_GetPicked(menu, 3);
        BtlMenu_GetPicked(menu, 4);
        BtlMenu_GetPicked(menu, 5);
        BtlMenu_GetPicked(menu, 6);
        BtlMenu_GetPicked(menu, 7);
        cursor = gPauseMenuCpuLevelCursor[0];
        if (cursor == 1) {
            level = -1;
        } else {
            level = CpuLevel_FromSetting(cursor - 2);
        }
        BtlAiMgr_SetLevel(1, level);
    }
    return 0;
}

/* Round reset: closes both trees. */
void PauseMenu_Reset(void) {
    BtlMenu_Reset(PauseMenu_GetMenu(0));
    BtlMenu_Reset(PauseMenu_GetMenu(1));
#ifdef PORT
    sModernPauseMenuTree = NULL;
    sModernPauseCustomVisible = 0;
    ModernHud_SetPauseMenu(0, 0, -1, NULL, NULL, 0, -1, NULL, NULL);
#endif
    gPauseMenuWhich = 0;
}

#ifdef PORT
/* Takes the entry with an id out of a menu (the entries behind it move up). The engine finds entries by id and
   sizes the box by the count, so nothing else has to know. */
static void PauseMenu_PortRemove(BtlMenu *menu, s32 id) {
    s32 i;
    s32 k;

    for (i = 0; i < menu->count; i++) {
        if (menu->items[i].id == id) {
            for (k = i; k + 1 < menu->count; k++) {
                menu->items[k] = menu->items[k + 1];
            }
            menu->count--;
            return;
        }
    }
}
#endif

#ifdef PORT
/* The battle's menu work exists (between PauseMenu_Init and PauseMenu_Term): a spectator's own pause menu
   (port/src/spec_menu.c) is drawn with it. Set the same way on every copy. */
s32 gPortBtlMenuLive;
#endif

#ifdef PORT
/* The versus pause menu's own yes / no box ("EXIT ?", Yes, No: a sub menu of three, its title a picture), for a
   spectator's own pause menu to ask the same way (port/src/spec_menu.c); NULL when there is none. */
BtlMenu *PauseMenu_PortConfirmBox(void) {
    s32 i;

    for (i = 0; i < gPauseMenuVersus.count; i++) {
        BtlMenu *sub = gPauseMenuVersus.items[i].sub;

        if (sub != NULL && sub->count == 3 && sub->items[0].text[0] < 0) {
            return sub;
        }
    }
    return NULL;
}
#endif

/* Battle start: allocates the menu work. */
void PauseMenu_Init(void) {
#ifdef PORT
    sModernPauseCustomVisible = 0;
    sModernPauseMenuTree = NULL;
    ModernHud_SetPauseMenu(0, 0, -1, NULL, NULL, 0, -1, NULL, NULL);
    {
        /* The pause menu of the story mode (battle mode 1: Continue, Skill List, quit) gets the restart entry that
           the pause menu of mode 6 has (id 0xC, with its yes / no box: PauseMenu_Update ends the battle with the
           restart reason, and Battle_Loop starts it again), in front of the quit entry. */
        static BtlMenuItem sItems[5];

        if (gPauseMenuMode1.count == 4 && gPauseMenuMode6.count > 4 && gPauseMenuMode6.items[4].id == 0xC) {
            sItems[0] = gPauseMenuMode1.items[0];
            sItems[1] = gPauseMenuMode1.items[1];
            sItems[2] = gPauseMenuMode1.items[2];
            sItems[3] = gPauseMenuMode6.items[4];
            sItems[3].text[0] = sItems[3].text[1] = 3; /* "Fight Again", the versus result menu (in mode 6 the entry reads "Reset standing position") */
            sItems[4] = gPauseMenuMode1.items[3];
            gPauseMenuMode1.items = sItems;
            gPauseMenuMode1.count = 5;
        }
        /* Training has no native mode-8 pause tree. Build a dedicated safe tree from
           mode 1's Continue and Skill List entries; do not expose its quit/result items. */
        if (gPauseMenuMode1.items != NULL && gPauseMenuMode1.count >= 2) {
            sPauseMenuTrainingItems[0] = gPauseMenuMode1.items[0];
            sPauseMenuTrainingItems[1] = gPauseMenuMode1.items[1];
            sPauseMenuTraining = gPauseMenuMode1;
            sPauseMenuTraining.items = sPauseMenuTrainingItems;
            sPauseMenuTraining.count = 2;
        } else {
            sPauseMenuTraining.items = NULL;
            sPauseMenuTraining.count = 0;
        }

        {
            const char *locale = MenuTranslation_Locale();
            const char *label = locale != NULL && locale[0] == 'e' && locale[1] == 's' ? "Opciones" : "Options";
            s32 i;
            for (i = 0; i < 8; i++) {
                sPauseMenuOptionsText[i] = (u16)(u8)label[i];
            }
            sPauseMenuOptionsText[8] = 0;
        }

        /* Add the complete music catalogue before the port settings entry. */
        if (Port_GameplayModern()) {
            PauseMenu_BuildMusicMenu();
            PauseMenu_AddMusic(&gPauseMenuVersus, 0);
            PauseMenu_AddMusic(&gPauseMenuReplayRec, 1);
            PauseMenu_AddMusic(&gPauseMenuReplayPlay, 2);
            PauseMenu_AddMusic(&gPauseMenuMode1, 3);
            PauseMenu_AddMusic(&gPauseMenuMode2, 4);
            PauseMenu_AddMusic(&gPauseMenuMode3, 5);
            PauseMenu_AddMusic(&gPauseMenuMode4, 6);
            PauseMenu_AddMusic(&gPauseMenuMode5, 7);
            PauseMenu_AddMusic(&gPauseMenuMode6, 8);
            PauseMenu_AddMusic(&gPauseMenuMode7, 9);
            PauseMenu_AddMusic(&sPauseMenuTraining, 10);
        }
        /* Append the port settings entry to every pause-menu root, keeping each
           mode's original items, callbacks and submenus intact. */
        PauseMenu_AddOptions(&gPauseMenuVersus, 0);
        PauseMenu_AddOptions(&gPauseMenuReplayRec, 1);
        PauseMenu_AddOptions(&gPauseMenuReplayPlay, 2);
        PauseMenu_AddOptions(&gPauseMenuMode1, 3);
        PauseMenu_AddOptions(&gPauseMenuMode2, 4);
        PauseMenu_AddOptions(&gPauseMenuMode3, 5);
        PauseMenu_AddOptions(&gPauseMenuMode4, 6);
        PauseMenu_AddOptions(&gPauseMenuMode5, 7);
        PauseMenu_AddOptions(&gPauseMenuMode6, 8);
        PauseMenu_AddOptions(&gPauseMenuMode7, 9);
        PauseMenu_AddOptions(&sPauseMenuTraining, 10);
    }
#endif
    BtlMenu_Init();
#ifdef PORT
    if (sPauseMenuTraining.count >= 4) {
        BtlMenu_Reset(&sPauseMenuTraining);
    }
    gPortBtlMenuLive = 1;
#endif
}

/* Battle end: frees it. */
void PauseMenu_Term(void) {
#ifdef PORT
    gPortBtlMenuLive = 0;
    gPortMenuTouch = 0;
    sModernPauseCustomVisible = 0;
    sModernPauseMenuTree = NULL;
    ModernHud_SetPauseMenu(0, 0, -1, NULL, NULL, 0, -1, NULL, NULL);
#endif
    BtlMenu_Term();
}

/* One frame of the pause menu (which = 0) or the result menu (which = 1) for controller port `pad`.
   Returns 0 when the menu closed (pause flag cleared, voices resumed), else 1. */
s32 PauseMenu_Update(s32 pad, s32 which) {
    void (*set)(s32, s32);
    BtlMenu *menu;
    BtlMenuItem *item;
    s32 scriptPad;

    gPauseMenuWhich = which;
    menu = PauseMenu_GetMenu(which);
    /* A result menu can have no input owner; its skill-list script is unused there,
       but keep the source pointer valid without granting controller 0 input. */
    scriptPad = (pad >= 0 && pad <= 1) ? pad : 0;
    BtlMenu_SetScript(BtlObj_Get(BattleSide_GetObjId(scriptPad))->skillText);
    set = BattleResult_Set;
#ifdef PORT
    gPortMenuTouch = 1; /* the pause / result menu is on screen: the touch overlay's swipes and taps drive it */
#endif
    if (BtlMenu_Update(which, NULL, menu, pad)) {
#ifdef PORT
        gPortMenuTouch = 0; /* closed: back to the on-screen fight buttons only */
        sModernPauseCustomVisible = 0;
        sModernPauseMenuTree = NULL;
        ModernHud_SetPauseMenu(0, 0, -1, NULL, NULL, 0, -1, NULL, NULL);
#endif
        Battle_GetWork()->flags &= ~BATTLE_FLAG_PAUSE;
        BtlMenu_ClearActive();
        Adx_ResumeSeVoice();
        return 0;
    }
    BtlMenu_SetTop(menu);
#ifdef PORT
    /* Every Remaster battle mode uses the same pause renderer. PauseMenu_GetMenu()
       supplies that mode's native tree (including replay trees and the dedicated training tree). */
    if (which == 0 && Port_GameplayModern()) {
        sModernPauseMenuTree = menu;
    } else if (which == 0) {
        sModernPauseMenuTree = NULL;
    }
    if (which == 1 && Battle_GetMode() == 0 && !BattleReplay_IsActive() && Port_GameplayModern()) {
        PauseMenu_PublishModernDuelResult(menu, pad);
    } else {
        ModernHud_SetDuelResultMenu(0, 0, -1, NULL);
    }
    if (which == 0 && Port_GameplayModern()) {
        PauseMenu_PublishModernPause(menu, pad);
    } else {
        sModernPauseCustomVisible = 0;
        ModernHud_SetPauseMenu(0, 0, -1, NULL, NULL, 0, -1, NULL, NULL);
    }
#endif
    item = BtlMenu_FindResult(NULL, menu);
    if (item != NULL) {
        Snd_PlaySe(1, 1);
        switch (item->id) {
        case 0xC:
            set(BTL_RESULT_ABORT, 0x8000);
            break;
        case 0x13:
            set(BTL_RESULT_ABORT, 0x8000);
            break;
        case 0xD:
            set(BTL_RESULT_ABORT, 0x10);
            break;
        case 0xE:
            set(BTL_RESULT_ABORT, 0x80);
            break;
        case 0xF:
            set(BTL_RESULT_ABORT, 8);
            break;
        case 0x10:
            set(BTL_RESULT_ABORT, 0x100);
            break;
        case 0x12:
            set(BTL_RESULT_ABORT, 0x200);
            break;
        case 0x11:
            set(BTL_RESULT_ABORT, 0x400);
            break;
        case 0x14:
            if (pad == 0) {
                set(BTL_RESULT_ABORT, 0x20);
            } else {
                set(BTL_RESULT_ABORT, 0x40);
            }
            break;
        case 0x17:
            set(BTL_RESULT_ABORT, 0x1000);
            break;
        case 0x18:
            set(BTL_RESULT_ABORT, 0x10000);
            break;
        case 0x19:
            set(BTL_RESULT_ABORT, 0x10000);
            break;
        case 0x1A:
            set(BTL_RESULT_ABORT, 0x20);
            break;
        case 0x15:
            set(BTL_RESULT_ABORT, 0x20);
            break;
        case 0x16:
            break;
        }
    }
    return 1;
}

/* Draws the menu when it is shown. */
void PauseMenu_Draw(void) {
#ifdef PORT
    {
        /* Online the pause menu belongs to the one who opened it (the fight goes on under it, btl_seq.c): it is
           not drawn on the other screen. The result menu (which = 1) is drawn for both as before. */
        extern int Port_NetActive(void);
        extern int Port_NetMe(void);
        extern s32 BtlPause_GetMenuPad(void);
        if (Port_NetActive() && gPauseMenuWhich == 0 && (Battle_GetWork()->flags & BATTLE_FLAG_PAUSE_MENU) &&
            BtlPause_GetMenuPad() != Port_NetMe()) {
            return;
        }
    }
#endif
    /* A pause callback can clear the menu's visibility latch while updating its selection. The battle
       pause flag is authoritative: while it is set, the menu must be drawn over the frozen fight. */
    if (Battle_GetWork()->flags & BATTLE_FLAG_PAUSE_MENU) {
        BtlMenu_SetActive();
    }
#ifdef PORT
    /* Keep the native menu as a fallback until the ImGui overlay has actually
       submitted at least one frame containing this pause menu. Publication alone
       is not proof that the UI renderer was ready or that a draw was submitted. */
    {
        BtlMenuWork *work = BtlMenu_GetWork();
        BtlMenu *pauseMenu = sModernPauseMenuTree;
        if (work != NULL && pauseMenu != NULL && work->top == pauseMenu &&
            Port_GameplayModern() && sModernPauseCustomVisible && ModernHud_PauseMenuDrawn()) {
            PauseMenu_Diag("draw", 0, -1, pauseMenu, 1);
            return;
        }
    }
    PauseMenu_Diag("draw", 1, -1, PauseMenu_GetMenu(gPauseMenuWhich), 0);
#endif
    BtlMenu_DrawAll();
}
