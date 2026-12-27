// SZ mechanics (item 88). Revenge Counter: R3 / Z (game Select, pressed word +0x778 bit 13) while staggered by a melee combo
// (actions 0xCE..0xD4, handler 0x089587C8), facing the attacker (0x0891B084), 2 team energy units: raises the game's counter
// pulse flag (+0x100B, BT3 0x7B) before the forced-action check 0x0894A614 -> action 0x3E (anim 0xEC, then evasion attack
// 0x0898784C). During 0x3E the repel pulse (+0xFE7, BT3 0x59, read by 0x0891BD20) bounces every hit. TTT_SZ_REVENGE, always on online
static const uint32_t RV_COST = 200000u;
static void sp_input(uint32_t cb, uint32_t k);
static void pw_tick(Ctx& c, uint32_t cb, uint32_t k);
static void pw_forced(uint32_t cb, uint32_t k);
static void pw_button(uint32_t cb, uint32_t k);
static void pw_prompt(Ctx& c);
static bool sp_st[4], sp_lock[4];
static int sp_cpu[4], sp_n[4];
static uint32_t sp_eact[4];
static int rv_out[4], rv_in[4], rv_combo[4], rv_logs = 0;
static bool rv_want[4], rv_live[4], rv_press[4], rv_swal[4];
static uint32_t rv_base = 0;
static int gb_st[4], gb_wait[4];   // item 89 body change state (gb_tick)
// TTT_BODY_CHANGE (default 1), always on in network battles
static bool gb_on() {
    static int on = 1, n = 0;
    if ((n++ & 63) == 0) { const char* e = getenv("TTT_BODY_CHANGE"); on = e && *e ? atoi(e) : 1; }
    uint32_t md = psp_l32(0x08B48A28u);
    return on || (md >= 11 && md <= 13);
}
static int gb_atk = -1;   // side of the attacker while its change job runs
static bool gb_pm[4];   // port-driven change job of this side still running
// bar name of a side in a body that is not its own: the character it showed when it left its body (0xFFFFFFFF = follows the body)
static uint32_t gb_name[4] = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
static int gb_body[4] = {0, 1, 2, 3};
static bool gb_clr[4];
static uint32_t gb_name_of(uint32_t f) { uint32_t k = psp_l32(f); return k < 4 ? gb_name[k] : 0xFFFFFFFFu; }

static bool rv_on() {
    static int on = 1, n = 0;
    if ((n++ & 63) == 0) { const char* e = getenv("TTT_SZ_REVENGE"); on = e && *e ? atoi(e) : 1; }
    uint32_t md = psp_l32(0x08B48A28u);
    return on || (md >= 11 && md <= 13);
}
static bool rv_stagger(uint32_t a) { return a >= 0xCEu && a <= 0xD4u; }
static bool rv_melee(uint32_t a) { return a >= 0x49u && a <= 0xBBu; }

static uint32_t rv_enemy(uint32_t cb, float* dist) {
    uint32_t t = psp_l32(0x08A7DBC8u), b = guest_ptr(t) ? psp_l32(t + 4) : 0, em = entity_of(cb), best = 0;
    int n = guest_ptr(t) ? (int)psp_l32(t) : 0;
    if (!guest_ptr(b) || !em || n <= 0 || n > 8) return 0;
    uint32_t team = psp_l32(cb + 4);
    for (int i = 0; i < n; i++) {
        uint32_t o = b + i * 0x1A90u, eo;
        if (o == cb || !psp_l32(o + 0xC) || psp_l32(o + 4) == team || !(eo = entity_of(o))) continue;
        float dx = lf(eo + 0x950) - lf(em + 0x950), dy = lf(eo + 0x954) - lf(em + 0x954), dz = lf(eo + 0x958) - lf(em + 0x958);
        float d = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (!best || d < *dist) { best = o; *dist = d; }
    }
    return best;
}

// CPU: one deterministic roll per combo (Strong 15 %, Very strong 30 %, Maestro 50 %), reaction after 14 / 10 / 6 ticks of 30 Hz
static int rv_cpu_level(int k) {
    uint32_t w = psp_l32(0x08A7B878u);
    if (!guest_ptr(w)) return 0;
    if (ai_master[k]) return 3;
    int lv = (int)psp_l32(w + k * 0x5B0u + 0xE0u);
    return lv >= 29 ? 2 : lv >= 21 ? 1 : 0;
}
static bool rv_roll(uint32_t cb, int k, int lvl, int n) {
    static const int pct[4] = {0, 15, 30, 50};
    uint32_t h = (uint32_t)k * 0x9E3779B1u ^ (uint32_t)n * 0x85EBCA6Bu ^ psp_l32(cb + 0x1A34) * 0xC2B2AE35u;
    h ^= h >> 15; h *= 0x2C1B3C6Du; h ^= h >> 12;
    return (int)(h % 100u) < pct[lvl];
}

// input thread: the local fighter is staggered by a combo (the wheel then lets Transform through as the game's Select)
int psp_input_revenge(bool edge) {
    uint32_t t = psp_l32(0x08A7DBC8u), b = guest_ptr(t) ? psp_l32(t + 4) : 0;
    int n = guest_ptr(t) ? (int)psp_l32(t) : 0;
    if (!guest_ptr(b) || n <= 0 || n > 8 || !rv_on()) return 0;
    uint32_t me = 0;
    for (int i = 0; i < n && !me; i++) if ((int)psp_l32(b + i * 0x1A90u + 0x2C) == local_slot_cache) me = b + i * 0x1A90u;
    if (!me || psp_l8(me + 0x1690)) for (int i = 0; i < n; i++) { uint32_t o = b + i * 0x1A90u; if (psp_l32(o + 0xC) && !psp_l8(o + 0x1690)) { me = o; break; } }
    int r = me && rv_stagger(psp_l32(me + 0x984)) ? 1 : 0;
    static int lg = 0;
    if (edge && lg < 30) { lg++; printf("revenge: tecla de transformar, luchador local %d (ranura %d, cache %d) accion 0x%X -> %s\n", me ? (int)psp_l32(me) : -1, me ? (int)psp_l32(me + 0x2C) : -1, local_slot_cache, me ? psp_l32(me + 0x984) : 0, r ? "contraataque" : "rueda"); }
    return r;
}

// action update 0x0894DA3C, before the handlers read the input: a human Select (Transform) pressed while staggered, or just after,
// is the Revenge Counter's; it is taken out of the held/pressed/released and command words until released, so it never transforms
static void rv_reset() {
    uint32_t t = psp_l32(0x08A7DBC8u), b = guest_ptr(t) ? psp_l32(t + 4) : 0;
    if (b == rv_base) return;
    rv_base = b;
    for (int i = 0; i < 4; i++) { rv_out[i] = 999; rv_in[i] = rv_combo[i] = 0; rv_want[i] = rv_live[i] = rv_press[i] = rv_swal[i] = false; sp_st[i] = sp_lock[i] = false; sp_cpu[i] = sp_n[i] = 0; sp_eact[i] = 0; pw_st[i] = 0; gb_st[i] = 0; gb_pm[i] = false; gb_atk = -1; gb_name[i] = 0xFFFFFFFFu; gb_body[i] = i; gb_clr[i] = false; }
}

