/*
 * DragonLR modern roster: two character previews in one shared scene.
 *
 * Each player owns an independent current/pending model pair. Both models are drawn
 * together through one orbit camera, matching the original two-player character
 * reference screen. The selected stage is loaded as a protected resource and rendered
 * behind both models; stage ambience is muted and each fighter keeps its own preview
 * animation and secondary-chain simulation. A temporary diagnostic switch can disable
 * stage loading, updating and drawing independently while preserving the character preview path.
 */
#include "common.h"
#include "menu/dragonlr_modern_roster.h"
#include "port_settings.h"
#include "battle/battle.h"
#include "battle/btl_obj.h"
#include "battle/bobj_a.h"
#include "battle/bobj_b.h"
#include "battle/orbit_cam.h"
#include "battle/view_a.h"
#include "sys/file.h"
#include "sys/common.h"
#include "sys/heap.h"
#include "sys/gfx.h"
#include "sys/gfx_ot.h"

extern void *memset(void *dst, s32 c, u32 n);
extern void BtlObjDraw_Draw(void);
extern void StgModel_InitStage(void);
extern void StgModel_UpdateAnims(void);
extern void StgModel_Cull(void *view);
extern void StgModel_Draw(void *view);
extern void StgFx_Init(void);
extern void StgFx_Term(void);
extern void StgFx_DrawPreNoCheck(void);
extern void BtlStage_Term(void);
extern void StgAmb_Term(void);
#ifdef PORT
extern int Port_StageBufSize(void);
extern unsigned Port_GameBigAlloc(int size);

/* DIAGNOSTIC ONLY (heap / NULL-buffer investigation): one log line with the heap's state. The port writes it
   (plat_file.c Port_DiagLog); the numbers come from the heap's own getters (heap.c; not declared in heap.h). */
extern void Port_DiagLog(const char *what, int a, int b, int c, int heapFree, unsigned heapLargest, int heapUsed, int pending);
extern s32 Heap_GetFreeSize(void);
extern u32 Heap_GetLargestFree(void);
extern s32 Heap_GetUsedSize(void);

static void DragonLRRosterPreview_DiagLog(const char *what, s32 a, s32 b, s32 c) {
    Port_DiagLog(what, (int)a, (int)b, (int)c, (int)Heap_GetFreeSize(), (unsigned)Heap_GetLargestFree(),
                 (int)Heap_GetUsedSize(), (int)File_GetPendingCount());
}
#define DLR_DIAG(what, a, b, c) DragonLRRosterPreview_DiagLog((what), (a), (b), (c))
#else
#define DLR_DIAG(what, a, b, c) ((void)0)
#endif

/* Diagnostic build: load the stage file only; skip stage initialization, update and draw. */
#define DRAGONLR_PREVIEW_TEST_DISABLE_STAGE 0
#define DRAGONLR_PREVIEW_TEST_DISABLE_STAGE_INIT 1
#define DRAGONLR_PREVIEW_TEST_DISABLE_STAGE_UPDATE 1
#define DRAGONLR_PREVIEW_TEST_DISABLE_STAGE_DRAW 1

/* BattleRes.stage is at gCommonRes + 0x24; the preview owns this pointer until teardown. */
typedef struct DragonLRPreviewStageRes {
    u8 unk0[0x24];
    void *stage;
} DragonLRPreviewStageRes;

#define DRAGONLR_PREVIEW_STAGE_RANDOM 0x23
#define DRAGONLR_PREVIEW_STAGE_FILE_BASE 0x171
#ifdef PORT
#define DRAGONLR_PREVIEW_ADDED_STAGE_FILE(stage) (0xD48 + 70000 + ((stage) - 0x24))
#define DRAGONLR_PREVIEW_STAGE_FILE(stage) ((stage) >= 0x24 ? DRAGONLR_PREVIEW_ADDED_STAGE_FILE(stage) : (stage) + DRAGONLR_PREVIEW_STAGE_FILE_BASE)
#else
#define DRAGONLR_PREVIEW_STAGE_FILE(stage) ((stage) + DRAGONLR_PREVIEW_STAGE_FILE_BASE)
#endif

