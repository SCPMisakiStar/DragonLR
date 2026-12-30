// Kaio-ken by levels (item 86): skill id 0x18 (024_skill_param). Original: fills the ki, +5 to the 4 stats (kind 4, combatant
// +0xC68 + 24*stat + slot), drains the full ki in the skill time (+0xB30 per tick), no ki regen / hit gain / sparking, flag bytes
// +0xE89/+0x102B, end 0x08949B78. Here: x2 x3 x4 x10 x20 raised by using the skill again, no ki fill, half charge, life drain at
// x10/x20, fatigue and lockout after the end. TTT_KAIOKEN (default 1), always on in network battles
#include <chrono>
#include <cmath>
uint32_t psp_reserve(uint32_t n);
static const int KAI_N = 5;
static const int kai_atk[KAI_N] = {8, 12, 16, 28, 40}, kai_def[KAI_N] = {0, -2, -4, -8, -14}, kai_ki[KAI_N] = {6, 10, 14, 24, 36};
static const int kai_tec[KAI_N] = {8, 12, 16, 28, 40}, kai_secs[KAI_N] = {60, 45, 30, 20, 12}, kai_life[KAI_N] = {0, 0, 0, 1, 2};
static const int kai_cost[KAI_N] = {0, 1, 1, 2, 2}, kai_mul[KAI_N] = {2, 3, 4, 10, 20};
// movement speed (row 8 getter 0x089151A8), resident aura size / height / width / rise / minimum intensity, HUD portrait tint and pulse
static const float kai_spd[KAI_N] = {1.10f, 1.18f, 1.26f, 1.42f, 1.60f};
static const float kai_asz[KAI_N] = {1.0f, 1.12f, 1.25f, 1.45f, 1.7f}, kai_atl[KAI_N] = {1.0f, 1.15f, 1.35f, 1.65f, 2.0f};
static const float kai_awd[KAI_N] = {1.0f, 1.05f, 1.1f, 1.15f, 1.2f}, kai_ars[KAI_N] = {1.0f, 1.2f, 1.5f, 2.0f, 2.6f};
static const float kai_ain[KAI_N] = {0.0f, 0.35f, 0.5f, 0.7f, 0.9f}, kai_aal[KAI_N] = {1.0f, 1.3f, 1.6f, 2.0f, 2.6f};   // kai_aal: resident aura particle opacity
static const float kai_tnt[KAI_N] = {0.22f, 0.36f, 0.5f, 0.68f, 0.88f}, kai_pls[KAI_N] = {0.0f, 0.03f, 0.05f, 0.08f, 0.12f};
static const float kai_chg[KAI_N] = {0.6f, 0.5f, 0.4f, 0.3f, 0.22f}, kai_gm[KAI_N] = {0.3f, 0.5f, 0.7f, 0.9f, 1.0f};   // charge rate, game's own red body
static float kai_tcur[8];
static uint32_t kai_gb[8]; static float kai_gv[8];
static int kai_lglv[8] = {-9, -9, -9, -9, -9, -9, -9, -9}, kai_lgau[8] = {-9, -9, -9, -9, -9, -9, -9, -9};
static int kai_lv[8] = {-1, -1, -1, -1, -1, -1, -1, -1}, kai_fat[8], kai_lock[8], kai_cd[8], kai_ks[8], kai_recent[8];
static bool kai_app[8];
static uint32_t kai_acc[8], kai_base = 0;

