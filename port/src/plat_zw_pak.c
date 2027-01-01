#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "plat_zw_pak.h"

#define PORT_ZW_MODEL_SIGNATURE 0x6c646d70u /* pmdl */

static void write_le32(unsigned char *p, uint32_t value) {
    p[0] = (unsigned char)value;
    p[1] = (unsigned char)(value >> 8);
    p[2] = (unsigned char)(value >> 16);
    p[3] = (unsigned char)(value >> 24);
}

static uint16_t read_le16(const unsigned char *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t read_le32(const unsigned char *p);
static float read_le_float(const unsigned char *p);
static uint64_t read_le64(const unsigned char *p) {
    return (uint64_t)read_le32(p) | ((uint64_t)read_le32(p + 4u) << 32);
}

static uint32_t read_texture_key(const unsigned char *h) {
    uint64_t value = (uint64_t)read_le32(h + 16u) | ((uint64_t)read_le32(h + 20u) << 32);
    return (uint32_t)(value & 0x3fffu) | ((uint32_t)((value >> 37) & 0x3fffu) << 16);
}

static int inspect_record_batches(const unsigned char *bytes, size_t size,
                                  uint32_t record_index, PortZwModelInfo *info) {
    const PortZwModelRecord *record = &info->records[record_index];
    size_t cursor = (size_t)record->offset + PORT_ZW_MODEL_RECORD_DATA_OFFSET;
    size_t end = (size_t)record->offset + record->size;
    int dma_end = 0;
    size_t scan, vif_end_offset = SIZE_MAX, last_batch_end = 0u;
    if (record->enabled == 0u) return 1;
    if (record->size <= 0x60u || cursor > end || end > size) return 0;
    for (scan = cursor; scan + 4u <= end; scan += 4u) {
        if (read_le32(bytes + scan) == PORT_ZW_MODEL_VIF_END) {
            vif_end_offset = scan;
            break;
        }
    }
    while (cursor < end) {
        uint32_t tag, qwc, dma_id, words, p = 0;
        size_t payload_size;
        if (end - cursor < 16u) return 0;
        tag = read_le32(bytes + cursor);
        qwc = tag & 0xffffu;
        dma_id = tag >> 28;
        payload_size = (size_t)qwc * 16u;
        if (payload_size > end - cursor - 16u) return 0;
        words = qwc * 4u + 2u;
        while (p + 22u <= words) {
            const unsigned char *w = bytes + cursor + 8u + (size_t)p * 4u;
            uint32_t nv, texture_key, shading_ramp_key;
            size_t needed;
            if (read_le32(w) != PORT_ZW_MODEL_VIF_BATCH) break;
            nv = read_le32(w + 13u * 4u) & 0x7fffu;
            needed = 22u + (size_t)nv * 12u + 1u;
            if (needed > (size_t)(words - p) || info->batch_count >= PORT_ZW_MODEL_MAX_BATCHES ||
                nv > UINT32_MAX - info->vertex_count) return 0;
            last_batch_end = cursor + 8u + (size_t)(p + needed - 1u) * 4u;
            /* TEX0 begins at VIF word 1 (four bytes after the batch opcode). */
            texture_key = read_texture_key(w + 4u);
            /* TEX0 for the shading ramp is stored in header words 8..9. */
            shading_ramp_key = read_le32(w + (1u + 8u) * 4u + 4u) >> 5;
            shading_ramp_key &= 0x3fffu;
            info->batches[info->batch_count].offset = (uint32_t)(cursor + 8u + (size_t)p * 4u);
            info->batches[info->batch_count].vertex_offset = info->batches[info->batch_count].offset +
                22u * 4u;
            info->batches[info->batch_count].vertex_count = nv;
            info->batches[info->batch_count].texture_key = texture_key;
            info->batches[info->batch_count].shading_ramp_key = shading_ramp_key;
            info->batches[info->batch_count].record_index = (uint16_t)record_index;
            info->batch_count++;
            info->vertex_count += nv;
            p += (uint32_t)needed;
        }
        cursor += 16u + payload_size;
        if (dma_id == 6u) {
            dma_end = 1;
            break;
        }
    }
    return dma_end && vif_end_offset != SIZE_MAX && vif_end_offset >= last_batch_end;
}

static int inspect_seam_section(const unsigned char *bytes, size_t size,
                                  PortZwModelInfo *info) {
    uint32_t seam_ofs = read_le32(bytes + 0x70u);
    uint32_t record_end = 0u, vtx_count, tri_count, vtx_ofs, tri_ofs;
    uint64_t vtx_bytes, tri_bytes, vtx_end, tri_end;
    uint32_t i, axis;
    if (seam_ofs == 0u) return 1;
    if (seam_ofs > INT32_MAX || (seam_ofs & 0x0fu) != 0u || seam_ofs < info->records_offset ||
        seam_ofs > size || size - seam_ofs < 0x10u) return 0;
    for (i = 0; i < info->record_count; ++i) {
        uint32_t end = info->records[i].offset + info->records[i].size;
        if (end > record_end) record_end = end;
    }
    if (seam_ofs < record_end) return 0;
    vtx_count = read_le32(bytes + seam_ofs);
    tri_count = read_le32(bytes + seam_ofs + 4u);
    vtx_ofs = read_le32(bytes + seam_ofs + 8u);
    tri_ofs = read_le32(bytes + seam_ofs + 12u);
    if (vtx_count == 0u || tri_count == 0u ||
        vtx_count > INT32_MAX || tri_count > INT32_MAX ||
        vtx_ofs > INT32_MAX || tri_ofs > INT32_MAX ||
        (vtx_ofs & 0x0fu) != 0u || (tri_ofs & 0x0fu) != 0u ||
        vtx_ofs < seam_ofs + 0x10u || tri_ofs < seam_ofs + 0x10u ||
        vtx_ofs < record_end || tri_ofs < record_end) return 0;
    vtx_bytes = (uint64_t)vtx_count * PORT_ZW_MODEL_SEAM_VERTEX_STRIDE;
    tri_bytes = (uint64_t)tri_count * PORT_ZW_MODEL_SEAM_TRIANGLE_STRIDE;
    vtx_end = (uint64_t)vtx_ofs + vtx_bytes;
    tri_end = (uint64_t)tri_ofs + tri_bytes;
    if (vtx_end > size || tri_end > size ||
        ((uint64_t)vtx_ofs < tri_end && (uint64_t)tri_ofs < vtx_end)) return 0;

    for (i = 0; i < vtx_count; ++i) {
        const unsigned char *vtx = bytes + vtx_ofs +
            (size_t)i * PORT_ZW_MODEL_SEAM_VERTEX_STRIDE;
        uint32_t node = read_le32(vtx + 0x1cu);
        int found = 0;
        if (node >= 0x47u) return 0; /* the native builder keeps seams on the common, non-chain skeleton */
        for (axis = 0; axis < info->record_count; ++axis) {
            if (info->records[axis].node == node) {
                found = 1;
                break;
            }
        }
        if (!found) return 0;
        for (axis = 0; axis < 4u; ++axis) {
            if (!isfinite(read_le_float(vtx + axis * 4u))) return 0;
        }
        for (axis = 0; axis < 3u; ++axis) {
            if (!isfinite(read_le_float(vtx + 0x10u + axis * 4u))) return 0;
        }
        for (axis = 0; axis < 4u; ++axis) {
            if (!isfinite(read_le_float(vtx + 0x20u + axis * 4u))) return 0;
        }
    }
    for (i = 0; i < tri_count; ++i) {
        const unsigned char *tri = bytes + tri_ofs +
            (size_t)i * PORT_ZW_MODEL_SEAM_TRIANGLE_STRIDE;
        uint32_t j;
        for (j = 0; j < 3u; ++j) {
            if (read_le32(tri + j * 4u) >= vtx_count) return 0;
        }
    }

    info->seams.offset = seam_ofs;
    info->seams.vertex_offset = vtx_ofs;
    info->seams.triangle_offset = tri_ofs;
    info->seams.vertex_count = vtx_count;
    info->seams.triangle_count = tri_count;
    info->seams.base_tex0 = read_le64(bytes + tri_ofs + 0x10u);
    info->seams.shade_tex0 = read_le64(bytes + tri_ofs + 0x18u);
    return 1;
}

int PortZwModel_InspectMesh(const void *data, size_t size, PortZwModelInfo *out) {
    const unsigned char *bytes = (const unsigned char *)data;
    PortZwModelInfo *info;
    uint32_t offset, count = 0;
    int depth = 0;
    int stack[PORT_ZW_MODEL_MAX_DEPTH];
    if (out == NULL) return 0;
    memset(out, 0, sizeof(*out));
    if (bytes == NULL || size < PORT_ZW_MODEL_HEADER_MIN_SIZE || size > UINT32_MAX ||
        read_le32(bytes) != PORT_ZW_MODEL_SIGNATURE) return 0;
    info = out;
    offset = read_le32(bytes + 0x6cu);
    if (offset < PORT_ZW_MODEL_HEADER_MIN_SIZE || offset > size ||
        (offset & 0x0fu) != 0u || size - offset < PORT_ZW_MODEL_RECORD_HEADER_SIZE) return 0;
    info->records_offset = offset;
    while (count < PORT_ZW_MODEL_MAX_RECORDS) {
        uint32_t record_size;
        uint16_t pop, terminal, node;
        int next_depth;
        PortZwModelRecord *record;
        if (depth < 0 || depth >= (int)PORT_ZW_MODEL_MAX_DEPTH ||
            offset > size || size - offset < PORT_ZW_MODEL_RECORD_HEADER_SIZE) goto fail;
        record_size = read_le32(bytes + offset);
        pop = read_le16(bytes + offset + 4u);
        terminal = read_le16(bytes + offset + 6u);
        node = read_le16(bytes + offset + PORT_ZW_MODEL_RECORD_NODE_OFFSET);
        if (record_size < PORT_ZW_MODEL_RECORD_HEADER_SIZE || record_size > size - offset ||
            (record_size & 0x0fu) != 0u || node >= PORT_ZW_MODEL_NODE_COUNT ||
            pop > (uint16_t)(depth + 1)) goto fail;
        record = &info->records[count];
        record->offset = offset; record->size = record_size; record->node = node;
        record->depth = (uint16_t)depth; record->pop = pop; record->terminal = terminal;
        record->enabled = read_le16(bytes + offset + 8u);
        /* Native BtlObjBound treats +0x08 as enabled and reads center/extent at +0x40/+0x50.
           Empty hierarchy records may be 0x40 bytes, but an enabled mesh needs bounds and a VIF batch. */
        if (record_size < 0x60u && record->enabled != 0u) goto fail;
        {
            unsigned int axis;
            for (axis = 0; axis < 3u; ++axis) {
                record->pivot_a[axis] = read_le_float(bytes + offset + 0x10u + axis * 4u);
                record->pivot_b[axis] = read_le_float(bytes + offset + 0x20u + axis * 4u);
                record->pivot_delta[axis] = read_le_float(bytes + offset + 0x30u + axis * 4u);
                if (record_size >= 0x60u) {
                    record->bounds_center[axis] = read_le_float(bytes + offset + 0x40u + axis * 4u);
                    record->bounds_half_size[axis] = read_le_float(bytes + offset + 0x50u + axis * 4u);
                }
                if (!isfinite(record->pivot_a[axis]) || !isfinite(record->pivot_b[axis]) ||
                    !isfinite(record->pivot_delta[axis]) ||
                    (record_size >= 0x60u && record->enabled != 0u &&
                     (!isfinite(record->bounds_center[axis]) ||
                      !isfinite(record->bounds_half_size[axis]) ||
                      record->bounds_half_size[axis] < 0.0f))) goto fail;
            }
            if (!isfinite(read_le_float(bytes + offset + 0x1cu)) ||
                !isfinite(read_le_float(bytes + offset + 0x2cu)) ||
                !isfinite(read_le_float(bytes + offset + 0x3cu))) goto fail;
            if (record_size >= 0x60u && record->enabled != 0u &&
                (!isfinite(read_le_float(bytes + offset + 0x4cu)) ||
                 !isfinite(read_le_float(bytes + offset + 0x5cu)) ||
                 read_le_float(bytes + offset + 0x5cu) < 0.0f)) goto fail;
            if (record_size >= 0x60u) {
                record->bounds_radius = read_le_float(bytes + offset + 0x5cu);
            }
        }
        record->parent = depth > 0 ? (int16_t)stack[depth - 1] : -1;
        next_depth = depth + 1 - (int)pop;
        if (next_depth < 0 || next_depth >= (int)PORT_ZW_MODEL_MAX_DEPTH) goto fail;
        stack[depth] = (int)count;
        {
            uint32_t first_batch = info->batch_count;
            if (!inspect_record_batches(bytes, size, count, info)) goto fail;
            if (record->enabled != 0u && info->batch_count == first_batch) goto fail;
        }
        count++;
        if (terminal != 0u) {
            info->record_count = count;
            if (!inspect_seam_section(bytes, size, info)) goto fail;
            return 1;
        }
        depth = next_depth;
        offset += record_size;
    }
fail:
    memset(out, 0, sizeof(*out));
    return 0;
}

int PortZwModel_ReadBatchVertices(const void *data, size_t size,
                                  const PortZwModelInfo *info, uint32_t batch_index,
                                  PortZwModelVertex *vertices, size_t capacity) {
    const unsigned char *bytes = (const unsigned char *)data;
    const PortZwModelBatch *batch;
    size_t i, field;
    if (bytes == NULL || info == NULL || vertices == NULL || batch_index >= info->batch_count ||
        size > UINT32_MAX) return 0;
    batch = &info->batches[batch_index];
    if (batch->vertex_count > capacity || batch->vertex_offset > size) return 0;
    if (batch->vertex_count > (size - batch->vertex_offset) / PORT_ZW_MODEL_VERTEX_STRIDE) return 0;
    for (i = 0; i < batch->vertex_count; ++i) {
        float values[PORT_ZW_MODEL_VERTEX_WORDS];
        for (field = 0; field < PORT_ZW_MODEL_VERTEX_WORDS; ++field) {
            values[field] = read_le_float(bytes + batch->vertex_offset +
                                          i * PORT_ZW_MODEL_VERTEX_STRIDE + field * 4u);
            if (!isfinite(values[field])) return 0;
        }
        memcpy(vertices[i].position, values, 3u * sizeof(float));
        vertices[i].weight = values[3];
        memcpy(vertices[i].normal, values + 4u, 3u * sizeof(float));
        memcpy(vertices[i].uv, values + 7u, 2u * sizeof(float));
        memcpy(vertices[i].reserved, values + 9u, 2u * sizeof(float));
    }
    return 1;
}

int PortZwModel_ExpandBatchTriangles(const PortZwModelInfo *info, uint32_t batch_index,
                                     const PortZwModelVertex *vertices, size_t vertex_count,
                                     uint32_t *indices, size_t capacity,
                                     size_t *out_index_count) {
    const PortZwModelBatch *batch;
    size_t needed, written = 0, i;
    if (out_index_count == NULL) return 0;
    *out_index_count = 0;
    if (info == NULL || indices == NULL || batch_index >= info->batch_count ||
        info->batch_count > PORT_ZW_MODEL_MAX_BATCHES) return 0;
    batch = &info->batches[batch_index];
    if (batch->vertex_count < 3u) return 1;
    if (vertices == NULL || vertex_count < batch->vertex_count ||
        (size_t)batch->vertex_count - 2u > ((size_t)-1) / 3u) return 0;
    needed = ((size_t)batch->vertex_count - 2u) * 3u;
    if (capacity < needed) return 0;
    for (i = 0; i + 2u < batch->vertex_count; ++i) {
        uint32_t a = (uint32_t)i;
        uint32_t b = (uint32_t)i + 1u;
        uint32_t c = (uint32_t)i + 2u;
        const float *pa = vertices[a].position;
        const float *pb = vertices[b].position;
        const float *pc = vertices[c].position;
        int ab = fabsf(pa[0] - pb[0]) < 0.002f && fabsf(pa[1] - pb[1]) < 0.002f &&
                 fabsf(pa[2] - pb[2]) < 0.002f;
        int bc = fabsf(pb[0] - pc[0]) < 0.002f && fabsf(pb[1] - pc[1]) < 0.002f &&
                 fabsf(pb[2] - pc[2]) < 0.002f;
        int ac = fabsf(pa[0] - pc[0]) < 0.002f && fabsf(pa[1] - pc[1]) < 0.002f &&
                 fabsf(pa[2] - pc[2]) < 0.002f;
        if (ab || bc || ac) continue;
        if ((i & 1u) != 0u) {
            uint32_t swap = a;
            a = b;
            b = swap;
        }
        indices[written++] = a;
        indices[written++] = b;
        indices[written++] = c;
    }
    *out_index_count = written;
    return 1;
}

static int texture_payload_valid(uint32_t offset_words, uint32_t payload_size,
                                   size_t file_size, size_t data_floor) {
    size_t offset;
    if (offset_words == 0u) return 1; /* native upload skips absent packets regardless of stored size */
    if (payload_size == 0u || offset_words > UINT32_MAX / 4u) return 0;
    offset = (size_t)offset_words * 4u;
    return offset >= data_floor && offset <= file_size &&
           (size_t)payload_size <= file_size - offset;
}

int PortZwTexture_Inspect(const void *data, size_t size, PortZwTextureInfo *out) {
    const unsigned char *bytes = (const unsigned char *)data;
    PortZwTextureInfo info;
    uint32_t count, offset_words, i;
    size_t entries_offset, table_size;
    if (out == NULL) return 0;
    memset(out, 0, sizeof(*out));
    memset(&info, 0, sizeof(info));
    if (bytes == NULL || size < 0x20u || size > UINT32_MAX) return 0;
    count = read_le32(bytes);
    offset_words = read_le32(bytes + 4u);
    if (count == 0u || count > PORT_ZW_TEXTURE_MAX_ENTRIES || offset_words > UINT32_MAX / 4u) return 0;
    entries_offset = (size_t)offset_words * 4u;
    table_size = (size_t)count * PORT_ZW_TEXTURE_ENTRY_SIZE;
    if (entries_offset < 0x20u || entries_offset > size || table_size > size - entries_offset) return 0;
    info.entry_count = count;
    info.entries_offset = (uint32_t)entries_offset;
    info.base_pixel_block = read_le32(bytes + 8u);
    info.base_palette_block = read_le32(bytes + 12u);
    for (i = 0; i < count; ++i) {
        const unsigned char *entry = bytes + entries_offset + (size_t)i * PORT_ZW_TEXTURE_ENTRY_SIZE;
        PortZwTextureEntry *dst = &info.entries[i];
        uint64_t tex0;
        dst->pixel_offset_words = read_le32(entry + 0x00u);
        dst->palette_offset_words = read_le32(entry + 0x04u);
        dst->pixel_size = read_le32(entry + 0x08u);
        dst->palette_size = read_le32(entry + 0x0cu);
        dst->pixel_block_step = read_le32(entry + 0x10u);
        dst->palette_block_step = read_le32(entry + 0x14u);
        dst->pixel_blit = read_le32(entry + 0x18u);
        dst->palette_blit = read_le32(entry + 0x1cu);
        dst->pixel_block_offset = read_le32(entry + 0x20u);
        dst->palette_block_offset = read_le32(entry + 0x24u);
        dst->unknown_28 = read_le32(entry + 0x28u);
        dst->unknown_2c = read_le32(entry + 0x2cu);
        tex0 = (uint64_t)read_le32(entry + 0x30u) | ((uint64_t)read_le32(entry + 0x34u) << 32);
        dst->tex0 = tex0;
        /* Native Res_RelocateOffsets turns these word offsets into pointers and the upload path
           passes the declared byte sizes to DMA; both ranges must stay inside the texture file. */
        if (!texture_payload_valid(dst->pixel_offset_words, dst->pixel_size,
                                   size, entries_offset + table_size) ||
            !texture_payload_valid(dst->palette_offset_words, dst->palette_size,
                                   size, entries_offset + table_size)) return 0;
    }
    *out = info;
    return 1;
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
    result.has_tail_clip = 0;
    if (result.tail_clip_size != 0u) {
        size_t tail_at;
        for (tail_at = cursor; tail_at < (size_t)entry.offset + entry.size; ++tail_at) {
            if (bytes[tail_at] != 0u) {
                result.has_tail_clip = 1;
                break;
            }
        }
        if (!result.has_tail_clip) result.tail_clip_size = 0u; /* zero alignment padding is not a clip */
    }
    result.has_warrior_metadata = 1;
    *out = result;
    return 1;
}


int PortZwPak_InspectTexturePart(const void *data, size_t size, PortZwTextureInfo *out) {
    PortZwPakInfo pak;
    PortPakEntryInfo texture;
    if (out == NULL) return 0;
    memset(out, 0, sizeof(*out));
    if (!PortZwPak_InspectModel(data, size, &pak) ||
        !PortPak_GetEntry(data, size, &pak.pak, PORT_ZW_MODEL_TEXTURE_PART, &texture) || texture.size == 0u) return 0;
    return PortZwTexture_Inspect((const unsigned char *)data + texture.offset, texture.size, out);
}
static int chain_node_valid(uint8_t node) {
    return node == 0xffu || node < PORT_ZW_MODEL_NODE_COUNT;
}

static int chain_float_slots_valid(const unsigned char *bytes, size_t offset,
                                      const uint8_t *nodes, size_t count) {
    size_t i;
    for (i = 0; i < count; ++i) {
        if (nodes[i] != 0xffu && nodes[i] >= 0x47u &&
            !isfinite(read_le_float(bytes + offset + i * 4u))) return 0;
    }
    return 1;
}

int PortZwChain_Inspect(const void *data, size_t size, PortZwChainInfo *out) {
    const unsigned char *bytes = (const unsigned char *)data;
    PortZwChainInfo info;
    uint32_t i;
    if (out == NULL) return 0;
    memset(out, 0, sizeof(*out));
    memset(&info, 0, sizeof(info));
    if (bytes == NULL || size < PORT_ZW_CHAIN_PARAM_SIZE) return 0;

    for (i = 0; i < PORT_ZW_CHAIN_A_SLOTS; ++i) {
        uint8_t node = bytes[i];
        if (!chain_node_valid(node)) return 0;
        info.node_a[i] = node;
        if (node != 0xffu && node >= 0x47u) info.active_a++;
    }
    for (i = 0; i < PORT_ZW_CHAIN_B_SLOTS; ++i) {
        uint8_t node = bytes[0x2f0u + i];
        if (!chain_node_valid(node)) return 0;
        info.node_b[i] = node;
        if (node != 0xffu && node >= 0x47u) info.active_b++;
    }

    if (!chain_float_slots_valid(bytes, 0x010u, info.node_a, PORT_ZW_CHAIN_A_SLOTS) ||
        !chain_float_slots_valid(bytes, 0x050u, info.node_a, PORT_ZW_CHAIN_A_SLOTS) ||
        !chain_float_slots_valid(bytes, 0x090u, info.node_a, PORT_ZW_CHAIN_A_SLOTS) ||
        !chain_float_slots_valid(bytes, 0x110u, info.node_a, PORT_ZW_CHAIN_A_SLOTS) ||
        !chain_float_slots_valid(bytes, 0x150u, info.node_a, PORT_ZW_CHAIN_A_SLOTS) ||
        !chain_float_slots_valid(bytes, 0x1d0u, info.node_a, PORT_ZW_CHAIN_A_SLOTS) ||
        !chain_float_slots_valid(bytes, 0x210u, info.node_a, PORT_ZW_CHAIN_A_SLOTS) ||
        !chain_float_slots_valid(bytes, 0x260u, info.node_a, PORT_ZW_CHAIN_A_SLOTS) ||
        !chain_float_slots_valid(bytes, 0x2a0u, info.node_a, PORT_ZW_CHAIN_A_SLOTS) ||
        !chain_float_slots_valid(bytes, 0x300u, info.node_b, PORT_ZW_CHAIN_B_SLOTS) ||
        !chain_float_slots_valid(bytes, 0x320u, info.node_b, PORT_ZW_CHAIN_B_SLOTS)) return 0;

    *out = info;
    return 1;
}

int PortZwPak_InspectChainPart(const void *data, size_t size, PortZwChainInfo *out) {
    PortZwPakInfo pak;
    PortPakEntryInfo chain;
    if (out == NULL) return 0;
    memset(out, 0, sizeof(*out));
    if (!PortZwPak_InspectModel(data, size, &pak) ||
        !PortPak_GetEntry(data, size, &pak.pak, PORT_ZW_MODEL_CHAIN_PART, &chain) ||
        chain.size == 0u) return 0;
    return PortZwChain_Inspect((const unsigned char *)data + chain.offset, chain.size, out);
}


static void chain_copy_a_slot(unsigned char *dst, uint32_t dst_slot,
                              const unsigned char *src, uint32_t src_slot,
                              uint8_t output_node) {
    static const uint16_t float_offsets[] = {
        0x010u, 0x050u, 0x090u, 0x110u, 0x150u,
        0x1d0u, 0x210u, 0x260u, 0x2a0u
    };
    static const uint16_t short_offsets[] = {0x0e0u, 0x1a0u};
    static const uint16_t byte_offsets[] = {0x0d0u, 0x100u, 0x190u, 0x1c0u, 0x250u, 0x2e0u};
    size_t i;
    dst[dst_slot] = output_node;
    for (i = 0; i < sizeof(float_offsets) / sizeof(float_offsets[0]); ++i)
        memcpy(dst + float_offsets[i] + dst_slot * 4u, src + float_offsets[i] + src_slot * 4u, 4u);
    for (i = 0; i < sizeof(short_offsets) / sizeof(short_offsets[0]); ++i)
        memcpy(dst + short_offsets[i] + dst_slot * 2u, src + short_offsets[i] + src_slot * 2u, 2u);
    for (i = 0; i < sizeof(byte_offsets) / sizeof(byte_offsets[0]); ++i)
        dst[byte_offsets[i] + dst_slot] = src[byte_offsets[i] + src_slot];
}

static void chain_copy_b_slot(unsigned char *dst, uint32_t dst_slot,
                              const unsigned char *src, uint32_t src_slot,
                              uint8_t output_node) {
    dst[0x2f0u + dst_slot] = output_node;
    dst[0x2f8u + dst_slot] = src[0x2f8u + src_slot];
    memcpy(dst + 0x300u + dst_slot * 4u, src + 0x300u + src_slot * 4u, 4u);
    memcpy(dst + 0x320u + dst_slot * 4u, src + 0x320u + src_slot * 4u, 4u);
    dst[0x340u + dst_slot] = src[0x340u + src_slot];
    dst[0x348u + dst_slot] = src[0x348u + src_slot];
}

int PortZwChain_BuildComposed(const void *body_bytes, size_t body_size,
                              const PortZwChainSource *sources, uint32_t source_count,
                              uint32_t body_origin,
                              const PortZwChainBinding *bindings, size_t binding_count,
                              void **out_bytes, size_t *out_size) {
    const unsigned char *body = (const unsigned char *)body_bytes;
    unsigned char *result = NULL;
    PortZwChainInfo body_info;
    size_t i, j;
    if (out_bytes == NULL || out_size == NULL) return 0;
    *out_bytes = NULL;
    *out_size = 0u;
    if (body == NULL || body_size < PORT_ZW_CHAIN_PARAM_SIZE ||
        sources == NULL || source_count == 0u || source_count > PORT_ZW_TEXTURE_MAX_ORIGINS ||
        body_origin >= source_count || bindings == NULL || binding_count > PORT_ZW_MODEL_NODE_COUNT ||
        !PortZwChain_Inspect(body, body_size, &body_info)) return 0;
    for (i = 0; i < binding_count; ++i) {
        PortZwChainInfo source_info;
        const PortZwChainBinding *binding = &bindings[i];
        int source_node_found = 0;
        uint32_t source_slot;
        if (binding->output_node < 0x47u || binding->output_node >= PORT_ZW_MODEL_NODE_COUNT ||
            binding->source_node < 0x47u || binding->source_node >= PORT_ZW_MODEL_NODE_COUNT ||
            binding->source_origin < 0 || (uint32_t)binding->source_origin >= source_count ||
            sources[(uint32_t)binding->source_origin].bytes == NULL ||
            !PortZwChain_Inspect(sources[(uint32_t)binding->source_origin].bytes,
                                 sources[(uint32_t)binding->source_origin].size, &source_info)) return 0;
        for (source_slot = 0; source_slot < PORT_ZW_CHAIN_A_SLOTS; ++source_slot)
            if (source_info.node_a[source_slot] == binding->source_node) source_node_found = 1;
        for (source_slot = 0; source_slot < PORT_ZW_CHAIN_B_SLOTS; ++source_slot)
            if (source_info.node_b[source_slot] == binding->source_node) source_node_found = 1;
        if (!source_node_found) return 0;
        for (j = 0; j < i; ++j)
            if (bindings[j].output_node == binding->output_node) return 0;
        if ((uint32_t)binding->source_origin == body_origin &&
            binding->source_node != binding->output_node) return 0;
    }
    result = (unsigned char *)malloc(body_size);
    if (result == NULL) return 0;
    memcpy(result, body, body_size);

    /* Keep a body slot only when that exact body chain survives in the output plan.
       All replaced or removed body chains release their old slot before donor insertion. */
    for (i = 0; i < PORT_ZW_CHAIN_A_SLOTS; ++i) {
        uint8_t node = result[i];
        int keep = 0;
        if (node < 0x47u || node >= PORT_ZW_MODEL_NODE_COUNT) continue;
        for (j = 0; j < binding_count; ++j) {
            if (bindings[j].output_node == node &&
                (uint32_t)bindings[j].source_origin == body_origin &&
                bindings[j].source_node == node) { keep = 1; break; }
        }
        if (!keep) result[i] = 0u;
    }
    for (i = 0; i < PORT_ZW_CHAIN_B_SLOTS; ++i) {
        uint8_t node = result[0x2f0u + i];
        int keep = 0;
        if (node < 0x47u || node >= PORT_ZW_MODEL_NODE_COUNT) continue;
        for (j = 0; j < binding_count; ++j) {
            if (bindings[j].output_node == node &&
                (uint32_t)bindings[j].source_origin == body_origin &&
                bindings[j].source_node == node) { keep = 1; break; }
        }
        if (!keep) result[0x2f0u + i] = 0u;
    }

    for (i = 0; i < binding_count; ++i) {
        const PortZwChainBinding *binding = &bindings[i];
        const unsigned char *source;
        PortZwChainInfo source_info;
        uint32_t slot;
        if ((uint32_t)binding->source_origin == body_origin &&
            binding->source_node == binding->output_node) continue;
        source = (const unsigned char *)sources[(uint32_t)binding->source_origin].bytes;
        if (!PortZwChain_Inspect(source, sources[(uint32_t)binding->source_origin].size, &source_info)) {
            free(result); return 0;
        }
        for (slot = 0; slot < PORT_ZW_CHAIN_A_SLOTS &&
             source_info.node_a[slot] != binding->source_node; ++slot) {}
        if (slot < PORT_ZW_CHAIN_A_SLOTS) {
            uint32_t target;
            for (target = 0; target < PORT_ZW_CHAIN_A_SLOTS && result[target] >= 0x47u; ++target) {}
            if (target >= PORT_ZW_CHAIN_A_SLOTS) {
                free(result);
                return 0;
            }
            chain_copy_a_slot(result, target, source, slot, binding->output_node);
            continue;
        }
        for (slot = 0; slot < PORT_ZW_CHAIN_B_SLOTS &&
             source_info.node_b[slot] != binding->source_node; ++slot) {}
        if (slot < PORT_ZW_CHAIN_B_SLOTS) {
            uint32_t target;
            for (target = 0; target < PORT_ZW_CHAIN_B_SLOTS &&
                 result[0x2f0u + target] >= 0x47u; ++target) {}
            if (target >= PORT_ZW_CHAIN_B_SLOTS) {
                free(result);
                return 0;
            }
            chain_copy_b_slot(result, target, source, slot, binding->output_node);
            continue;
        }
        /* A planned chain node must have real motion data in its declared source. */
        free(result);
        return 0;
    }
    {
        PortZwChainInfo final_info;
        if (!PortZwChain_Inspect(result, body_size, &final_info)) {
            free(result); return 0;
        }
    }
    *out_bytes = result;
    *out_size = body_size;
    return 1;
}

static int inspect_companion_file(const void *data, size_t size,
                                   uint32_t min_parts, uint32_t max_parts,
                                   size_t max_size, PortPakInfo *out) {
    PortPakInfo info;
    PortPakEntryInfo entry;
    uint32_t i;
    if (out == NULL) return 0;
    memset(out, 0, sizeof(*out));
    if (data == NULL || size == 0u || size > max_size ||
        !PortPak_InspectMemory(data, size, &info) ||
        info.entry_count < min_parts || info.entry_count > max_parts) return 0;
    for (i = 0; i < info.entry_count; ++i) {
        if (!PortPak_GetEntry(data, size, &info, i, &entry) ||
            (entry.offset & (PORT_ZW_MODEL_PART_ALIGNMENT - 1u)) != 0u) return 0;
    }
    *out = info;
    return 1;
}

int PortZwPak_InspectAnimationFile(const void *data, size_t size, PortPakInfo *out) {
    return inspect_companion_file(data, size, PORT_ZW_ANIM_MIN_PART_COUNT,
                                  UINT32_MAX, PORT_ZW_ANIM_MAX_FILE_SIZE, out);
}

int PortZwPak_InspectEffectsFile(const void *data, size_t size, PortPakInfo *out) {
    return inspect_companion_file(data, size, PORT_ZW_EFFECT_MIN_PART_COUNT,
                                  PORT_ZW_EFFECT_MAX_PART_COUNT, PORT_ZW_EFFECT_MAX_FILE_SIZE, out);
}

typedef struct PortZwAnimRange {
    size_t start;
    size_t end;
} PortZwAnimRange;

static int ranges_overlap(size_t a_start, size_t a_end, size_t b_start, size_t b_end) {
    return a_start < b_end && b_start < a_end;
}

/* Bpe_Decode's source format stores packSize including the eight-byte header. */
static int bpe_decode_safe(const void *packed, size_t packed_size,
                           void *decoded, size_t decoded_capacity, size_t *decoded_size) {
    const unsigned char *src = (const unsigned char *)packed;
    const unsigned char *in, *end;
    unsigned char *dst = (unsigned char *)decoded;
    size_t out_pos = 0u;
    uint32_t raw_size, pack_size;

    if (decoded_size != NULL) *decoded_size = 0u;
    if (src == NULL || dst == NULL || decoded_size == NULL || packed_size < 8u) return 0;
    raw_size = read_le32(src);
    pack_size = read_le32(src + 4u);
    if (raw_size == 0u || raw_size > PORT_ZW_ANIM_RAW_MAX_SIZE ||
        raw_size > decoded_capacity || pack_size < 8u || pack_size > packed_size) return 0;

    in = src + 8u;
    end = src + pack_size;
    while (in < end) {
        unsigned char left[256], right[256], stack[256];
        uint32_t c = 0u, i, stack_size = 0u, block_size, remaining;
        unsigned char count, hi;

        if (in >= end) return 0;
        count = *in++;
        for (i = 0; i < 256u; ++i) {
            left[i] = (unsigned char)i;
            right[i] = (unsigned char)i;
        }
        for (;;) {
            if (count > 127u) {
                c += (uint32_t)count - 127u;
                count = 0u;
            }
            if (c > 256u) return 0;
            if (c == 256u) break;
            if ((uint32_t)count + 1u > 256u - c) return 0;
            for (i = 0; i <= (uint32_t)count; ++i, ++c) {
                if (in >= end) return 0;
                left[c] = *in++;
                if (c != left[c]) {
                    if (in >= end) return 0;
                    right[c] = *in++;
                }
            }
            if (c == 256u) break;
            if (in >= end) return 0;
            count = *in++;
        }
        if ((size_t)(end - in) < 2u) return 0;
        hi = *in++;
        block_size = (uint32_t)*in++ + ((uint32_t)hi << 8);
        /* Bpe_Decode stores the block byte count in a signed 16-bit variable. */
        if (block_size > INT16_MAX || block_size > (uint32_t)(end - in)) return 0;
        remaining = block_size;
        for (;;) {
            unsigned char code;
            if (stack_size != 0u) {
                code = stack[--stack_size];
            } else {
                if (remaining == 0u) break;
                code = *in++;
                --remaining;
            }
            if (code == left[code]) {
                if (out_pos >= raw_size) return 0;
                dst[out_pos++] = code;
            } else {
                if (stack_size > 254u) return 0;
                stack[stack_size++] = right[code];
                stack[stack_size++] = left[code];
            }
        }
    }
    if (in != end || out_pos != raw_size) return 0;
    *decoded_size = out_pos;
    return 1;
}

int PortZwAnim_Inspect(const void *data, size_t size, PortZwAnimInfo *out) {
    const unsigned char *bytes = (const unsigned char *)data;
    PortZwAnimRange track_ranges[PORT_ZW_ANIM_TRACK_COUNT];
    PortZwAnimRange shape_ranges[255];
    uint32_t track_range_count = 0u, shape_range_count = 0u;
    uint32_t event_count, length, event_end, i, begins = 0u, ends = 0u, prev_event_frame = 0u;
    PortZwAnimInfo info;

    if (out == NULL) return 0;
    memset(out, 0, sizeof(*out));
    memset(&info, 0, sizeof(info));
    if (bytes == NULL || size < PORT_ZW_ANIM_HEADER_SIZE ||
        size > PORT_ZW_ANIM_RAW_MAX_SIZE) return 0;

    event_count = bytes[1];
    length = read_le16(bytes + 2u);
    event_end = PORT_ZW_ANIM_HEADER_SIZE + event_count * PORT_ZW_ANIM_EVENT_SIZE;
    if (event_end > size) return 0;

    for (i = 0; i < PORT_ZW_ANIM_TRACK_COUNT; ++i) {
        uint32_t offset_units = read_le16(bytes + 6u + i * 2u);
        uint32_t offset, flags, count, rotation_only;
        uint64_t key_bytes, times_bytes, track_bytes, track_end;
        uint32_t j, previous_frame = 0u;

        if (offset_units == 0u) continue;
        offset = offset_units * 4u;
        if (offset < event_end || offset > size || size - offset < 4u) return 0;
        flags = read_le16(bytes + offset);
        count = read_le16(bytes + offset + 2u);
        if (count == 0u) return 0;
        rotation_only = flags & 1u;
        key_bytes = (uint64_t)count * (rotation_only ? 8u : 0x18u);
        times_bytes = count > 1u ? (uint64_t)count * 2u : 0u;
        track_bytes = 4u + key_bytes + times_bytes;
        track_end = (uint64_t)offset + track_bytes;
        if (track_end > size) return 0;

        for (j = 0; j < track_range_count; ++j) {
            if (offset == track_ranges[j].start && track_end == track_ranges[j].end) break;
            if (ranges_overlap(offset, (size_t)track_end,
                               track_ranges[j].start, track_ranges[j].end)) return 0;
        }
        if (j == track_range_count) {
            track_ranges[track_range_count].start = offset;
            track_ranges[track_range_count].end = (size_t)track_end;
            ++track_range_count;
        }

        if (!rotation_only) {
            for (j = 0; j < count; ++j) {
                const unsigned char *key = bytes + offset + 4u + (size_t)j * 0x18u;
                uint32_t frame = read_le32(key + 0x0cu);
                if (!isfinite(read_le_float(key)) ||
                    !isfinite(read_le_float(key + 4u)) ||
                    !isfinite(read_le_float(key + 8u))) return 0;
                if (count > 1u && (frame > length || (j != 0u && frame <= previous_frame))) return 0;
                previous_frame = frame;
            }
        }
        if (count > 1u) {
            size_t times_offset = offset + 4u + (size_t)key_bytes;
            previous_frame = 0u;
            for (j = 0; j < count; ++j) {
                uint32_t frame = read_le16(bytes + times_offset + (size_t)j * 2u);
                if (frame > length || (j != 0u && frame <= previous_frame)) return 0;
                previous_frame = frame;
            }
        }
        info.track_count++;
        if (count > info.max_track_keys) info.max_track_keys = (uint16_t)count;
    }

    prev_event_frame = 0u;
    for (i = 0; i < event_count; ++i) {
        const unsigned char *event = bytes + PORT_ZW_ANIM_HEADER_SIZE +
            (size_t)i * PORT_ZW_ANIM_EVENT_SIZE;
        uint64_t attr = read_le64(event);
        uint32_t frame = read_le16(event + 8u);
        if (frame > length || (i != 0u && frame < prev_event_frame)) return 0;
        prev_event_frame = frame;
        if ((attr & 1u) != 0u) {
            uint32_t shape_offset = (uint32_t)read_le16(event + 0x0au) * 4u;
            uint32_t k;
            if (shape_offset < event_end || shape_offset > size ||
                size - shape_offset < PORT_ZW_ANIM_SHAPE_SIZE) return 0;
            for (k = 0; k < 7u; ++k) {
                float value = read_le_float(bytes + shape_offset + k * 4u);
                if (!isfinite(value) || (k >= 4u && value < 0.0f)) return 0;
            }
            for (k = 0; k < track_range_count; ++k) {
                if (ranges_overlap(shape_offset, shape_offset + PORT_ZW_ANIM_SHAPE_SIZE,
                                   track_ranges[k].start, track_ranges[k].end)) return 0;
            }
            for (k = 0; k < shape_range_count; ++k) {
                if (shape_offset == shape_ranges[k].start) break;
                if (ranges_overlap(shape_offset, shape_offset + PORT_ZW_ANIM_SHAPE_SIZE,
                                   shape_ranges[k].start, shape_ranges[k].end)) return 0;
            }
            if (k == shape_range_count) {
                shape_ranges[shape_range_count].start = shape_offset;
                shape_ranges[shape_range_count].end = shape_offset + PORT_ZW_ANIM_SHAPE_SIZE;
                ++shape_range_count;
            }
            ++begins;
        }
        if ((attr & 2u) != 0u) {
            ++ends;
            if (ends > begins) return 0;
        }
    }

    info.raw_size = (uint32_t)size;
    info.length = (uint16_t)length;
    info.event_count = (uint8_t)event_count;
    *out = info;
    return 1;
}


int PortZwAnim_BuildComposedPak(const void *base_bytes, size_t base_size,
                                const PortZwAnimDonorRange *ranges, size_t range_count,
                                void *scratch, size_t scratch_size,
                                void **out_bytes, size_t *out_size,
                                PortZwAnimPakInfo *out_info) {
    const unsigned char *base = (const unsigned char *)base_bytes;
    PortPakInfo base_info;
    PortPakEntryInfo entry;
    PortZwAnimPakInfo validated;
    const unsigned char **parts = NULL;
    uint32_t *sizes = NULL;
    unsigned char *built = NULL;
    uint64_t header_size, total_size, cursor;
    uint32_t i;
    size_t r;
    int ok = 0;

    if (out_bytes == NULL || out_size == NULL || out_info == NULL) return 0;
    *out_bytes = NULL;
    *out_size = 0u;
    memset(out_info, 0, sizeof(*out_info));
    memset(&base_info, 0, sizeof(base_info));
    memset(&validated, 0, sizeof(validated));
    if (base == NULL || scratch == NULL || scratch_size < PORT_ZW_ANIM_RAW_MAX_SIZE ||
        (range_count != 0u && ranges == NULL) ||
        !PortZwPak_InspectAnimationFile(base_bytes, base_size, &base_info) ||
        base_info.entry_count < PORT_ZW_ANIM_MIN_PART_COUNT ||
        (range_count != 0u && range_count > 64u)) return 0;

    parts = (const unsigned char **)calloc(base_info.entry_count, sizeof(*parts));
    sizes = (uint32_t *)calloc(base_info.entry_count, sizeof(*sizes));
    if (parts == NULL || sizes == NULL) goto done;
    for (i = 0; i < base_info.entry_count; ++i) {
        if (!PortPak_GetEntry(base_bytes, base_size, &base_info, i, &entry)) goto done;
        parts[i] = base + entry.offset;
        sizes[i] = entry.size;
    }

    for (r = 0; r < range_count; ++r) {
        PortPakInfo donor_info;
        const unsigned char *donor = (const unsigned char *)ranges[r].pak_bytes;
        uint32_t source_end = (uint32_t)ranges[r].source_first_part + ranges[r].part_count;
        uint32_t destination_end = (uint32_t)ranges[r].destination_first_part + ranges[r].part_count;
        uint32_t j;
        if (donor == NULL || ranges[r].part_count == 0u ||
            source_end > base_info.entry_count || destination_end > base_info.entry_count ||
            !PortZwPak_InspectAnimationFile(donor, ranges[r].pak_size, &donor_info) ||
            donor_info.entry_count != base_info.entry_count) goto done;
        for (j = 0; j < ranges[r].part_count; ++j) {
            uint32_t source_index = (uint32_t)ranges[r].source_first_part + j;
            uint32_t destination_index = (uint32_t)ranges[r].destination_first_part + j;
            if (!PortPak_GetEntry(donor, ranges[r].pak_size, &donor_info, source_index, &entry)) goto done;
            parts[destination_index] = donor + entry.offset;
            sizes[destination_index] = entry.size;
        }
    }

    header_size = (4u + ((uint64_t)base_info.entry_count + 1u) * 4u + 0x3fu) & ~UINT64_C(0x3f);
    total_size = header_size;
    for (i = 0; i < base_info.entry_count; ++i) {
        total_size += ((uint64_t)sizes[i] + 0x3fu) & ~UINT64_C(0x3f);
        if (total_size > PORT_ZW_ANIM_MAX_FILE_SIZE || total_size > SIZE_MAX ||
            total_size > UINT32_MAX) goto done;
    }
    built = (unsigned char *)calloc(1u, (size_t)total_size);
    if (built == NULL) goto done;
    write_le32(built, base_info.entry_count);
    cursor = header_size;
    for (i = 0; i <= base_info.entry_count; ++i) {
        write_le32(built + 4u + (size_t)i * 4u, (uint32_t)cursor);
        if (i < base_info.entry_count) {
            if (sizes[i] != 0u) memcpy(built + (size_t)cursor, parts[i], sizes[i]);
            cursor += ((uint64_t)sizes[i] + 0x3fu) & ~UINT64_C(0x3f);
        }
    }
    if (cursor != total_size ||
        !PortZwPak_ValidateAnimationPayloads(built, (size_t)total_size,
                                             scratch, scratch_size, &validated)) goto done;
    *out_bytes = built;
    *out_size = (size_t)total_size;
    *out_info = validated;
    built = NULL;
    ok = 1;

done:
    free(built);
    free(parts);
    free(sizes);
    return ok;
}


int PortZwPak_ValidateAnimationPayloads(const void *data, size_t size,
                                        void *scratch, size_t scratch_size,
                                        PortZwAnimPakInfo *out) {
    PortPakInfo pak;
    PortPakEntryInfo entry;
    PortZwAnimPakInfo info;
    uint32_t i;
    if (out == NULL) return 0;
    memset(out, 0, sizeof(*out));
    memset(&info, 0, sizeof(info));
    if (scratch == NULL || scratch_size < PORT_ZW_ANIM_RAW_MAX_SIZE ||
        !PortZwPak_InspectAnimationFile(data, size, &pak)) return 0;
    for (i = 0; i < pak.entry_count; ++i) {
        PortZwAnimInfo anim;
        size_t raw_size;
        if (!PortPak_GetEntry(data, size, &pak, i, &entry)) return 0;
        if (entry.size == 0u) continue;
        if (!bpe_decode_safe((const unsigned char *)data + entry.offset, entry.size, scratch, scratch_size, &raw_size) ||
            !PortZwAnim_Inspect(scratch, raw_size, &anim)) return 0;
        ++info.decoded_entries;
        info.total_tracks += anim.track_count;
        info.total_events += anim.event_count;
        if (raw_size > info.max_raw_size) info.max_raw_size = (uint32_t)raw_size;
    }
    *out = info;
    return 1;
}


static int model_has_node(const PortZwModelInfo *model, uint8_t node) {
    uint32_t i;
    for (i = 0; i < model->record_count; ++i) {
        if (model->records[i].node == node) return 1;
    }
    return 0;
}

int PortZwPak_ValidateNativeModel(const void *data, size_t size,
                                  PortZwModelInfo *model, PortZwTextureInfo *textures,
                                  PortZwChainInfo *chains) {
    uint32_t i;
    if (model == NULL || textures == NULL || chains == NULL) return 0;
    memset(model, 0, sizeof(*model));
    memset(textures, 0, sizeof(*textures));
    memset(chains, 0, sizeof(*chains));
    if (!PortZwPak_InspectMeshPart(data, size, model) ||
        !PortZwPak_InspectTexturePart(data, size, textures) ||
        !PortZwPak_InspectChainPart(data, size, chains) ||
        !PortZwPak_ValidateNativeTextureBinding(data, size)) return 0;

    /* The native pose walk starts at the first skeleton record and later resolves node 0 unconditionally. */
    if (model->record_count == 0u ||
        model->records[0].node != PORT_ZW_MODEL_ROOT_NODE) return 0;

    /* Native BObjChainB_Build uses a 32-entry hierarchy stack and writes the root at
       index 1, so the largest safe zero-based record depth is 30. It also creates one
       chain link for every bounds record matching an active chain slot, so configured
       chain node IDs must occur only once in the record list. Ordinary mesh records
       may share a node ID; BtlObjMdl_AllocParts keeps the first part for node lookup. */
    for (i = 0; i < model->record_count; ++i) {
        uint32_t j, k;
        uint16_t node = model->records[i].node;
        if (model->records[i].depth > PORT_ZW_MODEL_NATIVE_MAX_RECORD_DEPTH) return 0;
        for (j = 0; j < i; ++j) {
            if (model->records[j].node != node) continue;
            for (k = 0; k < PORT_ZW_CHAIN_A_SLOTS; ++k) {
                if (chains->node_a[k] == node && node >= 0x47u) return 0;
            }
            for (k = 0; k < PORT_ZW_CHAIN_B_SLOTS; ++k) {
                if (chains->node_b[k] == node && node >= 0x47u) return 0;
            }
        }
    }
    for (i = 0; i < model->batch_count; ++i) {
        const PortZwModelBatch *batch = &model->batches[i];
        uint32_t resolved;
        if (batch->texture_key != 0u &&
            !PortZwTexture_FindPicture(textures, batch->texture_key, &resolved)) return 0;
        if (batch->shading_ramp_key != 0u &&
            !PortZwTexture_FindRamp(textures, batch->shading_ramp_key, &resolved)) return 0;
    }
    if (model->seams.offset != 0u) {
        uint32_t resolved;
        uint32_t base_key = (uint32_t)(model->seams.base_tex0 & 0x3fffu) |
            ((uint32_t)((model->seams.base_tex0 >> 37) & 0x3fffu) << 16);
        uint32_t shade_key = (uint32_t)((model->seams.shade_tex0 >> 37) & 0x3fffu);
        if (base_key != 0u && !PortZwTexture_FindPicture(textures, base_key, &resolved)) return 0;
        if (shade_key != 0u && !PortZwTexture_FindRamp(textures, shade_key, &resolved)) return 0;
    }
    for (i = 0; i < PORT_ZW_CHAIN_A_SLOTS; ++i) {
        if (chains->node_a[i] != 0xffu && chains->node_a[i] >= 0x47u &&
            !model_has_node(model, chains->node_a[i])) return 0;
    }
    for (i = 0; i < PORT_ZW_CHAIN_B_SLOTS; ++i) {
        uint32_t j;
        if (chains->node_b[i] != 0xffu && chains->node_b[i] >= 0x47u &&
            !model_has_node(model, chains->node_b[i])) return 0;
        if (chains->node_b[i] != 0xffu && chains->node_b[i] >= 0x47u) {
            for (j = 0; j < PORT_ZW_CHAIN_A_SLOTS; ++j) {
                if (chains->node_a[j] == chains->node_b[i]) return 0;
            }
            for (j = 0; j < i; ++j) {
                if (chains->node_b[j] == chains->node_b[i]) return 0;
            }
        }
    }
    for (i = 0; i < PORT_ZW_CHAIN_A_SLOTS; ++i) {
        uint32_t j;
        if (chains->node_a[i] < 0x47u || chains->node_a[i] == 0xffu) continue;
        for (j = 0; j < i; ++j) {
            if (chains->node_a[j] == chains->node_a[i]) return 0;
        }
    }
    return 1;
}

int PortZwPak_ValidateNativeTextureBinding(const void *data, size_t size) {
    const unsigned char *bytes = (const unsigned char *)data;
    PortZwPakInfo pak;
    PortPakEntryInfo model, texture;
    PortZwTextureInfo tex;
    const unsigned char *model_bytes;
    uint32_t first, count, skip, i;

    if (bytes == NULL || !PortZwPak_InspectModel(data, size, &pak) ||
        !PortPak_GetEntry(data, size, &pak.pak, PORT_ZW_MODEL_MESH_PART, &model) ||
        !PortPak_GetEntry(data, size, &pak.pak, PORT_ZW_MODEL_TEXTURE_PART, &texture) ||
        model.size < 0x70u || texture.size == 0u) return 0;

    model_bytes = bytes + model.offset;
    /* BtlObjMdl_BindFiles must perform the first-bind TEX0 rebasing. A model file
       already marked bound contains runtime VRAM addresses and skips that pass. */
    if ((read_le32(model_bytes + 0x0cu) & 0x80000000u) != 0u) return 0;
    if (!PortZwTexture_Inspect(bytes + texture.offset, texture.size, &tex)) return 0;
    first = model_bytes[0x4eu];
    count = model_bytes[0x4fu];
    skip = model_bytes[0x54u]; /* zero means no texture is exempt from CLUT alpha patching */
    if (count == 0u) return 1;
    if (first > tex.entry_count || count > tex.entry_count - first) return 0;

    for (i = first; i < first + count; ++i) {
        const PortZwTextureEntry *entry = &tex.entries[i];
        uint32_t slot = entry->unknown_2c & 0xffu;
        if (slot >= 16u) return 0;
        if (skip == 0u || skip != i) {
            /* BtlObjMdl_InitAlphaSlots writes the 16 CLUT alpha bytes at clut + 0x60..0x9F. */
            if (entry->palette_offset_words == 0u || entry->palette_size < 0xa0u) return 0;
        }
    }
    return 1;
}

int PortZwPak_InspectMeshPart(const void *data, size_t size, PortZwModelInfo *out) {
    PortZwPakInfo pak;
    PortPakEntryInfo mesh;
    if (out == NULL) return 0;
    memset(out, 0, sizeof(*out));
    if (!PortZwPak_InspectModel(data, size, &pak) ||
        !PortPak_GetEntry(data, size, &pak.pak, PORT_ZW_MODEL_MESH_PART, &mesh) ||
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

/* Reconstruct the donor split used by the original Z Warriors model builder.
   Geometry, textures, and the chain table remain from BODY; character parameter
   parts come from MOVES; lip/voice model parts come from VOICE. STYLE replaces
   only the style/stat block in part 17, while BODY retains height and radius. */
int PortZwPak_BuildWarriorBaseModel(const void *body_pak, size_t body_size,
                                    const void *moves_pak, size_t moves_size,
                                    const void *voice_pak, size_t voice_size,
                                    const void *style_pak, size_t style_size,
                                    void **out_pak, size_t *out_size) {
    const unsigned char *sources[4];
    size_t source_sizes[4];
    PortZwPakInfo infos[4];
    PortZwModelInfo validated_model;
    PortZwTextureInfo validated_textures;
    PortZwChainInfo validated_chains;
    PortZwModelPart parts[PORT_ZW_MODEL_PART_COUNT];
    PortPakEntryInfo body17, style17;
    unsigned char *part17_copy = NULL;
    void *built = NULL;
    size_t built_size = 0u;
    uint32_t i;
    if (out_pak == NULL || out_size == NULL) return 0;
    *out_pak = NULL;
    *out_size = 0u;
    sources[0] = (const unsigned char *)body_pak;
    sources[1] = (const unsigned char *)moves_pak;
    sources[2] = (const unsigned char *)voice_pak;
    sources[3] = (const unsigned char *)style_pak;
    source_sizes[0] = body_size;
    source_sizes[1] = moves_size;
    source_sizes[2] = voice_size;
    source_sizes[3] = style_size;
    for (i = 0u; i < 4u; ++i) {
        if (sources[i] == NULL || source_sizes[i] == 0u ||
            !PortZwPak_InspectModel(sources[i], source_sizes[i], &infos[i])) return 0;
    }

    memset(parts, 0, sizeof(parts));
    for (i = 0u; i < PORT_ZW_MODEL_PART_COUNT; ++i) {
        uint32_t source_index = i >= 52u ? 2u :
            (i >= 17u && i <= 51u && i != 22u) ? 1u : 0u;
        PortPakEntryInfo entry;
        if (!PortPak_GetEntry(sources[source_index], source_sizes[source_index],
                              &infos[source_index].pak, i, &entry)) goto fail;
        parts[i].bytes = sources[source_index] + entry.offset;
        parts[i].size = entry.size;
    }

    /* Part 17 starts from MOVES. Keep BODY dimensions and overlay STYLE's
       parameter range only when each donor contains the complete range. */
    if (parts[17].size >= 0xc6u &&
        PortPak_GetEntry(sources[0], source_sizes[0], &infos[0].pak, 17u, &body17)) {
        part17_copy = (unsigned char *)malloc(parts[17].size);
        if (part17_copy == NULL) goto fail;
        memcpy(part17_copy, parts[17].bytes, parts[17].size);
        if (body17.size >= 0x0cu)
            memcpy(part17_copy + 4u, sources[0] + body17.offset + 4u, 8u);
        if (PortPak_GetEntry(sources[3], source_sizes[3], &infos[3].pak, 17u, &style17) &&
            style17.size >= 0xc6u)
            memcpy(part17_copy + 0x28u, sources[3] + style17.offset + 0x28u, 0x30u);
        parts[17].bytes = part17_copy;
    }

    if (!PortZwPak_BuildModel(parts, &built, &built_size) ||
        !PortZwPak_InspectModel(built, built_size, &infos[0]) ||
        !PortZwPak_ValidateNativeModel(built, built_size, &validated_model,
                                       &validated_textures, &validated_chains)) goto fail;
    free(part17_copy);
    *out_pak = built;
    *out_size = built_size;
    return 1;

fail:
    free(part17_copy);
    free(built);
    return 0;
}


/* Rebuild a native model PAK around a composed mesh and its matching packed
   texture table. All unrelated base-model parts remain byte-for-byte sourced
   from the base PAK; the completed container is accepted only if native
   mesh/texture/chain bindings validate together. */
int PortZwPak_BuildComposedModel(const void *base_pak, size_t base_size,
                                 const void *mesh_bytes, size_t mesh_size,
                                 const void *texture_bytes, size_t texture_size,
                                 void **out_bytes, size_t *out_size) {
    const unsigned char *base = (const unsigned char *)base_pak;
    PortZwModelPart parts[PORT_ZW_MODEL_PART_COUNT];
    PortZwPakInfo base_info;
    PortZwModelInfo mesh_info, validated_model;
    PortZwTextureInfo texture_info, validated_textures;
    PortZwChainInfo validated_chains;
    void *built = NULL;
    size_t built_size = 0u;
    uint32_t i;

    if (out_bytes == NULL || out_size == NULL) return 0;
    *out_bytes = NULL;
    *out_size = 0u;
    if (base == NULL || mesh_bytes == NULL || mesh_size == 0u ||
        mesh_size > UINT32_MAX || texture_bytes == NULL || texture_size == 0u ||
        texture_size > UINT32_MAX ||
        !PortZwPak_InspectModel(base_pak, base_size, &base_info) ||
        !PortZwModel_InspectMesh(mesh_bytes, mesh_size, &mesh_info) ||
        !PortZwTexture_Inspect(texture_bytes, texture_size, &texture_info)) return 0;

    memset(parts, 0, sizeof(parts));
    for (i = 0u; i < PORT_ZW_MODEL_PART_COUNT; ++i) {
        PortPakEntryInfo entry;
        if (!PortPak_GetEntry(base_pak, base_size, &base_info.pak, i, &entry) ||
            entry.offset > base_size || entry.size > base_size - entry.offset) return 0;
        if (entry.size != 0u) {
            parts[i].bytes = base + entry.offset;
            parts[i].size = entry.size;
        }
    }
    parts[PORT_ZW_MODEL_MESH_PART].bytes = mesh_bytes;
    parts[PORT_ZW_MODEL_MESH_PART].size = (uint32_t)mesh_size;
    parts[PORT_ZW_MODEL_TEXTURE_PART].bytes = texture_bytes;
    parts[PORT_ZW_MODEL_TEXTURE_PART].size = (uint32_t)texture_size;

    if (!PortZwPak_BuildModel(parts, &built, &built_size)) return 0;
    if (!PortZwPak_ValidateNativeModel(built, built_size, &validated_model,
                                       &validated_textures, &validated_chains)) {
        free(built);
        return 0;
    }
    *out_bytes = built;
    *out_size = built_size;
    return 1;
}


int PortZwPak_BuildComposedModelWithChains(const void *base_pak, size_t base_size,
                                           const void *mesh_bytes, size_t mesh_size,
                                           const void *texture_bytes, size_t texture_size,
                                           const void *chain_bytes, size_t chain_size,
                                           void **out_bytes, size_t *out_size) {
    const unsigned char *base = (const unsigned char *)base_pak;
    PortZwModelPart parts[PORT_ZW_MODEL_PART_COUNT];
    PortZwPakInfo base_info;
    PortZwModelInfo mesh_info, validated_model;
    PortZwTextureInfo texture_info, validated_textures;
    PortZwChainInfo chain_info, validated_chains;
    void *built = NULL;
    size_t built_size = 0u;
    uint32_t i;
    if (out_bytes == NULL || out_size == NULL) return 0;
    *out_bytes = NULL;
    *out_size = 0u;
    if (base == NULL || mesh_bytes == NULL || mesh_size == 0u || mesh_size > UINT32_MAX ||
        texture_bytes == NULL || texture_size == 0u || texture_size > UINT32_MAX ||
        chain_bytes == NULL || chain_size < PORT_ZW_CHAIN_PARAM_SIZE || chain_size > UINT32_MAX ||
        !PortZwPak_InspectModel(base_pak, base_size, &base_info) ||
        !PortZwModel_InspectMesh(mesh_bytes, mesh_size, &mesh_info) ||
        !PortZwTexture_Inspect(texture_bytes, texture_size, &texture_info) ||
        !PortZwChain_Inspect(chain_bytes, chain_size, &chain_info)) return 0;

    memset(parts, 0, sizeof(parts));
    for (i = 0u; i < PORT_ZW_MODEL_PART_COUNT; ++i) {
        PortPakEntryInfo entry;
        if (!PortPak_GetEntry(base_pak, base_size, &base_info.pak, i, &entry) ||
            entry.offset > base_size || entry.size > base_size - entry.offset) return 0;
        if (entry.size != 0u) {
            parts[i].bytes = base + entry.offset;
            parts[i].size = entry.size;
        }
    }
    parts[PORT_ZW_MODEL_MESH_PART].bytes = mesh_bytes;
    parts[PORT_ZW_MODEL_MESH_PART].size = (uint32_t)mesh_size;
    parts[PORT_ZW_MODEL_TEXTURE_PART].bytes = texture_bytes;
    parts[PORT_ZW_MODEL_TEXTURE_PART].size = (uint32_t)texture_size;
    parts[PORT_ZW_MODEL_CHAIN_PART].bytes = chain_bytes;
    parts[PORT_ZW_MODEL_CHAIN_PART].size = (uint32_t)chain_size;

    if (!PortZwPak_BuildModel(parts, &built, &built_size)) return 0;
    if (!PortZwPak_ValidateNativeModel(built, built_size, &validated_model,
                                       &validated_textures, &validated_chains)) {
        free(built);
        return 0;
    }
    *out_bytes = built;
    *out_size = built_size;
    return 1;
}

int PortZwTexture_FindPicture(const PortZwTextureInfo *info, uint32_t key, uint32_t *entry_index) {
    uint32_t i, tbp = key & 0x3fffu, cbp = (key >> 16) & 0x3fffu;
    if (info == NULL || entry_index == NULL || info->entry_count > PORT_ZW_TEXTURE_MAX_ENTRIES) return 0;
    for (i = 0; i < info->entry_count; ++i) {
        if (info->entries[i].pixel_block_offset == tbp &&
            info->entries[i].palette_block_offset == cbp) {
            *entry_index = i;
            return 1;
        }
    }
    return 0;
}

int PortZwTexture_FindRamp(const PortZwTextureInfo *info, uint32_t block_key, uint32_t *entry_index) {
    uint32_t i;
    if (info == NULL || entry_index == NULL || info->entry_count > PORT_ZW_TEXTURE_MAX_ENTRIES) return 0;
    for (i = 0; i < info->entry_count; ++i) {
        if (info->entries[i].pixel_block_offset == (block_key & 0x3fffu)) {
            *entry_index = i;
            return 1;
        }
    }
    return 0;
}


typedef struct PortZwPackedTextureItem {
    PortZwTextureEntry entry;
    int16_t origin;
    uint8_t is_ramp;
    uint8_t is_face;
    uint16_t reserved;
    uint32_t destination_key;
} PortZwPackedTextureItem;

static size_t zw_texture_align16(size_t value) {
    if (value > (size_t)-1 - 15u) return 0u;
    return (value + 15u) & ~(size_t)15u;
}

static int zw_texture_add_size(size_t *total, uint32_t payload_size, uint32_t payload_offset_words) {
    size_t padded;
    if (payload_offset_words == 0u) return 1;
    padded = zw_texture_align16((size_t)payload_size);
    if (padded == 0u || padded > (size_t)-1 - *total) return 0;
    *total += padded;
    return 1;
}

static void zw_texture_write32(unsigned char *p, uint32_t value) {
    p[0] = (unsigned char)value;
    p[1] = (unsigned char)(value >> 8);
    p[2] = (unsigned char)(value >> 16);
    p[3] = (unsigned char)(value >> 24);
}

static void zw_texture_write_entry(unsigned char *dst, const PortZwTextureEntry *entry) {
    zw_texture_write32(dst + 0x00u, entry->pixel_offset_words);
    zw_texture_write32(dst + 0x04u, entry->palette_offset_words);
    zw_texture_write32(dst + 0x08u, entry->pixel_size);
    zw_texture_write32(dst + 0x0cu, entry->palette_size);
    zw_texture_write32(dst + 0x10u, entry->pixel_block_step);
    zw_texture_write32(dst + 0x14u, entry->palette_block_step);
    zw_texture_write32(dst + 0x18u, entry->pixel_blit);
    zw_texture_write32(dst + 0x1cu, entry->palette_blit);
    zw_texture_write32(dst + 0x20u, entry->pixel_block_offset);
    zw_texture_write32(dst + 0x24u, entry->palette_block_offset);
    zw_texture_write32(dst + 0x28u, entry->unknown_28);
    zw_texture_write32(dst + 0x2cu, entry->unknown_2c);
    zw_texture_write32(dst + 0x30u, (uint32_t)entry->tex0);
    zw_texture_write32(dst + 0x34u, (uint32_t)(entry->tex0 >> 32));
}

static int zw_texture_get_source_entry(const PortZwTextureSource *sources,
                                       uint32_t source_count, int16_t origin,
                                       uint32_t key, int is_ramp,
                                       PortZwTextureEntry *out) {
    PortZwTextureInfo info;
    const PortZwTextureSource *source;
    uint32_t first, count, i;
    if (sources == NULL || out == NULL || origin < 0 ||
        (uint32_t)origin >= source_count || source_count > PORT_ZW_TEXTURE_MAX_ORIGINS) return 0;
    source = &sources[(uint32_t)origin];
    if (source->bytes == NULL || source->size == 0u ||
        !PortZwTexture_Inspect(source->bytes, source->size, &info)) return 0;
    if (source->picture_count > info.entry_count ||
        source->ramp_count > info.entry_count - source->picture_count) return 0;
    first = is_ramp ? source->picture_count : 0u;
    count = is_ramp ? source->ramp_count : source->picture_count;
    for (i = first; i < first + count; ++i) {
        const PortZwTextureEntry *entry = &info.entries[i];
        if ((!is_ramp && entry->pixel_block_offset == (key & 0x3fffu) &&
             entry->palette_block_offset == ((key >> 16) & 0x3fffu)) ||
            (is_ramp && entry->pixel_block_offset == (key & 0x3fffu))) {
            *out = *entry;
            return 1;
        }
    }
    return 0;
}


static int zw_texture_get_source_entry_index(const PortZwTextureSource *sources,
                                             uint32_t source_count, int16_t origin,
                                             uint32_t index, PortZwTextureEntry *out) {
    PortZwTextureInfo info;
    const PortZwTextureSource *source;
    if (sources == NULL || out == NULL || origin < 0 ||
        (uint32_t)origin >= source_count || source_count > PORT_ZW_TEXTURE_MAX_ORIGINS) return 0;
    source = &sources[(uint32_t)origin];
    if (source->bytes == NULL || source->size == 0u ||
        index >= source->picture_count ||
        !PortZwTexture_Inspect(source->bytes, source->size, &info) ||
        source->picture_count > info.entry_count ||
        source->ramp_count > info.entry_count - source->picture_count ||
        index >= info.entry_count) return 0;
    *out = info.entries[index];
    return 1;
}

static int zw_texture_copy_payload(unsigned char *out, size_t out_size, size_t *cursor,
                                   const PortZwTextureSource *source,
                                   uint32_t source_offset_words, uint32_t payload_size,
                                   uint32_t *out_offset_words) {
    size_t source_offset, padded;
    if (source_offset_words == 0u) {
        *out_offset_words = 0u;
        return 1;
    }
    if (source_offset_words > UINT32_MAX / 4u) return 0;
    source_offset = (size_t)source_offset_words * 4u;
    if (source_offset > source->size || payload_size > source->size - source_offset) return 0;
    if ((*cursor & 3u) != 0u) return 0;
    if (*cursor / 4u > UINT32_MAX) return 0;
    padded = zw_texture_align16((size_t)payload_size);
    if (padded == 0u || *cursor > out_size || padded > out_size - *cursor) return 0;
    *out_offset_words = (uint32_t)(*cursor / 4u);
    if (payload_size != 0u) memcpy(out + *cursor, (const unsigned char *)source->bytes + source_offset, payload_size);
    *cursor += padded;
    return 1;
}

int PortZwTexture_BuildPacked(const PortZwTextureSource *sources, uint32_t source_count,
                              PortZwTextureRemap *remap, void **out_bytes, size_t *out_size) {
    PortZwTextureRemap updated;
    PortZwPackedTextureItem items[PORT_ZW_TEXTURE_MAX_ENTRIES];
    unsigned char *buffer = NULL;
    uint32_t item_count, i, pixel_end = 0u, palette_end = 0u, ramp_end = 0u;
    uint32_t face_pic_index = UINT32_MAX, face_tbp = 0u, face_cbp = 0u;
    uint32_t face_tbp_end = 0u, face_cbp_end = 0u;
    size_t total, cursor;

    if (out_bytes == NULL || out_size == NULL) return 0;
    *out_bytes = NULL;
    *out_size = 0u;
    if (sources == NULL || remap == NULL || source_count == 0u ||
        source_count > PORT_ZW_TEXTURE_MAX_ORIGINS ||
        remap->picture_count > PORT_ZW_TEXTURE_MAX_ENTRIES ||
        remap->ramp_count > 16u || remap->has_face > 1u || remap->has_fade > 1u ||
        (remap->picture_count + remap->ramp_count == 0u && !remap->has_face && !remap->has_fade) ||
        remap->picture_count + remap->ramp_count > PORT_ZW_TEXTURE_MAX_ENTRIES) return 0;

    updated = *remap;
    if (updated.has_face) {
        PortZwTextureEntry face_entry;
        uint32_t face_key, p;
        int found = 0;
        if (!zw_texture_get_source_entry_index(sources, source_count,
                                               updated.face_source_origin,
                                               updated.face_source_index, &face_entry)) return 0;
        face_key = face_entry.pixel_block_offset |
                   (face_entry.palette_block_offset << 16);
        if (face_key == 0u || face_entry.pixel_block_step == 0u ||
            face_entry.pixel_block_offset > PORT_ZW_TEXTURE_PIXEL_BLOCK_LIMIT ||
            face_entry.pixel_block_step > PORT_ZW_TEXTURE_PIXEL_BLOCK_LIMIT - face_entry.pixel_block_offset ||
            face_entry.palette_block_offset > PORT_ZW_TEXTURE_PALETTE_BLOCK_LIMIT ||
            face_entry.palette_block_step > PORT_ZW_TEXTURE_PALETTE_BLOCK_LIMIT - face_entry.palette_block_offset) return 0;
        face_tbp = face_entry.pixel_block_offset;
        face_cbp = face_entry.palette_block_offset;
        face_tbp_end = face_tbp + face_entry.pixel_block_step;
        face_cbp_end = face_cbp + face_entry.palette_block_step;
        for (p = 0; p < updated.picture_count; ++p) {
            if (updated.pictures[p].source_origin == updated.face_source_origin &&
                updated.pictures[p].source_key == face_key) {
                face_pic_index = p;
                found = 1;
                break;
            }
        }
        if (!found) {
            if (updated.picture_count + updated.ramp_count >= PORT_ZW_TEXTURE_MAX_ENTRIES) return 0;
            face_pic_index = updated.picture_count++;
            updated.pictures[face_pic_index].source_origin = updated.face_source_origin;
            updated.pictures[face_pic_index].reserved = 0u;
            updated.pictures[face_pic_index].source_key = face_key;
            updated.pictures[face_pic_index].destination_key = face_key;
        }
    }
    updated.face_output_index = updated.has_face ? face_pic_index : UINT32_MAX;
    if (updated.has_fade) {
        PortZwTextureEntry fade_entry;
        uint32_t fade_key, p;
        int found = 0;
        if (!zw_texture_get_source_entry_index(sources, source_count,
                                               updated.fade_source_origin,
                                               updated.fade_source_index, &fade_entry)) return 0;
        fade_key = fade_entry.pixel_block_offset |
                   (fade_entry.palette_block_offset << 16);
        if (fade_key == 0u) return 0;
        for (p = 0; p < updated.picture_count; ++p) {
            if (updated.pictures[p].source_origin == updated.fade_source_origin &&
                updated.pictures[p].source_key == fade_key) {
                updated.fade_output_index = p;
                found = 1;
                break;
            }
        }
        if (!found) {
            if (updated.picture_count + updated.ramp_count >= PORT_ZW_TEXTURE_MAX_ENTRIES) return 0;
            updated.fade_output_index = updated.picture_count;
            updated.pictures[updated.picture_count].source_origin = updated.fade_source_origin;
            updated.pictures[updated.picture_count].reserved = 0u;
            updated.pictures[updated.picture_count].source_key = fade_key;
            updated.pictures[updated.picture_count].destination_key = fade_key;
            updated.picture_count++;
        }
    } else {
        updated.fade_output_index = UINT32_MAX;
    }
    item_count = updated.picture_count + updated.ramp_count;
    memset(items, 0, sizeof(items));

    /* Resolve every requested source entry before allocating or changing caller data. */
    for (i = 0; i < item_count; ++i) {
        PortZwTextureRemapEntry *mapping;
        PortZwPackedTextureItem *item = &items[i];
        uint32_t j;
        if (i < updated.picture_count) {
            mapping = &updated.pictures[i];
            item->is_ramp = 0u;
            if ((mapping->source_key & ~0x3fff3fffu) != 0u) return 0;
        } else {
            mapping = &updated.ramps[i - updated.picture_count];
            item->is_ramp = 1u;
            if (mapping->source_key > 0x3fffu) return 0;
        }
        if (mapping->source_origin < 0 || (uint32_t)mapping->source_origin >= source_count ||
            mapping->source_key == 0u ||
            !zw_texture_get_source_entry(sources, source_count, mapping->source_origin,
                                         mapping->source_key, item->is_ramp, &item->entry)) return 0;
        item->origin = mapping->source_origin;
        item->is_face = (uint8_t)(!item->is_ramp && updated.has_face && i == face_pic_index);

        for (j = 0; j < i; ++j) {
            const PortZwTextureRemapEntry *previous =
                j < updated.picture_count ? &updated.pictures[j]
                                          : &updated.ramps[j - updated.picture_count];
            if (((j < updated.picture_count) == (i < updated.picture_count)) &&
                previous->source_origin == mapping->source_origin &&
                previous->source_key == mapping->source_key) return 0;
        }

        if (item->is_ramp) {
            if (item->entry.pixel_block_step == 0u ||
                ramp_end > PORT_ZW_TEXTURE_RAMP_BLOCK_LIMIT ||
                item->entry.pixel_block_step > PORT_ZW_TEXTURE_RAMP_BLOCK_LIMIT - ramp_end) return 0;
            item->entry.pixel_block_offset = ramp_end;
            item->destination_key = ramp_end;
            ramp_end += item->entry.pixel_block_step;
        } else if (item->is_face) {
            item->entry.pixel_block_offset = face_tbp;
            item->entry.palette_block_offset = face_cbp;
            item->destination_key = face_tbp | (face_cbp << 16);
        } else {
            if (pixel_end > PORT_ZW_TEXTURE_PIXEL_BLOCK_LIMIT ||
                palette_end > PORT_ZW_TEXTURE_PALETTE_BLOCK_LIMIT ||
                item->entry.pixel_block_step > PORT_ZW_TEXTURE_PIXEL_BLOCK_LIMIT - pixel_end ||
                item->entry.palette_block_step > PORT_ZW_TEXTURE_PALETTE_BLOCK_LIMIT - palette_end) return 0;
            if (pixel_end < face_tbp_end && pixel_end + item->entry.pixel_block_step > face_tbp)
                pixel_end = face_tbp_end;
            if (palette_end < face_cbp_end && palette_end + item->entry.palette_block_step > face_cbp)
                palette_end = face_cbp_end;
            if (pixel_end > PORT_ZW_TEXTURE_PIXEL_BLOCK_LIMIT ||
                palette_end > PORT_ZW_TEXTURE_PALETTE_BLOCK_LIMIT ||
                item->entry.pixel_block_step > PORT_ZW_TEXTURE_PIXEL_BLOCK_LIMIT - pixel_end ||
                item->entry.palette_block_step > PORT_ZW_TEXTURE_PALETTE_BLOCK_LIMIT - palette_end) return 0;
            item->entry.pixel_block_offset = pixel_end;
            item->entry.palette_block_offset = palette_end;
            item->destination_key = pixel_end | (palette_end << 16);
            pixel_end += item->entry.pixel_block_step;
            palette_end += item->entry.palette_block_step;
        }
        mapping->destination_key = item->destination_key;
    }

    total = 0x20u + (size_t)item_count * PORT_ZW_TEXTURE_ENTRY_SIZE;
    for (i = 0; i < item_count; ++i) {
        const PortZwPackedTextureItem *item = &items[i];
        if (!zw_texture_add_size(&total, item->entry.pixel_size, item->entry.pixel_offset_words) ||
            !zw_texture_add_size(&total, item->entry.palette_size, item->entry.palette_offset_words)) return 0;
    }
    if (total > UINT32_MAX) return 0;

    buffer = (unsigned char *)calloc(1u, total);
    if (buffer == NULL) return 0;
    zw_texture_write32(buffer + 0x00u, item_count);
    zw_texture_write32(buffer + 0x04u, 8u);
    zw_texture_write32(buffer + 0x08u, pixel_end);
    zw_texture_write32(buffer + 0x0cu, palette_end);
    cursor = 0x20u + (size_t)item_count * PORT_ZW_TEXTURE_ENTRY_SIZE;

    for (i = 0; i < item_count; ++i) {
        PortZwPackedTextureItem *item = &items[i];
        const PortZwTextureSource *source = &sources[(uint32_t)item->origin];
        uint32_t source_pixel = item->entry.pixel_offset_words;
        uint32_t source_palette = item->entry.palette_offset_words;

        if (!zw_texture_copy_payload(buffer, total, &cursor, source, source_pixel,
                                     item->entry.pixel_size, &item->entry.pixel_offset_words) ||
            !zw_texture_copy_payload(buffer, total, &cursor, source, source_palette,
                                     item->entry.palette_size, &item->entry.palette_offset_words)) {
            free(buffer);
            return 0;
        }
        zw_texture_write_entry(buffer + 0x20u + (size_t)i * PORT_ZW_TEXTURE_ENTRY_SIZE,
                               &item->entry);
    }

    *remap = updated;
    *out_bytes = buffer;
    *out_size = total;
    return 1;
}


static int zw_anim_append_mapped_range(PortZwAnimDonorRange *ranges,
                                       size_t *count,
                                       const void *pak, size_t pak_size,
                                       uint16_t source_first, uint16_t destination_first,
                                       uint16_t part_count) {
    PortZwAnimDonorRange *range;
    if (ranges == NULL || count == NULL || pak == NULL || pak_size == 0u ||
        part_count == 0u || *count >= PORT_ZW_ANIM_MAX_WARRIOR_RANGES) return 0;
    range = &ranges[(*count)++];
    range->pak_bytes = pak;
    range->pak_size = pak_size;
    range->source_first_part = source_first;
    range->destination_first_part = destination_first;
    range->part_count = part_count;
    return 1;
}

static int zw_anim_append_category_range(PortZwAnimDonorRange *ranges,
                                         size_t *count,
                                         const PortZwAnimWarriorSpec *spec,
                                         PortZwAnimCategory category,
                                         uint16_t first_part,
                                         uint16_t part_count) {
    if (ranges == NULL || count == NULL || spec == NULL ||
        category >= PORT_ZW_ANIM_CATEGORY_COUNT || part_count == 0u ||
        *count >= PORT_ZW_ANIM_MAX_WARRIOR_RANGES) return 0;
    if (spec->category_paks[category] == NULL)
        return spec->category_sizes[category] == 0u;
    return zw_anim_append_mapped_range(ranges, count,
                                       spec->category_paks[category],
                                       spec->category_sizes[category],
                                       first_part, first_part, part_count);
}

int PortZwAnim_BuildWarriorPak(const void *base_bytes, size_t base_size,
                              const PortZwAnimWarriorSpec *spec,
                              void *scratch, size_t scratch_size,
                              void **out_bytes, size_t *out_size,
                              PortZwAnimPakInfo *out_info) {
    static const uint16_t finisher_ranges[][2] = {
        {0x41u, 9u}, {0x56u, 6u}, {0x90u, 4u}, {0x199u, 3u}
    };
    static const uint16_t stance_ranges[][2] = {
        {0u, 2u}, {7u, 1u}, {0x26u, 2u}, {0x18bu, 1u}
    };
    PortZwAnimDonorRange ranges[PORT_ZW_ANIM_MAX_WARRIOR_RANGES];
    PortZwAnimPakInfo local_info;
    size_t count = 0u, i;
    int j;
    if (out_bytes == NULL || out_size == NULL) return 0;
    *out_bytes = NULL;
    *out_size = 0u;
    memset(&local_info, 0, sizeof(local_info));
    if (out_info != NULL) memset(out_info, 0, sizeof(*out_info));
    if (base_bytes == NULL || spec == NULL ||
        spec->override_count > PORT_ZW_ANIM_MAX_WARRIOR_RANGES ||
        (spec->override_count != 0u && spec->overrides == NULL)) return 0;

    /* The nine original Z Warriors action categories, in WarriorSpec order. */
    if (!zw_anim_append_category_range(ranges, &count, spec, PORT_ZW_ANIM_MOVE, 0x0eu, 0x18u) ||
        !zw_anim_append_category_range(ranges, &count, spec, PORT_ZW_ANIM_MOVE, 0x28u, 0x0cu) ||
        !zw_anim_append_category_range(ranges, &count, spec, PORT_ZW_ANIM_MOVE, 0x18cu, 1u) ||
        !zw_anim_append_category_range(ranges, &count, spec, PORT_ZW_ANIM_CHARGE, 0x34u, 3u) ||
        !zw_anim_append_category_range(ranges, &count, spec, PORT_ZW_ANIM_MELEE, 0x37u, 0x3cu) ||
        !zw_anim_append_category_range(ranges, &count, spec, PORT_ZW_ANIM_MELEE, 0x8du, 7u) ||
        !zw_anim_append_category_range(ranges, &count, spec, PORT_ZW_ANIM_KI, 0x7au, 0x13u) ||
        !zw_anim_append_category_range(ranges, &count, spec, PORT_ZW_ANIM_GRAB, 0x94u, 0x0au) ||
        !zw_anim_append_category_range(ranges, &count, spec, PORT_ZW_ANIM_GRAB, 0x186u, 5u) ||
        !zw_anim_append_category_range(ranges, &count, spec, PORT_ZW_ANIM_GRAB, 0x198u, 1u) ||
        !zw_anim_append_category_range(ranges, &count, spec, PORT_ZW_ANIM_GUARD, 0xecu, 0x12u) ||
        !zw_anim_append_category_range(ranges, &count, spec, PORT_ZW_ANIM_INTRO, 385u, 2u) ||
        !zw_anim_append_category_range(ranges, &count, spec, PORT_ZW_ANIM_VICTORY, 387u, 2u) ||
        !zw_anim_append_category_range(ranges, &count, spec, PORT_ZW_ANIM_TAUNT, 389u, 2u)) return 0;

    /* Blast 1 selections copy one donor slot into each of the two destination slots. */
    for (j = 0; j < 2; ++j) {
        if (spec->skill_paks[j] == NULL) {
            if (spec->skill_sizes[j] != 0u) return 0;
            continue;
        }
        if (spec->skill_from[j] > 1u ||
            !zw_anim_append_mapped_range(ranges, &count, spec->skill_paks[j],
                                         spec->skill_sizes[j],
                                         (uint16_t)(0x103u + spec->skill_from[j]),
                                         (uint16_t)(0x103u + j), 1u)) return 0;
    }

    /* Finisher and standing/idle banks are copied in the same fixed ranges as the source builder. */
    if (spec->finisher_pak == NULL) {
        if (spec->finisher_size != 0u) return 0;
    } else {
        for (i = 0u; i < sizeof(finisher_ranges) / sizeof(finisher_ranges[0]); ++i) {
            if (!zw_anim_append_mapped_range(ranges, &count, spec->finisher_pak,
                                             spec->finisher_size,
                                             finisher_ranges[i][0], finisher_ranges[i][0],
                                             finisher_ranges[i][1])) return 0;
        }
    }
    if (spec->stance_pak == NULL) {
        if (spec->stance_size != 0u) return 0;
    } else {
        for (i = 0u; i < sizeof(stance_ranges) / sizeof(stance_ranges[0]); ++i) {
            if (!zw_anim_append_mapped_range(ranges, &count, spec->stance_pak,
                                             spec->stance_size,
                                             stance_ranges[i][0], stance_ranges[i][0],
                                             stance_ranges[i][1])) return 0;
        }
    }

    /* Each technique contributes 0x22 motions; the Ultimate may also replace its opening pose. */
    for (j = 0; j < 3; ++j) {
        uint16_t destination = (uint16_t)(0x105u + 0x22u * (uint16_t)j);
        uint16_t source;
        if (spec->technique_paks[j] == NULL) {
            if (spec->technique_sizes[j] != 0u) return 0;
            continue;
        }
        if (spec->technique_from[j] > 2u) return 0;
        source = (uint16_t)(0x105u + 0x22u * spec->technique_from[j]);
        if (!zw_anim_append_mapped_range(ranges, &count, spec->technique_paks[j],
                                         spec->technique_sizes[j],
                                         source, destination, 0x22u)) return 0;
        if (j == 2 && spec->technique_from[j] == 2u &&
            !zw_anim_append_mapped_range(ranges, &count, spec->technique_paks[j],
                                         spec->technique_sizes[j], 0x16bu, 0x16bu, 1u)) return 0;
    }

    /* Additional caller-resolved ranges intentionally have the final override priority. */
    if (spec->override_count > PORT_ZW_ANIM_MAX_WARRIOR_RANGES - count) return 0;
    for (i = 0u; i < spec->override_count; ++i) {
        const PortZwAnimDonorRange *range = &spec->overrides[i];
        if (range->pak_bytes == NULL || range->pak_size == 0u || range->part_count == 0u)
            return 0;
        ranges[count++] = *range;
    }
    return PortZwAnim_BuildComposedPak(base_bytes, base_size, ranges, count,
                                       scratch, scratch_size, out_bytes, out_size,
                                       out_info != NULL ? out_info : &local_info);
}




static int zw_effects_get_pak_part(const void *bytes, size_t size, uint32_t index,
                                   const unsigned char **part, size_t *part_size,
                                   PortPakInfo *out_info) {
    PortPakInfo info;
    PortPakEntryInfo entry;
    if (part == NULL || part_size == NULL || bytes == NULL ||
        !PortPak_InspectMemory(bytes, size, &info) || index >= info.entry_count ||
        !PortPak_GetEntry(bytes, size, &info, index, &entry) ||
        entry.offset > size || entry.size > size - entry.offset) return 0;
    *part = (const unsigned char *)bytes + entry.offset;
    *part_size = entry.size;
    if (out_info != NULL) *out_info = info;
    return 1;
}

static int zw_effects_build_nested_pak(const unsigned char *const *parts,
                                      const size_t *sizes, uint32_t count,
                                      unsigned char **out_bytes, size_t *out_size) {
    size_t header, total, offset;
    unsigned char *built;
    uint32_t i;
    if (out_bytes == NULL || out_size == NULL || parts == NULL || sizes == NULL ||
        count == 0u || count > 4096u) return 0;
    *out_bytes = NULL;
    *out_size = 0u;
    header = (4u + 4u * ((size_t)count + 1u) + 0x3fu) & ~(size_t)0x3fu;
    total = header;
    for (i = 0u; i < count; ++i) {
        size_t padded;
        if (sizes[i] != 0u && parts[i] == NULL) return 0;
        if (sizes[i] > UINT32_MAX) return 0;
        padded = align_part(sizes[i]);
        if (padded > SIZE_MAX - total || padded > PORT_ZW_EFFECT_MAX_FILE_SIZE ||
            total > PORT_ZW_EFFECT_MAX_FILE_SIZE - padded) {
            return 0;
        }
        total += padded;
    }
    if (total > PORT_ZW_EFFECT_MAX_FILE_SIZE || total > UINT32_MAX) {
        return 0;
    }
    built = (unsigned char *)calloc(1u, total);
    if (built == NULL) {
        return 0;
    }
    write_le32(built, count);
    offset = header;
    for (i = 0u; i <= count; ++i) {
        write_le32(built + 4u + (size_t)i * 4u, (uint32_t)offset);
        if (i < count) {
            if (sizes[i] != 0u) memcpy(built + offset, parts[i], sizes[i]);
            offset += align_part(sizes[i]);
        }
    }
    *out_bytes = built;
    *out_size = total;
    return 1;
}

/* 0: donor has no camera table, 1: donor applies (possibly an empty entry), -1: malformed. */
static int zw_effects_get_camera_entry(const void *donor_bytes, size_t donor_size,
                                       uint16_t camera_index,
                                       const unsigned char **camera, size_t *camera_size) {
    const unsigned char *common, *camera_pack;
    size_t common_size, camera_pack_size;
    PortPakInfo info, common_info;
    if (camera == NULL || camera_size == NULL) return -1;
    *camera = NULL;
    *camera_size = 0u;
    if (!PortPak_InspectMemory(donor_bytes, donor_size, &info)) return -1;
    if (info.entry_count < 6u) return 0;
    if (!zw_effects_get_pak_part(donor_bytes, donor_size, 5u, &common, &common_size, NULL))
        return -1;
    if (common_size == 0u) return 1;
    if (!PortPak_InspectMemory(common, common_size, &common_info)) return -1;
    if (common_info.entry_count > 16u) return -1;
    if (common_info.entry_count <= 7u) return 1;
    if (!zw_effects_get_pak_part(common, common_size, 7u,
                                 &camera_pack, &camera_pack_size, NULL)) return -1;
    if (camera_pack_size == 0u) return 1;
    if (!PortPak_InspectMemory(camera_pack, camera_pack_size, &info)) return -1;
    if (camera_index >= info.entry_count) return 1;
    if (!zw_effects_get_pak_part(camera_pack, camera_pack_size, camera_index,
                                 camera, camera_size, NULL)) return -1;
    return 1;
}

/* Rebuilds common part 5 while replacing only its camera sub-pack (sub-part 7). */
static int zw_effects_build_common_cameras(const unsigned char *common, size_t common_size,
                                           const PortZwEffectsWarriorSpec *spec,
                                           unsigned char **out_common, size_t *out_common_size) {
    const unsigned char *camera_pack;
    size_t camera_pack_size;
    const unsigned char *camera_parts[4] = {NULL, NULL, NULL, NULL};
    size_t camera_sizes[4] = {0u, 0u, 0u, 0u};
    const unsigned char *common_parts[16];
    size_t common_sizes[16];
    PortPakInfo common_info, camera_info;
    unsigned char *rebuilt_camera = NULL;
    size_t rebuilt_camera_size = 0u;
    uint32_t i;
    int j, apply = 0, state;
    const unsigned char *probe_camera;
    size_t probe_camera_size;
    if (out_common == NULL || out_common_size == NULL || spec == NULL) return 0;
    *out_common = NULL;
    *out_common_size = 0u;
    for (j = 0; j < 3; ++j) {
        if (spec->technique_camera_paks[j] != NULL) {
            state = zw_effects_get_camera_entry(spec->technique_camera_paks[j],
                                                spec->technique_camera_sizes[j],
                                                spec->technique_camera_from[j],
                                                &probe_camera, &probe_camera_size);
            if (state < 0) return 0;
            if (state == 1) apply = 1;
        } else if (spec->technique_camera_sizes[j] != 0u) return 0;
        if (spec->technique_camera_from[j] > 2u) return 0;
    }
    if (spec->ultimate_loop_camera_pak != NULL) {
        state = zw_effects_get_camera_entry(spec->ultimate_loop_camera_pak,
                                            spec->ultimate_loop_camera_size,
                                            spec->ultimate_loop_camera_from,
                                            &probe_camera, &probe_camera_size);
        if (state < 0) return 0;
        if (state == 1) apply = 1;
    } else if (spec->ultimate_loop_camera_size != 0u) return 0;
    if (spec->ultimate_loop_camera_from > 2u) return 0;
    if (!apply) return 1;

    if (!PortPak_InspectMemory(common, common_size, &common_info)) return 0;
    /* The source skips camera reconstruction unless the base common pack has sub-part 7. */
    if (common_info.entry_count <= 7u || common_info.entry_count > 16u) return 1;
    if (!zw_effects_get_pak_part(common, common_size, 7u,
                                 &camera_pack, &camera_pack_size, NULL)) return 0;
    if (camera_pack_size != 0u) {
        if (!PortPak_InspectMemory(camera_pack, camera_pack_size, &camera_info)) return 0;
        for (i = 0u; i < 4u && i < camera_info.entry_count; ++i) {
            if (!zw_effects_get_pak_part(camera_pack, camera_pack_size, i,
                                         &camera_parts[i], &camera_sizes[i], NULL)) return 0;
        }
    }

    for (j = 0; j < 3; ++j) {
        if (spec->technique_camera_paks[j] == NULL) continue;
        state = zw_effects_get_camera_entry(spec->technique_camera_paks[j],
                                            spec->technique_camera_sizes[j],
                                            spec->technique_camera_from[j],
                                            &camera_parts[j], &camera_sizes[j]);
        if (state < 0) return 0;
        if (state == 0) continue;
    }
    if (spec->ultimate_loop_camera_pak != NULL) {
        state = zw_effects_get_camera_entry(spec->ultimate_loop_camera_pak,
                                            spec->ultimate_loop_camera_size,
                                            spec->ultimate_loop_camera_from,
                                            &camera_parts[2], &camera_sizes[2]);
        if (state < 0) return 0;
    }
    if (!zw_effects_build_nested_pak(camera_parts, camera_sizes, 4u,
                                     &rebuilt_camera, &rebuilt_camera_size)) return 0;
    for (i = 0u; i < common_info.entry_count; ++i) {
        if (!zw_effects_get_pak_part(common, common_size, i,
                                     &common_parts[i], &common_sizes[i], NULL)) {
            free(rebuilt_camera);
            return 0;
        }
    }
    common_parts[7] = rebuilt_camera;
    common_sizes[7] = rebuilt_camera_size;
    if (!zw_effects_build_nested_pak(common_parts, common_sizes, common_info.entry_count,
                                     out_common, out_common_size)) {
        free(rebuilt_camera);
        return 0;
    }
    free(rebuilt_camera);
    return 1;
}

int PortZwEffects_BuildWarriorPak(const void *base_bytes, size_t base_size,
                                  const PortZwEffectsWarriorSpec *spec,
                                  void **out_bytes, size_t *out_size,
                                  PortPakInfo *out_info) {
    const unsigned char *base = (const unsigned char *)base_bytes;
    const unsigned char *donor_data[5] = {NULL, NULL, NULL, NULL, NULL};
    size_t donor_size[5] = {0u, 0u, 0u, 0u, 0u};
    uint16_t donor_index[5] = {0u, 0u, 0u, 0u, 0u};
    PortPakInfo base_info, validated;
    PortPakEntryInfo entries[PORT_ZW_EFFECT_MAX_PART_COUNT];
    const unsigned char *entry_data[PORT_ZW_EFFECT_MAX_PART_COUNT];
    unsigned char *rebuilt_common = NULL;
    size_t rebuilt_common_size = 0u;
    size_t entry_size[PORT_ZW_EFFECT_MAX_PART_COUNT];
    unsigned char *built = NULL;
    size_t header, total, offset;
    uint32_t i;
    int j;

    if (out_bytes == NULL || out_size == NULL) return 0;
    *out_bytes = NULL;
    *out_size = 0u;
    if (out_info != NULL) memset(out_info, 0, sizeof(*out_info));
    if (base == NULL || spec == NULL ||
        !PortZwPak_InspectEffectsFile(base_bytes, base_size, &base_info)) return 0;

    for (j = 0; j < 2; ++j) {
        if (spec->skill_fx_paks[j] == NULL) {
            if (spec->skill_fx_sizes[j] != 0u) return 0;
            continue;
        }
        if (spec->skill_fx_from[j] > 1u) return 0;
        donor_data[j] = (const unsigned char *)spec->skill_fx_paks[j];
        donor_size[j] = spec->skill_fx_sizes[j];
        donor_index[j] = spec->skill_fx_from[j];
    }
    for (j = 0; j < 3; ++j) {
        if (spec->technique_fx_paks[j] == NULL) {
            if (spec->technique_fx_sizes[j] != 0u) return 0;
            continue;
        }
        if (spec->technique_fx_from[j] > 2u) return 0;
        donor_data[2 + j] = (const unsigned char *)spec->technique_fx_paks[j];
        donor_size[2 + j] = spec->technique_fx_sizes[j];
        donor_index[2 + j] = (uint16_t)(2u + spec->technique_fx_from[j]);
    }

    for (i = 0u; i < base_info.entry_count; ++i) {
        if (!PortPak_GetEntry(base_bytes, base_size, &base_info, i, &entries[i]) ||
            entries[i].offset > base_size || entries[i].size > base_size - entries[i].offset)
            return 0;
        entry_data[i] = entries[i].size != 0u ? base + entries[i].offset : NULL;
        entry_size[i] = entries[i].size;
    }

    /* First apply the selected moves fighter's own skill/technique effect donors. */
    {
        const void *base_donors[5] = {spec->skill_paks[0], spec->skill_paks[1],
                                      spec->technique_paks[0], spec->technique_paks[1],
                                      spec->technique_paks[2]};
        const size_t base_sizes[5] = {spec->skill_sizes[0], spec->skill_sizes[1],
                                      spec->technique_sizes[0], spec->technique_sizes[1],
                                      spec->technique_sizes[2]};
        const uint16_t base_from[5] = {spec->skill_from[0], spec->skill_from[1],
                                       spec->technique_from[0], spec->technique_from[1],
                                       spec->technique_from[2]};
        for (i = 0u; i < 5u && i < base_info.entry_count; ++i) {
            PortPakInfo donor_info;
            PortPakEntryInfo source;
            uint32_t source_index = i < 2u ? base_from[i] : 2u + base_from[i];
            uint32_t minimum = i < 2u ? 2u : 5u;
            if (base_donors[i] == NULL) {
                if (base_sizes[i] != 0u) return 0;
                continue;
            }
            if ((i < 2u && base_from[i] > 1u) ||
                (i >= 2u && base_from[i] > 2u) ||
                !PortPak_InspectMemory(base_donors[i], base_sizes[i], &donor_info) ||
                donor_info.entry_count < minimum || source_index >= donor_info.entry_count ||
                !PortPak_GetEntry(base_donors[i], base_sizes[i], &donor_info,
                                  source_index, &source) ||
                source.offset > base_sizes[i] || source.size > base_sizes[i] - source.offset)
                return 0;
            entry_data[i] = source.size != 0u
                ? (const unsigned char *)base_donors[i] + source.offset : NULL;
            entry_size[i] = source.size;
        }
    }

    /* Native Z Warriors slot mapping: skills occupy 0/1, techniques occupy 2/3/4. */
    for (i = 0u; i < 5u && i < base_info.entry_count; ++i) {
        PortPakEntryInfo source;
        PortPakInfo donor_info;
        if (donor_data[i] == NULL) continue;
        if (!PortPak_InspectMemory(donor_data[i], donor_size[i], &donor_info) ||
            donor_info.entry_count < (i < 2u ? 2u : 5u) ||
            donor_info.entry_count <= donor_index[i] ||
            !PortPak_GetEntry(donor_data[i], donor_size[i], &donor_info,
                              donor_index[i], &source) ||
            source.offset > donor_size[i] || source.size > donor_size[i] - source.offset)
            return 0;
        entry_data[i] = source.size != 0u ? donor_data[i] + source.offset : NULL;
        entry_size[i] = source.size;
    }

    /* Technique and Ultimate cameras live in effects part 5 -> sub-part 7. */
    {
        PortZwEffectsWarriorSpec camera_spec = *spec;
        int has_camera;
        if (camera_spec.ultimate_is_rush) {
            camera_spec.ultimate_loop_camera_pak = NULL;
            camera_spec.ultimate_loop_camera_size = 0u;
        }
        has_camera = camera_spec.ultimate_loop_camera_pak != NULL;
        for (j = 0; j < 3; ++j) {
            has_camera |= spec->technique_camera_paks[j] != NULL;
            if (camera_spec.technique_camera_paks[j] == NULL &&
                camera_spec.technique_paks[j] != NULL) {
                camera_spec.technique_camera_paks[j] = camera_spec.technique_paks[j];
                camera_spec.technique_camera_sizes[j] = camera_spec.technique_sizes[j];
                camera_spec.technique_camera_from[j] = camera_spec.technique_from[j];
                has_camera = 1;
            }
        }
        if (has_camera) {
            if (base_info.entry_count <= 5u || entry_data[5] == NULL ||
                !zw_effects_build_common_cameras(entry_data[5], entry_size[5], &camera_spec,
                                                 &rebuilt_common, &rebuilt_common_size))
                return 0;
            if (rebuilt_common != NULL) {
                entry_data[5] = rebuilt_common;
                entry_size[5] = rebuilt_common_size;
            }
        } else {
            /* Still validate that NULL donor fields have no stray non-zero sizes. */
            for (j = 0; j < 3; ++j)
                if (spec->technique_camera_sizes[j] != 0u) return 0;
            if (!spec->ultimate_is_rush && spec->ultimate_loop_camera_size != 0u) return 0;
        }
    }

    header = (4u + 4u * ((size_t)base_info.entry_count + 1u) + 0x3fu) & ~(size_t)0x3fu;
    total = header;
    for (i = 0u; i < base_info.entry_count; ++i) {
        size_t padded = align_part(entry_size[i]);
        if (padded > SIZE_MAX - total || padded > PORT_ZW_EFFECT_MAX_FILE_SIZE ||
            total > PORT_ZW_EFFECT_MAX_FILE_SIZE - padded) {
            free(rebuilt_common);
            return 0;
        }
        total += padded;
    }
    if (total > PORT_ZW_EFFECT_MAX_FILE_SIZE || total > UINT32_MAX) {
        free(rebuilt_common);
        return 0;
    }
    built = (unsigned char *)calloc(1u, total);
    if (built == NULL) {
        free(rebuilt_common);
        return 0;
    }
    write_le32(built, base_info.entry_count);
    offset = header;
    for (i = 0u; i <= base_info.entry_count; ++i) {
        write_le32(built + 4u + (size_t)i * 4u, (uint32_t)offset);
        if (i < base_info.entry_count) {
            if (entry_size[i] != 0u) {
                if (entry_data[i] == NULL) {
                    free(rebuilt_common);
                    free(built);
                    return 0;
                }
                memcpy(built + offset, entry_data[i], entry_size[i]);
            }
            offset += align_part(entry_size[i]);
        }
    }
    free(rebuilt_common);
    if (!PortZwPak_InspectEffectsFile(built, total, &validated)) {
        free(built);
        return 0;
    }
    if (spec->skill_colour[0] != 0u || spec->skill_colour[1] != 0u ||
        spec->technique_colour[0] != 0u || spec->technique_colour[1] != 0u ||
        spec->technique_colour[2] != 0u || spec->aura_colour != 0u) {
        void *tinted_effects = NULL;
        size_t tinted_effects_size = 0u;
        if (!PortZwEffects_TintWarriorPak(built, total, spec,
                                          &tinted_effects, &tinted_effects_size) ||
            tinted_effects_size != total) {
            free(tinted_effects);
            free(built);
            return 0;
        }
        free(built);
        built = (unsigned char *)tinted_effects;
        if (!PortZwPak_InspectEffectsFile(built, total, &validated)) {
            free(built);
            return 0;
        }
    }
    *out_bytes = built;
    *out_size = total;
    if (out_info != NULL) *out_info = validated;
    return 1;
}


enum {
    ZW_LAB_DAMAGE = 0, ZW_LAB_COST, ZW_LAB_HITS, ZW_LAB_SHOTS,
    ZW_LAB_SIZE, ZW_LAB_SPEED, ZW_LAB_HOMING, ZW_LAB_TIME,
    ZW_LAB_PUSH, ZW_LAB_CHARGE, ZW_LAB_RECOIL, ZW_LAB_UNBLOCK,
    ZW_LAB_LIKE, ZW_LAB_HEAL, ZW_LAB_KI,
    ZW_LAB_ATTACK = ZW_LAB_SHOTS,
    ZW_LAB_DEFENSE = ZW_LAB_SIZE,
    ZW_LAB_KIBOOST = ZW_LAB_SPEED,
    ZW_LAB_BLAST = ZW_LAB_HOMING
};

static int32_t zw_lab_read_i32(const unsigned char *p) {
    int32_t value;
    memcpy(&value, p, sizeof(value));
    return value;
}

static void zw_lab_write_i32(unsigned char *p, int32_t value) {
    memcpy(p, &value, sizeof(value));
}

static float zw_lab_read_float(const unsigned char *p) {
    float value;
    memcpy(&value, p, sizeof(value));
    return value;
}

static void zw_lab_write_float(unsigned char *p, float value) {
    memcpy(p, &value, sizeof(value));
}

static int8_t zw_lab_s8(int value) {
    return (int8_t)(value < -128 ? -128 : value > 127 ? 127 : value);
}

static const uint16_t zw_lab_like_rows[][3] = {
    {0x000u, 4u, 1u}, {0x00Cu, 4u, 1u}, {0x13Bu, 1u, 1u},
    {0x141u, 1u, 1u}, {0x144u, 1u, 1u}, {0x147u, 1u, 1u},
    {0x14Au, 1u, 1u}, {0x150u, 1u, 1u}, {0x153u, 1u, 2u}
};

int PortZwLab_Apply(const void *super_bytes, size_t super_size,
                    const void *skill_bytes, size_t skill_size,
                    const PortZwLabSpec *spec,
                    void **out_super, size_t *out_super_size,
                    void **out_skill, size_t *out_skill_size) {
    unsigned char *super_copy = NULL, *skill_copy = NULL;
    int t;
    const uint32_t allowed_mask = (1u << 15) - 1u;

    if (out_super == NULL || out_super_size == NULL ||
        out_skill == NULL || out_skill_size == NULL) return 0;
    *out_super = NULL;
    *out_super_size = 0u;
    *out_skill = NULL;
    *out_skill_size = 0u;
    if (spec == NULL || super_bytes == NULL || skill_bytes == NULL ||
        super_size < 0x244u || skill_size < 0xC8u) return 0;

    for (t = 0; t < 5; ++t) {
        int field;
        if ((spec->set[t] & ~allowed_mask) != 0u) return 0;
        if (t >= 2 && (spec->set[t] & (1u << ZW_LAB_LIKE)) != 0u) {
            int column = t - 2;
            if (spec->like_super[column] == NULL ||
                spec->like_super_size[column] < 0x244u ||
                spec->like_column[column] >= 3u) return 0;
        }
        for (field = 0; field < 15; ++field) {
            if ((spec->set[t] & (1u << field)) != 0u &&
                field != ZW_LAB_HEAL && field != ZW_LAB_KI &&
                spec->values[t][field] < 0) return 0;
        }
    }
    super_copy = (unsigned char *)malloc(super_size);
    skill_copy = (unsigned char *)malloc(skill_size);
    if (super_copy == NULL || skill_copy == NULL) {
        free(super_copy);
        free(skill_copy);
        return 0;
    }
    memcpy(super_copy, super_bytes, super_size);
    memcpy(skill_copy, skill_bytes, skill_size);

    for (t = 2; t < 5; ++t) {
        int column = t - 2;
        uint32_t flags = spec->set[t];
        const int32_t *v = spec->values[t];
        unsigned char *sup = super_copy;
        float old_float, now_float;
        if (flags == 0u) continue;

        if ((flags & (1u << ZW_LAB_LIKE)) != 0u) {
            const unsigned char *donor = (const unsigned char *)spec->like_super[column];
            size_t row;
            for (row = 0u; row < sizeof(zw_lab_like_rows) / sizeof(zw_lab_like_rows[0]); ++row) {
                uint32_t offset = zw_lab_like_rows[row][0];
                uint32_t width = zw_lab_like_rows[row][1];
                uint32_t count = zw_lab_like_rows[row][2];
                uint32_t k;
                for (k = 0u; k < count; ++k) {
                    size_t dst_offset = (size_t)offset + ((size_t)k * 3u + (size_t)column) * width;
                    size_t src_offset = (size_t)offset +
                        ((size_t)k * 3u + spec->like_column[column]) * width;
                    memcpy(sup + dst_offset, donor + src_offset, width);
                }
            }
        }

        if ((flags & (1u << ZW_LAB_DAMAGE)) != 0u) {
            int32_t old_damage = zw_lab_read_i32(sup + 0x184u + (size_t)column * 4u);
            int32_t guard_damage = zw_lab_read_i32(sup + 0x190u + (size_t)column * 4u);
            zw_lab_write_i32(sup + 0x184u + (size_t)column * 4u, v[ZW_LAB_DAMAGE]);
            zw_lab_write_i32(sup + 0x190u + (size_t)column * 4u,
                old_damage > 0 ? (int32_t)((int64_t)guard_damage * v[ZW_LAB_DAMAGE] / old_damage)
                               : v[ZW_LAB_DAMAGE] / 4);
        }
        if ((flags & (1u << ZW_LAB_COST)) != 0u)
            zw_lab_write_i32(sup + 0x19Cu + (size_t)column * 4u, v[ZW_LAB_COST]);
        if ((flags & (1u << ZW_LAB_HITS)) != 0u)
            sup[0x9Cu + column] = (uint8_t)zw_lab_s8(v[ZW_LAB_HITS] - 1);
        if ((flags & (1u << ZW_LAB_SHOTS)) != 0u)
            sup[0x93u + column] = (uint8_t)zw_lab_s8(v[ZW_LAB_SHOTS]);
        if ((flags & (1u << ZW_LAB_SIZE)) != 0u)
            zw_lab_write_float(sup + 0x3Cu + (size_t)column * 4u, (float)v[ZW_LAB_SIZE] / 100.0f);
        if ((flags & (1u << ZW_LAB_SPEED)) != 0u)
            zw_lab_write_float(sup + 0x54u + (size_t)column * 4u, (float)v[ZW_LAB_SPEED]);
        if ((flags & (1u << ZW_LAB_HOMING)) != 0u)
            zw_lab_write_float(sup + 0x60u + (size_t)column * 4u, (float)v[ZW_LAB_HOMING]);
        if ((flags & (1u << ZW_LAB_TIME)) != 0u)
            zw_lab_write_float(sup + 0x24u + (size_t)column * 4u, (float)v[ZW_LAB_TIME] / 100.0f);
        if ((flags & (1u << ZW_LAB_PUSH)) != 0u) {
            old_float = zw_lab_read_float(sup + 0x16Cu + (size_t)column * 4u);
            now_float = (float)v[ZW_LAB_PUSH] / 10.0f;
            zw_lab_write_float(sup + 0x16Cu + (size_t)column * 4u, now_float);
            zw_lab_write_float(sup + 0x178u + (size_t)column * 4u,
                               old_float > 0.0f
                                   ? zw_lab_read_float(sup + 0x178u + (size_t)column * 4u) * now_float / old_float
                                   : now_float);
        }
        if ((flags & (1u << ZW_LAB_CHARGE)) != 0u)
            zw_lab_write_float(sup + 0x1D8u + (size_t)column * 4u, (float)v[ZW_LAB_CHARGE] / 100.0f);
        if ((flags & (1u << ZW_LAB_RECOIL)) != 0u)
            zw_lab_write_i32(sup + 0x1A8u + (size_t)column * 4u, v[ZW_LAB_RECOIL]);
        if ((flags & (1u << ZW_LAB_UNBLOCK)) != 0u) {
            uint32_t word = (uint32_t)zw_lab_read_i32(sup + 0x0Cu + (size_t)column * 4u);
            word = v[ZW_LAB_UNBLOCK] ? (word | 1u) : (word & ~1u);
            zw_lab_write_i32(sup + 0x0Cu + (size_t)column * 4u, (int32_t)word);
        }
    }

    for (t = 0; t < 2; ++t) {
        uint32_t flags = spec->set[t];
        const int32_t *v = spec->values[t];
        unsigned char *ski = skill_copy;
        int column = t;
        if (flags == 0u) continue;

        if ((flags & (1u << ZW_LAB_DAMAGE)) != 0u) {
            int32_t old_damage = zw_lab_read_i32(ski + 0x84u + (size_t)column * 4u);
            int32_t guard_damage = zw_lab_read_i32(ski + 0x8Cu + (size_t)column * 4u);
            zw_lab_write_i32(ski + 0x84u + (size_t)column * 4u, v[ZW_LAB_DAMAGE]);
            zw_lab_write_i32(ski + 0x8Cu + (size_t)column * 4u,
                old_damage > 0 ? (int32_t)((int64_t)guard_damage * v[ZW_LAB_DAMAGE] / old_damage)
                               : v[ZW_LAB_DAMAGE] / 4);
        }
        if ((flags & (1u << ZW_LAB_COST)) != 0u)
            ski[0x94u + column] = (uint8_t)zw_lab_s8(v[ZW_LAB_COST]);
        if ((flags & (1u << ZW_LAB_ATTACK)) != 0u)
            ski[0x96u + column] = (uint8_t)zw_lab_s8(v[ZW_LAB_ATTACK] - 100);
        if ((flags & (1u << ZW_LAB_DEFENSE)) != 0u)
            ski[0x9Au + column] = (uint8_t)zw_lab_s8(v[ZW_LAB_DEFENSE] - 100);
        if ((flags & (1u << ZW_LAB_KIBOOST)) != 0u)
            ski[0x98u + column] = (uint8_t)zw_lab_s8(v[ZW_LAB_KIBOOST] - 100);
        if ((flags & (1u << ZW_LAB_BLAST)) != 0u)
            ski[0x9Cu + column] = (uint8_t)zw_lab_s8(v[ZW_LAB_BLAST] - 100);
        if ((flags & (1u << ZW_LAB_TIME)) != 0u)
            zw_lab_write_float(ski + 0xA0u + (size_t)column * 4u, (float)v[ZW_LAB_TIME] / 100.0f);
        if ((flags & (1u << ZW_LAB_HEAL)) != 0u)
            zw_lab_write_i32(ski + 0xA8u + (size_t)column * 4u, v[ZW_LAB_HEAL]);
        if ((flags & (1u << ZW_LAB_KI)) != 0u)
            zw_lab_write_i32(ski + 0xB0u + (size_t)column * 4u, v[ZW_LAB_KI]);
        if ((flags & (1u << ZW_LAB_UNBLOCK)) != 0u) {
            uint32_t word = (uint32_t)zw_lab_read_i32(ski + 0x08u + (size_t)column * 4u);
            word = v[ZW_LAB_UNBLOCK] ? (word | 0x200u) : (word & ~0x200u);
            zw_lab_write_i32(ski + 0x08u + (size_t)column * 4u, (int32_t)word);
        }
    }

    *out_super = super_copy;
    *out_super_size = super_size;
    *out_skill = skill_copy;
    *out_skill_size = skill_size;
    return 1;
}


typedef struct PortZwTint {
    float h, s, v, own;
} PortZwTint;

typedef struct PortZwHueSum {
    float x, y;
} PortZwHueSum;

static void zw_tint_hsv(float r, float g, float b, float *h, float *sat, float *val) {
    float mx = r > g ? (r > b ? r : b) : (g > b ? g : b);
    float mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
    *val = mx;
    *sat = mx > 0.0f ? (mx - mn) / mx : 0.0f;
    *h = 0.0f;
    if (mx > mn) {
        *h = mx == r ? fmodf((g - b) / (mx - mn) + 6.0f, 6.0f)
                     : mx == g ? (b - r) / (mx - mn) + 2.0f
                               : (r - g) / (mx - mn) + 4.0f;
    }
}

static void zw_tint_turn(const PortZwTint *t, float *rgb) {
    float h, sat, val, chroma, x, out[3], d;
    int sector, k, inverse = 0;
    zw_tint_hsv(rgb[0], rgb[1], rgb[2], &h, &sat, &val);
    if (sat < 0.12f || val < 0.04f) return;
    if (t->own >= 0.0f) {
        d = fabsf(h - t->own);
        d = d > 3.0f ? 6.0f - d : d;
        inverse = d > 2.0f;
    }
    if (inverse) {
        for (k = 0; k < 3; ++k) rgb[k] = 1.0f - rgb[k];
        zw_tint_hsv(rgb[0], rgb[1], rgb[2], &h, &sat, &val);
    }
    sat *= t->s < 0.5f ? t->s / 0.5f : 1.0f;
    val *= t->v < 0.5f ? t->v / 0.5f : 1.0f;
    chroma = val * sat;
    sector = (int)t->h % 6;
    x = chroma * (1.0f - fabsf(fmodf(t->h, 2.0f) - 1.0f));
    out[0] = sector == 0 || sector == 5 ? chroma : sector == 1 || sector == 4 ? x : 0.0f;
    out[1] = sector == 1 || sector == 2 ? chroma : sector == 0 || sector == 3 ? x : 0.0f;
    out[2] = sector == 3 || sector == 4 ? chroma : sector == 2 || sector == 5 ? x : 0.0f;
    for (k = 0; k < 3; ++k) {
        rgb[k] = out[k] + (val - chroma);
        if (inverse) rgb[k] = 1.0f - rgb[k];
    }
}

static void zw_tint_sum_colour(PortZwHueSum *sum, const float *rgb) {
    float h, sat, val;
    zw_tint_hsv(rgb[0], rgb[1], rgb[2], &h, &sat, &val);
    if (sat >= 0.3f && val >= 0.2f) {
        sum->x += sat * val * cosf(h * 1.0471976f);
        sum->y += sat * val * sinf(h * 1.0471976f);
    }
}

static int zw_tint_process_entry(unsigned char *entry, size_t entry_size,
                                 const PortZwTint *tint, PortZwHueSum *sum,
                                 int collect_only) {
    uint32_t texture_count, e;
    if (entry_size == 0u) return 1;
    if (entry_size < 8u) return 1;
    texture_count = read_le32(entry);
    if (texture_count == 0u || texture_count > 4096u ||
        (size_t)4u + ((size_t)texture_count + 1u) * 4u > entry_size) return 1;

    for (e = 0u; e < texture_count; ++e) {
        uint32_t a = read_le32(entry + 4u + (size_t)e * 4u);
        uint32_t b = read_le32(entry + 8u + (size_t)e * 4u);
        unsigned char *x;
        size_t bytes, k, q;
        if (b <= a || b > entry_size || (a & 3u) != 0u) continue;
        x = entry + a;
        bytes = (size_t)b - a;
        if (bytes == 192u || bytes == 320u) {
            size_t floats = bytes / 4u;
            int valid = 1, any = 0;
            for (q = 0; q < floats; ++q) {
                float f = read_le_float(x + q * 4u);
                if (!isfinite(f) || !(f == 0.0f || (f >= 1.0f && f <= 255.5f))) {
                    valid = 0;
                    break;
                }
                any |= f != 0.0f;
            }
            if (valid && any) {
                for (k = 0; k < bytes / 16u; ++k) {
                    float rgb[3];
                    for (q = 0; q < 3; ++q)
                        rgb[q] = read_le_float(x + (k * 4u + q) * 4u) / 255.0f;
                    if (collect_only) zw_tint_sum_colour(sum, rgb);
                    else {
                        zw_tint_turn(tint, rgb);
                        for (q = 0; q < 3; ++q) {
                            float f = rgb[q] * 255.0f;
                            if (f > 0.0f && f < 1.0f) f = 1.0f;
                            memcpy(x + (k * 4u + q) * 4u, &f, sizeof(f));
                        }
                    }
                }
            }
        } else if (bytes >= 0x20u && memcmp(x, "V000", 4u) == 0) {
            size_t at = (size_t)read_le32(x + 8u);
            for (; at >= 0x20u && at <= bytes && bytes - at >= 64u; at += 64u) {
                float w[3], rgb[3];
                for (q = 0; q < 3; ++q) w[q] = read_le_float(x + at + 0x0Cu + q * 0x10u);
                if (w[0] != 1.0f || w[1] != 1.0f || w[2] != 1.0f) continue;
                for (q = 0; q < 3; ++q) rgb[q] = (float)x[at + 0x30u + q] / 255.0f;
                if (collect_only) zw_tint_sum_colour(sum, rgb);
                else {
                    zw_tint_turn(tint, rgb);
                    for (q = 0; q < 3; ++q) x[at + 0x30u + q] = (uint8_t)(rgb[q] * 255.0f + 0.5f);
                }
            }
        } else if (bytes >= 0x60u) {
            uint32_t tc = read_le32(x);
            uint32_t eo = read_le32(x + 4u);
            uint32_t t;
            if (tc == 0u || tc > 64u || eo != 8u || 0x20u + (size_t)tc * 0x40u > bytes)
                continue;
            for (t = 0u; t < tc; ++t) {
                uint32_t pix = read_le32(x + 0x20u + (size_t)t * 0x40u);
                uint32_t clut = read_le32(x + 0x24u + (size_t)t * 0x40u);
                uint32_t pix_size = read_le32(x + 0x28u + (size_t)t * 0x40u);
                uint32_t clut_size = read_le32(x + 0x2Cu + (size_t)t * 0x40u);
                uint32_t colours, n;
                if ((size_t)pix * 4u + pix_size > bytes ||
                    (size_t)clut * 4u + clut_size > bytes || clut_size < 0x60u + 64u)
                    continue;
                colours = clut_size >= 0x60u + 1024u ? 256u : 16u;
                for (n = 0u; n < colours; ++n) {
                    unsigned char *c = x + (size_t)clut * 4u + 0x60u + (size_t)n * 4u;
                    float rgb[3] = {(float)c[0] / 255.0f, (float)c[1] / 255.0f,
                                    (float)c[2] / 255.0f};
                    if (collect_only) zw_tint_sum_colour(sum, rgb);
                    else {
                        zw_tint_turn(tint, rgb);
                        for (q = 0; q < 3; ++q) c[q] = (uint8_t)(rgb[q] * 255.0f + 0.5f);
                    }
                }
            }
        }
    }
    return 1;
}

static int zw_tint_fx_pack(unsigned char *bytes, size_t size, uint32_t bgr) {
    PortZwTint tint;
    PortZwHueSum sum = {0.0f, 0.0f};
    if (bytes == NULL) return 0;
    if (size < 8u) return 1;
    zw_tint_hsv((float)(bgr & 0xFFu) / 255.0f,
                (float)((bgr >> 8) & 0xFFu) / 255.0f,
                (float)((bgr >> 16) & 0xFFu) / 255.0f,
                &tint.h, &tint.s, &tint.v);
    if (!zw_tint_process_entry(bytes, size, &tint, &sum, 1)) return 0;
    tint.own = -1.0f;
    if (sum.x * sum.x + sum.y * sum.y > 1e-6f) {
        tint.own = atan2f(sum.y, sum.x) / 1.0471976f;
        if (tint.own < 0.0f) tint.own += 6.0f;
    }
    sum.x = sum.y = 0.0f;
    if (!zw_tint_process_entry(bytes, size, &tint, &sum, 0)) return 0;
    return 1;
}

static int zw_tint_common_pack(unsigned char *bytes, size_t size, uint32_t bgr) {
    uint32_t count, i;
    if (bytes == NULL) return 0;
    if (size < 8u) return 1;
    count = read_le32(bytes);
    if (count == 0u || count > 64u || 4u + ((size_t)count + 1u) * 4u > size) return 1;
    for (i = 0u; i < count; ++i) {
        uint32_t a = read_le32(bytes + 4u + (size_t)i * 4u);
        uint32_t b = read_le32(bytes + 8u + (size_t)i * 4u);
        uint32_t nested_count;
        if (b <= a + 8u || b > size || (a & 3u) != 0u) continue;
        nested_count = read_le32(bytes + a);
        if (nested_count > 0u && nested_count <= 4096u &&
            4u + ((size_t)nested_count + 1u) * 4u <= (size_t)b - a) {
            if (!zw_tint_fx_pack(bytes + a, (size_t)b - a, bgr)) return 0;
        }
    }
    return 1;
}

int PortZwEffects_TintWarriorPak(const void *effects_bytes, size_t effects_size,
                                 const PortZwEffectsWarriorSpec *spec,
                                 void **out_bytes, size_t *out_size) {
    unsigned char *copy;
    PortPakInfo info;
    PortPakEntryInfo entry;
    uint32_t i;
    int changed = 0;
    if (out_bytes == NULL || out_size == NULL) return 0;
    *out_bytes = NULL;
    *out_size = 0u;
    if (effects_bytes == NULL || spec == NULL ||
        !PortPak_InspectMemory(effects_bytes, effects_size, &info) ||
        info.entry_count < 5u || info.entry_count > 32u) return 0;
    copy = (unsigned char *)malloc(effects_size);
    if (copy == NULL) return 0;
    memcpy(copy, effects_bytes, effects_size);

    for (i = 0u; i < 5u; ++i) {
        uint32_t colour = i < 2u ? spec->skill_colour[i] : spec->technique_colour[i - 2u];
        if (colour == 0u) continue;
        if (!PortPak_GetEntry(copy, effects_size, &info, i, &entry) ||
            entry.offset > effects_size || entry.size > effects_size - entry.offset ||
            (entry.size != 0u && !zw_tint_fx_pack(copy + entry.offset, entry.size, colour & 0x00FFFFFFu))) {
            free(copy);
            return 0;
        }
        changed = 1;
    }
    if (spec->aura_colour != 0u && info.entry_count > 5u) {
        if (!PortPak_GetEntry(copy, effects_size, &info, 5u, &entry) ||
            entry.offset > effects_size || entry.size > effects_size - entry.offset ||
            (entry.size != 0u && !zw_tint_common_pack(copy + entry.offset, entry.size,
                                                       spec->aura_colour & 0x00FFFFFFu))) {
            free(copy);
            return 0;
        }
        changed = 1;
    }
    if (!changed) {
        free(copy);
        copy = (unsigned char *)malloc(effects_size);
        if (copy == NULL) return 0;
        memcpy(copy, effects_bytes, effects_size);
    }
    *out_bytes = copy;
    *out_size = effects_size;
    return 1;
}


int PortZwPak_BuildModelWithLab(const void *base_model, size_t base_size,
                                const PortZwLabSpec *spec,
                                void **out_model, size_t *out_model_size) {
    const unsigned char *base = (const unsigned char *)base_model;
    PortZwPakInfo info, validated;
    PortPakEntryInfo super_entry, skill_entry;
    PortZwModelPart parts[PORT_ZW_MODEL_PART_COUNT];
    void *super_out = NULL, *skill_out = NULL, *built = NULL;
    size_t super_out_size = 0u, skill_out_size = 0u, built_size = 0u;
    uint32_t i;

    if (out_model == NULL || out_model_size == NULL) return 0;
    *out_model = NULL;
    *out_model_size = 0u;
    if (base == NULL || spec == NULL ||
        !PortZwPak_InspectModel(base_model, base_size, &info) ||
        !PortPak_GetEntry(base_model, base_size, &info.pak, 23u, &super_entry) ||
        !PortPak_GetEntry(base_model, base_size, &info.pak, 24u, &skill_entry) ||
        super_entry.offset > base_size || super_entry.size > base_size - super_entry.offset ||
        skill_entry.offset > base_size || skill_entry.size > base_size - skill_entry.offset ||
        super_entry.size == 0u || skill_entry.size == 0u) return 0;

    if (!PortZwLab_Apply(base + super_entry.offset, super_entry.size,
                         base + skill_entry.offset, skill_entry.size, spec,
                         &super_out, &super_out_size, &skill_out, &skill_out_size))
        goto fail;

    for (i = 0u; i < PORT_ZW_MODEL_PART_COUNT; ++i) {
        PortPakEntryInfo entry;
        if (!PortPak_GetEntry(base_model, base_size, &info.pak, i, &entry) ||
            entry.offset > base_size || entry.size > base_size - entry.offset)
            goto fail;
        parts[i].bytes = base + entry.offset;
        parts[i].size = entry.size;
    }
    parts[23].bytes = super_out;
    if (super_out_size > UINT32_MAX) goto fail;
    parts[23].size = (uint32_t)super_out_size;
    parts[24].bytes = skill_out;
    if (skill_out_size > UINT32_MAX) goto fail;
    parts[24].size = (uint32_t)skill_out_size;

    if (!PortZwPak_BuildModel(parts, &built, &built_size) ||
        !PortZwPak_InspectModel(built, built_size, &validated))
        goto fail;

    free(super_out);
    free(skill_out);
    *out_model = built;
    *out_model_size = built_size;
    return 1;

fail:
    free(super_out);
    free(skill_out);
    free(built);
    return 0;
}
