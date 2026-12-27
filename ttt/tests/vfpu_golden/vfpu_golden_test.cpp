#include "cpu/vfpu_exec.h"
#include <cstdio>
#include <cmath>

static int failures = 0;
static void check(const char* name, float got, float want) {
    if (!(std::fabs(got - want) <= 1e-6f)) {
        std::fprintf(stderr, "FAIL %s: got %.9g expected %.9g\n", name, got, want);
        ++failures;
    } else std::printf("PASS %s\n", name);
}
static uint32_t vec(unsigned op, unsigned vd, unsigned vs, unsigned vt, unsigned n) {
    unsigned sz = n - 1;
    return (op << 26) | ((sz & 1) << 7) | (((sz >> 1) & 1) << 15) |
           (vt << 16) | (vs << 8) | vd;
}
int main() {
    Ctx c{};
    c.vctrl[CTRL_SPFX] = PFX_IDENT;
    c.vctrl[CTRL_TPFX] = PFX_IDENT;
    c.vctrl[CTRL_DPFX] = 0;
    // Scalar vadd.s: operands and result use the architectural scalar register mapping.
    c.v[0].f = 1.25f; c.v[32].f = 2.5f;
    vfpu_exec(c, 0, vec(0x18, 64, 0, 32, 1));
    check("vadd.s", c.v[64].f, 3.75f);

    // Quad vadd with independent lanes.
    const int lanes[4] = {0, 32, 64, 96};
    const int lhs[4] = {1, 33, 65, 97};
    const int rhs[4] = {2, 34, 66, 98};
    for (int i=0;i<4;i++) { c.v[lhs[i]].f=float(i+1); c.v[rhs[i]].f=float((i+1)*10); }
    vfpu_exec(c, 4, vec(0x18, 0, 1, 2, 4));
    for (int i=0;i<4;i++) check("vadd.q lane", c.v[lanes[i]].f, float((i+1)*11));

    // Destination prefix saturation: lane zero clamps to [0,1].
    vfpu_exec(c, 8, (0x37u<<26) | (4u<<23) | 1u);
    c.v[lhs[0]].f = -2.0f; c.v[rhs[0]].f = 0.0f;
    vfpu_exec(c, 12, vec(0x18, 0, 1, 2, 4));
    check("dpfx unsigned saturation", c.v[lanes[0]].f, 0.0f);
    check("dpfx other lane unchanged semantics", c.v[lanes[1]].f, 22.0f);

    // VCMP.Q less-than: per-lane flags plus OR/AND summary flags.
    c.vctrl[CTRL_CC] = 0x80u;
    c.v[1].f = 1.0f; c.v[33].f = 3.0f; c.v[65].f = 4.0f; c.v[97].f = NAN;
    c.v[2].f = 2.0f; c.v[34].f = 2.0f; c.v[66].f = 4.0f; c.v[98].f = 0.0f;
    vfpu_exec(c, 18, vec(0x1B, 0, 1, 2, 4) | 2u);
    if (c.vctrl[CTRL_CC] != 0x91u) {
        std::fprintf(stderr, "FAIL vcmp.q condition flags: got 0x%08X expected 0x00000091\\n", c.vctrl[CTRL_CC]);
        ++failures;
    } else std::puts("PASS vcmp.q condition flags");

    // 2x2 matrix multiplication: diag(2,3) * diag(4,5) = diag(8,15).
    c.v[0].f = 2.0f; c.v[1].f = 0.0f;
    c.v[32].f = 0.0f; c.v[33].f = 3.0f;
    c.v[4].f = 4.0f; c.v[5].f = 0.0f;
    c.v[36].f = 0.0f; c.v[37].f = 5.0f;
    vfpu_exec(c, 20, (0x3Cu << 26) | (1u << 7) | (4u << 16) | 8u);
    check("vmmul 2x2 diagonal first", c.v[8].f, 8.0f);
    check("vmmul 2x2 diagonal second", c.v[41].f, 15.0f);

    // VIIM loads a signed 16-bit immediate and clears all prefixes.
    vfpu_exec(c, 16, (0x37u<<26) | (6u<<23) | (5u<<16) | 0xFFFEu);
    check("viim signed immediate", c.v[5].f, -2.0f);
    if (c.vctrl[0] != PFX_IDENT || c.vctrl[1] != PFX_IDENT || c.vctrl[2] != 0) {
        std::fprintf(stderr, "FAIL prefix reset after viim\n"); ++failures;
    } else std::puts("PASS prefix reset after viim");

    std::printf("%d fallos en pruebas VFPU\n", failures);
    return failures ? 1 : 0;
}
