#include <functional>
#include <condition_variable>
#include <deque>
#include <set>
#include <filesystem>
// item 81: optional select menus (BT3 style, modern). Step 1: TTT_SEL_PROBE=1 prints the free battle select as the game runs it
// (cursor dispatcher 0x08A0A0A0 of class 0x08A06368, vtable 0x08A73E78; W = [cursor+0x12C], data base W+0xB8, EBOOT_TTT 53, 84, 125)
static bool sm_probe_on() {
    static int on = -1;
    if (on < 0) { const char* e = getenv("TTT_SEL_PROBE"); on = e && *e == '1'; }
    return on != 0;
}
static bool sm_gp(uint32_t a) { return a >= 0x08800000u && a < 0x10000000u; }
// select screen layout by W vtable: 24_18 / 48_30, and the net select 56_38 (EBOOT_TTT 153); pages by role
enum { SP_TEAM, SP_GRID, SP_CHAR, SP_BOX, SP_FORM, SP_COLOR, SP_CUSTOM, SP_STAGE, SP_TIME, SP_MUSIC, SP_SENZU, SP_ROOM, SP_B0, SP_N };
struct SmLay { uint32_t cur, dat, pg[SP_N]; };
static const SmLay SM_L24 = {0x70, 0xB8, {0x80, 0x84, 0x88, 0x8C, 0x90, 0x94, 0x98, 0x9C, 0xA0, 0xA4, 0xA8, 0xAC, 0xB0}};
static const SmLay SM_L56 = {0x294, 0x6C, {0x2A4, 0x2A8, 0x2AC, 0x2B0, 0x2B4, 0x2B8, 0x2BC, 0x2C8, 0x2CC, 0x2D0, 0x2D4, 0x2C0, 0x2C4}};
static bool sm_net_w(uint32_t w) { return psp_l32(w + 0x40) == 0x08ABCCF8u; }
static const SmLay& sm_lay(uint32_t w) { return sm_net_w(w) ? SM_L56 : SM_L24; }
static uint32_t sm_cu(uint32_t w, int p) { return psp_l32(w + sm_lay(w).cur + 4 * (uint32_t)p); }
static uint32_t sm_page(uint32_t w, int k) { return psp_l32(w + sm_lay(w).pg[k]); }
static uint32_t sm_dat(uint32_t w) { return w + sm_lay(w).dat; }
static uint32_t sm_row(uint32_t w, int r) { return sm_dat(w) + 4 + 0x6C * (uint32_t)r; }

static void sm_probe(uint32_t o) {
    static uint32_t lw = 0;
    static int lines = 0;
    static std::string lc, lr, lp, lg;
    static uint32_t held[4];
    uint32_t w = psp_l32(o + 0x12C);
    if (!sm_gp(w) || lines > 900) return;
    uint32_t c0 = sm_cu(w, 0);
    if (o != c0) return;   // once per frame, from cursor 0
    uint32_t vb = psp_l32(0x08A78E14u), b = sm_dat(w), g = 0x08B63D88u;
    if (w != lw) {
        lw = w; lc.clear(); lr.clear(); lp.clear(); lg.clear(); memset(held, 0, sizeof held);
        uint32_t m = psp_l32(0x08A7EA50u);
        printf("sel81: W 0x%08X vt 0x%08X datos 0x%08X, modo W %d G %d, G+0x2E8 %d, modo global %d, escena %d, cursores 0x%08X 0x%08X 0x%08X 0x%08X\n",
               w, psp_l32(w + 0x40), psp_l32(o + 0x68), (int)psp_l32(b), (int)psp_l32(g + 0xC0), (int)psp_l32(g + 0x2E8), (int)psp_l32(0x08B48A28u),
               sm_gp(m) ? (int)psp_l32(m + 0x10) : -1, c0, sm_cu(w, 1), sm_cu(w, 2), sm_cu(w, 3));
        lines++;
    }
    char t[1024]; int n = 0;
    for (int p = 0; p < 4; p++) {
        uint32_t q = sm_cu(w, p);
        if (!sm_gp(q)) { n += snprintf(t + n, sizeof t - n, " | c%d -", p); continue; }
        uint32_t st = psp_l32(q + 0x78);
        int v = st < 12 ? (int)psp_l32(q + 0x8C + 4 * st) : -9, fl = st < 12 ? (int)psp_l32(q + 0xEC + 4 * st) : -9;
        n += snprintf(t + n, sizeof t - n, " | c%d st %d>%d pad %d/%d luch %d val %d fl %d v5 %d", p, (int)st, (int)psp_l32(q + 0x7C), (int)psp_l32(q + 0x80),
                      (int)psp_l32(q + 0x84), (int)psp_l32(q + 0x88), v, fl, (int)psp_l32(q + 0x8C + 4 * 5));
    }
    if (lc != t) { lc = t; lines++; printf("sel81: v%u cursores%s\n", vb, t); }
    n = 0;
    for (int r = 0; r < 4; r++) {
        uint32_t row = b + 4 + 0x6C * r, rec = b + 0x1B4 + 0x18 * r;
        int m = 0;
        for (int i = 0; i < 4; i++) if (psp_l32(row + 0x5C + 4 * i)) m |= 1 << i;
        n += snprintf(t + n, sizeof t - n, " | r%d eq %d act %d cpu %d niv %d pad %d m%X reg %d %d %d %d %d %d dan %d", r, (int)psp_l32(row + 0x40), (int)psp_l32(row + 0x44),
                      (int)psp_l32(row + 0x4C), (int)psp_l32(row + 0x50), (int)psp_l32(row + 0x58), m, (int)psp_l32(rec), (int)psp_l32(rec + 4), (int)psp_l32(rec + 8),
                      (int)psp_l32(rec + 0xC), (int)psp_l32(rec + 0x10), (int)psp_l32(rec + 0x14), cs_sel[r]);
    }
    if (lr != t) { lr = t; lines++; printf("sel81: v%u filas%s\n", vb, t); }
    n = 0;
    for (int k = 0; k < SP_N; k++) {
        uint32_t pg = sm_page(w, k);
        if (!sm_gp(pg)) continue;
        n += snprintf(t + n, sizeof t - n, " +%X %d/%d", sm_lay(w).pg[k], (int)psp_l32(pg + 0x48), (int)psp_l32(pg + 0x50));
    }
    if (lp != t) { lp = t; lines++; printf("sel81: v%u paginas%s\n", vb, t); }
    snprintf(t, sizeof t, " peticion %d, mapa %d musica %d tiempo %d senzu %d %d | global mapa %d musica %d tiempo %d senzu %d %d | modo %d", (int)psp_l32(w + 0x6C), (int)psp_l32(b + 0x214),
             (int)psp_l32(b + 0x218), (int)psp_l32(b + 0x21C), (int)psp_l32(b + 0x220), (int)psp_l32(b + 0x224), (int)psp_l32(g + 0x2D4), (int)psp_l32(g + 0x2D8), (int)psp_l32(g + 0x2DC),
             (int)psp_l32(g + 0x2E0), (int)psp_l32(g + 0x2E4), (int)psp_l32(g + 0xC0));
    if (lg != t) { lg = t; lines++; printf("sel81: v%u widget%s\n", vb, t); }
    for (int k = 0; k < 4; k++) {
        uint32_t pr = psp_l32(0x08B4E990u + 0x58u * k + 0x30);
        if (pr && pr != held[k]) {
            int who = -1;
            for (int p = 0; p < 4; p++) { uint32_t q = sm_cu(w, p); if (sm_gp(q) && psp_l32(q + 0x80) == (uint32_t)k) who = p; }
            lines++;
            printf("sel81: v%u entrada %d pulsa 0x%X, cursor %d\n", vb, k, pr, who);
        }
        held[k] = pr;
    }
}

// BT3 style logic (decomp CharSel, handoff 92.5) over the game's own records: the cursors of the select stay frozen in states 1..5 and
// the port writes the records (data base + 0x1B4 + 0x18*row) (+0 cell id, +4 menu number, +8 form, +0xC colour); the stage select opens through the page
// callback (W vtable +0xC8, state 5, value 4). Supported: free battle of one player (48_30) and local (24_18), one fighter per team
enum { SM_GRID, SM_FORM, SM_COLOR, SM_CUSTOM, SM_DONE };
struct SmSide { int row = -1, pad = 0, st = SM_GRID, pos = 0, form = 0, col = 0, dmg = 0, foc = 0, cus = 0, team = 0, cm = -1, rp = -1, rf = 0, drv = -1; bool human = false; };   // rp/rf: the fighter Random drew (BT3: drawn at the last confirm, never shown)
// up to 4 slots (rows); seq = more than 2: one slot picks at a time in ord (his design 93.5); vis = the slot each side of the screen shows
struct SmMenu { bool on = false, ret = false, seq = false; uint32_t w = 0, drv = 0; int last = -1, shown = 0, logs = 0, hide = 0, n = 0, act = -1, ord[4] = {0, 1, 2, 3}, vis[2] = {0, 1}; SmSide s[4]; };
static SmMenu sm;
static bool ts_host = false;   // the tournament's entrant select borrows side 0 (tournament.inc)
static int ts_tag = 1;
static float sm_lift = 0;   // its plates, boxes and render end higher: the guide's window is below
static void ts_tag_draw(float cx, float cy, uint32_t col);
// item 90 PD (BT3 TeamSel, decomp menu_e_b.c): each side edits member cur of its team; DONE = its strip, fin = team closed
struct SmPd { int n = 0, cur = 0; bool fin = false; float t = -1, to = -1, fon = -1, fok = -1; SmSide m[5], bk; };   // t / to: the strip came in / left
static SmPd sm_pt[2];
static bool sm_pdm = false, sm_pd_kept = false;
static bool sm_fin(int k) { const SmSide& d = sm.s[k]; return d.st == SM_DONE && (!sm_pdm || sm_pt[d.team & 1].fin); }
// item 81 step 10 part 3: net select 56_38 with the port lockstep. Each machine announces its style (command 2); rows of a port style
// keep their cursor frozen in states 1..4 on every machine and their choice arrives as command 3, applied everywhere at the same
// lockstep frame through the state 4 callback (ready byte + room), as a customize confirm; from the room on the game runs as is
struct SnCmd { int k, t; uint8_t d[8]; };
static uint32_t sn_xw = 0;   // the select the local player left
struct SnState { bool pdgo = false, aout = false, on = false, sent = false, room = false, cus = true, com = false, hide = false, drawn = false, map = false, msent = false, mdone = false, d1 = false, mph = false, ex = false, gone = false; uint32_t w = 0, f = 0, hv = 0; float ext = 0; std::chrono::steady_clock::time_point t0; int me = -1, mapv = 0, mtry = 0, lk = 0, exy = 1, csent = 0, sty[4] = {-1, -1, -1, -1}, logs = 0, ls[4][8] = {}; std::vector<SnCmd> q; };
static SnState sn;
static bool sn_wr = false;
static bool pl_net();
static void nc_send(int type, const uint8_t* d);
static void sn_map_send(int m, int song, int tsel, int sz0, int sz1);
static void sn_clock(float a, float cx = 456, float cy = 20);
static bool sn_hid(int tm);
static void sn_clock_bt3(float x0, float y0, float a);
static int sm_voice_k = -1;   // slot whose character voice plays (scene3d.inc: lip sync)
// BT3 movie timings (PZS3US1 file 0x1C1: side reels 23/24, plates 31/32, main 14), in 60 Hz frames since each event
enum { SB_NONE, SB_COL_IN, SB_COL_OUT, SB_SWAP, SB_SWAP_BACK, SB_CUS_OK, SB_CUS_IN, SB_CUS_OUT };
struct SmAnim { bool oforms = false; float in = -1, out = -1, row = -1, wipe = -1, on = -1, off = -1, ok = -1, box = -1; int rdir = 0, rold = 0, offi = -1, bev = 0; bool wforms = false, wait = false; };
static SmAnim sm_an[4];
static float sm_now = 0, sm_t0 = -1;
enum { MP_GRID, MP_BGM, MP_PANEL };
struct SmMap { bool on = false, leave = false; uint32_t cur = 0; int col = 0, row = 0, rows = 1, foc = MP_GRID, song = 0, song0 = 0, prow = 0, tsel = 4, sz[2] = {0, 0}, bg = -1, bgp = -1; float fade = 1, t0 = 0, lift = 0, xt = -1; bool vis = false, train = false, d3 = false; int lock = 3, xk = 0, go = -1, ncpu = 0, crow[4] = {}, cside[4] = {}, lv[4] = {}; bool vlog = false; std::vector<int> ids; std::vector<uint32_t> title; SmAnim an; };
static SmMap mp;
static float sm_xo = -1, sm_rt0 = -1;   // character plates leaving (map entry) / coming back (return from the map)
static bool sm_d3 = false;
enum { MP_X_BACK = 1, MP_X_VS = 2 };
static bool mp_replay = false;
static bool sm_hold = false;
static std::map<std::string, BhTex> sm_tx;   // text textures (sm_text)   // after a release for the battle: no new uploads until the next select
static void sm_release(const char* why);
static void sm_trim(uint32_t keep_kb, const char* why);
uint32_t psp_alloc_free();
uint32_t psp_alloc_try(uint32_t n);
static bool sc_ready();
static void sc_mark(int ph);
static int sc_frozen();
static bool sc_models();
static bool sc_bg_now();
static void sm_low_mem();
extern void (*psp_on_low)();
static uint32_t mp_seen = 0, sm_seen = 0;   // vblank of the last map phase / character phase draw
static bool mp_enabled() { const char* e = getenv("TTT_SEL_MAP"); return !(e && *e == '0'); }   // hidden switch: 0 = the game's own map page
static bool sm_busy() { return sm.on; }
// item 81 step 2 probe: which page draws each instance (0x089D1B94), in order, while the map select runs (cursor states 6..11)
static void sm_probe_inst(const Ctx& c) {
    static uint32_t fvb = 0;
    static int lines = 0, fst = -1;
    static std::string cur, last;
    static std::set<std::string> seen;
    static std::set<uint32_t> pseen;
    if (!sm_probe_on() || !sm_gp(sm.w) || lines > 160) return;
    uint32_t w = sm.w, c0 = sm_cu(w, 0), vb = psp_l32(0x08A78E14u);
    if (!sm_gp(c0)) return;
    int st = (int)psp_l32(c0 + 0x78);
    if (vb != fvb) {
        if (!cur.empty() && cur != last) { lines++; printf("sel81: dibujo v%u estado %d:%s\n", fvb, fst, cur.c_str()); last = cur; }
        cur.clear(); fvb = vb; fst = st;
    }
    if (st < 6 || st > 11) return;
    uint32_t inst = c.r[4];
    char b[48] = "?";
    for (int k = 0; k <= SP_N && b[0] == '?'; k++) {
        uint32_t pg = k == SP_N ? w : sm_page(w, k);
        if (!sm_gp(pg)) continue;
        if (k < SP_N && !pseen.count(pg) && lines < 160) {
            pseen.insert(pg);
            uint32_t vt = psp_l32(pg + 0x40);
            lines++;
            printf("sel81: pagina +0x%X objeto 0x%08X vtable 0x%08X dibujo 0x%08X anim %d\n", sm_lay(w).pg[k], pg, vt, sm_gp(vt) ? psp_l32(vt + 0x6C) : 0, (int)psp_l32(pg + 0x48));
        }
        for (uint32_t j = 0x44; j < 0x740; j += 4) {
            uint32_t v = psp_l32(pg + j);
            if (v == inst || (sm_gp(v) && !(v & 3) && psp_l32(v) == inst)) { if (k == SP_N) snprintf(b, sizeof b, "W.%X", j); else snprintf(b, sizeof b, "+%X.%X", sm_lay(w).pg[k], j); break; }
        }
    }
    if (b[0] == '?') snprintf(b, sizeof b, "?%08X", inst);
    cur += " "; cur += b;
    std::string key = std::string(b) + "@" + std::to_string(c.r[31]);
    if (!seen.count(key) && lines < 160) { seen.insert(key); lines++; printf("sel81: instancia %s llamada desde 0x%08X\n", b, c.r[31] - 8); }
}

