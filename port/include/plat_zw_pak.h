#ifndef PORT_ZW_PAK_H
#define PORT_ZW_PAK_H

#include <stddef.h>
#include <stdint.h>
#include "plat_pak_inspector.h"

#define PORT_ZW_MODEL_PART_COUNT 252u
#define PORT_ZW_MODEL_PART_ALIGNMENT 0x40u
#define PORT_ZW_MODEL_MESH_PART 2u
#define PORT_ZW_MODEL_TEXTURE_PART 11u
#define PORT_ZW_MODEL_CHAIN_PART 22u
#define PORT_ZW_MODEL_METADATA_PART 25u
#define PORT_ZW_METADATA_MAX_RANGES 32u
#define PORT_ZW_METADATA_HEADER_SIZE 16u
#define PORT_ZW_METADATA_RANGE_SIZE 8u
#define PORT_ZW_MODEL_MAX_RECORDS 320u
#define PORT_ZW_MODEL_MAX_BATCHES 6000u
#define PORT_ZW_TEXTURE_MAX_ENTRIES 128u
#define PORT_ZW_TEXTURE_MAX_ORIGINS 32u
#define PORT_ZW_TEXTURE_ENTRY_SIZE 0x40u
#define PORT_ZW_TEXTURE_DATA_BASE 0x60u
#define PORT_ZW_CHAIN_PARAM_SIZE 0x350u
#define PORT_ZW_CHAIN_A_SLOTS 16u
#define PORT_ZW_CHAIN_B_SLOTS 8u
#define PORT_ZW_ANIM_MIN_PART_COUNT 0x19eu /* native one-based lookup reaches entry 0x19E */
#define PORT_ZW_ANIM_MAX_FILE_SIZE 0x160800u
#define PORT_ZW_EFFECT_MIN_PART_COUNT 5u /* native one-based lookup reaches entry 5 */
#define PORT_ZW_EFFECT_MAX_PART_COUNT 32u
#define PORT_ZW_EFFECT_MAX_FILE_SIZE 0xce800u
#define PORT_ZW_ANIM_RAW_MAX_SIZE 0xc000u
#define PORT_ZW_ANIM_HEADER_SIZE 0x94u
#define PORT_ZW_ANIM_EVENT_SIZE 0x10u
#define PORT_ZW_ANIM_SHAPE_SIZE 0x1cu
#define PORT_ZW_ANIM_TRACK_COUNT 71u
#define PORT_ZW_MODEL_VIF_BATCH 0x6c058000u
#define PORT_ZW_MODEL_VIF_END 0x70000000u
#define PORT_ZW_MODEL_VERTEX_WORDS 12u
#define PORT_ZW_MODEL_VERTEX_STRIDE 48u
#define PORT_ZW_MODEL_SEAM_VERTEX_STRIDE 0x70u
#define PORT_ZW_MODEL_SEAM_TRIANGLE_STRIDE 0x20u
#define PORT_ZW_MODEL_MAX_DEPTH 64u
#define PORT_ZW_MODEL_NATIVE_MAX_RECORD_DEPTH 30u /* native BObjChainB_Build stores hierarchy levels in ids[32] */
#define PORT_ZW_MODEL_NODE_COUNT 162u
#define PORT_ZW_MODEL_ROOT_NODE 0u /* BtlObjPose_CalcMatrices always resolves this node */
#define PORT_ZW_MODEL_HEADER_MIN_SIZE 0x90u
#define PORT_ZW_MODEL_RECORD_HEADER_SIZE 0x40u
#define PORT_ZW_MODEL_RECORD_NODE_OFFSET 0x0Au
#define PORT_ZW_MODEL_RECORD_DATA_OFFSET 0x60u

typedef struct PortZwMotionRange {
    uint16_t first_motion;
    uint16_t motion_count;
    float scale;
} PortZwMotionRange;

typedef struct PortZwPakInfo {
    PortPakInfo pak;
    uint32_t metadata_offset;
    uint32_t metadata_size;
    uint32_t metadata_range_count;
    uint32_t tail_clip_offset;
    uint32_t tail_clip_size;
    float motion_scale;
    PortZwMotionRange ranges[PORT_ZW_METADATA_MAX_RANGES];
    int has_warrior_metadata;
    int has_tail_clip;
} PortZwPakInfo;

