/*
 * DragonLR modern roster: two character previews in one shared scene.
 *
 * Each player owns an independent current/pending model pair. Both models are drawn
 * together through one orbit camera, matching the original two-player character
 * reference screen. No stage, ambience, or stage effects are loaded; each model runs
 * its own secondary chain simulation with a small preview-only wind input.
 */
#include "common.h"
#include <stdint.h>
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
#define DRAGONLR_PREVIEW_ANIM_SOURCE_CHARA 0x5B
#define DRAGONLR_PREVIEW_SHARED_ANIM 7

typedef struct DragonLRRosterPreviewSlot {
    BtlResSlot resource;
    s32 objectId;
    s32 chara;
    s32 costume;
    s32 damaged;
    s32 poseReady;
    f32 fitMultiplier;
    f32 fitYOffset;
    f32 fitWidth;
    f32 fitHeight;
    f32 originScreenX;
    f32 originScreenY;
    f32 rootScreenX;
    f32 rootScreenY;
    f32 bottomScreenX;
    f32 bottomScreenY;
    f32 boundsMinX;
    f32 boundsMinY;
    f32 boundsMaxX;
    f32 boundsMaxY;
    s32 diagnosticReady;
    s32 fitReady;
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

/* Each preview object gets its own copy: Retarget edits translation keys in place. */
static s32 DragonLRRosterPreview_InstallSharedAnimation(DragonLRRosterPreviewSlot *slot,
                                                         BtlObj *target) {
    BtlObj *source;
    BobjObj *sourceAnimObj;
    BobjObj *targetAnimObj;
    BtlResFile *sourceFile;
    BobjAnim *sourceAnim;
    BobjAnim *copy;
    uintptr_t sourceBase;
    uintptr_t sourceAddress;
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
    sourceBase = (uintptr_t)sourceFile->buf;
    sourceAddress = (uintptr_t)sourceAnim;
    if (sourceAddress < sourceBase ||
        sourceAddress - sourceBase >= (uintptr_t)sourceFile->size) {
        return 0;
    }
    available = (u32)((uintptr_t)sourceFile->size - (sourceAddress - sourceBase));
    /* Model motions are stored in place, with tracks and event shapes addressed relative to
       the animation header. Copy the complete remaining model-file tail so every referenced
       record remains valid, rather than guessing a compact size from only some track types. */
    if (available < 0x94 || sourceAnim->length == 0) {
        return 0;
    }
    copySize = available;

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

/* Fit the preview to a close-up portrait using its real animated bounds. The original
   per-character camera remains untouched; only this preview object's scale and vertical
   placement are adjusted. The result is cached until the layout or model changes. */
static void DragonLRRosterPreview_FitObject(DragonLRRosterPreviewPlayer *player,
                                             DragonLRRosterPreviewSlot *slot,
                                             BtlObj *obj) {
    BtlObjBox *box = &obj->state.box;
    BobjObj *animObj = (BobjObj *)obj;
    f32 minX = 1000000.0f;
    f32 maxX = -1000000.0f;
    f32 minY = 1000000.0f;
    f32 maxY = -1000000.0f;
    f32 factor;
    f32 topX = 0.0f;
    f32 topY = 0.0f;
    f32 topZ = 0.0f;
    f32 topScreenY = 1000000.0f;
    f32 screenX;
    f32 screenY;
    f32 nextY;
    f32 slope;
    f32 pelvisX;
    f32 pelvisY;
    f32 pelvisZ;
    f32 pelvisScreenY;
    s32 pelvisNodeId;
    BobjPart *pelvisPart;
    s32 i;

    if (slot->fitReady || player->yOffset != 0.0f || player->scale > 1.10f) {
        return;
    }

    /* Bounds are empty until the model's first complete pose has been sampled. */
    if (box->max[0] <= box->min[0] ||
        box->max[1] <= box->min[1] ||
        box->max[2] <= box->min[2]) {
        return;
    }

    for (i = 0; i < 8; i++) {
        f32 x = (i & 1) ? box->max[0] : box->min[0];
        f32 y = (i & 2) ? box->max[1] : box->min[1];
        f32 z = (i & 4) ? box->max[2] : box->min[2];

        DragonLRRosterPreview_Project(x, y, z, &screenX, &screenY);
        if (screenX < minX) minX = screenX;
        if (screenX > maxX) maxX = screenX;
        if (screenY < minY) minY = screenY;
        if (screenY > maxY) maxY = screenY;
    }

    if (maxX - minX < 1.0f || maxY - minY < 1.0f) {
        return;
    }

    slot->fitWidth = maxX - minX;
    slot->fitHeight = maxY - minY;
    slot->boundsMinX = minX;
    slot->boundsMinY = minY;
    slot->boundsMaxX = maxX;
    slot->boundsMaxY = maxY;

    /* Use modest, height-based boosts instead of fitting every model to a
       fixed panel width. Small characters get a lighter increase than medium
       characters; large characters keep their original preview scale. */
    if (maxY - minY <= 250.0f) {
        factor = 1.20f;
    } else if (maxY - minY <= 380.0f) {
        factor = 1.35f;
    } else {
        factor = 1.0f;
    }

    /* Find where the fitted model's head will project, scaling around its root. */
    for (i = 0; i < 8; i++) {
        f32 x = animObj->xf.pos.x +
                (((i & 1) ? box->max[0] : box->min[0]) - animObj->xf.pos.x) * factor;
        f32 y = animObj->xf.pos.y +
                (((i & 2) ? box->max[1] : box->min[1]) - animObj->xf.pos.y) * factor;
        f32 z = animObj->xf.pos.z +
                (((i & 4) ? box->max[2] : box->min[2]) - animObj->xf.pos.z) * factor;

        DragonLRRosterPreview_Project(x, y, z, &screenX, &screenY);
        if (screenY < topScreenY) {
            topScreenY = screenY;
            topX = x;
            topY = y;
            topZ = z;
        }
    }

    slot->fitMultiplier = factor;

    /*
     * First-pass pelvis map from the three visually checked models:
     * low (Chaoz) and medium (Android 16) use node 7; giant (Hildegarn) uses node 3.
     * The IDs remain a per-model hypothesis, so a missing node falls back to head framing.
     */
    pelvisNodeId = maxY - minY <= 380.0f ? 7 : 3;
    pelvisPart = BtlObj_GetNode(animObj, pelvisNodeId);
    if (pelvisPart != NULL) {
        pelvisX = animObj->xf.pos.x +
                  (pelvisPart->mtx.m[3][0] - animObj->xf.pos.x) * factor;
        pelvisY = animObj->xf.pos.y +
                  (pelvisPart->mtx.m[3][1] - animObj->xf.pos.y) * factor;
        pelvisZ = animObj->xf.pos.z +
                  (pelvisPart->mtx.m[3][2] - animObj->xf.pos.z) * factor;
        DragonLRRosterPreview_Project(pelvisX, pelvisY, pelvisZ,
                                      &screenX, &pelvisScreenY);
        DragonLRRosterPreview_Project(pelvisX, pelvisY + 1.0f, pelvisZ,
                                      &screenX, &nextY);
        slope = nextY - pelvisScreenY;
        if (slope < -0.0001f || slope > 0.0001f) {
            /* Keep the pelvis in the lower part of the preview, at 320/448 screen units. */
            slot->fitYOffset = (320.0f - pelvisScreenY) / slope;
        } else {
            slot->fitYOffset = 0.0f;
        }
    } else {
        /* Unknown skeleton layout: preserve the previous safe head-framing behavior. */
        DragonLRRosterPreview_Project(topX, topY, topZ, &screenX, &screenY);
        topScreenY = screenY;
        DragonLRRosterPreview_Project(topX, topY + 1.0f, topZ, &screenX, &nextY);
        slope = nextY - topScreenY;
        slot->fitYOffset = (slope < -0.0001f || slope > 0.0001f)
                               ? (28.0f - topScreenY) / slope
                               : 0.0f;
    }

    /* Store the bounds after applying the same scale and vertical offset used
       by PlaceObject, so the diagnostic frame matches the visible preview. */
    minX = 1000000.0f;
    maxX = -1000000.0f;
    minY = 1000000.0f;
    maxY = -1000000.0f;
    for (i = 0; i < 8; i++) {
        f32 x = animObj->xf.pos.x +
                (((i & 1) ? box->max[0] : box->min[0]) - animObj->xf.pos.x) * factor;
        f32 y = animObj->xf.pos.y +
                (((i & 2) ? box->max[1] : box->min[1]) - animObj->xf.pos.y) * factor +
                slot->fitYOffset;
        f32 z = animObj->xf.pos.z +
                (((i & 4) ? box->max[2] : box->min[2]) - animObj->xf.pos.z) * factor;

        DragonLRRosterPreview_Project(x, y, z, &screenX, &screenY);
        if (screenX < minX) minX = screenX;
        if (screenX > maxX) maxX = screenX;
        if (screenY < minY) minY = screenY;
        if (screenY > maxY) maxY = screenY;
    }
    slot->boundsMinX = minX;
    slot->boundsMinY = minY;
    slot->boundsMaxX = maxX;
    slot->boundsMaxY = maxY;
    slot->fitReady = 1;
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
    if (slot->fitReady) {
        scale *= slot->fitMultiplier;
    }
    if (sRosterPreview.split && info->dist > 0.0f && reference != NULL) {
        scale *= reference->dist / info->dist;
    }

    animObj->xf.pos.x = worldX;
    animObj->xf.pos.y = player->yOffset + (slot->fitReady ? slot->fitYOffset : 0.0f);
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
    if (index == player->current &&
        obj->state.box.max[0] > obj->state.box.min[0] &&
        obj->state.box.max[1] > obj->state.box.min[1] &&
        obj->state.box.max[2] > obj->state.box.min[2]) {
        f32 centerX = (obj->state.box.min[0] + obj->state.box.max[0]) * 0.5f;
        f32 centerZ = (obj->state.box.min[2] + obj->state.box.max[2]) * 0.5f;

        DragonLRRosterPreview_Project(animObj->xf.pos.x, animObj->xf.pos.y,
                                      animObj->xf.pos.z,
                                      &slot->originScreenX, &slot->originScreenY);
        DragonLRRosterPreview_Project(animObj->xf.rootPos.x, animObj->xf.rootPos.y,
                                      animObj->xf.rootPos.z,
                                      &slot->rootScreenX, &slot->rootScreenY);
        DragonLRRosterPreview_Project(centerX, obj->state.box.min[1], centerZ,
                                      &slot->bottomScreenX, &slot->bottomScreenY);
        slot->diagnosticReady = 1;
    }
    if (index == player->current) {
        DragonLRRosterPreview_FitObject(player, slot, obj);
    }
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
    s32 i;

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
    for (i = 0; i < DRAGONLR_PREVIEW_PLAYERS; i++) {
        sRosterPreview.player[i].slot[0].fitReady = 0;
        sRosterPreview.player[i].slot[1].fitReady = 0;
    }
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
    if (player->scale != scale || player->yOffset != yOffset) {
        player->slot[0].fitReady = 0;
        player->slot[1].fitReady = 0;
    }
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

s32 DragonLRModernRoster_PreviewGetFit(s32 side, s32 *chara, f32 *width, f32 *height, f32 *factor) {
    DragonLRRosterPreviewPlayer *player;
    DragonLRRosterPreviewSlot *slot;

    if (!sRosterPreview.initialized || side < 0 || side >= DRAGONLR_PREVIEW_PLAYERS) {
        return 0;
    }
    player = &sRosterPreview.player[side];
    if (player->current < 0) {
        return 0;
    }
    slot = &player->slot[player->current];
    if (!slot->fitReady) {
        return 0;
    }
    if (chara != NULL) *chara = slot->chara;
    if (width != NULL) *width = slot->fitWidth;
    if (height != NULL) *height = slot->fitHeight;
    if (factor != NULL) *factor = slot->fitMultiplier;
    return 1;
}

s32 DragonLRModernRoster_PreviewGetOrigins(s32 side,
                                           f32 *originX, f32 *originY,
                                           f32 *rootX, f32 *rootY,
                                           f32 *bottomX, f32 *bottomY) {
    DragonLRRosterPreviewPlayer *player;
    DragonLRRosterPreviewSlot *slot;

    if (!sRosterPreview.initialized || side < 0 || side >= DRAGONLR_PREVIEW_PLAYERS) {
        return 0;
    }
    player = &sRosterPreview.player[side];
    if (player->current < 0) {
        return 0;
    }
    slot = &player->slot[player->current];
    if (!slot->diagnosticReady) {
        return 0;
    }
    if (originX != NULL) *originX = slot->originScreenX;
    if (originY != NULL) *originY = slot->originScreenY;
    if (rootX != NULL) *rootX = slot->rootScreenX;
    if (rootY != NULL) *rootY = slot->rootScreenY;
    if (bottomX != NULL) *bottomX = slot->bottomScreenX;
    if (bottomY != NULL) *bottomY = slot->bottomScreenY;
    return 1;
}

s32 DragonLRModernRoster_PreviewGetNodeMarkers(s32 side, s32 *nodeIds,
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

s32 DragonLRModernRoster_PreviewGetScreenBounds(s32 side,
                                                   f32 *left, f32 *top,
                                                   f32 *right, f32 *bottom) {
    DragonLRRosterPreviewPlayer *player;
    DragonLRRosterPreviewSlot *slot;

    if (!sRosterPreview.initialized || side < 0 || side >= DRAGONLR_PREVIEW_PLAYERS) {
        return 0;
    }
    player = &sRosterPreview.player[side];
    if (player->current < 0) {
        return 0;
    }
    slot = &player->slot[player->current];
    if (!slot->fitReady) {
        return 0;
    }
    if (left != NULL) *left = slot->boundsMinX;
    if (top != NULL) *top = slot->boundsMinY;
    if (right != NULL) *right = slot->boundsMaxX;
    if (bottom != NULL) *bottom = slot->boundsMaxY;
    return 1;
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
