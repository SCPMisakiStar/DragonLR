#pragma once
// Supports page of the mod creator: the game's extra characters and the mod's own, as Packfile/Extra_Characters/0x<id>_<name> (folder
// or pak); a new one takes a BT3 id (0x100..0x12B) or a new id (0x12C on), the id the blast param calls. The disc serves them by id
#include "disc/bt3.h"
enum { IDU_NEW = 3600, IDU_UNDO, IDU_LIST, IDU_SEARCH, IDU_FILES, IDU_ID, IDU_NAME, IDU_LAST };
struct SpItem { int id = 0; std::string name, src; bool pak = false, saved = false, bt3 = false; };
struct SpThumb { HBITMAP b = nullptr; int w = 0, h = 0; };
static std::vector<SpItem> sp_items;
static std::vector<int> sp_rows, sp_ids;   // list rows: id or -10 - group; ID box entries
static std::map<int, std::string> sp_callers, sp_others, sp_other_names;   // id -> characters of the installed mods that call it; id -> another mod with it
static std::map<std::string, SpThumb> sp_thumbs;
static std::wstring sp_filter;
static HWND sp_list = nullptr;
static int sp_sel = -1, sp_scroll = 0, sp_hot = -1;
static bool sp_filling = false, sp_scanned = false;
static const int SP_FIRST = 0x100, SP_END = 0x12C, SP_X = 640, SP_LW = 440;
static const int SP_GAME[13] = {0x100, 0x103, 0x104, 0x107, 0x108, 0x109, 0x10B, 0x110, 0x111, 0x112, 0x119, 0x11A, 0x11C};   // Extra_Characters/00.. of the game
static const char* SP_NAMES[SP_END - SP_FIRST] = {
    "Goku SS3 Dragon", "GT Goku SS4 Dragon", "Pan Giru", "Gotenks SS Ghost", "Super Buu Gohan Ghost", "Pilaf Robots 1", "Pilaf Robots 2",
    "Small Rock", "Big Rock", "Guldo Trunk", "General Trunk", "Gohan SS2 Goku", "Tao Grenade", "Satan Gift", "General Missile",
    "Pilaf Missile", "Android 16 Hand 1", "Android 16 Hand 2", "Chocolate", "Babidi Yakon", "Babidi Pui Pui", "King Piccolo Drum",
    "Arale Gatchan", "General Helicopter", "Devilman Trident", "Cell Bomb 1", "Cell Bomb 2", "Spopovich Yamu", "GT Goku Dragon",
    "Chi-Chi Helmet", "GT Goku SS3 Dragon", "Kid Goku Oozaru", "Shenron", "Porunga", "Dragon Ball 1", "Dragon Ball 2", "Dragon Ball 3",
    "Dragon Ball 4", "Dragon Ball 5", "Dragon Ball 6", "Dragon Ball 7", "Shenron GT", "Dragon Balls", "Dragon Balls GT"};
static int sp_game_k(int id) { for (int k = 0; k < 13; k++) if (SP_GAME[k] == id) return k; return -1; }
static std::wstring sp_hex(int id) { wchar_t b[16]; swprintf(b, 16, L"0x%X", id); return b; }
static SpItem* sp_item(int id) { for (auto& s : sp_items) if (s.id == id) return &s; return nullptr; }
static std::string sp_clean(const std::string& s) {
    std::string o;
    for (char ch : s) { unsigned char u = (unsigned char)ch; o += isalnum(u) || ch == '-' ? ch : '_'; }
    while (!o.empty() && o.back() == '_') o.pop_back();
    size_t i = 0; while (i < o.size() && o[i] == '_') i++;
    return o.substr(i);
}
static std::wstring sp_name(int id) {
    if (SpItem* s = sp_item(id)) if (id >= SP_END) return s->name.empty() ? L"New support" : mw_w(s->name);
    return id >= SP_FIRST && id < SP_END ? mw_w(SP_NAMES[id - SP_FIRST]) : L"New support";
}
static int sp_state(int id) { SpItem* s = sp_item(id); return !s ? (sp_game_k(id) >= 0 ? 1 : 0) : s->src.empty() ? 0 : s->saved ? 2 : 3; }   // 0 no files, 1 game, 2 this mod, 3 new (not saved)
static std::wstring sp_sub(int id) {
    SpItem* s = sp_item(id);
    std::wstring t = !s ? L"Game" : sp_game_k(id) >= 0 ? L"Replaced by this mod" : id < SP_END ? L"BT3 id" : L"New id";
    if (s && s->src.empty()) t += L"  \x00B7  no files";
    auto c = sp_callers.find(id);
    if (c != sp_callers.end()) t += L"  \x00B7  " + mw_w(c->second);
    return t;
}
static std::string sp_game_dir(int id) {
    int k = sp_game_k(id);
    if (k < 0) return "";
    std::error_code ec;
    char pre[4]; snprintf(pre, sizeof pre, "%02d_", k);
    for (auto& e : std::filesystem::directory_iterator(std::filesystem::u8path(psp_assets_dir() + "/Packfile/Extra_Characters"), ec))
        if (e.path().filename().u8string().compare(0, 3, pre) == 0) return e.path().u8string();
    return "";
}
static std::string sp_src(int id) { SpItem* s = sp_item(id); return s ? s->src : sp_game_dir(id); }

