#include "cpu/interp.h"
#include "cpu/interp_ins.h"
#include "cpu/jit_a64.h"
#include "cpu/vfpu_exec.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <array>
#include <utility>

uint64_t interp_instr_count = 0;

// ---- marcas por direccion: un byte por palabra en 0x08800000..0x0A000000 ----------------------
static const uint32_t CODE_LO = 0x08800000u, CODE_HI = 0x0A000000u;
static uint8_t* g_flags = nullptr;
static void fast_drop(uint32_t lo, uint32_t hi);

static inline uint8_t* flag_slot(uint32_t a) {
    if (a < CODE_LO || a >= CODE_HI) return nullptr;
    return g_flags ? g_flags + ((a - CODE_LO) >> 2) : nullptr;
}
uint8_t interp_flags(uint32_t a) {
    const uint8_t* p = flag_slot(a);
    return p ? *p : 0;
}
void interp_mark(uint32_t a, uint8_t f) {
    if (!g_flags) g_flags = (uint8_t*)calloc((CODE_HI - CODE_LO) >> 2, 1);
    if (uint8_t* p = flag_slot(a)) { *p |= f; fast_drop(a & ~0xFFFu, (a & ~0xFFFu) + 0x1000u); }
}
void interp_clear() {
    fast_drop(0, 0xFFFFFFFFu);
    free(g_flags);
    g_flags = nullptr;
}

static const int MAX_WRAP = 320;
static uint32_t g_wrap_addr[MAX_WRAP];
static int g_wrap_bank[MAX_WRAP];   // -1: imagen principal; si no, indice de packfile del overlay
static int g_wrap_n = 0;
static int g_cur_bank = -1;
// El codigo de [addr, addr+len) cambio (copia, relleno o lectura de disco hacia memoria de codigo): se olvida lo predecodificado.
void interp_invalidate(uint32_t addr, uint32_t len) {
    addr &= 0x0FFFFFFFu;
    if (!len || addr >= CODE_HI || (uint64_t)addr + len <= CODE_LO) return;
    const uint64_t end = (uint64_t)addr + len;
    fast_drop(addr, end > 0xFFFFFFFFull ? 0xFFFFFFFFu : (uint32_t)end);
}
void interp_set_bank(int indice) { g_cur_bank = indice; fast_drop(PSP_BANK_VA, PSP_BANK_END); }

static int wrap_index(uint32_t a, int bank) {
    for (int i = 0; i < g_wrap_n; i++) if (g_wrap_addr[i] == a && g_wrap_bank[i] == bank) return i;
    return -1;
}

int interp_load_config(const char* txt, size_t len) {
    static const struct { const char* name; uint8_t flag; } SECT[] = {
        {"hooks", IF_HOOK}, {"wrappers", IF_WRAP}, {"halves", IF_HALF}, {"probes", IF_PROBE}, {"after", IF_AFTER}};
    int marked = 0;
    uint8_t cur = 0;
    bool ovl = false;
    size_t i = 0;
    while (i < len) {
        size_t e = i;
        while (e < len && txt[e] != '\n') e++;
        // linea sin comentario
        size_t end = i;
        while (end < e && txt[end] != '#') end++;
        const char* p = txt + i;
        const char* q = txt + end;
        while (p < q && (*p == ' ' || *p == '\t' || *p == '\r')) p++;
        if (p < q && *p == '[') {
            cur = 0;
            ovl = (size_t)(q - p) > 13 && strncmp(p + 1, "ovl_wrappers]", 13) == 0;
            for (const auto& s : SECT) {
                size_t n = strlen(s.name);
                if ((size_t)(q - p) > n + 1 && strncmp(p + 1, s.name, n) == 0 && p[1 + n] == ']') cur = s.flag;
            }
        } else if (ovl) {
            // "A_B 0xDIR 0xDIR ...": B es el indice de packfile del overlay
            const char* us = p;
            while (us < q && *us != '_' && *us != ' ') us++;
            if (us < q && *us == '_') {
                int bank = atoi(us + 1);
                const char* t = us;
                while (t < q && *t != ' ' && *t != '\t') t++;
                while (t < q) {
                    while (t < q && (*t == ' ' || *t == '\t' || *t == '\r')) t++;
                    if (t >= q) break;
                    char* ep = nullptr;
                    unsigned long v = strtoul(t, &ep, 16);
                    if (ep == t) break;
                    t = ep;
                    interp_mark((uint32_t)v, IF_OVLWRAP);
                    if (wrap_index((uint32_t)v, bank) < 0 && g_wrap_n < MAX_WRAP) { g_wrap_addr[g_wrap_n] = (uint32_t)v; g_wrap_bank[g_wrap_n++] = bank; }
                    marked++;
                }
            }
        } else if (cur) {
            while (p < q) {
                while (p < q && (*p == ' ' || *p == '\t' || *p == '\r')) p++;
                if (p >= q) break;
                char* ep = nullptr;
                unsigned long v = strtoul(p, &ep, 16);
                if (ep == p) break;
                p = ep;
                interp_mark((uint32_t)v, cur);
                if (cur == IF_WRAP && wrap_index((uint32_t)v, -1) < 0 && g_wrap_n < MAX_WRAP) { g_wrap_addr[g_wrap_n] = (uint32_t)v; g_wrap_bank[g_wrap_n++] = -1; }
                marked++;
            }
        }
        i = e + 1;
    }
    return marked;
}

// ---- ejecucion ------------------------------------------------------------------------------
static inline uint32_t sx16(uint32_t w) { return (uint32_t)(int32_t)(int16_t)(w & 0xFFFF); }
static inline uint32_t RR(const Ctx& c, int n) { return n ? c.r[n] : 0u; }
static inline void WR(Ctx& c, int n, uint32_t v) { if (n) c.r[n] = v; }

// Escritura de la imagen principal salvo la pila: regla PSP_ST (censo y reglas a 60 fps).
static inline uint32_t st_val(int size, uint32_t pc, uint32_t a, uint32_t v, int base) {
    if (pc < PSP_BANK_VA && base != 29) return PSP_ST(size, pc, a, v);
    return v;
}

uint32_t psp_half(uint32_t pc, uint32_t dir, uint32_t v);

