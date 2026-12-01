/*
 * DragonLR modern roster: isolated character-model preview.
 *
 * Reuses the game's model resource/object pipeline and orbit camera, but deliberately
 * does not initialise or update a stage, stage ambience, stage effects, or BtlScene.
 * BtlObj_UpdateAll is not used: its secondary-motion chain pass reads stage wind.
 */
#include "common.h"
#include "menu/dragonlr_modern_roster.h"
#include "battle/battle.h"
#include "battle/btl_obj.h"
#include "battle/bobj_a.h"
#include "battle/bobj_b.h"
#include "battle/orbit_cam.h"
#include "battle/view_a.h"
#include "sys/file.h"
#include "sys/gfx.h"
#include "sys/gfx_ot.h"
#include "sys/heap.h"

extern void *memset(void *dst, s32 c, u32 n);
extern void BtlObjDraw_Draw(void);

typedef struct DragonLRRosterPreviewSlot {
    BtlResSlot resource;
    s32 objectId;
    s32 chara;
    s32 costume;
    s32 damaged;
} DragonLRRosterPreviewSlot;

typedef struct DragonLRRosterPreview {
    DragonLRRosterPreviewSlot slot[2];
    s32 current;
    s32 pending;
    s32 pendingState; /* 0 idle, 1 file read, 2 object settling */
    s32 settleFrames;
    s32 wantedValid;
    s32 wantedChara;
    s32 wantedCostume;
    s32 wantedDamaged;
    s32 initialized;
} DragonLRRosterPreview;

static DragonLRRosterPreview sRosterPreview;

static s32 DragonLRRosterPreview_Same(const DragonLRRosterPreviewSlot *slot) {
    return sRosterPreview.wantedValid &&
           slot->chara == sRosterPreview.wantedChara &&
           slot->costume == sRosterPreview.wantedCostume &&
           slot->damaged == sRosterPreview.wantedDamaged;
}

static void DragonLRRosterPreview_FreeSlot(s32 index) {
    DragonLRRosterPreviewSlot *slot;

    if (index < 0 || index >= 2) {
        return;
    }
    slot = &sRosterPreview.slot[index];
    if (slot->objectId >= 0) {
        BtlObj_Destroy(slot->objectId);
        slot->objectId = -1;
    }
    BtlRes_FreeSingle(&slot->resource);
    memset(slot, 0, sizeof(*slot));
    slot->objectId = -1;
}

static void DragonLRRosterPreview_DiscardPending(void) {
    if (sRosterPreview.pending >= 0) {
        DragonLRRosterPreview_FreeSlot(sRosterPreview.pending);
    }
    sRosterPreview.pending = -1;
    sRosterPreview.pendingState = 0;
    sRosterPreview.settleFrames = 0;
}

static void DragonLRRosterPreview_ClearCurrent(void) {
    if (sRosterPreview.current >= 0) {
        DragonLRRosterPreview_FreeSlot(sRosterPreview.current);
    }
    sRosterPreview.current = -1;
}

static void DragonLRRosterPreview_StartLoad(void) {
    DragonLRRosterPreviewSlot *slot;
    s32 index;
    s32 file;

    if (!sRosterPreview.wantedValid || sRosterPreview.pendingState != 0) {
        return;
    }
    if (sRosterPreview.current >= 0 &&
        DragonLRRosterPreview_Same(&sRosterPreview.slot[sRosterPreview.current])) {
        return;
    }

    index = sRosterPreview.current == 0 ? 1 : 0;
    slot = &sRosterPreview.slot[index];
    memset(slot, 0, sizeof(*slot));
    slot->objectId = -1;
    slot->chara = sRosterPreview.wantedChara;
    slot->costume = sRosterPreview.wantedCostume;
    slot->damaged = sRosterPreview.wantedDamaged;
    file = ChrView_GetModelFile(slot->chara, slot->costume, slot->damaged);

    /* fromHeap=1 lets File_Request own a correctly sized buffer for the selected file. */
    BtlRes_LoadSingle(1, &slot->resource, file);
    sRosterPreview.pending = index;
    sRosterPreview.pendingState = 1;
}

