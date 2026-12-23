#!/usr/bin/env python3
"""Append embedded HD textures and/or a 320x180 stage thumbnail to a custom .unk.

Texture files use PCSX2 replacement names:
  <texture-hash>-<palette-hash>-<bits>.png|dds
  <texture-hash>-<bits>.png|dds

The optional thumbnail is stored in the same BT3HD01 trailer and remains inside the .unk.
The game's reader sees only the unchanged original .unk prefix.
"""
import argparse
import pathlib
import re
import struct
import zlib

MAGIC = b"BT3HD01\\0"
VERSION = 1
FOOTER = struct.Struct("<8sIIQQQII")
ENTRY = struct.Struct("<QQIIQQ")
MAX_ENTRIES = 256
THUMBNAIL_FLAG = 2
THUMBNAIL_SIZE = (320, 180)
NAME = re.compile(r"^([0-9a-fA-F]{1,16})(?:-([0-9a-fA-F]{1,16}))?-([0-9a-fA-F]{1,8})\\.(png|dds)$", re.I)


def png_dimensions(data, label):
    if len(data) < 24 or data[:8] != b"\\x89PNG\\r\\n\\x1a\\n" or data[12:16] != b"IHDR":
        raise SystemExit(f"Invalid PNG image: {label}")
    width, height = struct.unpack(">II", data[16:24])
    if (width, height) != THUMBNAIL_SIZE:
        raise SystemExit(f"{label}: thumbnail must be exactly {THUMBNAIL_SIZE[0]}x{THUMBNAIL_SIZE[1]} (got {width}x{height}).")
    return width, height


def read_existing(data):
    if len(data) < FOOTER.size or data[-FOOTER.size:-FOOTER.size + 8] != MAGIC:
        return data, []
    footer = FOOTER.unpack(data[-FOOTER.size:])
    magic, version, footer_size, base, trailer, table_offset, count, table_crc = footer
    if magic != MAGIC or version != VERSION or footer_size != FOOTER.size:
        raise SystemExit("Invalid BT3HD01 trailer footer.")
    if base <= 0 or base > len(data) - FOOTER.size or trailer != len(data) - base:
        raise SystemExit("Invalid BT3HD01 trailer ranges.")
    table_size = count * ENTRY.size
    if count == 0 or count > MAX_ENTRIES or table_offset < base or table_offset + table_size > len(data) - FOOTER.size:
        raise SystemExit("Invalid BT3HD01 entry table.")
    table = data[table_offset:table_offset + table_size]
    if zlib.crc32(table) & 0xffffffff != table_crc:
        raise SystemExit("BT3HD01 entry table CRC mismatch.")
    entries = []
    for i in range(count):
        tex, pal, bits, flags, offset, size = ENTRY.unpack_from(table, i * ENTRY.size)
        if flags not in (0, 1, THUMBNAIL_FLAG) or size == 0 or offset < base or offset + size > table_offset:
            raise SystemExit(f"Invalid BT3HD01 entry {i}.")
        payload = data[offset:offset + size]
        if flags == THUMBNAIL_FLAG:
            if (tex, pal, bits) != (0, 0, 0) or any(e[3] == THUMBNAIL_FLAG for e in entries):
                raise SystemExit("Invalid or duplicate embedded thumbnail entry.")
            png_dimensions(payload, "existing embedded thumbnail")
        entries.append((tex, pal, bits, flags, payload))
    return data[:base], entries


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("stage", type=pathlib.Path, help="custom stage .unk (with or without an existing BT3HD01 trailer)")
    ap.add_argument("textures", nargs="*", type=pathlib.Path, help="optional PNG/DDS files named with GS texture hashes")
    ap.add_argument("--thumbnail", type=pathlib.Path, help="optional 320x180 PNG stage preview")
    ap.add_argument("-o", "--output", type=pathlib.Path, help="output .unk (default: <stage>_HD.unk)")
    args = ap.parse_args()

    if not args.textures and args.thumbnail is None:
        ap.error("provide at least one HD texture or --thumbnail")
    data = args.stage.read_bytes()
    if not data:
        raise SystemExit("The stage file is empty.")
    original, entries = read_existing(data)

    if len(entries) + len(args.textures) + (1 if args.thumbnail else 0) > MAX_ENTRIES:
        raise SystemExit(f"Too many trailer entries (maximum {MAX_ENTRIES}).")

    payloads = [(e[0], e[1], e[2], e[3], e[4]) for e in entries]
    seen = {(e[0], e[1], e[2], e[3]) for e in entries if e[3] != THUMBNAIL_FLAG}
    for path in args.textures:
        m = NAME.match(path.name)
        if not m:
            raise SystemExit(f"Invalid texture filename: {path.name}")
        tex = int(m.group(1), 16)
        pal = int(m.group(2), 16) if m.group(2) else 0
        bits = int(m.group(3), 16)
        flags = 1 if m.group(2) else 0
        key = (tex, pal, bits, flags)
        if key in seen:
            raise SystemExit(f"Duplicate texture key: {path.name}")
        seen.add(key)
        image = path.read_bytes()
        if not image or (m.group(4).lower() == "png" and not image.startswith(b"\\x89PNG\\r\\n\\x1a\\n")):
            raise SystemExit(f"Invalid or empty image: {path}")
        if m.group(4).lower() == "dds" and not image.startswith(b"DDS "):
            raise SystemExit(f"Invalid DDS header: {path}")
        payloads.append((tex, pal, bits, flags, image))

    if args.thumbnail is not None:
        if any(e[3] == THUMBNAIL_FLAG for e in entries):
            raise SystemExit("The input already contains an embedded thumbnail.")
        thumb = args.thumbnail.read_bytes()
        png_dimensions(thumb, str(args.thumbnail))
        payloads.append((0, 0, 0, THUMBNAIL_FLAG, thumb))

    trailer_payload = bytearray()
    table_entries = []
    for tex, pal, bits, flags, image in payloads:
        offset = len(original) + len(trailer_payload)
        trailer_payload.extend(image)
        table_entries.append((tex, pal, bits, flags, offset, len(image)))

    table_offset = len(original) + len(trailer_payload)
    table = b"".join(ENTRY.pack(*e) for e in table_entries)
    trailer_without_footer = bytes(trailer_payload) + table
    trailer_size = len(trailer_without_footer) + FOOTER.size
    footer = FOOTER.pack(MAGIC, VERSION, FOOTER.size, len(original), trailer_size,
                         table_offset, len(table_entries), zlib.crc32(table) & 0xffffffff)
    output = args.output or args.stage.with_name(args.stage.stem + "_HD" + args.stage.suffix)
    output.write_bytes(original + trailer_without_footer + footer)
    textures_count = sum(1 for e in table_entries if e[3] != THUMBNAIL_FLAG)
    has_thumbnail = any(e[3] == THUMBNAIL_FLAG for e in table_entries)
    print(f"Wrote {output} ({len(original)} original bytes + {trailer_size} trailer bytes; "
          f"{textures_count} HD textures; thumbnail={'yes' if has_thumbnail else 'no'}).")


if __name__ == "__main__":
    main()
