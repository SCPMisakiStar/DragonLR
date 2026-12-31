#ifndef PORT_ZW_COMPOSE_H
#define PORT_ZW_COMPOSE_H

#include <stddef.h>
#include <stdint.h>
#include "plat_zw_pak.h"

typedef struct PortZwSkeletonSegment {
    float start[3];
    float end[3];
} PortZwSkeletonSegment;

typedef struct PortZwBatchFit {
    float pivot_a[3];
    float pivot_b[3];
    float delta_a[3];
    float delta_b[3];
    float length_scale_a;
    float length_scale_b;
    float thickness_scale;
    float axis_a[3];
    float origin_a[3];
    float axis_b[3];
    float origin_b[3];
    int even;
} PortZwBatchFit;

typedef struct PortZwPartFit {
    float length_scale;
    float thickness_scale;
    float donor_axis[3];
    float donor_origin[3];
} PortZwPartFit;

typedef struct PortZwSkeletonInfo {
    uint32_t segment_count;
    PortZwSkeletonSegment segments[11];
} PortZwSkeletonInfo;

#define PORT_ZW_COMPOSE_LAYER_ORIGIN_BASE 12 /* twelve per-slot overlays follow the twelve primary donors */
#define PORT_ZW_COMPOSE_BODY_ORIGIN 24 /* WP_BODY follows both 12-entry donor banks */
#define PORT_ZW_COMPOSE_EXTRA_LAYER_ORIGIN_BASE 25
#define PORT_ZW_COMPOSE_EXTRA_LAYER_COUNT 4u
#define PORT_ZW_COMPOSE_SHADE_ORIGIN 29
#define PORT_ZW_COMPOSE_ORIGIN_COUNT 30u
#define PORT_ZW_COMPOSE_NO_ORIGIN (-1)

/* A slot may supply a primary piece and a separate visual overlay model. */
typedef struct PortZwComposeDonor {
    const PortZwModelInfo *model;
    int selected;
    int empty;
    const PortZwModelInfo *layer_model;
    int layer_selected;
    int layer_empty;
} PortZwComposeDonor;

/* One of the four free-form visual layers. slot is the part it overlays;
   tail restricts its imported chains to the waist/hip tail chains. */
typedef struct PortZwComposeExtraLayer {
    const PortZwModelInfo *model;
    int selected;
    int slot;
    int tail;
} PortZwComposeExtraLayer;

typedef struct PortZwNodeSource {
    int16_t slot;
    int16_t geometry_origin;
    int16_t skeleton_origin;
    int has_mesh_record;
} PortZwNodeSource;


#define PORT_ZW_COMPOSE_MAX_PLAN_RECORDS (PORT_ZW_MODEL_MAX_RECORDS * 2u)
#define PORT_ZW_PLAN_HAS_MESH 0x0001u
#define PORT_ZW_PLAN_CHAIN 0x0002u
#define PORT_ZW_PLAN_SPECIAL_OBJECT 0x0004u
#define PORT_ZW_PLAN_LAYER 0x0008u
#define PORT_ZW_COMPOSE_LAYER_PUFF 0.03f

/* Header, geometry, and skeleton origins are independent. parent_plan_index is -1 for roots;
   source_record_index identifies the header record, geometry_record_index the mesh source (UINT16_MAX if absent).
   A layer entry is a sibling mesh record sharing its body's node and parent. */
typedef struct PortZwComposeRecordPlanEntry {
    int16_t header_origin;
    int16_t geometry_origin;
    int16_t skeleton_origin;
    int16_t parent_plan_index;
    uint16_t source_record_index;
    uint16_t geometry_record_index;
    uint16_t source_node;
    uint16_t node;
    uint16_t depth;
    uint16_t flags;
} PortZwComposeRecordPlanEntry;

typedef struct PortZwComposeOverlayFilter {
    uint8_t mode; /* 0 unchanged, 1 exclude hair batches, 2 keep hair batches and reject face overlap */
    int16_t face_origin; /* -1 uses the geometry origin; used only for mode 2 */
    float face_threshold; /* 0.25 matches the original hair-over-face distance test */
} PortZwComposeOverlayFilter;

