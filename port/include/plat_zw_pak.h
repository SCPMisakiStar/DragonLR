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

typedef struct PortZwModelPart {
    const void *bytes;
    uint32_t size;
} PortZwModelPart;

int PortZwPak_InspectModel(const void *bytes, size_t size, PortZwPakInfo *out);
int PortZwPak_BuildModel(const PortZwModelPart parts[PORT_ZW_MODEL_PART_COUNT],
                         void **out_bytes, size_t *out_size);

#endif