static bool kai_on() {
    static int on = 1, n = 0;
    if ((n++ & 63) == 0) { const char* e = getenv("TTT_KAIOKEN"); on = e && *e ? atoi(e) : 1; }
    uint32_t md = psp_l32(0x08B48A28u);
    return on || (md >= 11 && md <= 13);
}
static int kai_tps() { return battle60() ? 60 : 30; }
static int kai_slot(uint32_t cb) { uint32_t s = psp_l32(cb + 0x2C); return s < 8 ? (int)s : -1; }
static bool kai_active(uint32_t cb) { return (psp_l8(cb + 0xE89) | psp_l8(cb + 0x102B)) != 0; }
static int kai_id(uint32_t cb, uint32_t sk) {
    uint32_t s = psp_l32(cb + 0x2C), o = s < 8 ? psp_l32(0x08B61178u + 4 * s) : 0, p = guest_ptr(o) ? psp_l32(o + 0x930) : 0;
    return guest_ptr(p) && sk < 2 ? (int)(int16_t)psp_l16(p + 0x10 + 2 * sk) : -1;
}
static void kai_stats(uint32_t cb, int ks, int a, int d, int k, int t) {
    const int v[4] = {a, d, k, t};
    for (int s = 0; s < 4; s++) psp_s8(cb + 0xC68u + 24u * s + (uint32_t)ks, (uint8_t)(int8_t)v[s]);
}
static uint32_t kai_guest(const Ctx& c, uint32_t fn, uint32_t a0, uint32_t a1 = 0, uint32_t a2 = 0, uint32_t a3 = 0xFFFFFFFFu) {
    Ctx c2 = c;
    c2.r[4] = a0; c2.r[5] = a1; c2.r[6] = a2; c2.r[7] = a3; c2.r[31] = 0;
    psp_call(c2, fn);
    return c2.r[2];
}
static void kai_reset_if_new() {
    uint32_t t = psp_l32(0x08A7DBC8u), b = guest_ptr(t) ? psp_l32(t + 4) : 0;
    if (b == kai_base) return;
    kai_base = b;
    for (int i = 0; i < 8; i++) { kai_lv[i] = -1; kai_fat[i] = kai_lock[i] = kai_cd[i] = kai_recent[i] = 0; kai_acc[i] = 0; kai_app[i] = false; kai_tcur[i] = 0; kai_gb[i] = 0; kai_lglv[i] = kai_lgau[i] = -9; }
}

// skill apply 0x08981C7C(combatant, slot): first use = x2, every use while active = next level; the original ki fill is undone
static void kai_apply(Ctx& c, void (*orig)(Ctx&)) {
    uint32_t cb = c.r[4], sk = c.r[5];
    int s = kai_slot(cb);
    if (!kai_on() || s < 0 || kai_id(cb, sk) != 0x18) { orig(c); return; }
    kai_reset_if_new();
    bool was = kai_active(cb);
    uint32_t ki = psp_l32(cb + 0x1A40);
    orig(c);
    psp_s32(cb + 0x1A40, ki);
    int lv = was && kai_lv[s] >= 0 ? (kai_lv[s] + 1 < KAI_N ? kai_lv[s] + 1 : KAI_N - 1) : 0;
    kai_lv[s] = lv; kai_ks[s] = sk != 0; kai_fat[s] = 0; kai_acc[s] = 0; kai_cd[s] = 10 * kai_tps();
    kai_app[s] = true; kai_recent[s] = 3 * kai_tps();
    kai_stats(cb, kai_ks[s], kai_atk[lv], kai_def[lv], kai_ki[lv], kai_tec[lv]);
    printf("kaioken: luchador %d x%d (ki %u/%u, vida %d/%d, energia %u)\n", s, kai_mul[lv], ki, psp_l32(cb + 0x1A44),
           (int)psp_l32(cb + 0x1A34), (int)psp_l32(cb + 0x1A38), guest_ptr(psp_l32(cb + 0x9D0)) ? psp_l32(psp_l32(cb + 0x9D0) + 0x2D8) : 0);
}

// skill cost 0x089A42B0(combatant, skill) in energy x 100000: raising a level costs 1 or 2 units, x20 and the lockout cannot pay
static void kai_cost_w(Ctx& c, void (*orig)(Ctx&)) {
    uint32_t cb = c.r[4], sk = c.r[5];
    orig(c);
    int s = kai_slot(cb);
    if (!kai_on() || s < 0 || kai_id(cb, sk) != 0x18) return;
    if (kai_lock[s] > 0) { c.r[2] = 9900000u; return; }
    if (!kai_active(cb) || kai_lv[s] < 0) return;
    c.r[2] = kai_lv[s] + 1 < KAI_N ? (uint32_t)kai_cost[kai_lv[s] + 1] * 100000u : 9900000u;
}

