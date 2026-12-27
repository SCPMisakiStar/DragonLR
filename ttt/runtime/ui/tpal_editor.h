#pragma once
// Materials tab of the mod creator: per colour of the mod's characters, Shaders (BT3-style ramp per material, 1_p/NNN_toon.tpal) and
// Textures (mNN.png in 1_p/011_textures.atex, port only). Edits stay pending and are written as content of this mod when it is saved.
#include "third_party/stb_image.h"

enum { IDT_LIST = 4300, IDT_SEARCH, IDT_COLOR, IDT_TAB0, IDT_TAB1, IDT_UNDO, IDT_MATS, IDT_IMPORT, IDT_INVERT, IDT_COPYALL, IDT_NORIM, IDT_NOLIGHT, IDT_MODE, IDT_GLOW,
       IDT_TMATS, IDT_TPREV, IDT_TIMPORT, IDT_TRANDOM, IDT_SW0, IDT_LAST = IDT_SW0 + 16 };
struct TxMat { int mat, part, flag, st; std::string file; };   // st: 0 none, 1 game, 2 this mod, 3 added now
struct TpMat { int mat, part, flag; bool on; uint8_t flags, mode, glow; uint8_t rgba[64]; };
struct MtCol { int st = 1; std::vector<std::string> layers; bool mine = false; std::string rel, model; };   // st: 0 editable, 1 absent, 2 closed pak, 3 not a TTT model; layers high to low
struct MtEd { int s, j; uint32_t sig; bool tp_set = false; std::vector<uint8_t> tp, tp_base; std::map<int, std::string> tex, tex_base; };   // tex: material -> png to write ("" removed)
static const uint8_t TP_GLOW[] = {0, 0x1E, 0x3C, 0x4B, 0x64};   // BT3 glow levels (texture entry +0x2D)
static const int MT_X = 460, MT_R = 840;
static HWND mt_list = nullptr, tp_color = nullptr, tp_mats = nullptr, tx_mats = nullptr;
static int tp_tab = 0, mt_s = -1, mt_j = -1, mt_scroll = 0, mt_hot = -1, mt_flat = 0;
static std::vector<int> mt_rows, mt_cols;
static std::wstring mt_filter;
static MtCol mt_c;
static std::vector<TpMat> tp_m;
static std::vector<TxMat> tx_m;
static std::vector<uint8_t> tp_base;
static std::vector<MtEd> mt_ed;
static std::set<std::string> mt_drop;   // files of the mod (or of a new character's colour) left out when it is saved
static uint32_t tp_sig = 0;
static bool tp_loading = false;
static std::vector<uint32_t> tx_prev; static int tx_prev_w = 0, tx_prev_h = 0;
void psp_mattex_live(uint32_t sig, int mat, const uint32_t* px, int w, int h);
void psp_tpal_live(uint32_t sig, const uint8_t* d, int n);
uint32_t psp_tpal_sig(const uint8_t* m, size_t n);

static bool mt_dropped(const std::string& src) { return !mt_drop.empty() && mt_drop.count(re_norm(src)) > 0; }
static bool mt_isd(const std::string& p) { std::error_code ec; return !p.empty() && std::filesystem::is_directory(std::filesystem::u8path(p), ec); }
static bool mt_isf(const std::string& p) { std::error_code ec; return !p.empty() && std::filesystem::is_regular_file(std::filesystem::u8path(p), ec); }
static std::string mt_find(const std::string& dir, const wchar_t* pat) {   // first file of dir matching pat
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((mw_w(dir) + L"\\" + pat).c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return "";
    std::string r;
    do { if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) { r = dir + "/" + mw_u8(fd.cFileName); break; } } while (FindNextFileW(h, &fd));
    FindClose(h);
    return r;
}
static bool tp_read_file(const std::string& path, std::vector<uint8_t>& d) {
    FILE* f = _wfopen(mw_w(path).c_str(), L"rb");
    if (!f) return false;
    uint8_t b[65536]; size_t n;
    while ((n = fread(b, 1, sizeof(b), f)) > 0) d.insert(d.end(), b, b + n);
    fclose(f);
    return true;
}
static uint32_t tp_u32(const std::vector<uint8_t>& d, size_t o) { return o + 4 <= d.size() ? (uint32_t)d[o] | (uint32_t)d[o + 1] << 8 | (uint32_t)d[o + 2] << 16 | (uint32_t)d[o + 3] << 24 : 0; }
static bool tp_read_model(const std::string& path, std::vector<uint8_t>& d) { return tp_read_file(path, d) && tp_u32(d, 0) == 0x6C644D70u; }

// colour j of character s as the game sees it: this mod's folder (or a new character's own) first, then the game's assets
static MtCol mt_col(int s, int j) {
    MtCol c;
    if (s < 0 || j < 0 || j >= RE_COLS) return c;
    auto take = [&](ReChar* o, const std::string& v, bool mod) {   // a colour set in the roster: closed pak and BT3 colours are not editable
        int k = re_tk_kind(o, j);
        if (k) { c.st = k < 0 ? 2 : 3; return false; }
        std::string p = v.substr(4);
        if (!mt_isd(p) && mt_isd(p + ".pak")) { p += ".pak"; if (mod) c.rel += ".pak"; }
        c.layers.push_back(p); c.mine = true;
        return true;
    };
    bool any = false;
    if (ReChar* n = re_find(s)) {
        if (n->file[j].size() <= 4 || n->id.empty()) return c;
        c.rel = "Packfile/" + re_folder(*n) + "/color_" + std::to_string(j + 1);
        if (!take(n, n->file[j], false)) return c;
        any = true;
    } else {
        int k = roster::group_vanilla(s);
        std::string col = k >= 0 ? psp_colour_folder(k, j) : "";
        if (col.empty()) return c;
        c.rel = "Packfile/" + col;
        auto it = re_ochar.find(s);
        std::string v = it == re_ochar.end() ? "" : it->second.file[j];
        std::string md = re_mod_src.empty() ? "" : re_mod_root + "/" + re_mod_src + "/Packfile/" + col;
        if (v.size() > 4) { if (!take(&it->second, v, !v.compare(0, 4, "mod:"))) return c; any = true; }
        else if (mt_isd(md)) { c.layers.push_back(md); c.mine = true; }
        else if (mt_isd(md + ".pak")) { c.layers.push_back(md + ".pak"); c.mine = true; c.rel += ".pak"; }
        else if (mt_isf(md + ".pak")) { c.st = 2; return c; }
        std::string a = psp_assets_dir() + "/Packfile/" + col;
        if (mt_isd(a)) c.layers.push_back(a);
        else if (c.layers.empty() && mt_isf(a + ".pak")) { c.st = 2; return c; }
        any = any || psp_colour_exists(k, j);
    }
    if (!any || c.layers.empty()) return c;
    for (auto& l : c.layers) if (c.model.empty()) c.model = mt_find(l + "/1_p", L"002*");
    c.st = c.model.empty() ? 3 : 0;
    return c;
}
static bool mt_top(const MtCol& c, size_t i) { return i == 0 && c.mine; }   // layer i belongs to this mod

static MtEd* mt_ed_of(int s, int j) { for (auto& e : mt_ed) if (e.s == s && e.j == j) return &e; return nullptr; }
static bool mt_has(int s) { for (auto& e : mt_ed) if (e.s == s) return true; return false; }
static bool mt_has_content() { return !mt_ed.empty(); }

