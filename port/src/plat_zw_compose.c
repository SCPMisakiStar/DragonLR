#include "plat_zw_compose.h"

#include <string.h>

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