// ---------------- texture of a support: TTT atlas (011 PNG), BT3 the largest image of entry 11 ----------------
static bool sp_bt3_file(const std::string& p) {
    uint8_t h[16];
    FILE* f = mods_fopen(p, "rb");
    if (!f) return false;
    bool ok = fread(h, 1, 16, f) == 16 && bt3::is_p(h, 16);
    fclose(f);
    return ok;
}
static bool sp_texture(const std::string& src, int* w, int* h, std::vector<uint32_t>& px) {
    std::error_code ec;
    auto p = std::filesystem::u8path(src);
    if (std::filesystem::is_directory(p, ec)) {
        std::string dbt;
        for (auto& e : std::filesystem::directory_iterator(p, ec)) {
            std::string n = e.path().filename().u8string(), l = n;
            for (auto& ch : l) ch = (char)tolower((unsigned char)ch);
            if (l.compare(0, 4, "011_") || l.compare(0, 17, "011_textures_dmg.") == 0) continue;
            if (!e.is_directory(ec) && l.size() > 4 && !l.compare(l.size() - 4, 4, ".png")) return re_png(e.path().u8string(), w, h, px);
            if (e.is_directory(ec)) dbt = e.path().u8string();
        }
        if (dbt.empty()) return false;
        int best = 0;
        for (auto& e : std::filesystem::directory_iterator(std::filesystem::u8path(dbt), ec)) {
            int a = 0, b = 0; std::vector<uint32_t> q;
            if (re_png(e.path().u8string(), &a, &b, q) && a * b > best) { best = a * b; *w = a; *h = b; px.swap(q); }
        }
        return best > 0;
    }
    if (!sp_bt3_file(src)) return false;
    bt3::File f;
    if (!cm_read(src, f.d)) return false;
    const uint8_t* t; uint32_t n;
    if (!f.entry(11, &t, &n) || n < 0x20) return false;
    int best = -1, area = 0;
    for (int k = 0; k < (int)bt3::u32(t) && k < 256; k++) { int a = 0, b = 0; if (bt3::tex_size(t, n, k, &a, &b) && a * b > area) { area = a * b; best = k; } }
    return best >= 0 && bt3::texture(t, n, best, w, h, px);
}
static const SpThumb* sp_thumb(const std::string& src) {
    if (src.empty()) return nullptr;
    auto it = sp_thumbs.find(src);
    if (it != sp_thumbs.end()) return it->second.b ? &it->second : nullptr;
    SpThumb& t = sp_thumbs[src];
    int w = 0, h = 0; std::vector<uint32_t> px;
    if (!sp_texture(src, &w, &h, px) || w <= 0 || h <= 0 || px.size() < (size_t)w * h) return nullptr;
    uint32_t amax = 0;
    for (uint32_t c : px) amax = std::max(amax, c >> 24);
    BITMAPINFO bi; memset(&bi, 0, sizeof bi);
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER); bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = -h; bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HBITMAP b = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!b || !bits) return nullptr;
    uint32_t* o = (uint32_t*)bits;
    int br = GetRValue(THEME_FIELD), bg = GetGValue(THEME_FIELD), bb = GetBValue(THEME_FIELD);
    for (size_t i = 0; i < (size_t)w * h; i++) {
        uint32_t c = px[i];
        int a = (int)(c >> 24); if (amax <= 0x80) a = std::min(255, a * 2);
        int r = (int)(c & 255), g = (int)(c >> 8 & 255), bl = (int)(c >> 16 & 255);
        r = (r * a + br * (255 - a)) / 255; g = (g * a + bg * (255 - a)) / 255; bl = (bl * a + bb * (255 - a)) / 255;
        o[i] = (uint32_t)bl | (uint32_t)g << 8 | (uint32_t)r << 16;
    }
    t.b = b; t.w = w; t.h = h;
    return &t;
}
static void sp_thumbs_drop() { for (auto& kv : sp_thumbs) if (kv.second.b) DeleteObject(kv.second.b); sp_thumbs.clear(); }
static void sp_draw_thumb(HDC dc, int id, int x, int y, int w, int h) {
    rv_round(dc, x, y, w, h, E(8), THEME_FIELD);
    const SpThumb* t = sp_thumb(sp_src(id));
    if (!t) { RECT r = {x, y, x + w, y + h}; rv_text(dc, sp_hex(id), r, THEME_TEXT2, theme_f_normal, DT_CENTER | DT_VCENTER | DT_SINGLELINE); return; }
    int dw = w - E(4), dh = dw * t->h / t->w;
    if (dh > h - E(4)) { dh = h - E(4); dw = dh * t->w / t->h; }
    HDC im = CreateCompatibleDC(dc); HGDIOBJ o = SelectObject(im, t->b);
    SetStretchBltMode(dc, HALFTONE);
    StretchBlt(dc, x + (w - dw) / 2, y + (h - dh) / 2, dw, dh, im, 0, 0, t->w, t->h, SRCCOPY);
    SelectObject(im, o); DeleteDC(im);
}