#define DRAGONLR_PREVIEW_PLAYERS 2
#define DRAGONLR_PREVIEW_SLOTS 2
/* Each character plays motion 7 from its own model file. */
#define DRAGONLR_PREVIEW_CHARACTER_ANIM 7

typedef struct DragonLRRosterPreviewSlot {
    BtlResSlot resource;
    s32 objectId;
    s32 chara;
    s32 costume;
    s32 damaged;
    s32 poseReady;
} DragonLRRosterPreviewSlot;

typedef struct DragonLRRosterPreviewPlayer {
    DragonLRRosterPreviewSlot slot[DRAGONLR_PREVIEW_SLOTS];
    s32 current;
    s32 pending;
    s32 pendingState; /* 0 idle, 1 file read, 2 object settling */
    s32 settleFrames;
    s32 wantedValid;
    s32 wantedChara;
    s32 wantedCostume;
    s32 wantedDamaged;
    f32 screenX;
    f32 yaw;
    f32 scale;
    f32 yOffset;
    s32 placementValid;
} DragonLRRosterPreviewPlayer;

typedef struct DragonLRRosterPreview {
    DragonLRRosterPreviewPlayer player[DRAGONLR_PREVIEW_PLAYERS];
    s32 split;
    s32 cameraReady;
    s32 cameraChara;
    s32 stageId;
    void *stageFile;
    s32 stageLoading;
    s32 stageLoaded;
    s32 stageReady;
    s32 initialized;
} DragonLRRosterPreview;

static DragonLRRosterPreview sRosterPreview;

static DragonLRPreviewStageRes *DragonLRRosterPreview_StageRes(void) {
    return (DragonLRPreviewStageRes *)gCommonRes;
}

/* Ends the current stage before its file buffer is released. */
static void DragonLRRosterPreview_ReleaseStage(void) {
    if (sRosterPreview.stageFile != NULL && sRosterPreview.stageLoading) {
        File_CancelProtectedRequest(sRosterPreview.stageFile);
    }
    if (sRosterPreview.stageReady) {
        StgFx_Term();
        BtlStage_Term();
    }
    if (sRosterPreview.stageFile != NULL) {
        Heap_Free(sRosterPreview.stageFile);
    }
    DragonLRRosterPreview_StageRes()->stage = NULL;
    sRosterPreview.stageFile = NULL;
    sRosterPreview.stageLoading = 0;
    sRosterPreview.stageLoaded = 0;
    sRosterPreview.stageReady = 0;
}

/* The menu supplies the real stage id; 0x23 is the random entry, not a model file. */
void DragonLRModernRoster_PreviewSetStage(s32 stage) {
#if DRAGONLR_PREVIEW_TEST_DISABLE_STAGE
    /* Diagnostic build: never request or replace a 3D stage. */
    (void)stage;
#else
    if (!sRosterPreview.initialized) {
        return;
    }
    if (stage == DRAGONLR_PREVIEW_STAGE_RANDOM || stage < 0) {
        stage = -1;
    }
    if (sRosterPreview.stageId == stage) {
        return;
    }
    DragonLRRosterPreview_ReleaseStage();
    sRosterPreview.stageId = stage;
#endif
}

static s32 DragonLRRosterPreview_Same(const DragonLRRosterPreviewPlayer *player,
                                      const DragonLRRosterPreviewSlot *slot) {
    return player->wantedValid &&
           slot->chara == player->wantedChara &&
           slot->costume == player->wantedCostume &&
           slot->damaged == player->wantedDamaged;
}

static void DragonLRRosterPreview_FreeSlot(DragonLRRosterPreviewSlot *slot) {
    /* A pending asynchronous read must be detached before BtlRes_FreeSingle releases its buffer. */
    File_CancelProtectedRequest(slot->resource.file[0].buf);
    if (slot->objectId >= 0) {
        BtlObj_Destroy(slot->objectId);
        slot->objectId = -1;
    }
    BtlRes_FreeSingle(&slot->resource);
    memset(slot, 0, sizeof(*slot));
    slot->objectId = -1;
}