typedef struct PortZwModelRecord {
    uint32_t offset;
    uint32_t size;
    uint16_t node;
    uint16_t depth;
    uint16_t pop;
    uint16_t terminal;
    uint16_t enabled;
    float pivot_a[3];
    float pivot_b[3];
    float pivot_delta[3];
    float bounds_center[3];
    float bounds_half_size[3];
    float bounds_radius;
    int16_t parent;
} PortZwModelRecord;

typedef struct PortZwModelBatch {
    uint32_t offset;
    uint32_t vertex_offset;
    uint32_t vertex_count;
    uint32_t texture_key;
    uint32_t shading_ramp_key;
    uint16_t record_index;
} PortZwModelBatch;

typedef struct PortZwModelVertex {
    float position[3];
    float weight;
    float normal[3];
    float uv[2];
    float reserved[2];
} PortZwModelVertex;

typedef struct PortZwSeamInfo {
    uint32_t offset;
    uint32_t vertex_offset;
    uint32_t triangle_offset;
    uint32_t vertex_count;
    uint32_t triangle_count;
    uint64_t base_tex0;
    uint64_t shade_tex0;
} PortZwSeamInfo;

typedef struct PortZwModelInfo {
    uint32_t record_count;
    uint32_t records_offset;
    uint32_t batch_count;
    uint32_t vertex_count;
    PortZwSeamInfo seams;
    PortZwModelBatch batches[PORT_ZW_MODEL_MAX_BATCHES];
    PortZwModelRecord records[PORT_ZW_MODEL_MAX_RECORDS];
} PortZwModelInfo;

typedef struct PortZwTextureEntry {
    uint32_t pixel_offset_words;
    uint32_t palette_offset_words;
    uint32_t pixel_size;
    uint32_t palette_size;
    uint32_t pixel_block_step;
    uint32_t palette_block_step;
    uint32_t pixel_blit;
    uint32_t palette_blit;
    uint32_t pixel_block_offset;
    uint32_t palette_block_offset;
    uint32_t unknown_28;
    uint32_t unknown_2c;
    uint64_t tex0;
} PortZwTextureEntry;

typedef struct PortZwTextureInfo {
    uint32_t entry_count;
    uint32_t entries_offset;
    uint32_t base_pixel_block;
    uint32_t base_palette_block;
    PortZwTextureEntry entries[PORT_ZW_TEXTURE_MAX_ENTRIES];
} PortZwTextureInfo;


#define PORT_ZW_TEXTURE_PIXEL_BLOCK_LIMIT 0x780u
#define PORT_ZW_TEXTURE_PALETTE_BLOCK_LIMIT 0x100u
#define PORT_ZW_TEXTURE_RAMP_BLOCK_LIMIT 0x40u

/* A texture-file origin; picture_count/ramp_count are read from its source model header. */
typedef struct PortZwTextureSource {
    const void *bytes;
    size_t size;
    uint32_t picture_count;
    uint32_t ramp_count;
} PortZwTextureSource;


/* source_key is a picture (TBP | CBP<<16) or ramp TBP; destination_key is filled by the packer. */
typedef struct PortZwTextureRemapEntry {
    int16_t source_origin;
    uint16_t reserved;
    uint32_t source_key;
    uint32_t destination_key;
} PortZwTextureRemapEntry;

/* has_face pins the face picture to its original GS addresses; has_fade includes the fade picture.
   Output indices are written by the packer; UINT32_MAX means that special picture was not requested. */
typedef struct PortZwTextureRemap {
    uint32_t picture_count;
    uint32_t ramp_count;
    uint32_t has_face;
    int16_t face_source_origin;
    uint16_t reserved_face;
    uint32_t face_source_index;
    uint32_t face_output_index;
    uint32_t has_fade;
    int16_t fade_source_origin;
    uint16_t reserved_fade;
    uint32_t fade_source_index;
    uint32_t fade_output_index;
    PortZwTextureRemapEntry pictures[PORT_ZW_TEXTURE_MAX_ENTRIES];
    PortZwTextureRemapEntry ramps[16];
} PortZwTextureRemap;

/* Builds a compact native texture file from selected source-origin/key mappings.
   Destination keys and output bytes are committed only when the full pack succeeds. */
int PortZwTexture_BuildPacked(const PortZwTextureSource *sources, uint32_t source_count,
                              PortZwTextureRemap *remap, void **out_bytes, size_t *out_size);

typedef struct PortZwChainInfo {
    uint8_t node_a[PORT_ZW_CHAIN_A_SLOTS];
    uint8_t node_b[PORT_ZW_CHAIN_B_SLOTS];
    uint32_t active_a;
    uint32_t active_b;
} PortZwChainInfo;