// ---- shaders ----
static void tp_default_ramp(uint8_t* r) { for (int i = 0; i < 16; i++) { uint8_t v = (uint8_t)(i < 7 ? 80 : i < 14 ? 128 : 150); r[i * 4] = v; r[i * 4 + 1] = v; r[i * 4 + 2] = v; r[i * 4 + 3] = 255; } }
static std::string tp_file(const MtCol& c, size_t* at) {   // the colour's tpal: first layer that has one
    for (size_t i = 0; i < c.layers.size(); i++) { std::string f = mt_find(c.layers[i] + "/1_p", L"*.tpal"); if (!f.empty()) { if (at) *at = i; return f; } }
    return "";
}
static void tp_apply(const std::vector<uint8_t>& t) {
    for (auto& m : tp_m) { m.on = false; m.flags = 0; m.mode = 2; m.glow = 0; tp_default_ramp(m.rgba); }
    if (tp_u32(t, 0) != 0x4C415054u) return;
    uint32_t cnt = t.size() >= 8 ? (uint32_t)t[6] | (uint32_t)t[7] << 8 : 0;
    for (uint32_t i = 0; i < cnt; i++) {
        size_t e = 8 + 72 * i;
        if (e + 72 > t.size()) break;
        for (auto& m : tp_m) if (m.mat == t[e]) { m.on = t[e + 1] != 0; m.mode = t[e + 1] == 1 ? 1 : 2; m.flags = t[e + 2]; m.glow = t[e + 3]; memcpy(m.rgba, &t[e + 8], 64); }
    }
}
static std::vector<uint8_t> tp_bytes() {
    std::vector<uint8_t> t = {'T', 'P', 'A', 'L', 1, 0, 0, 0};
    int n = 0;
    for (auto& m : tp_m) {
        if (!m.on && m.flags == 0 && !m.glow) continue;
        uint8_t e[72] = {0};
        e[0] = (uint8_t)m.mat; e[1] = m.on ? m.mode : 0; e[2] = m.flags; e[3] = m.glow;
        memcpy(e + 8, m.rgba, 64);
        t.insert(t.end(), e, e + 72); n++;
    }
    t[6] = (uint8_t)n; t[7] = (uint8_t)(n >> 8);
    return t;
}
static void tp_live() { if (tp_sig) { std::vector<uint8_t> t = tp_bytes(); psp_tpal_live(tp_sig, t.data(), (int)t.size()); } }

// ---- textures ----
static std::string tx_atex_in(const std::string& dir1p, bool* loose) {   // entry 11 of 1_p: folder or loose png
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((mw_w(dir1p) + L"\\011*").c_str(), &fd);
    std::string r;
    *loose = false;
    if (h == INVALID_HANDLE_VALUE) return r;
    do {
        std::string n = mw_u8(fd.cFileName), ln = n;
        for (auto& ch : ln) ch = (char)tolower((unsigned char)ch);
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && ln.size() > 5 && ln.compare(ln.size() - 5, 5, ".atex") == 0) { r = n; *loose = false; break; }
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && ln.find(".atex") != std::string::npos && ln.size() > 4 && ln.compare(ln.size() - 4, 4, ".png") == 0) { r = n; *loose = true; }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return r;
}
static std::string tx_mat_file(const std::string& atex, int mat) { wchar_t p[32]; swprintf(p, 32, L"m%02d*.png", mat); return mt_find(atex, p); }   // mNN.png or mNN@Kx.png
static std::string tx_layer_file(const MtCol& c, int mat, size_t from, size_t* at) {   // the material's own texture in the layers from 'from' down
    for (size_t i = from; i < c.layers.size(); i++) {
        bool loose = false;
        std::string a = tx_atex_in(c.layers[i] + "/1_p", &loose);
        if (a.empty() || loose) continue;
        std::string f = tx_mat_file(c.layers[i] + "/1_p/" + a, mat);
        if (!f.empty()) { if (at) *at = i; return f; }
    }
    return "";
}
static std::string tx_scale(const std::string& f) {   // "@2x" of name@2x.png
    std::string b = f.substr(f.find_last_of("\\/") + 1), l = b;
    for (auto& ch : l) ch = (char)tolower((unsigned char)ch);
    size_t at = l.rfind('@');
    return at != std::string::npos && l.size() > at + 6 && l.compare(l.size() - 6, 6, "x.png") == 0 ? b.substr(at, b.size() - at - 4) : "";
}
static void tx_live(uint32_t sig, int mat, const std::string& file) {   // what the file holds goes to the game at once
    if (!sig) return;
    std::vector<uint8_t> d; int w = 0, h = 0, n = 0;
    uint8_t* px = !file.empty() && tp_read_file(file, d) ? stbi_load_from_memory(d.data(), (int)d.size(), &w, &h, &n, 4) : nullptr;
    if (!px) { psp_mattex_live(sig, mat, nullptr, 0, 0); return; }
    std::vector<uint32_t> v((size_t)w * h);
    for (size_t i = 0; i < v.size(); i++) v[i] = (uint32_t)px[i * 4] | (uint32_t)px[i * 4 + 1] << 8 | (uint32_t)px[i * 4 + 2] << 16 | (uint32_t)((px[i * 4 + 3] + 1) >> 1) << 24;   // alpha 0..128 like the character textures
    stbi_image_free(px);
    psp_mattex_live(sig, mat, v.data(), w, h);
}
static void tx_crc_tab(uint32_t* t) { for (uint32_t n = 0; n < 256; n++) { uint32_t c = n; for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1; t[n] = c; } }
static bool tx_write_png(const std::string& path, const std::vector<uint8_t>& rgba, int w, int h) {   // stored deflate: small code, any viewer reads it
    static uint32_t ct[256]; static bool ready = false; if (!ready) { tx_crc_tab(ct); ready = true; }
    std::vector<uint8_t> raw; raw.reserve((size_t)(w * 4 + 1) * h);
    for (int y = 0; y < h; y++) { raw.push_back(0); raw.insert(raw.end(), rgba.begin() + (size_t)y * w * 4, rgba.begin() + (size_t)(y + 1) * w * 4); }
    std::vector<uint8_t> z = {0x78, 0x01};
    uint32_t a = 1, b = 0;
    for (uint8_t v : raw) { a = (a + v) % 65521; b = (b + a) % 65521; }
    for (size_t o = 0; o < raw.size() || o == 0; o += 65535) {
        size_t n = std::min<size_t>(65535, raw.size() - o);
        z.push_back(o + n >= raw.size() ? 1 : 0); z.push_back((uint8_t)n); z.push_back((uint8_t)(n >> 8)); z.push_back((uint8_t)~n); z.push_back((uint8_t)(~n >> 8));
        z.insert(z.end(), raw.begin() + o, raw.begin() + o + n);
        if (o + n >= raw.size()) break;
    }
    uint32_t ad = b << 16 | a; for (int i = 3; i >= 0; i--) z.push_back((uint8_t)(ad >> (i * 8)));
    std::vector<uint8_t> f = {0x89, 'P', 'N', 'G', 13, 10, 26, 10};
    auto chunk = [&](const char* t, const std::vector<uint8_t>& d) {
        for (int i = 3; i >= 0; i--) f.push_back((uint8_t)(d.size() >> (i * 8)));
        size_t s = f.size(); f.insert(f.end(), t, t + 4); f.insert(f.end(), d.begin(), d.end());
        uint32_t c = 0xFFFFFFFFu; for (size_t i = s; i < f.size(); i++) c = ct[(c ^ f[i]) & 255] ^ (c >> 8); c ^= 0xFFFFFFFFu;
        for (int i = 3; i >= 0; i--) f.push_back((uint8_t)(c >> (i * 8)));
    };
    std::vector<uint8_t> hd(13, 0);
    for (int i = 0; i < 4; i++) { hd[3 - i] = (uint8_t)(w >> (i * 8)); hd[7 - i] = (uint8_t)(h >> (i * 8)); }
    hd[8] = 8; hd[9] = 6;
    chunk("IHDR", hd); chunk("IDAT", z); chunk("IEND", {});
    FILE* o = _wfopen(mw_w(path).c_str(), L"wb");
    if (!o) return false;
    bool ok = fwrite(f.data(), 1, f.size(), o) == f.size();
    fclose(o);
    return ok;
}