static bool fp_cond(int cond, float a, float b) {
    switch (cond & 15) {
    case 0: return psp_cmp_f(a, b);
    case 1: return psp_cmp_un(a, b);
    case 2: return psp_cmp_eq(a, b);
    case 3: return psp_cmp_ueq(a, b);
    case 4: return psp_cmp_olt(a, b);
    case 5: return psp_cmp_ult(a, b);
    case 6: return psp_cmp_ole(a, b);
    case 7: return psp_cmp_ule(a, b);
    case 8: return psp_cmp_sf(a, b);
    case 9: return psp_cmp_ngle(a, b);
    case 10: return psp_cmp_seq(a, b);
    case 11: return psp_cmp_ngl(a, b);
    case 12: return psp_cmp_lt(a, b);
    case 13: return psp_cmp_nge(a, b);
    case 14: return psp_cmp_le(a, b);
    default: return psp_cmp_ngt(a, b);
    }
}

// Instruccion sin salto de control. Devuelve false si w es una instruccion de salto.
static inline void exec_basic(Ctx& c, uint32_t pc, uint32_t w) {
    const uint32_t op = w >> 26;
    const int rs = (w >> 21) & 31, rt = (w >> 16) & 31, rd = (w >> 11) & 31, sa = (w >> 6) & 31;
    const uint32_t fn = w & 0x3F;
    const uint32_t simm = sx16(w), imm = w & 0xFFFF;
    const uint8_t fl = (pc >= CODE_LO && pc < CODE_HI) ? interp_flags(pc) : 0;
    switch (op) {
    case 0x00:
        switch (fn) {
        case 0x00: if (rs == 0) { WR(c, rd, RR(c, rt) << sa); return; } break;
        case 0x02:
            if (rs == 0) { WR(c, rd, RR(c, rt) >> sa); return; }
            if (rs == 1) { WR(c, rd, psp_rotr(RR(c, rt), sa)); return; }
            break;
        case 0x03: if (rs == 0) { WR(c, rd, (uint32_t)((int32_t)RR(c, rt) >> sa)); return; } break;
        case 0x04: if (sa == 0) { WR(c, rd, RR(c, rt) << (RR(c, rs) & 31)); return; } break;
        case 0x06:
            if (sa == 0) { WR(c, rd, RR(c, rt) >> (RR(c, rs) & 31)); return; }
            if (sa == 1) { WR(c, rd, psp_rotr(RR(c, rt), RR(c, rs) & 31)); return; }
            break;
        case 0x07: if (sa == 0) { WR(c, rd, (uint32_t)((int32_t)RR(c, rt) >> (RR(c, rs) & 31))); return; } break;
        case 0x0A: if (RR(c, rt) == 0) WR(c, rd, RR(c, rs)); return;
        case 0x0B: if (RR(c, rt) != 0) WR(c, rd, RR(c, rs)); return;
        case 0x0C: psp_syscall(c, (w >> 6) & 0xFFFFF); return;
        case 0x0D: psp_break(c, (w >> 6) & 0xFFFFF); return;
        case 0x0F: return;
        case 0x10: WR(c, rd, c.hi); return;
        case 0x11: c.hi = RR(c, rs); return;
        case 0x12: WR(c, rd, c.lo); return;
        case 0x13: c.lo = RR(c, rs); return;
        case 0x16: WR(c, rd, psp_clz(RR(c, rs))); return;
        case 0x17: WR(c, rd, psp_clz(~RR(c, rs))); return;
        case 0x18: psp_mult(c, (int32_t)RR(c, rs), (int32_t)RR(c, rt)); return;
        case 0x19: psp_multu(c, RR(c, rs), RR(c, rt)); return;
        case 0x1A: psp_div(c, (int32_t)RR(c, rs), (int32_t)RR(c, rt)); return;
        case 0x1B: psp_divu(c, RR(c, rs), RR(c, rt)); return;
        case 0x1C: psp_madd(c, (int32_t)RR(c, rs), (int32_t)RR(c, rt)); return;
        case 0x1D: psp_maddu(c, RR(c, rs), RR(c, rt)); return;
        case 0x2E: psp_msub(c, (int32_t)RR(c, rs), (int32_t)RR(c, rt)); return;
        case 0x2F: psp_msubu(c, RR(c, rs), RR(c, rt)); return;
        case 0x20: case 0x21: WR(c, rd, RR(c, rs) + RR(c, rt)); return;
        case 0x22: case 0x23: WR(c, rd, RR(c, rs) - RR(c, rt)); return;
        case 0x24: WR(c, rd, RR(c, rs) & RR(c, rt)); return;
        case 0x25: WR(c, rd, RR(c, rs) | RR(c, rt)); return;
        case 0x26: WR(c, rd, RR(c, rs) ^ RR(c, rt)); return;
        case 0x27: WR(c, rd, ~(RR(c, rs) | RR(c, rt))); return;
        case 0x2A: WR(c, rd, (uint32_t)((int32_t)RR(c, rs) < (int32_t)RR(c, rt))); return;
        case 0x2B: WR(c, rd, (uint32_t)(RR(c, rs) < RR(c, rt))); return;
        case 0x2C: { int32_t a = (int32_t)RR(c, rs), b = (int32_t)RR(c, rt); WR(c, rd, (uint32_t)(a > b ? a : b)); return; }
        case 0x2D: { int32_t a = (int32_t)RR(c, rs), b = (int32_t)RR(c, rt); WR(c, rd, (uint32_t)(a < b ? a : b)); return; }
        }
        break;
    case 0x08: case 0x09: WR(c, rt, RR(c, rs) + simm); return;
    case 0x0A: WR(c, rt, (uint32_t)((int32_t)RR(c, rs) < (int32_t)simm)); return;
    case 0x0B: WR(c, rt, (uint32_t)(RR(c, rs) < simm)); return;
    case 0x0C: WR(c, rt, RR(c, rs) & imm); return;
    case 0x0D: WR(c, rt, RR(c, rs) | imm); return;
    case 0x0E: WR(c, rt, RR(c, rs) ^ imm); return;
    case 0x0F: if (rs == 0) { WR(c, rt, imm << 16); return; } break;
    case 0x10:   // mfc0 / mtc0: sin efecto
        if (rs == 0 || rs == 4) return;
        break;
    case 0x11:
        if (rs == 0) { WR(c, rt, c.f[rd].u); return; }
        if (rs == 2) { WR(c, rt, psp_cfc1(c, rd)); return; }
        if (rs == 4) { c.f[rd].u = RR(c, rt); return; }
        if (rs == 6) { psp_ctc1(c, rd, RR(c, rt)); return; }
        if (rs == 0x10) {
            const int fs = rd, ft = rt, fd = sa;
            if (fn >= 0x30 && fn <= 0x3F) { c.fcc = fp_cond((int)(fn & 15), c.f[fs].f, c.f[ft].f); return; }
            switch (fn) {
            case 0: c.f[fd].f = c.f[fs].f + c.f[ft].f; return;
            case 1: c.f[fd].f = c.f[fs].f - c.f[ft].f; return;
            case 2: c.f[fd].f = c.f[fs].f * c.f[ft].f; return;
            case 3: c.f[fd].f = c.f[fs].f / c.f[ft].f; return;
            case 4: c.f[fd].f = psp_sqrt(c.f[fs].f); return;
            case 5: c.f[fd].u = c.f[fs].u & 0x7FFFFFFFu; return;
            case 6: c.f[fd].u = c.f[fs].u; return;
            case 7: c.f[fd].u = c.f[fs].u ^ 0x80000000u; return;
            case 0xC: c.f[fd].i = psp_fcvt_R(c.f[fs].f); return;
            case 0xD: c.f[fd].i = psp_fcvt_T(c.f[fs].f); return;
            case 0xE: c.f[fd].i = psp_fcvt_C(c.f[fs].f); return;
            case 0xF: c.f[fd].i = psp_fcvt_F(c.f[fs].f); return;
            case 0x24: c.f[fd].i = psp_fcvt_N(c.f[fs].f); return;
            }
        }
        if (rs == 0x14 && fn == 0x20) { c.f[sa].f = (float)c.f[rd].i; return; }
        break;
    case 0x1C:
        if (fn == 0x24 || fn == 0x26) return;   // mfic / mtic
        break;
    case 0x1F:
        if (fn == 0) { WR(c, rt, psp_ext(RR(c, rs), sa, rd + 1)); return; }
        if (fn == 4) { WR(c, rt, psp_ins(RR(c, rt), RR(c, rs), sa, rd + 1 - sa)); return; }
        if (fn == 0x20 && rs == 0) {
            switch (sa) {
            case 2: WR(c, rd, psp_wsbh(RR(c, rt))); return;
            case 3: WR(c, rd, psp_wsbw(RR(c, rt))); return;
            case 0x10: WR(c, rd, (uint32_t)(int8_t)RR(c, rt)); return;
            case 0x14: WR(c, rd, psp_bitrev(RR(c, rt))); return;
            case 0x18: WR(c, rd, (uint32_t)(int16_t)RR(c, rt)); return;
            }
        }
        break;
    case 0x20: WR(c, rt, (uint32_t)(int8_t)psp_l8(RR(c, rs) + simm)); return;
    case 0x21: WR(c, rt, (uint32_t)(int16_t)psp_l16(RR(c, rs) + simm)); return;
    case 0x22: WR(c, rt, psp_lwl(RR(c, rt), RR(c, rs) + simm)); return;
    case 0x23: WR(c, rt, psp_l32(RR(c, rs) + simm)); return;
    case 0x24: WR(c, rt, (uint32_t)psp_l8(RR(c, rs) + simm)); return;
    case 0x25: WR(c, rt, (uint32_t)psp_l16(RR(c, rs) + simm)); return;
    case 0x26: WR(c, rt, psp_lwr(RR(c, rt), RR(c, rs) + simm)); return;
    case 0x28: { uint32_t a = RR(c, rs) + simm; psp_s8(a, st_val(1, pc, a, RR(c, rt), rs)); return; }
    case 0x29: { uint32_t a = RR(c, rs) + simm; psp_s16(a, st_val(2, pc, a, RR(c, rt), rs)); return; }
    case 0x2A: psp_swl(RR(c, rs) + simm, RR(c, rt)); return;
    case 0x2B: { uint32_t a = RR(c, rs) + simm; psp_s32(a, st_val(4, pc, a, RR(c, rt), rs)); return; }
    case 0x2E: psp_swr(RR(c, rs) + simm, RR(c, rt)); return;
    case 0x2F: return;   // cache
    case 0x31: c.f[rt].u = psp_l32(RR(c, rs) + simm); return;
    case 0x39: {
        uint32_t a = RR(c, rs) + simm, v = c.f[rt].u;
        if ((fl & IF_HALF) && pc < PSP_BANK_VA) v = psp_half(pc, a, v);
        psp_s32(a, st_val(4, pc, a, v, rs));
        return;
    }
    }
    // todo lo demas (VFPU y no decodificado) como PSP_VFX del emisor
    psp_vfpu(c, pc, w);
}

