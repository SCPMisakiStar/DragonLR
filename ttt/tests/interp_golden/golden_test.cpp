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
static int overlay_wrap_calls = 0;
static const uint32_t BASE = 0x08800000u;
static const uint32_t RETURN_PC = 0x087FF000u;

static uint32_t I(unsigned op, unsigned rs, unsigned rt, int imm) {
    return (op << 26) | (rs << 21) | (rt << 16) | (uint16_t)imm;
}
static uint32_t R(unsigned rs, unsigned rt, unsigned rd, unsigned sa, unsigned fn) {
    return (rs << 21) | (rt << 16) | (rd << 11) | (sa << 6) | fn;
}
static void put(unsigned index, uint32_t word) { psp_s32(BASE + index * 4, word); interp_invalidate(BASE + index * 4, 4); }   // el mismo hueco de codigo se reescribe en cada caso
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


    // Independent integer ALU vectors: shifts, comparisons, immediates and HI/LO division.
    {
        const uint32_t p[] = {
            I(9, 0, 1, -2),                 // r1 = 0xfffffffe
            R(0, 1, 2, 1, 0x02),           // srl r2,r1,1
            R(0, 1, 3, 1, 0x03),           // sra r3,r1,1
            I(0x0B, 1, 4, -1),             // sltiu r4,r1,-1 (unsigned compare against 0xffffffff)
            I(0x0A, 1, 5, -3),             // slti r5,r1,-3
            I(0x0C, 1, 6, 0x0F0F),         // andi
            I(0x0D, 1, 7, 0x0101),         // ori
            I(0x0E, 1, 8, 0x00FF),         // xori
            R(31, 0, 0, 0, 8), 0
        };
        Ctx c = run(p, sizeof(p) / sizeof(p[0]));
        expect("srl logical", c.r[2], 0x7FFFFFFFu);
        expect("sra arithmetic", c.r[3], 0xFFFFFFFFu);
        expect("sltiu sign-extended immediate", c.r[4], 1u);
        expect("slti signed", c.r[5], 0u);
        expect("andi zero extension", c.r[6], 0x00000F0Eu);
        expect("ori zero extension", c.r[7], 0xFFFFFFFFu);
        expect("xori zero extension", c.r[8], 0xFFFFFF01u);
    }

    // Unsigned multiply/divide and signed divide edge behavior.
    {
        const uint32_t p[] = {
            I(15, 0, 1, 0xFFFF), I(13, 1, 1, 0xFFFF), // r1 = 0xffffffff
            I(9, 0, 2, 3),
            R(1, 2, 0, 0, 0x19),                       // multu
            R(0, 0, 3, 0, 0x12), R(0, 0, 4, 0, 0x10),
            R(1, 2, 0, 0, 0x1B),                       // divu
            R(0, 0, 5, 0, 0x12), R(0, 0, 6, 0, 0x10),
            R(31, 0, 0, 0, 8), 0
        };
        Ctx c = run(p, sizeof(p) / sizeof(p[0]));
        expect("multu LO", c.r[3], 0xFFFFFFFDu);
        expect("multu HI", c.r[4], 2u);
        expect("divu quotient", c.r[5], 0x55555555u);
        expect("divu remainder", c.r[6], 0u);
    }

    // Byte and halfword sign extension are independent of the compiler emitter.
    {
        psp_s32(0x09000200u, 0x80FF7F01u);
        const uint32_t p[] = {
            I(0x20, 16, 1, 0), I(0x20, 16, 2, 1),
            I(0x24, 16, 3, 1), I(0x20, 16, 7, 2), I(0x21, 16, 4, 2),
            I(0x25, 16, 5, 2),
            R(31, 0, 0, 0, 8), 0
        };
        Ctx c{};
        c.r[16] = 0x09000200u;
        c.r[31] = RETURN_PC;
        for (size_t i = 0; i < sizeof(p) / sizeof(p[0]); ++i) put((unsigned)i, p[i]);
        interp_exec(c, BASE);
        expect("lb sign extension", c.r[1], 1u);
        expect("lb negative byte", c.r[2], 0x7Fu);
        expect("lbu byte", c.r[3], 0x7Fu);
        expect("lb negative byte", c.r[7], 0xFFFFFFFFu);
        expect("lh sign extension", c.r[4], 0xFFFF80FFu);
        expect("lhu zero extension", c.r[5], 0x000080FFu);
    }


    // Overlay wrappers are bank-scoped: the same guest address must only wrap
    // while the corresponding PACKFILE bank is active.
    {
        static const char cfg[] =
            "[ovl_wrappers]\n"
            "test_12 0x08A81500\n"
            "test_13 0x08A81500\n";
        const int marked = interp_load_config(cfg, sizeof(cfg) - 1);
        expect("overlay wrapper config marks both banks", (uint32_t)marked, 2u);
        const uint32_t overlay = 0x08A81500u;
        psp_s32(overlay, I(9, 0, 2, 42));
        psp_s32(overlay + 4, R(31, 0, 0, 0, 8));
        psp_s32(overlay + 8, 0);
        Ctx c{};
        c.r[31] = RETURN_PC;
        interp_set_bank(12);
        interp_enter(c, overlay);
        expect("overlay bank 12 executes wrapper", (uint32_t)overlay_wrap_calls, 1u);
        expect("overlay bank 12 executes guest body", c.r[2], 42u);
        c = Ctx{}; c.r[31] = RETURN_PC;
        interp_set_bank(13);
        interp_enter(c, overlay);
        expect("overlay bank 13 has independent wrapper", (uint32_t)overlay_wrap_calls, 2u);
        expect("overlay bank 13 executes guest body", c.r[2], 42u);
        c = Ctx{}; c.r[31] = RETURN_PC;
        interp_set_bank(14);
        interp_enter(c, overlay);
        expect("unrelated overlay bank bypasses wrapper", (uint32_t)overlay_wrap_calls, 2u);
        expect("unrelated overlay still executes guest body", c.r[2], 42u);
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
void psp_wrap(uint32_t, Ctx& c, void (*o)(Ctx&)) { overlay_wrap_calls++; o(c); }
void psp_probe(uint32_t, Ctx&) {}
void psp_after(uint32_t, Ctx&) {}
void psp_sp_bad(uint32_t, uint32_t, Ctx&) {}
uint32_t psp_half(uint32_t, uint32_t, uint32_t v) { return v; }
void psp_hle(Ctx&, int) {}
void psp_call(Ctx&, uint32_t) {}
void psp_jump(Ctx&, uint32_t) {}
