// item 81: BT3 style select with the select 3D view on: the model of each side standing in one stage scene (viewer owner 5)
struct ScModel { int r = 0, obj = -1, sys = -1, col = 0, dmg = 0, req = 0, menu = -1, phase = 0, tries = 0; uint32_t buf = 0; uint64_t tp_t = 0; bool probed = false, fall = false, tp = false, hold = false, gone = false; float base = 1.0f; };
struct ScSide { int want = -1, wcol = 0, wdmg = 0, mem = -1; bool pend = false, ret = false, pset = false; uint32_t done = 0, gk = 0; float px = 0, pz = 0, gx = 1e9f, gz = 1e9f, gy = 0; ScModel cur, nxt; S3dPose ps; };
static const int SC_N = 5;   // 0/1 the shown fighter of each team, 2/3 its partner (map phase, teams of 2); Sparking PD: 0..4 the members of the active team
static int sc_lay = 0;   // Sparking PD: members standing in line (SZ), 0 = the usual sides
static ScSide sc_s[SC_N];
static bool sc_on = false, sc_new = false;
static int sc_seen = -999, sc_map = -1, sc_ph = 0, sc_stg = -1, sc_sw = -1, sc_bad = -9, sc_sw_f = 0, sc_spend = -1, sc_swaps = 0;
static uint32_t sc_rec[SC_N][2] = {}, sc_seq = 0, sc_sbuf = 0, sc_ssz = 0;
static bool sc_frz = false, sc_frzm = false;   // VS: the last 3D frame stays pasted, the scene is already freed
static float sc_pk = 0.72f, sc_pu = 0.30f, sc_pb = 21.0f;   // TTT_SEL3D_SPARK=dist,aim up,height band (Sparking characters)
static float sc_tin = 0.75f, sc_tout = 2.05f, sc_tz = 0.35f, sc_tk = 0.97f, sc_tc = 0.35f;   // TTT_SEL3D_TEAM=inner,outer,back,dist,centre (map phase, teams of 2)   // one record per model: the object keeps its record (obj+0x10)
static bool sc_drawn = false;
static float sc_cam[3] = {0, 0, 0}, sc_xs = 0.21f, sc_t0 = 0.152f, sc_top = 0.04f, sc_bot = 0.04f, sc_turn = 0.35f, sc_dn = 0.20f;   // TTT_SEL3D_SCENE=xs,t0,top,bot,turn,dn
static uint64_t sc_t = 0;
static std::vector<uint32_t> sc_late;
static bool m3d_enabled();
static uint32_t m3d_entry(int i);
static uint32_t m3d_rand_buf();
static uint32_t m3d_rand_fill(uint32_t* sz);
static void m3d_cman_reset();
static bool m3d_cman(Ctx& c);
static uint32_t m3d_slot_cam();
static void m3d_scene(Ctx& c, uint32_t mgr, uint32_t cam);
static void ly_scratch_ensure();
static bool sc_blocks() { return (sm.on || mp.vis) && (s3d_enabled() || (mp.vis && m3d_enabled()) || mz.on || sm_style() == 2) && !gen_run; }
static bool sc_live() { return sc_on && cv_owner() == 5 && !cv.map_wait; }
static bool sc_ready() { return sc_live() && sc_drawn; }
static int sc_shown() { return sc_ready() ? sc_stg : -1; }
static void sc_mark(int ph) { sc_seen = s3d_frame; sc_ph = ph; }
static int sc_frozen() { return sc_frz ? (sc_frzm ? 2 : 1) : 0; }
static bool sc_models() { return s3d_enabled(); }
static bool sc_bg_now() { return sc_live() && sc_ph == 1 && s3d_enabled() && sc_stg < 0; }   // models over the 2D map image: the page copies it (gpu.cpp 0xFC)
static int wi_slot(uint32_t ent);   // wish.inc
static int sc_slot(uint32_t ent) {   // fighter marker of a scene model: its side, the hidden new one 2 + side (object ids pass 7)
    if (int w = wi_slot(ent); w >= 0) return w;
    if (!sc_on) return -1;
    for (int k = 0; k < SC_N; k++) {
        if (sc_s[k].cur.obj >= 0 && cv_objp(sc_s[k].cur.obj) == ent) return k;
        if (sc_s[k].nxt.obj >= 0 && cv_objp(sc_s[k].nxt.obj) == ent) return std::min(SC_N + k, 7);   // 8 fighter markers
    }
    return -1;
}
static int sc_lip_sys(uint32_t ent) {
    if (!sc_on) return -1;
    for (int k = 0; k < SC_N; k++) if ((sc_s[k].mem == sm_voice_k || k < sc_lay) && sc_s[k].cur.obj >= 0 && cv_objp(sc_s[k].cur.obj) == ent) return sc_s[k].cur.sys;
    return -1;
}
static bool sc_lv1(uint32_t ent) {
    for (auto& s : sc_s) for (const ScModel* m : {&s.cur, &s.nxt}) if (m->dmg == 1 && m->obj >= 0 && cv_objp(m->obj) == ent) return true;
    return false;
}
static void sc_free(const Ctx& c, ScModel& m, bool reading = false) {
    if (m.obj >= 0) mpm_call(c, 0x089AE1FCu, (uint32_t)m.obj);
    if (m.buf && reading) sc_late.push_back(m.buf);
    else if (m.buf) mpm_call(c, 0x089BFDB0u, m.buf);
    m = ScModel();
}
static void sc_close(const Ctx& c, const char* why, bool keep = false) {
    for (auto& s : sc_s) { sc_free(c, s.cur); sc_free(c, s.nxt, s.pend); s.want = -1; s.mem = -1; s.pend = false; s.pset = false; s.ps.blend = 0; }
    if (sc_spend >= 0 && sc_sbuf) sc_late.push_back(sc_sbuf);
    sc_spend = -1; sc_sbuf = 0;
    if (cv.mapbuf && cv.mapbuf == m3d_rand_buf()) cv.mapbuf = 0;   // reserved for good, never freed
    if (cv_owner() == 5) cv_term(c);
    if (!keep) { Ctx c2 = c; s3d_mark_list(c2, 0x00F40000u, 0); }   // keep: the VS goes on pasting the last frame
    sc_on = false; sc_drawn = false; sc_stg = -1; sc_sw = -1;
    printf("scene3d: cerrada (%s)\n", why); fflush(stdout);
}
static void sc_load(const Ctx& c, int k) {
    ScSide& s = sc_s[k];
    sc_free(c, s.nxt);
    ScModel& x = s.nxt;
    x.r = s.cur.obj >= 0 ? s.cur.r ^ 1 : 0;
    x.menu = s.want; x.sys = s3d_sys_of_menu(s.want); x.req = s.wdmg;
    if (x.sys < 0) return;
    int nc = psp_col_count(x.sys);
    x.col = std::max(0, std::min(s.wcol, (nc > 0 ? nc : 1) - 1));
    uint32_t idx = mpm_call(c, 0x089C6CA0u, (uint32_t)x.sys, (uint32_t)x.col) & 0xFFFFu, d = 0;
    x.dmg = s.wdmg == 2 ? (psp_disc_dmg(idx, &d) ? 2 : 0) : s.wdmg == 1 && psp_disc_lv1(idx) ? 1 : 0;
    if (x.dmg == 2) idx = d;
    bool same = s.cur.sys == x.sys && s.cur.obj >= 0;   // a colour or costume change of the same character: no entrance
    x.fall = !s.ret && !same && s3d_fall && s3d_fmode != 2 && s3d_entry() != 1;
    x.tp = !s.ret && !same && s3d_entry() == 1;
    if (x.tp && s.cur.obj >= 0 && s.cur.phase == 2 && !s.cur.hold && !s.cur.gone) { tp_req(c, s.cur.obj, 0, false); s.cur.gone = true; }   // the shown one vanishes while the new one loads
    s.ret = false;
    psp_disc_hold(idx, true);
    uint32_t sz = mpm_call(c, 0x08831CACu, idx);
    x.buf = mpm_call(c, 0x08852854u, idx, 0, 0);
    static int logs = 0;
    if (logs++ < 40 || !x.buf) { printf("scene3d: lado %d: menu %d, personaje %d, color %d, traje %d, entrada %u%s%s\n", k, x.menu, x.sys, x.col + 1, x.dmg, idx, x.fall ? ", con caida" : "", x.buf ? "" : ", no se pudo leer"); fflush(stdout); }
    if (!x.buf) return;
    uint32_t rc = sc_rec[k][x.r];
    for (uint32_t o = 0; o < 0x40; o += 4) psp_s32(rc + o, 0);
    psp_s32(rc, x.buf); psp_s32(rc + 4, sz); psp_s32(rc + 8, idx);
    s.pend = true;
}
static void sc_create(const Ctx& c, int k) {
    ScModel& m = sc_s[k].nxt;
    sc_s[k].pend = false;
    cv_flags();
    int id = (int)mpm_call(c, 0x089AE0A4u, 2, sc_rec[k][m.r], 1, 0xFFFFFFFFu);
    uint32_t o = cv_objp(id);
    if (!o) { printf("scene3d: lado %d: no se pudo crear el objeto (id %d)\n", k, id); fflush(stdout); sc_free(c, m); return; }
    m.obj = id;
    uint32_t an = psp_l32(o + 0x738 + 4 * 7);
    if ((!an || !psp_l16(an + 2)) && s3d_idle) psp_s32(o + 0x738 + 4 * 7, s3d_idle);
    if (psp_l32(o + 0x738 + 4 * 7)) mpm_call(c, 0x089B14C8u, o, 7, 2);
    m.base = cv_rf(o + 0xCA0) * 0.5f;
    cv_wf(o + 0xCA0, m.base);
}
// the scene's frame on the stage: the map's two start places (the battle's own, 0x089B9B1C = BT3 BtlStage_GetStartPlace),
// centre between them, team 0 toward start 0; heights from the ground probe 0x089B9A2C (BtlStage_ProbeGround, +Y down)
static uint32_t sc_scr = 0, sc_fkey = 0xFFFFFFFFu, sc_fep = 0;
static float sc_fc[3] = {0, 0, 0}, sc_fcs[2] = {1, 0};
static float sc_ground(const Ctx& c, float x, float z, float def) {
    if (!sc_scr || !psp_l32(0x08A7E678u)) return def;
    cv_wf(sc_scr, x); cv_wf(sc_scr + 4, -700.0f); cv_wf(sc_scr + 8, z); cv_wf(sc_scr + 12, 1.0f);
    mpm_call(c, 0x089B9A2Cu, 0xFFFFFFFFu, sc_scr, sc_scr + 0x10);
    float y = cv_rf(sc_scr + 0x14);
    return std::isfinite(y) && std::fabs(y) < 1e5f ? y : def;
}
static void sc_frame(const Ctx& c) {
    uint32_t st = psp_l32(0x08A7E678u), key = st ^ ((uint32_t)sc_swaps << 24);
    if (key == sc_fkey) return;
    sc_fkey = key; sc_fep++;
    sc_fc[0] = sc_fc[1] = sc_fc[2] = 0; sc_fcs[0] = 1; sc_fcs[1] = 0;
    if (!st || !sc_scr) return;
    float p[2][3];
    for (int k = 0; k < 2; k++) {
        mpm_call(c, 0x089B9B1Cu, (uint32_t)k, sc_scr + 0x40, sc_scr + 0x50, 0, 1);
        for (int i = 0; i < 3; i++) p[k][i] = cv_rf(sc_scr + 0x40 + 4 * (uint32_t)i);
    }
    bool ok = true;
    for (auto& q : p) for (float v : q) ok = ok && std::isfinite(v) && std::fabs(v) < 1e5f;
    float dx = ok ? p[0][0] - p[1][0] : 0, dz = ok ? p[0][2] - p[1][2] : 0, L = sqrtf(dx * dx + dz * dz);
    if (ok) {
        sc_fc[0] = (p[0][0] + p[1][0]) * 0.5f; sc_fc[2] = (p[0][2] + p[1][2]) * 0.5f;
        if (L > 2.0f) { sc_fcs[0] = dx / L; sc_fcs[1] = dz / L; }
        sc_fc[1] = sc_ground(c, sc_fc[0], sc_fc[2], (p[0][1] + p[1][1]) * 0.5f);
    }
    static int logs = 0;
    if (logs++ < 40) { printf("scene3d: escenario %d: inicios (%.1f, %.1f, %.1f) y (%.1f, %.1f, %.1f)%s, centro (%.1f, %.1f, %.1f), giro %.2f\n", sc_stg, p[0][0], p[0][1], p[0][2], p[1][0], p[1][1], p[1][2], ok ? "" : " no validos", sc_fc[0], sc_fc[1], sc_fc[2], atan2f(sc_fcs[1], sc_fcs[0])); fflush(stdout); }
}
static void sc_world(float lx, float lz, float* w) { w[0] = sc_fc[0] + sc_fcs[0] * lx - sc_fcs[1] * lz; w[2] = sc_fc[2] + sc_fcs[1] * lx + sc_fcs[0] * lz; }
// side k stands at its local x, z (world through the frame) on the ground, turned toward the centre (yaw in the frame)
static void sc_place(const Ctx& c, uint32_t o, int k, ScSide& s) {
    float w[3];
    sc_world(s.px, s.pz, w);
    if (s.gk != sc_fep || std::fabs(w[0] - s.gx) + std::fabs(w[2] - s.gz) > 0.25f) { s.gk = sc_fep; s.gx = w[0]; s.gz = w[2]; s.gy = sc_ground(c, w[0], w[2], sc_fc[1]); }
    cv_wf(o + 0x950, w[0]); cv_wf(o + 0x954, s.gy); cv_wf(o + 0x958, w[2]);
    cv_wf(o + 0x960, 0.0f); cv_wf(o + 0x964, (k == 0 ? -sc_turn : k == 1 ? sc_turn : 0.0f) - atan2f(sc_fcs[1], sc_fcs[0])); cv_wf(o + 0x968, 0.0f);   // 2: facing the camera (PD line)
    mpm_call(c, 0x089B2740u, o);
}
// the stage moves to buf, the models stay (as the battle's own stage change, EBOOT_TTT 117.2: stage term, effects, bind, init); buf 0 = no stage
static void sc_bind(const Ctx& c, uint32_t buf, uint32_t sz, int idx) {
    if (psp_l32(0x08A7E678u)) mpm_call(c, 0x089B733Cu);   // also clears [0x08A7E678]
    mpm_call(c, 0x089BDE00u);
    psp_s32(CV_R + 0xC, 0); psp_s32(CV_R + 0x3C, 0);
    if (cv.mapbuf && cv.mapbuf != m3d_rand_buf()) mpm_call(c, 0x089BFDB0u, cv.mapbuf);
    cv.mapbuf = buf; cv.mapsz = buf ? sz : 0;
    mpm_call(c, 0x089BDD88u);
    if (buf) { psp_s32(CV_R + 0xC, buf); psp_s32(CV_R + 0x3C, sz); mpm_call(c, 0x08804DA0u); }
    sc_stg = buf && psp_l32(0x08A7E678u) ? idx : -1;
    m3d_cman_reset();
    sc_swaps++;
    if (sc_swaps <= 40 || sc_swaps % 50 == 0) { printf("scene3d: escenario %d (cambio %d)%s\n", sc_stg, sc_swaps, buf && sc_stg < 0 ? ", sin escenario valido" : ""); fflush(stdout); }
}
// the stage wanted: the menu's map in the character phase; in the map phase the map under the cursor with "3D map in select", else none
static int sc_stage_want() {
    if (sc_ph == 0 || sc_ph == 3) { int m = mz.done && sm_style() == 2 ? mz_map() : -1; return m >= 0 && m < st_get().n ? m : sc_map; }   // Sparking: the map already chosen
    if (sc_ph == 2) { int m = mz_map(); return m3d_entry(m) ? m : -1; }   // Sparking map select: always 3D
    static int sw = 1, n = 0;
    if ((n++ & 63) == 0) { const char* e = getenv("TTT_SEL3D_MAPSWAP"); sw = !(e && *e == '0'); }   // hidden: 0 = models over the 2D image only
    if (!m3d_enabled() || mp.bg < 0 || (!sw && s3d_enabled())) return -1;
    uint32_t e = m3d_entry(mp.bg);
    return e ? mp.bg : -1;
}
static void sc_stage_tick(const Ctx& c, bool pend) {
    if (sc_spend >= 0) {
        if (mpm_call(c, 0x08852768u) != 1) return;
        int i = sc_spend; sc_spend = -1;
        sc_bind(c, sc_sbuf, sc_ssz, i); sc_sbuf = 0;
        return;
    }
    int w = sc_stage_want();
    if (w != sc_sw) { sc_sw = w; sc_sw_f = s3d_frame; sc_bad = -9; for (int d : {1, -1}) if (sc_ph >= 1 && w >= 0) if (uint32_t e = m3d_entry(sc_ph == 2 ? mz_near(d) : w + d)) if (e != 0xFFFFFFFFu) psp_disc_hold(e, true); }
    if (w == sc_stg || w == sc_bad) return;
    if (w < 0) { sc_bind(c, 0, 0, -1); return; }   // no 3D map wanted: the stage goes at once (the 2D image shows)
    if (pend || s3d_frame - sc_sw_f < 3 || mpm_call(c, 0x08852768u) != 1) return;   // one read at a time; the cursor rests 3 frames
    uint32_t e = m3d_entry(w);
    if (e == 0xFFFFFFFFu) { uint32_t sz = 0, b = m3d_rand_fill(&sz); if (b) sc_bind(c, b, sz, w); return; }
    uint32_t sz = e ? mpm_call(c, 0x08831CACu, e) : 0;
    if (!sz || sz > psp_map_buf_size()) { if (sc_stg >= 0) sc_bind(c, 0, 0, -1); sc_bad = w; return; }   // no 3D: its image
    psp_disc_hold(e, true);
    sc_ssz = sz; sc_sbuf = mpm_call(c, 0x08852854u, e, 0, 0);
    if (sc_sbuf) sc_spend = w;
}
// the fighters of a team in the menu's order (0 = inner, 1 = outer, as the map phase's renders)
static int sc_team(int tm, int* ks) {
    int nk = 0;
    for (int i = 0; i < sm.n && nk < 2; i++) if (sm.s[sm.ord[i]].team == tm) ks[nk++] = sm.ord[i];
    return nk;
}
// once per frame from the pad read, after the select's tick
static void sc_tick(const Ctx& c) {
    if (!sc_late.empty() && mpm_call(c, 0x08852768u) == 1) { for (uint32_t b : sc_late) mpm_call(c, 0x089BFDB0u, b); sc_late.clear(); }
    if (!mp.vis && mc.go < 0) sc_frz = false;
    if (sc_on && mc.go >= 0 && sm_style() == 2) {   // Sparking: the battle starts, the last frame stays pasted until the load, the scene is freed
        if (!cv_busy()) { sc_frz = sc_drawn || mc.d3; sc_frzm = true; sc_close(c, "Sparking: empieza", sc_frz); }
        return;
    }
    if (sc_on && mp.vis && mp.xk == MP_X_VS && sc_ph == 1) {   // VS: the last frame stays pasted, models and stage are freed for the battle's load
        if (!cv_busy()) { sc_frz = sc_drawn; sc_frzm = s3d_enabled(); sc_close(c, "VS", sc_frz); }
        return;
    }
    bool want = !gen_run && !sc_frz && s3d_frame - sc_seen <= 3 && (s3d_enabled() || (sc_ph == 1 && m3d_enabled()) || sc_ph >= 2);   // Sparking (2 map select, 3 characters): always   // drawn by the menu within 3 frames (the phases hand over)
    bool pend = false;
    for (auto& s : sc_s) pend |= s.pend;
    if (sc_on && !want) { if (!cv_busy()) sc_close(c, sm.on ? "opcion apagada" : "seleccion terminada"); return; }
    if (!want) return;
    if (!sc_on) {
        if (cv_owner() != 0) return;
        if (!s3d_files) { s3d_files = true; s3d_fall = s3d_file("fall_land.anm"); s3d_idle = s3d_file("stand_loop.anm"); s3d_cfg(); }
        static bool cfg = false;
        if (!cfg) {
            cfg = true;
            if (const char* e = getenv("TTT_SEL3D_SCENE")) sscanf(e, "%f,%f,%f,%f,%f,%f", &sc_xs, &sc_t0, &sc_top, &sc_bot, &sc_turn, &sc_dn);
            if (const char* e = getenv("TTT_SEL3D_SPARK")) sscanf(e, "%f,%f,%f", &sc_pk, &sc_pu, &sc_pb);
            if (const char* e = getenv("TTT_SEL3D_TEAM")) sscanf(e, "%f,%f,%f,%f,%f", &sc_tin, &sc_tout, &sc_tz, &sc_tk, &sc_tc);
        }
        if (!sc_rec[0][0]) { for (auto& r : sc_rec) for (auto& q : r) q = psp_reserve(0x40); sc_scr = psp_reserve(0x80); }
        int st = (int)psp_l32(mp_blk()), base = psp_stage_base();
        auto map_of = [&](int i) { return i >= 0 && i < 10 ? 0x495 + 2 * i : i >= 10 && base >= 0 ? base + 2 * (i - 10) : -1; };
        if ((sc_ph == 0 || sc_ph == 3) && mz.done && sm_style() == 2 && mz_map() >= 0 && mz_map() < st_get().n) st = mz_map();
        int m = map_of(st);
        uint32_t sz = m > 0 ? mpm_call(c, 0x08831CACu, (uint32_t)m) : 0;
        if (!sz || sz > 0x400000u) { st = 0; m = map_of(0); }
        sc_map = st; sc_t = 0; sc_new = true; sc_spend = -1; sc_sbuf = 0;
        if (sc_ph == 0 || sc_ph == 3) { cv_init(c, m, 5); sc_stg = st; sc_sw = st; }   // the character phase opens with the menu's map, as before
        else { cv_init(c, -1, 5); sc_stg = -1; sc_sw = -2; }   // the map phase loads the cursor's map itself
        sc_on = true;
        for (auto& s : sc_s) { s.want = -1; s.mem = -1; s.pend = false; s.pset = false; s.ret = sm_t0 < 0; s.ps.blend = 0; }
        printf("scene3d: abierta, %s, mapa %d (entrada %d)%s, separacion %.3f, encuadre %.3f, giro %.2f\n", sc_ph == 3 ? "personajes Sparking" : sc_ph == 2 ? "seleccion Sparking" : sc_ph == 1 ? "fase de mapa" : "fase de personajes", sc_ph == 1 || sc_ph == 2 ? -1 : st, sc_ph == 1 || sc_ph == 2 ? -1 : m, sm_t0 < 0 ? ", vuelta del mapa" : "", sc_xs, sc_t0, sc_turn); fflush(stdout);
        s3d_hold_all(c);
        return;
    }
    if (cv.map_wait) return;
    if (pend && sc_spend < 0 && mpm_call(c, 0x08852768u) == 1) { for (int k = 0; k < SC_N; k++) if (sc_s[k].pend) { sc_create(c, k); break; } pend = false; for (auto& s : sc_s) pend |= s.pend; }   // one model per frame
    sc_stage_tick(c, pend);
    int mem[SC_N] = {-1, -1, -1, -1, -1};
    const SmSide* src[SC_N] = {};
    sc_lay = 0;
    if (sc_ph == 3 && sm_pdm && mc.k >= 0 && mc.k < sm.n && sm.s[mc.k].st == SM_DONE) {   // Sparking PD on the slots: the team stands in line, as SZ
        const SmPd& P = sm_pt[sm.s[mc.k].team & 1];
        sc_lay = std::min(P.n, SC_N);
        for (int i = 0; i < sc_lay; i++) src[i] = &P.m[i];
    }
    else if (sc_ph == 3) { if (mc.k >= 0 && mc.k < sm.n) mem[1] = mc.k; }   // Sparking characters: the active slot, on the right
    else if (s3d_enabled() && sc_ph != 2) {
        mem[0] = sm.vis[0]; mem[1] = sm.vis[1];
        if (sc_ph == 1 && mp.xk != MP_X_BACK) for (int tm = 0; tm < 2; tm++) { int ks[2]; if (sc_team(tm, ks) == 2) mem[2 + tm] = ks[0] == sm.vis[tm] ? ks[1] : ks[0]; }
        for (int tm = 0; tm < 2; tm++) if (sn_hid(tm)) mem[tm] = mem[2 + tm] = -1;   // net: no rival models
    }
    for (int sd = 0; sd < SC_N; sd++) {
        ScSide& s = sc_s[sd];
        int mn = -1, col = 0, dm = 0;
        if (mem[sd] >= 0) src[sd] = &sm.s[mem[sd]];
        if (src[sd]) {
            const SmSide& d = *src[sd];
            bool ok = d.pos >= 0 && d.pos < sm_cells() && !sm_random(d.pos);
            const RosterCell& cl = sm_cell(ok ? d.pos : 0);
            int f = d.form < cl.n ? d.form : 0;
            mn = ok ? cl.ids[f] : -1; col = sm_kept(d, mn) ? d.col : 0; dm = sm_kept(d, mn) ? d.dmg : 0;
        }
        s.mem = mem[sd];
        if (mn == s.want && col == s.wcol && dm == s.wdmg) continue;
        s.want = mn; s.wcol = col; s.wdmg = dm;
        if (mn < 0) { sc_free(c, s.cur); s.ps.blend = 0; s.pset = false; }
    }
    if (pend || sc_spend >= 0) return;
    for (int sd = 0; sd < SC_N; sd++) {
        ScSide& s = sc_s[sd];
        if (s.want < 0) continue;
        const ScModel& h = s.nxt.menu >= 0 ? s.nxt : s.cur;
        if (h.menu == s.want && h.col == s.wcol && h.req == s.wdmg) continue;   // the level asked, not the one found: a costume without it does not reload
        sc_load(c, sd); return;
    }
}
// the new model is drawn hidden until its idle pose is measured (the game fills the matrices of what it draws); then it takes the side
static void sc_step(const Ctx& c, int k) {
    ScSide& s = sc_s[k];
    ScModel& n = s.nxt;
    if (s.want < 0 && n.obj >= 0) sc_free(c, n);   // Random: no model
    uint32_t o = n.obj >= 0 ? cv_objp(n.obj) : 0;
    if (o && !n.probed) {
        uint32_t tb = s3d_mtx(o);
        float h = cv_height(o), hd[3], ws[3];
        bool ok = tb && tb < 0x10000000u && s3d_bone_pos(o, tb, 0x2F, hd) && s3d_bone_pos(o, tb, 0x03, ws) && s3d_valid(hd, ws, h);
        if (ok && s3d_known.find(n.sys) == s3d_known.end()) s3d_feet_of(o, tb, h, s3d_known[n.sys]);
        if (!ok && ++n.tries < 10) return;
        n.probed = true;
        sc_free(c, s.cur);
        s.cur = n; n = ScModel(); s.ps.blend = 0; sc_new = true;
        ScModel& m = s.cur;
        if (m.fall) { psp_s32(o + 0x738 + 4 * 6, s3d_fall); mpm_call(c, 0x089B14C8u, o, 6, 1); m.phase = 1; s.ps.f0 = s3d_frame; s.ps.off = 0.0f; cv_wf(o + 0xCA0, m.base * s3d_fspeed); }
        else {
            m.phase = 2;
            if (m.tp) { tp_req(c, m.obj, 1, false); m.hold = true; m.tp_t = psp_time_us(); }   // hidden until its appear reaches the body
        }
        int tr = m.tries; m.tries = 0;
        static int logs = 0;
        if (logs++ < 40) { printf("scene3d: lado %d: personaje %d visible%s, %d cuadros medidos%s\n", k, m.sys, m.fall ? ", cae" : "", tr + 1, ok ? "" : " (pose no valida)"); fflush(stdout); }
    }
    ScModel& m = s.cur;
    uint32_t oc = m.obj >= 0 ? cv_objp(m.obj) : 0;
    if (oc && m.hold && (tp_ready(oc) || psp_time_us() - m.tp_t > 400000)) m.hold = false;
    if (oc && m.phase == 1 && psp_l32(oc + 0xC94) == 0) {   // landed: idle, blended from the last pose
        m.phase = 2;
        if (s.ps.f0 >= 0 && s3d_frame - s.ps.f0 > 8) s3d_fall_len = s3d_frame - s.ps.f0;
        cv_wf(oc + 0xCA0, m.base);
        s3d_snap(oc, s.ps);
        s.ps.off = 0.0f;
        if (psp_l32(oc + 0x738 + 4 * 7)) mpm_call(c, 0x089B14C8u, oc, 7, 2);
        s.ps.blend = S3D_BLEND;
        m.tries = 0;
    }
}
// body draw (0x0880CAF4): the fall's feet and the blend to idle of each side
static void sc_body(uint32_t o) {
    if (!sc_on || cv_owner() != 5) return;
    for (auto& s : sc_s) {
        if (s.cur.obj < 0 || cv_objp(s.cur.obj) != o || s.done == sc_seq) continue;
        s.done = sc_seq;
        s3d_edit(o, s.ps, s.cur.phase, s.cur.sys, s3d_frame);
    }
}
// frame end: the stage and the fighters with one fixed camera, behind the port's menu (drawn by the grid page / the map phase);
// the map phase without models (only "3D map in select"): the map's intro cameras in a loop, as the TTT map select
static void sc_draw(Ctx& c) {
    if (!sc_live()) return;
    uint32_t mgr = psp_l32(0x08A7E260u);
    if (!mgr) return;
    bool stage = psp_l32(0x08A7E678u) != 0 && (sc_ph == 0 || sc_stg >= 0);
    if (stage) ly_scratch_ensure();
    if ((sc_ph == 1 && !s3d_enabled()) || sc_ph == 2) {   // map only (Sparking: in the circle's area)
        if (!stage) { sc_drawn = false; return; }
        cv_flags();
        psp_s32(CV_W + 0x5BD0, 0x1F); psp_s32(CV_W + 0x5BD4, 0);
        if (!m3d_cman(c)) { sc_drawn = false; return; }
        uint32_t cam = m3d_slot_cam();
        if (!cam) { sc_drawn = false; return; }
        s3d_mark_list(c, 0x00F40001u, 0);
        s3d_mark_list(c, 0x00E70000u | (sc_ph == 2 ? 80u | (240u << 8) : 240u << 8), 0x00E80000u | ((uint32_t)(SM_BAR / 2) << 8));
        m3d_scene(c, mgr, cam);
        s3d_mark_list(c, 0x00E90000u, 0);
        sc_drawn = true;
        static int logs = 0;
        if (logs++ < 3) { printf("scene3d: primer dibujo del mapa sin modelos, mapa %d%s\n", sc_stg, sc_ph == 2 ? " (Sparking)" : ""); fflush(stdout); }
        return;
    }
    sc_seq++;
    sc_frame(c);
    for (int k = 0; k < SC_N; k++) sc_step(c, k);
    uint32_t oc[SC_N], on[SC_N], hid[2 * SC_N];
    int nh = 0;
    float h = 19.0f;
    bool team = false;
    for (int k = 0; k < SC_N; k++) {
        oc[k] = sc_s[k].cur.obj >= 0 ? cv_objp(sc_s[k].cur.obj) : 0; on[k] = sc_s[k].nxt.obj >= 0 ? cv_objp(sc_s[k].nxt.obj) : 0;
        if (oc[k]) h = std::max(h, cv_height(oc[k]));
        if (k >= 2 && sc_s[k].mem >= 0) team = true;
    }
    for (int k = 0; k < SC_N; k++) {   // hidden: the new one being measured, and one waiting for its appear
        if (on[k]) hid[nh++] = on[k];
        if (oc[k] && sc_s[k].cur.hold) hid[nh++] = oc[k];
    }
    if (sc_ph == 3) {   // Sparking: fighters up to the band share one framing, taller ones are framed by their height
        static float lh = -1;
        if (std::fabs(h - lh) > 0.5f) { lh = h; static int lg = 0; if (lg++ < 60) { printf("scene3d: sparking: altura %.1f, encuadre %.1f\n", h, h <= sc_pb ? 19.0f : 19.0f + (h - sc_pb)); fflush(stdout); } }
        h = h <= sc_pb ? 19.0f : 19.0f + (h - sc_pb);
    }
    float top = -h * (1.0f + sc_top), bot = h * sc_bot, d0 = (bot - top) * 0.5f / std::max(0.05f, sc_t0);
    float want[3] = {(top + bot) * 0.5f + sc_dn * (bot - top), d0, 0};
    if (team) { want[1] = d0 * sc_tk; want[0] = -sc_tc * h; }
    if (sc_ph == 3) want[1] = d0 * sc_pk * (sc_lay > 1 ? 1.0f + 0.05f * (sc_lay - 1) : 1.0f);   // teams of 2 in the map phase: further, the feet over the map reel; PD line: wider
    uint64_t now = psp_time_us();
    float dt = sc_t ? std::min(0.1f, (now - sc_t) / 1e6f) : 1.0f, e = sc_t ? 1.0f - expf(-dt * 9.0f) : 1.0f;
    sc_t = now;
    for (int i = 0; i < 2; i++) sc_cam[i] += (want[i] - sc_cam[i]) * e;
    float dist = sc_cam[1], ctr[3], eye[3];
    sc_world(0.0f, 0.0f, ctr); ctr[1] = sc_fc[1] + sc_cam[0] - (sc_ph == 3 ? sc_pu * h : 0.0f);   // Sparking: aimed higher, the floor goes down
    sc_world(0.0f, dist, eye); eye[1] = sc_fc[1] + std::min(-1.0f, sc_cam[0] - dist * 0.05f);
    for (int k = 0; k < SC_N; k++) {
        ScSide& s = sc_s[k];
        int tm = k & 1, ks[2];
        float sg = tm == 0 ? 1.0f : -1.0f, fx = 1.0f, fz = 0.0f;
        if (team && sc_team(tm, ks) == 2) { bool outer = s.mem == ks[1]; fx = outer ? sc_tout : sc_tin; fz = outer ? -sc_tz : 0.0f; }
        float tx = sg * fx * sc_xs * dist, tz = fz * dist;
        if (sc_lay) {   // SZ line: member 1 in the middle, then right, left, right, left; outer ones a step back
            static const float PAT[5] = {0, 1, -1, 2, -2};
            float sh = 0;
            for (int i = 0; i < sc_lay; i++) sh += PAT[i];
            float p = PAT[k] - sh / sc_lay;
            tx = -p * 0.15f * dist; tz = -0.11f * dist * fabsf(p); tm = 2;   // a V: the outer ones further back
        }
        if (!oc[k] && !on[k]) { s.pset = false; continue; }
        if (!s.pset) { s.px = tx; s.pz = tz; s.pset = true; }
        s.px += (tx - s.px) * e; s.pz += (tz - s.pz) * e;
        for (uint32_t o : {oc[k], on[k]}) if (o) sc_place(c, o, tm, s);
    }
    if (sc_new) { sc_new = false; s3d_mark_list(c, 0x00ED0000u, 0); }
    s3d_mark_list(c, 0x00F40001u, 0);   // gpu.cpp: the panel is copied out and the screen restored; the menu pastes it (0xF3)
    s3d_mark_list(c, 0x00E70000u | 0u | (240u << 8), 0x00E80000u | 0u | ((uint32_t)(SM_BAR / 2) << 8));
    if (sc_ph == 1 && !stage) s3d_mark_list(c, 0x00FC0001u, 0);   // the map phase's 2D map image (copied by the page this frame) under the models
    for (uint32_t k = 0; k < 0x290; k += 4) psp_s32(cv.cam + k, psp_l32(mgr + 0x720u + k));
    cv_wf(cv.cam + 0x260, eye[0]); cv_wf(cv.cam + 0x264, eye[1]); cv_wf(cv.cam + 0x268, eye[2]); cv_wf(cv.cam + 0x26C, 1.0f);
    cv_flags();
    psp_s32(CV_W + 0x5BD0, 0x1F); psp_s32(CV_W + 0x5BD4, 0);
    cv_aim(c, eye, ctr);
    psp_s32(mgr + 0x1160u, cv.cam);
    cl_call(c, 0x089AF124u, 0, 0, 0, 0, 0, 0);
    cl_call(c, 0x089AF33Cu, 0, 0, 0, 0, 0, 0);
    cl_call(c, 0x089AF48Cu, 0, 0, 0, 0, 0, 0);
    if (stage) cl_call(c, 0x089BAA70u, 0, 0, 0, 0, 0, 0);
    cl_call(c, 0x0887B9ACu, 0, 0, 0, 0, 0, 0);
    if (stage) { cl_call(c, 0x088068FCu, cv.cam, 0, 0, 0, 0, 0); cl_call(c, 0x0880740Cu, cv.cam, 0, 0, 0, 0, 0); }
    cl_call(c, 0x089BDE94u, 0, 0, 0, 0, 0, 0);
    uint32_t L = mpm_call(c, 0x089AD8A8u, 0), cnt = L ? psp_l32(L + 0xC0) : 0, keep[48];
    bool lok = L && L < 0x10000000u && cnt <= 48;
    for (uint32_t i = 0; lok && i < cnt; i++) keep[i] = psp_l32(L + 4 * i);
    uint32_t nv = 0;
    for (int k = 0; lok && k < SC_N; k++) if (oc[k] && !sc_s[k].cur.hold) psp_s32(L + 4 * nv++, oc[k]);
    if (lok) psp_s32(L + 0xC0, nv);
    if (nv || !lok) cl_call(c, 0x0880BD3Cu, 0, 0, 0, 0, 0, 0);
    for (int k = 0; lok && k < nh; k++) {   // hidden: drawn clipped to one pixel, only so the game fills its bone matrices
        psp_s32(L, hid[k]); psp_s32(L + 0xC0, 1);
        s3d_mark_list(c, 0x00EA0001u, 0);
        cl_call(c, 0x0880BD3Cu, 0, 0, 0, 0, 0, 0);
        s3d_mark_list(c, 0x00EA0000u, 0);
    }
    if (lok) { for (uint32_t i = 0; i < cnt; i++) psp_s32(L + 4 * i, keep[i]); psp_s32(L + 0xC0, cnt); }
    cl_call(c, 0x089BDFB4u, 0, 0, 0, 0, 0, 0);
    cl_call(c, 0x0880BCF0u, 0, 0, 0, 0, 0, 0);
    cl_call(c, 0x0887BAA4u, 1, 0, 0, 0, 0, 0);
    cl_call(c, 0x089BDFE4u, 0, 0, 0, 0, 0, 0);
    cl_call(c, 0x089BE034u, 0, 0, 0, 0, 0, 0);
    tp_draw(c);
    s3d_mark_list(c, 0x00E90000u, 0);
    sc_drawn = true;
    static int logs = 0, tl = 0;
    if (logs++ < 1) { printf("scene3d: primer dibujo, escenario %s, altura %.1f, distancia %.1f, lados en x %.1f\n", stage ? "si" : "no", h, dist, sc_xs * dist); fflush(stdout); }
    if (team && tl++ < 1) { printf("scene3d: fase de mapa con equipos: %u modelos, distancia %.1f, escenario %s\n", nv, dist, stage ? "si" : "no (imagen 2D)"); fflush(stdout); }
}
