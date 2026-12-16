#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "plat_character_runtime.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)

static uint32_t package_hash(const char *id) {
    uint32_t h = 2166136261u;
    while (*id) { h ^= (unsigned char)*id++; h *= 16777619u; }
    return 0x80000000u | (h & 0x7fffffffu);
}

static int put_file(const char *dir, const char *name, const char *contents) {
    char path[512];
    FILE *fp;
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    fp = fopen(path, "wb");
    if (!fp) return 0;
    if (fwrite(contents, 1, strlen(contents), fp) != strlen(contents)) { fclose(fp); return 0; }
    return fclose(fp) == 0;
}

int main(void) {
    char root[] = "/tmp/bt3_character_runtime_XXXXXX";
    char pkg[512], effects[512], manifest[1024], path[512];
    FILE *fp;
    uint32_t id = package_hash("runtime.test");
    uint32_t got_id = 0;
    int base = -1;
    PortCharacterResourceData resource;
    PortCharacterAssetData asset;
    PortCharacterAssetInfo asset_info;
    const char *files[] = {"portrait.bpe","model.bin","anim_a.bin","anim_b.bin","voice.bin","side.bin"};
    unsigned i;

    CHECK(mkdtemp(root) != NULL);
    snprintf(pkg, sizeof(pkg), "%s/test", root);
    CHECK(mkdir(pkg, 0700) == 0);
    snprintf(effects, sizeof(effects), "%s/effects", pkg);
    CHECK(mkdir(effects, 0700) == 0);
    CHECK(put_file(pkg, "portrait.bpe", "p"));
    CHECK(put_file(pkg, "model.bin", "model-bytes"));
    CHECK(put_file(pkg, "anim_a.bin", "animation-a"));
    CHECK(put_file(pkg, "anim_b.bin", "animation-b"));
    CHECK(put_file(pkg, "voice.bin", "voice"));
    CHECK(put_file(pkg, "side.bin", "side"));
    CHECK(put_file(effects, "test.bin", "effect-payload"));
    snprintf(manifest, sizeof(manifest), "%s/character.json", pkg);
    fp = fopen(manifest, "wb");
    CHECK(fp != NULL);
    fputs("{\"schema\":2,\"package_type\":\"fighter\",\"id\":\"runtime.test\","
          "\"name\":\"Runtime Test\",\"version\":\"1\",\"base_character_id\":9,"
          "\"assets\":[\"portrait.bpe\",\"model.bin\",\"anim_a.bin\",\"anim_b.bin\",\"voice.bin\",\"side.bin\",\"effects/test.bin\"],"
          "\"resources\":{\"portrait\":\"portrait.bpe\",\"model\":\"model.bin\","
          "\"animation_a\":\"anim_a.bin\",\"animation_b\":\"anim_b.bin\","
          "\"voice\":\"voice.bin\",\"side_data\":\"side.bin\"}}", fp);
    CHECK(fclose(fp) == 0);
    CHECK(setenv("BT3_CHARACTERS", root, 1) == 0);
    PortCharacters_Init();

    CHECK(!PortCharacterRuntime_IsBound(0));
    CHECK(!PortCharacterRuntime_Bind(-1, id));
    CHECK(!PortCharacterRuntime_Bind(2, id));
    CHECK(!PortCharacterRuntime_Bind(0, 0x80000001u));
    CHECK(PortCharacterRuntime_BindIndex(0, 0));
    CHECK(PortCharacterRuntime_BindIndex(1, 0));
    CHECK(!PortCharacterRuntime_BindIndex(0, -1));
    CHECK(!PortCharacterRuntime_BindIndex(0, 1));
    CHECK(PortCharacterRuntime_Bind(1, id));
    CHECK(PortCharacterRuntime_IsBound(0));
    CHECK(PortCharacterRuntime_IsBound(1));
    CHECK(PortCharacterRuntime_GetInfo(0) != NULL);
    CHECK(strcmp(PortCharacterRuntime_GetInfo(0)->package_id, "runtime.test") == 0);
    CHECK(PortCharacterRuntime_GetInfo(2) == NULL);
    CHECK(PortCharacters_AssetCount(id) == 7);
    CHECK(PortCharacters_AssetCount(0x80000001u) == 0);
    CHECK(PortCharacters_GetAsset(id, 0, &asset_info));
    CHECK(strcmp(asset_info.relative_path, "portrait.bpe") == 0);
    CHECK(asset_info.size_bytes == 1);
    CHECK(PortCharacters_GetAsset(id, 6, &asset_info));
    CHECK(strcmp(asset_info.relative_path, "effects/test.bin") == 0);
    CHECK(asset_info.size_bytes == strlen("effect-payload"));
    CHECK(!PortCharacters_GetAsset(id, 7, &asset_info));
    CHECK(asset_info.relative_path[0] == 0 && asset_info.size_bytes == 0);
    CHECK(!PortCharacters_GetAsset(0x80000001u, 0, &asset_info));

    CHECK(PortCharacterRuntime_Get(0, &got_id, &base));
    CHECK(got_id == id && base == 9);
    CHECK(PortCharacterRuntime_Load(0, PORT_CHAR_RESOURCE_MODEL, &resource));
    CHECK(resource.runtime_id == id);
    CHECK(resource.role == PORT_CHAR_RESOURCE_MODEL);
    CHECK(resource.size == strlen("model-bytes"));
    CHECK(memcmp(resource.bytes, "model-bytes", resource.size) == 0);
    PortCharacterLoader_Release(&resource);
    CHECK(resource.bytes == NULL && resource.runtime_id == 0);

    /* Generic assets must resolve through the package allow-list and the selected side. */
    CHECK(PortCharacterRuntime_LoadAsset(0, "effects/test.bin", &asset));
    CHECK(asset.runtime_id == id);
    CHECK(strcmp(asset.relative_path, "effects/test.bin") == 0);
    CHECK(asset.size == strlen("effect-payload"));
    CHECK(asset.transfer_size == 2048);
    CHECK(memcmp(asset.bytes, "effect-payload", asset.size) == 0);
    for (i = asset.size; i < asset.transfer_size; i++) {
        CHECK(((unsigned char *)asset.bytes)[i] == 0);
    }
    PortCharacterLoader_ReleaseAsset(&asset);
    CHECK(asset.bytes == NULL && asset.relative_path[0] == 0);
    CHECK(PortCharacterRuntime_LoadAsset(1, "effects/test.bin", &asset));
    CHECK(asset.runtime_id == id);
    PortCharacterLoader_ReleaseAsset(&asset);
    CHECK(!PortCharacterRuntime_LoadAsset(2, "effects/test.bin", &asset));
    CHECK(asset.bytes == NULL);
    CHECK(!PortCharacterRuntime_LoadAsset(0, "../outside.bin", &asset));
    CHECK(asset.bytes == NULL);

    CHECK(!PortCharacterRuntime_Load(2, PORT_CHAR_RESOURCE_MODEL, &resource));
    PortCharacterRuntime_Clear(0);
    CHECK(!PortCharacterRuntime_IsBound(0));
    CHECK(PortCharacterRuntime_GetInfo(0) == NULL);
    CHECK(PortCharacterRuntime_IsBound(1));

    unlink(manifest);
    for (i = 0; i < sizeof(files)/sizeof(files[0]); i++) {
        snprintf(path, sizeof(path), "%s/%s", pkg, files[i]);
        unlink(path);
    }
    snprintf(path, sizeof(path), "%s/test.bin", effects);
    unlink(path);
    rmdir(effects);
    rmdir(pkg);
    rmdir(root);
    puts("character runtime bridge tests passed");
    return 0;
}
