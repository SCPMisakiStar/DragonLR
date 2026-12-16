/*
 * Custom character package resource staging.
 * The original game's native loaders remain unchanged.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "plat_character_loader.h"
#include "plat_character_decode.h"

#define PORT_CHARACTER_LOADER_SECTOR 2048u
#define PORT_CHARACTER_LOADER_PATH_MAX 1024u
#define PORT_CHARACTER_LOADER_ASSET_MAX (128u * 1024u * 1024u)

int PortCharacterLoader_Load(uint32_t runtime_id, PortCharacterResource role,
                             PortCharacterResourceData *out) {
    char path[PORT_CHARACTER_LOADER_PATH_MAX];
    FILE *fp = NULL;
    struct stat st;
    unsigned capacity;
    size_t file_size, transfer_size;
    void *buffer = NULL;

    if (out == NULL) return 0;
    memset(out, 0, sizeof(*out));

    capacity = PortCharacters_ResourceCapacity(role);
    if (runtime_id == 0 || capacity == 0 ||
        !PortCharacters_ResolveResource(runtime_id, role, path, sizeof(path))) {
        return 0;
    }

    fp = fopen(path, "rb");
    if (fp == NULL) return 0;

    if (fstat(fileno(fp), &st) != 0 || !S_ISREG(st.st_mode) || st.st_size <= 0 ||
        (unsigned long)st.st_size > (unsigned long)capacity) {
        fclose(fp);
        return 0;
    }

    file_size = (size_t)st.st_size;
    if (file_size > (size_t)-1 - (PORT_CHARACTER_LOADER_SECTOR - 1u)) {
        fclose(fp);
        return 0;
    }
    transfer_size = ((file_size + PORT_CHARACTER_LOADER_SECTOR - 1u) /
                     PORT_CHARACTER_LOADER_SECTOR) * PORT_CHARACTER_LOADER_SECTOR;
    if (transfer_size == 0 || transfer_size > capacity) {
        fclose(fp);
        return 0;
    }

    /* The file read overwrites the payload completely. Allocate without clearing it,
       then zero only the sector-alignment tail required by the native resource contract. */
    buffer = malloc(transfer_size);
    if (buffer == NULL) {
        fclose(fp);
        return 0;
    }

    if (fread(buffer, 1, file_size, fp) != file_size || ferror(fp)) {
        free(buffer);
        fclose(fp);
        return 0;
    }
    if (fclose(fp) != 0) {
        free(buffer);
        return 0;
    }
    if (transfer_size > file_size) {
        memset((unsigned char *)buffer + file_size, 0, transfer_size - file_size);
    }

    out->runtime_id = runtime_id;
    out->role = role;
    out->bytes = buffer;
    out->size = file_size;
    out->transfer_size = transfer_size;
    return 1;
}

/* Generic asset staging deliberately uses the package allow-list instead of extending
   the legacy role enum. This lets packages add new resource kinds without changing
   character.json schema 2 or the fixed capacities of stock game resources. */
