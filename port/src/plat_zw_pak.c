#include <string.h>
#include "plat_zw_pak.h"

int PortZwPak_InspectModel(const void *bytes, size_t size, PortZwPakInfo *out) {
    PortZwPakInfo result;
    PortPakEntryInfo entry;
    uint32_t i;

    if (out == NULL) return 0;
    memset(out, 0, sizeof(*out));
    memset(&result, 0, sizeof(result));

    if (!PortPak_InspectMemory(bytes, size, &result.pak) ||
        result.pak.entry_count != PORT_ZW_MODEL_PART_COUNT) {
        return 0;
    }

    /* warrior_model() emits each section at a 0x40-byte boundary. Empty
       sections may share an offset, so validate starts rather than sizes. */
    for (i = 0; i < PORT_ZW_MODEL_PART_COUNT; ++i) {
        if (!PortPak_GetEntry(bytes, size, &result.pak, i, &entry)) return 0;
        if ((entry.offset & (PORT_ZW_MODEL_PART_ALIGNMENT - 1u)) != 0) return 0;
    }

    if (!PortPak_GetEntry(bytes, size, &result.pak,
                          PORT_ZW_MODEL_METADATA_PART, &entry)) {
        return 0;
    }
    if (entry.size >= 8 &&
        memcmp((const unsigned char *)bytes + entry.offset, "BT3WARRI", 8) == 0) {
        result.metadata_offset = entry.offset;
        result.metadata_size = entry.size;
        result.has_warrior_metadata = 1;
    }

    *out = result;
    return 1;
}
