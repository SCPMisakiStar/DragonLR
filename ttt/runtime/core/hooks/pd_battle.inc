#include <atomic>
// item 90 PD battles (1 vs 1, up to 5 members per team). KO relay through the game's own replacement chain (clash event
// 0x0E -> 0x11 -> 0x1D, survival's): the gate 0x088581F8 opens it while the KO'd team has a living bench member, which the port
// writes into the team's reserve slot (member + 2: entry +0xC, variant +0x80, gauge +0x5C, copied by state 0x1D to the fighter).
// Bench: BT3 1:1, +100 life (up to the bar it is in) and +1000 ki per second. Members from the select (select_menu.inc sm_pd_publish)
#include <thread>
#include <chrono>
struct PdMem { uint32_t ch, co, g[21]; bool dead, gone, l1 = false, dk = false; uint8_t dl = 0; };   // dl: costume chosen in the select (0 normal, 1 / 2 damaged), l1: level 1 textures on, dk: level 2 model checked   // gone: absorbed by a fusion (not listed on the bench)
struct PdTeam { int n, act, pend, sec, sw_to, sw_st, sw_n, gauge, rate, tgt, flip, flip_n, fzc, fzk, fzcls, fzcpu, fzm, fzmi, fzoch, fzoco, fzfl_n; float fzt; uint32_t fzog[21], fzfl_vb; PdMem m[5]; uint32_t f; };   // fzm: member holding a Metamoru fusion, fzt: its time left on the bench   // fzc: bench member of the fusion being set up, fzk: fused Metamoru partner   // tgt: BT3 switch target (+0x9A0); flip: last candidate move (-1 prev, 1 next), flip_n counts them for the HUD
static PdTeam pd_t[2];
static bool pd_live = false, pd_init[2];
static uint32_t pd_pm = 0, pd_ph = 0xFFFFFFFFu;
static int pd_logs = 0;
static uint8_t pd_fl[2][0x344];
static void pd_trace(int t, uint32_t f);
static int pd_trace_t = -1, pd_trace_n = 0, pd_trace_logs = 0;
static uint32_t pd_trace_act = 0xFFFFFFFFu, pd_trace_mo = 0xFFFFFFFFu, pd_trace_hid = 0xFFFFFFFFu;
static std::atomic<int> pd_req{0};   // manual switch asked by the input thread: team + 1
static std::atomic<int> pd_pk{0};   // candidate move asked by the input thread: (team + 1) * 4 + 1 next / 2 previous
static std::atomic<int> pd_open{0}, pd_slot{0};   // SZ bars team panel: held = team + 1 (device << 4); pick = (team + 1) * 8 + slot
static int pd_szon[2] = {-1, -1}, pd_szon_n[2] = {0, 0};   // last slot that switched (HUD chosen animation)
static int pd_choice = 0;   // mode menu before Free battle / Training (mp_menu.inc): 0 Tag Team, 1 PD battle
static bool pd_menu_on() { static int on = -1; if (on < 0) { const char* e = getenv("TTT_PD_MENU"); on = !(e && *e == '0'); } return on; }
static const int PD_BAR = 10000;

