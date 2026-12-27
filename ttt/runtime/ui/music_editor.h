// Music tab of the mod creator: the 9 stage select songs (name and audio) and the mod's new songs (Music/songs.txt)
#define MINIMP3_IMPLEMENTATION
#define MINIMP3_NO_SIMD
#include "third_party/minimp3.h"
#include "third_party/stb_vorbis.c"
#undef L
#undef C
#undef R
#undef EOP
#include "audio/atrac3.h"
#include <mmsystem.h>

enum { IDM_NEW = 3700, IDM_UNDO, IDM_LIST, IDM_EN, IDM_ES, IDM_AUDIO, IDM_PLAY, IDM_LAST };
struct MuSong { std::string en, es, en0, es0, src, file, stem; bool saved = false, moved = false; };
static MuSong mu_old[9];
static std::vector<MuSong> mu_new;
static std::vector<int> mu_rows;   // 0..8 game songs, 100 + k new songs, -10 / -11 headers
static std::string mu_game[9][2];
static HWND mu_list = nullptr;
static int mu_sel = -1, mu_scroll = 0, mu_hot = -1, mu_playing = -1000, mu_drag = -1, mu_drop = -1, mu_drag_y0 = 0, mu_drag_y = 0;   // new songs reordered by dragging their rows
static bool mu_dragging = false;
static bool mu_filling = false;
static ULONGLONG mu_play_end = 0;
static const int MU_X = 640, MU_LW = 440, MU_TIMER = 0x4D55;

static MuSong* mu_song(int k) { return k >= 0 && k < 9 ? &mu_old[k] : k >= 100 && k - 100 < (int)mu_new.size() ? &mu_new[(size_t)(k - 100)] : nullptr; }
static void mu_game_names() {
    if (!mu_game[0][0].empty()) return;
    for (int i = 0; i < 9; i++) mu_game[i][0] = mu_game[i][1] = "Song " + std::to_string(i + 1);
    FILE* f = fopen("../../games/ttt/names/songs.txt", "rb");
    if (!f) return;
    char ln[512];
    while (fgets(ln, sizeof ln, f)) {
        if (ln[0] == '#') continue;
        std::string s = ln;
        while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
        size_t a = s.find('|'), b = a == std::string::npos ? a : s.find('|', a + 1);
        if (b == std::string::npos) continue;
        int r = atoi(s.c_str());
        if (r < 0 || r > 8) continue;
        mu_game[r][0] = s.substr(a + 1, b - a - 1); mu_game[r][1] = s.substr(b + 1);
    }
    fclose(f);
}
static std::wstring mu_name(int k) {
    MuSong* s = mu_song(k);
    if (!s) return L"";
    if (!s->en.empty()) return mw_w(s->en);
    if (k < 9) return mw_w(mu_game[k][0]);
    return mw_w(s->stem.empty() ? std::string("New song") : s->stem);
}
static int mu_state(int k) {   // 0 empty, 1 game, 2 this mod, 3 modified (not saved)
    MuSong* s = mu_song(k);
    if (!s) return 0;
    bool changed = s->en != s->en0 || s->es != s->es0 || s->moved || (!s->src.empty() && !s->saved);
    if (k >= 100 && s->src.empty()) return 0;
    if (changed) return 3;
    return k >= 100 || !s->en.empty() || !s->es.empty() || !s->src.empty() ? 2 : 1;
}
static int mu_audio_state(int k) {
    MuSong* s = mu_song(k);
    if (!s) return 0;
    if (s->src.empty()) return k < 9 ? 1 : 0;
    return s->saved ? 2 : 3;
}
static std::wstring mu_sub(int k) {
    MuSong* s = mu_song(k);
    if (!s) return L"";
    if (k >= 100) return s->src.empty() ? L"No audio" : mw_w(s->es.empty() ? s->en : s->es);
    bool nm = !s->en.empty() || !s->es.empty(), au = !s->src.empty();
    return nm && au ? L"New name and audio" : nm ? L"New name" : au ? L"New audio" : L"Game song";
}