static inline void after_hook(Ctx& c, uint32_t pc) {
    if (pc >= CODE_LO && pc < CODE_HI && (interp_flags(pc) & IF_AFTER)) psp_after(pc, c);
}

// ---- ruta rapida: instrucciones simples predecodificadas -----------------------------------------
// Cada palabra de codigo se decodifica una sola vez (por paginas de 1024 instrucciones, a demanda) a un registro con el
// "tipo" ya resuelto y los campos extraidos; las instrucciones sin salto ni marca se ejecutan en un bucle cerrado sin volver
// a decodificar ni consultar marcas. Todo lo demas (saltos, VFPU, syscall, y cualquier direccion con sonda/after/half) es K_SLOW
// y lo ejecuta el bucle general de interp_exec, que mantiene la semantica exacta. TTT_INTERP_FAST=0 la desactiva.
static const uint32_t FAST_PAGE_INS = 1024;
static Ins* g_pages[(CODE_HI - CODE_LO) >> 12];
// JIT (TTT_JIT=1, solo ARM64): bloques por instruccion de cada pagina, descartados junto con la pagina.
static JitBlock* g_jt[(CODE_HI - CODE_LO) >> 12];
static int g_jit = 0;                        // 1 solo si TTT_JIT=1 y hay JIT para esta arquitectura (se decide en interp_exec)
static uint32_t g_jit_hot = 16;              // visitas a una cabeza de bloque antes de traducirla
static bool g_jit_flush = false;             // arena llena: vaciar en el siguiente punto seguro
static uint64_t g_jst[5];                    // estadisticas: bloques traducidos, ejecuciones, instrucciones MIPS en JIT, salidas anticipadas, vaciados
static uint32_t g_jit_pg = 0;                // pagina del bloque que se esta traduciendo (los bloques no cruzan paginas)
static int g_fast = -1;

