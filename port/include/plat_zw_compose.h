#ifndef PORT_ZW_COMPOSE_H
#define PORT_ZW_COMPOSE_H

#include <stdint.h>
#include "plat_zw_pak.h"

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

/* Classifies a chain record by its topmost chain root and its body-skeleton anchor.
   Returns -1 for an invalid record index or a non-chain record. */
int PortZwCompose_ChainSlotForRecord(const PortZwModelInfo *model, uint32_t record_index);
int PortZwCompose_ChainPartForRecord(const PortZwModelInfo *model, uint32_t record_index);

#endif