static bool bm_style_on();
static void bm_pick(Ctx& c);
static bool bm_map(Ctx& c);
static int sm_style() { if (bm_style_on()) return 1; const char* e = getenv("TTT_SEL_STYLE"); int s = e && *e ? atoi(e) : 0; return s == 0 && pd_choice == 1 && pd_menu_on() && !lmp_cfg_on ? 1 : s; }   // PD: the Original style uses BT3
static bool sm_new() { int s = sm_style(); return s == 1 || s == 2; }   // 1 BT3, 2 modern (its map select first, then the characters)
struct MzRow { int kind, idx; };   // rules tab: 0 time, 1 senzu (team), 2 team header, 3 CPU level (index)
struct MzState { bool on = false, done = false, train = false; int tab = 1, cur[3] = {}, top[3] = {}, song = 0, tsel = 0, sz[2] = {}, ncpu = 0, crow[4] = {}, cteam[4] = {}, cnum[4] = {}, lv[4] = {}, lock = 0, pm = -1, tdir = 0, adir = 0; float t0 = 0, mt = -99, tt = -99, at = -99, nt = -99, xt = -1, ftop[3] = {}; std::vector<int> cells; std::vector<std::vector<int>> vars; std::vector<int> vsel; std::vector<MzRow> rules; };
static MzState mz;
static bool sm_gen_host() { return sm.on && !mz.on && !mp.vis && !sn.on; }   // characters of the BT3 / Sparking select, not in a net room
struct McState { int k = -1, lock = 0, kd = 0, top = 0; uint32_t gv = 0; float t0 = 0, kt = -99, mt = -99, ht = -1, ftop = 0, go = -1; bool rel = false, all = false, glow = false, d3 = false; };   // go: Start held, the battle loads   // Sparking character select: k = the active slot
static McState mc;
static int mz_map() { int k = mz.cur[1]; return k < (int)mz.cells.size() ? mz.vars[(size_t)k][(size_t)mz.vsel[(size_t)k]] : 0; }
static int mz_near(int d) { int n = (int)mz.cells.size(); if (n < 2) return -1; size_t k = (size_t)((mz.cur[1] + d + n) % n); return mz.vars[k][(size_t)mz.vsel[k]]; }
static int sc_shown();
static void mz_open(Ctx& c);
static const std::vector<std::array<std::string, 2>>& sm_songs();
int psp_songs_n();
std::string psp_song_name(int i, int l);
int psp_song_entry(int i);
int psp_song_code(int i);
int psp_song_index(uint32_t v);
static void mz_input(Ctx& c);
static uint32_t sm_rng = 0x9E3779B9u;
static int sm_rand(int n) { sm_rng ^= sm_rng << 13; sm_rng ^= sm_rng >> 17; sm_rng ^= sm_rng << 5; return n > 0 ? (int)(sm_rng % (uint32_t)n) : 0; }
static bool sm_scene(uint32_t n) { uint32_t m = psp_l32(0x08A7EA50u); return sm_gp(m) && psp_l32(m + 0x10) == n; }   // 6 Free Battle (one player, local), 7 Survival / Battle 100; net selects are scene 8
static bool sm_surv_vt(uint32_t vt) { return vt == 0x08AA7B40u || vt == 0x08AA7140u; }   // overlay 32_20: Survival, Battle 100 (EBOOT_TTT 156.4)
static bool sm_surv(uint32_t w) { return sm_gp(w) && sm_surv_vt(psp_l32(w + 0x40)); }
static bool sm_vt_ok(uint32_t w) { uint32_t vt = psp_l32(w + 0x40); return vt == 0x08A905F8u || (vt == 0x08A83C50u && (lmp_cfg_on || sm_scene(6) || bm_style_on())) || (sm_surv_vt(vt) && sm_scene(7)); }
static uint32_t sm_rec(int row) { return sm_dat(sm.w) + 0x1B4 + 0x18 * (uint32_t)row; }
static int sm_cells() { return (int)ro_get().cells.size(); }
static const RosterCell& sm_cell(int pos) { return ro_get().cells[pos]; }
static bool sm_random(int pos) { return sm_cell(pos).ids[0] == RO_RANDOM; }
static bool sm_open(int pos) {
    int m = sm_cell(pos).ids[0];
    uint32_t s = psp_l32(0x08A7F708u);
    if (m == RO_RANDOM || !sm_gp(s)) return true;
    if (int f = ro_force(m)) return f > 0;   // a new character: Unlocked in the mod creator (on or off)
    return (psp_l32(s + 0x184 + (m >> 5) * 4) >> (m & 31)) & 1;
}
static int sm_ncol(int menu) {
    static std::map<int, int> memo;
    auto it = memo.find(menu);
    if (it != memo.end()) return it->second;
    int s = s3d_sys_of_menu(menu), n = 1;
    uint32_t p = psp_l32(0x08A7F280u), b = sm_gp(p) ? psp_l32(p) : 0;
    if (s >= 0 && s < RO_SYS && sm_gp(b)) {
        uint32_t off = __builtin_bswap32(psp_l32(b + 0x94)) & ~3u;
        n = (int16_t)psp_l16(b + off + (uint32_t)s * 60 + 0xA);
    }
    int r = n >= 1 && n <= 10 ? n : 1;
    if (memo.size() < 4096) memo[menu] = r;
    if (sm.logs++ < 300) printf("sel81: menu %d (id %d) con %d colores%s\n", menu, s, r, r != n ? " (valor fuera de rango)" : "");
    return r;
}
static int sm_pos_of_cell(uint32_t cell) {
    Roster& r = ro_get();
    for (int i = 0; i < (int)r.cells.size(); i++) if (psp_l32(r.idtab + i * 4) == cell) return i;
    return 0;
}
static void sm_write_d(Ctx& c, const SmSide& d) {
    bool rd = sm_random(d.pos) && d.rp >= 0 && d.st == SM_DONE;   // Random drawn: the game gets the drawn fighter, colour 1
    int pos = rd ? d.rp : d.pos;
    const RosterCell& cl = sm_cell(pos);
    int f = rd ? (d.rf < cl.n ? d.rf : 0) : d.form < cl.n ? d.form : 0, m = cl.ids[f];
    uint32_t rec = sm_rec(d.row);
    psp_s32(rec, psp_l32(ro_get().idtab + pos * 4));
    psp_s32(rec + 4, (uint32_t)m);
    psp_s32(rec + 8, (uint32_t)(rd || d.st >= SM_FORM ? f : 0));
    if (rd) {
        uint32_t ent = 0;
        psp_s32(rec + 0xC, 0);
        cs_av_of(c, m, 0, &ent);
        cs_menu[d.row] = m; cs_sel[d.row] = 0; cs_ent[d.row] = ent;
    } else if (d.st >= SM_COLOR) {
        psp_s32(rec + 0xC, (uint32_t)d.col);
        uint32_t ent = 0;
        cs_av_of(c, m, d.col, &ent);
        cs_menu[d.row] = m; cs_sel[d.row] = d.dmg; cs_ent[d.row] = ent;
    }
    psp_s32(rec + 0x10, (uint32_t)(d.st >= SM_CUSTOM ? d.cus : 0));
}
static void sm_write(Ctx& c, int k) { if (ts_host || (sn.on && sm.w == sn.w && !sn_wr)) return; sm_write_d(c, sm.s[k]); }   // net: only commands write the records
// BT3 CharSel: the Random cell draws a cell that is a character, then one of its forms (decomp menu_c_e.c, the last confirm)
static int sm_rand(int n);
static bool sm_open(int pos);
static int sm_pd_eff(const SmSide& m) { return sm_random(m.pos) && m.rp >= 0 ? m.rp : m.pos; }
static bool sm_pd_dup(const SmSide& d, int pos) {   // BT3 rule for every style: one form of a character per team (TeamSel_IsCharaFree)
    if (!sm_pdm || sm_random(pos)) return false;
    const SmPd& P = sm_pt[d.team & 1];
    for (int i = 0; i < P.n; i++) if (i != P.cur && sm_pd_eff(P.m[i]) == pos) return true;
    return false;
}
static bool sm_rdraw(SmSide& d, int n) {
    int p = d.pos;
    for (int t = 0; t < 64 && (sm_random(p) || !sm_open(p) || sm_pd_dup(d, p)); t++) p = sm_rand(n);
    if (sm_random(p) || !sm_open(p) || sm_pd_dup(d, p)) return false;
    d.rp = p; d.rf = sm_rand(sm_cell(p).n);
    return true;
}
// going back into a side (from the map phase or from the next side): BT3 lands on its form plate, or on the grid, never on colour or customize
static int sm_back_st(SmSide& d) { d.rp = -1; d.foc = 0; return !sm_random(d.pos) && sm_cell(d.pos).n > 1 ? SM_FORM : SM_GRID; }
static void sm_log(int k, const char* what) {
    SmSide& d = sm.s[k];
    if (sm.logs++ < 300) printf("sel81: lado %d (fila %d, entrada %d%s) %s: estado %d, casilla %d, menu %d, forma %d, color %d, danado %d, personalizar %d\n", k, d.row, d.pad,
                               d.human ? "" : ", COM", what, d.st, d.pos, sm_cell(d.pos).ids[d.form < sm_cell(d.pos).n ? d.form : 0], d.form, d.col, d.dmg, d.cus);
}
static void sm_show(int k) { sm.shown = k; }
// pad 0 drives J1's side, then the COM sides in order; other humans drive their own side at the same time
static bool sm_turn(int k) {
    if (sm.s[k].pad != 0) return true;
    int first = -1, last = -1;
    for (int j = 0; j < sm.n; j++) if (sm.s[j].pad == 0) { if (first < 0 && !sm_fin(j)) first = j; last = j; }
    return k == (first >= 0 ? first : last);
}
static int sm_prev0(int k) {
    for (int j = k - 1; j >= 0; j--) if (sm.s[j].pad == 0) return j;
    return -1;
}
static bool sn_mine(int k) { return !(sn.on && sm.w == sn.w) || sm.s[k].drv == sn.me; }   // net: the local human and the COM rows he chooses for
static int sm_cur() { for (int i = 0; i < sm.n; i++) if (sn_mine(sm.ord[i]) && !sm_fin(sm.ord[i])) return sm.ord[i]; return -1; }
static bool sm_act(int k) { return sm.seq ? k == sm_cur() : sm_turn(k); }
static int sm_prev(int k) {
    if (!sm.seq) return sm_prev0(k);
    for (int i = 1; i < sm.n; i++) if (sm.ord[i] == k) return sm.ord[i - 1];
    return -1;
}
static uint32_t sm_go_o = 0, sm_go_vb = 0;   // Survival / Battle 100: the cursor that started the battle (-1 then = battle, not the mission list)
static void sm_pd_publish(Ctx& c);
static void sm_finish(Ctx& c) {
    if (sm_pdm) sm_pd_publish(c);
    if (sm_surv(sm.w)) { sm_go_o = sm.drv; sm_go_vb = psp_l32(0x08A78E14u); }
    uint32_t o = sm.drv, pg = psp_l32(o + 0x12C), vt = sm_gp(pg) ? psp_l32(pg + 0x40) : 0;
    sm.on = false;
    if (!vt) return;
    for (int p = 0; p < 4; p++) {
        uint32_t q = sm_cu(sm.w, p);
        if (!sm_gp(q) || q == o) continue;
        int st = (int)psp_l32(q + 0x78);
        if (st >= 1 && st <= 5) { psp_s32(q + 0x78, 0); psp_s32(q + 0x7C, 0); psp_s32(q + 0x80, 0xFFFFFFFFu); }
    }
    for (int i = 0; i < 6; i++) {   // character pages leave as the game's state 4 -> 5 does (0x089D161C)
        uint32_t q = sm_page(sm.w, SP_GRID + i);
        if (sm_gp(q) && (int)psp_l32(q + 0x48) != -1) mpm_call(c, 0x089D161Cu, q);
    }
    psp_s32(o + 0x78, 5); psp_s32(o + 0x7C, 5); psp_s32(o + 0x8C + 4 * 5, 4);
    printf(sm_surv(sm.w) ? "sel81: %d puestos listos: empieza la batalla\n" : "sel81: %d puestos listos: abre la seleccion de mapa\n", sm.n);
    mpm_call(c, psp_l32(vt + 0xCC), pg + (uint32_t)(int16_t)psp_l16(vt + 0xC8), 0, o);
}
static void sm_back_out(Ctx& c) {
    uint32_t o = sm.drv, pg = psp_l32(o + 0x12C), vt = sm_gp(pg) ? psp_l32(pg + 0x40) : 0;
    sm.on = false;
    psp_s32(o + 0xEC + 4 * 5, 0);   // 0x08A8D6CC: back from state 1 opens the game room when [cursor+0xEC+4*5] == 1 (the port skips it)
    printf("sel81: atras desde J1: vuelve a la pantalla de equipos\n");
    if (vt) mpm_call(c, psp_l32(vt + 0xCC), pg + (uint32_t)(int16_t)psp_l16(vt + 0xC8), 1, o);
}
static bool sm_forms(const SmSide& d) { const RosterCell& cl = sm_cell(d.pos); return d.st >= SM_FORM && cl.n > 1 && !sm_random(d.pos); }
static void sm_sel_voice(int k, int ost) {   // item 79: the character's voice when his colour opens, as the original
    const SmSide& d = sm.s[k];
    if ((d.st != SM_COLOR && d.st != SM_DONE) || ost >= SM_COLOR) return;   // also Start on the grid or the form (straight to done)
    bool rd = sm_random(d.pos) && d.rp >= 0;
    if (sm_random(d.pos) && !rd) return;
    const RosterCell& cl = sm_cell(rd ? d.rp : d.pos);
    int f = rd ? d.rf : d.form, sy = s3d_sys_of_menu(cl.ids[f < cl.n ? f : 0]);
    if (sy >= 0) { sv_req = sy; sm_voice_k = k; }
}
static void mc_input(Ctx& c);
static void mc_input_v(Ctx& c) {   // Sparking: its input skips sm_ev, the voice rule runs here
    int st[4];
    for (int k = 0; k < sm.n; k++) st[k] = sm.s[k].st;
    mc_input(c);
    for (int k = 0; k < sm.n; k++) sm_sel_voice(k, st[k]);
}
static void sm_ev(int k, const SmSide& o, bool up) {
    SmSide& d = sm.s[k];
    SmAnim& a = sm_an[k];
    float t = sm_now;
    auto box = [&](int e) { a.bev = e; a.box = t; };
    if (o.st == d.st) {
        if ((d.st == SM_GRID && o.pos != d.pos) || (d.st == SM_FORM && o.form != d.form)) {
            a.offi = d.st == SM_GRID ? o.pos % 7 : o.form; a.off = t; a.on = t; a.ok = -1;
            if (d.st == SM_GRID && o.pos / 7 != d.pos / 7) { a.row = t; a.rdir = up ? -1 : 1; a.rold = o.pos / 7 * 7; }
        }
        return;
    }
    sm_sel_voice(k, o.st);
    if (d.st == SM_DONE) a.oforms = o.st >= SM_FORM;   // the reel leaves as it was: Start on the grid never shows the forms
    if (d.st == SM_DONE && o.st != SM_CUSTOM) {   // Start: straight to done
        if (o.st < SM_COLOR) a.ok = t;
        else box(SB_COL_OUT);
        a.out = t; a.in = -1;
        return;
    }
    if (o.st == SM_DONE && d.st < SM_COLOR) { a.in = t; a.out = -1; a.on = t; a.ok = -1; a.row = a.off = -1; a.bev = SB_NONE; a.box = -1; return; }   // back into this side: its reel comes in again
    if (o.st == SM_GRID && d.st == SM_CUSTOM) { a.ok = t; box(SB_CUS_IN); return; }   // Random: straight to customize
    if (o.st == SM_CUSTOM && d.st == SM_GRID) { a.on = t; a.ok = -1; box(SB_CUS_OUT); return; }
    if ((o.st == SM_GRID && d.st == SM_FORM) || (o.st == SM_FORM && d.st == SM_GRID)) { a.wipe = t; a.wforms = o.st == SM_FORM; a.on = t; a.ok = -1; a.row = a.off = -1; }
    else if (d.st == SM_COLOR && o.st < SM_COLOR) { a.ok = t; box(SB_COL_IN); }
    else if (o.st == SM_COLOR && d.st < SM_COLOR) { a.on = t; a.ok = -1; box(SB_COL_OUT); }
    else if (o.st == SM_COLOR && d.st == SM_CUSTOM) box(SB_SWAP);
    else if (o.st == SM_CUSTOM && d.st == SM_COLOR) box(SB_SWAP_BACK);
    else if (o.st == SM_CUSTOM && d.st == SM_DONE) { box(SB_CUS_OK); a.out = t; a.in = -1; }
    else if (o.st == SM_DONE && d.st == SM_CUSTOM) { box(SB_CUS_IN); a.in = t; a.out = -1; }
}
static void sm_col_enter(const Ctx& c, SmSide& d) {   // the colour and costume chosen for this character stay, as the original
    const RosterCell& cl = sm_cell(d.pos);
    int m = cl.ids[d.form < cl.n ? d.form : 0], nc = sm_ncol(m);
    if (d.cm != m || d.col >= nc) { d.col = 0; d.dmg = 0; }
    uint32_t ent = 0;
    int av = net_online_ranked() ? 0 : cs_av_of(c, m, d.col, &ent) & 6;
    if (d.dmg && !(av & (1 << d.dmg))) d.dmg = 0;
    d.cm = m; d.foc = 0;
}
static bool sm_kept(const SmSide& d, int m) { return d.st >= SM_COLOR || d.cm == m; }   // the view shows the kept colour while the cursor stays on that character
static void sm_input0(Ctx& c, int k) {
    SmSide& d = sm.s[k];
    uint32_t pad = 0x08B4E990u + 0x58u * (uint32_t)d.pad, rep = psp_l32(pad + 0x34), edge = psp_l32(pad + 0x30);
    bool ok = edge & psp_l32(0x08A793D4u), bk = edge & psp_l32(0x08A793D0u);
    int L = rep & 1, R = rep & 2, D = rep & 4, U = rep & 8, n = sm_cells();
    bool sk = (edge & 0x1000) && d.st <= SM_COLOR;   // Start: the select handlers (grid 0x08A090E0, form, colour) take the fighter as he is (0x08A069F0) and jump to done
    const RosterCell* cl = &sm_cell(d.pos);
    if (!(ok || bk || L || R || D || U || sk)) return;
    sm_show(k);
    if (sk) {
        if (sm_random(d.pos) && !sm_rdraw(d, n)) return;
        if (d.st == SM_GRID) d.form = 0;
        if (d.st != SM_COLOR) { d.col = 0; d.dmg = 0; }
        d.foc = 0; d.cus = 0;
        if (d.st == SM_COLOR) mpm_sfx(c, 1, 6); else mpm_sfx(c, 2, 7);
        d.st = SM_DONE;
        sm_write(c, k); sm_log(k, "start: listo directo");
        return;
    }
    switch (d.st) {
    case SM_GRID:
        if (L || R || U || D) {
            int rows = (n + 6) / 7, col = d.pos % 7, row = d.pos / 7, p = d.pos;
            auto ok_at = [&](int r, int cc) { int q = r * 7 + cc; return q < n && sm_open(q); };
            if (L || R) {
                for (int t = 0; t < 7; t++) { col = (col + (L ? 6 : 1)) % 7; if (ok_at(row, col)) { p = row * 7 + col; break; } }
            } else {
                for (int t = 0; t < rows; t++) {
                    row = (row + (U ? rows - 1 : 1)) % rows;
                    int cc = col, u = 0;
                    while (u < 7 && !ok_at(row, cc)) { cc = (cc + 1) % 7; u++; }
                    if (u < 7) { p = row * 7 + cc; break; }
                }
            }
            if (p != d.pos) { d.pos = p; d.form = 0; mpm_sfx(c, 2, 5); mpm_sfx(c, 2, 6); sm_write(c, k); sm_log(k, "mueve"); }
        } else if (ok) {
            if (sm_random(d.pos) && sn.on && !sn.cus) { d.cus = 0; d.col = 0; d.dmg = 0; if (!sm_rdraw(d, n)) break; d.st = SM_DONE; }   // net room without customize: drawn at once
            else if (sm_random(d.pos)) { d.st = SM_CUSTOM; d.cus = 0; d.col = 0; d.dmg = 0; d.rp = -1; }   // BT3: Random skips form and colour, straight to the customize plate
            else d.st = cl->n > 1 ? SM_FORM : SM_COLOR;
            if (d.st == SM_COLOR) sm_col_enter(c, d);
            mpm_sfx(c, 1, 6); sm_write(c, k); sm_log(k, "confirma");
        } else if (bk && sn.on) { int j = sm_prev(k); mpm_sfx(c, 1, 0); if (j >= 0 && sn_mine(j)) { sm.s[j].st = sm_back_st(sm.s[j]); sm_show(j); sm_log(j, "vuelve"); } else { sn.ex = true; sn.exy = 1; sn.ext = sm_now; } }   // net: back to my previous slot, else the exit question
        else if (bk) {
            int j = sm_prev(k);
            if (j >= 0 && (sm.seq || d.pad == 0)) { mpm_sfx(c, 1, 0); sm.s[j].st = sm_back_st(sm.s[j]); sm_show(j); sm_write(c, j); sm_log(j, "vuelve"); }
            else if (j < 0 && (sm.seq || k == 0 || d.pad == 0)) { mpm_sfx(c, 1, 0); if (sm_style() == 2 && !sm_surv(sm.w)) { mz.on = true; mz.lock = 3; mz.t0 = sm_now; } else sm_back_out(c); }   // modern: back to its map select
        }
        break;
    case SM_FORM:
        if (L || R) { d.form = (d.form + (L ? cl->n - 1 : 1)) % cl->n; mpm_sfx(c, 1, 3); sm_write(c, k); sm_log(k, "forma"); }
        else if (ok) { d.st = SM_COLOR; sm_col_enter(c, d); mpm_sfx(c, 1, 6); sm_write(c, k); sm_log(k, "confirma"); }
        else if (bk) { d.st = SM_GRID; d.form = 0; mpm_sfx(c, 1, 0); sm_write(c, k); sm_log(k, "atras"); }
        break;
    case SM_COLOR: {
        int m = cl->ids[d.form < cl->n ? d.form : 0], nc = sm_ncol(m);
        uint32_t ent = 0;
        int av = net_online_ranked() ? 0 : cs_av_of(c, m, d.col, &ent) & 6;
        if ((U || D) && av) { int f = D ? 1 : 0; if (f != d.foc) { d.foc = f; mpm_sfx(c, 1, 3); sm_log(k, f ? "fila danado" : "fila color"); } }
        else if ((L || R) && d.foc && av) {
            int o[3], q = 0, i = 0;
            for (int l = 0; l < 3; l++) if (!l || (av & (1 << l))) { if (l == d.dmg) i = q; o[q++] = l; }
            d.dmg = o[(i + (L ? q - 1 : 1)) % q];
            mpm_sfx(c, 1, 3); sm_write(c, k); sm_log(k, "danado");
        } else if (L || R) {
            if (nc > 1) {
                d.col = (d.col + (L ? nc - 1 : 1)) % nc;
                int a2 = net_online_ranked() ? 0 : cs_av_of(c, m, d.col, &ent) & 6;
                if (d.dmg && !(a2 & (1 << d.dmg))) d.dmg = 0;
                if (!a2) d.foc = 0;
                mpm_sfx(c, 1, 3); sm_write(c, k); sm_log(k, "color");
            }
        } else if (ok) { d.st = sn.on && !sn.cus ? SM_DONE : SM_CUSTOM; d.cus = 0; mpm_sfx(c, 1, 6); sm_write(c, k); sm_log(k, "color listo"); }   // net room without customize: done
        else if (bk) { d.st = cl->n > 1 && !sm_random(d.pos) ? SM_FORM : SM_GRID; d.foc = 0; mpm_sfx(c, 1, 0); sm_write(c, k); sm_log(k, "atras"); }
        break;
    }
    case SM_CUSTOM:
        if (U || D) { d.cus = (d.cus + (U ? 3 : 1)) % 4; mpm_sfx(c, 1, 3); sm_write(c, k); sm_log(k, "personalizar"); }
        else if (ok) {
            if (sm_random(d.pos) && !sm_rdraw(d, sm_cells())) break;
            d.st = SM_DONE; mpm_sfx(c, 1, 6); sm_write(c, k); sm_log(k, sm_random(d.pos) ? "listo, aleatorio sorteado" : "listo");
        }
        else if (bk) { d.st = sm_random(d.pos) ? SM_GRID : SM_COLOR; d.rp = -1; mpm_sfx(c, 1, 0); sm_write(c, k); sm_log(k, "atras"); }
        break;
    case SM_DONE:
        if (bk) { d.st = SM_CUSTOM; d.rp = -1; mpm_sfx(c, 1, 0); sm_write(c, k); sm_log(k, "atras"); }
        break;
    }
}
// ---- item 90 PD: the team strip (BT3 TeamSel ST_TEAM / Sparking slots)
static void sm_pd_put(SmSide& d, const SmSide& s) { d.pos = s.pos; d.form = s.form; d.col = s.col; d.dmg = s.dmg; d.cus = s.cus; d.rp = s.rp; d.rf = s.rf; d.cm = s.cm; }
static int sm_pd_pick(const SmPd& P) { return P.cur >= P.n ? (P.cur > 4 ? 0 : P.n - 1) : P.cur; }   // the member a side shows: under the cursor, FIN = the first
static void sm_pd_show(Ctx& c, int k) {
    SmSide& d = sm.s[k];
    const SmPd& P = sm_pt[d.team & 1];
    if (!P.n) return;
    sm_pd_put(d, P.m[sm_pd_pick(P)]);
    sm_write(c, k);
}
static void sm_pd_log(int k, const char* what) {
    const SmPd& P = sm_pt[sm.s[k].team & 1];
    if (sm.logs++ < 300) printf("sel81: pd: equipo %d %s: %d miembros, cursor %d%s\n", sm.s[k].team, what, P.n, P.cur, P.fin ? ", cerrado" : "");
}
static void sm_pd_edit(Ctx& c, int k) {   // confirm on a slot: the reel of that member (a new one starts on the first cell)
    SmSide& d = sm.s[k];
    SmPd& P = sm_pt[d.team & 1];
    if (P.cur < P.n) { P.bk = P.m[P.cur]; sm_pd_put(d, P.bk); }
    else { sm_pd_put(d, SmSide()); P.bk = d; }
    d.st = SM_GRID; d.foc = 0; P.fin = false; P.to = sm_now;
    sm_write(c, k); sm_pd_log(k, "elige miembro");
}
static void sm_pd_remove(Ctx& c, int k) {   // Back on the strip: one member less (TeamSel ST_TEAM)
    SmSide& d = sm.s[k];
    SmPd& P = sm_pt[d.team & 1];
    auto rm = [&](int i) { for (int j = i; j < P.n - 1; j++) P.m[j] = P.m[j + 1]; P.m[P.n - 1] = SmSide(); };
    if (P.n == 1) { P.bk = P.m[0]; sm_pd_put(d, P.m[0]); P.n = 0; P.cur = 0; d.st = SM_GRID; d.foc = 0; P.fin = false; P.to = sm_now; sm_write(c, k); sm_pd_log(k, "quita el ultimo"); return; }
    if (P.cur > 4) rm(P.n - 1);
    else if (P.cur == P.n) { rm(P.cur - 1); P.cur--; }
    else rm(P.cur);
    P.n--;
    sm_pd_show(c, k); sm_pd_log(k, "quita");
}
static void sm_pd_commit(Ctx& c, int k) {   // the member's last confirm: back to the strip, a new member moves the cursor on (TeamSel ST_COLOR)
    SmSide& d = sm.s[k];
    SmPd& P = sm_pt[d.team & 1];
    if (P.cur > 4) return;
    P.m[P.cur] = d;
    if (P.cur == P.n) { P.n++; P.cur = P.n; }
    if (P.cur > 4) P.fon = sm_now;
    if (sm_style() == 2) { P.fin = true; if (P.cur > 4) P.cur = 4; }
    P.t = sm_now;
    sm_pd_show(c, k); sm_pd_log(k, "miembro listo");
}
static bool sm_pd_input(Ctx& c, int k) {   // BT3: the strip and Back on the reel; true = handled
    SmSide& d = sm.s[k];
    SmPd& P = sm_pt[d.team & 1];
    uint32_t pad = 0x08B4E990u + 0x58u * (uint32_t)d.pad, rep = psp_l32(pad + 0x34), edge = psp_l32(pad + 0x30);
    bool ok = edge & psp_l32(0x08A793D4u), bk = edge & psp_l32(0x08A793D0u), L = rep & 1, R = rep & 2;
    if (d.st == SM_GRID) {
        if ((ok || (edge & 0x1000)) && sm_pd_dup(d, d.pos)) { mpm_sfx(c, 1, 0); return true; }
        if (!bk) return false;
        if (P.n > 0) { sm_show(k); d.st = SM_DONE; P.t = sm_now; sm_pd_show(c, k); mpm_sfx(c, 1, 0); sm_pd_log(k, "vuelve a la fila"); return true; }
        if (d.team == 1) for (int j = 0; j < sm.n; j++) if (sm.s[j].team == 0 && sm.s[j].pad == d.pad && sm_pt[0].n) { sm_pt[0].fin = false; sm_pt[0].t = sm_now; sm_show(j); mpm_sfx(c, 1, 0); sm_pd_log(j, "vuelve al equipo"); return true; }
        return false;
    }
    if (d.st != SM_DONE || P.fin) return false;
    if (!(L || R || ok || bk)) return true;
    sm_show(k);
    if (L || R) {
        int lim = P.n < 5 ? P.n : 4;
        if (L) P.cur = P.cur > 4 ? lim : P.cur == 0 ? 5 : P.cur - 1;
        else P.cur = P.cur > 4 ? 0 : P.cur + 1 > lim ? 5 : P.cur + 1;
        if (P.cur > 4) P.fon = sm_now;
        sm_pd_show(c, k); mpm_sfx(c, 1, 3);
    } else if (ok) {
        if (P.cur < 5) { sm_pd_edit(c, k); mpm_sfx(c, 1, 6); }
        else if (P.n) { P.fin = true; P.to = sm_now; P.fok = sm_now; sm_pd_show(c, k); mpm_sfx(c, 1, 6); sm_pd_log(k, "fin"); }
    } else if (bk && P.n) { sm_pd_remove(c, k); mpm_sfx(c, 1, 0); }
    return true;
}
static bool sm_pd_mc(Ctx& c, int k, bool ok, bool bk, bool L, bool R, bool st) {   // Sparking: the 5 slots always shown, the cursor never past the first free one
    SmSide& d = sm.s[k];
    SmPd& P = sm_pt[d.team & 1];
    if (d.st == SM_GRID && (ok || st) && sm_pd_dup(d, d.pos)) { mpm_sfx(c, 1, 0); return true; }
    int lim = std::min(P.n, 4);
    if (d.st == SM_GRID && bk && P.n > 0) { d.st = SM_DONE; P.fin = true; P.cur = std::min(P.cur, lim); sm_pd_show(c, k); mpm_sfx(c, 1, 0); sm_pd_log(k, "vuelve a la fila"); return true; }
    if (d.st != SM_DONE) return false;
    if (L || R) { int q = std::max(0, std::min(lim, P.cur + (L ? -1 : 1))); if (q != P.cur) { P.cur = q; sm_pd_show(c, k); mpm_sfx(c, 1, 3); } }
    else if (ok) { sm_pd_edit(c, k); mc.mt = sm_now; mpm_sfx(c, 1, 6); }
    else if (bk && P.n) { sm_pd_remove(c, k); P.fin = P.n > 0; P.cur = std::min(P.cur, std::min(P.n, 4)); mpm_sfx(c, 1, 0); }
    return true;
}
static bool sm_pd_on(uint32_t w, const int* cnt) { return pd_choice == 1 && pd_menu_on() && cnt[0] == 1 && cnt[1] == 1 && !sm_surv(w) && (!(sn.on && sn.w == w) || pd_nroom) && !lmp_cfg_on; }
static void sm_pd_begin(bool ret) {   // Back from the map or a new select after a PD battle keeps both teams (BT3 reopens the last strip); Sparking starts with one member
    if (!sm_pdm) { sm_pd_kept = false; return; }
    bool sz = sm_style() == 2, keep = !(sn.on && sn.w == sm.w) && (ret || (sm_pd_kept && sm_pt[0].n && sm_pt[1].n));
    for (int k = 0; k < sm.n; k++) {
        SmSide& d = sm.s[k];
        SmPd& P = sm_pt[d.team & 1];
        if (!keep) {
            P = SmPd();
            if (!sz) continue;
            P.m[0] = d; P.n = 1; P.cur = 0;
        }
        if (!P.n) continue;
        d.st = SM_DONE;
        if (sz) { P.fin = true; P.cur = std::min(P.cur, std::min(P.n, 4)); }
        else { P.fin = ret && d.team == 0; P.cur = 5; P.fon = sm_now; }
        sm_pd_put(d, P.m[sm_pd_pick(P)]);
    }
    printf("sel81: pd: seleccion de equipos (%s), equipos de %d y %d%s\n", sz ? "Sparking" : "BT3", sm_pt[0].n, sm_pt[1].n, keep ? ", conservados" : "");
}
static void sm_pd_publish(Ctx& c) {   // the bench for pd_battle.inc; the game's rows get member 0
    char b[320];
    int o = snprintf(b, sizeof b, "sel81: pd: equipos listos (sistema/color):");
    for (int k = 0; k < sm.n; k++) {
        SmSide& d = sm.s[k];
        int t = d.team & 1;
        SmPd& P = sm_pt[t];
        if (!P.n) continue;
        pd_sel_n[t] = P.n - 1;
        for (int i = 0; i < 5; i++) pd_sel_mi[t][i] = -1;
        for (int i = 0; i < P.n; i++) {
            const SmSide& m = P.m[i];
            bool rd = sm_random(m.pos) && m.rp >= 0;
            const RosterCell& cl = sm_cell(rd ? m.rp : m.pos);
            int f = rd ? m.rf : m.form;
            int sys = s3d_sys_of_menu(cl.ids[f < cl.n ? f : 0]), col = rd ? 0 : m.col;
            pd_sel_mi[t][i] = cl.ids[f < cl.n ? f : 0];
            pd_sel_dmg[t][i] = rd ? 0 : m.dmg;
            if (i) { pd_sel_ch[t][i - 1] = (uint32_t)(sys < 0 ? 0 : sys); pd_sel_co[t][i - 1] = (uint32_t)col; }
            else pd_sel_m0[t] = sys;
            if (o < (int)sizeof b - 24) o += snprintf(b + o, sizeof b - o, "%s%d/%d", i ? ", " : t ? " ; " : " ", sys, col);
        }
        sm_pd_put(d, P.m[0]); d.st = SM_DONE; sm_write(c, k);
    }
    sm_pd_kept = true;
    printf("%s\n", b);
}
static void sm_input(Ctx& c, int k) {
    SmSide o[4] = {sm.s[0], sm.s[1], sm.s[2], sm.s[3]};
    bool up = psp_l32(0x08B4E990u + 0x58u * (uint32_t)sm.s[k].pad + 0x34) & 8;
    if (!(sm_pdm && sm_pd_input(c, k))) {
        sm_input0(c, k);
        if (sm_pdm && o[k].st != SM_DONE && sm.s[k].st == SM_DONE) sm_pd_commit(c, k);
    }
    for (int j = 0; j < sm.n; j++) sm_ev(j, o[j], up);
}
static bool sm_rows(uint32_t w, int rows[2][2], int* cnt) {   // active rows per team; 1 or 2 each (1 vs 1 .. 2 vs 2)
    cnt[0] = cnt[1] = 0;
    if (sm_surv(w)) {   // J1 and his COM partner (team A; BT3 draws the partner in the bottom half); Battle 100's team B = the mission's opponents, never chosen
        for (int r = 0; r < 2; r++) if (psp_l32(sm_row(w, r) + 0x44) && !psp_l32(sm_row(w, r) + 0x40)) { int t = sm_style() == 1 && cnt[0] ? 1 : 0; rows[t][cnt[t]++] = r; }
        return cnt[0] >= 1 && cnt[0] + cnt[1] <= 2;
    }
    for (int r = 0; r < 4; r++) {
        uint32_t row = sm_row(w, r);
        if (!psp_l32(row + 0x44)) continue;
        int t = psp_l32(row + 0x40) ? 1 : 0;
        if (cnt[t] < 2) rows[t][cnt[t]] = r;
        cnt[t]++;
    }
    if (sn.on && sn.w == w) return cnt[0] <= 2 && cnt[1] <= 2 && cnt[0] + cnt[1] >= 1;
    return cnt[0] >= 1 && cnt[0] <= 2 && cnt[1] >= 1 && cnt[1] <= 2;
}
// the game's select pages stay alive but draw nothing while the port's menu owns the screen (also their in/out animations): each page
// gets a copy of its vtable whose draw entry (+0x68, grid page vtable 0x08A733D8 -> 0x089F9F34) is the empty 0x089F8FA0
static std::map<uint32_t, uint32_t> sm_vtc, sm_vto;
static bool sm_masked = false;
static uint32_t sm_vt_of(uint32_t vt) { auto it = sm_vto.find(vt); return it == sm_vto.end() ? vt : it->second; }
static void sm_mask(uint32_t w, bool on) {
    static const int PG[] = {SP_CHAR, SP_BOX, SP_FORM, SP_COLOR, SP_CUSTOM, SP_ROOM, SP_TIME, SP_MUSIC, SP_SENZU};
    if (!on && !sm_masked) return;
    sm_masked = on;
    auto one = [&](uint32_t q, uint32_t off) {
        if (!sm_gp(q)) return;
        uint32_t vt = psp_l32(q + 0x40);
        if (!sm_gp(vt)) return;
        if (on && !sm_vto.count(vt)) {
            uint32_t& cp = sm_vtc[vt];
            if (!cp) {
                cp = psp_alloc(0x100);
                memcpy(psp_p(cp), psp_p(vt), 0x100);
                psp_s32(cp + 0x68, 0); psp_s32(cp + 0x6C, 0x089F8FA0u);
                sm_vto[cp] = vt;
                printf("sel81: pagina +0x%X (vtable 0x%08X, dibujo 0x%08X) sin dibujo mientras manda el menu del port\n", off, vt, psp_l32(vt + 0x6C));
            }
            psp_s32(q + 0x40, cp);
        } else if (!on && sm_vto.count(vt)) psp_s32(q + 0x40, sm_vto[vt]);
    };
    for (int k : PG) {
        if ((k == SP_TIME || k == SP_MUSIC || k == SP_SENZU) && ((!mp_enabled() && !sn.on) || sm_surv(w))) continue;   // net: the stage is confirmed by command, its pages stay unseen
        one(sm_page(w, k), sm_lay(w).pg[k]);
    }
    if (sm_net_w(w)) { one(psp_l32(w + 0x2D8), 0x2D8); one(psp_l32(w + 0x2E0), 0x2E0); }   // 56_38: title header (0x089FFDDC) and its clock (0x08A2D7B4)
}
static bool sm_begin(uint32_t w, uint32_t o) {
    int rows[2][2], cnt[2];
    if (!sm_rows(w, rows, cnt)) {
        static uint32_t lw = 0;
        if (lw != w) { lw = w; printf("sel81: estilo BT3 sin soporte para %d contra %d: seleccion original\n", cnt[0], cnt[1]); }
        return false;
    }
    sm.on = true; sm.w = w; sm.drv = o; sm.shown = 0; mp.vis = false;
    int n = 0, sl[2][2];
    for (int t = 0; t < 2; t++) for (int i = 0; i < cnt[t]; i++) {
        SmSide& d = sm.s[n];
        bool net = sn.on && sn.w == w;
        int r = rows[t][i], pl = net ? (psp_l32(sm_row(w, r) + 0x4C) ? -1 : r) : sm_surv(w) ? (r == 0 ? 0 : -1) : lmp_cfg_on ? mpm_row_player(r) : (n == 0 ? 0 : -1);   // net: row r reads pad r
        if (d.row != r || !sm.ret) d = SmSide();
        d.row = r; d.team = t; d.human = pl >= 0; d.pad = pl >= 0 ? pl : 0;
        if (net) {   // a COM row: the human of its team chooses for it, else the host (as J1 in local)
            d.drv = r;
            if (!d.human) { d.drv = 0; for (int j = 0; j < cnt[t]; j++) if (!psp_l32(sm_row(w, rows[t][j]) + 0x4C)) { d.drv = rows[t][j]; break; } }
            d.pad = d.drv;
        }
        uint32_t rec = sm_rec(r);
        if (!sm.ret) { uint32_t cell = psp_l32(rec); d.pos = cell == 99 ? 0 : sm_pos_of_cell(cell); d.st = SM_GRID; }
        else d.st = SM_DONE;
        sl[t][i] = n++;
    }
    sm.n = n; sm.seq = n > 2 || (sn.on && sn.w == w);   // net: each machine drives its own row, then its COM rows (sm_cur skips the others)
    // order: J1, then its partner when human (same reel), else J1, COM1, partner, COM2 (93.5)
    int q = 0;
    if (cnt[0] == 2 && sm.s[sl[0][1]].human) { sm.ord[q++] = sl[0][0]; sm.ord[q++] = sl[0][1]; for (int i = 0; i < cnt[1]; i++) sm.ord[q++] = sl[1][i]; }
    else for (int i = 0; i < 2; i++) for (int t = 0; t < 2; t++) if (i < cnt[t]) sm.ord[q++] = sl[t][i];
    if (sn.on && sn.w == w) {   // net: the local human first, then his COM rows (his team first), then the rest
        int me = sn.me, k0 = -1; q = 0;
        for (int k = 0; k < n; k++) if (sm.s[k].row == me) k0 = k;
        int tm = k0 >= 0 ? sm.s[k0].team : 0;
        if (k0 >= 0) sm.ord[q++] = k0;
        for (int pass = 0; pass < 3; pass++) for (int k = 0; k < n; k++) {
            if (k == k0) continue;
            bool mine = sm.s[k].drv == me, same = sm.s[k].team == tm;
            if ((pass == 0 && mine && same) || (pass == 1 && mine && !same) || (pass == 2 && !mine)) sm.ord[q++] = k;
        }
    }
    if (sm.ret) {
        if (sm.seq) sm.s[sm.ord[n - 1]].st = sm_back_st(sm.s[sm.ord[n - 1]]);
        else for (int k = 1; k >= 0; k--) if (sm.s[k].pad == 0 || sm.s[k].human) { sm.s[k].st = sm_back_st(sm.s[k]); if (sm.s[k].pad == 0) break; }
        for (int t = 0; t < 2; t++) for (int i = 0; i < n; i++) if (sm.s[sm.ord[i]].team == t) sm.vis[t] = sm.ord[i];
    } else for (int t = 0; t < 2; t++) sm.vis[t] = cnt[t] ? sl[t][0] : -1;   // net: a team of COMs has no side
    sm_pdm = sm_pd_on(w, cnt);
    sm_pd_begin(sm.ret);
    sm.act = sm.seq ? sm_cur() : -1;
    for (int k = 0; k < n; k++) {
        SmAnim& a = sm_an[k];
        a = SmAnim();
        if (sm.s[k].st != SM_DONE) { a.in = sm_now; a.on = sm_now; }
        if (sm.s[k].st == SM_CUSTOM) { a.bev = SB_CUS_IN; a.box = sm_now; }
    }
    sm_t0 = sm.ret ? -1 : sm_now;
    sm_rt0 = sm.ret ? sm_now : -1;
    sm_hold = false;
    sm.ret = false;
    sm.hide = 8;
    if (sm_rng == 0x9E3779B9u) sm_rng ^= (uint32_t)psp_time_us();
    char b[160]; int m = 0;
    for (int i = 0; i < n; i++) { const SmSide& d = sm.s[sm.ord[i]]; m += snprintf(b + m, sizeof b - m, " %s fila %d equipo %d (%s)", i ? "," : "", d.row, d.team, d.human ? "humano" : "COM"); }
    printf("sel81: estilo %s activo en W 0x%08X, %d contra %d, orden:%s", sm_style() == 2 ? "Sparking" : "BT3", w, cnt[0], cnt[1], b);
    if (sm_surv(w)) printf(" (%s, bloque de mapa %d)", psp_l32(w + 0x40) == 0x08AA7B40u ? "Supervivencia" : "Batalla 100", (int)psp_l32(sm_dat(w) + 0x214));
    printf("\n");
    return true;
}
// seq: the next slot takes over; on the same side the reel stays (it passes to him), on a side whose reel left it comes in again
static void sm_handover() {
    int b = sm_cur(), a = sm.act;
    if (!sm.seq || b == sm.act) return;
    sm.act = b;
    if (b < 0) return;
    int t = sm.s[b].team, pv = sm.vis[t];
    SmAnim& an = sm_an[b];
    if (a >= 0 && sm.s[a].team == t && sm.s[a].st == SM_DONE) { an.in = -1; an.out = -1; an.on = sm_now; }
    else if (pv != b && pv >= 0 && sm.s[pv].st == SM_DONE) { an.in = sm_now; an.out = -1; an.on = sm_now; }
    sm.vis[t] = b;
    if (sm.logs++ < 300) printf("sel81: turno de la fila %d (lado %s)\n", sm.s[b].row, t ? "abajo" : "arriba");
}