static void fast_drop(uint32_t lo, uint32_t hi) {   // olvida las paginas que tocan [lo, hi)
    if (hi <= CODE_LO || lo >= CODE_HI) return;
    if (lo < CODE_LO) lo = CODE_LO;
    if (hi > CODE_HI) hi = CODE_HI;
    for (uint32_t pg = (lo - CODE_LO) >> 12; pg <= (hi - 1 - CODE_LO) >> 12; pg++) { free(g_pages[pg]); g_pages[pg] = nullptr; free(g_jt[pg]); g_jt[pg] = nullptr; }
}

static void decode_ins(Ins& o, uint32_t pc, uint32_t w) {
    const uint32_t op = w >> 26, fn = w & 0x3F, imm = w & 0xFFFF, simm = sx16(w);
    const int rs = (w >> 21) & 31, rt = (w >> 16) & 31, rd = (w >> 11) & 31, sa = (w >> 6) & 31;
    o.rs = (uint8_t)rs; o.rt = (uint8_t)rt; o.rd = (uint8_t)rd; o.sa = (uint8_t)sa; o.pc = pc; o.imm = simm; o.st = 0; o.pad = 0;
    uint8_t k = K_SLOW;
    const uint8_t fl = interp_flags(pc);
    if (!(fl & (IF_PROBE | IF_AFTER | IF_HALF))) {
        auto alu = [&](uint8_t kk) { k = rd ? kk : (uint8_t)K_NOP; };   // escribe rd
        auto ali = [&](uint8_t kk) { k = rt ? kk : (uint8_t)K_NOP; };   // escribe rt
        switch (op) {
        case 0x00:
            switch (fn) {
            case 0x00: if (rs == 0) alu(K_SLL); break;
            case 0x02: if (rs == 0) alu(K_SRL); else if (rs == 1) alu(K_ROTR); break;
            case 0x03: if (rs == 0) alu(K_SRA); break;
            case 0x04: if (sa == 0) alu(K_SLLV); break;
            case 0x06: if (sa == 0) alu(K_SRLV); else if (sa == 1) alu(K_ROTRV); break;
            case 0x07: if (sa == 0) alu(K_SRAV); break;
            case 0x0A: alu(K_MOVZ); break;
            case 0x0B: alu(K_MOVN); break;
            case 0x08: if (rs == 31) k = K_JRRA; break;
            case 0x09: k = K_JALR; break;
            case 0x0F: k = K_NOP; break;
            case 0x10: alu(K_MFHI); break;
            case 0x11: k = K_MTHI; break;
            case 0x12: alu(K_MFLO); break;
            case 0x13: k = K_MTLO; break;
            case 0x16: alu(K_CLZ); break;
            case 0x17: alu(K_CLO); break;
            case 0x18: k = K_MULT; break;
            case 0x19: k = K_MULTU; break;
            case 0x1A: k = K_DIV; break;
            case 0x1B: k = K_DIVU; break;
            case 0x1C: k = K_MADD; break;
            case 0x1D: k = K_MADDU; break;
            case 0x2E: k = K_MSUB; break;
            case 0x2F: k = K_MSUBU; break;
            case 0x20: case 0x21: alu(K_ADD); break;
            case 0x22: case 0x23: alu(K_SUB); break;
            case 0x24: alu(K_AND); break;
            case 0x25: alu(K_OR); break;
            case 0x26: alu(K_XOR); break;
            case 0x27: alu(K_NOR); break;
            case 0x2A: alu(K_SLT); break;
            case 0x2B: alu(K_SLTU); break;
            case 0x2C: alu(K_MAX); break;
            case 0x2D: alu(K_MIN); break;
            }
            break;
        case 0x04: k = K_BEQ; o.imm = pc + 4 + (simm << 2); break;
        case 0x05: k = K_BNE; o.imm = pc + 4 + (simm << 2); break;
        case 0x06: if (rt == 0) { k = K_BLEZ; o.imm = pc + 4 + (simm << 2); } break;
        case 0x07: if (rt == 0) { k = K_BGTZ; o.imm = pc + 4 + (simm << 2); } break;
        case 0x14: k = K_BEQ; o.st = 1; o.imm = pc + 4 + (simm << 2); break;
        case 0x15: k = K_BNE; o.st = 1; o.imm = pc + 4 + (simm << 2); break;
        case 0x16: if (rt == 0) { k = K_BLEZ; o.st = 1; o.imm = pc + 4 + (simm << 2); } break;
        case 0x17: if (rt == 0) { k = K_BGTZ; o.st = 1; o.imm = pc + 4 + (simm << 2); } break;
        case 0x01:
            if (rt <= 3) { k = (rt & 1) ? K_BGEZ : K_BLTZ; o.st = (rt & 2) ? 1 : 0; o.imm = pc + 4 + (simm << 2); }
            break;
        case 0x02: case 0x03: {
            const uint32_t tgt = ((pc + 4) & 0xF0000000u) | ((w & 0x3FFFFFFu) << 2);
            if (!(interp_flags(tgt) & (IF_HOOK | IF_WRAP | IF_OVLWRAP)) || op == 0x03) { k = op == 0x02 ? K_J : K_JAL; o.imm = tgt; }
            break;
        }
        case 0x08: case 0x09: ali(K_ADDI); break;
        case 0x0A: ali(K_SLTI); break;
        case 0x0B: ali(K_SLTIU); break;
        case 0x0C: ali(K_ANDI); o.imm = imm; break;
        case 0x0D: ali(K_ORI); o.imm = imm; break;
        case 0x0E: ali(K_XORI); o.imm = imm; break;
        case 0x0F: if (rs == 0) { ali(K_LUI); o.imm = imm << 16; } break;
        case 0x10: if (rs == 0 || rs == 4) k = K_NOP; break;
        case 0x11:
            if (rs == 0) { if (rt) k = K_MFC1; else k = K_NOP; }
            else if (rs == 2) k = K_CFC1;
            else if (rs == 4) k = K_MTC1;
            else if (rs == 6) k = K_CTC1;
            else if (rs == 8) { k = K_BC1; o.st = (rt & 2) ? 1 : 0; o.sa = rt & 1; o.imm = pc + 4 + (simm << 2); }
            else if (rs == 0x10) {
                if (fn >= 0x30 && fn <= 0x3F) { k = K_FCMP; o.imm = fn & 15; }
                else switch (fn) {
                case 0: k = K_FADD; break; case 1: k = K_FSUB; break; case 2: k = K_FMUL; break; case 3: k = K_FDIV; break;
                case 4: k = K_FSQRT; break; case 5: k = K_FABS; break; case 6: k = K_FMOV; break; case 7: k = K_FNEG; break;
                case 0xC: k = K_CVTR; break; case 0xD: k = K_CVTT; break; case 0xE: k = K_CVTC; break; case 0xF: k = K_CVTF; break;
                case 0x24: k = K_CVTN; break;
                }
            } else if (rs == 0x14 && fn == 0x20) k = K_CVTSW;
            break;
        case 0x1C: if (fn == 0x24 || fn == 0x26) k = K_NOP; break;
        case 0x1F:
            if (fn == 0) { ali(K_EXT); }
            else if (fn == 4) { ali(K_INS); }
            else if (fn == 0x20 && rs == 0) switch (sa) {
                case 2: alu(K_WSBH); break; case 3: alu(K_WSBW); break; case 0x10: alu(K_SEB); break;
                case 0x14: alu(K_BITREV); break; case 0x18: alu(K_SEH); break;
            }
            break;
        // cargas: con rt == 0 siguen en la ruta lenta (el acceso puede tener efectos de diagnostico)
        case 0x20: if (rt) k = K_LB; break;
        case 0x21: if (rt) k = K_LH; break;
        case 0x22: if (rt) k = K_LWL; break;
        case 0x23: if (rt) k = K_LW; break;
        case 0x24: if (rt) k = K_LBU; break;
        case 0x25: if (rt) k = K_LHU; break;
        case 0x26: if (rt) k = K_LWR; break;
        case 0x28: k = K_SB; o.st = pc < PSP_BANK_VA && rs != 29; break;
        case 0x29: k = K_SH; o.st = pc < PSP_BANK_VA && rs != 29; break;
        case 0x2A: k = K_SWL; break;
        case 0x2B: k = K_SW; o.st = pc < PSP_BANK_VA && rs != 29; break;
        case 0x2E: k = K_SWR; break;
        case 0x2F: k = K_NOP; break;
        case 0x18: case 0x19: case 0x1A: case 0x1B: case 0x32: case 0x34: case 0x35: case 0x36: case 0x37:
        case 0x3A: case 0x3C: case 0x3D: case 0x3E: case 0x3F: k = K_VFPU; o.imm = w; break;
        case 0x31: k = K_LWC1; break;
        case 0x39: k = K_SWC1; o.st = pc < PSP_BANK_VA && rs != 29; break;
        }
    }
    o.k = k;
}