typedef struct PortZwComposeRecordPlan {
    uint32_t record_count;
    PortZwComposeRecordPlanEntry entries[PORT_ZW_COMPOSE_MAX_PLAN_RECORDS];
} PortZwComposeRecordPlan;

typedef enum PortZwPartSlot {
    PORT_ZW_SLOT_HAIR = 0,
    PORT_ZW_SLOT_HEAD,
    PORT_ZW_SLOT_FACE,
    PORT_ZW_SLOT_CHEST,
    PORT_ZW_SLOT_WAIST,
    PORT_ZW_SLOT_UPPER_ARMS,
    PORT_ZW_SLOT_FOREARMS,
    PORT_ZW_SLOT_HANDS,
    PORT_ZW_SLOT_HIPS,
    PORT_ZW_SLOT_SHINS,
    PORT_ZW_SLOT_FEET,
    PORT_ZW_SLOT_EXTRAS,
    PORT_ZW_SLOT_COUNT
} PortZwPartSlot;

/* Maps the native skeleton node IDs to the creator's twelve selectable part slots. */
int PortZwCompose_SlotForNode(uint16_t node);
int PortZwCompose_IsHeadNode(uint16_t node);
/* Resolves ordinary body nodes below 0x47. Special objects 0x40..0x43 and chain nodes are handled separately. */
int PortZwCompose_ResolveBodyNode(const PortZwModelInfo *body, uint16_t node,
                                  const PortZwComposeDonor donors[PORT_ZW_SLOT_COUNT],
                                  PortZwNodeSource *out);
/* Determines whether a body chain is retained after donor-slot replacement. */
int PortZwCompose_ShouldKeepBodyChain(const PortZwModelInfo *body, uint32_t record_index,
                                      const PortZwComposeDonor donors[PORT_ZW_SLOT_COUNT]);
/* Determines whether a donor's chain belongs to the selected slot or layer. */
int PortZwCompose_ShouldIncludeDonorChain(const PortZwModelInfo *donor, uint32_t record_index,
                                          int donor_slot, int layer_origin, int tail_layer,
                                          const PortZwComposeDonor selected[PORT_ZW_SLOT_COUNT]);
/* Selects body records and donor-owned chains, preserving depth-first parent indices.
   Per-slot overlay records are added as sibling meshes after the complete body subtree.
   Hair/face filtering, extended layers, tail-layer chain rules, and paint/shading policy remain later stages. */
int PortZwCompose_BuildRecordPlanEx(
    const PortZwModelInfo *body,
    const PortZwComposeDonor donors[PORT_ZW_SLOT_COUNT],
    const PortZwComposeExtraLayer extra_layers[PORT_ZW_COMPOSE_EXTRA_LAYER_COUNT],
    PortZwComposeRecordPlan *out);
/* Converts the completed plan's chain entries into source-origin/node bindings for
   PortZwChain_BuildComposed. Output is transactional and follows plan order. */
int PortZwCompose_BuildChainBindings(const PortZwComposeRecordPlan *plan,
                                     PortZwChainBinding *bindings, size_t capacity,
                                     size_t *out_count);
int PortZwCompose_BuildRecordPlan(const PortZwModelInfo *body,
                                  const PortZwComposeDonor donors[PORT_ZW_SLOT_COUNT],
                                  PortZwComposeRecordPlan *out);


typedef struct PortZwComposeModelSource {
    const void *bytes;
    size_t size;
    const PortZwModelInfo *model;
} PortZwComposeModelSource;

/* Emits a structurally valid pmdl record stream from a completed record plan.
   It copies native VIF chains unchanged, rebuilds parent/pop/terminal fields and drops
   body seam data because seams must be regenerated after geometry composition. */
/* Derives the original head/hair filter modes from a completed record plan.
   Output has one initialized filter per plan entry. */
int PortZwCompose_BuildOverlayFilters(
    const PortZwComposeRecordPlan *plan,
    PortZwComposeOverlayFilter *filters, size_t capacity);

int PortZwCompose_BuildMeshStreamFiltered(
    const PortZwComposeModelSource sources[PORT_ZW_TEXTURE_MAX_ORIGINS],
    const PortZwComposeRecordPlan *plan,
    const PortZwComposeOverlayFilter *filters, size_t filter_count,
    void **out_bytes, size_t *out_size);

