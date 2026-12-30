// Item 93, tournaments of BT3 (mod with a Tournament folder): BT3's movies played by the port over the background of the multiplayer menu
#include "ui/fod.h"
#include <set>

enum { TNN_LOAD = 59, TNN_PAK, TNN_ANIM, TNN_DRAW, TNN_END };
enum { TP_LOAD, TP_WAIT, TP_IN, TP_MENU, TP_OUT, TP_DONE };
enum { TL_TOP, TL_TOUR, TL_INFO, TL_LEVEL, TL_NUM, TL_N };
enum { TH_BG, TH_LAYERS, TH_FIRE, TH_ROOT, TH_N };
static const int TN_TITLE = 196;   // title of the header in the multiplayer pak (AGS, then a texture per language)

struct TnMovie { fod::Movie m; std::vector<std::vector<std::string>> t; bool on = false; };
struct TnData {
    bool ok = false; int lang = -1;
    std::map<std::string, std::vector<std::pair<int, std::vector<std::string>>>> movies;
    std::vector<std::string> line;
    int cpu[15] = {}, prize[5][21] = {};
    std::vector<int> cost;
};
static TnData tn_d;
// the mode's clock and open tournament, as BT3 keeps them in its save
struct TnSave { int hour = 7, open = -1, level = 0, seen = 0; };
static TnSave tn_s;
static std::string tn_spath() { const char* e = getenv("TTT_SAVE_DIR"); return std::string(e && *e ? e : "save") + "/tournament.txt"; }
static void tn_store(bool load = false) {
    static int old[4] = {-9, 0, 0, 0};
    static bool read = false;
    int* v[4] = {&tn_s.hour, &tn_s.open, &tn_s.level, &tn_s.seen};
    if (load) {
        if (read) return;
        read = true;
        if (FILE* f = fopen(tn_spath().c_str(), "r")) {
            int a[4];
            if (fscanf(f, "%d %d %d %d", &a[0], &a[1], &a[2], &a[3]) == 4 && a[0] >= 0 && a[0] < 24 && a[1] >= -1 && a[1] < 5 && a[2] >= 0 && a[2] < 3) for (int i = 0; i < 4; i++) *v[i] = old[i] = a[i];
            fclose(f);
        }
        return;
    }
    bool same = true;
    for (int i = 0; i < 4; i++) { same = same && old[i] == *v[i]; old[i] = *v[i]; }
    if (same) return;
    FILE* f = fopen(tn_spath().c_str(), "w");
    if (!f) { printf("torneo: no se pudo guardar %s\n", tn_spath().c_str()); return; }
    fprintf(f, "%d %d %d %d\n", old[0], old[1], old[2], old[3]);
    fclose(f);
}

static uint32_t tn_w = 0, tn_loader = 0, tn_hnd[TH_N], tn_hld[TH_N], tn_hdr = 0, tn_nav = 0, tn_mem = 0, tn_vb = 0, tn_seen = 0;
static int tn_phase = TP_LOAD, tn_lv = 0, tn_cur[TL_N] = {}, tn_seq = 0, tn_say = -1, tn_sayt = 0, tn_blink = 90, tn_wait = 0, tn_icon = 0;
static int tn_age = 0, tn_back = 0;   // frames since the button bar was made / until the main menu is shown again
float psp_gpu_fade_now();
static int tn_scr = 0, tn_nxt = -1, tn_step = 1;   // 0 tournament menu, 1 entrant select / screen after the fade (-1 main menu) / frames advanced
static bool tn_hdr_on = false;
static bool tn_want = false, tn_invite = false, tn_chosen = false, tn_paid = false;
static TnMovie tn_menu, tn_msg, tn_inv;

static bool tn_on() {
    static int v = -1; static uint32_t at = 0;
    uint32_t vb = psp_l32(0x08A78E14u);
    if (v < 0 || vb - at > 600) { v = !psp_cr_file("Tournament/movies.txt").empty(); at = vb; }
    return v > 0;
}
static bool tr_busy();
static bool wi_busy();   // wish.inc: the wish screen of the dragon balls uses the same movies and textures
static bool wi_shown();
static bool tn_busy() { return tn_w || tn_want || tr_busy() || wi_busy(); }
static bool tn_shown() { return (tn_w && psp_l32(0x08A78E14u) - tn_seen <= 3) || wi_shown(); }
static void tn_ask() { tn_want = true; }
static void tn_menu_back() { tn_back = 10; }

static uint32_t tn_desc(uint32_t lang) {
    static const char* T[2] = {"Enter the tournaments and fight your way to the final.", "Participa en los torneos y llega hasta la final."};
    cr_setup();
    return cr_u16(T[mpm_li(lang)], 14);
}

static std::string tn_dir = "Tournament/";   // folder of the mod being read
static std::string tn_file(const std::string& rel) {
    std::string f = psp_cr_file(tn_dir + (tn_d.lang ? "es/" : "en/") + rel);
    if (f.empty()) f = psp_cr_file(tn_dir + "common/" + rel);
    if (f.empty()) f = psp_cr_file(tn_dir + (tn_d.lang ? "en/" : "es/") + rel);
    return f;
}
static std::vector<uint8_t> tn_read(const std::string& f) {
    std::vector<uint8_t> d;
    if (FILE* fp = f.empty() ? nullptr : fopen(f.c_str(), "rb")) {
        fseek(fp, 0, SEEK_END); long n = ftell(fp); fseek(fp, 0, SEEK_SET);
        d.resize(n > 0 ? (size_t)n : 0);
        if (fread(d.data(), 1, d.size(), fp) != d.size()) d.clear();
        fclose(fp);
    }
    return d;
}
static std::vector<std::string> tn_lines(const std::string& f) {
    std::vector<std::string> v(1);
    for (uint8_t ch : tn_read(f)) { if (ch == '\n') v.emplace_back(); else if (ch != '\r') v.back() += (char)ch; }
    return v;
}
static void tn_ints(const std::string& s, int* o, int n) { const char* p = s.c_str(); char* e; for (int i = 0; i < n; i++, p = e) { o[i] = (int)strtol(p, &e, 10); if (e == p) break; } }
static bool tn_data(int lang) {
    if (tn_d.ok && tn_d.lang == lang) return true;
    tn_d = TnData(); tn_d.lang = lang;
    std::vector<std::pair<int, std::vector<std::string>>>* mv = nullptr;
    for (auto& l : tn_lines(psp_cr_file(tn_dir + "movies.txt"))) {
        size_t q = l.find('=');
        if (l.size() > 2 && l[0] == '[') mv = &tn_d.movies[l.substr(1, l.size() - 2)];
        else if (mv && q != std::string::npos) {
            std::vector<std::string> n(1);
            for (char ch : l.substr(q + 1)) { if (ch == ' ') n.emplace_back(); else n.back() += ch; }
            mv->push_back({atoi(l.c_str()), n});
        }
    }
    std::string tx = psp_cr_file(tn_dir + (lang ? "es.txt" : "en.txt"));
    if (tx.empty()) tx = psp_cr_file(tn_dir + (lang ? "en.txt" : "es.txt"));
    for (auto& l : tn_lines(tx)) if (!l.compare(0, 5, "line.")) {
        size_t q = l.find('='); int k = atoi(l.c_str() + 5);
        if (q == std::string::npos || k < 0 || k > 999) continue;
        if ((int)tn_d.line.size() <= k) tn_d.line.resize((size_t)k + 1);
        tn_d.line[(size_t)k] = l.substr(q + 1);
    }
    for (auto& l : tn_lines(psp_cr_file(tn_dir + "tables.txt"))) {
        size_t q = l.find('=');
        if (!l.compare(0, 4, "cpu=")) tn_ints(l.substr(4), tn_d.cpu, 15);
        else if (!l.compare(0, 5, "cost=")) { tn_d.cost.assign(161, 7); tn_ints(l.substr(5), tn_d.cost.data(), 161); }
        else if (!l.compare(0, 6, "prize.") && q != std::string::npos && l[6] >= '0' && l[6] < '5') tn_ints(l.substr(q + 1), tn_d.prize[l[6] - '0'], 21);
    }
    tn_d.ok = !tn_d.movies.empty();
    printf("torneo: mod leido, %d peliculas, %d textos (%s)\n", (int)tn_d.movies.size(), (int)tn_d.line.size(), lang ? "es" : "en");
    return tn_d.ok;
}
static bool tn_open_movie(TnMovie& v, const std::string& name) {
    v = TnMovie();
    std::vector<uint8_t> d = tn_read(tn_file(name + ".fod"));
    auto it = tn_d.movies.find(name);
    if (it == tn_d.movies.end() || !v.m.load(d.data(), d.size())) { printf("torneo: la pelicula %s no se pudo leer (%u bytes)\n", name.c_str(), (unsigned)d.size()); return false; }
    v.t.resize(v.m.imgs.size());
    for (auto& s : it->second) if (s.first >= 0 && s.first < (int)v.t.size()) v.t[(size_t)s.first] = s.second;
    return true;
}
// BT3 keeps its transparent texels white: they take the colour of the drawing beside them (the filter mixed that white into the edges)
static void tn_edges(std::vector<uint32_t>& px, int w, int h) {
    std::vector<uint8_t> f(px.size());
    for (size_t i = 0; i < px.size(); i++) f[i] = px[i] >> 24 ? 1 : 0;
    for (uint8_t pass = 1; pass <= 2; pass++) for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        size_t i = (size_t)y * w + x;
        if (f[i]) continue;
        uint32_t r = 0, g = 0, b = 0, n = 0;
        for (int v = std::max(0, y - 1); v <= std::min(h - 1, y + 1); v++) for (int u = std::max(0, x - 1); u <= std::min(w - 1, x + 1); u++) {
            size_t k = (size_t)v * w + u;
            if (!f[k] || f[k] > pass) continue;
            uint32_t p = px[k], a = pass == 1 ? p >> 24 : 1;
            r += (p & 255) * a; g += (p >> 8 & 255) * a; b += (p >> 16 & 255) * a; n += a;
        }
        if (n) { px[i] = r / n | g / n << 8 | b / n << 16; f[i] = pass + 1; }
    }
    for (size_t i = 0; i < px.size(); i++) if (!f[i]) px[i] = 0;
}
static const BhTex* tn_tex(const std::string& n) {
    return sm_get((tn_dir[0] == 'T' ? "p:trn/" : "p:dbw/") + n, [f = tn_file(n + ".png")](std::vector<uint32_t>& px, int* w, int* h) { if (!sm_file(f, px, w, h)) return false; tn_edges(px, *w, *h); return true; });
}
static bool tn_ready(const TnMovie& v) { bool r = true; for (auto& s : v.t) for (auto& n : s) if (!tn_tex(n)) r = false; return r; }

// ---- drawing: x = sx * x + ox, y = sy * y + oy in 480x272 units
struct TnXf { float sx, ox, sy, oy; };
static const float TN_SX = 480.0f / 512.0f * 0.7555556f, TN_SY = 272.0f / 448.0f, TN_RX = 480.0f - 512.0f * TN_SX;   // BT3's 4:3 picture
static void tn_prim(const BhTex* t, const fod::Quad& q, const TnXf& f, uint32_t col, bool add) {
    float x[4], y[4], u0 = q.uv[0], u1 = q.uv[2], v0 = q.uv[1], v1 = q.uv[3];
    if (q.img < 0) { u0 = v0 = 1; u1 = v1 = 7; }
    for (int i = 0; i < 4; i++) { x[i] = q.p[i][0] * f.sx + f.ox; y[i] = q.p[i][1] * f.sy + f.oy; }
    if (std::max(std::max(x[0], x[1]), std::max(x[2], x[3])) <= 0 || std::min(std::min(x[0], x[1]), std::min(x[2], x[3])) >= 480) return;
    if (std::fabs(y[1] - y[0]) < 0.02f && std::fabs(x[2] - x[0]) < 0.02f) {
        if (x[1] < x[0]) { std::swap(x[0], x[1]); std::swap(u0, u1); }
        if (y[2] < y[0]) { std::swap(y[0], y[2]); std::swap(v0, v1); }
        bh_quad(t, u0, u1, v0, v1, x[0], x[1], y[0], y[2], col, add);
        return;
    }
    bh_quad(t, 0, 0, 0, 0, 0, 0, 0, 0, 0, add);   // binds the texture and the blend
    uint32_t v = bh_vbuf + bh_vpos;
    bh_vpos = (bh_vpos + 96) % (4 * 0x8000);
    static const int O[4] = {0, 1, 3, 2};
    for (int k = 0; k < 4; k++) {
        int i = O[k]; uint32_t b = v + 24 * k;
        float a[2] = {i & 1 ? u1 : u0, i & 2 ? v1 : v0}, p[3] = {x[i], y[i], 0};
        memcpy(psp_p(b), a, 8); psp_s32(b + 8, col); memcpy(psp_p(b + 12), p, 12);
    }
    bh_w(0x10, ((v >> 24) & 0xF) << 16); bh_w(0x01, v); bh_w(0x04, (5u << 16) | 4);
}
// TTT's arrow (up; turned for the sides) in the place, size kept, and fade of BT3's
static bool tn_arrow(const TnMovie& v, const fod::Quad& q, const TnXf& f) {
    if (q.img < 0 || q.clip < 0) return false;
    const std::string& n = v.m.clips[(size_t)q.clip].name;
    if (n.compare(0, 11, "mc_yajirusi")) return false;
    bool up = n.find("_up") != std::string::npos, down = n.find("_down") != std::string::npos, left = n == "mc_yajirusi_l" || n == "mc_yajirusi_left";
    const BhTex* t = up ? sm_piece("arrow_up") : down ? sm_piece("arrow_down") : sm_piece_rot("arrow_up", !left);
    if (!t) return true;
    float x = (q.p[0][0] + q.p[3][0]) / 2 * f.sx + f.ox, y = (q.p[0][1] + q.p[3][1]) / 2 * f.sy + f.oy, k = n == "mc_yajirusi_left" ? 0.5f : 0.8f, w = t->ow * k, h = t->oh * k;
    if (uint32_t a = (uint32_t)std::min(255, q.c[3] * 255 / 128)) bh_quad(t, 0, (float)t->ow, 0, (float)t->oh, x - w / 2, x + w / 2, y - h / 2, y + h / 2, a << 24 | 0xFFFFFFu);
    return true;
}
static void tn_quad(const TnMovie& v, fod::Quad q, const TnXf& f) {   // PS2 colours: 128 = the texture as it is, more adds light
    if (tn_arrow(v, q, f)) return;
    if (q.img >= 0) for (int i = 0; i < 2; i++) {   // half a texel inside its cell: the smoothing took the colour of the next cell, or of the opposite edge, into a thin line
        float d = q.uv[i + 2] - q.uv[i], k = d > 1 ? 0.5f : d < -1 ? -0.5f : 0.0f;
        q.uv[i] += k; q.uv[i + 2] -= k;
    }
    const BhTex* t = nullptr;
    if (q.img < 0) t = sm_white();
    else if (!v.t[(size_t)q.img].empty()) { auto& n = v.t[(size_t)q.img]; t = tn_tex(n[(size_t)std::min(std::max(q.sub, 0), (int)n.size() - 1)]); }
    if (!t) return;
    uint32_t c[3], over = 0, col = 0, a = (uint32_t)std::min(255, q.c[3] * 255 / 128);
    for (int i = 0; i < 3; i++) { c[i] = (uint32_t)std::min(255, q.c[i] * 255 / 128); col |= c[i] << (8 * i); over |= (uint32_t)std::min(255, std::max(0, q.c[i] - 128) * 2) << (8 * i); }
    tn_prim(t, q, f, col | a << 24, false);
    if (over) tn_prim(t, q, f, over | a << 24, true);
}
static std::vector<fod::Quad> tn_q;

