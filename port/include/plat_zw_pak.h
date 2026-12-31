#ifndef PORT_ZW_PAK_H
#define PORT_ZW_PAK_H

#include <stddef.h>
#include <stdint.h>
#include "plat_pak_inspector.h"

#define PORT_ZW_MODEL_PART_COUNT 57u
#define PORT_ZW_MODEL_PART_ALIGNMENT 0x40u
#define PORT_ZW_MODEL_METADATA_PART 25u
#define PORT_ZW_METADATA_MAX_RANGES 32u
#define PORT_ZW_METADATA_HEADER_SIZE 16u
#define PORT_ZW_METADATA_RANGE_SIZE 8u
#define PORT_ZW_MODEL_MAX_RECORDS 320u
#define PORT_ZW_MODEL_MAX_BATCHES 6000u
#define PORT_ZW_MODEL_VIF_BATCH 0x6c058000u
#define PORT_ZW_MODEL_VERTEX_WORDS 12u
#define PORT_ZW_MODEL_VERTEX_STRIDE 48u
#define PORT_ZW_MODEL_MAX_DEPTH 64u
#define PORT_ZW_MODEL_NODE_COUNT 162u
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
    uint32_t declared_vertex_count;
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
    uint16_t record_index;
} PortZwModelBatch;

typedef struct PortZwModelInfo {
    uint32_t record_count;
    uint32_t records_offset;
    uint32_t batch_count;
    uint32_t vertex_count;
    PortZwModelBatch batches[PORT_ZW_MODEL_MAX_BATCHES];
    PortZwModelRecord records[PORT_ZW_MODEL_MAX_RECORDS];
} PortZwModelInfo;

typedef struct PortZwModelPart {
    const void *bytes;
    uint32_t size;
} PortZwModelPart;

int PortZwPak_InspectModel(const void *bytes, size_t size, PortZwPakInfo *out);
/* Inspects the model mesh record stream (normally PAK part 2), including hierarchy. */
int PortZwModel_InspectMesh(const void *bytes, size_t size, PortZwModelInfo *out);
/* Validates a Z Warriors PAK and inspects its native mesh payload (part 2). */
int PortZwPak_InspectMeshPart(const void *bytes, size_t size, PortZwModelInfo *out);
int PortZwPak_BuildModel(const PortZwModelPart parts[PORT_ZW_MODEL_PART_COUNT],
                         void **out_bytes, size_t *out_size);

#endif