// Ejecuta una instruccion simple; false si no lo es (K_SLOW o salto).
static inline bool run_ins(Ctx& c, const Ins* i) {
    const uint32_t S = c.r[i->rs], T = c.r[i->rt];
    switch (i->k) {
        case K_SLOW: return false;
        case K_NOP: break;
        case K_SLL: c.r[i->rd] = T << i->sa; break;
        case K_SRL: c.r[i->rd] = T >> i->sa; break;
        case K_ROTR: c.r[i->rd] = psp_rotr(T, i->sa); break;
        case K_SRA: c.r[i->rd] = (uint32_t)((int32_t)T >> i->sa); break;
        case K_SLLV: c.r[i->rd] = T << (S & 31); break;
        case K_SRLV: c.r[i->rd] = T >> (S & 31); break;
        case K_ROTRV: c.r[i->rd] = psp_rotr(T, S & 31); break;
        case K_SRAV: c.r[i->rd] = (uint32_t)((int32_t)T >> (S & 31)); break;
        case K_MOVZ: if (T == 0) c.r[i->rd] = S; break;
        case K_MOVN: if (T != 0) c.r[i->rd] = S; break;
        case K_MFHI: c.r[i->rd] = c.hi; break;
        case K_MTHI: c.hi = S; break;
        case K_MFLO: c.r[i->rd] = c.lo; break;
        case K_MTLO: c.lo = S; break;
        case K_CLZ: c.r[i->rd] = psp_clz(S); break;
        case K_CLO: c.r[i->rd] = psp_clz(~S); break;
        case K_MULT: psp_mult(c, (int32_t)S, (int32_t)T); break;
        case K_MULTU: psp_multu(c, S, T); break;
        case K_DIV: psp_div(c, (int32_t)S, (int32_t)T); break;
        case K_DIVU: psp_divu(c, S, T); break;
        case K_MADD: psp_madd(c, (int32_t)S, (int32_t)T); break;
        case K_MADDU: psp_maddu(c, S, T); break;
        case K_MSUB: psp_msub(c, (int32_t)S, (int32_t)T); break;
        case K_MSUBU: psp_msubu(c, S, T); break;
        case K_ADD: c.r[i->rd] = S + T; break;
        case K_SUB: c.r[i->rd] = S - T; break;
        case K_AND: c.r[i->rd] = S & T; break;
        case K_OR: c.r[i->rd] = S | T; break;
        case K_XOR: c.r[i->rd] = S ^ T; break;
        case K_NOR: c.r[i->rd] = ~(S | T); break;
        case K_SLT: c.r[i->rd] = (uint32_t)((int32_t)S < (int32_t)T); break;
        case K_SLTU: c.r[i->rd] = (uint32_t)(S < T); break;
        case K_MAX: { int32_t a = (int32_t)S, b = (int32_t)T; c.r[i->rd] = (uint32_t)(a > b ? a : b); break; }
        case K_MIN: { int32_t a = (int32_t)S, b = (int32_t)T; c.r[i->rd] = (uint32_t)(a < b ? a : b); break; }
        case K_ADDI: c.r[i->rt] = S + i->imm; break;
        case K_SLTI: c.r[i->rt] = (uint32_t)((int32_t)S < (int32_t)i->imm); break;
        case K_SLTIU: c.r[i->rt] = (uint32_t)(S < i->imm); break;
        case K_ANDI: c.r[i->rt] = S & i->imm; break;
        case K_ORI: c.r[i->rt] = S | i->imm; break;
        case K_XORI: c.r[i->rt] = S ^ i->imm; break;
        case K_LUI: c.r[i->rt] = i->imm; break;
        case K_MFC1: c.r[i->rt] = c.f[i->rd].u; break;
        case K_CFC1: if (i->rt) c.r[i->rt] = psp_cfc1(c, i->rd); break;
        case K_MTC1: c.f[i->rd].u = T; break;
        case K_CTC1: psp_ctc1(c, i->rd, T); break;
        case K_FCMP: c.fcc = fp_cond((int)i->imm, c.f[i->rd].f, c.f[i->rt].f); break;
        case K_FADD: c.f[i->sa].f = c.f[i->rd].f + c.f[i->rt].f; break;
        case K_FSUB: c.f[i->sa].f = c.f[i->rd].f - c.f[i->rt].f; break;
        case K_FMUL: c.f[i->sa].f = c.f[i->rd].f * c.f[i->rt].f; break;
        case K_FDIV: c.f[i->sa].f = c.f[i->rd].f / c.f[i->rt].f; break;
        case K_FSQRT: c.f[i->sa].f = psp_sqrt(c.f[i->rd].f); break;
        case K_FABS: c.f[i->sa].u = c.f[i->rd].u & 0x7FFFFFFFu; break;
        case K_FMOV: c.f[i->sa].u = c.f[i->rd].u; break;
        case K_FNEG: c.f[i->sa].u = c.f[i->rd].u ^ 0x80000000u; break;
        case K_CVTR: c.f[i->sa].i = psp_fcvt_R(c.f[i->rd].f); break;
        case K_CVTT: c.f[i->sa].i = psp_fcvt_T(c.f[i->rd].f); break;
        case K_CVTC: c.f[i->sa].i = psp_fcvt_C(c.f[i->rd].f); break;
        case K_CVTF: c.f[i->sa].i = psp_fcvt_F(c.f[i->rd].f); break;
        case K_CVTN: c.f[i->sa].i = psp_fcvt_N(c.f[i->rd].f); break;
        case K_CVTSW: c.f[i->sa].f = (float)c.f[i->rd].i; break;
        case K_EXT: c.r[i->rt] = psp_ext(S, i->sa, i->rd + 1); break;
        case K_INS: c.r[i->rt] = psp_ins(T, S, i->sa, i->rd + 1 - i->sa); break;
        case K_WSBH: c.r[i->rd] = psp_wsbh(T); break;
        case K_WSBW: c.r[i->rd] = psp_wsbw(T); break;
        case K_SEB: c.r[i->rd] = (uint32_t)(int8_t)T; break;
        case K_BITREV: c.r[i->rd] = psp_bitrev(T); break;
        case K_SEH: c.r[i->rd] = (uint32_t)(int16_t)T; break;
        case K_LB: c.r[i->rt] = (uint32_t)(int8_t)psp_l8(S + i->imm); break;
        case K_LH: c.r[i->rt] = (uint32_t)(int16_t)psp_l16(S + i->imm); break;
        case K_LWL: c.r[i->rt] = psp_lwl(T, S + i->imm); break;
        case K_LW: c.r[i->rt] = psp_l32(S + i->imm); break;
        case K_LBU: c.r[i->rt] = (uint32_t)psp_l8(S + i->imm); break;
        case K_LHU: c.r[i->rt] = (uint32_t)psp_l16(S + i->imm); break;
        case K_LWR: c.r[i->rt] = psp_lwr(T, S + i->imm); break;
        case K_SB: { uint32_t a = S + i->imm; psp_s8(a, i->st ? PSP_ST(1, i->pc, a, T) : T); break; }
        case K_SH: { uint32_t a = S + i->imm; psp_s16(a, i->st ? PSP_ST(2, i->pc, a, T) : T); break; }
        case K_SWL: psp_swl(S + i->imm, T); break;
        case K_SW: { uint32_t a = S + i->imm; psp_s32(a, i->st ? PSP_ST(4, i->pc, a, T) : T); break; }
        case K_SWR: psp_swr(S + i->imm, T); break;
        case K_LWC1: c.f[i->rt].u = psp_l32(S + i->imm); break;
        case K_SWC1: { uint32_t a = S + i->imm; uint32_t v = c.f[i->rt].u; psp_s32(a, i->st ? PSP_ST(4, i->pc, a, v) : v); break; }
        case K_VFPU: psp_vfpu(c, i->pc, i->imm); break;
        default: return false;
    }
    return true;
}

