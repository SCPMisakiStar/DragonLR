#ifndef PORT_ZW_PAK_H
#define PORT_ZW_PAK_H

#include <stddef.h>
#include <stdint.h>
#include "plat_pak_inspector.h"

#define PORT_ZW_MODEL_PART_COUNT 57u
#define PORT_ZW_MODEL_PART_ALIGNMENT 0x40u
#define PORT_ZW_MODEL_METADATA_PART 25u

typedef struct PortZwPakInfo {
    PortPakInfo pak;
    uint32_t metadata_offset;
    uint32_t metadata_size;
    int has_warrior_metadata;
} PortZwPakInfo;

/* Conservative validation for a Dragon Rage / BT3 Z Warriors assembled model.
   Does not interpret or modify the BT3WARRI metadata payload. */
int PortZwPak_InspectModel(const void *bytes, size_t size, PortZwPakInfo *out);

#endif