// characters of the installed mods whose blast param calls an extra character id (color_1, one or two folder levels)
static std::string sp_base_name(const std::string& p, bool pak);
static void sp_scan() {
    sp_scanned = true;
    sp_callers.clear(); sp_others.clear(); sp_other_names.clear();
    std::error_code ec;
    auto blast = [&](const std::filesystem::path& ch, const std::string& who) {
        std::vector<uint8_t> d;
        if (!cm_read((ch / "color_1" / "1_p" / "023_blast_param.dat").u8string(), d) || d.size() < 0x214) return false;
        for (int t = 0; t < 6; t++) {
            int k = (int)(int16_t)(d[0x208 + 2 * t] | d[0x209 + 2 * t] << 8);
            if (k < 0x100) continue;
            std::string& s = sp_callers[k];
            if ((", " + s + ",").find(", " + who + ",") == std::string::npos) s += (s.empty() ? "" : ", ") + who;
        }
        return true;
    };
    for (auto& m : std::filesystem::directory_iterator(std::filesystem::u8path(mods_root_global), ec)) {
        if (!m.is_directory(ec)) continue;
        std::string mod = m.path().filename().u8string();
        for (auto& c : std::filesystem::directory_iterator(m.path() / "Packfile" / "Characters", ec)) {
            if (!c.is_directory(ec)) continue;
            std::string who = c.path().filename().u8string();
            for (auto& ch : who) if (ch == '_') ch = ' ';
            if (blast(c.path(), who)) continue;
            for (auto& f : std::filesystem::directory_iterator(c.path(), ec)) if (f.is_directory(ec)) blast(f.path(), who);
        }
        if (mod == re_mod_src) continue;
        for (auto& e : std::filesystem::directory_iterator(m.path() / "Packfile" / "Extra_Characters", ec)) {
            std::string n = e.path().filename().u8string();
            int id = 0;
            if (n.size() > 2 && n[0] == '0' && (n[1] == 'x' || n[1] == 'X') && sscanf(n.c_str() + 2, "%x", &id) == 1 && id >= 0x100) {
                std::string low = n; for (auto& ch : low) ch = (char)tolower((unsigned char)ch);
                sp_others[id] = mod;
                sp_other_names[id] = sp_base_name(n, low.size() > 4 && !low.compare(low.size() - 4, 4, ".pak"));
            }
        }
    }
}
static bool sp_free(int id, int self) { return id != self && !sp_item(id) && sp_game_k(id) < 0; }
static int sp_new_id() { int id = SP_END; while (sp_item(id) || sp_others.count(id)) id++; return id; }
static void sp_fill() {
    sp_rows.clear();
    std::wstring f = sp_filter;
    std::transform(f.begin(), f.end(), f.begin(), ::towlower);
    auto pass = [&](int id) {
        if (f.empty()) return true;
        std::wstring n = sp_hex(id) + L" " + sp_name(id) + L" " + sp_sub(id);
        std::transform(n.begin(), n.end(), n.begin(), ::towlower);
        return n.find(f) != std::wstring::npos;
    };
    bool any = false;
    for (auto& s : sp_items) if (pass(s.id)) { if (!any) { sp_rows.push_back(-10); any = true; } sp_rows.push_back(s.id); }
    any = false;
    for (int id : SP_GAME) if (!sp_item(id) && pass(id)) { if (!any) { sp_rows.push_back(-11); any = true; } sp_rows.push_back(id); }
}
static int sp_row_h(int r) { return sp_rows[r] <= -10 ? 30 : 44; }
static int sp_row_y(int r) { int y = 4; for (int i = 0; i < r; i++) y += sp_row_h(i); return y; }
static int sp_total() { return sp_rows.empty() ? 0 : sp_row_y((int)sp_rows.size() - 1) + sp_row_h((int)sp_rows.size() - 1) + 4; }
static void sp_paint_list(HDC dc, RECT cr) {
    FillRect(dc, &cr, theme_b_bg);
    SetBkMode(dc, TRANSPARENT);
    for (int r = 0; r < (int)sp_rows.size(); r++) {
        int y = E(sp_row_y(r)) - sp_scroll, h = E(sp_row_h(r));
        if (y > cr.bottom || y + h < 0) continue;
        int id = sp_rows[r];
        if (id <= -10) { RECT t = {E(10), y + E(8), cr.right - E(8), y + h}; rv_text(dc, id == -10 ? L"In this mod" : L"Game supports", t, THEME_TEXT2, theme_f_normal); continue; }
        bool sel = id == sp_sel, hot = r == sp_hot;
        if (sel || hot) rv_round(dc, E(4), y + E(2), cr.right - E(8), h - E(4), E(10), sel ? RV_SELBG : RV_HOVER);
        sp_draw_thumb(dc, id, E(10), y + E(6), E(56), E(32));
        RECT t = {E(74), y + E(4), cr.right - E(64), y + E(24)};
        rv_text(dc, sp_name(id), t, sel ? RGB(255, 210, 150) : THEME_TEXT, sel ? theme_f_bold : theme_f_normal);
        RECT k = {cr.right - E(62), y + E(4), cr.right - E(10), y + E(24)};
        rv_text(dc, sp_hex(id), k, THEME_TEXT2, theme_f_normal, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        RECT u = {E(74), y + E(22), cr.right - E(10), y + E(40)};
        rv_text(dc, sp_sub(id), u, THEME_TEXT2, theme_f_normal);
    }
}
static void sp_scrollbar() {
    RECT r; GetClientRect(sp_list, &r);
    int total = E(sp_total());
    sp_scroll = std::max(0, std::min(sp_scroll, std::max(0, total - (int)r.bottom)));
    SCROLLINFO si; si.cbSize = sizeof(si); si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS; si.nMin = 0; si.nMax = std::max(0, total - 1); si.nPage = r.bottom; si.nPos = sp_scroll;
    SetScrollInfo(sp_list, SB_VERT, &si, TRUE);
}
static void sp_reveal() {
    RECT r; GetClientRect(sp_list, &r);
    for (int k = 0; k < (int)sp_rows.size(); k++) if (sp_rows[k] == sp_sel) {
        int y = E(sp_row_y(k)), h = E(sp_row_h(k));
        if (y < sp_scroll) sp_scroll = y - E(30);
        else if (y + h > sp_scroll + r.bottom) sp_scroll = y + h - r.bottom + E(4);
    }
}
static int sp_hit(int my) {
    int y = (int)((my + sp_scroll) / theme_scale);
    for (int r = 0; r < (int)sp_rows.size(); r++) { int a = sp_row_y(r); if (y >= a && y < a + sp_row_h(r)) return sp_rows[r] <= -10 ? -1 : r; }
    return -1;
}
static void sp_rebuild();
static void sp_select(int id) { sp_sel = id; sp_rebuild(); sp_reveal(); sp_scrollbar(); InvalidateRect(sp_list, nullptr, FALSE); }
static LRESULT CALLBACK sp_list_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
        case WM_PAINT: {
            PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); RECT r; GetClientRect(h, &r);
            HDC md = CreateCompatibleDC(dc); HBITMAP bm = CreateCompatibleBitmap(dc, r.right, r.bottom); HGDIOBJ ob = SelectObject(md, bm);
            sp_paint_list(md, r);
            BitBlt(dc, 0, 0, r.right, r.bottom, md, 0, 0, SRCCOPY);
            SelectObject(md, ob); DeleteObject(bm); DeleteDC(md); EndPaint(h, &ps);
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_MOUSEWHEEL: sp_scroll -= GET_WHEEL_DELTA_WPARAM(w) * E(88) / WHEEL_DELTA; sp_scrollbar(); InvalidateRect(h, nullptr, FALSE); return 0;
        case WM_VSCROLL: {
            SCROLLINFO si; si.cbSize = sizeof(si); si.fMask = SIF_ALL; GetScrollInfo(h, SB_VERT, &si);
            switch (LOWORD(w)) { case SB_LINEUP: sp_scroll -= E(44); break; case SB_LINEDOWN: sp_scroll += E(44); break; case SB_PAGEUP: sp_scroll -= (int)si.nPage; break; case SB_PAGEDOWN: sp_scroll += (int)si.nPage; break; case SB_THUMBTRACK: case SB_THUMBPOSITION: sp_scroll = si.nTrackPos; break; }
            sp_scrollbar(); InvalidateRect(h, nullptr, FALSE); return 0;
        }
        case WM_MOUSEMOVE: {
            int hit = sp_hit(GET_Y_LPARAM(l));
            if (hit != sp_hot) { sp_hot = hit; InvalidateRect(h, nullptr, FALSE); }
            TRACKMOUSEEVENT t = {sizeof(t), TME_LEAVE, h, 0}; TrackMouseEvent(&t);
            return 0;
        }
        case WM_MOUSELEAVE: if (sp_hot >= 0) { sp_hot = -1; InvalidateRect(h, nullptr, FALSE); } return 0;
        case WM_LBUTTONDOWN: { SetFocus(h); int hit = sp_hit(GET_Y_LPARAM(l)); if (hit >= 0) sp_select(sp_rows[hit]); return 0; }
        case WM_KEYDOWN: {
            if (w != VK_UP && w != VK_DOWN) break;
            int k = -1;
            for (int r = 0; r < (int)sp_rows.size(); r++) if (sp_rows[r] == sp_sel) k = r;
            for (int r = k + (w == VK_DOWN ? 1 : -1); r >= 0 && r < (int)sp_rows.size(); r += w == VK_DOWN ? 1 : -1)
                if (sp_rows[r] > -10) { sp_select(sp_rows[r]); break; }
            return 0;
        }
        case WM_GETDLGCODE: return DLGC_WANTARROWS;
    }
    return DefWindowProcW(h, m, w, l);
}
// right column rows from y 136, 42 high: ID (a support of this mod that is not the game's), Name (new id), Files
static int sp_row_ids(int k) { SpItem* s = sp_item(sp_sel); bool idr = s && sp_game_k(sp_sel) < 0, nm = s && sp_sel >= SP_END; return k == 0 ? (idr ? 0 : -1) : k == 1 ? (nm ? (int)idr : -1) : (int)idr + (int)nm; }
static void sp_place(int id, int row, int w) { MoveWindow(GetDlgItem(cm, id), E(SP_X + 150), E(136 + 42 * row + 7), E(w), E(id == IDU_ID ? 400 : 28), TRUE); }
static void sp_fill_ids() {
    HWND cb = GetDlgItem(cm, IDU_ID);
    SendMessageW(cb, CB_RESETCONTENT, 0, 0);
    sp_ids.clear();
    for (int id = SP_FIRST; id < SP_END; id++) {
        if (id != sp_sel && !sp_free(id, sp_sel)) continue;
        std::wstring t = sp_hex(id) + L"  " + mw_w(SP_NAMES[id - SP_FIRST]);
        auto c = sp_callers.find(id);
        if (c != sp_callers.end()) t += L"  \x00B7  " + mw_w(c->second);
        sp_ids.push_back(id); SendMessageW(cb, CB_ADDSTRING, 0, (LPARAM)t.c_str());
    }
    int nw = sp_sel >= SP_END ? sp_sel : sp_new_id();
    sp_ids.push_back(nw); SendMessageW(cb, CB_ADDSTRING, 0, (LPARAM)(sp_hex(nw) + L"  New id").c_str());
    for (size_t i = 0; i < sp_ids.size(); i++) if (sp_ids[i] == sp_sel) SendMessageW(cb, CB_SETCURSEL, i, 0);
}
static void sp_rebuild() {
    if (!cm || !sp_list) return;
    sp_filling = true;
    sp_fill();
    bool on = cm_tab == 3, has = sp_sel >= 0;
    SpItem* s = sp_item(sp_sel);
    int ri = sp_row_ids(0), rn = sp_row_ids(1), rf = sp_row_ids(2);
    ShowWindow(GetDlgItem(cm, IDU_ID), on && ri >= 0 ? SW_SHOW : SW_HIDE);
    ShowWindow(GetDlgItem(cm, IDU_NAME), on && rn >= 0 ? SW_SHOW : SW_HIDE);
    ShowWindow(GetDlgItem(cm, IDU_FILES), on && has ? SW_SHOW : SW_HIDE);
    ShowWindow(GetDlgItem(cm, IDU_UNDO), on && s ? SW_SHOW : SW_HIDE);
    if (ri >= 0) { sp_place(IDU_ID, ri, 420); sp_fill_ids(); }
    if (rn >= 0) { sp_place(IDU_NAME, rn, 300); SetWindowTextW(GetDlgItem(cm, IDU_NAME), s->name.empty() ? L"" : mw_w(s->name).c_str()); }
    if (has) sp_place(IDU_FILES, rf, 180);
    HWND fb = GetDlgItem(cm, IDU_FILES);
    int st = has ? sp_state(sp_sel) : 0;
    theme_primary.erase(fb); theme_modded.erase(fb); theme_exists.erase(fb);
    if (st == 1) theme_exists.insert(fb);
    if (st == 2) { theme_primary.insert(fb); theme_modded.insert(fb); }
    if (st == 3) theme_primary.insert(fb);
    SetWindowTextW(fb, st == 0 ? L"Choose files" : L"Change files");
    sp_filling = false;
    sp_scrollbar();
    InvalidateRect(fb, nullptr, TRUE);
    InvalidateRect(sp_list, nullptr, FALSE);
    InvalidateRect(cm, nullptr, TRUE);
}
static std::string sp_base_name(const std::string& p, bool pak) {
    std::string n = std::filesystem::u8path(p).filename().u8string();
    if (pak && n.size() > 4) n.resize(n.size() - 4);
    if (n.size() > 2 && n[0] == '0' && (n[1] == 'x' || n[1] == 'X')) { size_t u = n.find('_'); n = u == std::string::npos ? "" : n.substr(u + 1); }
    size_t i = 0; while (i < n.size() && isdigit((unsigned char)n[i])) i++;
    if (i && i < n.size() && n[i] == '_') n = n.substr(i + 1);
    if (!n.compare(0, 8, "ex_char_")) n = n.substr(8);
    for (auto& ch : n) if (ch == '_') ch = ' ';
    return n;
}
static int sp_default_id() {   // a new support: the first free BT3 id an installed character calls, else the first free BT3 id, else a new id
    for (auto& c : sp_callers) if (c.first >= SP_FIRST && c.first < SP_END && sp_free(c.first, -1)) return c.first;
    for (int id = SP_FIRST; id < SP_END; id++) if (sp_free(id, -1)) return id;
    return sp_new_id();
}
static int sp_add() {
    if (!sp_scanned) sp_scan();
    SpItem n; n.id = sp_default_id();
    sp_items.push_back(n);
    std::sort(sp_items.begin(), sp_items.end(), [](const SpItem& a, const SpItem& b) { return a.id < b.id; });
    return n.id;
}
static bool sp_set_files(int id, const std::string& p) {
    std::error_code ec;
    bool dir = std::filesystem::is_directory(std::filesystem::u8path(p), ec);
    std::string low = p; for (auto& ch : low) ch = (char)tolower((unsigned char)ch);
    bool pak = !dir && low.size() > 4 && !low.compare(low.size() - 4, 4, ".pak");
    if (!dir && !pak) { cm_notify(L"A support is an extra character folder or a .pak"); return false; }
    SpItem* s = sp_item(id);
    if (!s) { SpItem n; n.id = id; sp_items.push_back(n); std::sort(sp_items.begin(), sp_items.end(), [](const SpItem& a, const SpItem& b) { return a.id < b.id; }); s = sp_item(id); }
    s->src = p; s->pak = pak; s->saved = false; s->bt3 = pak && sp_bt3_file(p);
    if (id >= SP_END && s->name.empty()) s->name = sp_base_name(p, pak);
    cm_notify(s->bt3 ? L"BT3 support file: the game cannot use BT3 supports yet, only TTT ones" : L"");
    return true;
}
static std::string sp_pick() {
    int k = re_menu_pick({L"Folder...", L".pak file..."});
    if (k == 0) return re_open_folder(L"Extra character folder");
    if (k == 1) { auto f = re_open_files(L"Extra character pak", L"Pak (*.pak)\0*.pak\0", false); if (!f.empty()) return f[0]; }
    return "";
}
static void sp_drop_files(HDROP hd) {
    wchar_t f[4096];
    if (!DragQueryFileW(hd, 0, f, 4096)) return;
    int id = sp_sel >= 0 ? sp_sel : sp_add();
    if (sp_set_files(id, mw_u8(f))) sp_select(id);
}
static void sp_command(int id, int code) {
    if (sp_filling) return;
    if (id == IDU_SEARCH) { if (code == EN_CHANGE) { wchar_t t[128] = L""; GetWindowTextW(GetDlgItem(cm, IDU_SEARCH), t, 128); sp_filter = t; sp_scroll = 0; sp_rebuild(); } return; }
    if (id == IDU_NEW) { sp_select(sp_add()); return; }
    if (sp_sel < 0) return;
    if (id == IDU_UNDO) {
        for (size_t i = 0; i < sp_items.size(); i++) if (sp_items[i].id == sp_sel) { sp_items.erase(sp_items.begin() + i); break; }
        sp_select(sp_game_k(sp_sel) >= 0 ? sp_sel : -1);
        return;
    }
    if (id == IDU_FILES) { std::string p = sp_pick(); if (!p.empty() && sp_set_files(sp_sel, p)) sp_select(sp_sel); return; }
    SpItem* s = sp_item(sp_sel);
    if (!s) return;
    if (id == IDU_ID && code == CBN_SELCHANGE) {
        int k = (int)SendMessageW(GetDlgItem(cm, IDU_ID), CB_GETCURSEL, 0, 0);
        if (k < 0 || k >= (int)sp_ids.size() || sp_ids[k] == s->id) return;
        s->id = sp_ids[k]; s->saved = false;
        if (s->id < SP_END) s->name.clear();
        std::sort(sp_items.begin(), sp_items.end(), [](const SpItem& a, const SpItem& b) { return a.id < b.id; });
        sp_select(sp_ids[k]);
        return;
    }
    if (id == IDU_NAME && code == EN_CHANGE) {
        wchar_t t[128] = L""; GetWindowTextW(GetDlgItem(cm, IDU_NAME), t, 128);
        s->name = mw_u8(t);
        InvalidateRect(sp_list, nullptr, FALSE);
        RECT r = {E(SP_X), E(16), E(1120), E(120)}; InvalidateRect(cm, &r, TRUE);
    }
}
static void sp_controls(int H) {   // called by the mod creator while it builds page 3 (absolute positions)
    static bool reg = false;
    if (!reg) {
        WNDCLASSW wc; memset(&wc, 0, sizeof(wc));
        wc.hInstance = GetModuleHandle(nullptr); wc.hCursor = LoadCursor(nullptr, IDC_ARROW); wc.hbrBackground = theme_b_bg;
        wc.lpfnWndProc = sp_list_proc; wc.lpszClassName = L"TTTSupportList"; RegisterClassW(&wc);
        reg = true;
    }
    cm_ctl(L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP | WS_BORDER, 184, 16, SP_LW - 148, 28, IDU_SEARCH);
    SendMessageW(GetDlgItem(cm, IDU_SEARCH), EM_SETCUEBANNER, TRUE, (LPARAM)L"Search");
    theme_primary.insert(cm_ctl(L"BUTTON", L"+ New support", BS_OWNERDRAW | WS_TABSTOP, 184 + SP_LW - 140, 15, 140, 30, IDU_NEW, theme_f_bold));
    sp_list = CreateWindowExW(0, L"TTTSupportList", L"", WS_CHILD | WS_VSCROLL | WS_TABSTOP, E(184), E(52), E(SP_LW), E(H - 72), cm, (HMENU)(INT_PTR)IDU_LIST, GetModuleHandle(nullptr), nullptr);
    theme_control(sp_list);
    cm_page[3].push_back(sp_list);
    cm_ctl(L"BUTTON", L"Undo changes", BS_OWNERDRAW | WS_TABSTOP, 1136, 20, 128, 30, IDU_UNDO);
    theme_control(cm_ctl(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, SP_X + 150, 143, 420, 400, IDU_ID), L"DarkMode_CFD");
    cm_ctl(L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, SP_X + 150, 143, 300, 24, IDU_NAME);
    cm_ctl(L"BUTTON", L"Choose files", BS_OWNERDRAW | WS_TABSTOP, SP_X + 150, 143, 180, 28, IDU_FILES);
}
static void sp_reset() { sp_items.clear(); sp_sel = -1; sp_scanned = false; sp_filter.clear(); sp_scroll = 0; }
static void sp_close() { sp_thumbs_drop(); sp_list = nullptr; }
static bool sp_has_content() { return !sp_items.empty(); }
static bool sp_validate(std::wstring& err) {
    for (auto& s : sp_items) if (s.src.empty()) { sp_sel = s.id; err = L"Choose the files of the support " + sp_hex(s.id) + L" or undo it"; return false; }
    return true;
}
static bool sp_export(const ReAdd& add, int& files, std::wstring& err) {
    for (auto& s : sp_items) {
        char b[16]; snprintf(b, sizeof b, "0x%X_", s.id);
        std::string nm = sp_clean(s.id >= SP_END ? s.name : std::string(SP_NAMES[s.id - SP_FIRST]));
        std::string dst = "Packfile/Extra_Characters/" + std::string(b) + (nm.empty() ? "support" : nm);
        bool ok = s.pak ? re_add_file(add, dst + ".pak", s.src, files) : re_add_dir(add, dst, s.src, files);
        if (!ok) { err = L"Cannot read the files of the support " + sp_hex(s.id); return false; }
    }
    return true;
}
// an installed mod's supports: its Extra_Characters entries named 0x<id>_...; the rest stays in the contents
static std::vector<std::string> sp_load_mod(const std::string& root, const std::string& mod) {
    sp_reset();
    std::vector<std::string> taken;
    std::error_code ec;
    for (auto& e : std::filesystem::directory_iterator(std::filesystem::u8path(root + "/" + mod + "/Packfile/Extra_Characters"), ec)) {
        std::string n = e.path().filename().u8string(), low = n;
        for (auto& ch : low) ch = (char)tolower((unsigned char)ch);
        int id = 0;
        bool dir = e.is_directory(ec), pak = !dir && low.size() > 4 && !low.compare(low.size() - 4, 4, ".pak");
        if (low.size() < 3 || low.compare(0, 2, "0x") || sscanf(low.c_str() + 2, "%x", &id) != 1 || id < 0x100 || (!dir && !pak) || sp_item(id)) continue;
        SpItem s; s.id = id; s.src = e.path().u8string(); s.pak = pak; s.saved = true; s.bt3 = pak && sp_bt3_file(s.src); s.name = sp_base_name(s.src, pak);
        sp_items.push_back(s);
        taken.push_back("Extra_Characters/" + n);
    }
    std::sort(sp_items.begin(), sp_items.end(), [](const SpItem& a, const SpItem& b) { return a.id < b.id; });
    return taken;
}
static void sp_paint(HDC dc) {
    SetBkMode(dc, TRANSPARENT);
    if (sp_sel < 0) {
        RECT t = {E(SP_X), E(16), E(1120), E(100)};
        rv_text(dc, L"Choose a support from the list, or add a new one", t, THEME_TEXT2, theme_f_normal);
        return;
    }
    SpItem* s = sp_item(sp_sel);
    sp_draw_thumb(dc, sp_sel, E(SP_X), E(16), E(150), E(84));
    RECT t = {E(SP_X + 168), E(22), E(1120), E(50)}, u = {E(SP_X + 168), E(52), E(1120), E(74)};
    rv_text(dc, sp_name(sp_sel) + L"   " + sp_hex(sp_sel), t, THEME_TEXT, theme_f_title);
    rv_text(dc, !s ? L"Game support  \x00B7  your files replace it in this mod" : sp_game_k(sp_sel) >= 0 ? L"Game support replaced by this mod" : sp_sel < SP_END ? L"BT3 id added by this mod" : L"New id  \x00B7  set it in the blast param of the attack", u, THEME_TEXT2, theme_f_normal);
    HPEN line = CreatePen(PS_SOLID, 1, THEME_BORDER), sep = CreatePen(PS_SOLID, 1, RGB(42, 48, 59));
    HGDIOBJ op = SelectObject(dc, line);
    MoveToEx(dc, E(SP_X), E(124), nullptr); LineTo(dc, E(1264), E(124));
    SelectObject(dc, sep);
    int y = 136;
    auto row = [&](const wchar_t* label, const std::wstring& val, int vx) {
        RECT a = {E(SP_X), E(y), E(SP_X + 150), E(y + 42)}, b = {E(vx), E(y), E(1264), E(y + 42)};
        rv_text(dc, label, a, THEME_TEXT, theme_f_normal);
        if (!val.empty()) rv_text(dc, val, b, THEME_TEXT2, theme_f_normal, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_PATH_ELLIPSIS);
        MoveToEx(dc, E(SP_X), E(y + 42) - 1, nullptr); LineTo(dc, E(1264), E(y + 42) - 1);
        y += 42;
    };
    if (sp_row_ids(0) >= 0) row(L"ID", L"", 0);
    if (sp_row_ids(1) >= 0) row(L"Name", L"", 0);
    std::string src = sp_src(sp_sel);
    std::wstring fv = src.empty() ? L"" : mw_w(std::filesystem::u8path(src).filename().u8string());
    if (s && s->bt3) fv += L"  \x00B7  BT3 file, not usable in game yet";
    row(L"Files", fv, SP_X + 344);
    auto c = sp_callers.find(sp_sel);
    row(L"Called by", c != sp_callers.end() ? mw_w(c->second) : L"No installed character", SP_X + 150);
    auto o = sp_others.find(sp_sel);
    if (o != sp_others.end()) row(L"Also in", mw_w(o->second) + L" (the mod with higher priority wins)", SP_X + 150);
    SelectObject(dc, op); DeleteObject(line); DeleteObject(sep);
}
// the parameters editor's partner lists: the supports of this mod and of the installed mods, by id
static void sp_extra_opts(std::vector<std::pair<int, std::wstring>>& out) {
    if (!sp_scanned) sp_scan();
    std::map<int, std::wstring> m;
    for (auto& o : sp_others) {
        auto n = sp_other_names.find(o.first);
        std::wstring t = n != sp_other_names.end() && !n->second.empty() ? mw_w(n->second) : o.first < SP_END ? mw_w(SP_NAMES[o.first - SP_FIRST]) : L"Support";
        m[o.first] = t + L"  (" + sp_hex(o.first) + L", " + mw_w(o.second) + L")";
    }
    for (auto& s : sp_items) m[s.id] = sp_name(s.id) + L"  (" + sp_hex(s.id) + L", this mod)";
    for (auto& e : m) out.push_back(e);
}
