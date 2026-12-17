#!/usr/bin/env python3
"""Append a BT3HD01 HD-texture trailer to a custom stage .unk without changing its original bytes.

Texture files use the existing PCSX2 replacement naming:
  <texture-hash>-<palette-hash>-<bits>.png|dds
  <texture-hash>-<bits>.png|dds

Example:
  python3 port/tools/stage_hd_pack.py map.unk textures/7ae3357b764d2dbc-b07422390087bd38-00006653.png

The resulting .unk remains readable by the game: its original prefix is unchanged and the port's file layer
reports only that prefix length to the game. The trailer is private to this port and is not part of the .unk.
"""
import argparse
import pathlib
import re
import struct
import zlib

MAGIC = b"BT3HD01\0"
VERSION = 1
FOOTER = struct.Struct("<8sIIQQQII")  # magic, version, footer bytes, base size, trailer size, table offset, count, table CRC32
ENTRY = struct.Struct("<QQIIQQ")      # texture hash, palette hash, bits, flags, payload offset, payload size
MAX_ENTRIES = 256
NAME = re.compile(r"^([0-9a-fA-F]{1,16})(?:-([0-9a-fA-F]{1,16}))?-([0-9a-fA-F]{1,8})\.(png|dds)$", re.I)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("stage", type=pathlib.Path, help="custom stage .unk")
    ap.add_argument("textures", nargs="+", type=pathlib.Path, help="PNG/DDS files named with GS texture hashes")
    ap.add_argument("-o", "--output", type=pathlib.Path, help="output .unk (default: <stage>_HD.unk)")
    args = ap.parse_args()

    original = args.stage.read_bytes()
    if len(original) < FOOTER.size or original[-FOOTER.size:-FOOTER.size + 8] != MAGIC:
        pass
    else:
        raise SystemExit("Input already has a BT3HD01 trailer; use the original .unk as input.")

    if not original:
        raise SystemExit("The stage file is empty.")
    if len(args.textures) > MAX_ENTRIES:
        raise SystemExit(f"Too many textures (maximum {MAX_ENTRIES}).")

    payload = bytearray()
    entries = []
    seen = set()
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
        data = path.read_bytes()
        if not data or (m.group(4).lower() == "png" and not data.startswith(b"\x89PNG\r\n\x1a\n")):
            raise SystemExit(f"Invalid or empty image: {path}")
        if m.group(4).lower() == "dds" and not data.startswith(b"DDS "):
            raise SystemExit(f"Invalid DDS header: {path}")
        offset = len(original) + len(payload)
        payload.extend(data)
        entries.append((tex, pal, bits, flags, offset, len(data)))

    table_offset = len(original) + len(payload)
    table = b"".join(ENTRY.pack(*e) for e in entries)
    trailer_without_footer = bytes(payload) + table
    trailer_size = len(trailer_without_footer) + FOOTER.size
    footer = FOOTER.pack(MAGIC, VERSION, FOOTER.size, len(original), trailer_size,
                         table_offset, len(entries), zlib.crc32(table) & 0xffffffff)
    output = args.output or args.stage.with_name(args.stage.stem + "_HD" + args.stage.suffix)
    output.write_bytes(original + trailer_without_footer + footer)
    print(f"Wrote {output} ({len(original)} original bytes + {trailer_size} trailer bytes; {len(entries)} textures).")


if __name__ == "__main__":
    main()
