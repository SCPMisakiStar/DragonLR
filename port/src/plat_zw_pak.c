#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "plat_zw_pak.h"

#define PORT_ZW_MODEL_SIGNATURE 0x6c646d70u /* pmdl */

static uint16_t read_le16(const unsigned char *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

int PortZwModel_InspectMesh(const void *data, size_t size, PortZwModelInfo *out) {
    const unsigned char *bytes = (const unsigned char *)data;
    PortZwModelInfo info;
    uint32_t offset;
    uint32_t count = 0;
    int depth = 0;
    int stack[PORT_ZW_MODEL_MAX_DEPTH];

    if (out == NULL) return 0;
    memset(out, 0, sizeof(*out));
    memset(&info, 0, sizeof(info));
    if (bytes == NULL || size < PORT_ZW_MODEL_HEADER_MIN_SIZE ||
        size > UINT32_MAX || read_le32(bytes) != PORT_ZW_MODEL_SIGNATURE) return 0;

    offset = read_le32(bytes + 0x6cu);
    if (offset < PORT_ZW_MODEL_HEADER_MIN_SIZE || offset > size ||
        size - offset < PORT_ZW_MODEL_RECORD_HEADER_SIZE) return 0;
    info.records_offset = offset;

    while (count < PORT_ZW_MODEL_MAX_RECORDS) {
        uint32_t record_size;
        uint16_t pop, terminal, node;
        int next_depth;
        PortZwModelRecord *record;

        if (offset > size || size - offset < PORT_ZW_MODEL_RECORD_HEADER_SIZE) return 0;
        record_size = read_le32(bytes + offset);
        pop = read_le16(bytes + offset + 4u);
        terminal = read_le16(bytes + offset + 6u);
        node = read_le16(bytes + offset + PORT_ZW_MODEL_RECORD_NODE_OFFSET);
        if (record_size < PORT_ZW_MODEL_RECORD_HEADER_SIZE ||
            record_size > size - offset || node >= PORT_ZW_MODEL_NODE_COUNT ||
            pop > (uint16_t)(depth + 1)) return 0;

        record = &info.records[count];
        record->offset = offset;
        record->size = record_size;
        record->node = node;
        record->depth = (uint16_t)depth;
        record->parent = depth > 0 ? (int16_t)stack[depth - 1] : -1;
        stack[depth] = (int)count;
        next_depth = depth + 1 - (int)pop;
        if (next_depth < 0 || next_depth >= (int)PORT_ZW_MODEL_MAX_DEPTH) return 0;
        count++;
        if (terminal != 0) {
            info.record_count = count;
            *out = info;
            return 1;
        }
        depth = next_depth;
        offset += record_size;
    }
    return 0;
}

static uint32_t read_le32(const unsigned char *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static float read_le_float(const unsigned char *p) {
    uint32_t bits = read_le32(p);
    float value;
    memcpy(&value, &bits, sizeof(value));
    return value;
}

static size_t align_part(size_t n) {
    return (n + 0x3fu) & ~(size_t)0x3fu;
}

int PortZwPak_InspectModel(const void *data, size_t size, PortZwPakInfo *out) {
    const unsigned char *bytes = (const unsigned char *)data;
    PortZwPakInfo result;
    PortPakEntryInfo entry;
    uint32_t i, ranges, range_index;
    size_t required, cursor;
    float motion_scale;

    if (out == NULL) return 0;
    memset(out, 0, sizeof(*out));
    memset(&result, 0, sizeof(result));

    if (!PortPak_InspectMemory(data, size, &result.pak) ||
        result.pak.entry_count != PORT_ZW_MODEL_PART_COUNT) return 0;

    for (i = 0; i < PORT_ZW_MODEL_PART_COUNT; ++i) {
        if (!PortPak_GetEntry(data, size, &result.pak, i, &entry) ||
            (entry.offset & (PORT_ZW_MODEL_PART_ALIGNMENT - 1u)) != 0) return 0;
    }

    if (!PortPak_GetEntry(data, size, &result.pak,
                          PORT_ZW_MODEL_METADATA_PART, &entry) ||
        entry.size < PORT_ZW_METADATA_HEADER_SIZE ||
        memcmp(bytes + entry.offset, "BT3WARRI", 8) != 0) return 0;

    motion_scale = read_le_float(bytes + entry.offset + 8u);
    ranges = read_le32(bytes + entry.offset + 12u);
    if (!isfinite(motion_scale) || motion_scale == 0.0f ||
        ranges > PORT_ZW_METADATA_MAX_RANGES) return 0;
    required = PORT_ZW_METADATA_HEADER_SIZE +
               (size_t)ranges * PORT_ZW_METADATA_RANGE_SIZE;
    if (required > entry.size) return 0;

    cursor = (size_t)entry.offset + PORT_ZW_METADATA_HEADER_SIZE;
    for (range_index = 0; range_index < ranges; ++range_index) {
        const unsigned char *range = bytes + cursor;
        uint16_t first = (uint16_t)((uint16_t)range[0] |
                                    ((uint16_t)range[1] << 8));
        uint16_t count = (uint16_t)((uint16_t)range[2] |
                                    ((uint16_t)range[3] << 8));
        float scale = read_le_float(range + 4u);
        if (count == 0 || !isfinite(scale) || scale == 0.0f) return 0;
        result.ranges[range_index].first_motion = first;
        result.ranges[range_index].motion_count = count;
        result.ranges[range_index].scale = scale;
        cursor += PORT_ZW_METADATA_RANGE_SIZE;
    }

    result.metadata_offset = entry.offset;
    result.metadata_size = entry.size;
    result.metadata_range_count = ranges;
    result.motion_scale = motion_scale;
    result.tail_clip_offset = (uint32_t)cursor;
    result.tail_clip_size = entry.size - (uint32_t)(cursor - entry.offset);
    result.has_tail_clip = result.tail_clip_size != 0;
    result.has_warrior_metadata = 1;
    *out = result;
    return 1;
}


int PortZwPak_InspectMeshPart(const void *data, size_t size, PortZwModelInfo *out) {
    PortZwPakInfo pak;
    PortPakEntryInfo mesh;
    if (out == NULL) return 0;
    memset(out, 0, sizeof(*out));
    if (!PortZwPak_InspectModel(data, size, &pak) ||
        !PortPak_GetEntry(data, size, &pak.pak, 2u, &mesh) ||
        mesh.size == 0u) return 0;
    return PortZwModel_InspectMesh((const unsigned char *)data + mesh.offset,
                                   mesh.size, out);
}

int PortZwPak_BuildModel(const PortZwModelPart parts[PORT_ZW_MODEL_PART_COUNT],
                         void **out_bytes, size_t *out_size) {
    size_t header, total, offset;
    uint32_t i;
    unsigned char *buffer;

    if (out_bytes == NULL || out_size == NULL || parts == NULL) return 0;
    *out_bytes = NULL;
    *out_size = 0;

    header = (4u + 4u * (PORT_ZW_MODEL_PART_COUNT + 1u) + 0x3fu) &
             ~(size_t)0x3fu;
    total = header;
    for (i = 0; i < PORT_ZW_MODEL_PART_COUNT; ++i) {
        size_t padded;
        if (parts[i].size != 0 && parts[i].bytes == NULL) return 0;
        if (parts[i].size > UINT32_MAX - 0x3fu) return 0;
        padded = align_part((size_t)parts[i].size);
        if (padded > (size_t)-1 - total || padded > UINT32_MAX ||
            total > UINT32_MAX - padded) return 0;
        total += padded;
    }

    buffer = (unsigned char *)calloc(1u, total);
    if (buffer == NULL) return 0;
    buffer[0] = (unsigned char)PORT_ZW_MODEL_PART_COUNT;
    offset = header;

    for (i = 0; i <= PORT_ZW_MODEL_PART_COUNT; ++i) {
        uint32_t value = (uint32_t)offset;
        buffer[4u + i * 4u] = (unsigned char)value;
        buffer[5u + i * 4u] = (unsigned char)(value >> 8);
        buffer[6u + i * 4u] = (unsigned char)(value >> 16);
        buffer[7u + i * 4u] = (unsigned char)(value >> 24);
        if (i < PORT_ZW_MODEL_PART_COUNT) {
            if (parts[i].size != 0)
                memcpy(buffer + offset, parts[i].bytes, parts[i].size);
            offset += align_part((size_t)parts[i].size);
        }
    }

    *out_bytes = buffer;
    *out_size = total;
    return 1;
}
