// Genera casos aleatorios para validar el JIT ARM64: referencia = fast_run del interprete; el codigo ARM64 emitido se
// ejecuta despues en unicorn (run_uc.py). Unity: incluye interp.cpp y jit_a64.cpp para llegar a lo estatico.
#include "cpu/interp.cpp"
#include "cpu/jit_a64.cpp"
#include <random>
#include <vector>
uint8_t* psp_mem; uint32_t psp_mem_mask = 0x0FFFFFFF;
bool psp_st_on = false; bool psp_fn_census = false; bool psp_cov_on = false;
std::atomic<int> watchdog_pause;
void psp_fn_count_slow(uint32_t, uint32_t) {}
uint32_t psp_st_slow(int, uint32_t, uint32_t, uint32_t v) { return v; }
void psp_fault(const char* w, uint32_t v) { fprintf(stderr, "fault %s %08x\n", w, v); exit(4); }
void psp_syscall(Ctx&, uint32_t) {}
void psp_break(Ctx&, uint32_t) {}
void psp_hook(uint32_t, Ctx&) {}
void psp_wrap(uint32_t, Ctx& c, void (*o)(Ctx&)) { o(c); }
void psp_probe(uint32_t, Ctx&) {}
void psp_after(uint32_t, Ctx&) {}
void psp_sp_bad(uint32_t, uint32_t, Ctx&) {}
uint32_t psp_half(uint32_t, uint32_t, uint32_t v) { return v; }
void psp_hle(Ctx& c, int id) { c.r[2] = 0x1000 + id; }
void psp_call(Ctx&, uint32_t) { fprintf(stderr, "psp_call inesperado\n"); exit(6); }
void psp_jump(Ctx&, uint32_t) { fprintf(stderr, "psp_jump inesperado\n"); exit(6); }

static const uint32_t BASE = 0x08900000u, DATA = 0x09000000u;
static std::mt19937 rng(1);
static uint32_t R(uint32_t n) { return rng() % n; }
static int dreg() { int r; do r = R(32); while (r == 16); return r; }   // r16 = base de datos
static int sreg() { return R(32); }
static uint32_t rtype(int rs, int rt, int rd, int sa, int fn) { return (uint32_t)rs << 21 | rt << 16 | rd << 11 | sa << 6 | fn; }
static uint32_t itype(int op, int rs, int rt, uint32_t imm) { return (uint32_t)op << 26 | rs << 21 | rt << 16 | (imm & 0xFFFF); }

static uint32_t native_word0() {
    static const int RF[] = {0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x2A, 0x2B, 0x0A, 0x0B, 0x04, 0x06, 0x07};
    switch (R(9)) {
    case 0: { int f = R(4); int sa = R(32);
        if (f == 0) return rtype(0, sreg(), dreg(), sa, 0x00);
        if (f == 1) return rtype(R(2) ? 0 : 1, sreg(), dreg(), sa, 0x02);   // srl / rotr
        if (f == 2) return rtype(0, sreg(), dreg(), sa, 0x03);
        return rtype(sreg(), sreg(), dreg(), R(2) ? 0 : 1, R(2) ? 0x06 : 0x04); }
    case 1: case 2: case 3: return rtype(sreg(), sreg(), dreg(), 0, RF[R(sizeof RF / sizeof *RF)]);
    case 4: { static const int op[] = {0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E};
        uint32_t imm = R(3) == 0 ? (uint32_t)(int)(R(9) - 4) : (uint32_t)rng();
        return itype(op[R(7)], sreg(), dreg(), imm); }
    case 5: return itype(0x0F, 0, dreg(), (uint32_t)rng());
    case 6: { static const int op[] = {0x20, 0x21, 0x23, 0x24, 0x25}; return itype(op[R(5)], 16, dreg(), R(0x7F0)); }
    case 7: { static const int op[] = {0x28, 0x29, 0x2B}; return itype(op[R(3)], 16, sreg(), R(0x7F0)); }
    default: switch (R(4)) {
        case 0: return itype(0x31, 16, R(32), R(0x7F0));
        case 1: return itype(0x39, 16, R(32), R(0x7F0));
        case 2: return (0x11u << 26) | (0u << 21) | (uint32_t)dreg() << 16 | (uint32_t)R(32) << 11;          // mfc1
        default: return (0x11u << 26) | (4u << 21) | (uint32_t)sreg() << 16 | (uint32_t)R(32) << 11; }       // mtc1
    }
}
static uint32_t native_word() {   // solo palabras que la ruta rapida decodifica como instruccion simple
    for (;;) { uint32_t w = native_word0(); Ins t; decode_ins(t, BASE, w); if (t.k > K_SLOW && t.k < K_BEQ) return w; }
}
static uint32_t helper_word() {
    switch (R(4)) { case 0: return rtype(sreg(), 0, 0, 0, 0x11); case 1: return rtype(sreg(), 0, 0, 0, 0x13);
                    case 2: return rtype(0, 0, dreg(), 0, 0x10); default: return rtype(0, 0, dreg(), 0, 0x12); }
}

