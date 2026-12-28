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

/* POSIX implementation of the package storage contract. */
static void *posix_open(void *context, const char *path) {
    (void)context;
    return fopen(path, "rb");
}

static int posix_get_info(void *context, void *handle, uint64_t *size_bytes,
                          int *is_regular_file) {
    struct stat st;
    FILE *fp = (FILE *)handle;
    (void)context;
    if (fp == NULL || size_bytes == NULL || is_regular_file == NULL ||
        fstat(fileno(fp), &st) != 0) return 0;
    *size_bytes = st.st_size > 0 ? (uint64_t)st.st_size : 0;
    *is_regular_file = S_ISREG(st.st_mode) ? 1 : 0;
    return 1;
}

static size_t posix_read(void *context, void *handle, void *buffer, size_t bytes) {
    (void)context;
    return fread(buffer, 1, bytes, (FILE *)handle);
}

static int posix_close(void *context, void *handle) {
    (void)context;
    return fclose((FILE *)handle) == 0;
}

static const PortCharacterStorage sPosixStorage = {
    NULL, posix_open, posix_get_info, posix_read, posix_close
};

static int storage_is_valid(const PortCharacterStorage *storage) {
    return storage != NULL && storage->open != NULL &&
           storage->get_info != NULL && storage->read != NULL &&
           storage->close != NULL;
}

/* Reads one already-resolved package path through the selected provider.
   Validation of the package manifest/path remains owned by PortCharacters. */
static int stage_file(const PortCharacterStorage *storage, const char *path,
                      uint64_t maximum_size, void **bytes_out,
                      size_t *size_out, size_t *transfer_size_out) {
    void *handle;
    void *buffer = NULL;
    uint64_t reported_size = 0;
    size_t file_size, transfer_size;
    int regular_file = 0;
    int read_ok, close_ok;
    size_t bytes_read = 0;

    if (!storage_is_valid(storage) || path == NULL || bytes_out == NULL ||
        size_out == NULL || transfer_size_out == NULL) return 0;
    *bytes_out = NULL;
    *size_out = 0;
    *transfer_size_out = 0;

    handle = storage->open(storage->context, path);
    if (handle == NULL) return 0;

    if (!storage->get_info(storage->context, handle, &reported_size, &regular_file) ||
        !regular_file || reported_size == 0 || reported_size > maximum_size ||
        reported_size > (uint64_t)(size_t)-1) {
        storage->close(storage->context, handle);
        return 0;
    }

    file_size = (size_t)reported_size;
    if (file_size > (size_t)-1 - (PORT_CHARACTER_LOADER_SECTOR - 1u)) {
        storage->close(storage->context, handle);
        return 0;
    }
    transfer_size = ((file_size + PORT_CHARACTER_LOADER_SECTOR - 1u) /
                     PORT_CHARACTER_LOADER_SECTOR) * PORT_CHARACTER_LOADER_SECTOR;
    if (transfer_size == 0 || (uint64_t)transfer_size > maximum_size) {
        storage->close(storage->context, handle);
        return 0;
    }

    buffer = malloc(transfer_size);
    if (buffer == NULL) {
        storage->close(storage->context, handle);
        return 0;
    }

    read_ok = 1;
    while (bytes_read < file_size) {
        size_t remaining = file_size - bytes_read;
        size_t chunk = storage->read(storage->context, handle,
                                     (unsigned char *)buffer + bytes_read,
                                     remaining);
        if (chunk == 0 || chunk > remaining) {
            read_ok = 0;
            break;
        }
        bytes_read += chunk;
    }
    close_ok = storage->close(storage->context, handle);
    if (!read_ok || !close_ok) {
        free(buffer);
        return 0;
    }

    if (transfer_size > file_size) {
        memset((unsigned char *)buffer + file_size, 0, transfer_size - file_size);
    }
    *bytes_out = buffer;
    *size_out = file_size;
    *transfer_size_out = transfer_size;
    return 1;
}

int PortCharacterLoader_LoadWithStorage(const PortCharacterStorage *storage,
                                        uint32_t runtime_id, PortCharacterResource role,
                                        PortCharacterResourceData *out) {
    char path[PORT_CHARACTER_LOADER_PATH_MAX];
    unsigned capacity;
    void *buffer = NULL;
    size_t file_size = 0, transfer_size = 0;

    if (out == NULL) return 0;
    memset(out, 0, sizeof(*out));
    capacity = PortCharacters_ResourceCapacity(role);
    if (!storage_is_valid(storage) || runtime_id == 0 || capacity == 0 ||
        !PortCharacters_ResolveResource(runtime_id, role, path, sizeof(path)) ||
        !stage_file(storage, path, capacity, &buffer, &file_size, &transfer_size)) {
        return 0;
    }

    out->runtime_id = runtime_id;
    out->role = role;
    out->bytes = buffer;
    out->size = file_size;
    out->transfer_size = transfer_size;
    return 1;
}

int PortCharacterLoader_Load(uint32_t runtime_id, PortCharacterResource role,
                             PortCharacterResourceData *out) {
    return PortCharacterLoader_LoadWithStorage(&sPosixStorage, runtime_id, role, out);
}

/* Generic asset staging deliberately uses the package allow-list instead of extending
   the legacy role enum. This lets packages add new resource kinds without changing
   character.json schema 2 or the fixed capacities of stock game resources. */
int PortCharacterLoader_LoadAssetWithStorage(const PortCharacterStorage *storage,
                                             uint32_t runtime_id, const char *relative_path,
                                             PortCharacterAssetData *out) {
    char path[PORT_CHARACTER_LOADER_PATH_MAX];
    void *buffer = NULL;
    size_t file_size = 0, transfer_size = 0;

    if (out == NULL) return 0;
    memset(out, 0, sizeof(*out));
    if (!storage_is_valid(storage) || runtime_id == 0 || relative_path == NULL ||
        relative_path[0] == '\0' ||
        strlen(relative_path) >= sizeof(out->relative_path) ||
        !PortCharacters_ResolveAsset(runtime_id, relative_path, path, sizeof(path)) ||
        !stage_file(storage, path, PORT_CHARACTER_LOADER_ASSET_MAX,
                    &buffer, &file_size, &transfer_size)) {
        return 0;
    }

    out->runtime_id = runtime_id;
    memcpy(out->relative_path, relative_path, strlen(relative_path) + 1u);
    out->bytes = buffer;
    out->size = file_size;
    out->transfer_size = transfer_size;
    return 1;
}

int PortCharacterLoader_LoadAsset(uint32_t runtime_id, const char *relative_path,
                                  PortCharacterAssetData *out) {
    return PortCharacterLoader_LoadAssetWithStorage(&sPosixStorage, runtime_id,
                                                    relative_path, out);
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