/* One composed chain node and the source chain table/node that owns its motion parameters.
   source_origin indexes the caller's chain_sources array; output_node is the node ID in the emitted mesh. */
typedef struct PortZwChainBinding {
    uint8_t output_node;
    int16_t source_origin;
    uint8_t source_node;
    uint8_t reserved;
} PortZwChainBinding;

typedef struct PortZwChainSource {
    const void *bytes;
    size_t size;
} PortZwChainSource;

typedef struct PortZwModelPart {
    const void *bytes;
    uint32_t size;
} PortZwModelPart;

/* Rebuilds the native chain-parameter table for the composed mesh. Body-owned bindings
   retain their original slots; donor bindings copy the source node's A/B parameters into
   the first available slot and use the output node ID. The result is malloc-owned. */
int PortZwChain_BuildComposed(const void *body_bytes, size_t body_size,
                              const PortZwChainSource *sources, uint32_t source_count,
                              uint32_t body_origin,
                              const PortZwChainBinding *bindings, size_t binding_count,
                              void **out_bytes, size_t *out_size);

int PortZwPak_InspectModel(const void *bytes, size_t size, PortZwPakInfo *out);
/* Inspects the model mesh record stream (normally PAK part 2), including hierarchy. */
int PortZwModel_InspectMesh(const void *bytes, size_t size, PortZwModelInfo *out);
/* Decodes one VIF batch into native vertex fields; returns 1 on success. */
int PortZwModel_ReadBatchVertices(const void *bytes, size_t size,
                                  const PortZwModelInfo *info, uint32_t batch_index,
                                  PortZwModelVertex *vertices, size_t capacity);
/* Expands one native triangle strip into a triangle list. Degenerate triangles are omitted.
   The output contains three vertex indices per triangle, with strip winding preserved. */
int PortZwModel_ExpandBatchTriangles(const PortZwModelInfo *info, uint32_t batch_index,
                                     const PortZwModelVertex *vertices, size_t vertex_count,
                                     uint32_t *indices, size_t capacity,
                                     size_t *out_index_count);
/* Reads the native 0x20-byte texture header and its 0x40-byte entries. */
int PortZwTexture_Inspect(const void *bytes, size_t size, PortZwTextureInfo *out);


/* Reads the texture table from part 11 of a validated Z Warriors model PAK. */
int PortZwPak_InspectTexturePart(const void *bytes, size_t size, PortZwTextureInfo *out);
/* Validates the native BObjChainParam table (part 22), including node IDs and finite float arrays. */
int PortZwChain_Inspect(const void *bytes, size_t size, PortZwChainInfo *out);
int PortZwPak_InspectChainPart(const void *bytes, size_t size, PortZwChainInfo *out);
/* Validates the animation companion PAK used as BtlResSlot.file[1]. */
int PortZwPak_InspectAnimationFile(const void *bytes, size_t size, PortPakInfo *out);
typedef struct PortZwAnimInfo {
    uint32_t raw_size;
    uint16_t length;
    uint16_t max_track_keys;
    uint8_t event_count;
    uint8_t track_count;
} PortZwAnimInfo;

typedef struct PortZwAnimPakInfo {
    uint32_t decoded_entries;
    uint32_t total_tracks;
    uint32_t total_events;
    uint32_t max_raw_size;
} PortZwAnimPakInfo;

/* Inspects one decompressed BobjAnim record. */
int PortZwAnim_Inspect(const void *bytes, size_t size, PortZwAnimInfo *out);
/* Decodes and validates every non-empty animation entry using a caller-owned 0xC000 scratch buffer. */
int PortZwPak_ValidateAnimationPayloads(const void *bytes, size_t size,
                                        void *scratch, size_t scratch_size,
                                        PortZwAnimPakInfo *out);

typedef struct PortZwAnimDonorRange {
    const void *pak_bytes;
    size_t pak_size;
    uint16_t source_first_part;
    uint16_t destination_first_part;
    uint16_t part_count;
} PortZwAnimDonorRange;

/* Copies selected packed animation parts from donors to destination ranges in a base companion PAK.
   Ranges are applied in array order, so later ranges have the same override
   precedence as the native Z Warriors builder. All PAKs must have identical
   part counts. Output is published only after every resulting animation entry
   has been decompressed and validated with caller-owned scratch storage. */
