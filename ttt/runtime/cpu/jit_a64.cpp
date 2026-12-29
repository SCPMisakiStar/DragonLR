#include "cpu/jit_a64.h"
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#if defined(__aarch64__) && !defined(_WIN32)
#include <sys/mman.h>
#endif

// ---- almacen de copias de Ins (el codigo apunta a ellas, no a las paginas de la ruta rapida, que pueden soltarse) ----
namespace {
struct Chunk { Chunk* next; size_t used; Ins data[256]; };
Chunk* g_chunks = nullptr;
Ins* keep_ins(const Ins& i) {
    if (!g_chunks || g_chunks->used == 256) {
        Chunk* c = (Chunk*)calloc(1, sizeof(Chunk));
        if (!c) return nullptr;
        c->next = g_chunks; g_chunks = c;
    }
    Ins* p = &g_chunks->data[g_chunks->used++];
    *p = i;
    return p;
}

// ---- codificador ARM64 -------------------------------------------------------------------------------------
struct Em {
    uint32_t* base; uint32_t* p; uint32_t* end; bool ok = true;
    void put(uint32_t w) { if (p >= end) { ok = false; return; } *p++ = w; }
    size_t pos() const { return (size_t)(p - base); }
};
enum { EQ = 0, NE = 1, CS = 2, CC = 3, GE = 10, LT = 11, GT = 12, LE = 13 };
const uint32_t RET = 0xD65F03C0u, BLR_X16 = 0xD63F0200u;

void movz(Em& e, int rd, uint32_t imm, int hw) { e.put(0x52800000u | (uint32_t)hw << 21 | (imm & 0xFFFF) << 5 | (uint32_t)rd); }
void movk(Em& e, int rd, uint32_t imm, int hw) { e.put(0x72800000u | (uint32_t)hw << 21 | (imm & 0xFFFF) << 5 | (uint32_t)rd); }
void mov32(Em& e, int rd, uint32_t v) {
    if ((v & 0xFFFF0000u) == 0) { movz(e, rd, v, 0); return; }
    if ((v & 0xFFFFu) == 0) { movz(e, rd, v >> 16, 1); return; }
    movz(e, rd, v, 0); movk(e, rd, v >> 16, 1);
}
void mov64(Em& e, int rd, uint64_t v) {   // X: movz + movk de las piezas distintas de cero
    bool first = true;
    for (int hw = 0; hw < 4; hw++) {
        uint32_t piece = (uint32_t)(v >> (16 * hw)) & 0xFFFF;
        if (!piece && !(first && hw == 3)) continue;
        if (first) { e.put(0xD2800000u | (uint32_t)hw << 21 | piece << 5 | (uint32_t)rd); first = false; }
        else e.put(0xF2800000u | (uint32_t)hw << 21 | piece << 5 | (uint32_t)rd);
    }
    if (first) e.put(0xD2800000u | (uint32_t)rd);   // v == 0
}
void ldr_w(Em& e, int rt, int rn, uint32_t off) { e.put(0xB9400000u | (off >> 2) << 10 | (uint32_t)rn << 5 | (uint32_t)rt); }
void str_w(Em& e, int rt, int rn, uint32_t off) { e.put(0xB9000000u | (off >> 2) << 10 | (uint32_t)rn << 5 | (uint32_t)rt); }
void ldrb_i(Em& e, int rt, int rn, uint32_t off) { e.put(0x39400000u | off << 10 | (uint32_t)rn << 5 | (uint32_t)rt); }
// registro desplazado: [Xn, Xm]
void mem_rr(Em& e, uint32_t op, int rt, int rn, int rm) { e.put(op | (uint32_t)rm << 16 | (uint32_t)rn << 5 | (uint32_t)rt); }
const uint32_t LDR_W = 0xB8606800u, LDRB = 0x38606800u, LDRH = 0x78606800u, LDRSB = 0x38E06800u, LDRSH = 0x78E06800u;
const uint32_t STR_W = 0xB8206800u, STRB = 0x38206800u, STRH = 0x78206800u;
void alu_r(Em& e, uint32_t op, int rd, int rn, int rm) { e.put(op | (uint32_t)rm << 16 | (uint32_t)rn << 5 | (uint32_t)rd); }
const uint32_t ADD_R = 0x0B000000u, SUB_R = 0x4B000000u, AND_R = 0x0A000000u, ORR_R = 0x2A000000u, EOR_R = 0x4A000000u;
const uint32_t ORN_R = 0x2A200000u, SUBS_R = 0x6B000000u, LSLV = 0x1AC02000u, LSRV = 0x1AC02400u, ASRV = 0x1AC02800u, RORV = 0x1AC02C00u;
void add_i(Em& e, int rd, int rn, uint32_t imm12) { e.put(0x11000000u | imm12 << 10 | (uint32_t)rn << 5 | (uint32_t)rd); }
void sub_i(Em& e, int rd, int rn, uint32_t imm12) { e.put(0x51000000u | imm12 << 10 | (uint32_t)rn << 5 | (uint32_t)rd); }
void cmp0(Em& e, int rn) { e.put(0x7100001Fu | (uint32_t)rn << 5); }                       // subs wzr, wn, #0
void csel(Em& e, int rd, int rn, int rm, int cc) { e.put(0x1A800000u | (uint32_t)rm << 16 | (uint32_t)cc << 12 | (uint32_t)rn << 5 | (uint32_t)rd); }
void cset(Em& e, int rd, int cc) { e.put(0x1A800400u | 31u << 16 | (uint32_t)(cc ^ 1) << 12 | 31u << 5 | (uint32_t)rd); }   // csinc rd, wzr, wzr, !cc
void lsl_i(Em& e, int rd, int rn, int s) { if (!s) { alu_r(e, ORR_R, rd, 31, rn); return; } e.put(0x53000000u | (uint32_t)((32 - s) & 31) << 16 | (uint32_t)(31 - s) << 10 | (uint32_t)rn << 5 | (uint32_t)rd); }
void lsr_i(Em& e, int rd, int rn, int s) { if (!s) { alu_r(e, ORR_R, rd, 31, rn); return; } e.put(0x53000000u | (uint32_t)s << 16 | 31u << 10 | (uint32_t)rn << 5 | (uint32_t)rd); }
void asr_i(Em& e, int rd, int rn, int s) { if (!s) { alu_r(e, ORR_R, rd, 31, rn); return; } e.put(0x13000000u | (uint32_t)s << 16 | 31u << 10 | (uint32_t)rn << 5 | (uint32_t)rd); }
void ror_i(Em& e, int rd, int rn, int s) { e.put(0x13800000u | (uint32_t)rn << 16 | (uint32_t)s << 10 | (uint32_t)rn << 5 | (uint32_t)rd); }   // extr rd, rn, rn, #s
void cbz(Em& e, int rt, int off) { e.put(0x34000000u | ((uint32_t)off & 0x7FFFF) << 5 | (uint32_t)rt); }
void add_imm_any(Em& e, int rd, int rn, int32_t imm, int tmp) {   // rd = rn + imm
    if (imm == 0) { alu_r(e, ORR_R, rd, 31, rn); }
    else if (imm > 0 && imm < 4096) add_i(e, rd, rn, (uint32_t)imm);
    else if (imm < 0 && imm > -4096) sub_i(e, rd, rn, (uint32_t)(-imm));
    else { mov32(e, tmp, (uint32_t)imm); alu_r(e, ADD_R, rd, rn, tmp); }
}

const uint32_t OFF_HI = offsetof(Ctx, hi), OFF_F = offsetof(Ctx, f), OFF_FCC = offsetof(Ctx, fcc);
inline uint32_t off_r(int r) { return (uint32_t)(offsetof(Ctx, r) + 4 * r); }
inline uint32_t off_f(int r) { return (uint32_t)(OFF_F + 4 * r); }

// instrucciones que se emiten como codigo nativo (el resto llama al ayudante)
bool native(const Ins& i) {
    switch (i.k) {
    case K_NOP: case K_SLL: case K_SRL: case K_ROTR: case K_SRA: case K_SLLV: case K_SRLV: case K_ROTRV: case K_SRAV:
    case K_MOVZ: case K_MOVN: case K_ADD: case K_SUB: case K_AND: case K_OR: case K_XOR: case K_NOR: case K_SLT: case K_SLTU:
    case K_ADDI: case K_SLTI: case K_SLTIU: case K_ANDI: case K_ORI: case K_XORI: case K_LUI:
    case K_MFC1: case K_MTC1: case K_LB: case K_LH: case K_LW: case K_LBU: case K_LHU: case K_LWC1:
        return true;
    case K_SB: case K_SH: case K_SW: case K_SWC1: return true;   // con st: se comprueba psp_st_on antes (ver emit_stcheck)
    }
    return false;
}
bool is_branch(const Ins& i) { return i.k >= K_BEQ && i.k <= K_J; }   // K_JAL, K_JALR y K_JRRA salen de la ruta rapida

struct Ctxr { int ctx, mem, mask; };
const bool* g_st_flag = &psp_st_on;   // las escrituras con st pasan por PSP_ST solo si psp_st_on esta activo
inline bool needs_stcheck(const Ins& i) { return i.st && (i.k == K_SB || i.k == K_SH || i.k == K_SW || i.k == K_SWC1); }

void emit_native(Em& e, const Ctxr& R, const Ins& i) {
    const int S = 3, T = 4, D = 5;
    auto ldS = [&] { ldr_w(e, S, R.ctx, off_r(i.rs)); };
    auto ldT = [&] { ldr_w(e, T, R.ctx, off_r(i.rt)); };
    auto stR = [&](int reg) { str_w(e, D, R.ctx, off_r(reg)); };
    auto addr = [&] {   // w3 = (rs + imm) & mask, x3 listo como desplazamiento
        ldS(); add_imm_any(e, S, S, (int32_t)i.imm, 6); alu_r(e, AND_R, S, S, R.mask);
    };
    switch (i.k) {
    case K_NOP: break;
    case K_SLL: ldT(); lsl_i(e, D, T, i.sa); stR(i.rd); break;
    case K_SRL: ldT(); lsr_i(e, D, T, i.sa); stR(i.rd); break;
    case K_SRA: ldT(); asr_i(e, D, T, i.sa); stR(i.rd); break;
    case K_ROTR: ldT(); if (i.sa) ror_i(e, D, T, i.sa); else alu_r(e, ORR_R, D, 31, T); stR(i.rd); break;
    case K_SLLV: ldS(); ldT(); alu_r(e, LSLV, D, T, S); stR(i.rd); break;
    case K_SRLV: ldS(); ldT(); alu_r(e, LSRV, D, T, S); stR(i.rd); break;
    case K_SRAV: ldS(); ldT(); alu_r(e, ASRV, D, T, S); stR(i.rd); break;
    case K_ROTRV: ldS(); ldT(); alu_r(e, RORV, D, T, S); stR(i.rd); break;
    case K_ADD: ldS(); ldT(); alu_r(e, ADD_R, D, S, T); stR(i.rd); break;
    case K_SUB: ldS(); ldT(); alu_r(e, SUB_R, D, S, T); stR(i.rd); break;
    case K_AND: ldS(); ldT(); alu_r(e, AND_R, D, S, T); stR(i.rd); break;
    case K_OR: ldS(); ldT(); alu_r(e, ORR_R, D, S, T); stR(i.rd); break;
    case K_XOR: ldS(); ldT(); alu_r(e, EOR_R, D, S, T); stR(i.rd); break;
    case K_NOR: ldS(); ldT(); alu_r(e, ORR_R, D, S, T); alu_r(e, ORN_R, D, 31, D); stR(i.rd); break;
    case K_SLT: ldS(); ldT(); alu_r(e, SUBS_R, 31, S, T); cset(e, D, LT); stR(i.rd); break;
    case K_SLTU: ldS(); ldT(); alu_r(e, SUBS_R, 31, S, T); cset(e, D, CC); stR(i.rd); break;
    case K_MOVZ: ldS(); ldT(); ldr_w(e, D, R.ctx, off_r(i.rd)); cmp0(e, T); csel(e, D, S, D, EQ); stR(i.rd); break;
    case K_MOVN: ldS(); ldT(); ldr_w(e, D, R.ctx, off_r(i.rd)); cmp0(e, T); csel(e, D, S, D, NE); stR(i.rd); break;
    case K_ADDI: ldS(); add_imm_any(e, D, S, (int32_t)i.imm, T); stR(i.rt); break;
    case K_SLTI: ldS(); mov32(e, T, i.imm); alu_r(e, SUBS_R, 31, S, T); cset(e, D, LT); stR(i.rt); break;
    case K_SLTIU: ldS(); mov32(e, T, i.imm); alu_r(e, SUBS_R, 31, S, T); cset(e, D, CC); stR(i.rt); break;
    case K_ANDI: ldS(); mov32(e, T, i.imm); alu_r(e, AND_R, D, S, T); stR(i.rt); break;
    case K_ORI: ldS(); mov32(e, T, i.imm); alu_r(e, ORR_R, D, S, T); stR(i.rt); break;
    case K_XORI: ldS(); mov32(e, T, i.imm); alu_r(e, EOR_R, D, S, T); stR(i.rt); break;
    case K_LUI: mov32(e, D, i.imm); stR(i.rt); break;
    case K_MFC1: ldr_w(e, D, R.ctx, off_f(i.rd)); stR(i.rt); break;
    case K_MTC1: ldT(); str_w(e, T, R.ctx, off_f(i.rd)); break;
    case K_LW: addr(); mem_rr(e, LDR_W, D, R.mem, S); stR(i.rt); break;
    case K_LB: addr(); mem_rr(e, LDRSB, D, R.mem, S); stR(i.rt); break;
    case K_LH: addr(); mem_rr(e, LDRSH, D, R.mem, S); stR(i.rt); break;
    case K_LBU: addr(); mem_rr(e, LDRB, D, R.mem, S); stR(i.rt); break;
    case K_LHU: addr(); mem_rr(e, LDRH, D, R.mem, S); stR(i.rt); break;
    case K_LWC1: addr(); mem_rr(e, LDR_W, D, R.mem, S); str_w(e, D, R.ctx, off_f(i.rt)); break;
    case K_SW: ldT(); addr(); mem_rr(e, STR_W, T, R.mem, S); break;
    case K_SH: ldT(); addr(); mem_rr(e, STRH, T, R.mem, S); break;
    case K_SB: ldT(); addr(); mem_rr(e, STRB, T, R.mem, S); break;
    case K_SWC1: ldr_w(e, T, R.ctx, off_f(i.rt)); addr(); mem_rr(e, STR_W, T, R.mem, S); break;
    }
}

void emit_helper(Em& e, const Ctxr& R, JitHelper helper, const Ins* kept) {
    alu_r(e, ORR_R | (1u << 31), 0, 31, R.ctx);   // mov x0, ctx (64 bits)
    mov64(e, 1, (uint64_t)(uintptr_t)kept);
    mov64(e, 16, (uint64_t)(uintptr_t)helper);
    e.put(BLR_X16);
}

// una pasada de emision con la asignacion de registros dada; *needs_frame se activa si hubo llamadas a ayudantes
size_t emit_pass(uint32_t pc, JitGetIns get, JitHelper helper, uint32_t* out, size_t cap, bool frame, uint32_t* n_ins, bool* needs_frame) {
    Em e{out, out, out + cap};
    const Ctxr R = frame ? Ctxr{19, 20, 21} : Ctxr{0, 1, 2};
    if (frame) {
        e.put(0xA9BD7BFDu);   // stp x29, x30, [sp, #-48]!
        e.put(0xA90153F3u);   // stp x19, x20, [sp, #16]
        e.put(0xF90013F5u);   // str x21, [sp, #32]
        e.put(0xAA0003F3u);   // mov x19, x0
        e.put(0xAA0103F4u);   // mov x20, x1
        e.put(0x2A0203F5u);   // mov w21, w2
    }
    auto leave = [&] {
        if (frame) {
            e.put(0xF94013F5u);   // ldr x21, [sp, #32]
            e.put(0xA94153F3u);   // ldp x19, x20, [sp, #16]
            e.put(0xA8C37BFDu);   // ldp x29, x30, [sp], #48
        }
        e.put(RET);
    };
    // Si psp_st_on esta activo el bloque sale con pc = bail_pc sin haber confirmado nada de esa instruccion, y la ruta
    // rapida la ejecuta con la semantica lenta. Todo el estado ya esta en Ctx, asi que salir en cualquier punto es valido.
    auto stcheck = [&](uint32_t bail_pc) {
        mov64(e, 9, (uint64_t)(uintptr_t)g_st_flag);
        ldrb_i(e, 9, 9, 0);
        const size_t at = e.pos();
        cbz(e, 9, 0);
        mov32(e, 0, bail_pc | 1u);   // bit bajo = salida anticipada (los pc son multiplos de 4)
        leave();
        if (e.ok) e.base[at] |= (((uint32_t)(e.pos() - at)) & 0x7FFFF) << 5;
    };
    uint32_t count = 0;
    const uint32_t MAXN = 48;
    uint32_t cur = pc;
    bool ended = false;
    while (!ended && count < MAXN) {
        const Ins* i = get(cur);
        if (!i || i->k <= K_SLOW) break;
        if (i->k == K_JAL || i->k == K_JALR || i->k == K_JRRA) break;
        if (is_branch(*i)) {
            const Ins* d = get(cur + 4);
            if (!d || d->k <= K_SLOW || !native(*d)) break;   // solo huecos nativos: la condicion vive en un registro temporal
            if (needs_stcheck(*d)) stcheck(cur);   // el hueco escribe: si hay que vigilar, salir antes del salto
            const int C = 8;   // w8: condicion evaluada antes del hueco
            if (i->k != K_J) {
                ldr_w(e, 3, R.ctx, off_r(i->rs));
                int cc = EQ;
                switch (i->k) {
                case K_BEQ: case K_BNE: ldr_w(e, 4, R.ctx, off_r(i->rt)); alu_r(e, SUBS_R, 31, 3, 4); cc = i->k == K_BEQ ? EQ : NE; break;
                case K_BLEZ: cmp0(e, 3); cc = LE; break;
                case K_BGTZ: cmp0(e, 3); cc = GT; break;
                case K_BLTZ: cmp0(e, 3); cc = LT; break;
                case K_BGEZ: cmp0(e, 3); cc = GE; break;
                case K_BC1: ldrb_i(e, 3, R.ctx, OFF_FCC); cmp0(e, 3); cc = i->sa ? NE : EQ; break;
                }
                cset(e, C, cc);
            }
            size_t skip = 0;
            const bool likely = i->k != K_J && i->st;
            if (likely) { skip = e.pos(); cbz(e, C, 0); }   // se corrige tras emitir el hueco
            emit_native(e, R, *d);
            if (likely) { if (e.ok) e.base[skip] |= (((uint32_t)(e.pos() - skip)) & 0x7FFFF) << 5; }
            if (i->k == K_J) { mov32(e, 0, i->imm); }
            else {
                mov32(e, 6, i->imm); mov32(e, 7, cur + 8); cmp0(e, C); csel(e, 0, 6, 7, NE);
            }
            count += 2;
            ended = true;
            cur += 8;
            break;
        }
        if (native(*i)) { if (needs_stcheck(*i)) stcheck(cur); emit_native(e, R, *i); }
        else {
            if (!frame) { *needs_frame = true; return 0; }
            const Ins* kept = keep_ins(*i);
            if (!kept) break;
            emit_helper(e, R, helper, kept);
        }
        count++;
        cur += 4;
    }
    if (!count) return 0;
    if (!ended) mov32(e, 0, cur);
    leave();
    *n_ins = count;
    return e.ok ? e.pos() : 0;
}
}   // namespace

