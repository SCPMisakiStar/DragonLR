/*
 * The fight panels (gs/ui.cpp): the side bars of a 4:3 fight in a wide window show each side's fighter, its team and
 * its gauges. This file reads them once per blank on the game's thread (Port_VBlank, plat_stub.c) into a copy the
 * render thread takes (PortPanels_Read).
 *
 * It only reads: nothing here writes the game's memory or draws a random number, so the game runs the same with it
 * on or off and an online session stays in step. Blanks being run again after a rollback are skipped. Its own
 * variables are not game state.
 *
 * The fighter is read at its offsets (include/battle/btl_char_member.h: BtlMemberChr, BtlMember, BtlMemberGauge);
 * the port's files do not include the game's headers.
 */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "gs/fight_panels.h"
#include "port_addr.h" /* (Port_Ptr: a game address as a pointer) */

#if (defined(__x86_64__) || defined(__aarch64__)) && defined(__clang__)
#undef __ptr32 /* the Windows headers of mingw define these two away */
#undef __uptr
#define GAME_PTR *__ptr32 __uptr
#else
#define GAME_PTR *
#endif

extern int gPortResim; /* gs/state.c: blanks being run again */

/* src/battle/btl_char_mgr.c / btl_seq.c: there from Battle_Init to Battle_Term, NULL outside (see a11y_game.c) */
extern void GAME_PTR gBtlChars;
extern void GAME_PTR gBtlSeq;
typedef struct {
    char unk0[0x30];
    uint32_t flags; /* 0x30: HUD_SHOW_* */
} FpHud;
extern FpHud GAME_PTR gHud; /* include/battle/hud_a.h; read only while this battle's roster and sequence are there */
#define HUD_SHOW_GAUGES 0x01

extern void GAME_PTR BtlChar_FindBySide(int side);
extern int BtlCharApi_GetChara(int objId);
extern int BtlChar_TestFlag(void GAME_PTR chr, unsigned n);
#define CHR_POWERED_UP 6

extern int Port_FilePath(int ptid, int flid, const char *fname, char *out, int size); /* plat_file.c */
#define FACE_FILE 0x2F9 /* the large portraits (the character select's): file FACE_FILE + character of partition 1 */
#define CHARA_MAX 0xA1 /* the grid's marker cells and up are not characters */

/* include/battle/btl_char_member.h: BtlMemberChr */
#define CHR_PAD 0x004
#define CHR_ACTIVE 0x994
#define CHR_SWITCH_GAUGE 0x99C
#define CHR_MEMBER_COUNT 0x998
#define CHR_SWITCH_TARGET 0x9A0
#define CHR_MEMBERS 0x9A4
#define MEMBER_SIZE 0xA4
#define MEMBER_CHARA 0x00
#define MEMBER_COSTUME 0x04
#define MEMBER_PRESENT 0x08
#define MEMBER_GAUGE 0x40 /* hp, hpMax, unk8, ki, kiMax, blast, blastMax, maxPower */
#define CHR_COMBO 0xD40   /* damage, hits, timer: the combo landing on this fighter */

/* The moves (HUD mods): include/battle/btl_tech_b.h. Read only: the cost readers and the action / input queries
   only read the fighter; the names are read here from the fighter's own name list (battle object + 0xBC, what
   HudPrompt_DrawNames gives BtlMenu_SetScript2; entry n of it is technique slot n, as BtlCtrl_GetTechPromptPad1's
   index), parsed as BtlText_FindEntry does but without its shared state (the menu's script pointer). */