int PortZwAnim_BuildComposedPak(const void *base_bytes, size_t base_size,
                                const PortZwAnimDonorRange *ranges, size_t range_count,
                                void *scratch, size_t scratch_size,
                                void **out_bytes, size_t *out_size,
                                PortZwAnimPakInfo *out_info);

/* Validates the effects companion PAK used as BtlResSlot.file[2]. */
int PortZwPak_InspectEffectsFile(const void *bytes, size_t size, PortPakInfo *out);
/* Validates mesh, texture, chain and native material references as one model PAK. */
int PortZwPak_ValidateNativeModel(const void *bytes, size_t size,
                                 PortZwModelInfo *model, PortZwTextureInfo *textures,
                                 PortZwChainInfo *chains);
/* Checks the model's material texture range against the native alpha-slot/CLUT binding rules. */
int PortZwPak_ValidateNativeTextureBinding(const void *bytes, size_t size);
/* Resolves a batch picture key (TBP | CBP<<16) to a texture-table index. */
int PortZwTexture_FindPicture(const PortZwTextureInfo *info, uint32_t key, uint32_t *entry_index);
/* Resolves the shading-ramp block key to a texture-table entry index. */
int PortZwTexture_FindRamp(const PortZwTextureInfo *info, uint32_t block_key, uint32_t *entry_index);
/* Validates a Z Warriors PAK and inspects its native mesh payload (part 2). */
int PortZwPak_InspectMeshPart(const void *bytes, size_t size, PortZwModelInfo *out);
int PortZwPak_BuildModel(const PortZwModelPart parts[PORT_ZW_MODEL_PART_COUNT],
                         void **out_bytes, size_t *out_size);
/* Reconstruct the original Z Warriors donor split: body parts 0..16 and 22,
   MOVES parts 17..51, VOICE parts 52+, with STYLE stats and body dimensions
   merged into part 17. The resulting PAK is independently validated. */
int PortZwPak_BuildWarriorBaseModel(const void *body_pak, size_t body_size,
                                    const void *moves_pak, size_t moves_size,
                                    const void *voice_pak, size_t voice_size,
                                    const void *style_pak, size_t style_size,
                                    void **out_pak, size_t *out_size);
/* Preserves all base-model PAK parts except mesh (2) and texture (11), then
   validates the rebuilt mesh/texture/chain combination before publishing it. */
/* As above, but substitutes the composed chain-parameter table as PAK part 22. */
int PortZwPak_BuildComposedModelWithChains(const void *base_pak, size_t base_size,
                                           const void *mesh_bytes, size_t mesh_size,
                                           const void *texture_bytes, size_t texture_size,
                                           const void *chain_bytes, size_t chain_size,
                                           void **out_bytes, size_t *out_size);
int PortZwPak_BuildComposedModel(const void *base_pak, size_t base_size,
                                 const void *mesh_bytes, size_t mesh_size,
                                 const void *texture_bytes, size_t texture_size,
                                 void **out_bytes, size_t *out_size);


/* Native Z Warriors animation categories. Each category copies the listed source
   parts to the same destination indices; NULL category PAKs leave those parts
   inherited from the base companion file. */
typedef enum PortZwAnimCategory {
    PORT_ZW_ANIM_MOVE = 0,
    PORT_ZW_ANIM_CHARGE,
    PORT_ZW_ANIM_MELEE,
    PORT_ZW_ANIM_KI,
    PORT_ZW_ANIM_GRAB,
    PORT_ZW_ANIM_GUARD,
    PORT_ZW_ANIM_INTRO,
    PORT_ZW_ANIM_VICTORY,
    PORT_ZW_ANIM_TAUNT,
    PORT_ZW_ANIM_CATEGORY_COUNT
} PortZwAnimCategory;

#define PORT_ZW_ANIM_MAX_WARRIOR_RANGES 64u

typedef struct PortZwAnimWarriorSpec {
    const void *category_paks[PORT_ZW_ANIM_CATEGORY_COUNT];
    size_t category_sizes[PORT_ZW_ANIM_CATEGORY_COUNT];
    /* Blast 1 slot donors. Each source is the donor's slot 0 or 1. */
    const void *skill_paks[2];
    size_t skill_sizes[2];
    uint16_t skill_from[2];
    /* Optional finisher and stance donor banks; source/destination indices are identical. */
    const void *finisher_pak;
    size_t finisher_size;
    const void *stance_pak;
    size_t stance_size;
    /* Technique slot donors. technique_from selects donor bank 0, 1, or 2. */
    const void *technique_paks[3];
    size_t technique_sizes[3];
    uint16_t technique_from[3];
    /* Optional final custom ranges, applied after the native selections above. */
    const PortZwAnimDonorRange *overrides;
    size_t override_count;
} PortZwAnimWarriorSpec;