// ---- the guide's window (BT3's movie, TTT's font)
bool psp_snd_trn(const std::string& rel, float gain, bool jingle);
void psp_snd_trn_fade();
static bool tn_voiced = false;
static void tn_talk(int l) {
    char b[16];
    snprintf(b, sizeof b, "guide_%03d", l);
    tn_say = l; tn_sayt = 0; tn_voiced = psp_cr_voice(b) >= 0;
    if (tn_voiced) cr_vplay_file(b, 3);
}
static void tn_hush() { tn_say = -1; if (cr_vkind == 3) cr_vstop(); }
static float tn_vol(uint32_t off) { uint32_t p = psp_l32(0x08A7F708u); return guest_ptr(p) ? std::min(10, (int)psp_l8(p + off)) / 10.0f : 1.0f; }
static bool tn_play(const char* n) { return psp_snd_trn(std::string("Sounds/") + n + ".wav", 0.7f * tn_vol(0x52C3), false); }
static bool tn_sfx(uint32_t bank, uint32_t id) {   // only the sounds TTT has not: locked option, chips meeting
    return bank == 1 && id == 7 ? tn_play("1_07") : bank == 2 && id == 7 && tn_scr == 2 && tn_play("2_58");
}
// music of each screen, the fanfare of a new bracket first
static int tn_mid = 0x112A, tn_jin = 0;
static void tn_song() {
    int t = tn_cur[TL_TOUR], id = psp_cr_voice(tn_scr == 0 ? "trn_menu" : tn_scr == 1 ? "trn_select" : t == 0 ? "trn_bracket_world" : t == 2 ? "trn_bracket_cell" : "trn_bracket");
    tn_mid = id >= 0 ? id : 0x112A; tn_jin = 0;
}
static void tn_jingle(const char* n, int wait) { if (psp_snd_trn(std::string("Music/") + n + ".wav", 0.6f * tn_vol(0x52C2), true)) tn_jin = wait; }
static int tn_saylen() { return tn_say >= 0 && tn_say < (int)tn_d.line.size() ? 90 + 3 * (int)tn_d.line[(size_t)tn_say].size() : 0; }
static bool tn_idle() { return tn_voiced && tn_say >= 0 ? tn_sayt > 3600 || (cr_vname.empty() && !cr_vplay) : tn_sayt >= tn_saylen(); }
static bool tn_speaks() { return tn_w && tn_voiced && tn_say >= 0 && !tn_idle(); }
static int tn_mouth() { return tn_say < 0 || tn_idle() ? 1 : tn_voiced ? !(psp_lip_dir("menus/tournament_voices") > 0) : tn_sayt / 6 % 2; }   // 0 open
// TTT's description box (state 5 of the multiplayer selector) behind the text, moved by BT3's window
static uint32_t tn_box = 0, tn_boxr = 0;
static void tn_box_make(const Ctx& c, uint32_t hnd, uint32_t root) {
    tn_box = hnd && root ? mpm_alloc(c, 0x54) : 0; tn_boxr = root;
    if (tn_box) { mpm_call(c, 0x089D1EE8u, tn_box, hnd, 5, 5); mpm_state(c, tn_box, 5); }
}
static void tn_box_free(const Ctx& c) { if (tn_box) mpm_call(c, 0x089D248Cu, tn_box, 3); tn_box = tn_boxr = 0; }
static float tn_box_draw(const Ctx& c, float dy) {   // returns its top
    uint32_t s = mpm_slot(c, tn_boxr, S_SETSUMEI);
    int x = s ? (int)psp_l32(s + 0xE4) : 0, y = s ? (int)psp_l32(s + 0xE8) : 0;
    if (y < 100 || y > 272 || x) { x = 0; y = 190; }
    psp_s32(tn_box + 8, 0); psp_s32(tn_box + 0x18, (uint32_t)x); psp_s32(tn_box + 0x1C, (uint32_t)(y + (int)dy));
    mpm_advance(c, tn_box);
    mpm_draw_holder(c, tn_box);
    return (float)(y + (int)dy);
}
static void tn_msg_draw(const Ctx& c) {
    if (!tn_msg.on) return;
    TnXf f{480.0f / 512.0f, 0, TN_SY, 0};
    tn_q.clear(); tn_msg.m.draw(tn_q);
    float tx = -1, ty = 0; int wd = 344;
    if (tn_box) {
        for (auto& q : tn_q) if (q.img == -2) { tx = tn_dir[0] == 'T' ? q.p[0][0] * f.sx : 14; ty = (q.p[0][1] - 338) * f.sy; }   // 338: at rest
        if (tx < 0 || ty > 80) return;
        if (tx < 20) wd = 452;
        ty = tn_box_draw(c, ty) + 11;
    } else {
        bh_begin();
        for (auto& q : tn_q) { if (q.img == -2) { tx = q.p[0][0] * f.sx; ty = q.p[0][1] * f.sy; } else tn_quad(tn_msg, q, f); }
        bh_end();
    }
    uint32_t font = psp_l32(0x08A78EECu);
    if (tx < 0 || !font || tn_say < 0 || tn_say >= (int)tn_d.line.size()) return;
    mpm_call(c, 0x08832448u, font);
    static CrWrap wk;
    const std::vector<std::string>& ls = cr_wrap(c, font, tn_d.line[(size_t)tn_say], wd, 1.0f, wk);
    int n = std::min(3, (int)ls.size());
    for (int i = 0; i < n; i++) mpm_call(c, 0x08832530u, font, (uint32_t)(int)tx, (uint32_t)((int)ty + 15 * i), cr_u16(ls[(size_t)i], 10 + i), 0xFFFFFFFFu, 0xFFFFFFFFu);
    mpm_call(c, 0x08832500u, font);
}

// ---- tournament menu (BT3 mode 33)
static void tn_num(fod::Movie& m, const char* parent, const char* fmt, int first, int count, int value, float cell, int mode) {   // mode 0 blank zeros, 1 zeros, 2 dashes
    char n[48];
    bool on = false;
    int d[10] = {}, x = std::max(0, value);
    for (int i = 0; i < count && i < 10; i++, x /= 10) d[i] = x % 10;
    for (int i = count - 1; i >= 0; i--) {
        snprintf(n, sizeof n, fmt, i + first);
        int k = mode == 2 ? 10 : d[i];
        on = on || d[i] || mode || !i;
        m.show(n, on, parent);
        m.uv(n, (float)(k % 4) * cell, (float)(k / 4) * cell, cell, cell, parent);
    }
}
static void tn_menu_set() {
    fod::Movie& m = tn_menu.m;
    char n[48];
    int top = tn_cur[TL_TOP], t = tn_cur[TL_TOUR], k = tn_cur[TL_NUM] + 1;
    m.tex("mc_guide_satan_mouth", tn_mouth());
    m.show("mc_guide_satan_eye", tn_blink <= 12); m.tex("mc_guide_satan_eye", tn_blink > 4 && tn_blink <= 8 ? 1 : 0);
    tn_num(m, "mc_timer", "mc_timer_num%02d", 2, 2, tn_s.hour, 64, 1);
    for (int i = 0; i < 2; i++) { snprintf(n, sizeof n, "mc_menu_text_zenny%d", i); tn_num(m, n, "menu_text_num%d", 0, 7, tn_d.prize[t][3 * i + tn_s.level], 32, top == 1 ? 2 : 0); }
    for (int i = 0; i < 2; i++) { snprintf(n, sizeof n, "mc_menu_plate_%02d", i + 1); m.uv("mc_menu_text_off", 0, i * 32.0f, 512, 32, n); m.uv("mc_menu_text_on", 0, i * 32.0f, 512, 32, n); }
    m.uv("mc_icon_ship", (float)(tn_icon / 4 % 4) * 64, 0, 64, 64);
    for (int i = 0; i < 5; i++) {
        snprintf(n, sizeof n, "mc_taikai_plate_%02d", i + 1);
        m.color(n, top == 1 || tn_s.open == i ? 1.0f : 0.5f);
        m.uv("mc_taikai_text_off", 0, i * 32.0f + 64, 512, 32, n); m.uv("mc_taikai_text_on", 0, i * 32.0f + 64, 512, 32, n);
        m.uv("mc_taikai_icon_s", i * 64.0f, 0, 64, 64, n);
    }
    m.uv("mc_taikaititle_text", 0, (float)(t % 4) * 64, 512, 64, "mc_taikaititle_plate"); m.tex("mc_taikaititle_text", t / 4, "mc_taikaititle_plate");
    m.uv("mc_plate_icon_mark", (float)(t % 4) * 64, (float)(t / 4) * 64, 64, 64, "mc_taikaititle_plate");
    m.tex("mc_taikai_icon", t);
    for (int i = 0; i < 2; i++) { const char* a = i ? "mc_yajirusi_l" : "mc_yajirusi_r"; m.uv(a, i * 64.0f, 0, 64, 64, "mc_yajirusi_u_l"); m.show(a, top == 1, "mc_yajirusi_u_l"); }
    for (int i = 0; i < 3; i++) { snprintf(n, sizeof n, "mc_dragonball_off_%02d", i + 1); m.uv("mc_dragonball_off", i * 64.0f, 0, 64, 64, n); m.uv("mc_dragonball_on", i * 64.0f, 0, 64, 64, n); }
    m.uv("mc_suji_01", (float)(k % 4) * 64, (float)(k / 4) * 64, 64, 64);
    for (int i = 0; i < 2; i++) { snprintf(n, sizeof n, "mc_plate_text_01_%d", i + 1); m.uv(n, 0, (i ^ 1) * 32.0f, 256, 32); }
    for (int i = 1; i < 3; i++) { snprintf(n, sizeof n, "mc_menu_text_01_%d", i); m.uv(n, 0, i * 32.0f, 256, 32); }
}
static void tn_clip(int kind, const char* label) {
    char n[48];
    if (kind == TL_INFO) snprintf(n, sizeof n, "mc_taikaititle_plate");
    else snprintf(n, sizeof n, kind == TL_TOP ? "mc_menu_plate_%02d" : kind == TL_TOUR ? "mc_taikai_plate_%02d" : "mc_dragonball_off_%02d", tn_cur[kind] + 1);
    tn_menu.m.clip_go(n, label);
}
// which tournament is held at the hour of the mode's clock; a new one sends its invitation and gets a random level
static void tn_check_open() {
    int h = tn_s.hour, o = h >= 7 && h <= 12 ? 0 : h >= 13 && h <= 18 ? 1 : h >= 19 ? 2 : h <= 4 ? 3 : 4;
    if (tn_s.open == o) return;
    tn_s.open = o; tn_s.level = rand() % 3; tn_invite = true;
}
static void tn_step_cur(int n, int d) { tn_clip(tn_lv, "fl_off_start"); tn_cur[tn_lv] = (tn_cur[tn_lv] + d + n) % n; tn_clip(tn_lv, "fl_on_start"); }
static void tn_input(const Ctx& c) {
    fod::Movie& m = tn_menu.m;
    uint32_t pad = 0x08B4E990u, pr = psp_l32(pad + 0x30), rep = psp_l32(pad + 0x34);
    bool ok = pr & psp_l32(0x08A793D4u), back = pr & psp_l32(0x08A793D0u), real = tn_cur[TL_TOP] == 0;
    int v = rep & 8 ? -1 : rep & 4 ? 1 : 0, h = rep & 1 ? -1 : rep & 2 ? 1 : 0;
    if (!m.pad) return;
    auto snd = [&](int k) { mpm_sfx(c, 1, (uint32_t)k); };
    switch (tn_lv) {
        case TL_TOP:
            if (v) { tn_step_cur(2, v); tn_talk(tn_cur[TL_TOP] + 14); snd(3); }
            else if (ok) { m.go("fl_taikaisentaku_in"); tn_clip(TL_TOP, "fl_ok"); tn_clip(TL_TOUR, "fl_on_start"); if (real) tn_talk(17); tn_lv = TL_TOUR; snd(6); }
            else if (back) { m.go("fl_menu_cancel"); tn_nxt = -1; tn_phase = TP_OUT; snd(0); }
            break;
        case TL_TOUR:
            if (v) { tn_step_cur(5, v); snd(3); }
            else if (ok && (!real || tn_s.open == tn_cur[TL_TOUR])) {
                m.go("fl_taikai_setumei_in"); tn_clip(TL_TOUR, "fl_ok"); tn_clip(TL_INFO, "fl_on_start");
                tn_talk(18 + 2 * tn_cur[TL_TOUR]); tn_lv = TL_INFO; snd(6);
            } else if (ok) { tn_talk(28); if (!tn_sfx(1, 7)) snd(0); }
            else if (back) { m.go("fl_taikaisentaku_cancel"); tn_clip(TL_TOUR, "fl_off_start"); tn_clip(TL_TOP, "fl_on_start"); tn_talk(tn_cur[TL_TOP] + 14); tn_lv = TL_TOP; snd(0); }
            break;
        case TL_INFO:
            if (tn_idle() && tn_say == 18 + 2 * tn_cur[TL_TOUR]) tn_talk(tn_say + 1);
            if (ok) { m.go("fl_nanidoi_in"); if (real) tn_cur[TL_LEVEL] = tn_s.level; tn_clip(TL_LEVEL, "fl_on_start"); tn_talk(real ? 30 : 29); tn_lv = TL_LEVEL; snd(6); }
            else if (back) { m.go("fl_taikai_setumei_cancel"); tn_clip(TL_INFO, "fl_off_start"); tn_talk(real ? 17 : 15); tn_lv = TL_TOUR; snd(0); }
            break;
        case TL_LEVEL:
            if (h && !real) { tn_step_cur(3, h); snd(3); }
            else if (ok) { m.go("fl_ninzu_in"); if (real) tn_cur[TL_NUM] = 0; tn_clip(TL_LEVEL, "fl_ok"); tn_talk(real ? 32 : 31); tn_lv = TL_NUM; snd(6); }
            else if (back) { m.go("fl_nanidoi_cancel"); tn_clip(TL_LEVEL, "fl_off_start"); tn_talk(18 + 2 * tn_cur[TL_TOUR]); tn_lv = TL_INFO; snd(0); }
            break;
        case TL_NUM:
            if (h && !real) { tn_cur[TL_NUM] = (tn_cur[TL_NUM] + h + 8) % 8; snd(3); }
            else if (ok) { tn_talk(33); tn_seq = 90; tn_chosen = true; snd(6); }
            else if (back) { m.go("fl_ninzu_cancel"); tn_talk(real ? 30 : 29); tn_lv = TL_LEVEL; snd(0); }
            break;
    }
}
static void tn_menu_in() { tn_store(); tn_talk(3); tn_menu.m.go("fl_menu_in"); tn_clip(TL_TOP, "fl_on_start"); tn_seq = 0; }
// the guide's speech before the menu: first visit (lines 0..2), then the invitation of a new tournament
static void tn_sequence(const Ctx& c) {
    bool ok = psp_l32(0x08B4E990u + 0x30) & psp_l32(0x08A793D4u), next = tn_idle() || ok || (tn_seq == 90 && psp_l32(0x08B4E990u + 0x30) & 0x1000);
    if (ok && tn_seq != 20 && tn_seq != 22) mpm_sfx(c, 1, 6);
    switch (tn_seq) {
        case 1: case 2: if (next) { tn_talk(tn_seq); tn_seq++; } break;
        case 3: if (!next) break; tn_s.seen = 1; if (!tn_invite) { tn_menu_in(); break; } [[fallthrough]];
        case 10: tn_inv.on = true; tn_inv.m.go("fl_taikai_syotai_in"); tn_hush(); tn_seq = 20; break;
        case 20: if (tn_inv.m.trig & 1) { tn_talk(4); tn_seq = 21; } break;
        case 21: if (next) { tn_inv.m.go("fl_taikai_syotai_out"); tn_seq = 22; } break;
        case 22: if (tn_inv.m.trig & 1) { tn_inv.on = false; tn_invite = false; tn_menu_in(); } break;
        case 90: if (next) { tn_nxt = 1; tn_phase = TP_OUT; tn_seq = 0; } break;
    }
}

