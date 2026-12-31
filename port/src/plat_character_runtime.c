/*
 * Per-side custom fighter identity bridge.
 *
 * This module keeps package identity separate from stock gameplay IDs and owns validated
 * per-side bindings. The battle-loader adapter stages validated native package resources
 * into the engine-owned BtlRes buffers; it does not change File_Request or stock ID tables.
 */
#include <string.h>
#include <stdint.h>
#include <stdlib.h>
#include "plat_character_runtime.h"
#include "plat_zw_pak.h"

static uint32_t sRuntimeId[PORT_CHARACTER_RUNTIME_SIDE_COUNT];

static int valid_side(int side) {
    return side >= 0 && side < PORT_CHARACTER_RUNTIME_SIDE_COUNT;
}

int PortCharacterRuntime_Bind(int side, uint32_t runtime_id) {
    int base;
    if (!valid_side(side) ||
        !PortCharacters_IsCustomRuntimeId(runtime_id) ||
        !PortCharacters_GetBaseCharacterId(runtime_id, &base)) {
        return 0;
    }
    sRuntimeId[side] = runtime_id;
    return 1;
}

int PortCharacterRuntime_BindIndex(int side, int package_index) {
    const PortCharacterInfo *info;
    if (!valid_side(side) || package_index < 0 || package_index >= PortCharacters_Count()) return 0;
    info = PortCharacters_Get(package_index);
    return info != NULL && PortCharacterRuntime_Bind(side, info->runtime_id);
}

const PortCharacterInfo *PortCharacterRuntime_GetInfo(int side) {
    if (!valid_side(side) || sRuntimeId[side] == 0) return NULL;
    return PortCharacters_Find(sRuntimeId[side]);
}

void PortCharacterRuntime_Clear(int side) {
    if (!valid_side(side)) return;
    sRuntimeId[side] = 0;
}

int PortCharacterRuntime_Get(int side, uint32_t *runtime_id, int *base_character_id) {
    int base;
    uint32_t id;
    if (!valid_side(side) || runtime_id == NULL || base_character_id == NULL) return 0;
    id = sRuntimeId[side];
    if (id == 0 || !PortCharacters_GetBaseCharacterId(id, &base)) return 0;
    *runtime_id = id;
    *base_character_id = base;
    return 1;
}

int PortCharacterRuntime_IsBound(int side) {
    uint32_t id;
    int base;
    return PortCharacterRuntime_Get(side, &id, &base);
}

int PortCharacterRuntime_Load(int side, PortCharacterResource role,
                              PortCharacterResourceData *out) {
    uint32_t id;
    int base;
    if (out == NULL) return 0;
    memset(out, 0, sizeof(*out));
    if (!PortCharacterRuntime_Get(side, &id, &base)) return 0;
    return PortCharacterLoader_Load(id, role, out);
}

int PortCharacterRuntime_LoadAsset(int side, const char *relative_path,
                                   PortCharacterAssetData *out) {
    uint32_t id;
    int base;
    if (out == NULL) return 0;
    memset(out, 0, sizeof(*out));
    if (relative_path == NULL || relative_path[0] == '\0' ||
        !PortCharacterRuntime_Get(side, &id, &base)) {
        return 0;
    }
    return PortCharacterLoader_LoadAsset(id, relative_path, out);
}


static int runtime_ranges_overlap(const void *a, size_t a_size,
                                  const void *b, size_t b_size) {
    uintptr_t ap = (uintptr_t)a, bp = (uintptr_t)b;
    if (a_size == 0u || b_size == 0u) return 0;
    if (ap > UINTPTR_MAX - a_size || bp > UINTPTR_MAX - b_size) return 1;
    return ap < bp + b_size && bp < ap + a_size;
}

int PortCharacterRuntime_StageBattleResources(int side,
                                               PortCharacterRuntimeBattleBuffers *buffers,
                                               void *scratch, size_t scratch_size) {
    PortCharacterResourceData model, animation, effects;
    PortZwModelInfo *model_info = NULL;
    PortZwTextureInfo *texture_info = NULL;
    PortZwChainInfo *chain_info = NULL;
    PortZwAnimPakInfo animation_info;
    PortPakInfo effects_info;
    int ok = 0;

    memset(&model, 0, sizeof(model));
    memset(&animation, 0, sizeof(animation));
    memset(&effects, 0, sizeof(effects));

    if (buffers == NULL || scratch == NULL ||
        scratch_size < PORT_ZW_ANIM_RAW_MAX_SIZE ||
        buffers->model == NULL || buffers->animation == NULL || buffers->effects == NULL ||
        buffers->model_capacity == 0u || buffers->animation_capacity == 0u ||
        buffers->effects_capacity == 0u ||
        runtime_ranges_overlap(buffers->model, buffers->model_capacity,
                               buffers->animation, buffers->animation_capacity) ||
        runtime_ranges_overlap(buffers->model, buffers->model_capacity,
                               buffers->effects, buffers->effects_capacity) ||
        runtime_ranges_overlap(buffers->animation, buffers->animation_capacity,
                               buffers->effects, buffers->effects_capacity) ||
        runtime_ranges_overlap(scratch, scratch_size, buffers->model, buffers->model_capacity) ||
        runtime_ranges_overlap(scratch, scratch_size, buffers->animation, buffers->animation_capacity) ||
        runtime_ranges_overlap(scratch, scratch_size, buffers->effects, buffers->effects_capacity)) {
        return 0;
    }

    model_info = (PortZwModelInfo *)malloc(sizeof(*model_info));
    texture_info = (PortZwTextureInfo *)malloc(sizeof(*texture_info));
    chain_info = (PortZwChainInfo *)malloc(sizeof(*chain_info));
    if (model_info == NULL || texture_info == NULL || chain_info == NULL) goto cleanup;

    if (!PortCharacterRuntime_Load(side, PORT_CHAR_RESOURCE_MODEL, &model) ||
        !PortCharacterRuntime_Load(side, PORT_CHAR_RESOURCE_ANIMATION_A, &animation) ||
        !PortCharacterRuntime_Load(side, PORT_CHAR_RESOURCE_ANIMATION_B, &effects)) {
        goto cleanup;
    }

    if (model.transfer_size > buffers->model_capacity ||
        animation.transfer_size > buffers->animation_capacity ||
        effects.transfer_size > buffers->effects_capacity ||
        !PortZwPak_ValidateNativeModel(model.bytes, model.size,
                                       model_info, texture_info, chain_info) ||
        !PortZwPak_ValidateAnimationPayloads(animation.bytes, animation.size,
                                             scratch, scratch_size, &animation_info) ||
        !PortZwPak_InspectEffectsFile(effects.bytes, effects.size, &effects_info)) {
        goto cleanup;
    }

    /* All three inputs are valid and all destinations fit; only now publish any bytes. */
    memcpy(buffers->model, model.bytes, model.transfer_size);
    memcpy(buffers->animation, animation.bytes, animation.transfer_size);
    memcpy(buffers->effects, effects.bytes, effects.transfer_size);
    buffers->model_size = model.size;
    buffers->animation_size = animation.size;
    buffers->effects_size = effects.size;
    ok = 1;

cleanup:
    PortCharacterLoader_Release(&model);
    PortCharacterLoader_Release(&animation);
    PortCharacterLoader_Release(&effects);
    free(model_info);
    free(texture_info);
    free(chain_info);
    return ok;
}