// item 89 body change: Ginyu's technique 0x280 sets a generic body with 0x089499FC (table of 5 at its stack) and RequestChara reads
// it right after; the attacker gets the victim's body instead, the victim gets the attacker's once the technique is over
static uint32_t gb_ch[4], gb_co[4], gb_va[4];
static uint32_t gb_fighter(uint32_t side) {
    uint32_t t = psp_l32(0x08A7DBC8u);
    if (!guest_ptr(t) || side >= 4) return 0;
    uint32_t n = psp_l32(t), base = psp_l32(t + 4);
    for (uint32_t i = 0; i < n && i < 8; i++) { uint32_t f = base + 0x1A90u * i; if (psp_l32(f + 0xC) && psp_l32(f) == side) return f; }
    return 0;
}
// item 99, ultimates without the button-mash minigame (TTT_ULT_MINIGAME=0): technique flag 0x20000 reads as unset; one on screen (states 0x27..0x2A) ends, online keeps it
static bool mg_off() {
    const char* e = getenv("TTT_ULT_MINIGAME");
    if (!e || *e != '0') return false;
    uint32_t md = psp_l32(0x08B48A28u), t = psp_l32(0x08A7DBC8u);
    return !(md >= 11 && md <= 13) && !(guest_ptr(t) && psp_l32(t + 0x40) - 0x27u < 4u);
}
static void mg_cut(Ctx& c) {
    if (!(c.r[2] & 0x20000u)) return;
    c.r[2] &= ~0x20000u;
    static int lg = 0;
    if (lg < 6) { lg++; printf("ultimate: minijuego desactivado (ra 0x%08X)\n", c.r[31]); }
}
static uint32_t gb_member(uint32_t f) { return psp_l32(f + 0x9D0) + 0xA8u * psp_l32(f + 8); }
static void gb_form(Ctx& c, void (*orig)(Ctx&)) {
    uint32_t cb = c.r[4];
    orig(c);
    if (!gb_on()) return;
    uint32_t vs = psp_l32(cb + 0xBC8), v = gb_fighter(vs);
    if (!v || v == cb) { printf("gb: cambio de cuerpos sin victima (lado %u)\n", vs); return; }
    uint32_t am = gb_member(cb), vm = gb_member(v), as = psp_l32(cb);
    // minigame score [0x08A7DBC8]+0xEC (event 0x27..0x2A, 0x0893B6C8): +1 per press of the attacker's team, -1 of the other; the
    // game's tiers (0x08A7DC60): <= -6.5 the defender wins, up to 6 a tie
    int score = mg_off() ? 0 : (int)psp_l32(psp_l32(0x08A7DBC8u) + 0xEC);   // no minigame: a tie, not the score of an older one
    gb_atk = (int)as;
    if (score < -6) {
        psp_s32(cb + 0x16EC, psp_l32(am + 0xC)); psp_s32(cb + 0x16F0, psp_l32(am + 0x10)); psp_s8(cb + 0x16FC, psp_l8(cb + 0x1A58));
        printf("gb: forcejeo perdido (marcador %d), lado %u sigue como %u/%u\n", score, as, psp_l32(am + 0xC), psp_l32(am + 0x10));
        return;
    }
    uint32_t nc = psp_l32(vm + 0xC), nco = psp_l32(vm + 0x10), nv = psp_l8(v + 0x1A58);
    gb_ch[vs] = psp_l32(am + 0xC); gb_co[vs] = psp_l32(am + 0x10); gb_va[vs] = psp_l8(cb + 0x1A58); gb_st[vs] = 1; gb_wait[vs] = 0;
    // attacker: the model now, as the game does (its effects stay loaded for the technique); sounds and params after the rush
    psp_s32(cb + 0x16EC, nc); psp_s32(cb + 0x16F0, nco); psp_s8(cb + 0x16FC, (uint8_t)nv);
    if (as < 4) { gb_ch[as] = nc; gb_co[as] = nco; gb_va[as] = nv; gb_st[as] = 1; gb_wait[as] = 0; }
    if (as < 4) {
        std::swap(gb_body[as], gb_body[vs]);
        uint32_t fs[2] = {cb, v}, ks[2] = {as, vs};
        for (int i = 0; i < 2; i++) {
            uint32_t k = ks[i], e = psp_l32(0x08B61178u + 4 * psp_l32(fs[i] + 0x2C));
            gb_clr[k] = gb_body[k] == (int)k;
            if (!gb_clr[k] && gb_name[k] == 0xFFFFFFFFu && e) gb_name[k] = psp_l32(e + 8);
        }
    }
    printf("gb: cambio de cuerpos (marcador %d), lado %u pasa a %u/%u y lado %u pasara a %u/%u\n", score, as, nc, nco, vs, gb_ch[vs], gb_co[vs]);
}
// change job state 0: a player who picked Ginyu (word 0xC8 of his option block 0x08B48A20 + 464 team + 216 member) gets every pak
// remapped to the Ginyu body paks (0x08855548..0x08855574, anything else -> 0x592 generic Goku); the real body change needs the asked pak
static int gb_job_side(uint32_t j, uint32_t* f) {
    uint32_t t = psp_l32(0x08A7DBC8u);
    if (!guest_ptr(j) || !guest_ptr(t)) return -1;
    uint32_t n = psp_l32(t), base = psp_l32(t + 4);
    for (uint32_t i = 0; i < n && i < 8; i++) {
        uint32_t a = base + 0x1A90u * i;
        if (psp_l32(a + 0xC) && psp_l32(a + 4) == psp_l32(j + 0x10) && psp_l32(a + 8) == psp_l32(j + 0x14) && psp_l32(a) < 4) { *f = a; return (int)psp_l32(a); }
    }
    return -1;
}
// the body change jobs skip the transformation wait
static bool gb_fast(uint32_t j) { uint32_t f; int k = gb_job_side(j, &f); return k >= 0 && gb_pm[k]; }
static bool gb_job(Ctx& c, void (*orig)(Ctx&)) {
    uint32_t j = c.r[4];
    if (!gb_on() || !guest_ptr(j)) return false;
    if (psp_l32(j + 8) == 1 || psp_l32(j + 8) == 2) {
        uint32_t f; int k = gb_job_side(j, &f);
        if (k < 0) return false;
        if (gb_pm[k]) {   // the step that copies the form to the member (0x0890FBD0) skips a fighter outside a technique: member first
            uint32_t mb = psp_l32(f + 0x9D0) + 0xA8u * psp_l32(f + 8);
            psp_s32(mb + 0xC, psp_l32(j + 0x18)); psp_s32(mb + 0x10, psp_l32(j + 0x28)); psp_s8(f + 0x1A58, psp_l8(j + 0x2C));
            orig(c);
            if (psp_l32(j + 8) >= 3) gb_pm[k] = false;
            return true;
        }
        if (k == gb_atk) {   // the rush swap (0x0891033C) marks Ginyu in a borrowed body (+0x1A5C: no techniques, Ginyu's voice) and refills his life
            uint32_t life = psp_l32(f + 0x1A34);
            orig(c);
            if (psp_l8(f + 0x1A5C)) {
                psp_s8(f + 0x1A5C, 0);
                if ((int)life > (int)psp_l32(f + 0x1A38)) life = psp_l32(f + 0x1A38);
                psp_s32(f + 0x1A34, life);
                printf("gb: lado %d sin la marca de cuerpo prestado, vida %d\n", k, (int)life);
            }
            return true;
        }
        return false;
    }
    if (psp_l32(j + 8) != 0 || !psp_l8(j + 0x2D)) return false;
    uint32_t t = psp_l32(j + 0x10), m = psp_l32(j + 0x14);
    if (t > 1 || m > 3) return false;
    uint32_t sel = 0x08B48A20u + 464u * t + 216u * m + 0xC8u;
    if (psp_l32(sel) != 0x56u) return false;
    psp_s32(sel, 0);
    orig(c);
    psp_s32(sel, 0x56u);
    static int logs = 0;
    if (logs++ < 8) printf("gb: carga de equipo %u miembro %u sin el cuerpo generico de Ginyu\n", t, m);
    return true;
}
// voice subtitle (0x0885332C, ra 0x08853410): the speaker's name comes from the voice's character; a fighter in another body keeps
// his own name. s2 = stream channel = fighter slot + 1
static void gb_voice_group(Ctx& c, void (*orig)(Ctx&)) {
    uint32_t ra = c.r[31], ch = c.r[18];
    orig(c);
    uint32_t t = psp_l32(0x08A7DBC8u);
    uint32_t pm = psp_l32(0x08A7D880u);   // battle phase manager: gone outside a battle, where the fighter table may be stale
    if (ra != 0x08853410u || !gb_on() || !guest_ptr(pm) || !guest_ptr(t) || ch < 1 || ch > psp_l32(t) || ch > 8) return;
    uint32_t f = psp_l32(t + 4) + 0x1A90u * (ch - 1), nm = psp_l32(f + 0xC) ? gb_name_of(f) : 0xFFFFFFFFu;
    if (nm >= 0xA1u) return;   // ids from 161 have no group in 0x08A69720
    Ctx c2 = c; c2.r[4] = nm; c2.r[31] = 0; psp_call(c2, 0x08852B58u);
    uint32_t g = c2.r[2] & 0xFF;
    if (g != 0xFF) c.r[2] = g;
}
static uint32_t gb_q(Ctx& c, uint32_t fn, uint32_t k) { Ctx c2 = c; c2.r[4] = k; c2.r[31] = 0; psp_call(c2, fn); return c2.r[2]; }
static void gb_tick(Ctx& c, uint32_t cb, uint32_t k) {
    if ((int)k == gb_atk && psp_l32(cb + 0x984) != 0x13Eu) gb_atk = -1;
    if (!gb_st[k]) return;
    uint32_t act = psp_l32(cb + 0x984), q = psp_l32(0x08A7DBC8u) + 0x198;
    if (++gb_wait[k] > 900) { printf("gb: lado %u sin cambio tras 15 s (estado %d, cola %u)\n", k, gb_st[k], psp_l32(q + 0x24C)); gb_st[k] = 0; gb_pm[k] = false; if (gb_clr[k]) { gb_name[k] = 0xFFFFFFFFu; gb_clr[k] = false; } return; }
    if (gb_st[k] == 1) {
        bool idle = (psp_l32(q + 0x244) & 0xF) == (psp_l32(q + 0x248) & 0xF) && psp_l32(q + 0x24C) == 0;
        if (act == 0x14Au || act == 0x13Eu || !idle) return;
        psp_s32(cb + 0x16E8, 0xFFFFFFFFu); psp_s32(cb + 0x16EC, gb_ch[k]); psp_s32(cb + 0x16F0, gb_co[k]);
        psp_s32(cb + 0x16F4, 0); psp_s32(cb + 0x16F8, 0); psp_s8(cb + 0x16FC, (uint8_t)gb_va[k]);
        psp_s32(cb + 0x1700, gb_ch[k]); psp_s32(cb + 0x1704, gb_ch[k]); psp_s32(cb + 0x1708, gb_ch[k]);
        psp_s32(cb + 0x170C, 0xFFFFFFFFu); psp_s32(cb + 0x1714, 0xFFFFFFFFu);
        psp_s32(cb + 0x1710, 0);
        Ctx c2 = c; c2.r[4] = k; c2.r[5] = gb_ch[k]; c2.r[6] = gb_co[k]; c2.r[7] = gb_va[k]; c2.r[8] = c2.r[9] = c2.r[10] = gb_ch[k]; c2.r[31] = 0;
        psp_call(c2, 0x08933D80u);
        gb_st[k] = 2; gb_pm[k] = true;
        printf("gb: lado %u pide %u/%u (accion 0x%X)\n", k, gb_ch[k], gb_co[k], act);
    } else if (gb_st[k] == 2) {
        if (!gb_q(c, 0x08933E90u, k)) return;
        gb_q(c, 0x089360E4u, cb);
        gb_q(c, 0x08933EC4u, k);
        Ctx c2 = c; c2.r[4] = cb; c2.r[5] = psp_l32(cb + 0x9B0); c2.f[12].f = 0.0f; c2.r[31] = 0;
        psp_call(c2, 0x08915ACCu);
        gb_st[k] = 3;
    } else {
        if (gb_pm[k]) return;
        gb_q(c, 0x08933EF4u, k);
        gb_st[k] = 0;
        if (gb_clr[k]) { gb_name[k] = 0xFFFFFFFFu; gb_clr[k] = false; }
        printf("gb: lado %u cambiado a %u/%u en %d ticks\n", k, psp_l32(gb_member(cb) + 0xC), psp_l32(gb_member(cb) + 0x10), gb_wait[k]);
    }
}

