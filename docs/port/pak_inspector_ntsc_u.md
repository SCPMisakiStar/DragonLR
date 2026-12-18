# BT3 PS2 NTSC-U PAK inspection

DragonLR's first PAK inspection layer is read-only. It validates the PS2
Little Endian outer offset-table container and inventories entry ranges. It
does not unpack, rewrite, install, convert payloads, or make a character playable.
The parser cannot determine a PAK's game region from this generic table; NTSC-U
provenance must come from extracting it from the American ISO's PZS3US1.AFS.

## Confirmed outer-container evidence

Community PS2 tools use this outer layout:

- 32-bit little-endian entry count at byte offset 0.
- count plus one 32-bit little-endian offsets beginning at byte offset 4.
- Entry i occupies [offset[i], offset[i + 1]).
- The final offset equals the complete PAK file size.

The PAK2TXT implementation demonstrates padding/alignment in generated text
PAKs, but the padding amount varies between PAKs. Therefore the inspector does
not require a fixed 16- or 64-byte alignment.

## NTSC-U profile

This parser accepts the PS2 Little Endian PAK container layout. For DragonLR's
current game-data profile, callers must source the PAK from the American
NTSC-U ISO (PZS3US1.AFS); the parser itself does not infer region or validate
AFL resource names/indices. Wii/Big Endian outer tables are not supported.
An entry beginning with LIPS or LIPW is reported only as a signature hint;
LIPW is surfaced so an unexpected Wii payload can be noticed.

## Opaque payloads

All other entry contents are reported as opaque. The inspector does not infer
that an opaque entry is a model, texture, animation, voice bank, or effect.
Those formats need their own validated signatures and parsers.

## API and tests

- port/include/plat_pak_inspector.h
- port/src/plat_pak_inspector.c
- port/tests/characters/test_pak_inspector.c

The memory API validates a complete byte buffer. The file API reads only the
header, offset table, and four-byte signature at each entry start. Both reject
invalid counts, truncated tables, offsets before the table, descending or
out-of-range offsets, and a final offset that differs from the file size.

Run the standalone test:

    cc -std=gnu99 -Wall -Wextra -fsanitize=address,undefined -Iport/include \
      port/tests/characters/test_pak_inspector.c port/src/plat_pak_inspector.c \
      -o pak_inspector_test
    ./pak_inspector_test

This is a structural inventory layer only; it is not yet wired into the Android
launcher UI or the combat resource loader.