static void DragonLRRosterPreview_DiscardPending(DragonLRRosterPreviewPlayer *player) {
    if (player->pending >= 0) {
        DragonLRRosterPreview_FreeSlot(&player->slot[player->pending]);
    }
    player->pending = -1;
    player->pendingState = 0;
    player->settleFrames = 0;
}

static void DragonLRRosterPreview_ClearCurrent(DragonLRRosterPreviewPlayer *player) {
    if (player->current >= 0) {
        DragonLRRosterPreview_FreeSlot(&player->slot[player->current]);
    }
    player->current = -1;
}

static void DragonLRRosterPreview_StartLoad(DragonLRRosterPreviewPlayer *player) {
    DragonLRRosterPreviewSlot *slot;
    s32 index;
    s32 file;

    if (!player->wantedValid || player->pendingState != 0) {
        return;
    }
    if (player->current >= 0 &&
        DragonLRRosterPreview_Same(player, &player->slot[player->current])) {
        return;
    }

    index = player->current == 0 ? 1 : 0;
    slot = &player->slot[index];
    memset(slot, 0, sizeof(*slot));
    slot->objectId = -1;
    slot->chara = player->wantedChara;
    slot->costume = player->wantedCostume;
    slot->damaged = player->wantedDamaged;
    file = ChrView_GetModelFile(slot->chara, slot->costume, slot->damaged);

    /* This request is protected: the menu may cancel its portrait/stage reads without freeing this model buffer. */
    DLR_DIAG("model load begin", file, slot->chara, slot->costume);
    BtlRes_LoadSingleProtected(1, &slot->resource, file);
    DLR_DIAG("model request queued", file, slot->resource.file[0].size, slot->resource.file[0].buf != NULL);
    player->pending = index;
    player->pendingState = 1;
}

static void DragonLRRosterPreview_SetupCamera(s32 split, s32 chara) {
    ChrViewInfo *info;

    if (split) {
        info = ChrView_GetCharaInfo(0);
    } else {
        info = ChrView_GetCharaInfo((u32)chara);
    }
    if (info == NULL) {
        return;
    }

    OrbitCam_Reset();
    OrbitCam_SetFloorClamp(1);
    OrbitCam_SetTarget(0.0f, info->targetY, 0.0f);
    OrbitCam_SetAngles(0.0f, 3.14159265f, 0.0f);
    if (split) {
        OrbitCam_SetDist(info->dist / 0.8f);
        OrbitCam_SetDistRange(info->dist / 0.8f, info->dist / 0.8f);
    } else {
        OrbitCam_SetDist(info->dist);
        OrbitCam_SetDistRange(info->dist, info->dist);
    }
    OrbitCam_SetPitchLimit(0.78539816f);
    sRosterPreview.cameraChara = split ? -1 : chara;
    sRosterPreview.cameraReady = 1;
}

static void DragonLRRosterPreview_FinishLoad(DragonLRRosterPreviewPlayer *player) {
    DragonLRRosterPreviewSlot *slot;
    BtlObj *obj;
    s32 id;

    if (player->pending < 0) {
        return;
    }
    slot = &player->slot[player->pending];
    if (!DragonLRRosterPreview_Same(player, slot)) {
        DragonLRRosterPreview_DiscardPending(player);
        return;
    }
    if (slot->resource.file[0].buf == NULL || slot->resource.file[0].size <= 0) {
        DragonLRRosterPreview_DiscardPending(player);
        return;
    }

    DLR_DIAG("model create begin", slot->chara, slot->costume, slot->resource.file[0].size);
    id = BtlObj_Create(3, &slot->resource, 1);
    DLR_DIAG("model create result", id, slot->chara, slot->costume);
    if (id < 0) {
        DragonLRRosterPreview_DiscardPending(player);
        return;
    }
    slot->objectId = id;
    obj = BtlObj_Get(id);
    if (obj == NULL) {
        DragonLRRosterPreview_DiscardPending(player);
        return;
    }

    /* Play this character model's own motion 7; no external model or retargeting. */
    BtlObjAnim_PlayModel((BobjObj *)obj, DRAGONLR_PREVIEW_CHARACTER_ANIM, BOBJ_PLAY_LOOP);
    DLR_DIAG("model animation started", id, DRAGONLR_PREVIEW_CHARACTER_ANIM, 0);
    /* Match ChrView: this model is a preview, not a fighter whose camera checks near-body collision. */
    obj->state.flags &= ~BTL_OBJ_FLAG_CHECK_NEAR;
    BtlObj_SetPartVisible((BObj *)obj, 0, 0);
    player->pendingState = 2;
    player->settleFrames = 3;
}