extern int BtlAct_GetCurrent(void GAME_PTR chr);
extern int BtlAct_GetIdClass(void GAME_PTR chr, int id);
extern int BtlAct_IsTechniqueId(int id);
extern int BtlSuper_GetId(void GAME_PTR chr, int slot);
extern int BtlSkill_GetId(void GAME_PTR chr, int slot);
extern const char *PortPanels_CharaName(int chara);
extern int BtlAct_GetTransformCost(void GAME_PTR chr, int index);
extern int BtlAct_CanTransform(void GAME_PTR chr, unsigned index, int needBlast, int needAllowed);
extern int BtlAct_CanFuse(void GAME_PTR chr, int index, int needBlast, int needAllowed, int *partner);
extern int BtlMember_HasBlast(void GAME_PTR chr, int amount);
extern int BtlParam_GetUnkAC(void GAME_PTR chr);
extern int BtlParam_GetSlotId(void GAME_PTR chr, int index);
extern int BtlAct_GetReturnTransformSlot(void GAME_PTR chr);
extern int BtlAct_GetReturnTransformChara(void GAME_PTR chr);
extern int BtlAct_GetVegetaSsj4Slot(void GAME_PTR chr);
extern int BtlAct_GetFreezerFinalSlot(void GAME_PTR chr);
extern int BtlAct_GetGohanUltimateSlot(void GAME_PTR chr);
extern int BtlAct_IsSpecialTransformSlot(void GAME_PTR chr, int index);
extern int BtlParam_GetSlotCost(void GAME_PTR chr, int index);
extern int BtlParam_GetSlotA0(void GAME_PTR chr, int index);
extern int BtlParam_GetSlotA4(void GAME_PTR chr, int index);
extern int BtlParam_CountSlots(void GAME_PTR chr);
extern int BtlParam_GetUnkB4(void GAME_PTR chr, int index);
extern int BtlParam_GetCostAE(void GAME_PTR chr, int index);
extern int BtlParam_GetUnkB1(void GAME_PTR chr, int index);
extern int BtlParam_GetUnkB7(void GAME_PTR chr, int index);
extern int Battle_GetMode(void);
extern int BtlInput_IsHeld(void GAME_PTR chr, unsigned mask);
extern int BattleSide_IsCpu(int side); /* (a side's control word: 2 the computer; read only) */
extern int Port_GameplayModern(void); /* plat_settings.c: optional modern gameplay mode */
extern int Port_GameplayLinkedTransformations(void); /* plat_settings.c: linked SSJ4 routes */
extern int Port_GameplayModernControls(void);
extern int Port_GameplayClassicControls(void);
extern int Port_ClassicTeamSelectorOpen(int pad);
extern int Port_ModernTeamSelectorOpen(int pad); /* battle input: physical L1 + R2 chord */
extern int Port_TransformSelectorOpen(int pad); /* battle input: R3 shared transformation/fusion panel */
extern int Port_TransformSelectorMode(int pad);
extern int BtlSuper_GetKiCost(void GAME_PTR chr, int slot);
extern int BtlSkill_GetBlastCost(void GAME_PTR chr, int slot);
extern void GAME_PTR BtlChar_GetObj(void GAME_PTR chr);
#define BTLB_CHARGE 0x200
#define BTLB_LOCKON 0x4000
#define OBJ_NAMES 0xBC

/* The name of entry n of a name list (u16 text: lines "xx[&NNN]*...name" after a first character): UTF-8 */
static void entry_name(const uint16_t *p, int n, char *out, int size) {
    int k = 0;
    out[0] = '\0';
    if (p == NULL) {
        return;
    }
    p += 1;
    while (*p != 0) {
        const uint16_t *line;
        p += 2;
        if (p[-1] == 0 || p[-2] == 0) {
            return;
        }
        if (p[0] == '&') {
            p += 4; /* (an unlock condition: the entry counts whatever it says) */
        }
        if (p[0] == '@') {
            return;
        }
        if (p[0] == '*') {
            if (n <= 0) {
                int i;
                for (i = 0; i < 4 && p[i] != 0; i++) {
                }
                for (line = p + i; *line != 0 && *line != 10 && *line != 13 && k < size - 4; line++) {
                    unsigned c = *line;
                    if (c < 0x80) {
                        out[k++] = (char)c;
                    } else if (c < 0x800) {
                        out[k++] = (char)(0xC0 | (c >> 6));
                        out[k++] = (char)(0x80 | (c & 0x3F));
                    } else {
                        out[k++] = (char)(0xE0 | (c >> 12));
                        out[k++] = (char)(0x80 | ((c >> 6) & 0x3F));
                        out[k++] = (char)(0x80 | (c & 0x3F));
                    }
                }
                while (k > 0 && out[k - 1] == ' ') {
                    k--;
                }
                out[k] = '\0';
                return;
            }
            n--;
        }
        while (*p != 0 && *p != 10 && *p != 13) {
            p++;
        }
        if (*p != 0) {
            p++;
        }
    }
}


