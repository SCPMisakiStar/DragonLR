#!/usr/bin/env python3
"""Summarise the files of a character extracted with Avanzado > Personajes (personaje_NNN.zip, or the folder it unpacks to).

Everything printed is read from the files: the container layout (a u32 count, count+1 u32 offsets whose last value is the
file size, entries between consecutive offsets), the first bytes of each entry and the sizes. Nothing is converted.
Usage: analyze_character_pack.py personaje_014.zip | folder
"""
import collections
import os
import struct
import sys
import zipfile


def load(path):
    if os.path.isdir(path):
        return {n: open(os.path.join(path, n), "rb").read() for n in sorted(os.listdir(path)) if n.endswith(".bin")}
    with zipfile.ZipFile(path) as z:
        return {n: z.read(n) for n in sorted(z.namelist()) if n.endswith(".bin")}


def container(data):
    """(count, offsets) when the data is an offset-table container, else None."""
    if len(data) < 8:
        return None
    count = struct.unpack_from("<I", data, 0)[0]
    if count == 0 or 4 + 4 * (count + 1) > len(data):
        return None
    offsets = struct.unpack_from("<%dI" % (count + 1), data, 4)
    if offsets[-1] != len(data) or any(b < a for a, b in zip(offsets, offsets[1:])):
        return None
    return count, offsets


def kind(head):
    if head[:4].isalpha():
        return head[:4].decode("ascii")
    return head[:4].hex()


def main(path):
    files = load(path)
    for name, data in files.items():
        parsed = container(data)
        print("%s  %d bytes" % (name, len(data)))
        if parsed is None:
            print("   not an offset-table container; first 32 bytes: %s" % data[:32].hex())
            continue
        count, offsets = parsed
        entries = [(i, offsets[i], offsets[i + 1] - offsets[i]) for i in range(count)]
        full = [e for e in entries if e[2] > 0]
        kinds = collections.Counter(kind(data[o:o + 4]) for _, o, size in full if size >= 4)
        print("   %d entries, %d empty; first bytes: %s" % (count, count - len(full), kinds.most_common(6)))
        big = sorted(full, key=lambda e: -e[2])[:4]
        print("   largest: %s" % ", ".join("#%d %d B (%s)" % (i, size, kind(data[o:o + 4])) for i, o, size in big))
        if name.startswith("model_") and count > 2 and data[offsets[2]:offsets[2] + 4] == b"pmdl":
            head = data[offsets[2]:offsets[2] + 0x80]
            print("   entry 2 is the pmdl model: version %d, %d bytes, first record at +0x%X, seam offset +0x70 = 0x%X"
                  % (struct.unpack_from("<I", head, 4)[0], offsets[3] - offsets[2], struct.unpack_from("<I", head, 0x6C)[0],
                     struct.unpack_from("<I", head, 0x70)[0]))


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    main(sys.argv[1])