int PortZwCompose_BuildMeshStream(
    const PortZwComposeModelSource sources[PORT_ZW_TEXTURE_MAX_ORIGINS],
    const PortZwComposeRecordPlan *plan, void **out_bytes, size_t *out_size);





/* Complete the structural mesh stage: emit the plan, parse the native stream, then fit donor geometry. */
/* Full native creator pipeline: compose the mesh, pack/remap textures, rebuild
   chain parameters, and emit a validated model PAK. The remap is committed only on success.
   All source arrays are indexed by the same origin IDs used by the record plan. */
int PortZwCompose_BuildNativeModel(
    const void *body_pak, size_t body_pak_size,
    const PortZwComposeModelSource model_sources[PORT_ZW_TEXTURE_MAX_ORIGINS],
    const PortZwTextureSource texture_sources[PORT_ZW_TEXTURE_MAX_ORIGINS],
    const PortZwChainSource chain_sources[PORT_ZW_TEXTURE_MAX_ORIGINS],
    uint32_t source_count, uint32_t body_origin,
    const PortZwComposeRecordPlan *plan,
    PortZwTextureRemap *texture_remap,
    void **out_pak_bytes, size_t *out_pak_size);

int PortZwCompose_BuildModelMeshFiltered(
    const PortZwComposeModelSource sources[PORT_ZW_TEXTURE_MAX_ORIGINS],
    const PortZwComposeRecordPlan *plan,
    const PortZwComposeOverlayFilter *filters, size_t filter_count,
    PortZwModelInfo *out_model, void **out_mesh_bytes, size_t *out_mesh_size);

int PortZwCompose_BuildModelMesh(
    const PortZwComposeModelSource sources[PORT_ZW_TEXTURE_MAX_ORIGINS],
    const PortZwComposeRecordPlan *plan, PortZwModelInfo *out_model,
    void **out_mesh_bytes, size_t *out_mesh_size);

/* End-to-end texture packing for an emitted record plan; batch origins are derived internally. */
int PortZwCompose_PackPlannedMeshTextures(
    void *mesh_bytes, size_t mesh_size, const PortZwModelInfo *output_model,
    const PortZwComposeRecordPlan *plan,
    const PortZwTextureSource *texture_sources, uint32_t source_count,
    PortZwTextureRemap *remap, void **out_texture_bytes, size_t *out_texture_size);

/* Derives the source texture origin for each parsed output batch from its owning plan record. */
int PortZwCompose_BuildBatchOrigins(const PortZwModelInfo *output_model,
                                    const PortZwComposeRecordPlan *plan,
                                    int16_t *batch_origins, size_t capacity);

/* Applies body-skeleton fitting to donor-owned records in an emitted mesh stream.
   The operation is transactional and recalculates native record bounds after deformation. */
int PortZwCompose_TransformPlannedMesh(
    void *mesh_bytes, size_t mesh_size, const PortZwModelInfo *output_model,
    const PortZwComposeModelSource sources[PORT_ZW_TEXTURE_MAX_ORIGINS],
    const PortZwComposeRecordPlan *plan);

/* Derives hair texture keys from hair-owned chain batches, excluding keys also
   used by the body's skin/face records, matching the original Z Warriors rule. */
int PortZwCompose_CollectHairTextureKeys(
    const PortZwModelInfo *model, uint32_t *keys, size_t capacity, size_t *out_count);

/* Collects the face node (48) vertex positions, in batch order, up to capacity.
   This is the point cloud used to reject hair-layer strips laid over the fighter's face. */
int PortZwCompose_CollectFacePoints(
    const void *model_bytes, size_t model_size, const PortZwModelInfo *model,
    float *xyz, size_t capacity, size_t *out_count);

/* Selects whole VIF batches for a visual overlay. mode: 0=all, 1=exclude hair
   textures, 2=hair textures only. Optional face_points is packed XYZ; batches whose
   mean nearest-vertex distance is below face_threshold are excluded. keep_mask has
   one byte per model batch and is written only after all inputs validate. */
/* Runs hair/face batch classification and immediately compacts one overlay record.
   mode: 0 keep all, 1 exclude hair-textured batches, 2 keep hair batches and reject face overlap. */
