// Item 98, wish screen of the dragon balls (BT3 mode 70): its movies played by the port, 30 steps per second, under TTT's header and button bar
static const int WI_TITLE = 207;   // title of the header in the multiplayer pak, as TN_TITLE
#include <random>
enum { WP_OFF, WP_LOAD, WP_INTRO, WP_TALK, WP_SELECT, WP_CONFIRM, WP_DETAIL, WP_GET, WP_BYE, WP_CLOSE, WP_LEAVE, WP_OUT };
enum { WK_ITEM, WK_MAP, WK_CHARA, WK_MONEY };
struct Wish { int kind, id; std::string name, desc; int cls, cost, type; bool own = false; std::string form; };   // own: already given, dimmed
struct WishScreen {
    int ph = WP_OFF, dragon = 0, most = 1, granted = 0, cur = 0, top = 0, out = 0, yes = 1, wait = 0, timer = 0, frames = 0, draws = 0, age = 0, bar = 0;
    bool want = false, scrolled = false, loaded = false, failed = false, shut = false, paid = false;
    uint32_t me = 0, loader = 0, hnd = 0, root = 0, hdr = 0, nav = 0, vb = 0, acc = 0, seen = 0;
    std::vector<Wish> w;
    TnMovie list, conf, help;
};
static WishScreen wi;
static bool wi_busy() { return wi.want || wi.ph != WP_OFF; }
static bool wi_shown() { return wi.ph != WP_OFF && psp_l32(0x08A78E14u) - wi.seen <= 3; }
static void wi_ask() { wi.want = true; }
static int wi_n() { return (int)wi.w.size(); }
static int wi_at(int i) { int n = wi_n(); return ((i % n) + n) % n; }
static void wi_say(int l) {
    char b[16];
    snprintf(b, sizeof b, "dbw_line_%02d", l);
    tn_say = l; tn_sayt = 0; tn_voiced = psp_cr_voice(b) >= 0;
    if (tn_voiced) cr_vplay_file(b, 5);
}
static void wi_music(const Ctx& c, bool on) { int id = psp_cr_voice("dbw_wish"); cr_music(c, on, id >= 0 ? (uint32_t)id : 0x112Au); }