// files of this mod that the pending edits replace or remove (re_add_file skips them, so a saved mod deletes them)
static void mt_sync_drop() {
    mt_drop.clear();
    for (auto& e : mt_ed) {
        MtCol c = mt_col(e.s, e.j);
        if (c.st != 0 || !c.mine) continue;
        if (e.tp_set && e.tp.size() >= 8 && !(e.tp[6] | e.tp[7])) {   // every material back to automatic: the mod's file goes unless a lower layer needs an empty one
            size_t at = 0; std::string f = tp_file(c, &at);
            bool lower = false; for (size_t i = 1; i < c.layers.size(); i++) if (!mt_find(c.layers[i] + "/1_p", L"*.tpal").empty()) lower = true;
            if (!f.empty() && at == 0 && !lower) mt_drop.insert(re_norm(f));
        }
        bool adds = false;
        for (auto& t : e.tex) {
            size_t at = 0; std::string f = tx_layer_file(c, t.first, 0, &at);
            if (!f.empty() && at == 0) mt_drop.insert(re_norm(f));
            adds = adds || !t.second.empty();
        }
        bool loose = false; std::string a = tx_atex_in(c.layers[0] + "/1_p", &loose);
        if (adds && loose) mt_drop.insert(re_norm(c.layers[0] + "/1_p/" + a));   // the mod's loose atlas becomes 01.png of the folder
    }
}
static bool mt_add(const ReAdd& add, const std::string& name, const std::string& src, int& files) {
    if (re_copy) { int r = re_copy(name, src); if (r) { files++; return r > 0; } }
    std::vector<uint8_t> d;
    if (!cm_read(src, d)) return false;
    files++;
    return add(name, d);
}
static bool mt_export(const ReAdd& add, int& files, std::wstring& err) {
    mt_sync_drop();
    for (auto& e : mt_ed) {
        MtCol c = mt_col(e.s, e.j);
        std::wstring who = mw_w(re_label(e.s)) + L" color " + std::to_wstring(e.j + 1);
        if (c.st != 0) { err = L"Materials of " + who + L": the color is no longer available as a folder"; return false; }
        std::string p1 = c.rel + "/1_p/";
        if (e.tp_set) {
            size_t at = 0; std::string f = tp_file(c, &at);
            std::string name = f.empty() ? std::string("999_toon.tpal") : f.substr(f.find_last_of('/') + 1);
            bool lower = !f.empty() && !mt_top(c, at);
            for (size_t i = 1; i < c.layers.size() && !lower; i++) if (!mt_find(c.layers[i] + "/1_p", L"*.tpal").empty()) lower = true;
            bool empty = !(e.tp[6] | e.tp[7]);
            if (!empty || lower) { files++; if (!add(p1 + name, empty ? std::vector<uint8_t>(e.tp.begin(), e.tp.begin() + 8) : e.tp)) { err = L"Cannot write the shaders of " + who; return false; } }
        }
        int nt = 0;
        for (auto& t : e.tex) if (!t.second.empty()) nt++;
        if (nt) {
            std::string stem, atlas, suf;
            bool loose = false;
            if (c.mine) { std::string a = tx_atex_in(c.layers[0] + "/1_p", &loose); if (!a.empty() && !loose) stem = a; }
            for (size_t i = 0; stem.empty() && i < c.layers.size(); i++) {
                std::string a = tx_atex_in(c.layers[i] + "/1_p", &loose);
                if (a.empty()) continue;
                if (loose) { std::string l = a; for (auto& ch : l) ch = (char)tolower((unsigned char)ch); size_t x = l.find(".atex"); stem = a.substr(0, x + 5); suf = a.substr(x + 5, a.size() - x - 5 - 4); atlas = c.layers[i] + "/1_p/" + a; }
                else { stem = a; atlas = mt_find(c.layers[i] + "/1_p/" + a, L"01*.png"); if (!atlas.empty()) { std::string b = atlas.substr(atlas.find_last_of('/') + 1); suf = b.substr(2, b.size() - 6); } }
                if (atlas.empty()) { err = L"Materials of " + who + L": no texture atlas (011_textures) to start from"; return false; }
            }
            if (stem.empty()) { err = L"Materials of " + who + L": no texture atlas (011_textures) to start from"; return false; }
            if (!atlas.empty() && !mt_add(add, p1 + stem + "/01" + suf + ".png", atlas, files)) { err = L"Cannot read " + mw_w(atlas); return false; }
            for (auto& t : e.tex) {
                if (t.second.empty()) continue;
                char nm[32]; snprintf(nm, sizeof(nm), "m%02d%s.png", t.first, tx_scale(t.second).c_str());
                if (!mt_add(add, p1 + stem + "/" + nm, t.second, files)) { err = L"Cannot read " + mw_w(t.second); return false; }
            }
        }
        printf("mods: materiales %s color %d: %s, %d texturas\n", re_label(e.s).c_str(), e.j + 1, e.tp_set ? "sombreado" : "sin sombreado", nt);
    }
    return true;
}
static void mt_revert(const MtEd& e) {   // the game back to what the files hold
    if (e.tp_set) psp_tpal_live(e.sig, e.tp_base.data(), (int)e.tp_base.size());
    for (auto& t : e.tex) { auto b = e.tex_base.find(t.first); tx_live(e.sig, t.first, b == e.tex_base.end() ? "" : b->second); }
}

