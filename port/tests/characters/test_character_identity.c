/* Registry identity tests: package runtime IDs must remain distinct from base gameplay IDs. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "plat_characters.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)

static uint32_t package_hash(const char *id) {
    uint32_t h = 2166136261u;
    while (*id) { h ^= (unsigned char)*id++; h *= 16777619u; }
    return 0x80000000u | (h & 0x7fffffffu);
}

static int make_file(const char *dir, const char *name) {
    char path[512];
    FILE *fp;
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    fp = fopen(path, "wb");
    if (!fp) return 0;
    fputc(0x5a, fp);
    return fclose(fp) == 0;
}

int main(void) {
    char root[] = "/tmp/bt3_character_identity_XXXXXX";
    char pkg[512], manifest[1024], second_pkg[512], second_manifest[1024];
    FILE *fp;
    int base = -1;
    uint32_t id = package_hash("test.fighter");

    CHECK(mkdtemp(root) != NULL);
    snprintf(pkg, sizeof(pkg), "%s/test", root);
    CHECK(mkdir(pkg, 0700) == 0);
    CHECK(make_file(pkg, "portrait.bpe"));
    CHECK(make_file(pkg, "model.bin"));
    CHECK(make_file(pkg, "anim_a.bin"));
    CHECK(make_file(pkg, "anim_b.bin"));
    CHECK(make_file(pkg, "voice.bin"));
    CHECK(make_file(pkg, "side.bin"));
    snprintf(manifest, sizeof(manifest), "%s/character.json", pkg);
    fp = fopen(manifest, "wb");
    CHECK(fp != NULL);
    fputs("{\"schema\":2,\"package_type\":\"fighter\",\"id\":\"test.fighter\","
          "\"name\":\"Test Fighter\",\"version\":\"1\",\"base_character_id\":7,"
          "\"assets\":[\"portrait.bpe\",\"model.bin\",\"anim_a.bin\",\"anim_b.bin\",\"voice.bin\",\"side.bin\"],"
          "\"resources\":{\"portrait\":\"portrait.bpe\",\"model\":\"model.bin\","
          "\"animation_a\":\"anim_a.bin\",\"animation_b\":\"anim_b.bin\","
          "\"voice\":\"voice.bin\",\"side_data\":\"side.bin\"}}", fp);
    CHECK(fclose(fp) == 0);
    CHECK(setenv("BT3_CHARACTERS", root, 1) == 0);

    PortCharacters_Init();
    CHECK(PortCharacters_Count() == 1);
    CHECK(PortCharacters_IsCustomRuntimeId(id));
    CHECK(PortCharacters_GetBaseCharacterId(id, &base));
    CHECK(base == 7);
    CHECK(!PortCharacters_IsCustomRuntimeId(0x80000001u));
    base = 123;
    CHECK(!PortCharacters_GetBaseCharacterId(0x80000001u, &base));
    CHECK(base == -1);
    CHECK(!PortCharacters_GetBaseCharacterId(id, NULL));

    snprintf(second_pkg, sizeof(second_pkg), "%s/second", root);
    CHECK(mkdir(second_pkg, 0700) == 0);
    CHECK(make_file(second_pkg, "portrait.bpe"));
    CHECK(make_file(second_pkg, "model.bin"));
    CHECK(make_file(second_pkg, "anim_a.bin"));
    CHECK(make_file(second_pkg, "anim_b.bin"));
    snprintf(second_manifest, sizeof(second_manifest), "%s/character.json", second_pkg);
    fp = fopen(second_manifest, "wb");
    CHECK(fp != NULL);
    fputs("{\"schema\":2,\"creator\":\"z_warriors\",\"package_type\":\"fighter\",\"id\":\"second.fighter\","
          "\"name\":\"Second Fighter\",\"version\":\"1\",\"base_character_id\":8,"
          "\"assets\":[\"portrait.bpe\",\"model.bin\",\"anim_a.bin\",\"anim_b.bin\"],"
          "\"resources\":{\"portrait\":\"portrait.bpe\",\"model\":\"model.bin\","
          "\"animation_a\":\"anim_a.bin\",\"animation_b\":\"anim_b.bin\","
          "\"voice\":\"\",\"side_data\":\"\"}}", fp);
    CHECK(fclose(fp) == 0);
    PortCharacters_Refresh();
    CHECK(PortCharacters_Count() == 2);
    CHECK(PortCharacters_Find(package_hash("second.fighter")) != NULL);

    unlink(second_manifest);
    {
        const char *files[] = {"portrait.bpe","model.bin","anim_a.bin","anim_b.bin","voice.bin","side.bin"};
        unsigned i;
        char path[512];
        for (i = 0; i < sizeof(files)/sizeof(files[0]); i++) {
            snprintf(path, sizeof(path), "%s/%s", second_pkg, files[i]);
            unlink(path);
        }
    }
    rmdir(second_pkg);
    unlink(manifest);
    unlink("/tmp/nonexistent");
    {
        const char *files[] = {"portrait.bpe","model.bin","anim_a.bin","anim_b.bin"};
        unsigned i;
        char path[512];
        for (i = 0; i < sizeof(files)/sizeof(files[0]); i++) {
            snprintf(path, sizeof(path), "%s/%s", pkg, files[i]);
            unlink(path);
        }
    }
    rmdir(pkg);
    rmdir(root);
    puts("character identity tests passed");
    return 0;
}