// ---- entrant select (BT3 mode 34): the port's BT3 select (sm_*) on its left side, with the entrants' panel and the guide of the tournament
enum { SV_NAMES, SV_GUIDE, SV_N };
struct TnFighter { int menu = -1, sys = -1, col = 0, dmg = 0, cus = 0; bool player = false; };
static std::vector<TnFighter> tn_ent;   // the entrants chosen, handed to the bracket
static TnMovie ts_v[SV_N];
static SmSide ts_e[8], ts_last;
static TnFighter ts_f[8];
static SmMenu ts_keep;   // the free battle select as it was
static bool ts_begun = false, ts_yam = false, ts_kept = false, ts_pdm = false, ts_seen1 = false;
static int ts_n = 1, ts_cur = 0, ts_end = 0, ts_timer = 0, ts_who = 0, ts_blink[2] = {90, 90};
static void ip_reset();
static void ts_close() {
    ip_reset();
    for (auto& v : ts_v) v = TnMovie();
    if (!ts_kept) return;
    sm = ts_keep; sm_pdm = ts_pdm; ts_kept = ts_host = false; sm_lift = 0;
}
static void ts_entry(const char* label) { char n[48]; snprintf(n, sizeof n, "mc_entry_text_%d", ts_cur); ts_v[SV_NAMES].m.clip_go(n, label); }
static void ts_turn(int k) {   // the reel stays and passes to entrant k
    SmAnim& a = sm_an[0];
    ts_cur = k; ts_tag = k + 1; sm.s[0] = ts_e[k];
    a.in = a.out = a.row = a.off = a.wipe = a.ok = -1; a.on = sm_now;
    ts_entry("fl_loop");
}
static bool ts_open() {
    if (!tn_open_movie(ts_v[SV_NAMES], "sel_names") || !tn_open_movie(ts_v[SV_GUIDE], "sel_guide_" + std::to_string(tn_cur[TL_TOUR]))) return false;
    int n = sm_cells(), first = 0;
    while (first < n && (!sm_open(first) || sm_random(first))) first++;
    if (first >= n) { printf("torneo: la plantilla no tiene personajes disponibles\n"); return false; }
    ts_keep = sm; ts_pdm = sm_pdm; ts_kept = ts_host = true;
    sm = SmMenu(); sm.n = 1; sm.vis[0] = sm.vis[1] = 0; sm_pdm = false; sm_lift = 18;
    sm_xo = sm_rt0 = -1; sm_an[0] = SmAnim(); sm_akey[0] = -1; sm_alpha[0] = 0;
    if (sm_rng == 0x9E3779B9u) sm_rng ^= (uint32_t)psp_time_us();
    ts_n = tn_cur[TL_NUM] + 1; ts_cur = ts_end = ts_timer = ts_who = 0; ts_tag = 1;
    ts_begun = false; ts_yam = tn_cur[TL_TOUR] == 4;
    for (int i = 0; i < 8; i++) {
        SmSide& d = ts_e[i];
        if (!i && ts_seen1 && !ts_yam && ts_last.pos < n && sm_open(ts_last.pos)) d = ts_last; else { d = SmSide(); d.pos = first; }
        d.row = 0; d.pad = 0; d.human = true; d.team = 0; d.st = SM_GRID; d.rp = -1; d.foc = 0;
        ts_f[i] = TnFighter();
        if (!ts_yam || i >= ts_n) continue;   // Yamcha Game: everything is drawn, the cursor does not move
        do d.pos = sm_rand(n); while (!sm_open(d.pos) || sm_random(d.pos));
        const RosterCell& k = sm_cell(d.pos);
        d.form = k.n > 1 ? sm_rand(k.n) : 0; d.cm = k.ids[d.form]; d.col = sm_rand(sm_ncol(d.cm)); d.cus = sm_rand(4);
    }
    sm.s[0] = ts_e[0];
    tn_ent.clear();
    printf("torneo: seleccion de participantes, torneo %d, %d jugadores, %d casillas\n", tn_cur[TL_TOUR], ts_n, n);
    return true;
}
static void ts_decide() {
    SmSide& d = sm.s[0];
    bool rd = sm_random(d.pos) && d.rp >= 0;
    const RosterCell& k = sm_cell(rd ? d.rp : d.pos);
    int f = rd ? d.rf : d.form, m = k.ids[f < k.n ? f : 0];
    ts_f[ts_cur] = {m, s3d_sys_of_menu(m), rd ? 0 : d.col, rd ? 0 : d.dmg, d.cus, true};
    ts_e[ts_cur] = d;
    if (!ts_cur && !ts_yam) { ts_last = d; ts_seen1 = true; }
    const TnFighter& t = ts_f[ts_cur];
    printf("torneo: participante %d, menu %d (id %d), color %d, danado %d, personalizacion %d\n", ts_cur + 1, m, t.sys, t.col, t.dmg, t.cus);
    ts_entry("fl_stop");
    if (ts_cur + 1 < ts_n) ts_turn(ts_cur + 1); else { ts_cur = ts_n; ts_end = 1; }
}
static bool ip_input(const Ctx& c);
static void ts_input(Ctx c) {
    if (!ts_v[SV_NAMES].m.pad) return;
    if (!ts_begun) { ts_begun = true; ts_entry("fl_loop"); }
    if (ip_input(c)) return;
    uint32_t pad = 0x08B4E990u, pr = psp_l32(pad + 0x30), rep = psp_l32(pad + 0x34);
    SmSide& d = sm.s[0];
    if (d.st == SM_GRID && pr & psp_l32(0x08A793D0u)) {
        mpm_sfx(c, 1, 0);
        if (!ts_cur) { tn_nxt = 0; tn_phase = TP_OUT; return; }
        ts_e[ts_cur] = d; ts_entry("fl_stop"); ts_turn(ts_cur - 1); d.st = sm_back_st(d);
        if (!ts_yam) return;
        d.st = SM_GRID;
        return;
    }
    SmSide o = d;
    if (ts_yam) {
        if (pr & 0x1000) { d.st = SM_DONE; mpm_sfx(c, 2, 7); }
        else { psp_s32(pad + 0x34, 0); sm_input0(c, 0); psp_s32(pad + 0x34, rep); d.form = o.form; d.cus = o.cus; }
    } else sm_input0(c, 0);
    sm_ev(0, o, rep & 8);
    if (d.st == SM_DONE && o.st != SM_DONE) ts_decide();
}
static bool tn_skip() { return psp_l32(0x08B4E990u + 0x30) & 0x1000; }   // Start
static void ts_ending(const Ctx& c, int n) {   // the guide's closing line, then BT3's 15 frames before the fade
    static const int L[5] = {0x23, 0x7B, 0x4E, 0xA0, 0xCB}, R[5] = {1, 2, 2, 1, 2};
    int t = tn_cur[TL_TOUR];
    if (ts_end == 1 && cr_vkind == 2 && (cr_vplay || !cr_vname.empty()) && !tn_skip()) return;   // the character chosen speaks first
    if (ts_end == 1) { int r = rand() % R[t]; ts_who = t == 4 ? r ^ 1 : 0; tn_talk(L[t] + r); ts_end = 2; }
    else if (ts_end == 2) {
        bool ok = psp_l32(0x08B4E990u + 0x30) & psp_l32(0x08A793D4u) || tn_skip();
        if (ok) mpm_sfx(c, 1, 6);
        if (ok || tn_idle()) { ts_end = 3; ts_timer = 15; }
    } else if (ts_end == 3 && (ts_timer -= n) < 0) {
        tn_ent.assign(ts_f, ts_f + ts_n);
        printf("torneo: %d participantes decididos\n", ts_n);
        ts_end = 0; tn_nxt = 2; tn_phase = TP_OUT;
    }
}
static void ts_set(int n) {
    char s[48];
    auto cell = [](fod::Movie& m, const char* name, int i, const char* parent = nullptr) { m.uv(name, i % 2 * 64.0f, i / 2 * 32.0f, 64, 32, parent); };
    fod::Movie &a = ts_v[SV_NAMES].m, &w = ts_v[SV_GUIDE].m;
    for (int i = 0; i < 8; i++) {
        snprintf(s, sizeof s, "mc_entry_text_%d", i);
        a.show(s, i < ts_n && i >= ts_cur);
        cell(a, "mc_entry_text_off", i, s); cell(a, "mc_entry_text_on", i, s);
        snprintf(s, sizeof s, "mc_entry_decision_text_%d", i);
        a.show(s, i < ts_cur); cell(a, s, i);
    }
    static const char *EYE[5][2] = {{nullptr, nullptr}, {"mc_guide_ceru_01_eye", nullptr}, {"mc_guide_ceru_01_eye", nullptr}, {nullptr, nullptr}, {"mc_guide_yamucha_eye", "mc_guide_puaru_eye01"}},
                      *MOU[5][2] = {{"mc_guide_tenkaichi_mouth", nullptr}, {"mc_guide_ceru_01_mouth", nullptr}, {"mc_guide_ceru_01_mouth", nullptr}, {"mc_guide_anoyo_mouth", nullptr}, {"mc_guide_yamucha_mouth", "mc_guide_puaru_mouth01"}};
    int t = tn_cur[TL_TOUR];
    int mth = tn_mouth();
    for (int i = 0; i < 2; i++) {
        int& b = ts_blink[i];
        b = b > n ? b - n : 90 + rand() % 150;
        if (EYE[t][i]) { w.show(EYE[t][i], b <= 12); w.tex(EYE[t][i], b > 4 && b <= 8 ? 1 : 0); }
        if (MOU[t][i]) w.tex(MOU[t][i], i == ts_who ? mth : 1);
    }
}
// ---- items of a set (BT3 ItemPanel): Right on the set plate opens them, Left or Back closes. TTT keeps up to ten per set: slots, team ones, strategy
struct IpItem { int id, type, icon, cls, cost; };
struct IpPanel { TnMovie v; bool on = false, closing = false, want = false; int cur = 0, top = 0, set = 1, menu = -1, used = 0, limit = 0; std::vector<IpItem> list; IpItem back{0, 0, 0, 0, 0}; std::vector<std::string> name; std::string bname; };
static IpPanel ip;
static const IpItem* ip_row(int r) { return r == 7 ? (ip.back.id ? &ip.back : nullptr) : r + ip.top < (int)ip.list.size() ? &ip.list[(size_t)(r + ip.top)] : nullptr; }
static void ip_clip(int kind, const char* label) { char n[32]; snprintf(n, sizeof n, kind ? "mc_list_plate_%d" : "mc_select_plate", ip.cur + 1); ip.v.m.clip_go(n, label); }
static void ip_set() {
    fod::Movie& m = ip.v.m;
    char n[32];
    m.uv("mc_yajirusi_left", 0, 0, 32, 32, "mc_select_plate");
    m.uv("mc_select_text_off", 0, ip.set * 32.0f, 256, 32, "mc_select_plate"); m.uv("mc_select_text_on", 0, ip.set * 32.0f, 256, 32, "mc_select_plate");
    m.uv("mc_ability_limit_big_num", ip.used % 10 % 4 * 64.0f, ip.used % 10 / 4 * 64.0f, 64, 64); m.uv("mc_ability_limit_s_num", ip.limit % 10 % 4 * 32.0f, ip.limit % 10 / 4 * 32.0f, 32, 32);
    for (int r = 0; r < 8; r++) {
        snprintf(n, sizeof n, "mc_list_plate_%d", r + 1);
        const IpItem* t = ip_row(r);
        m.tex("mc_list_plate_off", t ? 4 : 5, n); m.tex("mc_list_plate_on", t ? 0 : 1, n);
        m.show("mc_icon_custom", false, n);   // BT3's "?" opens a help TTT does not have
        m.show("mc_icon_item_cost", t && t->cost, n); m.show("mc_icon_item_potara", t != nullptr, n);
        if (!t) continue;
        m.uv("mc_icon_item_cost", (t->cost - 1) * 32.0f, t->type * 42.0f, 32, 42, n);
        m.uv("mc_icon_item_potara", std::min(t->cls, 3) * 64.0f, 0, 64, 64, n);
    }
}
static TnXf ip_xf(const fod::Quad& q) {   // plates over the whole width; icons, digits and texts keep their shape around their place
    const float fx = 480.0f / 512.0f;
    bool wide = q.img == 0 || q.img == 1 || q.img == 6 || q.img == 10 || (q.img >= 12 && q.img <= 14) || q.img == 19 || q.img == 20;
    return {wide ? fx : TN_SX, wide ? 0 : (q.p[0][0] + q.p[1][0]) / 2 * (fx - TN_SX), TN_SY, 0};
}
static void ip_load(const Ctx& c, const SmSide& d) {   // save: 0x80 per cell, 0x20 per set (ids + 1); item table = entry 38 of the common pak, 0x40 each
    const RosterCell& k = sm_cell(d.pos);
    uint32_t cell = psp_l32(ro_get().idtab + (uint32_t)d.pos * 4), save = psp_l32(0x08A7F708u), q = psp_l32(0x08A7F280u), pak = guest_ptr(q) ? psp_l32(q) : 0, tab = guest_ptr(pak) ? pak + (__builtin_bswap32(psp_l32(pak + 0x98)) & ~3u) : 0;
    ip.menu = k.ids[d.form < k.n ? d.form : 0]; ip.set = d.cus; ip.cur = ip.top = ip.used = ip.limit = 0;
    ip.list.clear(); ip.name.clear(); ip.back = {0, 0, 0, 0, 0}; ip.bname.clear();
    if (guest_ptr(save) && cell < 0x40) ip.limit = psp_l8(save + 0x4D0D + cell);
    printf("torneo: objetos de la casilla %u, set %d, limite %d:", cell, d.cus, ip.limit);
    if (guest_ptr(save) && guest_ptr(tab) && cell < 0x30) for (uint32_t i = 0; i < 10; i++) {
        int id = psp_l16(save + 0x1A4 + cell * 0x80 + (uint32_t)(d.cus - 1) * 0x20 + i * 2);
        if (!id || id > 0x200) continue;
        uint32_t e = tab + (uint32_t)(id - 1) * 0x40;
        IpItem t{id, psp_l8(e), psp_l8(e + 1), psp_l8(e + 2), psp_l8(e) ? 0 : std::min<int>(psp_l8(e + 3), 7)};
        printf(" %d(%d %d %d %d)", id, t.type, t.icon, t.cls, t.cost);
        if (t.type > 2) continue;
        std::string nm = sm_u16(mpm_call(c, 0x0883EE74u, 0x16B3u + (uint32_t)id - 1, 0xFFFFFFFFu));
        ip.used += t.cost;
        if (t.type == 2) { ip.back = t; ip.bname = nm; } else { ip.list.push_back(t); ip.name.push_back(nm); }
    }
    printf("\n");
}
static void ip_open(const Ctx& c) {
    ip.want = false; ip.on = true; ip.closing = false;
    ip_load(c, sm.s[0]);
    ip.v.m.go("fl_evo_in"); ip.v.m.advance();
    ip_clip(0, "fl_on_start"); ip_clip(1, "fl_on_start");
    ts_v[SV_GUIDE].m.go("fl_guide_out"); tn_msg.m.go("fl_l_out");
    mpm_sfx(c, 1, 6);
}
static bool ip_input(const Ctx& c) {   // true = the panel has the pad
    uint32_t pad = 0x08B4E990u, pr = psp_l32(pad + 0x30), rep = psp_l32(pad + 0x34);
    const SmSide& d = sm.s[0];
    if (ip.closing) return true;
    if (!ip.on) {
        if (d.st != SM_CUSTOM || !d.cus || sm_random(d.pos)) { ip.want = false; return false; }
        if (ip.v.t.empty() && !tn_open_movie(ip.v, "panel")) return false;
        bool rdy = tn_ready(ip.v);
        if (pr & 2) ip.want = true; else if (pr) ip.want = false;
        if (!ip.want) return false;
        if (rdy) ip_open(c);
        return true;
    }
    if (pr & 1 || pr & psp_l32(0x08A793D0u)) {
        ip_clip(1, "fl_off_start"); ip_clip(0, "fl_off_start");
        ip.v.m.go("fl_evo_cansel"); ip.closing = true;
        ts_v[SV_GUIDE].m.go("fl_guide_in"); tn_msg.m.go("fl_l_in");
        mpm_sfx(c, 1, 0);
    } else if (rep & 12) {
        int most = std::max(0, (int)ip.list.size() - 7);
        ip_clip(1, "fl_off_start");
        if (rep & 8) { if (ip.cur == 7) { ip.cur = 6; ip.top = most; } else if (ip.cur) ip.cur--; else if (ip.top) ip.top--; else ip.cur = 7; }
        else { if (ip.cur == 7) ip.cur = ip.top = 0; else if (ip.cur < 6) ip.cur++; else if (ip.top < most) ip.top++; else ip.cur = 7; }
        ip_clip(1, "fl_on_start");
        mpm_sfx(c, 1, 3);
    }
    return true;
}
static void ip_tick(int n) {
    if (!ip.on) return;
    for (int i = 0; i < n && ip.on; i++) { ip.v.m.advance(); if (ip.closing && ip.v.m.trig & 2) ip.on = ip.closing = false; }
    if (ip.on) ip_set();
}
static void ip_draw(const Ctx& c) {
    if (!ip.on) return;
    tn_q.clear(); ip.v.m.draw(tn_q);
    for (auto& q : tn_q) {
        TnXf f = ip_xf(q);
        float x = q.p[0][0] * 480 / 512, y = q.p[0][1] * TN_SY;
        uint32_t w = (uint32_t)std::min(255, q.c[3] * 255 / 128) << 24 | 0xFFFFFFu;
        if (q.img == 2) {
            int r = -1;
            if (q.top >= 0) sscanf(ip.v.m.clips[(size_t)q.top].name.c_str(), "mc_list_plate_%d", &r);
            const std::string* t = r == 8 ? &ip.bname : r >= 1 && r - 1 + ip.top < (int)ip.name.size() ? &ip.name[(size_t)(r - 1 + ip.top)] : nullptr;
            if (t && !t->empty()) sm_text_at(sm_text(*t, 3, 300, 16, 0), x + 5, y + 1, 300, 16, w);
        } else if (q.img == 21) sm_text_at(sm_text(sm_name(c, ip.menu), 0, 200, 22, 2), 58, y - 2, 164, 18, w);
        else if (q.img == 22) sm_text_at(sm_text(sm_form(ip.menu), 1, 170, 14, 2), 54, y, 170, 14, w & 0xFF000000u | 0x00F0FFu);
        else if (int v = q.img == 17 ? ip.used : q.img == 18 ? ip.limit : 0; v >= 10) {   // two digits: BT3 has room for one
            float s = q.img == 17 ? 64.0f : 32.0f, dx = q.img == 17 ? 24.0f : 6.0f;
            fod::Quad t = q;
            int k = v / 10 % 10;
            t.uv[0] = k % 4 * s; t.uv[1] = k / 4 * s; t.uv[2] = t.uv[0] + s; t.uv[3] = t.uv[1] + s;
            f.ox -= q.img == 17 ? dx : dx + 1; tn_quad(ip.v, t, f);
            f.ox += q.img == 17 ? dx : 2 * dx + 1; tn_quad(ip.v, q, f);
        } else tn_quad(ip.v, q, f);
    }
}
static void ip_reset() { ip = IpPanel(); }
static bool ts_ready() { bool r = true; for (auto& v : ts_v) r = tn_ready(v) && r; return r; }
static void ts_frame(const Ctx& c, int n) {
    sm_now += (float)n;
    if (tn_phase == TP_IN && ts_v[SV_NAMES].m.pad && psp_gpu_fade_now() <= 0) {
        static const int L[5] = {0x22, 0x7A, 0x4D, 0x9F, 0xCA};
        tn_talk(L[tn_cur[TL_TOUR]]); ts_who = 0; tn_phase = TP_MENU;
    } else if (tn_phase == TP_MENU) { if (ts_end) ts_ending(c, n); else ts_input(c); }
    for (auto& v : ts_v) for (int i = 0; i < n; i++) v.m.advance();
    ts_set(n);
    ip_tick(n);
}
static void ts_chip(int menu, const fod::Quad& q, const TnXf& f) {   // a TTT chip (46x30) in a cell of the panel: cut at the sides, never squeezed
    const BhTex* t = sm_small(menu);
    if (!t) return;
    float x = q.p[0][0], w = q.p[1][0] - x, y = q.p[0][1], h = q.p[2][1] - y;
    float x0 = (x + w * 0.10f) * f.sx + f.ox, x1 = (x + w * 0.90f) * f.sx + f.ox, y0 = (y + h * 0.18f) * f.sy, y1 = (y + h * 0.83f) * f.sy;
    float cut = std::max(0.0f, 1.0f - (x1 - x0) / (y1 - y0) * t->oh / (float)t->ow) / 2 * t->ow;
    uint32_t col = 0;
    for (int i = 0; i < 4; i++) col |= (uint32_t)std::min(255, q.c[i] * 255 / 128) << (8 * i);
    bh_quad(t, cut, t->ow - cut, 0, (float)t->oh, x0, x1, y0, y1, col);
}
static void ts_tag_draw(float cx, float cy, uint32_t col) {   // "P5".."P8": the port's own tags end at 4
    const std::vector<std::string>* n = ts_v[SV_NAMES].t.size() > 3 ? &ts_v[SV_NAMES].t[3] : nullptr;
    const BhTex* t = n && !n->empty() ? tn_tex((*n)[0]) : nullptr;
    int i = ts_tag - 1;
    if (t) bh_quad(t, i % 2 * 64.0f, i % 2 * 64.0f + 64, i / 2 * 32.0f, i / 2 * 32.0f + 32, cx - 28, cx + 28, cy - 14, cy + 14, col);
}
static void ts_draw(const Ctx& c) {
    TnXf l{TN_SX, 0, TN_SY, 0}, r{TN_SX, 360 - 385 * TN_SX, TN_SY, 0};
    bh_begin();
    sm_side_render(0, (uint32_t)std::max(1, tn_step));
    sm_side_draw(c, 0);
    tn_q.clear(); ts_v[SV_NAMES].m.draw(tn_q);
    for (auto& q : tn_q) {
        if (q.img >= 10 && q.img <= 17) { if (q.img - 10 < ts_cur) ts_chip(ts_f[q.img - 10].menu, q, r); }
        else if (q.img < 4 || q.img == 18) tn_quad(ts_v[SV_NAMES], q, r);
    }
    bh_end();
    tn_msg_draw(c);
    bh_begin();
    tn_q.clear(); ts_v[SV_GUIDE].m.draw(tn_q);
    for (auto& q : tn_q) tn_quad(ts_v[SV_GUIDE], q, l);
    ip_draw(c);
    bh_end();
}