// end 0x08949B78(combatant): 5 s of fatigue (no ki regen, ki/speed -4) and 10 s before it can be used again
static void kai_end(Ctx& c, void (*orig)(Ctx&)) {
    uint32_t cb = c.r[4];
    int s = kai_slot(cb);
    bool was = s >= 0 && kai_active(cb);
    orig(c);
    if (!was || !kai_on()) return;
    int tps = kai_tps();
    printf("kaioken: luchador %d termina en x%d (ki %u, vida %d/%d)\n", s, kai_lv[s] >= 0 ? kai_mul[kai_lv[s]] : 0, psp_l32(cb + 0x1A40),
           (int)psp_l32(cb + 0x1A34), (int)psp_l32(cb + 0x1A38));
    kai_lv[s] = -1; kai_fat[s] = 5 * tps; kai_lock[s] = 10 * tps;
    kai_stats(cb, kai_ks[s], 0, 0, -4, 0);
}

// fighter tick 0x0894AFE4(combatant): levels kept, drain by level, life drain, CPU raises its level
static void kai_tick(Ctx& c, void (*orig)(Ctx&)) {
    uint32_t cb = c.r[4];
    orig(c);
    int s = kai_slot(cb);
    if (s < 0 || !kai_on() || !battle_active()) return;
    kai_reset_if_new();
    if (kai_lock[s] > 0) kai_lock[s]--;
    if (kai_recent[s] > 0) kai_recent[s]--;
    uint32_t act = psp_l32(cb + 0x984);
    if (act < 0x10C || act >= 0x112) kai_app[s] = false;
    if (kai_fat[s] > 0 && --kai_fat[s] == 0 && !kai_active(cb)) kai_stats(cb, kai_ks[s], 0, 0, 0, 0);
    if (!kai_active(cb)) { kai_lv[s] = -1; return; }
    if (kai_lv[s] < 0) return;
    int lv = kai_lv[s], tps = kai_tps();
    int32_t kmax = (int32_t)psp_l32(cb + 0x1A44), life = (int32_t)psp_l32(cb + 0x1A34), lmax = (int32_t)psp_l32(cb + 0x1A38);
    kai_stats(cb, kai_ks[s], kai_atk[lv], kai_def[lv], kai_ki[lv], kai_tec[lv]);
    if (kai_lglv[s] != lv) {   // levels after the clamp (-20..80) and the speed rate the game really uses
        kai_lglv[s] = lv;
        Ctx c2 = c; c2.r[4] = cb; c2.r[31] = 0; psp_call(c2, 0x089151A8u);
        printf("kaioken: luchador %d x%d niveles ataque %d defensa %d ki %d tecnica %d, velocidad x%.3f\n", s, kai_mul[lv], (int)kai_guest(c, 0x08914D50u, cb),
               (int)kai_guest(c, 0x08914DB0u, cb), (int)kai_guest(c, 0x08914CF0u, cb), (int)kai_guest(c, 0x08914E70u, cb), c2.f[0].f);
    }
    psp_s32(cb + 0x1A54, 0);   // no sparking: the orange bar that fills over a full gauge never grows
    int32_t rate = kmax / (kai_secs[lv] * tps);
    psp_s32(cb + 0xB30, act == 60 ? 0u : (uint32_t)(rate > 0 ? rate : 1));   // no drain while charging: the gauge never steps back between the charge motions
    if (kai_life[lv] && life > 1 && lmax > 0) {
        uint32_t div = 100u * (uint32_t)tps;
        kai_acc[s] += (uint32_t)lmax * (uint32_t)kai_life[lv];
        static int lt[8];
        int32_t d = ++lt[s] % tps ? 0 : (int32_t)(kai_acc[s] / div);   // once per second: a damage every tick keeps the game's ki gauge stepping by cells
        if (d <= 0) goto kai_nodrain;
        kai_acc[s] %= div;
        if (d > 0 && life - d > 1) { kai_guest(c, 0x08928060u, cb, (uint32_t)d, 0x41Bu); life = (int32_t)psp_l32(cb + 0x1A34); }
    }
kai_nodrain:
    if (lmax > 0 && life * 10 <= lmax) { printf("kaioken: luchador %d sin vida suficiente\n", s); kai_guest(c, 0x08949B78u, cb); return; }
    if (kai_cd[s] > 0) { kai_cd[s]--; return; }
    if (!psp_l8(cb + 0x1690) || lv + 1 >= KAI_N || (int64_t)psp_l32(cb + 0x1A40) * 2 < kmax || (int64_t)life * 5 < (int64_t)lmax * 2) return;
    uint32_t tm = psp_l32(cb + 0x9D0), cost = (uint32_t)kai_cost[lv + 1] * 100000u;
    if (!guest_ptr(tm) || psp_l32(tm + 0x2D8) < cost) return;
    kai_guest(c, 0x08927734u, cb, 0, cost);
    kai_guest(c, 0x08981C7Cu, cb, (uint32_t)kai_ks[s]);
}