// item 81 step 2: BT3 map phase (decomp CharSel stage phase, StgGrid_*) in place of the game's stage select (cursor states 7..11): the
// port writes the stage block data + 0x214 (+0 map, +4 song, +8 time, +0xC/+0x10 senzu) and leaves through the page callback as the
// stage handler 0x08A07284 does (confirm: (1,6), a1 0, preload 0x08A070E8; back: (1,0), a1 1)
static const int MP_COLS = 6, MP_BGM_COL = 6;
static uint32_t mp_blk() { return sm_dat(sm.w) + 0x214; }
// CPU level of each COM row (game room 0x08A09BF4: row +0x50, 0..4, -1 "standing" only in training; battle setup maps it with 0x089CE9D4)
static int mp_lvmin() { return mp.train ? -1 : 0; }
static int mp_pbase() { return mp.train ? 0 : sm_pdm ? 1 : 3; }   // PD: no senzu rows
static int mp_prows() { return mp_pbase() + mp.ncpu; }
static uint32_t mp_crow(int i) { return sm_row(sm.w, mp.crow[i]); }
static void mp_cpu_scan() {
    mp.ncpu = 0;
    for (int k = 0; k < sm.n && mp.ncpu < 4; k++) {
        int r = sm.s[k].row;
        if (r < 0 || r > 3 || sm.s[k].human) continue;
        uint32_t row = sm_row(sm.w, r);
        if (!psp_l32(row + 0x44) || !psp_l32(row + 0x4C)) continue;
        int v = (int)psp_l32(row + 0x50);
        mp.crow[mp.ncpu] = r; mp.cside[mp.ncpu] = k; mp.lv[mp.ncpu] = v < mp_lvmin() ? mp_lvmin() : v > 5 ? 5 : v;
        mp.ncpu++;
    }
}
static int mp_id(int r, int cc) { int q = r * MP_COLS + cc; return cc >= 0 && cc < MP_COLS && q < (int)mp.ids.size() ? mp.ids[q] : -1; }
static bool mp_rwrap() {
    int s0 = mp.col;
    for (;;) { if (++mp.col >= MP_COLS) mp.col = 0; if (mp.col == s0) return false; if (mp_id(mp.row, mp.col) >= 0) return true; }
}
static void mp_right() { for (int t = 0; t < 8; t++) { if (++mp.col >= 7) mp.col = 0; else if (mp.col == MP_BGM_COL) break; if (mp_id(mp.row, mp.col) >= 0) break; } }
static void mp_left() { for (int t = 0; t < 8; t++) { if (--mp.col < 0) { mp.col = MP_BGM_COL; return; } if (mp_id(mp.row, mp.col) >= 0) return; } }
static void mp_vert(int dir) {
    for (int t = 0; t < mp.rows; t++) {
        mp.row = (mp.row + dir + mp.rows) % mp.rows;
        if (mp_id(mp.row, mp.col) >= 0 || mp_rwrap()) return;
    }
}
static void mp_bg_set() { int m = mp_id(mp.row, mp.col); if (m >= 0 && m != mp.bg) { mp.bgp = mp.bg; mp.bg = m; mp.fade = 0; } }
static void mp_song(Ctx& c, int s) {   // preview as the music row of the game (0x0883A430, id 0x112E + song)
    mp.song = s;
    if (!sn.on) { psp_s32(mp_blk() + 4, (uint32_t)s); psp_s32(mp.cur + 0x8C + 4 * 9, (uint32_t)s); }   // net: only the map command writes the block
    Ctx c2 = c; c2.r[4] = psp_l32(0x08A78EE8u); c2.r[5] = 0; c2.r[6] = 0; c2.r[7] = (uint32_t)psp_song_entry(s); c2.r[8] = 0; c2.r[9] = 0; c2.f[12].f = 0.0f; c2.r[31] = 0;
    psp_call(c2, 0x0883A430u);
}
static void mp_help(bool on);
static void mp_open(const Ctx& c, uint32_t o) {
    mp = SmMap();
    mp.on = true; mp.cur = o;
    { static int n = 0; if (n < 12) { n++; printf("sel81: fase de mapa: abre, cursor 0x%08X estado %d mando %d\n", o, (int)psp_l32(o + 0x78), (int)(psp_l32(o + 0x80) & 3)); } }
    int n = st_get().n;
    for (int i = 0; i < n; i++) if (mpm_call(c, 0x08A07220u, o, (uint32_t)i)) mp.ids.push_back(i); else if (st_closed(i)) mp.ids.push_back(-2 - i);   // closed: shown, the cursor skips it
    mp.ids.push_back(n);
    mp.rows = ((int)mp.ids.size() + MP_COLS - 1) / MP_COLS;
    uint32_t b = mp_blk();
    int st = (int)psp_l32(b), at = 0;
    for (size_t k = 0; k < mp.ids.size(); k++) if (mp.ids[k] == st) at = (int)k;
    mp.row = at / MP_COLS; mp.col = at % MP_COLS;
    auto cl = [](uint32_t v, int hi) { int x = (int)v; return x < 0 ? 0 : x > hi ? hi : x; };
    mp.song = mp.song0 = psp_song_index(psp_l32(b + 4)); mp.tsel = cl(psp_l32(b + 8), 4); mp.sz[0] = cl(psp_l32(b + 0xC), 4); mp.sz[1] = cl(psp_l32(b + 0x10), 4);
    mp.bg = mp.ids[at]; mp.an.on = sm_now;
    mp.t0 = sm_now; mp.vis = true; mp.d3 = sm_d3; mp_seen = psp_l32(0x08A78E14u); mp.train = psp_l32(sm.w + 0x40) == 0x08A905F8u;   // 48_30 = training: time and senzu are not offered (the game fixes them)
    mp_cpu_scan();
    { char t[96]; int tn = 0; for (int i = 0; i < mp.ncpu; i++) tn += snprintf(t + tn, sizeof t - tn, " fila %d nivel %d", mp.crow[i], mp.lv[i]); printf("sel81: fase de mapa: CPU%s\n", mp.ncpu ? t : " ninguna"); }
    if (!sn.on) mp_help(mp_prows() > 0);
}
static uint32_t mp_hl = 0, mp_hl_p = 0, mp_hl_n = 0;   // local stage bar: the game's list {6,1},{5,0},{4,7} + Square "Time and senzu" (label 10)
static void mp_help(bool on) {
    const uint32_t P = 0x08A7FE64u, N = 0x08A73AECu;
    static int env = -1;
    if (env < 0) { const char* e = getenv("TTT_SEL_TS"); env = e && *e == '0' ? 0 : 1; if (!env) printf("sel81: barra local: lista del port desactivada (TTT_SEL_TS=0)\n"); }
    if (on && !mp_hl_p && env) {
        if (!mp_hl) mp_hl = psp_reserve(48);
        static const uint32_t L[4][2] = {{6, 1}, {5, 0}, {4, 7}, {7, 10}};   // the game's local list (0x08A05E5C, filled only at its first call) + Square
        for (int i = 0; i < 4; i++) { psp_s32(mp_hl + 12 * i, L[i][0]); psp_s32(mp_hl + 12 * i + 4, L[i][1]); psp_s32(mp_hl + 12 * i + 8, 0x3F800000u); }
        mp_hl_p = psp_l32(P); mp_hl_n = psp_l32(N);
        psp_s32(P, mp_hl); psp_s32(N, 4);
        printf("sel81: barra local: Cuadrado \"Tiempo y senzu\" (etiqueta 10), lista del port en 0x%08X\n", mp_hl);
    } else if (!on && mp_hl_p) { psp_s32(P, mp_hl_p); psp_s32(N, mp_hl_n); mp_hl_p = 0; }
}
static void mp_leave(Ctx& c, int a1) {
    uint32_t o = mp.cur, vt = psp_l32(sm.w + 0x40);
    mp.on = false; mp.leave = true;
    mp_help(false);
    if (a1) mp.vis = false;
    mpm_call(c, psp_l32(vt + 0xCC), sm.w + (uint32_t)(int16_t)psp_l16(vt + 0xC8), (uint32_t)a1, o);
}
static const BhTex* sm_piece(const char* name);
static float mp_vs_len() { return sm_piece("vs") ? 64.0f : 29.0f; }   // BT3 fl_vs: 64 frames with the VS logo, without it the logo frames are left out
uint32_t psp_reserve_left();
static void mp_go_end(Ctx& c);
static void mp_go(Ctx& c, int m) {   // the game's confirm runs at once: its own (hidden) page exit and the load go on while BT3 fl_vs plays
    if (sn.on && sm.w == sn.w) {
        mpm_sfx(c, 1, 6);
        mp.go = m; mp.xk = MP_X_VS; mp.xt = sm_now;
        sm_trim(0, "VS");
        sn_map_send(m, mp.song, mp.tsel, mp.sz[0], mp.sz[1]);
        return;
    }
    uint32_t b = mp_blk(), o = mp.cur;
    psp_s32(b, (uint32_t)m); psp_s32(b + 4, (uint32_t)psp_song_code(mp.song)); psp_s32(b + 8, (uint32_t)mp.tsel); psp_s32(b + 0xC, (uint32_t)mp.sz[0]); psp_s32(b + 0x10, (uint32_t)mp.sz[1]);
    psp_s32(o + 0x8C + 4 * 7, (uint32_t)m);
    mpm_sfx(c, 1, 6);
    mp.go = m; mp.xk = MP_X_VS; mp.xt = sm_now;
    sm_trim(0, "VS");   // only what the VS draws stays while the battle loads
    printf("sel81: fase de mapa: animacion VS de BT3, memoria del port: reserva libre %u KB, fondo en uso %u KB, fondo libre %u KB\n", psp_reserve_left() / 1024, psp_alloc_used() / 1024, psp_alloc_free() / 1024);
    mp_go_end(c);
}
static void mp_go_end(Ctx& c) {
    int m = mp.go;
    uint32_t o = mp.cur;
    char pg[160]; int pn = 0;
    for (int k = 0; k < SP_N; k++) { uint32_t q = sm_page(sm.w, k); if (sm_gp(q)) pn += snprintf(pg + pn, sizeof pg - pn, " +%X %d", sm_lay(sm.w).pg[k], (int)psp_l32(q + 0x48)); }
    char lvs[48]; int ln = 0; lvs[0] = 0;
    for (int i = 0; i < mp.ncpu; i++) ln += snprintf(lvs + ln, sizeof lvs - ln, " %d:%d", mp.crow[i], (int)psp_l32(mp_crow(i) + 0x50));
    printf("sel81: fase de mapa: confirma el mapa %d%s, cancion %d, tiempo %d, senzu %d %d, niveles CPU%s, paginas%s\n", m, m == st_get().n ? " (Random)" : "", mp.song, mp.tsel, mp.sz[0], mp.sz[1], mp.ncpu ? lvs : " -", pg);
    mp_leave(c, 0);
    auto q0 = std::chrono::steady_clock::now();
    mpm_call(c, 0x08A070E8u, o);
    printf("sel81: fase de mapa: precarga del mapa %d ms\n", (int)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - q0).count());
}
static void mp_input(Ctx& c) {
    uint32_t pad = 0x08B4E990u + 0x58u * (psp_l32(mp.cur + 0x80) & 3), rep = psp_l32(pad + 0x34), edge = psp_l32(pad + 0x30);
    bool ok = edge & psp_l32(0x08A793D4u), bk = edge & psp_l32(0x08A793D0u), L = rep & 1, R = rep & 2, D = rep & 4, U = rep & 8;
    if (mp.lock) {   // the key that ended the character phase (held, repeating or its press still pending) must be gone before the map phase reads it
        uint32_t km = psp_l32(0x08A793D4u) | psp_l32(0x08A793D0u) | 0xC00u;
        if (--mp.lock > 0 || ((psp_l32(pad + 0x2C) | edge) & km)) { mp.lock = std::max(mp.lock, 1); return; }
        mp.lock = 0;
    }
    switch (mp.foc) {
    case MP_GRID:
        if (L || R) {
            int oc = mp.col;
            if (L) mp_left(); else mp_right();
            if (mp.col != oc) { mp.an.on = sm_now; mp.an.offi = oc; mp.an.off = sm_now; mpm_sfx(c, 2, 6); mpm_sfx(c, 2, 8); mp_bg_set(); if (mp.col != MP_BGM_COL && !sn.on) psp_s32(mp_blk(), (uint32_t)mp.bg); }
        } else if ((U || D) && mp.col != MP_BGM_COL && mp.rows > 1) {
            int orow = mp.row;
            mp_vert(U ? -1 : 1);
            if (mp.row != orow) { mp.an.row = sm_now; mp.an.rdir = U ? -1 : 1; mp.an.rold = orow; mp.an.on = sm_now; mpm_sfx(c, 2, 6); mpm_sfx(c, 2, 8); mp_bg_set(); if (!sn.on) psp_s32(mp_blk(), (uint32_t)mp.bg); }
        } else if (ok) {
            if (mp.col == MP_BGM_COL) { mp.foc = MP_BGM; mp.song0 = mp.song; mpm_sfx(c, 1, 6); }
            else mp_go(c, mp_id(mp.row, mp.col));
        } else if (edge & 0x400) mp_go(c, st_get().n);
        else if ((edge & 0x800) && mp_prows() > 0) { mp.foc = MP_PANEL; mp.prow = 0; mpm_sfx(c, 1, 6); }
        else if (bk && !sn.on) { mpm_sfx(c, 1, 0); mp.xk = MP_X_BACK; mp.xt = sm_now; }
        break;
    case MP_BGM:
        if (U || D || L || R) { mpm_sfx(c, 1, 3); { int ns = psp_songs_n(); mp_song(c, (mp.song + (U || L ? ns - 1 : 1)) % ns); } }
        else if (ok) { mp.foc = MP_GRID; mpm_sfx(c, 1, 6); }
        else if (bk) { mp.foc = MP_GRID; mpm_sfx(c, 1, 0); if (mp.song != mp.song0) mp_song(c, mp.song0); }
        break;
    case MP_PANEL:
        if (U || D) { int n = mp_prows(); mp.prow = (mp.prow + (U ? n - 1 : 1)) % n; mpm_sfx(c, 1, 3); }
        else if ((L || R) && mp.prow >= mp_pbase()) {   // the game room: left/right wrap inside min..5 (5 = Maestro, port), sound (1,4)
            int i = mp.prow - mp_pbase(), lo = mp_lvmin();
            int& v = mp.lv[i];
            v = L ? (v - 1 < lo ? 5 : v - 1) : (v + 1 > 5 ? lo : v + 1);
            psp_s32(mp_crow(i) + 0x50, (uint32_t)v);
            mpm_sfx(c, 1, 4);
        } else if (L || R) {
            int& v = mp.prow ? mp.sz[mp.prow - 1] : mp.tsel;
            v = (v + (L ? 4 : 1)) % 5;
            mpm_sfx(c, 1, 3);
            uint32_t b = mp_blk();
            if (!sn.on) { psp_s32(b + 8, (uint32_t)mp.tsel); psp_s32(b + 0xC, (uint32_t)mp.sz[0]); psp_s32(b + 0x10, (uint32_t)mp.sz[1]); }
        } else if (ok || bk || (edge & 0x800)) { mp.foc = MP_GRID; mpm_sfx(c, 1, bk ? 0 : 6); }
        break;
    }
}
// the map phase replaces the stage handlers while the cursor rests in 7..11; any change the callback asks for runs through the dispatcher
static bool mp_cursor(Ctx& c) {
    uint32_t o = c.r[4], w = psp_l32(o + 0x12C);
    int st = (int)psp_l32(o + 0x78), nx = (int)psp_l32(o + 0x7C);
    if (st < 7 || st > 11) {
        if (mp.cur == o && (mp.on || mp.leave)) {
            static int n = 0;
            if (n < 12) { n++; printf("sel81: fase de mapa: cierra, cursor 0x%08X pasa al estado %d (abierta %d, saliendo %d)\n", o, st, (int)mp.on, (int)mp.leave); }
            mp.on = false; mp.leave = false; mp_help(false);
        }
        return false;
    }
    if (!mp_enabled() || mp.leave || !sm_masked || !sm_gp(w) || w != sm.w || !sm_new() || !sm_vt_ok(w) || st != nx) return false;
    if (!mp.on) mp_open(c, o);
    sm.last = st;
    if (!mp.xk && bm_map(c)) return true;
    if (mz.done && !mp.xk) {   // modern style: the map was chosen first; the game's stage page is confirmed at once with it
        mz.done = false; mp.vis = false;
        mp.song = mz.song; mp.tsel = mz.tsel; mp.sz[0] = mz.sz[0]; mp.sz[1] = mz.sz[1];
        mp_go(c, mz_map());
        return true;
    }
    if (mp.xk) {   // the phase is leaving (BT3 fl_map_cansel 9 frames / fl_vs): input waits, the game's step runs at the end
        if (mp.xk == MP_X_BACK && sm_now - mp.xt >= 9) { mp.xk = 0; printf("sel81: fase de mapa: atras, vuelve a la seleccion de personajes\n"); mp_leave(c, 1); }
        return true;
    }
    mp_input(c);
    return true;
}
// the TTT title ("map select", 0x08A2E6B4 instances) is drawn after the port's background: its draws are kept and replayed by mp_draw
static bool mp_title(const Ctx& c) {
    if (!mp.vis || mp_replay) return false;
    if (psp_l32(0x08A78E14u) - mp_seen > 3) { mp.vis = false; sm_release("batalla"); sm_hold = true; return false; }   // the phase stopped drawing (battle): nothing of the game is held back
    uint32_t ra = c.r[31];
    if (ra != 0x08A2E7B4u && ra != 0x08A2E870u && ra != 0x08A2E920u) return false;
    if (mp.title.size() < 8 && std::find(mp.title.begin(), mp.title.end(), c.r[4]) == mp.title.end()) mp.title.push_back(c.r[4]);
    return true;
}

// ---- item 81 step 7: modern map select (style 2), shown before the characters; the game's stage page is confirmed later with it
static const int MZ_VIS = 12;
static const float MZ_BAR = 251.0f;   // the Sparking art and its 3D reach the bar's light band, over its dark top line (2D layout units: the window's aspect squeezes them, gpu.cpp fit_2d)
static void mz_scis(bool open) { if (open) { bh_w(0x00, 0xFD0001u); bh_w(0xD4, 0); bh_w(0xD5, 479u | (251u << 10)); } else bh_w(0x00, 0xFD0000u); }
static const float MZ_XN = 40.0f, MZ_PX = 160.0f + 320.0f * 10.0f / 15.0f, MZ_PY = 250.0f * 3.0f / 7.0f;   // map -> characters: frames of the zoom, its pivot (the circle's centre on the grid of marker 0xE0)
static bool mz_zoom_on() { static int k = -1; if (k < 0) { const char* e = getenv("TTT_MZ_ZOOM"); k = e && *e == '0' ? 0 : 1; } return k != 0; }
static uint32_t mz_hl = 0, mz_hpg = 0, mz_hbar = 0;
static int mz_hst = -1;
static int mz_help_want() {   // 1 map select (Sparking, or the BT3 host in net), 2 the port's character select (no Random on R)
    if ((sm_style() == 2 && sm.on && mz.on) || (sn.mph && mp.on && !mp.xk)) return 1;
    return sm.on && sm_new() && (sm_style() == 1 || sm_style() == 2) ? 2 : 0;
}
static void mz_help_set(const Ctx& c, uint32_t bar, int mode) {
    if (!mz_hl) {   // Sparking map: Confirm, Back; BT3 host map in net: Confirm, Random, Square "Time and senzu"; characters: Confirm, Back, Start "Skip"
        mz_hl = psp_reserve(96);
        static const uint32_t L[8][2] = {{6, 1}, {5, 0}, {6, 1}, {4, 7}, {7, 10}, {6, 1}, {5, 0}, {14, 21}};
        for (int i = 0; i < 8; i++) { psp_s32(mz_hl + 12 * i, L[i][0]); psp_s32(mz_hl + 12 * i + 4, L[i][1]); psp_s32(mz_hl + 12 * i + 8, 0x3F800000u); }
    }
    if (mode == 2) mpm_call(c, 0x08A11398u, bar, 3, mz_hl + 60, 0);
    else if (sn.mph) mpm_call(c, 0x08A11398u, bar, 3, mz_hl + 24, 0);
    else mpm_call(c, 0x08A11398u, bar, 2, mz_hl, 0);
}
static bool mz_help(const Ctx& c) {   // grid page help entry 0x089FA64C (page, bar)
    mz_hpg = c.r[4]; mz_hbar = c.r[5];
    int on = mz_help_want();
    static int logs = 0;
    static const char* NM[3] = {"de la pagina", "del selector de mapas", "de personajes sin Aleatorio"};
    if (on != mz_hst && logs++ < 12) printf("sel81: menu moderno: barra de botones %s\n", NM[on]);
    mz_hst = on;
    if (!on) return false;
    mz_help_set(c, c.r[5], on);
    return true;
}
static void mz_help_sync(const Ctx& c) {   // the entry runs when the page asks: the bar follows the menu at once
    int on = mz_help_want();
    if (on == mz_hst || !sm_gp(mz_hbar) || !sm_gp(mz_hpg)) return;
    mpm_call(c, 0x089FA64Cu, mz_hpg, mz_hbar);
    if (mz_hst != on) { mz_hst = on; if (on) mz_help_set(c, mz_hbar, on); }
}
static int mz_count(int t) { return t == 0 ? (int)mz.rules.size() : t == 1 ? (int)mz.cells.size() : psp_songs_n(); }
static bool mz_pick(int t, int k) { return t == 0 ? mz.rules[(size_t)k].kind != 2 : t != 1 || mz.vars[(size_t)k][0] >= 0; }   // team headers and closed maps are not rows to stand on
static void mz_song(Ctx& c, int s) {   // preview as the game's music row (0x0883A430, id 0x112E + song)
    mz.song = s;
    Ctx c2 = c; c2.r[4] = psp_l32(0x08A78EE8u); c2.r[5] = 0; c2.r[6] = 0; c2.r[7] = (uint32_t)psp_song_entry(s); c2.r[8] = 0; c2.r[9] = 0; c2.f[12].f = 0.0f; c2.r[31] = 0;
    psp_call(c2, 0x0883A430u);
}
static void mz_open(Ctx& c) {
    uint32_t o = sm.drv, b = mp_blk();
    int n = st_get().n, st0 = (int)psp_l32(b);
    std::vector<int> av, all;
    for (int i = 0; i < n; i++) if (mpm_call(c, 0x08A07220u, o, (uint32_t)i)) { av.push_back(i); all.push_back(i); } else if (st_closed(i)) all.push_back(i);
    auto has = [&](int m) { return std::find(av.begin(), av.end(), m) != av.end(); };
    mz.cells.clear(); mz.vars.clear(); mz.vsel.clear();
    for (int i : all) {
        if (!has(i)) { mz.cells.push_back(i); mz.vars.push_back({-2 - i}); mz.vsel.push_back(0); continue; }
        const std::vector<int>* g = stages::variants_of(i);
        if (g && (*g)[0] != i && has((*g)[0])) continue;   // a variant lives in its base cell
        std::vector<int> v{i};
        if (g && (*g)[0] == i) for (size_t j = 1; j < g->size(); j++) if (has((*g)[j])) v.push_back((*g)[j]);
        mz.cells.push_back(i); mz.vars.push_back(v); mz.vsel.push_back(0);
    }
    mz.cells.push_back(n); mz.vars.push_back({n}); mz.vsel.push_back(0);   // Random last
    mz.cur[1] = 0;
    for (size_t k = 0; k < mz.vars.size(); k++) for (size_t j = 0; j < mz.vars[k].size(); j++) if (mz.vars[k][j] == st0) { mz.cur[1] = (int)k; mz.vsel[k] = (int)j; }
    auto cl = [](uint32_t v, int hi) { int x = (int)v; return x < 0 ? 0 : x > hi ? hi : x; };
    mz.song = psp_song_index(psp_l32(b + 4)); mz.tsel = cl(psp_l32(b + 8), 4); mz.sz[0] = cl(psp_l32(b + 0xC), 4); mz.sz[1] = cl(psp_l32(b + 0x10), 4);
    mz.train = psp_l32(sm.w + 0x40) == 0x08A905F8u;
    mz.ncpu = 0;
    for (int r = 0; r < 4; r++) for (int k = 0; k < sm.n && mz.ncpu < 4; k++) {   // row order: team A (rows 0, 1) then team B (2, 3)
        if (sm.s[k].row != r || sm.s[k].human) continue;
        uint32_t row = sm_row(sm.w, r);
        if (!psp_l32(row + 0x44) || !psp_l32(row + 0x4C)) continue;
        int v = (int)psp_l32(row + 0x50), lo = mz.train ? -1 : 0;
        mz.crow[mz.ncpu] = r; mz.cteam[mz.ncpu] = sm.s[k].team; mz.lv[mz.ncpu] = v < lo ? lo : v > 5 ? 5 : v; mz.ncpu++;
    }
    mz.rules.clear();
    if (!mz.train) mz.rules.push_back({0, 0});
    for (int tm = 0; tm < 2; tm++) {
        int n = 0;
        for (int i = 0; i < mz.ncpu; i++) if (mz.cteam[i] == tm) mz.cnum[i] = ++n;
        if (mz.train && !n) continue;
        mz.rules.push_back({2, tm});
        if (!mz.train && !sm_pdm) mz.rules.push_back({1, tm});   // PD: no senzu
        for (int i = 0; i < mz.ncpu; i++) if (mz.cteam[i] == tm) mz.rules.push_back({3, i});
    }
    mz.tab = 1; mz.cur[0] = 0; mz.cur[2] = mz.song;
    while (mz.cur[0] < mz_count(0) - 1 && !mz_pick(0, mz.cur[0])) mz.cur[0]++;
    for (int t = 0; t < 3; t++) { mz.top[t] = std::max(0, std::min(mz.cur[t] - MZ_VIS / 2, mz_count(t) - MZ_VIS)); mz.ftop[t] = (float)mz.top[t]; }
    mz.on = true; mz.done = false; mz.lock = 3; mz.t0 = sm_now; mz.xt = -1; mz.pm = -1; mz.mt = mz.tt = mz.at = mz.nt = -99;
    printf("sel81: menu moderno: seleccion de mapas, %d casillas (%d mapas), mapa %d, %d CPU\n", (int)mz.cells.size(), n + 1, mz_map(), mz.ncpu);
}
static void mz_input(Ctx& c) {
    uint32_t pad = 0x08B4E990u + 0x58u * (psp_l32(sm.drv + 0x80) & 3), rep = psp_l32(pad + 0x34), edge = psp_l32(pad + 0x30), raw = psp_l32(pad + 0x14);
    bool ok = edge & psp_l32(0x08A793D4u), bk = edge & psp_l32(0x08A793D0u), L = rep & 1, R = rep & 2, D = rep & 4, U = rep & 8;
    if (mz.xt >= 0) {   // the zoom into the map runs, then the character select
        if (sm_now - mz.xt >= MZ_XN) { mz.xt = -1; mz.on = false; mz.done = true; mc = McState(); mc.t0 = sm_now; mc.lock = 3; mc.glow = true; }
        return;
    }
    if (mz.lock) {   // the key that opened the select must be gone first
        uint32_t km = psp_l32(0x08A793D4u) | psp_l32(0x08A793D0u);
        if (--mz.lock > 0 || ((psp_l32(pad + 0x2C) | edge) & km)) { mz.lock = std::max(mz.lock, 1); return; }
        mz.lock = 0;
    }
    int& t = mz.tab, m0 = mz_map();
    if (((raw & 0x100) && t > 0) || ((raw & 0x200) && t < 2)) { mz.tdir = (raw & 0x100) ? -1 : 1; t += mz.tdir; mz.tt = sm_now; mpm_sfx(c, 1, 3); return; }   // L / R: the tab
    int n = mz_count(t), &k = mz.cur[t];
    if ((U || D) && n > 0) {
        int k0 = k;
        do k = (k + (U ? n - 1 : 1)) % n; while (!mz_pick(t, k) && k != k0);
        int head = t == 0 && k > 0 && !mz_pick(0, k - 1) ? 1 : 0;   // the team header stays in sight above its first row
        mz.top[t] = std::max(0, std::min(mz.top[t], k - head));
        if (k >= mz.top[t] + MZ_VIS) mz.top[t] = k - MZ_VIS + 1;
        mz.nt = sm_now;
        mpm_sfx(c, 1, 3);
        if (t == 2) mz_song(c, k);
    } else if ((L || R) && t == 1 && mz.vars[(size_t)k].size() > 1) {
        int m = (int)mz.vars[(size_t)k].size(), &v = mz.vsel[(size_t)k];
        v = (v + (L ? m - 1 : 1)) % m; mz.adir = L ? -1 : 1; mz.at = sm_now; mpm_sfx(c, 1, 3);
    } else if ((L || R) && t == 0 && n > 0) {
        const MzRow& q = mz.rules[(size_t)k];
        if (q.kind == 0) mz.tsel = (mz.tsel + (L ? 4 : 1)) % 5;
        else if (q.kind == 1) mz.sz[q.idx] = (mz.sz[q.idx] + (L ? 4 : 1)) % 5;
        else if (q.kind == 3) { int lo = mz.train ? -1 : 0, &v = mz.lv[q.idx]; v = L ? (v - 1 < lo ? 5 : v - 1) : (v + 1 > 5 ? lo : v + 1); }
        mz.adir = L ? -1 : 1; mz.at = sm_now;
        mpm_sfx(c, 1, q.kind == 3 ? 4 : 3);
    } else if (ok && t == 1) {   // only a map moves on, from the stage tab
        for (int i = 0; i < mz.ncpu; i++) psp_s32(sm_row(sm.w, mz.crow[i]) + 0x50, (uint32_t)mz.lv[i]);
        mpm_sfx(c, 1, 6);
        if (mz_zoom_on()) mz.xt = sm_now;
        else { mz.on = false; mz.done = true; mc = McState(); mc.t0 = sm_now; mc.lock = 3; }
        printf("sel81: menu moderno: mapa %d, cancion %d, tiempo %d, senzu %d %d: pasa a los personajes\n", mz_map(), mz.song, mz.tsel, mz.sz[0], mz.sz[1]);
    } else if (bk && !sn.on) { mz.on = false; mpm_sfx(c, 1, 0); sm_back_out(c); }
    if (mz_map() != m0) { mz.pm = m0; mz.mt = sm_now; }
}

// ---- Sparking character select (style 2, after its map select): one slot chooses at a time on a 6 x 5 grid; L / R (J1) changes
// the slot, a human slot reads its own controller; when every slot is done, Start held 1 s starts (sm_finish)
static const int MC_C = 6, MC_R = 5;
static int mc_next(int from) {
    int i0 = 0;
    for (int i = 0; i < sm.n; i++) if (sm.ord[i] == from) i0 = i + 1;
    for (int j = 0; j < sm.n; j++) { int k = sm.ord[(i0 + j) % sm.n]; if (sn_mine(k) && !sm_fin(k)) return k; }
    return -1;
}
static void mc_set(int k, int dir) {
    if (k == mc.k) return;
    mc.k = k; mc.kd = dir; mc.kt = sm_now; mc.lock = 3; sm_show(k);
    const SmSide& d = sm.s[k];
    if (sm.logs++ < 300) printf("sel81: sparking: puesto activo %d (fila %d, %s, equipo %d)\n", k, d.row, d.human ? "humano" : "COM", d.team);
}
static void mc_grid(Ctx& c, int k, bool L, bool R, bool U) {
    SmSide& d = sm.s[k];
    int n = sm_cells(), rows = (n + MC_C - 1) / MC_C, col = d.pos % MC_C, row = d.pos / MC_C, p = d.pos;
    auto at = [&](int r, int cc) { int q = r * MC_C + cc; return q < n && sm_open(q); };
    if (L || R) { for (int t = 0; t < MC_C; t++) { col = (col + (L ? MC_C - 1 : 1)) % MC_C; if (at(row, col)) { p = row * MC_C + col; break; } } }
    else for (int t = 0; t < rows; t++) {
        row = (row + (U ? rows - 1 : 1)) % rows;
        int cc = col, u = 0;
        while (u < MC_C && !at(row, cc)) { cc = (cc + MC_C - 1) % MC_C; u++; }
        if (u < MC_C) { p = row * MC_C + cc; break; }
    }
    if (p == d.pos) return;
    d.pos = p; d.form = 0; mc.mt = sm_now;
    mpm_sfx(c, 2, 5); mpm_sfx(c, 2, 6); sm_write(c, k); sm_log(k, "mueve");
}
static void mc_input(Ctx& c) {
    if (mc.k < 0 || mc.k >= sm.n) { int k = mc_next(-1); mc_set(k < 0 ? sm.ord[0] : k, 0); }
    uint32_t p0 = 0x08B4E990u, raw0 = psp_l32(p0 + 0x14), held0 = psp_l32(p0 + 0x2C);
    SmSide& d = sm.s[mc.k];
    uint32_t pad = 0x08B4E990u + 0x58u * (uint32_t)(d.human || sn.on ? d.pad : 0), rep = psp_l32(pad + 0x34), edge = psp_l32(pad + 0x30);
    if (mc.lock) {   // the key that ended the last choice must be gone first
        uint32_t km = psp_l32(0x08A793D4u) | psp_l32(0x08A793D0u);
        if (--mc.lock > 0 || ((psp_l32(pad + 0x2C) | edge) & km)) { mc.lock = std::max(mc.lock, 1); return; }
        mc.lock = 0;
    }
    bool all = !sn.on || (sm_pdm && !sn.sent && !sn.pdgo);   // net: no Start hold, the choice goes as a command (sn_frame); net PD: the hold closes my team
    for (int k = 0; k < sm.n; k++) if (sn_mine(k) && !sm_fin(k)) all = false;
    if (all != mc.all) { mc.all = all; mc.rel = false; mc.ht = -1; if (all) printf("sel81: sparking: todos listos, mantener Start\n"); }
    if (all) {
        if (!((sn.on ? psp_l32(pad + 0x2C) : held0) & 0x1000)) { mc.rel = true; mc.ht = -1; }
        else if (mc.rel && mc.ht < 0) mc.ht = sm_now;
        if (sn.on && mc.ht >= 0 && sm_now - mc.ht >= 60) { mc.ht = -1; mpm_sfx(c, 1, 6); sn.pdgo = true; printf("sel81: red: pd: Start mantenido, equipo cerrado (cuadro %u)\n", sn.f); return; }
        if (mc.ht >= 0 && sm_now - mc.ht >= 60) { mc.ht = -1; mpm_sfx(c, 1, 6); printf("sel81: sparking: Start mantenido, empieza\n"); mc.go = sm_now; mc.gv = psp_l32(0x08A78E14u); mc.d3 = sc_ready(); sm_finish(c); return; }
    }
    if ((raw0 & 0x300) && sm.n > 1 && !sn.on) {   // L / R, only J1: the active slot
        int i = 0, dir = (raw0 & 0x100) ? -1 : 1;
        for (int j = 0; j < sm.n; j++) if (sm.ord[j] == mc.k) i = j;
        mc_set(sm.ord[(i + dir + sm.n) % sm.n], dir); mpm_sfx(c, 1, 3);
        return;
    }
    bool ok = edge & psp_l32(0x08A793D4u), bk = edge & psp_l32(0x08A793D0u);
    int L = rep & 1, R = rep & 2, D = rep & 4, U = rep & 8;
    if (sm_pdm && sm_pd_mc(c, mc.k, ok, bk, L, R, edge & 0x1000)) return;
    if (d.st == SM_DONE && bk) {   // back into a done slot: its forms, else the grid (never colour or customize)
        d.st = sm_back_st(d); mpm_sfx(c, 1, 0); sm_write(c, mc.k); sm_log(mc.k, "vuelve");
        return;
    }
    if (d.st == SM_GRID) {
        if (edge & 0x1000) {   // Start: the fighter as he is, done (BT3)
            if (sm_random(d.pos) && !sm_rdraw(d, sm_cells())) return;
            d.form = 0; d.col = 0; d.dmg = 0; d.foc = 0; d.cus = 0; d.st = SM_DONE;
            mpm_sfx(c, 2, 7); sm_write(c, mc.k); sm_log(mc.k, "start: listo directo");
            if (sm_pdm) sm_pd_commit(c, mc.k);
            else { int nx = sn.on ? -1 : mc_next(mc.k); if (nx >= 0) mc_set(nx, 1); }
        } else if (L || R || U || D) mc_grid(c, mc.k, L, R, U);
        else if (ok) {
            const RosterCell& cl = sm_cell(d.pos);
            if (sm_random(d.pos)) {
                d.st = SM_CUSTOM; d.cus = 0; d.col = 0; d.dmg = 0; d.rp = -1;
                if (sn.on && !sn.cus) { if (!sm_rdraw(d, sm_cells())) return; d.st = SM_DONE; }
            } else d.st = cl.n > 1 ? SM_FORM : SM_COLOR;
            if (d.st == SM_COLOR) sm_col_enter(c, d);
            mpm_sfx(c, 1, 6); sm_write(c, mc.k); sm_log(mc.k, "confirma");
        } else if (bk && sn.on) { int j = sm_prev(mc.k); mpm_sfx(c, 1, 0); if (j >= 0 && sn_mine(j)) { sm.s[j].st = sm_back_st(sm.s[j]); sm_log(j, "vuelve"); } else { sn.ex = true; sn.exy = 1; sn.ext = sm_now; } }
        else if (bk && !(d.human && d.pad != 0) && sm_surv(sm.w)) { mpm_sfx(c, 1, 0); sm_back_out(c); }   // no map select in Survival / Battle 100
        else if (bk && !(d.human && d.pad != 0)) { mpm_sfx(c, 1, 0); mz.on = true; mz.lock = 3; mz.t0 = sm_now; printf("sel81: sparking: atras, vuelve a la seleccion de mapas\n"); }
        return;
    }
    int st0 = d.st;
    sm_input0(c, mc.k);
    if (sm_pdm && d.st == SM_DONE && st0 != SM_DONE) sm_pd_commit(c, mc.k);
    else if (d.st == SM_DONE && st0 != SM_DONE && !sn.on) { int nx = mc_next(mc.k); if (nx >= 0) mc_set(nx, 1); }
}
static bool tn_shown();
static bool sm_menu_live() { return (sm.on && mc.go < 0) || (mz.on && mz.xt < 0) || tn_shown(); }