// ---- bracket (BT3 mode 35): 16 entrants and the boss, versus panel, results. The state outlives the screen (a battle goes between two visits)
enum { BV_TREE, BV_MOVE_A, BV_MOVE_B, BV_GUIDE, BV_VS, BV_TITLE, BV_N };
enum { BE_PLAYER = 1, BE_LOST = 2, BE_HIDDEN = 4, BE_BOSS = 8 };
enum { TM_LEFT = 1, TM_RIGHT = 2, TM_FINAL = 4, TM_END = 8, TM_DONE = 16 };
enum { BF_INPUT = 1, BF_NOTEXT = 2, BF_MOVE_A = 4, BF_MOVE_B = 8, BF_BUSY = 16, BF_BACK = 32, BF_SECOND = 64, BF_OUT = 128, BF_FRONT = 256, BF_LEAVE = 512 };
struct TbEnt { TnFighter f; int player = -1, flags = 0, pos = 0; float life = 100; };
struct TbMatch { int e[2], flags, next, pos, view, round; };
struct TbState { bool run = false, greeted = false; int round = 0, match = 0, win = 0; TbEnt e[17]; TbMatch m[16]; };
static TbState tb;
static TnMovie tb_v[BV_N];
static int tb_fl = 0, tb_seqn = 0, tb_time = 0, tb_pose = 0, tb_who = 0, tb_res = 0, tb_blink[2] = {90, 90};
static bool tb_begun = false, tb_msg = false;
static int tb_join = 0;   // devices taken before a battle of two players
static float tb_scr = 0, tb_spd = 0, tb_al[2];
static const int TB_X[33] = {0x33, 0x6D, 0xA7, 0xE1, 0x11B, 0x155, 0x18F, 0x1C9, 0x203, 0x23D, 0x277, 0x2B1, 0x2EB, 0x325, 0x35F, 0x399, 0x50, 0xC4, 0x137, 0x1AB, 0x21F, 0x293, 0x306, 0x37A, 0x8A, 0x171, 0x259, 0x340, 0xFD, 0x2CC, 0x54, 0x1E5, 0x11E};
static int tb_y(int p) { return p < 16 ? 0x10D : p < 24 ? 0xDC : p < 28 ? 0xC9 : p < 30 ? 0xA7 : p < 32 ? 0x89 : 0x67; }
static TbMatch& tb_m() { return tb.m[tb.match]; }
static TbEnt& tb_e(int side) { return tb.e[tb_m().e[side]]; }
static bool tb_human(const TbMatch& m) { return (tb.e[m.e[0]].flags | tb.e[m.e[1]].flags) & BE_PLAYER; }
static bool tb_alive() { for (auto& e : tb.e) if (e.flags & BE_PLAYER && !(e.flags & BE_LOST)) return true; return false; }
static int tb_menu_of(int sys) { for (int i = 0; i < sm_cells(); i++) if (!sm_random(i)) for (int k = 0; k < sm_cell(i).n; k++) if (s3d_sys_of_menu(sm_cell(i).ids[k]) == sys) return sm_cell(i).ids[k]; return -1; }
static int tb_cost(int sys) {   // BT3's cost; a new character counts as the one he comes from, else as a strong one
    for (int t = 0; t < 4 && sys >= 161; t++) { int p = -1; for (auto& ch : roster::defs().chars) if (ch.sysid == sys) p = ch.parent; if (p < 0 || p == sys) break; sys = p; }
    return sys >= 0 && sys < (int)tn_d.cost.size() ? tn_d.cost[(size_t)sys] : 7;
}
static void tb_pass(TbMatch& m, int side);
static void tb_new() {
    static const int BOSS[5][2] = {{0x42, 0x38}, {0x37, 0x37}, {0x6B, 0x6C}, {0x3D, 6}, {0x1A, 0x1A}};
    int tour = tn_cur[TL_TOUR], lv = tn_cur[TL_LEVEL], n = sm_cells(), miss = 0, tries = 0, w = rand() % 2;
    tb = TbState(); tb.run = true;
    int boss = tb_menu_of(BOSS[tour][w]);
    if (boss < 0) boss = tb_menu_of(BOSS[tour][w ^ 1]);
    auto draw = [&]() { int p, t = 0; do p = rand() % n; while ((!sm_open(p) || sm_random(p)) && ++t < 4000); return (int)sm_cell(p).ids[rand() % sm_cell(p).n]; };
    if (boss < 0) { for (int t = 0; t < 400; t++) { boss = draw(); if (tb_cost(s3d_sys_of_menu(boss)) >= 7) break; } printf("torneo: el rival final de BT3 (id %d) no esta en la plantilla, entra el menu %d\n", BOSS[tour][w], boss); }
    for (int i = 0; i < 16; i++) {
        TbEnt& e = tb.e[i];
        if (i < (int)tn_ent.size()) { e.f = tn_ent[(size_t)i]; e.player = i; e.flags = BE_PLAYER; continue; }
        for (;; miss++, tries++) {
            int m = draw(), k = tb_cost(s3d_sys_of_menu(m));
            if (miss < 15 && (lv == 0 ? k >= 4 : lv == 1 ? k >= 8 : k < 7)) continue;
            bool dup = m == boss;
            for (int j = 0; j < i; j++) dup = dup || tb.e[j].f.menu == m;
            if (dup && tries < 3000) { miss = std::max(0, miss - 1); continue; }
            e.f = {m, s3d_sys_of_menu(m), 0, 0, 0, false}; miss = 0;
            break;
        }
    }
    for (int i = 0; i < 16; i++) std::swap(tb.e[rand() % 16], tb.e[i]);
    for (int i = 0; i < 16; i += 2) if (!(tb.e[i].flags & BE_PLAYER) && tb.e[i + 1].flags & BE_PLAYER) std::swap(tb.e[i], tb.e[i + 1]);
    for (int i = 0; i < 16; i++) tb.e[i].pos = i;
    tb.e[16].f = {boss, s3d_sys_of_menu(boss), 0, 0, 0, false}; tb.e[16].flags = BE_BOSS; tb.e[16].pos = 30;
    static const int VIEW[16] = {0, 0, 0x50, 0xC4, 0x138, 0x1AC, 0x200, 0x200, 0, 0x8A, 0x172, 0x200, 0x16, 0x1E4, 0x100, 0x32};
    for (int i = 0; i < 16; i++) {
        TbMatch& m = tb.m[i];
        m = {{0, 0}, i == 15 ? TM_FINAL : i == 14 || i & 1 ? TM_RIGHT : TM_LEFT, i < 8 ? 8 + i / 2 : i < 12 ? 12 + (i - 8) / 2 : i < 14 ? 14 : 15, i < 14 ? 16 + i : i == 14 ? 31 : 32, VIEW[i], i < 8 ? 0 : i < 12 ? 1 : i < 14 ? 2 : i - 11};
        if (i < 8) { m.e[0] = 2 * i; m.e[1] = 2 * i + 1; }
        if (i == 7 || i == 11 || i >= 13) m.flags |= TM_END;
    }
    tb.m[15].e[0] = 16;
    if (const char* e = getenv("TTT_TOUR_FINAL"); e && *e == '1') {   // test: the player already in the last match
        for (int i = 0; i < 15; i++) {
            TbMatch& m = tb.m[i];
            int w = tb.e[m.e[0]].flags & BE_PLAYER ? 0 : tb.e[m.e[1]].flags & BE_PLAYER ? 1 : rand() % 2;
            tb.e[m.e[w ^ 1]].flags |= BE_LOST; tb.e[m.e[w]].pos = m.pos; m.flags |= TM_DONE;
            tb_pass(m, w);
        }
        tb.match = 15; tb.round = 4;
    }
    while (!tb_human(tb_m())) tb.match++;
    printf("torneo: llave nueva, torneo %d, nivel %d, rival final id %d:", tour, lv, tb.e[16].f.sys);
    for (int i = 0; i < 16; i++) printf(" %d%s(%d)", tb.e[i].f.sys, tb.e[i].flags & BE_PLAYER ? "*" : "", tb_cost(tb.e[i].f.sys));
    printf("\n");
}
static void tb_pass(TbMatch& m, int side) { if (!(m.flags & TM_FINAL)) tb.m[m.next].e[m.flags & TM_RIGHT ? 1 : 0] = m.e[side]; }
static void tb_cpu_matches() {   // the matches without a human of the round being played
    for (int i = 0; i < 16; i++) {
        TbMatch& m = tb.m[i];
        if (m.round > tb.round) return;
        if (tb_human(m) || m.flags & TM_DONE) continue;
        int w = rand() % 2;
        tb.e[m.e[w ^ 1]].flags |= BE_LOST; tb.e[m.e[w]].pos = m.pos; m.flags |= TM_DONE;
        tb_pass(m, w);
    }
}
static void tb_next() {
    do {
        if (tb_m().flags & TM_END) { tb.greeted = false; if (++tb.round < 5) tb_seqn = 0x65; }
        tb.match++;
    } while (tb.match < 15 && !tb_human(tb_m()));
}
// result of the battle of the current match: side (0 left, 1 right) that won
static void tb_result(int side, float life) {
    tb.win = side; tb_e(side).life = life; tb_m().flags |= TM_DONE;
    printf("torneo: combate %d (ronda %d): gana el id %d al id %d\n", tb.match, tb.round + 1, tb_e(side).f.sys, tb_e(side ^ 1).f.sys);
}
// ---- reward window (BT3's "get" movie): the money, in TTT's D points, and the dragon ball (item 98)
static TnMovie gw;
enum { GW_CHARA = 0, GW_MAP = 1, GW_SLOT = 3, GW_TEAM = 4, GW_PLAN = 5, GW_MONEY = 6, GW_BALL = 9 };   // BT3's kinds
struct GwItem { int kind, v; std::string name, form; };   // v: D points, or ball 0..6
static std::vector<GwItem> gw_list;
static size_t gw_i = 0;
static int db_prize(int tour, int level, int second);   // dragonballs.inc: -1 none
static bool gw_real() { const char* e = getenv("TTT_TOUR_FINAL"); return tn_cur[TL_TOP] == 0 || (e && *e == '1'); }   // test: the free one pays too
static bool gw_due() { return gw_real() && tb_m().flags & TM_FINAL; }
static bool gw_points(int sum) {
    static auto rev = [](uint32_t v) { uint32_t r = 0; for (int i = 0; i < 32; i++) r |= (v >> i & 1) << (31 - i); return r; };   // the save keeps them bit reversed
    uint32_t p = psp_l32(0x08A7F708u);
    if (sum <= 0 || !guest_ptr(p)) return false;
    uint32_t a = std::min(rev(psp_l32(p + 0x80)), 9999999u), b = std::min(a + (uint32_t)sum, 9999999u);
    psp_s32(p + 0x80, rev(b)); tn_paid = true;
    printf("premio: %d puntos D, %u -> %u\n", sum, a, b);
    gw_list.push_back({GW_MONEY, sum, "", ""});
    return true;
}
static void gw_give(int second) {
    gw_list.clear(); gw_i = 0;
    gw_points(tn_d.prize[tn_cur[TL_TOUR]][3 * second + std::min(2, std::max(0, tn_cur[TL_LEVEL]))]);
    int b = db_prize(tn_cur[TL_TOUR], tn_cur[TL_LEVEL], second);
    if (b >= 0) gw_list.push_back({GW_BALL, b, "", ""});
}
static bool gw_more() { return gw_i + 1 < gw_list.size(); }
static bool gw_open() {   // the first prize opens the window, the next ones change it
    if (gw_list.empty() || gw.t.empty()) return false;
    if (gw.on) gw_i++;
    gw.m.go(gw.on ? "fl_next_get" : "fl_get_in"); 
    int k = gw_list[gw_i].kind;
    tn_play(k == GW_BALL ? "2_08" : k == GW_CHARA || k == GW_MAP ? "2_07" : "2_06");
    gw.on = true;
    return true;
}
static void gw_set() {
    fod::Movie& m = gw.m;
    const GwItem& g = gw_list[gw_i];
    static const int ICON[10][2] = {{64, 0}, {128, 0}, {0, 0}, {192, 0}, {0, 64}, {64, 64}, {128, 64}, {0, 0}, {0, 0}, {192, 64}};
    bool two = !g.form.empty(), money = g.kind == GW_MONEY;
    m.uv("mc_icon_get_1_loop", (float)ICON[g.kind][0], (float)ICON[g.kind][1], 64, 64);
    for (const char* n : {"mc_icon_get_2_loop", "mc_battle_text_base"}) m.show(n, false);
    m.show("mc_text_base_1", two); m.show("mc_dammy_text_1", two); m.mark("mc_dammy_text_1");
    m.show("mc_text_base_2", true); m.show("mc_dammy_text_2", !money); m.mark("mc_dammy_text_2");
    int v = g.v; char n[24];
    for (int i = 0; i < 7; i++, v /= 10) { snprintf(n, sizeof n, "mc_pay_num_%d", i); m.show(n, money && (v > 0 || !i)); m.uv(n, v % 10 % 4 * 32.0f, v % 10 / 4 * 32.0f, 32, 32); }
}
static bool gw_end() { return !(gw.m.root.st & fod::ST_PLAY); }
static void gw_draw() {
    if (!gw.on) return;
    TnXf m{TN_SX, TN_RX / 2, TN_SY, 0};
    tn_q.clear(); gw.m.draw(tn_q);
    const GwItem& g = gw_list[gw_i];
    static const char* const T[5][2] = {{"Dragon Ball obtained!", "\xC2\xA1" "Esfera conseguida!"}, {"D-Points obtained!", "\xC2\xA1Puntos D conseguidos!"}, {"New character!", "\xC2\xA1Nuevo personaje!"},
        {"New stage!", "\xC2\xA1Nuevo escenario!"}, {"Item obtained!", "\xC2\xA1Objeto conseguido!"}};
    for (auto& q : tn_q) {
        if (q.img == -2) {   // the prize's line
            std::string s = !g.form.empty() && gw.m.clips[(size_t)q.clip].name == "mc_dammy_text_2" ? g.form : g.name;
            if (g.kind == GW_BALL) s = sm_lang() ? "Esfera de " + std::to_string(g.v + 1) + (g.v ? " estrellas" : " estrella") : std::to_string(g.v + 1) + "-Star Dragon Ball";
            sm_text_at(sm_text(s, 0, 260, 20, 1), 110, (q.p[0][1] + 7) * m.sy - 10, 260, 20, (uint32_t)std::min(255, q.c[3] * 255 / 128) << 24 | 0xFFFFFFu);
            continue;
        }
        if (q.img != 7) { tn_quad(gw, q, m); continue; }
        uint32_t w = (uint32_t)std::min(255, q.c[3] * 255 / 128) << 24 | 0x50E0FFu;
        sm_text_at(sm_text(T[g.kind == GW_BALL ? 0 : g.kind == GW_MONEY ? 1 : g.kind == GW_CHARA ? 2 : g.kind == GW_MAP ? 3 : 4][sm_lang()], 0, 210, 22, 0), q.p[0][0] * m.sx + m.ox + 2, q.p[0][1] * m.sy + 6, 210, 22, w);
    }
}
static void tb_talker(int l) {
    static const int P1[] = {0x55, 0x5D, 0x5E, 0x99, 0x9A, 0x9C, 0xD0, 0xD4, 0xF5};
    tb_who = tn_cur[TL_TOUR] == 4 && l != 0xD1 && l != 0xD7 ? 1 : 0;
    if (l == 0xD1 || l == 0xD7) return;
    tb_pose = 0;
    for (int p : P1) if (l == p) tb_pose = 1;
}
static void tb_talk(int l) { tn_talk(l); tb_talker(l); }
static void tb_window(bool on) { if (on != tb_msg) { tb_msg = on; tn_msg.on = true; tn_msg.m.go(on ? "fl_l_in" : "fl_l_out"); tb_v[BV_GUIDE].on = true; tb_v[BV_GUIDE].m.go(on ? "fl_guide_in" : "fl_guide_out"); } }
static std::vector<std::string> tb_need() {   // the title's pictures by stretch: opening, results
    std::vector<std::string> r;
    if (tb_res && gw_due()) for (size_t i = 0; i < gw.t.size(); i++) if (i != 7) for (auto& n : gw.t[i]) if (!n.empty()) r.push_back(n);
    bool intro = !tb_res, last = tb_res && (tb_fl & BF_OUT || tb_m().flags & TM_FINAL);
    for (int k = 0; k < BV_N; k++) for (size_t i = 0; i < tb_v[k].t.size(); i++) {
        auto& n = tb_v[k].t[i];
        if (n.empty()) continue;
        if (k == BV_TITLE && ((i >= 1 && i <= 8) || (i >= 23 && i <= 35) ? !intro : i >= 15 && i <= 22 ? !last : false)) continue;
        if (k == BV_TITLE || k == BV_VS) r.push_back(n[0]); else r.insert(r.end(), n.begin(), n.end());
    }
    return r;
}
static bool tb_ready() {
    bool r = true;
    for (auto& n : tb_need()) if (!tn_tex(n)) r = false;
    if (tb_res) for (int i = 0; i < 2; i++) sm_big(tb_e(i).f.menu, tb_e(i).f.col);
    return r;
}
static bool tb_open(bool back) {
    static const char* N[BV_N] = {"tree", "move_a", "move_b", "guide", "versus", "title"};
    for (int k = 0; k < BV_N; k++) if (!tn_open_movie(tb_v[k], std::string(N[k]) + "_" + std::to_string(tn_cur[TL_TOUR]))) return false;
    tb_fl = tb_seqn = tb_time = tb_pose = tb_who = 0; tb_scr = tb_spd = 0; tb_begun = tb_msg = false; tb_al[0] = tb_al[1] = 0; tb_res = back;
    if (!back) { if (tn_ent.empty()) return false; tb_new(); }
    else {
        TbEnt& l = tb_e(tb.win ^ 1);
        l.flags |= BE_LOST; if (!tb_alive()) tb_fl |= BF_OUT; l.flags &= ~BE_LOST;
        tb_e(0).flags &= ~BE_HIDDEN; tb_e(1).flags &= ~BE_HIDDEN;
        tb_cpu_matches();
    }
    tb_v[BV_TITLE].on = !back; tb_v[BV_VS].on = back;
    gw = TnMovie();
    if (back && gw_due() && tn_d.movies.count("get")) tn_open_movie(gw, "get");
    if (back) { tb_v[BV_VS].m.go("fl_in"); tb_v[BV_TITLE].on = true; tb_v[BV_TITLE].m.go("fl_title_in"); }
    return true;
}
static void tb_meet(int k, const char* fmt, bool side) {   // the two chips of the match over the tree: 1 they meet, 2 the winner goes up
    char n[40];
    if (side) snprintf(n, sizeof n, "fr_win_action_%d%c", tb_m().round + 1, tb.win ? 'R' : 'L'); else snprintf(n, sizeof n, fmt, tb_m().round + 1);
    tb_scr = -(float)tb_m().view;
    tb_e(0).flags |= BE_HIDDEN; tb_e(1).flags |= BE_HIDDEN;
    tb_v[k].on = true; tb_v[k].m.go(n);
}
static void tb_slide() { tb_fl |= BF_BACK; tb_spd = (float)((0x200 - (int)tb_scr) / 30); }
static void tb_leave(int frames, int next) { tb_fl |= BF_LEAVE; tb_time = frames; tn_nxt = next; }
static void tb_seq(const Ctx& c, bool ok, bool st) {
    static const int TITLE[5] = {0x24, 0x7D, 0x50, 0xA1, 0xCD}, FIRST[5] = {0x25, 0x91, 0x52, 0xA2, 0xCE}, ROUND[5] = {0x23, 0x8F, 0x50, 0xA0, 0xCC}, VS[5] = {0x32, 0x7E, 0x5F, 0xAF, 0xDB},
                     FINAL[5] = {0x3D, 0x89, 0x6A, 0xBA, 0xE6}, CHEER[5] = {0x3E, 0x8A, 0x6B, 0xBB, 0xE7}, CHAMP[5] = {0x4C, 0x9E, 0x79, 0xC9, 0xF5};
    int t = tn_cur[TL_TOUR];
    bool idle = tn_idle(), go = ok || st;
    auto snd = [&]() { mpm_sfx(c, 1, 6); };
    fod::Movie& title = tb_v[BV_TITLE].m;
    switch (tb_seqn) {
        // before a battle, over the versus panel
        case 1: tb_fl |= BF_NOTEXT; if (tb.greeted) { tb_seqn = 9; break; } tb_talk(VS[t] + 2 * tb.round); tb_seqn = 2; break;
        case 3: case 5: tb_talk(tn_say + 1); tb_seqn++; break;
        case 7: tb_talk(FINAL[t]); tb_seqn++; break;
        case 9: tb_talk(CHEER[t] + rand() % (t == 1 ? 7 : 14)); tb_seqn++; break;
        case 2: case 4: case 6: case 8: case 10:
            if (go && tb_v[BV_VS].m.pad) { snd(); tb_seqn = 11; }
            else if (idle) tb_seqn = tb_seqn == 4 && tb.round != 4 ? 9 : tb_seqn + 1;
            break;
        case 11:
            tn_hush(); tb.greeted = true; tb_join = 0;
            if (tb_e(0).flags & tb_e(1).flags & BE_PLAYER) { psp_local_join(1); psp_local_manual(1); tb_seqn = 12; break; }
            tb_fl &= ~BF_NOTEXT; tb_seqn = 0; tb_leave(12, 3); break;
        case 12: {   // two players: each one takes a device, the left one is player 1
            int d = psp_local_free_pressed();
            if (d >= 0) { psp_local_assign(d, tb_join++); snd(); printf("torneo: J%d usa el dispositivo %d\n", tb_join, d); }
            else if (tb_join == 1 && psp_l32(0x08B4E990u + 0x30) & psp_l32(0x08A793D0u)) { mpm_sfx(c, 2, 0); psp_local_join(0); tb_join = -1; }
            if (tb_join == 2 || tb_join < 0) { tb_fl &= ~BF_NOTEXT; tb_seqn = 0; tb_leave(12, 3); }
            break;
        }
        // a new tournament: title, then the round's line over the tree
        case 0x33: if (title.pad) tb_seqn = 0x35; if (go) { snd(); tb_seqn = 0x39; } break;
        case 0x35: tb_window(true); tb_talk(TITLE[t]); tb_seqn = t == 2 ? 0x36 : 0x38; break;
        case 0x36: if (idle) { tb_talk(tn_say + 1); tb_seqn = 0x38; } if (go) { snd(); tb_seqn = 0x39; } break;
        case 0x38: if (idle) tb_seqn = 0x39; if (go) { snd(); tb_seqn = 0x39; } break;
        case 0x39: tb_window(true); title.go("fl_direct_out"); tb_v[BV_TREE].on = true; tb_seqn = 0x65; break;
        case 0x65: tb_talk(tb.round ? ROUND[t] + 3 * tb.round : FIRST[t]); tb_seqn = 0x66; break;
        case 0x66: if (idle || ok) { if (ok) snd(); if (tb.round) { tb_talk(tn_say + 1 + (rand() & 1)); tb_seqn = 0x68; } else tb_seqn = 0x69; } break;
        case 0x68: if (idle || ok) { if (ok) snd(); tb_seqn = 0x69; } break;
        case 0x69: tn_hush(); tb_seqn = 0; break;
        // back from a battle: the panel shows the outcome until confirm
        case 0x97: if (go && tb_v[BV_VS].m.pad) { snd(); tb_seqn = 0; tb_v[BV_VS].m.go("fl_out"); tb_v[BV_TREE].on = true; tb_window(true); } break;
        // defeat / champion / second place of the open tournament
        case 0xC9: case 0xFB: case 0x15F: title.go(tb_seqn == 0xFB ? "fl_yusyo_in" : "fl_haiboku_in"); tb_window(false); tb_slide(); tb_seqn++; break;
        case 0xCA: case 0xFC: case 0x100: case 0x160: case 0x163: if (title.end) tb_seqn++; break;
        case 0xCB: if (go) { snd(); tb_seqn = 0; tb_leave(15, 0); } break;
        case 0xFD: tb_fl |= BF_FRONT; tb_window(true); tb_talk(CHAMP[t]); tb_seqn = 0xFE; break;
        case 0xFE: if (go) { snd(); tb_seqn = 0; if (gw_due()) tb_seqn = 0xFF; else tb_leave(15, 0); } break;
        case 0xFF: tn_hush(); tb_window(false); title.go("fl_yusyo_out"); gw_give(0); tb_seqn = 0x100; break;
        case 0x101: case 0x164: if (gw_open()) tb_seqn++; else { tb_seqn = 0; tb_leave(15, 0); } break;
        case 0x102: case 0x165: if (gw_end()) tb_seqn++; break;
        case 0x103: case 0x166: if (go) { snd(); if (gw_more()) tb_seqn -= 2; else { gw.m.go("fl_get_out"); tb_seqn++; } } break;
        case 0x104: case 0x167: if (gw_end()) { gw.on = false; tb_seqn = 0; tb_leave(15, 0); } break;
        case 0x161: if (go) { snd(); tb_seqn = 0x162; } break;
        case 0x162: tb_fl |= BF_SECOND; title.go("fl_jyunyusyo_in"); gw_give(1); tb_seqn = 0x163; break;
    }
}
static void tb_move(const Ctx& c) {
    if (tb_fl & BF_BACK) { tb_scr += tb_spd; if (tb_scr >= 512) { tb_scr = 512; tb_fl &= ~BF_BACK; } }
    if (tb_fl & BF_BUSY) return;
    if (!(tb_fl & (BF_INPUT | BF_MOVE_A | BF_MOVE_B)) && tb_v[BV_TREE].on && tb_v[BV_TREE].m.end) {
        if (tb_res) { tb_fl |= BF_MOVE_B; tb_meet(BV_MOVE_B, "", true); } else tb_fl |= BF_INPUT;
    }
    if (tb_fl & BF_MOVE_A) {
        if (tb_v[BV_MOVE_A].m.se & 1) mpm_sfx(c, 2, 7);
        if (tb_v[BV_MOVE_A].m.end) {
            tb_fl &= ~BF_MOVE_A; tb_seqn = 1;
            TnMovie& v = tb_v[BV_VS]; v.on = true; tn_open_movie(v, "versus_" + std::to_string(tn_cur[TL_TOUR])); v.on = true;
            tb_window(false); tb_slide();
        }
    }
    if (tb_fl & BF_MOVE_B && tb_v[BV_MOVE_B].m.end) {
        tb_fl &= ~BF_MOVE_B; tb_res = 0;
        TbMatch& m = tb_m();
        tb_e(tb.win ^ 1).flags |= BE_LOST;
        tb_e(0).flags &= ~BE_HIDDEN; tb_e(1).flags &= ~BE_HIDDEN;
        tb_v[BV_MOVE_B].on = false;
        tb_e(tb.win).pos = m.pos;
        bool real = gw_real();
        if (tb_fl & BF_OUT) { tb_fl |= BF_BUSY; tb_seqn = real && m.flags & TM_FINAL ? 0x15F : 0xC9; }
        else if (m.flags & TM_FINAL) { tb_fl |= BF_BUSY; tb_seqn = 0xFB; }
        else { tb_fl |= BF_INPUT; tb_pass(m, tb.win); tb_next(); }
    }
}
static void tb_set(int n) {
    char s[48];
    fod::Movie &a = tb_v[BV_TITLE].m, &g = tb_v[BV_GUIDE].m, &t = tb_v[BV_TREE].m, &v = tb_v[BV_VS].m;
    a.uv("mc_menu_title_text02", 0, std::min(tb.round, 4) * 32.0f, 256, 32, "mc_menu_title_plate");
    a.uv("mc_victory_lose_result_text01", 0, 128, 512, 128);
    a.uv("mc_menu_victory_text", 0, tb_fl & BF_SECOND ? 64.0f : 0.0f, 256, 64, "mc_victory_plate");
    int tour = tn_cur[TL_TOUR];
    int mth = tn_mouth();
    for (int i = 0; i < 2; i++) {
        char eye[40] = "", mou[40] = "";
        if (tour == 0 || tour == 3) { if (!i) snprintf(mou, sizeof mou, tour ? "mc_guide_anoyo_mouth" : "mc_guide_tenkaichi_mouth"); }
        else if (tour < 3) { if (i == tb_pose) { const char* k = tour == 1 ? "satan_s" : "ceru"; snprintf(eye, sizeof eye, "mc_guide_%s_%02d_eye", k, i + 1); snprintf(mou, sizeof mou, "mc_guide_%s_%02d_mouth", k, i + 1); } }
        else { snprintf(eye, sizeof eye, "%s", !i ? "mc_guide_yamucha_eye" : tb_pose ? "guide_puaru_eye02" : "mc_guide_puaru_eye01"); snprintf(mou, sizeof mou, "%s", !i ? "mc_guide_yamucha_mouth" : tb_pose ? "mc_guide_puaru_mouth02" : "mc_guide_puaru_mouth01"); }
        int& b = tb_blink[i];
        b = b > n ? b - n : 90 + rand() % 150;
        if (*eye) { g.show(eye, b <= 12); g.tex(eye, b > 4 && b <= 8 ? 1 : 0); }
        if (*mou) g.tex(mou, tour != 4 || i == tb_who ? mth : 1);
    }
    t.ox = (float)(int)tb_scr;
    t.move("mc_scroll_yazirusi", -(float)(int)tb_scr, 0);
    t.uv("mc_yajirusi_r", 0, 0, 64, 64, "mc_scroll_yazirusi"); t.show("mc_yajirusi_r", tb_fl & BF_INPUT && tb_scr > -512, "mc_scroll_yazirusi");
    t.uv("mc_yajirusi_l", 64, 0, 64, 64, "mc_scroll_yazirusi"); t.show("mc_yajirusi_l", tb_fl & BF_INPUT && tb_scr < 0, "mc_scroll_yazirusi");
    auto frame = [](fod::Movie& m, const char* name, const TbEnt& e) { if (e.player >= 0) { m.tex(name, 1); m.uv(name, e.player % 4 * 64.0f, e.player / 4 * 64.0f, 64, 64); } };
    for (int i = 0; i < 17; i++) {
        const TbEnt& e = tb.e[i];
        snprintf(s, sizeof s, "mc_tournament_frame_%d", i); frame(t, s, e);
        snprintf(s, sizeof s, "mc_tournament_chara%d", i);
        t.move(s, (float)TB_X[e.pos], (float)tb_y(e.pos)); t.show(s, !(e.flags & BE_HIDDEN)); t.color(s, e.flags & BE_LOST ? 0.6f : 1.0f);
    }
    for (int k : {BV_MOVE_A, BV_MOVE_B}) if (tb_v[k].on) {
        fod::Movie& m = tb_v[k].m;
        frame(m, "mc_tournament_frame_0", tb_e(0)); frame(m, "mc_tournament_frame_1", tb_e(1));
        m.ox = (float)(TB_X[tb_e(0).pos] + (int)tb_scr); m.oy = (float)tb_y(tb_e(0).pos);
    }
    if (tb_v[BV_VS].on) for (int i = 0; i < 2; i++) {
        int p = tb_e(i).player < 0 ? 8 : tb_e(i).player, w = tb.win == i;
        v.uv(i ? "mc_vs_number_r" : "mc_vs_number_l", p % 5 * 96.0f, p / 5 * 64.0f, 96, 64);
        v.uv(i ? "mc_victory_or_defeat_r" : "mc_victory_or_defeat_l", 0, (tb.round == 4 ? 2 + w : w) * 64.0f, 256, 64);
    }
}
static void tb_frame(const Ctx& c, int n) {
    uint32_t pad = 0x08B4E990u, pr = psp_l32(pad + 0x30), held = psp_l32(pad + 0x2C);
    bool ok = pr & psp_l32(0x08A793D4u), st = pr & 0x1000;
    if (tn_phase == TP_IN && psp_gpu_fade_now() <= 0) { tn_phase = TP_MENU; tb_begun = true; tb_seqn = tb_res ? 0x97 : 0x33; }
    if (tn_phase == TP_MENU && st && tb_v[BV_TREE].on && !(tb_fl & (BF_INPUT | BF_MOVE_A | BF_MOVE_B | BF_BUSY)) && !tb_v[BV_TREE].m.end) {   // Start: the tree at once
        for (int i = 0; i < 600 && !tb_v[BV_TREE].m.end; i++) tb_v[BV_TREE].m.advance();
        if (tb_seqn >= 0x65 && tb_seqn <= 0x69) tb_seqn = 0x69;
        mpm_sfx(c, 1, 6); tb_move(c); st = false;
    }
    for (int k = 0; k < n; k++) {
        bool a = !k && ok, b = !k && st;
        if (tn_phase == TP_MENU) {
            if (tb_fl & BF_LEAVE) { if (tb_time >= 0 && --tb_time < 0) tn_phase = TP_OUT; }
            else {
                bool in = tb_fl & BF_INPUT && !tb_seqn;
                tb_seq(c, a, b);
                if (tb_fl & BF_INPUT) {
                    if (held & 1) tb_scr = std::min(0.0f, tb_scr + 3); else if (held & 2) tb_scr = std::max(-512.0f, tb_scr - 3);
                    else if (in && (a || b)) { tb_fl = (tb_fl & ~BF_INPUT) | BF_MOVE_A; tb_meet(BV_MOVE_A, "fr_vs_action_%d", false); mpm_sfx(c, 1, 6); }
                }
            }
        }
        for (auto& v : tb_v) if (v.on) v.m.advance();
        if (gw.on) gw.m.advance();
        if (tn_phase == TP_MENU) tb_move(c);
    }
    tb_set(n);
    if (gw.on) gw_set();
}
// the tree is 1024 wide: the window shows 678 of it instead of BT3's 512, so its scroll covers less; past 0 it leaves whole
static TnXf tb_xf(float s) { float m = s <= 0 ? s * 346 / 512 : s * 1.4f; return {TN_SX, (m - s) * TN_SX, TN_SY, 0}; }
static void tb_tree_draw(int k) {
    fod::Movie& m = tb_v[k].m;
    float s = (float)(int)tb_scr;
    if (k == BV_TREE) { int p = m.find("mc_tournament"); if (p >= 0) s += m.clips[(size_t)p].m.x; }
    TnXf f = tb_xf(s), l{TN_SX, 0, TN_SY, 0}, r{TN_SX, TN_RX, TN_SY, 0};
    tn_q.clear(); m.draw(tn_q);
    for (auto& q : tn_q) {
        if (k == BV_TREE) {
            int e = q.img == 6 ? 0 : q.img >= 9 && q.img <= 24 ? q.img - 8 : -1;
            if (e >= 0) { ts_chip(tb.e[e].f.menu, q, f); continue; }
            if (q.img == 25) { tn_quad(tb_v[k], q, q.clip >= 0 && m.clips[(size_t)q.clip].name == "mc_yajirusi_l" ? l : r); continue; }
        } else if (q.img == 1 || q.img == 4) { ts_chip(tb_e(q.img == 4).f.menu, q, f); continue; }
        tn_quad(tb_v[k], q, f);
    }
}
static void tb_vs_draw(const Ctx& c) {
    TnMovie& v = tb_v[BV_VS];
    if (!v.on) return;
    TnXf l{TN_SX, 0, TN_SY, 0}, r{TN_SX, TN_RX, TN_SY, 0}, m{TN_SX, TN_RX / 2, TN_SY, 0}, full{480.0f / 512.0f, 0, TN_SY, 0};
    tn_q.clear(); v.m.draw(tn_q);
    for (auto& q : tn_q) {
        uint32_t a = (uint32_t)std::min(255, q.c[3] * 255 / 128), w = a << 24 | 0xFFFFFFu;
        if (q.img == 2 || q.img == 3) { tn_quad(v, q, full); continue; }
        if (q.img == 1 || q.img == 4) { tn_quad(v, q, m); continue; }
        bool rt = q.img == 5 || q.img == 9 || q.img == 10 || q.img == 14 || q.img == 15 || ((q.img == 0 || q.img == 11) && q.clip >= 0 && v.m.clips[(size_t)q.clip].name.back() == 'r');
        const TbEnt& e = tb_e(rt);
        float base = q.img == 5 || q.img == 9 || q.img == 10 ? 256 : q.img == 14 ? 271 : q.img == 15 ? 277 : q.img == 12 ? -15 : q.img == 13 ? -21 : 0, dx = (q.p[0][0] - base) * TN_SX * 1.4f;   // the port's plates are wider: they need more way to leave
        switch (q.img) {
            case 5: case 6: {   // big render, turned on the right side as in the select
                const BhTex* t = sm_big(e.f.menu, e.f.col + (e.f.dmg == 2 ? 64 : 0));
                if (!t) { tb_al[rt] = 0; break; }
                tb_al[rt] = std::min(1.0f, tb_al[rt] + 0.075f * (float)std::max(1, tn_step));
                float hh = 188, ww = hh * t->ow / (float)t->oh, x0 = (rt ? 360 : 120) - ww / 2 + dx, lo = rt ? 241 : -1e4f, hi = rt ? 1e4f : 239;
                sm_qc(t, rt ? (float)t->ow : 0, rt ? 0 : (float)t->ow, 0, (float)t->oh, x0, x0 + ww, 22, 22 + hh, sm_a(tb_al[rt] * a / 255.0f), lo, hi, -1e4f, 1e4f);
                break;
            }
            case 7: sm_at(sm_piece("name_plate_l"), dx, 194, -1, -1, w); break;
            case 9: sm_at(sm_piece("name_plate_r"), 248 + dx, 194, -1, -1, w); break;
            case 8: sm_at(sm_piece("form_plate_l"), dx, 221, -1, -1, w); break;
            case 10: sm_at(sm_piece("form_plate_r"), 272 + dx, 221, -1, -1, w); break;
            case 12: case 14: sm_text_at(sm_text(sm_name(c, e.f.menu), 0, 200, 22, rt ? 0 : 2), (rt ? 260 : 20) + dx, 196, 200, 22, w); break;
            case 13: case 15: if (const BhTex* t = sm_text(sm_form(e.f.menu), 1, 170, 14, rt ? 0 : 2)) sm_text_at(t, (rt ? 290 : 20) + dx, 223, 170, 14, a << 24 | 0x00F0FFu); break;
            case 0: { TnXf f = m; f.ox += rt ? 30 : -30; f.oy = -10; tn_quad(v, q, f); break; }
            case 11: tn_quad(v, q, rt ? r : l); break;
            default: tn_quad(v, q, rt ? r : l);
        }
    }
}
static void tb_title_draw() {
    TnMovie& v = tb_v[BV_TITLE];
    if (!v.on) return;
    TnXf r{TN_SX, TN_RX, TN_SY, 0}, m{TN_SX, TN_RX / 2, TN_SY, 0}, full{480.0f / 512.0f, 0, TN_SY, 0};
    tn_q.clear(); v.m.draw(tn_q);
    for (auto& q : tn_q) {
        const char* top = q.top >= 0 ? v.m.clips[(size_t)q.top].name.c_str() : "";
        bool plate = !strcmp(top, "mc_menu_title_plate") || !strcmp(top, "mc_victory_plate");
        tn_quad(v, q, plate ? r : q.img == 0 || (q.img >= 19 && q.img <= 22) ? full : m);
    }
}
static void tb_join_draw(const Ctx& c) {   // two players: who takes a device now (BT3's guide only speaks over the versus panel)
    uint32_t font = psp_l32(0x08A78EECu);
    if (!font) return;
    bool es = mpm_li(mpm_lang(c)) == 1;
    char b[2][96];
    snprintf(b[0], sizeof b[0], es ? "Jugador %d: pulsa un bot\xC3\xB3n de tu mando" : "Player %d: press a button on your controller", tb_e(tb_join > 0).player + 1);
    snprintf(b[1], sizeof b[1], "%s", tb_join > 0 ? es ? "Atr\xC3\xA1s: lo controla la CPU" : "Back: the CPU plays" : "");
    mpm_call(c, 0x08832448u, font);
    for (int i = 0; i < 2; i++) if (b[i][0]) {
        uint32_t s = cr_u16(b[i], 10 + i);
        int w = (int)mpm_call(c, 0x08831F68u, font, s);
        mpm_call(c, 0x08832530u, font, (uint32_t)(240 - w / 2), (uint32_t)(242 + 14 * i), s, 0xFFFFFFFFu, 0xFFFFFFFFu);
    }
    mpm_call(c, 0x08832500u, font);
}
static void tb_guide_draw(const Ctx& c) {
    int say = tn_say;
    if (tb_fl & BF_NOTEXT) tn_say = -1;
    tn_msg_draw(c);
    tn_say = say;
    if (!tb_v[BV_GUIDE].on) return;
    TnXf l{TN_SX, 0, TN_SY, 0};
    int t = tn_cur[TL_TOUR];
    bh_begin();
    tn_q.clear(); tb_v[BV_GUIDE].m.draw(tn_q);
    for (auto& q : tn_q) if (t == 0 || t == 3 || q.img > 5 || (q.img >= 3) == (tb_pose == 1)) tn_quad(tb_v[BV_GUIDE], q, l);
    bh_end();
}
static void tb_draw(const Ctx& c) {
    bh_begin();
    for (int k : {BV_TREE, BV_MOVE_A, BV_MOVE_B}) if (tb_v[k].on) tb_tree_draw(k);
    if (tb_fl & BF_FRONT) { tb_vs_draw(c); tb_title_draw(); }
    bh_end();
    tb_guide_draw(c);
    if (!(tb_fl & BF_FRONT)) { bh_begin(); tb_vs_draw(c); tb_title_draw(); bh_end(); }
    if (gw.on) { bh_begin(); gw_draw(); bh_end(); }
    if (tb_seqn == 12) tb_join_draw(c);
}

