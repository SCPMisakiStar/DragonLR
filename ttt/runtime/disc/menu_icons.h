#pragma once
// item 82: BT3's main menu icons (mod bt3_menu_icons, Packfile/Menus/menu_main_bt3/icons_off.png, icons_play.png, icons_play_2.png).
// dragonballs.png (the seven balls of BT3's menu, for a future Shenron screen) travels too. The mode selector's icon atlas (menu_main 1x_mode_selector_xx.rhg/02.png; Character Reference: 09.png, tournament: 12.png, dragon balls: 15.png) is served with BT3's still icon
// per item and, on the item under the cursor, BT3's animated strip (decomp menu_a.c: 48x48 frames, a frame every 6 ticks at 60 Hz, item 3 every 3)
namespace mi {
static const int S = 4;
static const int BT3[10] = {0, 1, 3, 4, 5, 6, 9, 8, 2, 10};   // TTT item (7 Character Reference, 8 tournament, 9 dragon balls) -> BT3 item
static const int COLS[11] = {4, 4, 4, 5, 5, 5, 5, 4, 5, 5, 4};
static const float RECT[10][4] = {{0, 0, 43, 35}, {45, 2, 84.5f, 30}, {86, 2, 128, 30}, {0, 68, 44, 103}, {89, 37, 120, 66}, {5, 36, 41, 65}, {42, 38, 88, 65}, {0, 2, 36, 34}, {0, 2, 36, 34}, {0, 2, 36, 34}};   // AGS 08 clip of each item
static std::shared_ptr<gr::Img> off, play[2];
static int ready = -1;
static std::atomic<uint32_t> state{0};   // item under the cursor + 1 | frame << 8
static std::mutex m;
static std::map<uint32_t, int> kinds;   // texture id -> 0 atlas, 1 Character Reference, 2 tournament, 3 dragon balls, -1 other
static std::map<uint32_t, std::shared_ptr<gr::Img>> base;
static std::map<uint32_t, std::pair<uint32_t, std::shared_ptr<gr::Img>>> made;

static std::shared_ptr<gr::Img> load(const char* name) {
    std::string p = mod_path(disc_dir + "/Packfile/Menus/menu_main_bt3/" + name);
    std::vector<uint8_t> d;
    if (FILE* f = mods_fopen(p, "rb")) { uint8_t b[65536]; size_t n; while ((n = fread(b, 1, sizeof(b), f)) > 0) d.insert(d.end(), b, b + n); fclose(f); }
    int w = 0, h = 0, c = 0;
    uint8_t* px = d.empty() ? nullptr : stbi_load_from_memory(d.data(), (int)d.size(), &w, &h, &c, 4);
    if (!px) return nullptr;
    auto o = std::make_shared<gr::Img>();
    o->w = w; o->h = h; o->px.resize((size_t)w * h);
    memcpy(o->px.data(), px, o->px.size() * 4);
    stbi_image_free(px);
    return o;
}
static bool on() {   // the mod is enabled and has the three sheets (checked once)
    if (ready >= 0) return ready > 0;
    std::lock_guard<std::mutex> g(m);
    if (ready < 0) {
        off = load("icons_off.png"); play[0] = load("icons_play.png"); play[1] = load("icons_play_2.png");
        ready = off && play[0] && play[1] ? 1 : 0;
        if (ready) printf("iconos: iconos del menu principal de BT3 (hojas %dx%d, %dx%d, %dx%d)\n", off->w, off->h, play[0]->w, play[0]->h, play[1]->w, play[1]->h);
    }
    return ready > 0;
}
static int kind(uint32_t id) {
    std::lock_guard<std::mutex> g(m);
    auto it = kinds.find(id);
    if (it != kinds.end()) return it->second;
    const TexPng& t = tex_reg[id - 1];
    std::string k = lower(t.pak), n = lower(t.name);
    for (auto& ch : k) if (ch == '\\') ch = '/';
    int num = -1;
    size_t e = n.find('@');
    if (e == std::string::npos) e = n.rfind(".png");
    if (e != std::string::npos) { size_t a = e; while (a > 0 && isdigit((unsigned char)n[a - 1])) a--; if (a < e) num = atoi(n.c_str() + a); }
    bool sel = k.find("menu_main/1") != std::string::npos && k.find("_mode_selector_") != std::string::npos && ends_with(k, ".rhg");
    int r = !sel ? -1 : num == 2 ? 0 : num == 9 ? 1 : num == 12 ? 2 : num == 15 ? 3 : -1;
    kinds[id] = r;
    if (r >= 0) printf("iconos: textura %s (%s) de %s\n", t.name.c_str(), r == 0 ? "atlas de modos" : r == 1 ? "Referencia de personajes" : r == 2 ? "torneo" : "esferas", t.pak.c_str());
    return r;
}
static void draw(gr::Img& o, int it, int sel, int frame, float sx, float sy, bool psp) {
    const float* r = RECT[it];
    int x0 = (int)(r[0] * sx), y0 = (int)(r[1] * sy), x1 = (int)(r[2] * sx), y1 = (int)(r[3] * sy);
    x0 = std::max(0, x0); y0 = std::max(0, y0); x1 = std::min(o.w, x1); y1 = std::min(o.h, y1);
    for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) o.px[(size_t)y * o.w + x] = 0;
    int b = BT3[it];
    bool on = it == sel;
    const gr::Img& src = on ? *play[b / 10] : *off;
    float u0 = on ? frame * 48.0f : (b % 4) * 64.0f, v0 = on ? (b % 10) * 48.0f : (b / 4) * 64.0f, cell = on ? 48.0f : 64.0f;
    float u = std::min((float)(y1 - y0), (x1 - x0) * 6.0f / 7.0f) * cell / 48.0f * (it >= 7 ? 1.0f / 0.85f : 1.0f);   // the elements of the items with their own icon are drawn at 0.85 (AGS 08 states 14..19)   // a 48 px frame fills the item's box; BT3's still cell is 64 px
    int dh = (int)u, dw = (int)(u * 7.0f / 6.0f);   // PS2 pixels are 7/6 wide (512x448 shown at 4:3)
    if (dh <= 0 || dw <= 0) return;
    gr::Img c = gr::resample(src, u0, v0, u0 + cell, v0 + cell, dw, dh);
    int ox = (x0 + x1 - dw) / 2, oy = (y0 + y1 - dh) / 2;
    for (int y = 0; y < dh; y++) for (int x = 0; x < dw; x++) {
        int X = ox + x, Y = oy + y;
        if (X < x0 || Y < y0 || X >= x1 || Y >= y1) continue;
        uint32_t p = c.px[(size_t)y * dw + x];
        if (psp) p = (p & 0x00FFFFFFu) | ((((p >> 24) + 1) >> 1) << 24);
        o.px[(size_t)Y * o.w + X] = p;
    }
}
}