// ---- view ----
static int tp_mat_sel() { return tp_mats ? (int)SendMessageW(tp_mats, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_SELECTED) : -1; }
static int tx_mat_sel() { return tx_mats ? (int)SendMessageW(tx_mats, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_SELECTED) : -1; }
static void mt_inval() { RECT r = {E(MT_X), 0, E(1280), E(150)}, q = {E(MT_R), E(120), E(1280), E(500)}; InvalidateRect(cm, &r, TRUE); InvalidateRect(cm, &q, TRUE); InvalidateRect(mt_list, nullptr, FALSE); }
static void mt_set_switch(int id, bool on) { HWND b = GetDlgItem(cm, id); if (on) theme_primary.insert(b); else theme_primary.erase(b); InvalidateRect(b, nullptr, TRUE); }
static void mt_enable() {
    if (cm_tab != 5) return;
    bool ok = mt_c.st == 0 && tp_sig, sh = ok && tp_tab == 0, tx = ok && tp_tab == 1;
    int k = tp_mat_sel(), t = tx_mat_sel();
    bool mk = sh && k >= 0 && k < (int)tp_m.size(), tk = tx && t >= 0 && t < (int)tx_m.size();
    for (int id : {IDT_MATS, IDT_IMPORT, IDT_INVERT, IDT_COPYALL, IDT_NORIM, IDT_NOLIGHT, IDT_MODE, IDT_GLOW}) ShowWindow(GetDlgItem(cm, id), sh ? SW_SHOW : SW_HIDE);
    for (int i = 0; i < 16; i++) ShowWindow(GetDlgItem(cm, IDT_SW0 + i), sh ? SW_SHOW : SW_HIDE);
    for (int id : {IDT_TMATS, IDT_TPREV, IDT_TIMPORT, IDT_TRANDOM}) ShowWindow(GetDlgItem(cm, id), tx ? SW_SHOW : SW_HIDE);
    for (int id : {IDT_IMPORT, IDT_INVERT, IDT_COPYALL, IDT_NORIM, IDT_NOLIGHT, IDT_MODE, IDT_GLOW}) EnableWindow(GetDlgItem(cm, id), mk);
    for (int i = 0; i < 16; i++) { EnableWindow(GetDlgItem(cm, IDT_SW0 + i), mk); InvalidateRect(GetDlgItem(cm, IDT_SW0 + i), nullptr, TRUE); }
    for (int id : {IDT_TIMPORT, IDT_TRANDOM}) EnableWindow(GetDlgItem(cm, id), tk);
    for (int id : {IDT_TAB0, IDT_TAB1}) { ShowWindow(GetDlgItem(cm, id), ok ? SW_SHOW : SW_HIDE); InvalidateRect(GetDlgItem(cm, id), nullptr, TRUE); }
    ShowWindow(tp_color, mt_s >= 0 && !mt_cols.empty() ? SW_SHOW : SW_HIDE);
    ShowWindow(GetDlgItem(cm, IDT_UNDO), mt_ed_of(mt_s, mt_j) ? SW_SHOW : SW_HIDE);
    if (mk) {
        SendDlgItemMessageW(cm, IDT_MODE, CB_SETCURSEL, tp_m[k].mode == 1 ? 1 : 0, 0);
        int gs = 0;
        for (int i = 1; i < 5; i++) if (tp_m[k].glow >= (TP_GLOW[i - 1] + TP_GLOW[i] + 1) / 2) gs = i;
        SendDlgItemMessageW(cm, IDT_GLOW, CB_SETCURSEL, gs, 0);
    }
    mt_set_switch(IDT_NORIM, mk && (tp_m[k].flags & 1));
    mt_set_switch(IDT_NOLIGHT, mk && (tp_m[k].flags & 2));
    mt_inval();
}
static void tp_fill_mats() {
    tp_loading = true;
    int keep = tp_mat_sel();
    SendMessageW(tp_mats, LVM_DELETEALLITEMS, 0, 0);
    for (size_t i = 0; i < tp_m.size(); i++) {
        wchar_t b[96];
        swprintf(b, 96, L"Material %d  (part %d%s)", tp_m[i].mat, tp_m[i].part, tp_m[i].flag == 6 ? L", face" : L"");
        LVITEMW it; memset(&it, 0, sizeof(it)); it.mask = LVIF_TEXT; it.iItem = (int)i; it.pszText = b;
        SendMessageW(tp_mats, LVM_INSERTITEMW, 0, (LPARAM)&it);
        ListView_SetCheckState(tp_mats, (int)i, tp_m[i].on);
    }
    if (!tp_m.empty()) { int k = keep >= 0 && keep < (int)tp_m.size() ? keep : 0; ListView_SetItemState(tp_mats, k, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED); }
    tp_loading = false;
}
static void tx_preview_load() {
    tx_prev.clear(); tx_prev_w = tx_prev_h = 0;
    int k = tx_mat_sel();
    if (k >= 0 && k < (int)tx_m.size() && !tx_m[k].file.empty()) {
        std::vector<uint8_t> d;
        int w = 0, h = 0, n = 0;
        if (tp_read_file(tx_m[k].file, d)) if (uint8_t* px = stbi_load_from_memory(d.data(), (int)d.size(), &w, &h, &n, 4)) {
            tx_prev.resize((size_t)w * h);
            for (size_t i = 0; i < tx_prev.size(); i++) tx_prev[i] = (uint32_t)px[i * 4 + 2] | (uint32_t)px[i * 4 + 1] << 8 | (uint32_t)px[i * 4] << 16;   // BGR for GDI
            tx_prev_w = w; tx_prev_h = h;
            stbi_image_free(px);
        }
    }
    InvalidateRect(GetDlgItem(cm, IDT_TPREV), nullptr, TRUE);
}
static void tx_fill() {
    tp_loading = true;
    int keep = tx_mat_sel();
    SendMessageW(tx_mats, LVM_DELETEALLITEMS, 0, 0);
    static const wchar_t* ST[4] = {L"", L"   \x00B7   Game", L"   \x00B7   This mod", L"   \x00B7   Added"};
    for (size_t i = 0; i < tx_m.size(); i++) {
        wchar_t b[128];
        swprintf(b, 128, L"Material %d  (part %d%s)%s", tx_m[i].mat, tx_m[i].part, tx_m[i].flag == 6 ? L", face" : L"", ST[tx_m[i].st & 3]);
        LVITEMW it; memset(&it, 0, sizeof(it)); it.mask = LVIF_TEXT; it.iItem = (int)i; it.pszText = b;
        SendMessageW(tx_mats, LVM_INSERTITEMW, 0, (LPARAM)&it);
        ListView_SetCheckState(tx_mats, (int)i, tx_m[i].st != 0);
    }
    if (!tx_m.empty()) { int k = keep >= 0 && keep < (int)tx_m.size() ? keep : 0; ListView_SetItemState(tx_mats, k, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED); }
    tp_loading = false;
    tx_preview_load();
}
static void tx_build() {
    tx_m.clear();
    MtEd* e = mt_ed_of(mt_s, mt_j);
    for (auto& m : tp_m) {
        TxMat t{m.mat, m.part, m.flag, 0, ""};
        auto x = e ? e->tex.find(m.mat) : std::map<int, std::string>::iterator();
        size_t at = 0;
        if (e && x != e->tex.end() && !x->second.empty()) { t.file = x->second; t.st = 3; }
        else { t.file = tx_layer_file(mt_c, m.mat, e && x != e->tex.end() ? 1 : 0, &at); t.st = t.file.empty() ? 0 : mt_top(mt_c, at) ? 2 : 1; }
        tx_m.push_back(t);
    }
}
static void mt_load() {   // the selected colour: model materials, its shading and textures, then the pending edits on top
    tp_m.clear(); tx_m.clear(); tp_base.clear(); tp_sig = 0;
    mt_c = mt_col(mt_s, mt_j);
    std::vector<uint8_t> d;
    if (mt_c.st == 0 && tp_read_model(mt_c.model, d)) {
        tp_sig = psp_tpal_sig(d.data(), d.size());
        uint32_t n = tp_u32(d, 0x5C), pt = tp_u32(d, 0x60);
        for (uint32_t i = 0; i < n && n <= 64; i++) {
            size_t e = pt + 0x20 * i;
            if (e + 0x20 > d.size()) break;
            TpMat m; m.mat = d[e]; m.part = (int)i; m.flag = (int)(tp_u32(d, e + 0xC) & 0xFFFF); m.on = false; m.flags = 0; m.mode = 2; m.glow = 0;
            tp_default_ramp(m.rgba);
            bool dup = false; for (auto& x : tp_m) if (x.mat == m.mat) dup = true;
            if (!dup) tp_m.push_back(m);
        }
        std::vector<uint8_t> t;
        std::string f = tp_file(mt_c, nullptr);
        if (!f.empty()) tp_read_file(f, t);
        tp_apply(t);
        tp_base = tp_bytes();
        if (MtEd* e = mt_ed_of(mt_s, mt_j)) if (e->tp_set) tp_apply(e->tp);
        tx_build();
    } else if (mt_c.st == 0) mt_c.st = 3;
    tp_fill_mats();
    tx_fill();
    mt_enable();
    cm_notify(mt_c.st == 2 ? L"This color is a closed .pak: materials need its folder" : mt_c.st == 3 && mt_s >= 0 && mt_j >= 0 ? L"Not a TTT model: BT3 colors keep their own materials" : L"");
}
static void mt_tidy() {
    for (size_t i = mt_ed.size(); i-- > 0;) if (!mt_ed[i].tp_set && mt_ed[i].tex.empty()) mt_ed.erase(mt_ed.begin() + i);
    mt_sync_drop();
    ShowWindow(GetDlgItem(cm, IDT_UNDO), mt_ed_of(mt_s, mt_j) ? SW_SHOW : SW_HIDE);
    InvalidateRect(mt_list, nullptr, FALSE);
}
static MtEd* mt_edit() {   // the shown colour's pending edits, made on the first change
    if (MtEd* e = mt_ed_of(mt_s, mt_j)) return e;
    MtEd e; e.s = mt_s; e.j = mt_j; e.sig = tp_sig; e.tp_base = tp_base;
    mt_ed.push_back(e);
    return &mt_ed.back();
}
static void tp_changed() {   // the shown shading is pending unless it matches the colour's own
    std::vector<uint8_t> t = tp_bytes();
    MtEd* e = mt_edit();
    e->tp_set = t != tp_base;
    e->tp = e->tp_set ? t : std::vector<uint8_t>();
    static int logs = 0;
    if (logs++ < 20) printf("mods: materiales: sombreado de %s color %d, %d materiales con rampa%s\n", re_label(mt_s).c_str(), mt_j + 1, t[6] | t[7] << 8, e->tp_set ? "" : " (igual al guardado)");
    tp_live();
    mt_tidy();
    mt_enable();
}
static void tx_set(int i, const std::string& src) {   // src "" = no own texture for that material
    if (i < 0 || i >= (int)tx_m.size() || !tp_sig) return;
    int mat = tx_m[i].mat;
    MtEd* e = mt_edit();
    if (!e->tex_base.count(mat)) e->tex_base[mat] = tx_m[i].st == 3 ? "" : tx_m[i].file;
    size_t at = 0;
    std::string base = tx_layer_file(mt_c, mat, 0, &at);
    bool mine = !base.empty() && mt_top(mt_c, at);
    if (!src.empty()) { e->tex[mat] = src; tx_live(e->sig, mat, src); cm_notify(L"Material " + std::to_wstring(mat) + L": " + mw_w(src.substr(src.find_last_of("\\/") + 1)) + L" (256 x 256 maps the whole UV, bigger is fine)"); }
    else if (e->tex.count(mat) && !e->tex[mat].empty()) { e->tex.erase(mat); tx_live(e->sig, mat, base); cm_notify(L"Material " + std::to_wstring(mat) + L": back to " + std::wstring(base.empty() ? L"the original texture" : L"its texture")); }
    else if (mine) { e->tex[mat] = ""; std::string low = tx_layer_file(mt_c, mat, 1, nullptr); tx_live(e->sig, mat, low); cm_notify(L"Material " + std::to_wstring(mat) + L": removed from this mod" + std::wstring(low.empty() ? L"" : L", the game's texture stays")); }
    else cm_notify(L"Material " + std::to_wstring(mat) + L": this texture is in the game files, not in this mod");
    if (!e->tex.count(mat)) e->tex_base.erase(mat);
    mt_tidy();
    tx_build();
    tx_fill();
    mt_enable();
}