// ---- screen
static uint32_t tn_vt() { return tn_mem; }
static void tn_loaded(const Ctx& c, uint32_t w) {
    uint32_t pak = psp_l32(tn_loader + 0x14), lang = mpm_lang(c);
    if (!psp_l32(0x08B48A08u)) { psp_s32(0x08B48A08u, 1); mpm_call(c, 0x088402C0u, 0x08B48200u); }
    static const int AGS[TH_N] = {67, 69, 71, 97}, LAST[TH_N] = {1, 3, 4, 2};
    for (int k = 0; k < TH_N; k++) {
        tn_hnd[k] = mpm_call(c, 0x088404D8u, 0x08B48200u, pak, (uint32_t)AGS[k], k == TH_ROOT ? 98 + lang : (uint32_t)AGS[k] + 1);
        uint32_t h = tn_hnd[k] ? mpm_alloc(c, 0x54) : 0;
        if (h) mpm_call(c, 0x089D1EE8u, h, tn_hnd[k], 0, (uint32_t)LAST[k]);
        tn_hld[k] = h;
        mpm_state(c, h, k == TH_ROOT ? 1 : 0);
    }
    tn_box_make(c, tn_hnd[TH_ROOT], tn_hld[TH_ROOT]);
    uint32_t nt = tn_mem + 0x100, tt = tn_mem + 0x140;
    if (hud_has(pak, (uint32_t)TN_TITLE + 4)) {
        psp_s32(tt, (uint32_t)TN_TITLE); psp_s32(tt + 4, (uint32_t)TN_TITLE + 1 + lang); psp_s32(tt + 8, 0); psp_s32(tt + 12, 0);
        tn_hdr = mpm_alloc(c, 0x1FC);
        if (tn_hdr) { mpm_call(c, 0x08A2D7B4u, tn_hdr, pak, 74, 75, tt, 1); mpm_call(c, 0x089D0310u, w, tn_hdr, 0x80, 0); mpm_call(c, 0x08A2E0BCu, tn_hdr, 0, 0); tn_hdr_on = true; }
    }
    psp_s32(nt, 6); psp_s32(nt + 4, 1); mpm_wf(nt + 8, 1.0f);
    psp_s32(nt + 12, 5); psp_s32(nt + 16, 0); mpm_wf(nt + 20, 1.0f);
    tn_nav = mpm_alloc(c, 0x25C);
    if (tn_nav) { mpm_call(c, 0x08A104B4u, tn_nav, pak, 73); mpm_call(c, 0x089D0310u, w, tn_nav, 0x80, 0); mpm_call(c, 0x08A10CFCu, tn_nav, mpm_slot(c, tn_hld[TH_ROOT], S_GUIDE), 2, nt); }
    tn_phase = TP_WAIT; tn_wait = 0;
    printf("torneo: pantalla cargada, fondo 0x%08X, cabecera 0x%08X%s, botones 0x%08X\n", tn_hnd[TH_BG], tn_hdr, tn_hdr ? "" : " (pak sin el titulo)", tn_nav);
}
static bool tr_back();
static void tn_setup() {
    cr_setup();
    mpm_setup_mem();
    if (!tn_mem) {
        tn_mem = psp_reserve(0x200);
        memcpy(psp_p(tn_vt()), psp_p(0x08A70E08u), 0xB0);
        psp_s32(tn_vt() + 0x14, MPM_NAT + 4 * TNN_LOAD);
        psp_s32(tn_vt() + 0x64, MPM_NAT + 4 * TNN_ANIM);
        psp_s32(tn_vt() + 0x6C, MPM_NAT + 4 * TNN_DRAW);
    }
    if (!bh_vbuf) bh_vbuf = psp_reserve(BH_VSIZE);
    sm_hold = false;
}
static void tn_open(const Ctx& c) {
    tn_setup();
    tn_store(true);
    tn_check_open();
    if (!tn_data(sm_lang()) || !tn_open_movie(tn_menu, "menu") || !tn_open_movie(tn_msg, "msg") || !tn_open_movie(tn_inv, "invite_" + std::to_string(tn_s.open))) { cr_ret_to(c, CR_ITEM + 1); return; }
    uint32_t w = mpm_alloc(c, 0x80);
    if (!w) { printf("torneo: sin memoria para la pantalla\n"); cr_ret_to(c, CR_ITEM + 1); return; }
    mpm_call(c, 0x089D1538u, w);
    psp_s32(w + 0x40, tn_vt());
    tn_w = w; tn_phase = TP_LOAD; tn_lv = TL_TOP; tn_seq = 0; tn_say = -1; tn_age = 0; tn_chosen = false; tn_hdr = tn_nav = 0; tn_hdr_on = false; tn_scr = 0; tn_nxt = -1;
    for (int k = 0; k < TH_N; k++) tn_hnd[k] = tn_hld[k] = 0;
    if (!tr_back()) for (int& k : tn_cur) k = 0;
    tn_vb = psp_l32(0x08A78E14u);
    mpm_call(c, 0x089D0310u, mpm_root(), w, 0xFF, 0);
    printf("torneo: pantalla abierta (widget 0x%08X), hora %d, torneo abierto %d\n", w, tn_s.hour, tn_s.open);
}
static void tn_destroy(const Ctx& c, bool battle = false) {   // battle: the bracket stays and the music goes on until the load
    uint32_t w = tn_w;
    if (battle) cr_mus = 0; else cr_music(c, false);
    psp_snd_trn_fade(); tn_hush(); cr_vtick(c);
    if (!battle && tn_paid) { tn_paid = false; mpm_call(c, 0x088512ACu, 0); }
    mpm_call(c, 0x089CFD08u, mpm_root(), w);
    for (uint32_t ch : {tn_hdr, tn_nav}) {
        if (!ch) continue;
        if (ch != tn_hdr || tn_hdr_on) mpm_call(c, 0x089CFD08u, w, ch);
        uint32_t v = psp_l32(ch + 0x40) + 8;
        mpm_call(c, psp_l32(v + 4), ch + (uint32_t)(int32_t)(int16_t)psp_l16(v), 3);
    }
    tn_box_free(c);
    for (int k = 0; k < TH_N; k++) {
        if (tn_hld[k]) mpm_call(c, 0x089D248Cu, tn_hld[k], 3);
        if (tn_hnd[k]) mpm_call(c, 0x08840640u, 0x08B48200u, tn_hnd[k]);
        tn_hld[k] = tn_hnd[k] = 0;
    }
    if (tn_loader) mpm_call(c, 0x089D27D0u, tn_loader, 3);
    psp_s32(w + 0x60, 0);
    mpm_call(c, 0x089D1590u, w, 3);
    tn_w = tn_loader = tn_hdr = tn_nav = 0;
    sm_release("torneo cerrado");
    tn_menu = tn_msg = tn_inv = TnMovie();
    ts_close();
    for (auto& v : tb_v) v = TnMovie();
    gw = TnMovie();
    if (!battle) tb = TbState();
    if (tn_chosen && !battle) printf("torneo: elegido %s, torneo %d, nivel %d, %d participantes\n", tn_cur[0] ? "libre" : "abierto", tn_cur[TL_TOUR], tn_cur[TL_LEVEL], tn_cur[TL_NUM] + 1);
    printf("torneo: pantalla cerrada\n");
    if (!battle) cr_ret_to(c, CR_ITEM + 1);
}
static void tn_bg_tick(const Ctx& c) {   // as the multiplayer menu: layers and fire chain their states
    int bs = mpm_cur_state(tn_hld[TH_BG]), ls = mpm_cur_state(tn_hld[TH_LAYERS]), fs = mpm_cur_state(tn_hld[TH_FIRE]);
    if (bs == 0 && mpm_ended(c, tn_hld[TH_BG])) mpm_state(c, tn_hld[TH_BG], 1);
    if (ls >= 0 && mpm_ended(c, tn_hld[TH_LAYERS])) mpm_state(c, tn_hld[TH_LAYERS], ls == 1 ? 2 : 1);
    if (fs >= 0 && mpm_ended(c, tn_hld[TH_FIRE])) mpm_state(c, tn_hld[TH_FIRE], (fs + 1) % 4);
    for (int k = 0; k < TH_N; k++) mpm_advance(c, tn_hld[k]);
}
// the pictures of the screen left behind go back: the renders keep their room
static int tn_dropt = 0;
static void tn_drop() {
    std::set<std::string> live;
    if (tn_scr == 2) for (auto& n : tb_need()) live.insert("p:trn/" + n);
    for (const TnMovie* v : {&tn_menu, &tn_msg, &tn_inv, &ts_v[SV_NAMES], &ts_v[SV_GUIDE]}) for (auto& l : v->t) for (auto& n : l) live.insert("p:trn/" + n);
    uint32_t kb = 0; int k = 0;
    std::lock_guard<std::mutex> g(sm_mx);
    for (auto it = sm_img.begin(); it != sm_img.end();) {
        if (it->first.compare(0, 6, "p:trn/") || it->second.st != 3 || live.count(it->first)) { ++it; continue; }
        kb += sm_kb_of(it->second); k++;
        psp_free(it->second.t.a); it = sm_img.erase(it);
    }
    printf("torneo: %d texturas de la pantalla anterior liberadas (%u KB)\n", k, kb);
}
// ---- the battles of the bracket: Free battle's own path (scene 3, BT3 select filled by the port) under black, 1 vs 1, and back
enum { TR_OFF, TR_GO, TR_SELECT, TR_LOAD, TR_FIGHT, TR_BACK };
struct TrState { int st = TR_OFF, f = 0, win = -1, map = -1, ph = -1, lph = -1; float life = 100; bool pvp = false, quit = false, done = false, res = false, seen = false; uint32_t ent = 0, vb = 0; std::vector<uint8_t> keep; };
static TrState tr;
static const uint32_t TR_G = 0x08B63D88u, TR_GN = 0x2ECu, TR_RES = 0x08B49028u;
static bool tr_sel() { return tr.st >= TR_GO && tr.st <= TR_LOAD; }
static int tr_side() { return tb_e(0).flags & BE_PLAYER ? 0 : 1; }   // entrant that plays on battle side 0
static bool tr_two() { return tb_e(0).flags & tb_e(1).flags & BE_PLAYER; }
static void tr_go(const Ctx& c) {
    tn_destroy(c, true);
    tr = TrState();
    tr.st = TR_GO; tr.pvp = tb_join == 2 && tr_two(); tr.vb = psp_l32(0x08A78E14u);
    pd_choice = 0;
    if (tr.pvp) { lmp_cfg_slot[0] = 0; lmp_cfg_slot[1] = 2; lmp_cfg_cnt[0] = lmp_cfg_cnt[1] = 1; lmp_cfg_n = 2; lmp_cfg_on = 1; }
    printf("torneo: sale al combate %d (ronda %d), id %d contra id %d, %s\n", tb.match, tb.round + 1, tb_e(tr_side()).f.sys, tb_e(tr_side() ^ 1).f.sys, tr.pvp ? "dos jugadores" : "contra la CPU");
}
static void tr_pick(Ctx& c) {
    (void)c;
    if (tr.st != TR_SELECT) return;
    for (int k = 0; k < sm.n; k++) {
        SmSide& d = sm.s[k];
        const TnFighter& f = tb_e(tr_side() ^ (d.team & 1)).f;
        int pos = -1, form = 0;
        for (int p = 0; p < sm_cells() && pos < 0; p++) if (!sm_random(p)) for (int i = 0; i < sm_cell(p).n; i++) if (sm_cell(p).ids[i] == f.menu) { pos = p; form = i; break; }
        if (pos < 0) { printf("torneo: el menu %d no esta en la seleccion\n", f.menu); pos = 0; }
        d.pos = pos; d.form = form; d.col = f.col; d.dmg = f.dmg; d.cus = f.cus; d.rp = -1; d.st = SM_DONE;
        uint32_t row = sm_row(sm.w, d.row);
        psp_s32(row + 0x4C, d.team && !tr.pvp ? 1 : 0); psp_s32(row + 0x50, 2);
    }
    if (sm.n != 2) printf("torneo: aviso, %d puestos en la seleccion\n", sm.n);
}
static const char* const TR_MAPS[35] = {"Wasteland_Noon", "Rocky_Area_Noon", "Planet_Namek", "Dying_Namek", "World_Tournament_Stage_Noon", "Kamis_Lookout", "Cell_Games_Arena_Evening", "Supreme_Kais_World", "Hyperbolic_Time_Chamber",
        "City_Ruins_Noon", "Mountain_Road_Noon", "Islands", "Kame_House", "Planet_Night", "Glacier", "Ruined_Earth", "Outer_Space", "Penguin_Village", "Hell", "Desert_Noon", "Kings_Castle", "Muscule_Tower", "Mount_Paozu",
        "Wasteland_Evening", "Wasteland_Night", "Rocky_Area_Evening", "Rocky_Area_Night", "World_Tournament_Stage_Evening", "Cell_Games_Arena_Noon", "City_Ruins_Evening", "City_Ruins_Night", "Desert_Evening", "Desert_Night",
        "Mountain_Road_Evening", "Planet_Evening"};