static FpState sState;           /* the copy the render thread reads */
static volatile unsigned sSeq;   /* odd while it is written */
static int sWritten;
static unsigned sReadFailures;
static int sTechniqueActive[2], sTechniqueId[2] = {-1, -1};
static unsigned sTechniqueSeq[2];
static int sMoveActive[2], sMoveId[2] = {-1, -1}, sMoveKind[2] = {-1, -1};
static unsigned sMoveSeq[2];

/* The last human-controlled P1 fighter is kept with this ISO installation, not in volatile HUD state. */
static int sLastP1Chara = -1, sLastP1Costume = -1;
static char sLastP1Path[FP_PATH];
extern const char *Port_FileRoot(void); /* plat_file.c: this installation's BT3_DATA directory */

static void save_last_player1_portrait(const FpMember *member) {
    const char *root = Port_FileRoot();
    char path[1024], temporary[1040];
    FILE *fp;
    int ok;
    if (member == NULL || root == NULL || root[0] == '\0' || member->chara < 0 ||
        member->path[0] == '\0') return;
    if (member->chara == sLastP1Chara && member->costume == sLastP1Costume &&
        strcmp(member->path, sLastP1Path) == 0) return;
    if (snprintf(path, sizeof(path), "%s/last_player1_character.txt", root) >= (int)sizeof(path) ||
        snprintf(temporary, sizeof(temporary), "%s.tmp", path) >= (int)sizeof(temporary)) return;
    fp = fopen(temporary, "wb");
    if (fp == NULL) return;
    ok = fprintf(fp, "%d\n%d\n%s\n", member->chara, member->costume, member->path) >= 0;
    if (fclose(fp) != 0) ok = 0;
    if (!ok || rename(temporary, path) != 0) {
        remove(temporary);
        return;
    }
    sLastP1Chara = member->chara;
    sLastP1Costume = member->costume;
    snprintf(sLastP1Path, sizeof(sLastP1Path), "%s", member->path);
}

/* Which portrait each slot's path is for, so the files are looked up only when a member changes. */
static int sPathKey[2][FP_MEMBERS];
static char sPath[2][FP_MEMBERS][FP_PATH];
/* Transformation targets have their own portrait cache: up to four targets per side. */
static int sTransformPathKey[2][7];
static char sTransformPath[2][7][FP_PATH];

static int rd(uint8_t GAME_PTR p, int off) {
    return *(int GAME_PTR)(p + off);
}

static void portrait_path(int side, int slot, int chara, int costume) {
    int key = (chara << 8 | (costume & 0xFF)) + 1, id;

    if (sPathKey[side][slot] == key) {
        return;
    }
    sPathKey[side][slot] = key;
    sPath[side][slot][0] = '\0';
    if (chara < 0 || chara >= CHARA_MAX) {
        return;
    }
    id = FACE_FILE + chara; /* (a file under mods/ wins, as for the game's own reads) */
    if (!Port_FilePath(1, id - 1, NULL, sPath[side][slot], FP_PATH)) {
        sPath[side][slot][0] = '\0';
    }
}

