# Character packs (what the files of one fighter contain)

Source: `personaje_014.zip`, made by Avanzado > Personajes (the launcher's character extractor) from a real install, read with
`port/tools/analyze_character_pack.py`. Everything below is what the bytes show; what is inference says so. Only one
character (slot 14) has been opened so far.

## The container

Every file of a character except the parameters is the same container: a little-endian `u32` entry count `N`, then `N + 1`
`u32` offsets (the last one equals the file size), entries being the bytes between consecutive offsets. Offsets are multiples
of 0x40. An entry whose two offsets are equal is empty. Verified on the models, both animation files and both voice banks.

## Files of slot 14 (ids from `docs/systems/files_and_assets.md`)

| File | Size | Contents |
|---|---:|---|
| model costumes 0-2 (`0x590 + chara*10 + 0..2`) | 660-690 KB | 252 entries each, see below |
| model costume 3, variant 3 | 64 B | one empty entry: the slot is unused for this character |
| model variants 0-2 (`+4..+6`) | 660-707 KB | same layout; variants 1 and 2 have the same size and entry sizes as costumes 1 and 2, variant 0 differs from costume 0 |
| animation 0 (`0x598 + chara*10`) | 872 KB | 440 entries of 1.4-10.7 KB |
| animation 1 (`0x599 + chara*10`) | 751 KB | 6 entries, 128 B to 204 KB (large blocks, first word a small number) |
| parameters, side 0 and side 1 | 3,424 B each | not a container; header words `1, 8, 8, 4, 0, 0, 0, 0, 0x18, 0x238, 0x880, 0x480 ...`; the two sides differ in a few bytes (first at byte 192) |
| voice banks (`0xBDA + chara`, `0xC7B + chara`) | 266 / 286 KB | 3 entries: one 260-280 KB data block and two `IECS` (a reversed "SCEI", Sony's sound-bank header) blocks of 3.7 KB and 1.7 KB |

## A model pack (252 entries)

- **Entry 2** is the `pmdl` model (verified in all seven models): header words `"pmdl", 1, 0x3D, ...`, four floats at `+0x18`
  (15.03, 11.83, 8.17, 2.40 for this fighter; probably the bounding extent), the first record at `+0x90` (word at `+0x6C`),
  seam offset at `+0x70` = 0 (no seam section on this fighter). Size 299-338 KB.
- **Entries 3-6**: 26-27 KB each, whose first word is `0x60000000 | n` with `n * 16 + 32` equal to the entry size
  (26,944 = 0x692 * 16 + 32). Inferred, not checked: PS2 texture upload packets (the model's textures). Entries 3-6 are the only
  ones that differ in size between costumes 0, 1 and 2 by a few hundred bytes.
- **Entry 11**: 120-159 KB, the largest after the model; different size per costume (inferred: a bigger texture, or the
  palette and texture of the body).
- **Entries 40-42**: `CMAn`, 768-960 B (inferred: camera animation).
- **Entries 43-51**: eight blocks of 6.5-9 KB starting `FE FF 21 00` (not identified).
- **Entries 52-251**: 200 blocks of 64 B (one of 128 B) starting `LIPS` (inferred: lip-sync data).
- Entries 0 and 1 (10,944 and 9,792 B) and a few small ones (17-35) are tables not yet identified. 21 entries are empty.

## What this means for custom fighters

- A fighter is data, not code: the engine finds it by file id, so a new fighter is a set of files plus the ids they answer to.
- The model, its textures, its lip-sync and its camera animations travel together in the model file. A replacement model must
  provide all of it, or reuse the base fighter's blocks that it does not change (the entries are independent).
- The **animation files are tied to the skeleton** inside the `pmdl`: a new rig needs its own animation set, and moves,
  transformations and attacks live in animation, parameters and the battle scripts (not examined yet).
- Not known yet: the meaning of the `pmdl` records and vertex streams, the texture packet format and palette, the animation
  entry format, the parameter file layout, and which parameters hold stats, move lists and transformations.

## Next samples that would settle the unknowns

Two or three more slots (a Saiyan, a character with transformations, a large body such as Hirudegarn) to compare what changes
between fighters, and the same slot of a costume that has a different texture, to isolate the texture entries.
