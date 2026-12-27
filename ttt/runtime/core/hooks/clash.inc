// clash event manager 0x0893BD50 (state at [0x08A7DBC8]+0x40): 30 Hz logic. At 60 fps, with the event active,
// it runs one tick in two; in the skipped tick the writes of the executed tick are replayed (camera, scene marks).
// TTT_CLASH60: 1 replays everything (default), 2 everything but combatants, 3 no replay, 0 off
struct Region { uint32_t base, tam; bool comb; };
static std::vector<Region> gc_regs;
static std::vector<uint32_t> gc_foto;
static std::vector<std::pair<uint32_t, uint32_t>> gc_dif;
static int gc_modo() { return patch_clash_gate.val; }
static void gc_regions() {
    gc_regs.clear();
    gc_regs.push_back({0x08A60000u, 0x08B67000u - 0x08A60000u, false});
    uint32_t t = psp_l32(0x08A7DBC8u);
    if (t >= 0x08800000u && t < 0x10000000u) {
        gc_regs.push_back({t, 0x1000u, false});
        uint32_t b = psp_l32(t + 4), n = psp_l32(t);
        if (b >= 0x08800000u && b < 0x10000000u && n && n <= 4u) gc_regs.push_back({b, 0x1A90u * n, true});
    }
    uint32_t k = psp_l32(0x08A7BBE8u);
    if (k >= 0x08800000u && k < 0x10000000u) gc_regs.push_back({k, 0x1000u, false});
    for (uint32_t i = 0; i < 4; i++) { uint32_t e = psp_l32(0x08B61178u + 4u * i); if (e >= 0x08800000u && e < 0x10000000u) gc_regs.push_back({e, 0x1800u, true}); }
}
// dash collision check 0x0891CBE0 (BT3 BtlHit_CheckClash): flag 0x6B on both (BT3 0x47) = rush clash (flag 0x85, action 0x109),
// a 0x6B / 0x6C mix (BT3 0x48, story only) = aerial clash (flag 0x86, actions 0x10A/0x10B, states 0xB..0xD). With both fighters in
// sparking (flag 0x13) one of them shows 0x6C for this check. Gameplay: always on in network battles
static bool ac_f(uint32_t cb, int n) { return (psp_l8(cb + 0xDC8u + n) | psp_l8(cb + 0xF6Au + n)) != 0; }
// aerial clash exchange window by CPU level: easy up to Normal, medium Strong/Very strong and between humans, hard Maestro
static int rv_cpu_level(int k);
static int pw_st[4];
static int si_logs = 0;
static bool ac_on() {
    static int on = 1, n = 0;
    if ((n++ & 63) == 0) { const char* e = getenv("TTT_AIR_CLASH"); on = e && *e ? atoi(e) : 1; }
    uint32_t md = psp_l32(0x08B48A28u);
    return on || (md >= 11 && md <= 13);
}
static void ac_check(Ctx& c, void (*orig)(Ctx&)) {
    uint32_t t = psp_l32(0x08A7DBC8u);
    if (!ac_on() || t < 0x08800000u || t >= 0x10000000u) { orig(c); return; }
    uint32_t cnt = psp_l32(t), base = psp_l32(t + 4), sw[4];
    int ns = 0;
    for (uint32_t i = 0; i < cnt && i < 4; i++) {
        uint32_t a = base + 0x1A90u * i;
        int oi = (int)psp_l32(a + 0x14);
        if (!psp_l32(a + 0xC) || oi <= (int)i || oi >= (int)cnt) continue;
        uint32_t b = base + 0x1A90u * (uint32_t)oi;
        if (!psp_l32(b + 0xC) || (int)psp_l32(b + 0x14) != (int)i) continue;
        if (!ac_f(a, 0x6B) || !ac_f(b, 0x6B) || ac_f(a, 0x6C) || ac_f(b, 0x6C) || !ac_f(a, 0x13) || !ac_f(b, 0x13)) continue;
        psp_s8(a + 0xDC8u + 0x6C, psp_l8(a + 0xDC8u + 0x6B)); psp_s8(a + 0xF6Au + 0x6C, psp_l8(a + 0xF6Au + 0x6B));
        psp_s8(a + 0xDC8u + 0x6B, 0); psp_s8(a + 0xF6Au + 0x6B, 0);
        sw[ns++] = a;
    }
    orig(c);
    for (int k = 0; k < ns; k++) {
        uint32_t a = sw[k];
        psp_s8(a + 0xDC8u + 0x6B, psp_l8(a + 0xDC8u + 0x6C)); psp_s8(a + 0xF6Au + 0x6B, psp_l8(a + 0xF6Au + 0x6C));
        psp_s8(a + 0xDC8u + 0x6C, 0); psp_s8(a + 0xF6Au + 0x6C, 0);
        static int logs = 0;
        if (ac_f(a, 0x86) && logs < 20) { logs++; printf("choque: aereo en sparking (luchadores %u y %u, mapa con %u rutas)\n", psp_l32(a + 0x2C), psp_l32(base + 0x1A90u * psp_l32(a + 0x14) + 0x2C), psp_l32(0x08A7E698u) ? psp_l32(psp_l32(0x08A7E698u) + 8) : 0); }
    }
}

