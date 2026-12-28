#!/usr/bin/env python3
"""Finishes a program built from the blank data tables (port/data, see make_skeleton.py): writes the list of
where every value of those tables comes from on the user's disc, which the program reads at start.

    port/tools/make_dat.py [--exe <program>] [--out <folder>]
        -> the program marked as one that needs its list, and next to it <program>.dat:
           (address in the program, source file, offset in it, length) for every `.space` run of port/data/*.s,
           and the checksum of port/data/index.txt. link.py runs this by itself after linking such a program.

No disc is needed for this: the addresses come from the linker's map, the rest from port/data. (the former strip_data.py did
the same for a program that was built WITH the tables' values, by comparing it with the disc.)"""
import argparse, pathlib, re, struct, subprocess, sys
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import toolchain
from toolchain import ROOT

def elf_info(image, exe):
    """Android: lld's map places the tables (game address = 0x20000000 + address in the library); where in the file
    gPortDataStripped lies."""
    placed = {}
    for l in open(str(exe) + ".map"):
        m = re.match(r"^\s*([0-9a-f]+)\s+[0-9a-f]+\s+([0-9a-f]+)\s+\d+\s+\S*obj_data\w*/(\S+)\.o:\(\.data\)\s*$", l)
        if m and int(m.group(2), 16):
            placed[m.group(3)] = (0x20000000 + int(m.group(1), 16), int(m.group(2), 16))
    flag = next((int(l.split()[0], 16) for l in subprocess.run([toolchain.llvm("llvm-nm"), str(exe)], capture_output=True, text=True).stdout.splitlines()
                 if l.endswith(" gPortDataStripped")), None)
    phoff, = struct.unpack_from("<Q", image, 32)
    phsize, phnum = struct.unpack_from("<HH", image, 54)
    for k in range(phnum):
        kind, _, off, va, _, filesz = struct.unpack_from("<IIQQQQ", image, phoff + k * phsize)
        if kind == 1 and flag is not None and va <= flag < va + filesz:
            return placed, off + flag - va
    return placed, None

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", default=str(toolchain.EXE))
    ap.add_argument("--out", default=None, help="folder for bt3 + bt3.dat; without it the program is marked in place and gets <program>.dat next to it")
    a = ap.parse_args()
    exe = pathlib.Path(a.exe)
    image = bytearray(exe.read_bytes())
    where, checksum = {}, None
    for l in (ROOT / "port/data/index.txt").read_text().splitlines():
        p = l.split()
        if len(p) == 3 and not l.startswith("#"):
            where[p[0]] = (int(p[1]), int(p[2], 16))
        elif len(p) == 2 and p[0] == "checksum":
            checksum = int(p[1], 16)
    placed, flag_off = elf_info(image, exe)
    records = []
    for name in sorted(where):
        if name not in placed:
            raise SystemExit(f"{name}: not in {exe.name}.map (was the program built from port/data?)")
        which, so = where[name]
        start, size = placed[name]
        off = 0
        for l in (ROOT / "port/data" / (name + ".s")).read_text().splitlines():
            p = l.split()
            if not p or p[0].startswith("#"):
                continue
            if p[0] == ".space":
                records.append((start + off, which, so + off, int(p[1])))
                off += int(p[1])
            elif p[0] == ".zero":
                off += int(p[1])
            elif p[0] == ".long":
                off += 4
        if not off <= size < off + 16:  # (an object's section is padded to its alignment)
            raise SystemExit(f"{name}: {off} bytes in port/data, {size} in the program")
    # the mark that this program does not work without its list (gPortDataStripped, plat_mem.c)
    off = flag_off
    if off is None:
        raise SystemExit("gPortDataStripped not found in the program's data")
    image[off:off + 4] = struct.pack("<I", 1)
    if a.out is None:  # in place: libbt3.so + libbt3.so.dat
        prog, dat = exe, pathlib.Path(str(exe) + ".dat")
    else:
        out = pathlib.Path(a.out)
        out.mkdir(parents=True, exist_ok=True)
        prog = out / "bt3"
        dat = out / "bt3.dat"
    prog.write_bytes(image)
    prog.chmod(0o755)
    dat.write_bytes(struct.pack("<4sIQ", b"BT3D", len(records), checksum) + b"".join(struct.pack("<IIII", *r) for r in records))
    print(f"{len(placed)} tables, {sum(r[3] for r in records)} bytes to fetch from the disc in {len(records)} runs; {dat.relative_to(ROOT) if dat.is_relative_to(ROOT) else dat}")

main()