int PortCharacterLoader_LoadAsset(uint32_t runtime_id, const char *relative_path,
                                  PortCharacterAssetData *out) {
    char path[PORT_CHARACTER_LOADER_PATH_MAX];
    FILE *fp;
    struct stat st;
    size_t file_size, transfer_size;
    void *buffer;

    if (out == NULL) return 0;
    memset(out, 0, sizeof(*out));
    if (runtime_id == 0 || relative_path == NULL || relative_path[0] == '\0' ||
        strlen(relative_path) >= sizeof(out->relative_path) ||
        !PortCharacters_ResolveAsset(runtime_id, relative_path, path, sizeof(path))) {
        return 0;
    }

    fp = fopen(path, "rb");
    if (fp == NULL) return 0;
    if (fstat(fileno(fp), &st) != 0 || !S_ISREG(st.st_mode) || st.st_size <= 0 ||
        (uint64_t)st.st_size > (uint64_t)PORT_CHARACTER_LOADER_ASSET_MAX) {
        fclose(fp);
        return 0;
    }

    file_size = (size_t)st.st_size;
    if (file_size > (size_t)-1 - (PORT_CHARACTER_LOADER_SECTOR - 1u)) {
        fclose(fp);
        return 0;
    }
    transfer_size = ((file_size + PORT_CHARACTER_LOADER_SECTOR - 1u) /
                     PORT_CHARACTER_LOADER_SECTOR) * PORT_CHARACTER_LOADER_SECTOR;
    if (transfer_size == 0 || transfer_size > (size_t)PORT_CHARACTER_LOADER_ASSET_MAX) {
        fclose(fp);
        return 0;
    }

    buffer = malloc(transfer_size);
    if (buffer == NULL) {
        fclose(fp);
        return 0;
    }
    if (fread(buffer, 1, file_size, fp) != file_size || ferror(fp)) {
        free(buffer);
        fclose(fp);
        return 0;
    }
    if (fclose(fp) != 0) {
        free(buffer);
        return 0;
    }
    if (transfer_size > file_size) {
        memset((unsigned char *)buffer + file_size, 0, transfer_size - file_size);
    }

    out->runtime_id = runtime_id;
    memcpy(out->relative_path, relative_path, strlen(relative_path) + 1u);
    out->bytes = buffer;
    out->size = file_size;
    out->transfer_size = transfer_size;
    return 1;
}

void PortCharacterLoader_ReleaseAsset(PortCharacterAssetData *asset) {
    if (asset == NULL) return;
    free(asset->bytes);
    memset(asset, 0, sizeof(*asset));
}

int PortCharacterLoader_LoadPortrait(uint32_t id, PortCharacterResourceData *out) {
    return PortCharacterLoader_Load(id, PORT_CHAR_RESOURCE_PORTRAIT, out);
}

int PortCharacterLoader_LoadModel(uint32_t id, PortCharacterResourceData *out) {
    return PortCharacterLoader_Load(id, PORT_CHAR_RESOURCE_MODEL, out);
}

int PortCharacterLoader_LoadAnimationA(uint32_t id, PortCharacterResourceData *out) {
    return PortCharacterLoader_Load(id, PORT_CHAR_RESOURCE_ANIMATION_A, out);
}

int PortCharacterLoader_LoadAnimationB(uint32_t id, PortCharacterResourceData *out) {
    return PortCharacterLoader_Load(id, PORT_CHAR_RESOURCE_ANIMATION_B, out);
}

int PortCharacterLoader_LoadVoice(uint32_t id, PortCharacterResourceData *out) {
    return PortCharacterLoader_Load(id, PORT_CHAR_RESOURCE_VOICE, out);
}

int PortCharacterLoader_LoadSideData(uint32_t id, PortCharacterResourceData *out) {
    return PortCharacterLoader_Load(id, PORT_CHAR_RESOURCE_SIDE_DATA, out);
}

int PortCharacterLoader_DecodePortrait(uint32_t runtime_id, void *decoded,
                                       size_t decoded_capacity, size_t *decoded_size) {
    PortCharacterResourceData packed;
    int ok;

    if (decoded_size != NULL) *decoded_size = 0;
    memset(&packed, 0, sizeof(packed));
    if (decoded == NULL || decoded_capacity == 0 ||
        !PortCharacterLoader_LoadPortrait(runtime_id, &packed)) {
        return 0;
    }

    ok = PortCharacterDecoder_DecodePortrait(packed.bytes, packed.size, decoded,
                                             decoded_capacity, decoded_size);
    PortCharacterLoader_Release(&packed);
    return ok;
}

void PortCharacterLoader_Release(PortCharacterResourceData *resource) {
    if (resource == NULL) return;
    free(resource->bytes);
    memset(resource, 0, sizeof(*resource));
}