static void DragonLRRosterPreview_ActivatePending(DragonLRRosterPreviewPlayer *player, s32 side) {
    DragonLRRosterPreviewSlot *slot;
    BtlObj *obj;

    if (player->pending < 0) {
        return;
    }
    slot = &player->slot[player->pending];
    obj = BtlObj_Get(slot->objectId);
    if (obj == NULL) {
        DragonLRRosterPreview_DiscardPending(player);
        return;
    }

    BtlObj_SetPartVisible((BObj *)obj, 0, 1);
    DLR_DIAG("model activated", slot->objectId, slot->chara, side);
    DragonLRRosterPreview_ClearCurrent(player);
    player->current = player->pending;
    player->pending = -1;
    player->pendingState = 0;
    player->settleFrames = 0;
    if (!sRosterPreview.split && side == 0) {
        DragonLRRosterPreview_SetupCamera(0, slot->chara);
    }
}

static void DragonLRRosterPreview_Project(f32 x, f32 y, f32 z, f32 *sx, f32 *sy) {
    Mtx44 *m = &gOrbitCam->view.world2screen;
    f32 w = x * m->m[0][3] + y * m->m[1][3] + z * m->m[2][3] + m->m[3][3];

    if (w == 0.0f) {
        w = 1.0f;
    }
    *sx = (x * m->m[0][0] + y * m->m[1][0] + z * m->m[2][0] + m->m[3][0]) / w - 1792.0f;
    *sy = (x * m->m[0][1] + y * m->m[1][1] + z * m->m[2][1] + m->m[3][1]) / w - 1824.0f;
}

static void DragonLRRosterPreview_PlaceObject(DragonLRRosterPreviewPlayer *player,
                                               DragonLRRosterPreviewSlot *slot) {
    BtlObj *obj;
    BobjObj *animObj;
    ChrViewInfo *info;
    ChrViewInfo *reference;
    f32 at0;
    f32 at1;
    f32 unused;
    f32 scale;
    f32 worldX;

    if (slot == NULL || slot->objectId < 0 || !player->placementValid) {
        return;
    }
    obj = BtlObj_Get(slot->objectId);
    if (obj == NULL) {
        return;
    }
    animObj = (BobjObj *)obj;
    info = ChrView_GetCharaInfo((u32)slot->chara);
    reference = ChrView_GetCharaInfo(0);
    if (info == NULL || (sRosterPreview.split && reference == NULL)) {
        return;
    }

    /* The camera frames character 0 in split mode, but each model projects against its own target height. */
    DragonLRRosterPreview_Project(0.0f, info->targetY, 0.0f, &at0, &unused);
    DragonLRRosterPreview_Project(1.0f, info->targetY, 0.0f, &at1, &unused);
    worldX = at1 != at0 ? (player->screenX - at0) / (at1 - at0) : 0.0f;
    scale = player->scale;
    if (sRosterPreview.split && info->dist > 0.0f && reference != NULL) {
        scale *= reference->dist / info->dist;
    }

    animObj->xf.pos.x = worldX;
    animObj->xf.pos.y = player->yOffset;
    animObj->xf.pos.z = 0.0f;
    animObj->xf.pos.w = 1.0f;
    animObj->xf.rot.y = player->yaw;
    animObj->xf.scale = scale;
    BtlObjXf_Update(animObj);
}