/* Resolve a transformation target's portrait on the game thread, not the render thread. */
static void transform_portrait_path(int side, int slot, int chara, int costume, char *out) {
    int key = (chara << 8 | (costume & 0xFF)) + 1, id;

    if (sTransformPathKey[side][slot] != key) {
        sTransformPathKey[side][slot] = key;
        sTransformPath[side][slot][0] = '\0';
        if (chara >= 0 && chara < CHARA_MAX) {
            id = FACE_FILE + chara;
            if (!Port_FilePath(1, id - 1, NULL, sTransformPath[side][slot], FP_PATH)) {
                sTransformPath[side][slot][0] = '\0';
            }
        }
    }
    memcpy(out, sTransformPath[side][slot], FP_PATH);
}

/* Read-only transformation metadata. This runs on the game thread alongside the rest of the HUD snapshot.
   Gameplay modern is the master switch for every Sparking Zero-style addition: when it is off, the published
   transform fields remain zero and consumers have nothing to display. */
static void read_transforms(FpSide *s, uint8_t GAME_PTR chr, int side) {
    int i;
    int bypassAllowed;
    const int costume = s->active >= 0 && s->active < FP_MEMBERS ? s->m[s->active].costume : 0;

    if (!Port_GameplayModern()) {
        return;
    }
    s->transformDefault = BtlParam_GetUnkAC(chr);
    s->transformCount = 0;
    s->formAllowed = rd(chr, 0x1300) != 0;
    s->transformOverride = BtlChar_TestFlag(chr, 0x10F) != 0;
    bypassAllowed = s->transformOverride;

    for (i = 0; i < 4; i++) {
        FpTransform *t = &s->transforms[i];
        int sourceChara = s->active >= 0 && s->active < FP_MEMBERS ? s->m[s->active].chara : -1;
        int returnSlot = BtlAct_GetReturnTransformSlot(chr);
        int vegetaForwardSlot = sourceChara == 0x24 ? BtlAct_GetVegetaSsj4Slot(chr) : -1;
        int freezerFinalSlot = sourceChara == 0x5B ? BtlAct_GetFreezerFinalSlot(chr) : -1;
        int gohanUltimateSlot = sourceChara == 0x11 ? BtlAct_GetGohanUltimateSlot(chr) : -1;
        t->chara = BtlParam_GetSlotId(chr, i);
        if (!BtlAct_IsSpecialTransformSlot(chr, i)) {
            continue;
        }
        if (t->chara == 0xFF) {
            if (i == returnSlot) {
                /* Resolve the base portrait from the battle form/origin, not the HUD's member snapshot. */
                t->chara = BtlAct_GetReturnTransformChara(chr);
            } else if (sourceChara == 0x24 && i == vegetaForwardSlot) {
                /* Costume without a native base-form slot: synthesize the SSJ4 destination. */
                t->chara = 0x26;
            } else if (sourceChara == 0x5B && i == freezerFinalSlot) {
                /* Freezer first form's alternate direct route to final form. */
                t->chara = 0x5E;
            } else if (sourceChara == 0x11 && i == gohanUltimateSlot) {
                /* Gohan base's additional route to Ultimate Gohan; native slots remain untouched. */
                t->chara = 0x15;
            } else {
                continue;
            }
            t->present = 1;
            t->costume = 0;
            transform_portrait_path(side, i, t->chara, t->costume, t->path);
            t->cost = 0;
            t->sequence = 0;
            t->kind = 0;
            t->usable = BtlAct_CanTransform(chr, (unsigned)i, 0, !bypassAllowed) != 0;
            t->affordable = 1;
            t->selectable = BtlAct_CanTransform(chr, (unsigned)i, 1, !bypassAllowed) != 0;
            s->transformCount++;
            continue;
        }
        t->present = 1;
        s->transformCount++;
        t->costume = costume;
        /* When linked transformations are enabled, show the actual SSJ4 destination
           for the two native slots redirected by BtlAct_QueueTransform. Otherwise
           retain the original base-form target shown by the game's slot table. */
        if (Port_GameplayLinkedTransformations()) {
            if (sourceChara == 0x06 && t->chara == 0x03) {
                t->chara = 0x0A;
                t->costume = 0;
            } else if (sourceChara == 0x24 && t->chara == 0x22) {
                t->chara = 0x26;
                t->costume = 0;
            }
        }
        transform_portrait_path(side, i, t->chara, t->costume, t->path);
        t->cost = BtlAct_GetTransformCost(chr, i);
        t->sequence = BtlParam_GetSlotA0(chr, i);
        t->kind = BtlParam_GetSlotA4(chr, i);
        /* Match the original input path: flag 0x10F bypasses form.allowed. */
        t->usable = BtlAct_CanTransform(chr, (unsigned)i, 0, !bypassAllowed) != 0;
        t->affordable = s->ki >= t->cost;
        t->selectable = BtlAct_CanTransform(chr, (unsigned)i, 1, !bypassAllowed) != 0;
    }
}

