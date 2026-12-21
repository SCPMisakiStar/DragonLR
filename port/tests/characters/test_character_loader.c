/* Standalone tests for the isolated custom-character resource staging loader.
   cc -std=gnu99 -Wall -Wextra -fsanitize=address,undefined -Iport/include \
      port/tests/characters/test_character_loader.c port/src/plat_character_loader.c \
      port/src/plat_character_decode.c -o character_loader_test && ./character_loader_test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

#include "plat_character_loader.h"

static char sPath[512];
static int sFailed;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAILED %s:%d: %s\n", __FILE__, __LINE__, #c); sFailed = 1; } } while (0)

unsigned PortCharacters_ResourceCapacity(PortCharacterResource role) {
    static const unsigned caps[PORT_CHAR_RESOURCE_COUNT] = {
        4096, 8192, 8192, 8192, 4096, 4096
    };
    return role >= 0 && role < PORT_CHAR_RESOURCE_COUNT ? caps[role] : 0;
}

int PortCharacters_ResolveResource(uint32_t id, PortCharacterResource role,
                                   char *out, unsigned capacity) {
    int n;
    if (id != 0x80000001u || role < 0 || role >= PORT_CHAR_RESOURCE_COUNT) return 0;
    n = snprintf(out, capacity, "%s", sPath);
    return n > 0 && (unsigned)n < capacity;
}

int PortCharacters_ResolveAsset(uint32_t id, const char *relative,
                                char *out, unsigned capacity) {
    int n;
    if (id != 0x80000001u || relative == NULL ||
        strcmp(relative, "effects/test.bin") != 0) return 0;
    n = snprintf(out, capacity, "%s", sPath);
    return n > 0 && (unsigned)n < capacity;
}

static int write_bytes(size_t count) {
    FILE *fp = fopen(sPath, "wb");
    size_t i;
    if (fp == NULL) return 0;
    for (i = 0; i < count; i++) {
        if (fputc((int)(i & 0xFFu), fp) == EOF) {
            fclose(fp);
            return 0;
        }
    }
    return fclose(fp) == 0;
}

int main(void) {
    char dir[] = "/tmp/bt3_character_loader_XXXXXX";
    PortCharacterResourceData resource;
    PortCharacterAssetData asset;
    size_t i;

    if (mkdtemp(dir) == NULL) return 2;
    snprintf(sPath, sizeof(sPath), "%s/resource.bin", dir);

    CHECK(write_bytes(2050));
    CHECK(PortCharacterLoader_LoadPortrait(0x80000001u, &resource));
    CHECK(resource.runtime_id == 0x80000001u);
    CHECK(resource.role == PORT_CHAR_RESOURCE_PORTRAIT);
    CHECK(resource.size == 2050);
    CHECK(resource.transfer_size == 4096);
    if (resource.bytes != NULL) {
        for (i = 2050; i < resource.transfer_size; i++) {
            CHECK(((unsigned char *)resource.bytes)[i] == 0);
        }
        for (i = 0; i < resource.size; i++) {
            CHECK(((unsigned char *)resource.bytes)[i] == (unsigned char)(i & 0xFFu));
        }
    }
    PortCharacterLoader_Release(&resource);
    CHECK(resource.bytes == NULL && resource.size == 0);

    /* A role-specific entry point must select its own typed role. */
    CHECK(write_bytes(2048));
    CHECK(PortCharacterLoader_LoadAnimationA(0x80000001u, &resource));
    CHECK(resource.role == PORT_CHAR_RESOURCE_ANIMATION_A);
    PortCharacterLoader_Release(&resource);

    /* Generic assets are loaded through the manifest allow-list, without a legacy role. */
    CHECK(write_bytes(2050));
    CHECK(PortCharacterLoader_LoadAsset(0x80000001u, "effects/test.bin", &asset));
    CHECK(asset.runtime_id == 0x80000001u);
    CHECK(strcmp(asset.relative_path, "effects/test.bin") == 0);
    CHECK(asset.size == 2050 && asset.transfer_size == 4096);
    if (asset.bytes != NULL) {
        for (i = 0; i < asset.size; i++) {
            CHECK(((unsigned char *)asset.bytes)[i] == (unsigned char)(i & 0xFFu));
        }
        for (i = 2050; i < asset.transfer_size; i++) {
            CHECK(((unsigned char *)asset.bytes)[i] == 0);
        }
    }
    PortCharacterLoader_ReleaseAsset(&asset);
    CHECK(asset.bytes == NULL && asset.relative_path[0] == 0);
    CHECK(!PortCharacterLoader_LoadAsset(0x80000001u, "../outside.bin", &asset));
    CHECK(asset.bytes == NULL);

    /* The loader rejects sector-rounded transfers larger than the role capacity. */
    CHECK(write_bytes(4097));
    CHECK(!PortCharacterLoader_LoadPortrait(0x80000001u, &resource));
    CHECK(resource.bytes == NULL);

    CHECK(!PortCharacterLoader_LoadModel(0x80000002u, &resource));
    CHECK(resource.bytes == NULL);

    unlink(sPath);
    rmdir(dir);
    if (sFailed) return 1;
    puts("character loader OK");
    return 0;
}