// ---- BT3's scene behind (ShenScene): the balls and the dragon on their backdrop, the dragon file's two cameras and a fixed one
int psp_dbw_entry(int k);
extern volatile uint8_t psp_glow_add[8];
enum { WS_OFF, WS_READ, WS_READY, WS_INTRO, WS_LOOP, WS_LEAVE };
struct WiScene {
    int st = WS_OFF, obj[2] = {-1, -1}, made = 0, draws = 0, se = 0, tick = -1, cset = -1;   // models: 0 dragon, 1 balls
    uint32_t buf[2] = {0, 0}, sbuf = 0, ssz = 0, cam[2] = {0, 0};
    float t = 0;   // 60 per second, as the cameras
};
static WiScene ws;
static bool wi_3d = false;
static uint32_t ws_rec[2] = {0, 0};
static float ws_len(int k) { return ws.cam[k] ? cv_rf(ws.cam[k] + 0x14) : 0; }
static int wi_slot(uint32_t ent) { for (int k = 0; k < 2; k++) if (ws.obj[k] >= 0 && cv_objp(ws.obj[k]) == ent) return k; return -1; }
static void ws_close(const Ctx& c) {
    if (ws.st == WS_OFF) return;
    bool rd = ws.st == WS_READ && ws.made == 0;
    for (int k = 0; k < 2; k++) {
        if (ws.obj[k] >= 0) mpm_call(c, 0x089AE1FCu, (uint32_t)ws.obj[k]);
        if (ws.buf[k]) { if (rd) sc_late.push_back(ws.buf[k]); else mpm_call(c, 0x089BFDB0u, ws.buf[k]); }
        psp_glow_add[k] = 0;
    }
    if (ws.sbuf) sc_late.push_back(ws.sbuf);
    if (cv_owner() == 6) cv_term(c);
    Ctx c2 = c; s3d_mark_list(c2, 0x00F40000u, 0);
    printf("esferas: escena 3D cerrada, %d dibujos\n", ws.draws);
    ws = WiScene(); wi_3d = false;
}
static void ws_open(const Ctx& c) {
    int e[3] = {psp_dbw_entry(wi.dragon), psp_dbw_entry(wi.dragon == 2 ? 4 : 3), psp_dbw_entry(5 + wi.dragon)};
    if (e[0] < 0 || e[1] < 0 || e[2] < 0 || cv_owner() != 0) { printf("esferas: sin escena 3D (entradas %d %d %d, visor %d)\n", e[0], e[1], e[2], cv_owner()); return; }
    for (auto& r : ws_rec) if (!r) r = psp_reserve(0x40);
    cv_init(c, -1, 6);
    ws.st = WS_READ;
    for (int k = 0; k < 2; k++) {
        uint32_t sz = mpm_call(c, 0x08831CACu, (uint32_t)e[k]);
        ws.buf[k] = mpm_call(c, 0x08852854u, (uint32_t)e[k], 0, 0);
        for (uint32_t o = 0; o < 0x40; o += 4) psp_s32(ws_rec[k] + o, 0);
        psp_s32(ws_rec[k], ws.buf[k]); psp_s32(ws_rec[k] + 4, sz); psp_s32(ws_rec[k] + 8, (uint32_t)e[k]);
    }
    ws.ssz = mpm_call(c, 0x08831CACu, (uint32_t)e[2]);
    ws.sbuf = mpm_call(c, 0x08852854u, (uint32_t)e[2], 0, 0);
    printf("esferas: escena 3D, dragon %d (entrada %d), esferas (%d), escenario (%d, %u bytes)\n", wi.dragon, e[0], e[1], e[2], ws.ssz);
    if (!ws.buf[0] || !ws.buf[1] || !ws.sbuf) { printf("esferas: escena 3D sin memoria\n"); ws_close(c); }
}
static void ws_anim(const Ctx& c, int k, int n, int mode) { if (uint32_t o = cv_objp(ws.obj[k])) if (psp_l32(o + 0x738 + 4 * (uint32_t)n)) mpm_call(c, 0x089B14C8u, o, (uint32_t)n, (uint32_t)mode); }
static bool ws_make(const Ctx& c, int k) {
    cv_flags();
    ws.obj[k] = (int)mpm_call(c, 0x089AE0A4u, k ? 3 : 1, ws_rec[k], 1, 0xFFFFFFFFu);
    uint32_t o = cv_objp(ws.obj[k]);
    if (!o) { ws.obj[k] = -1; printf("esferas: escena 3D: no se pudo crear el modelo %d\n", k); return false; }
    psp_s32(o + 0xA60, psp_l32(o + 0xA60) & ~0x02000000u);
    cv_wf(o + 0xCA0, cv_rf(o + 0xCA0) * 0.5f);
    ws_anim(c, k, 0, 2);
    uint32_t h = psp_l32(o + 0x14);
    printf("esferas: modelo %d: objeto 0x%08X, %u huesos, animaciones 0x%08X 0x%08X\n", k, o, h ? psp_l32(h + 8) : 0, psp_l32(o + 0x738), psp_l32(o + 0x73C));
    return true;
}
// one step per frame while loading: the reads, the backdrop, each model
static void ws_load(const Ctx& c) {
    if (ws.st != WS_READ || mpm_call(c, 0x08852768u) != 1) return;
    bool ok = true;
    if (ws.made == 0) {
        cv.mapbuf = ws.sbuf; cv.mapsz = ws.ssz; ws.sbuf = 0;
        psp_s32(CV_R + 0xC, cv.mapbuf); psp_s32(CV_R + 0x3C, cv.mapsz);
        mpm_call(c, 0x08804DA0u);
        ok = psp_l32(0x08A7E678u) != 0;
        for (int k = 0; k < 2; k++) {   // entries 36 and 37 of the dragon's pak
            uint32_t p = ws.buf[0], a = p + (__builtin_bswap32(psp_l32(p + 4 + 4 * (36 + (uint32_t)k))) & ~3u);
            if (a > p && a < p + psp_l32(ws_rec[0] + 4) && psp_l32(a) == 0x6E414D43u) ws.cam[k] = a;
        }
        printf("esferas: escena 3D leida: escenario %s, camaras de %.0f y %.0f\n", ok ? "si" : "no", ws_len(0), ws_len(1));
        ok = ok && ws.cam[0] && ws.cam[1];
    } else ok = ws_make(c, ws.made - 1);
    if (!ok) { ws.made++; ws_close(c); return; }
    if (++ws.made == 3) { ws.st = WS_READY; wi_3d = true; }
}
static void ws_go(const Ctx& c, int st) {
    ws.st = st; ws.t = 0;
    if (st == WS_INTRO) { ws_anim(c, 0, 0, 2); ws_anim(c, 1, 0, 2); ws.se = 0; ws.tick = -1; }
    if (st == WS_LOOP) { ws_anim(c, 0, 1, 2); ws.se = 2; }
    if (st == WS_LEAVE) { ws_anim(c, 1, 1, 1); psp_snd_trn("Sounds/2_63.wav", tn_vol(0x52C3), false); ws.se = 3; }
    printf("esferas: escena 3D, paso %d\n", st - WS_READY);
}
static float ws_tri(float t, float half, float top) { float x = fmodf(t, 2 * half) / half; return top * (x < 1 ? x : 2 - x); }
static void ws_step(uint32_t dv) {
    if (ws.st < WS_INTRO) return;
    ws.t += (float)dv;
    float g = ws.st == WS_LOOP ? 64.0f - ws_tri(ws.t, 120, 64) : 64.0f, b = ws.st == WS_INTRO ? ws_tri(ws.t, 30, 127) : 127.0f;
    psp_glow_add[0] = (uint8_t)g; psp_glow_add[1] = (uint8_t)b;
    if (ws.st == WS_INTRO && ws.se == 0) {
        if (ws.t < 354) { int k = (int)(ws.t / 54); if (k != ws.tick) { ws.tick = k; psp_snd_trn("Sounds/2_61.wav", (1 - ws.t / 420) * tn_vol(0x52C3), false); } }
        else { ws.se = 1; psp_snd_trn("Sounds/2_62.wav", tn_vol(0x52C3), false); }
    }
    if (ws.st == WS_LEAVE && ws.se == 3 && ws.t >= 322) { ws.se = 4; psp_snd_trn("Sounds/2_64.wav", tn_vol(0x52C3), false); }
}
// light over the 3D that covers the two cuts
static float ws_flash() {
    if (ws.st == WS_INTRO) { float x = (ws.t - ws_len(0) + 40) / 40; return x > 0 ? std::min(1.0f, x * x) : 0; }
    if (ws.st == WS_LOOP || ws.st == WS_LEAVE) return std::max(0.0f, 1 - ws.t / (ws.st == WS_LOOP ? 30.0f : 45.0f));
    return 0;
}
// frame end: drawn apart, the screen pastes it under its 2D on the next frame
static void wi_scene(Ctx& c) {
    if (ws.st < WS_READY || cv_owner() != 6) return;
    uint32_t mgr = psp_l32(0x08A7E260u), sl = psp_l32(0x08A7E248u);
    if (!mgr || !sl || !psp_l32(0x08A7E678u)) return;
    ly_scratch_ensure();
    cv_flags();
    psp_s32(CV_W + 0x5BD0, 0x1F); psp_s32(CV_W + 0x5BD4, 0);
    int w = ws.st == WS_LOOP ? 2 : ws.st == WS_LEAVE ? 1 : 0;
    if (w == 2) {
        static const float P[3][3] = {{0.86f, -90.987f, -19.111f}, {-0.891f, -169.736f, -33.271f}, {-0.399f, -2.547f, -10.358f}}, R[3][2] = {{10.72f, 0}, {16.778f, -0.823f}, {5.142f, 3.569f}};
        for (uint32_t i = 0; i < 4; i++) {
            cv_wf(sl + 0x7B0 + 4 * i, i < 3 ? P[wi.dragon][i] : 1.0f);
            cv_wf(sl + 0x7C0 + 4 * i, i < 2 ? R[wi.dragon][i] * 3.14159265f / 180.0f : i == 3 ? 1.0f : 0.0f);
            cv_wf(sl + 0x7EC + 4 * i, 0); cv_wf(sl + 0x7FC + 4 * i, 0);
        }
        float sh = 1 - ws.t / 60;
        if (sh > 0) { cv_wf(sl + 0x7EC, 1); cv_wf(sl + 0x7FC, sh); }
        psp_s8(sl + 0x80C, 1);
    } else {
        psp_s8(sl + 0x80C, 0);
        if (ws.cset != w) { cl_call(c, 0x089AA460u, ws.cam[w], 0, 0, 0, 0, 0); cl_call(c, 0x089AA8A0u, 0, 0, 0, 0, 0, 0); }
        Ctx c2 = c; c2.r[4] = 0; c2.f[12].f = std::min(ws.t, ws_len(w)); c2.r[31] = 0; psp_call(c2, 0x089AA57Cu);
    }
    ws.cset = w;
    cl_call(c, 0x089AAE1Cu, 0, 0, 0, 0, 0, 0);
    uint32_t cam = m3d_slot_cam(), sel = psp_l32(mgr + 0x1160u), show[2], n = 0;
    for (int k = 0; k < 2; k++) {
        uint32_t o = cv_objp(ws.obj[k]);
        if (!o) continue;
        for (uint32_t i = 0; i < 3; i++) { cv_wf(o + 0x950 + 4 * i, 0); cv_wf(o + 0x960 + 4 * i, i == 1 ? 3.14159265f : 0.0f); }   // the engine adds half a turn, BT3 leaves these two without it
        if (k == 0 && (ws.st == WS_READY || (ws.st == WS_INTRO && ws.t < 90))) cv_wf(o + 0x954, 5000);   // its first poses are the bind pose, up in the sky: under the ground meanwhile, it comes out from 300 on
        mpm_call(c, 0x089B2740u, o);
        if (k == 0 ? ws.st != WS_LEAVE : ws.st != WS_LOOP) show[n++] = o;
    }
    s3d_mark_list(c, 0x00F40001u, 0);
    s3d_mark_list(c, 0x00E70000u | 240u << 8, 0x00E80000u | 136u << 8);
    psp_s32(mgr + 0x1160u, cam);
    for (uint32_t f : {0x089AF124u, 0x089AF33Cu, 0x089AF48Cu, 0x089BAA70u, 0x0887B9ACu}) cl_call(c, f, 0, 0, 0, 0, 0, 0);
    cl_call(c, 0x088068FCu, cam, 0, 0, 0, 0, 0);
    cl_call(c, 0x0880740Cu, cam, 0, 0, 0, 0, 0);
    cl_call(c, 0x089BDE94u, 0, 0, 0, 0, 0, 0);
    uint32_t L = mpm_call(c, 0x089AD8A8u, 0), cnt = L ? psp_l32(L + 0xC0) : 0, keep[48];
    if (n && L && L < 0x10000000u && cnt <= 48) {
        for (uint32_t i = 0; i < cnt; i++) keep[i] = psp_l32(L + 4 * i);
        for (uint32_t i = 0; i < n; i++) psp_s32(L + 4 * i, show[i]);
        psp_s32(L + 0xC0, n);
        cl_call(c, 0x0880BD3Cu, 0, 0, 0, 0, 0, 0);
        for (uint32_t i = 0; i < cnt; i++) psp_s32(L + 4 * i, keep[i]);
        psp_s32(L + 0xC0, cnt);
    }
    cl_call(c, 0x089BDFB4u, 0, 0, 0, 0, 0, 0);
    cl_call(c, 0x0880BCF0u, 0, 0, 0, 0, 0, 0);
    cl_call(c, 0x0887BAA4u, 1, 0, 0, 0, 0, 0);
    cl_call(c, 0x089BDFE4u, 0, 0, 0, 0, 0, 0);
    cl_call(c, 0x089BE034u, 0, 0, 0, 0, 0, 0);
    psp_s32(mgr + 0x1160u, sel);
    s3d_mark_list(c, 0x00E90000u, 0);
    if (ws.draws++ == 0) printf("esferas: escena 3D: primer dibujo, %u modelos en la lista del juego (habia %u)\n", n, cnt);
    static int lst = 0;
    if (lst != ws.st) {
        lst = ws.st;
        float m[12], e[3]; for (uint32_t i = 0; i < 12; i++) m[i] = cv_rf(cam + 0x40 + 16 * (i / 3) + 4 * (i % 3));
        for (int i = 0; i < 3; i++) e[i] = -(m[9] * m[3 * i] + m[10] * m[3 * i + 1] + m[11] * m[3 * i + 2]);
        printf("esferas: escena 3D paso %d: ojo (%.1f, %.1f, %.1f)\n", ws.st - WS_READY, e[0], e[1], e[2]);
    }
}
static void wi_close(const Ctx& c, const char* why) {
    ws_close(c);
    printf("esferas: pantalla de deseos cerrada (%s), %d fotogramas, %d dibujos\n", why, wi.frames, wi.draws);
    if (cr_vplay && psp_l32(CR_SND)) mpm_call(c, 0x0883A5A4u, psp_l32(CR_SND), 1);
    cr_vstop(); cr_vkill = false;
    wi_music(c, false);
    if (wi.me) {
        mpm_call(c, 0x089CFD08u, mpm_root(), wi.me);
        for (uint32_t ch : {wi.hdr, wi.nav}) {
            if (!ch) continue;
            mpm_call(c, 0x089CFD08u, wi.me, ch);
            uint32_t v = psp_l32(ch + 0x40) + 8;
            mpm_call(c, psp_l32(v + 4), ch + (uint32_t)(int32_t)(int16_t)psp_l16(v), 3);
        }
        tn_box_free(c);
        if (wi.root) mpm_call(c, 0x089D248Cu, wi.root, 3);
        if (wi.hnd) mpm_call(c, 0x08840640u, 0x08B48200u, wi.hnd);
        if (wi.loader) mpm_call(c, 0x089D27D0u, wi.loader, 3);
        psp_s32(wi.me + 0x60, 0);
        mpm_call(c, 0x089D1590u, wi.me, 3);
    }
    wi = WishScreen();
    gw = TnMovie(); gw_list.clear(); gw_i = 0;
    tn_msg = TnMovie(); tn_d = TnData(); tn_dir = "Tournament/"; tn_say = -1;
    sm_release("deseos cerrado");
    cr_ret_to(c, CR_ITEM + 2);
}
// TTT's item (number from 1) that takes the place of BT3's one
static int wi_item(int id) {
    static const int M[6][2] = {{110, 68}, {58, 44}, {55, 40}, {122, 93}, {123, 94}, {124, 92}};
    for (auto& m : M) if (m[0] == id) return m[1];
    return 0;
}
// what they do in TTT, which has no texts for it (by item number)
static const char* wi_desc(int k) {
    static const struct { int k; const char* t[2]; } D[] = {
        {68, {"You cannot transform during battle.", "No puedes transformarte durante el combate."}},
        {44, {"Your maximum health goes up by 20000.", "Tu salud m\xC3\xA1xima aumenta en 20000."}},
        {40, {"Your health is steadily restored during battle.", "Tu salud se recupera poco a poco durante el combate."}},
        {93, {"Your aura becomes that of a Super Saiyan.", "Tu aura pasa a ser la de un S\xC3\xBAper Saiyajin."}},
        {94, {"Your aura becomes that of a Super Saiyan 3.", "Tu aura pasa a ser la de un S\xC3\xBAper Saiyajin 3."}},
        {92, {"Your aura turns violet-blue.", "Tu aura cambia a color violeta azulado."}}};
    for (auto& d : D) if (d.k == k) return d.t[sm_lang()];
    return "";
}
// id of the mod's folder of a map or character of BT3 (from 1)
static std::string wi_key(int kind, int id) {
    if (kind == WK_MAP) return id >= 1 && id <= 35 ? TR_MAPS[id - 1] : "";
    if (kind == WK_CHARA) for (auto& ch : roster::defs().chars) if (ch.sysid == id - 1) return ch.id;
    return "";
}
static bool wi_own(int kind, int id) {   // what no mod brings cannot be given: it counts as owned
    uint32_t s = psp_l32(0x08A7F708u);
    if (kind == WK_MONEY || !guest_ptr(s)) return false;
    if (kind == WK_ITEM) return psp_l8(s + 0x84 + (uint32_t)id - 1) != 0;
    if (kind == WK_MAP) {
        auto& d = stages::defs().maps;
        for (size_t j = 0; j < d.size(); j++) if (d[j].id == wi_key(kind, id)) return !st_closed(stages::OLD + (int)j);
        return true;
    }
    int m = roster::menu_of(id - 1);
    if (m < 0 || !ro_valid((uint32_t)m)) return true;
    if (int f = ro_force(m)) return f > 0;
    return psp_l32(s + 0x184 + ((uint32_t)m >> 5) * 4) >> (m & 31) & 1;
}
static void wi_give() {
    Wish& w = wi.w[(size_t)wi_at(wi.top + wi.cur)];
    static const int SECOND = 160;   // Future Gohan comes with his Super Saiyan
    gw_list.clear(); gw_i = 0;
    if (!wi.granted++ && db_test < 0) db_s.balls = 0;
    if (w.kind == WK_MONEY) gw_points(w.id);
    else if (w.kind == WK_ITEM) {
        uint32_t s = psp_l32(0x08A7F708u);
        if (guest_ptr(s)) psp_s8(s + 0x84 + (uint32_t)w.id - 1, 1);
        gw_list.push_back({w.type == 0 ? GW_SLOT : w.type == 1 ? GW_TEAM : GW_PLAN, 0, w.name, ""});
    } else {
        db_s.got.insert(wi_key(w.kind, w.id));
        gw_list.push_back({w.kind == WK_MAP ? GW_MAP : GW_CHARA, 0, w.name, ""});
        if (w.kind == WK_CHARA && w.id == SECOND && !wi_own(WK_CHARA, SECOND + 1)) { db_s.got.insert(wi_key(WK_CHARA, SECOND + 1)); gw_list.push_back({GW_CHARA, 0, w.name, w.form}); }
    }
    db_store(); db_sync(); tn_paid = false;
    w.own = wi_own(w.kind, w.id); wi.paid = true;
    printf("esferas: deseo concedido %s (%d de %d), en la partida %s, esferas 0x%02X\n", w.name.c_str(), wi.granted, wi.most, w.kind == WK_MONEY || w.own ? "si" : "NO", db_s.balls);
}
// the menu's unlock code opens the wishes too
static void wi_all() {
    db_load();
    if (db_on()) for (auto& l : tn_lines(psp_cr_file("DragonBalls/tables.txt"))) {
        size_t q = l.compare(0, 7, "dragon.") ? std::string::npos : l.find(' ');
        if (q == std::string::npos) continue;
        const char* p = l.c_str() + q;
        for (int kind, id, n = 0; sscanf(p, " %d:%d%n", &kind, &id, &n) == 2; p += n)
            for (int k = id; k <= id + (kind == WK_CHARA && id == 160); k++) { std::string s = wi_key(kind, k); if (!s.empty()) db_s.got.insert(s); }
        db_store();
    }
    db_sync();
}
// script flag 0x5032: set by the credits of the last chapter, the game opens its What If stories with it
static bool wi_story() {   // TTT_DB_STORY=1 (tests): as completed
    const char* e = getenv("TTT_DB_STORY");
    if (e && *e) return *e == '1';
    uint32_t s = psp_l32(0x08A7F708u); return guest_ptr(s) && (psp_l8(s + 0x21F0 + (0x5032 >> 3)) >> (0x5032 & 7) & 1);
}
static bool wi_list(const Ctx& c) {
    std::map<std::string, std::string> kv;
    for (const char* f : {sm_lang() ? "DragonBalls/es.txt" : "DragonBalls/en.txt", "DragonBalls/tables.txt"}) for (auto& l : tn_lines(psp_cr_file(f))) { size_t q = l.find('='); if (q != std::string::npos) kv[l.substr(0, q)] = l.substr(q + 1); }
    // TTT_DB_DRAGON=N (tests): the first dragon, the next one at each visit
    static int test = -1;
    const char* e = getenv("TTT_DB_DRAGON");
    if (e && *e) wi.dragon = test = test < 0 ? std::min(2, std::max(0, atoi(e))) : (test + 1) % 3;
    else { int r = (int)(std::random_device{}() % 100); wi.dragon = wi_story() ? (r < 40 ? 0 : r < 60 ? 1 : 2) : r < 50 ? 0 : 1; }
    std::string t = kv["dragon." + std::to_string(wi.dragon)];
    const char* p = t.c_str(); char* q;
    wi.most = std::max(1, (int)strtol(p, &q, 10));
    uint32_t r = psp_l32(0x08A7F280u), pak = guest_ptr(r) ? psp_l32(r) : 0, tab = guest_ptr(pak) ? pak + (__builtin_bswap32(psp_l32(pak + 0x98)) & ~3u) : 0;
    static const int FIRST[3] = {0, 4, 11};
    for (int kind, id, n = 0; sscanf(q, " %d:%d%n", &kind, &id, &n) == 2 && wi_n() < 16; q += n) {
        Wish w{kind, id, kv["wish." + std::to_string(FIRST[wi.dragon] + wi_n())], "", 0, 0, 0};
        if (kind == WK_MONEY) w.name = std::to_string(id) + (sm_lang() ? " puntos D" : " D-Points");
        int k = kind == WK_ITEM ? wi_item(id) : 0;
        if (k) {
            std::string g = sm_u16(mpm_call(c, 0x0883EE74u, 0x16B3u + (uint32_t)k - 1, 0xFFFFFFFFu));
            if (!g.empty()) w.name = g;
            w.desc = wi_desc(k); w.id = k;
            if (guest_ptr(tab)) { uint32_t a = tab + (uint32_t)(k - 1) * 0x40; w.type = psp_l8(a); w.cls = psp_l8(a + 2); w.cost = std::min<int>(psp_l8(a + 3), 7); }
        }
        w.own = kind == WK_ITEM && !k ? true : wi_own(kind, w.id);
        if (kind == WK_CHARA) w.form = kv["form." + std::to_string(id)];   // of the next one, as numbered from 0
        printf("esferas: deseo %d, tipo %d, numero %d, %s%s\n", wi_n() + 1, kind, w.id, w.name.c_str(), w.own ? " (ya lo tiene)" : "");
        wi.w.push_back(w);
    }
    return wi_n() >= 4;
}
static void wi_open(const Ctx& c) {
    tn_setup();
    wi.ph = WP_LOAD; wi.vb = wi.seen = psp_l32(0x08A78E14u);
    tn_dir = "DragonBalls/"; tn_d = TnData(); tn_say = -1;
    if (!tn_data(sm_lang()) || !wi_list(c) || !tn_open_movie(wi.list, "list") || !tn_open_movie(wi.conf, "confirm") || !tn_open_movie(wi.help, "help") || !tn_open_movie(tn_msg, "msg")) { wi_close(c, "faltan archivos del mod"); return; }
    if (tn_d.movies.count("get")) tn_open_movie(gw, "get");
    uint32_t w = mpm_alloc(c, 0x80);
    if (!w) { wi_close(c, "sin memoria"); return; }
    mpm_call(c, 0x089D1538u, w);
    psp_s32(w + 0x40, tn_vt());
    wi.me = w;
    mpm_call(c, 0x089D0310u, mpm_root(), w, 0xFF, 0);
    ws_open(c);
    printf("esferas: pantalla de deseos abierta, dragon %d, %d deseos, concede %d, historia de TTT %s\n", wi.dragon, wi_n(), wi.most, wi_story() ? "completa" : "sin completar");
}
// button bar: confirm; confirm and back with the question open; back in the details
static void wi_bar(const Ctx& c, bool first = false) {
    int k = wi.ph == WP_CONFIRM ? 2 : wi.ph == WP_DETAIL ? 3 : 1;
    if (!wi.nav || (!first && k == wi.bar)) return;
    wi.bar = k;
    mpm_call(c, first ? 0x08A10CFCu : 0x08A10DE8u, wi.nav, mpm_slot(c, wi.root, S_GUIDE), k == 2 ? 2 : 1, tn_mem + (k == 1 ? 0x18C : 0x180));
}
static void wi_loaded(const Ctx& c, uint32_t w) {
    uint32_t pak = psp_l32(wi.loader + 0x14), lang = mpm_lang(c), tt = tn_mem + 0x140, nt = tn_mem + 0x180;
    if (!psp_l32(0x08B48A08u)) { psp_s32(0x08B48A08u, 1); mpm_call(c, 0x088402C0u, 0x08B48200u); }
    wi.hnd = mpm_call(c, 0x088404D8u, 0x08B48200u, pak, 97, 98 + lang);
    wi.root = wi.hnd ? mpm_alloc(c, 0x54) : 0;
    if (wi.root) { mpm_call(c, 0x089D1EE8u, wi.root, wi.hnd, 0, 2); mpm_state(c, wi.root, 1); tn_box_make(c, wi.hnd, wi.root); }
    if (hud_has(pak, (uint32_t)WI_TITLE + 4)) {
        psp_s32(tt, (uint32_t)WI_TITLE); psp_s32(tt + 4, (uint32_t)WI_TITLE + 1 + lang); psp_s32(tt + 8, 0); psp_s32(tt + 12, 0);
        wi.hdr = mpm_alloc(c, 0x1FC);
        if (wi.hdr) { mpm_call(c, 0x08A2D7B4u, wi.hdr, pak, 74, 75, tt, 1); mpm_call(c, 0x089D0310u, w, wi.hdr, 0x80, 0); mpm_call(c, 0x08A2E0BCu, wi.hdr, 0, 0); }
    }
    psp_s32(nt, 6); psp_s32(nt + 4, 1); mpm_wf(nt + 8, 1.0f);
    psp_s32(nt + 12, 5); psp_s32(nt + 16, 0); mpm_wf(nt + 20, 1.0f);
    wi.nav = wi.root ? mpm_alloc(c, 0x25C) : 0;
    if (wi.nav) { mpm_call(c, 0x08A104B4u, wi.nav, pak, 73); mpm_call(c, 0x089D0310u, w, wi.nav, 0x80, 0); wi_bar(c, true); }
    wi.loaded = true;
    printf("esferas: cabecera 0x%08X%s, botones 0x%08X\n", wi.hdr, wi.hdr ? "" : " (el pak no tiene el titulo)", wi.nav);
}
static void wi_draw(const Ctx& c);
static bool wi_native(const Ctx& c, int k) {
    if (!wi.me) return false;
    if (k == TNN_LOAD) {
        wi.loader = mpm_alloc(c, 0x28);
        if (!wi.loader) { wi.loaded = wi.failed = true; return true; }
        mpm_call(c, 0x089D26A0u, wi.loader);
        mpm_call(c, 0x089D2828u, wi.loader, 56);
        mpm_call(c, 0x089D28A0u, wi.loader, MPM_NAT + 4 * TNN_PAK, c.r[4]);
        psp_s32(c.r[4] + 0x60, wi.loader);
    } else if (k == TNN_PAK) wi_loaded(c, c.r[4]);
    else if (k == TNN_DRAW) wi_draw(c);
    return true;
}
static void wi_plates(TnMovie& v, const char* fmt, int n, int on) {
    char s[32];
    for (int i = 0; i < n; i++) { snprintf(s, sizeof s, fmt, i + 1); v.m.clip_go(s, i == on ? "fl_on_start" : "fl_off"); }
}
static void wi_plate(TnMovie& v, const char* fmt, int i, const char* label) { char s[32]; snprintf(s, sizeof s, fmt, i + 1); v.m.clip_go(s, label); }
static const char *const WI_ROW = "mc_menu_plate_%d", *const WI_ASK = "mc_reconfir_plate_%d";
static void wi_move(const Ctx& c, int d) {
    wi_plate(wi.list, WI_ROW, wi.cur, "fl_off_start");
    wi.cur += d;
    if (wi.cur < 0 || wi.cur > 3) {   // the row that leaves goes on in the fifth plate
        wi.cur = d < 0 ? 0 : 3;
        wi.top = wi_at(wi.top + d); wi.out = wi_at(d < 0 ? wi.top + 4 : wi.top - 1);
        wi.list.m.go(d < 0 ? "fl_list_down" : "fl_list_up"); wi.list.m.advance();
        wi_plates(wi.list, WI_ROW, 5, -1);
        wi.scrolled = true;
    }
    wi_plate(wi.list, WI_ROW, wi.cur, "fl_on_start");
    mpm_sfx(c, 1, 3);
}
static const Wish& wi_cur() { return wi.w[(size_t)wi_at(wi.top + wi.cur)]; }
static void wi_no(const Ctx& c) { if (!tn_play("1_07")) mpm_sfx(c, 1, 0); }   // a dimmed answer
static void wi_greet() {
    tn_msg.on = true; tn_msg.m.go("fl_l_in");
    wi_say(wi.dragon == 1 ? 8 + rand() % 2 : 2 * (rand() % 2));
    wi.ph = WP_TALK;
}
static void wi_input(const Ctx& c) {
    uint32_t pad = 0x08B4E990u, pr = psp_l32(pad + 0x30), rep = psp_l32(pad + 0x34);
    bool ok = pr & psp_l32(0x08A793D4u), back = pr & psp_l32(0x08A793D0u), item = wi_cur().kind == WK_ITEM;
    int v = rep & 8 ? -1 : rep & 4 ? 1 : 0;
    switch (wi.ph) {
        case WP_INTRO:
            if (ws.t < ws_len(0) && !(ok && ws.t > 30)) break;
            ws_go(c, WS_LOOP); wi_greet();
            break;
        case WP_LEAVE:
            if (ws.t >= ws_len(1) || ok) { wi.ph = WP_OUT; wi.wait = 0; }
            break;
        case WP_TALK:
            if (!wi.list.on) { if (tn_idle() || ok) { wi.list.on = true; if (ok) mpm_sfx(c, 1, 6); } }
            else if (wi.list.m.pad) { wi_plate(wi.list, WI_ROW, 0, "fl_on_start"); wi.ph = WP_SELECT; }
            break;
        case WP_SELECT:
            if (v) wi_move(c, v);
            else if (ok) {
                wi_plate(wi.list, WI_ROW, wi.cur, "fl_ok");
                wi.yes = 1; wi.conf.on = true;
                wi.conf.m.go("fl_window_in"); wi.conf.m.advance(); wi_plates(wi.conf, WI_ASK, 3, wi.yes);
                wi.ph = WP_CONFIRM; mpm_sfx(c, 1, 6);
            }
            break;
        case WP_CONFIRM:
            if (v) { wi_plate(wi.conf, WI_ASK, wi.yes, "fl_off_start"); wi.yes = (wi.yes + v + 3) % 3; wi_plate(wi.conf, WI_ASK, wi.yes, "fl_on_start"); mpm_sfx(c, 1, 3); }
            else if (ok && wi.yes == 2) {
                wi_plate(wi.conf, WI_ASK, 2, "fl_ok");
                if (!item) { wi_no(c); break; }
                wi.help.on = true; wi.help.m.go("fl_details_in"); wi.ph = WP_DETAIL; mpm_sfx(c, 1, 6);
            } else if (ok && wi.yes == 0 && wi_cur().own) { wi_plate(wi.conf, WI_ASK, 0, "fl_ok"); wi_no(c); }
            else if (ok || back) {
                bool yes = ok && wi.yes == 0;
                if (ok) wi_plate(wi.conf, WI_ASK, wi.yes, "fl_ok");
                wi.conf.m.go("fl_window_out");
                if (yes) { wi_give(); if (gw_open()) gw.m.advance(); wi.shut = false; wi_say((wi.dragon == 1 ? 12 : 4) + rand() % 2); }
                wi.ph = yes ? WP_GET : WP_SELECT; mpm_sfx(c, 1, yes ? 6 : 0);
            }
            break;
        case WP_DETAIL:
            if (ok || back) { wi.help.m.go("fl_details_out"); wi.ph = WP_CONFIRM; mpm_sfx(c, 1, 0); }
            break;
        case WP_GET:
            if (gw.on) {
                if (!gw_end()) break;
                if (!wi.shut) {
                    if (!ok && !back) break;
                    mpm_sfx(c, 1, 6);
                    if (gw_more()) gw_open(); else { gw.m.go("fl_get_out"); wi.shut = true; }
                    gw.m.advance();
                    break;
                }
                gw.on = false;
            } else if (!ok && !back && !tn_idle()) break;
            if (wi.granted < wi.most) { wi.ph = WP_SELECT; break; }
            wi_say(wi.dragon == 1 ? 15 : 7);
            wi.list.m.go("fl_out"); wi.scrolled = false; wi.ph = WP_BYE;
            break;
        case WP_BYE:
            if (!ok && !tn_idle()) break;
            tn_msg.m.go("fl_l_out"); wi.timer = 40; wi.ph = WP_CLOSE;
            break;
    }
}
// once per frame, from the pad read
static void wi_frame(const Ctx& c) {
    if (wi.want) { wi.want = false; if (wi.ph == WP_OFF) wi_open(c); }
    if (wi.ph == WP_OFF) return;
    uint32_t vb = psp_l32(0x08A78E14u), dv = std::min(vb - wi.vb, 8u);
    wi.vb = wi.seen = vb; wi.frames++;
    cr_vtick(c);
    if (wi.ph != WP_LOAD) wi_music(c, wi.ph != WP_OUT);
    if (wi.ph == WP_LOAD) {
        psp_gpu_fade(1, 1);
        if (!wi.loaded) return;
        if (wi.failed) { wi_close(c, "sin memoria"); return; }
        mpm_advance(c, wi.root);
        bool rdy = !psp_l32(0x08A79400u) && sm_white() != nullptr;
        for (const TnMovie* v : {&wi.list, &wi.conf, &wi.help, &tn_msg, &gw}) rdy = tn_ready(*v) && rdy;
        ws_load(c);
        if (ws.st == WS_READ || (ws.st == WS_READY && ws.draws < 12)) rdy = false;   // the first frames of a model hold its bind pose
        if ((!rdy || ++wi.age < 16) && ++wi.wait < (ws.st == WS_READ ? 900 : 300)) return;   // the bar's own start blackens the screen once: it stays unseen
        printf("esferas: texturas de los deseos %s en %d fotogramas\n", rdy ? "listas" : "incompletas", wi.wait);
        if (ws.st == WS_READY) { ws_go(c, WS_INTRO); wi.ph = WP_INTRO; } else wi_greet();
        psp_gpu_fade(0, 667);
        return;
    }
    mpm_advance(c, wi.root);
    ws_step(dv);
    if (wi.ph == WP_OUT) {
        psp_gpu_fade(1, 667);
        bool dark = psp_gpu_fade_now() >= 1, busy = psp_l32(0x08A79400u) != 0;
        if (dark && wi.paid && !busy) { wi.paid = false; mpm_call(c, 0x088512ACu, 0); busy = true; }   // the game's own autosave blackens the screen: only behind the last fade
        if ((dark && !wi.paid && !busy) || ++wi.wait > 700) wi_close(c, "fin");
        return;
    }
    tn_sayt += (int)dv;
    wi_input(c);
    wi_bar(c);
    wi.acc += dv;
    for (; wi.acc >= 2; wi.acc -= 2) {
        for (TnMovie* v : {&wi.list, &wi.conf, &wi.help, &tn_msg, &gw}) if (v->on) v->m.advance();
        if (wi.ph == WP_CLOSE && --wi.timer < 0) { if (ws.st == WS_LOOP) { ws_go(c, WS_LEAVE); wi.ph = WP_LEAVE; } else { wi.ph = WP_OUT; wi.wait = 0; } }
    }
}