// BT3 shading palette (16x16 CT32, CSM1) indexed per light step by BT3's light texture (resident_battle_param.pak member 1)
static const uint8_t tp_bt3_idx[16] = {247, 231, 216, 199, 183, 167, 151, 135, 119, 103, 87, 71, 55, 38, 23, 7};
static bool tp_import_png(const std::string& path, uint8_t* out) {
    std::vector<uint8_t> d;
    if (!tp_read_file(path, d)) return false;
    int w = 0, h = 0, n = 0;
    uint8_t* px = stbi_load_from_memory(d.data(), (int)d.size(), &w, &h, &n, 4);
    if (!px) return false;
    bool ok = false;
    if (w == 16 && h == 16) {
        uint32_t lin[256], best[16] = {};
        int bestlum = -1;
        for (int flip = 0; flip < 2; flip++) {   // exports may be bottom-up: keep the orientation whose lit end is brighter
            for (int y = 0; y < 16; y++) memcpy(lin + y * 16, px + (flip ? 15 - y : y) * 64, 64);
            uint32_t r[16];
            for (int i = 0; i < 16; i++) { int k = tp_bt3_idx[i]; r[i] = lin[(k & ~0x18) | ((k & 8) << 1) | ((k & 16) >> 1)]; }
            int lum = (r[15] & 255) + ((r[15] >> 8) & 255) + ((r[15] >> 16) & 255);
            if (lum > bestlum) { bestlum = lum; memcpy(best, r, sizeof(best)); }
        }
        for (int i = 0; i < 16; i++) { memcpy(out + i * 4, &best[i], 3); out[i * 4 + 3] = 255; }
        ok = true;
    } else if (h == 1 || w == 1) {   // a plain strip: resampled to 16
        int len = w * h;
        for (int i = 0; i < 16; i++) { int s = (int)((i + 0.5) * len / 16); memcpy(out + i * 4, px + s * 4, 4); out[i * 4 + 3] = 255; }
        ok = true;
    }
    stbi_image_free(px);
    return ok;
}
static void tp_import(const std::string& file) {
    int k = tp_mat_sel();
    if (k < 0 || k >= (int)tp_m.size()) return;
    std::string f = file;
    if (f.empty()) { auto v = re_open_files(L"BT3 palette image (16x16) or a ramp strip", L"PNG (*.png)\0*.png\0", false); if (v.empty()) return; f = v[0]; }
    uint8_t r[64];
    if (!tp_import_png(f, r)) { cm_notify(L"Could not read that image as a palette or ramp"); return; }
    memcpy(tp_m[k].rgba, r, 64); tp_m[k].on = true; tp_m[k].mode = 1;
    tp_loading = true; ListView_SetCheckState(tp_mats, k, TRUE); tp_loading = false;
    tp_changed();
    cm_notify(L"BT3 palette imported through the BT3 light table (Add mode)");
}
static void tp_pick(int i) {
    int k = tp_mat_sel();
    if (k < 0 || k >= (int)tp_m.size()) return;
    static COLORREF custom[16] = {0};
    uint8_t* c = tp_m[k].rgba + i * 4;
    CHOOSECOLORW cc; memset(&cc, 0, sizeof(cc));
    cc.lStructSize = sizeof(cc); cc.hwndOwner = cm; cc.rgbResult = RGB(c[0], c[1], c[2]); cc.lpCustColors = custom; cc.Flags = CC_FULLOPEN | CC_RGBINIT;
    if (!ChooseColorW(&cc)) return;
    c[0] = GetRValue(cc.rgbResult); c[1] = GetGValue(cc.rgbResult); c[2] = GetBValue(cc.rgbResult); c[3] = 255;
    tp_m[k].on = true;
    tp_loading = true; ListView_SetCheckState(tp_mats, k, TRUE); tp_loading = false;
    tp_changed();
}
static std::string mt_temp_dir() { std::error_code ec; return (std::filesystem::temp_directory_path(ec) / "tttrecomp_mat").u8string(); }
static void tx_flat(int i) {   // a 256 x 256 flat random colour as the material's texture
    if (i < 0 || i >= (int)tx_m.size()) return;
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::u8path(mt_temp_dir()), ec);
    std::string f = mt_temp_dir() + "/mat_" + std::to_string(GetCurrentProcessId()) + "_" + std::to_string(++mt_flat) + ".png";
    std::vector<uint8_t> px((size_t)256 * 256 * 4);
    uint32_t r = (uint32_t)GetTickCount() * 2654435761u ^ (uint32_t)tx_m[i].mat * 40503u;
    uint8_t c[3] = {(uint8_t)(64 + (r & 127)), (uint8_t)(64 + ((r >> 8) & 127)), (uint8_t)(64 + ((r >> 16) & 127))};
    for (size_t p = 0; p < px.size(); p += 4) { px[p] = c[0]; px[p + 1] = c[1]; px[p + 2] = c[2]; px[p + 3] = 255; }
    if (!tx_write_png(f, px, 256, 256)) { cm_notify(L"Could not write " + mw_w(f)); return; }
    tx_set(i, f);
}

