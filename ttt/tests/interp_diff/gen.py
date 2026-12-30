import random, sys, os
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'recompiler'))
import mips, emitter

DEST = list(range(1, 16)) + list(range(17, 25))      # no s0(16), s7(23 used as saved ra -> allowed? keep out), sp, ra
DEST = [r for r in DEST if r not in (16, 23)]
SRC = list(range(0, 16)) + list(range(17, 31))
BASE = 16
random.seed(int(sys.argv[1]) if len(sys.argv) > 1 else 1)
NPROG = int(sys.argv[2]) if len(sys.argv) > 2 else 200

def R(rs, rt, rd, sa, fn, op=0): return (op << 26) | (rs << 21) | (rt << 16) | (rd << 11) | (sa << 6) | fn
def I(op, rs, rt, imm): return (op << 26) | (rs << 21) | (rt << 16) | (imm & 0xFFFF)
def rd_(): return random.choice(DEST)
def rs_(): return random.choice(SRC)
def fr(): return random.randrange(32)
NOP = 0

def vfpu_basic():
    c = random.randrange(8)
    vt = random.randrange(128)
    off = random.randrange(0, 0x3E0, 4)
    if c == 0: return (0x32 << 26) | (BASE << 21) | ((vt & 31) << 16) | off | ((vt >> 5) & 3)
    if c == 1: return (0x3A << 26) | (BASE << 21) | ((vt & 31) << 16) | off | ((vt >> 5) & 3)
    if c == 2: return (0x36 << 26) | (BASE << 21) | ((vt & 31) << 16) | off | ((vt >> 5) & 1)
    if c == 3: return (0x3E << 26) | (BASE << 21) | ((vt & 31) << 16) | (off & ~3) | ((vt >> 5) & 1) | (2 if random.random() < .3 else 0)
    imm = random.randrange(256) if random.random() < .3 else random.randrange(128 + 16)
    if c in (4, 5): return (0x12 << 26) | (3 << 21) | (rd_() << 16) | imm
    return (0x12 << 26) | (7 << 21) | (rs_() << 16) | imm