// aerial clash exchange: the manager (0x08939E6C) gives the point to the first fighter when his result is >= 0, else to the second
// one, whatever the second pressed (player against CPU in story mode). Between two humans the right press scores (the earlier of
// two), a miss scores for nobody (alternating after 10 exchanges so it ends); with one CPU the human scores when right, else the CPU.
// At 60 the wait before each strike ([f+0x408], 18/15/12 ticks by level) is counted on one tick in two
static uint32_t af_addr = 0, af_val = 0, af_cnt = 0, af_cv = 0;
static void ac_fair(uint32_t t) {
    af_addr = af_cnt = 0;
    uint32_t cnt = psp_l32(t), b = psp_l32(t + 4), f2[2];
    int nf = 0;
    for (uint32_t i = 0; i < cnt && i < 8 && nf < 2; i++) { uint32_t f = b + 0x1A90u * i; if (psp_l32(f + 0xC) && psp_l32(f + 0x984) == 0x10B) f2[nf++] = f; }
    if (nf < 2 || !ac_f(f2[0], 0xF7) || !ac_f(f2[1], 0xF7)) return;
    int32_t r[2] = {(int32_t)psp_l32(f2[0] + 0xB6C), (int32_t)psp_l32(f2[1] + 0xB6C)};
    int32_t sc[2] = {(int32_t)psp_l32(f2[0] + 0xB64), (int32_t)psp_l32(f2[1] + 0xB64)};
    bool cpu[2] = {psp_l8(f2[0] + 0x1690) != 0, psp_l8(f2[1] + 0x1690) != 0};
    uint32_t ex = psp_l32(t + 0xB4);
    int ow = r[0] >= 0 ? 0 : 1, w = ow;
    if (cpu[0] != cpu[1]) { int h = cpu[0] ? 1 : 0; w = r[h] >= 0 ? h : 1 - h; }
    else if (!cpu[0]) {
        if (r[0] >= 0 && r[1] >= 0) w = r[0] < r[1] ? 0 : r[1] < r[0] ? 1 : -1;
        else w = r[0] >= 0 ? 0 : r[1] >= 0 ? 1 : -1;
        if (w < 0 && ex >= 9) w = (int)(ex & 1);
    }
    if (w >= 0 && w != ow) { af_addr = f2[0] + 0xB6C; af_val = (uint32_t)r[0]; psp_s32(af_addr, w == 0 ? 0u : 0xFFFFFFFFu); }
    else if (w < 0) { af_cnt = f2[ow] + 0xB64; af_cv = (uint32_t)sc[ow]; psp_s32(af_cnt, af_cv - 1); }
}
static void ac_manager(Ctx& c, void (*orig)(Ctx&), uint32_t t, uint32_t st) {
    if (st == 0xC) ac_fair(t);
    orig(c);
    if (af_addr) { psp_s32(af_addr, af_val); af_addr = 0; }
    if (af_cnt) { if (psp_l32(af_cnt) != af_cv) psp_s32(af_cnt, af_cv); af_cnt = 0; }
}