static inline Ins* ins_at(uint32_t pc) {   // pc dentro de CODE_LO..CODE_HI
    const uint32_t pg = (pc - CODE_LO) >> 12;
    Ins* page = g_pages[pg];
    if (!page) page = g_pages[pg] = (Ins*)calloc(FAST_PAGE_INS, sizeof(Ins));
    Ins* i = page + ((pc >> 2) & (FAST_PAGE_INS - 1));
    if (!i->k) decode_ins(*i, pc, psp_l32(pc));
    return i;
}

static void jit_exec_helper(Ctx* c, const Ins* i) { run_ins(*c, i); }
static const Ins* jit_get_ins(uint32_t pc) {
    if (pc < CODE_LO || pc >= CODE_HI || ((pc - CODE_LO) >> 12) != g_jit_pg) return nullptr;
    return ins_at(pc);
}
// Cabeza de bloque en pc: si ya hay bloque traducido lo ejecuta y devuelve true (pc avanza); si no, cuenta la visita y a las
// g_jit_hot veces lo traduce. Devuelve false cuando hay que seguir con la ruta rapida normal (sin bloque, o el bloque salio
// sin avanzar porque psp_st_on esta activo y la escritura debe pasar por PSP_ST).
static bool jit_head(Ctx& c, uint32_t& pc, Ins* i, uint64_t& n) {
    const uint32_t pg = (pc - CODE_LO) >> 12, idx = (pc >> 2) & (FAST_PAGE_INS - 1);
    JitBlock* jt = g_jt[pg];
    if (!jt || !jt[idx].fn) {
        if (i->pad == 0xFFFF) return false;
        if (++i->pad < g_jit_hot) return false;
        g_jit_pg = pg;
        JitBlock nb;
        if (!jit_translate(pc, jit_get_ins, jit_exec_helper, &nb)) {
            if (jit_arena_full()) g_jit_flush = true; else i->pad = 0xFFFF;   // sin bloque util: no insistir
            return false;
        }
        jt = g_jt[pg];
        if (!jt) jt = g_jt[pg] = (JitBlock*)calloc(FAST_PAGE_INS, sizeof(JitBlock));
        jt[idx] = nb;
        g_jst[0]++;
    }
    uint32_t np = jt[idx].fn(&c, psp_mem, psp_mem_mask);
    if (np & 1) {   // salida anticipada antes de una escritura vigilada (bit bajo): nada de esa instruccion se confirmo
        np &= ~1u;
        g_jst[3]++;
        if (np == pc) return false;
    } else { n += jt[idx].n; g_jst[2] += jt[idx].n; }
    g_jst[1]++;
    pc = np;
    return true;
}

