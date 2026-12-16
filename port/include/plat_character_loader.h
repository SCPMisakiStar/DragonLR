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

/* Generic package asset staging for future resource kinds (effects, transforms,
   techniques, and extensions). The path must be declared in assets[]; no new
   manifest role or schema version is required. */
#define PORT_CHARACTER_ASSET_PATH_MAX 512u
typedef struct PortCharacterAssetData {
    uint32_t runtime_id;
    char relative_path[PORT_CHARACTER_ASSET_PATH_MAX];
    void *bytes;
    size_t size;
    size_t transfer_size;
} PortCharacterAssetData;

int PortCharacterLoader_Load(uint32_t runtime_id, PortCharacterResource role,
                             PortCharacterResourceData *out);
int PortCharacterLoader_LoadPortrait(uint32_t runtime_id, PortCharacterResourceData *out);
int PortCharacterLoader_LoadModel(uint32_t runtime_id, PortCharacterResourceData *out);
int PortCharacterLoader_LoadAnimationA(uint32_t runtime_id, PortCharacterResourceData *out);
int PortCharacterLoader_LoadAnimationB(uint32_t runtime_id, PortCharacterResourceData *out);
int PortCharacterLoader_LoadVoice(uint32_t runtime_id, PortCharacterResourceData *out);
int PortCharacterLoader_LoadSideData(uint32_t runtime_id, PortCharacterResourceData *out);

/* Loads any allow-listed package asset, independent of the six legacy typed roles.
   Assets are sector-rounded and limited to the registry's 128 MiB per-file ceiling. */
int PortCharacterLoader_LoadAsset(uint32_t runtime_id, const char *relative_path,
                                  PortCharacterAssetData *out);
void PortCharacterLoader_ReleaseAsset(PortCharacterAssetData *asset);

/* Loads and decodes a package portrait into the caller's 0x20800-byte SpriteRes buffer. */
int PortCharacterLoader_DecodePortrait(uint32_t runtime_id, void *decoded,
                                       size_t decoded_capacity, size_t *decoded_size);
void PortCharacterLoader_Release(PortCharacterResourceData *resource);

#endif