/* Read the native three fusion slots and apply the same eligibility checks as the battle action code. */
static void read_fusions(FpSide *s, uint8_t GAME_PTR chr, int side) {
    int i, partner, bypassAllowed;
    if (!Port_GameplayModern()) return;
    bypassAllowed = s->transformOverride;
    for (i = 0; i < 3; i++) {
        FpTransform *f = &s->fusions[i];
        f->chara = BtlParam_GetUnkB4(chr, i);
        if (f->chara == 0xFF) continue;
        f->present = 1; f->costume = 0;
        transform_portrait_path(side, i + 4, f->chara, 0, f->path);
        f->cost = BtlParam_GetCostAE(chr, i);
        f->sequence = BtlParam_GetUnkB1(chr, i);
        f->kind = BtlParam_GetUnkB7(chr, i);
        partner = -1;
        f->usable = (f->sequence == 1 || f->sequence == 2) &&
                    BtlAct_CanFuse(chr, i, 0, !bypassAllowed, &partner) != 0;
        f->affordable = BtlMember_HasBlast(chr, f->cost) != 0;
        partner = -1;
        f->selectable = (f->sequence == 1 || f->sequence == 2) &&
                        BtlAct_CanFuse(chr, i, 1, !bypassAllowed, &partner) != 0;
        s->fusionCount++;
    }
}

