#ifndef PORT_PLAT_CHARACTER_LOADER_H
#define PORT_PLAT_CHARACTER_LOADER_H

#include <stddef.h>
#include <stdint.h>
#include "plat_characters.h"

/*
 * Isolated custom-character resource staging. Stock File_Request, BtlRes,
 * animation, and sound-bank paths are intentionally left untouched.
 */
typedef struct PortCharacterResourceData {
    uint32_t runtime_id;
    PortCharacterResource role;
    void *bytes;
    size_t size;
    size_t transfer_size;
} PortCharacterResourceData;

int PortCharacterLoader_Load(uint32_t runtime_id, PortCharacterResource role,
                             PortCharacterResourceData *out);
int PortCharacterLoader_LoadPortrait(uint32_t runtime_id, PortCharacterResourceData *out);
int PortCharacterLoader_LoadModel(uint32_t runtime_id, PortCharacterResourceData *out);
int PortCharacterLoader_LoadAnimationA(uint32_t runtime_id, PortCharacterResourceData *out);
int PortCharacterLoader_LoadAnimationB(uint32_t runtime_id, PortCharacterResourceData *out);
int PortCharacterLoader_LoadVoice(uint32_t runtime_id, PortCharacterResourceData *out);
int PortCharacterLoader_LoadSideData(uint32_t runtime_id, PortCharacterResourceData *out);

/* Loads and decodes a package portrait into the caller's 0x20800-byte SpriteRes buffer. */
int PortCharacterLoader_DecodePortrait(uint32_t runtime_id, void *decoded,
                                       size_t decoded_capacity, size_t *decoded_size);
void PortCharacterLoader_Release(PortCharacterResourceData *resource);

#endif
