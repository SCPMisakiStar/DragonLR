/*
 * DragonLR modern roster: two character previews in one shared scene.
 *
 * Each player owns an independent current/pending model pair. Both models are drawn
 * together through one orbit camera, matching the original two-player character
 * reference screen. No stage, ambience, or stage effects are loaded; each model runs
 * its own secondary chain simulation with a small preview-only wind input.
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
#include "sys/gfx.h"
#include "sys/gfx_ot.h"
#include "sys/heap.h"

extern void *memset(void *dst, s32 c, u32 n);
extern void *memcpy(void *dst, const void *src, u32 n);
extern void BtlObjDraw_Draw(void);

#define DRAGONLR_PREVIEW_PLAYERS 2
#define DRAGONLR_PREVIEW_SLOTS 2
#define DRAGONLR_PREVIEW_ANIM_SOURCE_CHARA 0x22
#define DRAGONLR_PREVIEW_SHARED_ANIM 7

typedef struct DragonLRRosterPreviewSlot {
    BtlResSlot resource;
    s32 objectId;
    s32 chara;
    s32 costume;
    s32 damaged;
    s32 poseReady;
    BobjAnim *animCopy;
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
    BtlResSlot sharedAnimResource;
    s32 sharedAnimObjectId;
    s32 sharedAnimState; /* 0 idle, 1 file read, 2 ready, -1 unavailable */
    s32 initialized;
} DragonLRRosterPreview;

static DragonLRRosterPreview sRosterPreview;

/* The model's own motions are uncompressed. Measure referenced tracks and hit shapes
   before copying, and reject any offset that escapes the source model file. */
static s32 DragonLRRosterPreview_GetAnimSize(BobjAnim *anim, u32 available, u32 *outSize) {
    u32 end;
    u32 eventEnd;
    u32 offset;
    u32 trackSize;
    u32 shapeOffset;
    u64 attr;
    BobjTrack *track;
    BobjAnimEvent *event;
    s32 foundTrack = 0;
    s32 i;

    if (anim == NULL || available < 0x94) {
        return 0;
    }
    eventEnd = 0x94 + (u32)anim->eventCount * sizeof(BobjAnimEvent);
    if (eventEnd > available) {
        return 0;
    }
    end = eventEnd;

    for (i = 0; i < BOBJ_NODE_MAX; i++) {
        offset = (u32)anim->track[i] * 4;
        if (offset == 0) {
            continue;
        }
        if (offset < eventEnd || offset > available - 4) {
            return 0;
        }
        track = (BobjTrack *)((u8 *)anim + offset);
        if (track->count == 0) {
            return 0;
        }
        if (BOBJ_TRACK_ROT_ONLY(track)) {
            trackSize = 4 + (u32)track->count * 10;
        } else {
            trackSize = 4 + (u32)track->count * sizeof(BobjKey);
        }
        if (trackSize > available - offset) {
            return 0;
        }
        if (end < offset + trackSize) {
            end = offset + trackSize;
        }
        foundTrack = 1;
    }

    if (!foundTrack) {
        return 0;
    }
    event = anim->event;
    for (i = 0; i < anim->eventCount; i++) {
        attr = (u64)event[i].attrLo + ((u64)event[i].attrHi << 32);
        if (attr & BOBJ_EV_HIT_BEGIN) {
            shapeOffset = (u32)event[i].shape * 4;
            if (shapeOffset < eventEnd ||
                shapeOffset > available - sizeof(BobjAnimShape)) {
                return 0;
            }
            if (end < shapeOffset + sizeof(BobjAnimShape)) {
                end = shapeOffset + sizeof(BobjAnimShape);
            }
        }
    }

    *outSize = end;
    return 1;
}