// ki regen 0x0899F598: none while tired; charge rate 0x0899F488 / 0x0899F510: half while active
static void kai_regen(Ctx& c, void (*orig)(Ctx&)) {
    uint32_t cb = c.r[4];
    orig(c);
    int s = kai_slot(cb);
    if (s >= 0 && kai_fat[s] > 0 && kai_on()) c.r[2] = 0;
}
static void kai_charge(Ctx& c, void (*orig)(Ctx&)) {
    uint32_t cb = c.r[4];
    orig(c);
    int s = kai_slot(cb);
    if (s < 0 || !kai_on() || !kai_active(cb)) return;
    static int logs = 0;
    int lv = kai_lv[s] >= 0 ? kai_lv[s] : 0;
    uint32_t v = (uint32_t)(c.r[2] * kai_chg[lv]);
    if (logs < 3) { logs++; printf("kaioken: luchador %d x%d carga ki %u por tick (de %u)\n", s, kai_mul[lv], v, c.r[2]); }
    c.r[2] = v;
}

// action check 0x08988404(combatant, mask): the charge input (mask 0x80, action 0x13 -> 0x3C) is skipped with Kaio-ken; here it
// is allowed below a full gauge, except for characters whose full gauge starts sparking by itself (+0x91C flag 0x80)
static void kai_check(Ctx& c, void (*orig)(Ctx&)) {
    uint32_t cb = c.r[4];
    int s = kai_slot(cb);
    uint32_t o = s >= 0 ? psp_l32(0x08B61178u + 4u * (uint32_t)s) : 0, pr = guest_ptr(o) ? psp_l32(o + 0x91C) : 0;
    if (s < 0 || !(c.r[5] & 0x80) || !kai_active(cb) || !kai_on() || !guest_ptr(pr) || (psp_l16(pr) & 0x80)) { orig(c); return; }
    uint8_t a = psp_l8(cb + 0xE89), b = psp_l8(cb + 0x102B);
    psp_s8(cb + 0xE89, 0); psp_s8(cb + 0x102B, 0);
    orig(c);
    psp_s8(cb + 0xE89, a); psp_s8(cb + 0x102B, b);
}