/* Translates the nine original Z Warriors action categories plus caller-resolved
   special-move overrides into the generic compressed-animation PAK composer.
   Overrides run after categories and therefore take precedence. */
int PortZwAnim_BuildWarriorPak(const void *base_bytes, size_t base_size,
                              const PortZwAnimWarriorSpec *spec,
                              void *scratch, size_t scratch_size,
                              void **out_bytes, size_t *out_size,
                              PortZwAnimPakInfo *out_info);


/* Effect-file donor selections from the Z Warriors WarriorSpec. Skill effects
   replace destination parts 0/1 from the selected donor part; technique effects
   replace destination parts 2/3/4 from donor slot 2+technique_from. */
typedef struct PortZwEffectsWarriorSpec {
    /* Base move-set's selected skill/technique effect packs (WarriorSpec skill/tech). */
    const void *skill_paks[2];
    size_t skill_sizes[2];
    uint16_t skill_from[2];
    const void *technique_paks[3];
    size_t technique_sizes[3];
    uint16_t technique_from[3];
    /* Optional second-stage look overrides (WarriorSpec skillFx/techFx). */
    const void *skill_fx_paks[2];
    size_t skill_fx_sizes[2];
    uint16_t skill_fx_from[2];
    const void *technique_fx_paks[3];
    size_t technique_fx_sizes[3];
    uint16_t technique_fx_from[3];
    /* Optional explicit camera donor overrides. Normally technique cameras are taken
       from technique_paks above, matching WarriorSpec's technique selection. */
    const void *technique_camera_paks[3];
    size_t technique_camera_sizes[3];
    uint16_t technique_camera_from[3];
    /* Optional cam_ultimate_loop donor; destination camera entry 2. */
    const void *ultimate_loop_camera_pak;
    size_t ultimate_loop_camera_size;
    uint16_t ultimate_loop_camera_from;
    /* Set when the Ultimate is a rush: the source keeps its own loop camera. */
    uint8_t ultimate_is_rush;
    /* Optional BGR colour overrides; zero leaves the selected donor colours untouched. */
    uint32_t skill_colour[2];
    uint32_t technique_colour[3];
    uint32_t aura_colour;
} PortZwEffectsWarriorSpec;

/* Rebuilds the base effects PAK with selected Blast 1 and technique effect packs,
   plus optional technique/Ultimate camera entries in common part 5 -> sub-part 7. */
int PortZwEffects_BuildWarriorPak(const void *base_bytes, size_t base_size,
                                  const PortZwEffectsWarriorSpec *spec,
                                  void **out_bytes, size_t *out_size,
                                  PortPakInfo *out_info);


/* Recolour the already-composed effects PAK (caller-owned output). Uses the same hue-preserving
   palette/key transformation as the Z Warriors source; zero colour fields preserve original bytes. */
int PortZwEffects_TintWarriorPak(const void *effects_bytes, size_t effects_size,
                                 const PortZwEffectsWarriorSpec *spec,
                                 void **out_bytes, size_t *out_size);

/* Technique Lab values: row 0/1 are Blast 1 skills; row 2/3/4 are Blast 2/Ultimate. */
typedef struct PortZwLabSpec {
    uint32_t set[5];
    int32_t values[5][16];
    /* Optional donor part 23 for each Blast 2/Ultimate LIKE selection; caller resolves fighter IDs. */
    const void *like_super[3];
    size_t like_super_size[3];
    uint8_t like_column[3];
} PortZwLabSpec;

/* Applies native Technique Lab fields to model part 23 (super techniques) and part 24
   (Blast 1 skills). LIKE rows copy selected behavior fields from the supplied donor part 23
   before applying explicit numeric overrides. Outputs are caller-owned. */
int PortZwLab_Apply(const void *super_bytes, size_t super_size,
                    const void *skill_bytes, size_t skill_size,
                    const PortZwLabSpec *spec,
                    void **out_super, size_t *out_super_size,
                    void **out_skill, size_t *out_skill_size);
/* Applies Technique Lab edits to parts 23/24 of a complete native model PAK and rebuilds it. */
int PortZwPak_BuildModelWithLab(const void *base_model, size_t base_size,
                                const PortZwLabSpec *spec,
                                void **out_model, size_t *out_model_size);

#endif