// audio import: WAV kept when it is PCM 16, everything else converted once to a PCM 16 WAV (the runtime reads any WAV)
static std::vector<uint8_t> mu_wav_bytes(const int16_t* pcm, size_t frames, int ch, int rate) {
    uint32_t data = (uint32_t)(frames * (size_t)ch * 2), v;
    std::vector<uint8_t> o(44 + (size_t)data);
    uint16_t h;
    memcpy(&o[0], "RIFF", 4); v = 36 + data; memcpy(&o[4], &v, 4); memcpy(&o[8], "WAVEfmt ", 8);
    v = 16; memcpy(&o[16], &v, 4); h = 1; memcpy(&o[20], &h, 2); h = (uint16_t)ch; memcpy(&o[22], &h, 2);
    v = (uint32_t)rate; memcpy(&o[24], &v, 4); v = (uint32_t)rate * ch * 2; memcpy(&o[28], &v, 4); h = (uint16_t)(ch * 2); memcpy(&o[32], &h, 2); h = 16; memcpy(&o[34], &h, 2);
    memcpy(&o[36], "data", 4); memcpy(&o[40], &data, 4);
    if (data) memcpy(&o[44], pcm, data);
    return o;
}
struct MuWav { int fmt = 0, ch = 0, rate = 0, bits = 0, align = 0; size_t data = 0, len = 0; };
static bool mu_riff(const std::vector<uint8_t>& d, MuWav& w) {
    if (d.size() < 12 || memcmp(&d[0], "RIFF", 4) || memcmp(&d[8], "WAVE", 4)) return false;
    bool fmt = false;
    for (size_t p = 12; p + 8 <= d.size();) {
        uint32_t n; memcpy(&n, &d[p + 4], 4);
        if (!memcmp(&d[p], "fmt ", 4) && n >= 16 && p + 8 + 16 <= d.size()) {
            uint16_t t, c, a, b; uint32_t r;
            memcpy(&t, &d[p + 8], 2); memcpy(&c, &d[p + 10], 2); memcpy(&r, &d[p + 12], 4); memcpy(&a, &d[p + 20], 2); memcpy(&b, &d[p + 22], 2);
            if (t == 0xFFFE && n >= 26 && p + 8 + 26 <= d.size()) memcpy(&t, &d[p + 32], 2);
            w.fmt = t; w.ch = c; w.rate = (int)r; w.align = a; w.bits = b; fmt = true;
        } else if (!memcmp(&d[p], "data", 4) && fmt) {
            w.data = p + 8; w.len = std::min((size_t)n, d.size() - w.data);
            return w.ch > 0 && w.rate > 0;
        }
        p += 8 + (size_t)n + (n & 1);
    }
    return false;
}
static bool mu_at3(const uint8_t* d, size_t n, int ch, int blk, int joint, std::vector<int16_t>& pcm, bool probe) {
    static At3 q;
    if (at3_iniciar(q, ch, blk, joint)) return false;
    size_t frames = n / (size_t)blk, bad = 0;
    if (probe) frames = std::min(frames, (size_t)24);
    if (!probe) pcm.reserve(frames * 1024 * (size_t)ch);
    for (size_t f = 0; f < frames; f++) {
        if (at3_decodificar(q, d + f * (size_t)blk)) { if (probe || ++bad > 8) return false; for (int i = 0; i < 1024 * ch; i++) pcm.push_back(0); continue; }
        if (probe) continue;
        for (int i = 0; i < 1024; i++) for (int c = 0; c < ch; c++) {
            float v = q.sal[c][i] * 32767.0f;
            pcm.push_back((int16_t)(v > 32767.0f ? 32767 : v < -32768.0f ? -32768 : (int)v));
        }
    }
    return frames > 0;
}
static std::string mu_temp() {
    std::error_code ec;
    std::filesystem::path p = std::filesystem::temp_directory_path(ec) / "tttrecomp_music";
    std::filesystem::create_directories(p, ec);
    static int n = 0;
    return (p / ("song_" + std::to_string(GetCurrentProcessId()) + "_" + std::to_string(++n) + ".wav")).u8string();
}
static std::string mu_import(const std::string& path, std::wstring& err) {
    std::vector<uint8_t> d;
    if (!cm_read(path, d) || d.empty()) { err = L"Cannot read the file"; return ""; }
    std::string low = path;
    for (auto& ch : low) ch = (char)tolower((unsigned char)ch);
    std::string ext = low.substr(low.find_last_of('.') == std::string::npos ? low.size() : low.find_last_of('.'));
    std::vector<int16_t> pcm;
    int ch = 0, rate = 0;
    MuWav w;
    bool riff = mu_riff(d, w);
    if (riff && (w.fmt == 1 || w.fmt == 3)) {
        if (w.fmt == 1 && w.bits == 16) return path;
        int by = w.bits / 8;
        if (by < 1 || by > 4 || (w.fmt == 3 && by != 4)) { err = L"Unsupported WAV format"; return ""; }
        size_t n = w.len / (size_t)by;
        pcm.resize(n);
        for (size_t i = 0; i < n; i++) {
            const uint8_t* s = &d[w.data + i * by];
            int v;
            if (w.fmt == 3) { float f; memcpy(&f, s, 4); f = f > 1.0f ? 1.0f : f < -1.0f ? -1.0f : f; v = (int)(f * 32767.0f); }
            else if (by == 1) v = ((int)s[0] - 128) << 8;
            else if (by == 3) v = (int16_t)(s[1] | s[2] << 8);
            else { int32_t x; memcpy(&x, s, 4); v = x >> 16; }
            pcm[i] = (int16_t)v;
        }
        ch = w.ch; rate = w.rate;
    } else if (riff && w.fmt == 0x270) {
        if (!mu_at3(&d[w.data], w.len, w.ch, w.align, w.ch == 2 && w.align == 192 * 2 ? 1 : 0, pcm, false) && !mu_at3(&d[w.data], w.len, w.ch, w.align, w.ch == 2 ? 1 : 0, pcm, false)) { err = L"Cannot decode this AT3"; return ""; }
        ch = w.ch; rate = w.rate;
    } else if (ext == ".mp3") {
        size_t p = 0;
        if (d.size() > 10 && !memcmp(&d[0], "ID3", 3)) p = 10 + (size_t)((d[6] & 0x7F) << 21 | (d[7] & 0x7F) << 14 | (d[8] & 0x7F) << 7 | (d[9] & 0x7F));
        static mp3dec_t dec;
        mp3dec_init(&dec);
        mp3dec_frame_info_t fi;
        std::vector<int16_t> fr(MINIMP3_MAX_SAMPLES_PER_FRAME);
        while (p < d.size()) {
            int s = mp3dec_decode_frame(&dec, &d[p], (int)std::min(d.size() - p, (size_t)1 << 20), fr.data(), &fi);
            if (!fi.frame_bytes) break;
            p += (size_t)fi.frame_bytes;
            if (s <= 0) continue;
            if (!ch) { ch = fi.channels; rate = fi.hz; }
            if (fi.channels != ch) continue;
            pcm.insert(pcm.end(), fr.begin(), fr.begin() + (size_t)s * ch);
        }
        if (pcm.empty()) { err = L"Cannot decode this MP3"; return ""; }
    } else if (ext == ".ogg") {
        short* out = nullptr;
        int n = stb_vorbis_decode_memory(d.data(), (int)d.size(), &ch, &rate, &out);
        if (n <= 0 || !out) { err = L"Cannot decode this OGG"; return ""; }
        pcm.assign(out, out + (size_t)n * ch);
        free(out);
    } else if (ext == ".unk" || ext == ".at3") {   // TTT headerless AT3: the mode that decodes the first frames cleanly
        static const int M[4][3] = {{2, 304, 1}, {2, 304, 0}, {2, 384, 1}, {1, 152, 0}};
        int m = -1;
        for (int k = 0; k < 4 && m < 0; k++) if (d.size() >= (size_t)M[k][1] * 4 && d.size() % (size_t)M[k][1] == 0 && mu_at3(d.data(), d.size(), M[k][0], M[k][1], M[k][2], pcm, true)) m = k;
        for (int k = 0; k < 4 && m < 0; k++) if (d.size() >= (size_t)M[k][1] * 4 && mu_at3(d.data(), d.size(), M[k][0], M[k][1], M[k][2], pcm, true)) m = k;
        if (m < 0 || !mu_at3(d.data(), d.size(), M[m][0], M[m][1], M[m][2], pcm, false)) { err = L"Cannot decode this AT3"; return ""; }
        ch = M[m][0]; rate = 44100;
    } else { err = L"Use a WAV, MP3, OGG or TTT AT3 (.unk) file"; return ""; }
    if (ch < 1 || ch > 2 || rate <= 0 || pcm.empty()) { err = L"Only mono or stereo audio"; return ""; }
    std::vector<uint8_t> o = mu_wav_bytes(pcm.data(), pcm.size() / (size_t)ch, ch, rate);
    std::string t = mu_temp();
    FILE* f = mods_fopen(t, "wb");
    if (!f) { err = L"Cannot write the converted audio"; return ""; }
    bool ok = fwrite(o.data(), 1, o.size(), f) == o.size();
    fclose(f);
    if (!ok) { err = L"Cannot write the converted audio"; return ""; }
    printf("mods: musica: %s convertido a wav (%d canales, %d Hz, %.1f s)\n", path.c_str(), ch, rate, (double)(pcm.size() / (size_t)ch) / rate);
    return t;
}

