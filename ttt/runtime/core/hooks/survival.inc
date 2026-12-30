// item 91, endless Survival (modes 3 and 12): the setup holds 50 pairs at S+0x770 (2 x 0xD8 each, S+0x768 next pair, S+0x76C count).
// The count is raised at the battle start, and from the last pair on each relay reads a drawn pair from the last slot
static const uint32_t SV_S = 0x08B48A20u, SV_V = SV_S + 0x488u, SV_IDX = SV_S + 0x768u, SV_CNT = SV_S + 0x76Cu, SV_A = SV_S + 0x770u;
static int sv_n = 0, sv_l0 = 0, sv_real = -1, sv_logs = 0;
static uint32_t sv_rng = 0;
static std::vector<int> sv_last;
static bool sv_mode() { uint32_t m = psp_l32(0x08B48A28u); return m == 3 || m == 12; }
static uint32_t sv_slot(int m) { return SV_A + (uint32_t)(sv_n - 1) * 0x1B0u + (uint32_t)m * 0xD8u; }
static int sv_env() { static int v = -1; if (v < 0) { const char* e = getenv("TTT_SURV_TEST"); v = e && *e ? atoi(e) : 0; } return v; }
static uint32_t sv_rand(uint32_t n) { sv_rng ^= sv_rng << 13; sv_rng ^= sv_rng >> 17; sv_rng ^= sv_rng << 5; return n ? sv_rng % n : 0; }
// the draw starts from the battle itself (lives, ki, team energy, wave), the same on every machine of a room
static void sv_seed(int w) {
    uint32_t h = 2166136261u ^ (uint32_t)w * 0x9E3779B9u, t = psp_l32(0x08A7DBC8u), n = guest_ptr(t) ? psp_l32(t) : 0, b = n ? psp_l32(t + 4) : 0;
    auto mix = [&](uint32_t v) { for (int i = 0; i < 4; i++) { h ^= (v >> (8 * i)) & 0xFF; h *= 16777619u; } };
    for (uint32_t k = 0; guest_ptr(b) && k < n && k < 4; k++) {
        uint32_t f = b + 0x1A90u * k, mb = psp_l32(f + 0x9D0);
        mix(psp_l32(f + 0x1A34)); mix(psp_l32(f + 0x1A40));
        if (guest_ptr(mb)) { mix(psp_l32(mb + 0x2D8)); mix(psp_l32(mb + 0xA8u * (psp_l32(f + 8) & 1) + 0xC)); }
    }
    mix(sv_rng);
    if (!ws_wlan()) mix((uint32_t)std::chrono::steady_clock::now().time_since_epoch().count());
    sv_rng = h ? h : 1;
}
static void sv_draw(int idx) {
    const Roster& r = ro_get();
    bool rank = ws_wlan() && net_online_ranked();
    std::vector<int> all;
    for (auto& c : r.cells) for (int j = 0; j < c.n; j++) {
        int s = c.ids[j] == RO_RANDOM ? -1 : s3d_sys_of_menu(c.ids[j]);
        if (s >= 0 && (!rank || roster::vanilla(s))) all.push_back(s);
    }
    std::sort(all.begin(), all.end());
    all.erase(std::unique(all.begin(), all.end()), all.end());
    if (all.size() < 2) return;
    sv_seed(idx);
    size_t keep = std::min<size_t>(12, all.size() / 3);
    int step = std::max(0, idx - sv_n) / 10, lv = step == 0 ? 21 : 29, got[2] = {-1, -1}, col[2] = {0, 0};
    if (lv < sv_l0) lv = sv_l0;
    uint32_t level = step >= 2 ? AI_MASTER_TAG : (uint32_t)lv;
    for (int m = 0; m < 2; m++) {
        int s = -1;
        for (int k = 0; k < 200; k++) { s = all[sv_rand((uint32_t)all.size())]; if (s != got[0] && std::find(sv_last.begin(), sv_last.end(), s) == sv_last.end()) break; }
        got[m] = s;
        int nc = ws_wlan() ? 1 : std::max(1, psp_col_count(s));
        col[m] = (int)sv_rand((uint32_t)nc);
        sv_last.push_back(s);
        while (sv_last.size() > keep) sv_last.erase(sv_last.begin());
        uint32_t e = sv_slot(m);
        psp_s32(e, (uint32_t)s); psp_s32(e + 8, (uint32_t)col[m]); psp_s32(e + 0x10, level);
        if (sv_env()) { bool easy = idx < sv_n + 4; ef(e + 0x14, easy ? 1.0f : 100.0f); if (easy) psp_s32(e + 0x10, 0); }   // test: four easy drawn pairs, then the real level
    }
    if (sv_logs++ < 200) printf("supervivencia: oleada %d, pareja al azar %d (color %d) y %d (color %d), nivel %s, de %d personajes\n", idx + 1, got[0], col[0] + 1, got[1], col[1] + 1,
                                step >= 2 ? "Maestro" : std::to_string(lv).c_str(), (int)all.size());
}
// gate 0x088581F8, before it: ra 0x088582C4 = battle setup, which reads the first pair from the wave number V+0
static void sv_gate(uint32_t ra) {
    if (!sv_mode()) return;
    int n = (int)psp_l32(SV_CNT);
    if (n >= 2 && n <= 50) {
        sv_n = n; sv_l0 = (int)psp_l32(sv_slot(0) + 0x10); if (sv_l0 < 0 || sv_l0 > 29) sv_l0 = 0;
        psp_s32(SV_CNT, 0x10000u);
        if (sv_logs++ < 200) printf("supervivencia: %d parejas originales (la ultima %d y %d, nivel %d), despues al azar\n", n, (int)psp_l32(sv_slot(0)), (int)psp_l32(sv_slot(1)), sv_l0);
    }
    if (ra != 0x088582C4u || sv_n < 2) return;
    sv_real = -1; sv_last.clear(); sv_rng = 0;
    int v = (int)psp_l32(SV_V), t = sv_env();
    if (t > 0 && v == 0) { v = t; psp_s32(SV_V, (uint32_t)v); }
    if (t > 0) for (int i = std::min(v, sv_n - 1); i < sv_n; i++) for (int m = 0; m < 2; m++) { uint32_t e = SV_A + (uint32_t)i * 0x1B0u + (uint32_t)m * 0xD8u; ef(e + 0x14, 1.0f); psp_s32(e + 0x10, 0); }
    if (v < sv_n) for (int m = 0; m < 2; m++) sv_last.push_back((int)psp_l32(sv_slot(m)));
    if (v >= sv_n) { sv_real = v; sv_draw(v); psp_s32(SV_V, (uint32_t)sv_n - 1); }   // a saved run past the list
}
static void sv_fighters() { if (sv_real >= 0 && sv_mode()) psp_s32(SV_IDX, (uint32_t)sv_real + 1); }
// clash event states 0x0893A10C: 0xF copies the pair S+0x768 to the reserves of both rivals
static void sv_state(Ctx& c, void (*orig)(Ctx&)) {
    if (!sv_mode() || sv_n < 2) { orig(c); return; }
    if (sv_real >= 0) { psp_s32(SV_V, (uint32_t)sv_real); sv_real = -1; }
    int idx = (int)psp_l32(SV_IDX);
    if (c.r[4] != 0xFu || idx < sv_n) { orig(c); return; }
    sv_draw(idx);
    psp_s32(SV_IDX, (uint32_t)sv_n - 1);
    orig(c);
    psp_s32(SV_IDX, (uint32_t)idx);
}
// defeated rivals V+4 (the game stops at 100) and the bytes that keep the run in the save
static bool sv_count(uint32_t dir, Ctx& c, void (*orig)(Ctx&)) {
    if (dir == 0x08858058u) { uint32_t v = psp_l32(SV_V + 4); if (v < 999) psp_s32(SV_V + 4, v + 1); return true; }
    if (!sv_mode()) return false;
    uint32_t w = psp_l32(SV_V), d = psp_l32(SV_V + 4), real = sv_real >= 0 ? (uint32_t)sv_real : w;
    psp_s32(SV_V + 4, std::min(d, 255u));
    if (dir == 0x0893C650u) psp_s32(SV_V, std::min(real, 253u));
    orig(c);
    psp_s32(SV_V, w); psp_s32(SV_V + 4, d);
    return true;
}