static void rv_update(Ctx& c, void (*orig)(Ctx&)) {
    uint32_t cb = c.r[4], k = psp_l32(cb);
    rv_reset();
    if (k < 4 && rv_base) sp_input(cb, k);
    if (k < 4 && rv_base && !psp_l8(cb + 0x1690) && rv_on()) {
        int tm = battle60() ? 2 : 1;
        if (!rv_swal[k] && (psp_l32(cb + 0x778) & 0x2000u) && (rv_stagger(psp_l32(cb + 0x984)) || rv_out[k] < 12 * tm)) rv_press[k] = rv_swal[k] = true;
        if (rv_swal[k]) {
            uint32_t any = 0;
            static const uint32_t W[6] = {0x770, 0x778, 0x77C, 0x780, 0x788, 0x78C};
            for (uint32_t o : W) { uint32_t w = psp_l32(cb + o); any |= w; psp_s32(cb + o, w & ~0x2000u); }
            if (!(any & 0x2000u)) rv_swal[k] = false;
        }
    }
    if (k < 4 && rv_base) pw_button(cb, k);
    orig(c);
    if (k < 4 && rv_base) pw_tick(c, cb, k);
    if (k < 4) gb_tick(c, cb, k);
}

static void rv_forced_in(Ctx& c, void (*orig)(Ctx&));
static void rv_forced(Ctx& c, void (*orig)(Ctx&)) {
    uint32_t cb = c.r[4], k = psp_l32(cb);
    rv_forced_in(c, orig);
    if (k < 4 && rv_base) pw_forced(cb, k);
}
static void rv_forced_in(Ctx& c, void (*orig)(Ctx&)) {
    uint32_t cb = c.r[4], k = psp_l32(cb), act = psp_l32(cb + 0x984);
    if (k >= 4 || !rv_on()) { orig(c); return; }
    if (rv_live[k]) {
        if (act == 0x3Eu) psp_s8(cb + 0xFE7, 1);
        else { rv_live[k] = false; psp_s8(cb + 0xFE7, 0); }
    }
    int tm = battle60() ? 2 : 1;
    bool cpu = psp_l8(cb + 0x1690) != 0, stag = rv_stagger(act), press = false;
    if (!stag) { if (rv_out[k] < 999) rv_out[k]++; }
    else {
        if (rv_out[k] >= 20 * tm) {
            rv_combo[k]++; rv_in[k] = 0;
            int lv = cpu ? rv_cpu_level((int)k) : 0;
            rv_want[k] = lv > 0 && rv_roll(cb, (int)k, lv, rv_combo[k]);
            if (rv_want[k] && rv_logs < 40) { rv_logs++; printf("revenge: cpu lado %u nivel %d decide contraatacar (combo %d)\n", k, lv, rv_combo[k]); }
        }
        rv_out[k] = 0; rv_in[k]++;
    }
    if (cpu) {
        static const int delay[4] = {0, 14, 10, 6};
        press = stag && rv_want[k] && rv_in[k] >= delay[rv_cpu_level((int)k)] * tm;
    } else { press = rv_press[k]; rv_press[k] = false; }
    if (!press) { orig(c); return; }
    float dist = 0;
    uint32_t atk = rv_enemy(cb, &dist), aact = atk ? psp_l32(atk + 0x984) : 0, tmp = psp_l32(cb + 0x9D0);
    uint32_t en = guest_ptr(tmp) ? psp_l32(tmp + 0x2D8) : 0;
    bool behind = atk && kai_guest(c, 0x0891B084u, atk, cb) != 0;
    const char* why = !stag ? "no esta recibiendo un combo" : !atk ? "sin atacante" : !rv_melee(aact) ? "el atacante no golpea cuerpo a cuerpo"
                    : behind ? "golpe por la espalda" : en < RV_COST ? "energia insuficiente" : nullptr;
    if (why) {
        if ((stag || !cpu) && rv_logs < 40) { rv_logs++; printf("revenge: lado %u %s, rechazado: %s (accion 0x%X, atacante 0x%X, distancia %.2f, energia %u)\n", k, cpu ? "cpu" : "jugador", why, act, aact, dist, en); }
        if (cpu) rv_want[k] = false;
        orig(c);
        return;
    }
    uint8_t old = psp_l8(cb + 0x100B);
    psp_s8(cb + 0x100B, 1);
    orig(c);
    psp_s8(cb + 0x100B, old);
    uint32_t req = psp_l32(cb + 0x988);
    if (req == 0x3Eu) {
        psp_s32(tmp + 0x2D8, en - RV_COST);
        psp_s32(cb + 0x1744, 3); psp_s32(cb + 0x1748, 0);
        rv_live[k] = true;
    }
    rv_want[k] = false;
    if (rv_logs < 40) { rv_logs++; printf("revenge: lado %u %s, %s (accion 0x%X, atacante 0x%X, distancia %.2f, energia %u -> %u, pedido 0x%X, bloqueo %u)\n", k, cpu ? "cpu" : "jugador",
                                           req == 0x3Eu ? "contraataque" : "no lo tomo el juego", act, aact, dist, en, guest_ptr(tmp) ? psp_l32(tmp + 0x2D8) : 0, req, psp_l8(cb + 0x9AC)); }
}

