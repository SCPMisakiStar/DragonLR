#include "psp.h"
#include "cpu/interp.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>

uint8_t* psp_mem;
uint32_t psp_mem_mask = 0x0FFFFFFF;
bool psp_st_on = false;
bool psp_fn_census = false;
bool psp_cov_on = false;
std::atomic<int> watchdog_pause;
void (*test_callee)(Ctx&, uint32_t) = nullptr;

static int failures = 0;
static const uint32_t BASE = 0x08800000u;
static const uint32_t RETURN_PC = 0x087FF000u;

static uint32_t I(unsigned op, unsigned rs, unsigned rt, int imm) {
    return (op << 26) | (rs << 21) | (rt << 16) | (uint16_t)imm;
}
static uint32_t R(unsigned rs, unsigned rt, unsigned rd, unsigned sa, unsigned fn) {
    return (rs << 21) | (rt << 16) | (rd << 11) | (sa << 6) | fn;
}
static void put(unsigned index, uint32_t word) { psp_s32(BASE + index * 4, word); }
static void expect(const char* name, uint32_t got, uint32_t want) {
    if (got != want) {
        std::fprintf(stderr, "FAIL %s: got %08x expected %08x\n", name, got, want);
        failures++;
    } else {
        std::printf("PASS %s\n", name);
    }
}
static Ctx run(const uint32_t* code, size_t count) {
    for (size_t i = 0; i < count; ++i) put((unsigned)i, code[i]);
    Ctx c{};
    c.r[31] = RETURN_PC;
    interp_exec(c, BASE);
    return c;
}
int main() {
    psp_mem = (uint8_t*)std::calloc(0x10000000u, 1);
    if (!psp_mem) return 2;

    // Arithmetic wraparound and register zero are checked against fixed architectural results.
    {
        const uint32_t p[] = {
            I(9, 0, 1, -1), I(9, 1, 2, 2),
            I(9, 0, 0, 123), R(31, 0, 0, 0, 8), 0
        };
        Ctx c = run(p, sizeof(p) / sizeof(p[0]));
        expect("addiu sign extension", c.r[1], 0xFFFFFFFFu);
        expect("addiu modulo 32-bit", c.r[2], 1u);
        expect("r0 immutable", c.r[0], 0u);
    }

    // A taken BEQ executes exactly one delay-slot instruction and reaches its target.
    {
        const uint32_t p[] = {
            I(9, 0, 1, 7), I(9, 0, 2, 7), I(4, 1, 2, 2),
            I(9, 0, 3, 11), I(9, 0, 4, 99), I(9, 0, 5, 13),
            R(31, 0, 0, 0, 8), I(9, 0, 6, 17)
        };
        Ctx c = run(p, sizeof(p) / sizeof(p[0]));
        expect("beq delay slot", c.r[3], 11u);
        expect("beq skips fallthrough", c.r[4], 0u);
        expect("beq target", c.r[5], 13u);
        expect("jr ra delay slot", c.r[6], 17u);
    }

    // A not-taken branch-likely annuls its delay slot.
    {
        const uint32_t p[] = {
            I(9, 0, 1, 1), I(9, 0, 2, 2), I(0x14, 1, 2, 2),
            I(9, 0, 3, 99), I(9, 0, 4, 4),
            R(31, 0, 0, 0, 8), 0
        };
        Ctx c = run(p, sizeof(p) / sizeof(p[0]));
        expect("branch-likely annuls delay slot", c.r[3], 0u);
        expect("branch-likely resumes after slot", c.r[4], 4u);
    }

    // Signed multiplication must split its two's-complement 64-bit result into HI/LO.
    {
        const uint32_t p[] = {
            I(15, 0, 1, 0x7FFF), I(13, 1, 1, 0xFFFF),
            I(9, 0, 2, 2), R(1, 2, 0, 0, 0x18),
            R(0, 0, 3, 0, 0x12), R(0, 0, 4, 0, 0x10),
            R(31, 0, 0, 0, 8), 0
        };
        Ctx c = run(p, sizeof(p) / sizeof(p[0]));
        expect("mult signed LO", c.r[3], 0xFFFFFFFEu);
        expect("mult signed HI", c.r[4], 0u);
    }

    // Little-endian word load/store through the emulated address translation.
    {
        psp_s32(0x09000100u, 0xA1B2C3D4u);
        const uint32_t p[] = {
            I(0x23, 16, 1, 0), I(9, 0, 2, 0x5566),
            I(0x2B, 16, 2, 4), I(0x23, 16, 3, 4),
            R(31, 0, 0, 0, 8), 0
        };
        Ctx c{};
        c.r[16] = 0x09000100u;
        c.r[31] = RETURN_PC;
        for (size_t i = 0; i < sizeof(p) / sizeof(p[0]); ++i) put((unsigned)i, p[i]);
        interp_exec(c, BASE);
        expect("lw little-endian", c.r[1], 0xA1B2C3D4u);
        expect("sw then lw", c.r[3], 0x00005566u);
        expect("sw memory", psp_l32(0x09000104u), 0x00005566u);
    }

    std::free(psp_mem);
    std::printf("%d fallos en pruebas doradas MIPS\n", failures);
    return failures ? 1 : 0;
}

// Minimal runtime hooks; tests deliberately avoid imports, VFPU, and platform services.
void psp_fn_count_slow(uint32_t, uint32_t) {}
uint32_t psp_st_slow(int, uint32_t, uint32_t, uint32_t v) { return v; }
void psp_vfpu(Ctx&, uint32_t pc, uint32_t w) {
    std::fprintf(stderr, "VFPU inesperada en prueba dorada: %08x @ %08x\n", w, pc);
    std::exit(3);
}
bool psp_vfpu_cc(Ctx&, int) { return false; }
void psp_fault(const char*, uint32_t) { std::exit(4); }
void psp_syscall(Ctx&, uint32_t) {}
void psp_break(Ctx&, uint32_t) {}
void psp_hook(uint32_t, Ctx&) {}
void psp_wrap(uint32_t, Ctx& c, void (*o)(Ctx&)) { o(c); }
void psp_probe(uint32_t, Ctx&) {}
void psp_after(uint32_t, Ctx&) {}
void psp_sp_bad(uint32_t, uint32_t, Ctx&) {}
uint32_t psp_half(uint32_t, uint32_t, uint32_t v) { return v; }
void psp_hle(Ctx&, int) {}
void psp_call(Ctx&, uint32_t) {}
void psp_jump(Ctx&, uint32_t) {}
