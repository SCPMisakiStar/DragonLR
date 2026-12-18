/* Standalone tests for the conservative PS2 NTSC-U PAK inspector.
   cc -std=gnu99 -Wall -Wextra -fsanitize=address,undefined -Iport/include \
      port/tests/characters/test_pak_inspector.c port/src/plat_pak_inspector.c \
      -o pak_inspector_test && ./pak_inspector_test */
#include <stdio.h>
#include <string.h>
#include "plat_pak_inspector.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)

static void put_le32(unsigned char *p, uint32_t value) {
    p[0] = (unsigned char)value;
    p[1] = (unsigned char)(value >> 8);
    p[2] = (unsigned char)(value >> 16);
    p[3] = (unsigned char)(value >> 24);
}

int main(void) {
    unsigned char pak[40];
    PortPakInfo info;
    PortPakEntryInfo entry;

    memset(pak, 0, sizeof(pak));
    put_le32(pak, 2);
    put_le32(pak + 4, 16);
    put_le32(pak + 8, 24);
    put_le32(pak + 12, 40);
    memcpy(pak + 16, "LIPS", 4);
    memcpy(pak + 24, "DATA", 4);

    CHECK(PortPak_InspectMemory(pak, sizeof(pak), &info));
    CHECK(info.valid && info.entry_count == 2 && info.file_size == sizeof(pak));
    CHECK(info.table_end == 16 && info.first_data_offset == 16);
    CHECK(info.lps_ps2_entry_count == 1 && info.lps_wii_entry_count == 0);
    CHECK(info.opaque_entry_count == 1);
    CHECK(PortPak_GetEntry(pak, sizeof(pak), &info, 0, &entry));
    CHECK(entry.index == 0 && entry.offset == 16 && entry.size == 8);
    CHECK(entry.kind == PORT_PAK_ENTRY_LPS_PS2);
    CHECK(PortPak_GetEntry(pak, sizeof(pak), &info, 1, &entry));
    CHECK(entry.offset == 24 && entry.size == 16);
    CHECK(entry.kind == PORT_PAK_ENTRY_OPAQUE);
    CHECK(!PortPak_GetEntry(pak, sizeof(pak), &info, 2, &entry));

    memcpy(pak + 16, "LIPW", 4);
    CHECK(PortPak_InspectMemory(pak, sizeof(pak), &info));
    CHECK(info.lps_wii_entry_count == 1);

    CHECK(!PortPak_InspectMemory(pak, 15, &info));
    put_le32(pak + 4, 12);
    CHECK(!PortPak_InspectMemory(pak, sizeof(pak), &info));
    put_le32(pak + 4, 16);
    put_le32(pak + 8, 41);
    CHECK(!PortPak_InspectMemory(pak, sizeof(pak), &info));
    put_le32(pak + 8, 24);
    put_le32(pak + 12, 39);
    CHECK(!PortPak_InspectMemory(pak, sizeof(pak), &info));

    pak[0] = 0; pak[1] = 0; pak[2] = 0; pak[3] = 2;
    CHECK(!PortPak_InspectMemory(pak, sizeof(pak), &info));

    puts("PAK inspector tests passed");
    return 0;
}