// Super Perception: Guard + Ki blast held (mapped bits 0 and 2; Triangle also bits 23 and 28) opens the stance: guard pose, ki drains
// 1 bar per 2 s, needs 1 team energy unit. Every tick the defence timers 0x08947A14 run, the stance keeps the game's own Z-counter
// window +0xDB8 open (value 4, perfect timing); the dodge check 0x0891D130(atk, def) then dodges the first hit of a melee attack (and
// counters it when the attack allows, game's 20000 ki). A dodge costs 1 unit and ends the stance. Not from behind. TTT_SZ_PERCEPTION
static const uint32_t SP_COST = 100000u, SP_TRI = 0x10800004u;
static int sp_logs = 0;

static bool sp_on() {
    static int on = 1, n = 0;
    if ((n++ & 63) == 0) { const char* e = getenv("TTT_SZ_PERCEPTION"); on = e && *e ? atoi(e) : 1; }
    uint32_t md = psp_l32(0x08B48A28u);
    return on || (md >= 11 && md <= 13);
}
static uint32_t sp_energy(uint32_t cb) { uint32_t t = psp_l32(cb + 0x9D0); return guest_ptr(t) ? psp_l32(t + 0x2D8) : 0; }

// from rv_update (action update, before the handlers read the input)
static void sp_input(uint32_t cb, uint32_t k) {
    if (!sp_on()) { sp_st[k] = false; return; }
    bool cpu = psp_l8(cb + 0x1690) != 0, want;
    if (cpu) {
        float d = 0;
        uint32_t e = rv_enemy(cb, &d), ea = e ? psp_l32(e + 0x984) : 0;
        if (sp_cpu[k] > 0) sp_cpu[k]--;
        if (e && rv_melee(ea) && !rv_melee(sp_eact[k]) && !sp_st[k]) {
            int lv = rv_cpu_level((int)k);
            sp_n[k]++;
            if (lv > 0 && rv_roll(cb, (int)k, lv, sp_n[k] + 7919)) {
                sp_cpu[k] = 20 * (battle60() ? 2 : 1);
                if (sp_logs < 40) { sp_logs++; printf("percepcion: cpu lado %u nivel %d entra en postura (ataque 0x%X, distancia %.2f)\n", k, lv, ea, d); }
            }
        }
        sp_eact[k] = ea;
        want = sp_cpu[k] > 0;
    } else {
        uint32_t h = psp_l32(cb + 0x770);
        want = (h & 1u) && (h & 4u);
        if (!(h & 1u)) sp_lock[k] = false;
    }
    if (sp_st[k] && !want) { sp_st[k] = false; if (sp_logs < 40) { sp_logs++; printf("percepcion: lado %u sale de la postura\n", k); } }
    if (!sp_st[k] && want && !sp_lock[k] && !rv_stagger(psp_l32(cb + 0x984))) {
        uint32_t en = sp_energy(cb), ki = psp_l32(cb + 0x1A40);
        if (en >= SP_COST && (int32_t)ki > 0) { sp_st[k] = true; if (sp_logs < 40) { sp_logs++; printf("percepcion: lado %u %s entra en postura (energia %u, ki %d)\n", k, cpu ? "cpu" : "jugador", en, (int)ki); } }
        else { sp_lock[k] = true; if (sp_logs < 40) { sp_logs++; printf("percepcion: lado %u sin recursos (energia %u, ki %d)\n", k, en, (int)ki); } }
    }
}

static void sp_timers(Ctx& c, void (*orig)(Ctx&)) {
    uint32_t cb = c.r[4], k = psp_l32(cb);
    orig(c);
    if (k >= 4 || !sp_st[k]) return;
    int32_t ki = (int32_t)psp_l32(cb + 0x1A40) - 20000 / (2 * (battle60() ? 60 : 30));
    if (ki <= 0) { ki = 0; sp_st[k] = false; sp_lock[k] = true; if (sp_logs < 40) { sp_logs++; printf("percepcion: lado %u sin ki, postura terminada\n", k); } }
    psp_s32(cb + 0x1A40, (uint32_t)ki);
    if (sp_st[k]) { psp_s32(cb + 0xDB8, 4); psp_s32(cb + 0xDC4, 5); }
}

static void sp_dodge(Ctx& c, void (*orig)(Ctx&)) {
    uint32_t atk = c.r[4], def = c.r[5], k = psp_l32(def);
    bool st = k < 4 && sp_st[k];
    uint32_t keep = psp_l32(def + 0xDB8);
    uint32_t act = psp_l32(def + 0x984);
    bool pose = act >= 0x75u && act <= 0x78u;   // the game's own Guard + Triangle pose: the hit goes on to its parry
    bool behind = st && (pose || kai_guest(c, 0x0891B084u, atk, def) != 0);
    if (behind) psp_s32(def + 0xDB8, (uint32_t)-30);
    orig(c);
    if (behind) psp_s32(def + 0xDB8, keep);
    if (!st || behind || c.r[2] != 1u) return;
    uint32_t t = psp_l32(def + 0x9D0), en = sp_energy(def);
    if (guest_ptr(t)) psp_s32(t + 0x2D8, en >= SP_COST ? en - SP_COST : 0);
    sp_st[k] = false; sp_lock[k] = true; sp_cpu[k] = 0;
    if (sp_logs < 40) { sp_logs++; printf("percepcion: lado %u esquiva (ataque 0x%X, %s, energia %u -> %u)\n", k, psp_l32(atk + 0x984), psp_l8(def + 0x100C) ? "con contragolpe" : "esquiva", en, sp_energy(def)); }
}

