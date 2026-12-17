/* The fight panels: what the side bars show of a fight (gs/ui.cpp draws them). port/src/fight_panels.c reads the
   fight once per blank on the game's thread; the render thread takes a copy. C and C++. */
#ifndef PORT_FIGHT_PANELS_H
#define PORT_FIGHT_PANELS_H
#ifdef __cplusplus
extern "C" {
#endif

#define FP_MEMBERS 5 /* a side's member slots (include/battle/btl_char_member.h: BTL_MEMBER_SLOTS) */
#define FP_PATH 260
#define FP_MOVES 5 /* technique slots: 0, 1 skills (Blast 1, blast stocks), 2, 3 techniques (Blast 2, ki), 4 ultimate */

typedef struct FpMove {
    char name[64]; /* as the game shows it (UTF-8), "" when the fighter has none in that slot */
    int cost;      /* skills: blast gauge (100000 a stock); techniques: ki (20000 a bar) */
    int id;        /* internal skill / technique id from the fighter data; -1 when absent */
} FpMove;

typedef struct FpTransform {
    int present;       /* a target character exists in this slot */
    int chara;         /* target character id */
    int costume;       /* active member's costume, used for the target portrait */
    char path[FP_PATH]; /* target character's portrait path */
    int cost;          /* blast gauge units; 100000 = one stock */
    int sequence;      /* original transformation sequence 0..4 */
    int kind;          /* parameter +0xA4; kind 3 requires the stage moon flag */
    int usable;        /* original checks pass except for the Blast cost */
    int affordable;    /* the active member has enough Blast */
    int selectable;    /* BtlAct_CanTransform with the original input rules */
} FpTransform;

typedef struct FpMember {
    int present;  /* the slot holds a member */
    int chara;    /* character id (the active member's: the one on screen, after a transformation) */
    int costume;  /* costume code (8 and up: a skin of the mod grid) */
    int hp, hpMax; /* 10000 per bar */
    char path[FP_PATH]; /* host path of its large portrait ("" = none found) */
} FpMember;

typedef struct FpSide {
    int found;        /* the side has a fighter */
    int active;       /* the member that is fighting */
    int count;        /* member slots in use */
    int next;         /* the member a switch would bring in, -1 none */
    int ki, kiMax;    /* the active member's: 20000 per bar */
    int blast, blastMax; /* 100000 per stock */
    int maxPower;     /* 0..30000: the powered-up mode's timer */
    int poweredUp;
    int switchGauge;   /* 0..100000: real member-switch charge */
    int selectorOpen;  /* physical L1 + R2 chord, only in Gameplay modern */
    int transformSelectorOpen; /* R3 toggles the shared Sparking Zero transformation/fusion panel */
    int selectorMode; /* 0 = transformations, 1 = fusions */
    int comboHits, comboDamage, comboTimer; /* the combo this side is landing on the other */
    int action;       /* the active fighter's action (0x37: charging ki) */
    int techniqueId;  /* active Blast 2 / Ultimate technique id, -1 outside its action */
    int techniqueSlot;/* active technique slot: 2, 3 or 4; -1 outside a technique */
    unsigned techniqueSeq; /* increments once when a technique action begins */
    int moveId;
    int moveSlot;
    int moveKind; /* 0 skill, 1 special, 2 ultimate, 3 transformation; -1 none */
    unsigned moveSeq;
    char formName[64];
    int chargeHeld;   /* L2 is physically held (kept for existing Lua / HUD consumers) */
    int panelHeld;    /* modern human: L1 while locked on; classic / CPU: L2 */
    int cpu;          /* the side is played by the computer (BattleSide_IsCpu) */
    FpMove moves[FP_MOVES];
    int transformCount;    /* number of non-empty transformation slots */
    int transformDefault;  /* default slot index, -1 when none */
    int formAllowed;        /* fighter +0x1300: original mode/script permission */
    int transformOverride; /* flag 0x10F: original input bypasses formAllowed */
    FpTransform transforms[4];
    int fusionCount;
    FpTransform fusions[4]; /* three native fusion slots, drawn in the same four-button selector */
    /* what the game's HUD was given for this side (src/battle/hud_*.c, Port_HudFeed): */
    int statMask, statUp; /* status icons: bits 0..3 = attack, speed, defence, ki changed; set in statUp = raised */
    int hudHits;          /* the combo counter (below 2: not shown) */
    int hudDamage;        /* the combo damage (negative: not shown) */
    unsigned hitSeq;      /* counts each new hit count given */
    int msg;              /* the last event message (0..4) */
    unsigned msgSeq;      /* counts the messages given */
    FpMember m[FP_MEMBERS];
} FpSide;

typedef struct FpState {
    int battle;  /* a battle's fighters are there */
    int mode;     /* BattleRule.mode, captured on the game thread */
    int gauges;  /* the fight is on with its gauges shown */
    int timer;      /* what the timer shows: seconds left (-1: no limit), or a count */
    int timerClock; /* 1 = seconds, 0 = a count */
    int timerSet;   /* the HUD was given a timer this fight */
    FpSide side[2];
} FpState;

void PortPanels_GameTick(void);      /* the game's thread, once per blank */
int PortPanels_Read(FpState *out);   /* any thread: a consistent copy; 0 = nothing read yet */

#ifdef __cplusplus
}
#endif
#endif
