/*
 * Per-side custom fighter identity bridge.
 *
 * This module deliberately does not alter BattleSide, stock character IDs, BtlRes slots,
 * or the game's File_Request path. It provides a validated binding that battle integration
 * can consume once the resource-format adapter is ready.
 */
#include <string.h>
#include "plat_character_runtime.h"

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
