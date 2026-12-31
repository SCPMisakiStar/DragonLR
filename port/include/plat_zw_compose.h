#ifndef PORT_ZW_COMPOSE_H
#define PORT_ZW_COMPOSE_H

#include <stdint.h>
#include "plat_zw_pak.h"

typedef struct PortZwSkeletonSegment {
    float start[3];
    float end[3];
} PortZwSkeletonSegment;

typedef struct PortZwTextureRemapEntry {
    int16_t source_origin;
    uint16_t reserved;
    uint32_t source_key;
    uint32_t destination_key;
} PortZwTextureRemapEntry;

typedef struct PortZwTextureRemap {
    uint32_t picture_count;
    uint32_t ramp_count;
    PortZwTextureRemapEntry pictures[PORT_ZW_TEXTURE_MAX_ENTRIES];
    PortZwTextureRemapEntry ramps[16];
} PortZwTextureRemap;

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

#define PORT_ZW_COMPOSE_BODY_ORIGIN 12
#define PORT_ZW_COMPOSE_NO_ORIGIN (-1)

typedef struct PortZwComposeDonor {
    const PortZwModelInfo *model;
    int selected;
    int empty;
} PortZwComposeDonor;

typedef struct PortZwNodeSource {
    int16_t slot;
    int16_t geometry_origin;
    int16_t skeleton_origin;
    int has_mesh_record;
} PortZwNodeSource;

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

/* Builds a compact native texture file from the pictures and ramps referenced by a composed model.
   source_origin indexes sources[]; remap destination keys are written only after a successful build.
   The returned allocation belongs to the caller and must be freed with free(). */
int PortZwTexture_BuildPacked(const PortZwTextureSource *sources, uint32_t source_count,
                              PortZwTextureRemap *remap, void **out_bytes, size_t *out_size);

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