static void read_side(FpState *st, int side) {
    FpSide *s = &st->side[side];
    uint8_t GAME_PTR chr = (uint8_t GAME_PTR)BtlChar_FindBySide(side);
    uint8_t GAME_PTR foe = (uint8_t GAME_PTR)BtlChar_FindBySide(side ^ 1);
    uint8_t GAME_PTR m;
    int i, objChara;

    memset(s, 0, sizeof(*s));
    s->next = -1;
    s->techniqueId = s->techniqueSlot = -1;
    s->moveId = s->moveSlot = s->moveKind = -1;
    s->formName[0] = 0;
    if (chr == NULL) {
        return;
    }
    s->active = rd(chr, CHR_ACTIVE);
    s->count = rd(chr, CHR_MEMBER_COUNT);
    s->switchGauge = rd(chr, CHR_SWITCH_GAUGE);
    s->transformSelectorOpen = Port_TransformSelectorOpen(rd(chr, CHR_PAD));
    s->selectorMode = Port_TransformSelectorMode(rd(chr, CHR_PAD));
    if (s->count < 1 || s->count > FP_MEMBERS || s->active < 0 || s->active >= s->count) {
        return;
    }
    s->found = 1;
    objChara = BtlCharApi_GetChara(side);
    for (i = 0; i < s->count; i++) {
        FpMember *o = &s->m[i];
        m = chr + CHR_MEMBERS + i * MEMBER_SIZE;
        o->present = rd(m, MEMBER_PRESENT) != 0;
        o->chara = i == s->active && objChara >= 0 && objChara < CHARA_MAX ? objChara : rd(m, MEMBER_CHARA);
        o->costume = rd(m, MEMBER_COSTUME);
        o->hp = rd(m, MEMBER_GAUGE + 0x00);
        o->hpMax = rd(m, MEMBER_GAUGE + 0x04);
        if (o->present) {
            portrait_path(side, i, o->chara, o->costume);
            memcpy(o->path, sPath[side][i], FP_PATH);
        }
    }
    /* Show the switch selector when another team member exists, even if defeated. */
    {
        int hasReserve = 0;
        for (i = 0; i < s->count; i++) {
            if (i != s->active && s->m[i].present) {
                hasReserve = 1;
                break;
            }
        }
        s->selectorOpen = hasReserve &&
            (Port_ModernTeamSelectorOpen(rd(chr, CHR_PAD)) ||
             (Port_GameplayClassicControls() && Port_ClassicTeamSelectorOpen(rd(chr, CHR_PAD))));
    }
    m = chr + CHR_MEMBERS + s->active * MEMBER_SIZE;
    s->ki = rd(m, MEMBER_GAUGE + 0x0C);
    s->kiMax = rd(m, MEMBER_GAUGE + 0x10);
    s->blast = rd(m, MEMBER_GAUGE + 0x14);
    s->blastMax = rd(m, MEMBER_GAUGE + 0x18);
    s->maxPower = rd(m, MEMBER_GAUGE + 0x1C);
    s->poweredUp = BtlChar_TestFlag(chr, CHR_POWERED_UP) != 0;
    i = rd(chr, CHR_SWITCH_TARGET); /* (raw: BtlMember_GetSwitchTarget would move it) */
    if (i >= 0 && i < s->count && i != s->active && s->m[i].present && s->m[i].hp > 0) {
        s->next = i;
    }
    s->action = BtlAct_GetCurrent(chr);
    {
        int action = s->action, queued = rd(chr, 0x954);
        int id = -1, slot = -1, kind = -1;
        if (queued == 0x105) queued = rd(chr, 0x958);
        if (action >= 0xEC && action <= 0xF0) { kind = 3; id = rd(chr, 0x12D0); }
        else if (queued >= 0xEC && queued <= 0xF0) { kind = 3; id = rd(chr, 0x12D0); }
        else {
            int candidate = action, cls;
            if (!((action >= 0xFD && action <= 0x102) || BtlAct_IsTechniqueId(action))) candidate = queued;
            cls = BtlAct_GetIdClass(chr, candidate);
            if (cls >= 0 && cls <= 1) { kind = 0; slot = cls; id = BtlSkill_GetId(chr, cls); }
            else if (cls >= 2 && cls <= 4 && BtlAct_IsTechniqueId(candidate)) {
                slot = cls; kind = cls == 4 ? 2 : 1; id = BtlSuper_GetId(chr, cls);
            }
        }
        if (kind >= 0 && id >= 0) {
            if (!sMoveActive[side] || sMoveId[side] != id || sMoveKind[side] != kind) sMoveSeq[side]++;
            sMoveActive[side] = 1; sMoveId[side] = id; sMoveKind[side] = kind;
            s->moveId = id; s->moveSlot = slot; s->moveKind = kind;
            if (kind == 3) {
                const char *name = PortPanels_CharaName(id);
                snprintf(s->formName, sizeof(s->formName), "%s", name != NULL ? name : "");
            }
        } else { sMoveActive[side] = 0; sMoveId[side] = sMoveKind[side] = -1; s->formName[0] = 0; }
        s->moveSeq = sMoveSeq[side];
    }
    if (s->action >= 0x106 && s->action <= 0x132) {
        int slot = (s->action - 0x106) % 3 + 2;
        int id = BtlSuper_GetId(chr, slot);
        s->techniqueId = id; s->techniqueSlot = slot;
        if (!sTechniqueActive[side] || sTechniqueId[side] != id) sTechniqueSeq[side]++;
        sTechniqueActive[side] = 1; sTechniqueId[side] = id;
    } else { sTechniqueActive[side] = 0; sTechniqueId[side] = -1; }
    s->techniqueSeq = sTechniqueSeq[side];
    s->cpu = BattleSide_IsCpu(side) != 0;
    s->chargeHeld = BtlInput_IsHeld(chr, BTLB_CHARGE) != 0;
    /* Preserve the existing techniques-panel trigger: modern gameplay uses L1 while locked on. */
    read_transforms(s, chr, side);
    read_fusions(s, chr, side);
    s->panelHeld = Port_GameplayModern() && !s->cpu
                       ? (BtlInput_IsHeld(chr, BTLB_LOCKON) && BtlChar_TestFlag(chr, 5)) != 0
                       : BtlInput_IsHeld(chr, BTLB_CHARGE) != 0;
    {
        uint8_t GAME_PTR obj = (uint8_t GAME_PTR)BtlChar_GetObj(chr);
        uint32_t at = obj != NULL ? (uint32_t)rd(obj, OBJ_NAMES) : 0;
        const uint16_t *names = at != 0 ? (const uint16_t *)Port_Ptr(at) : NULL;
        for (i = 0; i < FP_MOVES; i++) {
            entry_name(names, i, s->moves[i].name, (int)sizeof(s->moves[i].name));
            s->moves[i].cost = s->moves[i].name[0] == '\0' ? 0 : i < 2 ? BtlSkill_GetBlastCost(chr, i) : BtlSuper_GetKiCost(chr, i);
            s->moves[i].id = s->moves[i].name[0] == 0 ? -1 : i < 2 ? BtlSkill_GetId(chr, i) : BtlSuper_GetId(chr, i);
        }
    }
    if (foe != NULL) {
        s->comboDamage = rd(foe, CHR_COMBO + 0x00);
        s->comboHits = rd(foe, CHR_COMBO + 0x04);
        s->comboTimer = rd(foe, CHR_COMBO + 0x08);
    }
}