def basic():
    k = random.randrange(100)
    if k < 22:
        fn = random.choice([0x20,0x21,0x22,0x23,0x24,0x25,0x26,0x27,0x2A,0x2B,0x2C,0x2D,0x0A,0x0B])
        return R(rs_(), rs_(), rd_(), 0, fn)
    if k < 30:
        c = random.randrange(8)
        if c == 0: return R(0, rs_(), rd_(), random.randrange(32), 0)
        if c == 1: return R(0, rs_(), rd_(), random.randrange(32), 2)
        if c == 2: return R(0, rs_(), rd_(), random.randrange(32), 3)
        if c == 3: return R(1, rs_(), rd_(), random.randrange(32), 2)
        if c == 4: return R(rs_(), rs_(), rd_(), 0, 4)
        if c == 5: return R(rs_(), rs_(), rd_(), 0, 6)
        if c == 6: return R(rs_(), rs_(), rd_(), 0, 7)
        return R(rs_(), rs_(), rd_(), 1, 6)
    if k < 38:
        c = random.randrange(5)
        if c == 0: return R(rs_(), rs_(), 0, 0, random.choice([0x18,0x19,0x1A,0x1B,0x1C,0x1D,0x2E,0x2F]))
        if c == 1: return R(0, 0, rd_(), 0, random.choice([0x10, 0x12]))
        if c == 2: return R(rs_(), 0, 0, 0, random.choice([0x11, 0x13]))
        return R(rs_(), 0, rd_(), 0, random.choice([0x16, 0x17]))
    if k < 52:
        op = random.choice([8,9,0xA,0xB,0xC,0xD,0xE])
        return I(op, rs_(), rd_(), random.randrange(65536))
    if k < 54: return I(0xF, 0, rd_(), random.randrange(65536))
    if k < 60:
        pos = random.randrange(32)
        if random.random() < .5:
            size = random.randrange(1, 33 - pos)
            return (0x1F << 26) | (rs_() << 21) | (rd_() << 16) | ((size - 1) << 11) | (pos << 6) | 0
        size = random.randrange(1, 33 - pos)
        return (0x1F << 26) | (rs_() << 21) | (rd_() << 16) | ((pos + size - 1) << 11) | (pos << 6) | 4
    if k < 64:
        code = random.choice([2, 3, 0x10, 0x14, 0x18])
        return (0x1F << 26) | (0 << 21) | (rs_() << 16) | (rd_() << 11) | (code << 6) | 0x20
    if k < 80:
        if random.random() < .55:
            op = random.choice([0x20,0x21,0x22,0x23,0x24,0x25,0x26])
            return I(op, BASE, rd_(), random.randrange(0, 0x3F0))
        op = random.choice([0x28,0x29,0x2A,0x2B,0x2E])
        return I(op, BASE, rs_(), random.randrange(0, 0x3F0))
    if k >= 95:
        return vfpu_basic()
    # FPU
    c = random.randrange(10)
    if c == 0: return R(0, rd_(), fr(), 0, 0, 0x11)                      # mfc1 rt, fs
    if c == 1: return R(4, rs_(), fr(), 0, 0, 0x11)                      # mtc1
    if c == 2: return R(2, rd_(), 31, 0, 0, 0x11)                        # cfc1 rt, fcr31
    if c == 3: return R(6, rs_(), 31, 0, 0, 0x11)                        # ctc1
    if c == 4: return I(0x31, BASE, fr(), random.randrange(0, 0x3F0) & ~3)
    if c == 5: return I(0x39, BASE, fr(), random.randrange(0, 0x3F0) & ~3)
    if c == 6: return R(0x10, fr(), fr(), fr(), random.choice([0,1,2,3]), 0x11)
    if c == 7: return R(0x10, 0 if random.random()<.5 else fr(), fr(), fr(), random.choice([4,5,6,7,0xC,0xD,0xE,0xF,0x24]), 0x11) if False else R(0x10, 0, fr(), fr(), random.choice([4,5,6,7,0xC,0xD,0xE,0xF,0x24]), 0x11)
    if c == 8: return R(0x10, fr(), fr(), 0, random.randrange(0x30, 0x40), 0x11)
    return R(0x14, 0, fr(), fr(), 0x20, 0x11)                             # cvt.s.w fd=sa, fs=rd

def branch_word(offw):
    k = random.randrange(13)
    off = offw & 0xFFFF
    if k == 0: return I(4, rs_(), rs_(), off)
    if k == 1: return I(5, rs_(), rs_(), off)
    if k == 2: return I(6, rs_(), 0, off)
    if k == 3: return I(7, rs_(), 0, off)
    if k == 4: return I(0x14, rs_(), rs_(), off)
    if k == 5: return I(0x15, rs_(), rs_(), off)
    if k == 6: return I(0x16, rs_(), 0, off)
    if k == 7: return I(0x17, rs_(), 0, off)
    if k == 8: return I(1, rs_(), random.choice([0,1,2,3]), off)
    return I(0x11, 8, random.choice([0,1,2,3]), off)  # bc1f/t(l)

class Img:
    def __init__(self, words): self.w = words   # addr -> word
    def es_codigo(self, a): return a in self.w
    def u32(self, a): return self.w.get(a)
    def tabla(self, pc, r): return None