static void mu_fill() {
    mu_rows.clear();
    mu_rows.push_back(-10);
    for (int i = 0; i < 9; i++) mu_rows.push_back(i);
    mu_rows.push_back(-11);
    for (size_t k = 0; k < mu_new.size(); k++) mu_rows.push_back(100 + (int)k);
}
static int mu_row_h(int r) { return mu_rows[r] <= -10 ? 30 : 44; }
static int mu_row_y(int r) { int y = 4; for (int i = 0; i < r; i++) y += mu_row_h(i); return y; }
static int mu_total() { return mu_rows.empty() ? 0 : mu_row_y((int)mu_rows.size() - 1) + mu_row_h((int)mu_rows.size() - 1) + 4; }
static const COLORREF MU_BG[4] = {RGB(42, 48, 59), RGB(29, 53, 80), RGB(58, 43, 85), RGB(74, 50, 21)}, MU_FG[4] = {THEME_TEXT2, RGB(156, 198, 240), RGB(205, 184, 242), RGB(255, 207, 143)};
static void mu_pill(HDC dc, int st, int k, int right, int y) {
    std::wstring t = st == 0 ? L"Empty" : st == 1 ? L"Game" : st == 2 ? L"This mod" : k >= 100 ? L"Added" : L"Modified";
    HGDIOBJ of = SelectObject(dc, theme_f_normal); SIZE sz; GetTextExtentPoint32W(dc, t.c_str(), (int)t.size(), &sz); SelectObject(dc, of);
    int w = sz.cx + E(16), x = right - w;
    rv_round(dc, x, y, w, E(20), E(10), MU_BG[st]);
    RECT c = {x, y, x + w, y + E(20)};
    rv_text(dc, t, c, MU_FG[st], theme_f_normal, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}
static void mu_paint_list(HDC dc, RECT cr) {
    FillRect(dc, &cr, theme_b_bg);
    SetBkMode(dc, TRANSPARENT);
    for (int r = 0; r < (int)mu_rows.size(); r++) {
        int y = E(mu_row_y(r)) - mu_scroll, h = E(mu_row_h(r));
        if (y > cr.bottom || y + h < 0) continue;
        int k = mu_rows[r];
        if (k <= -10) { RECT t = {E(10), y + E(8), cr.right - E(8), y + h}; rv_text(dc, k == -10 ? L"Stage select songs" : mu_new.empty() ? L"New songs  \x00B7  none yet" : L"New songs", t, THEME_TEXT2, theme_f_normal); continue; }
        bool sel = k == mu_sel, hot = r == mu_hot && !mu_dragging;
        if (mu_dragging && k == 100 + mu_drag) { rv_round(dc, E(4), y + E(2), cr.right - E(8), h - E(4), E(10), RV_HOVER); continue; }
        if (sel || hot) rv_round(dc, E(4), y + E(2), cr.right - E(8), h - E(4), E(10), sel ? RV_SELBG : RV_HOVER);
        std::wstring num = k < 9 ? std::to_wstring(k + 1) : std::to_wstring(k - 100 + 10);
        RECT n = {E(10), y, E(40), y + h};
        rv_text(dc, num, n, THEME_TEXT2, theme_f_normal, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        RECT t = {E(48), y + E(4), cr.right - E(110), y + E(24)};
        rv_text(dc, mu_name(k), t, sel ? RGB(255, 210, 150) : THEME_TEXT, sel ? theme_f_bold : theme_f_normal);
        RECT u = {E(48), y + E(22), cr.right - E(110), y + E(40)};
        rv_text(dc, mu_sub(k), u, THEME_TEXT2, theme_f_normal);
        mu_pill(dc, mu_state(k), k, cr.right - E(10), y + E(12));
    }
    if (!mu_dragging) return;
    int first = -1;
    for (int r = 0; r < (int)mu_rows.size(); r++) if (mu_rows[r] == 100) first = r;
    if (first < 0) return;
    int n = (int)mu_new.size(), at = mu_drop + (mu_drop >= mu_drag ? 1 : 0);
    int ly = E(at < n ? mu_row_y(first + at) : mu_row_y(first + n - 1) + mu_row_h(first + n - 1)) - mu_scroll;
    rv_round(dc, E(8), ly - E(2), cr.right - E(16), E(4), E(2), THEME_ACCENT);
    int k = 100 + mu_drag, fy = mu_drag_y - E(22);
    rv_round(dc, E(4), fy, cr.right - E(8), E(40), E(10), RV_SELBG);
    RECT t = {E(48), fy + E(2), cr.right - E(110), fy + E(22)}, u = {E(48), fy + E(20), cr.right - E(110), fy + E(38)};
    rv_text(dc, mu_name(k), t, RGB(255, 210, 150), theme_f_bold);
    rv_text(dc, mu_sub(k), u, THEME_TEXT2, theme_f_normal);
    mu_pill(dc, mu_state(k), k, cr.right - E(10), fy + E(10));
}
static void mu_scrollbar() {
    RECT r; GetClientRect(mu_list, &r);
    int total = E(mu_total());
    mu_scroll = std::max(0, std::min(mu_scroll, std::max(0, total - (int)r.bottom)));
    SCROLLINFO si; si.cbSize = sizeof(si); si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS; si.nMin = 0; si.nMax = std::max(0, total - 1); si.nPage = r.bottom; si.nPos = mu_scroll;
    SetScrollInfo(mu_list, SB_VERT, &si, TRUE);
}
static void mu_reveal() {
    RECT r; GetClientRect(mu_list, &r);
    for (int k = 0; k < (int)mu_rows.size(); k++) if (mu_rows[k] == mu_sel) {
        int y = E(mu_row_y(k)), h = E(mu_row_h(k));
        if (y < mu_scroll) mu_scroll = y - E(30);
        else if (y + h > mu_scroll + r.bottom) mu_scroll = y + h - r.bottom + E(4);
    }
}
static int mu_hit(int my) {
    int y = (int)((my + mu_scroll) / theme_scale);
    for (int r = 0; r < (int)mu_rows.size(); r++) { int a = mu_row_y(r); if (y >= a && y < a + mu_row_h(r)) return mu_rows[r] <= -10 ? -1 : r; }
    return -1;
}
static void mu_rebuild();
static int mu_drop_at(int my) {   // insertion place among the new songs for a list y (client pixels)
    int y = (int)((my + mu_scroll) / theme_scale), first = -1, at = 0;
    for (int r = 0; r < (int)mu_rows.size(); r++) if (mu_rows[r] == 100) first = r;
    if (first < 0) return 0;
    for (int k = 0; k < (int)mu_new.size(); k++) if (k != mu_drag && y > mu_row_y(first + k) + mu_row_h(first + k) / 2) at++;
    return at;
}
static void mu_select(int k) { mu_sel = k; mu_rebuild(); mu_reveal(); mu_scrollbar(); InvalidateRect(mu_list, nullptr, FALSE); }
static LRESULT CALLBACK mu_list_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
        case WM_PAINT: {
            PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); RECT r; GetClientRect(h, &r);
            HDC md = CreateCompatibleDC(dc); HBITMAP bm = CreateCompatibleBitmap(dc, r.right, r.bottom); HGDIOBJ ob = SelectObject(md, bm);
            mu_paint_list(md, r);
            BitBlt(dc, 0, 0, r.right, r.bottom, md, 0, 0, SRCCOPY);
            SelectObject(md, ob); DeleteObject(bm); DeleteDC(md); EndPaint(h, &ps);
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_MOUSEWHEEL: mu_scroll -= GET_WHEEL_DELTA_WPARAM(w) * E(88) / WHEEL_DELTA; mu_scrollbar(); InvalidateRect(h, nullptr, FALSE); return 0;
        case WM_VSCROLL: {
            SCROLLINFO si; si.cbSize = sizeof(si); si.fMask = SIF_ALL; GetScrollInfo(h, SB_VERT, &si);
            switch (LOWORD(w)) { case SB_LINEUP: mu_scroll -= E(44); break; case SB_LINEDOWN: mu_scroll += E(44); break; case SB_PAGEUP: mu_scroll -= (int)si.nPage; break; case SB_PAGEDOWN: mu_scroll += (int)si.nPage; break; case SB_THUMBTRACK: case SB_THUMBPOSITION: mu_scroll = si.nTrackPos; break; }
            mu_scrollbar(); InvalidateRect(h, nullptr, FALSE); return 0;
        }
        case WM_MOUSEMOVE: {
            if (mu_drag >= 0 && (w & MK_LBUTTON)) {
                int my = GET_Y_LPARAM(l);
                if (!mu_dragging && abs(my - mu_drag_y0) < E(6)) return 0;
                mu_dragging = true;
                RECT r; GetClientRect(h, &r);
                if (my < E(20)) mu_scroll -= E(12); else if (my > r.bottom - E(20)) mu_scroll += E(12);
                mu_scrollbar();
                mu_drag_y = std::max(E(22), std::min((int)r.bottom - E(18), my));
                mu_drop = mu_drop_at(my);
                InvalidateRect(h, nullptr, FALSE);
                return 0;
            }
            int hit = mu_hit(GET_Y_LPARAM(l));
            if (hit != mu_hot) { mu_hot = hit; InvalidateRect(h, nullptr, FALSE); }
            TRACKMOUSEEVENT t = {sizeof(t), TME_LEAVE, h, 0}; TrackMouseEvent(&t);
            return 0;
        }
        case WM_MOUSELEAVE: if (mu_hot >= 0) { mu_hot = -1; InvalidateRect(h, nullptr, FALSE); } return 0;
        case WM_LBUTTONDOWN: {
            SetFocus(h);
            int hit = mu_hit(GET_Y_LPARAM(l));
            if (hit < 0) return 0;
            mu_select(mu_rows[hit]);
            if (mu_rows[hit] >= 100 && mu_new.size() > 1) { mu_drag = mu_rows[hit] - 100; mu_drag_y0 = GET_Y_LPARAM(l); mu_dragging = false; SetCapture(h); }
            return 0;
        }
        case WM_LBUTTONUP: case WM_CAPTURECHANGED: {
            int from = mu_drag, to = mu_drop;
            bool moved = mu_dragging && m == WM_LBUTTONUP && from >= 0 && to >= 0 && to != from;
            mu_drag = mu_drop = -1; mu_dragging = false;
            if (m == WM_LBUTTONUP && GetCapture() == h) ReleaseCapture();
            if (moved) {
                MuSong x = mu_new[(size_t)from];
                mu_new.erase(mu_new.begin() + from);
                mu_new.insert(mu_new.begin() + to, x);
                for (int k = std::min(from, to); k <= std::max(from, to); k++) mu_new[(size_t)k].moved = true;
                mu_select(100 + to);
            } else InvalidateRect(h, nullptr, FALSE);
            return 0;
        }
        case WM_KEYDOWN: {
            if (w != VK_UP && w != VK_DOWN) break;
            int k = -1;
            for (int r = 0; r < (int)mu_rows.size(); r++) if (mu_rows[r] == mu_sel) k = r;
            for (int r = k + (w == VK_DOWN ? 1 : -1); r >= 0 && r < (int)mu_rows.size(); r += w == VK_DOWN ? 1 : -1)
                if (mu_rows[r] > -10) { mu_select(mu_rows[r]); break; }
            return 0;
        }
        case WM_GETDLGCODE: return DLGC_WANTARROWS;
    }
    return DefWindowProcW(h, m, w, l);
}