static void DragonLRRosterPreview_SetupCamera(s32 chara) {
    ChrViewInfo *info = ChrView_GetCharaInfo((u32)chara);

    OrbitCam_Reset();
    if (info == NULL) {
        return;
    }
    OrbitCam_SetFloorClamp(1);
    OrbitCam_SetTarget(0.0f, info->targetY, 0.0f);
    OrbitCam_SetAngles(0.0f, 3.14159265f, 0.0f);
    OrbitCam_SetDist(info->dist);
    OrbitCam_SetDistRange(info->dist, info->dist);
    OrbitCam_SetPitchLimit(0.78539816f);
}

static void DragonLRRosterPreview_FinishLoad(void) {
    DragonLRRosterPreviewSlot *slot;
    BtlObj *obj;
    s32 id;

    slot = &sRosterPreview.slot[sRosterPreview.pending];
    if (!sRosterPreview.wantedValid || !DragonLRRosterPreview_Same(slot)) {
        DragonLRRosterPreview_DiscardPending();
        return;
    }
    if (slot->resource.file[0].buf == NULL || slot->resource.file[0].size <= 0) {
        DragonLRRosterPreview_DiscardPending();
        return;
    }

    id = BtlObj_Create(3, &slot->resource, 1);
    if (id < 0) {
        DragonLRRosterPreview_DiscardPending();
        return;
    }
    slot->objectId = id;
    obj = BtlObj_Get(id);
    if (obj == NULL) {
        DragonLRRosterPreview_DiscardPending();
        return;
    }
    BtlObjAnim_PlayModel((BobjObj *)obj, 7, 2);
    BtlObj_SetPartVisible((BObj *)obj, 0, 0);
    sRosterPreview.pendingState = 2;
    sRosterPreview.settleFrames = 3;
}

static void DragonLRRosterPreview_ActivatePending(void) {
    DragonLRRosterPreviewSlot *slot;
    BtlObj *obj;

    if (sRosterPreview.pending < 0) {
        return;
    }
    slot = &sRosterPreview.slot[sRosterPreview.pending];
    obj = BtlObj_Get(slot->objectId);
    if (obj == NULL) {
        DragonLRRosterPreview_DiscardPending();
        return;
    }

    BtlObj_SetPartVisible((BObj *)obj, 0, 1);
    DragonLRRosterPreview_ClearCurrent();
    sRosterPreview.current = sRosterPreview.pending;
    sRosterPreview.pending = -1;
    sRosterPreview.pendingState = 0;
    sRosterPreview.settleFrames = 0;
    DragonLRRosterPreview_SetupCamera(slot->chara);
}

static void DragonLRRosterPreview_UpdateObject(s32 index) {
    DragonLRRosterPreviewSlot *slot;
    BtlObj *obj;
    BobjObj *animObj;

    if (index < 0 || index >= 2) {
        return;
    }
    slot = &sRosterPreview.slot[index];
    if (slot->objectId < 0) {
        return;
    }
    obj = BtlObj_Get(slot->objectId);
    if (obj == NULL) {
        return;
    }
    animObj = (BobjObj *)obj;

    /* The model's embedded animation 7 loops without loading separate battle animation files. */
    if (obj->noAnim == 0) {
        BtlObjAnim_Step(animObj);
        BtlObjAnim_SamplePose(animObj);
        BtlObjAnim_UpdateEvents(animObj);
        BtlObjPose_CalcMatrices(animObj);
    }

    BtlObj_UpdateBounds(obj, &obj->state);
    BtlObj_UpdateFace((BObj *)obj);
    BtlObj_UpdateAlpha(obj);
}