static int tr_find_map(int bt) {   // BT3's map: the mod's one, else the game's own equivalent
    static const std::map<int, int> OLD = {{0, 0}, {1, 1}, {2, 4}, {3, 6}, {4, 8}, {6, 8}, {7, 9}, {9, 3}, {10, 7}, {11, 2}, {27, 8}, {28, 8}};
    auto has = [](int m) { return std::find(mp.ids.begin(), mp.ids.end(), m) != mp.ids.end(); };
    auto& d = stages::defs();
    for (size_t j = 0; j < d.maps.size(); j++) if (d.maps[j].id == TR_MAPS[bt] && has(stages::OLD + (int)j)) return stages::OLD + (int)j;
    auto o = OLD.find(bt);
    return o != OLD.end() && has(o->second) ? o->second : -1;
}
static bool tr_map(Ctx& c) {
    if (tr.st != TR_SELECT) return false;
    if (mp.ids.size() < 2) return false;
    static const std::vector<int> YAM = {2, 3, 7, 8, 13, 16, 18, 34}, BIG = {0, 1, 5, 9, 10, 11, 12, 14, 15, 17, 19, 20, 21, 22, 23, 24, 25, 26, 29, 30, 31, 32, 33};
    int t = tn_cur[TL_TOUR], m = -1;
    if (t == 0) m = tr_find_map(tb.round == 4 ? 0x1B : 4);
    else if (t == 2) m = tr_find_map(tb.round == 4 ? 6 : 0x1C);
    else {
        std::vector<int> l;
        for (int b : t == 4 ? YAM : BIG) if (int x = tr_find_map(b); x >= 0) l.push_back(x);
        if (!l.empty()) m = l[(size_t)rand() % l.size()];
    }
    while (m < 0) m = mp.ids[(size_t)rand() % (mp.ids.size() - 1)];
    mp.song = rand() % std::max(1, psp_songs_n()); mp.tsel = 4; mp.sz[0] = mp.sz[1] = 0;
    tr.map = m; tr.st = TR_LOAD; tr.vb = psp_l32(0x08A78E14u);
    printf("torneo: mapa %d (%s), cancion %d\n", m, stages::name_of(m, 1).c_str(), mp.song);
    mp_go(c, m);
    return true;
}
static void tr_gate(uint32_t ra) {   // battle setup closed: BT3's CPU level and life go straight to the two members
    if (ra != 0x088582C4u || tr.st != TR_LOAD) return;
    int lv = tn_d.cpu[std::min(14, tn_cur[TL_LEVEL] * 5 + tb.round)];
    for (int s = 0; s < 2; s++) {
        uint32_t m = 0x08B48AE8u + 0x1D0u * (uint32_t)s;
        const TbEnt& e = tb_e(tr_side() ^ s);
        bool cpu = s && !tr.pvp;
        float life = !cpu && tn_cur[TL_TOUR] == 2 && tb.round ? std::min(100.0f, e.life + 20.0f) : 100.0f;
        if (cpu) psp_s32(m + 0x10, (uint32_t)lv);
        mpm_wf(m + 0x14, life);
        printf("torneo: lado %d id %d (pedido %d), %s %d, vida %.0f%%\n", s, (int)psp_l32(m), e.f.sys, cpu ? "nivel" : "jugador", cpu ? lv : e.player + 1, life);
    }
}
static void tr_abandon(uint32_t fl) { if (!tr.quit) printf("torneo: abandono desde la pausa (0x%X)\n", fl); tr.quit = true; }
static void tr_result(Ctx& c) {   // result setter: 8 = the pause menu, every way out but the restart goes to the main menu
    if (tr.st != TR_FIGHT || !(c.r[4] & 8) || c.r[4] & 3 || c.r[5] == 0x8000u) return;
    tr_abandon(c.r[5]); c.r[5] = 8;
}
static void tr_outcome() {   // winner by the result block, by the lives when it is empty
    int32_t hp[2] = {}, mx[2] = {};
    uint32_t t = psp_l32(0x08A7DBC8u), n = guest_ptr(t) ? psp_l32(t) : 0, b = n ? psp_l32(t + 4) : 0, w = psp_l32(TR_RES);
    for (uint32_t k = 0; guest_ptr(b) && k < std::min(n, 8u); k++) {
        uint32_t f = b + 0x1A90u * k, s = psp_l32(f + 4) & 1;
        if ((int32_t)psp_l32(f + 0x1A38) > mx[s]) { hp[s] = (int32_t)psp_l32(f + 0x1A34); mx[s] = (int32_t)psp_l32(f + 0x1A38); }
    }
    int by = mx[0] && mx[1] && (hp[0] > 0) != (hp[1] > 0) ? (hp[0] > 0 ? 0 : 1) : -1;
    if (tr.win < 0) {
        tr.win = w & 1 ? 0 : w & 2 ? 1 : by;
        if (tr.win >= 0) {
            if (mx[tr.win]) tr.life = std::max(0.0f, std::min(100.0f, 100.0f * (float)hp[tr.win] / (float)mx[tr.win]));
            printf("torneo: resultado, gana el lado %d con %.1f%% de vida (bloque %u, por vidas %d)\n", tr.win, tr.life, w, by);
        }
    }
    if (tr.ph != tr.lph) { tr.lph = tr.ph; printf("torneo: fase %d, bloque %u/0x%X, vidas %d de %d y %d de %d\n", tr.ph, w, psp_l32(TR_RES + 4), hp[0], mx[0], hp[1], mx[1]); }
}
static void tr_end_phase(Ctx& c) {   // phase 7 without the results menu: the game's own "skip" flag
    if (!tr.quit) { tr.ph = 7; tr_outcome(); psp_s32(TR_RES, psp_l32(TR_RES) | 8); }
    tr.done = true; tr.vb = psp_l32(0x08A78E14u);
    printf("torneo: cierre del combate sin el menu de resultados\n");
    mpm_call(c, 0x08909C24u, c.r[4]);
}
static void tr_unhook() { if (tr.ent && psp_l32(tr.ent) == MPM_NAT + 4 * TNN_END) psp_s32(tr.ent, 0x08909C24u); tr.ent = 0; }
static void tr_restore() { if (tr.keep.size() == TR_GN) memcpy(psp_p(TR_G), tr.keep.data(), TR_GN); tr.keep.clear(); }
static void tr_tick(const Ctx& c) {
    if (tr.st == TR_OFF) return;
    int b = psp_bank_current(), idx = b >= 0 ? BANKS[b].indice : -1;
    uint32_t mgr = psp_l32(0x08A7EA50u), sc = guest_ptr(mgr) ? psp_l32(mgr + 0xC) : 0, dt = psp_l32(0x08A78E14u) - tr.vb;
    if (tr.st != TR_FIGHT) psp_gpu_fade(1, 1);
    auto stop = [&](const char* why) { printf("torneo: %s\n", why); tr_unhook(); tr_restore(); if (lmp_cfg_on) { lmp_cfg_on = 0; psp_local_join(0); } tr = TrState(); tb = TbState(); psp_gpu_fade(0, 300); };
    switch (tr.st) {
    case TR_GO: {
        if (idx != 16 || ++tr.f < 3) break;
        static const int one[4] = {0, 2, -1, -1};
        tr.keep.assign((const uint8_t*)psp_p(TR_G), (const uint8_t*)psp_p(TR_G) + TR_GN);
        mpm_scene_prep(c, mgr, 3);
        mpm_team_rows(one);
        tr.st = TR_SELECT; tr.vb = psp_l32(0x08A78E14u);
        mpm_call(c, 0x089C34ACu, mgr, 3);
        break;
    }
    case TR_SELECT: if (dt > 1800) stop("la seleccion automatica no termino en 30 s"); break;
    case TR_LOAD:
        if (guest_ptr(sc) && psp_l32(sc + 0x14) == 1) { tr.st = TR_FIGHT; psp_s32(TR_RES, 0); psp_s32(TR_RES + 4, 0); psp_gpu_fade(0, 1); printf("torneo: carga del combate a los %u cuadros de elegir el mapa\n", dt); }
        else if (dt > 3600) stop("el combate no empezo en 60 s");
        break;
    case TR_FIGHT: {
        int ph = bh_phase();
        if (tr.done) {
            psp_gpu_fade(1, 900);
            if (idx != 16 && dt > 1200) { stop("el combate no se cerro en 20 s"); break; }
        } else if (ph >= 0 && ph < 99) {
            uint32_t e = psp_l32(psp_l32(0x08A7D880u) + 0x104) + 7 * 0x18, w = psp_l32(TR_RES), fl = psp_l32(TR_RES + 4);
            tr.seen = true; tr.ph = ph;
            if (guest_ptr(e) && psp_l32(e) == 0x08909C24u) { tr.ent = e; psp_s32(e, MPM_NAT + 4 * TNN_END); }
            if (w & 8 && !(w & 3) && fl != 0x8000u) { tr_abandon(fl); psp_s32(TR_RES + 4, 8); }
            if (ph < 5) tr.win = tr.lph = -1; else if (!tr.quit) tr_outcome();
            if (ph != 7) tr.vb = psp_l32(0x08A78E14u);
            else if (dt > 300) { stop("la fase final del combate no arranco"); break; }
        }
        if (idx != 16 || !tr.seen) break;
        tr_unhook(); tr_restore();
        psp_s32(TR_RES, psp_l32(TR_RES) & ~8u);
        if (tr.quit) { cr_ret = CR_ITEM + 1; tr = TrState(); tb = TbState(); psp_gpu_fade(0, 300); printf("torneo: termina por abandono\n"); break; }
        tr.st = TR_BACK; tr.vb = psp_l32(0x08A78E14u);
        psp_gpu_fade(1, 1);
        break;
    }
    case TR_BACK: {   // the main menu opens closed: its widget goes to rest before it is seen
        uint32_t pg = guest_ptr(sc) && guest_ptr(psp_l32(sc)) ? psp_l32(psp_l32(sc)) : 0, w = guest_ptr(pg) ? psp_l32(pg + 8) : 0;
        if (idx == 16 && guest_ptr(w) && psp_l32(w + 0x40) == 0x08A84748u && psp_l32(w + 0x94) && ((int)psp_l32(w + 0x48) >= 0 || (int)psp_l32(w + 0x50) >= 0)) {
            printf("torneo: menu principal listo a los %u cuadros (estado %d), vuelve a la llave\n", dt, (int)psp_l32(w + 0x48));
            for (int k : {0x94, 0xA0, 0xA4}) { uint32_t q = psp_l32(w + (uint32_t)k); if (guest_ptr(q) && (int)psp_l32(q + 0x48) != -1) mpm_call(c, 0x089D161Cu, q); }
            psp_s32(w + 0x48, 0xFFFFFFFFu); psp_s32(w + 0x50, 0xFFFFFFFFu); psp_s8(w + 0x5C, 0);
            uint32_t snd = psp_l32(CR_SND);
            if (snd && mpm_call(c, 0x0883A7F4u, snd, 0)) mpm_call(c, 0x0883A5A4u, snd, 0);
            tr.st = TR_OFF; tr.res = true; tn_want = true;
        } else if (dt > 1200) stop("el menu principal no volvio en 20 s");
        break;
    }
    }
}
static bool tr_busy() { return tr.st != TR_OFF; }
static bool tr_back() { return tr.res; }
// Start on the way in: movies to their end, straight to the choice of mode
static void tn_skip_intro(const Ctx& c) {
    auto run = [](fod::Movie& m) { for (int i = 0; i < 400 && (!i || m.root.st & (fod::ST_PLAY | fod::ST_GOTO)); i++) m.advance(); };
    tn_s.seen = 1; tn_invite = false; tn_inv.on = false;
    run(tn_menu.m); run(tn_msg.m);
    tn_menu_in(); run(tn_menu.m);
    tn_phase = TP_MENU;
    mpm_sfx(c, 1, 6);
}
static bool tn_new = false;   // bracket just drawn: its fanfare
static void tn_switch(const Ctx& c, int scr) {   // under black: 0 menu, 1 entrants, 2 bracket, 3 back in the bracket after a battle
    if (scr == 3) tb_result(tr.win < 0 ? 0 : tr_side() ^ tr.win, tr.life);
    bool back = scr == 3;
    if (!scr && tn_scr == 2) { tn_s.hour = (tn_s.hour + 1) % 24; tb = TbState(); }
    if (back) scr = 2;
    tn_scr = scr; tn_nxt = -1; tn_phase = TP_WAIT; tn_wait = tn_seq = 0; tn_hush(); tn_lv = TL_TOP;
    bool ok;
    if (scr == 1) { ok = ts_open(); tn_menu = tn_inv = TnMovie(); }
    else if (scr == 2) { ts_close(); tn_msg.on = false; ok = tb_open(back); }
    else {
        ts_close();
        for (auto& v : tb_v) v = TnMovie();
        gw = TnMovie();
        for (int& k : tn_cur) k = 0;
        tn_check_open(); tn_store();
        if (tn_paid) { tn_paid = false; mpm_call(c, 0x088512ACu, 0); }   // the game's own autosave
        ok = tn_open_movie(tn_menu, "menu") && tn_open_movie(tn_inv, "invite_" + std::to_string(tn_s.open));
    }
    if (tn_hdr && tn_hdr_on != !scr) {   // BT3's select has no title
        if (scr) mpm_call(c, 0x089CFD08u, tn_w, tn_hdr);
        else { mpm_call(c, 0x089D0310u, tn_w, tn_hdr, 0x80, 0); mpm_call(c, 0x08A2E0BCu, tn_hdr, 0, 0); }
        tn_hdr_on = !scr;
    }
    tn_dropt = 4; tn_song(); tn_new = scr == 2 && !back;
    if (!ok) { printf("torneo: pantalla %d sin abrir, vuelve al menu principal\n", scr); tn_phase = TP_DONE; }
}
// once per frame, from the pad read
static void tn_frame(const Ctx& c) {
    tr_tick(c);
    if (tn_back > 0 && !tn_w && --tn_back == 0) psp_gpu_fade(0, 300);
    if (tn_want && !tn_w) { tn_want = false; if (tn_on()) tn_open(c); if (!tn_w && tr.res) { tr = TrState(); tb = TbState(); } }
    if (!tn_w) return;
    uint32_t vb = psp_l32(0x08A78E14u), dv = vb - tn_vb;
    tn_vb = vb;
    if (tn_phase <= TP_WAIT || tn_phase == TP_DONE) psp_gpu_fade(1, 1);
    if (tn_phase == TP_LOAD) return;
    if (tn_phase == TP_DONE) { tn_destroy(c); return; }
    int n = tn_step = (int)std::min(dv, 6u);
    struct By { By() { mpm_sfx_by = tn_sfx; } ~By() { mpm_sfx_by = nullptr; } } by;
    cr_vtick(c);
    tn_seen = vb;
    tn_bg_tick(c);
    if (tn_dropt > 0 && --tn_dropt == 0) tn_drop();
    if (tn_phase == TP_WAIT) {
        if (tr.res) { tr.res = false; tn_switch(c, 3); if (tn_phase != TP_WAIT) return; }
        bool rdy = tn_ready(tn_msg);
        if (tn_scr) rdy = (tn_scr == 2 ? tb_ready() : ts_ready()) && rdy; else { rdy = tn_ready(tn_menu) && rdy; rdy = tn_ready(tn_inv) && rdy; rdy = rdy && !psp_l32(0x08A79400u); }
        if ((!rdy || tn_dropt || ++tn_age < 16) && ++tn_wait < 200) return;   // the bar's own start blackens the screen once: it stays unseen
        printf("torneo: texturas listas en %d fotogramas\n", tn_wait);
        if (!rdy) printf("torneo: faltan texturas despues de %d fotogramas\n", tn_wait);
        tn_msg.on = tn_scr != 2; tn_menu.on = !tn_scr;
        if (tn_scr == 1) { ts_v[SV_GUIDE].m.go("fl_guide_in"); sm_t0 = sm_now; sm_an[0].in = sm_an[0].on = sm_now; }
        tn_msg.m.go("fl_l_in"); tn_phase = TP_IN; tn_wait = 0;
        if (!tn_scr) { tn_song(); tn_jingle("open", 0); } else if (tn_new) tn_jingle("fanfare", 588);
        tn_new = false;
        psp_gpu_fade(0, 300);
        return;
    }
    if (tn_jin > 0) tn_jin -= (int)dv;
    if (tn_phase == TP_OUT && tn_nxt != 3) { cr_music(c, false); psp_snd_trn_fade(); }
    else if (tn_jin <= 0) cr_music(c, true, (uint32_t)tn_mid);
    if (tn_phase == TP_OUT) { psp_gpu_fade(1, 300); if (psp_gpu_fade_now() >= 1 || ++tn_wait > 400) { if (tn_nxt == 3) tr_go(c); else if (tn_nxt >= 0) tn_switch(c, tn_nxt); else tn_phase = TP_DONE; return; } }
    tn_icon += n; tn_sayt += n; tn_blink = tn_blink > n ? tn_blink - n : 90 + rand() % 150;
    if (tn_scr) {
        if (tn_scr == 2) tb_frame(c, n); else ts_frame(c, n);
        for (int i = 0; i < n; i++) tn_msg.m.advance();
        tn_msg.m.mark("mc_message_text");
        return;
    }
    if (tn_skip() && (tn_phase == TP_IN || (tn_phase == TP_MENU && tn_seq && tn_seq < 90))) tn_skip_intro(c);
    else if (tn_phase == TP_IN && tn_menu.m.pad) {
        tn_phase = TP_MENU;
        if (!tn_s.seen) { tn_talk(0); tn_seq = 1; } else if (tn_invite) tn_seq = 10; else tn_menu_in();
    } else if (tn_phase == TP_MENU) { if (tn_seq) tn_sequence(c); else tn_input(c); }
    for (TnMovie* v : {&tn_menu, &tn_msg, &tn_inv}) if (v->on) { uint32_t tr = 0; for (int i = 0; i < n; i++) { v->m.advance(); tr |= v->m.trig; } v->m.trig = tr; }
    tn_msg.m.mark("mc_message_text");
    tn_menu_set();
}
static void tn_draw(const Ctx& c) {
    if (tn_phase == TP_LOAD) return;
    for (int k : {TH_BG, TH_LAYERS, TH_FIRE, TH_ROOT}) mpm_draw_holder(c, tn_hld[k]);   // the root shows nothing, but its slots only get their place when it is drawn
    sm_frame++;
    if (tn_phase == TP_WAIT || tn_phase == TP_DONE) return;
    if (tn_scr) { if (tn_scr == 2) tb_draw(c); else ts_draw(c); return; }
    TnXf l{TN_SX, 0, TN_SY, 0}, r{TN_SX, TN_RX, TN_SY, 0}, m{TN_SX, TN_RX / 2, TN_SY, 0}, full{480.0f / 512.0f, 0, TN_SY, 0};
    bh_begin();
    tn_q.clear(); tn_menu.m.draw(tn_q);
    for (auto& q : tn_q) tn_quad(tn_menu, q, q.top >= 0 && !tn_menu.m.clips[(size_t)q.top].name.compare(0, 8, "mc_guide") ? l : r);
    if (tn_inv.on) { tn_q.clear(); tn_inv.m.draw(tn_q); for (auto& q : tn_q) tn_quad(tn_inv, q, q.img == 0 || q.img == 1 || q.img == 5 ? full : m); }   // rays and band over the whole width
    bh_end();
    tn_msg_draw(c);
}
static bool wi_native(const Ctx& c, int k);
static void tn_native(Ctx& c, int k) {
    if (k != TNN_END && wi_native(c, k)) return;
    switch (k) {
        case TNN_LOAD:
            tn_loader = mpm_alloc(c, 0x28);
            if (!tn_loader) { tn_phase = TP_DONE; break; }
            mpm_call(c, 0x089D26A0u, tn_loader);
            mpm_call(c, 0x089D2828u, tn_loader, 56);
            mpm_call(c, 0x089D28A0u, tn_loader, MPM_NAT + 4 * TNN_PAK, c.r[4]);
            psp_s32(c.r[4] + 0x60, tn_loader);
            break;
        case TNN_PAK: tn_loaded(c, c.r[4]); break;
        case TNN_DRAW: tn_draw(c); break;
        case TNN_END: tr_end_phase(c); break;
    }
}