int PortZwCompose_FilterAndRewriteOverlayRecord(
    const void *model_bytes, size_t model_size, const PortZwModelInfo *model,
    uint32_t record_index, int mode,
    const void *face_model_bytes, size_t face_model_size, const PortZwModelInfo *face_model,
    float face_threshold, void **out_record, size_t *out_record_size);

/* Rebuilds one native mesh record, omitting rejected VIF batches. keep_mask is indexed
   by model->batches; output is malloc-owned and must be freed by the caller. */
int PortZwCompose_RewriteRecordBatches(
    const void *model_bytes, size_t model_size, const PortZwModelInfo *model,
    uint32_t record_index, const uint8_t *keep_mask, size_t keep_count,
    void **out_record, size_t *out_record_size);

int PortZwCompose_FilterOverlayBatches(
    const void *model_bytes, size_t model_size, const PortZwModelInfo *model,
    uint32_t record_index, int mode,
    const uint32_t *hair_texture_keys, size_t hair_texture_count,
    const float *face_points, size_t face_point_count, float face_threshold,
    uint8_t *keep_mask, size_t keep_capacity);

/* Extracts the 11 body-fitting bone segments used by the original Z Warriors composer. */
int PortZwCompose_ExtractSkeleton(const PortZwModelInfo *model, PortZwSkeletonInfo *out);
/* Computes the donor bone axis/origin and length/thickness fit used by the original part composer. */
int PortZwCompose_GetBoneLine(const PortZwModelInfo *model, uint16_t node,
                              float origin[3], float direction[3]);
int PortZwCompose_FitPart(const PortZwModelInfo *body, const PortZwModelInfo *donor,
                          uint16_t node, PortZwPartFit *out);
/* Applies the original Z Warriors weighted pivot, bone-length, and cross-section deformation to one vertex. */
int PortZwCompose_MoveVertex(const PortZwBatchFit *fit, const PortZwSkeletonInfo *skeleton,
                             const float input[4], float output[3]);
/* Applies the fit to XYZ in-place for one batch, preserving its VIF header, normals, UVs, and other words. */
int PortZwCompose_TransformBatchInPlace(void *mesh_bytes, size_t mesh_size,
                                        const PortZwModelInfo *model, uint32_t batch_index,
                                        const PortZwBatchFit *fit,
                                        const PortZwSkeletonInfo *skeleton);



/* Writes the texture ranges and face index produced by PortZwTexture_BuildPacked into a pmdl header. */
int PortZwCompose_ApplyTextureHeader(void *model_bytes, size_t model_size,
                                     const PortZwTextureRemap *remap);

/* Atomically packs selected textures and applies the resulting TEX0 remap to a composed mesh buffer. */
int PortZwCompose_PackTextures(void *mesh_bytes, size_t mesh_size,
                               const PortZwModelInfo *model,
                               const PortZwTextureSource *sources, uint32_t source_count,
                               PortZwTextureRemap *remap, const int16_t *batch_origins,
                               void **out_texture_bytes, size_t *out_texture_size);

/* Rewrites picture and shading-ramp TEX0 block keys in every parsed VIF batch.
   The operation validates all mappings and offsets before changing any batch. */
int PortZwCompose_RemapBatchTextures(void *mesh_bytes, size_t mesh_size,
                                     const PortZwModelInfo *model,
                                     const PortZwTextureRemap *remap, const int16_t *batch_origins);
/* Prepares the per-batch fit for a donor record. target_record_index is -1 for chain translation;
   otherwise it identifies the matching body record. delta is used only when the target index is -1. */
int PortZwCompose_PrepareBatchFit(const PortZwModelInfo *body, const PortZwModelInfo *donor,
                                  uint16_t node, int target_record_index, const float delta[3],
                                  PortZwBatchFit *out);

/* Classifies a chain record by its topmost chain root and its body-skeleton anchor.
   Returns -1 for an invalid record index or a non-chain record. */
int PortZwCompose_ChainSlotForRecord(const PortZwModelInfo *model, uint32_t record_index);
int PortZwCompose_ChainPartForRecord(const PortZwModelInfo *model, uint32_t record_index);

#endif