// ki blasts in the stance: the game's perfect deflect window +0xDC4 (guard flag + window, 5 ticks when its input is timed) stays open,
// so TryDeflect 0x08925D30(entity slot, hit) knocks the blast back (absorbing characters: TryAbsorb 0x08921BAC). 1 unit, stance ends.
// Order in 0x0885CB60: TryDodge 0x0892557C, TryDeflect, TryReflect 0x089218A8, TryAbsorb; in the stance TryDodge runs with the
// Z-counter window shut so the blast reaches the deflect; deflect and absorb also need the guard-ready pulse +0xFCF (BT3 0x41, set by
// the game only in the guard recoil animations), raised for that call
static uint32_t sp_cb_slot(uint32_t slot) {
    uint32_t t = psp_l32(0x08A7DBC8u), b = guest_ptr(t) ? psp_l32(t + 4) : 0;
    int n = guest_ptr(t) ? (int)psp_l32(t) : 0;
    for (int i = 0; guest_ptr(b) && i < n && i < 8; i++) if (psp_l32(b + i * 0x1A90u + 0xC) && psp_l32(b + i * 0x1A90u + 0x2C) == slot) return b + i * 0x1A90u;
    return 0;
}
static int sp_blogs = 0;
// SZ smash reflect (TTT_SZ_SMASH, always on online): during the charged smash (actions 0x4D..0x5D: charge, full charge, from a dash)
// TryReflect 0x089218A8 runs with the reflect pulse +0xFE0 (flag 0x76, BT3 0x52) raised, so a ki blast from the front goes back
static bool sm_on() {
    static int on = 1, n = 0;
    if ((n++ & 63) == 0) { const char* e = getenv("TTT_SZ_SMASH"); on = e && *e ? atoi(e) : 1; }
    uint32_t md = psp_l32(0x08B48A28u);
    return on || (md >= 11 && md <= 13);
}
static int sm_logs = 0;
static void sm_reflect(Ctx& c, void (*orig)(Ctx&), uint32_t cb, uint32_t hit) {
    uint32_t k = psp_l32(cb), act = psp_l32(cb + 0x984);
    uint8_t keep = psp_l8(cb + 0xFE0);
    psp_s8(cb + 0xFE0, 1);
    orig(c);
    psp_s8(cb + 0xFE0, keep);
    if (sm_logs < 30) {
        sm_logs++;
        uint32_t a = guest_ptr(hit) ? psp_l32(hit + 0x78) : 0;
        printf("golpetazo: rafaga contra lado %u, reflejo -> %u (accion 0x%X, anim 0x%X, tipo %d, vida %d, flag f1 %u, aturdido %d)\n", k, c.r[2], act, psp_l32(cb + 0x9B0),
               guest_ptr(a) ? (int)(int16_t)psp_l16(a + 0x1A) : -1, (int)psp_l32(cb + 0x1A34), (uint32_t)(psp_l8(cb + 0xEB9) | psp_l8(cb + 0x105B)), (int)psp_l32(cb + 0xCEC));
    }
}
static void sp_blast(Ctx& c, void (*orig)(Ctx&), uint32_t dir) {
    uint32_t cb = sp_cb_slot(c.r[4]), hit = c.r[5];
    uint32_t k = cb ? psp_l32(cb) : 9;
    bool st = k < 4 && sp_st[k];
    if (!st && dir == 0x089218A8u && cb) {
        uint32_t act = psp_l32(cb + 0x984);
        if (act >= 0x4Du && act <= 0x5Du && sm_on()) { sm_reflect(c, orig, cb, hit); return; }
    }
    if (!st) { orig(c); return; }
    uint32_t keep = psp_l32(cb + 0xDB8), info = 0, kind = 0;
    if (dir == 0x0892557Cu) psp_s32(cb + 0xDB8, (uint32_t)-30);
    uint8_t gk = psp_l8(cb + 0xFCF);
    bool ready = dir == 0x08925D30u || dir == 0x08921BACu;
    if (ready) psp_s8(cb + 0xFCF, 1);
    if (dir == 0x08925D30u && guest_ptr(hit)) { info = kai_guest(c, 0x089A0EC0u, hit); uint32_t a = psp_l32(hit + 0x78); kind = guest_ptr(a) ? (uint32_t)(int32_t)(int16_t)psp_l16(a + 0x1A) : 0xFFFF; }
    orig(c);
    if (dir == 0x0892557Cu) psp_s32(cb + 0xDB8, keep);
    if (ready) psp_s8(cb + 0xFCF, gk);
    const char* nm = dir == 0x0892557Cu ? "esquiva" : dir == 0x08925D30u ? "desvio" : dir == 0x089218A8u ? "reflejo" : "absorcion";
    if (sp_blogs < 40) { sp_blogs++; printf("percepcion: rafaga contra lado %u, %s -> %u (+0x10 %u, +0x64 %u, tipo %d, marcas %X, guardia %u, ventana %d)\n", k, nm, c.r[2],
                                             guest_ptr(hit) ? psp_l32(hit + 0x10) : 0, guest_ptr(hit) ? psp_l32(hit + 0x64) : 0, (int)kind, info,
                                             (uint32_t)(psp_l8(cb + 0xE2D) | psp_l8(cb + 0xFCF)), (int)psp_l32(cb + 0xDC4)); }
    if (c.r[2] == 0 || dir == 0x0892557Cu) return;
    uint32_t tm = psp_l32(cb + 0x9D0), en = sp_energy(cb);
    if (guest_ptr(tm)) psp_s32(tm + 0x2D8, en >= SP_COST ? en - SP_COST : 0);
    sp_st[k] = false; sp_lock[k] = true; sp_cpu[k] = 0;
    if (sp_logs < 40) { sp_logs++; printf("percepcion: lado %u %s una rafaga (energia %u -> %u)\n", k, dir == 0x08921BACu ? "absorbe" : "devuelve", en, sp_energy(cb)); }
}