// names: the technique window (text lookup 0x0883EE74 from 0x089F23D8) shows the multiplier being activated, the technique
// list the next one ("Kaio-ken x3"); the base name still goes through the port's own names (BT3 characters, mods)
static int kai_next(uint32_t cb, int s) { return kai_active(cb) && kai_lv[s] >= 0 ? (kai_lv[s] + 1 < KAI_N ? kai_lv[s] + 1 : KAI_N - 1) : 0; }
static int kai_name_rec(uint32_t cb) {
    for (uint32_t k = 0; k < 2; k++) if (kai_id(cb, k) == 0x18) return (int)k;
    return -1;
}
static uint32_t kai_label(uint32_t base, int s, int lv) {
    static uint32_t mem = 0;
    if (!mem) mem = psp_reserve(8 * KAI_N * 128);
    if (!guest_ptr(base) || s < 0 || s >= 8) return base;
    uint32_t o = mem + (uint32_t)(s * KAI_N + lv) * 128u;
    int n = 0;
    while (n < 50 && psp_l16(base + 2 * (uint32_t)n)) { psp_s16(o + 2 * (uint32_t)n, psp_l16(base + 2 * (uint32_t)n)); n++; }
    char x[8]; snprintf(x, sizeof(x), " x%d", kai_mul[lv]);
    for (int i = 0; x[i]; i++) psp_s16(o + 2 * (uint32_t)n++, (uint16_t)x[i]);
    psp_s16(o + 2 * (uint32_t)n, 0);
    return o;
}
static uint32_t kai_list_name(uint32_t cb, int rec, uint32_t base) {
    int s = kai_slot(cb);
    if (s < 0 || rec < 0 || rec > 1 || !kai_on() || kai_id(cb, (uint32_t)rec) != 0x18) return base;
    return kai_label(base, s, kai_next(cb, s));
}
static bool kai_window_name(Ctx& c) {
    if (!kai_on() || !battle_active()) return false;
    uint32_t id = c.r[4], t = psp_l32(0x08A7DBC8u);
    if (!guest_ptr(t)) return false;
    uint32_t cnt = psp_l32(t), b = psp_l32(t + 4), pick = 0;
    for (uint32_t i = 0; i < cnt && i < 8; i++) {
        uint32_t cb = b + 0x1A90u * i;
        int s = kai_slot(cb), k = psp_l32(cb + 0xC) ? kai_name_rec(cb) : -1;
        if (s < 0 || k < 0) continue;
        uint32_t o = psp_l32(0x08B61178u + 4u * (uint32_t)s), rec = guest_ptr(o) ? psp_l32(o + 0xBC) : 0;
        if (!guest_ptr(rec) || psp_l32(rec + 0x20u * (uint32_t)k + 4) != id) continue;
        uint32_t act = psp_l32(cb + 0x984);
        if (!pick || (act >= 0x10C && act < 0x112)) pick = cb;
    }
    if (!pick) return false;
    int s = kai_slot(pick);
    uint32_t act = psp_l32(pick + 0x984);
    bool doing = act >= 0x10C && act < 0x112;
    int lv = (doing ? kai_app[s] : kai_recent[s] > 0) && kai_lv[s] >= 0 ? kai_lv[s] : kai_next(pick, s);
    c.r[2] = kai_label(kai_guest(c, 0x0883EE74u, id, 0xFFFFFFFFu), s, lv);
    return true;
}