size_t jit_emit(uint32_t pc, JitGetIns get, JitHelper helper, uint32_t* out, size_t cap, uint32_t* n_ins, bool* uses_frame) {
    bool nf = false;
    *n_ins = 0;
    size_t n = emit_pass(pc, get, helper, out, cap, false, n_ins, &nf);
    *uses_frame = false;
    if (!n && nf) { *uses_frame = true; *n_ins = 0; n = emit_pass(pc, get, helper, out, cap, true, n_ins, &nf); }
    return n;
}

void jit_set_st_flag(const bool* p) { g_st_flag = p ? p : &psp_st_on; }

#if defined(__aarch64__) && !defined(_WIN32)
namespace {
uint8_t* g_arena = nullptr; size_t g_arena_size = 0, g_arena_used = 0;
const size_t ARENA = 16u << 20;
}
bool jit_supported() { return true; }
static bool g_full = false;
bool jit_arena_full() { return g_full; }
bool jit_translate(uint32_t pc, JitGetIns get, JitHelper helper, JitBlock* out) {
    if (!g_arena) {
        void* m = mmap(nullptr, ARENA, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (m == MAP_FAILED) { static bool said = false; if (!said) { said = true; fprintf(stderr, "[ttt] JIT: no hay memoria ejecutable (mmap RWX rechazado), se queda el interprete\n"); } return false; }
        g_arena = (uint8_t*)m; g_arena_size = ARENA;
    }
    uint32_t tmp[512]; uint32_t n_ins = 0; bool frame = false;
    const size_t words = jit_emit(pc, get, helper, tmp, 512, &n_ins, &frame);
    if (!words) return false;
    const size_t bytes = (words * 4 + 15) & ~(size_t)15;
    g_full = g_arena_used + bytes > g_arena_size;
    if (g_full) return false;   // lleno: el llamador debe hacer jit_reset() en un punto seguro
    uint8_t* dst = g_arena + g_arena_used;
    memcpy(dst, tmp, words * 4);
    __builtin___clear_cache((char*)dst, (char*)dst + words * 4);
    g_arena_used += bytes;
    out->fn = (JitFn)(void*)dst;
    out->n = n_ins;
    return true;
}
void jit_reset() {
    g_arena_used = 0; g_full = false;
    while (g_chunks) { Chunk* n = g_chunks->next; free(g_chunks); g_chunks = n; }
}
#else
bool jit_supported() { return false; }
bool jit_arena_full() { return false; }
bool jit_translate(uint32_t, JitGetIns, JitHelper, JitBlock*) { return false; }
void jit_reset() { while (g_chunks) { Chunk* n = g_chunks->next; free(g_chunks); g_chunks = n; } }
#endif