// ---- character list (same names and order as the Characters page, every form on its own row) ----
static void mt_fill_rows() {
    mt_rows.clear();
    std::vector<int> all; std::set<int> seen;
    int last = (int)re_cells.size() - 1;
    for (int i = 0; i < last; i++) for (int s : re_cells[i]) if (s >= 0 && seen.insert(s).second) all.push_back(s);
    for (auto& c : re_chars) if (seen.insert(c.sysid).second) all.push_back(c.sysid);
    std::wstring f = mt_filter;
    std::transform(f.begin(), f.end(), f.begin(), ::towlower);
    for (int g = 0; g < 2; g++) {
        bool any = false;
        for (int s : all) {
            if (!re_find(s) && roster::group_vanilla(s) < 0) continue;
            if ((re_find(s) || rv_in_mod(s) || mt_has(s)) != (g == 0)) continue;
            if (!f.empty()) { std::wstring n = mw_w(re_label(s)); std::transform(n.begin(), n.end(), n.begin(), ::towlower); if (n.find(f) == std::wstring::npos) continue; }
            if (!any) { mt_rows.push_back(-10 - g); any = true; }
            mt_rows.push_back(s);
        }
    }
}
static int mt_row_h(int r) { return mt_rows[r] <= -10 ? 30 : 44; }
static int mt_row_y(int r) { int y = 4; for (int i = 0; i < r; i++) y += mt_row_h(i); return y; }
static int mt_total() { return mt_rows.empty() ? 0 : mt_row_y((int)mt_rows.size() - 1) + mt_row_h((int)mt_rows.size() - 1) + 4; }
static void mt_scrollbar() {
    RECT r; GetClientRect(mt_list, &r);
    int total = E(mt_total());
    mt_scroll = std::max(0, std::min(mt_scroll, std::max(0, total - (int)r.bottom)));
    SCROLLINFO si; si.cbSize = sizeof(si); si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS; si.nMin = 0; si.nMax = std::max(0, total - 1); si.nPage = r.bottom; si.nPos = mt_scroll;
    SetScrollInfo(mt_list, SB_VERT, &si, TRUE);
}
static void mt_reveal() {
    RECT r; GetClientRect(mt_list, &r);
    for (int k = 0; k < (int)mt_rows.size(); k++) if (mt_rows[k] == mt_s) {
        int y = E(mt_row_y(k)), h = E(mt_row_h(k));
        if (y < mt_scroll) mt_scroll = y - E(30);
        else if (y + h > mt_scroll + r.bottom) mt_scroll = y + h - r.bottom + E(4);
    }
}
static int mt_hit(int my) {
    int y = (int)((my + mt_scroll) / theme_scale);
    for (int r = 0; r < (int)mt_rows.size(); r++) { int a = mt_row_y(r); if (y >= a && y < a + mt_row_h(r)) return mt_rows[r] <= -10 ? -1 : r; }
    return -1;
}
static void mt_paint_list(HDC dc, RECT cr) {
    FillRect(dc, &cr, theme_b_bg);
    SetBkMode(dc, TRANSPARENT);
    for (int r = 0; r < (int)mt_rows.size(); r++) {
        int y = E(mt_row_y(r)) - mt_scroll, h = E(mt_row_h(r));
        if (y > cr.bottom || y + h < 0) continue;
        int s = mt_rows[r];
        if (s <= -10) { RECT t = {E(10), y + E(8), cr.right - E(8), y + h}; rv_text(dc, s == -10 ? L"In this mod" : L"Game characters", t, THEME_TEXT2, theme_f_normal); continue; }
        bool sel = s == mt_s, hot = r == mt_hot;
        if (sel || hot) rv_round(dc, E(4), y + E(2), cr.right - E(8), h - E(4), E(10), sel ? RV_SELBG : RV_HOVER);
        rv_thumb(dc, s, E(10), y + E(6), E(56), E(32));
        bool ed = mt_has(s);
        RECT t = {E(74), y + E(4), cr.right - E(ed ? 24 : 8), y + E(24)};
        rv_text(dc, mw_w(re_label(s)), t, sel ? RGB(255, 210, 150) : THEME_TEXT, sel ? theme_f_bold : theme_f_normal);
        RECT u = {E(74), y + E(22), cr.right - E(8), y + E(40)};
        rv_text(dc, std::wstring(re_find(s) ? L"New" : L"Original") + (ed ? L"  \x00B7  materials changed" : L""), u, THEME_TEXT2, theme_f_normal);
        if (ed) rv_round(dc, cr.right - E(18), y + E(10), E(8), E(8), E(8), THEME_ACCENT);
    }
}
static void mt_select(int s) {
    mt_s = s;
    SendMessageW(tp_color, CB_RESETCONTENT, 0, 0);
    mt_cols.clear();
    int pick = -1;
    ReChar* fc = s >= 0 ? re_fchar(s) : nullptr;
    for (int j = 0; s >= 0 && j < RE_COLS; j++) {
        MtCol c = mt_col(s, j);
        if (c.st == 1) continue;
        std::wstring n = fc && !fc->cname[j][0].empty() ? mw_w(fc->cname[j][0]) : L"Color " + std::to_wstring(j + 1);
        if (c.st == 2) n += L" (closed pak)"; else if (c.st == 3) n += L" (BT3)";
        SendMessageW(tp_color, CB_ADDSTRING, 0, (LPARAM)n.c_str());
        if (j == mt_j || (pick < 0 && c.st == 0)) pick = (int)mt_cols.size();
        mt_cols.push_back(j);
    }
    if (pick < 0 && !mt_cols.empty()) pick = 0;
    mt_j = pick < 0 ? -1 : mt_cols[pick];
    SendMessageW(tp_color, CB_SETCURSEL, pick, 0);
    mt_load();
    if (s >= 0 && mt_cols.empty()) cm_notify(L"This character has no colors in this mod or the game");
}
static LRESULT CALLBACK mt_list_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
        case WM_PAINT: {
            PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); RECT r; GetClientRect(h, &r);
            HDC md = CreateCompatibleDC(dc); HBITMAP bm = CreateCompatibleBitmap(dc, r.right, r.bottom); HGDIOBJ ob = SelectObject(md, bm);
            mt_paint_list(md, r);
            BitBlt(dc, 0, 0, r.right, r.bottom, md, 0, 0, SRCCOPY);
            SelectObject(md, ob); DeleteObject(bm); DeleteDC(md); EndPaint(h, &ps);
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_MOUSEWHEEL: mt_scroll -= GET_WHEEL_DELTA_WPARAM(w) * E(88) / WHEEL_DELTA; mt_scrollbar(); InvalidateRect(h, nullptr, FALSE); return 0;
        case WM_VSCROLL: {
            SCROLLINFO si; si.cbSize = sizeof(si); si.fMask = SIF_ALL; GetScrollInfo(h, SB_VERT, &si);
            switch (LOWORD(w)) { case SB_LINEUP: mt_scroll -= E(44); break; case SB_LINEDOWN: mt_scroll += E(44); break; case SB_PAGEUP: mt_scroll -= (int)si.nPage; break; case SB_PAGEDOWN: mt_scroll += (int)si.nPage; break; case SB_THUMBTRACK: case SB_THUMBPOSITION: mt_scroll = si.nTrackPos; break; }
            mt_scrollbar(); InvalidateRect(h, nullptr, FALSE); return 0;
        }
        case WM_MOUSEMOVE: {
            int hit = mt_hit(GET_Y_LPARAM(l));
            if (hit != mt_hot) { mt_hot = hit; InvalidateRect(h, nullptr, FALSE); }
            TRACKMOUSEEVENT t = {sizeof(t), TME_LEAVE, h, 0}; TrackMouseEvent(&t);
            return 0;
        }
        case WM_MOUSELEAVE: if (mt_hot >= 0) { mt_hot = -1; InvalidateRect(h, nullptr, FALSE); } return 0;
        case WM_LBUTTONDOWN: { SetFocus(h); int hit = mt_hit(GET_Y_LPARAM(l)); if (hit >= 0 && mt_rows[hit] != mt_s) { mt_select(mt_rows[hit]); InvalidateRect(h, nullptr, FALSE); } return 0; }
        case WM_KEYDOWN: {
            if (w != VK_UP && w != VK_DOWN) break;
            int k = -1;
            for (int r = 0; r < (int)mt_rows.size(); r++) if (mt_rows[r] == mt_s) k = r;
            for (int r = k + (w == VK_DOWN ? 1 : -1); r >= 0 && r < (int)mt_rows.size(); r += w == VK_DOWN ? 1 : -1)
                if (mt_rows[r] > -10) { mt_select(mt_rows[r]); mt_reveal(); mt_scrollbar(); InvalidateRect(h, nullptr, FALSE); break; }
            return 0;
        }
        case WM_GETDLGCODE: return DLGC_WANTARROWS;
    }
    return DefWindowProcW(h, m, w, l);
}