struct Item { uint32_t w; int kind; };   // kind: 0 normal, 1 salto rel (offset por completar), 2 j
static uint32_t branch_word(bool& isj, int& rel) {
    isj = false; rel = 0;
    switch (R(11)) {
    case 0: return itype(0x04, sreg(), sreg(), 0);
    case 1: return itype(0x05, sreg(), sreg(), 0);
    case 2: return itype(0x06, sreg(), 0, 0);
    case 3: return itype(0x07, sreg(), 0, 0);
    case 4: return itype(0x01, sreg(), 0, 0);
    case 5: return itype(0x01, sreg(), 1, 0);
    case 6: return itype(0x14, sreg(), sreg(), 0);
    case 7: return itype(0x15, sreg(), sreg(), 0);
    case 8: return itype(0x16 + R(2), sreg(), 0, 0);
    case 9: return (0x11u << 26) | (8u << 21) | (uint32_t)R(4) << 16;   // bc1f/bc1t/likely
    default: isj = true; return 0x08000000u;
    }
}

int main(int argc, char** argv) {
    const int seed = argc > 1 ? atoi(argv[1]) : 1, ncase = argc > 2 ? atoi(argv[2]) : 100, helpers = argc > 3 ? atoi(argv[3]) : 0;
    const char* outp = argc > 4 ? argv[4] : "cases.bin";
    rng.seed(seed);
    jit_set_st_flag((const bool*)(uintptr_t)0x70000000u);   // el codigo solo lleva la direccion; unicorn mapea ahi el flag
    psp_mem = (uint8_t*)calloc(0x10000000u, 1);
    FILE* f = fopen(outp, "wb");
    uint32_t sz = sizeof(Ctx); fwrite(&sz, 4, 1, f); fwrite(&ncase, 4, 1, f);
    int made = 0;
    for (int cs = 0; cs < ncase; cs++) {
        interp_clear();
        const int n = 6 + R(40);
        std::vector<uint32_t> w; std::vector<int> kind, tgt;   // tgt: indice destino
        while ((int)w.size() < n) {
            if (R(100) < 25) {
                bool isj; int rel; uint32_t b = branch_word(isj, rel);
                w.push_back(b); kind.push_back(isj ? 2 : 1); tgt.push_back(0);
                w.push_back(native_word()); kind.push_back(0); tgt.push_back(0);
            } else { w.push_back(helpers && R(100) < 15 ? helper_word() : native_word()); kind.push_back(0); tgt.push_back(0); }
        }
        const int sent = (int)w.size();
        w.push_back(0x0000000Cu); kind.push_back(0); tgt.push_back(0);   // syscall: K_SLOW, la ruta rapida se detiene aqui
        for (int i = 0; i < sent; i++) if (kind[i]) {
            int t = i + 2 + R(sent - (i + 2) + 1);   // hacia adelante: hasta el centinela
            if (kind[i] == 2) w[i] |= ((BASE + 4 * t) >> 2) & 0x3FFFFFF;
            else w[i] |= (uint32_t)(t - (i + 1)) & 0xFFFF;
        }
        for (size_t i = 0; i < w.size(); i++) memcpy(psp_p(BASE + 4 * i), &w[i], 4);
        // contexto y datos aleatorios
        Ctx c0; memset(&c0, 0, sizeof c0);
        for (int i = 1; i < 32; i++) { c0.r[i] = rng(); if (R(4) == 0) c0.r[i] = (uint32_t)(int)(R(9) - 4); }
        c0.r[16] = DATA;
        for (int i = 0; i < 32; i++) c0.f[i].u = rng();
        c0.hi = rng(); c0.lo = rng(); c0.fcc = rng() & 1;
        uint8_t d0[0x1000]; for (auto& b : d0) b = rng();
        memcpy(psp_p(DATA), d0, sizeof d0);
        Ctx c1 = c0; bool ret = false;
        const uint32_t endpc = fast_run(c1, BASE, 0, &ret);
        if (endpc != BASE + 4 * sent) { fprintf(stderr, "caso %d: la referencia paro en %08x (esperado %08x)\n", cs, endpc, BASE + 4 * sent); return 3; }
        uint8_t d1[0x1000]; memcpy(d1, psp_p(DATA), sizeof d1);
        memcpy(psp_p(DATA), d0, sizeof d0);
        fwrite(&c0, sizeof c0, 1, f); fwrite(d0, sizeof d0, 1, f); fwrite(&c1, sizeof c1, 1, f); fwrite(d1, sizeof d1, 1, f);
        const uint32_t base = BASE, sentpc = BASE + 4 * sent;
        fwrite(&base, 4, 1, f); fwrite(&sentpc, 4, 1, f);
        // un bloque por cada pc del programa
        struct Blk { uint32_t pc, n_ins, frame; std::vector<uint32_t> code; };
        std::vector<Blk> bl;
        for (int i = 0; i < sent; i++) {
            uint32_t buf[1024]; uint32_t nins = 0; bool frame = false;
            size_t words = jit_emit(BASE + 4 * i, [](uint32_t pc) -> const Ins* { return pc >= CODE_LO && pc < CODE_HI ? ins_at(pc) : nullptr; },
                                    (JitHelper)(uintptr_t)0x50000000u, buf, 1024, &nins, &frame);
            if (!words) continue;
            Blk b; b.pc = BASE + 4 * i; b.n_ins = nins; b.frame = frame; b.code.assign(buf, buf + words); bl.push_back(b);
        }
        uint32_t nb = bl.size(); fwrite(&nb, 4, 1, f);
        for (auto& b : bl) { uint32_t hd[4] = {b.pc, (uint32_t)b.code.size(), b.n_ins, b.frame}; fwrite(hd, 16, 1, f); fwrite(b.code.data(), 4, b.code.size(), f); }
        // tabla de ayudantes: puntero -> palabra MIPS
        std::vector<std::pair<uint64_t, uint32_t>> ht;
        for (Chunk* ch = g_chunks; ch; ch = ch->next) for (size_t k = 0; k < ch->used; k++) {
            uint32_t word; memcpy(&word, psp_p(ch->data[k].pc), 4);
            ht.push_back({(uint64_t)(uintptr_t)&ch->data[k], word});
        }
        uint32_t nh = ht.size(); fwrite(&nh, 4, 1, f);
        for (auto& e : ht) { fwrite(&e.first, 8, 1, f); fwrite(&e.second, 4, 1, f); }
        made++;
        jit_reset();
    }
    fclose(f);
    printf("casos generados: %d\n", made);
}