// ---- net select 56_38 (sn_*): the local row in the port's menu, every row's choice applied by command on every machine
static int sn_side(int row) { for (int k = 0; k < sm.n; k++) if (sm.s[k].row == row) return k; return -1; }
static int sn_team() { int k = sn_side(sn.me); return k >= 0 ? sm.s[k].team : -1; }
static bool sn_hid(int tm) {   // net: a team with none of my sides is never shown before the battle
    if (tm < 0 || tm > 1 || sm.vis[tm] < 0) return true;   // a team with no side (Survival without partner)
    if (!(sn.on && sm.w == sn.w && sn.me >= 0)) return false;
    for (int k = 0; k < sm.n; k++) if (sm.s[k].team == tm && sm.s[k].drv == sn.me) return false;
    return true;
}
static std::string sn_wait_txt(int l) {
    bool rival = false;
    for (int r = 0; r < 4; r++) {
        uint32_t q = sm_cu(sn.w, r);
        int qn = sm_gp(q) ? (int)psp_l32(q + 0x7C) : -1;
        if (r != sn.me && psp_l32(sm_row(sn.w, r) + 0x44) && !psp_l32(sm_row(sn.w, r) + 0x4C) && qn >= 1 && qn <= 4) rival = true;
    }
    return rival ? (l ? "Esperando al rival" : "Waiting for the rival") : sn.me != 0 ? (l ? "Esperando al anfitrión" : "Waiting for the host") : (l ? "Esperando" : "Waiting");
}
static void sm_net_cmd(int k, int type, const uint8_t* d, uint32_t f) {   // from nc_apply, inside the lockstep pad read
    if (!sn.on || k < 0 || k > 3) return;
    if (type == 2) { sn.sty[k] = d[0] == 1 || d[0] == 2 ? d[0] : 0; printf("sel81: red: el jugador %d usa el menu %s (cuadro %u)\n", k + 1, sn.sty[k] == 2 ? "Sparking" : sn.sty[k] == 1 ? "BT3" : "original", f); return; }
    if (type == 3 || type == 4 || type == 5) { SnCmd m{}; m.k = k; m.t = type; memcpy(m.d, d, 7); m.d[7] = 0; sn.q.push_back(m); }
    if (type == 6 && d[0] < 4 && psp_l32(sm_row(sn.w, d[0]) + 0x4C)) { SnCmd m{}; m.k = d[0]; m.t = 3; memcpy(m.d, d + 1, 7); m.d[7] = 0; sn.q.push_back(m); }   // a COM row's choice, from the player who chooses for it
}
static void sn_end(const char* why, uint32_t w = 0) {
    if (!sn.on) return;
    if (sm.on && sm.w == sn.w) sm.on = false;
    if (w && w == sn.w && sm_masked && w != sn_xw) sm_mask(w, false);   // a select the player left keeps its pages hidden while it fades out
    sn.on = false; sn.q.clear();
    printf("sel81: red: seleccion por comandos terminada (%s)\n", why);
}
static void sn_begin(Ctx& c, uint32_t w, uint32_t drv) {
    if (sm_masked) { if (sm.w == w) sm_mask(w, false); else sm_masked = false; }   // a session the lockstep ended without sn_end (the other player left)
    sn = SnState(); sn.on = true; sn.w = w; sm.w = w; sn.t0 = std::chrono::steady_clock::now();
    pd_nroom = pd_room_is_pd(); pd_choice = pd_nroom ? 1 : 0;
    for (int t = 0; t < 2; t++) { pd_sel_n[t] = 0; pd_sel_m0[t] = -1; for (int i = 0; i < 5; i++) pd_sel_mi[t][i] = -1; }
    if (pd_nroom) printf("sel81: red: sala de batalla PD\n");
    int rows[2][2], cnt[2], act = 0;
    bool fit = sm_rows(w, rows, cnt);
    for (int r = 0; r < 4; r++) {
        uint32_t q = sm_cu(w, r), row = sm_row(w, r);
        if (sm_gp(q) && psp_l32(q + 0x80) == psp_l32(q + 0x84)) sn.me = r;
        if (psp_l32(row + 0x44)) { act |= 1 << r; if (psp_l32(row + 0x4C)) sn.com = true; }
        if (sm_gp(q)) printf("sel81: red: inicio fila %d: activa %d, com %d, nivel %d, equipo +0x40 %d, cursor 0x%08X mando %d/%d/%d\n", r, (int)psp_l32(row + 0x44), (int)psp_l32(row + 0x4C), (int)psp_l32(row + 0x50), (int)psp_l32(row + 0x40), q, (int)psp_l32(q + 0x80), (int)psp_l32(q + 0x84), (int)psp_l32(q + 0x88));
    }
    for (int r = 0; r < 4; r++) if (!(act >> r & 1) || psp_l32(sm_row(w, r) + 0x4C)) sn.sty[r] = 0;   // empty and COM rows: never held
    uint32_t rm = mpm_call(c, 0x088118ACu, psp_l32(0x08A78A28u));   // the room (0x08811A58): +0x1D3 customize allowed
    sn.cus = !sm_gp(rm) || psp_l8(rm + 0x1D3) != 0;
    int ls = sm_new() && fit && sn.me >= 0 ? sm_style() : 0;
    if (!fit) for (int r = 0; r < 4; r++) sn.sty[r] = 0;   // the same rows on every machine: all keep the original menu
    else { uint8_t d[1] = {(uint8_t)ls}; nc_send(2, d); }
    printf("sel81: red: seleccion de personajes, fila local %d, filas 0x%X, personalizar %s, menu local %s%s\n", sn.me, act, sn.cus ? "si" : "no", ls == 2 ? "Sparking" : ls == 1 ? "BT3" : "original", sn.com && fit ? " (filas COM: las eligen los humanos)" : !fit ? " (equipos no soportados: original)" : "");
    if (!ls) return;
    sm.ret = false;
    if (!sm_begin(w, drv)) return;
    mc = McState(); mc.t0 = sm_now; mc.lock = 3; mc.go = -1; mc.k = std::max(0, sn_side(sn.me));
    sm_show(mc.k);
    mz.on = mz.done = false; mz.xt = -1;
    if (ls == 2 && sn.me == 0) mz_open(c);   // Sparking: the host chooses the map first, as in local
    if (ls == 1) { sm.vis[sm.s[mc.k].team] = mc.k; sn.lk = 3; }   // BT3: the host's map phase comes after the characters
    sm_mask(w, true);
}
static void sn_map_send(int m, int song, int tsel, int sz0, int sz1) {   // host: map, song, time, senzu (command 4), once
    if (sn.msent) return;
    int sc = psp_song_code(song);
    uint8_t d[8] = {(uint8_t)(m >> 8 & 15), (uint8_t)(m >> 4 & 15), (uint8_t)(m & 15), (uint8_t)(sc & 15), (uint8_t)(tsel & 15), (uint8_t)(sz0 & 15), (uint8_t)(sz1 & 15), (uint8_t)(sc >> 4 & 15)};
    nc_send(4, d);
    sn.msent = true;
    printf("sel81: red: mapa enviado en el cuadro %u: mapa %d, cancion %d, tiempo %d, senzu %d %d\n", sn.f, m, song, tsel, sz0, sz1);
}
static void sn_mz_send() { sn_map_send(mz_map(), mz.song, mz.tsel, mz.sz[0], mz.sz[1]); }
static void sn_apply_map(const SnCmd& m) {
    if (m.k != 0 || sn.map) { printf("sel81: red: mapa del jugador %d ignorado (cuadro %u)\n", m.k + 1, sn.f); return; }
    int st = m.d[0] << 8 | m.d[1] << 4 | m.d[2];
    if (st > st_get().n) st = st_get().n;
    uint32_t b = mp_blk();
    psp_s32(b, (uint32_t)st); psp_s32(b + 4, (uint32_t)psp_song_code(psp_song_index(m.d[3] | m.d[7] << 4))); psp_s32(b + 8, m.d[4] % 5u); psp_s32(b + 0xC, m.d[5] % 5u); psp_s32(b + 0x10, m.d[6] % 5u);
    sn.map = true; sn.mapv = st;
    printf("sel81: red: mapa aplicado en el cuadro %u: mapa %d%s, cancion %d, tiempo %d, senzu %d %d\n", sn.f, st, st == st_get().n ? " (Random)" : "", m.d[3], m.d[4], m.d[5], m.d[6]);
}
static void sn_stage(Ctx& c, uint32_t w) {   // every machine: the host's cursor reached the stage page (state 7) -> its confirm (0x08AB5BAC) with the map
    uint32_t h = sm_cu(w, 0);
    if (!sn.map || sn.mdone || !sm_gp(h) || psp_l32(h + 0x78) != 7 || psp_l32(h + 0x7C) != 7) return;
    uint32_t vt = psp_l32(w + 0x40);
    psp_s32(h + 0x8C + 4 * 7, (uint32_t)sn.mapv);
    mpm_call(c, psp_l32(vt + 0xCC), w + (uint32_t)(int16_t)psp_l16(vt + 0xC8), 0, h);
    if ((int)psp_l32(h + 0x7C) != 7) {
        sn.mdone = true;
        printf("sel81: red: escenario confirmado por comando en el cuadro %u (intentos %d)\n", sn.f, sn.mtry + 1);
        if (sm.on && sm.w == w && sm_style() == 2) { mc.go = sm_now; mc.gv = psp_l32(0x08A78E14u); mc.d3 = sc_ready(); sm.on = false; }   // the battle loads: the local Sparking hold (zoom to the face, glow)
        else if (sm.w == w && sn.me >= 0 && sn.sty[sn.me] == 1) {   // BT3: fl_vs with the map (the host started it at his confirm)
            if (!mp.xk) { sm.on = false; mp_open(c, h); mp.go = sn.mapv; mp.xk = MP_X_VS; mp.xt = sm_now; sm_trim(0, "VS"); }
            mp.on = false;
        }
    }
    else if (sn.mtry++ == 0) printf("sel81: red: la pagina de escenario aun no acepta (cuadro %u)\n", sn.f);
}
static void sn_apply(Ctx& c, const SnCmd& m) {
    uint32_t w = sn.w, q = sm_cu(w, m.k);
    int r = m.k, pos = m.d[0] << 8 | m.d[1] << 4 | m.d[2];
    int st = sm_gp(q) ? (int)psp_l32(q + 0x78) : -9, nx = sm_gp(q) ? (int)psp_l32(q + 0x7C) : -9;
    if (!sm_gp(q) || (int)psp_l32(q + 0x80) != r || st != nx || nx < 1 || nx > 4 || pos >= sm_cells() || sm_random(pos)) {
        printf("sel81: red: eleccion de la fila %d ignorada (estado %d/%d, casilla %d, cuadro %u)\n", r, st, nx, pos, sn.f);
        return;
    }
    SmSide s;
    s.row = r; s.st = SM_DONE; s.pos = pos; s.form = m.d[3]; s.col = m.d[4]; s.dmg = m.d[5]; s.cus = sn.cus ? m.d[6] & 3 : 0;
    if (s.form >= sm_cell(pos).n) s.form = 0;
    sn_wr = true; sm_write_d(c, s); sn_wr = false;
    int k = sn_side(r);
    if (sm.on && sm.w == w && k >= 0 && k != mc.k) { SmSide& d = sm.s[k]; d.pos = s.pos; d.form = s.form; d.col = s.col; d.dmg = s.dmg; d.cus = s.cus; d.st = SM_DONE; }
    uint32_t vt = psp_l32(w + 0x40);
    psp_s32(q + 0x78, 4); psp_s32(q + 0x7C, 4); psp_s32(q + 0x8C + 4 * 4, (uint32_t)s.cus);
    mpm_call(c, psp_l32(vt + 0xCC), w + (uint32_t)(int16_t)psp_l16(vt + 0xC8), 0, q);   // state 4 confirm (0x08AB55A4): ready byte, room
    const RosterCell& cl = sm_cell(pos);
    printf("sel81: red: fila %d lista por comando en el cuadro %u: menu %d, forma %d, color %d, danado %d, personalizar %d, estado siguiente %d\n", r, sn.f, cl.ids[s.form], s.form, s.col, s.dmg, s.cus, (int)psp_l32(q + 0x7C));
}
static void sn_exit(Ctx& c, int r) {   // the original back + "yes" (0x08AB4F68, 0x08AB6FD4 phase 3): cursor -1 everywhere; the player himself leaves the room
    uint32_t w = sn.w, q = sm_cu(w, r);
    if (sm_gp(q)) psp_s32(q + 0x7C, 0xFFFFFFFFu);
    printf("sel81: red: el jugador %d sale de la sala (cuadro %u, local %d, salida W+0x310 %d)\n", r + 1, sn.f, sn.me, (int)psp_l32(w + 0x310));
    if (r != sn.me) return;
    sn_xw = w;
    for (uint32_t o : {0x2A8u, 0x2ACu, 0x2B0u}) { uint32_t g = psp_l32(w + o); if (sm_gp(g)) mpm_call(c, 0x089D161Cu, g); }
    psp_s8(w + 0x31C + 8, 1);   // timer paused
    psp_s32(w + 0x310, 1);   // exit code read by [vt] 0x08AB3960
    sn.ex = false; sn.gone = true;   // the port's menu stays on screen, without input, until the select closes
    mpm_call(c, 0x089D161Cu, w);
}
static void sn_ex_input(Ctx& c, const SmSide& d) {   // local only; "yes" goes as command 5
    uint32_t pad = 0x08B4E990u + 0x58u * (uint32_t)d.pad, edge = psp_l32(pad + 0x30), rep = psp_l32(pad + 0x34);
    if (sm_now - sn.ext < 3) return;
    if (rep & 0xF) { sn.exy ^= 1; mpm_sfx(c, 2, 5); }
    else if (edge & psp_l32(0x08A793D0u)) { sn.ex = false; mpm_sfx(c, 1, 0); sn.lk = mc.lock = 3; }
    else if (edge & psp_l32(0x08A793D4u)) {
        sn.ex = false; sn.lk = mc.lock = 3;
        if (sn.exy) { mpm_sfx(c, 1, 0); return; }
        mpm_sfx(c, 1, 6);
        uint8_t m[1] = {0};
        nc_send(5, m);
        sn.gone = true;
        printf("sel81: red: salida de la sala enviada (cuadro %u)\n", sn.f);
    }
}
static void sn_log_rows(uint32_t w) {
    for (int r = 0; r < 4; r++) {
        uint32_t q = sm_cu(w, r);
        if (!sm_gp(q)) continue;
        uint32_t row = sm_row(w, r);
        int v[8] = {(int)psp_l32(q + 0x78), (int)psp_l32(q + 0x7C), (int)psp_l32(w + 0x2F8 + 4 * r), (int)psp_l8(w + 0x308 + r), (int)psp_l32(q + 0x80), (int)psp_l32(q + 0x88), (int)psp_l32(row + 0x44), (int)psp_l32(row + 0x4C)};
        if (!memcmp(v, sn.ls[r], sizeof v)) continue;
        memcpy(sn.ls[r], v, sizeof v);
        if (sn.logs++ < 400) printf("sel81: red: fila %d estado %d (siguiente %d), fase %d, lista %d, mando %d/%d, activa %d, com %d, cuadro %u\n", r, v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], sn.f);
    }
}
static void sn_leave(Ctx& c, uint32_t w) {   // host: the game's stage select takes the screen (the port's map select comes later)
    sm.on = false; sn.hide = true;
    sm_mask(w, false);
    uint32_t g = sm_page(w, SP_GRID);
    if (sm_gp(g) && (int)psp_l32(g + 0x48) != -1) mpm_call(c, 0x089D161Cu, g);
    printf("sel81: red: el anfitrion pasa a la seleccion de escenario del juego (cuadro %u)\n", sn.f);
}
static void sn_pd_send() {   // net PD: my team's members (command 8) before my choice; every machine fills the benches at the same frame
    int own = sn_side(sn.me);
    if (!sm_pdm || own < 0) return;
    int t = sm.s[own].team & 1;
    const SmPd& P = sm_pt[t];
    if (P.n) sm_pd_put(sm.s[own], P.m[0]);
    for (int i = 0; i < P.n; i++) {
        const SmSide& m = P.m[i];
        bool rd = sm_random(m.pos) && m.rp >= 0;
        const RosterCell& cl = sm_cell(rd ? m.rp : m.pos);
        int f = rd ? m.rf : m.form, mi = cl.ids[f < cl.n ? f : 0], sys = std::max(0, s3d_sys_of_menu(mi)), col = rd ? 0 : m.col;
        uint8_t d[10] = {(uint8_t)t, (uint8_t)i, (uint8_t)P.n, (uint8_t)(sys >> 8 & 15), (uint8_t)(sys >> 4 & 15), (uint8_t)(sys & 15), (uint8_t)(col & 15), (uint8_t)(mi >> 8 & 15), (uint8_t)(mi >> 4 & 15), (uint8_t)(mi & 15)};
        nc_send(8, d);
    }
    printf("sel81: red: pd: equipo %d de %d miembros enviado en el cuadro %u\n", t, P.n, sn.f);
}
static int sn_okp = 0;   // net PD: one confirm press into the own lockstep buttons (the room's OK after the team was closed)
static bool sn_all_ok(uint32_t w, int me) {   // my row waits on the overview's "¿OK?" and every other human row has chosen (waiting or already confirmed)
    for (int r = 0; r < 4; r++) {
        uint32_t q = sm_cu(w, r), row = sm_row(w, r);
        if (!psp_l32(row + 0x44) || psp_l32(row + 0x4C)) continue;
        if (!sm_gp(q)) return false;
        int st = (int)psp_l32(q + 0x78), nx = (int)psp_l32(q + 0x7C);
        if (r == me) { if (st != 5 || nx != 5 || (int)psp_l32(q + 0x8C + 4 * 5) != 4) return false; }
        else if (!(st == 5 && (nx == 5 || nx == -1)) && !(st == -1 && nx == -1)) return false;
    }
    return true;
}
static void sn_send_all(bool room) {   // my COM rows first (once), then my own row: the game starts the room when the humans are ready
    sn_pd_send();
    for (int i = 0; i <= sm.n; i++) {
        int k = i < sm.n ? sm.ord[i] : sn_side(sn.me);
        if (k < 0 || !sn_mine(k) || sm.s[k].st != SM_DONE) continue;
        SmSide& d = sm.s[k];
        bool com = !d.human;
        if (com != (i < sm.n) || (com && (sn.csent >> d.row & 1))) continue;
        bool rd = sm_random(d.pos) && d.rp >= 0;   // Random is drawn here: the other machines get the fighter
        int pos = rd ? d.rp : d.pos, f = rd ? d.rf : d.form;
        uint8_t m[8] = {(uint8_t)d.row, (uint8_t)(pos >> 8 & 15), (uint8_t)(pos >> 4 & 15), (uint8_t)(pos & 15), (uint8_t)(f & 15), (uint8_t)(rd ? 0 : d.col & 15), (uint8_t)(rd ? 0 : d.dmg & 15), (uint8_t)(sn.cus ? d.cus & 3 : 0)};
        if (com) { nc_send(6, m); sn.csent |= 1 << d.row; }
        else nc_send(3, m + 1);
        printf("sel81: red: eleccion enviada en el cuadro %u: fila %d (%s), casilla %d, forma %d, color %d, danado %d, personalizar %d\n", sn.f, d.row, com ? "COM" : "local", pos, f, m[5], m[6], m[7]);
    }
    sn.sent = true; sn.room = room;
}
static void sn_frame(Ctx& c, uint32_t w, uint32_t drv) {   // once per lockstep frame, from the dispatch of row 0's cursor
    int d0 = (int)psp_l32(drv + 0x78), n0 = (int)psp_l32(drv + 0x7C);
    if (sn.on && sn.w == w && n0 == 0) sn_end("vuelta a la pantalla de equipos", w);
    if (!sn.on || sn.w != w) { if (d0 == 1 && n0 == 1 && w != sn_xw) sn_begin(c, w, drv); if (!sn.on || sn.w != w) return; }
    sn.f++;
    std::vector<SnCmd> cq;
    cq.swap(sn.q);
    for (const SnCmd& m : cq) { if (!sn.on) break; if (m.t == 4) sn_apply_map(m); else if (m.t == 5) sn_exit(c, m.k); else sn_apply(c, m); }
    if (!sn.on || sn.w != w || sn.gone) return;
    if (sn.aout) {   // the rows only passed through -1 (time up): the host is on the stage page after all
        int hq = (int)psp_l32(sm_cu(w, 0) + 0x7C);
        if (hq >= 7 && hq <= 11) {
            sn.aout = false; sn.mdone = false;
            printf("sel81: red: el anfitrion llega al escenario tras salir las filas (cuadro %u, mapa %s)\n", sn.f, sn.map ? "ya aplicado" : sn.msent ? "enviado" : "sin elegir");
            if (sn.me == 0 && !sn.msent && sn.sty[0] == 1 && sm.w == w) { sm.on = false; sn.mph = true; mp_open(c, sm_cu(w, 0)); }
        }
    }
    sn_stage(c, w);
    sn_log_rows(w);
    if (sn.f == 600) for (int r = 0; r < 4; r++) if (sn.sty[r] < 0) printf("aviso: red: el jugador %d no anuncio su menu (version distinta?)\n", r + 1);
    if (sn.mph) {   // BT3 host: his map phase at the stage page, the map goes by command
        mz_help_sync(c);
        int hn = (int)psp_l32(sm_cu(w, 0) + 0x7C);
        if (hn < 7 || hn > 11) {
            if (mp.on && !sn.msent) { int b = (int)psp_l32(mp_blk()); mp.bgp = -1; mp.bg = b; mp.fade = 1; mp.go = b; mp.xk = MP_X_VS; mp.xt = sm_now; printf("sel81: red: tiempo agotado en la fase de mapa (estado %d, cuadro %u), mapa %d\n", hn, sn.f, b); }
            mp.on = false; sn.mph = false;
            mz_help_sync(c);
        }
        else if (mp.on && !mp.xk) mp_input(c);
        return;
    }
    int own = sm.on && sm.w == w && sn.me >= 0 ? sn_side(sn.me) : -1;
    if (own < 0) return;
    {   // the active slot: mine until done, then each of my COM rows (the map select resets mc)
        int k = sm_cur();
        if (k < 0) k = own;
        if (k != mc.k) { if (sm_style() == 2 && mc.k >= 0 && mc.k < sm.n) mc_set(k, 1); else { mc.k = k; sm_show(k); } sn.lk = 3; }
        if (sm_style() == 1) sm_handover();
    }
    SmSide& d = sm.s[mc.k];
    SmSide& me = sm.s[own];
    int qn = (int)psp_l32(sm_cu(w, sn.me) + 0x7C);
    bool port = qn >= 1 && qn <= 4;
    mz_help_sync(c);
    if (qn >= 7 && qn <= 11 && sn.me == 0 && !sn.msent) {
        if (sm_style() == 1) { sm.on = false; sn.mph = true; mp_open(c, sm_cu(w, 0)); printf("sel81: red: el anfitrion abre la fase de mapa BT3 (cuadro %u)\n", sn.f); }
        else sn_leave(c, w);   // no map from the port: the game's stage select
        return;
    }
    if (mz.on) {
        if (port) { mz_input(c); if (mz.xt >= 0 || mz.done) sn_mz_send(); }
        else { mz.on = false; sn_mz_send(); }   // time up while on the map: the one in sight
        if (mz.on) return;
    }
    if (sn.sent) {
        if (!port) {
            sn.room = true;
            static uint32_t okl = 0;
            if (sm_pdm && !sn.gone && sn_all_ok(w, sn.me) && sn.f - okl >= 30) {   // PD: the team is closed with Start / FIN, the room's OK goes by itself
                sn_okp = 1; okl = sn.f;
                static int logs = 0;
                if (logs++ < 6) printf("sel81: red: pd: confirmacion de la sala enviada (cuadro %u, estado %d)\n", sn.f, qn);
            }
        }
        else if (sn.room && sm_pdm) {   // PD: back on my team (Sparking slots, BT3 strip on FIN)
            SmPd& P = sm_pt[me.team & 1];
            sn.sent = sn.room = sn.pdgo = false; me.st = SM_DONE; mc.lock = 3; sn.lk = 3;
            if (sm_style() == 1) { P.fin = false; P.cur = 5; P.t = P.fon = sm_now; }
            sm_pd_show(c, own);
            printf("sel81: red: pd: vuelve de la sala a su equipo (cuadro %u)\n", sn.f);
        }
        else if (sn.room) { SmSide o = me; sn.sent = sn.room = false; me.st = sm_back_st(me); mc.lock = 3; sn.lk = 3; if (sm_style() == 1) sm_ev(own, o, false); printf("sel81: red: vuelve de la sala a elegir (cuadro %u)\n", sn.f); }
        return;
    }
    if (!port) {   // time up: every slot of mine as it is
        sn.ex = false;
        for (int k = 0; k < sm.n; k++) {
            SmSide& e = sm.s[k];
            if (!sn_mine(k) || e.st == SM_DONE) continue;
            SmSide o = e;
            if (sm_random(e.pos) && e.rp < 0) sm_rdraw(e, sm_cells());
            e.st = SM_DONE;
            if (sm_style() == 1) sm_ev(k, o, false);
        }
        if (sm_pdm) for (int k = 0; k < sm.n; k++) {   // PD: the team as built; an empty one gets the reel's fighter
            SmSide& e = sm.s[k];
            if (!sn_mine(k)) continue;
            SmPd& P = sm_pt[e.team & 1];
            if (!P.n) { P.m[0] = e; P.n = 1; }
            P.fin = true; e.st = SM_DONE; sm_pd_put(e, P.m[0]);
        }
        printf("sel81: red: el juego cerro la eleccion local (estado %d, cuadro %u)\n", qn, sn.f);
        sn_send_all(true);
        return;
    }
    if (sn.ex) { sn_ex_input(c, d); return; }
    if (sm_style() == 2) mc_input_v(c);
    else {
        uint32_t pad = 0x08B4E990u + 0x58u * (uint32_t)d.pad, km = psp_l32(0x08A793D4u) | psp_l32(0x08A793D0u);
        if (sn.lk && (--sn.lk > 0 || ((psp_l32(pad + 0x2C) | psp_l32(pad + 0x30)) & km))) sn.lk = std::max(sn.lk, 1);   // the key that ended the last step must be gone first
        else sm_input(c, mc.k);
    }
    if (sm_pdm && sm_style() == 2) { if (!sn.pdgo) return; sn.pdgo = false; }
    else if (sm_cur() >= 0) return;
    sn_send_all(false);
}
static bool sn_all_out(uint32_t w) {   // every human row's cursor left for the battle (-1): a select without stage page (Survival)
    int n = 0;
    for (int r = 0; r < 4; r++) {
        uint32_t q = sm_cu(w, r), row = sm_row(w, r);
        if (!psp_l32(row + 0x44) || psp_l32(row + 0x4C)) continue;
        if (!sm_gp(q) || (int)psp_l32(q + 0x78) != -1 || (int)psp_l32(q + 0x7C) != -1) return false;
        n++;
    }
    return n > 0;
}
// original select: Start on the grid (state 1) or the form (2) takes the fighter without opening the colour: his voice (item 79)
static void sm_orig(Ctx& c, void (*orig)(Ctx&)) {
    uint32_t o = c.r[4], w = psp_l32(o + 0x12C);
    int st = (int)psp_l32(o + 0x78), nx = (int)psp_l32(o + 0x7C), f = (int)psp_l32(o + 0x88), p = (int)psp_l32(o + 0x80);
    bool sk = (st == 1 || st == 2) && st == nx && p >= 0 && p < 4 && f >= 0 && f < 4 && sm_gp(w) && (psp_l32(0x08B4E990u + 0x58u * (uint32_t)p + 0x30) & 0x1000u);
    orig(c);
    if (!sk) return;
    int n2 = (int)psp_l32(o + 0x7C), f2 = (int)psp_l32(o + 0x88);
    int s = n2 != st || f2 != f ? s3d_sys_of_menu((int)(psp_l32(psp_l32(o + 0x68) + 0x1B4u + 0x18u * (uint32_t)f + 4) & 0xFF)) : -1;
    static int logs = 0;
    if (logs < 12) { logs++; printf("seleccion: Start en el estado %d (siguiente %d, luchador %d -> %d): voz del personaje %d\n", st, n2, f, f2, s); }
    if (s >= 0) sv_req = s;
}
static void sn_cursor(Ctx& c, void (*orig)(Ctx&)) {
    uint32_t o = c.r[4], w = psp_l32(o + 0x12C);
    static uint32_t ao_f = 0xFFFFFFFFu;   // all rows out for 3 frames (a free battle passes one frame through -1 on its way to the stage page)
    bool ao = sn.on && sn.w == w && !sn.mdone && !sn.gone && o == sm_cu(w, 0) && sn_all_out(w);
    if (!ao) { if (o == sm_cu(w, 0)) ao_f = 0xFFFFFFFFu; }
    else if (ao_f == 0xFFFFFFFFu) ao_f = sn.f;
    if (ao && (sn.f - ao_f >= 3 || !pl_net())) {   // the battle starts without a stage confirm: the pages stay hidden as after one
        sn.mdone = true; sn.aout = true; ao_f = 0xFFFFFFFFu;
        printf("sel81: red: todas las filas salen a la batalla sin escenario en el cuadro %u: paginas ocultas\n", sn.f);
        if (sm.on && sm.w == w && sm_style() == 2) { mc.go = sm_now; mc.gv = psp_l32(0x08A78E14u); mc.d3 = sc_ready(); }
        if (sm.on && sm.w == w) sm.on = false;
    }
    if (!pl_net()) { if (sn.on && !sn.mdone) sn_end("sin el lockstep del port", w); sm_orig(c, orig); return; }   // after the stage confirm the lockstep ends while the battle loads: the pages stay hidden
    uint32_t drv = sm_cu(w, 0);
    if (o == drv) sn_frame(c, w, drv);
    int r = (int)psp_l32(o + 0x80), st = (int)psp_l32(o + 0x78), nx = (int)psp_l32(o + 0x7C);
    if (sn.on && sn.w == w && st == nx && nx >= 1 && nx <= 4 && r >= 0 && r < 4 && sn.sty[r] != 0) return;   // held: its choice comes by command
    if (sn.on && sn.w == w && st == nx && nx >= 7 && nx <= 11 && r == 0 && (sn.map || sn.sty[0] == 1)) return;   // the host's stage: confirmed by command (sn_stage); BT3 host: his map phase decides
    sm_orig(c, orig);
}
static void sn_tick() {   // local, every vblank: the select stopped drawing (battle load) -> its textures go
    if (!sn.on || !sn.drawn) return;
    uint32_t vb = psp_l32(0x08A78E14u);
    if (vb - sm_seen <= 4 || vb - sn.hv <= 4) return;   // the menu or its battle hold still on screen
    sn.drawn = false;
    if (sm.on && sm.w == sn.w) sm.on = false;
    sm_release("red: el selector ya no se dibuja"); sm_hold = true;
}
// a new select page: nothing of the previous select (its battle hold, hidden pages, map phase, cursor) may outlive it
static void sm_page_new() {
    printf("sel81: pagina nueva: antes activo %d, oculto %d, retenido %d, espera de batalla %d, fase de mapa %d/%d, mapas Sparking %d/%d, vuelta %d, ultimo %d, selector 0x%08X, W 0x%08X\n",
           (int)sm.on, (int)sm_masked, (int)sm_hold, (int)(mc.go >= 0), (int)mp.on, (int)mp.leave, (int)mz.on, (int)mz.done, (int)sm.ret, sm.last, sm.drv, sm.w);
    sm.on = false; sm.w = 0; sm.drv = 0; sm.last = -1; sm.ret = false;
    sm_masked = false; sm_hold = false; mc.go = -1;
    mp = SmMap(); mz.on = mz.done = false; mz.xt = -1;
}
static void sm_cursor(Ctx& c, void (*orig)(Ctx&)) {
    uint32_t o = c.r[4], w = psp_l32(o + 0x12C);
    if (sm_gp(w) && sm_net_w(w)) { sn_cursor(c, orig); return; }
    if (sn.on) sn_end("otra pantalla");
    int st = (int)psp_l32(o + 0x78);
    if (sm.on && (w != sm.w || !sm_gp(w))) sm.on = false;
    if (sm.on && st >= 1 && st <= 5) {
        if (o == sm.drv) mz_help_sync(c);
        if (o == sm.drv && mz.on) { mz_input(c); return; }
        if (o == sm.drv) {
            if (sm.hide > 0) {   // the game's character pages leave (0x089D161C) but the grid, whose draw becomes the port's select
                sm.hide--;
                for (int i = 1; i < 6; i++) { uint32_t q = sm_page(sm.w, SP_GRID + i); if (sm_gp(q) && (int)psp_l32(q + 0x48) != -1 && (int)psp_l32(q + 0x48) != 2) mpm_call(c, 0x089D161Cu, q); }
            }
            if (gen_run) return;   // renders being generated behind the progress panel
            if (sm_style() == 2) { mc_input_v(c); if (sm_probe_on()) sm_probe(o); return; }
            int k0 = -1;
            bool turn[4];   // decided before any input: a confirm that ends J1's turn is not read again by the next slot
            for (int k = 0; k < sm.n; k++) turn[k] = sm_act(k);
            for (int k = 0; k < sm.n && sm.on; k++) if (turn[k]) { if (k0 < 0) k0 = k; sm_input(c, k); }
            bool all = sm.on;
            for (int k = 0; k < sm.n; k++) if (!sm_fin(k)) all = false;
            if (all) sm_finish(c);
            else if (sm.on) { sm_handover(); if (k0 >= 0 && !sm.s[k0].human && sm.shown != k0) sm_show(k0); }
            if (sm_probe_on()) sm_probe(o);
        }
        return;
    }
    if (!sm.on && mp_cursor(c)) { if (sm_probe_on()) sm_probe(o); return; }
    sm_orig(c, orig);
    if (sm_probe_on()) sm_probe(o);
    if (sm_gp(w) && !sm.on && o == sm_cu(w, 0)) {
        int rows[2][2], cnt[2];
        int s0 = (int)psp_l32(o + 0x78);
        uint32_t vb = psp_l32(0x08A78E14u);
        if (sm_go_o && (o != sm_go_o || s0 >= 0 || vb - sm_go_vb > 30)) sm_go_o = 0;
        if (sm_go_o) sm_go_vb = vb;
        bool list = sm_surv(w) && s0 < 0 && !sm_go_o;   // Battle 100's mission list (cursor -1) stays the game's; after the start the pages stay masked
        static bool ll = false;
        if (sm_surv(w) && s0 < 0 && list != ll) { ll = list; printf("sel81: cursor -1: %s\n", list ? "lista de batallas, paginas originales visibles" : "empieza la batalla, paginas ocultas"); }
        sm_mask(w, sm_new() && sm_vt_ok(w) && sm_rows(w, rows, cnt) && !list);
    }
    if (!sm_gp(w) || sm.on || !sm_new() || !sm_vt_ok(w)) return;
    bool stale = sm.w == w && sm.drv && sm.drv != sm_cu(w, 0) && sm.drv != sm_cu(w, 1) && sm.drv != sm_cu(w, 2) && sm.drv != sm_cu(w, 3);
    if (stale) printf("sel81: el selector 0x%08X de una seleccion anterior ya no esta en W 0x%08X (nueva pagina en la misma direccion): se empieza de cero\n", sm.drv, w);
    if (sm.w != w || stale) { sm.w = w; sm.drv = 0; sm.last = -1; sm.ret = false; }
    uint32_t mc = sm.drv ? sm.drv : sm_cu(w, 0);
    int now = (int)psp_l32(o + 0x78);
    if (o == mc) {
        if (sm.last >= 6 && now == 5) sm.ret = true;
        if (now == 0) sm.ret = false;
        sm.last = now;
        if (now == 5 && sm.ret) {   // back from the stage select: the character page of J1's row opens again
            uint32_t vt = psp_l32(w + 0x40);
            int r = -1;
            for (int q = 0; q < 4 && r < 0; q++) if (psp_l32(sm_row(w, q) + 0x44)) r = q;
            if (lmp_cfg_on && lmp_cfg_n > 0) r = lmp_cfg_slot[0];
            psp_s32(o + 0x8C + 4 * 5, (uint32_t)(r < 0 ? 0 : r));
            printf("sel81: atras desde la seleccion de mapa: abre la fila %d\n", r);
            mpm_call(c, psp_l32(vt + 0xCC), w + (uint32_t)(int16_t)psp_l16(vt + 0xC8), 0, o);
            return;
        }
    }
    if (now == 1 && sm_begin(w, o)) { ::mc.go = -1; bm_pick(c); for (int k = 0; k < sm.n; k++) sm_write(c, k); sm_show(0); mz.on = mz.done = false; if (sm_style() == 2) { if (sm_surv(w)) { ::mc = McState(); ::mc.t0 = sm_now; ::mc.lock = 3; } else mz_open(c); } }
}