/* What the game's HUD is given (src/battle/hud_b.c, hud_c_b.c, hud_e_c.c), for HUDs the port draws (the script mods):
   1 timer (value, is a clock), 2 status icons (mask, raised), 3 combo hits, 4 combo damage, 5 event message. Blanks
   run again after a rollback give nothing (they were given already, or will be). */
static struct {
    int timer, timerClock, timerSet;
    int statMask[2], statUp[2], hits[2], damage[2], msg[2];
    unsigned hitSeq[2], msgSeq[2];
} sFeed = {0, 1, 0, {0, 0}, {0, 0}, {0, 0}, {-1, -1}, {0, 0}, {0, 0}, {0, 0}};

void Port_HudFeed(int kind, int side, int a, int b) {
    if (gPortResim || side < 0 || side > 1) {
        return;
    }
    switch (kind) {
    case 1: sFeed.timer = a; sFeed.timerClock = b; sFeed.timerSet = 1; break;
    case 2: sFeed.statMask[side] = a & 15; sFeed.statUp[side] = b & 15; break;
    case 3:
        if (a != sFeed.hits[side]) {
            sFeed.hitSeq[side]++;
        }
        sFeed.hits[side] = a;
        break;
    case 4: sFeed.damage[side] = a; break;
    case 5: sFeed.msg[side] = a; sFeed.msgSeq[side]++; break;
    }
}

/* Native Modern HUD replacement mask; shared with the render thread atomically. */
extern int Port_Setting(const char *name, int def);
extern int Port_GameplayModern(void);
static int sMhDirty = 1;
static int sMhOn;
static int sMhHide;
void Port_ModernHudChanged(void) { __atomic_store_n(&sMhDirty, 1, __ATOMIC_RELEASE); }
int Port_ModernHudHidden(void) { return __atomic_load_n(&sMhHide, __ATOMIC_ACQUIRE); }