static void DragonLRRosterPreview_UpdateObject(DragonLRRosterPreviewPlayer *player, s32 index) {
    DragonLRRosterPreviewSlot *slot;
    BtlObj *obj;
    BobjObj *animObj;
    BObj *chainObj;
    Vec4 zeroMove = { 0.0f, 0.0f, 0.0f, 0.0f };

    if (index < 0 || index >= DRAGONLR_PREVIEW_SLOTS) {
        return;
    }
    slot = &player->slot[index];
    if (slot->objectId < 0) {
        return;
    }
    obj = BtlObj_Get(slot->objectId);
    if (obj == NULL) {
        return;
    }
    animObj = (BobjObj *)obj;
    chainObj = (BObj *)obj;
    DragonLRRosterPreview_PlaceObject(player, slot);

    /* Follow the original battle update order so chain velocity comes from the animated bone pose. */
    if (obj->noAnim == 0) {
        if (!slot->poseReady) {
            BtlObjPose_CalcMatrices(animObj);
            chainObj->push = zeroMove;
            chainObj->sway = 0.0f;
            chainObj->pushed = 0;
            slot->poseReady = 1;
        }
        BtlObj_SaveNodePositions(chainObj, 0);
        BtlObj_SetMoveVec(chainObj, &zeroMove);
        BtlObjAnim_Step(animObj);
        BtlObjAnim_SamplePose(animObj);
        BtlObjAnim_UpdateEvents(animObj);
        BtlObjPose_CalcMatrices(animObj);
        BtlObj_UpdateChains(chainObj);
        BtlObjPose_CalcMatrices(animObj);
    }
    BtlObj_UpdateBounds(obj, &obj->state);
    BtlObj_UpdateFace((BObj *)obj);
    BtlObj_UpdateAlpha(obj);
}

s32 DragonLRModernRoster_PreviewInit(void) {
    s32 i;

    if (sRosterPreview.initialized) {
        return 1;
    }
    if (BtlObj_IsInit() || gOrbitCam != NULL) {
        return 0;
    }

    memset(&sRosterPreview, 0, sizeof(sRosterPreview));
    sRosterPreview.cameraChara = -1;
    sRosterPreview.stageId = -1;
    for (i = 0; i < DRAGONLR_PREVIEW_PLAYERS; i++) {
        sRosterPreview.player[i].current = -1;
        sRosterPreview.player[i].pending = -1;
        sRosterPreview.player[i].slot[0].objectId = -1;
        sRosterPreview.player[i].slot[1].objectId = -1;
        sRosterPreview.player[i].wantedChara = -1;
        sRosterPreview.player[i].screenX = i == 0 ? 80.0f : 432.0f;
        sRosterPreview.player[i].yaw = 0.0f;
        sRosterPreview.player[i].scale = 1.0f;
        sRosterPreview.player[i].placementValid = 1;
    }

    DLR_DIAG("preview init, before", 0, 0, 0);
    Battle_GetWork()->flags &= ~BATTLE_FLAG_PAUSE;
    /* This preview is rendered inside menu mode, whose normal 2D layout suppresses widescreen projection. */
    Port_ModernPreviewWideSet(1);
    BtlObj_Init(0);
    BtlObj_SetUnk44FC4(1.0f);
    OrbitCam_Init();
    Ot_Init();
    DLR_DIAG("preview init, after", 0, 0, 0);
    sRosterPreview.initialized = 1;
    return 1;
}

void DragonLRModernRoster_PreviewSetMode(s32 split) {
    s32 next = split != 0;
    if (!sRosterPreview.initialized || sRosterPreview.split == next) {
        return;
    }
    if (sRosterPreview.split && !next) {
        DragonLRRosterPreviewPlayer *player = &sRosterPreview.player[1];

        /* A single-view menu must not keep drawing the second player's old model. */
        player->wantedValid = 0;
        player->wantedChara = -1;
        DragonLRRosterPreview_ClearCurrent(player);
        DragonLRRosterPreview_DiscardPending(player);
    }
    DLR_DIAG("preview mode changed", sRosterPreview.split, next, 0);
    sRosterPreview.split = next;
    sRosterPreview.cameraReady = 0;
}