static int32_t si_level(uint32_t t) {
    uint32_t cnt = psp_l32(t), b = psp_l32(t + 4);
    int lv = -1;
    for (uint32_t i = 0; i < cnt && i < 8; i++) {
        uint32_t f = b + 0x1A90u * i, a = psp_l32(f + 0x984);
        if (psp_l32(f + 0xC) && (a == 0x10A || a == 0x10B) && psp_l8(f + 0x1690) && psp_l32(f) < 4u) lv = std::max(lv, rv_cpu_level((int)psp_l32(f)));
    }
    return lv < 0 ? 1 : lv == 0 ? 0 : lv == 3 ? 2 : 1;
}
static void clash_manager_in(Ctx& c, void (*orig)(Ctx&));
static void clash_manager(Ctx& c, void (*orig)(Ctx&)) {
    uint32_t t = psp_l32(0x08A7DBC8u);
    bool ok = t >= 0x08800000u && t < 0x10000000u;
    uint32_t st = ok ? psp_l32(t + 0x40) : 0;
    int32_t lv = ok && st >= 0xB && st <= 0xD && ac_on() ? si_level(t) : -1;
    if (lv >= 0) {
        static uint32_t st_prev = 0;
        if (st_prev != st && st == 0xB && si_logs < 30) { si_logs++; printf("choque: nivel del intercambio %d -> %d\n", (int)psp_l32(t + 0xB0), lv); }
        st_prev = st;
        psp_s32(t + 0xB0, (uint32_t)lv);
    }
    clash_manager_in(c, orig);
    if (lv >= 0) psp_s32(t + 0xB0, (uint32_t)lv);
}
static void clash_manager_in(Ctx& c, void (*orig)(Ctx&)) {
    int modo = gc_modo();
    uint32_t t = psp_l32(0x08A7DBC8u);
    bool ok = t >= 0x08800000u && t < 0x10000000u;
    uint32_t st = ok ? psp_l32(t + 0x40) : 0;
    static uint32_t st_last = 0;
    st_last = st;
    // TTT's aerial clash step returns early while not exactly two fighters are in 0x10B, so its end (state 0xD) never comes back to 0;
    // as BT3 (BtlClash_UpdateC), once fewer than two fighters are in the clash actions 0x10A/0x10B the sequence is over
    if (ok && st >= 0xB && st <= 0xD) {
        uint32_t cnt = psp_l32(t), b = psp_l32(t + 4);
        int in = 0;
        for (uint32_t i = 0; i < cnt && i < 8; i++) { uint32_t f = b + 0x1A90u * i, a = psp_l32(f + 0x984); if (psp_l32(f + 0xC) && (a == 0x10A || a == 0x10B)) in++; }
        if (in < 2) { psp_s32(t + 0x40, 0); st = st_last = 0; printf("choque: aereo terminado, estado a 0\n"); }
        if (tick_odd && battle60()) {
            int32_t lv = (int32_t)psp_l32(t + 0xB0), wait = lv == 0 ? 18 : lv == 2 ? 12 : 15;
            for (uint32_t i = 0; i < cnt && i < 8; i++) {
                uint32_t f = b + 0x1A90u * i, an = psp_l32(f + 0x9B0);
                int32_t k = (int32_t)psp_l32(f + 0x408);
                if (psp_l32(f + 0xC) && psp_l32(f + 0x984) == 0x10B && (an == 0x3B || an == 0x40 || an == 0x4C || an == 0x4F) && k > 0 && k < wait) psp_s32(f + 0x408, (uint32_t)(k - 1));
            }
        }
    }
    if (!modo || !battle_active() || !ok || st == 0) { if (ok) ac_manager(c, orig, t, st); else orig(c); gc_dif.clear(); }
    else if (tick_odd) {
        if (modo != 3) for (auto& d : gc_dif) psp_s32(d.first, d.second);
        return;
    } else {
        gc_regions();
        size_t tot = 0; for (auto& r : gc_regs) tot += r.tam / 4;
        gc_foto.resize(tot);
        size_t k = 0; for (auto& r : gc_regs) for (uint32_t i = 0; i < r.tam; i += 4) gc_foto[k++] = psp_l32(r.base + i);
        ac_manager(c, orig, t, st);
        gc_dif.clear();
        k = 0;
        for (auto& r : gc_regs) for (uint32_t i = 0; i < r.tam; i += 4, k++) {
            uint32_t v = psp_l32(r.base + i);
            if (v != gc_foto[k] && !(modo == 2 && r.comb) && gc_dif.size() < 16384) gc_dif.push_back({r.base + i, v});
        }
        if (gc_dif.size() >= 16384) gc_dif.clear();
    }
}