static void mu_stop() {
    if (mu_playing == -1000) return;
    PlaySoundW(nullptr, nullptr, 0);
    mu_playing = -1000;
    if (cm) { KillTimer(cm, MU_TIMER); SetWindowTextW(GetDlgItem(cm, IDM_PLAY), L"Play"); }
}
static void mu_timer() { if (mu_playing != -1000 && GetTickCount64() >= mu_play_end) mu_stop(); }
static void mu_play() {
    if (mu_playing != -1000) { bool same = mu_playing == mu_sel; mu_stop(); if (same) return; }
    MuSong* s = mu_song(mu_sel);
    if (!s) return;
    std::string p = s->src.empty() && mu_sel < 9 ? psp_assets_dir() + "/Packfile/Music/ost_battle_" + std::to_string(mu_sel + 1) + ".wav" : s->src;
    if (p.empty()) { cm_notify(L"This song has no audio yet"); return; }
    std::vector<uint8_t> d;
    MuWav w;
    if (!cm_read(p, d) || !mu_riff(d, w)) { cm_notify(L"Cannot read the audio"); return; }
    if (w.fmt != 1 || w.bits != 16) {
        std::wstring err;
        std::string t = mu_import(p, err);
        if (t.empty()) { cm_notify(err); return; }
        if (!s->src.empty() && !s->saved) s->src = t;
        p = t;
        if (!cm_read(p, d) || !mu_riff(d, w)) { cm_notify(L"Cannot read the audio"); return; }
    }
    if (!PlaySoundW(mw_w(p).c_str(), nullptr, SND_FILENAME | SND_ASYNC | SND_NODEFAULT)) { cm_notify(L"Cannot play this audio"); return; }
    mu_playing = mu_sel;
    mu_play_end = GetTickCount64() + (ULONGLONG)(w.len * 1000.0 / ((double)w.rate * w.ch * 2)) + 300;
    SetTimer(cm, MU_TIMER, 250, nullptr);
    SetWindowTextW(GetDlgItem(cm, IDM_PLAY), L"Stop");
}

