#include "plat_zw_compose.h"

#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)




static void write_le32(unsigned char *p, uint32_t value);
static void write_le_float(unsigned char *p, float value);

static void write_le16(unsigned char *p, uint16_t value) {
    p[0] = (unsigned char)value;
    p[1] = (unsigned char)(value >> 8);
}

static uint32_t write_test_mesh_record(
    unsigned char *bytes, uint32_t offset, PortZwModelInfo *model,
    uint32_t record_index, uint16_t node, int16_t parent, uint16_t depth,
    uint16_t pop, uint16_t terminal, const uint32_t *texture_keys,
    const float *x_positions, uint32_t batch_count) {
    uint32_t words = batch_count * 35u + 1u;
    uint32_t qwc, packet_size, record_size, word_cursor = 0u, i;
    while ((words & 3u) != 2u) ++words;
    qwc = (words - 2u) / 4u;
    packet_size = 16u + qwc * 16u;
    record_size = PORT_ZW_MODEL_RECORD_DATA_OFFSET + packet_size;

    write_le32(bytes + offset, record_size);
    write_le16(bytes + offset + 4u, pop);
    write_le16(bytes + offset + 6u, terminal);
    write_le16(bytes + offset + 8u, (uint16_t)batch_count);
    write_le16(bytes + offset + PORT_ZW_MODEL_RECORD_NODE_OFFSET, node);
    write_le32(bytes + offset + 0x4cu, 0x3f800000u);
    write_le32(bytes + offset + PORT_ZW_MODEL_RECORD_DATA_OFFSET,
               0x60000000u | qwc);

    model->records[record_index].offset = offset;
    model->records[record_index].size = record_size;
    model->records[record_index].node = node;
    model->records[record_index].parent = parent;
    model->records[record_index].depth = depth;
    model->records[record_index].pop = pop;
    model->records[record_index].terminal = terminal;
    model->records[record_index].enabled = (uint16_t)batch_count;

    for (i = 0u; i < batch_count; ++i) {
        uint32_t batch_offset = offset + PORT_ZW_MODEL_RECORD_DATA_OFFSET +
                                8u + word_cursor * 4u;
        uint32_t vertex_offset = batch_offset + 22u * 4u;
        PortZwModelBatch *batch = &model->batches[model->batch_count++];
        write_le32(bytes + batch_offset, PORT_ZW_MODEL_VIF_BATCH);
        write_le32(bytes + batch_offset + 20u, texture_keys[i] & 0x3fffu);
        write_le32(bytes + batch_offset + 24u,
                   ((texture_keys[i] >> 16) & 0x3fffu) << 5);
        write_le32(bytes + batch_offset + 13u * 4u, 1u);
        write_le_float(bytes + vertex_offset, x_positions[i]);
        write_le_float(bytes + vertex_offset + 4u, 0.0f);
        write_le_float(bytes + vertex_offset + 8u, 0.0f);
        batch->offset = batch_offset;
        batch->vertex_offset = vertex_offset;
        batch->vertex_count = 1u;
        batch->texture_key = texture_keys[i];
        batch->record_index = (uint16_t)record_index;
        model->vertex_count++;
        word_cursor += 35u;
    }
    write_le32(bytes + offset + PORT_ZW_MODEL_RECORD_DATA_OFFSET + 8u +
               word_cursor * 4u, PORT_ZW_MODEL_VIF_END);
    return record_size;
}

static void write_le32(unsigned char *p, uint32_t value) {
    p[0] = (unsigned char)value;
    p[1] = (unsigned char)(value >> 8);
    p[2] = (unsigned char)(value >> 16);
    p[3] = (unsigned char)(value >> 24);
}

