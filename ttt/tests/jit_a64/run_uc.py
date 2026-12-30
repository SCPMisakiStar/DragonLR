import struct, sys
from unicorn import *
from unicorn.arm64_const import *
fn = sys.argv[1]
d = open(fn, 'rb').read(); o = 0
def u32():
    global o; v = struct.unpack_from('<I', d, o)[0]; o += 4; return v
def blob(n):
    global o; b = d[o:o+n]; o += n; return b
CTXSZ = u32(); N = u32()
CTX, MEM, STK, CODE, STUB, RETA, FLAG = 0x20000000, 0x10000000, 0x30000000, 0x40000000, 0x50000000, 0x60000000, 0x70000000
MASK = 0x0FFFFFFF; DATA = 0x09000000
bad = 0; blocks_run = 0; frames = 0; helpers_run = 0
for cs in range(N):
    c0 = blob(CTXSZ); d0 = blob(0x1000); c1 = blob(CTXSZ); d1 = blob(0x1000)
    base = u32(); sent = u32(); nb = u32()
    blk = {}
    code = bytearray()
    for _ in range(nb):
        pc, nw, nins, fr = struct.unpack_from('<IIII', d, o); o += 16
        blk[pc] = (len(code), nw, nins, fr); code += blob(nw * 4)
    nh = u32(); ht = {}
    for _ in range(nh):
        p, w = struct.unpack_from('<QI', d, o); o += 12; ht[p] = w
    mu = Uc(UC_ARCH_ARM64, UC_MODE_ARM)
    mu.mem_map(CTX, 0x1000); mu.mem_map(MEM + DATA, 0x2000); mu.mem_map(STK, 0x1000)
    mu.mem_map(CODE, 0x100000); mu.mem_map(STUB, 0x1000); mu.mem_map(RETA, 0x1000); mu.mem_map(FLAG, 0x1000)
    mu.mem_write(STUB, struct.pack('<I', 0xD65F03C0)); mu.mem_write(RETA, struct.pack('<I', 0xD503201F))
    mu.mem_write(CODE, bytes(code)); mu.mem_write(CTX, c0); mu.mem_write(MEM + DATA, d0)
    def hook(uc, addr, size, ud):
        global helpers_run
        x0 = uc.reg_read(UC_ARM64_REG_X0); x1 = uc.reg_read(UC_ARM64_REG_X1)
        assert x0 == CTX, 'helper x0=%x' % x0
        w = ht[x1]; fnc = w & 0x3F; rs = (w >> 21) & 31; rd = (w >> 11) & 31
        def rr(i): return struct.unpack('<I', uc.mem_read(CTX + 4 * i, 4))[0]
        def wr(off, v): uc.mem_write(CTX + off, struct.pack('<I', v))
        if fnc == 0x11: wr(128, rr(rs))
        elif fnc == 0x13: wr(132, rr(rs))
        elif fnc == 0x10:
            if rd: wr(4 * rd, struct.unpack('<I', uc.mem_read(CTX + 128, 4))[0])
        elif fnc == 0x12:
            if rd: wr(4 * rd, struct.unpack('<I', uc.mem_read(CTX + 132, 4))[0])
        else: raise Exception('helper desconocido %08x' % w)
        helpers_run += 1
    mu.hook_add(UC_HOOK_CODE, hook, begin=STUB, end=STUB)
    stflag = (cs % 4 == 1); mu.mem_write(FLAG, b'\x01' if stflag else b'\x00'); bails = 0
    wh = []
    def wrhook(uc, access, address, size, value, ud): wh.append(address)
    if stflag: mu.hook_add(UC_HOOK_MEM_WRITE, wrhook, begin=MEM + DATA, end=MEM + DATA + 0x1FFF)
    pc = base; steps = 0; err = None
    while pc != sent:
        if pc not in blk or steps > 200: err = 'sin bloque en %08x' % pc; break
        off, nw, nins, fr = blk[pc]
        mu.reg_write(UC_ARM64_REG_X0, CTX); mu.reg_write(UC_ARM64_REG_X1, MEM); mu.reg_write(UC_ARM64_REG_X2, MASK)
        mu.reg_write(UC_ARM64_REG_SP, STK + 0x800); mu.reg_write(UC_ARM64_REG_X30, RETA)
        for r, v in ((UC_ARM64_REG_X19, 0x1111), (UC_ARM64_REG_X20, 0x2222), (UC_ARM64_REG_X21, 0x3333), (UC_ARM64_REG_X29, 0x4444)): mu.reg_write(r, v)
        try: mu.emu_start(CODE + off, RETA)
        except UcError as e: err = 'unicorn %s en bloque %08x' % (e, pc); break
        for r, v in ((UC_ARM64_REG_X19, 0x1111), (UC_ARM64_REG_X20, 0x2222), (UC_ARM64_REG_X21, 0x3333), (UC_ARM64_REG_X29, 0x4444)):
            if mu.reg_read(r) != v: err = 'registro callee-saved roto en bloque %08x' % pc
        if mu.reg_read(UC_ARM64_REG_SP) != STK + 0x800: err = 'sp roto en bloque %08x' % pc
        pc = mu.reg_read(UC_ARM64_REG_X0) & 0xFFFFFFFE; steps += 1
        if stflag:
            if wh: err = 'escritura con psp_st_on activo (sin salida del bloque)'
            mu.mem_write(FLAG, b'\x00'); stflag = False; wh.clear()   # la ruta lenta ejecutaria esa escritura; mock: mismo resultado
        blocks_run += 1; frames += fr
        if err: break
    if not err:
        got = bytes(mu.mem_read(CTX, 265)); exp = c1[:265]
        gd = bytes(mu.mem_read(MEM + DATA, 0x1000))
        if got != exp:
            diffs = [i for i in range(265) if got[i] != exp[i]]
            err = 'ctx distinto en offsets %s' % diffs[:8]
        elif gd != d1: err = 'memoria distinta'
    if err:
        bad += 1
        if bad <= 6: print('caso', cs, err)
print('casos %d, malos %d, bloques ejecutados %d (con marco %d), llamadas a ayudante %d' % (N, bad, blocks_run, frames, helpers_run))
sys.exit(1 if bad else 0)
