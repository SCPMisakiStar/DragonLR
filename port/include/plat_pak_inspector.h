#ifndef PORT_PAK_INSPECTOR_H
#define PORT_PAK_INSPECTOR_H

#include <stddef.h>
#include <stdint.h>

/* Read-only inspector for the PS2 BT3 PAK offset-table container. Region provenance is external. */
#define PORT_PAK_MAX_ENTRIES 65536u

typedef enum PortPakEntryKind {
    PORT_PAK_ENTRY_OPAQUE = 0,
    PORT_PAK_ENTRY_LPS_PS2,
    PORT_PAK_ENTRY_LPS_WII
} PortPakEntryKind;

typedef struct PortPakInfo {
    uint32_t entry_count;
    uint32_t file_size;
    uint32_t table_end;
    uint32_t first_data_offset;
    uint32_t empty_entry_count;
    uint32_t lps_ps2_entry_count;
    uint32_t lps_wii_entry_count;
    uint32_t opaque_entry_count;
    int little_endian;
    int valid;
} PortPakInfo;

typedef struct PortPakEntryInfo {
    uint32_t index;
    uint32_t offset;
    uint32_t size;
    PortPakEntryKind kind;
} PortPakEntryInfo;

/* Validates the complete PS2 little-endian offset table. */
int PortPak_InspectMemory(const void *bytes, size_t size, PortPakInfo *out);

/* Reads only the header, offset table, and first four bytes of each entry. */
int PortPak_InspectFile(const char *path, PortPakInfo *out);

/* Retrieves one validated entry range and its conservative signature hint. */
int PortPak_GetEntry(const void *bytes, size_t size, const PortPakInfo *info,
                     uint32_t index, PortPakEntryInfo *out);

#endif
