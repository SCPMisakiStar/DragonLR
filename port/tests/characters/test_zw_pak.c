/* Standalone tests for the Z Warriors PAK validator and in-memory writer.
   cc -std=gnu99 -Wall -Wextra -Werror -fsanitize=address,undefined -Iport/include \
      port/tests/characters/test_zw_pak.c port/src/plat_zw_pak.c \
      port/src/plat_pak_inspector.c -o zw_pak_test && ./zw_pak_test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "plat_zw_pak.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)

static void put_le32(unsigned char *p, uint32_t value) {
    p[0] = (unsigned char)value;
    p[1] = (unsigned char)(value >> 8);
    p[2] = (unsigned char)(value >> 16);
    p[3] = (unsigned char)(value >> 24);
}

int main(void) {
    PortZwModelPart parts[PORT_ZW_MODEL_PART_COUNT];
    unsigned char metadata[24] = {0};
    unsigned char tiny[3] = {1, 2, 3};
    PortZwPakInfo info;
    void *pak = NULL;
    size_t pak_size = 0;
    uint32_t i;

    memset(parts, 0, sizeof(parts));
    memcpy(metadata, "BT3WARRI", 8);
    put_le32(metadata + 8, 0x3f800000u);
    put_le32(metadata + 12, 1u);
    put_le32(metadata + 16, 0x00010002u);
    put_le32(metadata + 20, 0x3f800000u);
    parts[PORT_ZW_MODEL_METADATA_PART].bytes = metadata;
    parts[PORT_ZW_MODEL_METADATA_PART].size = sizeof(metadata);
    parts[0].bytes = tiny;
    parts[0].size = sizeof(tiny);

    CHECK(PortZwPak_BuildModel(parts, &pak, &pak_size));
    CHECK(pak != NULL && pak_size > 0);
    CHECK(PortZwPak_InspectModel(pak, pak_size, &info));
    CHECK(info.pak.entry_count == PORT_ZW_MODEL_PART_COUNT);
    CHECK(info.has_warrior_metadata);
    CHECK(info.metadata_range_count == 1u);
    CHECK(info.ranges[0].first_motion == 2u);
    CHECK(info.ranges[0].motion_count == 1u);
    CHECK(info.ranges[0].scale > 0.99f && info.ranges[0].scale < 1.01f);
    CHECK(!info.has_tail_clip && info.tail_clip_size == 0u);
    CHECK(info.motion_scale > 0.99f && info.motion_scale < 1.01f);
    CHECK(info.metadata_size == 0x40u);

    for (i = 1; i < PORT_ZW_MODEL_PART_COUNT; ++i) {
        PortPakEntryInfo entry;
        CHECK(PortPak_GetEntry(pak, pak_size, &info.pak, i, &entry));
        CHECK((entry.offset & 0x3fu) == 0);
    }

    put_le32((unsigned char *)pak, PORT_ZW_MODEL_PART_COUNT - 1u);
    CHECK(!PortZwPak_InspectModel(pak, pak_size, &info));
    put_le32((unsigned char *)pak, PORT_ZW_MODEL_PART_COUNT);
    put_le32((unsigned char *)pak + 4u + 7u * 4u, 0x100u + 7u * 0x40u + 1u);
    CHECK(!PortZwPak_InspectModel(pak, pak_size, &info));

    free(pak);
    pak = NULL;
    parts[3].size = 1u;
    parts[3].bytes = NULL;
    CHECK(!PortZwPak_BuildModel(parts, &pak, &pak_size));
    CHECK(pak == NULL && pak_size == 0);

    puts("Z Warriors PAK tests passed");
    return 0;
}