extern std::atomic<uint32_t> psp_icon_gen;
// main menu hook, every frame: the item under the cursor (-1 none) and BT3's frame of its strip; the GPU memos drop when it changes
void psp_mm_icons(int sel) {
    if (!mi::on()) return;
    static int last = -2;
    static auto t0 = std::chrono::steady_clock::now();
    auto now = std::chrono::steady_clock::now();
    if (sel != last) { last = sel; t0 = now; }
    int fr = 0;
    if (sel >= 0 && sel < 10) {
        int b = mi::BT3[sel];
        long long tick = std::chrono::duration_cast<std::chrono::milliseconds>(now - t0).count() * 60 / 1000;
        fr = (int)((tick / (b == 3 ? 3 : 6)) % mi::COLS[b]);
    }
    uint32_t st = (uint32_t)(sel + 1) | (uint32_t)fr << 8;
    if (mi::state.exchange(st, std::memory_order_relaxed) != st) psp_icon_gen.fetch_add(1, std::memory_order_relaxed);
}
static uint32_t mi_variant(uint32_t id) {
    if (!mi::on() || mi::kind(id) < 0) return 0;
    return 0x6D1C0B3Au ^ mi::state.load(std::memory_order_relaxed) * 0x9E3779B1u;
}
static bool mi_serve(uint32_t id, int* w, int* h, const uint32_t** px) {
    if (!mi::on()) return false;
    int k = mi::kind(id);
    if (k < 0) return false;
    uint32_t st = mi::state.load(std::memory_order_relaxed);
    const TexPng& t = tex_reg[id - 1];
    std::lock_guard<std::mutex> g(mi::m);
    auto& slot = mi::made[id];
    if (!slot.second || slot.first != st) {
        auto& b = mi::base[id];
        int W = std::max(1, t.width0) * mi::S, H = std::max(1, t.height0) * mi::S;
        if (!b) {   // the game's atlas at 4x once: the rest of it (scroll arrows) stays as it is
            gr::Img s; s.w = t.w; s.h = t.h; s.px = t.px;
            b = std::make_shared<gr::Img>(gr::resample(s, 0, 0, (float)t.w, (float)t.h, W, H));
        }
        auto o = std::make_shared<gr::Img>(*b);
        int sel = (int)(st & 0xFF) - 1, fr = (int)(st >> 8);
        float sx = (float)W / std::max(1, t.width0), sy = (float)H / std::max(1, t.height0);
        if (k == 0) for (int i = 0; i < 7; i++) mi::draw(*o, i, sel, fr, sx, sy, t.psp);
        else mi::draw(*o, 6 + k, sel, fr, sx, sy, t.psp);
        slot = {st, o};
    }
    *w = slot.second->w; *h = slot.second->h; *px = slot.second->px.data();
    return true;
}