struct RandTick { uint32_t tick, total, pair_v, n, ra[6], cnt[6]; };
static RandTick rand_ring[256];
static uint32_t rand_pos = 0, rand_n = 0, rand_ra[6], rand_cnt[6];
static void rand_note(uint32_t ra) {
    for (uint32_t i = 0; i < rand_n; i++) if (rand_ra[i] == ra) { rand_cnt[i]++; return; }
    if (rand_n < 6) { rand_ra[rand_n] = ra; rand_cnt[rand_n++] = 1; }
}
static void rand_close() {
    RandTick& r = rand_ring[rand_pos++ & 255];
    r.tick = tick_local; r.total = psp_l32(0x08A7E8B4u); r.pair_v = tick_odd ? 1 : 0; r.n = rand_n;
    memcpy(r.ra, rand_ra, sizeof r.ra); memcpy(r.cnt, rand_cnt, sizeof r.cnt);
    rand_n = 0;
}
// the shake (0x089AD480, camera and fighters) differs between instances: with its own
// Mersenne Twister (state 0x08B40E00, index 0x08A7E8B0, count 0x08A7E8B4) it does not desync the shared rand
static bool rand_private = false;
static void shake_private(Ctx& c, void (*orig)(Ctx&)) {
    static int on = -1; if (on < 0) { const char* e = getenv("TTT_RUMBLE_PRIVATE"); on = e ? atoi(e) : 1; }
    if (!on) { orig(c); return; }
    const uint32_t EST = 0x08B40E00u, TAM = 0x9C0u;
    static uint8_t mt[0x9C0]; static uint32_t idx = 0, cnt = 0; static bool ready = false;
    static uint8_t g[0x9C0];
    uint8_t* m = psp_p(EST);
    if (!ready) { memcpy(mt, m, TAM); idx = psp_l32(0x08A7E8B0u); ready = true; }
    memcpy(g, m, TAM);
    uint32_t gi = psp_l32(0x08A7E8B0u), gc = psp_l32(0x08A7E8B4u);
    memcpy(m, mt, TAM); psp_s32(0x08A7E8B0u, idx); psp_s32(0x08A7E8B4u, cnt);
    rand_private = true;
    orig(c);
    rand_private = false;
    memcpy(mt, m, TAM); idx = psp_l32(0x08A7E8B0u); cnt = psp_l32(0x08A7E8B4u);
    memcpy(m, g, TAM); psp_s32(0x08A7E8B0u, gi); psp_s32(0x08A7E8B4u, gc);
}
static void rand_dump(uint32_t phase) {
    static int times = 0;
    if (times++ >= 4) return;
    uint32_t n = rand_pos < 256 ? rand_pos : 256;
    printf("net: rand volcado (fase %u), tick %u, cuenta %u\n", phase, tick_local, psp_l32(0x08A7E8B4u));
    for (uint32_t i = 0; i < n; i++) {
        RandTick& r = rand_ring[(rand_pos - n + i) & 255];
        if (!r.n) continue;
        printf("net: rand tick %u cuenta %u %s:", r.tick, r.total, r.pair_v ? "impar" : "par");
        for (uint32_t j = 0; j < r.n; j++) printf(" 0x%08X x%u", r.ra[j], r.cnt[j]);
        printf("\n");
    }
}