static const TnXf WI_MID = {TN_SX, TN_RX / 2, TN_SY, 0};
static uint32_t wi_col(const fod::Quad& q, float k = 1) { uint32_t g = (uint32_t)(255 * k); return (uint32_t)std::min(255, q.c[3] * 255 / 128) << 24 | g << 16 | g << 8 | g; }
static void wi_text(const Ctx& c, const fod::Quad& q, const std::string& s, float x, float y, float room, int buf, float k = 1) {   // x, y = middle of the line's left edge
    uint32_t font = psp_l32(0x08A78EECu);
    uint32_t col = wi_col(q, k), st = cr_scratch() + 0x40;
    if (!font || s.empty() || (col >> 24) < 8) return;   // a movie that has gone out leaves its text slots there, transparent
    mpm_call(c, 0x08832448u, font);
    uint32_t a = cr_u16(s, buf);
    float w = (float)(int)mpm_call(c, 0x08831F68u, font, a), z = w > room ? room / w : 1.0f;
    psp_s32(st, 0); psp_s32(st + 4, 0); psp_s32(st + 8, col); psp_s32(st + 0xC, 1);
    psp_s32(st + 0x10, 1); psp_s32(st + 0x14, 1); psp_s32(st + 0x18, (col & 0xFF000000u) | 0x404040u); psp_s32(st + 0x1C, 2);
    mpm_call(c, 0x088321ECu, font, st);
    float ksx = cl_sx, ksy = cl_sy, kax = cl_ax, kay = cl_ay;
    int X = (int)x, Y = (int)(y - 7.5f * z);
    cl_sx = cl_sy = z; cl_ax = (float)X; cl_ay = (float)Y; cl_gu_on = z != 1.0f;
    mpm_call(c, 0x08832530u, font, (uint32_t)X, (uint32_t)Y, a, 0xFFFFFFFFu, 0xFFFFFFFFu);
    cl_gu_on = false; cl_sx = ksx; cl_sy = ksy; cl_ax = kax; cl_ay = kay;
    psp_s32(st + 8, 0xFFFFFFFFu); psp_s32(st + 0xC, 0); psp_s32(st + 0x18, 0xFF404040u); psp_s32(st + 0x1C, 0);
    mpm_call(c, 0x088321ECu, font, st);
    mpm_call(c, 0x08832500u, font);
}
static void wi_list_draw(const Ctx& c) {
    if (!wi.list.on) return;
    fod::Movie& m = wi.list.m;
    char s[32];
    m.uv("mc_yajirusi_icon_up", 0, 32, 32, 32); m.uv("mc_yajirusi_icon_down", 32, 32, 32, 32); m.mark("mc_menu_text_off");
    auto row = [&](int i) { return wi_at(i == 4 ? wi.out : wi.top + i); };
    for (int i = 0; i < 5; i++) {
        const Wish& w = wi.w[(size_t)row(i)];
        snprintf(s, sizeof s, WI_ROW, i + 1);
        float u = w.kind == WK_MAP ? 64.0f : w.kind == WK_ITEM ? (w.cls == 0 ? 192.0f : w.cls == 2 ? 64.0f : 128.0f) : 0.0f, v = w.kind == WK_MAP || w.kind == WK_CHARA ? 64.0f : 0.0f;
        m.uv("mc_icon_play", u, v, 64, 64, s);
        m.show(s, i < 4 || wi.scrolled); m.color(s, w.own ? 0.5f : 1.0f);
    }
    tn_q.clear(); m.draw(tn_q);
    auto plate = [&](const fod::Quad& q) { int r = 0; return q.top >= 0 && sscanf(m.clips[(size_t)q.top].name.c_str(), WI_ROW, &r) == 1 ? r : 0; };
    const uint32_t Y0 = (uint32_t)(106 * TN_SY), H = (uint32_t)(180 * TN_SY + 0.5f);
    bh_begin();
    for (auto& q : tn_q) if (q.img != -2 && !plate(q)) tn_quad(wi.list, q, WI_MID);
    bh_end();
    mpm_call(c, 0x08A6495Cu, 0, Y0, 480, H);
    bh_begin();
    for (auto& q : tn_q) if (q.img != -2 && plate(q)) tn_quad(wi.list, q, WI_MID);
    bh_end();
    for (auto& q : tn_q) if (int r = q.img == -2 ? plate(q) : 0) { const Wish& w = wi.w[(size_t)row(r - 1)]; wi_text(c, q, w.name, q.p[0][0] * TN_SX + WI_MID.ox + 4, (q.p[0][1] + 9) * TN_SY, 262, r - 1, w.own ? 0.5f : 1.0f); }
    mpm_call(c, 0x08A6495Cu, 0, 0, 480, 272);
}
static void wi_conf_draw() {
    if (!wi.conf.on) return;
    fod::Movie& m = wi.conf.m;
    char s[32];
    for (int i = 0; i < 3; i++) {
        snprintf(s, sizeof s, WI_ASK, i + 1);
        m.uv("mc_reconfir_text_on", 0, 32.0f * i, 256, 32, s); m.uv("mc_reconfir_text_off", 0, 32.0f * i, 256, 32, s);
        m.color(s, i == 2 ? (wi_cur().kind == WK_ITEM ? 1.0f : 0.5f) : i == 0 && wi_cur().own ? 0.5f : 1.0f);
    }
    tn_q.clear(); m.draw(tn_q);
    bh_begin();
    for (auto& q : tn_q) tn_quad(wi.conf, q, WI_MID);
    bh_end();
}
static void wi_help_draw(const Ctx& c) {
    if (!wi.help.on) return;
    fod::Movie& m = wi.help.m;
    const Wish& w = wi_cur();
    m.mark("mc_dammy_text_1"); m.mark("mc_dammy_text_2");
    m.uv("mc_icon_item_potara", std::min(w.cls, 3) * 64.0f, 0, 64, 64);
    m.show("mc_icon_item_cost", w.cost > 0); m.uv("mc_icon_item_cost", (w.cost - 1) * 32.0f, w.type * 42.0f, 32, 42);
    m.show("mc_item_details_icon", false);
    tn_q.clear(); m.draw(tn_q);
    const TnXf full{480.0f / 512.0f, 0, TN_SY, 0};
    bh_begin();
    for (auto& q : tn_q) if (q.img != -2) tn_quad(wi.help, q, q.img == 0 ? full : WI_MID);
    bh_end();
    uint32_t font = psp_l32(0x08A78EECu);
    for (auto& q : tn_q) {
        if (q.img != -2 || !font) continue;
        float x = q.p[0][0] * TN_SX + WI_MID.ox, y = q.p[0][1] * TN_SY;
        if (m.clips[(size_t)q.clip].name == "mc_dammy_text_1") { wi_text(c, q, w.name, x + 16, y + 4, 220, 5); continue; }
        static CrWrap wk;
        mpm_call(c, 0x08832448u, font);
        std::vector<std::string> ls = cr_wrap(c, font, w.desc, 296, 1.0f, wk);
        mpm_call(c, 0x08832500u, font);
        for (size_t i = 0; i < ls.size() && i < 8; i++) wi_text(c, q, ls[i], x, y + 10 + 17.0f * (float)i, 300, 20 + (int)i);
    }
}
static void wi_draw(const Ctx& c) {
    if (wi.root) mpm_draw_holder(c, wi.root);   // shows nothing: it places the button bar
    if (wi.ph <= WP_LOAD) return;
    wi.draws++; sm_frame++;
    mpm_call(c, 0x08A6495Cu, 0, 0, 480, 272);
    bh_begin();
    if (const BhTex* t = sm_white()) bh_quad(t, 1, 7, 1, 7, 0, 480, 0, 272, 0xFF1C100Au);   // under the dragon's scene, or alone without it
    bh_end();
    if (ws.draws) {
        bh_w(0x00, 0xF30000u);
        if (float f = ws_flash(); f > 0) { bh_begin(); if (const BhTex* t = sm_white()) bh_quad(t, 1, 7, 1, 7, 0, 480, 0, 272, (uint32_t)(f * 255) << 24 | 0xFFFFFFu); bh_end(); }
    }
    tn_msg.m.mark("mc_message_text");
    tn_msg_draw(c);
    wi_list_draw(c);   // its frame ends over the box
    wi_conf_draw();
    wi_help_draw(c);
    if (gw.on) { gw_set(); bh_begin(); gw_draw(); bh_end(); }
}