static void pd_log_cap(const char* s) { if (pd_logs < 80) { pd_logs++; printf("%s", s); } }
struct PdTeam;
int psp_menu_of_chara(int c);
static void fz_resume(PdTeam& T, uint32_t f);
static void fz_split(int t, PdTeam& T);
// network PD (online room mode 2 or ranked 5vs5): the select sends the benches (command 8) and the battle requests travel as
// command 7 inside the lockstep input, applied on every machine at the same frame
static bool pd_nroom = false, pd_kept = false;
static int pd_cpu_wait[2] = {-1, -1};
static int pd_nsw[2], pd_npk[2], pd_nslot[2];
static void nc_send(int type, const uint8_t* d);
bool net_online_on();
int net_online_room_mode();
bool psp_net_lan_pd();
static bool pd_room_is_pd() { return net_online_on() ? net_online_room_mode() == 2 : psp_net_lan_pd(); }
static bool pd_mode_ok() { uint32_t md = psp_l32(0x08B48A28u); return md != 3 && md != 12 && (md < 11 || md > 13 || (md == 11 && pd_nroom)); }
static bool pd_net_on() { return pd_nroom && psp_l32(0x08B48A28u) == 11; }
static int pd_sel_n[2] = {0, 0}, pd_sel_m0[2] = {-1, -1}, pd_sel_mi[2][5] = {{-1, -1, -1, -1, -1}, {-1, -1, -1, -1, -1}};   // mi: select menu number of each member (HUD faces)
static uint32_t pd_sel_ch[2][4], pd_sel_co[2][4];
static int pd_sel_dmg[2][5];
static int pd_bench_cfg(int t, uint32_t* ch, uint32_t* co) {
    int n = std::min(std::max(pd_sel_n[t], 0), 4);
    for (int i = 0; i < n; i++) { ch[i] = pd_sel_ch[t][i]; co[i] = pd_sel_co[t][i]; }
    return n;
}
static uint32_t pd_fighter(int t) {
    uint32_t tb = psp_l32(0x08A7DBC8u);
    if (!guest_ptr(tb)) return 0;
    uint32_t n = psp_l32(tb), b = psp_l32(tb + 4), r = 0;
    int cnt = 0;
    for (uint32_t i = 0; i < n && i < 8; i++) {
        uint32_t f = b + 0x1A90u * i;
        if (!psp_l32(f + 0xC)) continue;
        cnt++;
        if ((int)psp_l32(f + 4) == t) r = f;
    }
    return cnt == 2 ? r : 0;
}
static void pd_rec(uint32_t ch, uint32_t* life, uint32_t* ki) {
    uint32_t tb = psp_l32(0x08A7DBC8u), rt = guest_ptr(tb) ? psp_l32(tb + 0x30) : 0;
    *life = *ki = 0;
    if (!guest_ptr(rt)) return;
    *life = psp_l32(rt + ch * 16u); *ki = psp_l32(rt + ch * 16u + 4);
}
// BT3 switch gauge (fighter +0x99C): 100000 / (seconds * 30) per tick, seconds = character param BT3 +0x64 = TTT +0x6C (entity +0x91C,
// the TTT layout has 8 more bytes at +0x10) of the active member, / 1.2 with ability 0x34, then x2 (0x1B) or / 0.8 (0x35)
static bool pd_ability(uint32_t f, int n) {
    uint32_t mb = psp_l32(f + 0x9D0) + 0xA8u * psp_l32(f + 8);
    return (psp_l32(mb + 0x34 + 4u * (uint32_t)(n >> 5)) >> (n & 31)) & 1u;
}
static int pd_rate(uint32_t f, int keep) {
    uint32_t e = psp_l32(0x08B61178u + 4 * psp_l32(f + 0x2C)), pr = guest_ptr(e) ? psp_l32(e + 0x91C) : 0;
    float sec = guest_ptr(pr) ? lf(pr + 0x6C) : 0.0f;
    if (!(sec >= 1.0f && sec <= 120.0f)) return keep;
    if (pd_ability(f, 0x34)) sec /= 1.2f;
    if (pd_ability(f, 0x1B)) sec += sec;
    else if (pd_ability(f, 0x35)) sec /= 0.8f;
    return (int)(100000.0f / (sec * 30.0f));
}
static void pd_start(int t, uint32_t f) {
    PdTeam& T = pd_t[t];
    uint32_t ch[4], co[4];
    int nb = pd_bench_cfg(t, ch, co);
    uint32_t mb = psp_l32(f + 0x9D0) + 0xA8u * psp_l32(f + 8);
    T.n = 1 + nb; T.act = 0; T.pend = -1; T.sec = 0; T.f = f; T.sw_to = -1; T.sw_st = 0; T.gauge = 0; T.tgt = 1; T.flip = 0; T.flip_n = 0; T.fzc = T.fzk = -1; T.fzcpu = 0; T.fzm = T.fzmi = -1; T.fzt = -1; T.fzfl_n = 0;
    T.rate = pd_rate(f, 100000 / (20 * 30));
    if (pd_ability(f, 0x1B)) T.gauge = 100000;
    T.m[0].ch = psp_l32(mb + 0xC); T.m[0].co = psp_l32(mb + 0x10); T.m[0].dead = false; T.m[0].l1 = false; T.m[0].dk = true; T.m[0].dl = 0;
    for (int k = 0; k < 21; k++) T.m[0].g[k] = psp_l32(f + 0x1A34 + 4 * k);
    char s[256];
    int o = snprintf(s, sizeof(s), "pd: equipo %d (modo %u, barra %.1f s) miembro 0 = %u/%u (seleccion %d) vida %d/%d ki %d/%d", t, psp_l32(0x08B48A28u), 100000.0f / (T.rate * 30.0f), T.m[0].ch, T.m[0].co, pd_sel_m0[t],
                     (int)T.m[0].g[0], (int)T.m[0].g[1], (int)T.m[0].g[3], (int)T.m[0].g[4]);
    for (int i = 0; i < nb; i++) {
        PdMem& M = T.m[1 + i];
        memcpy(M.g, T.m[0].g, sizeof(M.g));
        uint32_t lf, kx;
        pd_rec(ch[i], &lf, &kx);
        M.ch = ch[i]; M.co = co[i]; M.dead = M.gone = false; M.l1 = M.dk = false; M.dl = pd_nroom ? 0 : (uint8_t)std::min(std::max(pd_sel_dmg[t][1 + i], 0), 2);
        if ((int)lf > 0) { M.g[0] = M.g[1] = lf; }
        else { M.g[0] = M.g[1]; }
        if ((int)kx > 0) M.g[3] = std::min(kx, M.g[4]);   // record +4 = starting ki (the maximum stays the fighter's)
        M.g[9] = 0; M.g[10] = 0;
        if (o < (int)sizeof(s) - 48) o += snprintf(s + o, sizeof(s) - o, ", %d = %u/%u vida %d ki %d", 1 + i, M.ch, M.co, (int)M.g[1], (int)M.g[4]);
    }
    snprintf(s + (o < (int)sizeof(s) - 2 ? o : (int)sizeof(s) - 2), 2, "\n");
    pd_log_cap(s);
}
static int pd_next(const PdTeam& T) {
    for (int i = 1; i <= T.n; i++) { int k = (T.act + i) % T.n; if (k != T.act && !T.m[k].dead) return k; }
    return -1;
}
// BT3 BtlMember_Next/PrevSwitchTarget and GetSwitchTarget (btl_char_member.c 298): skips the active member and the dead ones
static void pd_tgt_next(PdTeam& T) {
    for (int i = 0; i < T.n; i++) { int k = (T.tgt + i + 1) % T.n; if (k != T.act && !T.m[k].dead) { T.tgt = k; return; } }
}
static void pd_tgt_prev(PdTeam& T) {
    for (int i = T.n - 1; i >= 0; i--) { int k = (T.tgt + i) % T.n; if (k != T.act && !T.m[k].dead) { T.tgt = k; return; } }
}
static int pd_target(PdTeam& T) {
    if (T.tgt < 0 || T.tgt >= T.n || T.m[T.tgt].dead) pd_tgt_next(T);
    if (T.tgt == T.act) pd_tgt_next(T);
    return T.tgt != T.act && T.tgt >= 0 && T.tgt < T.n && !T.m[T.tgt].dead ? T.tgt : -1;
}
static bool pd_has_bench(int t) {
    const PdTeam& T = pd_t[t];
    if (!pd_live || !pd_init[t] || T.n < 2) return false;
    return T.pend >= 0 || pd_next(T) >= 0;
}
static void pd_reserve(int t, uint32_t f, int k) {
    const PdMem& M = pd_t[t].m[k];
    uint32_t base = psp_l32(f + 0x9D0), idx = psp_l32(f + 8), a = base + 0xA8u * idx, r = base + 0xA8u * (idx + 2);
    for (uint32_t o = 0xC; o < 0xA8; o += 4) psp_s32(r + o, psp_l32(a + o));
    psp_s32(r + 0xC, M.ch); psp_s32(r + 0x10, M.co);
    psp_s8(r + 0x80, (uint8_t)(M.g[9] & 0xFF)); psp_s8(r + 0x84, 0);
    for (int i = 0; i < 21; i++) psp_s32(r + 0x5C + 4 * i, M.g[i]);
}
static void pd_drop() {   // the fighters are gone: no switch in flight may write through their old address
    for (int t = 0; t < 2; t++) { pd_t[t].sw_to = -1; pd_t[t].sw_st = 0; pd_t[t].f = 0; pd_t[t].fzc = -1; }
    pd_req.store(0); pd_pk.store(0); pd_slot.store(0);
}
static void pd_reset() {
    pd_drop();
    for (int t = 0; t < 2; t++) { pd_init[t] = false; pd_t[t].n = 0; pd_t[t].pend = -1; pd_nsw[t] = pd_npk[t] = pd_nslot[t] = 0; }
    pd_kept = false;
    pd_cpu_wait[0] = pd_cpu_wait[1] = -1;
    pd_live = false;
}
static int pd_alive(const PdTeam& T) { int n = 0; for (int i = 0; i < T.n; i++) n += !T.m[i].dead; return n; }
// BT3 BtlAct_CanSwitch: two living members and a full gauge; the port also waits for an idle change queue and a free fighter
static bool pd_take_sw(int t) {
    if (pd_net_on()) { bool v = pd_nsw[t] != 0; pd_nsw[t] = 0; return v; }
    if (pd_req.load() != t + 1) return false;
    pd_req.store(0);
    return true;
}
static void pd_ask_sw(int t) { if (pd_net_on()) pd_nsw[t] = 1; else pd_req.store(t + 1); }
static bool pd_can_switch(int t, uint32_t f) {
    const PdTeam& T = pd_t[t];
    if (!pd_live || !pd_init[t] || T.n < 2 || T.pend >= 0 || T.sw_to >= 0 || T.gauge < 100000 || pd_alive(T) < 2) return false;
    uint32_t q = psp_l32(0x08A7DBC8u) + 0x198, act = psp_l32(f + 0x984);
    bool idle = (psp_l32(q + 0x244) & 0xF) == (psp_l32(q + 0x248) & 0xF) && psp_l32(q + 0x24C) == 0;
    return idle && (int)psp_l32(f + 0x1A34) > 0 && !psp_l8(f + 0x1A5C) && act != 0x13Eu && act != 0x14Au && !(act >= 0xCEu && act <= 0xD4u);
}
// manual switch, BT3 1:1 with the game's own member actions (BT3 + 0xF): 0x102 leave (RequestChara of the switch fields +0x9D4..+0x9EC
// at frame 1, SetReady and 0x103 when loaded), 0x103 one hidden frame on the new model (SetDone), 0x104 lands. sw_st 1 armed, 2 leaving, 3 in
static void pd_switch_tick(int t, uint32_t f) {
    PdTeam& T = pd_t[t];
    uint32_t act = psp_l32(f + 0x984), tm = battle60() ? 60u : 30u;
    char s[200];
    if (T.sw_to < 0) {
        if (!pd_take_sw(t)) return;
        if (!pd_can_switch(t, f) || psp_l32(f) > 3) { snprintf(s, sizeof(s), "pd: equipo %d cambio rechazado (barra %d, accion 0x%X)\n", t, T.gauge, act); pd_log_cap(s); return; }
        int to = pd_target(T);
        if (to < 0) return;
        for (int i = 0; i < 21; i++) T.m[T.act].g[i] = psp_l32(f + 0x1A34 + 4 * i);
        T.sw_to = to; T.sw_st = 1; T.sw_n = 0; T.gauge = 0;
        if (T.fzk >= 0 && T.act == T.fzm) { T.fzt = (float)std::max(1, (int)psp_l32(f + 0x1720)); psp_s32(f + 0x1720, 0); }   // Metamoru: its time keeps running on the bench
        uint32_t ch = T.m[to].ch;
        psp_s32(f + 0x9D4, psp_l32(f + 8)); psp_s32(f + 0x9D8, ch); psp_s32(f + 0x9DC, T.m[to].co); psp_s8(f + 0x9E0, (uint8_t)T.m[to].g[9]);
        psp_s32(f + 0x9E4, ch); psp_s32(f + 0x9E8, ch); psp_s32(f + 0x9EC, ch);
        snprintf(s, sizeof(s), "pd: equipo %d cambio manual %d -> %d (%u/%u) accion 0x%X\n", t, T.act, to, ch, T.m[to].co, act);
        pd_log_cap(s);
        return;
    }
    int to = T.sw_to;
    T.sw_n++;
    if (T.sw_st == 1) {
        if (T.sw_n <= 2 * (int)tm && (int)psp_l32(f + 0x1A34) > 0) return;
        T.sw_to = -1; T.sw_st = 0; T.gauge = 100000;
        if (T.fzk >= 0 && T.act == T.fzm && T.fzt > 0) { psp_s32(f + 0x1720, (int)T.fzt); T.fzt = -1; }
        snprintf(s, sizeof(s), "pd: equipo %d cambio cancelado (accion 0x%X)\n", t, act); pd_log_cap(s);
    } else if (T.sw_st == 2 && act == 0x103u) {
        PdMem& O = T.m[T.act];
        O.g[0] = psp_l32(f + 0x1A34); O.g[3] = psp_l32(f + 0x1A40);
        if ((int)O.g[0] <= 0) O.dead = true;
        uint32_t mb = psp_l32(f + 0x9D0) + 0xA8u * psp_l32(f + 8);
        psp_s32(mb + 0xC, T.m[to].ch); psp_s32(mb + 0x10, T.m[to].co); psp_s8(mb + 0x80, (uint8_t)T.m[to].g[9]);
        for (int i = 0; i < 21; i++) psp_s32(f + 0x1A34 + 4 * i, T.m[to].g[i]);
        T.act = to; T.sw_st = 3;
        fz_resume(T, f);
        pd_target(T);
        snprintf(s, sizeof(s), "pd: equipo %d entra por cambio el miembro %d en %d ticks, vida %d/%d ki %d/%d\n", t, to, T.sw_n, (int)T.m[to].g[0], (int)T.m[to].g[1], (int)T.m[to].g[3], (int)T.m[to].g[4]);
        pd_log_cap(s);
    } else if (T.sw_st == 3 && act != 0x103u && act != 0x104u) {
        T.sw_to = -1; T.sw_st = 0;
        snprintf(s, sizeof(s), "pd: equipo %d cambio terminado en %d ticks (accion 0x%X)\n", t, T.sw_n, act); pd_log_cap(s);
    } else if (T.sw_n > 20 * (int)tm) {
        T.sw_to = -1; T.sw_st = 0;
        uint32_t mb = psp_l32(f + 0x9D0) + 0xA8u * psp_l32(f + 8);
        snprintf(s, sizeof(s), "pd: equipo %d cambio atascado (accion 0x%X, miembro %u/%u)\n", t, act, psp_l32(mb + 0xC), psp_l32(mb + 0x10)); pd_log_cap(s);
    }
}
// forced-action check 0x0894A614, after the game's: an armed switch starts action 0x102 unless a reaction was forced this tick;
// while leaving (0x102 / 0x103, the change job in flight) no forced action replaces the pending one
static void pd_forced(uint32_t f, uint32_t nx) {
    if (!pd_live || !guest_ptr(f) || psp_l32(f + 8) != 0) return;
    int t = (int)psp_l32(f + 4);
    if (t < 0 || t > 1) return;
    PdTeam& T = pd_t[t];
    uint32_t act = psp_l32(f + 0x984), cur = psp_l32(f + 0x988);
    if (T.fzc >= 0 && T.f == f && (int)psp_l32(f + 0x171C) > 0 && cur == nx && (int)psp_l32(f + 0x1A34) > 0) {   // BT3 QueueFusion: no partner to answer the request, the fusion starts at once
        psp_s32(f + 0x988, T.fzcls == 2 ? 0x100u : 0xFFu);
        psp_s32(f + 0x171C, 0);
        psp_s8(f + 0xF2B, 0); psp_s8(f + 0x10CD, 0);
        uint32_t ft = psp_l32(0x08A7DBC8u), fi = psp_l32(f) ^ 1;   // the empty partner slot reads as a human partner: the fused fighter would pass to its pad and view
        if (guest_ptr(ft) && fi < psp_l32(ft)) {
            uint32_t pf = psp_l32(ft + 4) + 0x1A90u * fi;
            T.fzcpu = psp_l8(pf + 0x1690); psp_s8(pf + 0x1690, 1);
        }
        pd_trace_t = t; pd_trace_n = 0; pd_trace_logs = 0; pd_trace_act = pd_trace_mo = pd_trace_hid = 0xFFFFFFFFu;
        char s[80]; snprintf(s, sizeof s, "pd: equipo %d fusion aceptada, accion 0x%X\n", t, T.fzcls == 2 ? 0x100u : 0xFFu); pd_log_cap(s);
        return;
    }
    if (T.sw_to < 0) return;
    if (T.sw_st == 1) {
        if (cur != nx || (int)psp_l32(f + 0x1A34) <= 0) return;
        psp_s32(f + 0x988, 0x102u);
        T.sw_st = 2; T.sw_n = 0;
        pd_trace_t = t; pd_trace_n = 0; pd_trace_logs = 0; pd_trace_act = pd_trace_mo = 0xFFFFFFFFu;
    } else if ((act == 0x102u || act == 0x103u) && cur != nx) psp_s32(f + 0x988, nx);
}
// change job 0x088553F0 of a switching fighter: the member entry first (0x0890FBD0 does not copy it for actions 0x102..0x107)
static uint32_t pd_job_f(uint32_t j) {
    if (!pd_live || !guest_ptr(j)) return 0;
    uint32_t t = psp_l32(j + 0x10);
    if (t > 1) return 0;
    const PdTeam& T = pd_t[t];
    if (T.sw_to < 0 || T.sw_st != 2 || !guest_ptr(T.f) || psp_l32(T.f + 8) != psp_l32(j + 0x14) || psp_l32(j + 0x18) != T.m[T.sw_to].ch) return 0;
    return T.f;
}
static bool pd_fast(uint32_t j) { return pd_job_f(j) != 0; }
static bool pd_job(Ctx& c, void (*orig)(Ctx&)) {
    uint32_t j = c.r[4];
    if (!guest_ptr(j) || (psp_l32(j + 8) != 1 && psp_l32(j + 8) != 2)) return false;
    uint32_t f = pd_job_f(j);
    if (!f) return false;
    uint32_t mb = psp_l32(f + 0x9D0) + 0xA8u * psp_l32(f + 8);
    psp_s32(mb + 0xC, psp_l32(j + 0x18)); psp_s32(mb + 0x10, psp_l32(j + 0x28)); psp_s8(mb + 0x80, psp_l8(j + 0x2C));
    orig(c);
    return true;
}
// input thread: L3+R3 or X pressed by the local player; 1 when a switch was asked
int psp_input_switch() {
    uint32_t tb = psp_l32(0x08A7DBC8u), b = guest_ptr(tb) ? psp_l32(tb + 4) : 0;
    int n = guest_ptr(tb) ? (int)psp_l32(tb) : 0;
    if (!pd_live || !guest_ptr(b) || n <= 0 || n > 8) return 0;
    for (int i = 0; i < n; i++) {
        uint32_t f = b + i * 0x1A90u;
        if ((int)psp_l32(f + 0x2C) != local_slot_cache || !psp_l32(f + 0xC)) continue;
        int t = (int)psp_l32(f + 4);
        if (t < 0 || t > 1 || pd_t[t].n < 2) return 0;
        pd_req.store(t + 1);
        return 1;
    }
    return 0;
}
// input thread: right stick up / down (pad) or the mouse wheel moved the switch candidate (BT3 btl_char_action.c ~1082)
static bool pd_sz_bars();
int psp_input_pick(int dir) {
    uint32_t tb = psp_l32(0x08A7DBC8u), b = guest_ptr(tb) ? psp_l32(tb + 4) : 0;
    int n = guest_ptr(tb) ? (int)psp_l32(tb) : 0;
    if (!pd_live || !guest_ptr(b) || n <= 0 || n > 8 || pd_sz_bars()) return 0;
    for (int i = 0; i < n; i++) {
        uint32_t f = b + i * 0x1A90u;
        if ((int)psp_l32(f + 0x2C) != local_slot_cache || !psp_l32(f + 0xC)) continue;
        int t = (int)psp_l32(f + 4);
        if (t < 0 || t > 1 || pd_t[t].n < 3) return 0;
        pd_pk.store((t + 1) * 4 + (dir > 0 ? 1 : 2));
        return 1;
    }
    return 0;
}
// input thread, every frame: with SZ bars holding the switch control opens the team panel (1 while open; a tap does nothing)
int psp_input_pd_panel(int held, int dev) {
    uint32_t tb = psp_l32(0x08A7DBC8u), b = guest_ptr(tb) ? psp_l32(tb + 4) : 0;
    int n = guest_ptr(tb) ? (int)psp_l32(tb) : 0;
    if (!held || !pd_live || !pd_sz_bars() || !guest_ptr(b) || n <= 0 || n > 8) { pd_open.store(0); return 0; }
    for (int i = 0; i < n; i++) {
        uint32_t f = b + i * 0x1A90u;
        if ((int)psp_l32(f + 0x2C) != local_slot_cache || !psp_l32(f + 0xC)) continue;
        int t = (int)psp_l32(f + 4);
        if (t < 0 || t > 1 || pd_t[t].n < 2) break;
        static int lg = 0;
        if ((pd_open.exchange((t + 1) | dev << 4) & 15) != t + 1 && lg++ < 20) printf("pd: panel de equipo abierto (equipo %d, %s)\n", t, dev ? "teclado" : "mando");
        return 1;
    }
    pd_open.store(0);
    return 0;
}
int psp_input_pd_slot(int j) {
    int o = pd_open.load() & 15;
    if (!o || j < 0 || j > 3) return 0;
    pd_slot.store(o * 8 + j);
    return 1;
}
static int pd_bench(const PdTeam& T, int j) {   // j-th bench member in team order (the active one left out)
    for (int k = 0; k < T.n; k++) if (k != T.act && !T.m[k].gone && j-- == 0) return k;
    return -1;
}
static void pd_slot_tick(int t, uint32_t f) {
    int j;
    if (pd_net_on()) { if (!pd_nslot[t]) return; j = pd_nslot[t] - 1; pd_nslot[t] = 0; }
    else { int v = pd_slot.load(); if (!v || v / 8 != t + 1) return; pd_slot.store(0); j = v & 7; }
    PdTeam& T = pd_t[t];
    int k = pd_bench(T, j);
    bool ok = k >= 0 && !T.m[k].dead && pd_can_switch(t, f);
    static int logs = 0;
    if (logs++ < 30) printf("pd: equipo %d panel elige la casilla %d (miembro %d)%s\n", t, j, k, ok ? "" : ", no disponible");
    if (!ok) return;
    T.tgt = k; pd_ask_sw(t);
    pd_szon[t] = j; pd_szon_n[t]++;
}
static void pd_pick_tick(int t) {
    int v;
    if (pd_net_on()) { v = pd_npk[t]; pd_npk[t] = 0; if (!v) return; }
    else { v = pd_pk.load(); if (!v || v / 4 != t + 1) return; pd_pk.store(0); }
    PdTeam& T = pd_t[t];
    if (pd_alive(T) < 3) return;
    int was = pd_target(T);
    if (v & 1) pd_tgt_next(T); else pd_tgt_prev(T);
    T.flip = v & 1 ? 1 : -1; T.flip_n++;
    static int logs = 0;
    if (logs++ < 30) printf("pd: equipo %d candidato %d -> %d (%s)\n", t, was, T.tgt, v & 1 ? "siguiente" : "anterior");
}
// net: the local requests of the input thread leave as command 7 (team, 1 switch, 2 next, 3 previous, 4..7 panel slot)
static void pd_net_out() {
    int v, t = -1, code = 0;
    if ((v = pd_req.exchange(0))) { t = v - 1; code = 1; }
    else if ((v = pd_pk.exchange(0))) { t = v / 4 - 1; code = v & 1 ? 2 : 3; }
    else if ((v = pd_slot.exchange(0))) { t = v / 8 - 1; code = 4 + (v & 3); }
    if (t < 0 || t > 1) return;
    uint8_t d[2] = {(uint8_t)t, (uint8_t)code};
    nc_send(7, d);
    static int logs = 0;
    if (logs++ < 40) printf("pd: red: pedido %d del equipo %d enviado\n", code, t);
}
// command 7 (request) and 8 (bench member: team, index, count, system id x3, colour, menu id x3), from nc_apply on every machine
static void pd_net_cmd(int k, int type, const uint8_t* d, uint32_t f) {
    int t = d[0] & 1;
    static int logs = 0;
    if (type == 7) {
        int code = d[1];
        if (code == 1) pd_nsw[t] = 1; else if (code == 2 || code == 3) pd_npk[t] = code == 2 ? 1 : 2; else if (code >= 4 && code <= 7) pd_nslot[t] = code - 3;
        if (logs++ < 60) printf("pd: red: pedido %d del equipo %d (jugador %d) aplicado en el cuadro %u\n", code, t, k + 1, f);
        return;
    }
    int i = d[1], n = d[2], sys = d[3] << 8 | d[4] << 4 | d[5], col = d[6], mi = d[7] << 8 | d[8] << 4 | d[9];
    if (i > 4 || n < 1 || n > 5) return;
    pd_sel_n[t] = n - 1;
    pd_sel_mi[t][i] = mi;
    if (i) { pd_sel_ch[t][i - 1] = (uint32_t)sys; pd_sel_co[t][i - 1] = (uint32_t)col; }
    else pd_sel_m0[t] = sys;
    if (logs++ < 60) printf("pd: red: equipo %d miembro %d de %d (sistema %d, color %d, menu %d) del jugador %d en el cuadro %u\n", t, i, n, sys, col, mi, k + 1, f);
}
static bool pd_net_alive(int t) { return pd_net_on() && pd_has_bench(t); }   // net results: a KO'd team with a living bench member has not fallen
// net: while a fighter or the stage loads (flags 0x800 / 0x1000 / 0x2000 of 0x08B4E680) the battle manager 0x0885B304 leaves the
// session sync every frame (0x0881158C at 0x0885B7E4, flag 0x200; back with 0x088115B0 once loaded) and the battle goes on
// without it; a PD switch or relief stays in the lockstep (its length is in ticks, the member comes from memory)
static bool pd_net_keep(uint32_t ra) {
    if (!pd_net_on()) return false;
    if (ra != 0x0885B7ECu) { static int n = 0; if (n++ < 10) printf("pd: red: el juego sale de la sincronia desde 0x%08X (cuadro de combate, vblank %u)\n", ra - 8, psp_l32(0x08A78E14u)); return false; }
    for (int t = 0; t < 2; t++) if (pd_init[t] && (pd_t[t].sw_st || pd_t[t].pend >= 0)) {
        if (!pd_kept) printf("pd: red: cambio del equipo %d dentro del lockstep (sin salir de la sincronia), vblank %u\n", t, psp_l32(0x08A78E14u));
        pd_kept = true;
        return true;
    }
    return false;
}
static void pd_kept_tick() {   // the game's own flag of a left sync goes once the load ended
    if (!pd_kept || (psp_l32(0x08B4E680u) & 0x3800u)) return;
    psp_s32(0x08B4E680u, psp_l32(0x08B4E680u) & ~0x200u);
    pd_kept = false;
    printf("pd: red: carga del cambio terminada dentro del lockstep, vblank %u\n", psp_l32(0x08A78E14u));
}
// CPU switch, BT3 1:1 (decomp btl_ai_act.c BtlAiSense_CheckBit58, btl_ai_cond.c BtlAiCond_TenPercent, btl_ai_seq.c
// BtlAiPick_SwitchMember): TTT keeps the same rule (040.dat list 7 rule 30: group 58, condition 55 = TenPercent 0x0886BE5C);
// lost health x 70 + missing ki x 30 against the AI type's level-scaled limit (profile bytes 0x2ED / 0x5F9 read by 0x088774AC),
// then 10 % with a 90-frame wait; the member is scored health% x 0.7 + ki% x 0.3, best first 60/40, 50/35/15, 40/30/30
static uint32_t pd_cpu_rng = 0x9E3779B9u;
static int pd_cpu_roll(int n) { pd_cpu_rng ^= pd_cpu_rng << 13; pd_cpu_rng ^= pd_cpu_rng >> 17; pd_cpu_rng ^= pd_cpu_rng << 5; return (int)(pd_cpu_rng % (uint32_t)n); }
static int pd_cpu_limit(uint32_t f) {
    uint32_t blk = psp_l32(0x08A7B878u), side = psp_l32(f + 0x2C);
    if (!guest_ptr(blk) || side > 3) return 1000;
    uint32_t w = blk + side * 0x5B0u + 0xD0u, pt = psp_l32(0x08A7BB78u), tb = guest_ptr(pt) ? psp_l32(pt) : 0;
    if (!guest_ptr(tb) || !psp_l32(w + 0x20)) return 1000;
    uint32_t prof = psp_l32(tb + 4u * psp_l32(w + 4) + 0xC8u);
    if (!guest_ptr(prof)) return 1000;
    int lv = std::max(0, (int)psp_l32(w + 0x10)), lo = psp_l8(prof + 0x2ED), hi = psp_l8(prof + 0x5F9);
    return lo + (int)((float)(hi - lo) / 29.0f * (float)lv + 0.01f);
}
static void pd_cpu_tick(int t, uint32_t f) {
    PdTeam& T = pd_t[t];
    if (pd_net_on() || !psp_l8(f + 0x1690) || T.sw_to >= 0 || T.pend >= 0 || pd_req.load() == t + 1) return;
    if (psp_l8(f + 0xDDB) || psp_l8(f + 0xF7D) || !pd_can_switch(t, f)) return;
    if (--pd_cpu_wait[t] > 0) return;
    pd_cpu_wait[t] = -1;
    int hp = (int)psp_l32(f + 0x1A34), mx = std::max(1, (int)psp_l32(f + 0x1A38)), ki = (int)psp_l32(f + 0x1A40), lim = pd_cpu_limit(f);
    int score = (int)((1.0f - (float)hp / (float)mx) * 70.0f) + (int)((1.0f - (float)ki / 100000.0f) * 30.0f);
    static int lim_log = 0;
    if (lim_log++ < 2) { char s0[96]; snprintf(s0, sizeof s0, "pd: equipo %d CPU, limite de cambio %d (puntos ahora %d)\n", t, lim, score); pd_log_cap(s0); }
    if (score < lim) return;
    int roll = pd_cpu_roll(100);
    pd_cpu_wait[t] = battle60() ? 180 : 90;
    if (roll >= 10) return;
    int sc[5], mb[5], n = 0;
    for (int i = 0; i < T.n; i++) {
        const PdMem& M = T.m[i];
        if (i == T.act || M.dead || M.gone || (int)M.g[0] <= 0) continue;
        int hpp = (int)((int64_t)M.g[0] * 100 / std::max(1, (int)M.g[1])), kip = (int)((int64_t)M.g[3] * 100 / std::max(1, (int)M.g[4]));
        sc[n] = (int)(hpp * 0.7f) + (int)(kip * 0.3f); mb[n] = i; n++;
    }
    if (!n) return;
    for (int i = 0; i < n - 1; i++) for (int j = n - 1; j > i; j--) if (sc[j] > sc[j - 1]) { std::swap(sc[j], sc[j - 1]); std::swap(mb[j], mb[j - 1]); }
    int r = pd_cpu_roll(100), sel = mb[0];
    if (n == 2) sel = r < 60 ? mb[0] : mb[1];
    else if (n == 3) sel = r < 50 ? mb[0] : r < 85 ? mb[1] : mb[2];
    else if (n == 4) sel = r < 40 ? mb[0] : r < 70 ? mb[1] : mb[2];
    T.tgt = sel;
    pd_req.store(t + 1);
    char s[160];
    snprintf(s, sizeof s, "pd: equipo %d CPU cambia al miembro %d (puntos %d de %d, %d candidatos)\n", t, sel, score, lim, n);
    pd_log_cap(s);
}
// action update 0x0894DA3C, after the game's: one call per fighter and tick
static void pd_tick(uint32_t f) {
    uint32_t pm = psp_l32(0x08A7D880u), ph = guest_ptr(pm) ? psp_l32(pm) : 0xFFFFFFFFu;   // battle phase manager: new battle, or intro again
    if (pm != pd_pm || (ph == 1 && pd_ph != 1 && pd_t[0].pend < 0 && pd_t[1].pend < 0)) pd_reset();
    pd_pm = pm; pd_ph = ph;
    if (!guest_ptr(f) || !psp_l32(f + 0xC) || psp_l32(f + 8) != 0) return;
    int t = (int)psp_l32(f + 4);
    if (t < 0 || t > 1) return;
    if (!pd_init[t]) {
        if (pd_choice != 1 || !pd_mode_ok() || pd_fighter(t) != f) return;
        pd_init[t] = true; pd_live = true;
        pd_start(t, f);
        return;
    }
    PdTeam& T = pd_t[t];
    if (T.n < 2) return;
    T.f = f;
    if (pd_net_on()) { pd_net_out(); pd_kept_tick(); }
    pd_trace(t, f);
    {   // after a fusion the game re-picks the target among the team slots and may take the empty partner one (or itself): back to the opponent
        uint32_t ft = psp_l32(0x08A7DBC8u), n = guest_ptr(ft) ? psp_l32(ft) : 0, me = psp_l32(f), tg = psp_l32(f + 0x10);
        if ((me ^ 1) < n && n <= 8) {   // PD is 1v1: the partner slot stays empty (the defusion action 0x101 turns it on again)
            uint32_t pf = psp_l32(ft + 4) + 0x1A90u * (me ^ 1);
            if (psp_l32(pf + 0xC)) {
                psp_s32(pf + 0xC, 0);
                char s2[80]; snprintf(s2, sizeof s2, "pd: equipo %d hueco del companero apagado de nuevo\n", t); pd_log_cap(s2);
            }
        }
        if (n > 1 && n <= 8 && (tg == me || tg >= n || !psp_l32(psp_l32(ft + 4) + 0x1A90u * tg + 0xC))) {
            for (uint32_t i = 0; i < n; i++) {
                uint32_t g = psp_l32(ft + 4) + 0x1A90u * i;
                if (i == me || !psp_l32(g + 0xC) || (int)psp_l32(g + 4) == t) continue;
                psp_s32(f + 0x10, i); psp_s32(f + 0x14, i);
                char s2[80]; snprintf(s2, sizeof s2, "pd: equipo %d objetivo %u corregido a %u\n", t, tg, i); pd_log_cap(s2);
                break;
            }
        }
    }
    int life = (int)psp_l32(f + 0x1A34);
    char s[200];
    if (T.pend >= 0) {
        uint32_t mb = psp_l32(f + 0x9D0) + 0xA8u * psp_l32(f + 8);
        if (life > 0 && psp_l32(mb + 0xC) == T.m[T.pend].ch && psp_l32(mb + 0x10) == T.m[T.pend].co) {
            T.act = T.pend; T.pend = -1;
            fz_resume(T, f);
            pd_target(T);
            snprintf(s, sizeof(s), "pd: equipo %d entra el miembro %d (%u/%u) vida %d/%d ki %d/%d accion 0x%X\n", t, T.act, psp_l32(mb + 0xC), psp_l32(mb + 0x10),
                     life, (int)psp_l32(f + 0x1A38), (int)psp_l32(f + 0x1A40), (int)psp_l32(f + 0x1A44), psp_l32(f + 0x984));
            pd_log_cap(s);
        }
    } else if (!T.m[T.act].dead && T.sw_to < 0) {
        if (life <= 0) {
            T.m[T.act].dead = true;
            if (T.fzk >= 0) { psp_s32(f + 0x1720, 0); T.fzk = T.fzm = T.fzmi = -1; T.fzt = -1; }   // a fused pair falls together
            int k = pd_target(T);
            if (k >= 0) {
                T.pend = k;
                pd_reserve(t, f, k);
                for (int i = 0; i < 0x344; i++) pd_fl[t][i] = psp_l8(f + 0xDC8 + i);
                snprintf(s, sizeof(s), "pd: equipo %d miembro %d derrotado, relevo %d (%u/%u)\n", t, T.act, k, T.m[k].ch, T.m[k].co);
            } else snprintf(s, sizeof(s), "pd: equipo %d sin miembros, fin del combate\n", t);
            pd_log_cap(s);
        } else for (int i = 0; i < 21; i++) T.m[T.act].g[i] = psp_l32(f + 0x1A34 + 4 * i);
    }
    uint32_t tm = battle60() ? 60u : 30u;
    if (psp_l32(0x08B48A28u) == 7 && T.pend < 0 && T.sw_to < 0) T.gauge = 100000;   // Training: the switch gauge is always full
    if (T.gauge < 100000 && T.pend < 0 && T.sw_to < 0) {
        int r = pd_rate(f, T.rate);
        if (r != T.rate) { T.rate = r; snprintf(s, sizeof(s), "pd: equipo %d barra de cambio en %.1f s\n", t, 100000.0f / (r * 30.0f)); pd_log_cap(s); }
        T.gauge += T.rate * 30 / (int)tm;
        if (T.gauge >= 100000) { T.gauge = 100000; snprintf(s, sizeof(s), "pd: equipo %d barra de cambio llena\n", t); pd_log_cap(s); }
    }
    if (T.fzk >= 0 && T.fzm >= 0 && T.fzm != T.act && T.sw_to != T.fzm && T.pend != T.fzm && T.fzt > 0 && (T.fzt -= 30.0f / tm) <= 0) fz_split(t, T);
    pd_cpu_tick(t, f);
    pd_pick_tick(t);
    pd_slot_tick(t, f);
    pd_switch_tick(t, f);
    if (++T.sec < (int)tm) return;
    T.sec = 0;
    for (int i = 0; i < T.n; i++) {
        PdMem& M = T.m[i];
        if (i == T.act || i == T.pend || M.dead || (int)M.g[0] <= 0) continue;
        int cap = ((int)M.g[0] + PD_BAR - 1) / PD_BAR * PD_BAR;
        if (cap > (int)M.g[1]) cap = (int)M.g[1];
        if ((int)M.g[0] < cap) M.g[0] = (uint32_t)std::min((int)M.g[0] + 100, cap);
        if ((int)M.g[3] < (int)M.g[4]) M.g[3] = (uint32_t)std::min((int)M.g[3] + 1000, (int)M.g[4]);
    }
}
// gate 0x088581F8: survival only in the game; also open while a KO'd PD team has a member left
static void pd_gate(Ctx& c, void (*orig)(Ctx&)) {
    orig(c);
    if (c.r[2] || !pd_live) return;
    bool any = false;
    for (int t = 0; t < 2; t++) {
        uint32_t f = pd_fighter(t);
        if (!f || (int)psp_l32(f + 0x1A34) > 0) continue;
        if (!pd_has_bench(t)) return;
        any = true;
    }
    if (any || pd_t[0].pend >= 0 || pd_t[1].pend >= 0) c.r[2] = 1;
}
// relay entrance trace (item 90, manual switch animation): fighter flags set or cleared at each event state, then its actions
static void pd_flags(int t, const char* why) {
    uint32_t f = pd_t[t].f;
    if (!guest_ptr(f) || pd_trace_logs >= 60) return;
    char s[400];
    int o = snprintf(s, sizeof(s), "pd: banderas equipo %d (%s):", t, why), n = 0;
    for (int i = 0; i < 0x344; i++) {
        uint8_t v = psp_l8(f + 0xDC8 + i);
        if (v != pd_fl[t][i] && o < (int)sizeof(s) - 16) { o += snprintf(s + o, sizeof(s) - o, " %c0x%X%s", v ? '+' : '-', i % 0x1A2, i >= 0x1A2 ? "b" : ""); n++; }
        pd_fl[t][i] = v;
    }
    if (n) { pd_trace_logs++; snprintf(s + std::min(o, (int)sizeof(s) - 2), 2, "\n"); printf("%s", s); }
}
static void pd_trace(int t, uint32_t f) {
    if (t != pd_trace_t || pd_trace_logs >= 60) return;
    uint32_t act = psp_l32(f + 0x984), mo = psp_l32(f + 0x9B0), hid = psp_l8(f + 0xDC8 + 0xB) | psp_l8(f + 0xF6A + 0xB);
    if (act != pd_trace_act || mo != pd_trace_mo || hid != pd_trace_hid) {
        pd_trace_logs++;
        printf("pd: entrada equipo %d tick %d vblank %u contador %d accion 0x%X movimiento 0x%X oculto %u y %.1f\n", t, pd_trace_n, psp_l32(0x08A78E14u), (int)psp_l32(f + 0x408), act, mo, hid, lf(entity_of(f) + 0x954));
        pd_trace_act = act; pd_trace_mo = mo; pd_trace_hid = hid;
    }
    if (++pd_trace_n > 600) pd_trace_t = -1;
}
// clash event states while a relay runs (0x0893A10C)
static void pd_state(uint32_t a0, uint32_t v0) {
    if (!pd_live || a0 == v0 || (pd_t[0].pend < 0 && pd_t[1].pend < 0 && a0 != 0xEu)) return;
    char s[96];
    snprintf(s, sizeof(s), "pd: evento 0x%X -> 0x%X\n", a0, v0);
    pd_log_cap(s);
    for (int t = 0; t < 2; t++) if (pd_t[t].pend >= 0) { pd_flags(t, s + 4); if (pd_trace_t != t) { pd_trace_t = t; pd_trace_n = 0; pd_trace_act = pd_trace_mo = 0xFFFFFFFFu; } }
}
// a PD battle from its setup (before the fighters exist): the test variable, a mode that allows it and one member per team
static bool pd_setup() {
    if (pd_choice != 1 || !pd_mode_ok()) return false;
    return psp_l32(0x08B48AE0u) == 1 && psp_l32(0x08B48AE0u + 0x1D0u) == 1;
}
// no senzu in PD battles (BT3 / SZ): the count read at battle start (0x08858C7C) is 0; the HUD hides them (hud_bt3.inc)
static bool pd_no_senzu() { return pd_live || pd_setup(); }
// fusions (step 6, BT3: the partner may be a living bench member). TTT asks for the partner on the field (member table entry 1 present
// and the partner fighter's gauge, EBOOT 189): around the check, the setup and the merge the bench member is lent to entry 1 and to the
// empty partner fighter slot, then both are restored. Metamoru defuses after 60 s (action 0x101): the partner goes back to the bench
struct FzKeep { uint32_t cnt, tb, pg; uint8_t ent[0xA8], g[0x54]; };
static int fz_find(PdTeam& T, uint32_t f, int i) {
    uint32_t ent = psp_l32(0x08B61178u + 4 * psp_l32(f + 0x2C)), p = guest_ptr(ent) ? psp_l32(ent + 0x91C) : 0;
    if (!guest_ptr(p) || i < 0 || i > 2) return -1;
    for (int j = 0; j < 4; j++) {
        uint32_t id = psp_l8(p + 0xC4 + 4 * i + j);
        if (id == 0xFF || !id) break;
        for (int k = 0; k < T.n; k++) if (k != T.act && !T.m[k].dead && T.m[k].ch == id) return k;
    }
    return -1;
}
static bool fz_lend(uint32_t f, const PdMem& M, FzKeep& K) {
    uint32_t tb = psp_l32(f + 0x9D0), ft = psp_l32(0x08A7DBC8u), fi = psp_l32(f) ^ 1;
    if (!guest_ptr(tb) || !guest_ptr(ft) || fi >= psp_l32(ft)) return false;
    uint32_t pf = psp_l32(ft + 4) + 0x1A90u * fi;
    if (psp_l32(pf + 0xC)) return false;   // a real partner on the field: the game's own fusion
    K.tb = tb; K.cnt = psp_l32(tb); K.pg = pf + 0x1A34;
    memcpy(K.ent, psp_p(tb + 0xA8), 0xA8); memcpy(K.g, psp_p(K.pg), 0x54);
    if (K.cnt < 2) psp_s32(tb, 2);
    psp_s32(tb + 0xA8 + 0xC, M.ch); psp_s32(tb + 0xA8 + 0x10, M.co); psp_s8(tb + 0xA8 + 0x14, 1);
    for (int i = 0; i < 21; i++) psp_s32(K.pg + 4 * i, M.g[i]);
    return true;
}
static void fz_back(const FzKeep& K) {
    psp_s32(K.tb, K.cnt);
    memcpy(psp_p(K.tb + 0xA8), K.ent, 0xA8); memcpy(psp_p(K.pg), K.g, 0x54);
}
static int fz_team(uint32_t f) {
    int t = guest_ptr(f) ? (int)psp_l32(f + 4) : -1;
    return pd_live && t >= 0 && t < 2 && pd_init[t] && pd_t[t].f == f && pd_t[t].n > 1 ? t : -1;
}
static bool fz_wrap(uint32_t dir, Ctx& c, void (*orig)(Ctx&)) {
    uint32_t f = c.r[4];
    int t = fz_team(f);
    if (t < 0) return false;
    PdTeam& T = pd_t[t];
    char s[160];
    if (dir == 0x08983E34u || dir == 0x08984278u) {   // check / setup of fusion a1
        int k = T.fzk >= 0 || T.pend >= 0 || T.sw_to >= 0 ? -1 : fz_find(T, f, (int)c.r[5]);
        FzKeep K;
        if (k < 0 || !fz_lend(f, T.m[k], K)) return false;
        if (dir == 0x08984278u) c.r[6] = 1;
        int i = (int)c.r[5];
        orig(c);
        fz_back(K);
        if (dir == 0x08984278u && c.r[2]) {
            uint32_t ent = psp_l32(0x08B61178u + 4 * psp_l32(f + 0x2C));
            T.fzc = k; T.fzcls = guest_ptr(ent) ? (int)psp_l8(psp_l32(ent + 0x91C) + 0xBB + i) : 1;
            snprintf(s, sizeof s, "pd: equipo %d fusion %d con el miembro %d de la banca (%u), clase %d\n", t, i, k, T.m[k].ch, T.fzcls);
            pd_log_cap(s);
        }
        return true;
    }
    if (dir != 0x0890FBD0u) return false;
    uint32_t act = psp_l32(f + 0x984);
    if ((act == 0xFFu || act == 0x100u) && T.fzc >= 0) {   // merge: the bench member's gauge into the fused fighter
        int k = T.fzc;
        FzKeep K;
        if (!fz_lend(f, T.m[k], K)) return false;
        uint32_t og[21];
        for (int i = 0; i < 21; i++) og[i] = psp_l32(f + 0x1A34 + 4 * i);
        orig(c);
        fz_back(K);
        T.fzc = -1;
        if (K.pg) psp_s8(K.pg - 0x1A34 + 0x1690, (uint8_t)T.fzcpu);
        T.m[k].dead = T.m[k].gone = true;
        uint32_t mb = psp_l32(f + 0x9D0) + 0xA8u * psp_l32(f + 8);
        if (T.fzcls != 2) {
            T.fzk = k; T.fzm = T.act; T.fzt = -1;
            T.fzoch = (int)T.m[T.act].ch; T.fzoco = (int)T.m[T.act].co;
            for (int i = 0; i < 21; i++) T.fzog[i] = og[i];
        }
        T.m[T.act].ch = psp_l32(mb + 0xC); T.m[T.act].co = psp_l32(mb + 0x10);   // the member is now the fusion (Potara for good)
        int fmi = psp_menu_of_chara((int)T.m[T.act].ch);
        if (T.fzcls != 2) T.fzmi = fmi;
        else if (fmi >= 0) pd_sel_mi[t][T.act] = fmi;
        pd_target(T);
        snprintf(s, sizeof s, "pd: equipo %d fusionado (%s) vida %d/%d, personaje %u numero %d\n", t, T.fzcls == 2 ? "pothala" : "metamoru", (int)psp_l32(f + 0x1A34), (int)psp_l32(f + 0x1A38), T.m[T.act].ch, fmi);
        pd_log_cap(s);
        return true;
    }
    if (act == 0x101u && T.fzk >= 0) {   // defusion: the partner back to the bench with the fused life ratio
        int k = T.fzk;
        uint32_t ft = psp_l32(0x08A7DBC8u), pf = psp_l32(ft + 4) + 0x1A90u * (psp_l32(f) ^ 1);
        uint8_t keep[0x54];
        memcpy(keep, psp_p(pf + 0x1A34), 0x54);
        orig(c);
        psp_s32(pf + 0xC, 0);
        memcpy(psp_p(pf + 0x1A34), keep, 0x54);
        int hp = (int)psp_l32(f + 0x1A34), mx = (int)psp_l32(f + 0x1A38);
        PdMem& M = T.m[k];
        M.g[0] = (uint32_t)std::max(1, (int)(mx > 0 ? (double)hp / mx * (int)M.g[1] + 0.5 : (int)M.g[1]));
        M.g[3] = psp_l32(f + 0x1A40);
        M.dead = M.gone = false;
        if (T.fzm >= 0) { T.m[T.fzm].ch = (uint32_t)T.fzoch; T.m[T.fzm].co = (uint32_t)T.fzoco; }
        T.fzk = T.fzm = T.fzmi = -1; T.fzt = -1;
        pd_target(T);
        snprintf(s, sizeof s, "pd: equipo %d desfusion, el miembro %d vuelve a la banca con vida %d/%d\n", t, k, (int)M.g[0], (int)M.g[1]);
        pd_log_cap(s);
        return true;
    }
    return false;
}
// a Metamoru pair back on the field: the game's own countdown goes on from the time left on the bench
static void fz_resume(PdTeam& T, uint32_t f) {
    if (T.fzk < 0 || T.act != T.fzm || T.fzt <= 0) return;
    psp_s32(f + 0x1720, std::max(30, (int)T.fzt));
    psp_s32(f + 0x1724, T.fzoch); psp_s32(f + 0x1728, T.fzoco); psp_s32(f + 0x172C, 1);
    char s[96]; snprintf(s, sizeof s, "pd: fusion vuelve al combate con %.1f s\n", T.fzt / 30.0f); pd_log_cap(s);
    T.fzt = -1;
}
// time up on the bench: the pair splits there with the fused life ratio (the HUD flashes)
static void fz_split(int t, PdTeam& T) {
    PdMem& M = T.m[T.fzm];
    PdMem& Q = T.m[T.fzk];
    double r = (int)M.g[1] > 0 ? std::max(0.0, std::min(1.0, (double)(int)M.g[0] / (int)M.g[1])) : 1.0;
    uint32_t ki = M.g[3];
    for (int i = 0; i < 21; i++) M.g[i] = T.fzog[i];
    M.ch = (uint32_t)T.fzoch; M.co = (uint32_t)T.fzoco;
    M.g[0] = (uint32_t)std::max(1, (int)(r * (int)M.g[1] + 0.5)); M.g[3] = std::min(ki, M.g[4]);
    Q.dead = Q.gone = false;
    Q.g[0] = (uint32_t)std::max(1, (int)(r * (int)Q.g[1] + 0.5)); Q.g[3] = std::min(ki, Q.g[4]);
    char s[128]; snprintf(s, sizeof s, "pd: equipo %d desfusion en la banca, miembros %d y %d con vida %d y %d\n", t, T.fzm, T.fzk, (int)M.g[0], (int)Q.g[0]); pd_log_cap(s);
    T.fzk = T.fzm = T.fzmi = -1; T.fzt = -1;
    T.fzfl_n++; T.fzfl_vb = psp_l32(0x08A78E14u);
    pd_target(T);
}
// HUD: flash of a defusion on the bench (1 -> 0 in 0.6 s) and the face shown for a member (a fused one shows the fusion)
static float pd_fz_flash(int t) {
    const PdTeam& T = pd_t[t];
    if (!T.fzfl_n) return 0;
    float e = (uint32_t)(psp_l32(0x08A78E14u) - T.fzfl_vb) / 60.0f;
    return e < 0.6f ? 1 - e / 0.6f : 0;
}
static int pd_mi(int t, int k) { return k >= 0 && k == pd_t[t].fzm && pd_t[t].fzmi >= 0 ? pd_t[t].fzmi : k >= 0 && k < 5 ? pd_sel_mi[t][k] : -1; }
static bool pd_wrap(uint32_t dir, Ctx& c, void (*orig)(Ctx&)) {
    if ((dir == 0x08983E34u || dir == 0x08984278u || dir == 0x0890FBD0u) && fz_wrap(dir, c, orig)) return true;
    if (dir == 0x08858C7Cu) {
        if (c.r[31] == 0x0890F5B4u && c.r[4] == 0) {   // fighter init 0x0890F470: every battle start or restart, also when the managers land on the same address
            if (pd_live) {
                static int logs = 0;
                if (logs++ < 20) printf("pd: combate nuevo (modo %u), se descarta el anterior: miembros %d/%d, activos %d/%d, relevos %d/%d, cambios %d/%d, fusion %d/%d, fase %u\n", psp_l32(0x08B48A28u), pd_t[0].n, pd_t[1].n,
                    pd_t[0].act, pd_t[1].act, pd_t[0].pend, pd_t[1].pend, pd_t[0].sw_to, pd_t[1].sw_to, pd_t[0].fzk, pd_t[1].fzk, pd_ph);
            }
            pd_reset();
        }
        orig(c);
        if (c.r[2] && pd_setup()) {
            char s[80]; snprintf(s, sizeof(s), "pd: equipo %u sin semillas (tenia %u)\n", c.r[4] & 1, c.r[2]); pd_log_cap(s);
            c.r[2] = 0;
        }
        return true;
    }
    if (dir == 0x08958724u) {   // KO'd fighter replaced: the game asks setup +0x768 != +0x76C (survival's members left), PD asks its bench
        uint32_t f = c.r[4];
        int t = guest_ptr(f) ? (int)psp_l32(f + 4) : -1;
        if (t < 0 || t > 1 || !pd_has_bench(t) || psp_l32(0x08B49188u) != psp_l32(0x08B4918Cu)) return false;
        uint32_t keep = psp_l32(0x08B4918Cu);
        psp_s32(0x08B4918Cu, keep + 1);
        orig(c);
        psp_s32(0x08B4918Cu, keep);
        return true;
    }
    if (dir == 0x088581F8u) { pd_gate(c, orig); return true; }
    if (dir == 0x089982C4u) {   // team defeated test: the game lets the gate save only team 1 (survival's rivals); PD asks the bench for both
        int t = (int)c.r[4];
        orig(c);
        if (c.r[2] && t >= 0 && t < 2 && pd_has_bench(t)) {
            c.r[2] = 0;
            static int logs = 0;
            if (logs++ < 4) printf("pd: equipo %d derrotado para el juego con banca viva: el combate sigue\n", t);
        } else if (c.r[2] && t >= 0 && t < 2 && pd_live && pd_init[t] && pd_t[t].n > 1) {
            static int logs = 0;
            if (logs++ < 6) {
                const PdTeam& T = pd_t[t];
                printf("pd: equipo %d derrotado (ra 0x%08X): %d miembros, activo %d, relevo %d, cambio %d, fusion %d |", t, c.r[31] - 8, T.n, T.act, T.pend, T.sw_to, T.fzk);
                for (int i = 0; i < T.n; i++) printf(" %d: %u vida %d%s%s", i, T.m[i].ch, (int)T.m[i].g[0], T.m[i].dead ? " caido" : "", T.m[i].gone ? " fuera" : "");
                printf("\n"); fflush(stdout);
            }
        }
        return true;
    }
    if (dir == 0x08A5DDE0u) {   // the game's abort(): the call chain once, then the thread stops (it would loop _exit for ever)
        printf("aborto del juego: ra 0x%08X, sp 0x%08X, pd %d, escena %u, llamadas:", c.r[31] - 8, c.r[29], pd_live ? 1 : 0, psp_l32(0x08B48A28u));
        int n = 0;
        for (uint32_t a = c.r[29]; n < 32 && a < c.r[29] + 0xC00u && guest_ptr(a); a += 4) {
            uint32_t w = psp_l32(a);
            if (w < 0x08804008u || w >= 0x08B40000u || (w & 3) || !guest_ptr(w - 8)) continue;
            uint32_t op = psp_l32(w - 8);
            if ((op >> 26) == 3 || ((op >> 26) == 0 && (op & 0x3F) == 9)) { printf(" 0x%08X", w - 8); n++; }
        }
        printf("\n"); fflush(stdout);
        for (;;) std::this_thread::sleep_for(std::chrono::seconds(1));
    }
    return false;
}