// ---- drawing (GE sprites in the menu's 2D list, in place of the grid page's draw 0x089F9F34): pieces games/ttt/select_bt3, renders, texts
bool psp_sel_small(int menu, std::vector<uint32_t>& px, int* w, int* h);
bool psp_sel_map_big(int map, std::vector<uint32_t>& px, int* w, int* h);
int psp_form_row(int menu);
std::string psp_assets_dir();
std::string psp_shared_rel(const std::string& legacy);
std::string psp_shared_file(const std::string& rel);
struct SmImg { int st = 0; std::vector<uint32_t> px; int w = 0, h = 0; BhTex t{0, 0, 0}; uint32_t use = 0; bool big = false; };
static std::map<std::string, SmImg> sm_img;
static std::mutex sm_mx;
static std::condition_variable sm_cv;
static std::deque<std::pair<std::string, std::function<bool(std::vector<uint32_t>&, int*, int*)>>> sm_q;
static uint32_t sm_frame = 0;
static bool sm_lk = false;   // sm_mx held by the game thread (sm_get): a release asked from inside does not lock again
static const uint32_t SM_BUDGET_KB = 12 * 1024;
static uint32_t sm_kb_of(const SmImg& e) { return e.st == 3 && e.t.a ? (uint32_t)(e.t.w * e.t.h * 4) / 1024 : 0; }
// uploaded images not drawn in the last frames go back to the pool, oldest first, until the rest fits in keep_kb (pieces stay: 0 = all)
static void sm_trim_locked(uint32_t keep_kb, const char* why) {
    uint32_t tot = 0, freed = 0; int n = 0;
    for (auto& e : sm_img) tot += sm_kb_of(e.second);
    while (tot > keep_kb) {
        auto old = sm_img.end();
        for (auto it = sm_img.begin(); it != sm_img.end(); ++it) if (sm_kb_of(it->second) && it->second.use + 1 < sm_frame && it->first.compare(0, 2, "p:") && (old == sm_img.end() || it->second.use < old->second.use)) old = it;
        if (old == sm_img.end()) break;
        uint32_t k = sm_kb_of(old->second);
        psp_free(old->second.t.a); sm_img.erase(old);
        tot -= k; freed += k; n++;
    }
    static int logs = 0;
    if (n && logs++ < 30) printf("sel81: %d texturas sin uso devueltas (%u KB, %s), quedan %u KB\n", n, freed, why, tot);
}
static void sm_trim(uint32_t keep_kb, const char* why) { std::lock_guard<std::mutex> g(sm_mx); sm_trim_locked(keep_kb, why); }
static void sm_worker() {
    for (;;) {
        std::pair<std::string, std::function<bool(std::vector<uint32_t>&, int*, int*)>> j;
        { std::unique_lock<std::mutex> g(sm_mx); sm_cv.wait(g, [] { return !sm_q.empty(); }); j = std::move(sm_q.front()); sm_q.pop_front(); }
        std::vector<uint32_t> px; int w = 0, h = 0;
        bool ok = j.second(px, &w, &h) && w > 1 && h > 1 && px.size() >= (size_t)w * h;
        while (ok && (w > 1024 || h > 1024)) {   // oversized art: halved until it fits a texture
            int W = w / 2, H = h / 2;
            std::vector<uint32_t> o((size_t)W * H);
            for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
                uint32_t s4[4] = {px[(size_t)(2 * y) * w + 2 * x], px[(size_t)(2 * y) * w + 2 * x + 1], px[(size_t)(2 * y + 1) * w + 2 * x], px[(size_t)(2 * y + 1) * w + 2 * x + 1]}, r = 0;
                for (int ch = 0; ch < 32; ch += 8) { uint32_t t = 0; for (uint32_t v : s4) t += v >> ch & 255; r |= (t + 2) / 4 << ch; }
                o[(size_t)y * W + x] = r;
            }
            printf("sel81: %s de %dx%d reducida a %dx%d\n", j.first.c_str(), w, h, W, H);
            px.swap(o); w = W; h = H;
        }
        std::lock_guard<std::mutex> g(sm_mx);
        SmImg& e = sm_img[j.first];
        if (ok) { e.px.swap(px); e.w = w; e.h = h; e.st = 2; } else e.st = 4;
    }
}
static bool sm_menu_live();
static bool sm_upload(SmImg& e) {
    int W = 1, H = 1;
    while (W < e.w) W <<= 1;
    while (H < e.h) H <<= 1;
    e.t.a = psp_alloc_try((uint32_t)(W * H * 4));   // no room now: the image stays decoded and is tried again
    if (!e.t.a && sm_menu_live()) { bh_menu_free(); e.t.a = psp_alloc_try((uint32_t)(W * H * 4)); }   // the last battle's HUD holds the pool
    if (!e.t.a) { static int logs = 0; if (logs++ < 12) printf("sel81: sin sitio para una textura de %d KB, se reintenta\n", W * H * 4 / 1024); return false; }
    e.t.w = W; e.t.h = H; e.t.ow = e.w; e.t.oh = e.h;
    memset(psp_p(e.t.a), 0, (size_t)W * H * 4);
    for (int y = 0; y < e.h; y++) memcpy(psp_p(e.t.a + (uint32_t)(y * W * 4)), e.px.data() + (size_t)y * e.w, (size_t)e.w * 4);
    std::vector<uint32_t>().swap(e.px);
    e.st = 3;
    return true;
}
// an image by key, loaded in the worker the first time; nullptr until it is ready. Big renders: the 6 most recent stay
static const BhTex* sm_get(const std::string& key, std::function<bool(std::vector<uint32_t>&, int*, int*)> load, bool big = false) {
    static bool started = false;
    if (!started) { started = true; std::thread(sm_worker).detach(); psp_on_low = sm_low_mem; }
    std::lock_guard<std::mutex> g(sm_mx);
    struct Lk { Lk() { sm_lk = true; } ~Lk() { sm_lk = false; } } lk;
    if (sm_hold) return nullptr;
    SmImg& e = sm_img[key];
    e.use = sm_frame; e.big = big;
    if (e.st == 0) { e.st = 1; sm_q.emplace_back(key, std::move(load)); sm_cv.notify_one(); return nullptr; }
    if (e.st == 2) {
        if (big) {
            int n = 0; std::map<std::string, SmImg>::iterator old = sm_img.end();
            for (auto it = sm_img.begin(); it != sm_img.end(); ++it) if (it->second.big && it->second.st == 3) { n++; if (old == sm_img.end() || it->second.use < old->second.use) old = it; }
            if (n >= 6 && old != sm_img.end() && old->second.use != sm_frame) { psp_free(old->second.t.a); sm_img.erase(old); }
        }
        sm_trim_locked(SM_BUDGET_KB, "tope del selector");
        SmImg& f = sm_img[key];
        return sm_upload(f) ? &f.t : nullptr;
    }
    return e.st == 3 ? &e.t : nullptr;
}
// the select's textures live in the port pool, taken from the game's reserve: they go back before the battle needs it (a full
// reserve made the battle's blocks run past 0x0E000000 into the volatile zone: no SFX, broken pause; s166)
static void sm_release(const char* why) {
    uint32_t kb = 0; int n = 0;
    {
        std::unique_lock<std::mutex> g(sm_mx, std::defer_lock);
        if (!sm_lk) g.lock();
        for (auto it = sm_img.begin(); it != sm_img.end();) {
            if (it->second.st == 3 && it->second.t.a) { kb += (uint32_t)(it->second.t.w * it->second.t.h * 4) / 1024; psp_free(it->second.t.a); n++; it = sm_img.erase(it); }
            else ++it;
        }
    }
    for (auto& e : sm_tx) if (e.second.a) { kb += (uint32_t)(e.second.w * e.second.h * 4) / 1024; psp_free(e.second.a); n++; }
    sm_tx.clear();
    if (n) printf("sel81: %d texturas del selector liberadas (%u KB, %s)\n", n, kb, why);
}
// low memory: while the select is on screen only what is not being drawn goes (it reloads when asked again); outside it, everything
static void sm_low_mem() {
    uint32_t vb = psp_l32(0x08A78E14u);
    bool shown = (sm.on && vb - sm_seen <= 3) || (mp.vis && vb - mp_seen <= 3) || tn_shown();   // flags alone stay set while the battle loads
    if (!shown) { sm_release("memoria baja"); sm_hold = true; return; }
    auto half = [] { uint32_t tot = 0; for (auto& e : sm_img) tot += sm_kb_of(e.second); sm_trim_locked(tot / 2, "memoria baja"); };
    if (sm_lk) half(); else { std::lock_guard<std::mutex> g(sm_mx); half(); }
}
static bool sm_file(const std::string& f, std::vector<uint32_t>& px, int* w, int* h) { return !f.empty() && sz_png(f, px, w, h); }
// games/ttt/select_bt3/origen.txt: pieces read from the user's own assets (never shipped). One line per layer, same name = more layers:
// name = lienzo W H [tam W H] [espejo] (whole piece: composed, then Lanczos as PIL, then mirrored)
// name = <path under assets/Shared> [x y w h] [en dx dy] [tam W H] [color r g b] (one layer; its tam is bilinear)
struct SmLayer { std::string path; int cx = 0, cy = 0, cw = 0, ch = 0, dx = 0, dy = 0, sw = 0, sh = 0; float mul[3] = {1, 1, 1}; bool col = false; };
struct SmOrig { int W = 0, H = 0, sw = 0, sh = 0; bool mir = false; std::vector<SmLayer> ly; };
// Lanczos-3 resample exactly as PIL's LANCZOS: RGBA premultiplied to 8 bits, horizontal pass then vertical, 22-bit fixed weights,
// 8-bit rounding between passes, support widened when shrinking
static void sm_lz_axis(const std::vector<uint8_t>& in, int w, int h, int on, bool horiz, std::vector<uint8_t>& out) {
    int n = horiz ? w : h, m = horiz ? h : w, ow = horiz ? on : w, oh = horiz ? h : on;
    double sc = (double)n / on, fs = sc > 1 ? sc : 1, sup = 3 * fs;
    out.assign((size_t)ow * oh * 4, 0);
    std::vector<int> k;
    std::vector<double> wd;
    for (int i = 0; i < on; i++) {
        double c = (i + 0.5) * sc;
        int a = std::max(0, (int)(c - sup + 0.5)), b = std::min(n, (int)(c + sup + 0.5));
        wd.assign(b - a, 0.0);
        double tot = 0;
        for (int j = a; j < b; j++) {
            double x = (j - c + 0.5) / fs, v;
            if (x == 0) v = 1; else if (x <= -3 || x >= 3) v = 0; else { double px = 3.14159265358979323846 * x; v = sin(px) / px * (sin(px / 3) / (px / 3)); }
            wd[j - a] = v; tot += v;
        }
        k.assign(b - a, 0);
        for (int j = 0; j < b - a; j++) { double v = tot != 0 ? wd[j] / tot : 0; k[j] = (int)(v * (1 << 22) + (v < 0 ? -0.5 : 0.5)); }
        for (int r = 0; r < m; r++) {
            int64_t acc[4] = {1 << 21, 1 << 21, 1 << 21, 1 << 21};
            for (int j = a; j < b; j++) {
                const uint8_t* p = &in[((size_t)(horiz ? r * w + j : j * w + r)) * 4];
                for (int ch = 0; ch < 4; ch++) acc[ch] += (int64_t)p[ch] * k[j - a];
            }
            uint8_t* q = &out[((size_t)(horiz ? r * ow + i : i * ow + r)) * 4];
            for (int ch = 0; ch < 4; ch++) { int64_t v = acc[ch] >> 22; q[ch] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v); }
        }
    }
}
static void sm_lanczos(const std::vector<uint32_t>& px, int w, int h, int ow, int oh, std::vector<uint32_t>& out) {
    std::vector<uint8_t> f((size_t)w * h * 4), t;
    for (size_t i = 0; i < (size_t)w * h; i++) {
        uint32_t a = px[i] >> 24;
        for (int c = 0; c < 3; c++) { uint32_t v = (px[i] >> (8 * c) & 255) * a + 128; f[i * 4 + c] = (uint8_t)((v + (v >> 8)) >> 8); }
        f[i * 4 + 3] = (uint8_t)a;
    }
    if (ow != w) { sm_lz_axis(f, w, h, ow, true, t); f.swap(t); }
    if (oh != h) { sm_lz_axis(f, ow, h, oh, false, t); f.swap(t); }
    out.assign((size_t)ow * oh, 0);
    for (size_t i = 0; i < (size_t)ow * oh; i++) {
        uint32_t a = f[i * 4 + 3], r = a << 24;
        for (int c = 0; c < 3; c++) { uint32_t v = f[i * 4 + c]; if (a && a != 255) { v = 255 * v / a; if (v > 255) v = 255; } r |= v << (8 * c); }
        out[i] = r;
    }
}