def build_program(k):
    A = 0x08810000 + k * 0x2000
    B = A + 0x1000
    ASTUB = 0x08800100
    words = {}
    # leaf B
    pc = B
    n = random.randrange(3, 12)
    for _ in range(n):
        words[pc] = basic(); pc += 4
    words[pc] = R(31, 0, 0, 0, 8); pc += 4            # jr ra
    words[pc] = basic(); pc += 4                       # delay
    # main A: units
    units = []     # each: list of words (1 or 2 words, plus kind)
    nu = random.randrange(15, 60)
    internal_pos = random.randrange(nu) if random.random() < .5 else -1
    seq = []
    for u in range(nu):
        r = random.random()
        if u == internal_pos: seq.append(('bal',))
        elif r < .62: seq.append(('b',))
        elif r < .80: seq.append(('br',))
        elif r < .86: seq.append(('j',))
        elif r < .92: seq.append(('jal',))
        elif r < .96: seq.append(('jalr',))
        else: seq.append(('stub',))
    # sizes
    size = {'b': 1, 'br': 2, 'j': 2, 'jal': 2, 'jalr': 5, 'stub': 2, 'bal': 2}
    pos = []
    p = A + 4 * 1     # first word: move s7, ra
    for s in seq:
        pos.append(p); p += 4 * size[s[0] if s[0] in size else 'b']
    # tail: epilogue
    end = p
    words[A] = R(31, 0, 23, 0, 0x21)                  # addu s7, ra, zero
    for i, s in enumerate(seq):
        p = pos[i]
        nxt = pos[i + 1] if i + 1 < len(seq) else end
        kind = s[0]
        if kind == 'b':
            words[p] = basic()
        elif kind == 'br':
            tgt_i = random.randrange(i + 1, len(seq) + 1)
            tgt = pos[tgt_i] if tgt_i < len(seq) else end
            words[p] = branch_word((tgt - (p + 4)) // 4)
            words[p + 4] = basic()
        elif kind == 'j':
            tgt_i = random.randrange(i + 1, len(seq) + 1)
            tgt = pos[tgt_i] if tgt_i < len(seq) else end
            words[p] = (2 << 26) | ((tgt >> 2) & 0x3FFFFFF)
            words[p + 4] = basic()
        elif kind == 'jal':
            words[p] = (3 << 26) | ((B >> 2) & 0x3FFFFFF)
            words[p + 4] = basic()
        elif kind == 'jalr':
            words[p] = I(0xF, 0, 24, B >> 16)
            words[p + 4] = I(0xD, 24, 24, B & 0xFFFF)
            words[p + 8] = R(24, 0, 31, 0, 9)
            words[p + 12] = basic()
            words[p + 16] = NOP
        elif kind == 'stub':
            words[p] = (3 << 26) | ((ASTUB >> 2) & 0x3FFFFFF)
            words[p + 4] = basic()
        elif kind == 'bal':
            # bgezal zero -> L ; placed after the end
            words[p] = None   # patched below
            words[p + 4] = NOP
    # epilogue: jr ra with delay restoring ra, then extra block for internal calls
    words[end] = R(31, 0, 0, 0, 8)
    words[end + 4] = R(23, 0, 31, 0, 0x21)            # addu ra, s7, zero
    q = end + 8
    for i, s in enumerate(seq):
        if s[0] == 'bal':
            L = q
            words[L] = basic(); words[L + 4] = basic()
            words[L + 8] = R(31, 0, 0, 0, 8); words[L + 12] = basic()
            q = L + 16
            p = pos[i]
            words[p] = I(1, 0, 0x11, (L - (p + 4)) // 4)    # bgezal zero, L
    return A, B, words

progs = []
allw = {}
for k in range(NPROG):
    A, B, w = build_program(k)
    progs.append((A, B))
    for a, v in w.items():
        if v is None: raise SystemExit('unpatched %x' % a)
    allw.update(w)

img = Img(allw)
out = ['#include "psp.h"', '#include "cpu/vfpu_exec.h"', 'uint32_t psp_half(uint32_t,uint32_t,uint32_t);', 'int psp_fps60();']
known = set(b for _, b in progs)
fns = []
for A, B in progs:
    for a in (A, B):
        f = emitter.Funcion(img, a, known, None, {0x08800100: 7}, (), (), (), False)
        fns.append((a, f))
for a, f in fns: out.append('void f_%08X(Ctx& c);' % a)
for a, f in fns: out += f.emitir() + ['']
out.append('struct EmEnt { uint32_t a; void (*f)(Ctx&); };')
out.append('extern const EmEnt EM[] = {')
for a, f in fns: out.append('  {0x%08Xu, f_%08X},' % (a, a))
out.append('};\nextern const int EM_N = %d;' % len(fns))
out.append('extern const uint32_t CODE[] = {')
for a in sorted(allw): out.append('  0x%08Xu, 0x%08Xu,' % (a, allw[a]))
out.append('};\nextern const int CODE_N = %d;' % len(allw))
out.append('extern const uint32_t PROGS[] = {' + ','.join('0x%08Xu' % a for a, _ in progs) + '};\nextern const int PROGS_N = %d;' % len(progs))
open('emitted.cpp', 'w').write('\n'.join(out) + '\n')