static uint32_t read_le32(const unsigned char *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void write_le_float(unsigned char *p, float value) {
    uint32_t bits;
    memcpy(&bits, &value, sizeof(bits));
    p[0] = (unsigned char)bits;
    p[1] = (unsigned char)(bits >> 8);
    p[2] = (unsigned char)(bits >> 16);
    p[3] = (unsigned char)(bits >> 24);
}

static float read_le_float(const unsigned char *p) {
    uint32_t bits = (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
                    ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    float value;
    memcpy(&value, &bits, sizeof(value));
    return value;
}

static void set_record(PortZwModelInfo *model, uint32_t index, uint16_t node, int16_t parent, uint16_t depth) {
    model->records[index].node = node;
    model->records[index].parent = parent;
    model->records[index].depth = depth;
}





static int test_rewrite_record_batches(void) {
    unsigned char bytes[0x250] = {0};
    PortZwModelInfo model;
    uint8_t keep[1] = {1u};
    void *rewritten = NULL;
    size_t rewritten_size = 0u;
    const unsigned char *out;
    const uint32_t record_offset = 0x90u;
    const uint32_t tag_offset = record_offset + PORT_ZW_MODEL_RECORD_DATA_OFFSET;
    const uint32_t batch_offset = tag_offset + 8u;
    const uint32_t vertex_offset = batch_offset + 22u * 4u;
    uint32_t v;
    memset(&model, 0, sizeof(model));
    model.record_count = 1u;
    model.batch_count = 1u;
    model.records[0].offset = record_offset;
    model.records[0].size = 0x160u;
    model.records[0].node = 48u;
    model.records[0].enabled = 3u;
    model.batches[0].record_index = 0u;
    model.batches[0].offset = batch_offset;
    model.batches[0].vertex_offset = vertex_offset;
    model.batches[0].vertex_count = 3u;
    write_le32(bytes + record_offset, 0x160u);
    write_le32(bytes + tag_offset, 0x6000000fu);
    write_le32(bytes + tag_offset + 4u, 0u);
    write_le32(bytes + batch_offset, PORT_ZW_MODEL_VIF_BATCH);
    write_le32(bytes + batch_offset + 13u * 4u, 3u);
    for (v = 0; v < 3u; ++v) {
        unsigned char *vertex = bytes + vertex_offset + (size_t)v * PORT_ZW_MODEL_VERTEX_STRIDE;
        write_le_float(vertex, v == 0u ? -1.0f : v == 1u ? 1.0f : 0.0f);
        write_le_float(vertex + 4u, v == 1u ? 2.0f : 0.0f);
        write_le_float(vertex + 8u, 0.0f);
    }
    write_le32(bytes + batch_offset + 22u * 4u + 3u * PORT_ZW_MODEL_VERTEX_STRIDE,
               0x17000000u);
    write_le32(bytes + batch_offset + 59u * 4u, PORT_ZW_MODEL_VIF_END);
    CHECK(PortZwCompose_RewriteRecordBatches(bytes, sizeof(bytes), &model, 0u,
                                              keep, 1u, &rewritten, &rewritten_size));
    CHECK(rewritten_size == 0x160u);
    out = (const unsigned char *)rewritten;
    CHECK(read_le32(out) == 0x160u);
    CHECK(read_le32(out + 8u) == 3u);
    CHECK(fabsf(read_le_float(out + 0x40u) - 0.0f) < 0.001f);
    CHECK(fabsf(read_le_float(out + 0x44u) - 1.0f) < 0.001f);
    CHECK(fabsf(read_le_float(out + 0x50u) - 1.0f) < 0.001f);
    CHECK(fabsf(read_le_float(out + 0x54u) - 1.0f) < 0.001f);
    CHECK(fabsf(read_le_float(out + 0x5cu) - 1.4142135f) < 0.001f);
    free(rewritten);
    rewritten = NULL;
    keep[0] = 0u;
    CHECK(PortZwCompose_RewriteRecordBatches(bytes, sizeof(bytes), &model, 0u,
                                              keep, 1u, &rewritten, &rewritten_size));
    CHECK(rewritten_size == 0x80u);
    CHECK(read_le32(rewritten) == 0x80u);
    /* Only the native DMA/VIF terminator remains after removing the batch. */
    out = (const unsigned char *)rewritten;
    CHECK(read_le32(out) == 0x80u);
    CHECK(read_le32(out + 8u) == 0u);
    CHECK((read_le32(out + PORT_ZW_MODEL_RECORD_DATA_OFFSET) & 0xffffu) == 1u);
    CHECK(read_le32(out + PORT_ZW_MODEL_RECORD_DATA_OFFSET + 8u) == PORT_ZW_MODEL_VIF_END);
    /* VIF_END occupies the first embedded VIF word after the DMA tag. */
    /* The DMA header's two embedded words are retained before this terminator. */
    free(rewritten);
    rewritten = NULL;
    keep[0] = 1u;
    CHECK(PortZwCompose_FilterAndRewriteOverlayRecord(bytes, sizeof(bytes), &model, 0u,
        0, NULL, 0u, NULL, 0.0f, &rewritten, &rewritten_size));
    CHECK(rewritten_size == 0x160u);
    free(rewritten);
    rewritten = NULL;
    write_le_float(bytes + vertex_offset, NAN);
    CHECK(!PortZwCompose_RewriteRecordBatches(bytes, sizeof(bytes), &model, 0u,
                                               keep, 1u, &rewritten, &rewritten_size));
    CHECK(rewritten == NULL && rewritten_size == 0u);
    {
        PortZwComposeRecordPlan chain_plan;
        PortZwChainBinding bindings[4];
        size_t binding_count = 0u;
        memset(&chain_plan, 0, sizeof(chain_plan));
        chain_plan.record_count = 3u;
        chain_plan.entries[0].flags = PORT_ZW_PLAN_CHAIN;
        chain_plan.entries[0].geometry_origin = PORT_ZW_COMPOSE_BODY_ORIGIN;
        chain_plan.entries[0].source_node = 0x48u;
        chain_plan.entries[0].node = 0x48u;
        chain_plan.entries[1].flags = PORT_ZW_PLAN_CHAIN | PORT_ZW_PLAN_LAYER;
        chain_plan.entries[1].geometry_origin = PORT_ZW_SLOT_HAIR;
        chain_plan.entries[1].source_node = 0x49u;
        chain_plan.entries[1].node = 0x50u; /* donor collision was remapped */
        chain_plan.entries[2].flags = PORT_ZW_PLAN_HAS_MESH;
        bindings[0].output_node = 0xa1u;
        CHECK(PortZwCompose_BuildChainBindings(&chain_plan, bindings, 4u, &binding_count));
        CHECK(binding_count == 2u);
        CHECK(bindings[0].output_node == 0x48u);
        CHECK(bindings[0].source_origin == PORT_ZW_COMPOSE_BODY_ORIGIN);
        CHECK(bindings[0].source_node == 0x48u);
        CHECK(bindings[1].output_node == 0x50u);
        CHECK(bindings[1].source_origin == PORT_ZW_SLOT_HAIR);
        CHECK(bindings[1].source_node == 0x49u);
        chain_plan.entries[1].node = 0x48u; /* duplicate output IDs must fail atomically */
        bindings[0].output_node = 0xa1u;
        binding_count = 99u;
        CHECK(!PortZwCompose_BuildChainBindings(&chain_plan, bindings, 4u, &binding_count));
        CHECK(binding_count == 0u && bindings[0].output_node == 0xa1u);
    }

    return 0;
}


static int test_rewrite_record_multiple_dma_packets(void) {
    unsigned char bytes[0x240u] = {0};
    PortZwModelInfo model;
    uint8_t keep[2] = {1u, 1u};
    void *rewritten = NULL;
    size_t rewritten_size = 0u;
    const unsigned record_offset = 0x90u;
    const unsigned first_tag = record_offset + PORT_ZW_MODEL_RECORD_DATA_OFFSET;
    const unsigned first_batch = first_tag + 8u;
    const unsigned second_tag = first_tag + 0xa0u;
    const unsigned second_batch = second_tag + 8u;
    const unsigned first_vertex = first_batch + 22u * 4u;
    const unsigned second_vertex = second_batch + 22u * 4u;
    const unsigned batch_words = 22u + 12u + 1u;

    memset(&model, 0, sizeof(model));
    model.record_count = 1u;
    model.batch_count = 2u;
    model.records[0].offset = record_offset;
    model.records[0].size = 0x1a0u;
    model.records[0].node = 48u;
    model.batches[0].record_index = 0u;
    model.batches[0].offset = first_batch;
    model.batches[0].vertex_offset = first_vertex;
    model.batches[0].vertex_count = 1u;
    model.batches[1].record_index = 0u;
    model.batches[1].offset = second_batch;
    model.batches[1].vertex_offset = second_vertex;
    model.batches[1].vertex_count = 1u;

    write_le32(bytes + record_offset, 0x1a0u);
    write_le32(bytes + first_tag, 0x10000009u);
    write_le32(bytes + second_tag, 0x60000009u);
    write_le32(bytes + first_batch, PORT_ZW_MODEL_VIF_BATCH);
    write_le32(bytes + first_batch + 13u * 4u, 1u);
    write_le32(bytes + first_batch + batch_words * 4u, PORT_ZW_MODEL_VIF_END);
    write_le32(bytes + second_batch, PORT_ZW_MODEL_VIF_BATCH);
    write_le32(bytes + second_batch + 13u * 4u, 1u);
    write_le32(bytes + second_batch + batch_words * 4u, PORT_ZW_MODEL_VIF_END);
    write_le_float(bytes + first_vertex, -2.0f);
    write_le_float(bytes + first_vertex + 4u, 1.0f);
    write_le_float(bytes + first_vertex + 8u, 0.0f);
    write_le_float(bytes + second_vertex, 2.0f);
    write_le_float(bytes + second_vertex + 4u, 5.0f);
    write_le_float(bytes + second_vertex + 8u, 4.0f);

    CHECK(PortZwCompose_RewriteRecordBatches(bytes, sizeof(bytes), &model, 0u,
                                              keep, 2u, &rewritten, &rewritten_size));
    CHECK(rewritten_size == 0x1a0u);
    CHECK((read_le32((const unsigned char *)rewritten + 0x60u) & 0xffffu) == 9u);
    CHECK((read_le32((const unsigned char *)rewritten + 0x100u) & 0xffffu) == 9u);
    CHECK((read_le32((const unsigned char *)rewritten + 0x100u) >> 28) == 6u);
    CHECK(read_le32((const unsigned char *)rewritten + 8u) == 2u);
    free(rewritten);
    rewritten = NULL;

    keep[0] = 0u;
    keep[1] = 1u;
    CHECK(PortZwCompose_RewriteRecordBatches(bytes, sizeof(bytes), &model, 0u,
                                              keep, 2u, &rewritten, &rewritten_size));
    CHECK(rewritten_size == 0x120u);
    CHECK((read_le32((const unsigned char *)rewritten + 0x60u) & 0xffffu) == 1u);
    CHECK((read_le32((const unsigned char *)rewritten + 0x60u) >> 28) == 1u);
    CHECK(read_le32((const unsigned char *)rewritten + 0x68u) == PORT_ZW_MODEL_VIF_END);
    CHECK((read_le32((const unsigned char *)rewritten + 0x80u) & 0xffffu) == 9u);
    CHECK((read_le32((const unsigned char *)rewritten + 0x80u) >> 28) == 6u);
    CHECK(read_le32((const unsigned char *)rewritten + 8u) == 1u);
    CHECK(read_le_float((const unsigned char *)rewritten + 0x40u) == 2.0f);
    CHECK(read_le_float((const unsigned char *)rewritten + 0x44u) == 5.0f);
    CHECK(read_le_float((const unsigned char *)rewritten + 0x48u) == 4.0f);
    free(rewritten);
    rewritten = NULL;

    keep[0] = 0u;
    keep[1] = 0u;
    CHECK(PortZwCompose_RewriteRecordBatches(bytes, sizeof(bytes), &model, 0u,
                                              keep, 2u, &rewritten, &rewritten_size));
    CHECK(rewritten_size == 0xa0u);
    CHECK((read_le32((const unsigned char *)rewritten + 0x60u) >> 28) == 1u);
    CHECK((read_le32((const unsigned char *)rewritten + 0x80u) >> 28) == 6u);
    CHECK(read_le32((const unsigned char *)rewritten + 0x68u) == PORT_ZW_MODEL_VIF_END);
    CHECK(read_le32((const unsigned char *)rewritten + 0x88u) == PORT_ZW_MODEL_VIF_END);
    CHECK(read_le32((const unsigned char *)rewritten + 8u) == 0u);
    free(rewritten);
    rewritten = NULL;

    /* A malformed later DMA packet must reject the complete rewrite. */
    {
        unsigned char snapshot[sizeof(bytes)];
        memcpy(snapshot, bytes, sizeof(snapshot));
        write_le32(bytes + second_tag, 0x6000ffffu);
        CHECK(!PortZwCompose_RewriteRecordBatches(bytes, sizeof(bytes), &model, 0u,
                                                   keep, 2u, &rewritten, &rewritten_size));
        CHECK(rewritten == NULL && rewritten_size == 0u);
        write_le32(bytes + second_tag, 0x60000009u);
        CHECK(memcmp(bytes, snapshot, sizeof(snapshot)) == 0);
    }
    return 0;
}



static int test_filtered_multi_origin_mesh_stream(void) {
    unsigned char body_bytes[0x320u] = {0};
    unsigned char hair_bytes[0x290u] = {0};
    PortZwModelInfo body_model, hair_model, output_model;
    PortZwComposeModelSource sources[PORT_ZW_TEXTURE_MAX_ORIGINS];
    PortZwComposeRecordPlan plan;
    PortZwComposeOverlayFilter filters[2];
    const uint32_t body_head_keys[2] = {0x00020001u, 0x00040003u};
    const float body_head_x[2] = {0.0f, 1.0f};
    const uint32_t chain_key[1] = {0x00020001u};
    const float chain_x[1] = {0.0f};
    const uint32_t hair_head_key[1] = {0x00020001u};
    const float hair_head_x[1] = {0.5f};
    void *stream = NULL;
    size_t stream_size = 0u;

    memset(&body_model, 0, sizeof(body_model));
    memset(&hair_model, 0, sizeof(hair_model));
    memset(&output_model, 0, sizeof(output_model));
    memset(sources, 0, sizeof(sources));
    memset(&plan, 0, sizeof(plan));
    write_le32(body_bytes, 0x6c646d70u);
    write_le32(body_bytes + 0x6cu, 0x90u);
    write_le32(hair_bytes, 0x6c646d70u);
    write_le32(hair_bytes + 0x6cu, 0x90u);
    body_model.records_offset = 0x90u;
    body_model.record_count = 2u;
    hair_model.records_offset = 0x90u;
    hair_model.record_count = 2u;

    {
        uint32_t size0 = write_test_mesh_record(body_bytes, 0x90u, &body_model,
            0u, 46u, -1, 0u, 0u, 0u, body_head_keys, body_head_x, 2u);
        uint32_t size1 = write_test_mesh_record(body_bytes, 0x90u + size0, &body_model,
            1u, 71u, 0, 1u, 2u, 1u, chain_key, chain_x, 1u);
        CHECK(0x90u + size0 + size1 == sizeof(body_bytes));
    }
    {
        uint32_t size0 = write_test_mesh_record(hair_bytes, 0x90u, &hair_model,
            0u, 46u, -1, 0u, 0u, 0u, hair_head_key, hair_head_x, 1u);
        uint32_t size1 = write_test_mesh_record(hair_bytes, 0x90u + size0, &hair_model,
            1u, 71u, 0, 1u, 2u, 1u, chain_key, chain_x, 1u);
        CHECK(0x90u + size0 + size1 == sizeof(hair_bytes));
    }

    sources[PORT_ZW_COMPOSE_BODY_ORIGIN].bytes = body_bytes;
    sources[PORT_ZW_COMPOSE_BODY_ORIGIN].size = sizeof(body_bytes);
    sources[PORT_ZW_COMPOSE_BODY_ORIGIN].model = &body_model;
    sources[PORT_ZW_SLOT_HAIR].bytes = hair_bytes;
    sources[PORT_ZW_SLOT_HAIR].size = sizeof(hair_bytes);
    sources[PORT_ZW_SLOT_HAIR].model = &hair_model;

    plan.record_count = 2u;
    plan.entries[0].header_origin = PORT_ZW_COMPOSE_BODY_ORIGIN;
    plan.entries[0].geometry_origin = PORT_ZW_COMPOSE_BODY_ORIGIN;
    plan.entries[0].skeleton_origin = PORT_ZW_COMPOSE_BODY_ORIGIN;
    plan.entries[0].parent_plan_index = -1;
    plan.entries[0].source_record_index = 0u;
    plan.entries[0].geometry_record_index = 0u;
    plan.entries[0].source_node = 46u;
    plan.entries[0].node = 46u;
    plan.entries[0].depth = 0u;
    plan.entries[0].flags = PORT_ZW_PLAN_HAS_MESH;

    plan.entries[1].header_origin = PORT_ZW_COMPOSE_BODY_ORIGIN;
    plan.entries[1].geometry_origin = PORT_ZW_SLOT_HAIR;
    plan.entries[1].skeleton_origin = PORT_ZW_COMPOSE_BODY_ORIGIN;
    plan.entries[1].parent_plan_index = -1;
    plan.entries[1].source_record_index = 0u;
    plan.entries[1].geometry_record_index = 0u;
    plan.entries[1].source_node = 46u;
    plan.entries[1].node = 46u;
    plan.entries[1].depth = 0u;
    plan.entries[1].flags = PORT_ZW_PLAN_HAS_MESH | PORT_ZW_PLAN_LAYER;

    CHECK(PortZwCompose_BuildOverlayFilters(&plan, filters, 2u));
    CHECK(filters[0].mode == 1u && filters[1].mode == 2u);
    CHECK(PortZwCompose_BuildMeshStreamFiltered(sources, &plan, filters, 2u,
                                                 &stream, &stream_size));
    CHECK(stream != NULL && stream_size == 0x2a0u);
    CHECK(PortZwModel_InspectMesh(stream, stream_size, &output_model));
    CHECK(output_model.record_count == 2u && output_model.batch_count == 2u);
    CHECK(output_model.records[0].size == 0x110u);
    CHECK(output_model.records[1].size == 0x100u);
    CHECK(output_model.batches[0].texture_key == 0x00040003u);
    CHECK(output_model.batches[1].texture_key == 0x00020001u);
    free(stream);
    return 0;
}

static int test_filter_empty_overlay_record(void) {
    unsigned char bytes[0x200u] = {0};
    PortZwModelInfo model;
    void *copy = NULL;
    size_t copy_size = 0u;
    uint32_t i;
    memset(&model, 0, sizeof(model));
    model.record_count = 1u;
    model.records[0].offset = 0x80u;
    model.records[0].size = 0x80u;
    for (i = 0u; i < model.records[0].size; ++i)
        bytes[model.records[0].offset + i] = (unsigned char)(i ^ 0x5au);
    CHECK(PortZwCompose_FilterAndRewriteOverlayRecord(bytes, sizeof(bytes), &model, 0u,
        1, NULL, 0u, NULL, 0.0f, &copy, &copy_size));
    CHECK(copy != NULL && copy_size == model.records[0].size);
    CHECK(memcmp(copy, bytes + model.records[0].offset, copy_size) == 0);
    free(copy);
    return 0;
}

static int test_collect_face_points(void) {
    unsigned char bytes[0x200] = {0};
    PortZwModelInfo model;
    float points[9] = {9.0f, 9.0f, 9.0f, 9.0f, 9.0f, 9.0f, 9.0f, 9.0f, 9.0f};
    size_t count = 77u;
    memset(&model, 0, sizeof(model));
    model.record_count = 2u;
    model.batch_count = 2u;
    set_record(&model, 0u, 47u, -1, 0u);
    set_record(&model, 1u, 48u, -1, 0u);
    model.batches[0].record_index = 0u;
    model.batches[0].vertex_offset = 0x100u;
    model.batches[0].vertex_count = 1u;
    model.batches[1].record_index = 1u;
    model.batches[1].vertex_offset = 0x130u;
    model.batches[1].vertex_count = 2u;
    write_le_float(bytes + 0x100u, 99.0f);
    write_le_float(bytes + 0x104u, 99.0f);
    write_le_float(bytes + 0x108u, 99.0f);
    write_le_float(bytes + 0x130u, 1.0f);
    write_le_float(bytes + 0x134u, 2.0f);
    write_le_float(bytes + 0x138u, 3.0f);
    write_le_float(bytes + 0x160u, 4.0f);
    write_le_float(bytes + 0x164u, 5.0f);
    write_le_float(bytes + 0x168u, 6.0f);
    CHECK(PortZwCompose_CollectFacePoints(bytes, sizeof(bytes), &model, points, 3u, &count));
    CHECK(count == 2u);
    CHECK(points[0] == 1.0f && points[1] == 2.0f && points[2] == 3.0f);
    CHECK(points[3] == 4.0f && points[4] == 5.0f && points[5] == 6.0f);
    points[0] = 9.0f;
    count = 77u;
    CHECK(!PortZwCompose_CollectFacePoints(bytes, sizeof(bytes), &model, points, 0u, &count));
    CHECK(count == 0u && points[0] == 9.0f);
    return 0;
}

static int test_hair_texture_key_collection(void) {
    PortZwModelInfo model;
    uint32_t keys[2] = {0xaaaaaaaau, 0xbbbbbbbbu};
    size_t count = 99u;
    memset(&model, 0, sizeof(model));
    model.record_count = 4u;
    model.batch_count = 4u;
    set_record(&model, 0u, 46u, -1, 0u);
    set_record(&model, 1u, 71u, 0, 1u);
    set_record(&model, 2u, 48u, -1, 0u);
    set_record(&model, 3u, 20u, -1, 0u);
    model.batches[0].record_index = 1u;
    model.batches[0].texture_key = 0x111u;
    model.batches[1].record_index = 1u;
    model.batches[1].texture_key = 0x222u;
    model.batches[2].record_index = 2u;
    model.batches[2].texture_key = 0x111u;
    model.batches[3].record_index = 3u;
    model.batches[3].texture_key = 0x333u;
    CHECK(PortZwCompose_CollectHairTextureKeys(&model, keys, 2u, &count));
    CHECK(count == 1u && keys[0] == 0x222u);
    keys[0] = 0xaaaaaaaau;
    count = 77u;
    CHECK(!PortZwCompose_CollectHairTextureKeys(&model, keys, 0u, &count));
    CHECK(count == 0u && keys[0] == 0xaaaaaaaau);
    return 0;
}

static int test_overlay_batch_filter(void) {
    unsigned char bytes[0x240] = {0};
    PortZwModelInfo model;
    uint32_t hair_keys[1] = {0x111u};
    float face[3] = {0.0f, 0.0f, 0.0f};
    uint8_t keep[3] = {9u, 9u, 9u};
    memset(&model, 0, sizeof(model));
    model.record_count = 1u;
    model.batch_count = 3u;
    model.batches[0].record_index = 0u;
    model.batches[0].vertex_offset = 0x100u;
    model.batches[0].vertex_count = 2u;
    model.batches[0].texture_key = 0x111u;
    model.batches[1].record_index = 0u;
    model.batches[1].vertex_offset = 0x160u;
    model.batches[1].vertex_count = 2u;
    model.batches[1].texture_key = 0x222u;
    model.batches[2].record_index = 0u;
    model.batches[2].vertex_offset = 0x1c0u;
    model.batches[2].vertex_count = 2u;
    model.batches[2].texture_key = 0x222u;
    write_le_float(bytes + 0x100u, 0.01f);
    write_le_float(bytes + 0x104u, 0.0f);
    write_le_float(bytes + 0x108u, 0.0f);
    write_le_float(bytes + 0x130u, 0.02f);
    write_le_float(bytes + 0x134u, 0.0f);
    write_le_float(bytes + 0x138u, 0.0f);
    write_le_float(bytes + 0x160u, 0.01f);
    write_le_float(bytes + 0x164u, 0.0f);
    write_le_float(bytes + 0x168u, 0.0f);
    write_le_float(bytes + 0x190u, 0.02f);
    write_le_float(bytes + 0x194u, 0.0f);
    write_le_float(bytes + 0x198u, 0.0f);
    write_le_float(bytes + 0x1c0u, 1.0f);
    write_le_float(bytes + 0x1c4u, 0.0f);
    write_le_float(bytes + 0x1c8u, 0.0f);
    write_le_float(bytes + 0x1f0u, 1.1f);
    write_le_float(bytes + 0x1f4u, 0.0f);
    write_le_float(bytes + 0x1f8u, 0.0f);

    CHECK(PortZwCompose_FilterOverlayBatches(bytes, sizeof(bytes), &model, 0u, 0,
                                               hair_keys, 1u, face, 1u, 0.25f,
                                               keep, 3u));
    CHECK(keep[0] == 0u && keep[1] == 0u && keep[2] == 1u);
    CHECK(PortZwCompose_FilterOverlayBatches(bytes, sizeof(bytes), &model, 0u, 1,
                                               hair_keys, 1u, NULL, 0u, 0.0f,
                                               keep, 3u));
    CHECK(keep[0] == 0u && keep[1] == 1u && keep[2] == 1u);
    CHECK(PortZwCompose_FilterOverlayBatches(bytes, sizeof(bytes), &model, 0u, 2,
                                               hair_keys, 1u, NULL, 0u, 0.0f,
                                               keep, 3u));
    CHECK(keep[0] == 1u && keep[1] == 0u && keep[2] == 0u);
    keep[0] = keep[1] = keep[2] = 7u;
    CHECK(!PortZwCompose_FilterOverlayBatches(bytes, sizeof(bytes), &model, 0u, 2,
                                                hair_keys, 1u, face, 1u, -1.0f,
                                                keep, 3u));
    CHECK(keep[0] == 7u && keep[1] == 7u && keep[2] == 7u);
    return 0;
}

int main(void) {
    CHECK(test_rewrite_record_batches() == 0);
    CHECK(test_rewrite_record_multiple_dma_packets() == 0);
    CHECK(test_filter_empty_overlay_record() == 0);
    CHECK(test_filtered_multi_origin_mesh_stream() == 0);
    CHECK(test_collect_face_points() == 0);

    CHECK(test_hair_texture_key_collection() == 0);

    CHECK(test_overlay_batch_filter() == 0);

    static const struct {
        uint16_t node;
        int slot;
    } slots[] = {
        {46, PORT_ZW_SLOT_HEAD}, {47, PORT_ZW_SLOT_HEAD}, {48, PORT_ZW_SLOT_FACE},
        {17, PORT_ZW_SLOT_CHEST}, {18, PORT_ZW_SLOT_CHEST}, {32, PORT_ZW_SLOT_CHEST},
        {16, PORT_ZW_SLOT_WAIST}, {19, PORT_ZW_SLOT_UPPER_ARMS}, {33, PORT_ZW_SLOT_UPPER_ARMS},
        {20, PORT_ZW_SLOT_FOREARMS}, {34, PORT_ZW_SLOT_FOREARMS},
        {8, PORT_ZW_SLOT_HIPS}, {9, PORT_ZW_SLOT_HIPS}, {12, PORT_ZW_SLOT_HIPS}, {13, PORT_ZW_SLOT_HIPS},
        {10, PORT_ZW_SLOT_SHINS}, {14, PORT_ZW_SLOT_SHINS}, {11, PORT_ZW_SLOT_FEET}, {15, PORT_ZW_SLOT_FEET},
        {21, PORT_ZW_SLOT_HANDS}, {31, PORT_ZW_SLOT_HANDS}, {35, PORT_ZW_SLOT_HANDS}, {45, PORT_ZW_SLOT_HANDS},
        {0, -1}, {7, -1}, {49, -1}, {161, -1}
    };
    PortZwModelInfo model;
    PortZwModelInfo body;
    PortZwModelInfo donor;
    PortZwSkeletonInfo skeleton;
    PortZwPartFit fit;
    PortZwBatchFit prepared;
    PortZwComposeDonor donors[PORT_ZW_SLOT_COUNT];
    PortZwNodeSource node_source;
    PortZwComposeRecordPlan record_plan;
    uint32_t i;

    for (i = 0; i < sizeof(slots) / sizeof(slots[0]); ++i) {
        CHECK(PortZwCompose_SlotForNode(slots[i].node) == slots[i].slot);
    }
    CHECK(PORT_ZW_COMPOSE_LAYER_ORIGIN_BASE == 12);
    CHECK(PORT_ZW_COMPOSE_BODY_ORIGIN == 24);
    CHECK(PORT_ZW_COMPOSE_EXTRA_LAYER_ORIGIN_BASE == 25);
    CHECK(PORT_ZW_COMPOSE_SHADE_ORIGIN == 29);
    CHECK(PortZwCompose_IsHeadNode(46));
    CHECK(PortZwCompose_IsHeadNode(47));
    CHECK(PortZwCompose_IsHeadNode(48));
    CHECK(!PortZwCompose_IsHeadNode(49));

    memset(&model, 0, sizeof(model));
    model.record_count = 13;
    set_record(&model, 0, 46, -1, 0);
    set_record(&model, 1, 71, 0, 1);
    set_record(&model, 2, 72, 1, 2);
    set_record(&model, 3, 111, 0, 1);
    set_record(&model, 4, 16, -1, 0);
    set_record(&model, 5, 90, 4, 1);
    set_record(&model, 6, 18, -1, 0);
    set_record(&model, 7, 91, 6, 1);
    set_record(&model, 8, 92, 7, 2);
    set_record(&model, 9, 8, -1, 0);
    set_record(&model, 10, 93, 9, 1);
    set_record(&model, 11, 5, -1, 0);
    set_record(&model, 12, 94, 11, 1);

    CHECK(PortZwCompose_ChainSlotForRecord(&model, 2) == PORT_ZW_SLOT_HAIR);
    CHECK(PortZwCompose_ChainPartForRecord(&model, 2) == -1);
    CHECK(PortZwCompose_ChainSlotForRecord(&model, 3) == PORT_ZW_SLOT_EXTRAS);
    CHECK(PortZwCompose_ChainPartForRecord(&model, 3) == -1);
    CHECK(PortZwCompose_ChainSlotForRecord(&model, 5) == PORT_ZW_SLOT_EXTRAS);
    CHECK(PortZwCompose_ChainPartForRecord(&model, 5) == PORT_ZW_SLOT_WAIST);
    CHECK(PortZwCompose_ChainSlotForRecord(&model, 8) == PORT_ZW_SLOT_EXTRAS);
    CHECK(PortZwCompose_ChainPartForRecord(&model, 8) == PORT_ZW_SLOT_CHEST);
    CHECK(PortZwCompose_ChainSlotForRecord(&model, 10) == PORT_ZW_SLOT_EXTRAS);
    CHECK(PortZwCompose_ChainPartForRecord(&model, 10) == PORT_ZW_SLOT_HIPS);
    CHECK(PortZwCompose_ChainSlotForRecord(&model, 12) == PORT_ZW_SLOT_EXTRAS);
    CHECK(PortZwCompose_ChainPartForRecord(&model, 12) == PORT_ZW_SLOT_WAIST);
    CHECK(PortZwCompose_ChainSlotForRecord(&model, 0) == -1);
    CHECK(PortZwCompose_ChainPartForRecord(&model, 99) == -1);

    model.records[2].parent = 99;
    CHECK(PortZwCompose_ChainSlotForRecord(&model, 2) == -1);
    model.records[2].parent = 1;
    model.records[1].parent = 2; /* malformed cycle / non-parent-first link */
    CHECK(PortZwCompose_ChainSlotForRecord(&model, 2) == -1);
    model.records[1].parent = 0;

    memset(donors, 0, sizeof(donors));
    CHECK(PortZwCompose_ShouldKeepBodyChain(&model, 2, donors));
    CHECK(PortZwCompose_ShouldKeepBodyChain(&model, 5, donors));
    CHECK(PortZwCompose_ShouldIncludeDonorChain(&model, 2, PORT_ZW_SLOT_HAIR, 0, 0, donors));
    CHECK(!PortZwCompose_ShouldIncludeDonorChain(&model, 2, PORT_ZW_SLOT_EXTRAS, 0, 0, donors));
    CHECK(PortZwCompose_ShouldIncludeDonorChain(&model, 3, PORT_ZW_SLOT_EXTRAS, 0, 0, donors));
    CHECK(PortZwCompose_ShouldIncludeDonorChain(&model, 5, PORT_ZW_SLOT_EXTRAS, 0, 0, donors));
    CHECK(PortZwCompose_ShouldIncludeDonorChain(&model, 5, PORT_ZW_SLOT_WAIST, 0, 0, donors));
    CHECK(PortZwCompose_ShouldIncludeDonorChain(&model, 8, PORT_ZW_SLOT_CHEST, 0, 0, donors));
    CHECK(!PortZwCompose_ShouldIncludeDonorChain(&model, 8, PORT_ZW_SLOT_CHEST, 1, 0, donors));
    CHECK(PortZwCompose_ShouldIncludeDonorChain(&model, 10, PORT_ZW_SLOT_EXTRAS, 1, 1, donors));
    CHECK(!PortZwCompose_ShouldIncludeDonorChain(&model, 8, PORT_ZW_SLOT_EXTRAS, 1, 1, donors));

    /* Layer-owned hair chains are imported under the mapped body head, with their own origin. */
    {
        PortZwModelInfo chain_body, chain_layer;
        PortZwComposeExtraLayer extras[PORT_ZW_COMPOSE_EXTRA_LAYER_COUNT] = {{0}};
        memset(&chain_body, 0, sizeof(chain_body));
        chain_body.record_count = 1u;
        set_record(&chain_body, 0u, 46u, -1, 0u);
        chain_body.records[0].size = 0x80u;
        memset(&chain_layer, 0, sizeof(chain_layer));
        chain_layer.record_count = 3u;
        set_record(&chain_layer, 0u, 46u, -1, 0u);
        set_record(&chain_layer, 1u, 71u, 0, 1u);
        set_record(&chain_layer, 2u, 72u, 1, 2u);
        chain_layer.records[0].size = 0x40u;
        chain_layer.records[1].size = 0x80u;
        chain_layer.records[2].size = 0x80u;
        extras[0].model = &chain_layer;
        extras[0].selected = 1;
        extras[0].slot = PORT_ZW_SLOT_HAIR;
        CHECK(PortZwCompose_BuildRecordPlanEx(&chain_body, NULL, extras, &record_plan));
        CHECK(record_plan.record_count == 3u);
        CHECK(record_plan.entries[1].node == 71u && record_plan.entries[1].parent_plan_index == 0);
        CHECK(record_plan.entries[1].header_origin == PORT_ZW_COMPOSE_EXTRA_LAYER_ORIGIN_BASE);
        CHECK(record_plan.entries[1].geometry_origin == PORT_ZW_COMPOSE_EXTRA_LAYER_ORIGIN_BASE);
        CHECK((record_plan.entries[1].flags & PORT_ZW_PLAN_CHAIN) != 0u);
        CHECK(record_plan.entries[2].node == 72u && record_plan.entries[2].parent_plan_index == 1);

        memset(donors, 0, sizeof(donors));
        donors[PORT_ZW_SLOT_HAIR].layer_model = &chain_layer;
        donors[PORT_ZW_SLOT_HAIR].layer_selected = 1;
        CHECK(PortZwCompose_BuildRecordPlan(&chain_body, donors, &record_plan));
        CHECK(record_plan.record_count == 3u);
        CHECK(record_plan.entries[1].node == 71u);
        CHECK(record_plan.entries[1].header_origin ==
              PORT_ZW_COMPOSE_LAYER_ORIGIN_BASE + PORT_ZW_SLOT_HAIR);
        CHECK(record_plan.entries[1].geometry_origin ==
              PORT_ZW_COMPOSE_LAYER_ORIGIN_BASE + PORT_ZW_SLOT_HAIR);
        CHECK(record_plan.entries[2].node == 72u && record_plan.entries[2].parent_plan_index == 1);
    }

    /* Hair-slot skull/head/face meshes are imported as hair-only sibling layers. */
    {
        PortZwModelInfo head_body, hair_model;
        PortZwComposeOverlayFilter filters[PORT_ZW_COMPOSE_MAX_PLAN_RECORDS];
        memset(&head_body, 0, sizeof(head_body));
        head_body.record_count = 3u;
        set_record(&head_body, 0u, 46u, -1, 0u);
        set_record(&head_body, 1u, 47u, 0, 1u);
        set_record(&head_body, 2u, 48u, 1, 2u);
        memset(&hair_model, 0, sizeof(hair_model));
        hair_model.record_count = 3u;
        set_record(&hair_model, 0u, 46u, -1, 0u);
        set_record(&hair_model, 1u, 47u, 0, 1u);
        set_record(&hair_model, 2u, 48u, 1, 2u);
        for (i = 0; i < 3u; ++i) {
            head_body.records[i].size = 0x80u;
            hair_model.records[i].size = 0x80u;
        }
        memset(donors, 0, sizeof(donors));
        donors[PORT_ZW_SLOT_HAIR].selected = 1;
        donors[PORT_ZW_SLOT_HAIR].model = &hair_model;
        donors[PORT_ZW_SLOT_HAIR].layer_selected = 1;
        donors[PORT_ZW_SLOT_HAIR].layer_model = &hair_model;
        CHECK(PortZwCompose_BuildRecordPlan(&head_body, donors, &record_plan));
        CHECK(record_plan.record_count == 9u);
        {
            uint32_t layer_nodes = 0u, primary_nodes = 0u, entry_index;
            int layer_index[3] = {-1, -1, -1};
            int primary_index[3] = {-1, -1, -1};
            for (entry_index = 0u; entry_index < record_plan.record_count; ++entry_index) {
                const PortZwComposeRecordPlanEntry *entry = &record_plan.entries[entry_index];
                uint32_t slot_index = entry->node == 46u ? 0u :
                                      entry->node == 47u ? 1u :
                                      entry->node == 48u ? 2u : 3u;
                uint32_t bit = slot_index < 3u ? (1u << slot_index) : 0u;
                if (bit == 0u) continue;
                if (entry->geometry_origin ==
                    PORT_ZW_COMPOSE_LAYER_ORIGIN_BASE + PORT_ZW_SLOT_HAIR) {
                    layer_nodes |= bit;
                    layer_index[slot_index] = (int)entry_index;
                }
                if (entry->geometry_origin == PORT_ZW_SLOT_HAIR) {
                    primary_nodes |= bit;
                    primary_index[slot_index] = (int)entry_index;
                }
            }
            CHECK(layer_nodes == 7u && primary_nodes == 7u);
            /* Plan indices are deliberately resolved from node and origin identity. */
            CHECK(layer_index[1] >= 0 && layer_index[2] >= 0 && primary_index[0] >= 0);
            CHECK(record_plan.entries[layer_index[1]].parent_plan_index == 0 &&
                  record_plan.entries[layer_index[1]].depth == 1u);
            CHECK(record_plan.entries[layer_index[2]].parent_plan_index == 1 &&
                  record_plan.entries[layer_index[2]].depth == 2u);
            CHECK(record_plan.entries[primary_index[0]].parent_plan_index == -1 &&
                  record_plan.entries[primary_index[0]].depth == 0u);
        }
        CHECK(PortZwCompose_BuildOverlayFilters(&record_plan, filters,
                                                 PORT_ZW_COMPOSE_MAX_PLAN_RECORDS));
        for (i = 0u; i < record_plan.record_count; ++i) {
            const PortZwComposeRecordPlanEntry *entry = &record_plan.entries[i];
            float expected_threshold;
            if (entry->geometry_origin == PORT_ZW_COMPOSE_BODY_ORIGIN) {
                CHECK(filters[i].mode == 1u);
                continue;
            }
            CHECK(filters[i].mode == 2u);
            expected_threshold = entry->geometry_origin ==
                PORT_ZW_COMPOSE_LAYER_ORIGIN_BASE + PORT_ZW_SLOT_HAIR ? 0.25f : 0.0f;
            CHECK(filters[i].face_threshold == expected_threshold);
            CHECK(filters[i].face_threshold >= 0.0f);
        }
    }

    memset(donors, 0, sizeof(donors));
    donors[PORT_ZW_SLOT_HAIR].selected = 1;
    CHECK(!PortZwCompose_ShouldKeepBodyChain(&model, 2, donors));
    CHECK(PortZwCompose_ShouldKeepBodyChain(&model, 3, donors));
    donors[PORT_ZW_SLOT_HAIR].selected = 0;
    donors[PORT_ZW_SLOT_CHEST].selected = 1;
    CHECK(!PortZwCompose_ShouldKeepBodyChain(&model, 8, donors));
    CHECK(!PortZwCompose_ShouldIncludeDonorChain(&model, 8, PORT_ZW_SLOT_EXTRAS, 0, 0, donors));
    CHECK(PortZwCompose_ShouldKeepBodyChain(&model, 5, donors));
    donors[PORT_ZW_SLOT_CHEST].selected = 0;
    donors[PORT_ZW_SLOT_WAIST].selected = 1;
    CHECK(!PortZwCompose_ShouldKeepBodyChain(&model, 5, donors));
    CHECK(!PortZwCompose_ShouldIncludeDonorChain(&model, 5, PORT_ZW_SLOT_EXTRAS, 0, 0, donors));

    memset(&body, 0, sizeof(body));
    body.record_count = 5u;
    set_record(&body, 0u, 16u, -1, 0u);
    set_record(&body, 1u, 46u, 0, 1u);
    set_record(&body, 2u, 71u, 1, 2u);
    set_record(&body, 3u, 80u, 0, 1u);
    set_record(&body, 4u, 17u, 0, 1u);
    for (i = 0; i < body.record_count; ++i) body.records[i].size = 0x80u;
    memset(&donor, 0, sizeof(donor));
    donor.record_count = 2u;
    set_record(&donor, 0u, 46u, -1, 0u);
    set_record(&donor, 1u, 80u, 0, 1u);
    donor.records[0].size = 0x40u;
    donor.records[1].size = 0x80u;
    memset(donors, 0, sizeof(donors));
    donors[PORT_ZW_SLOT_HAIR].selected = 1;
    donors[PORT_ZW_SLOT_HAIR].model = &donor;
    donors[PORT_ZW_SLOT_CHEST].selected = 1;
    donors[PORT_ZW_SLOT_CHEST].empty = 1;
    CHECK(PortZwCompose_BuildRecordPlan(&body, donors, &record_plan));
    CHECK(record_plan.record_count == 5u);
    CHECK(record_plan.entries[0].node == 16u && record_plan.entries[1].node == 46u);
    CHECK(record_plan.entries[2].node == 71u);
    CHECK(record_plan.entries[2].source_node == 80u);
    CHECK(record_plan.entries[2].source_record_index == 1u);
    CHECK(record_plan.entries[2].geometry_record_index == 1u);
    CHECK(record_plan.entries[2].header_origin == PORT_ZW_SLOT_HAIR);
    CHECK(record_plan.entries[2].geometry_origin == PORT_ZW_SLOT_HAIR);
    CHECK(record_plan.entries[2].parent_plan_index == 1);
    CHECK(record_plan.entries[2].skeleton_origin == PORT_ZW_COMPOSE_BODY_ORIGIN);
    CHECK((record_plan.entries[2].flags & (PORT_ZW_PLAN_CHAIN | PORT_ZW_PLAN_HAS_MESH)) ==
          (PORT_ZW_PLAN_CHAIN | PORT_ZW_PLAN_HAS_MESH));
    CHECK(record_plan.entries[3].node == 80u);
    CHECK(record_plan.entries[3].header_origin == PORT_ZW_COMPOSE_BODY_ORIGIN);
    CHECK(record_plan.entries[3].parent_plan_index == 0);
    CHECK(record_plan.entries[4].node == 17u);
    CHECK(record_plan.entries[4].geometry_origin == PORT_ZW_SLOT_CHEST);
    CHECK(record_plan.entries[4].geometry_record_index == UINT16_MAX);
    CHECK(record_plan.entries[4].skeleton_origin == PORT_ZW_COMPOSE_BODY_ORIGIN);
    CHECK((record_plan.entries[4].flags & PORT_ZW_PLAN_HAS_MESH) == 0u);

    /* A visual overlay is a sibling after the complete body subtree, retaining the body's node ID. */
    {
        PortZwModelInfo layer_model;
        memset(&body, 0, sizeof(body));
        body.record_count = 4u;
        set_record(&body, 0u, 16u, -1, 0u);
        set_record(&body, 1u, 17u, 0, 1u);
        set_record(&body, 2u, 18u, 1, 2u);
        set_record(&body, 3u, 8u, -1, 0u);
        for (i = 0; i < body.record_count; ++i) body.records[i].size = 0x80u;
        memset(&layer_model, 0, sizeof(layer_model));
        layer_model.record_count = 1u;
        set_record(&layer_model, 0u, 17u, -1, 0u);
        layer_model.records[0].size = 0x80u;
        memset(donors, 0, sizeof(donors));
        donors[PORT_ZW_SLOT_CHEST].layer_selected = 1;
        donors[PORT_ZW_SLOT_CHEST].layer_model = &layer_model;
        CHECK(PortZwCompose_BuildRecordPlan(&body, donors, &record_plan));
        CHECK(record_plan.record_count == 5u);
        CHECK(record_plan.entries[0].node == 16u);
        CHECK(record_plan.entries[1].node == 17u && record_plan.entries[1].depth == 1u);
        CHECK(record_plan.entries[2].node == 18u && record_plan.entries[2].depth == 2u);
        CHECK(record_plan.entries[3].node == 17u && record_plan.entries[3].depth == 1u);
        CHECK(record_plan.entries[3].parent_plan_index == 0);
        CHECK(record_plan.entries[3].header_origin == PORT_ZW_COMPOSE_BODY_ORIGIN);
        CHECK(record_plan.entries[3].geometry_origin == PORT_ZW_COMPOSE_LAYER_ORIGIN_BASE + PORT_ZW_SLOT_CHEST);
        CHECK(record_plan.entries[3].geometry_record_index == 0u);
        CHECK((record_plan.entries[3].flags & (PORT_ZW_PLAN_HAS_MESH | PORT_ZW_PLAN_LAYER)) ==
              (PORT_ZW_PLAN_HAS_MESH | PORT_ZW_PLAN_LAYER));
        CHECK(record_plan.entries[4].node == 8u && record_plan.entries[4].parent_plan_index == -1);

        /* The emitted overlay must follow the whole node subtree and retain its layer origin. */
        {
            unsigned char body_bytes[0x1d0u] = {0};
            unsigned char layer_bytes[0x110u] = {0};
            PortZwModelInfo parsed;
            PortZwComposeModelSource sources[PORT_ZW_TEXTURE_MAX_ORIGINS];
            void *mesh = NULL;
            size_t mesh_size = 0u;
            uint32_t offsets[4] = {0x90u, 0xd0u, 0x150u, 0x190u};
            write_le32(body_bytes, 0x6c646d70u);
            write_le32(body_bytes + 0x6cu, 0x90u);
            write_le32(layer_bytes, 0x6c646d70u);
            write_le32(layer_bytes + 0x6cu, 0x90u);
            body.records_offset = 0x90u;
            layer_model.records_offset = 0x90u;
            for (i = 0; i < 4u; ++i) {
                body.records[i].offset = offsets[i];
                body.records[i].size = i == 1u ? 0x80u : 0x40u;
                write_le32(body_bytes + offsets[i], body.records[i].size);
            }
            layer_model.records[0].offset = 0x90u;
            layer_model.records[0].size = 0x80u;
            write_le32(layer_bytes + 0x90u, 0x80u);
            write_le_float(layer_bytes + 0x90u + 0x10u, 9.0f);
            memset(sources, 0, sizeof(sources));
            sources[PORT_ZW_COMPOSE_BODY_ORIGIN].bytes = body_bytes;
            sources[PORT_ZW_COMPOSE_BODY_ORIGIN].size = sizeof(body_bytes);
            sources[PORT_ZW_COMPOSE_BODY_ORIGIN].model = &body;
            sources[PORT_ZW_COMPOSE_LAYER_ORIGIN_BASE + PORT_ZW_SLOT_CHEST].bytes = layer_bytes;
            sources[PORT_ZW_COMPOSE_LAYER_ORIGIN_BASE + PORT_ZW_SLOT_CHEST].size = sizeof(layer_bytes);
            sources[PORT_ZW_COMPOSE_LAYER_ORIGIN_BASE + PORT_ZW_SLOT_CHEST].model = &layer_model;
            CHECK(PortZwCompose_BuildMeshStream(sources, &record_plan, &mesh, &mesh_size));
            CHECK(mesh_size == 0x250u);
            CHECK(read_le32((const unsigned char *)mesh + 8u) == 5u);
            CHECK(read_le32((const unsigned char *)mesh + 0x190u) == 0x80u);
            CHECK(read_le32((const unsigned char *)mesh + 0x190u + 0x0au) == 17u);
            CHECK(read_le_float((const unsigned char *)mesh + 0x190u + 0x10u) == 9.0f);
            CHECK(PortZwModel_InspectMesh(mesh, mesh_size, &parsed));
            CHECK(parsed.record_count == 5u && parsed.records[3].node == 17u);
            free(mesh);

            /* The four extended origins use the same sibling geometry path and independent source bank. */
            {
                PortZwComposeExtraLayer extras[PORT_ZW_COMPOSE_EXTRA_LAYER_COUNT] = {{0}};
                donors[PORT_ZW_SLOT_CHEST].layer_selected = 0;
                extras[0].model = &layer_model;
                extras[0].selected = 1;
                extras[0].slot = PORT_ZW_SLOT_CHEST;
                extras[0].tail = 0;
                CHECK(PortZwCompose_BuildRecordPlanEx(&body, donors, extras, &record_plan));
                CHECK(record_plan.record_count == 5u);
                CHECK(record_plan.entries[3].geometry_origin == PORT_ZW_COMPOSE_EXTRA_LAYER_ORIGIN_BASE);
                CHECK(record_plan.entries[3].node == 17u && record_plan.entries[3].parent_plan_index == 0);
                sources[PORT_ZW_COMPOSE_EXTRA_LAYER_ORIGIN_BASE].bytes = layer_bytes;
                sources[PORT_ZW_COMPOSE_EXTRA_LAYER_ORIGIN_BASE].size = sizeof(layer_bytes);
                sources[PORT_ZW_COMPOSE_EXTRA_LAYER_ORIGIN_BASE].model = &layer_model;
                CHECK(PortZwCompose_BuildMeshStream(sources, &record_plan, &mesh, &mesh_size));
                CHECK(mesh_size == 0x250u);
                CHECK(read_le32((const unsigned char *)mesh + 0x190u + 0x0au) == 17u);
                CHECK(PortZwModel_InspectMesh(mesh, mesh_size, &parsed));
                CHECK(parsed.record_count == 5u && parsed.records[3].node == 17u);
                free(mesh);
                mesh = NULL;
            }
        }
    }

    memset(&body, 0, sizeof(body));
    body.record_count = 3u;
    set_record(&body, 0u, 16u, -1, 0u);
    set_record(&body, 1u, 0x40u, 0, 1u);
    set_record(&body, 2u, 17u, 0, 1u);
    body.records[0].size = 0x80u;
    body.records[1].size = 0x80u;
    body.records[2].size = 0x80u;
    memset(&donor, 0, sizeof(donor));
    donor.record_count = 2u;
    set_record(&donor, 0u, 16u, -1, 0u);
    set_record(&donor, 1u, 0x40u, 0, 1u);
    donor.records[0].size = 0x40u;
    donor.records[1].size = 0x80u;
    memset(donors, 0, sizeof(donors));
    donors[PORT_ZW_SLOT_EXTRAS].selected = 1;
    donors[PORT_ZW_SLOT_EXTRAS].model = &donor;
    CHECK(PortZwCompose_BuildRecordPlan(&body, donors, &record_plan));
    CHECK(record_plan.record_count == 3u);
    CHECK(record_plan.entries[0].node == 16u);
    CHECK(record_plan.entries[1].node == 0x40u);
    CHECK(record_plan.entries[1].header_origin == PORT_ZW_SLOT_EXTRAS);
    CHECK(record_plan.entries[1].geometry_origin == PORT_ZW_SLOT_EXTRAS);
    CHECK(record_plan.entries[1].skeleton_origin == PORT_ZW_COMPOSE_BODY_ORIGIN);
    CHECK((record_plan.entries[1].flags & (PORT_ZW_PLAN_HAS_MESH | PORT_ZW_PLAN_SPECIAL_OBJECT)) ==
          (PORT_ZW_PLAN_HAS_MESH | PORT_ZW_PLAN_SPECIAL_OBJECT));
    CHECK(record_plan.entries[1].parent_plan_index == 0);
    CHECK(record_plan.entries[2].node == 17u && record_plan.entries[2].parent_plan_index == 0);

    memset(&model, 0, sizeof(model));
    model.record_count = 14;
    {
        static const uint16_t nodes[14] = {16, 46, 9, 10, 11, 13, 14, 15, 19, 33, 20, 21, 34, 35};
        static const float points[14][3] = {
            {0.0f, 0.0f, 0.0f}, {0.0f, 10.0f, 0.0f}, {1.0f, 0.0f, 0.0f},
            {1.0f, 5.0f, 0.0f}, {1.0f, 10.0f, 0.0f}, {-1.0f, 0.0f, 0.0f},
            {-1.0f, 5.0f, 0.0f}, {-1.0f, 10.0f, 0.0f}, {2.0f, 10.0f, 0.0f},
            {-2.0f, 10.0f, 0.0f}, {3.0f, 10.0f, 0.0f}, {4.0f, 10.0f, 0.0f},
            {-3.0f, 10.0f, 0.0f}, {-4.0f, 10.0f, 0.0f}
        };
        for (i = 0; i < 14u; ++i) {
            set_record(&model, i, nodes[i], -1, 0);
            memcpy(model.records[i].pivot_a, points[i], sizeof(points[i]));
        }
    }
    CHECK(PortZwCompose_ExtractSkeleton(&model, &skeleton));
    CHECK(skeleton.segment_count == 11u);
    CHECK(skeleton.segments[0].start[0] == 0.0f && skeleton.segments[0].end[1] == 10.0f);
    CHECK(skeleton.segments[7].start[0] == 2.0f && skeleton.segments[7].end[0] == 3.0f);
    model.record_count = 13; /* without node 35, the final segment is omitted */
    CHECK(PortZwCompose_ExtractSkeleton(&model, &skeleton));
    CHECK(skeleton.segment_count == 10u);

    memset(&body, 0, sizeof(body));
    memset(&donor, 0, sizeof(donor));
    body.record_count = donor.record_count = 9;
    {
        static const uint16_t nodes[9] = {16, 46, 19, 20, 8, 12, 17, 18, 32};
        static const float body_points[9][3] = {
            {0.0f, 0.0f, 0.0f}, {0.0f, 6.0f, 0.0f}, {0.0f, 10.0f, 0.0f},
            {0.0f, 14.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f},
            {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}
        };
        static const float donor_points[9][3] = {
            {0.0f, 0.0f, 0.0f}, {0.0f, 5.0f, 0.0f}, {2.0f, 10.0f, 0.0f},
            {4.0f, 10.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f},
            {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}
        };
        for (i = 0; i < 9u; ++i) {
            set_record(&body, i, nodes[i], -1, 0);
            set_record(&donor, i, nodes[i], -1, 0);
            body.records[i].size = donor.records[i].size = 0x60u;
            memcpy(body.records[i].pivot_a, body_points[i], sizeof(body_points[i]));
            memcpy(donor.records[i].pivot_a, donor_points[i], sizeof(donor_points[i]));
            if (nodes[i] == 8u || nodes[i] == 12u || nodes[i] == 16u ||
                nodes[i] == 17u || nodes[i] == 18u || nodes[i] == 32u) {
                body.records[i].bounds_half_size[0] = 2.0f;
                body.records[i].bounds_half_size[1] = 1.0f;
                body.records[i].bounds_half_size[2] = 2.0f;
                donor.records[i].bounds_half_size[0] = 1.0f;
                donor.records[i].bounds_half_size[1] = 1.0f;
                donor.records[i].bounds_half_size[2] = 1.0f;
            }
        }
    }
    memset(donors, 0, sizeof(donors));
    CHECK(PortZwCompose_ResolveBodyNode(&body, 19, donors, &node_source));
    CHECK(node_source.slot == PORT_ZW_SLOT_UPPER_ARMS);
    CHECK(node_source.geometry_origin == PORT_ZW_COMPOSE_BODY_ORIGIN);
    CHECK(node_source.skeleton_origin == PORT_ZW_COMPOSE_BODY_ORIGIN && node_source.has_mesh_record);
    donors[PORT_ZW_SLOT_UPPER_ARMS].selected = 1;
    donors[PORT_ZW_SLOT_UPPER_ARMS].model = &donor;
    CHECK(PortZwCompose_ResolveBodyNode(&body, 19, donors, &node_source));
    CHECK(node_source.geometry_origin == PORT_ZW_SLOT_UPPER_ARMS);
    CHECK(node_source.skeleton_origin == PORT_ZW_SLOT_UPPER_ARMS && node_source.has_mesh_record);
    donors[PORT_ZW_SLOT_UPPER_ARMS].empty = 1;
    donors[PORT_ZW_SLOT_UPPER_ARMS].model = NULL;
    CHECK(PortZwCompose_ResolveBodyNode(&body, 19, donors, &node_source));
    CHECK(node_source.geometry_origin == PORT_ZW_SLOT_UPPER_ARMS);
    CHECK(node_source.skeleton_origin == PORT_ZW_COMPOSE_BODY_ORIGIN && !node_source.has_mesh_record);
    donors[PORT_ZW_SLOT_UPPER_ARMS].empty = 0;
    donors[PORT_ZW_SLOT_UPPER_ARMS].model = &donor;
    donor.record_count = 0;
    CHECK(PortZwCompose_ResolveBodyNode(&body, 19, donors, &node_source));
    CHECK(node_source.geometry_origin == PORT_ZW_SLOT_UPPER_ARMS);
    CHECK(node_source.skeleton_origin == PORT_ZW_COMPOSE_BODY_ORIGIN && !node_source.has_mesh_record);
    donor.record_count = 9;
    CHECK(PortZwCompose_ResolveBodyNode(&body, 71, donors, &node_source));
    CHECK(node_source.geometry_origin == PORT_ZW_COMPOSE_NO_ORIGIN);
    donors[PORT_ZW_SLOT_UPPER_ARMS].model = NULL;
    CHECK(!PortZwCompose_ResolveBodyNode(&body, 19, donors, &node_source));
    donors[PORT_ZW_SLOT_UPPER_ARMS].selected = 0;

    CHECK(PortZwCompose_FitPart(&body, &donor, 19, &fit));
    CHECK(fit.length_scale > 1.49f && fit.length_scale < 1.51f);
    CHECK(fit.thickness_scale > 1.19f && fit.thickness_scale < 1.21f);
    CHECK(fit.donor_axis[0] > 0.99f && fit.donor_axis[1] < 0.01f);
    CHECK(fit.donor_origin[0] == 2.0f && fit.donor_origin[1] == 10.0f);
    /* Exercise the same parent-aware batch-fit helper used by the mesh compositor. */
    CHECK(PortZwCompose_PrepareBatchFit(&body, &donor, 19, 2, NULL, &prepared));
    CHECK(prepared.length_scale_a > 1.49f && prepared.length_scale_a < 1.51f);
    CHECK(prepared.length_scale_b == 1.0f);
    CHECK(prepared.delta_a[0] == -2.0f && prepared.delta_a[1] == 0.0f);
    donor.records[2].parent = 0; /* the arm's parent is the waist, fitted as a torso bone */
    CHECK(PortZwCompose_PrepareBatchFit(&body, &donor, 19, 2, NULL, &prepared));
    CHECK(prepared.length_scale_b > 1.19f && prepared.length_scale_b < 1.21f);
    CHECK(prepared.axis_b[1] > 0.99f);
    donor.records[2].parent = -1;
    {
        const float delta[3] = {1.0f, 2.0f, 3.0f};
        CHECK(PortZwCompose_PrepareBatchFit(&body, &donor, 19, -1, delta, &prepared));
        CHECK(prepared.length_scale_a == 1.0f && prepared.thickness_scale == 1.0f);
        CHECK(prepared.delta_a[0] == 1.0f && prepared.delta_b[2] == 3.0f);
    }
    CHECK(!PortZwCompose_PrepareBatchFit(&body, &donor, 20, 2, NULL, &prepared));
    CHECK(PortZwCompose_GetBoneLine(&donor, 19, fit.donor_origin, fit.donor_axis));
    CHECK(fit.donor_axis[0] > 0.99f && fit.donor_origin[0] == 2.0f);
    CHECK(PortZwCompose_GetBoneLine(&donor, 22, fit.donor_origin, fit.donor_axis));
    CHECK(fit.donor_axis[1] > 0.99f && fit.donor_origin[0] == 0.0f);
    donor.record_count = 0;
    CHECK(PortZwCompose_FitPart(&body, &donor, 19, &fit));
    CHECK(fit.length_scale == 1.0f && fit.thickness_scale == 1.0f);

    {
        PortZwBatchFit batch;
        PortZwSkeletonInfo line;
        float input[4] = {1.0f, 2.0f, 3.0f, 0.25f};
        float output[3];
        memset(&batch, 0, sizeof(batch));
        memset(&line, 0, sizeof(line));
        batch.length_scale_a = batch.length_scale_b = batch.thickness_scale = 1.0f;
        batch.delta_a[0] = 4.0f;
        batch.delta_b[1] = 2.0f;
        CHECK(PortZwCompose_MoveVertex(&batch, &line, input, output));
        CHECK(output[0] == 2.0f && output[1] == 3.5f && output[2] == 3.0f);

        memset(&batch, 0, sizeof(batch));
        batch.even = 1;
        batch.length_scale_a = 2.0f;
        input[0] = 2.0f; input[1] = 0.0f; input[2] = 0.0f; input[3] = 0.5f;
        CHECK(PortZwCompose_MoveVertex(&batch, &line, input, output));
        CHECK(output[0] == 4.0f && output[1] == 0.0f && output[2] == 0.0f);

        memset(&batch, 0, sizeof(batch));
        batch.length_scale_a = 2.0f;
        batch.length_scale_b = 1.0f;
        batch.thickness_scale = 1.0f;
        batch.axis_a[1] = batch.axis_b[1] = 1.0f;
        input[0] = 0.0f; input[1] = 3.0f; input[2] = 0.0f; input[3] = 0.5f;
        CHECK(PortZwCompose_MoveVertex(&batch, &line, input, output));
        CHECK(output[1] > 4.49f && output[1] < 4.51f);

        memset(&batch, 0, sizeof(batch));
        batch.length_scale_a = batch.length_scale_b = 1.0f;
        batch.thickness_scale = 2.0f;
        line.segment_count = 1;
        line.segments[0].start[0] = 0.0f;
        line.segments[0].start[1] = 0.0f;
        line.segments[0].start[2] = 0.0f;
        line.segments[0].end[0] = 0.0f;
        line.segments[0].end[1] = 10.0f;
        line.segments[0].end[2] = 0.0f;
        input[0] = 0.0f; input[1] = 0.0f; input[2] = 2.0f; input[3] = 0.5f;
        CHECK(PortZwCompose_MoveVertex(&batch, &line, input, output));
        CHECK(output[2] > 3.99f && output[2] < 4.01f);
        line.segment_count = 12;
        CHECK(!PortZwCompose_MoveVertex(&batch, &line, input, output));

        {
            unsigned char mesh_bytes[0x80] = {0};
            unsigned char snapshot[0x80];
            static const float words[12] = {
                1.0f, 2.0f, 3.0f, 1.0f, 0.1f, 0.2f, 0.3f, 0.4f, 0.5f, 0.6f, 0.7f, 0.8f
            };
            uint32_t word;
            memset(&batch, 0, sizeof(batch));
            batch.length_scale_a = batch.length_scale_b = batch.thickness_scale = 1.0f;
            batch.delta_a[0] = 1.0f;
            model.batch_count = 1;
            model.batches[0].vertex_offset = 0x20u;
            model.batches[0].vertex_count = 1u;
            for (word = 0; word < 12u; ++word) {
                write_le_float(mesh_bytes + 0x20u + word * 4u, words[word]);
            }
            line.segment_count = 0;
            CHECK(PortZwCompose_TransformBatchInPlace(mesh_bytes, sizeof(mesh_bytes), &model, 0, &batch, &line));
            CHECK(read_le_float(mesh_bytes + 0x20u) == 2.0f);
            CHECK(read_le_float(mesh_bytes + 0x24u) == 2.0f);
            CHECK(read_le_float(mesh_bytes + 0x2cu) == 1.0f);
            CHECK(read_le_float(mesh_bytes + 0x30u) == words[4]);
            for (word = 5; word < 12u; ++word) {
                CHECK(read_le_float(mesh_bytes + 0x20u + word * 4u) == words[word]);
            }

            memcpy(snapshot, mesh_bytes, sizeof(snapshot));
            model.batches[0].vertex_offset = 0x7fu;
            CHECK(!PortZwCompose_TransformBatchInPlace(mesh_bytes, sizeof(mesh_bytes), &model, 0, &batch, &line));
            CHECK(memcmp(snapshot, mesh_bytes, sizeof(snapshot)) == 0);

            model.batches[0].vertex_offset = 0x20u;
            model.batches[0].vertex_count = 2u;
            write_le_float(mesh_bytes + 0x50u, 0.0f);
            mesh_bytes[0x50u] = 0x00u;
            mesh_bytes[0x51u] = 0x00u;
            mesh_bytes[0x52u] = 0xc0u;
            mesh_bytes[0x53u] = 0x7fu; /* NaN in the second vertex */
            memcpy(snapshot, mesh_bytes, sizeof(snapshot));
            CHECK(!PortZwCompose_TransformBatchInPlace(mesh_bytes, sizeof(mesh_bytes), &model, 0, &batch, &line));
            CHECK(memcmp(snapshot, mesh_bytes, sizeof(snapshot)) == 0);
        }

        {
            unsigned char texture_mesh[0xc0] = {0};
            unsigned char texture_snapshot[0xc0];
            PortZwTextureRemap remap;
            int16_t batch_origins[1] = {PORT_ZW_COMPOSE_BODY_ORIGIN};
            uint64_t picture_tex0, ramp_tex0;
            memset(&remap, 0, sizeof(remap));
            model.batch_count = 1;
            model.seams.offset = 0x70u;
            model.seams.triangle_offset = 0x80u;
            model.seams.triangle_count = 1u;
            model.batches[0].offset = 0u;
            model.batches[0].vertex_offset = 0x58u;
            model.batches[0].vertex_count = 0u;
            model.batches[0].texture_key = 0x00020001u;
            model.batches[0].shading_ramp_key = 0x33u;
            texture_mesh[0] = 0x00u; texture_mesh[1] = 0x80u; texture_mesh[2] = 0x05u; texture_mesh[3] = 0x6cu;
            texture_mesh[20] = 0x01u;
            texture_mesh[21] = 0x00u;
            texture_mesh[22] = 0x00u;
            texture_mesh[23] = 0x80u;
            texture_mesh[24] = 0x40u;
            texture_mesh[25] = 0x00u;
            texture_mesh[26] = 0x00u;
            texture_mesh[27] = 0x00u;
            texture_mesh[36] = 0x03u;
            texture_mesh[37] = 0x00u;
            texture_mesh[38] = 0x00u;
            texture_mesh[39] = 0x40u;
            texture_mesh[40] = 0x60u;
            texture_mesh[41] = 0x06u;
            texture_mesh[42] = 0x00u;
            texture_mesh[43] = 0x00u;
            memcpy(texture_mesh + 0x90u, texture_mesh + 20u, 8u);
            memcpy(texture_mesh + 0x98u, texture_mesh + 36u, 8u);
            remap.picture_count = 1u;
            remap.ramp_count = 1u;
            remap.pictures[0].source_origin = PORT_ZW_COMPOSE_BODY_ORIGIN;
            remap.pictures[0].source_key = 0x00020001u;
            remap.pictures[0].destination_key = 0x00070006u;
            remap.ramps[0].source_origin = PORT_ZW_COMPOSE_BODY_ORIGIN;
            remap.ramps[0].source_key = 0x33u;
            remap.ramps[0].destination_key = 0x44u;
            CHECK(PortZwCompose_RemapBatchTextures(texture_mesh, sizeof(texture_mesh), &model, &remap, batch_origins));
            picture_tex0 = (uint64_t)texture_mesh[20] | ((uint64_t)texture_mesh[21] << 8) |
                           ((uint64_t)texture_mesh[22] << 16) | ((uint64_t)texture_mesh[23] << 24) |
                           ((uint64_t)texture_mesh[24] << 32) | ((uint64_t)texture_mesh[25] << 40) |
                           ((uint64_t)texture_mesh[26] << 48) | ((uint64_t)texture_mesh[27] << 56);
            ramp_tex0 = (uint64_t)texture_mesh[36] | ((uint64_t)texture_mesh[37] << 8) |
                        ((uint64_t)texture_mesh[38] << 16) | ((uint64_t)texture_mesh[39] << 24) |
                        ((uint64_t)texture_mesh[40] << 32) | ((uint64_t)texture_mesh[41] << 40) |
                        ((uint64_t)texture_mesh[42] << 48) | ((uint64_t)texture_mesh[43] << 56);
            CHECK((picture_tex0 & 0x3fffu) == 6u);
            CHECK(((picture_tex0 >> 37) & 0x3fffu) == 7u);
            CHECK(((ramp_tex0 >> 37) & 0x3fffu) == 0x44u);
            CHECK((read_le32(texture_mesh + 0x90u) & 0x3fffu) == 6u);
            CHECK(((read_le32(texture_mesh + 0x94u) >> 5) & 0x3fffu) == 7u);
            CHECK(((read_le32(texture_mesh + 0x9cu) >> 5) & 0x3fffu) == 0x44u);
            memcpy(texture_snapshot, texture_mesh, sizeof(texture_snapshot));
            model.batches[0].texture_key = 0x00070006u;
            model.batches[0].shading_ramp_key = 0x44u;
            remap.pictures[0].source_key = 0x00070006u;
            remap.pictures[0].destination_key = 0x00080009u;
            remap.ramp_count = 0u;
            CHECK(!PortZwCompose_RemapBatchTextures(texture_mesh, sizeof(texture_mesh), &model, &remap, batch_origins));
            CHECK(memcmp(texture_snapshot, texture_mesh, sizeof(texture_snapshot)) == 0);
            remap.ramp_count = 1u;
            model.batches[0].texture_key = 0x00020001u;
            model.batches[0].shading_ramp_key = 0x33u;
            remap.pictures[0].source_key = 0x00020001u;
            remap.pictures[0].destination_key = 0x00070006u;
            model.batches[0].offset = 0x7fu;
            CHECK(!PortZwCompose_RemapBatchTextures(texture_mesh, sizeof(texture_mesh), &model, &remap, batch_origins));
            CHECK(memcmp(texture_snapshot, texture_mesh, sizeof(texture_snapshot)) == 0);
            model.batches[0].offset = 0u;
            remap.pictures[0].destination_key = 0x40000000u;
            CHECK(!PortZwCompose_RemapBatchTextures(texture_mesh, sizeof(texture_mesh), &model, &remap, batch_origins));
            CHECK(memcmp(texture_snapshot, texture_mesh, sizeof(texture_snapshot)) == 0);
            remap.pictures[0].destination_key = 0x00070006u;
            remap.picture_count = 2u;
            remap.pictures[1] = remap.pictures[0];
            CHECK(!PortZwCompose_RemapBatchTextures(texture_mesh, sizeof(texture_mesh), &model, &remap, batch_origins));
            CHECK(memcmp(texture_snapshot, texture_mesh, sizeof(texture_snapshot)) == 0);
        }
    }

    {
        unsigned char source_texture[0xd0u] = {0};
        unsigned char mesh[0x180u] = {0};
        unsigned char mesh_snapshot[sizeof(mesh)];
        PortZwTextureSource sources[1];
        PortZwTextureRemap remap;
        PortZwModelInfo model;
        PortZwComposeRecordPlan plan;
        PortZwTextureInfo packed_info;
        int16_t batch_origins[1] = {0};
        void *packed_texture = NULL;
        size_t packed_texture_size = 0u;

        write_le32(source_texture + 0x00u, 2u);
        write_le32(source_texture + 0x04u, 8u);
        write_le32(source_texture + 0x20u, 0x28u);
        write_le32(source_texture + 0x24u, 0x2cu);
        write_le32(source_texture + 0x28u, 0x10u);
        write_le32(source_texture + 0x2cu, 0x10u);
        write_le32(source_texture + 0x30u, 0x10u);
        write_le32(source_texture + 0x34u, 0x08u);
        write_le32(source_texture + 0x40u, 0x01u);
        write_le32(source_texture + 0x44u, 0x02u);
        write_le32(source_texture + 0x60u, 0x30u);
        write_le32(source_texture + 0x68u, 0x10u);
        write_le32(source_texture + 0x70u, 0x04u);
        write_le32(source_texture + 0x80u, 0x33u);
        memset(source_texture + 0xa0u, 0x11, 0x10u);
        memset(source_texture + 0xb0u, 0x22, 0x10u);
        memset(source_texture + 0xc0u, 0x33, 0x10u);
        sources[0].bytes = source_texture;
        sources[0].size = sizeof(source_texture);
        sources[0].picture_count = 1u;
        sources[0].ramp_count = 1u;

        memset(&remap, 0, sizeof(remap));
        remap.picture_count = 1u;
        remap.pictures[0].source_origin = 0;
        remap.pictures[0].source_key = 0x00020001u;
        remap.ramp_count = 1u;
        remap.ramps[0].source_origin = 0;
        remap.ramps[0].source_key = 0x33u;
        remap.has_fade = 1u;
        remap.fade_source_origin = 0;
        remap.fade_source_index = 0u;

        memset(&model, 0, sizeof(model));
        model.record_count = 1u;
        model.batch_count = 1u;
        model.batches[0].record_index = 0u;
        model.batches[0].offset = 0xf8u;
        model.batches[0].vertex_offset = 0x150u;
        model.batches[0].texture_key = 0x00020001u;
        model.batches[0].shading_ramp_key = 0x33u;
        memset(&plan, 0, sizeof(plan));
        plan.record_count = 1u;
        plan.entries[0].geometry_origin = 0;
        plan.entries[0].flags = PORT_ZW_PLAN_HAS_MESH;
        write_le32(mesh, 0x6c646d70u);
        write_le32(mesh + 0xf8u, PORT_ZW_MODEL_VIF_BATCH);
        write_le32(mesh + 0xf8u + 20u, 1u);
        write_le32(mesh + 0xf8u + 24u, 2u << 5);
        write_le32(mesh + 0xf8u + 40u, 0x33u << 5);

        CHECK(PortZwCompose_PackPlannedMeshTextures(mesh, sizeof(mesh), &model, &plan,
                                                       sources, 1u, &remap,
                                                       &packed_texture, &packed_texture_size));
        CHECK(packed_texture != NULL && packed_texture_size > 0u);
        CHECK(remap.pictures[0].destination_key == 0u);
        CHECK(remap.ramps[0].destination_key == 0u);
        CHECK(remap.fade_output_index == 0u);
        CHECK(PortZwTexture_Inspect(packed_texture, packed_texture_size, &packed_info));
        CHECK(packed_info.entry_count == 2u);
        CHECK((read_le32(mesh + 0xf8u + 20u) & 0x3fffu) == 0u);
        CHECK(((read_le32(mesh + 0xf8u + 24u) >> 5) & 0x3fffu) == 0u);
        CHECK(((read_le32(mesh + 0xf8u + 40u) >> 5) & 0x3fffu) == 0u);
        CHECK(mesh[0x4cu] == 0u && mesh[0x4eu] == 0u);
        CHECK(mesh[0x4fu] == 1u && mesh[0x50u] == 1u && mesh[0x51u] == 1u);
        CHECK(mesh[0x4du] == 0u);
        free(packed_texture);
        packed_texture = NULL;

        memcpy(mesh_snapshot, mesh, sizeof(mesh));
        batch_origins[0] = 1;
        CHECK(!PortZwCompose_PackTextures(mesh, sizeof(mesh), &model, sources, 1u,
                                          &remap, batch_origins,
                                          &packed_texture, &packed_texture_size));
        CHECK(packed_texture == NULL && packed_texture_size == 0u);
        CHECK(memcmp(mesh_snapshot, mesh, sizeof(mesh)) == 0);
        CHECK(remap.pictures[0].destination_key == 0u && remap.ramps[0].destination_key == 0u);

        {
            unsigned char model_header[0x90u] = {0};
            unsigned char header_snapshot[sizeof(model_header)];
            PortZwTextureRemap header_remap = remap;
            write_le32(model_header, 0x6c646d70u);
            CHECK(PortZwCompose_ApplyTextureHeader(model_header, sizeof(model_header), &header_remap));
            CHECK(model_header[0x4cu] == 0u && model_header[0x4eu] == 0u);
            CHECK(model_header[0x4fu] == 1u && model_header[0x50u] == 1u);
            CHECK(model_header[0x51u] == 1u && model_header[0x54u] == 0u);
            CHECK(model_header[0x4du] == 0u);
            memcpy(header_snapshot, model_header, sizeof(header_snapshot));
            header_remap.has_face = 1u;
            header_remap.face_output_index = 1u;
            CHECK(!PortZwCompose_ApplyTextureHeader(model_header, sizeof(model_header), &header_remap));
            CHECK(memcmp(header_snapshot, model_header, sizeof(header_snapshot)) == 0);
            header_remap.face_output_index = 0u;
            CHECK(PortZwCompose_ApplyTextureHeader(model_header, sizeof(model_header), &header_remap));
            CHECK(model_header[0x4cu] == 0u);
        }
    }


    {
        unsigned char body_bytes[0x1b0u] = {0};
        unsigned char donor_bytes[0x110u] = {0};
        PortZwModelInfo body_model;
        PortZwModelInfo donor_model;
        PortZwComposeModelSource sources[PORT_ZW_TEXTURE_MAX_ORIGINS];
        PortZwComposeRecordPlan plan;
        unsigned char *stream = NULL;
        size_t stream_size = 0u;

        write_le32(body_bytes, 0x6c646d70u);
        write_le32(body_bytes + 0x6cu, 0x90u);
        write_le32(donor_bytes, 0x6c646d70u);
        write_le32(donor_bytes + 0x6cu, 0x90u);
        memset(&body_model, 0, sizeof(body_model));
        body_model.record_count = 2u;
        body_model.records_offset = 0x90u;
        body_model.records[0].offset = 0x90u;
        body_model.records[0].size = 0x40u;
        body_model.records[0].node = 16u;
        body_model.records[0].parent = -1;
        body_model.records[0].depth = 0u;
        body_model.records[1].offset = 0xd0u;
        body_model.records[1].size = 0x40u;
        body_model.records[1].node = 17u;
        body_model.records[1].parent = 0;
        body_model.records[1].depth = 1u;
        write_le32(body_bytes + 0x90u, 0x40u);
        write_le32(body_bytes + 0xd0u, 0x40u);
        write_le32(body_bytes + 0x70u, 0x110u);
        write_le32(body_bytes + 0x110u, 1u);
        write_le32(body_bytes + 0x114u, 1u);
        write_le32(body_bytes + 0x118u, 0x120u);
        write_le32(body_bytes + 0x11cu, 0x190u);
        write_le32(body_bytes + 0x120u + 0x1cu, 16u);
        write_le32(body_bytes + 0x190u, 0u);
        write_le32(body_bytes + 0x194u, 0u);
        write_le32(body_bytes + 0x198u, 0u);
        body_model.seams.offset = 0x110u;
        body_model.seams.vertex_offset = 0x120u;
        body_model.seams.triangle_offset = 0x190u;
        body_model.seams.vertex_count = 1u;
        body_model.seams.triangle_count = 1u;

        memset(&donor_model, 0, sizeof(donor_model));
        donor_model.record_count = 1u;
        donor_model.records_offset = 0x90u;
        donor_model.records[0].offset = 0x90u;
        donor_model.records[0].size = 0x80u;
        donor_model.records[0].node = 17u;
        donor_model.records[0].parent = -1;
        donor_model.records[0].depth = 0u;
        write_le32(donor_bytes + 0x90u, 0x80u);
        memset(donor_bytes + 0x90u + 0x40u, 0x5au, 0x40u);

        memset(sources, 0, sizeof(sources));
        sources[PORT_ZW_COMPOSE_BODY_ORIGIN].bytes = body_bytes;
        sources[PORT_ZW_COMPOSE_BODY_ORIGIN].size = sizeof(body_bytes);
        sources[PORT_ZW_COMPOSE_BODY_ORIGIN].model = &body_model;
        sources[PORT_ZW_SLOT_CHEST].bytes = donor_bytes;
        sources[PORT_ZW_SLOT_CHEST].size = sizeof(donor_bytes);
        sources[PORT_ZW_SLOT_CHEST].model = &donor_model;

        memset(&plan, 0, sizeof(plan));
        plan.record_count = 2u;
        plan.entries[0].header_origin = PORT_ZW_COMPOSE_BODY_ORIGIN;
        plan.entries[0].geometry_origin = PORT_ZW_COMPOSE_BODY_ORIGIN;
        plan.entries[0].skeleton_origin = PORT_ZW_COMPOSE_BODY_ORIGIN;
        plan.entries[0].parent_plan_index = -1;
        plan.entries[0].source_record_index = 0u;
        plan.entries[0].geometry_record_index = 0u;
        plan.entries[0].source_node = 16u;
        plan.entries[0].node = 16u;
        plan.entries[0].depth = 0u;

        plan.entries[1].header_origin = PORT_ZW_COMPOSE_BODY_ORIGIN;
        plan.entries[1].geometry_origin = PORT_ZW_SLOT_CHEST;
        plan.entries[1].skeleton_origin = PORT_ZW_COMPOSE_BODY_ORIGIN;
        plan.entries[1].parent_plan_index = 0;
        plan.entries[1].source_record_index = 1u;
        plan.entries[1].geometry_record_index = 0u;
        plan.entries[1].source_node = 17u;
        plan.entries[1].node = 17u;
        plan.entries[1].depth = 1u;
        plan.entries[1].flags = PORT_ZW_PLAN_HAS_MESH;

        CHECK(PortZwCompose_BuildMeshStream(sources, &plan, (void **)&stream, &stream_size));
        CHECK(stream != NULL && stream_size == 0x1f0u);
        CHECK(read_le32(stream + 8u) == 2u);
        CHECK(read_le32(stream + 0x70u) == 0x150u);
        CHECK(read_le32(stream + 0x150u) == 1u && read_le32(stream + 0x154u) == 1u);
        CHECK(read_le32(stream + 0x158u) == 0x160u && read_le32(stream + 0x15cu) == 0x1d0u);
        CHECK(read_le32(stream + 0x160u + 0x1cu) == 16u);
        free(stream);
        stream = NULL;
        write_le32(body_bytes + 0x120u + 0x1cu, 17u); /* this seam now belongs to donor-replaced geometry */
        CHECK(PortZwCompose_BuildMeshStream(sources, &plan, (void **)&stream, &stream_size));
        CHECK(stream_size == 0x150u && read_le32(stream + 0x70u) == 0u);
        free(stream);
        stream = NULL;
        write_le32(body_bytes + 0x120u + 0x1cu, 16u);
        CHECK(PortZwCompose_BuildMeshStream(sources, &plan, (void **)&stream, &stream_size));
        CHECK(read_le32(stream + 0x90u) == 0x40u);
        CHECK(stream[0x90u + 0x0au] == 16u);
        CHECK(stream[0x90u + 4u] == 0u);
        CHECK(read_le32(stream + 0xd0u) == 0x80u);
        CHECK(stream[0xd0u + 0x0au] == 17u);
        CHECK(stream[0xd0u + 4u] == 2u);
        CHECK(stream[0xd0u + 6u] == 1u);
        CHECK(stream[0x110u] == 0x5au);
        free(stream);
        stream = NULL;

        plan.entries[1].depth = 2u;
        CHECK(!PortZwCompose_BuildMeshStream(sources, &plan, (void **)&stream, &stream_size));
        CHECK(stream == NULL && stream_size == 0u);

        plan.entries[1].depth = 1u;
        plan.entries[1].header_origin = PORT_ZW_COMPOSE_BODY_ORIGIN;
        plan.entries[1].geometry_origin = PORT_ZW_COMPOSE_BODY_ORIGIN;
        plan.entries[1].geometry_record_index = 1u;
        plan.entries[1].flags = 0u;
        {
            PortZwModelInfo parsed_model;
            void *built_mesh = NULL;
            size_t built_mesh_size = 0u;
            CHECK(PortZwCompose_BuildModelMesh(sources, &plan, &parsed_model,
                                               &built_mesh, &built_mesh_size));
            CHECK(built_mesh != NULL && built_mesh_size == 0x1b0u);
            CHECK(parsed_model.record_count == 2u && parsed_model.batch_count == 0u);
            CHECK(parsed_model.seams.offset == 0x110u && parsed_model.seams.vertex_count == 1u);
            CHECK(parsed_model.seams.triangle_count == 1u);
            free(built_mesh);
        }
    }


    {
        unsigned char mesh[0x300u] = {0};
        unsigned char snapshot[sizeof(mesh)];
        PortZwModelInfo body_model;
        PortZwModelInfo donor_model;
        PortZwModelInfo output_model;
        PortZwComposeModelSource sources[PORT_ZW_TEXTURE_MAX_ORIGINS];
        PortZwComposeRecordPlan plan;
        int16_t batch_origins[2] = {-1, -2};

        memset(&body_model, 0, sizeof(body_model));
        body_model.record_count = 2u;
        body_model.records[0].node = 0u; /* native pose extraction requires the root bone */
        CHECK(body_model.records[0].node == PORT_ZW_MODEL_ROOT_NODE);
        body_model.records[0].parent = -1;
        body_model.records[1].node = 16u;
        body_model.records[1].parent = 0;
        body_model.records[1].pivot_a[0] = 10.0f;

        memset(&donor_model, 0, sizeof(donor_model));
        donor_model.record_count = 2u;
        donor_model.records[0].node = 16u;
        donor_model.records[0].parent = -1;
        donor_model.records[0].pivot_a[0] = 1.0f;
        donor_model.records[1].node = 80u;
        donor_model.records[1].parent = 0;
        donor_model.records[1].depth = 1u;

        memset(sources, 0, sizeof(sources));
        sources[PORT_ZW_COMPOSE_BODY_ORIGIN].model = &body_model;
        sources[PORT_ZW_SLOT_HAIR].model = &donor_model;

        memset(&plan, 0, sizeof(plan));
        plan.record_count = 2u;
        plan.entries[0].header_origin = PORT_ZW_COMPOSE_BODY_ORIGIN;
        plan.entries[0].parent_plan_index = -1;
        plan.entries[0].source_record_index = 1u;
        plan.entries[0].source_node = 16u;
        plan.entries[0].node = 16u;
        plan.entries[0].depth = 0u;
        plan.entries[1].header_origin = PORT_ZW_SLOT_HAIR;
        plan.entries[1].geometry_origin = PORT_ZW_SLOT_HAIR;
        plan.entries[1].parent_plan_index = 0;
        plan.entries[1].source_record_index = 1u;
        plan.entries[1].geometry_record_index = 1u;
        plan.entries[1].source_node = 80u;
        plan.entries[1].node = 80u;
        plan.entries[1].depth = 1u;
        plan.entries[1].flags = PORT_ZW_PLAN_HAS_MESH | PORT_ZW_PLAN_CHAIN | PORT_ZW_PLAN_LAYER;

        memset(&output_model, 0, sizeof(output_model));
        output_model.record_count = 2u;
        output_model.records[0].offset = 0x90u;
        output_model.records[0].size = 0x40u;
        output_model.records[0].node = 16u;
        CHECK(output_model.records[0].size == 0x40u);
        output_model.records[1].offset = 0xd0u;
        output_model.records[1].size = 0x100u;
        output_model.records[1].node = 80u;
        output_model.batch_count = 1u;
        output_model.batches[0].record_index = 1u;
        output_model.batches[0].offset = 0x130u;
        output_model.batches[0].vertex_offset = 0x188u;
        output_model.batches[0].vertex_count = 1u;
        CHECK(PortZwCompose_BuildBatchOrigins(&output_model, &plan, batch_origins, 1u));
        CHECK(batch_origins[0] == PORT_ZW_SLOT_HAIR);
        output_model.batch_count = 2u;
        output_model.batches[1] = output_model.batches[0];
        output_model.batches[1].record_index = 2u;
        batch_origins[0] = -7;
        batch_origins[1] = -8;
        CHECK(!PortZwCompose_BuildBatchOrigins(&output_model, &plan, batch_origins, 2u));
        CHECK(batch_origins[0] == -7 && batch_origins[1] == -8);
        output_model.batch_count = 1u;
        output_model.batches[0].record_index = 1u;
        write_le_float(mesh + 0x188u, 1.0f);
        write_le_float(mesh + 0x18cu, 2.0f);
        write_le_float(mesh + 0x190u, 3.0f);
        write_le_float(mesh + 0x194u, 1.0f);
        write_le_float(mesh + 0x1a0u, 1.0f); /* unit normal along +Z */

        CHECK(PortZwCompose_TransformPlannedMesh(mesh, sizeof(mesh), &output_model, sources, &plan));
        CHECK(read_le_float(mesh + 0x188u) == 10.0f);
        CHECK(read_le_float(mesh + 0x18cu) == 2.0f);
        CHECK(read_le_float(mesh + 0x190u) > 3.02f && read_le_float(mesh + 0x190u) < 3.04f);
        CHECK(read_le_float(mesh + 0xe0u) == 9.0f);
        CHECK(read_le_float(mesh + 0xf0u) == 9.0f);
        CHECK(read_le_float(mesh + 0x110u) == 10.0f);
        CHECK(read_le_float(mesh + 0x120u) == 0.0f);
        CHECK(read_le_float(mesh + 0x11cu) == 1.0f);
        memcpy(snapshot, mesh, sizeof(snapshot));
        output_model.batch_count = 2u;
        output_model.batches[1] = output_model.batches[0];
        output_model.batches[1].vertex_offset = UINT32_MAX;
        CHECK(!PortZwCompose_TransformPlannedMesh(mesh, sizeof(mesh), &output_model, sources, &plan));
        CHECK(memcmp(snapshot, mesh, sizeof(snapshot)) == 0);
    }

    return 0;
}