static void mu_place(int id, int x, int row, int w) { MoveWindow(GetDlgItem(cm, id), E(x), E(136 + 42 * row + 7), E(w), E(28), TRUE); }
static void mu_rebuild() {
    if (!cm || !mu_list) return;
    mu_filling = true;
    mu_fill();
    bool on = cm_tab == 4, has = mu_song(mu_sel) != nullptr, nw = mu_sel >= 100;
    MuSong* s = mu_song(mu_sel);
    for (int id : {IDM_EN, IDM_ES, IDM_AUDIO, IDM_PLAY, IDM_UNDO}) ShowWindow(GetDlgItem(cm, id), on && has ? SW_SHOW : SW_HIDE);
    if (has) {
        mu_place(IDM_EN, MU_X + 150, 0, 360); mu_place(IDM_ES, MU_X + 150, 1, 360);
        mu_place(IDM_AUDIO, MU_X + 150, 2, 150); mu_place(IDM_PLAY, MU_X + 308, 2, 80);
        SetWindowTextW(GetDlgItem(cm, IDM_EN), mw_w(s->en).c_str());
        SetWindowTextW(GetDlgItem(cm, IDM_ES), mw_w(s->es).c_str());
        SendMessageW(GetDlgItem(cm, IDM_EN), EM_SETCUEBANNER, TRUE, (LPARAM)(mu_sel < 9 ? mw_w(mu_game[mu_sel][0]) : std::wstring(L"Song name")).c_str());
        SendMessageW(GetDlgItem(cm, IDM_ES), EM_SETCUEBANNER, TRUE, (LPARAM)(mu_sel < 9 ? mw_w(mu_game[mu_sel][1]) : std::wstring(L"Same as English")).c_str());
        SetWindowTextW(GetDlgItem(cm, IDM_UNDO), nw ? L"Remove song" : L"Undo changes");
        EnableWindow(GetDlgItem(cm, IDM_UNDO), nw || mu_state(mu_sel) != 1);
    }
    HWND fb = GetDlgItem(cm, IDM_AUDIO);
    int st = has ? mu_audio_state(mu_sel) : 0;
    theme_primary.erase(fb); theme_modded.erase(fb); theme_exists.erase(fb);
    if (st == 1) theme_exists.insert(fb);
    if (st == 2) { theme_primary.insert(fb); theme_modded.insert(fb); }
    if (st == 3) theme_primary.insert(fb);
    SetWindowTextW(fb, st == 0 ? L"Choose audio" : L"Change audio");
    SetWindowTextW(GetDlgItem(cm, IDM_PLAY), mu_playing != -1000 && mu_playing == mu_sel ? L"Stop" : L"Play");
    mu_filling = false;
    mu_scrollbar();
    for (int id : {IDM_AUDIO, IDM_PLAY, IDM_UNDO}) InvalidateRect(GetDlgItem(cm, id), nullptr, TRUE);
    InvalidateRect(mu_list, nullptr, FALSE);
    InvalidateRect(cm, nullptr, TRUE);
}
static std::string mu_clean(std::string s) {
    std::string o;
    for (char ch : s) { unsigned char u = (unsigned char)ch; if (isalnum(u)) o += (char)tolower(u); else if ((ch == ' ' || ch == '_' || ch == '-') && !o.empty() && o.back() != '_') o += '_'; }
    while (!o.empty() && o.back() == '_') o.pop_back();
    return o.substr(0, 40);
}
static std::vector<std::string> mu_split(std::string l) {   // one songs.txt line: slot|file|English|Spanish
    while (!l.empty() && (l.back() == '\n' || l.back() == '\r')) l.pop_back();
    if (l.size() >= 3 && (uint8_t)l[0] == 0xEF && (uint8_t)l[1] == 0xBB && (uint8_t)l[2] == 0xBF) l.erase(0, 3);
    std::vector<std::string> v;
    for (size_t a = 0;;) {
        size_t b = l.find('|', a);
        std::string t = l.substr(a, b == std::string::npos ? std::string::npos : b - a);
        while (!t.empty() && t.back() == ' ') t.pop_back();
        while (!t.empty() && t[0] == ' ') t.erase(0, 1);
        v.push_back(t);
        if (b == std::string::npos) break;
        a = b + 1;
    }
    return v;
}
static int mu_add() { mu_new.push_back(MuSong()); return 100 + (int)mu_new.size() - 1; }
static bool mu_set_audio(int k, const std::string& p) {
    MuSong* s = mu_song(k);
    if (!s) return false;
    mu_stop();
    SetCursor(LoadCursor(nullptr, IDC_WAIT));
    std::wstring err;
    std::string t = mu_import(p, err);
    if (t.empty()) { cm_notify(err); return false; }
    s->src = t; s->file = p; s->saved = false;
    if (k >= 100 && s->en.empty()) { std::string n = std::filesystem::u8path(p).stem().u8string(); for (auto& ch : n) if (ch == '_') ch = ' '; s->en = n; }
    cm_notify(L"");
    return true;
}
static std::string mu_pick() {
    auto f = re_open_files(L"Song audio", L"Audio (*.wav;*.mp3;*.ogg;*.unk;*.at3)\0*.wav;*.mp3;*.ogg;*.unk;*.at3\0", false);
    return f.empty() ? "" : f[0];
}
static void mu_drop_files(HDROP hd) {
    wchar_t f[4096];
    UINT n = DragQueryFileW(hd, 0xFFFFFFFF, nullptr, 0);
    if (!n) return;
    int k = -1;
    for (UINT i = 0; i < n; i++) {
        if (!DragQueryFileW(hd, i, f, 4096)) continue;
        int t = n == 1 && mu_sel >= 0 ? mu_sel : (int)mu_new.size() < 64 ? mu_add() : -1;
        if (t < 0) { cm_notify(L"A mod can add up to 64 songs"); break; }
        if (mu_set_audio(t, mw_u8(f))) k = t; else if (t >= 100 && mu_new.back().src.empty() && n > 1) mu_new.pop_back();
    }
    if (k >= 0) mu_select(k); else mu_rebuild();
}
static void mu_command(int id, int code) {
    if (mu_filling) return;
    if (id == IDM_NEW) { if ((int)mu_new.size() >= 64) { cm_notify(L"A mod can add up to 64 songs"); return; } mu_select(mu_add()); return; }
    MuSong* s = mu_song(mu_sel);
    if (!s) return;
    if (id == IDM_EN || id == IDM_ES) {
        if (code != EN_CHANGE) return;
        wchar_t t[160] = L""; GetWindowTextW(GetDlgItem(cm, id), t, 160);
        std::string v = mw_u8(t);
        for (auto& ch : v) if (ch == '|') ch = '/';
        (id == IDM_EN ? s->en : s->es) = v;
        InvalidateRect(mu_list, nullptr, FALSE);
        RECT r = {E(MU_X), E(16), E(1120), E(120)}; InvalidateRect(cm, &r, TRUE);
        EnableWindow(GetDlgItem(cm, IDM_UNDO), mu_sel >= 100 || mu_state(mu_sel) != 1);
        return;
    }
    if (id == IDM_AUDIO) { std::string p = mu_pick(); if (!p.empty() && mu_set_audio(mu_sel, p)) mu_select(mu_sel); return; }
    if (id == IDM_PLAY) { mu_play(); return; }
    if (id == IDM_UNDO) {
        mu_stop();
        if (mu_sel < 9) { MuSong z; z.en0 = s->en0; z.es0 = s->es0; *s = z; mu_select(mu_sel); return; }
        mu_new.erase(mu_new.begin() + (mu_sel - 100));
        for (auto& x : mu_new) x.moved = true;
        mu_select(mu_new.empty() ? -1 : std::min(mu_sel, 100 + (int)mu_new.size() - 1));
        return;
    }
}
static void mu_controls(int H) {   // called by the mod creator while it builds page 4 (absolute positions)
    static bool reg = false;
    if (!reg) {
        WNDCLASSW wc; memset(&wc, 0, sizeof(wc));
        wc.hInstance = GetModuleHandle(nullptr); wc.hCursor = LoadCursor(nullptr, IDC_ARROW); wc.hbrBackground = theme_b_bg;
        wc.lpfnWndProc = mu_list_proc; wc.lpszClassName = L"TTTMusicList"; RegisterClassW(&wc);
        reg = true;
    }
    theme_primary.insert(cm_ctl(L"BUTTON", L"+ New song", BS_OWNERDRAW | WS_TABSTOP, 184 + MU_LW - 140, 15, 140, 30, IDM_NEW, theme_f_bold));
    mu_list = CreateWindowExW(0, L"TTTMusicList", L"", WS_CHILD | WS_VSCROLL | WS_TABSTOP, E(184), E(52), E(MU_LW), E(H - 72), cm, (HMENU)(INT_PTR)IDM_LIST, GetModuleHandle(nullptr), nullptr);
    theme_control(mu_list);
    cm_page[4].push_back(mu_list);
    cm_ctl(L"BUTTON", L"Undo changes", BS_OWNERDRAW | WS_TABSTOP, 1136, 20, 128, 30, IDM_UNDO);
    cm_ctl(L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, MU_X + 150, 143, 360, 24, IDM_EN);
    cm_ctl(L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, MU_X + 150, 185, 360, 24, IDM_ES);
    cm_ctl(L"BUTTON", L"Choose audio", BS_OWNERDRAW | WS_TABSTOP, MU_X + 150, 227, 150, 28, IDM_AUDIO);
    cm_ctl(L"BUTTON", L"Play", BS_OWNERDRAW | WS_TABSTOP, MU_X + 308, 227, 80, 28, IDM_PLAY);
}
static void mu_reset() {
    mu_stop();
    mu_game_names();
    for (auto& s : mu_old) s = MuSong();
    mu_new.clear(); mu_sel = -1; mu_scroll = 0;
}
static void mu_close() {
    mu_reset();
    mu_list = nullptr;
    std::error_code ec;
    std::string pre = "song_" + std::to_string(GetCurrentProcessId()) + "_";
    for (auto& e : std::filesystem::directory_iterator(std::filesystem::temp_directory_path(ec) / "tttrecomp_music", ec))
        if (!e.path().filename().u8string().compare(0, pre.size(), pre)) std::filesystem::remove(e.path(), ec);
}
static bool mu_has_content() {
    for (auto& s : mu_old) if (!s.en.empty() || !s.es.empty() || !s.src.empty()) return true;
    return !mu_new.empty();
}
static bool mu_adds() { return !mu_new.empty(); }
static bool mu_validate(std::wstring& err) {
    for (size_t k = 0; k < mu_new.size(); k++) if (mu_new[k].src.empty()) { mu_sel = 100 + (int)k; err = L"Choose the audio of " + mu_name(mu_sel) + L" or remove it"; return false; }
    return true;
}
static bool mu_export(const ReAdd& add, int& files, std::wstring& err) {
    std::string txt;
    for (int i = 0; i < 9; i++) {
        MuSong& s = mu_old[i];
        if (!s.src.empty() && !re_add_file(add, "Packfile/Music/ost_battle_" + std::to_string(i + 1) + ".wav", s.src, files)) { err = L"Cannot read the audio of song " + std::to_wstring(i + 1); return false; }
        if (!s.en.empty() || !s.es.empty()) txt += std::to_string(i + 1) + "||" + (s.en.empty() ? s.es : s.en) + "|" + s.es + "\n";
    }
    std::set<std::string> used;
    for (auto& s : mu_new) if (!s.stem.empty()) used.insert(s.stem);
    for (auto& s : mu_new) {
        if (s.stem.empty()) {
            std::string b = mu_clean(!s.en.empty() ? s.en : std::filesystem::u8path(s.file).stem().u8string());
            if (b.empty()) b = "song";
            std::string t = b;
            for (int n = 2; used.count(t); n++) t = b + "_" + std::to_string(n);
            s.stem = t; used.insert(t);
        }
        if (!re_add_file(add, "Music/" + s.stem + ".wav", s.src, files)) { err = L"Cannot read the audio of " + mw_w(s.en); return false; }
        txt += "+|" + s.stem + ".wav|" + (s.en.empty() ? s.stem : s.en) + "|" + s.es + "\n";
    }
    if (txt.empty()) return true;
    txt = "# slot|file|English|Spanish (slot 1..9 renames a stage select song, + adds a new one)\n" + txt;
    std::vector<uint8_t> d(txt.begin(), txt.end());
    files++;
    return add("Music/songs.txt", d);
}
// an installed mod's songs: Packfile/Music/ost_battle_N.wav and Music/songs.txt with its files; the rest stays in the contents
static std::vector<std::string> mu_load_mod(const std::string& root, const std::string& mod) {
    mu_reset();
    std::vector<std::string> taken;
    std::string base = root + "/" + mod;
    std::error_code ec;
    for (int i = 0; i < 9; i++) {
        std::string r = "Packfile/Music/ost_battle_" + std::to_string(i + 1) + ".wav";
        if (std::filesystem::is_regular_file(std::filesystem::u8path(base + "/" + r), ec)) { mu_old[i].src = base + "/" + r; mu_old[i].saved = true; taken.push_back(r); }
    }
    FILE* f = mods_fopen(base + "/Music/songs.txt", "rb");
    if (!f) return taken;
    taken.push_back("Music/songs.txt");
    char ln[1024];
    std::set<int> named;
    while (fgets(ln, sizeof ln, f)) {
        if (ln[0] == '#') continue;
        std::vector<std::string> v = mu_split(ln);
        if (v.size() < 2 || v[0].empty()) continue;
        std::string en = v.size() > 2 ? v[2] : "", es = v.size() > 3 ? v[3] : "";
        if (v[0] != "+") {
            int r = atoi(v[0].c_str()) - 1;
            if (r < 0 || r > 8 || named.count(r)) continue;
            named.insert(r);
            mu_old[r].en = mu_old[r].en0 = en; mu_old[r].es = mu_old[r].es0 = es;
            continue;
        }
        if (v[1].empty() || mu_new.size() >= 64) continue;
        MuSong s;
        s.stem = v[1].substr(0, v[1].find_last_of('.'));
        std::string p = base + "/Music/" + s.stem + ".wav";
        if (std::filesystem::is_regular_file(std::filesystem::u8path(p), ec)) { s.src = s.file = p; s.saved = true; taken.push_back("Music/" + s.stem + ".wav"); }
        s.en = s.en0 = en; s.es = s.es0 = es;
        mu_new.push_back(s);
    }
    fclose(f);
    return taken;
}
static void mu_paint(HDC dc) {
    SetBkMode(dc, TRANSPARENT);
    MuSong* s = mu_song(mu_sel);
    if (!s) {
        RECT t = {E(MU_X), E(16), E(1120), E(100)};
        rv_text(dc, L"Choose a song from the list, or add a new one", t, THEME_TEXT2, theme_f_normal);
        return;
    }
    int st = mu_state(mu_sel);
    rv_round(dc, E(MU_X), E(16), E(84), E(84), E(14), MU_BG[st]);
    static HFONT ic = nullptr; static double ics = 0;
    if (!ic || ics != theme_scale) { if (ic) DeleteObject(ic); ics = theme_scale; ic = CreateFontW(E(-34), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe MDL2 Assets"); }
    RECT g = {E(MU_X), E(16), E(MU_X + 84), E(100)};
    rv_text(dc, L"\xEC4F", g, MU_FG[st], ic, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    RECT t = {E(MU_X + 102), E(22), E(1120), E(50)}, u = {E(MU_X + 102), E(52), E(1120), E(74)};
    std::wstring num = mu_sel < 9 ? L"Song " + std::to_wstring(mu_sel + 1) : L"New song " + std::to_wstring(mu_sel - 100 + 1);
    rv_text(dc, mu_name(mu_sel), t, THEME_TEXT, theme_f_title);
    rv_text(dc, num + (mu_sel < 9 ? L"  \x00B7  stage select song" : L"  \x00B7  after the game songs"), u, THEME_TEXT2, theme_f_normal);
    HPEN line = CreatePen(PS_SOLID, 1, THEME_BORDER), sep = CreatePen(PS_SOLID, 1, RGB(42, 48, 59));
    HGDIOBJ op = SelectObject(dc, line);
    MoveToEx(dc, E(MU_X), E(124), nullptr); LineTo(dc, E(1264), E(124));
    SelectObject(dc, sep);
    int y = 136;
    auto row = [&](const wchar_t* label, const std::wstring& val, int vx) {
        RECT a = {E(MU_X), E(y), E(MU_X + 150), E(y + 42)}, b = {E(vx), E(y), E(1264), E(y + 42)};
        rv_text(dc, label, a, THEME_TEXT, theme_f_normal);
        if (!val.empty()) rv_text(dc, val, b, THEME_TEXT2, theme_f_normal, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_PATH_ELLIPSIS);
        MoveToEx(dc, E(MU_X), E(y + 42) - 1, nullptr); LineTo(dc, E(1264), E(y + 42) - 1);
        y += 42;
    };
    row(L"Name", L"", 0);
    row(L"Spanish name", L"", 0);
    std::wstring fv = !s->file.empty() ? mw_w(std::filesystem::u8path(s->file).filename().u8string()) : !s->src.empty() ? mw_w(std::filesystem::u8path(s->src).filename().u8string()) : mu_sel < 9 ? L"Game audio" : L"";
    row(L"Audio", fv, MU_X + 400);
    SelectObject(dc, op); DeleteObject(line); DeleteObject(sep);
}
