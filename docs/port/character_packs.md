# Character packs (what the files of one fighter contain)

Source: `personaje_014.zip` (Goku, the end-of-series one: three transformations and two fusions), `personaje_000.zip` (Goku, the
start-of-series one) and `personaje_073.zip` (Broly Z: two transformations, the last one changes his size), made by Avanzado >
Personajes (the launcher's character extractor) from a real install, read with `port/tools/analyze_character_pack.py`.
Everything below is what the bytes show; what is inference says so.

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

## What the entries are (the decompiled game says; checked against the files)

`include/battle/bobj_b.h` records which entry of the model pack each battle-object field points at. With the bytes of the
three fighters:

| Entry | Object field | Size in the three fighters | Differs between fighters | Differs between costumes of one fighter |
|---:|---|---|---|---|
| 0, 1 | (not named) | 10,944 B / 9.8-10.2 KB | yes (entry 1 starts `3, <float>`: 2.90, 2.17, 3.02) | no |
| 2 | model | 278-345 KB | yes | costume 3 and variants |
| 3-7 | (textures, inferred) | 26-28 KB | yes | costume 3 and variants |
| 11 | (large block, inferred texture/palette) | 120-159 KB | yes | **yes: this is what a normal costume changes** |
| 12 (0xC) | `+0x004` | 8,640 B | yes | variants |
| 13 (0xD) | eye textures (`+0x034`) | | yes | variants |
| 18 (0x12) | `+0x904`, byte 3 = colour preset row | 8,512 B | yes | no |
| 19-21 (0x13-0x15) | `+0x908..+0x910` | 704 / 192 / 704 B | yes | no |
| 22 (0x16) | `+0x924`: 13 ki-blast records of 0x34 bytes (per `combat.md`) | 896 B | yes | **yes (costume 1 of slot 0 differs here)** |
| 23 (0x17) | `+0x928` movement / chain parameters | 640 B | yes | no |
| 24, 25 (0x18, 0x19) | `+0x914`, `+0x918` | 256 B, | yes | no |
| 27 (0x1B) | `+0x91C` general parameters (`BtlParam_*`) | 384 B | yes | no |
| 28 (0x1C) | `+0x920` | | | |
| 45 (0x2D) + progress | `+0x0A4` | | | |

So **a fighter's stats, movement and ki blasts are inside the model file** (entries 18-28), not in the file the loader
requests as `8 + chara*2 + side`. That file (3,424 B, all three fighters) is not a stat table: its header is `1, 8, 8, 4`, then
section sizes `0x238, 0x880, 0x480` and bytes that look like GS register packets and small indexed pixels. It is probably
a small side-dependent graphic (inferred, unverified), and its role needs the loader code to settle.

Verified differences between the three fighters, entry by entry: 62 of 252 entries are identical in all three (mostly empty
or the 64-byte `LIPS` blocks), the rest differ in content even when they have the same size (entry 0, 12, 18-27).

Between costumes of the same fighter (Goku, start): costume 1 differs from costume 0 only in entries 11 and 22; costume 3 and
the variants also replace the model and entries 2-7 (and 12-13 for variants). A plain costume is therefore a palette/texture
swap; a different body (variant, costume 3) is a different model.

The `pmdl` header differs per fighter in its four floats (Goku start 20.65, 16.10, 11.93, 3.07; Goku end 15.03, 11.82, 8.19,
2.41; Broly Z 19.96, 16.15, 11.23, 3.44) and its record count at `+8` (0x45, 0x3D, 0x3F). Broly's costume 1 keeps the same
floats as costume 0 but other words at `+0x4C` and `+0x50`. Broly's two transformations that change his size are not
extracted yet: only his base slot (73) was opened, and each transformation is a different model file, so the next sample is
the slots of his transformations if they have their own number.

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

## Entrada 11 (texturas del traje): hallazgos parciales

Inferido de `personaje_000.zip` (Goku Inicio, trajes 0 y 1; ambos de 127 232 bytes):

- Cabecera de 4 palabras: `0x14, 8, 0x1d8, 13` (13 = numero de registros).
- Desde `+0x20` hay 13 registros de 0x40 bytes. Los 8 primeros words de cada uno son
  `inicio, fin, formato, 0xC0, dimension, 1, tipo, 0`. Los formatos vistos (`0x8080`,
  `0x4080`, `0x2080`, `0x880`, `0x280`) encajan con texturas de 4 bits de 128x128,
  128x64, 128x32 y paletas de 0x200 / 0x80 bytes (tamano = pixeles/2 + 0x20).
- Los 8 words siguientes (`0, indice, 0, n, 0x21410000, 0x20000001/2, ...`) parecen
  valores de registros del GS (estilo TEX0), uno por textura.
- NO resuelto: la base a la que se refieren `inicio/fin`. Probadas las bases 0x1d8, 0x90 y
  0x218 y ninguna cae al principio de datos de pixeles; hay mas tablas intercaladas
  (a +0x148 y +0x360 aparecen otras tablas con la misma informacion reorganizada).
  Hay que leer como las consume el juego (codigo de carga del modelo) antes de poder
  exportar a PNG.