void PortPanels_GameTick(void) {
    static FpState st;
    FpHud GAME_PTR h;

    if (gPortResim) {
        return;
    }
    memset(&st, 0, sizeof(st));
    if (gBtlChars != NULL && gBtlSeq != NULL) {
        st.mode = Battle_GetMode();
        read_side(&st, 0);
        read_side(&st, 1);
        st.battle = st.side[0].found && st.side[1].found;
        h = gHud;
        // The original HUD draws captions only in mode 7, regardless of stale show flags.
        st.gauges = st.battle && st.mode != 7 && h != NULL && (h->flags & HUD_SHOW_GAUGES) != 0;
    }
    if (!st.battle) {
        memset(sPathKey, 0, sizeof(sPathKey)); /* (a mod switched between fights is looked up again) */
        memset(sTechniqueActive, 0, sizeof(sTechniqueActive));
        sTechniqueId[0] = sTechniqueId[1] = -1; sTechniqueSeq[0] = sTechniqueSeq[1] = 0;
        memset(sMoveActive, 0, sizeof(sMoveActive));
        sMoveId[0] = sMoveId[1] = sMoveKind[0] = sMoveKind[1] = -1;
        sMoveSeq[0] = sMoveSeq[1] = 0;
        memset(sTransformPathKey, 0, sizeof(sTransformPathKey));
        sFeed.timerSet = 0;
        sFeed.statMask[0] = sFeed.statMask[1] = 0;
        sFeed.hits[0] = sFeed.hits[1] = 0;
        sFeed.damage[0] = sFeed.damage[1] = -1;
    } else {
        int s;
        st.timer = sFeed.timer;
        st.timerClock = sFeed.timerClock;
        st.timerSet = sFeed.timerSet;
        for (s = 0; s < 2; s++) {
            st.side[s].statMask = sFeed.statMask[s];
            st.side[s].statUp = sFeed.statUp[s];
            st.side[s].hudHits = sFeed.hits[s];
            st.side[s].hudDamage = sFeed.damage[s];
            st.side[s].hitSeq = sFeed.hitSeq[s];
            st.side[s].msg = sFeed.msg[s];
            st.side[s].msgSeq = sFeed.msgSeq[s];
        }
    }
    /* Side 0 is P1. Save only a real human fighter and only after its portrait path is resolved. */
    if (st.battle && st.side[0].found && !st.side[0].cpu &&
        st.side[0].active >= 0 && st.side[0].active < st.side[0].count) {
        const FpMember *active = &st.side[0].m[st.side[0].active];
        if (active->present) save_last_player1_portrait(active);
    }
    if (__atomic_exchange_n(&sMhDirty, 0, __ATOMIC_ACQ_REL)) {
        sMhOn = Port_GameplayModern() != 0;
    }
    __atomic_store_n(&sMhHide, sMhOn && st.battle && st.gauges ? (1 | 2 | 4) : 0, __ATOMIC_RELEASE);
    __atomic_add_fetch(&sSeq, 1, __ATOMIC_ACQ_REL);
    memcpy(&sState, &st, sizeof(st));
    __atomic_add_fetch(&sSeq, 1, __ATOMIC_ACQ_REL);
    __atomic_store_n(&sWritten, 1, __ATOMIC_RELEASE);
}

int PortPanels_Read(FpState *out) {
    static FpState sLastRead; /* render-thread-owned fallback: never modified by the game thread */
    static int sHaveLastRead;
    unsigned a, b;
    int tries;

    if (!__atomic_load_n(&sWritten, __ATOMIC_ACQUIRE)) {
        return 0;
    }
    for (tries = 0; tries < 64; tries++) {
        a = __atomic_load_n(&sSeq, __ATOMIC_ACQUIRE);
        if (a & 1) {
            continue;
        }
        memcpy(out, &sState, sizeof(*out));
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        b = __atomic_load_n(&sSeq, __ATOMIC_ACQUIRE);
        if (a == b) {
            memcpy(&sLastRead, out, sizeof(sLastRead));
            sHaveLastRead = 1;
            return 1;
        }
    }

    /* A brief writer collision must not make the entire HUD disappear for one frame. */
    __atomic_add_fetch(&sReadFailures, 1, __ATOMIC_RELAXED);
    if (sHaveLastRead) {
        memcpy(out, &sLastRead, sizeof(*out));
        return 1;
    }
    return 0;
}

unsigned PortPanels_ReadFailures(void) {
    return __atomic_load_n(&sReadFailures, __ATOMIC_RELAXED);
}