// technique list: x20 and the lockout show the row dimmed and without a cost
static bool kai_blocked(uint32_t cb, int rec) {
    int s = kai_slot(cb);
    if (s < 0 || rec < 0 || rec > 1 || !kai_on() || kai_id(cb, (uint32_t)rec) != 0x18) return false;
    return kai_lock[s] > 0 || (kai_active(cb) && kai_lv[s] >= KAI_N - 1);
}
// aura colours (node +0x3F0/+0x400/+0x410/+0x450/+0x490, RGBA floats) shifted to red while Kaio-ken is active, after 0x088B540C
static void kai_aura(uint32_t node, uint32_t slot) {
    if (!guest_ptr(node) || slot >= 8 || !kai_on()) return;
    uint32_t t = psp_l32(0x08A7DBC8u);
    if (!guest_ptr(t)) return;
    uint32_t cnt = psp_l32(t), b = psp_l32(t + 4), cb = 0;
    for (uint32_t i = 0; i < cnt && i < 8; i++) { uint32_t f = b + 0x1A90u * i; if (psp_l32(f + 0xC) && psp_l32(f + 0x2C) == slot) cb = f; }
    if (!cb || !kai_active(cb)) return;
    int lv = kai_lv[slot];
    if (lv >= 0) {   // the resident aura grows with the level (+0x60 size, set every tick by the game, capped at 0.7)
        FReg z; z.u = psp_l32(node + 0x60); z.f *= kai_asz[lv]; psp_s32(node + 0x60, z.u);
        if (kai_lgau[slot] != lv) {
            kai_lgau[slot] = lv; FReg st, in, al; st.u = psp_l32(node + 0x2C); in.u = psp_l32(node + 0x4C); al.u = psp_l32(node + 0x41C);
            printf("kaioken: aura residente casilla %u x%d tamano %.3f estado %u intensidad %.2f tipo %u alfa del color %.3f\n", slot, kai_mul[lv], z.f, st.u, in.f, psp_l32(node + 0x14) & 0xFF, al.f);
        }
    }
    static const uint32_t off[5] = {0x3F0, 0x400, 0x410, 0x450, 0x490};
    for (uint32_t k = 0; k < 5; k++) {
        float v[3];
        for (int j = 0; j < 3; j++) { uint32_t u = psp_l32(node + off[k] + 4 * j); memcpy(&v[j], &u, 4); }
        float m = v[0] > v[1] ? (v[0] > v[2] ? v[0] : v[2]) : (v[1] > v[2] ? v[1] : v[2]);
        if (!(m > 0.0f)) continue;
        float o[3] = {m, m * 0.12f, m * 0.08f};
        for (int j = 0; j < 3; j++) { uint32_t u; memcpy(&u, &o[j], 4); psp_s32(node + off[k] + 4 * j, u); }
        if (lv > 0) { FReg a; a.u = psp_l32(node + off[k] + 12); if (a.f > 0.0f && a.f <= 1.0f) { a.f = std::min(1.0f, a.f * kai_aal[lv]); psp_s32(node + off[k] + 12, a.u); } }   // more solid by level
    }
}

// is the fighter in this slot in Kaio-ken (charge aura VFX of wrappers60: kai_a_get)
static bool kai_slot_on(uint32_t slot) {
    if (slot >= 8 || !kai_on()) return false;
    uint32_t t = psp_l32(0x08A7DBC8u);
    if (!guest_ptr(t)) return false;
    uint32_t cnt = psp_l32(t), b = psp_l32(t + 4);
    for (uint32_t i = 0; i < cnt && i < 8; i++) { uint32_t f = b + 0x1A90u * i; if (psp_l32(f + 0xC) && psp_l32(f + 0x2C) == slot) return kai_active(f); }
    return false;
}
static int kai_slot_lv(uint32_t slot) { return slot < 8 && kai_lv[slot] >= 0 && kai_slot_on(slot) ? kai_lv[slot] : -1; }

// speed rate 0x089151A8(combatant) (row 8, the only lever of flight, dash and rush speeds): a direct factor per level
static void kai_speed(Ctx& c, void (*orig)(Ctx&)) {
    uint32_t cb = c.r[4];
    orig(c);
    int s = kai_slot(cb);
    if (s < 0 || kai_lv[s] < 0 || !kai_on() || !kai_active(cb)) return;
    c.f[0].f *= kai_spd[kai_lv[s]];
}

// stat sum 0x089128B4(combatant, stat, kind or -1) is capped at +-20 for every source together: Kaio-ken's kind 4 byte goes on top of
// the cap (x10/x20 reach their approved +24..+40), the whole stays within -20..60
static void kai_sum(Ctx& c, void (*orig)(Ctx&)) {
    uint32_t cb = c.r[4], st = c.r[5];
    int s = st < 4 ? kai_slot(cb) : -1;
    if (s < 0 || kai_lv[s] < 0 || !kai_on() || !kai_active(cb)) { orig(c); return; }
    uint32_t a = cb + 0xC68u + 24u * st + (uint32_t)kai_ks[s];
    uint8_t v = psp_l8(a);
    psp_s8(a, 0);
    orig(c);
    psp_s8(a, v);
    int r = (int)c.r[2] + (int8_t)v;
    c.r[2] = (uint32_t)(r < -20 ? -20 : r > 60 ? 60 : r);
}

