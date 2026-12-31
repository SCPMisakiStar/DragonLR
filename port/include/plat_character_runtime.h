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

/* Destination buffers for the three native resources consumed by BtlResSlot.file[0..2].
   Capacities must match or exceed the engine's allocated buffers; sizes are set only on success. */
typedef struct PortCharacterRuntimeBattleBuffers {
    void *model;
    size_t model_capacity;
    size_t model_size;
    void *animation;
    size_t animation_capacity;
    size_t animation_size;
    void *effects;
    size_t effects_capacity;
    size_t effects_size;
} PortCharacterRuntimeBattleBuffers;

/* Loads and validates the bound package's native model, animation companion PAK and effects PAK,
   then copies them transactionally into caller-provided battle buffers. The scratch buffer must
   be at least PORT_ZW_ANIM_RAW_MAX_SIZE bytes. This is a staging adapter; the battle loader must
   call it after stock File_UpdateRequests and before BtlObj_Rebind. */
int PortCharacterRuntime_StageBattleResources(int side,
                                               PortCharacterRuntimeBattleBuffers *buffers,
                                               void *scratch, size_t scratch_size);

#endif
