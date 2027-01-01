#include "plat_zw_compose.h"

static int compose_prepare_batch_fit_record(const PortZwModelInfo *body,
                                             const PortZwModelInfo *donor,
                                             uint16_t node, int donor_index,
                                             int target_record_index, const float delta[3],
                                             PortZwBatchFit *out);

#include <math.h>
#include <float.h>
#include <stdlib.h>
#include <string.h>

/* Used by early geometry readers before their definitions below. */
static float compose_read_le_float(const unsigned char *p);
static void compose_write_le_float(unsigned char *p, float value);



int PortZwCompose_CollectHairTextureKeys(
    const PortZwModelInfo *model, uint32_t *keys, size_t capacity, size_t *out_count) {
    uint32_t candidates[PORT_ZW_TEXTURE_MAX_ENTRIES];
    uint32_t skin[PORT_ZW_TEXTURE_MAX_ENTRIES];
    uint32_t result[PORT_ZW_TEXTURE_MAX_ENTRIES];
    size_t candidate_count = 0u, skin_count = 0u, result_count = 0u;
    uint32_t i;
    if (out_count == NULL) return 0;
    *out_count = 0u;
    if (model == NULL || model->record_count == 0u ||
        model->record_count > PORT_ZW_MODEL_MAX_RECORDS ||
        model->batch_count > PORT_ZW_MODEL_MAX_BATCHES ||
        (capacity != 0u && keys == NULL)) return 0;
    for (i = 0; i < model->batch_count; ++i) {
        const PortZwModelBatch *batch = &model->batches[i];
        uint16_t node;
        uint32_t j;
        int is_skin, is_hair_chain, duplicate = 0;
        if (batch->record_index >= model->record_count) return 0;
        node = model->records[batch->record_index].node;
        is_skin = node == 48u || node < 46u;
        is_hair_chain = node >= 0x47u &&
                        PortZwCompose_ChainSlotForRecord(model, batch->record_index) == PORT_ZW_SLOT_HAIR;
        if (!is_skin && !is_hair_chain) continue;
        for (j = 0; j < (uint32_t)(is_skin ? skin_count : candidate_count); ++j) {
            uint32_t existing = is_skin ? skin[j] : candidates[j];
            if (existing == batch->texture_key) { duplicate = 1; break; }
        }
        if (duplicate) continue;
        if (is_skin) {
            if (skin_count >= PORT_ZW_TEXTURE_MAX_ENTRIES) return 0;
            skin[skin_count++] = batch->texture_key;
        } else {
            if (candidate_count >= PORT_ZW_TEXTURE_MAX_ENTRIES) return 0;
            candidates[candidate_count++] = batch->texture_key;
        }
    }
    for (i = 0; i < candidate_count; ++i) {
        size_t j;
        int is_skin = 0;
        for (j = 0; j < skin_count; ++j) {
            if (candidates[i] == skin[j]) { is_skin = 1; break; }
        }
        if (is_skin) continue;
        if (result_count >= capacity) return 0;
        result[result_count++] = candidates[i];
    }
    if (result_count != 0u) memcpy(keys, result, result_count * sizeof(result[0]));
    *out_count = result_count;
    return 1;
}


int PortZwCompose_CollectFacePoints(
    const void *model_bytes, size_t model_size, const PortZwModelInfo *model,
    float *xyz, size_t capacity, size_t *out_count) {
    const unsigned char *bytes = (const unsigned char *)model_bytes;
    float *points;
    size_t count = 0u;
    uint32_t i;
    if (out_count == NULL) return 0;
    *out_count = 0u;
    if (bytes == NULL || model == NULL || model_size == 0u ||
        model->record_count > PORT_ZW_MODEL_MAX_RECORDS ||
        model->batch_count > PORT_ZW_MODEL_MAX_BATCHES ||
        (capacity != 0u && xyz == NULL) || capacity > 2048u) return 0;
    points = (float *)calloc(capacity ? capacity * 3u : 1u, sizeof(float));
    if (points == NULL) return 0;
    for (i = 0; i < model->batch_count; ++i) {
        const PortZwModelBatch *batch = &model->batches[i];
        if (batch->record_index >= model->record_count ||
            batch->vertex_offset > model_size ||
            batch->vertex_count > (model_size - batch->vertex_offset) / PORT_ZW_MODEL_VERTEX_STRIDE) {
            free(points);
            return 0;
        }
        if (model->records[batch->record_index].node == 48u &&
            batch->vertex_count != 0u && capacity == 0u) { free(points); return 0; }
    }
    for (i = 0; i < model->batch_count && count < capacity; ++i) {
        const PortZwModelBatch *batch = &model->batches[i];
        uint32_t v;
        if (model->records[batch->record_index].node != 48u) continue;
        if (batch->vertex_offset > model_size ||
            batch->vertex_count > (model_size - batch->vertex_offset) / PORT_ZW_MODEL_VERTEX_STRIDE) {
            free(points);
            return 0;
        }
        for (v = 0; v < batch->vertex_count && count < capacity; ++v) {
            const unsigned char *vertex = bytes + batch->vertex_offset +
                                          (size_t)v * PORT_ZW_MODEL_VERTEX_STRIDE;
            uint32_t axis;
            for (axis = 0; axis < 3u; ++axis) {
                float value = compose_read_le_float(vertex + axis * 4u);
                if (!isfinite(value)) { free(points); return 0; }
                points[count * 3u + axis] = value;
            }
            ++count;
        }
    }
    if (count != 0u) memcpy(xyz, points, count * 3u * sizeof(float));
    free(points);
    *out_count = count;
    return 1;
}

static int compose_texture_key_is_hair(uint32_t key, const uint32_t *keys, size_t count) {
    size_t i;
    for (i = 0; i < count; ++i) if (keys[i] == key) return 1;
    return 0;
}

int PortZwCompose_FilterOverlayBatches(
    const void *model_bytes, size_t model_size, const PortZwModelInfo *model,
    uint32_t record_index, int mode,
    const uint32_t *hair_texture_keys, size_t hair_texture_count,
    const float *face_points, size_t face_point_count, float face_threshold,
    uint8_t *keep_mask, size_t keep_capacity) {
    const unsigned char *bytes = (const unsigned char *)model_bytes;
    uint8_t *mask;
    uint32_t i;
    size_t j;
    if (bytes == NULL || model == NULL || keep_mask == NULL ||
        model_size == 0u || model->record_count > PORT_ZW_MODEL_MAX_RECORDS ||
        record_index >= model->record_count ||
        model->batch_count > PORT_ZW_MODEL_MAX_BATCHES ||
        keep_capacity < model->batch_count || mode < 0 || mode > 2 ||
        (hair_texture_count != 0u && hair_texture_keys == NULL) ||
        (face_point_count != 0u && face_points == NULL) ||
        !isfinite(face_threshold) || face_threshold < 0.0f ||
        (face_point_count == 0u && face_threshold != 0.0f)) return 0;
    if (face_point_count > 2048u || hair_texture_count > PORT_ZW_TEXTURE_MAX_ENTRIES) return 0;
    for (j = 0; j < face_point_count * 3u; ++j) if (!isfinite(face_points[j])) return 0;
    mask = (uint8_t *)calloc(model->batch_count ? model->batch_count : 1u, 1u);
    if (mask == NULL) return 0;
    for (i = 0; i < model->batch_count; ++i) {
        const PortZwModelBatch *batch = &model->batches[i];
        int hair, keep = 1;
        if (batch->record_index != record_index) continue;
        if (batch->vertex_count == 0u ||
            batch->vertex_offset > model_size ||
            (size_t)batch->vertex_count > (model_size - batch->vertex_offset) / PORT_ZW_MODEL_VERTEX_STRIDE) {
            free(mask);
            return 0;
        }
        hair = compose_texture_key_is_hair(batch->texture_key, hair_texture_keys, hair_texture_count);
        if ((mode == 1 && hair) || (mode == 2 && !hair)) keep = 0;
        if (keep && face_point_count != 0u && face_threshold > 0.0f) {
            double distance_sum = 0.0;
            uint32_t vertex;
            for (vertex = 0; vertex < batch->vertex_count; ++vertex) {
                const unsigned char *v = bytes + batch->vertex_offset +
                                         (size_t)vertex * PORT_ZW_MODEL_VERTEX_STRIDE;
                float x = compose_read_le_float(v), y = compose_read_le_float(v + 4u);
                float z = compose_read_le_float(v + 8u);
                float nearest = FLT_MAX;
                if (!isfinite(x) || !isfinite(y) || !isfinite(z)) {
                    free(mask);
                    return 0;
                }
                for (j = 0; j < face_point_count; ++j) {
                    float dx = x - face_points[j * 3u];
                    float dy = y - face_points[j * 3u + 1u];
                    float dz = z - face_points[j * 3u + 2u];
                    float distance = sqrtf(dx * dx + dy * dy + dz * dz);
                    if (distance < nearest) nearest = distance;
                }
                distance_sum += nearest;
            }
            if (distance_sum / (double)batch->vertex_count < (double)face_threshold) keep = 0;
        }
        mask[i] = (uint8_t)(keep ? 1u : 0u);
    }
    memcpy(keep_mask, mask, model->batch_count);
    free(mask);
    return 1;
}

static int chain_root_and_anchor(const PortZwModelInfo *model, uint32_t record_index,
                                 uint16_t *root_node, int *anchor_node) {
    uint32_t current;
    int16_t parent;
    uint32_t steps = 0;

    if (model == NULL || root_node == NULL || anchor_node == NULL ||
        record_index >= model->record_count || record_index >= PORT_ZW_MODEL_MAX_RECORDS) {
        return 0;
    }
    if (model->records[record_index].node < 0x47u) {
        return 0;
    }

    current = record_index;
    parent = model->records[current].parent;
    if (parent < -1) return 0;
    while (parent >= 0) {
        if ((uint32_t)parent >= current || (uint32_t)parent >= model->record_count ||
            ++steps >= PORT_ZW_MODEL_MAX_DEPTH) {
            return 0;
        }
        if (model->records[parent].node < 0x47u) {
            break;
        }
        current = (uint32_t)parent;
        parent = model->records[current].parent;
        if (parent < -1) return 0;
    }

    *root_node = model->records[current].node;
    *anchor_node = parent >= 0 ? (int)model->records[parent].node : -1;
    return 1;
}


static int find_record_by_node(const PortZwModelInfo *model, uint16_t node) {
    uint32_t i;

    for (i = 0; i < model->record_count && i < PORT_ZW_MODEL_MAX_RECORDS; ++i) {
        if (model->records[i].node == node) return (int)i;
    }
    return -1;
}

int PortZwCompose_ExtractSkeleton(const PortZwModelInfo *model, PortZwSkeletonInfo *out) {
    static const uint8_t pairs[11][2] = {
        {16, 46}, {9, 10}, {10, 11}, {13, 14}, {14, 15},
        {46, 19}, {46, 33}, {19, 20}, {20, 21}, {33, 34}, {34, 35}
    };
    uint32_t i;

    if (model == NULL || out == NULL || model->record_count > PORT_ZW_MODEL_MAX_RECORDS) return 0;
    out->segment_count = 0;
    for (i = 0; i < 11u; ++i) {
        int a = find_record_by_node(model, pairs[i][0]);
        int b = find_record_by_node(model, pairs[i][1]);
        PortZwSkeletonSegment *segment;

        if (a < 0 || b < 0) continue;
        segment = &out->segments[out->segment_count++];
        memcpy(segment->start, model->records[a].pivot_a, sizeof(segment->start));
        memcpy(segment->end, model->records[b].pivot_a, sizeof(segment->end));
    }
    return 1;
}


static float bone_length(const PortZwModelInfo *model, uint16_t a, uint16_t b) {
    int ia = find_record_by_node(model, a);
    int ib = find_record_by_node(model, b);
    float sum = 0.0f;
    uint32_t q;

    if (ia < 0 || ib < 0) return 0.0f;
    for (q = 0; q < 3u; ++q) {
        float d = model->records[ib].pivot_a[q] - model->records[ia].pivot_a[q];
        sum += d * d;
    }
    return sqrtf(sum);
}

static float record_girth(const PortZwModelRecord *record, const float axis[3]) {
    float sum = 0.0f;
    uint32_t q;

    if (record->size <= PORT_ZW_MODEL_RECORD_HEADER_SIZE) return 0.0f;
    for (q = 0; q < 3u; ++q) {
        sum += record->bounds_half_size[q] * record->bounds_half_size[q] * (1.0f - axis[q] * axis[q]);
    }
    return sqrtf(sum);
}