// the game's own red body: entity 0x089B3168 fades [ent+0x16A0]+0x1A014 to 1.0 with Kaio-ken (+0.1 per tick); the value the
// game keeps is restored before its tick and the one drawn is scaled by level (x2 well below the original, x20 the original)
static void kai_body(Ctx& c, void (*orig)(Ctx&)) {
    uint32_t ent = c.r[4], b = guest_ptr(ent) ? psp_l32(ent + 0x16A0) : 0;
    int s = -1;
    for (int i = 0; i < 8 && b; i++) if (psp_l32(0x08B61178u + 4u * (uint32_t)i) == ent) s = i;
    if (s < 0 || !guest_ptr(b) || !kai_on()) { orig(c); return; }
    uint32_t a = b + 0x1A014;
    FReg f;
    if (kai_gb[s] == a) { f.f = kai_gv[s]; psp_s32(a, f.u); }
    orig(c);
    f.u = psp_l32(a); kai_gb[s] = a; kai_gv[s] = f.f;
    int lv = kai_lv[s];
    if (lv >= 0) { f.f *= kai_gm[lv]; psp_s32(a, f.u); }
}

// HUD portrait tint 0..1 of a fighter: mild at x2, deep red at x20 with a pulse, eased in and out
static bool kai_any() { for (int i = 0; i < 8; i++) if (kai_lv[i] >= 0 || kai_tcur[i] > 0) return true; return false; }
static float kai_tint(uint32_t cb) {
    if (!guest_ptr(cb)) return 0;
    int s = kai_slot(cb);
    if (s < 0) return 0;
    static double last[8];
    double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(), dt = now - last[s];
    last[s] = now;
    int lv = kai_on() && kai_active(cb) ? kai_lv[s] : -1;
    float tg = lv >= 0 ? kai_tnt[lv] + kai_pls[lv] * (float)std::sin(now * (lv >= 3 ? 12.0 : 7.5)) : 0.0f;
    kai_tcur[s] += (tg - kai_tcur[s]) * (float)std::min(1.0, std::max(0.0, dt) * 8.0);
    if (kai_tcur[s] < 0.005f && tg <= 0) kai_tcur[s] = 0;
    return kai_tcur[s];
}
static uint32_t kai_col_mul(uint32_t col, float t) {   // ABGR: green and blue down
    float k = 1.0f - 0.8f * t;
    uint32_t g = (uint32_t)(((col >> 8) & 0xFF) * k), b = (uint32_t)(((col >> 16) & 0xFF) * k);
    return (col & 0xFF0000FFu) | g << 8 | b << 16;
}
static uint32_t kai_col_add(uint32_t col, float t) { return (col & 0xFF000000u) | (uint32_t)(std::min(1.0f, 0.55f * t) * 255.0f); }

// a technique-layout pak (entries 1..3 = model, cma and placement, main.dat at 4) served as an aura (main.dat at 1): the table is
// shifted by 3, the offsets stay valid (they count from the start of the pak)
static void kai_aura_layout(uint32_t pak) {
    uint32_t n = psp_l32(pak);
    n = n >> 24 | (n >> 8 & 0xFF00u) | (n << 8 & 0xFF0000u) | n << 24;
    if (n < 5 || n > 512 || psp_l32(pak + 4) != psp_l32(pak + 8)) return;
    for (uint32_t i = 1; i + 3 <= n; i++) psp_s32(pak + 4 * i, psp_l32(pak + 4 * (i + 3)));
    n -= 3;
    psp_s32(pak, n >> 24 | (n >> 8 & 0xFF00u) | (n << 8 & 0xFF0000u) | n << 24);
    printf("kaioken: aura con formato de tecnica, main.dat movido a la entrada 1 (%u entradas)\n", n);
}
