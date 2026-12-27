#include "cpu/interp.h"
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
    if (uint8_t* p = flag_slot(a)) *p |= f;
}
void interp_clear() {
    free(g_flags);
    g_flags = nullptr;
}

static const int MAX_WRAP = 320;
static uint32_t g_wrap_addr[MAX_WRAP];
static int g_wrap_bank[MAX_WRAP];   // -1: imagen principal; si no, indice de packfile del overlay
static int g_wrap_n = 0;
static int g_cur_bank = -1;
void interp_set_bank(int indice) { g_cur_bank = indice; }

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

void interp_exec(Ctx& c, uint32_t pc) {
    uint32_t links[16];
    int nlinks = 0;
    for (;;) {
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
