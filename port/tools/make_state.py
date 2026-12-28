#!/usr/bin/env python3
"""Writes <program>.mem: where the GAME's own variables lie in the linked program.

The game's memory is its heap, the scratchpad and its global variables. The first two are fixed regions; the
globals are spread through the program's .data and .bss between the port's own (the renderer's buffers, caches,
counters), which are not game state. This reads the linker's map and lists the address ranges that come from the
game's objects (everything in the object folder except the port's gs_* and C++ files and some of its pc_* files,
see PORT_STATE; plus the data tables),
merged where they touch. port/src/gs/state.c reads the list: it is what a checksum of the game state covers, and
later what saving and restoring the state copies.

Usage: port/tools/make_state.py  (run by link.py after a successful link; BT3_CC selects the build as everywhere)"""
import bisect, itertools, pathlib, re, sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from toolchain import OBJ, DATA, EXE

PORT_STATE = {"headless", "mathf_pc", "plat_file", "plat_libm", "plat_mc", "plat_mem", "plat_sndstate", "plat_stub", "plat_sys", "softfloat_ps2",
              "vu0_a", "vu0_b", "gs_marker"}
WRITABLE = (".data", ".bss", ".sdata", ".sbss", ".ldata", ".lbss", ".tbss", ".tdata")

def is_game(obj):
    p = pathlib.Path(obj.split("(")[0])
    if p.parent == DATA:
        return True
    if p.parent != OBJ or p.name.startswith(("gs_", "cxx_", "ui", "imgui")):
        return False
    if p.name.startswith("pc_"):
        # the port's own files: those whose variables are part of what the game goes through (the vector unit's
        # registers and the C library generator, the memory, file and memory card layers, the start of a battle),
        # not the ones that only show or configure (crash report, movies, settings, the GS glue)
        return p.stem[3:] in PORT_STATE
    return True

def lld_map(text):
    """lld's map (the Android build): "VMA LMA Size Align  object:(section)" lines. Addresses
    become game addresses: the library is loaded 0x20000000 into the window."""
    ranges, others, marks = [], [], {}
    out = None
    for l in text.splitlines():
        m = re.match(r"^\s*([0-9a-f]+)\s+([0-9a-f]+)\s+([0-9a-f]+)\s+\d+ ( *)(.*)$", l)
        if not m:
            continue
        addr, size, depth, what = int(m.group(1), 16), int(m.group(3), 16), len(m.group(4)), m.group(5)
        if depth == 0:
            out = what  # an output section
        elif depth == 8:  # an input section
            s = re.match(r"(.*):\((.*)\)$", what)
            # Match output sections exactly: .data.rel.ro is protected read-only after relocation and must
            # never be included in snapshots that memcpy the game's writable state back into memory.
            if s and out in WRITABLE and size:
                a = 0x20000000 + addr
                (ranges if is_game(s.group(1)) else others).append((a, a + size))
        elif what in ("gPortResim", "gPortVBlanks"):
            marks[what] = 0x20000000 + addr
    return ranges, others, "".join(f"   0x{v:x} {k}\n" for k, v in marks.items())

def main():
    text = pathlib.Path(str(EXE) + ".map").read_text(errors="replace")
    ranges, others, text = lld_map(text)
    ranges.sort()
    others.sort()
    starts = [x for x, _ in others]
    reach = list(itertools.accumulate((y for _, y in others), max))  # the furthest end among the port's ranges so far
    merged = []
    for a, b in ranges:
        # Two game ranges are joined over the alignment gap between them, but not over anything of the port's
        # own that lies there (a small variable of a file that is not state sat in such a gap and was saved and
        # restored with the game: on Windows a lock's address, which then differed after a restore).
        if merged and a <= merged[-1][1] + 64 and not ((n := bisect.bisect_left(starts, a)) and reach[n - 1] > merged[-1][1]):
            merged[-1][1] = max(merged[-1][1], b)
        else:
            merged.append([a, b])
    # Which program the list belongs to: where two of its variables lie (lines "0 <address>" and "1 <address>").
    # state.c compares them with its own. A list left over from another release next to a new program (seen on
    # Windows: only the .exe was replaced) named addresses that are code in the new one, and the first restored
    # state was written over it.
    marks = []
    for k, name in enumerate(("gPortResim", "gPortVBlanks")):
        m = re.search(r"^\s+0x([0-9a-fA-F]+)\s+" + name + r"\s*$", text, re.M)
        if m is None:
            sys.exit(f"make_state: {name} is not in the map")
        marks.append(f"{k:x} {int(m.group(1), 16):x}\n")
    path = pathlib.Path(str(EXE) + ".mem")
    path.write_text("".join(marks) + "".join(f"{a:x} {b - a:x}\n" for a, b in merged))
    print(f"{path.name}: {len(merged)} ranges of game variables, {sum(b - a for a, b in merged):,} bytes")

if __name__ == "__main__":
    main()