// Ejecuta instrucciones simples desde pc; devuelve la direccion de la primera que no lo es (o fuera de rango).
static uint32_t fast_run(Ctx& c, uint32_t pc, int nlinks, bool* ret) {
    uint64_t n = 0;
    c.r[0] = 0;
    for (;;) {
    relook:
        if (pc < CODE_LO || pc >= CODE_HI || (pc & 3)) break;
        if (g_jit_flush) { g_jit_flush = false; g_jst[4]++; jit_reset(); fast_drop(0, 0xFFFFFFFFu); }   // nada ejecuta codigo del JIT aqui
        const uint32_t pg = (pc - CODE_LO) >> 12;
        Ins* page = g_pages[pg];
        if (!page) page = g_pages[pg] = (Ins*)calloc(FAST_PAGE_INS, sizeof(Ins));
        Ins* i = page + ((pc >> 2) & (FAST_PAGE_INS - 1));
        Ins* const end = page + FAST_PAGE_INS;
        if (g_jit) {
            if (!i->k) decode_ins(*i, pc, psp_l32(pc));
            if (i->k > K_SLOW && jit_head(c, pc, i, n)) goto relook;
        }
        for (; i != end; i++, pc += 4) {
            if (!i->k) decode_ins(*i, pc, psp_l32(pc));
            if (!i->k) decode_ins(*i, pc, psp_l32(pc));
            if (i->k >= K_BEQ) {   // salto con hueco de retardo: solo si el hueco es una instruccion simple
                if (pc + 4 >= CODE_HI) goto out;
                const Ins* d = ins_at(pc + 4);
                if (d->k == K_SLOW || d->k >= K_BEQ) goto out;
                const uint32_t S = c.r[i->rs], T = c.r[i->rt];
                bool cond = true;
                switch (i->k) {
                case K_BEQ: cond = S == T; break;
                case K_BNE: cond = S != T; break;
                case K_BLEZ: cond = (int32_t)S <= 0; break;
                case K_BGTZ: cond = (int32_t)S > 0; break;
                case K_BLTZ: cond = (int32_t)S < 0; break;
                case K_BGEZ: cond = (int32_t)S >= 0; break;
                case K_BC1: cond = i->sa ? c.fcc : !c.fcc; break;
                case K_J: case K_JAL: case K_JALR: break;
                case K_JRRA: if (nlinks) goto out; break;   // con enlaces internos decide la ruta general
                }
                if (i->k == K_JAL) c.r[31] = pc + 8;
                else if (i->k == K_JALR && i->rd) c.r[i->rd] = pc + 8;
                if (!i->st || cond) { run_ins(c, d); n++; }
                n++;
                if (i->k == K_JRRA) { *ret = true; pc += 8; goto out; }
                if (i->k == K_JAL || i->k == K_JALR) {
                    const uint32_t tgt = i->k == K_JAL ? i->imm : S;
                    psp_call(c, tgt);
                    c.r[0] = 0;
                    pc += 8;
                } else pc = cond ? i->imm : pc + 8;
                goto relook;   // psp_call puede cambiar de banco y soltar las paginas
            }
            if (!run_ins(c, i)) goto out;
            n++;
        }
    }
out:
    interp_instr_count += n;
    return pc;
}

void interp_jit_stats(uint64_t out[6]) { for (int i = 0; i < 5; i++) out[i] = g_jst[i]; out[5] = g_jit; }