// ---- mod creator hooks ----
static void mt_rebuild() {   // the tab is shown: rows from the roster as it is now
    if (!mt_list || cm_tab != 5) return;
    mt_fill_rows();
    bool found = false;
    for (int r : mt_rows) if (r == mt_s) found = true;
    if (!found) { mt_s = -1; for (int r : mt_rows) if (r > -10) { mt_s = r; break; } }
    mt_select(mt_s);
    mt_reveal(); mt_scrollbar();
    InvalidateRect(mt_list, nullptr, FALSE);
}
static void mt_reset() {   // another mod (or a new one): unsaved edits are dropped and the game shows the files again
    for (auto& e : mt_ed) mt_revert(e);
    mt_ed.clear(); mt_drop.clear();
    mt_s = mt_j = -1; mt_scroll = 0;
    tp_m.clear(); tx_m.clear(); tp_sig = 0; mt_c = MtCol();
}
static void mt_cover(const std::string& rel) {   // an original's folder written now stays content of the mod on the next saves
    std::string u = rel.substr(9);
    size_t a = u.find('/'), b = a == std::string::npos ? a : u.compare(0, 11, "Characters/") ? a : u.find('/', a + 1);
    if (b != std::string::npos) u = u.substr(0, b);
    for (auto& c : cm_content) if (c.top == "Packfile" && (c.rel.empty() || c.rel == u || !u.compare(0, c.rel.size() + 1, c.rel + "/"))) return;
    cm_push(re_mod_root + "/" + re_mod_src + "/Packfile/" + u, u, "Packfile", true);
    cm_fill();
}
static void mt_saved() {   // written in the mod folder: the game already shows it; a new character's colour from outside the mod keeps its edits for the next saves
    if (re_mod_src.empty()) return;
    std::string lr = re_norm(re_mod_root + "/" + re_mod_src) + "/";
    for (size_t i = mt_ed.size(); i-- > 0;) {
        MtEd& e = mt_ed[i];
        MtCol c = mt_col(e.s, e.j);
        if (c.st == 0 && re_find(e.s) && re_norm(c.layers[0]).compare(0, lr.size(), lr)) { if (e.tp_set) e.tp_base = e.tp; for (auto& t : e.tex) e.tex_base[t.first] = t.second; continue; }
        if (c.st == 0 && !re_find(e.s)) mt_cover(c.rel);
        mt_ed.erase(mt_ed.begin() + i);
    }
    mt_sync_drop();
    if (mt_list && cm_tab == 5) mt_load();
    InvalidateRect(mt_list, nullptr, FALSE);
}
static void mt_close() {
    mt_reset();
    mt_list = tp_color = tp_mats = tx_mats = nullptr;
    std::error_code ec;
    std::string pre = "mat_" + std::to_string(GetCurrentProcessId()) + "_";
    for (auto& e : std::filesystem::directory_iterator(std::filesystem::u8path(mt_temp_dir()), ec))
        if (!e.path().filename().u8string().compare(0, pre.size(), pre)) std::filesystem::remove(e.path(), ec);
}
static void mt_tab(int t) { tp_tab = t; mt_enable(); if (t == 1) tx_preview_load(); }
static void mt_command(int id, int code) {
    if (id == IDT_SEARCH) { if (code == EN_CHANGE) { wchar_t t[128] = L""; GetWindowTextW(GetDlgItem(cm, IDT_SEARCH), t, 128); mt_filter = t; mt_fill_rows(); mt_scroll = 0; mt_scrollbar(); InvalidateRect(mt_list, nullptr, FALSE); } return; }
    if (id == IDT_COLOR) { if (code == CBN_SELCHANGE) { int k = (int)SendMessageW(tp_color, CB_GETCURSEL, 0, 0); if (k >= 0 && k < (int)mt_cols.size()) { mt_j = mt_cols[k]; mt_load(); } } return; }
    int k = tp_mat_sel();
    bool mk = k >= 0 && k < (int)tp_m.size();
    if (id == IDT_MODE && code == CBN_SELCHANGE && mk) {   // a ramp made for the other mode means nothing here: start from that mode's default
        uint8_t md = SendDlgItemMessageW(cm, IDT_MODE, CB_GETCURSEL, 0, 0) == 1 ? 1 : 2;
        if (md != tp_m[k].mode) {
            tp_m[k].mode = md;
            if (md == 2) tp_default_ramp(tp_m[k].rgba);
            else for (int i = 0; i < 16; i++) { uint8_t v = (uint8_t)(i < 7 ? 0 : i < 14 ? 24 : 48); tp_m[k].rgba[i * 4] = tp_m[k].rgba[i * 4 + 1] = tp_m[k].rgba[i * 4 + 2] = v; tp_m[k].rgba[i * 4 + 3] = 255; }
            cm_notify(md == 2 ? L"Multiply: 128 keeps the texture, lower darkens, higher brightens" : L"Add: black adds nothing, brighter colors add light");
        }
        tp_changed();
        return;
    }
    if (id == IDT_GLOW && code == CBN_SELCHANGE && mk) {
        int g = (int)SendDlgItemMessageW(cm, IDT_GLOW, CB_GETCURSEL, 0, 0);
        if (g >= 0 && g < 5) { tp_m[k].glow = TP_GLOW[g]; tp_changed(); cm_notify(L"BT3 glow: seen in battle with Graphics \"BT3 glow\" on"); }
        return;
    }
    if (code != BN_CLICKED) return;
    if (id >= IDT_SW0 && id < IDT_SW0 + 16) tp_pick(id - IDT_SW0);
    else if (id == IDT_IMPORT) tp_import("");
    else if (id == IDT_INVERT && mk) { uint8_t r[64]; for (int i = 0; i < 16; i++) memcpy(r + i * 4, tp_m[k].rgba + (15 - i) * 4, 4); memcpy(tp_m[k].rgba, r, 64); tp_changed(); }
    else if (id == IDT_COPYALL && mk) { for (size_t i = 0; i < tp_m.size(); i++) if ((int)i != k) memcpy(tp_m[i].rgba, tp_m[k].rgba, 64); tp_changed(); cm_notify(L"Ramp copied to every material (turn them on in the list)"); }
    else if ((id == IDT_NORIM || id == IDT_NOLIGHT) && mk) { tp_m[k].flags ^= (uint8_t)(id == IDT_NORIM ? 1 : 2); tp_changed(); }
    else if (id == IDT_TAB0 || id == IDT_TAB1) mt_tab(id - IDT_TAB0);
    else if (id == IDT_TIMPORT) { int t = tx_mat_sel(); auto f = re_open_files(L"Texture for this material (256 x 256 or bigger)", L"PNG (*.png)\0*.png\0", false); if (!f.empty()) tx_set(t, f[0]); }
    else if (id == IDT_TRANDOM) tx_flat(tx_mat_sel());
    else if (id == IDT_UNDO) {
        if (MtEd* e = mt_ed_of(mt_s, mt_j)) { mt_revert(*e); e->tp_set = false; e->tex.clear(); }
        mt_tidy(); mt_load(); cm_notify(L"Changes of this color undone");
    }
}
static bool mt_notify(NMHDR* nh, LRESULT* res) {
    if (nh->idFrom != IDT_MATS && nh->idFrom != IDT_TMATS) return false;
    *res = 0;
    if (nh->code == NM_CUSTOMDRAW) { *res = theme_list_draw((NMLVCUSTOMDRAW*)nh, true); return true; }
    if (nh->code != LVN_ITEMCHANGED || tp_loading) return true;
    NMLISTVIEW* nv = (NMLISTVIEW*)nh;
    bool picked = (nv->uNewState & LVIS_SELECTED) && !(nv->uOldState & LVIS_SELECTED);
    bool toggled = (nv->uChanged & LVIF_STATE) && ((nv->uNewState ^ nv->uOldState) & LVIS_STATEIMAGEMASK);
    if (nh->idFrom == IDT_MATS) {
        if (picked) mt_enable();
        if (toggled && nv->iItem >= 0 && nv->iItem < (int)tp_m.size()) {
            bool on = ListView_GetCheckState(tp_mats, nv->iItem) != 0;
            if (on != tp_m[nv->iItem].on) { tp_m[nv->iItem].on = on; tp_changed(); }
        }
    } else {
        if (picked) { tx_preview_load(); mt_enable(); }
        if (toggled && nv->iItem >= 0 && nv->iItem < (int)tx_m.size()) {
            bool on = ListView_GetCheckState(tx_mats, nv->iItem) != 0;
            if (on != (tx_m[nv->iItem].st != 0)) PostMessageW(cm, WM_APP + 7, (WPARAM)nv->iItem, on ? 1 : 0);   // not inside the list's own notification
        }
    }
    return true;
}
static void mt_check(int i, bool on) { if (on) tx_flat(i); else tx_set(i, ""); }
static void mt_drop_files(HDROP hd) {   // a PNG: the selected material's texture (Textures) or its BT3 palette (Shaders)
    UINT n = DragQueryFileW(hd, 0xFFFFFFFF, nullptr, 0);
    wchar_t f[4096];
    if (n != 1 || !DragQueryFileW(hd, 0, f, 4096) || mt_c.st != 0) return;
    std::string p = mw_u8(f), l = re_lowname(p);
    if (l.size() < 5 || l.compare(l.size() - 4, 4, ".png")) { cm_notify(L"Drop one PNG"); return; }
    if (tp_tab == 1) tx_set(tx_mat_sel(), p); else tp_import(p);
}
static bool mt_draw(DRAWITEMSTRUCT* d) {
    int id = (int)d->CtlID;
    if (id >= IDT_SW0 && id < IDT_SW0 + 16) {
        int i = id - IDT_SW0, k = tp_mat_sel();
        bool ok = k >= 0 && k < (int)tp_m.size() && (d->itemState & ODS_DISABLED) == 0;
        const uint8_t* c = ok ? tp_m[k].rgba + i * 4 : nullptr;
        FillRect(d->hDC, &d->rcItem, theme_b_bg);
        rv_round(d->hDC, d->rcItem.left, d->rcItem.top, d->rcItem.right - d->rcItem.left - 1, d->rcItem.bottom - d->rcItem.top - 1, E(6), ok ? RGB(c[0], c[1], c[2]) : THEME_PANEL);
        return true;
    }
    if (id == IDT_TPREV) {
        FillRect(d->hDC, &d->rcItem, theme_b_field);
        if (!tx_prev.empty()) {
            BITMAPINFO bi; memset(&bi, 0, sizeof(bi));
            bi.bmiHeader.biSize = sizeof(bi.bmiHeader); bi.bmiHeader.biWidth = tx_prev_w; bi.bmiHeader.biHeight = -tx_prev_h; bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
            SetStretchBltMode(d->hDC, HALFTONE);
            StretchDIBits(d->hDC, d->rcItem.left, d->rcItem.top, d->rcItem.right - d->rcItem.left, d->rcItem.bottom - d->rcItem.top, 0, 0, tx_prev_w, tx_prev_h, tx_prev.data(), &bi, DIB_RGB_COLORS, SRCCOPY);
        } else {
            RECT r = d->rcItem;
            rv_text(d->hDC, L"Original texture", r, THEME_TEXT2, theme_f_normal, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        theme_frame(d->hDC, d->rcItem);
        return true;
    }
    if (id == IDT_TAB0 || id == IDT_TAB1) {   // same look as the General / Labels tabs
        HDC dc = d->hDC; RECT r = d->rcItem;
        bool on = tp_tab == id - IDT_TAB0, hot = d->hwndItem == theme_hot;
        FillRect(dc, &r, theme_b_bg);
        SetBkMode(dc, TRANSPARENT);
        wchar_t t[64] = L""; GetWindowTextW(d->hwndItem, t, 64);
        rv_text(dc, t, r, on || hot ? THEME_TEXT : THEME_TEXT2, on ? theme_f_bold : theme_f_normal, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        if (on) rv_round(dc, r.left + E(10), r.bottom - E(3), r.right - r.left - E(20), E(3), E(3), THEME_ACCENT);
        return true;
    }
    return false;
}
static void mt_paint(HDC dc) {
    SetBkMode(dc, TRANSPARENT);
    theme_frame_e(dc, 183, 51, 262, 650);
    if (mt_s < 0) { RECT t = {E(MT_X), E(16), E(1264), E(60)}; rv_text(dc, L"Choose a character from the list", t, THEME_TEXT2, theme_f_normal); return; }
    rv_thumb(dc, mt_s, E(MT_X), E(16), E(80), E(46));
    RECT t = {E(MT_X + 96), E(14), E(1050), E(42)}, u = {E(MT_X + 96), E(42), E(1050), E(62)};
    rv_text(dc, mw_w(re_label(mt_s)), t, THEME_TEXT, theme_f_title);
    rv_text(dc, re_find(mt_s) ? L"New character of this mod" : L"Game character  \x00B7  your changes are saved in this mod", u, THEME_TEXT2, theme_f_normal);
    HPEN line = CreatePen(PS_SOLID, 1, THEME_BORDER); HGDIOBJ op = SelectObject(dc, line);
    MoveToEx(dc, E(MT_X), E(112), nullptr); LineTo(dc, E(1264), E(112));
    SelectObject(dc, op); DeleteObject(line);
    if (mt_c.st != 0 || !tp_sig) return;
    theme_frame_e(dc, MT_X - 1, 123, 362, 534);
    if (tp_tab == 0) {
        int k = tp_mat_sel();
        bool mk = k >= 0 && k < (int)tp_m.size();
        RECT a = {E(MT_R), E(122), E(1264), E(146)};
        rv_text(dc, mk ? L"Ramp of material " + std::to_wstring(tp_m[k].mat) : std::wstring(L"Ramp"), a, THEME_TEXT, theme_f_bold);
        RECT b = {E(MT_R), E(122), E(1258), E(146)};
        rv_text(dc, L"shadow \x2192 light", b, THEME_TEXT2, theme_f_normal, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        RECT c = {E(MT_R), E(362), E(1264), E(386)};
        rv_text(dc, L"Checked = ramp, unchecked = automatic look", c, THEME_TEXT2, theme_f_normal);
    } else {
        RECT c = {E(MT_R), E(434), E(1264), E(458)};
        rv_text(dc, L"Checked = own texture  \x00B7  drop a PNG to set it", c, THEME_TEXT2, theme_f_normal);
    }
}
static void mt_controls(int H) {   // called by the mod creator while it builds page 5 (absolute positions)
    static bool reg = false;
    if (!reg) {
        WNDCLASSW wc; memset(&wc, 0, sizeof(wc));
        wc.hInstance = GetModuleHandle(nullptr); wc.hCursor = LoadCursor(nullptr, IDC_ARROW); wc.hbrBackground = theme_b_bg;
        wc.lpfnWndProc = mt_list_proc; wc.lpszClassName = L"TTTMatList"; RegisterClassW(&wc);
        reg = true;
    }
    cm_ctl(L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP | WS_BORDER, 184, 16, 260, 28, IDT_SEARCH);
    SendMessageW(GetDlgItem(cm, IDT_SEARCH), EM_SETCUEBANNER, TRUE, (LPARAM)L"Search");
    mt_list = CreateWindowExW(0, L"TTTMatList", L"", WS_CHILD | WS_VSCROLL | WS_TABSTOP, E(184), E(52), E(260), E(H - 72), cm, (HMENU)(INT_PTR)IDT_LIST, GetModuleHandle(nullptr), nullptr);
    theme_control(mt_list);
    cm_page[5].push_back(mt_list);
    tp_color = cm_ctl(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, 1064, 22, 200, 300, IDT_COLOR);
    theme_control(tp_color, L"DarkMode_CFD");
    cm_ctl(L"BUTTON", L"Shaders", BS_OWNERDRAW | WS_TABSTOP, MT_X, 74, 110, 32, IDT_TAB0);
    cm_ctl(L"BUTTON", L"Textures", BS_OWNERDRAW | WS_TABSTOP, MT_X + 114, 74, 110, 32, IDT_TAB1);
    cm_ctl(L"BUTTON", L"Undo changes", BS_OWNERDRAW | WS_TABSTOP, 1136, 76, 128, 30, IDT_UNDO);
    LVCOLUMNW c; memset(&c, 0, sizeof(c)); c.mask = LVCF_WIDTH; c.cx = E(356) - GetSystemMetrics(SM_CXVSCROLL);
    for (int id : {IDT_MATS, IDT_TMATS}) {
        HWND lv = cm_ctl(WC_LISTVIEWW, L"", LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOCOLUMNHEADER | WS_TABSTOP, MT_X, 124, 360, 532, id);
        ListView_SetExtendedListViewStyle(lv, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_CHECKBOXES);
        theme_list(lv);
        SendMessageW(lv, LVM_INSERTCOLUMNW, 0, (LPARAM)&c);
        (id == IDT_MATS ? tp_mats : tx_mats) = lv;
    }
    for (int i = 0; i < 16; i++) cm_ctl(L"BUTTON", L"", BS_OWNERDRAW, MT_R + 26 * i, 152, 24, 32, IDT_SW0 + i);
    cm_ctl(L"BUTTON", L"Import BT3 palette...", BS_OWNERDRAW | WS_TABSTOP, MT_R, 198, 200, 30, IDT_IMPORT);
    cm_ctl(L"BUTTON", L"Invert", BS_OWNERDRAW | WS_TABSTOP, MT_R + 208, 198, 100, 30, IDT_INVERT);
    cm_ctl(L"BUTTON", L"Copy to all", BS_OWNERDRAW | WS_TABSTOP, MT_R + 316, 198, 108, 30, IDT_COPYALL);
    HWND md = cm_ctl(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, MT_R, 244, 200, 300, IDT_MODE);
    SendMessageW(md, CB_ADDSTRING, 0, (LPARAM)L"Multiply (128 = texture)");
    SendMessageW(md, CB_ADDSTRING, 0, (LPARAM)L"Add (BT3)");
    theme_control(md, L"DarkMode_CFD");
    HWND gc = cm_ctl(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, MT_R + 208, 244, 216, 300, IDT_GLOW);
    for (const wchar_t* g : {L"Glow: off", L"Glow: low", L"Glow: medium", L"Glow: high", L"Glow: max"}) SendMessageW(gc, CB_ADDSTRING, 0, (LPARAM)g);
    theme_control(gc, L"DarkMode_CFD");
    theme_switch.insert(cm_ctl(L"BUTTON", L"No rim light", BS_OWNERDRAW | WS_TABSTOP, MT_R, 290, 200, 26, IDT_NORIM));
    theme_switch.insert(cm_ctl(L"BUTTON", L"No map or effects light", BS_OWNERDRAW | WS_TABSTOP, MT_R, 322, 260, 26, IDT_NOLIGHT));
    cm_ctl(L"STATIC", L"", SS_OWNERDRAW, MT_R, 124, 256, 256, IDT_TPREV);
    cm_ctl(L"BUTTON", L"Import texture...", BS_OWNERDRAW | WS_TABSTOP, MT_R, 392, 200, 30, IDT_TIMPORT);
    cm_ctl(L"BUTTON", L"New flat color", BS_OWNERDRAW | WS_TABSTOP, MT_R + 208, 392, 216, 30, IDT_TRANDOM);
}