/* Each preview object gets its own copy: Retarget edits translation keys in place. */
static s32 DragonLRRosterPreview_InstallSharedAnimation(DragonLRRosterPreviewSlot *slot,
                                                         BtlObj *target) {
    BtlObj *source;
    BobjObj *sourceAnimObj;
    BobjObj *targetAnimObj;
    BtlResFile *sourceFile;
    BobjAnim *sourceAnim;
    BobjAnim *copy;
    u32 sourceBase;
    u32 sourceAddress;
    u32 available;
    u32 copySize;

    if (sRosterPreview.sharedAnimState != 2 ||
        sRosterPreview.sharedAnimObjectId < 0) {
        return 0;
    }
    source = BtlObj_Get(sRosterPreview.sharedAnimObjectId);
    if (source == NULL || target == NULL) {
        return 0;
    }
    sourceAnimObj = (BobjObj *)source;
    targetAnimObj = (BobjObj *)target;
    if (sourceAnimObj->mdl.modelAnims[DRAGONLR_PREVIEW_SHARED_ANIM] == NULL ||
        sourceAnimObj->mdl.nodes == NULL || sourceAnimObj->mdl.param == NULL ||
        targetAnimObj->mdl.nodes == NULL || targetAnimObj->mdl.param == NULL ||
        sourceAnimObj->mdl.param->height <= 0.0f || targetAnimObj->mdl.param->height <= 0.0f) {
        return 0;
    }

    sourceAnim = sourceAnimObj->mdl.modelAnims[DRAGONLR_PREVIEW_SHARED_ANIM];
    sourceFile = &sRosterPreview.sharedAnimResource.file[0];
    if (sourceFile->buf == NULL || sourceFile->size <= 0) {
        return 0;
    }
    sourceBase = (u32)sourceFile->buf;
    sourceAddress = (u32)sourceAnim;
    if (sourceAddress < sourceBase ||
        sourceAddress - sourceBase >= (u32)sourceFile->size) {
        return 0;
    }
    available = (u32)sourceFile->size - (sourceAddress - sourceBase);
    if (!DragonLRRosterPreview_GetAnimSize(sourceAnim, available, &copySize)) {
        return 0;
    }

    copy = (BobjAnim *)Heap_Alloc((s32)copySize, 0x20, 0, HEAP_ANY);
    if (copy == NULL) {
        return 0;
    }
    memcpy(copy, sourceAnim, copySize);
    BtlObjAnim_Retarget(copy, (BobjObj *)target, (BobjObj *)source, 0, 0);

    slot->animCopy = copy;
    targetAnimObj->anim.layer[0].data = copy;
    targetAnimObj->anim.layer[0].length = copy->length;
    targetAnimObj->anim.layer[0].id = DRAGONLR_PREVIEW_SHARED_ANIM;
    targetAnimObj->anim.frame = 0.0f;
    targetAnimObj->anim.prevFrame = 0.0f;
    targetAnimObj->anim.mode = BOBJ_PLAY_LOOP;
    memset(targetAnimObj->anim.layer[0].cursor, 0, sizeof(targetAnimObj->anim.layer[0].cursor));
    return 1;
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
    if (slot->animCopy != NULL) {
        Heap_Free(slot->animCopy);
        slot->animCopy = NULL;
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

    if (sRosterPreview.sharedAnimState == 1 ||
        !player->wantedValid || player->pendingState != 0) {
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
    BtlRes_LoadSingleProtected(1, &slot->resource, file);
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

    id = BtlObj_Create(3, &slot->resource, 1);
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

    if (!DragonLRRosterPreview_InstallSharedAnimation(slot, obj)) {
        /* Safe fallback if the source motion cannot be validated for this model. */
        BtlObjAnim_PlayModel((BobjObj *)obj, DRAGONLR_PREVIEW_SHARED_ANIM, BOBJ_PLAY_LOOP);
    }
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
    for (i = 0; i < DRAGONLR_PREVIEW_PLAYERS; i++) {
        sRosterPreview.player[i].current = -1;
        sRosterPreview.player[i].pending = -1;
        sRosterPreview.player[i].slot[0].objectId = -1;
        sRosterPreview.player[i].slot[1].objectId = -1;
        sRosterPreview.player[i].wantedChara = -1;
        sRosterPreview.player[i].screenX = i == 0 ? 80.0f : 432.0f;
        sRosterPreview.player[i].yaw = i == 0 ? -1.5707963f : 1.5707963f;
        sRosterPreview.player[i].scale = 1.0f;
        sRosterPreview.player[i].placementValid = 1;
    }

    Battle_GetWork()->flags &= ~BATTLE_FLAG_PAUSE;
    /* This preview is rendered inside menu mode, whose normal 2D layout suppresses widescreen projection. */
    Port_ModernPreviewWideSet(1);
    BtlObj_Init(0);
    BtlObj_SetUnk44FC4(1.0f);
    sRosterPreview.sharedAnimObjectId = -1;
    BtlRes_LoadSingleProtected(1, &sRosterPreview.sharedAnimResource,
                               ChrView_GetModelFile(DRAGONLR_PREVIEW_ANIM_SOURCE_CHARA, 0, 0));
    sRosterPreview.sharedAnimState =
        sRosterPreview.sharedAnimResource.file[0].buf != NULL ? 1 : -1;
    OrbitCam_Init();
    Ot_Init();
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

    if (sRosterPreview.sharedAnimState == 1) {
        any = 1;
    }

    /* Advance the shared file queue once here; File_CancelRequests preserves protected model reads. */
    if (any) {
        requestsDone = File_UpdateRequests();
    }

    if (sRosterPreview.sharedAnimState == 1 && requestsDone) {
        BtlObj *source;
        s32 sourceId = -1;

        if (sRosterPreview.sharedAnimResource.file[0].buf != NULL &&
            sRosterPreview.sharedAnimResource.file[0].size > 0) {
            sourceId = BtlObj_Create(3, &sRosterPreview.sharedAnimResource, 0);
        }
        if (sourceId >= 0) {
            source = BtlObj_Get(sourceId);
            if (source != NULL &&
                ((BobjObj *)source)->mdl.modelAnims[DRAGONLR_PREVIEW_SHARED_ANIM] != NULL) {
                sRosterPreview.sharedAnimObjectId = sourceId;
                sRosterPreview.sharedAnimState = 2;
            } else {
                BtlObj_Destroy(sourceId);
                sRosterPreview.sharedAnimState = -1;
            }
        } else {
            sRosterPreview.sharedAnimState = -1;
        }
    }

    for (i = 0; i < DRAGONLR_PREVIEW_PLAYERS; i++) {
        DragonLRRosterPreviewPlayer *player = &sRosterPreview.player[i];

        if (player->pendingState == 1 && requestsDone) {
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
}

 s32 DragonLRModernRoster_PreviewVisible(s32 side) {
    if (!sRosterPreview.initialized || side < 0 || side >= DRAGONLR_PREVIEW_PLAYERS) {
        return 0;
    }
    return sRosterPreview.player[side].current >= 0;
}

void DragonLRModernRoster_PreviewDraw(void) {
    s32 i;
    s32 visible = 0;

    if (!sRosterPreview.initialized) {
        return;
    }
    for (i = 0; i < DRAGONLR_PREVIEW_PLAYERS; i++) {
        if (sRosterPreview.player[i].current >= 0) {
            visible = 1;
        }
    }
    if (!visible) {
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
    s32 i;

    /* Ensure the battle-stage wind is restored even if preview teardown is called unexpectedly. */
    BtlObj_SetChainWindOverride(NULL);
    if (!sRosterPreview.initialized) {
        return;
    }

    /* FreeSlot cancels each preview-owned protected read before releasing its buffer. */
    for (i = 0; i < DRAGONLR_PREVIEW_PLAYERS; i++) {
        DragonLRRosterPreviewPlayer *player = &sRosterPreview.player[i];
        DragonLRRosterPreview_DiscardPending(player);
        DragonLRRosterPreview_ClearCurrent(player);
    }
    if (sRosterPreview.sharedAnimObjectId >= 0) {
        BtlObj_Destroy(sRosterPreview.sharedAnimObjectId);
        sRosterPreview.sharedAnimObjectId = -1;
    }
    File_CancelProtectedRequest(sRosterPreview.sharedAnimResource.file[0].buf);
    BtlRes_FreeSingle(&sRosterPreview.sharedAnimResource);
    BtlObj_Term();
    OrbitCam_Term();
    Port_ModernPreviewWideSet(0);
    Ot_Term();
    memset(&sRosterPreview, 0, sizeof(sRosterPreview));
}
