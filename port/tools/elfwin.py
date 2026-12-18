"""The game's data tables as assembly for the Android build (ELF shared library, window memory model).

A pointer in a table (`.long Symbol`, `.long Symbol + k`) is a game address: the low 32 bits of the address the symbol
gets, since the window starts on a 4 GB boundary. A shared library cannot express that as a relocation, so the slot is
left 0 and listed in the section bt3_fix as (slot, target); the port fills the slots at start (port/src/plat_mem.c)."""
import re
from macwin import ABS  # symbols at fixed game addresses (GNU ld --defsym in the PC builds)

POINTER = re.compile(r"^(\s*)\.long\s+([A-Za-z_][\w.$]*)\s*(?:([+-])\s*(\w+))?\s*$", re.M)

def asm(text):
    fixes = []
    def pointer(m):
        k = f" {m.group(3)} {m.group(4)}" if m.group(3) else ""
        if m.group(2) in ABS:
            return f"{m.group(1)}.long {ABS[m.group(2)]:#x}{k}"
        label = f".Lbt3fix{len(fixes)}"
        fixes.append(f"    .quad {label}\n    .quad {m.group(2)}{k}\n")
        return f"{label}:\n{m.group(1)}.long 0"
    out = POINTER.sub(pointer, text)
    if fixes:
        out += '\n.section bt3_fix,"aw",%progbits\n.p2align 3\n' + "".join(fixes)
    return out