void DragonLRModernRoster_PreviewSetCharacter(s32 side, s32 chara, s32 costume, s32 damaged) {
    DragonLRRosterPreviewPlayer *player;

    if (!sRosterPreview.initialized || side < 0 || side >= DRAGONLR_PREVIEW_PLAYERS) {
        return;
    }
    player = &sRosterPreview.player[side];
    if (chara < 0 || chara >= CHRVIEW_CHARA_COUNT ||
        ChrView_GetCharaInfo((u32)chara) == NULL) {
        player->wantedValid = 0;
        player->wantedChara = -1;
        return;
    }

    DLR_DIAG("character selected", side, chara, costume);
    player->wantedValid = 1;
    player->wantedChara = chara;
    player->wantedCostume = costume;
    player->wantedDamaged = damaged != 0;
    if ((side == 0 || sRosterPreview.split) &&
        (!sRosterPreview.cameraReady || (!sRosterPreview.split && sRosterPreview.cameraChara != chara))) {
        /* In single-player preview the camera follows the selected character's own framing data. */
        DragonLRRosterPreview_SetupCamera(sRosterPreview.split, chara);
    }
}

void DragonLRModernRoster_PreviewSetPlacement(s32 side, f32 screenX, f32 yaw, f32 scale, f32 yOffset) {
    DragonLRRosterPreviewPlayer *player;

    if (!sRosterPreview.initialized || side < 0 || side >= DRAGONLR_PREVIEW_PLAYERS) {
        return;
    }
    player = &sRosterPreview.player[side];
    player->screenX = screenX;
    player->yaw = yaw;
    player->scale = scale;
    player->yOffset = yOffset;
    player->placementValid = 1;
}