static const std::map<std::string, SmOrig>& sm_origins() {
    static std::map<std::string, SmOrig> m;
    static bool done = false;
    if (done) return m;
    done = true;
    FILE* fp = fopen("../../games/ttt/select_bt3/origen.txt", "rb");
    if (!fp) return m;
    char ln[512];
    int bad = 0;
    while (fgets(ln, sizeof ln, fp)) {
        std::string l = ln;
        size_t hs = l.find('#');
        if (hs != std::string::npos) l = l.substr(0, hs);
        size_t e = l.find('=');
        if (e == std::string::npos) continue;
        std::vector<std::string> t;
        auto split = [&](const std::string& x, std::vector<std::string>& o) { size_t i = 0; while (i < x.size()) { while (i < x.size() && isspace((unsigned char)x[i])) i++; size_t j = i; while (j < x.size() && !isspace((unsigned char)x[j])) j++; if (j > i) o.push_back(x.substr(i, j - i)); i = j; } };
        std::vector<std::string> k;
        split(l.substr(0, e), k); split(l.substr(e + 1), t);
        if (k.size() != 1 || t.empty()) continue;
        SmOrig& o = m[k[0]];
        auto num = [&](size_t i) { return i < t.size() ? atof(t[i].c_str()) : 0.0; };
        if (t[0] == "lienzo") {
            o.W = (int)num(1); o.H = (int)num(2);
            for (size_t i = 3; i < t.size(); i++) {
                if (t[i] == "tam") { o.sw = (int)num(i + 1); o.sh = (int)num(i + 2); i += 2; }
                else if (t[i] == "espejo") o.mir = true;
                else bad++;
            }
            continue;
        }
        SmLayer y;
        y.path = t[0];
        size_t i = 1;
        if (t.size() >= 5 && isdigit((unsigned char)t[1][0])) { y.cx = (int)num(1); y.cy = (int)num(2); y.cw = (int)num(3); y.ch = (int)num(4); i = 5; }
        for (; i < t.size(); i++) {
            if (t[i] == "en") { y.dx = (int)num(i + 1); y.dy = (int)num(i + 2); i += 2; }
            else if (t[i] == "tam") { y.sw = (int)num(i + 1); y.sh = (int)num(i + 2); i += 2; }
            else if (t[i] == "color") { for (int c = 0; c < 3; c++) y.mul[c] = (float)num(i + 1 + c); y.col = true; i += 3; }
            else bad++;
        }
        o.ly.push_back(y);
    }
    fclose(fp);
    printf("sel81: origen.txt: %d piezas del juego original%s\n", (int)m.size(), bad ? " (con palabras desconocidas)" : "");
    return m;
}
static bool sm_layer(const SmLayer& y, std::vector<uint32_t>& px, int* w, int* h) {
    std::string f = psp_shared_file(y.path);
    std::vector<uint32_t> s; int W = 0, H = 0;
    if (!sm_file(f, s, &W, &H)) return false;
    int cw = y.cw > 0 ? y.cw : W, ch = y.ch > 0 ? y.ch : H;
    if (y.cx < 0 || y.cy < 0 || y.cx + cw > W || y.cy + ch > H) { printf("sel81: recorte fuera de %s (%dx%d)\n", f.c_str(), W, H); return false; }
    int ow = y.sw > 0 ? y.sw : cw, oh = y.sh > 0 ? y.sh : ch;
    px.assign((size_t)ow * oh, 0);
    for (int j = 0; j < oh; j++) for (int i = 0; i < ow; i++) {   // bilinear over the crop (identity when not scaled)
        float u = ow == cw ? (float)i : std::max(0.0f, std::min((float)cw - 1, (i + 0.5f) * cw / ow - 0.5f));
        float v = oh == ch ? (float)j : std::max(0.0f, std::min((float)ch - 1, (j + 0.5f) * ch / oh - 0.5f));
        int u0 = (int)u, v0 = (int)v, u1 = std::min(u0 + 1, cw - 1), v1 = std::min(v0 + 1, ch - 1);
        float fu = u - u0, fv = v - v0, acc[4] = {0, 0, 0, 0};
        uint32_t q[4] = {s[(size_t)(y.cy + v0) * W + y.cx + u0], s[(size_t)(y.cy + v0) * W + y.cx + u1], s[(size_t)(y.cy + v1) * W + y.cx + u0], s[(size_t)(y.cy + v1) * W + y.cx + u1]};
        float wq[4] = {(1 - fu) * (1 - fv), fu * (1 - fv), (1 - fu) * fv, fu * fv};
        for (int n = 0; n < 4; n++) for (int c = 0; c < 4; c++) acc[c] += wq[n] * (q[n] >> (8 * c) & 255);
        uint32_t r = 0;
        for (int c = 0; c < 4; c++) { float x = acc[c] * (c < 3 && y.col ? y.mul[c] : 1.0f) + 0.5f; r |= (uint32_t)std::min(255.0f, x) << (8 * c); }
        px[(size_t)j * ow + i] = r;
    }
    *w = ow; *h = oh;
    return true;
}
static bool sm_orig_comp(const SmOrig& o, std::vector<uint32_t>& px, int* w, int* h);
static bool sm_orig_png(const SmOrig& o, std::vector<uint32_t>& px, int* w, int* h) {
    if (!sm_orig_comp(o, px, w, h)) return false;
    if (o.sw > 0 && o.sh > 0 && (o.sw != *w || o.sh != *h)) { std::vector<uint32_t> t; sm_lanczos(px, *w, *h, o.sw, o.sh, t); px.swap(t); *w = o.sw; *h = o.sh; }
    if (o.mir) for (int y = 0; y < *h; y++) std::reverse(px.begin() + (size_t)y * *w, px.begin() + (size_t)(y + 1) * *w);
    return true;
}
static bool sm_orig_comp(const SmOrig& o, std::vector<uint32_t>& px, int* w, int* h) {
    if (o.ly.empty()) return false;
    if (o.ly.size() == 1 && !o.W && !o.ly[0].dx && !o.ly[0].dy) return sm_layer(o.ly[0], px, w, h);
    std::vector<std::pair<std::vector<uint32_t>, std::pair<int, int>>> L;
    int W = o.W, H = o.H;
    for (auto& y : o.ly) {
        std::vector<uint32_t> p; int lw = 0, lh = 0;
        if (!sm_layer(y, p, &lw, &lh)) return false;
        if (!o.W) { W = std::max(W, y.dx + lw); H = std::max(H, y.dy + lh); }
        L.push_back({std::move(p), {lw, lh}});
    }
    if (W <= 0 || H <= 0) return false;
    px.assign((size_t)W * H, 0);
    for (size_t n = 0; n < L.size(); n++) {   // layers over each other in order (straight alpha)
        int lw = L[n].second.first, lh = L[n].second.second, dx = o.ly[n].dx, dy = o.ly[n].dy;
        for (int j = 0; j < lh; j++) for (int i = 0; i < lw; i++) {
            int X = dx + i, Y = dy + j;
            if (X < 0 || Y < 0 || X >= W || Y >= H) continue;
            uint32_t sp = L[n].first[(size_t)j * lw + i], &dp = px[(size_t)Y * W + X];
            float sa = (sp >> 24) / 255.0f, da = (dp >> 24) / 255.0f, oa = sa + da * (1 - sa);
            if (oa <= 0) { dp = 0; continue; }
            uint32_t r = (uint32_t)(oa * 255 + 0.5f) << 24;
            for (int c = 0; c < 3; c++) r |= (uint32_t)(((sp >> (8 * c) & 255) * sa + (dp >> (8 * c) & 255) * da * (1 - sa)) / oa + 0.5f) << (8 * c);
            dp = r;
        }
    }
    *w = W; *h = H;
    return true;
}
static const BhTex* sm_piece(const char* name) {
    std::string k = std::string("p:") + name;
    return sm_get(k, [n = std::string(name)](std::vector<uint32_t>& px, int* w, int* h) {
        auto it = sm_origins().find(n);
        if (it != sm_origins().end()) {
            if (sm_orig_png(it->second, px, w, h)) {
                if (sm_probe_on()) {   // TTT_SEL_PROBE: the piece from the game against the PNG of the same name, if it is still there
                    std::vector<uint32_t> q; int qw = 0, qh = 0;
                    if (!sm_file("../../games/ttt/select_bt3/" + n + ".png", q, &qw, &qh)) printf("sel81: origen %s %dx%d (sin PNG para comparar)\n", n.c_str(), *w, *h);
                    else if (qw != *w || qh != *h) printf("sel81: origen %s %dx%d, el PNG es %dx%d\n", n.c_str(), *w, *h, qw, qh);
                    else {
                        int dif = 0, mx = 0;
                        for (size_t i = 0; i < q.size(); i++) {
                            uint32_t a = px[i], b = q[i];
                            if ((a >> 24) == 0 && (b >> 24) == 0) continue;
                            int d = 0;
                            for (int c = 0; c < 32; c += 8) d = std::max(d, abs((int)(a >> c & 255) - (int)(b >> c & 255)));
                            if (d) { dif++; mx = std::max(mx, d); }
                        }
                        printf("sel81: origen %s %dx%d: %s (%d pixeles distintos, max %d)\n", n.c_str(), *w, *h, dif ? "distinto" : "igual", dif, mx);
                    }
                }
                return true;
            }
            printf("sel81: falta la pieza original %s (%s)\n", n.c_str(), it->second.ly.empty() ? "" : it->second.ly[0].path.c_str());
        }
        std::string f = "../../games/ttt/select_bt3/" + n + ".png";
        bool ok = sm_file(f, px, w, h);
        if (!ok) {
            FILE* fp = fopen(f.c_str(), "rb");
            if (fp) fclose(fp);
            if (n.compare(0, 7, "custom_") || n.compare(0, 12, "custom_title") == 0 || n == "custom_row" || n == "custom_row_on")
                printf("sel81: %s games/ttt/select_bt3/%s.png\n", fp ? "no se pudo leer (formato PNG)" : "falta", n.c_str());
        }
        return ok;
    });
}
// a piece turned a quarter (cw: clockwise), cached apart: the TTT side arrows serve as the reel's up and down arrows
static const BhTex* sm_piece_rot(const char* name, bool cw) {
    std::string k = std::string(cw ? "r+:" : "r-:") + name;
    return sm_get(k, [n = std::string(name), cw](std::vector<uint32_t>& px, int* w, int* h) {
        std::vector<uint32_t> s;
        int sw = 0, sh = 0;
        auto it = sm_origins().find(n);
        bool ok = it != sm_origins().end() && sm_orig_png(it->second, s, &sw, &sh);
        if (!ok) ok = sm_file("../../games/ttt/select_bt3/" + n + ".png", s, &sw, &sh);
        if (!ok || sw <= 0 || sh <= 0) return false;
        *w = sh; *h = sw; px.assign((size_t)sw * sh, 0);
        for (int y = 0; y < sh; y++) for (int x = 0; x < sw; x++) {
            int nx = cw ? sh - 1 - y : y, ny = cw ? x : sw - 1 - x;
            px[(size_t)ny * sh + nx] = s[(size_t)y * sw + x];
        }
        return true;
    });
}
static const int SM_LOCKED = 0x49;   // TTT's own mark for a locked character (blue "?") in the small renders AGS 017
static const BhTex* sm_small(int menu) {
    return sm_get("s:" + std::to_string(menu) + "|" + std::to_string(gen_rev), [menu](std::vector<uint32_t>& px, int* w, int* h) { return psp_sel_small(menu, px, w, h); });
}
int psp_render_big_col(int s, int c);
static const BhTex* sm_big(int menu, int col) {
    int s = s3d_sys_of_menu(menu);
    if (s < 0) return nullptr;
    col = psp_render_big_col(s, col);   // without a generated render for this colour the game's one render: one key, no reload
    return sm_get("b:" + std::to_string(s) + ":" + std::to_string(col) + "|" + std::to_string(gen_rev), [s, col](std::vector<uint32_t>& px, int* w, int* h) {
        return psp_render_big_gen(s, col, px, w, h) || (col && psp_render_big_gen(s, 0, px, w, h)) || sm_file(psp_big_png(s), px, w, h);
    }, true);
}
static const BhTex* sm_map(int st) {
    return sm_get("m:" + std::to_string(st), [st](std::vector<uint32_t>& px, int* w, int* h) {
        if (psp_sel_map_big(st, px, w, h)) return true;
        std::string dir = psp_assets_dir() + "/Shared/" + psp_shared_rel("Menus/map_select/map_renders_big.rhg"), best;
        int want = st >= 0 && st < 10 ? st + 1 : st >= 10 && st < 0x24 ? st - 10 + 12 : 11;
        for (int pass = 0; pass < 2 && best.empty(); pass++, want = 11) {
            std::error_code ec;
            for (auto& e : std::filesystem::directory_iterator(std::filesystem::u8path(dir), ec)) {
                std::string n = e.path().filename().u8string();
                if (n.size() < 5 || !isdigit((unsigned char)n[0]) || atoi(n.c_str()) != want || n.compare(n.size() - 4, 4, ".png")) continue;
                if (best.empty() || n.find('@') != std::string::npos) best = e.path().u8string();
            }
        }
        if (best.empty()) printf("sel81: sin render de mapa %d en %s\n", st, dir.c_str());
        return sm_file(best, px, w, h);
    });
}
static std::string sm_u16(uint32_t p) {
    std::string u;
    for (int i = 0; p && p < 0x10000000u && i < 64; i++) {
        uint32_t ch = psp_l16(p + 2u * (uint32_t)i);
        if (!ch) break;
        if (ch < 0x80) u += (char)ch;
        else if (ch < 0x800) { u += (char)(0xC0 | (ch >> 6)); u += (char)(0x80 | (ch & 63)); }
        else { u += (char)(0xE0 | (ch >> 12)); u += (char)(0x80 | ((ch >> 6) & 63)); u += (char)(0x80 | (ch & 63)); }
    }
    return u;
}
static int sm_lang() { return psp_window_language() == 3 ? 1 : 0; }
static std::string sm_name0(const Ctx& c, int menu, int l);
static std::string sm_name(const Ctx& c, int menu) {
    int l = sm_lang();
    static std::map<int, std::string> memo;
    auto it = memo.find(menu * 2 + l);
    if (it != memo.end()) return it->second;
    std::string r = sm_name0(c, menu, l);
    if (!r.empty()) memo[menu * 2 + l] = r;
    return r;
}
static std::string sm_name0(const Ctx& c, int menu, int l) {
    if (menu >= 0 && menu < roster::K_OLD) {
        const roster::Rename* rn = roster::renamed(roster::VANILLA[menu]);
        if (rn && !rn->name[l].empty()) return rn->name[l];
        int k = (int)psp_l8(0x08A69720u + roster::VANILLA[menu]);
        uint32_t id = k < roster::K_OLD && roster::name_orig()[k] ? roster::name_orig()[k] : psp_l32(0x08A70E90u + 4u * (uint32_t)k);
        return id ? sm_u16(mpm_call(c, 0x0883EE74u, id, 0xFFFFFFFFu)) : std::string();
    }
    for (auto& ch : roster::defs().chars) if (roster::menu_of(ch.sysid) == menu) return !ch.name[l].empty() ? ch.name[l] : ch.name[0];
    return "";
}
static std::string sm_form(int menu) {
    if (menu < 0) return "";
    int id = -1;
    if (menu >= 0 && menu < roster::K_OLD) {
        const roster::Rename* rn = roster::renamed(roster::VANILLA[menu]);
        id = rn && rn->form != -2 ? rn->form : psp_form_row(menu);
    } else for (auto& ch : roster::defs().chars) if (roster::menu_of(ch.sysid) == menu) {
        id = ch.form;
        if (id == -2 && ch.parent >= 0) return sm_form(roster::menu_of(ch.parent) >= 0 ? roster::menu_of(ch.parent) : roster::rank_vanilla(ch.parent));
    }
    return id >= 0 ? roster::form_text(id, sm_lang()) : std::string();
}
// a text texture (font of the select's names), cell cw x ch at 2x, aligned 0 left, 1 centre, 2 right
static const BhTex* sm_text(const std::string& txt, int kind, int cw, int ch, int al, int mg = 2) {
    auto& tx = sm_tx;
    static ft::Font f[4] = {ft::load("../../games/ttt/fonts/char_name"), ft::load("../../games/ttt/fonts/char_form/right"), ft::load("../../games/ttt/fonts/map_name"),
                            ft::load("../../games/ttt/fonts/song_name")};
    if (txt.empty() || !f[kind].ok || sm_hold) return nullptr;
    std::string key = std::to_string(kind) + "|" + std::to_string(cw) + "|" + std::to_string(ch) + "|" + std::to_string(al) + "|" + std::to_string(mg) + "|" + txt;
    auto it = tx.find(key);
    if (it != tx.end()) return it->second.a ? &it->second : nullptr;
    if (tx.size() >= 48) { for (auto& e : tx) if (e.second.a) psp_free(e.second.a); tx.clear(); }
    ft::Img im = ft::compose(f[kind], txt, cw, ch, 2, al, (float)mg);
    SmImg e; e.px = im.px; e.w = im.w; e.h = im.h;
    BhTex t{0, 0, 0};
    if (e.w > 0 && e.h > 0 && e.w <= 1024 && e.h <= 512) { if (!sm_upload(e)) return nullptr; t = e.t; }
    return &(tx[key] = t);
}
static void sm_at(const BhTex* t, float x, float y, float w = -1, float h = -1, uint32_t col = 0xFFFFFFFFu, bool flip = false) {
    if (!t) return;
    if (w < 0) w = (float)t->ow;
    if (h < 0) h = (float)t->oh;
    bh_quad(t, flip ? (float)t->ow : 0, flip ? 0 : (float)t->ow, 0, (float)t->oh, x, x + w, y, y + h, col);
}
static void sm_text_at(const BhTex* t, float x0, float y0, float cw, float ch, uint32_t col = 0xFFFFFFFFu) {   // the 2x text image in a cw x ch cell
    if (t) bh_quad(t, 0, (float)t->ow, 0, (float)t->oh, x0, x0 + cw, y0, y0 + ch, col);
}
static void sm_qc(const BhTex* t, float u0, float u1, float v0, float v1, float x0, float x1, float y0, float y1, uint32_t col, float cx0, float cx1, float cy0, float cy1) {
    if (!t || x1 <= x0 || y1 <= y0) return;
    float ku = (u1 - u0) / (x1 - x0), kv = (v1 - v0) / (y1 - y0);
    if (x0 < cx0) { u0 += (cx0 - x0) * ku; x0 = cx0; }
    if (x1 > cx1) { u1 -= (x1 - cx1) * ku; x1 = cx1; }
    if (y0 < cy0) { v0 += (cy0 - y0) * kv; y0 = cy0; }
    if (y1 > cy1) { v1 -= (y1 - cy1) * kv; y1 = cy1; }
    if (x1 > x0 && y1 > y0) bh_quad(t, u0, u1, v0, v1, x0, x1, y0, y1, col);
}
static float sm_cl(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
static uint32_t sm_a(float a, uint32_t rgb = 0xFFFFFFu) { return (uint32_t)(sm_cl(a) * 255.0f + 0.5f) << 24 | (rgb & 0xFFFFFFu); }
static const BhTex* sm_white() {
    return sm_get("w", [](std::vector<uint32_t>& px, int* w, int* h) { px.assign(64, 0xFFFFFFFFu); *w = *h = 8; return true; });
}
// layout in 480x272 units, room left at the bottom for the button bar (y 251)
static const float SM_TOP = 7, SM_BOT = 211, SM_NAME = 164, SM_FORMY = 191, SM_RY0 = 40, SM_RY1 = 209, SM_BAR = 251;
static float sm_alpha[2];
static int sm_akey[2] = {-1, -1};
static float sm_ent(float t0, float len) { return sm_t0 < 0 ? 1.0f : sm_cl((sm_now - sm_t0 - t0) / len); }   // main movie entrance
static void sm_side_render(int k, uint32_t dvb) {   // big render of the side over the map, in its half; fades in on change (BT3 face +0.075 a frame)
    SmSide& d = sm.s[k];
    const RosterCell& cl = sm_cell(d.pos);
    int f = d.form < cl.n ? d.form : 0, m = cl.ids[f], sd = d.team;
    bool top = sd == 0;
    if (sm_random(d.pos) || (sm_t0 >= 0 && sm_now - sm_t0 < 14)) return;
    int col = sm_kept(d, m) ? d.col + (d.dmg == 2 ? 64 : 0) : 0, key = m * 256 + psp_render_big_col(s3d_sys_of_menu(m), col);
    const BhTex* b = sm_big(m, col);
    if (key != sm_akey[sd]) { sm_akey[sd] = key; sm_alpha[sd] = 0; }
    if (!b) return;
    sm_alpha[sd] = std::min(1.0f, sm_alpha[sd] + 0.075f * (float)dvb);
    float sl = (1.0f - sm_ent(14, 15)) * 240.0f * (top ? -1.0f : 1.0f);
    float hh = SM_RY1 - sm_lift - SM_RY0, ww = hh * b->ow / (float)b->oh, cx = (top ? 120.0f : 360.0f) + sl;
    float x0 = cx - ww / 2, x1 = cx + ww / 2, lo = top ? 0.0f : 241.0f, hi = top ? 239.0f : 480.0f;
    float u0 = 0, u1 = (float)b->ow, k0 = (float)b->ow / ww;
    if (x0 < lo) { u0 += (lo - x0) * k0; x0 = lo; }
    if (x1 > hi) { u1 -= (x1 - hi) * k0; x1 = hi; }
    if (x1 <= x0) return;
    if (!top) { float t = u0; u0 = (float)b->ow - u1; u1 = (float)b->ow - t; std::swap(u0, u1); }
    bh_quad(b, u0, u1, 0, (float)b->oh, x0, x1, SM_RY0, SM_RY1 - sm_lift, sm_a(sm_alpha[sd]));
}
// chip scale of the BT3 chip sprite: fl_on_start 1.0 -> 1.2 in 4 frames, fl_on_loop 1.2 -> 1.1 -> 1.2 every 50, fl_off_start 1.16 -> 1.0,
// fl_ok chip 1.2 -> 1.1 -> 1.2 and cursor 1.2 -> 1.0 -> 1.2 in 10 frames, then held
static float sm_on_s(float t) {
    if (t < 4) return 1.0f + 0.05f * t;
    float u = fmodf(t - 4, 50.0f);
    return u <= 24 ? 1.2f - 0.1f * u / 24 : 1.1f + 0.1f * (u - 24) / 26;
}
static void sm_chip_s(const SmAnim& a, float& sc, float& scur) {
    if (a.ok >= 0 && a.ok >= a.on) {
        float t = sm_now - a.ok;
        if (t >= 10) { sc = scur = 1.2f; return; }
        sc = t <= 5 ? 1.2f - 0.02f * t : 1.1f + 0.02f * (t - 5);
        scur = t <= 5 ? 1.2f - 0.04f * t : 1.0f + 0.04f * (t - 5);
        return;
    }
    sc = scur = a.on >= 0 ? sm_on_s(sm_now - a.on) : 1.0f;
}
// both boxes: 0 colour (BT3 custom window: fl_custom_in / fl_custom_cansel), 1 customize (BT3 colour window: fl_color_in / fl_color_cansel /
// fl_color_ok); shown amount 0..1 = offset toward the side's edge and alpha
static float sm_box_q(const SmSide& d, const SmAnim& a, int b) {
    float t = sm_now - a.box;
    if (a.box < 0 || t > 30) return (b == 0 && d.st == SM_COLOR) || (b == 1 && d.st == SM_CUSTOM) ? 1.0f : 0.0f;
    switch (a.bev) {
    case SB_COL_IN: return b ? 0 : sm_cl((t + 1) / 15);
    case SB_COL_OUT: return b ? 0 : sm_cl(1 - t / 14);
    case SB_SWAP: return b ? (t < 9 ? 0 : sm_cl((t - 8) / 15)) : (t < 9 ? 1 : sm_cl(1 - (t - 8) / 15));
    case SB_SWAP_BACK: return b ? sm_cl(1 - t / 14) : sm_cl(t / 14);
    case SB_CUS_OK: return b ? (t < 10 ? 1 : t >= 24 ? 0 : sm_cl(1 - (t - 9) / 15)) : 0;
    case SB_CUS_IN: return b ? sm_cl((t + 1) / 15) : 0;
    case SB_CUS_OUT: return b ? sm_cl(1 - t / 14) : 0;
    }
    return 0;
}
// boxes at SM_BS of the BT3 size, anchored to the side's outer edge; inner layout in 1x units scaled from the box origin
static const float SM_BS = 0.54f, SM_BW = 224 * SM_BS, SM_BY1 = 160;   // boxes end above the name plates
static void sm_bq(const BhTex* t, float bx, float by, float x, float y, float w, float h, uint32_t col) {
    if (!t) return;
    if (w < 0) { w = (float)t->ow; h = (float)t->oh; }
    sm_at(t, bx + x * SM_BS, by + y * SM_BS, w * SM_BS, h * SM_BS, col);
}
static void sm_bt(const BhTex* t, float bx, float by, float x, float y, float w, float h, uint32_t col) { sm_text_at(t, bx + x * SM_BS, by + y * SM_BS, w * SM_BS, h * SM_BS, col); }
static void sm_box_title(const char* a, const char* b, float bx, float by, uint32_t col) {   // titles at the colour title's 26 high, own aspect
    const BhTex* t = sm_piece(sm_lang() ? b : a);
    if (t) sm_bq(t, bx, by, 4, 4, 26.0f * t->ow / t->oh, 26, col);
}
static void sm_box_col(const Ctx& c, int k, float bx, float al) {
    SmSide& d = sm.s[k];
    const RosterCell& cl = sm_cell(d.pos);
    int m = cl.ids[d.form < cl.n ? d.form : 0], l = sm_lang();
    uint32_t ent = 0, ca = sm_a(al);
    int av = net_online_ranked() ? 0 : cs_av_of(c, m, d.col, &ent) & 6, nc = sm_ncol(m);
    float bh = av ? 110.0f : 76.0f, by = SM_BY1 - sm_lift - bh * SM_BS;
    sm_bq(sm_piece("color_box"), bx, by, 0, 0, 224, bh, ca);
    sm_box_title("color_title_en", "color_title_es", bx, by, ca);
    float wob = (sm_frame / 8) & 1 ? 2.0f : 0.0f;
    for (int row = 0; row < (av ? 2 : 1); row++) {
        float rx = 8, ry = 38 + 34 * row;
        bool on = d.foc == row && d.st == SM_COLOR;
        sm_bq(sm_piece(on ? "color_row_on" : "color_row"), bx, by, rx, ry, -1, -1, ca);
        if (on) { sm_bq(sm_piece("arrow_l"), bx, by, rx + 4 + wob, ry + 7, -1, -1, ca); sm_bq(sm_piece("arrow_r"), bx, by, rx + 182 - wob, ry + 7, -1, -1, ca); }
        std::string t;
        if (!row) {
            std::string cn = ent && nc > 1 ? psp_colour_name(ent, l) : std::string();
            char b[40]; snprintf(b, sizeof b, "Color %d", d.col + 1);
            t = cn.empty() ? std::string(b) : cn;
        } else {
            bool two = (av & 6) == 6;
            t = d.dmg == 0 ? "Normal" : two ? (l ? (d.dmg == 1 ? "Dañado 1" : "Dañado 2") : (d.dmg == 1 ? "Damaged 1" : "Damaged 2")) : (l ? "Dañado" : "Damaged");
        }
        sm_bt(sm_text(t, 1, 160, 16, 1), bx, by, rx + 24, ry + 7, 160, 16, ca);
    }
}
static void sm_box_cus(int k, float bx, float al) {   // the game's customize page (state 4): Default, Custom 1..3; original rows and labels when present
    SmSide& d = sm.s[k];
    int l = sm_lang();
    uint32_t ca = sm_a(al);
    float by = SM_BY1 - sm_lift - 168 * SM_BS;
    sm_bq(sm_piece("color_box"), bx, by, 0, 0, 224, 168, ca);
    sm_box_title("custom_title_en", "custom_title_es", bx, by, ca);
    for (int row = 0; row < 4; row++) {
        float rx = 8, ry = 36 + 32 * row;
        bool on = d.cus == row;
        const BhTex* rp = sm_piece(on ? "custom_row_on" : "custom_row");
        sm_bq(rp ? rp : sm_piece(on ? "color_row_on" : "color_row"), bx, by, rx, ry, 208, 30, ca);
        char nm[32];
        snprintf(nm, sizeof nm, "custom_opt%d%s_%s", row, on ? "_on" : "", l ? "es" : "en");
        if (rp) if (const BhTex* t = sm_piece(nm)) { float h = 18, w = h * t->ow / t->oh; if (w > 196) { w = 196; h = w * t->oh / t->ow; } sm_bq(t, bx, by, rx + 104 - w / 2, ry + 15 - h / 2, w, h, ca); continue; }
        char b[40];
        if (!row) snprintf(b, sizeof b, "%s", l ? "Predeterminado" : "Default");
        else snprintf(b, sizeof b, "%s %d", l ? "Personalizado" : "Custom", row);
        sm_bt(sm_text(b, 1, 160, 16, 1), bx, by, rx + 24, ry + 7, 160, 16, ca);
    }
}
// ---- item 90 PD, BT3 team strip (TeamSel), drawn by the port at the reel's place: 5 plates with their number tab, then FIN
static float pd_rr(float x, float y, float x0, float y0, float x1, float y1, float r) {   // rounded box distance
    float qx = fabsf(x - (x0 + x1) / 2) - ((x1 - x0) / 2 - r), qy = fabsf(y - (y0 + y1) / 2) - ((y1 - y0) / 2 - r);
    float ax = std::max(qx, 0.0f), ay = std::max(qy, 0.0f);
    return sqrtf(ax * ax + ay * ay) + std::min(std::max(qx, qy), 0.0f) - r;
}
static float pd_mx(float a, float b, float t) { return a + (b - a) * t; }
static uint32_t pd_px(float r, float g, float b, float a) {
    auto u = [](float v) { return (uint32_t)(v < 0 ? 0 : v > 255 ? 255 : v + 0.5f); };
    return u(a * 255) << 24 | u(b) << 16 | u(g) << 8 | u(r);
}
static const BhTex* pd_plate(int t) {
    return sm_get(t ? "pd:plate1" : "pd:plate0", [t](std::vector<uint32_t>& px, int* w, int* h) {
        static const float MT[2][6] = {{184, 200, 214, 104, 122, 146}, {196, 170, 196, 116, 90, 122}}, IN[2][6] = {{18, 36, 140, 64, 98, 226}, {70, 6, 24, 168, 22, 52}};
        static const float OL[2][3] = {{36, 46, 72}, {58, 30, 58}};
        const float S = 4, W = 58, H = 45.6f;
        *w = (int)(W * S); *h = (int)(H * S); px.assign((size_t)*w * *h, 0);
        for (int j = 0; j < *h; j++) for (int i = 0; i < *w; i++) {
            float x = (i + 0.5f) / S, y = (j + 0.5f) / S;
            float tab = std::max(std::max(-y, y - 11.0f), std::max((6.4f - 0.458f * y - x) * 0.909f, (x - 34.0f - 1.146f * y) * 0.657f));
            float d = std::min(tab, pd_rr(x, y, 0, 9.6f, W, H, 3)), a = sm_cl(0.5f - d * S);
            if (a <= 0) continue;
            float gy = y / H, r = pd_mx(MT[t][0], MT[t][3], gy), g = pd_mx(MT[t][1], MT[t][4], gy), b = pd_mx(MT[t][2], MT[t][5], gy);
            float ko = sm_cl((d + 0.8f) / 0.5f);
            r = pd_mx(r, OL[t][0], ko); g = pd_mx(g, OL[t][1], ko); b = pd_mx(b, OL[t][2], ko);
            float di = pd_rr(x, y, 5.6f, 14, 54.3f, 41.2f, 1.5f);
            if (di < 0.5f / S) {
                float gi = sm_cl((y - 14) / 27.2f), ki = sm_cl(0.5f - di * S), sh = di > -0.7f ? 0.55f : 1.0f;
                r = pd_mx(r, pd_mx(IN[t][0], IN[t][3], gi) * sh, ki); g = pd_mx(g, pd_mx(IN[t][1], IN[t][4], gi) * sh, ki); b = pd_mx(b, pd_mx(IN[t][2], IN[t][5], gi) * sh, ki);
            }
            px[(size_t)j * *w + i] = pd_px(r, g, b, a);
        }
        return true;
    });
}
static const BhTex* pd_ring() {
    return sm_get("pd:ring", [](std::vector<uint32_t>& px, int* w, int* h) {
        const float S = 4, W = 52.7f, H = 31.2f;
        *w = (int)(W * S); *h = (int)(H * S); px.assign((size_t)*w * *h, 0);
        for (int j = 0; j < *h; j++) for (int i = 0; i < *w; i++) {
            float x = (i + 0.5f) / S, y = (j + 0.5f) / S, d = fabsf(pd_rr(x, y, 2, 2, W - 2, H - 2, 1.5f)) - 0.9f;
            float a = std::max(sm_cl(0.5f - d * S), 0.35f * sm_cl(1 - d / 1.4f));
            if (a > 0) px[(size_t)j * *w + i] = pd_px(255, 226, 64, a);
        }
        return true;
    });
}
static const BhTex* pd_fin(int on) {
    return sm_get(on ? "pd:fin1" : "pd:fin0", [on](std::vector<uint32_t>& px, int* w, int* h) {
        const float S = 4, W = 146, H = 26;
        *w = (int)(W * S); *h = (int)(H * S); px.assign((size_t)*w * *h, 0);
        for (int j = 0; j < *h; j++) for (int i = 0; i < *w; i++) {
            float x = (i + 0.5f) / S, y = (j + 0.5f) / S, d = pd_rr(x, y, 0, 0, W, H, H / 2), a = sm_cl(0.5f - d * S);
            if (a <= 0) continue;
            float gy = y / H, r, g, b;
            if (on) { r = gy < 0.5f ? pd_mx(255, 245, gy * 2) : pd_mx(245, 190, gy * 2 - 1); g = gy < 0.5f ? pd_mx(250, 215, gy * 2) : pd_mx(215, 150, gy * 2 - 1); b = gy < 0.5f ? pd_mx(150, 40, gy * 2) : pd_mx(40, 10, gy * 2 - 1); }
            else { r = pd_mx(200, 120, gy); g = pd_mx(200, 120, gy); b = pd_mx(210, 135, gy); }
            if (pd_rr(x, y, 5, 3, W - 5, H * 0.48f, 8) < 0) { r = pd_mx(r, 255, 0.3f); g = pd_mx(g, 255, 0.3f); b = pd_mx(b, 255, 0.3f); }
            float kr = sm_cl((d + 1.8f) / 0.4f), ko = sm_cl((d + 0.6f) / 0.4f);
            r = pd_mx(pd_mx(r, 240, kr), 70, ko); g = pd_mx(pd_mx(g, 240, kr), 70, ko); b = pd_mx(pd_mx(b, 245, kr), 80, ko);
            px[(size_t)j * *w + i] = pd_px(r, g, b, a);
        }
        return true;
    });
}
static void sm_pd_strip(int k) {   // BT3 fl_in: after the reel's fl_out the pieces fade in one by one (team A from FIN, from above; B from plate 1, from below), fl_out the reverse
    const SmSide& d = sm.s[k];
    int t = d.team & 1, l = sm_lang();
    const SmPd& P = sm_pt[t];
    bool leaving = P.to > P.t && (d.st != SM_DONE || P.fin);
    float dir = t ? 1.0f : -1.0f, y0 = (t ? SM_BOT : SM_TOP) - 5.6f;
    auto q_of = [&](int e) {   // e: 0..4 plates, 5 FIN
        int o = t ? e : 5 - e;
        if (leaving) return 1 - sm_cl((sm_now - P.to - 3.0f * o) / 8);
        return P.t < 0 ? 1.0f : sm_cl((sm_now - P.t - 24 - 4.5f * o) / 9);
    };
    bool act = !P.fin && !leaving && sm_act(k);
    const BhTex* pl = sm_piece(t ? "team_plate_com" : "team_plate_p1");
    const BhTex* cu = sm_piece("team_cursor");
    for (int i = 0; i < 5; i++) {
        float q = q_of(i);
        if (q <= 0) continue;
        float x = 15 + 60.0f * i + (1 - q) * 8, y = y0 + (1 - q) * 12 * dir;
        uint32_t A = sm_a(q);
        sm_at(pl ? pl : pd_plate(t), x, y, 58, 45.6f, A);
        char nb[16];
        snprintf(nb, sizeof nb, "team_num_%d", i + 1);
        if (const BhTex* np = sm_piece(nb)) sm_at(np, x + 6.4f, y, 27.6f, 11, A);
        else if (const BhTex* tn = sm_text(std::to_string(i + 1), 0, 16, 12, 1)) sm_text_at(tn, x + 12, y - 0.5f, 16, 12, sm_a(q, t ? 0x502846u : 0x5A2A1Eu));
        if (i < P.n) {
            const SmSide& m = P.m[i];
            const RosterCell& cl = sm_cell(m.pos);
            int mi = sm_random(m.pos) ? cl.ids[0] : cl.ids[m.form < cl.n ? m.form : 0];
            if (const BhTex* f = sm_small(mi)) {
                float span = std::min((float)f->oh, f->ow * 27.2f / 48.7f), v0 = (f->oh - span) / 2;
                bh_quad(f, 0, (float)f->ow, v0, v0 + span, x + 5.6f, x + 54.3f, y + 14, y + 41.2f, A);
            }
        }
        if (act && P.cur == i) sm_at(cu ? cu : pd_ring(), x + 3.6f, y + 12, 52.7f, 31.2f, A);
    }
    float q = q_of(5);
    if (q <= 0) return;
    bool on = P.cur > 4;
    float fx = 313 + (1 - q) * 8, fy = y0 + 12 + (1 - q) * 12 * dir;
    uint32_t A = sm_a(q);
    char fn[24];
    snprintf(fn, sizeof fn, "team_fin%s_%s", on ? "_on" : "", l ? "es" : "en");
    float ts = 1;   // BT3 mc_menu_plate: fl_on_start grows the text and pulses 1.2 / 1.1, fl_ok as the chips
    if (on && P.fok >= 0 && P.fok >= P.fon) { float u = sm_now - P.fok; ts = u >= 10 ? 1.2f : u <= 5 ? 1.2f - 0.04f * u : 1.0f + 0.04f * (u - 5); }
    else if (on && P.fon >= 0) ts = sm_on_s(sm_now - P.fon);
    float cx = fx + 73, cy = fy + 13;
    const BhTex* fp = sm_piece(fn);
    char tn[24];
    snprintf(tn, sizeof tn, "team_fin_text_%s", l ? "es" : "en");
    const BhTex* tp = sm_piece(tn);
    sm_at(fp ? fp : pd_fin(on), fx, fy, 146, 26, A);
    if (fp && !tp) return;   // text drawn inside the piece
    if (tp) { sm_at(tp, cx - 40 * ts, cy - 10 * ts, 80 * ts, 20 * ts, A); return; }
    if (const BhTex* tf = sm_text(l ? "FIN" : "END", 0, 80, 20, 1)) sm_text_at(tf, cx - 40 * ts, cy - 10 * ts, 80 * ts, 20 * ts, sm_a(q, on ? 0x2880FFu : 0x6E325Au));
}
static void sm_side_draw(const Ctx& c, int k) {
    SmSide& d = sm.s[k];
    SmAnim& a = sm_an[k];
    const RosterCell& cl = sm_cell(d.pos);
    int f = d.form < cl.n ? d.form : 0, m = cl.ids[f], n = sm_cells(), l = sm_lang();
    bool top = d.team == 0, rnd = sm_random(d.pos);
    float dir = top ? -1.0f : 1.0f;
    bool waiting = d.st != SM_DONE && !sm_act(k);   // a slot whose turn has not come: reel off, no cursor
    if (a.wait && !waiting) a.on = sm_now;
    a.wait = waiting;
    // name and form plates (main movie: plates in 8 frames from 14, texts in 7 from 22; form in yellow, inside the plate)
    float pd = (1 - sm_ent(14, 8)) * 240 * dir, te = sm_ent(22, 7), td = (1 - te) * 194 * dir;
    float xo = sm_xo >= 0 ? sm_xo : sm_rt0 >= 0 ? 1 - sm_cl((sm_now - sm_rt0) / 9) : 0;   // BT3 fl_map / fl_map_cansel: plates out and back in 9 frames
    pd += xo * 240 * dir; td += xo * 194 * dir; te *= 1 - xo;
    sm_at(sm_piece(top ? "name_plate_l" : "name_plate_r"), (top ? 0 : 248) + pd, SM_NAME - sm_lift);
    sm_at(sm_piece(top ? "form_plate_l" : "form_plate_r"), (top ? 0 : 272) + pd, SM_FORMY - sm_lift);
    std::string nm = rnd ? (l ? "Aleatorio" : "Random") : sm_name(c, m), fm = rnd ? "" : sm_form(m);
    if (te > 0) {
        sm_text_at(sm_text(nm, 0, 200, 22, top ? 2 : 0), (top ? 20 : 260) + td, SM_NAME - sm_lift + 2, 200, 22, sm_a(te));
        if (!fm.empty()) if (const BhTex* t = sm_text(fm, 1, 170, 14, top ? 2 : 0))
            bh_quad(t, 0, (float)t->ow, 0, (float)t->oh, (top ? 20.0f : 290.0f) + td, (top ? 190.0f : 460.0f) + td, SM_FORMY - sm_lift + 2, SM_FORMY - sm_lift + 16, sm_a(te, 0x00F0FFu));
    }
    // reel (fl_in: 14 frames from the side's edge; fl_out: 14 frames, then 15 to the edge; gone while DONE)
    float rq = 1;
    if (a.out >= 0) { float t = sm_now - a.out; rq = t < 14 ? 1 : sm_cl(1 - (t - 14) / 15); }
    else if (a.in >= 0) rq = sm_cl((sm_now - a.in) / 14);
    if (d.st == SM_DONE && (a.out < 0 || sm_now - a.out >= 29)) rq = 0;
    if (rq > 0) {
        float rx = (1 - rq) * 488 * dir, sy = top ? SM_TOP : SM_BOT;
        uint32_t ca = sm_a(rq);
        sm_at(sm_piece(waiting ? "strip_off" : top ? "strip_p1" : "strip_p2"), rx, sy, -1, -1, ca);
        char tg[16];
        if (d.human) snprintf(tg, sizeof tg, "tag_p%d_%s", ts_host ? ts_tag : d.pad + 1, l ? "es" : "en"); else snprintf(tg, sizeof tg, "tag_com");
        if (ts_host && ts_tag > 4) ts_tag_draw((top ? 35.0f : 445.0f) + rx, sy + 20, ca);
        else if (const BhTex* t = sm_piece(tg)) {
            float h = 24, w = h * t->ow / t->oh;
            if (w > 60) { w = 60; h = w * t->oh / t->ow; }
            float cx = (top ? 35.0f : 445.0f) + rx, cy = sy + 20;
            sm_at(t, cx - w / 2, cy - h / 2, w, h, ca);
        }
        // chips: fl_reel_up/down = rows slide one strip in 8 frames; fl_form = window closes right to left in 17 frames, contents swap, opens in 17
        float L = (top ? 70.0f : 24.0f) + rx, R = L + 56 * 7, cx0 = -1e4f, cx1 = 1e4f, cy0 = -1e4f, cy1 = 1e4f;
        bool forms = d.st == SM_DONE ? a.oforms && sm_cell(d.pos).n > 1 && !sm_random(d.pos) : sm_forms(d), plain = false;
        float wt = sm_now - a.wipe;
        if (a.wipe >= 0 && wt < 34) {
            cx1 = wt < 17 ? R - (R - L) * wt / 17 : L + (R - L) * (wt - 17) / 17;
            if (wt < 18) { forms = a.wforms; plain = true; }
        }
        float rt = sm_now - a.row, dy = 0;
        bool sliding = a.row >= 0 && rt < 8 && !forms && !plain;
        if (sliding) { dy = a.rdir * 40 * (1 - rt / 8); cy0 = sy; cy1 = sy + 40; }
        float sc, scur;
        sm_chip_s(a, sc, scur);
        int cur = forms ? f : d.pos % 7;
        auto chip = [&](int mi, int i, float y, float s, float s2, bool cursor, bool dim = false) {
            uint32_t cc = dim ? sm_a(rq, 0x505050) : ca;   // BT3: darkened, not faded
            float x = L + 56 * i, ccx = x + 25, ccy = y + 17;
            auto q = [&](const BhTex* t, float x0, float y0, float w, float h, float ss) {
                if (!t) return;
                if (w < 0) { w = (float)t->ow; h = (float)t->oh; }
                float X0 = ccx + (x0 - ccx) * ss, X1 = ccx + (x0 + w - ccx) * ss, Y0 = ccy + (y0 - ccy) * ss, Y1 = ccy + (y0 + h - ccy) * ss;
                sm_qc(t, 0, (float)t->ow, 0, (float)t->oh, X0, X1, Y0, Y1, cc, cx0, cx1, cy0, cy1);
            };
            if (mi == -1) q(sm_piece("cell_x"), x + 2, y + 2, -1, -1, s);
            else q(sm_small(mi == -3 ? SM_LOCKED : mi), x + 2, y + 2, 46, 30, s);
            cc = ca;   // only the face darkens, not its frame nor the cursor
            q(sm_piece("cell_frame"), x, y, -1, -1, s);
            if (cursor) q(sm_piece("cursor"), x - 2, y - 2, -1, -1, s2);
        };
        auto row_mi = [&](bool fr, int r0, int i) { return fr ? (i < cl.n ? cl.ids[i] : -1) : (r0 + i < n ? (sm_open(r0 + i) ? sm_cell(r0 + i).ids[0] : -3) : -2); };   // -3 locked
        int r0 = forms ? 0 : d.pos / 7 * 7;
        if (plain && !forms) r0 = d.pos / 7 * 7;
        if (sliding) for (int i = 0; i < 7; i++) { int mi = row_mi(false, a.rold, i); if (mi != -2) chip(mi, i, sy + 3 + dy - a.rdir * 40, 1, 1, false); }
        for (int pass = 0; pass < 2; pass++)
            for (int i = 0; i < 7; i++) {
                bool isc = i == cur && !plain && !waiting;
                if ((pass == 1) != isc) continue;
                int mi = row_mi(forms, r0, i);
                if (mi == -2) continue;
                float s = 1;
                if (isc) s = sc;
                else if (!plain && !waiting && i == a.offi && a.off >= 0 && sm_now - a.off < 4) s = 1.16f - 0.04f * (sm_now - a.off);
                chip(mi, i, sy + 3 + dy, s, scur, isc, !forms && mi >= 0 && sm_pd_dup(d, r0 + i));
            }
        if (d.st == SM_GRID && !waiting && !forms && !plain && n > 7) {   // the rows go on: TTT arrows over and under the middle chip, bobbing outward
            const BhTex* au = sm_piece_rot("arrow_l", true);
            const BhTex* ad = sm_piece_rot("arrow_r", true);
            float bob = 2.0f * (0.5f - 0.5f * cosf(sm_now * 6.2832f / 24.0f)), ax = 240;   // fixed at the screen's centre (the divider)
            if (au) { float w = au->ow * 1.0f, h = au->oh * 1.0f; sm_at(au, ax - w / 2, sy - h * 0.55f - bob, w, h, ca); }
            if (ad) { float w = ad->ow * 1.0f, h = ad->oh * 1.0f; sm_at(ad, ax - w / 2, sy + 40 - h * 0.45f + bob, w, h, ca); }
        }
    }
    if (sm_pdm && sm_pt[d.team & 1].n && ((d.st == SM_DONE && !sm_pt[d.team & 1].fin) || sm_now - sm_pt[d.team & 1].to < 30)) sm_pd_strip(k);   // FIN or a slot chosen: the strip leaves
    // colour and customize boxes slide 232 toward the side's edge with their alpha
    float q0 = sm_box_q(d, a, 0), q1 = sm_box_q(d, a, 1), bx = top ? 4.0f : 476.0f - SM_BW, tr = SM_BW + 8;
    if (q0 > 0.01f) sm_box_col(c, k, bx + (1 - q0) * tr * dir, q0);
    if (q1 > 0.01f) sm_box_cus(k, bx + (1 - q1) * tr * dir, q1);
}
// ---- map phase drawing (grid page draw, as the character phase): the map's big render full screen with BT3's cross fade (+5/128 a
// frame), name band, reel of 6 map chips + the music chip (TTT strip pieces), song plate, time/senzu panel at the top right, title over
bool psp_sel_map_img(int map, int kind, int l, std::vector<uint32_t>& px, int* w, int* h);
static const BhTex* mp_img(int m, int kind) {
    int l = kind == 2 ? sm_lang() : 0;
    char k[32];
    snprintf(k, sizeof k, "%c:%d:%d", "MTN"[kind], m, l);
    return sm_get(k, [m, kind, l](std::vector<uint32_t>& px, int* w, int* h) {
        bool r = psp_sel_map_img(m, kind, l, px, w, h);
        if (!r) printf("sel81: fase de mapa: sin imagen %d del mapa %d\n", kind, m);
        return r;
    }, kind == 0);
}
// the game's Random big render (char_select/renders entry 254, after the 70 menu renders from 184)
static const BhTex* sm_rbig() {
    return sm_get("b:random", [](std::vector<uint32_t>& px, int* w, int* h) {
        return sm_file(psp_assets_dir() + "/Shared/" + psp_shared_rel("Menus/char_select/renders") + "/254_render_random.rhg.png", px, w, h);
    }, true);
}
// a sprite whose left (fl), right (fr) and top (ft) edges fade to transparent (Gouraud triangles), screen units
static void sm_quad_fade(const BhTex* t, float u0, float u1, float v0, float v1, float x0, float x1, float y0, float y1, uint32_t col, float fl, float fr, float ft) {
    if (!t || x1 <= x0 || y1 <= y0) return;
    fl = std::min(fl, (x1 - x0) * 0.45f); fr = std::min(fr, (x1 - x0) * 0.45f); ft = std::min(ft, (y1 - y0) * 0.45f);
    bh_quad(t, 0, 0, 0, 0, 0, 0, 0, 0, 0);   // binds the texture and the blend as any sprite (an empty one)
    const float xs[4] = {x0, x0 + fl, x1 - fr, x1}, ys[3] = {y0, y0 + ft, y1};
    const uint32_t N = 36, need = N * 24;
    if (bh_vpos + need > 4 * 0x8000) bh_vpos = 0;
    uint32_t v = bh_vbuf + bh_vpos, p = v, a0 = col >> 24;
    bh_vpos = (bh_vpos + (need + 47) / 48 * 48) % (4 * 0x8000);
    auto vx = [&](int i, int j) {
        float x = xs[i], y = ys[j], f[2] = {u0 + (x - x0) / (x1 - x0) * (u1 - u0), v0 + (y - y0) / (y1 - y0) * (v1 - v0)}, q[3] = {x, y, 0};
        uint32_t a = (fl > 0 && i == 0) || (fr > 0 && i == 3) || (ft > 0 && j == 0) ? 0 : a0;
        memcpy(psp_p(p), f, 8); psp_s32(p + 8, (col & 0xFFFFFFu) | a << 24); memcpy(psp_p(p + 12), q, 12); p += 24;
    };
    for (int j = 0; j < 2; j++) for (int i = 0; i < 3; i++) { vx(i, j); vx(i + 1, j); vx(i, j + 1); vx(i + 1, j); vx(i + 1, j + 1); vx(i, j + 1); }
    bh_w(0x50, 1);
    bh_w(0x10, ((v >> 24) & 0xF) << 16); bh_w(0x01, v); bh_w(0x04, (3u << 16) | N);
    bh_w(0x50, 0);
}
static void mp_cover(const BhTex* t, float a) {
    float ar = (float)t->ow / t->oh, sa = 480.0f / SM_BAR, u0 = 0, u1 = (float)t->ow, v0 = 0, v1 = (float)t->oh;
    if (ar > sa) { float cw = t->oh * sa; u0 = (t->ow - cw) / 2; u1 = u0 + cw; } else { float chh = t->ow / sa; v0 = (t->oh - chh) / 2; v1 = v0 + chh; }
    bh_quad(t, u0, u1, v0, v1, 0, 480, 0, SM_BAR, sm_a(a));
}
static const float MP_BAND0 = 139, MP_RY0 = 171, MP_RH = 50, MP_P = 71, MP_RL = 10, MP_K = 1.28f, MP_SY0 = 229, MP_PS = 0.75f, MP_PY = 36, MP_FY0 = 26, MP_FY1 = 251, MP_FA = 0.55f, MP_LIFT = 20, MP_BLIFT = 11, MP_BTR = 439, MP_RTR = 101, MP_VSW = 168, MP_VSH = 108.5f;
static const BhTex* mp_band() {   // black, fading out to both sides
    return sm_get("gband", [](std::vector<uint32_t>& px, int* w, int* h) {
        *w = 128; *h = 8; px.resize(128 * 8);
        for (int y = 0; y < 8; y++) for (int x = 0; x < 128; x++) { float t = std::min(1.0f, std::min(x, 127 - x) / 28.0f); t = t * t * (3 - 2 * t); px[y * 128 + x] = (uint32_t)(t * 0.6f * 255.0f + 0.5f) << 24; }
        return true;
    });
}
static void mp_draw(const Ctx& c) {
    mp_seen = psp_l32(0x08A78E14u);
    if (sn.on) sn.hv = mp_seen;   // net: the select still draws (sn_tick)
    sm_frame++;
    static uint32_t lvb = 0;
    uint32_t vb = psp_l32(0x08A78E14u), dvb = lvb && vb > lvb && vb - lvb < 8 ? vb - lvb : 1;
    lvb = vb;
    sm_now += (float)dvb;
    if (!bh_vbuf) bh_vbuf = psp_reserve(BH_VSIZE);
    int l = sm_lang();
    bool bgm = mp.foc == MP_BGM, mus = bgm || (mp.foc == MP_GRID && mp.col == MP_BGM_COL);
    float lt = bgm ? 1.0f : 0.0f, ls = dvb / 18.0f;   // BT3 fl_bgm / fl_bgm_cansel: 18 frames, the band rises 21 of the reel's 38
    mp.lift = mp.lift < lt ? std::min(lt, mp.lift + ls) : std::max(lt, mp.lift - ls);
    float t = sm_now - mp.t0, xq = mp.xk ? sm_cl((sm_now - mp.xt) / 9) : 0, q = sm_cl((t - 9) / 9) * (1 - xq);   // BT3 fl_map: pieces in at 9..18; cancel / vs: out in 9
    float bx = -(1 - q) * MP_BTR, ry = (1 - q) * MP_RTR;
    const float MP_BAND = MP_BAND0 - MP_BLIFT * mp.lift, MP_RY = MP_RY0 - MP_LIFT * mp.lift + ry, MP_SY = MP_SY0 - MP_LIFT * mp.lift + ry;
    const BhTex* mbar = sm_piece(mus ? "music_bar_on" : "music_bar");   // song bar and its icon tab in one piece (480x48: tab over the bar's right end)
    // the chosen fighters, translucent behind: a team on each side (2 = the partner further out, behind); g blends from the character
    // phase's render (place, size, half clip, opaque) to the map phase's in 18 frames (BT3 fl_map), back in 9 (cancel, fl_vs)
    float g = mp.xk ? 1 - xq : sm_cl(t / 18), vo = 0;
    bool vs = mp.xk == MP_X_VS;
    const BhTex* vl = vs ? sm_piece("vs") : nullptr;
    if (vs) vo = sm_cl((sm_now - mp.xt - (vl ? 45 : 10)) / 19);   // fl_vs end: out to the sides and gone in 19 frames
    if (!vs) sc_mark(1);
    int fz = sc_frozen();   // VS: the scene's last frame (1 map, 2 with models), faded into the 2D map image at the end
    bool p3 = sc_ready() || fz, m3 = (sc_ready() && sc_models()) || fz == 2, bgc = !fz && sc_bg_now();   // bgc: 3D models over the 2D image
    bh_begin();
    const BhTex* nb = mp_img(mp.bg, 0);
    const BhTex* ob = mp.bgp >= 0 && mp.fade < 1 ? mp_img(mp.bgp, 0) : nullptr;
    if (nb) mp.fade = std::min(1.0f, mp.fade + dvb * 5.0f / 128.0f);
    if (!p3 || bgc) {
        if (ob) mp_cover(ob, 1);
        if (nb) mp_cover(nb, ob ? mp.fade : 1);
    }
    if (p3 || bgc) {
        bh_end();
        if (bgc) bh_w(0x00, 0xFC0000u | (uint32_t)(SM_BAR / 2) << 8);   // gpu.cpp: the image copied for the scene of this frame end
        if (p3) bh_w(0x00, 0xF30000u);   // last frame's 3D
        bh_begin();
        if (fz && vo > 0 && nb) mp_cover(nb, vo);
    }
    static int logs = 0, lk = -1;
    if (int k = p3 | bgc << 1 | m3 << 2 | fz << 3; k != lk && logs < 30) { lk = k; logs++; printf("sel81: fase de mapa: fondo %s, luchadores %s%s\n", bgc ? "imagen 2D bajo los modelos" : p3 ? "3D" : "imagen 2D", m3 ? "en 3D" : "en 2D", fz ? ", VS sobre el ultimo cuadro 3D" : ""); }
    for (int tm = 0; tm < 2; tm++) {
        int ks[2], nk = 0;
        for (int i = 0; i < sm.n && nk < 2; i++) if (sm.s[sm.ord[i]].team == tm) ks[nk++] = sm.ord[i];
        for (int j = nk - 1; j >= 0; j--) {
            const SmSide& d = sm.s[ks[j]];
            if (d.pos < 0 || d.pos >= sm_cells()) continue;
            bool rn = sm_random(d.pos), hid = sn_hid(tm);
            if (hid && !vs) continue;   // net: the rival team shows only in the VS, as 2D renders
            if (m3 && !rn && !hid) continue;   // the 3D models stand there; Random has none: its 2D render
            const RosterCell& cl = sm_cell(d.pos);
            const BhTex* b = rn ? sm_rbig() : sm_big(cl.ids[d.form < cl.n ? d.form : 0], d.col + (d.dmg == 2 ? 64 : 0));
            if (!b) continue;
            float cx = nk > 1 ? (j ? 58.0f : 150.0f) : 110.0f, y0 = MP_FY0, y1 = MP_FY1, lo = -480, hi = 960, al;
            if (nk > 1) { y1 = MP_RY0 - MP_LIFT * mp.lift; y0 = y1 - (MP_FY1 - MP_FY0) / 2; }   // a team of 2: half size, the cut on the reel's top edge
            if (tm) cx = 480.0f - cx;
            bool back = !mp.d3 && !hid && ks[j] == sm.vis[tm] && !(vs && nk > 1);   // VS in a team of 2: the pair leaves as a group, no return to the character phase's place
            if (back) {
                float c0 = tm ? 360.0f : 120.0f, l0 = tm ? 241.0f : 0.0f, h0 = tm ? 480.0f : 239.0f;
                cx = c0 + (cx - c0) * g; y0 = SM_RY0 + (y0 - SM_RY0) * g; y1 = SM_RY1 + (y1 - SM_RY1) * g;
                lo = l0 + (lo - l0) * g; hi = h0 + (hi - h0) * g; al = 1 + (MP_FA - 1) * g;
            } else al = vs ? MP_FA + (1 - MP_FA) * (1 - g) : MP_FA * g;
            cx += (tm ? 120.0f : -120.0f) * vo; al *= 1 - vo;
            if (al <= 0.003f) continue;
            float ww = (y1 - y0) * b->ow / (float)b->oh, x0 = cx - ww / 2, x1 = cx + ww / 2, u0 = 0, u1 = (float)b->ow, k0 = (float)b->ow / ww;
            if (x0 < lo) { u0 += (lo - x0) * k0; x0 = lo; }
            if (x1 > hi) { u1 -= (x1 - hi) * k0; x1 = hi; }
            if (x1 <= x0) continue;
            if (tm && !rn) { float tu = u0; u0 = (float)b->ow - tu; u1 = (float)b->ow - u1; }   // Random's render is not mirrored
            float gk = back ? g : 1.0f;   // the fades grow as the render leaves the character phase's place
            float fw = 0.12f * (x1 - x0) * gk;   // teams of 2: both sides and the top; alone: only the side toward the centre
            sm_quad_fade(b, u0, u1, 0, (float)b->oh, x0, x1, y0, y1, sm_a(al), nk > 1 || tm ? fw : 0.0f, nk > 1 || !tm ? fw : 0.0f, nk > 1 ? 0.12f * (y1 - y0) * gk : 0.0f);
        }
    }
    if (const BhTex* wt = !mp.d3 && !vs && g < 1 ? sm_white() : nullptr) bh_quad(wt, 0, 8, 0, 8, 239, 241, 0, SM_BAR, sm_a(1 - g, 0));
    if (!mp.xk && t < 2) { sm_piece("vs"); sm_piece("vs_glow"); }   // asked early: the loader is asynchronous
    if (!mp.xk && t < 30) { sm_xo = sm_cl(t / 9); for (int sd = 0; sd < 2; sd++) if (!sn_hid(sd)) sm_side_draw(c, sm.vis[sd]); sm_xo = -1; }   // plates out; reel and boxes end their own out
    if (const BhTex* gb = mp_band()) bh_quad(gb, 0, 128, 0, 8, bx, 480 + bx, MP_BAND, MP_BAND + 28, 0xFFFFFFFFu);
    int cm = mp_id(mp.row, mp.col) >= 0 ? mp_id(mp.row, mp.col) : mp.bg;
    if (const BhTex* tn = mp_img(cm, 2)) { float h = 24, w = h * tn->ow / tn->oh; if (w > 380) { w = 380; h = w * tn->oh / tn->ow; } sm_at(tn, 240 - w / 2 + bx, MP_BAND + 14 - h / 2, w, h); }
    // reel
    sm_at(sm_piece("strip_off"), 0, MP_RY, 480, MP_RH);
    const SmAnim& a = mp.an;
    float rt = sm_now - a.row, dy = 0, cy0 = -1e4f, cy1 = 1e4f;
    bool sliding = a.row >= 0 && rt < 9;
    if (sliding) { dy = a.rdir * MP_RH * (1 - rt / 9); cy0 = MP_RY; cy1 = MP_RY + MP_RH; }
    float sc, scur;
    sm_chip_s(a, sc, scur);
    auto chip = [&](int r, int i, float y, float s, float s2, bool cursor) {
        float x = MP_RL + MP_P * i, ccx = x + 32, ccy = y + 22, k = MP_K;
        auto q = [&](const BhTex* t, float x0, float y0, float w, float h, float ss) {
            if (!t) return;
            if (w < 0) { w = (float)t->ow * k; h = (float)t->oh * k; }
            float X0 = ccx + (x0 - ccx) * ss, X1 = ccx + (x0 + w - ccx) * ss, Y0 = ccy + (y0 - ccy) * ss, Y1 = ccy + (y0 + h - ccy) * ss;
            sm_qc(t, 0, (float)t->ow, 0, (float)t->oh, X0, X1, Y0, Y1, 0xFFFFFFFFu, -1e4f, 1e4f, cy0, cy1);
        };
        if (i == MP_BGM_COL) {   // the music icon at the reel's end, joined to the song bar: not a cell
            const BhTex* mi = sm_piece("music_icon");
            if (mbar) return;   // the bar piece carries its icon
            ccx = 458;
            if (mi) q(mi, ccx - 23, ccy - 15, 46, 30, s);
            return;
        } else {
            int m = mp_id(r, i);
            if (m < 0) { if (r * MP_COLS + i >= (int)mp.ids.size()) return; q(sm_small(SM_LOCKED), x + 2 * k, y + 2 * k, 46 * k, 30 * k, s); }
            else q(mp_img(m, 1), x + 2 * k, y + 2 * k, 46 * k, 30 * k, s);
        }
        q(sm_piece("cell_frame"), x, y, -1, -1, s);
        if (cursor) q(sm_piece("cursor"), x - 2 * k, y - 2 * k, -1, -1, s2);
    };
    if (sliding) for (int i = 0; i < MP_COLS; i++) chip(a.rold, i, MP_RY + 3 + dy - a.rdir * MP_RH, 1, 1, false);
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i <= MP_BGM_COL; i++) {
            bool isc = i == mp.col && mp.foc != MP_PANEL;
            if ((pass == 1) != isc) continue;
            float s = isc ? sc : (i == a.offi && a.off >= 0 && sm_now - a.off < 4 ? 1.16f - 0.04f * (sm_now - a.off) : 1.0f);
            chip(mp.row, i, MP_RY + 3 + (i == MP_BGM_COL ? 0 : dy), s, scur, isc);
        }
    float ra = 0.9f * q * sm_cl(1 - 2 * mp.lift), ba = 0.9f * q * sm_cl(2 * mp.lift - 1);   // BT3: reel arrows 0.9, out in 9 frames, then the song arrows in 9
    if (mp.rows > 1 && mp.foc != MP_PANEL && ra > 0) {   // more rows: the TTT arrows over and under the middle of the 6 chips
        const BhTex* au = sm_piece_rot("arrow_l", true);
        const BhTex* ad = sm_piece_rot("arrow_r", true);
        float bob = 2.0f * (0.5f - 0.5f * cosf(sm_now * 6.2832f / 24.0f)), ax = MP_RL + (MP_COLS * MP_P - 7) / 2;
        if (au) sm_at(au, ax - au->ow / 2.0f, MP_RY - au->oh * 0.55f - bob, -1, -1, sm_a(ra));
        if (ad) sm_at(ad, ax - ad->ow / 2.0f, MP_RY + MP_RH - ad->oh * 0.45f + bob, -1, -1, sm_a(ra));
    }
    // song plate
    if (mbar) { float h = 480.0f * mbar->oh / mbar->ow; sm_at(mbar, 0, MP_SY + 22 - h, 480, h); }   // bottom on the button bar, height from the piece
    else sm_at(sm_piece(mus ? "color_row_on" : "color_row"), 0, MP_SY, 480, 22);
    if (const BhTex* wt = mus && !mbar ? sm_white() : nullptr) {   // selected with its icon: yellow outline
        const uint32_t Y = 0xFF00FFFFu;
        bh_quad(wt, 0, 8, 0, 8, 0, 480, MP_SY, MP_SY + 1.5f, Y); bh_quad(wt, 0, 8, 0, 8, 0, 480, MP_SY + 20.5f, MP_SY + 22, Y);
        bh_quad(wt, 0, 8, 0, 8, 0, 1.5f, MP_SY, MP_SY + 22, Y); bh_quad(wt, 0, 8, 0, 8, 478.5f, 480, MP_SY, MP_SY + 22, Y);
    }
    const auto& songs = sm_songs();
    std::string sn = mp.song < (int)songs.size() ? songs[mp.song][l] : std::to_string(mp.song + 1);
    sm_text_at(sm_text(sn, 3, 400, 16, 0), 14, MP_SY + 3, 400, 16);
    if (ba > 0) {
        const BhTex* au = sm_piece_rot("arrow_l", true);
        const BhTex* ad = sm_piece_rot("arrow_r", true);
        float bob = 2.0f * (0.5f - 0.5f * cosf(sm_now * 6.2832f / 24.0f));
        if (au) sm_at(au, 240 - au->ow / 2.0f, MP_SY - au->oh * 0.6f - bob, -1, -1, sm_a(ba));
        if (ad) sm_at(ad, 240 - ad->ow / 2.0f, MP_SY + 22 - ad->oh * 0.4f + bob, -1, -1, sm_a(ba));
    }
    // time and senzu (TTT S+0x214 +8, +0xC, +0x10) and the CPU level of each COM row: Square / its key enters
    bool pn = mp.foc == MP_PANEL;
    int pr = mp_prows(), pb = mp_pbase();
    if (pr > 0) {
    uint32_t pa = sm_a((pn ? 1.0f : 0xD8 / 255.0f) * q);
    const float S = std::min(MP_PS, 99.0f / (10 + 22 * pr)), PX = 240 - 86 * S;   // centred, scaled; 6 rows still end above the map band
    auto opt = [](const char* n) { return sm_origins().count(n) ? sm_piece(n) : nullptr; };   // optional game pieces (origen.txt)
    const BhTex* ic[2] = {opt("time_icon"), opt("senzu_icon")};
    const BhTex* inf = opt("time_inf");
    sm_at(sm_piece("color_box"), PX, MP_PY, 172 * S, (10 + 22 * pr) * S, pa);
    static const char* TV[2][5] = {{"60 s", "120 s", "180 s", "240 s", "No limit"}, {"60 s", "120 s", "180 s", "240 s", "Sin límite"}};
    static const char* LV[2][7] = {{"Standing", "Very weak", "Weak", "Normal", "Strong", "Very strong", "Master"}, {"De pie", "Muy débil", "Débil", "Normal", "Fuerte", "Muy fuerte", "Maestro"}};
    const char* LB[3] = {l ? "Tiempo" : "Time", l ? "Senzu A" : "Senzu A", l ? "Senzu B" : "Senzu B"};
    for (int r = 0; r < pr; r++) {
        float ry = MP_PY + (6 + 22 * r) * S;
        bool on = pn && mp.prow == r, cpu = r >= pb;
        sm_at(sm_piece(on ? "color_row_on" : "color_row"), PX + 6 * S, ry, 160 * S, 20 * S, pa);
        const BhTex* ri = cpu ? nullptr : ic[r ? 1 : 0];
        if (ri) { float ih = 16 * S, iw = ih * ri->ow / ri->oh; sm_at(ri, PX + 9 * S, ry + 2 * S, iw, ih, pa); }
        std::string lb;
        if (cpu && sm_pdm) lb = "CPU";   // PD: the rival is a team, not one fighter
        else if (cpu) { const SmSide& d = sm.s[mp.cside[r - pb]]; lb = sm_random(d.pos) ? (l ? "Aleatorio" : "Random") : sm_name(c, sm_cell(d.pos).ids[d.form < sm_cell(d.pos).n ? d.form : 0]); }
        else lb = LB[r];
        sm_text_at(sm_text(lb, 3, 70, 14, 0), PX + (ri ? 28 : 12) * S, ry + 3 * S, 70 * S, 14 * S, pa);
        if (!cpu && !r && mp.tsel == 4 && inf) { float ih = 12 * S, iw = ih * inf->ow / inf->oh; sm_at(inf, PX + 120 * S - iw / 2, ry + 4 * S, iw, ih, pa); }
        else {
            std::string v = cpu ? LV[l][mp.lv[r - pb] + 1] : r ? std::to_string(mp.sz[r - 1]) : TV[l][mp.tsel];
            sm_text_at(sm_text(v, 3, 64, 14, 1), PX + 88 * S, ry + 3 * S, 64 * S, 14 * S, pa);
        }
        if (on) { float wob = ((sm_frame / 8) & 1 ? 1.5f : 0.0f) * S; sm_at(sm_piece("arrow_l"), PX + 82 * S + wob, ry + 4 * S, 8 * S, 11 * S); sm_at(sm_piece("arrow_r"), PX + 152 * S - wob, ry + 4 * S, 8 * S, 11 * S); }
    }
    }
    if (vl) {   // BT3 fl_vs logo (256x256 of 512x448 = 240x155 here): turns in 12 frames from 11 rising 12, pulses at 23, grows and fades from 45 in 19
        static const float SP[12] = {3.0f, 2.45f, 1.33f, 0.0f, -1.16f, -1.88f, -2.0f, -1.59f, -0.83f, 0.0f, 0.66f, 1.01f}, PU[7] = {1, 1.08f, 1.17f, 1.25f, 1.17f, 1.08f, 1};
        static const float GP[13] = {0.5f, 0.75f, 1, 1.25f, 1.17f, 1.08f, 1, 1.08f, 1.17f, 1.25f, 1.17f, 1.08f, 1};
        float tv = sm_now - mp.xt, sx = 1, sy = 1, va = 1, vy = 126, k = 0;
        if (tv >= 64 && !mp.vlog) { mp.vlog = true; printf("sel81: fase de mapa: VS terminada, la pagina del juego sigue activa\n"); }
        int ti = (int)tv;
        if (ti >= 11 && ti < 23) { sx = sy = SP[ti - 11]; va = (ti - 11) / 12.0f; vy += 12 * (1 - (ti - 11) / 12.0f); }
        else if (ti >= 23 && ti < 30) sx = sy = PU[ti - 23];
        else if (ti >= 45) { k = std::min(19.0f, tv - 44); sx = 1 + 0.0489f * k; sy = 1 + 0.0405f * k; va = 1 - 0.05f * k; vy += 0.6f * k; }
        auto fit = [](const BhTex* p, float& w, float& h) { w = MP_VSW; h = w * p->oh / p->ow; if (h > MP_VSH) { h = MP_VSH; w = h * p->ow / p->oh; } };
        if (const BhTex* gl = ti >= 23 ? sm_piece("vs_glow") : nullptr) {   // the glow behind: pulses at 23..35, fades with the logo
            float gs = ti < 36 ? GP[ti - 23] : 1, ga = 1 - 0.05f * k, w, h;
            fit(gl, w, h);
            if (ga > 0) bh_quad(gl, 0, (float)gl->ow, 0, (float)gl->oh, 235.3f - w * gs / 2, 235.3f + w * gs / 2, 125.4f - h * gs / 2, 125.4f + h * gs / 2, sm_a(ga));
        }
        if (ti >= 11 && va > 0) {
            float w, h, u0 = 0, u1 = (float)vl->ow, v0 = 0, v1 = (float)vl->oh;
            fit(vl, w, h);
            if (sx < 0) { std::swap(u0, u1); std::swap(v0, v1); sx = -sx; sy = -sy; }
            bh_quad(vl, u0, u1, v0, v1, 240 - w * sx / 2, 240 + w * sx / 2, vy - h * sy / 2, vy + h * sy / 2, sm_a(va));
        }
    }
    if (::sn.on && !mp.xk) sn_clock_bt3(416, 8, 1);
    bh_end();
    mp_replay = true;   // the title over everything but the button bar
    for (uint32_t t : mp.title) { Ctx c2 = c; c2.r[4] = t; c2.r[31] = 0; psp_call(c2, 0x089D1B94u); }
    mp_replay = false;
    mp.title.clear();
    static bool said = false;
    if (!said) { said = true; printf("sel81: dibujo de la fase de mapa activo\n"); }
}
// modern map select pieces: games/ttt/select_modern (art made for the port)
static const BhTex* mz_piece(const char* name) {
    return sm_get(std::string("z:") + name, [n = std::string(name)](std::vector<uint32_t>& px, int* w, int* h) {
        bool ok = sm_file("../../games/ttt/select_modern/" + n + ".png", px, w, h);
        if (!ok) printf("sel81: falta games/ttt/select_modern/%s.png\n", n.c_str());
        return ok;
    });
}
uint32_t icons_menu_code(int which, int* fam);
bool icons_raster(uint32_t code, int fam, int w, int h, std::vector<uint32_t>& px);
static const BhTex* mz_glyph(int which) {   // the port's own button picture (input/icons.h) for L / R on the device in use
    int fam = 0;
    uint32_t code = icons_menu_code(which, &fam);
    if (!code) return nullptr;
    char k[40];
    snprintf(k, sizeof k, "zg:%08X:%d", code, fam);
    return sm_get(k, [code, fam](std::vector<uint32_t>& px, int* w, int* h) { *w = 44; *h = 32; return icons_raster(code, fam, 44, 32, px); });
}
static const std::vector<std::array<std::string, 2>>& sm_songs() {   // the stage select songs (disc.h: originals renamed by mods, then the new ones)
    static std::vector<std::array<std::string, 2>> songs;
    int n = psp_songs_n();
    if ((int)songs.size() != n) { songs.resize((size_t)n); for (int i = 0; i < n; i++) songs[(size_t)i] = {psp_song_name(i, 0), psp_song_name(i, 1)}; }
    return songs;
}
void psp_song_row(int i);
// original stage select: the music row walks every song (0..8 and the mods' new ones); a new song's name goes on row 9 of the names texture
static bool ms_song_wrap(Ctx& c, void (*orig)(Ctx&)) {   // 0x08A0777C, music row handler (wraps 0..8 by itself)
    uint32_t o = c.r[4], d = psp_l32(o + 0x68);
    int n = psp_songs_n();
    if (!d || mp.on || mz.on) return false;
    uint32_t slot = o + 0x8C + 4 * psp_l32(o + 0x78), v = psp_l32(slot);
    if (n <= 9 && v < 9) return false;
    int32_t p = (int32_t)psp_l32(o + 0x80);
    if (p == -1 || (int32_t)psp_l32(o + 0x88) == -1) return false;
    uint32_t pad = 0x08B4E990u + (uint32_t)p * 0x58u, w0 = psp_l32(pad + 0x30), w1 = psp_l32(pad + 0x34);
    if (v >= 9 && psp_song_index(v) == 0) { psp_s32(slot, 0); v = 0; }   // a song no longer loaded
    if ((w0 & psp_l32(0x08A793D4u)) || (w0 & psp_l32(0x08A793D0u)) || (w1 & 8) || !(w1 & 3)) return false;
    mpm_sfx(c, 1, 3);
    int i = psp_song_index(v);
    i = (w1 & 1) ? (i + n - 1) % n : (i + 1) % n;
    uint32_t nv = (uint32_t)psp_song_code(i), b = d + 0x214;
    psp_s32(slot, nv);
    if (psp_l32(b + 4) != nv) {
        Ctx c2 = c; c2.r[4] = psp_l32(0x08A78EE8u); c2.r[5] = 0; c2.r[6] = 0; c2.r[7] = (uint32_t)psp_song_entry(i); c2.r[8] = 0; c2.r[9] = 0; c2.f[12].f = 0.0f; c2.r[31] = 0;
        psp_call(c2, 0x0883A430u);
        psp_s32(b + 4, nv);
    }
    return true;
}
static void ms_page(Ctx& c, void (*orig)(Ctx&)) {   // 0x089F6688, music bar: the name holder plays AGS animation 7 + song
    uint32_t pg = c.r[4], o = psp_l32(pg + 0xC), b = 0;
    if (o) {
        uint32_t e = psp_l32(o + 0x40) + 0xB0;
        Ctx c2 = c; c2.r[4] = o + (int32_t)(int16_t)psp_l16(e); c2.r[31] = 0;
        psp_call(c2, psp_l32(e + 4));
        b = c2.r[2];
    }
    if (!b) { orig(c); return; }
    uint32_t v = psp_l32(b + 4);
    int i = psp_song_index(v);
    uint32_t dv = i < 9 ? (uint32_t)i : 8u;
    psp_song_row(i < 9 ? 8 : i);
    if (dv == v) { orig(c); return; }
    { static int n = 0; if (n < 8) { n++; printf("musica: menu original muestra la cancion %d (codigo 0x%X) en la fila 9\n", i + 1, v); fflush(stdout); } }
    psp_s32(b + 4, dv);
    orig(c);
    psp_s32(b + 4, v);
    psp_s32(pg + 0x80, v);
}
static void mz_txt(const std::string& s, int kind, float x, float y, float w, float h, int al, uint32_t col, int CH = 14, int mg = 2) {   // text drawn smaller than its cell: no clipped glyphs
    float k = h / CH;
    sm_text_at(sm_text(s, kind, (int)(w / k + 0.5f), CH, al, mg), x, y, w, h, col);
}
static void mz_draw(const Ctx& c) {
    int l = sm_lang();
    float t = sm_now, a = sm_cl((t - mz.t0) / 12);
    uint32_t W = sm_a(a);
    int m = mz_map();
    const float TAU = 6.2832f, SC = 1.02f, DX = 2.0f * sinf(t / 240 * TAU), DY = 1.5f * sinf(t / 300 * TAU), YB = MZ_BAR;
    float xq = mz.xt >= 0 ? sm_cl((t - mz.xt) / MZ_XN) : 0, xe = xq * xq * (3 - 2 * xq);   // leaving: the art opens around the circle, the 3D grows to the whole screen, a glow ends it
    float ZA = 1 + 1.1f * xe, ZP = 1 + 0.65f * xe, art = 1 - sm_cl((xq - 0.6f) / 0.4f);
    auto px = [&](float x) { return MZ_PX + (240 + (x - 240) * SC + DX - MZ_PX) * ZA; };
    auto py = [&](float y) { return MZ_PY + (136 + (y - 136) * SC + DY - MZ_PY) * ZA; };
    auto clipq = [&](const BhTex* p, float u0, float u1, float v0, float v1, float X0, float X1, float Y0, float Y1, uint32_t col) {   // a quad cut to the screen above the bar
        if (X1 <= X0 || Y1 <= Y0) return;
        float ku = (u1 - u0) / (X1 - X0), kv = (v1 - v0) / (Y1 - Y0);
        if (X0 < 0) { u0 -= X0 * ku; X0 = 0; }
        if (Y0 < 0) { v0 -= Y0 * kv; Y0 = 0; }
        if (X1 > 480) { u1 -= (X1 - 480) * ku; X1 = 480; }
        if (Y1 > YB) { v1 -= (Y1 - YB) * kv; Y1 = YB; }
        if (X1 > X0 && Y1 > Y0) bh_quad(p, u0, u1, v0, v1, X0, X1, Y0, Y1, col);
    };
    auto layer = [&](const BhTex* p, float x0, float y0, float x1, float y1, uint32_t col) {   // a drifting full-art layer, cut at the bar
        if (!p) return;
        col = (col & 0xFFFFFFu) | (uint32_t)((col >> 24) * art + 0.5f) << 24;
        if (xq > 0) { clipq(p, 0, (float)p->ow, 0, (float)p->oh, px(x0), px(x1), py(y0), py(y1), col); return; }
        float X0 = px(x0), X1 = px(x1), Y0 = py(y0), Y1 = py(y1), v1 = (float)p->oh;
        if (Y1 > YB) { v1 *= (YB - Y0) / (Y1 - Y0); Y1 = YB; }
        bh_quad(p, 0, (float)p->ow, 0, v1, X0, X1, Y0, Y1, col);
    };
    if (const BhTex* wt = sm_white()) { bh_begin(); bh_quad(wt, 0, 8, 0, 8, 0, 480, 0, YB, 0xFF000000u); bh_end(); }   // the page is ours down to the button bar (drawn before the page): nothing of earlier frames under the art's soft alpha
    mz_scis(true);
    bh_begin();
    auto cover = [&](int mm, float al, float zm) {   // the map in the circle (centre 376,108, radius 207): its render, cropped
        const BhTex* b = mp_img(mm, 0);
        if (!b || al <= 0) return;
        float X0 = xq > 0 ? 160 : px(160), X1 = 480, Y0 = 0, Y1 = YB, sw = (float)b->ow, sh = (float)b->oh, yf = xq > 0 ? 272 : py(272);
        float k = std::max((X1 - X0) / sw, (yf - Y0) / sh) * zm, uw = (X1 - X0) / k, vh = (Y1 - Y0) / k, u0 = (sw - uw) / 2, v0 = (sh - (yf - Y0) / k) / 2;
        if (xq > 0) clipq(b, u0, u0 + uw, v0, v0 + vh, MZ_PX + (X0 - MZ_PX) * ZP, MZ_PX + (X1 - MZ_PX) * ZP, MZ_PY + (Y0 - MZ_PY) * ZP, MZ_PY + (Y1 - MZ_PY) * ZP, sm_a(al * a));
        else bh_quad(b, u0, u0 + uw, v0, v0 + vh, X0, X1, Y0, Y1, sm_a(al * a));
    };
    if (mz.on) sc_mark(2);
    int s3 = sc_shown();   // the 3D map with its cman loop (scene3d.inc): pasted under the circle, the 2D render over it until its own 3D is ready
    if (s3 >= 0) { bh_end(); if (xq > 0) bh_w(0x00, 0xE00000u | (std::min(511u, (uint32_t)(ZP * 128)) | 10u << 9 | 3u << 13)); bh_w(0x00, 0xF30000u | (uint32_t)(MZ_BAR * 4)); bh_begin(); }   // the shown 3D stays until the next map's 3D replaces it (no 2D in between)
    else cover(m, 1, 1);
    static int lg3 = 0, lm3 = -9;
    if (s3 == m && m != lm3) { lm3 = m; if (lg3++ < 40) printf("sel81: menu moderno: mapa %d en 3D en el circulo\n", m); }
    layer(mz_piece("bg"), 0, 0, 480, 272, W);
    float tw = 0.5f + 0.5f * sinf(t / 50 * TAU);
    layer(mz_piece("stars_a"), 0, 0, 480, 272, sm_a(a * tw));
    layer(mz_piece("stars_b"), 0, 0, 480, 272, sm_a(a * (1 - tw)));
    layer(mz_piece("ring"), 160, 0, 480, 272, sm_a(a * (0.8f + 0.2f * sinf(t / 45 * TAU))));
    float glow = sm_cl((xq - 0.35f) / 0.65f);
    if (xq > 0) { a *= 1 - sm_cl(xq * 4); W = sm_a(a); }
    static const char* TAB[2][3] = {{"Rules", "Stage", "Music"}, {"Ajustes de reglas", "Escenario", "Música de fondo"}};
    int tb = mz.tab;
    float tf = sm_cl((t - mz.tt) / 8), te = 1 - (1 - tf) * (1 - tf);
    mz_txt(TAB[l][tb], 2, 48 + 14 * mz.tdir * (1 - te), 13.2f, 120, 18.6f, 1, sm_a(a * tf), 20);   // taller cell: outline and descenders fit
    float ab = 1.2f * sinf(t / 16 * TAU / 4);
    if (tb > 0) { sm_at(mz_piece("arrow_l"), 20 - ab, 5.5f, 4, 6, W); sm_at(mz_glyph(0), 25.5f, 4, 11, 8, W); mz_txt(TAB[l][tb - 1], 3, 38, 4.5f, 62, 7, 0, sm_a(a * 0.75f)); }
    if (tb < 2) { sm_at(mz_piece("arrow_r"), 192 + ab, 5.5f, 4, 6, W); sm_at(mz_glyph(1), 180.5f, 4, 11, 8, W); mz_txt(TAB[l][tb + 1], 3, 116, 4.5f, 62, 7, 2, sm_a(a * 0.75f)); }
    static const char* TV[2][5] = {{"60 s", "120 s", "180 s", "240 s", "No limit"}, {"60 s", "120 s", "180 s", "240 s", "Sin límite"}};
    static const char* LV[2][7] = {{"Standing", "Very weak", "Weak", "Normal", "Strong", "Very strong", "Master"}, {"De pie", "Muy débil", "Débil", "Normal", "Fuerte", "Muy fuerte", "Maestro"}};
    const auto& sg = sm_songs();
    auto song = [&](int i) { return i < (int)sg.size() && !sg[(size_t)i][l].empty() ? sg[(size_t)i][l] : std::to_string(i + 1); };
    int n = mz_count(tb);
    mz.ftop[tb] += (mz.top[tb] - mz.ftop[tb]) * 0.35f;
    if (fabsf(mz.ftop[tb] - mz.top[tb]) < 0.01f) mz.ftop[tb] = (float)mz.top[tb];
    float e0 = std::max(mz.t0, mz.tt), sel = sm_cl((t - mz.nt) / 6), af = sm_cl((t - mz.at) / 8);
    for (int k = std::max(0, (int)mz.ftop[tb] - 1); k < n && k < (int)mz.ftop[tb] + MZ_VIS + 1; k++) {
        float r = k - mz.ftop[tb], y = 31 + 13.4f * r;
        float ea = sm_cl((t - e0 - std::max(0.0f, r) * 1.5f) / 10), ex = -30 * (1 - ea) * (1 - ea) + 18 * mz.tdir * (1 - ea) * (tb != 1 || mz.tt > mz.t0 ? 1 : 0);
        float edge = sm_cl(std::min(r + 1, MZ_VIS - r));   // rows fade at the list's ends while it scrolls
        float ra = a * ea * edge;
        if (ra <= 0.003f) continue;
        bool shut = tb == 1 && mz.vars[(size_t)k][0] < 0;
        uint32_t C = sm_a(ra, shut ? 0x707070 : 0xFFFFFF);
        if (tb == 0 && mz.rules[(size_t)k].kind == 2) {   // team header
            int tm = mz.rules[(size_t)k].idx;
            mz_txt(l ? (tm ? "Equipo B" : "Equipo A") : (tm ? "Team B" : "Team A"), 3, 40 + ex, y + 2, 80, 7.5f, 0, sm_a(ra, tm ? 0xFFB08A : 0x9FD4FF));
            sm_at(mz_piece("info_line"), 40 + ex, y + 10, 136, 1.5f, sm_a(ra * 0.6f));
            continue;
        }
        bool on = k == mz.cur[tb];
        float sx = on ? 3 * (1 - (1 - sel) * (1 - sel)) : 0, x = 37 + ex + sx;
        sm_at(mz_piece("row"), x, y, 141, 11, C);
        if (on) sm_at(mz_piece("row_on"), x, y, 141, 11, sm_a(ra * (0.88f + 0.12f * sinf(t / 20 * TAU / 2))));
        bool arr = tb == 0 || (tb == 1 && mz.vars[(size_t)k].size() > 1);
        if (arr) {
            float push = on ? 3 * (1 - af) : 0, bl = on ? ab : 0;
            sm_at(mz_piece("arrow_l"), x + 3 - bl - (mz.adir < 0 ? push : 0), y + 2.5f, 4, 6, C);
            sm_at(mz_piece("arrow_r"), x + 134 + bl + (mz.adir > 0 ? push : 0), y + 2.5f, 4, 6, C);
        }
        float vo = on && arr ? 6 * mz.adir * (1 - af) * (1 - af) : 0;   // the value slides in from the side it came
        if (shut) mz_txt("???", 3, x + 12, y + 1.5f, 117, 8, 1, C);
        else if (tb == 1) mz_txt(stages::name_of(mz.vars[(size_t)k][(size_t)mz.vsel[(size_t)k]], l), 3, x + 12 + vo, y + 1.5f, 117, 8, 1, C);
        else if (tb == 2) mz_txt(song(k), 3, x + 12, y + 1.5f, 117, 8, 1, C);
        else {
            const MzRow& q = mz.rules[(size_t)k];
            std::string lb, v;
            if (q.kind == 0) { lb = l ? "Tiempo" : "Time"; v = TV[l][mz.tsel]; }
            else if (q.kind == 1) { lb = "Senzu"; v = std::to_string(mz.sz[q.idx]); }
            else { lb = "CPU " + std::to_string(mz.cnum[q.idx]); v = LV[l][mz.lv[q.idx] + 1]; }
            mz_txt(lb, 3, x + 10, y + 1.5f, 60, 8, 0, C);
            mz_txt(v, 3, x + 72 + vo, y + 1.5f, 58, 8, 2, C);
        }
    }
    if (n > MZ_VIS) {   // fixed-size thumb as TTT's
        sm_at(mz_piece("scroll_track"), 180, 36, 3, 158, W);
        sm_at(mz_piece("scroll_thumb"), 180, 36 + 128.0f * mz.ftop[tb] / (n - MZ_VIS), 3, 30, W);
    }
    float nf = sm_cl((t - mz.mt) / 8), ne = 1 - (1 - nf) * (1 - nf);
    mz_txt(stages::name_of(m, l), 2, 241 + 12 * (1 - ne), 174, 220, 19, 2, sm_a(a * nf), 20, 8);   // italic overhang: taller cell and wider margin
    float gw = 200 * (0.4f + 0.6f * ne);
    sm_at(mz_piece("name_glow"), 455 - gw, 193, gw, 4, sm_a(a * (0.85f + 0.15f * sinf(t / 40 * TAU))));
    std::string rs = mz.train ? std::string(mz.ncpu ? LV[l][mz.lv[0] + 1] : "") : std::string(TV[l][mz.tsel]) + "  ·  Senzu " + std::to_string(mz.sz[0]) + " / " + std::to_string(mz.sz[1]);
    mz_txt(TAB[l][2], 3, 262, 202, 80, 7, 0, sm_a(a * 0.75f));
    mz_txt(song(mz.song), 3, 345, 202, 110, 7, 2, W);
    sm_at(mz_piece("info_line"), 258, 211, 200, 1.5f, W);
    mz_txt(TAB[l][0], 3, 262, 215, 80, 7, 0, sm_a(a * 0.75f));
    mz_txt(rs, 3, 345, 215, 110, 7, 2, W);
    sm_at(mz_piece("info_line"), 258, 224, 200, 1.5f, W);
    if (glow > 0) if (const BhTex* wt = sm_white()) bh_quad(wt, 0, 8, 0, 8, 0, 480, 0, YB, sm_a(glow * glow));
    if (sn.on) sn_clock(a);
    bh_end();
    mz_scis(false);
}
bool psp_sel_mid(int menu, std::vector<uint32_t>& px, int* w, int* h);
static const BhTex* mc_mid(int menu) {
    if (menu < 0) return nullptr;
    return sm_get("md:" + std::to_string(menu) + "|" + std::to_string(gen_rev), [menu](std::vector<uint32_t>& px, int* w, int* h) { return psp_sel_mid(menu, px, w, h); });
}
static void mc_nine(const BhTex* t, float x0, float y0, float x1, float y1, float b, uint32_t col) {   // 9-slice: 24 px corners of the 4x piece, b units on screen
    if (!t) return;
    float W = (float)t->ow, H = (float)t->oh, xs[4] = {x0, x0 + b, x1 - b, x1}, ys[4] = {y0, y0 + b, y1 - b, y1}, us[4] = {0, 24, W - 24, W}, vs[4] = {0, 24, H - 24, H};
    for (int j = 0; j < 3; j++) for (int i = 0; i < 3; i++) bh_quad(t, us[i], us[i + 1], vs[j], vs[j + 1], xs[i], xs[i + 1], ys[j], ys[j + 1], col);
}
static void mc_rot(const BhTex* t, float cx, float cy, float w, float h, float ang, uint32_t col) {
    if (!t) return;
    float cs = cosf(ang), sn = sinf(ang), U = (float)t->ow, V = (float)t->oh;
    const float lx[4] = {-w / 2, w / 2, w / 2, -w / 2}, ly[4] = {-h / 2, -h / 2, h / 2, h / 2}, u[4] = {0, U, U, 0}, v[4] = {0, 0, V, V};
    BhPt p[4];
    for (int i = 0; i < 4; i++) { float X = cx + lx[i] * cs - ly[i] * sn, Y = cy + lx[i] * sn + ly[i] * cs; p[i] = {256 + (X - 240) / BH_SX, Y / BH_SY, u[i], v[i]}; }
    bh_fan(t, p, 4, col, false);
}
static void sn_clock(float a, float cx, float cy) {   // net: the game's time limit (timer W+0x31C, type 2 characters 7200 frames, 3 stage 2700) on the port's own ring
    uint32_t tm = sn.w + 0x31C, ty = sm_gp(sn.w) ? psp_l32(tm) : 0;
    if ((ty != 2 && ty != 3) || psp_l8(tm + 8)) return;
    int fr = std::max(0, (int)psp_l32(tm + 4)), s = (fr + 59) / 60;
    float t = sm_now, hp = std::min(1.0f, fr / (ty == 2 ? 7200.0f : 2700.0f)), TAU = 6.2832f;
    bool low = s <= 10;
    uint32_t P = sm_a(a * (low ? 0.8f + 0.2f * sinf(t / 15 * TAU) : 1.0f));
    sm_at(mz_piece("ring_base"), cx - 13, cy - 13, 26, 26, P);
    const BhTex* tk = mz_piece("ring_tick");
    for (int i = 0; i < 32; i++) {
        float an = TAU * i / 32, lit = hp * 32 - i;
        mc_rot(tk, cx + 10.5f * sinf(an), cy - 10.5f * cosf(an), 2.2f, 4.8f, an, sm_a(a * (lit > 0 ? 1 : 0.22f), lit > 0 ? (low ? 0xFF5A40 : 0xFFB040) : 0xFFFFFF));
    }
    char ds[8]; int n = snprintf(ds, sizeof ds, "%d", s);
    for (int i = 0; i < n; i++) mz_txt(std::string(1, ds[i]), 3, cx - 2.6f * n + 5.2f * i, cy - 3.8f, 5.2f, 7.5f, 1, sm_a(a, low ? 0xFF8A70 : 0xFFFFFF));   // one cached texture per digit
}
static int mc_menu(const SmSide& d) {   // the fighter a slot shows: Random -1
    if (d.pos < 0 || d.pos >= sm_cells() || sm_random(d.pos)) return -1;
    const RosterCell& cl = sm_cell(d.pos);
    return cl.ids[d.form < cl.n ? d.form : 0];
}
static void sn_clock_bt3(float x0, float y0, float a) {   // net, BT3 style: only the seconds in the name font
    uint32_t tm = sn.w + 0x31C, ty = sm_gp(sn.w) ? psp_l32(tm) : 0;
    if ((ty != 2 && ty != 3) || psp_l8(tm + 8)) return;
    int fr = std::max(0, (int)psp_l32(tm + 4)), s = (fr + 59) / 60;
    bool lo = s <= 10;
    float p = lo && (fr % 60) >= 30 ? 0.55f : 1;   // the last 10 s: red, blinking
    sm_text_at(sm_text(std::to_string(s), 0, 52, 18, 2), x0 + 2, y0 + 1, 52, 18, sm_a(a * p, lo ? 0x3C3CFFu : 0xFFFFFFu));
}
static void sn_wait_bt3(float x0, float y0, float a) {
    uint32_t P = sm_a(a * (0.75f + 0.25f * sinf(sm_now / 30 * 3.1416f)));
    sm_at(sm_piece("color_row"), x0, y0, 160, 20, P);
    sm_text_at(sm_text(sn_wait_txt(sm_lang()), 3, 150, 14, 1), x0 + 5, y0 + 3, 150, 14, P);
}
static void sn_ex_draw(bool bt3) {   // net: the exit question over the local menu (text 206 of the original, the port's look)
    if (!sn.ex) return;
    int l = sm_lang();
    float a = sm_cl((sm_now - sn.ext) / 8), TAU = 6.2832f;
    if (const BhTex* wt = sm_white()) bh_quad(wt, 0, 8, 0, 8, 0, 480, 0, 272, sm_a(a * 0.55f, 0));
    const char* q = l ? "¿Salir de la sala?" : "Leave the room?";
    const char* yn[2] = {l ? "Sí" : "Yes", "No"};
    if (bt3) {
        sm_at(sm_piece("color_box"), 150, 104, 180, 64, sm_a(a * 0xD8 / 255.0f));
        sm_text_at(sm_text(q, 3, 160, 16, 1), 160, 112, 160, 16, sm_a(a, 0x00F0FFu));
        for (int i = 0; i < 2; i++) {
            bool on = sn.exy == i;
            float x = 160 + 82 * i;
            sm_at(sm_piece(on ? "color_row_on" : "color_row"), x, 138, 78, 20, sm_a(a));
            sm_text_at(sm_text(yn[i], 3, 70, 14, 1), x + 4, 141, 70, 14, sm_a(a));
        }
    } else {
        uint32_t W = sm_a(a);
        mc_nine(mz_piece("window"), 160, 108, 320, 160, 6, W);
        mz_txt(q, 3, 168, 113, 144, 8, 1, sm_a(a, 0xFFD27A));
        for (int i = 0; i < 2; i++) {
            bool on = sn.exy == i;
            float x = 167 + 75 * i;
            sm_at(mz_piece("row"), x, 135, 71, 11, W);
            if (on) sm_at(mz_piece("row_on"), x, 135, 71, 11, sm_a(a * (0.88f + 0.12f * sinf(sm_now / 20 * TAU / 2))));
            mz_txt(yn[i], 3, x + 4, 136.5f, 63, 8, 1, W);
        }
    }
}
static void mc_pd_slots(float a, float t) {   // Sparking PD: the 5 slots of each team (A left, B right), the first free one "+", the rest locked
    static const uint32_t TC[2] = {0x9FD4FF, 0xFFB08A};
    int l = sm_lang();
    for (int k = 0; k < sm.n; k++) {
        const SmSide& s2 = sm.s[k];
        int tm = s2.team & 1;
        const SmPd& P = sm_pt[tm];
        bool act = k == mc.k;
        if (!act) continue;   // SZ: only the team being chosen shows its slots (A left, B right)
        float ta = a;
        bool rt = tm && s2.st == SM_DONE && !sn.on;   // SZ: team B on the right, above the grid on the left while a slot is chosen; net: only my team, on the left
        for (int i = 0; i < 5; i++) {
            float x = rt ? 426 - 44.0f * (4 - i) : 14 + 44.0f * i;
            bool on = act && i == P.cur, ed = on && s2.st != SM_DONE;
            float y = 9 - (on ? 1.5f * sm_cl((t - mc.kt) / 6) : 0);
            if (i < P.n || ed) {
                int mm = mc_menu(ed ? s2 : P.m[i]);
                if (mm >= 0) sm_at(mc_mid(mm), x + 3, y + 2, 34, 24, sm_a(ta));
                else mz_txt("?", 2, x + 3, y + 3, 34, 22, 1, sm_a(ta), 20);
                sm_at(mz_piece("slot"), x, y, 40, 28, sm_a(ta));
            } else sm_at(mz_piece("slot_empty"), x, y, 40, 28, sm_a(ta * (i == P.n ? 1 : 0.35f)));
            if (on) sm_at(mz_piece("slot_on"), x - 2, y - 2, 44, 32, sm_a(ta * (0.85f + 0.15f * sinf(t / 20 * 3.1416f))));
            sm_at(mz_piece("slot_bar"), x, y + 29, 40, 3, sm_a(ta, TC[tm]));
        }
        std::string tg = s2.human ? (l ? "J" : "P") + std::to_string(s2.pad + 1) : "COM";
        mz_txt(tg, 3, rt ? 250 : 14, 42, 216, 6, rt ? 2 : 0, sm_a(ta));
    }
}
static void mc_draw(const Ctx& c, float xa = -1) {   // xa >= 0: the battle starts, only the menu fading over the hold's 3D
    static const float GX = 16.5f, GY = 72, PX = 35, PY = 25.5f, CW = 32, CH = 22.5f;
    static const uint32_t TC[2] = {0x9FD4FF, 0xFFB08A};
    int l = sm_lang();
    bool ex = xa >= 0;
    float t = sm_now, a = sm_cl((t - mc.t0) / 12) * (ex ? xa : 1), TAU = 6.2832f;
    uint32_t W = sm_a(a);
    if (mc.k < 0 || mc.k >= sm.n) { int k = mc_next(-1); mc.k = k < 0 ? sm.ord[0] : k; }
    SmSide& d = sm.s[mc.k];
    if (!ex) sc_mark(3);
    bool d3 = !ex && sc_ready();
    if (d3) bh_w(0x00, 0xF30000u);
    bh_begin();
    if (const BhTex* mt = d3 || ex ? nullptr : mp_img(sn.on && sn.me != 0 ? (int)psp_l32(mp_blk()) : mz_map(), 0)) {   // until its 3D is ready: the map's render, cut at the bar
        float ar = (float)mt->ow / mt->oh, sa = 480.0f / SM_BAR, u0 = 0, u1 = (float)mt->ow, v0 = 0, v1 = (float)mt->oh;
        if (ar > sa) { float cw = mt->oh * sa; u0 = (mt->ow - cw) / 2; u1 = u0 + cw; } else { float chh = mt->ow / sa; v0 = (mt->oh - chh) / 2; v1 = v0 + chh; }
        bh_quad(mt, u0, u1, v0, v1, 0, 480, 0, SM_BAR);
    }
    // the slots of the battle, the active one raised
    if (sm_pdm) mc_pd_slots(a, t);
    else {   // Tag Team: team A, "VS", team B (1vs1, 2vs2, 1vs2, 2vs1), each slot tinted with its team's colour
        int na = 0, nb = 0;
        for (int i = 0; i < sm.n; i++) if (sn_mine(sm.ord[i])) (sm.s[sm.ord[i]].team & 1 ? nb : na)++;
        bool vs = na && nb;
        float vx = 14 + 44.0f * na;
        if (vs) mz_txt("VS", 2, vx, 12, 22, 16, 1, sm_a(a, 0xFFD27A), 20);
        for (int tm2 = 0, ia = 0, ib = 0; tm2 < 2; tm2++) for (int i = 0; i < sm.n; i++) {
            int k = sm.ord[i];
            if (!sn_mine(k)) continue;   // net: only my slots (mine and my COM rows)
            const SmSide& s2 = sm.s[k];
            if ((s2.team & 1) != tm2) continue;
            bool on = k == mc.k, chosen = s2.st != SM_GRID || on;
            uint32_t tc = TC[s2.team & 1];
            float x = tm2 ? vx + (vs ? 24 : 0) + 44.0f * ib++ : 14 + 44.0f * ia++, y = 9 - (on ? 1.5f * sm_cl((t - mc.kt) / 6) : 0);
            if (chosen) {
                int m = mc_menu(s2);
                if (m >= 0) sm_at(mc_mid(m), x + 3, y + 2, 34, 24, sm_a(a * (s2.st == SM_DONE || on ? 1 : 0.6f)));
                else mz_txt("?", 2, x + 3, y + 3, 34, 22, 1, W, 20);
                sm_at(mz_piece("slot"), x, y, 40, 28, sm_a(a, tc));
            } else sm_at(mz_piece("slot_empty"), x, y, 40, 28, sm_a(a, tc));
            if (on) sm_at(mz_piece("slot_on"), x - 2, y - 2, 44, 32, sm_a(a * (0.85f + 0.15f * sinf(t / 20 * TAU / 2))));
            sm_at(mz_piece("slot_bar"), x, y + 29, 40, 3, sm_a(a, tc));
            std::string tg = s2.human ? (l ? "J" : "P") + std::to_string(s2.pad + 1) : "COM";
            if (s2.st == SM_DONE) tg += l ? "  Listo" : "  Ready";
            mz_txt(tg, 3, x, y + 33, 40, 6, 1, sm_a(a * (on ? 1 : 0.75f), tc));
        }
    }
    // the grid (the forms of the cell in the form step)
    bool grid = !(sm_pdm && d.st == SM_DONE);   // PD: the grid only while a slot is chosen (SZ)
    if (grid) sm_at(mz_piece("grid_panel"), 10, 61, 220, 150, W);
    bool forms = d.st == SM_FORM;
    const RosterCell& cl = sm_cell(d.pos);
    int n = forms ? cl.n : sm_cells(), cur = forms ? d.form : d.pos, rows = (n + MC_C - 1) / MC_C;
    int want = std::max(0, std::min(cur / MC_C - MC_R / 2, rows - MC_R));
    if (forms) want = 0;
    if (forms) mc.top = want;
    else if (cur / MC_C < mc.top) mc.top = cur / MC_C;   // TTT: one row revealed at a time, the cursor stays on the edge row
    else if (cur / MC_C >= mc.top + MC_R) mc.top = cur / MC_C - MC_R + 1;
    mc.top = std::max(0, std::min(mc.top, rows - MC_R));
    mc.ftop += (mc.top - mc.ftop) * 0.35f;
    if (fabsf(mc.ftop - mc.top) < 0.01f) mc.ftop = (float)mc.top;
    float ga = d.st == SM_GRID || forms ? 1 : 0.55f;
    for (int i = std::max(0, ((int)mc.ftop - 1) * MC_C); grid && i < n && i < ((int)mc.ftop + MC_R + 1) * MC_C; i++) {
        float r = i / MC_C - mc.ftop, x = GX + PX * (i % MC_C), y = GY + PY * r;
        float edge = sm_cl(std::min(r + 1, MC_R - r));
        if (edge <= 0.003f) continue;
        uint32_t C = sm_a(a * ga * edge, !forms && sm_pd_dup(d, i) ? 0x505050 : 0xFFFFFF);
        int m = forms ? cl.ids[i] : (sm_random(i) ? -1 : sm_cell(i).ids[0]);
        bool open = forms || sm_open(i);
        if (m >= 0 && open) sm_at(mc_mid(m), x + 2, y + 1.5f, 28, 19.5f, C);
        else if (open) mz_txt("?", 2, x + 2, y + 2, 28, 18, 1, C, 20);
        else sm_at(mz_piece("cell_locked"), x + 2, y + 1.5f, 28, 19.5f, C);
        sm_at(mz_piece("cell"), x, y, CW, CH, C);
    }
    if (grid && n > MC_C * MC_R) {
        sm_at(mz_piece("scroll_track"), 224, GY + 1, 3, PY * MC_R - 4, W);
        float fr = mc.ftop / std::max(1, rows - MC_R);
        sm_at(mz_piece("scroll_thumb"), 224, GY + 1 + fr * (PY * MC_R - 4 - 30), 3, 30, W);
    }
    {
        float r = cur / MC_C - mc.ftop, x = GX + PX * (cur % MC_C), y = GY + PY * r, sel = sm_cl((t - mc.mt) / 6);
        float g = 1 + 0.06f * (1 - sel);
        if (r > -0.5f && r < MC_R - 0.5f && (d.st == SM_GRID || forms)) sm_at(mz_piece("cell_on"), x - 2 * g - (g - 1) * 16, y - 2 * g - (g - 1) * 11, 36 * g, 26.5f * g, sm_a(a * (0.85f + 0.15f * sinf(t / 20 * TAU / 2))));
    }
    if (forms) mz_txt(sm_name(c, cl.ids[0]), 3, 16, 53, 200, 7, 0, W);
    // the active slot: who chooses, name and form (right, over the 3D model)
    float kf = sm_cl((t - mc.kt) / 10), ke = 1 - (1 - kf) * (1 - kf);
    int m = mc_menu(d);
    std::string who = d.human ? (l ? "Jugador " : "Player ") + std::to_string(d.pad + 1) : (l ? "CPU" : "COM");
    bool tx = !(sm_pdm && d.st == SM_DONE);   // PD on the slots: no name, as SZ (the slots of team B sit there)
    if (tx) mz_txt(who + (l ? (d.team ? "  (Equipo B)" : "  (Equipo A)") : (d.team ? "  (Team B)" : "  (Team A)")), 3, 241, 8, 220, 7, 2, sm_a(a * ke, TC[d.team & 1]));
    std::string nm = m < 0 ? (l ? "Aleatorio" : "Random") : sm_name(c, m), fm = m < 0 ? "" : sm_form(m);
    float nx = 12 * mc.kd * (1 - ke);
    if (tx) mz_txt(nm, 2, 241 + nx, 16, 220, 19, 2, sm_a(a * ke), 20, 8);
    if (tx) sm_at(mz_piece("name_glow"), 255, 35, 200 * (0.6f + 0.4f * ke), 4, sm_a(a * ke));
    if (tx && !fm.empty()) mz_txt(fm, 3, 241 + nx, 40, 220, 8, 2, sm_a(a * ke, 0xFFD27A));
    // colour / costume and customize windows (far right)
    auto row = [&](float y, bool on, const std::string& lb, const std::string& v, bool arr) {
        float x = 336 + (on ? 2 : 0);
        sm_at(mz_piece("row"), x, y, 126, 11, W);
        if (on) sm_at(mz_piece("row_on"), x, y, 126, 11, sm_a(a * (0.88f + 0.12f * sinf(t / 20 * TAU / 2))));
        if (arr) { sm_at(mz_piece("arrow_l"), x + 3, y + 2.5f, 4, 6, W); sm_at(mz_piece("arrow_r"), x + 119, y + 2.5f, 4, 6, W); }
        if (v.empty()) mz_txt(lb, 3, x + 10, y + 1.5f, 106, 8, 1, W);
        else { mz_txt(lb, 3, x + 10, y + 1.5f, 52, 8, 0, W); mz_txt(v, 3, x + 60, y + 1.5f, 56, 8, 2, W); }
    };
    if (d.st == SM_COLOR && m >= 0) {
        int nc = sm_ncol(m);
        uint32_t ent = 0;
        int av = net_online_ranked() ? 0 : cs_av_of(c, m, d.col, &ent) & 6;
        bool two = (av & 6) == 6;   // "Damaged 2" only when a damaged 1 exists, else just "Damaged"
        std::string dm = d.dmg == 0 ? "Normal" : two ? (l ? (d.dmg == 1 ? "Dañado 1" : "Dañado 2") : (d.dmg == 1 ? "Damaged 1" : "Damaged 2")) : (l ? "Dañado" : "Damaged");
        std::string cn = ent && nc > 1 ? psp_colour_name(ent, l) : std::string();
        if (cn.empty()) cn = std::to_string(d.col + 1) + " / " + std::to_string(std::max(1, nc));
        float h = av ? 46 : 32, y0 = 240 - h;
        mc_nine(mz_piece("window"), 330, y0, 468, 240, 6, W);
        mz_txt(l ? "Color" : "Colour", 3, 338, y0 + 4, 120, 7, 0, sm_a(a, 0xFFD27A));
        row(y0 + 14, d.foc == 0, l ? "Color" : "Colour", cn, nc > 1);
        if (av) row(y0 + 28, d.foc == 1, l ? "Traje" : "Costume", dm, true);
    } else if (d.st == SM_CUSTOM) {
        static const char* CU[2][4] = {{"Default", "Custom 1", "Custom 2", "Custom 3"}, {"Predeterminado", "Personalizado 1", "Personalizado 2", "Personalizado 3"}};
        mc_nine(mz_piece("window"), 330, 172, 468, 240, 6, W);
        mz_txt(l ? "Personalizar" : "Customize", 3, 338, 176, 120, 7, 0, sm_a(a, 0xFFD27A));
        for (int i = 0; i < 4; i++) row(186 + 13.4f * i, d.cus == i, CU[l][i], "", false);
    }
    // every slot done: hold Start (net: until my team is closed, then only the wait)
    if (mc.all && !(sn.on && (sn.sent || sn.pdgo))) {
        float pa = sm_cl((t - mc.kt) / 8), hp = mc.ht >= 0 ? sm_cl((t - mc.ht) / 60) : 0;
        uint32_t P = sm_a(a * std::max(pa, 0.999f));
        float x0 = 180, y0 = 228, cx = x0 + 8, cy = y0 + 8;
        sm_at(mz_piece("start_pill"), x0, y0, 120, 16, P);
        sm_at(mz_piece("ring_base"), cx - 8, cy - 8, 16, 16, P);
        const BhTex* tk = mz_piece("ring_tick");
        for (int i = 0; i < 32; i++) {
            float an = TAU * i / 32, lit = hp * 32 - i;
            mc_rot(tk, cx + 6.5f * sinf(an), cy - 6.5f * cosf(an), 1.6f, 3.6f, an, sm_a(a * (lit > 0 ? 1 : 0.22f), lit > 0 ? 0xFFB040 : 0xFFFFFF));
        }
        sm_at(mz_glyph(2), cx - 4.5f, cy - 3.2f, 9, 6.5f, P);
        mz_txt(l ? "Comenzar batalla" : "Start battle", 3, x0 + 20, y0 + 4, 94, 8, 1, P);
    }
    if (sn.on && !ex) {   // net: the game's time limit, and the wait once the choice is sent
        sn_clock(a, sm_pdm ? 250 : 214, sm_pdm ? 23 : 30);
        if (sn.sent && !sn.gone) {
            std::string wt = sn_wait_txt(l);
            uint32_t P = sm_a(a * (0.75f + 0.25f * sinf(t / 30 * TAU / 2)));
            sm_at(mz_piece("start_pill"), 180, 228, 120, 16, P);
            mz_txt(wt, 3, 186, 232, 108, 8, 1, P);
        }
        sn_ex_draw(false);
    }
    if (mc.glow && !ex) {   // the glow of the map's zoom opens the select
        float g = 1 - sm_cl((t - mc.t0) / 44);
        if (g <= 0) mc.glow = false;
        else if (const BhTex* wt = sm_white()) bh_quad(wt, 0, 8, 0, 8, 0, 480, 0, SM_BAR, sm_a(g));
    }
    bh_end();
    static bool said = false;
    if (!said) { said = true; printf("sel81: sparking: seleccion de personajes, %d puestos, mapa %d, 3D %s\n", sm.n, mz_map(), d3 ? "si" : "aun no"); }
}
static const float MC_XZ = 36.0f, MC_XF = 10.0f, MC_XG0 = 14.0f, MC_XG = 22.0f;   // characters -> battle: zoom frames, menu fade, glow start and length
static void mc_hold(const Ctx& c) {   // Start held: the last 3D frame zooms to the fighter's face, the menu fades, a glow covers the page until the battle loads
    static uint32_t lv = 0;
    uint32_t vb = psp_l32(0x08A78E14u);
    if (mc.go < 0 || vb == lv) return;
    lv = vb; sn.hv = vb;
    float t = (float)(vb - mc.gv), zq = sm_cl(t / MC_XZ), ze = zq * zq * (3 - 2 * zq), g = sm_cl((t - MC_XG0) / MC_XG);
    bool p3 = mc.d3 || sc_frozen();
    static int zon = -1;
    if (zon < 0) { const char* e = getenv("TTT_MC_ZOOM"); zon = e && *e == '0' ? 0 : 1; }
    if (p3) { if (zon && ze > 0) bh_w(0x00, 0xE00000u | (std::min(511u, (uint32_t)((1 + 1.0f * ze) * 128)) | 0x7Fu << 9)); bh_w(0x00, 0xF30000u); }   // pivot code 0x7F: the face of the last panel frame (gpu.cpp)
    else { bh_begin(); if (const BhTex* wt = sm_white()) bh_quad(wt, 0, 8, 0, 8, 0, 480, 0, 272, 0xFF000000u); bh_end(); }
    if (t < MC_XF && mc.k >= 0 && mc.k < sm.n) mc_draw(c, 1 - t / MC_XF);
    bh_begin();
    if (const BhTex* wt = sm_white()) if (g > 0) bh_quad(wt, 0, 8, 0, 8, 0, 480, 0, SM_BAR, sm_a(g * (2 - g)));
    bh_end();
    static int logs = 0;
    if (logs++ < 1) printf("sel81: sparking: inicio de batalla, %s\n", p3 ? "zoom al rostro sobre el ultimo cuadro 3D" : "sin 3D (negro)");
}
static void mp_draw_net(const Ctx& c) {   // net BT3: map phase / VS from the grid or the stage page, once a frame
    static uint32_t lv = 0;
    uint32_t vb = psp_l32(0x08A78E14u);
    if (!mp.vis || vb == lv) return;
    lv = vb;
    mp_draw(c);
}
static bool sm_draw(const Ctx& c) {
    if (sn.on && sn.hide && sm_gp(sn.w) && c.r[4] == sm_page(sn.w, SP_GRID)) return true;   // net host at the stage select: the grid page leaves unseen
    if (sm_masked && !sm.on && sm_gp(sm.w) && c.r[4] == sm_page(sm.w, SP_GRID)) { if (sm_style() == 2) mc_hold(c); else if (sn.on) mp_draw_net(c); return true; }   // grid page: nothing until the port's menu starts
    if (!sm.on || c.r[4] != sm_page(sm.w, SP_GRID)) return false;
    if (sn.on) sn.drawn = true;
    if (sn.on && !sn.d1) { sn.d1 = true; printf("sel81: red: primer dibujo del menu (%s) a los %d ms del inicio, cuadro %u\n", mz.on ? "mapas" : "personajes", (int)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - sn.t0).count(), sn.f); }
    sm_frame++;
    sm_seen = psp_l32(0x08A78E14u);
    static uint32_t lvb = 0;
    uint32_t vb = psp_l32(0x08A78E14u), dvb = lvb && vb > lvb && vb - lvb < 8 ? vb - lvb : 1;
    lvb = vb;
    sm_now += (float)dvb;
    if (!bh_vbuf) bh_vbuf = psp_reserve(BH_VSIZE);
    if (mz.on) { mz_draw(c); return true; }
    if (sm_style() == 2) { mc_draw(c); return true; }
    static bool said = false;
    if (!said) { said = true; printf("sel81: dibujo del menu BT3 activo\n"); }
    sc_mark(0);
    bool d3 = sc_ready();   // the stage and the models in 3D behind (scene3d.inc): last frame's 3D pasted here, the menu over it
    sm_d3 = d3;
    if (d3) bh_w(0x00, 0xF30000u);
    bh_begin();
    if (const BhTex* t = d3 ? nullptr : sm_map((int)psp_l32(mp_blk()))) {   // the map's big render behind, down to the button bar
        float a = (float)t->ow / t->oh, sa = 480.0f / SM_BAR, u0 = 0, u1 = (float)t->ow, v0 = 0, v1 = (float)t->oh;
        if (a > sa) { float cw = t->oh * sa; u0 = (t->ow - cw) / 2; u1 = u0 + cw; } else { float chh = t->ow / sa; v0 = (t->oh - chh) / 2; v1 = v0 + chh; }
        bh_quad(t, u0, u1, v0, v1, 0, 480, 0, SM_BAR);
    }
    if (!d3) for (int sd = 0; sd < 2; sd++) if (!sn_hid(sd)) sm_side_render(sm.vis[sd], dvb);
    if (const BhTex* wt = d3 ? nullptr : sm_white()) bh_quad(wt, 0, 8, 0, 8, 239, 241, 0, SM_BAR, 0xFF000000u);   // dividing line between the sides
    for (int sd = 0; sd < 2; sd++) if (!sn_hid(sd)) sm_side_draw(c, sm.vis[sd]);
    if (sn.on && sn.me >= 0) {   // net: the rival's half holds the game's time limit and the wait
        bool t0 = sn_team() == 0, both = !sn_hid(0) && !sn_hid(1);   // the corner of the rival's empty reel: bottom right for team A, top left for team B
        float cy = both ? 112 : t0 ? SM_BAR - 25 : 6;   // both reels mine (the host choosing a COM team): on the dividing line
        sn_clock_bt3(both ? 211 : t0 ? 416 : 6, cy, 1);
        if (sn.sent && !sn.gone) sn_wait_bt3(both ? 160 : t0 ? 252 : 68, both ? cy + 22 : cy, 1);
        sn_ex_draw(true);
    }
    bh_end();
    return true;
}
// the stage page's draw (0x08A05634, page W+0x9C) becomes the map phase while the BT3 style owns the menu
static bool mp_stage_draw(const Ctx& c) {
    if (sn.on) { if (!sm_masked || !sm_gp(sn.w) || c.r[4] != sm_page(sn.w, SP_STAGE)) return false; if (sm_style() == 2) mc_hold(c); else mp_draw_net(c); return true; }   // net: the stage is confirmed by command, never drawn
    if (!mp_enabled() || !sm_masked || !sm.w || c.r[4] != sm_page(sm.w, SP_STAGE) || psp_l32(c.r[4] + 0x40) != 0x08A73A10u) return false;
    if (sm_style() == 2) { mc_hold(c); return true; }   // Sparking: the map was chosen in its own select, the BT3 map phase is never drawn (its first frame took the scene away)
    if (!mp.on && !mp.leave && sm_gp(sm.drv)) { int nx = (int)psp_l32(sm.drv + 0x7C); if (nx >= 7 && nx <= 11) mp_open(c, sm.drv); }
    if (mp.vis) mp_draw(c);
    return true;
}

#include "core/hooks/benchmark.inc"