// SZ Power Impact (TTT_SZ_POWER, always on online): the throw (attack 0x55) of a fighter in the grab dash (actions 0xC2..0xC4)
// connects on a rival also in the grab dash: the throw test 0x0891C7AC(atk, def) reports it as failed and both get the rush clash flag 0x85 (forced check -> action 0x109, the game's own mash
// struggle); its in / loop animations (371 / 372, one per fighter, both loops) are served from games/ttt/power: power_in once, then power_loop. The winner (animation 373) goes to the heavy finish
// (action 0x6E, square then triangle), whose own reaction (action 0xD9, animation 174) stuns the loser
static uint32_t ch_load(const std::string& nm, const char* tag);
static bool pw_on() {
    static int on = 1, n = 0;
    if ((n++ & 63) == 0) { const char* e = getenv("TTT_SZ_POWER"); on = e && *e ? atoi(e) : 1; }
    uint32_t md = psp_l32(0x08B48A28u);
    return on || (md >= 11 && md <= 13);
}
static int pw_logs = 0, pw_wait[4];
static uint32_t pw_tk = 0;
static uint32_t pw_last[4];
static bool pw_win[4], pw_inph[4];
static uint32_t pwc_a = 0, pwc_b = 0;   // event camera (bt3_cam.inc pw_cam): the two fighters, ticks since the struggle started, side
static int pwc_t = 0;
static float pwc_side = 0.0f;
static bool pwc_on = false;
static bool pwc_arm = false;
static int pwc_t0 = -1;
static const float PW_SEP = 20.4f;   // root separation the power_in / power_loop animations were made for
static uint32_t pw_opp[4], pw_own = 0, pw_big = 9;   // pw_big: the fighter that keeps its height
static float pw_mid[2], pw_dir[2];
static bool pw_midok = false;
static uint32_t pwf_v[4][8];   // pose at the start of the struggle: position +0x40..+0x48, facing +0x50..+0x58, direction +0xD0 / +0xD4
static const uint32_t PWF_OFF[8] = {0x40, 0x44, 0x48, 0x50, 0x54, 0x58, 0xD0, 0xD4};
// rush clash struggle (action 0x109, Power Impact included): the mash button is Triangle, as in the beam clash, instead of Circle
static void pw_button(uint32_t cb, uint32_t k) {
    if (psp_l32(cb + 0x984) != 0x109u || psp_l8(cb + 0x1690)) return;
    // input condition 0x33 reads +0x780 bit 0x2000000, raised by a press of any face button; pressed word +0x778: Triangle
    // 0x10900004, Circle 0x04100001 (measured s206): 0x100000 comes with both, so only Triangle's own bits count
    uint32_t tri = psp_l32(cb + 0x778) & SP_TRI, w = psp_l32(cb + 0x780);
    if (!tri) psp_s32(cb + 0x780, w & ~0x2000000u);
    static int blogs = 0;
    if (tri && blogs < 12) { blogs++; printf("power: lado %u pulsa triangulo en el forcejeo (marcador %d)\n", k, (int)psp_l32(cb + 0xB64)); }
}
static bool pw_grab_act(uint32_t a) { return a >= 0xC2u && a <= 0xC4u; }
static void pw_flag(uint32_t cb, int n) {
    uint32_t p = cb + 0xF6Au + (uint32_t)n;
    uint8_t st = psp_l8(cb + 0xDD4);
    if (st < psp_l8(p + 0x4E6)) psp_s8(p + 0x344, psp_l8(p));
    psp_s8(p, 1);
    psp_s8(p + 0x4E6, st);
}
static bool pw_no_grab(Ctx& c, uint32_t atk, uint32_t def) {   // the throw test's own rules: size 4 (giants), or ability 0x4000 against a grab that has the bit
    uint32_t e = entity_of(def), p = e ? psp_l32(e + 0x91C) : 0;
    if (!guest_ptr(p)) return false;
    return (int8_t)psp_l8(p + 2) == 4 || ((psp_l32(p + 0x18) & 0x4000u) && (kai_guest(c, 0x0899DBC8u, atk) & 0x4000u));
}
static void pw_throw(Ctx& c, void (*orig)(Ctx&)) {
    uint32_t a = c.r[4], b = c.r[5], ka = guest_ptr(a) ? psp_l32(a) : 9, kb = guest_ptr(b) ? psp_l32(b) : 9;
    if (!pw_on() || ka >= 4 || kb >= 4 || pw_st[ka] || pw_st[kb] || !pw_grab_act(psp_l32(a + 0x984)) || !pw_grab_act(psp_l32(b + 0x984))) { orig(c); return; }
    uint32_t id = kai_guest(c, 0x0899AC48u, a), behind = kai_guest(c, 0x0891B084u, a, b);
    if (pw_logs < 40) { pw_logs++; printf("power: tick %u, agarre del lado %u contra %u que tambien agarra (ataque 0x%X, por la espalda %u)\n", pw_tk, ka, kb, id, behind); }
    if (id != 0x55u || behind) { orig(c); return; }
    if (pw_no_grab(c, a, b) || pw_no_grab(c, b, a)) {
        if (pw_logs < 40) { pw_logs++; printf("power: uno de los dos no puede recibir agarres, sin forcejeo\n"); }
        orig(c); return;
    }
    pw_flag(a, 0x85); pw_flag(b, 0x85);
    pwc_arm = true; pwc_t0 = -1; pw_midok = false; pw_opp[ka] = b; pw_opp[kb] = a;
    pw_st[ka] = pw_st[kb] = 1; pw_wait[ka] = pw_wait[kb] = 0; pw_win[ka] = pw_win[kb] = false; pw_inph[ka] = pw_inph[kb] = true;
    c.r[2] = 1;
}
// hands of the pair: the last pose of power_in (= the loop pose) on each fighter's own skeleton gives where its palms end; the root
// distance to the contact point, the height of the smaller fighter and a small turn of both arms make the four palms meet
static float pw_q[71][4], pw_p[71][3];
static bool pw_hasp[71], pw_pose = false;
static float pw_dist[4], pw_dy[4], pw_yaw[4], pw_corr[2], pw_w[4];
static uint32_t pw_ent[4], pw_y0[4], pw_qa[4][2][4];
static int pw_loopn = 0, pw_down[4];
static bool pw_plan = false;
static const float PW_PALM = 10.2f / 9.58f;   // Goku: palm 10.2 ahead of the root with the wrist at 9.58
static void pw_qmul(const float* a, const float* b, float* o) {
    float r[4] = {a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1], a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
                  a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3], a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2]};
    memcpy(o, r, 16);
}
static void pw_read_pose(uint32_t an) {   // unpacked ANM: length +2, track offsets +6 (x4), last key of each
    if (pw_pose || !guest_ptr(an) || (psp_l32(an) & 0xFF) != 0x61) return;
    for (int b = 0; b < 71; b++) {
        uint32_t o = an + 4u * (uint32_t)(psp_l16(an + 6 + 2 * b) & 0xFFFF), n;
        pw_q[b][0] = pw_q[b][1] = pw_q[b][2] = 0; pw_q[b][3] = 1; pw_hasp[b] = false;
        if (o == an || !(n = psp_l16(o + 2) & 0xFFFF) || n > 4000) continue;
        bool rot = psp_l16(o) & 1;
        uint32_t q = rot ? o + 4 + 8 * (n - 1) : o + 4 + 24 * (n - 1) + 16;
        uint64_t v = (uint64_t)psp_l32(q + 4) << 32 | psp_l32(q);
        float e[3], m = 1;
        for (int i = 0; i < 3; i++) { e[i] = (float)((v >> (20 * i)) & 0xFFFFF) * (1.41421356f / 1048576.0f) - 0.70710678f; m -= e[i] * e[i]; }
        int k = (int)(v >> 60) & 3, j = 0;
        for (int i = 0; i < 4; i++) pw_q[b][i] = i == k ? sqrtf(std::max(0.0f, m)) : e[j++];
        if (!rot) { for (int i = 0; i < 3; i++) pw_p[b][i] = lf(q - 16 + 4 * i); pw_hasp[b] = true; }
    }
    pw_pose = true;
}
// {ahead, up, half width} of the wrists 0x15 / 0x23 from the root, arms turned by yaw at the shoulders 0x13 / 0x21
static bool pw_hands(uint32_t ent, float yaw, float* out) {
    uint32_t hdr = guest_ptr(ent) ? psp_l32(ent + 0x14) : 0, bt = guest_ptr(hdr) ? psp_l32(hdr + 0x50) : 0, nb = bt ? psp_l32(hdr + 8) : 0;
    if (!pw_pose || !bt || nb > 256) return false;
    if (bt < 0x08000000u) bt += hdr;
    struct N { float q[4], p[3]; } st[64], cur = {{0, 0, 0, 1}, {0, 0, 0}};
    int sp = 0, got = 0;
    float h[2][3];
    for (uint32_t i = 0; i < nb; i++) {
        uint32_t o = bt + 0xA0 * i, b = psp_l16(o + 0xA) & 0xFF, pop = psp_l16(o + 4) & 0xFFFF;
        if (sp >= 64) return false;
        st[sp++] = cur;
        float v[3], t[3], id[4] = {0, 0, 0, 1};
        for (int j = 0; j < 3; j++) v[j] = b < 71 && pw_hasp[b] ? pw_p[b][j] : lf(o + 0x30 + 4 * j);
        const float* q = cur.q;
        for (int j = 0; j < 3; j++) t[j] = 2 * (q[(j + 1) % 3] * v[(j + 2) % 3] - q[(j + 2) % 3] * v[(j + 1) % 3]);
        for (int j = 0; j < 3; j++) cur.p[j] += v[j] + q[3] * t[j] + q[(j + 1) % 3] * t[(j + 2) % 3] - q[(j + 2) % 3] * t[(j + 1) % 3];
        pw_qmul(st[sp - 1].q, b < 71 ? pw_q[b] : id, cur.q);
        if (b == 0x13 || b == 0x21) { float a = (b == 0x13 ? yaw : -yaw) * 0.5f, r[4] = {0, sinf(a), 0, cosf(a)}; pw_qmul(r, cur.q, cur.q); }
        if (b == 0x15 || b == 0x23) { memcpy(h[b == 0x23], cur.p, 12); got |= b == 0x15 ? 1 : 2; }
        if (got == 3) break;
        for (; pop; pop--) { if (!sp) return false; cur = st[--sp]; }
    }
    if (got != 3) return false;
    float s = sqrtf(lf(ent + 0x9C0) * lf(ent + 0x9C0) + lf(ent + 0x9C4) * lf(ent + 0x9C4) + lf(ent + 0x9C8) * lf(ent + 0x9C8));
    if (!(s > 0.2f && s < 5.0f)) s = 1;
    out[0] = -0.5f * (h[0][2] + h[1][2]) * s; out[1] = -0.5f * (h[0][1] + h[1][1]) * s; out[2] = 0.5f * (h[1][0] - h[0][0]) * s;
    return out[0] > 1.0f && out[0] < 60.0f;
}
static void pw_make_plan(uint32_t a, uint32_t ka, uint32_t b, uint32_t kb) {
    uint32_t cb[2] = {a, b}, k[2] = {ka, kb};
    float h[2][3], y[2];
    pw_plan = false; pw_corr[0] = pw_corr[1] = 0; pw_loopn = 0;
    for (int i = 0; i < 2; i++) {
        pw_ent[k[i]] = entity_of(cb[i]); pw_yaw[k[i]] = pw_dy[k[i]] = pw_w[k[i]] = 0; pw_dist[k[i]] = PW_SEP * 0.5f; pw_down[k[i]] = 0;
        memset(pw_qa[k[i]], 0, sizeof pw_qa[0]);
        if (!pw_hands(pw_ent[k[i]], 0, h[i])) { printf("power: lado %u sin pose de manos, separacion fija\n", k[i]); return; }
        y[i] = lf(cb[i] + 0x44);
    }
    float w = 0.5f * (h[0][2] + h[1][2]);
    for (int i = 0; i < 2; i++) for (int n = 0; n < 4; n++) {   // arm turn that puts the palms at the common width
        float u[3], v[3], g = pw_yaw[k[i]];
        if (!pw_hands(pw_ent[k[i]], g, u) || !pw_hands(pw_ent[k[i]], g + 0.02f, v) || fabsf(v[2] - u[2]) < 1e-4f) break;
        pw_yaw[k[i]] = std::min(0.35f, std::max(-0.35f, g + (w - u[2]) * 0.02f / (v[2] - u[2])));
    }
    for (int i = 0; i < 2; i++) { pw_hands(pw_ent[k[i]], pw_yaw[k[i]], h[i]); pw_dist[k[i]] = h[i][0] * PW_PALM; }
    float hy[2] = {y[0] - h[0][1], y[1] - h[1][1]};   // up is -Y
    int big = fabsf(h[0][0] - h[1][0]) < 0.05f ? (hy[0] <= hy[1] ? 0 : 1) : h[0][0] > h[1][0] ? 0 : 1;
    if (hy[big] > hy[1 - big] && y[1 - big] > y[big] - 0.5f) big = 1 - big;   // on level ground nobody goes down
    pw_big = k[big];
    pw_dy[k[1 - big]] = hy[big] - hy[1 - big];
    pw_plan = true;
    for (int i = 0; i < 2; i++) printf("power: manos del lado %u: delante %.2f, altura %.2f, ancho %.2f, giro %.3f, sube %.2f\n", k[i], h[i][0], h[i][1], h[i][2], pw_yaw[k[i]], -pw_dy[k[i]]);
}
static float pw_sm(float x) { x = std::min(1.0f, std::max(0.0f, x)); return x * x * (3 - 2 * x); }
// each tick of the struggle: height, distance and arm turn come in with power_in (contact at frame 24) and leave with the result
static void pw_hold(uint32_t cb, uint32_t k, uint32_t an) {
    if (!pw_plan) return;
    uint32_t o = pw_opp[k], ent = pw_ent[k];
    float fr = guest_ptr(ent) ? lf(ent + 0xC98) : 0, up = pw_inph[k] ? pw_sm(fr / 22.0f) : 1.0f;
    pw_w[k] = pw_inph[k] ? pw_sm((fr - 16.0f) / 8.0f) : 1.0f;
    if (an != 0x173u && an != 0x174u) {
        float d = 1.0f - pw_sm((float)++pw_down[k] / (battle60() ? 16.0f : 8.0f));
        up = d; pw_w[k] = d;
    } else if (k == pw_own && guest_ptr(o) && !pw_inph[k] && ++pw_loopn > 6) {   // what is left between the real palms
        float H[2][3]; bool ok = true;
        for (int i = 0; i < 2; i++) {
            uint32_t e = pw_ent[i ? psp_l32(o) & 3 : k], r = guest_ptr(e) ? psp_l32(e + 0xDAC + 4 * 0x15) : 0, l = guest_ptr(e) ? psp_l32(e + 0xDAC + 4 * 0x23) : 0;
            if (!guest_ptr(r) || !guest_ptr(l)) { ok = false; break; }
            for (int j = 0; j < 3; j++) H[i][j] = 0.5f * (lf(r + 0x40 + 4 * j) + lf(l + 0x40 + 4 * j));
        }
        if (ok) {
            uint32_t ko = psp_l32(o) & 3;
            float gap = (H[1][0] - H[0][0]) * pw_dir[0] + (H[1][2] - H[0][2]) * pw_dir[1] - (pw_dist[k] + pw_dist[ko]) * (1 - 1 / PW_PALM);
            float ey = pw_big == k ? H[0][1] - H[1][1] : H[1][1] - H[0][1];
            if (pw_loopn == 7 && pw_logs < 40) { pw_logs++; printf("power: manos medidas, separacion sobrante %.2f, altura %.2f\n", gap, ey); }
            float g = battle60() ? 0.06f : 0.12f;
            pw_corr[0] = std::min(4.0f, std::max(-4.0f, pw_corr[0] + g * gap));
            pw_corr[1] = std::min(4.0f, std::max(-4.0f, pw_corr[1] + g * ey));
        }
    }
    FReg v;
    float sg = k == pw_own ? -1.0f : 1.0f, d = pw_dist[k] - 0.5f * pw_corr[0];
    v.f = pw_mid[0] + pw_dir[0] * d * sg; pwf_v[k][0] = v.u;
    v.f = pw_mid[1] + pw_dir[1] * d * sg; pwf_v[k][2] = v.u;
    v.u = pw_y0[k]; v.f += (pw_dy[k] + (k == pw_big ? 0.0f : pw_corr[1])) * up; pwf_v[k][1] = v.u;
}
// bone walk 0x089B29EC, before it: the arm turn goes into the local rotation of both shoulders (once per sampled pose)
static void pw_arms(uint32_t ent) {
    for (int k = 0; k < 4; k++) {
        if (pw_st[k] != 2 || !pw_plan || pw_ent[k] != ent) continue;
        for (int i = 0; i < 2; i++) {
            float a = (i ? -pw_yaw[k] : pw_yaw[k]) * pw_w[k];
            uint32_t b = psp_l32(ent + 0xDAC + 4 * (i ? 0x21 : 0x13));
            if (fabsf(a) < 1e-4f || !guest_ptr(b)) continue;
            uint32_t now[4]; for (int j = 0; j < 4; j++) now[j] = psp_l32(b + 0xA0 + 4 * j);
            if (!memcmp(now, pw_qa[k][i], 16)) continue;
            float ax[3], n = 0;   // the vertical axis seen from the parent
            for (int j = 0; j < 3; j++) {
                float r0 = lf(b + 0x50 + 16 * j), r1 = lf(b + 0x54 + 16 * j), r2 = lf(b + 0x58 + 16 * j), l = sqrtf(r0 * r0 + r1 * r1 + r2 * r2);
                ax[j] = l > 1e-4f ? r1 / l : 0; n += ax[j] * ax[j];
            }
            if (!(n > 0.9f && n < 1.1f)) continue;
            float s = sinf(a * 0.5f) / sqrtf(n), r[4] = {ax[0] * s, ax[1] * s, ax[2] * s, cosf(a * 0.5f)}, q[4];
            memcpy(q, now, 16);
            pw_qmul(r, q, q);
            for (int j = 0; j < 4; j++) ef(b + 0xA0 + 4 * j, q[j]);
            memcpy(pw_qa[k][i], q, 16);
        }
        return;
    }
}
static void pw_place(uint32_t cb, uint32_t k) {
    uint32_t o = pw_opp[k];
    if (!guest_ptr(o)) return;
    FReg x, z, ox, oz; x.u = pwf_v[k][0]; z.u = pwf_v[k][2]; ox.u = psp_l32(o + 0x40); oz.u = psp_l32(o + 0x48);
    if (!pw_midok) {
        float dx = ox.f - x.f, dz = oz.f - z.f, l = sqrtf(dx * dx + dz * dz);
        if (l < 0.01f) return;
        pw_mid[0] = (x.f + ox.f) * 0.5f; pw_mid[1] = (z.f + oz.f) * 0.5f; pw_dir[0] = dx / l; pw_dir[1] = dz / l; pw_own = k; pw_midok = true;
        pw_make_plan(cb, k, o, psp_l32(o) & 3);
        printf("power: tick %u, lado %u entra al forcejeo, separacion %.2f -> %.2f\n", pw_tk, k, l, pw_dist[k] + pw_dist[psp_l32(o) & 3]);
    }
    float sg = k == pw_own ? -pw_dist[k] : pw_dist[k];
    pw_y0[k] = pwf_v[k][1];
    x.f = pw_mid[0] + pw_dir[0] * sg; z.f = pw_mid[1] + pw_dir[1] * sg;
    pwf_v[k][0] = x.u; pwf_v[k][2] = z.u;
    psp_s32(cb + 0x40, x.u); psp_s32(cb + 0x48, z.u);
    if (pwc_t0 < 0) pwc_t0 = pwc_on ? pwc_t : 0;
}
static void pw_tick(Ctx& c, uint32_t cb, uint32_t k) {
    uint32_t a = psp_l32(cb + 0x984), an = psp_l32(cb + 0x9B0);
    if (cb == rv_base) pw_tk++;
    static int tlogs = 0;
    auto zone = [](uint32_t x) { return x >= 0xBCu && x <= 0xCAu; };
    if (a != pw_last[k] && (zone(a) || zone(pw_last[k])) && tlogs < 80) { tlogs++; printf("power: tick %u, lado %u accion 0x%X -> 0x%X (anim 0x%X, cuadro %d)\n", pw_tk, k, pw_last[k], a, an, (int)psp_l32(cb + 0x9A0)); }
    if (pw_st[k] && a != pw_last[k] && pw_logs < 40) { pw_logs++; printf("power: lado %u accion 0x%X -> 0x%X (anim 0x%X, estado %d)\n", k, pw_last[k], a, an, pw_st[k]); }
    pw_last[k] = a;
    if (pw_st[k] == 1) {
        if (a == 0x109u) { pw_st[k] = 2; for (int i = 0; i < 8; i++) pwf_v[k][i] = psp_l32(cb + PWF_OFF[i]); pw_place(cb, k); }
        else if (++pw_wait[k] > 30) { pw_st[k] = 0; if (pw_logs < 40) { pw_logs++; printf("power: lado %u no entro al forcejeo (accion 0x%X, bloqueo %u)\n", k, a, psp_l8(cb + 0x9AC)); } }
    } else if (pw_st[k] == 2) {
        uint32_t ent = entity_of(cb);
        if (pw_inph[k] && a == 0x109u && (an == 0x173u || an == 0x174u) && ent) {
            FReg len, cur, spd; len.u = psp_l32(ent + 0xB64); cur.u = psp_l32(ent + 0xC98); spd.u = psp_l32(ent + 0xCA0);
            if (cur.f > 1.5f && cur.f + 2.0f * spd.f >= len.f) {
                pw_inph[k] = false;
                Ctx c2 = c; c2.r[4] = cb; c2.r[5] = an; c2.f[12].f = 0.0f; c2.r[31] = 0;
                psp_call(c2, 0x089155B0u);
                if (pw_logs < 40) { pw_logs++; printf("power: tick %u, lado %u pasa al bucle (cuadro %.1f de %.1f, velocidad %.3f)\n", pw_tk, k, cur.f, len.f, spd.f); }
            }
        }
        if (a == 0x109u) {   // the rush clash handler 0x0896DF98 turns the pair every tick (+0xD4 += 0.5 at 0x0896E780): pose kept
            FReg y0, y1; y0.u = pwf_v[k][4]; y1.u = psp_l32(cb + 0x54);
            static int flogs = 0;
            if (fabsf(y1.f - y0.f) > 0.01f && flogs < 8) { flogs++; printf("power: lado %u giraba (orientacion %.3f -> %.3f), se mantiene\n", k, y0.f, y1.f); }
            pw_hold(cb, k, an);
            for (int i = 0; i < 8; i++) psp_s32(cb + PWF_OFF[i], pwf_v[k][i]);
        }
        if (a == 0x109u && an == 0x175u && !pw_win[k]) pw_win[k] = true;
        else if (a != 0x109u) { pw_st[k] = a == 0x6Eu ? 3 : 0; if (pw_plan) psp_s32(cb + 0x44, pw_y0[k]); }
    } else if (pw_st[k] == 3 && a != 0x6Eu) pw_st[k] = 0;
}
static void pw_forced(uint32_t cb, uint32_t k) {
    if (pw_st[k] != 2 || !pw_win[k]) return;
    psp_s32(cb + 0x988, 0x6Eu);
    pw_win[k] = false;
    if (pw_logs < 40) { pw_logs++; printf("power: lado %u gana el forcejeo, golpe final (bloqueo %u)\n", k, psp_l8(cb + 0x9AC)); }
}
static bool pw_anim(Ctx& c, void (*orig)(Ctx&)) {   // 0x089B0278(ent, dest, motion, out)
    uint32_t ent = c.r[4], id = c.r[6];
    if ((id != 0x173u && id != 0x174u) || !ent) return false;
    uint32_t slot = 0; while (slot < 8 && psp_l32(0x08B61178u + 4u * slot) != ent) slot++;
    uint32_t cb = slot < 8 ? sp_cb_slot(slot) : 0, k = cb ? psp_l32(cb) : 9;
    if (k >= 4 || !pw_st[k]) return false;
    static uint32_t alt[2]; static bool tried[2];
    int w = pw_inph[k] ? 0 : 1;
    if (!tried[w]) { tried[w] = true; const char* nm = w ? "../../games/ttt/power/power_loop.tanm" : "../../games/ttt/power/power_in.tanm"; alt[w] = ch_load(nm, nm + 6); }
    if (!alt[w]) return false;
    uint32_t p = ent + 0xC0u + 4u * id, keep = psp_l32(p);
    psp_s32(p, alt[w]);
    orig(c);
    psp_s32(p, keep);
    if (!w) pw_read_pose(c.r[2]);
    return true;
}
static bool pw_shared() { for (int i = 0; i < 4; i++) if (pw_st[i] == 1 || pw_st[i] == 2) return true; return false; }
// rush clash sequence 0x08938E10(clash): +0 / +4 fighter indices, +0x10 state (9 struggle, 10 result), +0x14 timer (struggle up to 76).
// Power Impact: the struggle lasts 44 ticks more (4 s) and takes the beam clash voices: 0x14 from each fighter (ticks 0 and 30),
// 0x15 from the winner; all times in seconds, at 30 and 60 fps (the game's own 0x18 / 0x19 are silent in TTT)
static void pw_seq(Ctx& c, void (*orig)(Ctx&)) {
    uint32_t s = c.r[4], st = psp_l32(s + 0x10), tm = psp_l32(s + 0x14), t = psp_l32(0x08A7DBC8u), base = guest_ptr(t) ? psp_l32(t + 4) : 0;
    int ia = (int)psp_l32(s), ib = (int)psp_l32(s + 4);
    uint32_t a = base && ia >= 0 && ia < 8 ? base + 0x1A90u * ia : 0, b = base && ib >= 0 && ib < 8 ? base + 0x1A90u * ib : 0;
    uint32_t ka = a ? psp_l32(a) : 9, kb = b ? psp_l32(b) : 9;
    if (ka >= 4 || kb >= 4 || !pw_st[ka] || !pw_st[kb]) { orig(c); return; }
    static int extra = 0, el = 0, slogs = 0;
    int f = battle60() ? 2 : 1;   // the sequence runs once per tick: 4.5 s in all, voices at 0.3 s and 1.5 s
    if ((st == 8 || st == 9) && (pwc_on || pwc_arm)) {
        if (!pwc_on || pwc_a != a || pwc_b != b) { pwc_on = true; pwc_arm = false; pwc_a = a; pwc_b = b; pwc_t = 0; pwc_side = 0.0f; }
        else pwc_t++;
    } else pwc_on = false;
    if (st == 9) {
        if (tm == 0) { extra = 0; el = 0; }
        el++;
        if (el == 9 * f) kai_guest(c, 0x08942B5Cu, a, 0x14);
        if (el == 45 * f) kai_guest(c, 0x08942B5Cu, b, 0x14);
        if (tm == 45 && extra < 135 * f - 76) { extra++; psp_s32(s + 0x14, 44); }
    }
    bool res = st == 10 && tm == 0;
    orig(c);
    if (res) {
        uint32_t w = psp_l8(a + 0x105C) ? a : psp_l8(b + 0x105C) ? b : 0;
        if (w) kai_guest(c, 0x08942B5Cu, w, 0x15);
        if (slogs < 20) { slogs++; printf("power: tick %u, fin del forcejeo (marcadores %d y %d, ganador lado %d)\n", pw_tk, (int)psp_l32(a + 0xB64), (int)psp_l32(b + 0xB64), w ? (int)psp_l32(w) : -1); }
    } else if (st == 9 && tm == 0 && slogs < 20) { slogs++; printf("power: tick %u, empieza el forcejeo (lados %u y %u)\n", pw_tk, ka, kb); }
}
// charge aura during the struggle loop: the per-frame aura control 0x0892B004(cb) creates the charge aura node while byte +0x1606
// (charging) is set and fades it when it drops
static void pw_aura(Ctx& c, void (*orig)(Ctx&)) {
    uint32_t cb = c.r[4], k = guest_ptr(cb) ? psp_l32(cb) : 9;
    if (k >= 4 || pw_st[k] != 2 || pw_inph[k] || psp_l32(cb + 0x984) != 0x109u) { orig(c); return; }
    uint8_t keep = psp_l8(cb + 0x1606);
    psp_s8(cb + 0x1606, 1);
    orig(c);
    psp_s8(cb + 0x1606, keep);
}
// command prompt kind 0x089D8148(obj, kind), entry hook: kind 2 (27_COMMAND_maru_renda) becomes 0 (30_COMMAND_sankaku_renda)
// during a rush clash
static void pw_prompt(Ctx& c) {
    uint32_t t = psp_l32(0x08A7DBC8u), base = guest_ptr(t) ? psp_l32(t + 4) : 0, n = base ? psp_l32(t) : 0;
    bool clash = false, grab = false;
    for (uint32_t i = 0; i < n && i < 8; i++) {
        uint32_t a = psp_l32(base + 0x1A90u * i + 0x984);
        clash |= a == 0x109u; grab |= a >= 0xC2u && a <= 0xC4u;
    }
    static int plogs = 0;
    if ((clash || grab) && plogs < 12) { plogs++; printf("power: aviso de tipo 0x%X (forcejeo %d)\n", c.r[5], clash); }
    if (!clash) return;
    if (c.r[5] == 2u) c.r[5] = 0;
}