void DragonLRModernRoster_PreviewUpdate(void) {
    s32 i;
    s32 requestsDone = 0;
    s32 any = 0;

    /* Defensive cleanup: never let a stale preview override leak into another update. */
    BtlObj_SetChainWindOverride(NULL);
    if (!sRosterPreview.initialized) {
        return;
    }
    DLR_DIAG("preview update begin", sRosterPreview.split, sRosterPreview.cameraReady, File_GetPendingCount());

    for (i = 0; i < DRAGONLR_PREVIEW_PLAYERS; i++) {
        DragonLRRosterPreviewPlayer *player = &sRosterPreview.player[i];

        if (!player->wantedValid) {
            DragonLRRosterPreview_ClearCurrent(player);
            if (player->pending >= 0) {
                DragonLRRosterPreview_DiscardPending(player);
            }
        } else if (player->pending >= 0 && player->pendingState != 0 &&
                   !DragonLRRosterPreview_Same(player, &player->slot[player->pending])) {
            /* Cancel stale reads as well as stale, already-created models. */
            DragonLRRosterPreview_DiscardPending(player);
        }
        if (player->pendingState == 1) {
            any = 1;
        }
    }

#if !DRAGONLR_PREVIEW_TEST_DISABLE_STAGE
    /* Queue the selected stage as a protected read: menu portrait loads may cancel ordinary requests. */
    if (sRosterPreview.stageId >= 0 && !sRosterPreview.stageLoaded && !sRosterPreview.stageLoading) {
        s32 file = DRAGONLR_PREVIEW_STAGE_FILE(sRosterPreview.stageId);
#ifdef PORT
        s32 size = Port_StageBufSize();
        if (size <= 0) {
            size = 0x6CB800;
        }
        if (size > 0x6CB800) {
            sRosterPreview.stageFile = (void *)Port_GameBigAlloc(size);
        }
        if (sRosterPreview.stageFile == NULL) {
            sRosterPreview.stageFile = Heap_Alloc(size, 0x40, 0, HEAP_ANY);
        }
        {
            /* DIAGNOSTIC ONLY (a=bytes asked, b=file id, c=1 if a buffer was obtained). A failed request is retried
               every frame, so only the first few are logged. */
            static s32 stageTold;

            if (stageTold < 8) {
                stageTold++;
                DLR_DIAG("stage buffer", size, file, sRosterPreview.stageFile != NULL);
            }
        }
        if (sRosterPreview.stageFile != NULL) {
            memset(sRosterPreview.stageFile, 0, size);
            File_RequestProtected(file, sRosterPreview.stageFile);
        }
#else
        sRosterPreview.stageFile = File_RequestProtected(file, NULL);
#endif
        sRosterPreview.stageLoading = sRosterPreview.stageFile != NULL;
    }
    if (sRosterPreview.stageLoading) {
        any = 1;
    }

#endif
    /* Advance the shared file queue once here; File_CancelRequests preserves protected preview reads. */
    if (any) {
        requestsDone = File_UpdateRequests();
    }
#if !DRAGONLR_PREVIEW_TEST_DISABLE_STAGE
    if (sRosterPreview.stageLoading && requestsDone) {
#if !DRAGONLR_PREVIEW_TEST_DISABLE_STAGE_INIT
        DragonLRRosterPreview_StageRes()->stage = sRosterPreview.stageFile;
        StgModel_InitStage();
        /* Match the original menu viewer: show the stage without playing its ambient sound. */
        StgAmb_Term();
        StgFx_Init();
        sRosterPreview.stageReady = 1;
#else
        /* Diagnostic: retain the completed file buffer, but do not publish or initialize it. */
        sRosterPreview.stageLoaded = 1;
#endif
        sRosterPreview.stageLoading = 0;
    }
#endif

    for (i = 0; i < DRAGONLR_PREVIEW_PLAYERS; i++) {
        DragonLRRosterPreviewPlayer *player = &sRosterPreview.player[i];

        if (player->pendingState == 1 && requestsDone) {
            DLR_DIAG("model read completed", i, player->pending, player->slot[player->pending].chara);
            DragonLRRosterPreview_FinishLoad(player);
        }
        if (player->pendingState == 2) {
            if (player->settleFrames > 0) {
                player->settleFrames--;
            }
            if (player->settleFrames == 0) {
                if (DragonLRRosterPreview_Same(player, &player->slot[player->pending])) {
                    DragonLRRosterPreview_ActivatePending(player, i);
                } else {
                    DragonLRRosterPreview_DiscardPending(player);
                }
            }
        }
        if (player->wantedValid && player->pendingState == 0) {
            DragonLRRosterPreview_StartLoad(player);
        }
        if (player->current >= 0 || player->pendingState == 2) {
            any = 1;
        }
    }

    if (any && sRosterPreview.cameraReady) {
        Vec4 previewWind = { 0.35f, 0.0f, 0.94f, 0.35f };

        OrbitCam_Update(1);
#if !DRAGONLR_PREVIEW_TEST_DISABLE_STAGE_UPDATE
        if (sRosterPreview.stageReady) {
            StgModel_UpdateAnims();
        }
#endif
        BtlObj_SetChainWindOverride(&previewWind);
        for (i = 0; i < DRAGONLR_PREVIEW_PLAYERS; i++) {
            DragonLRRosterPreviewPlayer *player = &sRosterPreview.player[i];
            DragonLRRosterPreview_UpdateObject(player, player->current);
            if (player->pendingState == 2) {
                DragonLRRosterPreview_UpdateObject(player, player->pending);
            }
        }
        BtlObj_SetChainWindOverride(NULL);
        BtlObj_UpdatePreviewVisibility();
    }
    DLR_DIAG("preview update end", sRosterPreview.player[0].pendingState,
             sRosterPreview.player[1].pendingState, File_GetPendingCount());
}


