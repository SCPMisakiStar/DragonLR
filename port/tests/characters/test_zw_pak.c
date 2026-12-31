/* Standalone tests for the Z Warriors model container gate.
   cc -std=gnu99 -Wall -Wextra -fsanitize=address,undefined -Iport/include \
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
    const size_t header_size = 4u + (PORT_ZW_MODEL_PART_COUNT + 1u) * 4u;
    const size_t first = 0x100u;
    const size_t total = first + PORT_ZW_MODEL_PART_COUNT * 0x40u;
    unsigned char *pak = (unsigned char *)calloc(1, total);
    PortZwPakInfo info;
    uint32_t i;

    CHECK(pak != NULL);
    put_le32(pak, PORT_ZW_MODEL_PART_COUNT);
    for (i = 0; i <= PORT_ZW_MODEL_PART_COUNT; ++i)
        put_le32(pak + 4u + i * 4u, (uint32_t)(first + i * 0x40u));
    memcpy(pak + first + PORT_ZW_MODEL_METADATA_PART * 0x40u, "BT3WARRI", 8);

    CHECK(header_size <= first);
    CHECK(PortZwPak_InspectModel(pak, total, &info));
    CHECK(info.pak.entry_count == PORT_ZW_MODEL_PART_COUNT);
    CHECK(info.has_warrior_metadata);
    CHECK(info.metadata_offset == first + PORT_ZW_MODEL_METADATA_PART * 0x40u);
    CHECK(info.metadata_size == 0x40u);

    /* The generic PAK inspector accepts this as a PAK, but it is not a
       Z Warriors model because it has the wrong section count. */
    put_le32(pak, PORT_ZW_MODEL_PART_COUNT - 1u);
    CHECK(!PortZwPak_InspectModel(pak, total, &info));
    put_le32(pak, PORT_ZW_MODEL_PART_COUNT);

    /* A valid generic PAK with an unaligned section is not a warrior model. */
    put_le32(pak + 4u + 7u * 4u, (uint32_t)(first + 7u * 0x40u + 1u));
    CHECK(!PortZwPak_InspectModel(pak, total, &info));

    free(pak);
    puts("Z Warriors PAK tests passed");
    return 0;
}