s32 DragonLRModernRoster_PreviewInit(void) {
    if (sRosterPreview.initialized) {
        return 1;
    }
    /* The selector must not take ownership of a battle or another menu's object system. */
    if (BtlObj_IsInit() || gOrbitCam != NULL) {
        return 0;
    }

    memset(&sRosterPreview, 0, sizeof(sRosterPreview));
    sRosterPreview.current = -1;
    sRosterPreview.pending = -1;
    sRosterPreview.slot[0].objectId = -1;
    sRosterPreview.slot[1].objectId = -1;
    sRosterPreview.wantedChara = -1;

    Battle_GetWork()->flags &= ~BATTLE_FLAG_PAUSE;
    BtlObj_Init(0);
    BtlObj_SetUnk44FC4(1.0f);
    OrbitCam_Init();
    Ot_Init();
    sRosterPreview.initialized = 1;
    return 1;
}

void DragonLRModernRoster_PreviewSetCharacter(s32 chara, s32 costume, s32 damaged) {
    if (!sRosterPreview.initialized) {
        return;
    }
    if (chara < 0 || chara >= CHRVIEW_CHARA_COUNT ||
        ChrView_GetCharaInfo((u32)chara) == NULL) {
        sRosterPreview.wantedValid = 0;
        sRosterPreview.wantedChara = -1;
        return;
    }
    sRosterPreview.wantedValid = 1;
    sRosterPreview.wantedChara = chara;
    sRosterPreview.wantedCostume = costume;
    sRosterPreview.wantedDamaged = damaged != 0;
}

void DragonLRModernRoster_PreviewUpdate(void) {
    if (!sRosterPreview.initialized) {
        return;
    }

    if (!sRosterPreview.wantedValid) {
        DragonLRRosterPreview_ClearCurrent();
        if (sRosterPreview.pendingState == 2) {
            DragonLRRosterPreview_DiscardPending();
        }
    } else if (sRosterPreview.pending >= 0 &&
               sRosterPreview.pendingState == 2 &&
               !DragonLRRosterPreview_Same(&sRosterPreview.slot[sRosterPreview.pending])) {
        DragonLRRosterPreview_DiscardPending();
    }

    if (sRosterPreview.pendingState == 1 && File_UpdateRequests()) {
        DragonLRRosterPreview_FinishLoad();
    }

    if (sRosterPreview.pendingState == 2) {
        if (sRosterPreview.settleFrames > 0) {
            sRosterPreview.settleFrames--;
        }
        if (sRosterPreview.settleFrames == 0) {
            if (sRosterPreview.wantedValid &&
                DragonLRRosterPreview_Same(&sRosterPreview.slot[sRosterPreview.pending])) {
                DragonLRRosterPreview_ActivatePending();
            } else {
                DragonLRRosterPreview_DiscardPending();
            }
        }
    }

    if (sRosterPreview.wantedValid && sRosterPreview.pendingState == 0) {
        DragonLRRosterPreview_StartLoad();
    }

    if (sRosterPreview.current >= 0 || sRosterPreview.pendingState == 2) {
        OrbitCam_Update(1);
        DragonLRRosterPreview_UpdateObject(sRosterPreview.current);
        if (sRosterPreview.pendingState == 2) {
            DragonLRRosterPreview_UpdateObject(sRosterPreview.pending);
        }
        BtlObj_UpdateVisibility(0);
        BtlObj_FinishVisibility(0);
    }
}

void DragonLRModernRoster_PreviewDraw(void) {
    if (!sRosterPreview.initialized || sRosterPreview.current < 0) {
        return;
    }
    Gfx_MarkPass(2);
    BtlObjDraw_Draw();
    Gfx_MarkPass(4);
    Gfx_AddDefaultEnv();
    Ot_Draw();
    Gfx_MarkPass(0);
}

void DragonLRModernRoster_PreviewTerm(void) {
    if (!sRosterPreview.initialized) {
        return;
    }

    /* Do not cancel the shared File_Request queue: let an in-flight preview read finish first. */
    if (sRosterPreview.pendingState == 1) {
        while (!File_UpdateRequests()) {
        }
    }
    DragonLRRosterPreview_DiscardPending();
    DragonLRRosterPreview_ClearCurrent();
    BtlObj_Term();
    OrbitCam_Term();
    Ot_Term();
    memset(&sRosterPreview, 0, sizeof(sRosterPreview));
    sRosterPreview.current = -1;
    sRosterPreview.pending = -1;
}