void DragonLRModernRoster_PreviewDraw(void) {
    if (!sRosterPreview.initialized || !sRosterPreview.cameraReady) {
        return;
    }
    DLR_DIAG("preview draw begin", sRosterPreview.split,
             sRosterPreview.player[0].current, sRosterPreview.player[1].current);

#if !DRAGONLR_PREVIEW_TEST_DISABLE_STAGE_DRAW
    /* Match the battle draw order: stage first, then the two preview fighters. */
    if (sRosterPreview.stageReady) {
        Gfx_MarkPass(1);
        StgModel_Cull(gBtlCamView);
        StgModel_Draw(gBtlCamView);
        StgFx_DrawPreNoCheck();
    }
#endif
    /* Character models remain enabled for the isolation test. */
    Gfx_MarkPass(2);
    BtlObjDraw_Draw();
    Gfx_MarkPass(4);
    Gfx_AddDefaultEnv();
    Ot_Draw();
    DLR_DIAG("preview draw end", sRosterPreview.split,
             sRosterPreview.player[0].current, sRosterPreview.player[1].current);
}

 s32 DragonLRModernRoster_PreviewVisible(s32 side) {
    if (!sRosterPreview.initialized || side < 0 || side >= DRAGONLR_PREVIEW_PLAYERS) {
        return 0;
    }
    return sRosterPreview.player[side].current >= 0;
}

s32 DragonLRModernRoster_PreviewGetNodePositions(s32 side, s32 *nodeIds,
                                                        f32 *screenX, f32 *screenY,
                                                        s32 capacity) {
    DragonLRRosterPreviewPlayer *player;
    DragonLRRosterPreviewSlot *slot;
    BtlObj *obj;
    BobjObj *animObj;
    BobjBone *bone;
    s32 count = 0;

    if (!sRosterPreview.initialized || side < 0 || side >= DRAGONLR_PREVIEW_PLAYERS ||
        nodeIds == NULL || screenX == NULL || screenY == NULL || capacity <= 0) {
        return 0;
    }
    player = &sRosterPreview.player[side];
    if (player->current < 0) {
        return 0;
    }
    slot = &player->slot[player->current];
    obj = BtlObj_Get(slot->objectId);
    if (obj == NULL) {
        return 0;
    }
    animObj = (BobjObj *)obj;
    bone = animObj->mdl.nodes;
    if (bone == NULL) {
        return 0;
    }

    /* BobjBone records are linked by byte offsets; stop at the model's last record. */
    while (count < capacity) {
        BobjPart *part = BtlObj_GetNode(animObj, bone->id);
        if (part != NULL) {
            nodeIds[count] = bone->id;
            DragonLRRosterPreview_Project(part->mtx.m[3][0],
                                          part->mtx.m[3][1],
                                          part->mtx.m[3][2],
                                          &screenX[count], &screenY[count]);
            count++;
        }
        if (bone->last != 0 || bone->next <= 0) {
            break;
        }
        bone = (BobjBone *)((u8 *)bone + bone->next);
    }
    return count;
}

void DragonLRModernRoster_PreviewTerm(void) {
    s32 i;
    DLR_DIAG("preview terminate begin", sRosterPreview.initialized, sRosterPreview.stageReady, sRosterPreview.split);

    /* Ensure the battle-stage wind is restored even if preview teardown is called unexpectedly. */
    BtlObj_SetChainWindOverride(NULL);
    if (!sRosterPreview.initialized) {
        return;
    }

    /* Free the stage before tearing down the shared object and camera systems. */
    DragonLRRosterPreview_ReleaseStage();

    /* FreeSlot cancels each preview-owned protected read before releasing its buffer. */
    for (i = 0; i < DRAGONLR_PREVIEW_PLAYERS; i++) {
        DragonLRRosterPreviewPlayer *player = &sRosterPreview.player[i];
        DragonLRRosterPreview_DiscardPending(player);
        DragonLRRosterPreview_ClearCurrent(player);
    }
    BtlObj_Term();
    OrbitCam_Term();
    Port_ModernPreviewWideSet(0);
    Ot_Term();
    memset(&sRosterPreview, 0, sizeof(sRosterPreview));
    DLR_DIAG("preview terminate complete", 0, 0, 0);
}