static void normalize_axis(float axis[3]) {
    float length = sqrtf(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
    uint32_t q;

    if (length <= 1.0e-4f) {
        axis[0] = 0.0f;
        axis[1] = 1.0f;
        axis[2] = 0.0f;
        return;
    }
    for (q = 0; q < 3u; ++q) axis[q] /= length;
}

static void line_bone_pair(uint16_t node, uint16_t *a, uint16_t *b) {
    *a = 16;
    *b = 46;
    switch (node) {
    case 9: case 13: case 19: case 33:
    case 10: case 14: case 20: case 34:
        *a = node;
        *b = (uint16_t)(node + 1u);
        break;
    case 11: case 15: case 21: case 35:
        *a = (uint16_t)(node - 1u);
        *b = node;
        break;
    default:
        break;
    }
}

static void fit_bone_pair(uint16_t node, uint16_t *a, uint16_t *b) {
    *a = 16;
    *b = 46;
    switch (node) {
    case 9: case 13: case 19: case 33:
    case 10: case 14: case 20: case 34:
        *a = node;
        *b = (uint16_t)(node + 1u);
        break;
    case 11: case 15: case 21: case 35:
        *a = (uint16_t)(node - 1u);
        *b = node;
        break;
    default:
        if (node >= 22u && node <= 30u) {
            *a = 20;
            *b = 21;
        } else if (node >= 36u && node <= 44u) {
            *a = 34;
            *b = 35;
        }
        break;
    }
}

int PortZwCompose_GetBoneLine(const PortZwModelInfo *model, uint16_t node,
                              float origin[3], float direction[3]) {
    uint16_t a, b;
    int ia, ib;
    uint32_t q;

    if (model == NULL || origin == NULL || direction == NULL || node >= PORT_ZW_MODEL_NODE_COUNT ||
        model->record_count > PORT_ZW_MODEL_MAX_RECORDS) return 0;
    line_bone_pair(node, &a, &b);
    ia = find_record_by_node(model, a);
    ib = find_record_by_node(model, b);
    for (q = 0; q < 3u; ++q) {
        origin[q] = ia >= 0 ? model->records[ia].pivot_a[q] : 0.0f;
        direction[q] = ia >= 0 && ib >= 0
                           ? model->records[ib].pivot_a[q] - origin[q]
                           : (q == 1u ? 1.0f : 0.0f);
    }
    if (a == 16u) origin[0] = 0.0f;
    normalize_axis(direction);
    return 1;
}

int PortZwCompose_FitPart(const PortZwModelInfo *body, const PortZwModelInfo *donor,
                          uint16_t node, PortZwPartFit *out) {
    static const uint16_t torso_nodes[6] = {8, 12, 16, 17, 18, 32};
    uint16_t a, b;
    int ia, ib;
    float body_length, donor_length, scale, torso_axis[3], torso_origin[3];
    float body_girth = 0.0f, donor_girth = 0.0f, torso_scale;
    uint32_t i, q;

    if (body == NULL || donor == NULL || out == NULL || node >= PORT_ZW_MODEL_NODE_COUNT ||
        body->record_count > PORT_ZW_MODEL_MAX_RECORDS ||
        donor->record_count > PORT_ZW_MODEL_MAX_RECORDS) return 0;

    out->length_scale = 1.0f;
    out->thickness_scale = 1.0f;
    out->donor_axis[0] = 0.0f;
    out->donor_axis[1] = 1.0f;
    out->donor_axis[2] = 0.0f;
    out->donor_origin[0] = out->donor_origin[1] = out->donor_origin[2] = 0.0f;

    fit_bone_pair(node, &a, &b);
    ia = find_record_by_node(donor, a);
    ib = find_record_by_node(donor, b);
    if (ia >= 0) {
        memcpy(out->donor_origin, donor->records[ia].pivot_a, sizeof(out->donor_origin));
    }
    if (a == 16u) out->donor_origin[0] = 0.0f;

    body_length = bone_length(body, a, b);
    donor_length = bone_length(donor, a, b);
    if (body_length < 1.0e-3f || donor_length < 1.0e-3f) return 1;

    scale = body_length / donor_length;
    if (scale < 0.6f) scale = 0.6f;
    if (scale > 1.5f) scale = 1.5f;
    out->length_scale = scale;

    if (ia >= 0 && ib >= 0) {
        for (q = 0; q < 3u; ++q) {
            out->donor_axis[q] = donor->records[ib].pivot_a[q] - donor->records[ia].pivot_a[q];
        }
        normalize_axis(out->donor_axis);
    }

    ia = find_record_by_node(donor, 16);
    ib = find_record_by_node(donor, 46);
    if (ia < 0 || ib < 0) {
        out->thickness_scale = scale;
        return 1;
    }
    for (q = 0; q < 3u; ++q) {
        torso_origin[q] = donor->records[ia].pivot_a[q];
        torso_axis[q] = donor->records[ib].pivot_a[q] - torso_origin[q];
    }
    normalize_axis(torso_axis);

    for (i = 0; i < 6u; ++i) {
        int body_index = find_record_by_node(body, torso_nodes[i]);
        int donor_index = find_record_by_node(donor, torso_nodes[i]);
        float g;

        if (body_index >= 0) {
            g = record_girth(&body->records[body_index], torso_axis);
            if (g > body_girth) body_girth = g;
        }
        if (donor_index >= 0) {
            g = record_girth(&donor->records[donor_index], torso_axis);
            if (g > donor_girth) donor_girth = g;
        }
    }

    body_length = bone_length(body, 16, 46);
    donor_length = bone_length(donor, 16, 46);
    torso_scale = body_length > 1.0e-3f && donor_length > 1.0e-3f
                      ? body_length / donor_length
                      : 1.0f;
    if (torso_scale < 0.6f) torso_scale = 0.6f;
    if (torso_scale > 1.5f) torso_scale = 1.5f;

    if (body_girth > 1.0e-3f && donor_girth > 1.0e-3f) {
        float ratio = (body_girth / donor_girth) * 1.12f;
        if (ratio < 0.55f) ratio = 0.55f;
        if (ratio > torso_scale) ratio = torso_scale;
        out->thickness_scale = ratio;
    } else {
        out->thickness_scale = torso_scale;
    }
    return 1;
}

int PortZwCompose_PrepareBatchFit(const PortZwModelInfo *body, const PortZwModelInfo *donor,
                                  uint16_t node, int target_record_index, const float delta[3],
                                  PortZwBatchFit *out) {
    int donor_index;
    if (donor == NULL || donor->record_count > PORT_ZW_MODEL_MAX_RECORDS) return 0;
    donor_index = find_record_by_node(donor, node);
    return compose_prepare_batch_fit_record(body, donor, node, donor_index,
                                            target_record_index, delta, out);
}


int PortZwCompose_MoveVertex(const PortZwBatchFit *fit, const PortZwSkeletonInfo *skeleton,
                             const float input[4], float output[3]) {
    float weight, across[3] = {0.0f, 0.0f, 0.0f};
    float along_a = 0.0f, along_b = 0.0f, weight_sum = 0.0f;
    uint32_t q, i;

    if (fit == NULL || input == NULL || output == NULL ||
        (skeleton != NULL && skeleton->segment_count > 11u)) return 0;
    weight = input[3];

    if (fit->even) {
        for (q = 0; q < 3u; ++q) {
            float pivot = weight * fit->pivot_a[q] + (1.0f - weight) * fit->pivot_b[q];
            output[q] = input[q] + weight * fit->delta_a[q] +
                        (1.0f - weight) * fit->delta_b[q] +
                        (fit->length_scale_a - 1.0f) * (input[q] - pivot);
        }
        return 1;
    }

    for (q = 0; q < 3u; ++q) {
        along_a += (input[q] - fit->pivot_a[q]) * fit->axis_a[q];
        along_b += (input[q] - fit->pivot_b[q]) * fit->axis_b[q];
    }

    if (fit->thickness_scale != 1.0f && skeleton != NULL) {
        for (i = 0; i < skeleton->segment_count; ++i) {
            const PortZwSkeletonSegment *segment = &skeleton->segments[i];
            float ab[3], d[3], t = 0.0f, length_sq = 0.0f, distance_sq = 0.0f, w;
            for (q = 0; q < 3u; ++q) {
                ab[q] = segment->end[q] - segment->start[q];
                t += (input[q] - segment->start[q]) * ab[q];
                length_sq += ab[q] * ab[q];
            }
            t = length_sq > 1.0e-8f ? t / length_sq : 0.0f;
            if (t < 0.0f) t = 0.0f;
            if (t > 1.0f) t = 1.0f;
            for (q = 0; q < 3u; ++q) {
                d[q] = input[q] - (segment->start[q] + ab[q] * t);
                distance_sq += d[q] * d[q];
            }
            w = 1.0f / (distance_sq * distance_sq + 1.0e-6f);
            for (q = 0; q < 3u; ++q) across[q] += d[q] * w;
            weight_sum += w;
        }
        if (weight_sum > 0.0f) {
            for (q = 0; q < 3u; ++q) {
                across[q] = across[q] / weight_sum * (fit->thickness_scale - 1.0f);
            }
        }
    }

    for (q = 0; q < 3u; ++q) {
        output[q] = input[q] + weight * fit->delta_a[q] +
                    (1.0f - weight) * fit->delta_b[q] +
                    weight * (fit->length_scale_a - 1.0f) * along_a * fit->axis_a[q] +
                    (1.0f - weight) * (fit->length_scale_b - 1.0f) * along_b * fit->axis_b[q] +
                    across[q];
    }
    return 1;
}


static int compose_prepare_batch_fit_record(const PortZwModelInfo *body, const PortZwModelInfo *donor,
                                                   uint16_t node, int donor_index,
                                                   int target_record_index, const float delta[3],
                                                   PortZwBatchFit *out) {
    const PortZwModelRecord *record;
    int slot;
    uint32_t q;

    if (body == NULL || donor == NULL || out == NULL || node >= PORT_ZW_MODEL_NODE_COUNT ||
        body->record_count > PORT_ZW_MODEL_MAX_RECORDS ||
        donor->record_count > PORT_ZW_MODEL_MAX_RECORDS ||
        target_record_index < -1) return 0;
    if (donor_index < 0 || (uint32_t)donor_index >= donor->record_count ||
        donor->records[donor_index].node != node ||
        donor->records[donor_index].size <= PORT_ZW_MODEL_RECORD_HEADER_SIZE) return 0;
    record = &donor->records[donor_index];
    if (record->parent < -1) return 0;
    if (target_record_index >= 0 &&
        ((uint32_t)target_record_index >= body->record_count ||
         body->records[target_record_index].node != node)) return 0;

    memset(out, 0, sizeof(*out));
    out->length_scale_a = 1.0f;
    out->length_scale_b = 1.0f;
    out->thickness_scale = 1.0f;
    out->axis_a[1] = out->axis_b[1] = 1.0f;
    out->origin_a[0] = record->pivot_a[0];
    out->origin_a[1] = record->pivot_a[1];
    out->origin_a[2] = record->pivot_a[2];
    memcpy(out->origin_b, out->origin_a, sizeof(out->origin_b));
    memcpy(out->pivot_a, record->pivot_a, sizeof(out->pivot_a));
    memcpy(out->pivot_b, record->pivot_b, sizeof(out->pivot_b));

    if (target_record_index >= 0) {
        const PortZwModelRecord *target = &body->records[target_record_index];
        for (q = 0; q < 3u; ++q) {
            out->delta_a[q] = target->pivot_a[q] - record->pivot_a[q];
            out->delta_b[q] = target->pivot_b[q] - record->pivot_b[q];
        }
        slot = PortZwCompose_SlotForNode(node);
        if (slot >= PORT_ZW_SLOT_CHEST && slot <= PORT_ZW_SLOT_FEET) {
            PortZwPartFit fit;
            if (!PortZwCompose_FitPart(body, donor, node, &fit)) return 0;
            out->length_scale_a = fit.length_scale;
            out->thickness_scale = fit.thickness_scale;
            memcpy(out->axis_a, fit.donor_axis, sizeof(out->axis_a));
            memcpy(out->origin_a, fit.donor_origin, sizeof(out->origin_a));
        }
    } else if (delta != NULL) {
        memcpy(out->delta_a, delta, sizeof(out->delta_a));
        memcpy(out->delta_b, delta, sizeof(out->delta_b));
    }

    if ((node == 11u || node == 15u ||
         (node >= 21u && node <= 30u) || (node >= 35u && node <= 44u)) &&
        (out->length_scale_a != 1.0f || out->thickness_scale != 1.0f)) {
        out->length_scale_a = (out->length_scale_a + out->thickness_scale) * 0.5f;
        out->thickness_scale = 1.0f;
        out->even = 1;
    }

    memcpy(out->axis_b, out->axis_a, sizeof(out->axis_b));
    memcpy(out->origin_b, out->origin_a, sizeof(out->origin_b));
    out->length_scale_b = out->length_scale_a;
    if (out->length_scale_a != 1.0f || out->thickness_scale != 1.0f) {
        out->length_scale_b = 1.0f;
        if (record->parent >= 0) {
            uint16_t parent_node;
            if ((uint32_t)record->parent >= (uint32_t)donor_index) return 0;
            parent_node = donor->records[record->parent].node;
            slot = PortZwCompose_SlotForNode(parent_node);
            if (parent_node < 0x47u &&
                slot >= PORT_ZW_SLOT_CHEST && slot <= PORT_ZW_SLOT_FEET) {
                PortZwPartFit parent_fit;
                if (!PortZwCompose_FitPart(body, donor, parent_node, &parent_fit)) return 0;
                out->length_scale_b = parent_fit.length_scale;
                memcpy(out->axis_b, parent_fit.donor_axis, sizeof(out->axis_b));
                memcpy(out->origin_b, parent_fit.donor_origin, sizeof(out->origin_b));
            } else if (!PortZwCompose_GetBoneLine(donor, parent_node, out->origin_b, out->axis_b)) {
                return 0;
            }
        }
    }
    return 1;
}


static uint32_t compose_read_le32(const unsigned char *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void compose_write_le16(unsigned char *p, uint16_t value) {
    p[0] = (unsigned char)value;
    p[1] = (unsigned char)(value >> 8);
}

static void compose_write_le32(unsigned char *p, uint32_t value) {
    p[0] = (unsigned char)value;
    p[1] = (unsigned char)(value >> 8);
    p[2] = (unsigned char)(value >> 16);
    p[3] = (unsigned char)(value >> 24);
}

static float compose_read_le_float(const unsigned char *p) {
    uint32_t bits = compose_read_le32(p);
    float value;
    memcpy(&value, &bits, sizeof(value));
    return value;
}

static void compose_write_le_float(unsigned char *p, float value) {
    uint32_t bits;
    memcpy(&bits, &value, sizeof(bits));
    compose_write_le32(p, bits);
}

int PortZwCompose_TransformBatchInPlace(void *mesh_data, size_t mesh_size,
                                        const PortZwModelInfo *model, uint32_t batch_index,
                                        const PortZwBatchFit *fit,
                                        const PortZwSkeletonInfo *skeleton) {
    unsigned char *bytes = (unsigned char *)mesh_data;
    const PortZwModelBatch *batch;
    size_t vertex_bytes, i;

    if (bytes == NULL || model == NULL || fit == NULL ||
        model->batch_count > PORT_ZW_MODEL_MAX_BATCHES || batch_index >= model->batch_count ||
        mesh_size == 0u || mesh_size > UINT32_MAX) return 0;
    batch = &model->batches[batch_index];
    if (batch->vertex_offset > mesh_size ||
        (size_t)batch->vertex_count > ((size_t)-1) / PORT_ZW_MODEL_VERTEX_STRIDE) return 0;
    vertex_bytes = (size_t)batch->vertex_count * PORT_ZW_MODEL_VERTEX_STRIDE;
    if (vertex_bytes > mesh_size - batch->vertex_offset) return 0;

    /* Validate the complete batch first so a bad late vertex cannot leave a partial transform. */
    for (i = 0; i < batch->vertex_count; ++i) {
        const unsigned char *vertex = bytes + batch->vertex_offset + i * PORT_ZW_MODEL_VERTEX_STRIDE;
        float input[4], output[3];
        uint32_t q;

        for (q = 0; q < 4u; ++q) {
            input[q] = compose_read_le_float(vertex + q * 4u);
            if (!isfinite(input[q])) return 0;
        }
        if (!PortZwCompose_MoveVertex(fit, skeleton, input, output)) return 0;
        for (q = 0; q < 3u; ++q) {
            if (!isfinite(output[q])) return 0;
        }
    }
    for (i = 0; i < batch->vertex_count; ++i) {
        unsigned char *vertex = bytes + batch->vertex_offset + i * PORT_ZW_MODEL_VERTEX_STRIDE;
        float input[4], output[3];
        uint32_t q;

        for (q = 0; q < 4u; ++q) input[q] = compose_read_le_float(vertex + q * 4u);
        if (!PortZwCompose_MoveVertex(fit, skeleton, input, output)) return 0;
        for (q = 0; q < 3u; ++q) compose_write_le_float(vertex + q * 4u, output[q]);
    }
    return 1;
}


int PortZwCompose_ResolveBodyNode(const PortZwModelInfo *body, uint16_t node,
                                  const PortZwComposeDonor donors[PORT_ZW_SLOT_COUNT],
                                  PortZwNodeSource *out) {
    int slot, body_index;

    if (body == NULL || out == NULL || body->record_count > PORT_ZW_MODEL_MAX_RECORDS) return 0;
    out->slot = PORT_ZW_COMPOSE_NO_ORIGIN;
    out->geometry_origin = PORT_ZW_COMPOSE_NO_ORIGIN;
    out->skeleton_origin = PORT_ZW_COMPOSE_NO_ORIGIN;
    out->has_mesh_record = 0;
    if (node >= 0x47u) return 1;

    body_index = find_record_by_node(body, node);
    if (body_index < 0) return 1;

    slot = PortZwCompose_SlotForNode(node);
    out->slot = (int16_t)slot;
    out->geometry_origin = PORT_ZW_COMPOSE_BODY_ORIGIN;
    out->skeleton_origin = PORT_ZW_COMPOSE_BODY_ORIGIN;
    out->has_mesh_record = 1;

    if (slot >= 0 && slot < PORT_ZW_SLOT_COUNT && donors != NULL && donors[slot].selected) {
        if (!donors[slot].empty && (donors[slot].model == NULL ||
            donors[slot].model->record_count > PORT_ZW_MODEL_MAX_RECORDS)) return 0;
        int donor_record = -1;
        out->geometry_origin = (int16_t)slot;
        if (!donors[slot].empty) {
            donor_record = find_record_by_node(donors[slot].model, node);
        }
        out->skeleton_origin = donor_record >= 0 ? (int16_t)slot : PORT_ZW_COMPOSE_BODY_ORIGIN;
        out->has_mesh_record = donor_record >= 0;
    }
    return 1;
}


int PortZwCompose_ShouldKeepBodyChain(const PortZwModelInfo *body, uint32_t record_index,
                                      const PortZwComposeDonor donors[PORT_ZW_SLOT_COUNT]) {
    int chain_slot, chain_part;

    if (body == NULL || record_index >= body->record_count ||
        record_index >= PORT_ZW_MODEL_MAX_RECORDS) return 0;
    chain_slot = PortZwCompose_ChainSlotForRecord(body, record_index);
    chain_part = PortZwCompose_ChainPartForRecord(body, record_index);
    if (chain_slot < 0 || chain_slot >= PORT_ZW_SLOT_COUNT) return 0;
    if (donors == NULL) return 1;
    return !donors[chain_slot].selected &&
           (chain_part < 0 || chain_part >= PORT_ZW_SLOT_COUNT || !donors[chain_part].selected);
}

int PortZwCompose_ShouldIncludeDonorChain(const PortZwModelInfo *donor, uint32_t record_index,
                                          int donor_slot, int layer_origin, int tail_layer,
                                          const PortZwComposeDonor selected[PORT_ZW_SLOT_COUNT]) {
    int chain_slot, chain_part;

    if (donor == NULL || record_index >= donor->record_count ||
        record_index >= PORT_ZW_MODEL_MAX_RECORDS ||
        donor_slot < 0 || donor_slot >= PORT_ZW_SLOT_COUNT) return 0;
    chain_slot = PortZwCompose_ChainSlotForRecord(donor, record_index);
    chain_part = PortZwCompose_ChainPartForRecord(donor, record_index);
    if (chain_slot < 0) return 0;
    if (layer_origin && donor_slot != PORT_ZW_SLOT_HAIR && donor_slot != PORT_ZW_SLOT_EXTRAS) return 0;
    if (tail_layer && !layer_origin) return 0;

    if (tail_layer) {
        return chain_slot == PORT_ZW_SLOT_EXTRAS &&
               (chain_part == PORT_ZW_SLOT_WAIST || chain_part == PORT_ZW_SLOT_HIPS);
    }
    if (donor_slot == PORT_ZW_SLOT_HAIR || donor_slot == PORT_ZW_SLOT_EXTRAS) {
        if (chain_slot != donor_slot) return 0;
        if (donor_slot == PORT_ZW_SLOT_EXTRAS && chain_part >= 0 &&
            chain_part != PORT_ZW_SLOT_EXTRAS && selected != NULL &&
            chain_part < PORT_ZW_SLOT_COUNT && selected[chain_part].selected) return 0;
        return 1;
    }
    return chain_part == donor_slot;
}


static int compose_find_texture_remap(const PortZwTextureRemapEntry *entries,
                                      uint32_t count, int16_t origin,
                                      uint32_t source, uint32_t *destination) {
    uint32_t i;
    if (entries == NULL || destination == NULL) return 0;
    for (i = 0; i < count; ++i) {
        if (entries[i].source_origin == origin && entries[i].source_key == source) {
            *destination = entries[i].destination_key;
            return 1;
        }
    }
    return 0;
}

static uint64_t compose_replace_tex0_picture(uint64_t tex0, uint32_t key) {
    tex0 &= ~((uint64_t)0x3fffu | ((uint64_t)0x3fffu << 37));
    tex0 |= (uint64_t)(key & 0x3fffu) |
            ((uint64_t)((key >> 16) & 0x3fffu) << 37);
    return tex0;
}

static uint64_t compose_replace_tex0_ramp(uint64_t tex0, uint32_t key) {
    tex0 &= ~((uint64_t)0x3fffu << 37);
    tex0 |= (uint64_t)(key & 0x3fffu) << 37;
    return tex0;
}

int PortZwCompose_RemapBatchTextures(void *mesh_data, size_t mesh_size,
                                     const PortZwModelInfo *model,
                                     const PortZwTextureRemap *remap, const int16_t *batch_origins) {
    unsigned char *bytes = (unsigned char *)mesh_data;
    uint32_t i;

    if (bytes == NULL || model == NULL || remap == NULL ||
        (model->batch_count != 0u && batch_origins == NULL) ||
        model->batch_count > PORT_ZW_MODEL_MAX_BATCHES ||
        remap->picture_count > PORT_ZW_TEXTURE_MAX_ENTRIES ||
        remap->ramp_count > 16u || mesh_size > UINT32_MAX) return 0;
    for (i = 0; i < remap->picture_count; ++i) {
        uint32_t j;
        if (remap->pictures[i].source_origin < 0 ||
            remap->pictures[i].source_origin >= PORT_ZW_TEXTURE_MAX_ORIGINS ||
            (remap->pictures[i].source_key & ~0x3fff3fffu) != 0u ||
            (remap->pictures[i].destination_key & ~0x3fff3fffu) != 0u) return 0;
        for (j = 0; j < i; ++j) {
            if (remap->pictures[j].source_origin == remap->pictures[i].source_origin &&
                remap->pictures[j].source_key == remap->pictures[i].source_key) return 0;
        }
    }
    for (i = 0; i < remap->ramp_count; ++i) {
        uint32_t j;
        if (remap->ramps[i].source_origin < 0 ||
            remap->ramps[i].source_origin >= PORT_ZW_TEXTURE_MAX_ORIGINS ||
            remap->ramps[i].source_key > 0x3fffu ||
            remap->ramps[i].destination_key > 0x3fffu) return 0;
        for (j = 0; j < i; ++j) {
            if (remap->ramps[j].source_origin == remap->ramps[i].source_origin &&
                remap->ramps[j].source_key == remap->ramps[i].source_key) return 0;
        }
    }

    /* First pass: validate every referenced key and its byte range. */
    for (i = 0; i < model->batch_count; ++i) {
        const PortZwModelBatch *batch = &model->batches[i];
        uint32_t picture_key, ramp_key, mapped;
        size_t offset = batch->offset;
        if (offset > mesh_size || mesh_size - offset < 88u ||
            batch->vertex_offset != offset + 88u ||
            compose_read_le32(bytes + offset) != PORT_ZW_MODEL_VIF_BATCH) return 0;
        if (batch->vertex_offset > mesh_size ||
            (size_t)batch->vertex_count >
                (mesh_size - batch->vertex_offset) / PORT_ZW_MODEL_VERTEX_STRIDE) return 0;
        {
            uint64_t picture_tex0 = (uint64_t)compose_read_le32(bytes + offset + 20u) |
                                    ((uint64_t)compose_read_le32(bytes + offset + 24u) << 32);
            uint64_t ramp_tex0 = (uint64_t)compose_read_le32(bytes + offset + 36u) |
                                 ((uint64_t)compose_read_le32(bytes + offset + 40u) << 32);
            if (batch_origins[i] < 0 || batch_origins[i] >= PORT_ZW_TEXTURE_MAX_ORIGINS) return 0;
            picture_key = (uint32_t)(picture_tex0 & 0x3fffu) |
                          ((uint32_t)((picture_tex0 >> 37) & 0x3fffu) << 16);
            ramp_key = (uint32_t)((ramp_tex0 >> 37) & 0x3fffu);
            if (picture_key != batch->texture_key || ramp_key != batch->shading_ramp_key) return 0;
        }
        if (picture_key != 0u &&
            !compose_find_texture_remap(remap->pictures, remap->picture_count, batch_origins[i], picture_key, &mapped)) return 0;
        if (ramp_key != 0u &&
            !compose_find_texture_remap(remap->ramps, remap->ramp_count, batch_origins[i], ramp_key, &mapped)) return 0;
    }

    /* Seam triangles are body-owned geometry; validate their texture mappings before mutating any bytes. */
    if (model->seams.offset != 0u) {
        size_t tri_bytes;
        uint32_t seam_index;
        if (model->seams.triangle_count == 0u ||
            model->seams.triangle_offset > mesh_size ||
            (size_t)model->seams.triangle_count >
                (mesh_size - model->seams.triangle_offset) / PORT_ZW_MODEL_SEAM_TRIANGLE_STRIDE) return 0;
        tri_bytes = (size_t)model->seams.triangle_count * PORT_ZW_MODEL_SEAM_TRIANGLE_STRIDE;
        if (tri_bytes > mesh_size - model->seams.triangle_offset) return 0;
        for (seam_index = 0; seam_index < model->seams.triangle_count; ++seam_index) {
            const unsigned char *tri = bytes + model->seams.triangle_offset +
                (size_t)seam_index * PORT_ZW_MODEL_SEAM_TRIANGLE_STRIDE;
            uint64_t picture_tex0 = (uint64_t)compose_read_le32(tri + 0x10u) |
                                    ((uint64_t)compose_read_le32(tri + 0x14u) << 32);
            uint64_t ramp_tex0 = (uint64_t)compose_read_le32(tri + 0x18u) |
                                 ((uint64_t)compose_read_le32(tri + 0x1cu) << 32);
            uint32_t picture_key = (uint32_t)(picture_tex0 & 0x3fffu) |
                ((uint32_t)((picture_tex0 >> 37) & 0x3fffu) << 16);
            uint32_t ramp_key = (uint32_t)((ramp_tex0 >> 37) & 0x3fffu);
            uint32_t mapped;
            if (picture_key != 0u && !compose_find_texture_remap(remap->pictures, remap->picture_count,
                    PORT_ZW_COMPOSE_BODY_ORIGIN, picture_key, &mapped)) return 0;
            if (ramp_key != 0u && !compose_find_texture_remap(remap->ramps, remap->ramp_count,
                    PORT_ZW_COMPOSE_BODY_ORIGIN, ramp_key, &mapped)) return 0;
        }
    }

    /* Second pass: only the TEX0 address fields are replaced; all other GS state is retained. */
    for (i = 0; i < model->batch_count; ++i) {
        const PortZwModelBatch *batch = &model->batches[i];
        unsigned char *header = bytes + batch->offset;
        uint64_t picture_tex0 = (uint64_t)compose_read_le32(header + 20u) |
                                ((uint64_t)compose_read_le32(header + 24u) << 32);
        uint64_t ramp_tex0 = (uint64_t)compose_read_le32(header + 36u) |
                             ((uint64_t)compose_read_le32(header + 40u) << 32);
        uint32_t mapped;

        if (batch->texture_key != 0u) {
            if (!compose_find_texture_remap(remap->pictures, remap->picture_count, batch_origins[i],
                                            batch->texture_key, &mapped)) return 0;
            picture_tex0 = compose_replace_tex0_picture(picture_tex0, mapped);
            compose_write_le32(header + 20u, (uint32_t)picture_tex0);
            compose_write_le32(header + 24u, (uint32_t)(picture_tex0 >> 32));
        }
        if (batch->shading_ramp_key != 0u) {
            if (!compose_find_texture_remap(remap->ramps, remap->ramp_count, batch_origins[i],
                                            batch->shading_ramp_key, &mapped)) return 0;
            ramp_tex0 = compose_replace_tex0_ramp(ramp_tex0, mapped);
            compose_write_le32(header + 36u, (uint32_t)ramp_tex0);
            compose_write_le32(header + 40u, (uint32_t)(ramp_tex0 >> 32));
        }
    }
    if (model->seams.offset != 0u) {
        uint32_t seam_index;
        for (seam_index = 0; seam_index < model->seams.triangle_count; ++seam_index) {
            unsigned char *tri = bytes + model->seams.triangle_offset +
                (size_t)seam_index * PORT_ZW_MODEL_SEAM_TRIANGLE_STRIDE;
            uint64_t picture_tex0 = (uint64_t)compose_read_le32(tri + 0x10u) |
                                    ((uint64_t)compose_read_le32(tri + 0x14u) << 32);
            uint64_t ramp_tex0 = (uint64_t)compose_read_le32(tri + 0x18u) |
                                 ((uint64_t)compose_read_le32(tri + 0x1cu) << 32);
            uint32_t picture_key = (uint32_t)(picture_tex0 & 0x3fffu) |
                ((uint32_t)((picture_tex0 >> 37) & 0x3fffu) << 16);
            uint32_t ramp_key = (uint32_t)((ramp_tex0 >> 37) & 0x3fffu);
            uint32_t mapped;
            if (picture_key != 0u) {
                (void)compose_find_texture_remap(remap->pictures, remap->picture_count,
                    PORT_ZW_COMPOSE_BODY_ORIGIN, picture_key, &mapped);
                picture_tex0 = compose_replace_tex0_picture(picture_tex0, mapped);
                compose_write_le32(tri + 0x10u, (uint32_t)picture_tex0);
                compose_write_le32(tri + 0x14u, (uint32_t)(picture_tex0 >> 32));
            }
            if (ramp_key != 0u) {
                (void)compose_find_texture_remap(remap->ramps, remap->ramp_count,
                    PORT_ZW_COMPOSE_BODY_ORIGIN, ramp_key, &mapped);
                ramp_tex0 = compose_replace_tex0_ramp(ramp_tex0, mapped);
                compose_write_le32(tri + 0x18u, (uint32_t)ramp_tex0);
                compose_write_le32(tri + 0x1cu, (uint32_t)(ramp_tex0 >> 32));
            }
        }
    }
    return 1;
}

int PortZwCompose_SlotForNode(uint16_t node) {
    switch (node) {
    case 46:
    case 47:
        return PORT_ZW_SLOT_HEAD;
    case 48:
        return PORT_ZW_SLOT_FACE;
    case 17:
    case 18:
    case 32:
        return PORT_ZW_SLOT_CHEST;
    case 16:
        return PORT_ZW_SLOT_WAIST;
    case 19:
    case 33:
        return PORT_ZW_SLOT_UPPER_ARMS;
    case 20:
    case 34:
        return PORT_ZW_SLOT_FOREARMS;
    case 8:
    case 9:
    case 12:
    case 13:
        return PORT_ZW_SLOT_HIPS;
    case 10:
    case 14:
        return PORT_ZW_SLOT_SHINS;
    case 11:
    case 15:
        return PORT_ZW_SLOT_FEET;
    default:
        if ((node >= 21u && node <= 31u) || (node >= 35u && node <= 45u)) {
            return PORT_ZW_SLOT_HANDS;
        }
        return -1;
    }
}

int PortZwCompose_IsHeadNode(uint16_t node) {
    return node == 46u || node == 47u || node == 48u;
}

int PortZwCompose_ChainSlotForRecord(const PortZwModelInfo *model, uint32_t record_index) {
    uint16_t root;
    int anchor;

    if (!chain_root_and_anchor(model, record_index, &root, &anchor)) {
        return -1;
    }
    return root != 111u && PortZwCompose_IsHeadNode((uint16_t)anchor)
               ? PORT_ZW_SLOT_HAIR
               : PORT_ZW_SLOT_EXTRAS;
}

int PortZwCompose_ChainPartForRecord(const PortZwModelInfo *model, uint32_t record_index) {
    uint16_t root;
    int anchor;

    if (!chain_root_and_anchor(model, record_index, &root, &anchor)) {
        return -1;
    }
    if (root == 111u || anchor < 0 || anchor >= 0x47 || PortZwCompose_IsHeadNode((uint16_t)anchor)) {
        return -1;
    }
    if (anchor < 8) {
        return PORT_ZW_SLOT_WAIST;
    }
    return PortZwCompose_SlotForNode((uint16_t)anchor);
}


int PortZwCompose_PackTextures(void *mesh_data, size_t mesh_size,
                               const PortZwModelInfo *model,
                               const PortZwTextureSource *sources, uint32_t source_count,
                               PortZwTextureRemap *remap, const int16_t *batch_origins,
                               void **out_texture_bytes, size_t *out_texture_size) {
    PortZwTextureRemap updated;
    unsigned char *mesh_copy;
    void *texture_bytes = NULL;
    size_t texture_size = 0u;

    if (out_texture_bytes == NULL || out_texture_size == NULL) return 0;
    *out_texture_bytes = NULL;
    *out_texture_size = 0u;
    if (mesh_data == NULL || mesh_size == 0u || model == NULL || remap == NULL ||
        (model->batch_count != 0u && batch_origins == NULL)) return 0;

    updated = *remap;
    if (!PortZwTexture_BuildPacked(sources, source_count, &updated,
                                   &texture_bytes, &texture_size)) return 0;
    mesh_copy = (unsigned char *)malloc(mesh_size);
    if (mesh_copy == NULL) {
        free(texture_bytes);
        return 0;
    }
    memcpy(mesh_copy, mesh_data, mesh_size);
    if (!PortZwCompose_RemapBatchTextures(mesh_copy, mesh_size, model, &updated, batch_origins) ||
        (mesh_size >= 0x90u && compose_read_le32(mesh_copy) == 0x6c646d70u &&
         !PortZwCompose_ApplyTextureHeader(mesh_copy, mesh_size, &updated))) {
        free(mesh_copy);
        free(texture_bytes);
        return 0;
    }

    memcpy(mesh_data, mesh_copy, mesh_size);
    free(mesh_copy);
    *remap = updated;
    *out_texture_bytes = texture_bytes;
    *out_texture_size = texture_size;
    return 1;
}


int PortZwCompose_ApplyTextureHeader(void *model_data, size_t model_size,
                                     const PortZwTextureRemap *remap) {
    unsigned char *bytes = (unsigned char *)model_data;
    if (bytes == NULL || remap == NULL || model_size < 0x90u ||
        compose_read_le32(bytes) != 0x6c646d70u ||
        remap->picture_count == 0u ||
        remap->picture_count > PORT_ZW_TEXTURE_MAX_ENTRIES ||
        remap->ramp_count > 16u ||
        remap->picture_count + remap->ramp_count > PORT_ZW_TEXTURE_MAX_ENTRIES ||
        remap->has_face > 1u || remap->has_fade > 1u) return 0;
    if (remap->has_face && remap->face_output_index >= remap->picture_count) return 0;
    if (remap->has_fade && remap->fade_output_index >= remap->picture_count) return 0;

    bytes[0x4cu] = (unsigned char)(remap->has_face ? remap->face_output_index : 0u);
    bytes[0x4du] = (unsigned char)(remap->has_fade ? remap->fade_output_index : 0u);
    bytes[0x4eu] = 0u;
    bytes[0x4fu] = (unsigned char)remap->picture_count;
    bytes[0x50u] = (unsigned char)remap->picture_count;
    bytes[0x51u] = (unsigned char)remap->ramp_count;
    bytes[0x54u] = 0u;
    return 1;
}



static int compose_validate_plan_model(const PortZwModelInfo *model) {
    uint32_t i;
    if (model == NULL || model->record_count == 0u ||
        model->record_count > PORT_ZW_MODEL_MAX_RECORDS) return 0;
    for (i = 0; i < model->record_count; ++i) {
        const PortZwModelRecord *record = &model->records[i];
        if (record->node >= 0xa2u || record->parent < -1) return 0;
        if (record->parent < 0) {
            if (record->depth != 0u) return 0;
        } else {
            if ((uint32_t)record->parent >= i ||
                (uint32_t)record->parent >= model->record_count ||
                record->depth != (uint16_t)(model->records[record->parent].depth + 1u)) return 0;
        }
    }
    return 1;
}

static int compose_has_special_object(const PortZwModelInfo *model, uint16_t node) {
    uint32_t i;
    if (model == NULL || model->record_count > PORT_ZW_MODEL_MAX_RECORDS) return 0;
    for (i = 0; i < model->record_count; ++i) {
        const PortZwModelRecord *record = &model->records[i];
        if (record->node == node && record->size > 0x60u && record->parent >= 0 &&
            (uint32_t)record->parent < i &&
            model->records[record->parent].node < 0x40u) return 1;
    }
    return 0;
}

static int compose_find_body_plan_anchor(const PortZwComposeRecordPlan *plan, uint16_t node) {
    uint32_t i;
    for (i = 0; i < plan->record_count; ++i) {
        const PortZwComposeRecordPlanEntry *entry = &plan->entries[i];
        if (entry->header_origin == PORT_ZW_COMPOSE_BODY_ORIGIN &&
            entry->node == node && node < 0x47u) return (int)i;
    }
    return -1;
}

int PortZwCompose_BuildRecordPlanEx(
    const PortZwModelInfo *body,
    const PortZwComposeDonor donors[PORT_ZW_SLOT_COUNT],
    const PortZwComposeExtraLayer extra_layers[PORT_ZW_COMPOSE_EXTRA_LAYER_COUNT],
    PortZwComposeRecordPlan *out) {
    PortZwComposeRecordPlan plan;
    int16_t body_to_plan[PORT_ZW_MODEL_MAX_RECORDS];
    uint8_t used[0xa2] = {0};
    int skip_special_depth = -1;
    uint32_t i, slot;

    if (out == NULL) return 0;
    memset(out, 0, sizeof(*out));
    memset(&plan, 0, sizeof(plan));
    memset(body_to_plan, 0xff, sizeof(body_to_plan));
    if (!compose_validate_plan_model(body)) return 0;

    for (i = 0; i < body->record_count; ++i) {
        const PortZwModelRecord *record = &body->records[i];
        PortZwComposeRecordPlanEntry *entry;
        int16_t parent_plan = -1;
        int is_special = record->node >= 0x40u && record->node <= 0x43u;
        int replace_special = 0;
        int keep_chain = 1;
        int geometry_origin = PORT_ZW_COMPOSE_BODY_ORIGIN;
        int skeleton_origin = PORT_ZW_COMPOSE_BODY_ORIGIN;
        int geometry_record_index = (int)i;
        int has_mesh = record->size > 0x60u;

        if (record->node >= 0xa2u || record->parent < -1 ||
            (record->parent >= 0 && ((uint32_t)record->parent >= i ||
             (uint32_t)record->parent >= body->record_count))) return 0;
        if (skip_special_depth >= 0) {
            if ((int)record->depth > skip_special_depth) continue;
            skip_special_depth = -1;
        }

        if (is_special && donors != NULL &&
            donors[PORT_ZW_SLOT_EXTRAS].selected &&
            !donors[PORT_ZW_SLOT_EXTRAS].empty &&
            compose_has_special_object(donors[PORT_ZW_SLOT_EXTRAS].model, record->node)) {
            replace_special = 1;
        }
        if (replace_special) {
            skip_special_depth = (int)record->depth;
            continue;
        }
        if (record->node >= 0x47u) {
            if (PortZwCompose_ChainSlotForRecord(body, i) < 0) return 0;
            keep_chain = PortZwCompose_ShouldKeepBodyChain(body, i, donors);
            if (!keep_chain) continue;
            has_mesh = record->size > 0x60u;
        } else {
            PortZwNodeSource source;
            if (!PortZwCompose_ResolveBodyNode(body, record->node, donors, &source)) return 0;
            geometry_origin = source.geometry_origin;
            skeleton_origin = source.skeleton_origin;
            has_mesh = source.has_mesh_record && record->size > 0x60u;
            if (geometry_origin != PORT_ZW_COMPOSE_BODY_ORIGIN) {
                geometry_record_index = -1;
                if (donors != NULL && geometry_origin >= 0 && geometry_origin < PORT_ZW_SLOT_COUNT &&
                    !donors[geometry_origin].empty && donors[geometry_origin].model != NULL) {
                    geometry_record_index = find_record_by_node(donors[geometry_origin].model, record->node);
                }
                has_mesh = geometry_record_index >= 0 &&
                           donors[geometry_origin].model->records[geometry_record_index].size > 0x60u;
            }
        }

        if (record->parent >= 0) {
            parent_plan = body_to_plan[(uint32_t)record->parent];
            if (parent_plan < 0) return 0;
        }
        if (plan.record_count >= PORT_ZW_COMPOSE_MAX_PLAN_RECORDS) return 0;
        entry = &plan.entries[plan.record_count];
        entry->header_origin = PORT_ZW_COMPOSE_BODY_ORIGIN;
        entry->geometry_origin = (int16_t)geometry_origin;
        entry->skeleton_origin = (int16_t)skeleton_origin;
        entry->parent_plan_index = parent_plan;
        entry->source_record_index = (uint16_t)i;
        entry->geometry_record_index = geometry_record_index >= 0 ? (uint16_t)geometry_record_index : UINT16_MAX;
        entry->source_node = record->node;
        entry->node = record->node;
        entry->depth = record->depth;
        entry->flags = (uint16_t)((has_mesh ? PORT_ZW_PLAN_HAS_MESH : 0u) |
                                  (record->node >= 0x47u ? PORT_ZW_PLAN_CHAIN : 0u) |
                                  (is_special ? PORT_ZW_PLAN_SPECIAL_OBJECT : 0u));
        body_to_plan[i] = (int16_t)plan.record_count;
        plan.record_count++;

    }

    /* Import donor-owned chains and the extras donor's replacement special objects. */
    if (donors != NULL) {
        for (slot = 0; slot < PORT_ZW_SLOT_COUNT; ++slot) {
            const PortZwComposeDonor *donor = &donors[slot];
            const PortZwModelInfo *model = donor->model;
            uint32_t j;
            if (!donor->selected || donor->empty) continue;
            if (!compose_validate_plan_model(model)) return 0;

            for (j = 0; j < model->record_count; ++j) {
                const PortZwModelRecord *root = &model->records[j];
                int is_chain_root, is_object_root, anchor_plan;
                uint16_t anchor_node;
                uint32_t end, length, a, k, insert_at;

                if (root->parent < 0 || (uint32_t)root->parent >= j ||
                    (uint32_t)root->parent >= model->record_count) continue;
                anchor_node = model->records[root->parent].node;
                is_chain_root = root->node >= 0x47u && anchor_node < 0x47u;
                is_object_root = slot == PORT_ZW_SLOT_EXTRAS &&
                                 root->node >= 0x40u && root->node <= 0x43u &&
                                 anchor_node < 0x40u && root->size > 0x60u;
                if (!is_chain_root && !is_object_root) continue;
                if (is_chain_root &&
                    !PortZwCompose_ShouldIncludeDonorChain(model, j, (int)slot, 0, 0, donors)) continue;
                if (root->node >= 0xa2u || anchor_node >= 0x47u) continue;

                anchor_plan = compose_find_body_plan_anchor(&plan, anchor_node);
                if (anchor_plan < 0) continue;
                end = j + 1u;
                while (end < model->record_count && model->records[end].depth > root->depth) ++end;
                length = end - j;
                if (length == 0u || plan.record_count + length > PORT_ZW_COMPOSE_MAX_PLAN_RECORDS) return 0;

                insert_at = (uint32_t)anchor_plan + 1u;
                memmove(&plan.entries[insert_at + length], &plan.entries[insert_at],
                        (size_t)(plan.record_count - insert_at) * sizeof(plan.entries[0]));
                for (k = 0; k < plan.record_count; ++k) {
                    if (k < insert_at) continue;
                    if (plan.entries[k + length].parent_plan_index >= (int16_t)insert_at)
                        plan.entries[k + length].parent_plan_index =
                            (int16_t)(plan.entries[k + length].parent_plan_index + (int16_t)length);
                }
                for (k = 0; k < body->record_count; ++k) {
                    if (body_to_plan[k] >= (int16_t)insert_at)
                        body_to_plan[k] = (int16_t)(body_to_plan[k] + (int16_t)length);
                }

                for (a = j; a < end; ++a) {
                    const PortZwModelRecord *source = &model->records[a];
                    PortZwComposeRecordPlanEntry *entry = &plan.entries[insert_at + (a - j)];
                    int16_t parent_index;
                    if (source->node >= 0xa2u || source->parent < -1 ||
                        (source->parent >= 0 && ((uint32_t)source->parent >= a ||
                         (uint32_t)source->parent >= model->record_count))) return 0;
                    if (a == j) {
                        parent_index = (int16_t)anchor_plan;
                    } else {
                        if ((uint32_t)source->parent < j || (uint32_t)source->parent >= a) return 0;
                        parent_index = (int16_t)(insert_at + ((uint32_t)source->parent - j));
                    }
                    entry->header_origin = (int16_t)slot;
                    entry->geometry_origin = (int16_t)slot;
                    entry->skeleton_origin = PORT_ZW_COMPOSE_BODY_ORIGIN;
                    entry->parent_plan_index = parent_index;
                    entry->source_record_index = (uint16_t)a;
                    entry->geometry_record_index = (uint16_t)a;
                    entry->source_node = source->node;
                    entry->node = source->node;
                    entry->depth = (uint16_t)(plan.entries[anchor_plan].depth + 1u +
                                               (source->depth - root->depth));
                    entry->flags = (uint16_t)((source->size > 0x60u ? PORT_ZW_PLAN_HAS_MESH : 0u) |
                                              (source->node >= 0x47u ? PORT_ZW_PLAN_CHAIN : 0u) |
                                              ((source->node >= 0x40u && source->node <= 0x43u)
                                                   ? PORT_ZW_PLAN_SPECIAL_OBJECT : 0u));
                }
                plan.record_count += length;
                j = end - 1u;
            }
        }
    }

    /* Insert per-slot overlays after their complete body subtree so they remain true siblings,
       not accidental parents of the body's child bones. */
    if (donors != NULL) {
        for (i = 0; i < body->record_count; ++i) {
            const PortZwModelRecord *body_record = &body->records[i];
            int layer_slot;
            const PortZwModelInfo *layer_model;
            int layer_record_index;
            int16_t primary_index;
            uint32_t insert_at, k;
            PortZwComposeRecordPlanEntry layer_entry;
            if (body_record->node >= 0x47u) continue;
            layer_slot = PortZwCompose_SlotForNode(body_record->node);
            if (layer_slot < 0 || !donors[layer_slot].layer_selected || donors[layer_slot].layer_empty) continue;
            layer_model = donors[layer_slot].layer_model;
            if (!compose_validate_plan_model(layer_model)) return 0;
            layer_record_index = find_record_by_node(layer_model, body_record->node);
            if (layer_record_index < 0 ||
                layer_model->records[layer_record_index].size <= PORT_ZW_MODEL_RECORD_DATA_OFFSET) continue;
            primary_index = body_to_plan[i];
            if (primary_index < 0 || (uint32_t)primary_index >= plan.record_count) return 0;
            if (plan.record_count >= PORT_ZW_MODEL_MAX_RECORDS) return 0;
            insert_at = (uint32_t)primary_index + 1u;
            while (insert_at < plan.record_count &&
                   plan.entries[insert_at].depth > plan.entries[primary_index].depth) ++insert_at;
            for (k = 0; k < plan.record_count; ++k) {
                if (plan.entries[k].parent_plan_index >= (int16_t)insert_at)
                    plan.entries[k].parent_plan_index++;
            }
            for (k = 0; k < body->record_count; ++k) {
                if (body_to_plan[k] >= (int16_t)insert_at) body_to_plan[k]++;
            }
            memmove(&plan.entries[insert_at + 1u], &plan.entries[insert_at],
                    (size_t)(plan.record_count - insert_at) * sizeof(plan.entries[0]));
            memset(&layer_entry, 0, sizeof(layer_entry));
            layer_entry.header_origin = PORT_ZW_COMPOSE_BODY_ORIGIN;
            layer_entry.geometry_origin = (int16_t)(PORT_ZW_COMPOSE_LAYER_ORIGIN_BASE + layer_slot);
            layer_entry.skeleton_origin = PORT_ZW_COMPOSE_BODY_ORIGIN;
            layer_entry.parent_plan_index = plan.entries[primary_index].parent_plan_index;
            layer_entry.source_record_index = (uint16_t)i;
            layer_entry.geometry_record_index = (uint16_t)layer_record_index;
            layer_entry.source_node = body_record->node;
            layer_entry.node = body_record->node;
            layer_entry.depth = body_record->depth;
            layer_entry.flags = PORT_ZW_PLAN_HAS_MESH | PORT_ZW_PLAN_LAYER;
            plan.entries[insert_at] = layer_entry;
            plan.record_count++;
        }
    }

    /* The hair slot and its optional overlay supply hair-painted strips on head/skull/face.
       Each source is a sibling layer; the filtered builder keeps only its hair textures. */
    if (donors != NULL) {
        uint32_t bank;
        for (bank = 0; bank < 2u; ++bank) {
            const PortZwComposeDonor *hair_donor = &donors[PORT_ZW_SLOT_HAIR];
            const PortZwModelInfo *hair_model =
                bank == 0u ? hair_donor->model : hair_donor->layer_model;
            int hair_origin = bank == 0u ? PORT_ZW_SLOT_HAIR :
                              PORT_ZW_COMPOSE_LAYER_ORIGIN_BASE + PORT_ZW_SLOT_HAIR;
            uint32_t body_index;
            if (bank == 0u) {
                if (!hair_donor->selected || hair_donor->empty) continue;
            } else {
                if (!hair_donor->layer_selected || hair_donor->layer_empty) continue;
            }
            if (!compose_validate_plan_model(hair_model)) return 0;
            for (body_index = 0; body_index < body->record_count; ++body_index) {
                const PortZwModelRecord *body_record = &body->records[body_index];
                int hair_record_index;
                int16_t primary_index;
                uint32_t insert_at, k;
                PortZwComposeRecordPlanEntry hair_entry;
                if (!PortZwCompose_IsHeadNode(body_record->node)) continue;
                hair_record_index = find_record_by_node(hair_model, body_record->node);
                if (hair_record_index < 0 ||
                    hair_model->records[hair_record_index].size <= PORT_ZW_MODEL_RECORD_DATA_OFFSET) continue;
                primary_index = body_to_plan[body_index];
                if (primary_index < 0 || (uint32_t)primary_index >= plan.record_count ||
                    plan.record_count >= PORT_ZW_MODEL_MAX_RECORDS) return 0;
                insert_at = (uint32_t)primary_index + 1u;
                while (insert_at < plan.record_count &&
                       plan.entries[insert_at].depth > plan.entries[primary_index].depth) ++insert_at;
                for (k = 0; k < plan.record_count; ++k) {
                    if (plan.entries[k].parent_plan_index >= (int16_t)insert_at)
                        plan.entries[k].parent_plan_index++;
                }
                for (k = 0; k < body->record_count; ++k) {
                    if (body_to_plan[k] >= (int16_t)insert_at) body_to_plan[k]++;
                }
                memmove(&plan.entries[insert_at + 1u], &plan.entries[insert_at],
                        (size_t)(plan.record_count - insert_at) * sizeof(plan.entries[0]));
                memset(&hair_entry, 0, sizeof(hair_entry));
                hair_entry.header_origin = PORT_ZW_COMPOSE_BODY_ORIGIN;
                hair_entry.geometry_origin = (int16_t)hair_origin;
                hair_entry.skeleton_origin = PORT_ZW_COMPOSE_BODY_ORIGIN;
                hair_entry.parent_plan_index = plan.entries[primary_index].parent_plan_index;
                hair_entry.source_record_index = (uint16_t)body_index;
                hair_entry.geometry_record_index = (uint16_t)hair_record_index;
                hair_entry.source_node = body_record->node;
                hair_entry.node = body_record->node;
                hair_entry.depth = body_record->depth;
                hair_entry.flags = PORT_ZW_PLAN_HAS_MESH | PORT_ZW_PLAN_LAYER;
                plan.entries[insert_at] = hair_entry;
                plan.record_count++;
            }
        }
    }

    /* Import hair/accessory chains belonging to each ordinary slot overlay. */
    if (donors != NULL) {
        for (slot = 0; slot < PORT_ZW_SLOT_COUNT; ++slot) {
            const PortZwComposeDonor *donor = &donors[slot];
            const PortZwModelInfo *model = donor->layer_model;
            uint32_t j;
            int origin = (int)(PORT_ZW_COMPOSE_LAYER_ORIGIN_BASE + slot);
            if (!donor->layer_selected || donor->layer_empty) continue;
            if (!compose_validate_plan_model(model)) return 0;
            for (j = 0; j < model->record_count; ++j) {
                const PortZwModelRecord *root = &model->records[j];
                uint16_t anchor_node;
                int anchor_plan;
                uint32_t end, length, a, k, insert_at;
                if (root->parent < 0 || (uint32_t)root->parent >= j ||
                    (uint32_t)root->parent >= model->record_count || root->node < 0x47u) continue;
                anchor_node = model->records[root->parent].node;
                if (anchor_node >= 0x47u ||
                    !PortZwCompose_ShouldIncludeDonorChain(model, j, (int)slot, 1, 0, donors)) continue;
                anchor_plan = compose_find_body_plan_anchor(&plan, anchor_node);
                if (anchor_plan < 0) continue;
                end = j + 1u;
                while (end < model->record_count && model->records[end].depth > root->depth) ++end;
                length = end - j;
                if (length == 0u || plan.record_count + length > PORT_ZW_COMPOSE_MAX_PLAN_RECORDS) return 0;
                insert_at = (uint32_t)anchor_plan + 1u;
                memmove(&plan.entries[insert_at + length], &plan.entries[insert_at],
                        (size_t)(plan.record_count - insert_at) * sizeof(plan.entries[0]));
                for (k = 0; k < plan.record_count; ++k) {
                    if (k < insert_at) continue;
                    if (plan.entries[k + length].parent_plan_index >= (int16_t)insert_at)
                        plan.entries[k + length].parent_plan_index =
                            (int16_t)(plan.entries[k + length].parent_plan_index + (int16_t)length);
                }
                for (k = 0; k < body->record_count; ++k) {
                    if (body_to_plan[k] >= (int16_t)insert_at)
                        body_to_plan[k] = (int16_t)(body_to_plan[k] + (int16_t)length);
                }
                for (a = j; a < end; ++a) {
                    const PortZwModelRecord *source = &model->records[a];
                    PortZwComposeRecordPlanEntry *entry = &plan.entries[insert_at + (a - j)];
                    int16_t parent_index;
                    if (source->node >= 0xa2u || source->parent < -1 ||
                        (source->parent >= 0 && ((uint32_t)source->parent >= a ||
                         (uint32_t)source->parent >= model->record_count))) return 0;
                    if (a == j) parent_index = (int16_t)anchor_plan;
                    else {
                        if ((uint32_t)source->parent < j || (uint32_t)source->parent >= a) return 0;
                        parent_index = (int16_t)(insert_at + ((uint32_t)source->parent - j));
                    }
                    entry->header_origin = (int16_t)origin;
                    entry->geometry_origin = (int16_t)origin;
                    entry->skeleton_origin = PORT_ZW_COMPOSE_BODY_ORIGIN;
                    entry->parent_plan_index = parent_index;
                    entry->source_record_index = (uint16_t)a;
                    entry->geometry_record_index = (uint16_t)a;
                    entry->source_node = source->node;
                    entry->node = source->node;
                    entry->depth = (uint16_t)(plan.entries[anchor_plan].depth + 1u +
                                               (source->depth - root->depth));
                    entry->flags = (uint16_t)((source->size > 0x60u ? PORT_ZW_PLAN_HAS_MESH : 0u) |
                                              PORT_ZW_PLAN_CHAIN);
                }
                plan.record_count += length;
                j = end - 1u;
            }
        }
    }

    /* Import chains owned by the four free-form layers. */
    if (extra_layers != NULL) {
        uint32_t layer_index;
        for (layer_index = 0; layer_index < PORT_ZW_COMPOSE_EXTRA_LAYER_COUNT; ++layer_index) {
            const PortZwComposeExtraLayer *layer = &extra_layers[layer_index];
            const PortZwModelInfo *model = layer->model;
            uint32_t j;
            int origin = (int)(PORT_ZW_COMPOSE_EXTRA_LAYER_ORIGIN_BASE + layer_index);
            if (!layer->selected) continue;
            if (layer->slot < 0 || layer->slot >= PORT_ZW_SLOT_COUNT ||
                !compose_validate_plan_model(model)) return 0;
            for (j = 0; j < model->record_count; ++j) {
                const PortZwModelRecord *root = &model->records[j];
                uint16_t anchor_node;
                int anchor_plan;
                uint32_t end, length, a, k, insert_at;
                if (root->parent < 0 || (uint32_t)root->parent >= j ||
                    (uint32_t)root->parent >= model->record_count ||
                    root->node < 0x47u) continue;
                anchor_node = model->records[root->parent].node;
                if (anchor_node >= 0x47u ||
                    !PortZwCompose_ShouldIncludeDonorChain(model, j, layer->slot, 1,
                                                           layer->tail, donors)) continue;
                anchor_plan = compose_find_body_plan_anchor(&plan, anchor_node);
                if (anchor_plan < 0) continue;
                end = j + 1u;
                while (end < model->record_count && model->records[end].depth > root->depth) ++end;
                length = end - j;
                if (length == 0u || plan.record_count + length > PORT_ZW_COMPOSE_MAX_PLAN_RECORDS) return 0;
                insert_at = (uint32_t)anchor_plan + 1u;
                memmove(&plan.entries[insert_at + length], &plan.entries[insert_at],
                        (size_t)(plan.record_count - insert_at) * sizeof(plan.entries[0]));
                for (k = 0; k < plan.record_count; ++k) {
                    if (k < insert_at) continue;
                    if (plan.entries[k + length].parent_plan_index >= (int16_t)insert_at)
                        plan.entries[k + length].parent_plan_index =
                            (int16_t)(plan.entries[k + length].parent_plan_index + (int16_t)length);
                }
                for (k = 0; k < body->record_count; ++k) {
                    if (body_to_plan[k] >= (int16_t)insert_at)
                        body_to_plan[k] = (int16_t)(body_to_plan[k] + (int16_t)length);
                }
                for (a = j; a < end; ++a) {
                    const PortZwModelRecord *source = &model->records[a];
                    PortZwComposeRecordPlanEntry *entry = &plan.entries[insert_at + (a - j)];
                    int16_t parent_index;
                    if (source->node >= 0xa2u || source->parent < -1 ||
                        (source->parent >= 0 && ((uint32_t)source->parent >= a ||
                         (uint32_t)source->parent >= model->record_count))) return 0;
                    if (a == j) parent_index = (int16_t)anchor_plan;
                    else {
                        if ((uint32_t)source->parent < j || (uint32_t)source->parent >= a) return 0;
                        parent_index = (int16_t)(insert_at + ((uint32_t)source->parent - j));
                    }
                    entry->header_origin = (int16_t)origin;
                    entry->geometry_origin = (int16_t)origin;
                    entry->skeleton_origin = PORT_ZW_COMPOSE_BODY_ORIGIN;
                    entry->parent_plan_index = parent_index;
                    entry->source_record_index = (uint16_t)a;
                    entry->geometry_record_index = (uint16_t)a;
                    entry->source_node = source->node;
                    entry->node = source->node;
                    entry->depth = (uint16_t)(plan.entries[anchor_plan].depth + 1u +
                                               (source->depth - root->depth));
                    entry->flags = (uint16_t)((source->size > 0x60u ? PORT_ZW_PLAN_HAS_MESH : 0u) |
                                              (source->node >= 0x47u ? PORT_ZW_PLAN_CHAIN : 0u) |
                                              ((source->node >= 0x40u && source->node <= 0x43u)
                                                   ? PORT_ZW_PLAN_SPECIAL_OBJECT : 0u));
                }
                plan.record_count += length;
                j = end - 1u;
            }
        }
    }

    /* Add each selected extended layer as a sibling mesh on its mapped body nodes. */
    if (extra_layers != NULL) {
        uint32_t layer_index;
        for (layer_index = 0; layer_index < PORT_ZW_COMPOSE_EXTRA_LAYER_COUNT; ++layer_index) {
            const PortZwComposeExtraLayer *layer = &extra_layers[layer_index];
            const PortZwModelInfo *layer_model = layer->model;
            uint32_t body_index;
            int origin = (int)(PORT_ZW_COMPOSE_EXTRA_LAYER_ORIGIN_BASE + layer_index);
            if (!layer->selected) continue;
            if (layer->slot < 0 || layer->slot >= PORT_ZW_SLOT_COUNT ||
                !compose_validate_plan_model(layer_model)) return 0;
            for (body_index = 0; body_index < body->record_count; ++body_index) {
                const PortZwModelRecord *body_record = &body->records[body_index];
                int16_t primary_index;
                int layer_record_index;
                uint32_t insert_at, k;
                PortZwComposeRecordPlanEntry layer_entry;
                if (body_record->node >= 0x47u ||
                    PortZwCompose_SlotForNode(body_record->node) != layer->slot) continue;
                layer_record_index = find_record_by_node(layer_model, body_record->node);
                if (layer_record_index < 0 ||
                    layer_model->records[layer_record_index].size <= PORT_ZW_MODEL_RECORD_DATA_OFFSET) continue;
                primary_index = body_to_plan[body_index];
                if (primary_index < 0 || (uint32_t)primary_index >= plan.record_count) return 0;
                if (plan.record_count >= PORT_ZW_COMPOSE_MAX_PLAN_RECORDS) return 0;
                insert_at = (uint32_t)primary_index + 1u;
                while (insert_at < plan.record_count &&
                       plan.entries[insert_at].depth > plan.entries[primary_index].depth) ++insert_at;
                for (k = 0; k < plan.record_count; ++k) {
                    if (plan.entries[k].parent_plan_index >= (int16_t)insert_at)
                        plan.entries[k].parent_plan_index++;
                }
                for (k = 0; k < body->record_count; ++k) {
                    if (body_to_plan[k] >= (int16_t)insert_at) body_to_plan[k]++;
                }
                memmove(&plan.entries[insert_at + 1u], &plan.entries[insert_at],
                        (size_t)(plan.record_count - insert_at) * sizeof(plan.entries[0]));
                memset(&layer_entry, 0, sizeof(layer_entry));
                layer_entry.header_origin = PORT_ZW_COMPOSE_BODY_ORIGIN;
                layer_entry.geometry_origin = (int16_t)origin;
                layer_entry.skeleton_origin = PORT_ZW_COMPOSE_BODY_ORIGIN;
                layer_entry.parent_plan_index = plan.entries[primary_index].parent_plan_index;
                layer_entry.source_record_index = (uint16_t)body_index;
                layer_entry.geometry_record_index = (uint16_t)layer_record_index;
                layer_entry.source_node = body_record->node;
                layer_entry.node = body_record->node;
                layer_entry.depth = body_record->depth;
                layer_entry.flags = PORT_ZW_PLAN_HAS_MESH | PORT_ZW_PLAN_LAYER;
                plan.entries[insert_at] = layer_entry;
                plan.record_count++;
            }
        }
    }

    /* Preserve body IDs; donor chain IDs that collide are assigned the next free native node. */
    for (i = 0; i < plan.record_count; ++i) {
        const PortZwComposeRecordPlanEntry *entry = &plan.entries[i];
        if (entry->node < 0xa2u &&
            (entry->node < 0x47u || entry->header_origin == PORT_ZW_COMPOSE_BODY_ORIGIN)) {
            used[entry->node] = 1u;
        }
    }
    {
        uint16_t next_node = 0x47u;
        for (i = 0; i < plan.record_count; ++i) {
            PortZwComposeRecordPlanEntry *entry = &plan.entries[i];
            if (entry->node >= 0x47u && entry->header_origin != PORT_ZW_COMPOSE_BODY_ORIGIN) {
                if (entry->node >= 0xa2u) return 0;
                if (used[entry->node]) {
                    while (next_node < 0xa2u && used[next_node]) ++next_node;
                    if (next_node >= 0xa2u) return 0;
                    entry->node = next_node;
                }
            }
            if (entry->node < 0xa2u) used[entry->node] = 1u;
        }
    }

    *out = plan;
    return 1;
}




int PortZwCompose_BuildChainBindings(const PortZwComposeRecordPlan *plan,
                                     PortZwChainBinding *bindings, size_t capacity,
                                     size_t *out_count) {
    PortZwChainBinding result[PORT_ZW_MODEL_NODE_COUNT];
    size_t count = 0u;
    uint32_t i;
    if (out_count == NULL) return 0;
    *out_count = 0u;
    if (plan == NULL || plan->record_count > PORT_ZW_COMPOSE_MAX_PLAN_RECORDS ||
        (capacity != 0u && bindings == NULL)) return 0;
    for (i = 0; i < plan->record_count; ++i) {
        const PortZwComposeRecordPlanEntry *entry = &plan->entries[i];
        size_t j;
        if ((entry->flags & PORT_ZW_PLAN_CHAIN) == 0u) continue;
        if (entry->node < 0x47u || entry->node >= PORT_ZW_MODEL_NODE_COUNT ||
            entry->source_node < 0x47u || entry->source_node >= PORT_ZW_MODEL_NODE_COUNT ||
            entry->geometry_origin < 0 ||
            entry->geometry_origin >= (int16_t)PORT_ZW_COMPOSE_ORIGIN_COUNT ||
            count >= PORT_ZW_MODEL_NODE_COUNT) return 0;
        for (j = 0; j < count; ++j)
            if (result[j].output_node == entry->node) return 0;
        result[count].output_node = (uint8_t)entry->node;
        result[count].source_origin = entry->geometry_origin;
        result[count].source_node = (uint8_t)entry->source_node;
        result[count].reserved = 0u;
        ++count;
    }
    if (count > capacity) return 0;
    if (count != 0u) memcpy(bindings, result, count * sizeof(result[0]));
    *out_count = count;
    return 1;
}

int PortZwCompose_BuildRecordPlan(const PortZwModelInfo *body,
                                  const PortZwComposeDonor donors[PORT_ZW_SLOT_COUNT],
                                  PortZwComposeRecordPlan *out) {
    return PortZwCompose_BuildRecordPlanEx(body, donors, NULL, out);
}


int PortZwCompose_FilterAndRewriteOverlayRecord(
    const void *model_bytes, size_t model_size, const PortZwModelInfo *model,
    uint32_t record_index, int mode,
    const void *face_model_bytes, size_t face_model_size, const PortZwModelInfo *face_model,
    float face_threshold, void **out_record, size_t *out_record_size) {
    uint32_t *hair_keys = NULL;
    float *face_points = NULL;
    uint8_t *keep_mask = NULL;
    size_t hair_count = 0u, face_count = 0u;
    int ok = 0;
    if (out_record == NULL || out_record_size == NULL) return 0;
    *out_record = NULL;
    *out_record_size = 0u;
    if (model_bytes == NULL || model == NULL || record_index >= model->record_count ||
        model->record_count > PORT_ZW_MODEL_MAX_RECORDS ||
        model->batch_count > PORT_ZW_MODEL_MAX_BATCHES ||
        mode < 0 || mode > 2 || !isfinite(face_threshold) || face_threshold < 0.0f ||
        (mode == 2 && (face_model_bytes == NULL || face_model == NULL)) ||
        (mode != 2 && face_threshold != 0.0f)) return 0;
    {
        const PortZwModelRecord *record = &model->records[record_index];
        uint32_t i;
        int has_batches = 0;
        if (record->offset > model_size || record->size > model_size - record->offset)
            return 0;
        for (i = 0; i < model->batch_count; ++i) {
            if (model->batches[i].record_index == record_index) {
                has_batches = 1;
                break;
            }
        }
        if (!has_batches) {
            void *copy = malloc(record->size ? record->size : 1u);
            if (copy == NULL) return 0;
            if (record->size != 0u)
                memcpy(copy, (const unsigned char *)model_bytes + record->offset, record->size);
            *out_record = copy;
            *out_record_size = record->size;
            return 1;
        }
    }
    keep_mask = (uint8_t *)calloc(model->batch_count ? model->batch_count : 1u, 1u);
    if (keep_mask == NULL) goto done;
    if (mode != 0) {
        hair_keys = (uint32_t *)calloc(PORT_ZW_TEXTURE_MAX_ENTRIES, sizeof(uint32_t));
        if (hair_keys == NULL ||
            !PortZwCompose_CollectHairTextureKeys(model, hair_keys,
                PORT_ZW_TEXTURE_MAX_ENTRIES, &hair_count)) goto done;
    }
    if (mode == 2) {
        face_points = (float *)calloc(2048u * 3u, sizeof(float));
        if (face_points == NULL ||
            !PortZwCompose_CollectFacePoints(face_model_bytes, face_model_size,
                face_model, face_points, 2048u, &face_count)) goto done;
        if (face_count == 0u) face_threshold = 0.0f;
    }
    if (!PortZwCompose_FilterOverlayBatches(model_bytes, model_size, model,
            record_index, mode, hair_keys, hair_count, face_points, face_count,
            face_threshold, keep_mask, model->batch_count)) goto done;
    ok = PortZwCompose_RewriteRecordBatches(model_bytes, model_size, model,
            record_index, keep_mask, model->batch_count, out_record, out_record_size);
done:
    free(hair_keys);
    free(face_points);
    free(keep_mask);
    return ok;
}

static int compose_seams_keep_body_only(const PortZwComposeModelSource *body_source,
                                         const PortZwComposeRecordPlan *plan) {
    const PortZwModelInfo *model = body_source->model;
    const unsigned char *bytes = (const unsigned char *)body_source->bytes;
    uint32_t i, j, record_end = 0u;
    size_t vertex_bytes, triangle_bytes, vertex_end, triangle_end;
    if (model->seams.offset == 0u) return 0;
    if (model->record_count == 0u || model->record_count > PORT_ZW_MODEL_MAX_RECORDS ||
        model->seams.vertex_count == 0u || model->seams.triangle_count == 0u ||
        (model->seams.offset & 0x0fu) != 0u ||
        model->seams.offset > body_source->size || body_source->size - model->seams.offset < 0x10u ||
        (model->seams.vertex_offset & 0x0fu) != 0u ||
        (model->seams.triangle_offset & 0x0fu) != 0u ||
        model->seams.vertex_offset < model->seams.offset + 0x10u ||
        model->seams.triangle_offset < model->seams.offset + 0x10u ||
        model->seams.vertex_offset > body_source->size ||
        model->seams.triangle_offset > body_source->size ||
        (size_t)model->seams.vertex_count >
            (body_source->size - model->seams.vertex_offset) / PORT_ZW_MODEL_SEAM_VERTEX_STRIDE ||
        (size_t)model->seams.triangle_count >
            (body_source->size - model->seams.triangle_offset) / PORT_ZW_MODEL_SEAM_TRIANGLE_STRIDE) return 0;
    for (i = 0; i < model->record_count; ++i) {
        uint64_t end = (uint64_t)model->records[i].offset + model->records[i].size;
        if (end > body_source->size || end > UINT32_MAX) return 0;
        if (end > record_end) record_end = (uint32_t)end;
    }
    vertex_bytes = (size_t)model->seams.vertex_count * PORT_ZW_MODEL_SEAM_VERTEX_STRIDE;
    triangle_bytes = (size_t)model->seams.triangle_count * PORT_ZW_MODEL_SEAM_TRIANGLE_STRIDE;
    vertex_end = (size_t)model->seams.vertex_offset + vertex_bytes;
    triangle_end = (size_t)model->seams.triangle_offset + triangle_bytes;
    if (model->seams.offset < record_end || model->seams.vertex_offset < record_end ||
        model->seams.triangle_offset < record_end ||
        vertex_end > body_source->size || triangle_end > body_source->size ||
        (model->seams.vertex_offset < triangle_end &&
         model->seams.triangle_offset < vertex_end)) return 0;
    for (i = 0; i < model->seams.vertex_count; ++i) {
        const unsigned char *vertex = bytes + model->seams.vertex_offset +
            (size_t)i * PORT_ZW_MODEL_SEAM_VERTEX_STRIDE;
        uint32_t node = compose_read_le32(vertex + 0x1cu);
        int retained = 0;
        if (node >= 0x47u) return 0;
        for (j = 0; j < plan->record_count; ++j) {
            const PortZwComposeRecordPlanEntry *entry = &plan->entries[j];
            if (entry->node != node) continue;
            retained = entry->header_origin == PORT_ZW_COMPOSE_BODY_ORIGIN &&
                       entry->geometry_origin == PORT_ZW_COMPOSE_BODY_ORIGIN &&
                       entry->source_node == node;
            break;
        }
        if (!retained) return 0;
    }
    return 1;
}

static size_t compose_align16_size(size_t value) {
    return (value + 15u) & ~(size_t)15u;
}


int PortZwCompose_BuildOverlayFilters(
    const PortZwComposeRecordPlan *plan,
    PortZwComposeOverlayFilter *filters, size_t capacity) {
    PortZwComposeOverlayFilter planned[PORT_ZW_COMPOSE_MAX_PLAN_RECORDS];
    uint32_t i, j;
    if (plan == NULL || filters == NULL || plan->record_count == 0u ||
        plan->record_count > PORT_ZW_MODEL_MAX_RECORDS || capacity < plan->record_count)
        return 0;
    memset(planned, 0, (size_t)plan->record_count * sizeof(planned[0]));
    for (i = 0; i < plan->record_count; ++i) planned[i].face_origin = -1;
    for (i = 0; i < plan->record_count; ++i) {
        const PortZwComposeRecordPlanEntry *entry = &plan->entries[i];
        int is_primary_hair = entry->geometry_origin == PORT_ZW_SLOT_HAIR;
        int is_layer_hair = entry->geometry_origin ==
                            PORT_ZW_COMPOSE_LAYER_ORIGIN_BASE + PORT_ZW_SLOT_HAIR;
        int has_hair = 0;
        if (!PortZwCompose_IsHeadNode(entry->node)) continue;
        if (is_primary_hair || is_layer_hair) {
            if ((entry->flags & (PORT_ZW_PLAN_HAS_MESH | PORT_ZW_PLAN_LAYER)) !=
                (PORT_ZW_PLAN_HAS_MESH | PORT_ZW_PLAN_LAYER)) return 0;
            planned[i].mode = 2u;
            planned[i].face_origin = (int16_t)entry->geometry_origin;
            planned[i].face_threshold = is_layer_hair ? 0.25f : 0.0f;
            continue;
        }
        for (j = 0; j < plan->record_count; ++j) {
            const PortZwComposeRecordPlanEntry *candidate = &plan->entries[j];
            if (candidate->node == entry->node &&
                (candidate->geometry_origin == PORT_ZW_SLOT_HAIR ||
                 candidate->geometry_origin ==
                     PORT_ZW_COMPOSE_LAYER_ORIGIN_BASE + PORT_ZW_SLOT_HAIR) &&
                (candidate->flags & (PORT_ZW_PLAN_HAS_MESH | PORT_ZW_PLAN_LAYER)) ==
                    (PORT_ZW_PLAN_HAS_MESH | PORT_ZW_PLAN_LAYER)) {
                has_hair = 1;
                break;
            }
        }
        if (has_hair && (entry->flags & PORT_ZW_PLAN_HAS_MESH) != 0u)
            planned[i].mode = 1u;
    }
    memcpy(filters, planned, (size_t)plan->record_count * sizeof(planned[0]));
    return 1;
}

static int compose_build_mesh_stream_filtered(
    const PortZwComposeModelSource sources[PORT_ZW_TEXTURE_MAX_ORIGINS],
    const PortZwComposeRecordPlan *plan,
    const PortZwComposeOverlayFilter *filters, size_t filter_count,
    void **out_bytes, size_t *out_size) {
    const PortZwComposeModelSource *body_source;
    const PortZwModelInfo *body_model;
    unsigned char *output = NULL;
    size_t total, offset, seam_offset = 0u, seam_vertex_offset = 0u, seam_triangle_offset = 0u;
    int keep_seams;
    void *rewritten[PORT_ZW_COMPOSE_MAX_PLAN_RECORDS] = {0};
    size_t rewritten_sizes[PORT_ZW_COMPOSE_MAX_PLAN_RECORDS] = {0};
    uint32_t i;

    if (out_bytes == NULL || out_size == NULL) return 0;
    *out_bytes = NULL;
    *out_size = 0u;
    if (sources == NULL || plan == NULL || plan->record_count == 0u ||
        plan->record_count > PORT_ZW_MODEL_MAX_RECORDS ||
        (filters != NULL && filter_count < plan->record_count) ||
        (filters == NULL && filter_count != 0u)) goto fail;

    body_source = &sources[PORT_ZW_COMPOSE_BODY_ORIGIN];
    body_model = body_source->model;
    if (body_source->bytes == NULL || body_model == NULL ||
        body_source->size < PORT_ZW_MODEL_HEADER_MIN_SIZE ||
        body_source->size > UINT32_MAX ||
        compose_read_le32((const unsigned char *)body_source->bytes) != 0x6c646d70u ||
        body_model->record_count == 0u ||
        body_model->record_count > PORT_ZW_MODEL_MAX_RECORDS ||
        body_model->records_offset < PORT_ZW_MODEL_HEADER_MIN_SIZE ||
        body_model->records_offset > body_source->size ||
        (body_model->records_offset & 0x0fu) != 0u) goto fail;

    keep_seams = compose_seams_keep_body_only(body_source, plan);
    total = body_model->records_offset;
    for (i = 0; i < plan->record_count; ++i) {
        const PortZwComposeRecordPlanEntry *entry = &plan->entries[i];
        int use_geometry = (entry->flags & PORT_ZW_PLAN_HAS_MESH) != 0u;
        int source_origin = use_geometry ? entry->geometry_origin : entry->header_origin;
        uint16_t source_index = use_geometry ? entry->geometry_record_index : entry->source_record_index;
        const PortZwComposeModelSource *header_source;
        const PortZwComposeModelSource *source;
        const PortZwModelRecord *header_record;
        const PortZwModelRecord *record;
        size_t copy_size;

        if (entry->depth > PORT_ZW_MODEL_NATIVE_MAX_RECORD_DEPTH ||
            entry->header_origin < 0 || entry->header_origin >= (int)PORT_ZW_COMPOSE_ORIGIN_COUNT ||
            entry->source_record_index == UINT16_MAX ||
            source_origin < 0 || source_origin >= (int)PORT_ZW_COMPOSE_ORIGIN_COUNT ||
            source_index == UINT16_MAX || entry->node >= PORT_ZW_MODEL_NODE_COUNT) goto fail;
        header_source = &sources[entry->header_origin];
        if (header_source->bytes == NULL || header_source->model == NULL ||
            header_source->size < PORT_ZW_MODEL_HEADER_MIN_SIZE ||
            header_source->size > UINT32_MAX ||
            compose_read_le32((const unsigned char *)header_source->bytes) != 0x6c646d70u ||
            entry->source_record_index >= header_source->model->record_count ||
            header_source->model->record_count > PORT_ZW_MODEL_MAX_RECORDS) goto fail;
        header_record = &header_source->model->records[entry->source_record_index];
        if (header_record->node != entry->source_node ||
            header_record->offset > header_source->size ||
            PORT_ZW_MODEL_RECORD_HEADER_SIZE > header_source->size - header_record->offset) goto fail;
        source = &sources[source_origin];
        if (source->bytes == NULL || source->model == NULL ||
            source->size < PORT_ZW_MODEL_HEADER_MIN_SIZE || source->size > UINT32_MAX ||
            compose_read_le32((const unsigned char *)source->bytes) != 0x6c646d70u ||
            source_index >= source->model->record_count ||
            source->model->record_count > PORT_ZW_MODEL_MAX_RECORDS) goto fail;
        record = &source->model->records[source_index];
        copy_size = use_geometry ? record->size : PORT_ZW_MODEL_RECORD_HEADER_SIZE;
        if (record->offset > source->size || copy_size > source->size - record->offset ||
            copy_size < PORT_ZW_MODEL_RECORD_HEADER_SIZE || (copy_size & 0x0fu) != 0u ||
            record->node != entry->source_node) goto fail;
        if (entry->parent_plan_index < -1 ||
            (entry->parent_plan_index >= 0 &&
             ((uint32_t)entry->parent_plan_index >= i ||
              plan->entries[entry->parent_plan_index].depth + 1u != entry->depth)) ||
            (entry->parent_plan_index < 0 && entry->depth != 0u)) goto fail;
        if (filters != NULL && filters[i].mode != 0u) {
            const PortZwComposeModelSource *face_source = NULL;
            if (!use_geometry || !PortZwCompose_IsHeadNode(entry->node) ||
                filters[i].mode > 2u) goto fail;
            if (filters[i].mode == 1u) {
                int has_hair_overlay = 0;
                uint32_t filter_index;
                if (entry->geometry_origin == PORT_ZW_SLOT_HAIR ||
                    entry->geometry_origin == PORT_ZW_COMPOSE_LAYER_ORIGIN_BASE + PORT_ZW_SLOT_HAIR)
                    goto fail;
                for (filter_index = 0; filter_index < plan->record_count; ++filter_index) {
                    const PortZwComposeRecordPlanEntry *candidate = &plan->entries[filter_index];
                    if (filters[filter_index].mode == 2u && candidate->node == entry->node &&
                        (candidate->geometry_origin == PORT_ZW_SLOT_HAIR ||
                         candidate->geometry_origin ==
                             PORT_ZW_COMPOSE_LAYER_ORIGIN_BASE + PORT_ZW_SLOT_HAIR)) {
                        has_hair_overlay = 1;
                        break;
                    }
                }
                if (!has_hair_overlay) goto fail;
            }
            if (filters[i].mode == 2u) {
                int has_base_filter = 0, has_base_mesh = 0;
                uint32_t filter_index;
                if ((entry->flags & PORT_ZW_PLAN_LAYER) == 0u ||
                    (entry->geometry_origin != PORT_ZW_SLOT_HAIR &&
                     entry->geometry_origin != PORT_ZW_COMPOSE_LAYER_ORIGIN_BASE + PORT_ZW_SLOT_HAIR))
                    goto fail;
                for (filter_index = 0; filter_index < plan->record_count; ++filter_index) {
                    const PortZwComposeRecordPlanEntry *candidate = &plan->entries[filter_index];
                    if (candidate->node != entry->node ||
                        candidate->geometry_origin == PORT_ZW_SLOT_HAIR ||
                        candidate->geometry_origin ==
                            PORT_ZW_COMPOSE_LAYER_ORIGIN_BASE + PORT_ZW_SLOT_HAIR ||
                        (candidate->flags & PORT_ZW_PLAN_HAS_MESH) == 0u) continue;
                    has_base_mesh = 1;
                    if (filters[filter_index].mode == 1u) has_base_filter = 1;
                }
                if (has_base_mesh && !has_base_filter) goto fail;
            }
            if (filters[i].mode == 1u && filters[i].face_threshold != 0.0f) goto fail;
            if (filters[i].mode == 2u) {
                int face_origin = filters[i].face_origin < 0 ? source_origin : filters[i].face_origin;
                if (face_origin < 0 || face_origin >= (int)PORT_ZW_COMPOSE_ORIGIN_COUNT) goto fail;
                if (entry->geometry_origin == PORT_ZW_SLOT_HAIR &&
                    filters[i].face_threshold != 0.0f) goto fail;
                if (entry->geometry_origin ==
                        PORT_ZW_COMPOSE_LAYER_ORIGIN_BASE + PORT_ZW_SLOT_HAIR &&
                    (filters[i].face_threshold != 0.25f ||
                     face_origin != entry->geometry_origin)) goto fail;
                face_source = &sources[face_origin];
                if (face_source->bytes == NULL || face_source->model == NULL) goto fail;
            }
            if (!PortZwCompose_FilterAndRewriteOverlayRecord(
                    source->bytes, source->size, source->model, source_index,
                    filters[i].mode,
                    face_source != NULL ? face_source->bytes : NULL,
                    face_source != NULL ? face_source->size : 0u,
                    face_source != NULL ? face_source->model : NULL,
                    filters[i].face_threshold, &rewritten[i], &rewritten_sizes[i])) goto fail;
            copy_size = rewritten_sizes[i];
        }
        if (total > SIZE_MAX - copy_size || total + copy_size > UINT32_MAX) goto fail;
        total += copy_size;
    }
    if (keep_seams) {
        size_t vertex_bytes = (size_t)body_model->seams.vertex_count * PORT_ZW_MODEL_SEAM_VERTEX_STRIDE;
        size_t triangle_bytes = (size_t)body_model->seams.triangle_count * PORT_ZW_MODEL_SEAM_TRIANGLE_STRIDE;
        seam_offset = compose_align16_size(total);
        seam_vertex_offset = seam_offset + 0x10u;
        seam_triangle_offset = compose_align16_size(seam_vertex_offset + vertex_bytes);
        if (seam_triangle_offset > SIZE_MAX - triangle_bytes ||
            seam_triangle_offset + triangle_bytes > UINT32_MAX) goto fail;
        total = seam_triangle_offset + triangle_bytes;
    }

    output = (unsigned char *)calloc(1u, total);
    if (output == NULL) goto fail;
    memcpy(output, body_source->bytes, body_model->records_offset);
    offset = body_model->records_offset;

    for (i = 0; i < plan->record_count; ++i) {
        const PortZwComposeRecordPlanEntry *entry = &plan->entries[i];
        int use_geometry = (entry->flags & PORT_ZW_PLAN_HAS_MESH) != 0u;
        int source_origin = use_geometry ? entry->geometry_origin : entry->header_origin;
        uint16_t source_index = use_geometry ? entry->geometry_record_index : entry->source_record_index;
        const PortZwComposeModelSource *source = &sources[source_origin];
        const PortZwModelRecord *record = &source->model->records[source_index];
        size_t copy_size = rewritten[i] != NULL ? rewritten_sizes[i] :
                           (use_geometry ? record->size : PORT_ZW_MODEL_RECORD_HEADER_SIZE);
        uint16_t next_depth = i + 1u < plan->record_count ? plan->entries[i + 1u].depth : 0u;
        uint16_t pop;
        unsigned char *dst = output + offset;

        if (next_depth > (uint16_t)(entry->depth + 1u)) {
            goto fail;
        }
        pop = (uint16_t)(entry->depth + 1u - next_depth);
        if (rewritten[i] != NULL) memcpy(dst, rewritten[i], copy_size);
        else memcpy(dst, (const unsigned char *)source->bytes + record->offset, copy_size);
        compose_write_le32(dst, (uint32_t)copy_size);
        compose_write_le16(dst + 4u, pop);
        compose_write_le16(dst + 6u, i + 1u == plan->record_count ? 1u : 0u);
        compose_write_le16(dst + PORT_ZW_MODEL_RECORD_NODE_OFFSET, entry->node);
        if (!use_geometry) compose_write_le16(dst + 8u, 0u);
        offset += copy_size;
    }

    compose_write_le32(output + 8u, plan->record_count);
    if (keep_seams) {
        size_t vertex_bytes = (size_t)body_model->seams.vertex_count * PORT_ZW_MODEL_SEAM_VERTEX_STRIDE;
        size_t triangle_bytes = (size_t)body_model->seams.triangle_count * PORT_ZW_MODEL_SEAM_TRIANGLE_STRIDE;
        const unsigned char *body_bytes = (const unsigned char *)body_source->bytes;
        memcpy(output + seam_vertex_offset, body_bytes + body_model->seams.vertex_offset, vertex_bytes);
        memcpy(output + seam_triangle_offset, body_bytes + body_model->seams.triangle_offset, triangle_bytes);
        compose_write_le32(output + seam_offset, body_model->seams.vertex_count);
        compose_write_le32(output + seam_offset + 4u, body_model->seams.triangle_count);
        compose_write_le32(output + seam_offset + 8u, (uint32_t)seam_vertex_offset);
        compose_write_le32(output + seam_offset + 12u, (uint32_t)seam_triangle_offset);
        compose_write_le32(output + 0x70u, (uint32_t)seam_offset);
    } else {
        compose_write_le32(output + 0x70u, 0u);
    }
    *out_bytes = output;
    *out_size = total;
    for (i = 0; i < plan->record_count; ++i) free(rewritten[i]);
    return 1;
fail:
    if (rewritten[0] != NULL || plan != NULL) {
        uint32_t cleanup_count = plan != NULL && plan->record_count <= PORT_ZW_COMPOSE_MAX_PLAN_RECORDS ?
                                 plan->record_count : PORT_ZW_COMPOSE_MAX_PLAN_RECORDS;
        uint32_t cleanup_index;
        for (cleanup_index = 0; cleanup_index < cleanup_count; ++cleanup_index)
            free(rewritten[cleanup_index]);
    }
    free(output);
    if (out_bytes != NULL) *out_bytes = NULL;
    if (out_size != NULL) *out_size = 0u;
    return 0;
}

int PortZwCompose_BuildMeshStreamFiltered(
    const PortZwComposeModelSource sources[PORT_ZW_TEXTURE_MAX_ORIGINS],
    const PortZwComposeRecordPlan *plan,
    const PortZwComposeOverlayFilter *filters, size_t filter_count,
    void **out_bytes, size_t *out_size) {
    if (filters == NULL || plan == NULL || filter_count < plan->record_count) {
        if (out_bytes != NULL) *out_bytes = NULL;
        if (out_size != NULL) *out_size = 0u;
        return 0;
    }
    return compose_build_mesh_stream_filtered(sources, plan, filters, filter_count,
                                               out_bytes, out_size);
}

int PortZwCompose_BuildMeshStream(
    const PortZwComposeModelSource sources[PORT_ZW_TEXTURE_MAX_ORIGINS],
    const PortZwComposeRecordPlan *plan, void **out_bytes, size_t *out_size) {
    return compose_build_mesh_stream_filtered(sources, plan, NULL, 0u,
                                               out_bytes, out_size);
}





int PortZwCompose_RewriteRecordBatches(
    const void *model_bytes, size_t model_size, const PortZwModelInfo *model,
    uint32_t record_index, const uint8_t *keep_mask, size_t keep_count,
    void **out_record, size_t *out_record_size) {
    const unsigned char *bytes = (const unsigned char *)model_bytes;
    const PortZwModelRecord *record;
    unsigned char *output;
    size_t cursor, end, write_at, tail_size;
    uint32_t batch_seen = 0u, expected_batches = 0u, kept_vertices = 0u, i;
    float lo[3] = {FLT_MAX, FLT_MAX, FLT_MAX};
    float hi[3] = {-FLT_MAX, -FLT_MAX, -FLT_MAX};
    int have_vertex = 0, dma_end = 0;
    if (out_record == NULL || out_record_size == NULL) return 0;
    *out_record = NULL;
    *out_record_size = 0u;
    if (bytes == NULL || model == NULL || keep_mask == NULL ||
        record_index >= model->record_count || model->record_count > PORT_ZW_MODEL_MAX_RECORDS ||
        model->batch_count > PORT_ZW_MODEL_MAX_BATCHES || keep_count < model->batch_count ||
        model_size > UINT32_MAX) return 0;
    record = &model->records[record_index];
    if (record->offset > model_size || record->size > model_size - record->offset ||
        record->size < PORT_ZW_MODEL_RECORD_DATA_OFFSET || (record->size & 0x0fu) != 0u) return 0;
    for (i = 0; i < model->batch_count; ++i) {
        const PortZwModelBatch *batch = &model->batches[i];
        if (batch->record_index != record_index) continue;
        ++expected_batches;
        if (batch->vertex_count > (UINT32_MAX - kept_vertices)) return 0;
        if (keep_mask[i]) {
            uint32_t v;
            if (batch->vertex_offset > model_size ||
                batch->vertex_count > (model_size - batch->vertex_offset) / PORT_ZW_MODEL_VERTEX_STRIDE)
                return 0;
            for (v = 0; v < batch->vertex_count; ++v) {
                const unsigned char *vertex = bytes + batch->vertex_offset +
                                              (size_t)v * PORT_ZW_MODEL_VERTEX_STRIDE;
                uint32_t axis;
                for (axis = 0; axis < 3u; ++axis) {
                    float value = compose_read_le_float(vertex + axis * 4u);
                    if (!isfinite(value)) return 0;
                    if (value < lo[axis]) lo[axis] = value;
                    if (value > hi[axis]) hi[axis] = value;
                }
                have_vertex = 1;
            }
            kept_vertices += batch->vertex_count;
        }
    }
    output = (unsigned char *)calloc(1u, record->size);
    if (output == NULL) return 0;
    memcpy(output, bytes + record->offset, PORT_ZW_MODEL_RECORD_DATA_OFFSET);
    cursor = (size_t)record->offset + PORT_ZW_MODEL_RECORD_DATA_OFFSET;
    end = (size_t)record->offset + record->size;
    write_at = PORT_ZW_MODEL_RECORD_DATA_OFFSET;
    while (cursor < end) {
        uint32_t tag, qwc, dma_id, words, p = 0u;
        size_t stream_size, out_stream_start, packet_start, out_stream_bytes;
        if (end - cursor < 16u) goto fail;
        tag = compose_read_le32(bytes + cursor);
        qwc = tag & 0xffffu;
        dma_id = tag >> 28;
        if ((size_t)qwc > (end - cursor - 16u) / 16u) goto fail;
        stream_size = 8u + (size_t)qwc * 16u;
        words = qwc * 4u + 2u;
        packet_start = write_at;
        if (packet_start > record->size - 16u) goto fail;
        memcpy(output + write_at, bytes + cursor, 16u);
        out_stream_start = write_at + 8u;
        out_stream_bytes = 0u;
        while (p + 22u <= words) {
            const unsigned char *stream = bytes + cursor + 8u;
            const unsigned char *batch_bytes = stream + (size_t)p * 4u;
            uint32_t nv, needed;
            int batch_index = -1;
            if (compose_read_le32(batch_bytes) != PORT_ZW_MODEL_VIF_BATCH) break;
            nv = compose_read_le32(batch_bytes + 13u * 4u) & 0x7fffu;
            needed = 22u + nv * 12u + 1u;
            if (needed > words - p) goto fail;
            for (i = 0; i < model->batch_count; ++i) {
                if (model->batches[i].record_index == record_index &&
                    model->batches[i].offset == cursor + 8u + (size_t)p * 4u) {
                    if (batch_index >= 0) goto fail;
                    batch_index = (int)i;
                }
            }
            if (batch_index < 0) goto fail;
            if (keep_mask[batch_index]) {
                size_t bytes_to_copy = (size_t)needed * 4u;
                if (out_stream_bytes > record->size - out_stream_start ||
                    bytes_to_copy > record->size - out_stream_start - out_stream_bytes) goto fail;
                memcpy(output + out_stream_start + out_stream_bytes, batch_bytes, bytes_to_copy);
                out_stream_bytes += bytes_to_copy;
            }
            ++batch_seen;
            p += needed;
        }
        {
            size_t tail_bytes = (size_t)(words - p) * 4u;
            const unsigned char *stream = bytes + cursor + 8u;
            /* If every mesh batch was removed, keep the two embedded VIF words
               in the DMA tag before appending the trailing VIF terminator. */
            if (out_stream_bytes == 0u) {
                if (out_stream_start > record->size || 8u > record->size - out_stream_start)
                    goto fail;
                memset(output + out_stream_start, 0, 8u);
                out_stream_bytes = 8u;
            }
            if (out_stream_bytes > record->size - out_stream_start ||
                tail_bytes > record->size - out_stream_start - out_stream_bytes) goto fail;
            if (tail_bytes != 0u)
                memcpy(output + out_stream_start + out_stream_bytes, stream + (size_t)p * 4u, tail_bytes);
            out_stream_bytes += tail_bytes;
        }
        if (out_stream_bytes < 8u) {
            /* DMA tags always carry their two embedded VIF words, even when all mesh batches are removed. */
            size_t pad = 8u - out_stream_bytes;
            memset(output + out_stream_start + out_stream_bytes, 0, pad);
            out_stream_bytes += pad;
        }
        while ((out_stream_bytes & 15u) != 8u) {
            if (out_stream_bytes >= record->size - out_stream_start) goto fail;
            output[out_stream_start + out_stream_bytes++] = 0u;
        }
        if ((out_stream_bytes - 8u) / 16u > 0xffffu) goto fail;
        compose_write_le32(output + packet_start,
                           (tag & 0xffff0000u) | (uint32_t)((out_stream_bytes - 8u) / 16u));
        write_at = out_stream_start + out_stream_bytes;
        cursor += 16u + stream_size - 8u;
        if (dma_id == 6u) {
            dma_end = 1;
            break;
        }
    }
    if (!dma_end) goto fail;
    tail_size = end - cursor;
    if (tail_size > record->size - write_at) goto fail;
    if (tail_size != 0u) memcpy(output + write_at, bytes + cursor, tail_size);
    write_at += tail_size;
    write_at = compose_align16_size(write_at);
    if (write_at > record->size || batch_seen == 0u || batch_seen != expected_batches ||
        kept_vertices > 0xffffu) goto fail;
    compose_write_le32(output, (uint32_t)write_at);
    compose_write_le16(output + 8u, (uint16_t)kept_vertices);
    if (have_vertex) {
        double radius2 = 0.0;
        uint32_t axis;
        for (axis = 0; axis < 3u; ++axis) {
            float center = (lo[axis] + hi[axis]) * 0.5f;
            float half = (hi[axis] - lo[axis]) * 0.5f;
            if (!isfinite(center) || !isfinite(half) || half < 0.0f) goto fail;
            compose_write_le_float(output + 0x40u + axis * 4u, center);
            compose_write_le_float(output + 0x50u + axis * 4u, half);
            radius2 += (double)half * (double)half;
        }
        if (!isfinite(radius2) || sqrt(radius2) > FLT_MAX) goto fail;
        compose_write_le_float(output + 0x4cu, 1.0f);
        compose_write_le_float(output + 0x5cu, (float)sqrt(radius2));
    } else {
        memset(output + 0x40u, 0, 0x20u);
    }
    *out_record = output;
    *out_record_size = write_at;
    return 1;
fail:
    free(output);
    return 0;
}

int PortZwCompose_BuildBatchOrigins(const PortZwModelInfo *output_model,
                                    const PortZwComposeRecordPlan *plan,
                                    int16_t *batch_origins, size_t capacity) {
    uint32_t i;
    if (output_model == NULL || plan == NULL ||
        output_model->record_count != plan->record_count ||
        output_model->record_count > PORT_ZW_MODEL_MAX_RECORDS ||
        plan->record_count == 0u || plan->record_count > PORT_ZW_MODEL_MAX_RECORDS ||
        output_model->batch_count > PORT_ZW_MODEL_MAX_BATCHES ||
        output_model->batch_count > capacity ||
        (output_model->batch_count != 0u && batch_origins == NULL)) return 0;
    for (i = 0; i < output_model->batch_count; ++i) {
        const PortZwModelBatch *batch = &output_model->batches[i];
        const PortZwComposeRecordPlanEntry *entry;
        if (batch->record_index >= plan->record_count) return 0;
        entry = &plan->entries[batch->record_index];
        if ((entry->flags & PORT_ZW_PLAN_HAS_MESH) == 0u ||
            entry->geometry_origin < 0 ||
            entry->geometry_origin >= (int)PORT_ZW_COMPOSE_ORIGIN_COUNT) return 0;
    }
    for (i = 0; i < output_model->batch_count; ++i) {
        batch_origins[i] = plan->entries[output_model->batches[i].record_index].geometry_origin;
    }
    return 1;
}

static int compose_find_plan_body_anchor(const PortZwComposeRecordPlan *plan,
                                         uint32_t entry_index, uint32_t *anchor_plan_index) {
    int16_t parent = plan->entries[entry_index].parent_plan_index;
    uint32_t guard = 0u;
    while (parent >= 0 && guard++ < plan->record_count) {
        const PortZwComposeRecordPlanEntry *entry = &plan->entries[parent];
        if (entry->header_origin == PORT_ZW_COMPOSE_BODY_ORIGIN && entry->node < 0x47u) {
            *anchor_plan_index = (uint32_t)parent;
            return 1;
        }
        parent = entry->parent_plan_index;
    }
    return 0;
}

static int compose_make_translation_fit(const PortZwModelInfo *body,
                                        const PortZwModelInfo *donor,
                                        const PortZwComposeRecordPlan *plan,
                                        uint32_t entry_index, int donor_record_index,
                                        PortZwBatchFit *fit) {
    uint32_t anchor_plan_index, q;
    int donor_anchor = donor_record_index;
    int body_anchor;
    if (!compose_find_plan_body_anchor(plan, entry_index, &anchor_plan_index)) return 0;
    if (donor->record_count > PORT_ZW_MODEL_MAX_RECORDS || donor_record_index < 0 ||
        (uint32_t)donor_record_index >= donor->record_count) return 0;
    while (donor->records[donor_anchor].parent >= 0) {
        int parent = donor->records[donor_anchor].parent;
        if ((uint32_t)parent >= donor->record_count) return 0;
        if (donor->records[parent].node < 0x47u) {
            donor_anchor = parent;
            break;
        }
        donor_anchor = parent;
    }
    if (donor->records[donor_anchor].node >= 0x47u) return 0;
    body_anchor = find_record_by_node(body, plan->entries[anchor_plan_index].node);
    if (body_anchor < 0) return 0;

    memset(fit, 0, sizeof(*fit));
    fit->length_scale_a = fit->length_scale_b = 1.0f;
    fit->thickness_scale = 1.0f;
    fit->axis_a[1] = fit->axis_b[1] = 1.0f;
    for (q = 0; q < 3u; ++q) {
        fit->delta_a[q] = body->records[body_anchor].pivot_a[q] -
                          donor->records[donor_anchor].pivot_a[q];
        fit->delta_b[q] = fit->delta_a[q];
    }
    return 1;
}

static int compose_translate_record_pivots(unsigned char *mesh_bytes, size_t mesh_size,
                                           const PortZwModelInfo *model, uint32_t record_index,
                                           const PortZwBatchFit *fit) {
    const PortZwModelRecord *record = &model->records[record_index];
    unsigned char *header;
    uint32_t q;
    if (record->offset > mesh_size || record->size > mesh_size - record->offset ||
        record->size < PORT_ZW_MODEL_RECORD_HEADER_SIZE) return 0;
    header = mesh_bytes + record->offset;
    for (q = 0; q < 3u; ++q) {
        float pivot_a = compose_read_le_float(header + 0x10u + q * 4u) + fit->delta_a[q];
        float pivot_b = compose_read_le_float(header + 0x20u + q * 4u) + fit->delta_b[q];
        if (!isfinite(pivot_a) || !isfinite(pivot_b)) return 0;
        compose_write_le_float(header + 0x10u + q * 4u, pivot_a);
        compose_write_le_float(header + 0x20u + q * 4u, pivot_b);
    }
    return 1;
}

static int compose_rebuild_record_bounds(unsigned char *mesh_bytes, size_t mesh_size,
                                         const PortZwModelInfo *model, uint32_t record_index) {
    const PortZwModelRecord *record = &model->records[record_index];
    float lo[3] = {FLT_MAX, FLT_MAX, FLT_MAX};
    float hi[3] = {-FLT_MAX, -FLT_MAX, -FLT_MAX};
    uint32_t i, q, found = 0u;
    unsigned char *header;

    if (record->offset > mesh_size || record->size > mesh_size - record->offset ||
        record->size < 0x60u) return 0;
    for (i = 0; i < model->batch_count; ++i) {
        const PortZwModelBatch *batch = &model->batches[i];
        uint64_t bytes;
        uint32_t v;
        if (batch->record_index != record_index) continue;
        bytes = (uint64_t)batch->vertex_count * PORT_ZW_MODEL_VERTEX_STRIDE;
        if (batch->vertex_offset > mesh_size || bytes > mesh_size - batch->vertex_offset) return 0;
        for (v = 0; v < batch->vertex_count; ++v) {
            const unsigned char *vertex = mesh_bytes + batch->vertex_offset +
                                          (size_t)v * PORT_ZW_MODEL_VERTEX_STRIDE;
            for (q = 0; q < 3u; ++q) {
                float value = compose_read_le_float(vertex + q * 4u);
                if (!isfinite(value)) return 0;
                if (value < lo[q]) lo[q] = value;
                if (value > hi[q]) hi[q] = value;
            }
            found++;
        }
    }
    if (found == 0u) return 0;

    header = mesh_bytes + record->offset;
    {
        float radius_sq = 0.0f;
        for (q = 0; q < 3u; ++q) {
            float center = lo[q] * 0.5f + hi[q] * 0.5f;
            float extent = hi[q] * 0.5f - lo[q] * 0.5f;
            if (!isfinite(center) || !isfinite(extent)) return 0;
            compose_write_le_float(header + 0x40u + q * 4u, center);
            compose_write_le_float(header + 0x50u + q * 4u, extent);
            radius_sq += extent * extent;
        }
        if (!isfinite(radius_sq) || radius_sq < 0.0f || !isfinite(sqrtf(radius_sq))) return 0;
        compose_write_le_float(header + 0x4cu, 1.0f);
        compose_write_le_float(header + 0x5cu, sqrtf(radius_sq));
    }
    return 1;
}

static int compose_lift_layer_batch(unsigned char *mesh_bytes, size_t mesh_size,
                                       const PortZwModelInfo *model, uint32_t batch_index) {
    const PortZwModelBatch *batch;
    uint32_t vertex_index;
    if (mesh_bytes == NULL || model == NULL || batch_index >= model->batch_count) return 0;
    batch = &model->batches[batch_index];
    if (batch->vertex_offset > mesh_size ||
        (size_t)batch->vertex_count >
            (mesh_size - batch->vertex_offset) / PORT_ZW_MODEL_VERTEX_STRIDE) return 0;
    for (vertex_index = 0; vertex_index < batch->vertex_count; ++vertex_index) {
        unsigned char *vertex = mesh_bytes + batch->vertex_offset +
            (size_t)vertex_index * PORT_ZW_MODEL_VERTEX_STRIDE;
        float normal[3], length_sq = 0.0f;
        uint32_t axis;
        for (axis = 0; axis < 3u; ++axis) {
            float position = compose_read_le_float(vertex + axis * 4u);
            normal[axis] = compose_read_le_float(vertex + 0x10u + axis * 4u);
            if (!isfinite(position) || !isfinite(normal[axis])) return 0;
            length_sq += normal[axis] * normal[axis];
        }
        if (length_sq > 1.0e-10f) {
            float inverse_length = 1.0f / sqrtf(length_sq);
            for (axis = 0; axis < 3u; ++axis) {
                float position = compose_read_le_float(vertex + axis * 4u) +
                    normal[axis] * inverse_length * PORT_ZW_COMPOSE_LAYER_PUFF;
                if (!isfinite(position)) return 0;
                compose_write_le_float(vertex + axis * 4u, position);
            }
        }
    }
    return 1;
}

int PortZwCompose_TransformPlannedMesh(
    void *mesh_data, size_t mesh_size, const PortZwModelInfo *output_model,
    const PortZwComposeModelSource sources[PORT_ZW_TEXTURE_MAX_ORIGINS],
    const PortZwComposeRecordPlan *plan) {
    unsigned char *bytes = (unsigned char *)mesh_data;
    unsigned char *copy;
    uint8_t transformed[PORT_ZW_MODEL_MAX_RECORDS] = {0};
    const PortZwModelInfo *body;
    PortZwSkeletonInfo skeleton;
    uint32_t i, j;

    if (bytes == NULL || output_model == NULL || sources == NULL || plan == NULL ||
        plan->record_count == 0u || plan->record_count > PORT_ZW_MODEL_MAX_RECORDS ||
        output_model->record_count != plan->record_count ||
        output_model->record_count > PORT_ZW_MODEL_MAX_RECORDS ||
        output_model->batch_count > PORT_ZW_MODEL_MAX_BATCHES ||
        mesh_size == 0u || mesh_size > UINT32_MAX) return 0;
    body = sources[PORT_ZW_COMPOSE_BODY_ORIGIN].model;
    if (body == NULL || body->record_count > PORT_ZW_MODEL_MAX_RECORDS ||
        !PortZwCompose_ExtractSkeleton(body, &skeleton)) return 0;
    for (i = 0; i < plan->record_count; ++i) {
        const PortZwComposeRecordPlanEntry *entry = &plan->entries[i];
        const PortZwModelRecord *record = &output_model->records[i];
        if (entry->node >= PORT_ZW_MODEL_NODE_COUNT || entry->parent_plan_index < -1 ||
            (entry->parent_plan_index >= 0 &&
             ((uint32_t)entry->parent_plan_index >= i ||
              plan->entries[entry->parent_plan_index].depth + 1u != entry->depth)) ||
            (entry->parent_plan_index < 0 && entry->depth != 0u) ||
            record->node != entry->node || record->offset > mesh_size ||
            record->size > mesh_size - record->offset) return 0;
    }
    copy = (unsigned char *)malloc(mesh_size);
    if (copy == NULL) return 0;
    memcpy(copy, bytes, mesh_size);

    for (i = 0; i < plan->record_count; ++i) {
        const PortZwComposeRecordPlanEntry *entry = &plan->entries[i];
        const PortZwModelInfo *donor;
        PortZwBatchFit fit;
        int donor_record, has_batch = 0;
        const PortZwSkeletonInfo *fit_skeleton = NULL;

        if ((entry->flags & PORT_ZW_PLAN_HAS_MESH) == 0u ||
            entry->geometry_origin == PORT_ZW_COMPOSE_BODY_ORIGIN) continue;
        if (entry->geometry_origin < 0 ||
            entry->geometry_origin >= (int)PORT_ZW_COMPOSE_ORIGIN_COUNT ||
            entry->geometry_record_index == UINT16_MAX) goto fail;
        donor = sources[entry->geometry_origin].model;
        if (donor == NULL || entry->geometry_record_index >= donor->record_count ||
            donor->records[entry->geometry_record_index].node != entry->source_node) goto fail;
        donor_record = (int)entry->geometry_record_index;

        if (entry->node < 0x47u && PortZwCompose_SlotForNode(entry->node) >= 0) {
            if (entry->header_origin != PORT_ZW_COMPOSE_BODY_ORIGIN ||
                entry->source_record_index >= body->record_count ||
                body->records[entry->source_record_index].node != entry->node ||
                !compose_prepare_batch_fit_record(body, donor, entry->source_node,
                                                          donor_record, entry->source_record_index,
                                                          NULL, &fit)) goto fail;
            fit_skeleton = &skeleton;
        } else {
            if (!compose_make_translation_fit(body, donor, plan, i, donor_record, &fit)) goto fail;
        }

        for (j = 0; j < output_model->batch_count; ++j) {
            const PortZwModelBatch *batch = &output_model->batches[j];
            const PortZwModelRecord *record = &output_model->records[i];
            uint64_t vertex_end = (uint64_t)batch->vertex_offset +
                                  (uint64_t)batch->vertex_count * PORT_ZW_MODEL_VERTEX_STRIDE;
            if (batch->record_index != i) continue;
            if ((uint64_t)batch->offset < (uint64_t)record->offset + PORT_ZW_MODEL_RECORD_DATA_OFFSET ||
                (uint64_t)batch->vertex_offset < (uint64_t)record->offset + PORT_ZW_MODEL_RECORD_DATA_OFFSET ||
                vertex_end > (uint64_t)record->offset + record->size) goto fail;
            has_batch = 1;
            if (!PortZwCompose_TransformBatchInPlace(copy, mesh_size, output_model,
                                                     j, &fit, fit_skeleton)) goto fail;
            if ((entry->flags & PORT_ZW_PLAN_LAYER) != 0u &&
                !compose_lift_layer_batch(copy, mesh_size, output_model, j)) goto fail;
        }
        if (!has_batch) goto fail;
        if ((entry->flags & (PORT_ZW_PLAN_CHAIN | PORT_ZW_PLAN_SPECIAL_OBJECT)) != 0u &&
            !compose_translate_record_pivots(copy, mesh_size, output_model, i, &fit)) goto fail;
        transformed[i] = 1u;
    }

    for (i = 0; i < plan->record_count; ++i) {
        if (transformed[i] &&
            !compose_rebuild_record_bounds(copy, mesh_size, output_model, i)) goto fail;
    }
    memcpy(bytes, copy, mesh_size);
    free(copy);
    return 1;

fail:
    free(copy);
    return 0;
}


int PortZwCompose_PackPlannedMeshTextures(
    void *mesh_data, size_t mesh_size, const PortZwModelInfo *output_model,
    const PortZwComposeRecordPlan *plan,
    const PortZwTextureSource *texture_sources, uint32_t source_count,
    PortZwTextureRemap *remap, void **out_texture_bytes, size_t *out_texture_size) {
    int16_t *batch_origins = NULL;
    int result;
    if (out_texture_bytes == NULL || out_texture_size == NULL) return 0;
    *out_texture_bytes = NULL;
    *out_texture_size = 0u;
    if (output_model == NULL || plan == NULL ||
        output_model->batch_count > PORT_ZW_MODEL_MAX_BATCHES) return 0;
    if (output_model->batch_count != 0u) {
        if ((size_t)output_model->batch_count > SIZE_MAX / sizeof(*batch_origins)) return 0;
        batch_origins = (int16_t *)malloc((size_t)output_model->batch_count * sizeof(*batch_origins));
        if (batch_origins == NULL) return 0;
    }
    if (!PortZwCompose_BuildBatchOrigins(output_model, plan, batch_origins,
                                         output_model->batch_count)) {
        free(batch_origins);
        return 0;
    }
    result = PortZwCompose_PackTextures(mesh_data, mesh_size, output_model,
                                        texture_sources, source_count, remap,
                                        batch_origins, out_texture_bytes, out_texture_size);
    free(batch_origins);
    return result;
}



static int compose_build_model_mesh_filtered(
    const PortZwComposeModelSource sources[PORT_ZW_TEXTURE_MAX_ORIGINS],
    const PortZwComposeRecordPlan *plan,
    const PortZwComposeOverlayFilter *filters, size_t filter_count,
    PortZwModelInfo *out_model, void **out_mesh_bytes, size_t *out_mesh_size) {
    void *mesh_bytes = NULL;
    size_t mesh_size = 0u;
    if (out_mesh_bytes == NULL || out_mesh_size == NULL || out_model == NULL) return 0;
    *out_mesh_bytes = NULL;
    *out_mesh_size = 0u;
    memset(out_model, 0, sizeof(*out_model));
    if (filters != NULL) {
        if (!PortZwCompose_BuildMeshStreamFiltered(sources, plan, filters, filter_count,
                                                    &mesh_bytes, &mesh_size)) return 0;
    } else if (!PortZwCompose_BuildMeshStream(sources, plan, &mesh_bytes, &mesh_size)) {
        return 0;
    }
    if (!PortZwModel_InspectMesh(mesh_bytes, mesh_size, out_model) ||
        out_model->record_count != plan->record_count ||
        !PortZwCompose_TransformPlannedMesh(mesh_bytes, mesh_size, out_model, sources, plan) ||
        !PortZwModel_InspectMesh(mesh_bytes, mesh_size, out_model) ||
        out_model->record_count != plan->record_count) {
        free(mesh_bytes);
        memset(out_model, 0, sizeof(*out_model));
        return 0;
    }
    *out_mesh_bytes = mesh_bytes;
    *out_mesh_size = mesh_size;
    return 1;
}

int PortZwCompose_BuildModelMeshFiltered(
    const PortZwComposeModelSource sources[PORT_ZW_TEXTURE_MAX_ORIGINS],
    const PortZwComposeRecordPlan *plan,
    const PortZwComposeOverlayFilter *filters, size_t filter_count,
    PortZwModelInfo *out_model, void **out_mesh_bytes, size_t *out_mesh_size) {
    if (filters == NULL) {
        if (out_mesh_bytes != NULL) *out_mesh_bytes = NULL;
        if (out_mesh_size != NULL) *out_mesh_size = 0u;
        if (out_model != NULL) memset(out_model, 0, sizeof(*out_model));
        return 0;
    }
    return compose_build_model_mesh_filtered(sources, plan, filters, filter_count,
                                              out_model, out_mesh_bytes, out_mesh_size);
}

int PortZwCompose_BuildModelMesh(
    const PortZwComposeModelSource sources[PORT_ZW_TEXTURE_MAX_ORIGINS],
    const PortZwComposeRecordPlan *plan, PortZwModelInfo *out_model,
    void **out_mesh_bytes, size_t *out_mesh_size) {
    return compose_build_model_mesh_filtered(sources, plan, NULL, 0u,
                                              out_model, out_mesh_bytes, out_mesh_size);
}




int PortZwCompose_BuildNativeModel(
    const void *body_pak, size_t body_pak_size,
    const PortZwComposeModelSource model_sources[PORT_ZW_TEXTURE_MAX_ORIGINS],
    const PortZwTextureSource texture_sources[PORT_ZW_TEXTURE_MAX_ORIGINS],
    const PortZwChainSource chain_sources[PORT_ZW_TEXTURE_MAX_ORIGINS],
    uint32_t source_count, uint32_t body_origin,
    const PortZwComposeRecordPlan *plan,
    PortZwTextureRemap *texture_remap,
    void **out_pak_bytes, size_t *out_pak_size) {
    PortZwComposeOverlayFilter *filters = NULL;
    PortZwModelInfo *output_model = NULL;
    PortZwChainBinding *bindings = NULL;
    PortZwChainSource resolved_chains[PORT_ZW_TEXTURE_MAX_ORIGINS];
    PortZwPakInfo body_info;
    PortPakEntryInfo body_mesh_entry, body_chain_entry;
    PortZwTextureRemap remap_copy;
    void *mesh_bytes = NULL, *texture_bytes = NULL, *chain_bytes = NULL, *pak_bytes = NULL;
    size_t mesh_size = 0u, texture_size = 0u, chain_size = 0u, pak_size = 0u;
    size_t binding_count = 0u;
    int ok = 0;

    if (out_pak_bytes == NULL || out_pak_size == NULL) return 0;
    *out_pak_bytes = NULL;
    *out_pak_size = 0u;
    if (body_pak == NULL || model_sources == NULL || texture_sources == NULL ||
        chain_sources == NULL || texture_remap == NULL || plan == NULL ||
        source_count <= PORT_ZW_COMPOSE_BODY_ORIGIN ||
        source_count > PORT_ZW_TEXTURE_MAX_ORIGINS ||
        body_origin != PORT_ZW_COMPOSE_BODY_ORIGIN || body_origin >= source_count ||
        plan->record_count == 0u ||
        plan->record_count > PORT_ZW_MODEL_MAX_RECORDS ||
        !PortZwPak_InspectModel(body_pak, body_pak_size, &body_info) ||
        !PortPak_GetEntry(body_pak, body_pak_size, &body_info.pak,
                          PORT_ZW_MODEL_MESH_PART, &body_mesh_entry) ||
        model_sources[body_origin].bytes == NULL ||
        model_sources[body_origin].model == NULL ||
        body_mesh_entry.size != model_sources[body_origin].size ||
        body_mesh_entry.offset > body_pak_size ||
        body_mesh_entry.size > body_pak_size - body_mesh_entry.offset ||
        memcmp((const unsigned char *)body_pak + body_mesh_entry.offset,
               model_sources[body_origin].bytes, body_mesh_entry.size) != 0 ||
        !PortPak_GetEntry(body_pak, body_pak_size, &body_info.pak,
                          PORT_ZW_MODEL_CHAIN_PART, &body_chain_entry) ||
        body_chain_entry.size < PORT_ZW_CHAIN_PARAM_SIZE ||
        body_chain_entry.offset > body_pak_size ||
        body_chain_entry.size > body_pak_size - body_chain_entry.offset)
        return 0;

    memcpy(resolved_chains, chain_sources, sizeof(resolved_chains));
    /* The body chain source is authoritative from the actual base PAK being rebuilt. */
    resolved_chains[body_origin].bytes =
        (const unsigned char *)body_pak + body_chain_entry.offset;
    resolved_chains[body_origin].size = body_chain_entry.size;

    filters = (PortZwComposeOverlayFilter *)calloc(plan->record_count, sizeof(*filters));
    output_model = (PortZwModelInfo *)malloc(sizeof(*output_model));
    bindings = (PortZwChainBinding *)malloc(PORT_ZW_MODEL_NODE_COUNT * sizeof(*bindings));
    if (filters == NULL || output_model == NULL || bindings == NULL) goto cleanup;

    if (!PortZwCompose_BuildOverlayFilters(plan, filters, plan->record_count) ||
        !PortZwCompose_BuildModelMeshFiltered(model_sources, plan, filters,
                                               plan->record_count, output_model,
                                               &mesh_bytes, &mesh_size))
        goto cleanup;

    remap_copy = *texture_remap;
    if (!PortZwCompose_PackPlannedMeshTextures(mesh_bytes, mesh_size, output_model,
                                                plan, texture_sources, source_count,
                                                &remap_copy, &texture_bytes, &texture_size))
        goto cleanup;

    if (!PortZwCompose_BuildChainBindings(plan, bindings, PORT_ZW_MODEL_NODE_COUNT,
                                           &binding_count) ||
        !PortZwChain_BuildComposed(resolved_chains[body_origin].bytes,
                                   resolved_chains[body_origin].size,
                                   resolved_chains, source_count, body_origin,
                                   bindings, binding_count, &chain_bytes, &chain_size))
        goto cleanup;

    if (!PortZwPak_BuildComposedModelWithChains(body_pak, body_pak_size,
                                                 mesh_bytes, mesh_size,
                                                 texture_bytes, texture_size,
                                                 chain_bytes, chain_size,
                                                 &pak_bytes, &pak_size))
        goto cleanup;

    *texture_remap = remap_copy;
    *out_pak_bytes = pak_bytes;
    *out_pak_size = pak_size;
    pak_bytes = NULL;
    ok = 1;

cleanup:
    free(filters);
    free(output_model);
    free(bindings);
    free(mesh_bytes);
    free(texture_bytes);
    free(chain_bytes);
    free(pak_bytes);
    return ok;
}
