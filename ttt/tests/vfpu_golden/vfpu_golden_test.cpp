#include "cpu/vfpu_exec.h"
#include <cstdio>
#include <cmath>
#include <cfenv>
#include <cstdlib>
#include <cstring>

uint8_t* psp_mem;
uint32_t psp_mem_mask = 0x0FFFFFFFu;

static int failures = 0;
static void check(const char* name, float got, float want) {
    if (!(std::fabs(got - want) <= 1e-6f)) {
        std::fprintf(stderr, "FAIL %s: got %.9g expected %.9g\n", name, got, want);
        ++failures;
    } else std::printf("PASS %s\n", name);
}
static void check_i(const char* name, int32_t got, int32_t want) {
    if (got != want) {
        std::fprintf(stderr, "FAIL %s: got %d expected %d\n", name, got, want);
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

    // SPFX: reverse quad swizzle and negate exactly one selected lane.
    c.vctrl[CTRL_SPFX] = 0x1Bu | (1u << 17); // selectors 3,2,1,0; negate lane 1
    c.vctrl[CTRL_TPFX] = PFX_IDENT;
    c.vctrl[CTRL_DPFX] = 0;
    c.v[1].f = 10.0f; c.v[33].f = 20.0f; c.v[65].f = 30.0f; c.v[97].f = 40.0f;
    for (int i=0;i<4;i++) c.v[rhs[i]].f = 0.0f;
    vfpu_exec(c, 14, vec(0x18, 0, 1, 2, 4));
    check("spfx reverse swizzle lane 0", c.v[lanes[0]].f, 40.0f);
    check("spfx reverse swizzle and negate lane 1", c.v[lanes[1]].f, -30.0f);
    check("spfx reverse swizzle lane 2", c.v[lanes[2]].f, 20.0f);
    check("spfx reverse swizzle lane 3", c.v[lanes[3]].f, 10.0f);

    // SPFX absolute-value and per-lane negation are independent controls.
    c.vctrl[CTRL_SPFX] = 0xE4u | (1u << 8) | (1u << 19);
    c.vctrl[CTRL_TPFX] = PFX_IDENT;
    for (int i=0;i<4;i++) { c.v[lhs[i]].f = -float(i + 2); c.v[rhs[i]].f = 0.0f; }
    vfpu_exec(c, 15, vec(0x18, 0, 1, 2, 4));
    check("spfx absolute lane", c.v[lanes[0]].f, 2.0f);
    check("spfx untouched sign lane", c.v[lanes[1]].f, -3.0f);
    check("spfx negate lane", c.v[lanes[3]].f, 5.0f);

    // TPFX constants select {0, 1, 2, 0.5} independently for each quad lane.
    c.vctrl[CTRL_SPFX] = PFX_IDENT;
    c.vctrl[CTRL_TPFX] = 0xE4u | (0xFu << 12);
    for (int i=0;i<4;i++) { c.v[lhs[i]].f = 0.0f; c.v[rhs[i]].f = 99.0f; }
    vfpu_exec(c, 15, vec(0x18, 0, 1, 2, 4));
    check("tpfx constant lane 0", c.v[lanes[0]].f, 0.0f);
    check("tpfx constant lane 1", c.v[lanes[1]].f, 1.0f);
    check("tpfx constant lane 2", c.v[lanes[2]].f, 2.0f);
    check("tpfx constant lane 3", c.v[lanes[3]].f, 0.5f);

    // DPFX lane mask preserves the old destination while other lanes are written.
    c.vctrl[CTRL_SPFX] = PFX_IDENT;
    c.vctrl[CTRL_TPFX] = PFX_IDENT;
    c.vctrl[CTRL_DPFX] = (1u << 10);
    for (int i=0;i<4;i++) { c.v[lhs[i]].f = float(i + 1); c.v[rhs[i]].f = 10.0f; }
    c.v[lanes[2]].f = 77.0f;
    vfpu_exec(c, 16, vec(0x18, 0, 1, 2, 4));
    check("dpfx mask writes lane 0", c.v[lanes[0]].f, 11.0f);
    check("dpfx mask preserves lane 2", c.v[lanes[2]].f, 77.0f);
    check("dpfx mask writes lane 3", c.v[lanes[3]].f, 14.0f);

    // VCMP.Q less-than: per-lane flags plus OR/AND summary flags.
    c.vctrl[CTRL_CC] = 0x80u;
    c.v[1].f = 1.0f; c.v[33].f = 3.0f; c.v[65].f = 4.0f; c.v[97].f = NAN;
    c.v[2].f = 2.0f; c.v[34].f = 2.0f; c.v[66].f = 4.0f; c.v[98].f = 0.0f;
    vfpu_exec(c, 18, vec(0x1B, 0, 1, 2, 4) | 2u);
    if (c.vctrl[CTRL_CC] != 0x91u) {
        std::fprintf(stderr, "FAIL vcmp.q condition flags: got 0x%08X expected 0x00000091\n", c.vctrl[CTRL_CC]);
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

    // Matrix-size coverage: 3x3 and 4x4 diagonal products.
    auto set_diag = [&](int base, int order, const float* diag) {
        int regs[16]; regs_mat(regs, base, order);
        for (int row=0; row<order; ++row)
            for (int col=0; col<order; ++col)
                c.v[regs[col * 4 + row]].f = row == col ? diag[row] : 0.0f;
    };
    auto check_diag = [&](const char* name, int base, int order, const float* diag) {
        int regs[16]; regs_mat(regs, base, order);
        for (int i=0; i<order; ++i)
            check(name, c.v[regs[i * 4 + i]].f, diag[i]);
    };
    const float a3[3] = {2.0f, 3.0f, 4.0f}, b3[3] = {5.0f, 6.0f, 7.0f};
    const float want3[3] = {10.0f, 18.0f, 28.0f};
    set_diag(8, 3, a3); set_diag(16, 3, b3);
    vfpu_exec(c, 24, vec(0x3C, 24, 8, 16, 3));
    check_diag("vmmul 3x3 diagonal", 24, 3, want3);

    const float a4[4] = {2.0f, 3.0f, 4.0f, 5.0f}, b4[4] = {3.0f, 4.0f, 5.0f, 6.0f};
    const float want4[4] = {6.0f, 12.0f, 20.0f, 30.0f};
    set_diag(32, 4, a4); set_diag(40, 4, b4);
    vfpu_exec(c, 28, vec(0x3C, 48, 32, 40, 4));
    check_diag("vmmul 4x4 diagonal", 48, 4, want4);

    // VTFM 3x3: diagonal matrix transforms a vector lane by lane.
    set_diag(56, 3, a3);
    int vin[4], vout[4]; regs_vec(vin, 3, 3); regs_vec(vout, 6, 3);
    c.v[vin[0]].f = 2.0f; c.v[vin[1]].f = 3.0f; c.v[vin[2]].f = 4.0f;
    vfpu_exec(c, 32, vec(0x3C, 6, 56, 3, 3) | (2u << 23));
    check("vtfm 3x3 x", c.v[vout[0]].f, 4.0f);
    check("vtfm 3x3 y", c.v[vout[1]].f, 9.0f);
    check("vtfm 3x3 z", c.v[vout[2]].f, 16.0f);

    // VIIM loads a signed 16-bit immediate and clears all prefixes.
    vfpu_exec(c, 16, (0x37u<<26) | (6u<<23) | (5u<<16) | 0xFFFEu);
    check("viim signed immediate", c.v[5].f, -2.0f);
    if (c.vctrl[0] != PFX_IDENT || c.vctrl[1] != PFX_IDENT || c.vctrl[2] != 0) {
        std::fprintf(stderr, "FAIL prefix reset after viim\n"); ++failures;
    } else std::puts("PASS prefix reset after viim");


    // Float-to-integer conversions use scaled input and architectural rounding.
    auto cvt_word = [](unsigned rs, unsigned scale, unsigned vd, unsigned vs) {
        return (0x34u << 26) | (rs << 21) | (scale << 16) |
               (vs << 8) | vd | (1u << 7) | (1u << 15);
    };
    int cvt_src[4], cvt_dst[4];
    regs_vec(cvt_src, 1, 4); regs_vec(cvt_dst, 0, 4);
    c.v[cvt_src[0]].f = 0.25f;
    c.v[cvt_src[1]].f = 0.75f;
    c.v[cvt_src[2]].f = 1.25f;
    c.v[cvt_src[3]].f = -1.25f;

    // Force a non-default host rounding mode: VFPU vf2in must stay ties-to-even.
    const int old_rounding = std::fegetround();
    std::fesetround(FE_DOWNWARD);
    vfpu_exec(c, 40, cvt_word(16, 1, 0, 1)); // vf2in.q, scale 1
    std::fesetround(old_rounding);
    check_i("vf2in nearest-even lane 0", c.v[cvt_dst[0]].i, 0); // 0.5 -> 0
    check_i("vf2in nearest-even lane 1", c.v[cvt_dst[1]].i, 2); // 1.5 -> 2
    check_i("vf2in nearest-even lane 2", c.v[cvt_dst[2]].i, 2); // 2.5 -> 2
    check_i("vf2in nearest-even lane 3", c.v[cvt_dst[3]].i, -2); // -2.5 -> -2

    vfpu_exec(c, 44, cvt_word(17, 1, 0, 1)); // vf2iz.q, truncate toward zero
    check("vf2iz trunc positive", (float)c.v[cvt_dst[1]].i, 1.0f);
    check("vf2iz trunc negative", (float)c.v[cvt_dst[3]].i, -2.0f);
    vfpu_exec(c, 48, cvt_word(18, 1, 0, 1)); // vf2iu.q, toward +infinity
    check("vf2iu ceiling positive", (float)c.v[cvt_dst[0]].i, 1.0f);
    check("vf2iu ceiling negative", (float)c.v[cvt_dst[3]].i, -2.0f);
    vfpu_exec(c, 52, cvt_word(19, 1, 0, 1)); // vf2id.q, toward -infinity
    check("vf2id floor positive", (float)c.v[cvt_dst[0]].i, 0.0f);
    check("vf2id floor negative", (float)c.v[cvt_dst[3]].i, -3.0f);

    // Float-to-integer overflow and special values saturate instead of invoking
    // undefined or implementation-dependent host conversions.
    c.v[cvt_src[0]].f = 1.0e30f;
    c.v[cvt_src[1]].f = -1.0e30f;
    c.v[cvt_src[2]].f = INFINITY;
    c.v[cvt_src[3]].f = NAN;
    vfpu_exec(c, 56, cvt_word(17, 0, 0, 1));
    check_i("vf2iz positive saturation", c.v[cvt_dst[0]].i, 2147483647);
    check_i("vf2iz negative saturation", c.v[cvt_dst[1]].i, (-2147483647 - 1));
    check_i("vf2iz infinity saturation", c.v[cvt_dst[2]].i, 2147483647);
    check_i("vf2iz NaN saturation", c.v[cvt_dst[3]].i, 2147483647);

    // vi2f converts signed 32-bit integers and applies the inverse power-of-two scale.
    int int_src[4], float_dst[4];
    regs_vec(int_src, 4, 4); regs_vec(float_dst, 8, 4);
    c.v[int_src[0]].i = 3; c.v[int_src[1]].i = -3;
    c.v[int_src[2]].i = 1024; c.v[int_src[3]].i = -1024;
    vfpu_exec(c, 60, cvt_word(20, 1, 8, 4));
    check("vi2f scaled positive", c.v[float_dst[0]].f, 1.5f);
    check("vi2f scaled negative", c.v[float_dst[1]].f, -1.5f);
    check("vi2f scaled large positive", c.v[float_dst[2]].f, 512.0f);
    check("vi2f scaled large negative", c.v[float_dst[3]].f, -512.0f);


    // Integer destinations obey DPFX masking only; saturation bits do not clamp
    // integer conversion results.
    c.vctrl[CTRL_SPFX] = PFX_IDENT;
    c.vctrl[CTRL_DPFX] = (1u << 9) | 1u; // mask lane 1, set lane-0 saturation
    for (int i = 0; i < 4; ++i) c.v[cvt_src[i]].f = float(i + 5);
    c.v[cvt_dst[1]].i = 1234567;
    vfpu_exec(c, 64, cvt_word(17, 0, 0, 1));
    check_i("vf2iz dpfx saturation ignored", c.v[cvt_dst[0]].i, 5);
    check_i("vf2iz dpfx mask preserves lane", c.v[cvt_dst[1]].i, 1234567);
    check_i("vf2iz dpfx writes unmasked lane", c.v[cvt_dst[2]].i, 7);
    c.vctrl[CTRL_DPFX] = 0;

    // vi2f accepts source swizzle only: ABS/NEG flags must not alter integers.
    c.vctrl[CTRL_SPFX] = 0x1Bu | (1u << 16); // reverse lanes plus NEG on lane 0
    vfpu_exec(c, 68, cvt_word(20, 1, 8, 4));
    check("vi2f swizzle-only lane 0", c.v[float_dst[0]].f, -512.0f);
    check("vi2f swizzle-only lane 1", c.v[float_dst[1]].f, 512.0f);
    check("vi2f swizzle-only ignores neg lane", c.v[float_dst[3]].f, 1.5f);
    c.vctrl[CTRL_SPFX] = PFX_IDENT;

    // vi2uc.q: pack four fixed-point integers into one byte word.
    auto pack_word = [](unsigned sub, unsigned n, unsigned vd, unsigned vs) {
        unsigned sz = n - 1;
        return (0x34u << 26) | (1u << 21) | (sub << 16) |
               (vs << 8) | vd | ((sz & 1u) << 7) | (((sz >> 1) & 1u) << 15);
    };
    c.v[cvt_src[0]].u = 0x3F800000u;
    c.v[cvt_src[1]].u = 0x80000000u;
    c.v[cvt_src[2]].u = 0x40000000u;
    c.v[cvt_src[3]].u = 0x7FFFFFFFu;
    c.vctrl[CTRL_SPFX] = 0x1Bu; // reverse source lanes (swizzle only)
    c.vctrl[CTRL_DPFX] = 0;
    vfpu_exec(c, 72, pack_word(28, 4, 0, 1));
    check_i("vi2uc reverse packed bytes", (int32_t)c.v[0].u, (int32_t)0x7F0080FFu);

    // Packed output mask preserves the destination scalar.
    c.vctrl[CTRL_DPFX] = 1u << 8;
    c.v[0].u = 0xA5A5A5A5u;
    vfpu_exec(c, 76, pack_word(28, 4, 0, 1));
    check_i("vi2uc destination mask", (int32_t)c.v[0].u, (int32_t)0xA5A5A5A5u);
    c.vctrl[CTRL_DPFX] = 0;
    c.vctrl[CTRL_SPFX] = PFX_IDENT;

    // vi2s.q packs the high halfword of each integer into two output words.
    c.v[cvt_src[0]].u = 0x12345678u; c.v[cvt_src[1]].u = 0x89ABCDEFu;
    c.v[cvt_src[2]].u = 0xFEDCBA98u; c.v[cvt_src[3]].u = 0x76543210u;
    vfpu_exec(c, 80, pack_word(31, 4, 0, 1));
    check_i("vi2s packed word 0", (int32_t)c.v[0].u, (int32_t)0x89AB1234u);
    check_i("vi2s packed word 1", (int32_t)c.v[32].u, (int32_t)0x7654FEDCu);

    // vs2i.p unpacks both halfwords from two source words into four integers.
    int pair_src[2], unpack_dst[4];
    regs_vec(pair_src, 1, 2); regs_vec(unpack_dst, 0, 4);
    c.v[pair_src[0]].u = 0x8001FFFFu;
    c.v[pair_src[1]].u = 0x7FFF0001u;
    vfpu_exec(c, 84, pack_word(27, 2, 0, 1));
    check_i("vs2i unpack low short", (int32_t)c.v[unpack_dst[0]].u, (int32_t)0xFFFF0000u);
    check_i("vs2i unpack high short", (int32_t)c.v[unpack_dst[1]].u, (int32_t)0x80010000u);
    check_i("vs2i unpack second word low", (int32_t)c.v[unpack_dst[2]].u, (int32_t)0x00010000u);
    check_i("vs2i unpack second word high", (int32_t)c.v[unpack_dst[3]].u, (int32_t)0x7FFF0000u);


    // Eight architectural RCX registers preserve the random stream per context.
    Ctx rng_a{}, rng_b{};
    auto rng_seed_word = [](unsigned vs) {
        return (0x34u << 26) | (1u << 21) | (vs << 8); // vrnds.s vs
    };
    auto rng_vec_word = [](unsigned sub, unsigned vd, unsigned n) {
        unsigned sz = n - 1;
        return (0x34u << 26) | (1u << 21) | (sub << 16) |
               vd | ((sz & 1u) << 7) | (((sz >> 1) & 1u) << 15);
    };
    int seed_a[1], seed_b[1], rand_a[4], rand_b[4];
    regs_vec(seed_a, 4, 1); regs_vec(seed_b, 4, 1);
    regs_vec(rand_a, 4, 4); regs_vec(rand_b, 4, 4);
    rng_a.v[seed_a[0]].u = 0x10203040u;
    rng_b.v[seed_b[0]].u = 0x10203040u;
    vfpu_exec(rng_a, 88, rng_seed_word(4));
    vfpu_exec(rng_b, 88, rng_seed_word(4));
    vfpu_exec(rng_a, 92, rng_vec_word(1, 4, 4));
    vfpu_exec(rng_b, 92, rng_vec_word(1, 4, 4));
    const uint32_t rng_first[4] = {0xD029F615u, 0xAE3460ECu, 0x73E4D7B8u, 0x07FF551Cu};
    for (int i = 0; i < 4; ++i) {
        check_i("vfpu rng hardware-model golden", (int32_t)rng_a.v[rand_a[i]].u, (int32_t)rng_first[i]);
        check_i("vfpu rng context reproducibility", (int32_t)rng_a.v[rand_a[i]].u, (int32_t)rng_b.v[rand_b[i]].u);
    }
    rng_a.v[seed_a[0]].u = 0x55667788u;
    vfpu_exec(rng_a, 96, rng_seed_word(4));
    vfpu_exec(rng_a, 100, rng_vec_word(1, 4, 4));
    vfpu_exec(rng_b, 100, rng_vec_word(1, 4, 4));
    const uint32_t rng_second[4] = {0xD3372098u, 0xA2F9AED9u, 0xB5CF5F3Fu, 0xC1179628u};
    for (int i = 0; i < 4; ++i)
        check_i("vfpu rng state isolated after reseed", (int32_t)rng_b.v[rand_b[i]].u, (int32_t)rng_second[i]);

    // vsbn.s replaces the exponent field (modulo 256), rather than using ldexp().
    {
        int vs_[1], vt_[1], vd_[1];
        regs_vec(vs_, 1, 1); regs_vec(vt_, 2, 1); regs_vec(vd_, 3, 1);
        c.vctrl[CTRL_SPFX] = PFX_IDENT; c.vctrl[CTRL_TPFX] = PFX_IDENT; c.vctrl[CTRL_DPFX] = 0;
        c.v[vs_[0]].u = 0x3FC00000u; // 1.5
        c.v[vt_[0]].f = 3.0f;
        vfpu_exec(c, 100, vec(0x18, 3, 1, 2, 1) | (2u << 23));
        check_i("vsbn.s normal exponent replacement", (int32_t)c.v[vd_[0]].u, (int32_t)0x41400000u); // 12.0
        c.v[vt_[0]].f = 128.0f;
        vfpu_exec(c, 104, vec(0x18, 3, 1, 2, 1) | (2u << 23));
        check_i("vsbn.s exponent wraps to 255", (int32_t)c.v[vd_[0]].u, (int32_t)0x7FC00000u);
        c.v[vt_[0]].f = 129.0f;
        vfpu_exec(c, 108, vec(0x18, 3, 1, 2, 1) | (2u << 23));
        check_i("vsbn.s exponent wraps to zero", (int32_t)c.v[vd_[0]].u, (int32_t)0x00400000u);
        c.v[vs_[0]].u = 0x80000000u;
        c.v[vt_[0]].f = 4.0f;
        vfpu_exec(c, 112, vec(0x18, 3, 1, 2, 1) | (2u << 23));
        check_i("vsbn.s preserves negative zero", (int32_t)c.v[vd_[0]].u, (int32_t)0x80000000u);
        c.v[vs_[0]].u = 0x7FC12345u;
        vfpu_exec(c, 116, vec(0x18, 3, 1, 2, 1) | (2u << 23));
        check_i("vsbn.s preserves NaN payload", (int32_t)c.v[vd_[0]].u, (int32_t)0x7FC12345u);
        c.v[vs_[0]].u = 0x3FC00000u;
        c.vctrl[CTRL_DPFX] = 1u << 8;
        c.v[vd_[0]].u = 0xDEADBEEFu;
        vfpu_exec(c, 120, vec(0x18, 3, 1, 2, 1) | (2u << 23));
        check_i("vsbn.s destination mask", (int32_t)c.v[vd_[0]].u, (int32_t)0xDEADBEEFu);
        c.vctrl[CTRL_DPFX] = 0;
    }

    // vdiv.p/t/q ignore all prefixes; unlike vdiv.s they operate on raw lanes.
    c.vctrl[CTRL_SPFX] = 0xE4u | (0xFu << 16); // negate all source lanes
    c.vctrl[CTRL_TPFX] = PFX_IDENT;
    c.vctrl[CTRL_DPFX] = 1u; // clamp lane 0; vector vdiv must ignore it
    int div_src[2], div_rhs[2], div_dst[2];
    regs_vec(div_src, 1, 2); regs_vec(div_rhs, 2, 2); regs_vec(div_dst, 3, 2);
    c.v[div_src[0]].f = 8.0f; c.v[div_src[1]].f = 18.0f;
    c.v[div_rhs[0]].f = 2.0f; c.v[div_rhs[1]].f = 3.0f;
    vfpu_exec(c, 104, vec(0x18, 3, 1, 2, 2) | (7u << 23));
    check("vdiv.p ignores source prefix", c.v[div_dst[0]].f, 4.0f);
    check("vdiv.p ignores destination prefix", c.v[div_dst[1]].f, 6.0f);
    c.vctrl[CTRL_SPFX] = PFX_IDENT;
    c.vctrl[CTRL_TPFX] = PFX_IDENT;
    c.vctrl[CTRL_DPFX] = 0;


    // vf2h.p/q packs pairs of float32 lanes into halfwords (truncate mantissa).
    auto half_word = [](unsigned sub, unsigned vs, unsigned vd, unsigned n) {
        unsigned sz = n - 1;
        return (0x34u << 26) | (1u << 21) | (sub << 16) |
               (vs << 8) | vd | ((sz & 1u) << 7) | (((sz >> 1) & 1u) << 15);
    };
    int half_src[4], half_packed[2], half_unpacked[4];
    regs_vec(half_src, 1, 4); regs_vec(half_packed, 4, 2); regs_vec(half_unpacked, 8, 4);
    c.v[half_src[0]].f = 1.0f; c.v[half_src[1]].f = -2.0f;
    c.v[half_src[2]].f = 0.5f; c.v[half_src[3]].f = 3.0f;
    c.vctrl[CTRL_SPFX] = PFX_IDENT; c.vctrl[CTRL_DPFX] = 0;
    vfpu_exec(c, 108, half_word(18, 1, 4, 4)); // vf2h.q
    check_i("vf2h.q packed pair 0", (int32_t)c.v[half_packed[0]].u, (int32_t)0xC0003C00u);
    check_i("vf2h.q packed pair 1", (int32_t)c.v[half_packed[1]].u, (int32_t)0x42003800u);
    vfpu_exec(c, 112, half_word(19, 4, 8, 2)); // vh2f.p
    check("vh2f.p lane 0", c.v[half_unpacked[0]].f, 1.0f);
    check("vh2f.p lane 1", c.v[half_unpacked[1]].f, -2.0f);
    check("vh2f.p lane 2", c.v[half_unpacked[2]].f, 0.5f);
    check("vh2f.p lane 3", c.v[half_unpacked[3]].f, 3.0f);


    // VFPU vmin/vmax follow fminf/fmaxf: one NaN selects the numeric operand.
    c.vctrl[CTRL_SPFX] = PFX_IDENT; c.vctrl[CTRL_TPFX] = PFX_IDENT; c.vctrl[CTRL_DPFX] = 0;
    c.v[1].f = NAN; c.v[2].f = 7.0f;
    vfpu_exec(c, 116, vec(0x1B, 0, 1, 2, 1) | (2u << 23));
    check("vmin selects numeric operand with NaN", c.v[0].f, 7.0f);
    c.v[1].f = -3.0f; c.v[2].f = NAN;
    vfpu_exec(c, 120, vec(0x1B, 0, 1, 2, 1) | (3u << 23));
    check("vmax selects numeric operand with NaN", c.v[0].f, -3.0f);


    // VIIM and VFIM honor destination saturation and write masks.
    c.vctrl[CTRL_DPFX] = 1u; // clamp lane 0 to [0,1]
    vfpu_exec(c, 124, (0x37u << 26) | (6u << 23) | (4u << 16) | 0xFFFEu);
    check("viim destination saturation", c.v[4].f, 0.0f);
    c.vctrl[CTRL_DPFX] = 1u; // each VFPU instruction consumes its destination prefix
    vfpu_exec(c, 128, (0x37u << 26) | (7u << 23) | (4u << 16) | 0x4000u); // 2.0 -> 1.0
    check("vfim destination saturation", c.v[4].f, 1.0f);
    c.vctrl[CTRL_DPFX] = (1u << 8); // mask scalar destination
    c.v[4].f = 19.0f;
    vfpu_exec(c, 132, (0x37u << 26) | (6u << 23) | (4u << 16) | 0x0007u);
    check("viim destination mask", c.v[4].f, 19.0f);
    c.vctrl[CTRL_DPFX] = 0;

    // ---- transferencias de memoria VFPU y registros ----------------------------------------------
    psp_mem = (uint8_t*)calloc(0x10000000u, 1);
    auto mem_op = [](unsigned op, unsigned vt, unsigned rs, int off, bool wb = false) {
        unsigned hi = (op == 0x32 || op == 0x3A) ? ((vt >> 5) & 3) : ((vt >> 5) & 1);
        return (op << 26) | (rs << 21) | ((vt & 31) << 16) | ((unsigned)off & 0xFFFCu) | hi | (wb ? 2u : 0u);
    };
    const uint32_t BASE = 0x08900000u;
    for (int i = 0; i < 16; i++) psp_s32(BASE + 4 * i, 0x100u + (unsigned)i);   // W0..W15 = 0x100 + i
    c.r[5] = BASE;
    // lv.s con la parte alta del registro en los bits bajos de la instruccion (S133 = 0x5D)
    for (int i = 0; i < 128; i++) c.v[i].u = 0xDEAD0000u + (unsigned)i;
    vfpu_exec(c, 0, mem_op(0x32, 0x5D, 5, 8));
    check_i("lv.s carga W2 en S133", (int32_t)c.v[vfpu_scalar_slot(0x5D)].u, 0x102);
    check_i("lv.s no toca el vecino", (int32_t)c.v[vfpu_scalar_slot(0x5D) + 1].u, (int32_t)(0xDEAD0000u + (unsigned)vfpu_scalar_slot(0x5D) + 1));
    c.v[vfpu_scalar_slot(0x21)].u = 0xCAFE0001u;
    vfpu_exec(c, 0, mem_op(0x3A, 0x21, 5, 0x40));
    check_i("sv.s guarda S101", (int32_t)psp_l32(BASE + 0x40), (int32_t)0xCAFE0001u);
    // lv.q / sv.q con el bit de writeback (vwb.q) y sin el
    vfpu_exec(c, 0, mem_op(0x36, 4, 5, 16));
    int q[4]; regs_vec(q, 4, 4);
    for (int i = 0; i < 4; i++) check_i("lv.q", (int32_t)c.v[q[i]].u, 0x104 + i);
    for (int wb = 0; wb < 2; wb++) {
        for (int i = 0; i < 4; i++) c.v[q[i]].u = 0xA0u + (unsigned)i + 16u * wb;
        vfpu_exec(c, 0, mem_op(0x3E, 4, 5, 0x80, wb));
        for (int i = 0; i < 4; i++) check_i("sv.q / vwb.q", (int32_t)psp_l32(BASE + 0x80 + 4 * i), (int32_t)(0xA0 + i + 16 * wb));
    }
    // lvl.q / lvr.q con la direccion en cada palabra del cuarteto (tablas escritas a mano)
    static const int LVL[4][4] = {{-1, -1, -1, 0}, {-1, -1, 0, 1}, {-1, 0, 1, 2}, {0, 1, 2, 3}};
    static const int LVR[4][4] = {{0, 1, 2, 3}, {1, 2, 3, -1}, {2, 3, -1, -1}, {3, -1, -1, -1}};
    for (int pass = 0; pass < 2; pass++)
        for (int k = 0; k < 4; k++) {
            for (int i = 0; i < 4; i++) c.v[q[i]].u = 0x7700u + (unsigned)i;
            vfpu_exec(c, 0, mem_op(0x35, 4, 5, 16 + 4 * k + (pass ? 2 : 0) * 0) | (pass ? 2u : 0u));
            for (int i = 0; i < 4; i++) {
                int src = pass ? LVR[k][i] : LVL[k][i];
                int32_t want = src < 0 ? (int32_t)(0x7700 + i) : 0x104 + src;
                check_i(pass ? "lvr.q" : "lvl.q", (int32_t)c.v[q[i]].u, want);
            }
        }
    // carga desalineada de un cuarteto con el par lvr.q + lvl.q (A+12), como hace ulv.q
    for (int k = 1; k < 4; k++) {
        for (int i = 0; i < 4; i++) c.v[q[i]].u = 0;
        vfpu_exec(c, 0, mem_op(0x35, 4, 5, 4 * k) | 2u);
        vfpu_exec(c, 0, mem_op(0x35, 4, 5, 4 * k + 12));
        for (int i = 0; i < 4; i++) check_i("ulv.q (lvr.q + lvl.q)", (int32_t)c.v[q[i]].u, 0x100 + k + i);
    }
    // svl.q / svr.q: el mismo par guarda un cuarteto desalineado
    for (int k = 1; k < 4; k++) {
        for (int i = 0; i < 16; i++) psp_s32(BASE + 0x200 + 4 * i, 0);
        for (int i = 0; i < 4; i++) c.v[q[i]].u = 0xB0u + (unsigned)i;
        vfpu_exec(c, 0, mem_op(0x3D, 4, 5, 0x200 + 4 * k) | 2u);
        vfpu_exec(c, 0, mem_op(0x3D, 4, 5, 0x200 + 4 * k + 12));
        for (int i = 0; i < 16; i++) {
            int32_t want = (i >= k && i < k + 4) ? 0xB0 + (i - k) : 0;
            check_i("usv.q (svr.q + svl.q)", (int32_t)psp_l32(BASE + 0x200 + 4 * i), want);
        }
    }
    // mfv / mtv / mfvc / mtvc
    c.r[9] = 0x12345678u;
    vfpu_exec(c, 0, (0x12u << 26) | (7u << 21) | (9u << 16) | 33u);           // mtv t1, S111
    check_i("mtv", (int32_t)c.v[vfpu_scalar_slot(33)].u, 0x12345678);
    c.r[10] = 0;
    vfpu_exec(c, 0, (0x12u << 26) | (3u << 21) | (10u << 16) | 33u);          // mfv t2, S111
    check_i("mfv", (int32_t)c.r[10], 0x12345678);
    vfpu_exec(c, 0, (0x12u << 26) | (7u << 21) | (9u << 16) | (128u + 6u));   // mtvc t1, CC
    check_i("mtvc", (int32_t)c.vctrl[6], 0x12345678);
    c.r[11] = 0;
    vfpu_exec(c, 0, (0x12u << 26) | (3u << 21) | (11u << 16) | (128u + 6u));  // mfvc t3, CC
    check_i("mfvc", (int32_t)c.r[11], 0x12345678);
    c.vctrl[6] = 0x3Fu;
    // vnop / vsync / vflush no cambian el estado ni cuentan como formas sin modelar
    unsigned before = psp_vfpu_unmodeled;
    uint32_t snapshot = c.v[3].u;
    vfpu_exec(c, 0, 0xFFFF0000u); vfpu_exec(c, 0, 0xFFFF0320u); vfpu_exec(c, 0, 0xFFFF040Du);
    check_i("vnop/vsync/vflush", (int32_t)(c.v[3].u == snapshot && psp_vfpu_unmodeled == before), 1);
    // vwbn.s uses an 8-bit immediate exponent and shifts the implicit mantissa.
    {
        auto vwbn_word = [](unsigned imm, unsigned vs, unsigned vd) {
            return 0xD3000000u | ((imm & 0xFFu) << 16) | ((vs & 0x7Fu) << 8) | (vd & 0x7Fu);
        };
        c.vctrl[CTRL_SPFX] = PFX_IDENT;
        c.vctrl[CTRL_DPFX] = 0;
        c.v[0].u = 0x3FC00000u; // 1.5, exponent 127
        vfpu_exec(c, 124, vwbn_word(127, 0, 64));
        check_i("vwbn.s zero shift preserves source", (int32_t)c.v[64].u, (int32_t)0x3FC00000u);
        vfpu_exec(c, 128, vwbn_word(128, 0, 64));
        check_i("vwbn.s right shift mantissa", (int32_t)c.v[64].u, (int32_t)0x40600000u);
        vfpu_exec(c, 132, vwbn_word(126, 0, 64));
        check_i("vwbn.s left shift mantissa", (int32_t)c.v[64].u, (int32_t)0x3F000000u);
        c.v[0].u = 0xBFC00000u;
        vfpu_exec(c, 136, vwbn_word(128, 0, 64));
        check_i("vwbn.s preserves sign", (int32_t)c.v[64].u, (int32_t)0xC0600000u);
        c.v[0].u = 0x00012345u; // exponent zero: documented OR path
        vfpu_exec(c, 140, vwbn_word(128, 0, 64));
        check_i("vwbn.s exponent-zero special path", (int32_t)c.v[64].u, (int32_t)0x40012345u);
        c.v[0].u = 0x3FC00000u;
        c.vctrl[CTRL_DPFX] = 1u << 8;
        c.v[64].u = 0xDEADBEEFu;
        vfpu_exec(c, 144, vwbn_word(128, 0, 64));
        check_i("vwbn.s destination mask", (int32_t)c.v[64].u, (int32_t)0xDEADBEEFu);
        c.vctrl[CTRL_DPFX] = 0;
    }
    // vsbz.s y vlgb.s (encodings del desensamblador de prxtool: 0xD0360000 / 0xD0370000)
    auto bits = [](float f) { uint32_t u; memcpy(&u, &f, 4); return u; };
    auto flt = [](uint32_t u) { float f; memcpy(&f, &u, 4); return f; };
    c.v[0].f = 5.0f;
    vfpu_exec(c, 0, 0xD0360000u | (0u << 8) | 64u);
    check("vsbz.s 5.0 -> 1.25", c.v[64].f, 1.25f);
    c.v[0].f = 0.0f; c.v[64].f = 7.0f;
    vfpu_exec(c, 0, 0xD0360000u | (0u << 8) | 64u);
    check("vsbz.s 0 pasa", c.v[64].f, 0.0f);
    c.v[0].u = 0x7FC00001u;
    vfpu_exec(c, 0, 0xD0360000u | (0u << 8) | 64u);
    check_i("vsbz.s NaN pasa", (int32_t)c.v[64].u, 0x7FC00001);
    c.v[0].f = 8.0f;
    vfpu_exec(c, 0, 0xD0370000u | (0u << 8) | 64u);
    check("vlgb.s 8.0 -> 3", c.v[64].f, 3.0f);
    c.v[0].f = 0.25f;
    vfpu_exec(c, 0, 0xD0370000u | (0u << 8) | 64u);
    check("vlgb.s 0.25 -> -2", c.v[64].f, -2.0f);
    c.v[0].f = 0.0f;
    vfpu_exec(c, 0, 0xD0370000u | (0u << 8) | 64u);
    check_i("vlgb.s 0 -> -inf", (int32_t)(bits(c.v[64].f) == bits(-INFINITY)), 1);
    (void)flt;
    // vpfxs/vpfxt/vpfxd: el bit 23 es don't-care
    for (int b = 0; b < 2; b++) {
        c.vctrl[CTRL_SPFX] = c.vctrl[CTRL_TPFX] = c.vctrl[CTRL_DPFX] = 0;
        vfpu_exec(c, 0, 0xDC000000u | (b << 23) | 0x12345u);
        vfpu_exec(c, 0, 0xDD000000u | (b << 23) | 0x23456u);
        vfpu_exec(c, 0, 0xDE000000u | (b << 23) | 0x0ABCu);
        check_i("vpfxs/t/d bit23", (int32_t)(c.vctrl[CTRL_SPFX] == 0x12345 && c.vctrl[CTRL_TPFX] == 0x23456 && c.vctrl[CTRL_DPFX] == 0xABC), 1);
    }
    // vt4444.q / vt5551.q / vt5650.q (0xD0598080 / 0xD05A8080 / 0xD05B8080): quad RGBA8888 -> 2 palabras de 2x16 bits
    {
        int rs_[4], rd_[4];
        regs_vec(rs_, 0, 4); regs_vec(rd_, 4, 2);
        const uint32_t px[4] = {0xFF80FF40u, 0x00112233u, 0x80FFFFFFu, 0x7F000000u};
        auto load = [&]() { for (int i = 0; i < 4; i++) c.v[rs_[i]].u = px[i]; c.v[rd_[0]].u = c.v[rd_[1]].u = 0xDEADBEEFu; };
        auto p4444 = [](uint32_t in) { return ((in >> 4) & 0xF) | ((in >> 8) & 0xF0) | ((in >> 12) & 0xF00) | ((in >> 16) & 0xF000); };
        auto p5551 = [](uint32_t in) { return ((in >> 3) & 0x1F) | ((in >> 6) & 0x3E0) | ((in >> 9) & 0x7C00) | ((in >> 16) & 0x8000); };
        auto p5650 = [](uint32_t in) { return ((in >> 3) & 0x1F) | ((in >> 5) & 0x7E0) | ((in >> 8) & 0xF800); };
        const uint32_t ops[3] = {0xD0598080u, 0xD05A8080u, 0xD05B8080u};
        const char* nm[3] = {"vt4444.q", "vt5551.q", "vt5650.q"};
        for (int k = 0; k < 3; k++) {
            uint32_t (*f)(uint32_t) = k == 0 ? +p4444 : k == 1 ? +p5551 : +p5650;
            load();
            unsigned b = psp_vfpu_unmodeled;
            vfpu_exec(c, 0, ops[k] | (4u << 0) | (0u << 8));
            check_i(nm[k], (int32_t)(c.v[rd_[0]].u == (f(px[0]) | (f(px[1]) << 16)) && c.v[rd_[1]].u == (f(px[2]) | (f(px[3]) << 16)) && psp_vfpu_unmodeled == b), 1);
        }
    }

    std::printf("%d fallos en pruebas VFPU\n", failures);
    return failures ? 1 : 0;
}
