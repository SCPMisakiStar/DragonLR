#include "psp.h"
#include "cpu/interp.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
struct EmEnt { uint32_t a; void (*f)(Ctx&); };
extern const EmEnt EM[]; extern const int EM_N;
extern const uint32_t CODE[]; extern const int CODE_N;
extern const uint32_t PROGS[]; extern const int PROGS_N;
void (*test_callee)(Ctx&, uint32_t);
static void call_em(Ctx& c, uint32_t d) {
    if (d == 0x08800100u) { psp_hle(c, 7); return; }
    for (int i = 0; i < EM_N; i++) if (EM[i].a == d) { EM[i].f(c); return; }
    fprintf(stderr, "callee desconocido %08x\n", d); exit(5);
}
static void call_in(Ctx& c, uint32_t d) {
    if (d == 0x08800100u) { psp_hle(c, 7); return; }
    interp_enter(c, d);
}
static const uint32_t DATA = 0x09000000u;
int main(int argc, char** argv) {
    psp_mem = (uint8_t*)calloc(0x10000000u, 1);
    for (int i = 0; i < CODE_N; i++) memcpy(psp_p(CODE[2 * i]), &CODE[2 * i + 1], 4);
    int runs = argc > 1 ? atoi(argv[1]) : 5;
    int bad = 0; long total = 0;
    std::mt19937 rng(12345);
    for (int p = 0; p < PROGS_N; p++) {
        for (int r = 0; r < runs; r++) {
            uint8_t data0[0x800]; for (auto& b : data0) b = rng();
            Ctx c0; memset(&c0, 0, sizeof c0);
            for (int i = 1; i < 32; i++) c0.r[i] = rng();
            if (rng() & 1) for (int i = 1; i < 32; i++) if (rng() & 1) c0.r[i] = (rng() & 1) ? 0 : (uint32_t)(int32_t)(rng() % 9 - 4);
            c0.r[16] = DATA; c0.r[29] = 0x09100000u; c0.r[31] = 0x08800000u;
            for (int i = 0; i < 32; i++) { uint32_t u = rng(); if (rng() % 6 == 0) { float f = (float)(int)(rng() % 200 - 100) / 4; memcpy(&u, &f, 4); } c0.f[i].u = u; }
            for (int i = 0; i < 128; i++) c0.v[i].u = rng(); for (int i = 0; i < 16; i++) c0.vctrl[i] = rng();
            c0.hi = rng(); c0.lo = rng(); c0.fcc = rng() & 1; c0.fcr31 = (rng() & 0x01000003u);
            uint32_t base = PROGS[p];
            Ctx a = c0, b = c0;
            memcpy(psp_p(DATA), data0, sizeof data0);
            test_callee = call_em; EM_N > 0 ? (void)0 : (void)0;
            call_em(a, base);
            uint8_t dA[0x800]; memcpy(dA, psp_p(DATA), sizeof dA);
            memcpy(psp_p(DATA), data0, sizeof data0);
            test_callee = call_in;
            call_in(b, base);
            uint8_t dB[0x800]; memcpy(dB, psp_p(DATA), sizeof dB);
            total++;
            a.fn = b.fn = 0; a.llamadas = b.llamadas = 0;
            if (memcmp(&a, &b, sizeof(Ctx)) || memcmp(dA, dB, sizeof dA)) {
                if (bad++ < 5) {
                    printf("DIFERENCIA programa %d (0x%08X) ejecucion %d\n", p, base, r);
                    for (int i = 0; i < 32; i++) if (a.r[i] != b.r[i]) printf("  r%d emisor %08x interprete %08x\n", i, a.r[i], b.r[i]);
                    for (int i = 0; i < 32; i++) if (a.f[i].u != b.f[i].u) printf("  f%d emisor %08x interprete %08x\n", i, a.f[i].u, b.f[i].u);
                    if (a.hi != b.hi || a.lo != b.lo) printf("  hi/lo %08x %08x vs %08x %08x\n", a.hi, a.lo, b.hi, b.lo);
                    if (a.fcc != b.fcc || a.fcr31 != b.fcr31) printf("  fcc %d/%08x vs %d/%08x\n", a.fcc, a.fcr31, b.fcc, b.fcr31);
                    if (memcmp(dA, dB, sizeof dA)) printf("  memoria distinta\n");
                }
            }
        }
    }
    printf("%ld ejecuciones, %d con diferencias\n", total, bad);
    return bad ? 1 : 0;
}