void interp_exec(Ctx& c, uint32_t pc) {
    uint32_t links[16];
    int nlinks = 0;
    if (g_fast < 0) {
        const char* e = getenv("TTT_INTERP_FAST"); g_fast = !(e && *e == '0');
        const char* j = getenv("TTT_JIT"); g_jit = g_fast && j && *j == '1' && jit_supported();
        if (const char* h = getenv("TTT_JIT_HOT")) { int v = atoi(h); if (v > 0) g_jit_hot = (uint32_t)v; }
        if (g_jit) fprintf(stderr, "[ttt] JIT ARM64 activo (umbral %u)\n", g_jit_hot);
    }
    for (;;) {
        if (g_fast) {
            bool done = false;
            pc = fast_run(c, pc, nlinks, &done);
            if (done) return;
        }
        uint32_t w = psp_l32(pc);
        interp_instr_count++;
        if (pc >= CODE_LO && pc < CODE_HI) {
            uint8_t fl = interp_flags(pc);
            if (fl & IF_PROBE) psp_probe(pc, c);
        }
        const uint32_t op = w >> 26;
        const int rs = (w >> 21) & 31, rt = (w >> 16) & 31, rd = (w >> 11) & 31;
        const uint32_t fn = w & 0x3F;
        const uint32_t simm = sx16(w);
        bool is_branch = false, cond = false, likely = false, link = false;
        switch (op) {
        case 0x04: is_branch = true; cond = RR(c, rs) == RR(c, rt); break;
        case 0x05: is_branch = true; cond = RR(c, rs) != RR(c, rt); break;
        case 0x06: if (rt == 0) { is_branch = true; cond = (int32_t)RR(c, rs) <= 0; } break;
        case 0x07: if (rt == 0) { is_branch = true; cond = (int32_t)RR(c, rs) > 0; } break;
        case 0x14: is_branch = true; likely = true; cond = RR(c, rs) == RR(c, rt); break;
        case 0x15: is_branch = true; likely = true; cond = RR(c, rs) != RR(c, rt); break;
        case 0x16: if (rt == 0) { is_branch = true; likely = true; cond = (int32_t)RR(c, rs) <= 0; } break;
        case 0x17: if (rt == 0) { is_branch = true; likely = true; cond = (int32_t)RR(c, rs) > 0; } break;
        case 0x01:
            switch (rt) {
            case 0x00: is_branch = true; cond = (int32_t)RR(c, rs) < 0; break;
            case 0x01: is_branch = true; cond = (int32_t)RR(c, rs) >= 0; break;
            case 0x02: is_branch = likely = true; cond = (int32_t)RR(c, rs) < 0; break;
            case 0x03: is_branch = likely = true; cond = (int32_t)RR(c, rs) >= 0; break;
            case 0x10: is_branch = link = true; c.r[31] = pc + 8; cond = (int32_t)RR(c, rs) < 0; break;
            case 0x11: is_branch = link = true; c.r[31] = pc + 8; cond = (int32_t)RR(c, rs) >= 0; break;
            case 0x12: is_branch = link = likely = true; c.r[31] = pc + 8; cond = (int32_t)RR(c, rs) < 0; break;
            case 0x13: is_branch = link = likely = true; c.r[31] = pc + 8; cond = (int32_t)RR(c, rs) >= 0; break;
            }
            break;
        case 0x11:
            if (rs == 8) { is_branch = true; likely = rt & 2; cond = (rt & 1) ? c.fcc : !c.fcc; }
            break;
        case 0x12:
            if (rs == 8) { is_branch = true; likely = rt & 2; bool v = psp_vfpu_cc(c, (w >> 18) & 7); cond = (rt & 1) ? v : !v; }
            break;
        }
        (void)fn; (void)rd;
        if (is_branch) {
            const uint32_t target = pc + 4 + (simm << 2);
            if (link && nlinks < 16) links[nlinks++] = pc + 8;
            if (likely) {
                if (cond) {
                    exec_basic(c, pc + 4, psp_l32(pc + 4));
                    after_hook(c, pc + 4);
                    pc = target;
                } else {
                    pc += 8;
                }
            } else {
                exec_basic(c, pc + 4, psp_l32(pc + 4));
                after_hook(c, pc + 4);
                pc = cond ? target : pc + 8;
            }
            continue;
        }
        if (op == 0x02) {   // j
            const uint32_t tgt = ((pc + 4) & 0xF0000000u) | ((w & 0x3FFFFFFu) << 2);
            exec_basic(c, pc + 4, psp_l32(pc + 4));
            after_hook(c, pc + 4);
            if (interp_flags(tgt) & (IF_HOOK | IF_WRAP | IF_OVLWRAP)) { interp_enter(c, tgt); return; }
            pc = tgt;
            continue;
        }
        if (op == 0x03) {   // jal
            const uint32_t tgt = ((pc + 4) & 0xF0000000u) | ((w & 0x3FFFFFFu) << 2);
            c.r[31] = pc + 8;
            exec_basic(c, pc + 4, psp_l32(pc + 4));
            after_hook(c, pc + 4);
            psp_call(c, tgt);
            pc += 8;
            continue;
        }
        if (op == 0x00 && (fn == 0x08 || fn == 0x09)) {
            const uint32_t tgt = RR(c, rs);
            if (fn == 0x09 && rd) c.r[rd] = pc + 8;
            exec_basic(c, pc + 4, psp_l32(pc + 4));
            after_hook(c, pc + 4);
            if (fn == 0x09) {   // jalr
                psp_call(c, tgt);
                pc += 8;
                continue;
            }
            if (rs == 31) {     // jr ra
                const uint32_t ra = c.r[31];
                bool internal = false;
                for (int i = 0; i < nlinks; i++) if (links[i] == ra) { internal = true; break; }
                if (internal) { pc = ra; continue; }
                return;
            }
            // jr rs: salto calculado o llamada final a otra funcion
            if (interp_flags(tgt) & (IF_HOOK | IF_WRAP | IF_OVLWRAP)) { interp_enter(c, tgt); return; }
            pc = tgt;
            continue;
        }
        exec_basic(c, pc, w);
        after_hook(c, pc);
        pc += 4;
    }
}

static void enter_body(Ctx& c, uint32_t dir) {
    c.fn = dir;
    c.llamadas++;
    psp_fn_count(dir, c.r[31]);
    if (interp_flags(dir) & IF_HOOK) psp_hook(dir, c);
    interp_exec(c, dir);
}

// Un wrapper por direccion: psp_wrap recibe un puntero a funcion sin argumentos de direccion.
template <int I> static void wrap_orig(Ctx& c) { enter_body(c, g_wrap_addr[I]); }
template <int... Is> static constexpr std::array<void (*)(Ctx&), sizeof...(Is)> make_orig(std::integer_sequence<int, Is...>) {
    return {{&wrap_orig<Is>...}};
}
static const auto g_wrap_orig = make_orig(std::make_integer_sequence<int, MAX_WRAP>{});

void interp_enter(Ctx& c, uint32_t dir) {
    const uint8_t fl = interp_flags(dir);
    if (fl & (IF_WRAP | IF_OVLWRAP)) {
        int i = -1;
        if ((fl & IF_WRAP) && dir < PSP_BANK_VA) i = wrap_index(dir, -1);
        if (i < 0 && (fl & IF_OVLWRAP) && dir >= PSP_BANK_VA) i = wrap_index(dir, g_cur_bank);
        if (i >= 0) { psp_wrap(dir, c, g_wrap_orig[i]); return; }
    }
    enter_body(c, dir);
}
