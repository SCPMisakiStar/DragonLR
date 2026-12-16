#ifndef PORT_PLAT_CHARACTER_RUNTIME_H
#define PORT_PLAT_CHARACTER_RUNTIME_H

#include <stdint.h>
#include "plat_character_loader.h"

/* Two independent fighter bindings, one for each battle side. */
#define PORT_CHARACTER_RUNTIME_SIDE_COUNT 2

/* Bind an installed package to a battle side. The stock base ID is returned separately. */
int PortCharacterRuntime_Bind(int side, uint32_t runtime_id);
/* Bind by the deterministic registry index shown by PortCharacters_Get(). */
int PortCharacterRuntime_BindIndex(int side, int package_index);
/* Get the metadata for the package currently bound to a side. The pointer is registry-owned. */
const PortCharacterInfo *PortCharacterRuntime_GetInfo(int side);
void PortCharacterRuntime_Clear(int side);
int PortCharacterRuntime_Get(int side, uint32_t *runtime_id, int *base_character_id);
int PortCharacterRuntime_IsBound(int side);

/* Loads one legacy role for the package bound to this side. Caller owns the result. */
int PortCharacterRuntime_Load(int side, PortCharacterResource role,
                              PortCharacterResourceData *out);
/* Loads any manifest-allow-listed package asset for the package bound to this side.
   This does not alter the stock resource IDs or the six legacy role mappings.
   Caller owns the result and releases it with PortCharacterLoader_ReleaseAsset(). */
int PortCharacterRuntime_LoadAsset(int side, const char *relative_path,
                                   PortCharacterAssetData *out);

#endif
