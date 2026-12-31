#ifndef PORT_ZW_COMPOSE_H
#define PORT_ZW_COMPOSE_H

#include <stdint.h>
#include "plat_zw_pak.h"

typedef struct PortZwSkeletonSegment {
    float start[3];
    float end[3];
} PortZwSkeletonSegment;

typedef struct PortZwPartFit {
    float length_scale;
    float thickness_scale;
    float donor_axis[3];
    float donor_origin[3];
} PortZwPartFit;

typedef struct PortZwSkeletonInfo {
    uint32_t segment_count;
    PortZwSkeletonSegment segments[11];
} PortZwSkeletonInfo;

typedef enum PortZwPartSlot {
    PORT_ZW_SLOT_HAIR = 0,
    PORT_ZW_SLOT_HEAD,
    PORT_ZW_SLOT_FACE,
    PORT_ZW_SLOT_CHEST,
    PORT_ZW_SLOT_WAIST,
    PORT_ZW_SLOT_UPPER_ARMS,
    PORT_ZW_SLOT_FOREARMS,
    PORT_ZW_SLOT_HANDS,
    PORT_ZW_SLOT_HIPS,
    PORT_ZW_SLOT_SHINS,
    PORT_ZW_SLOT_FEET,
    PORT_ZW_SLOT_EXTRAS,
    PORT_ZW_SLOT_COUNT
} PortZwPartSlot;

/* Maps the native skeleton node IDs to the creator's twelve selectable part slots. */
int PortZwCompose_SlotForNode(uint16_t node);
int PortZwCompose_IsHeadNode(uint16_t node);
/* Extracts the 11 body-fitting bone segments used by the original Z Warriors composer. */
int PortZwCompose_ExtractSkeleton(const PortZwModelInfo *model, PortZwSkeletonInfo *out);
/* Computes the donor bone axis/origin and length/thickness fit used by the original part composer. */
int PortZwCompose_GetBoneLine(const PortZwModelInfo *model, uint16_t node,
                              float origin[3], float direction[3]);
int PortZwCompose_FitPart(const PortZwModelInfo *body, const PortZwModelInfo *donor,
                          uint16_t node, PortZwPartFit *out);

/* Classifies a chain record by its topmost chain root and its body-skeleton anchor.
   Returns -1 for an invalid record index or a non-chain record. */
int PortZwCompose_ChainSlotForRecord(const PortZwModelInfo *model, uint32_t record_index);
int PortZwCompose_ChainPartForRecord(const PortZwModelInfo *model, uint32_t record_index);

#endif
