// Item 98, dragon balls of BT3 (mod with a DragonBalls folder): the balls owned, drawn in the main menu
struct DbSave { int balls = 0; std::set<std::string> got; };   // bits 0-6, as BT3's unlockFlags; ids of the characters and maps given by wishes
static DbSave db_s;
static bool db_easy() { static const bool v = getenv("TTT_DB_STORY") != nullptr; return v; }   // tests: free battle counts as story, every object and tournament gives the ball, own file
static std::string db_path() { const char* e = getenv("TTT_SAVE_DIR"); return std::string(e && *e ? e : "save") + (db_easy() ? "/dragonballs_test.txt" : "/dragonballs.txt"); }
static bool db_on() {
    static int v = -1; static uint32_t at = 0;
    uint32_t vb = psp_l32(0x08A78E14u);
    if (v < 0 || vb - at > 600) { v = !psp_cr_file("DragonBalls/balls.png").empty(); at = vb; }
    return v > 0;
}
static void db_store() {
    if (FILE* f = fopen(db_path().c_str(), "w")) { fprintf(f, "%d\n", db_s.balls); for (auto& s : db_s.got) fprintf(f, "%s\n", s.c_str()); fclose(f); }
    else printf("esferas: no se pudo guardar %s\n", db_path().c_str());
}
static void db_load() {
    static bool read = false;
    if (read) return;
    read = true;
    if (FILE* f = fopen(db_path().c_str(), "r")) { int b = 0; if (fscanf(f, "%d", &b) == 1) db_s.balls = b & 0x7F; char s[64]; while (fscanf(f, "%63s", s) == 1) db_s.got.insert(s); fclose(f); }
}
// TTT_DB_BALLS=N or N+M (tests, never saved): the first N balls, M more at each visit to the main menu
static int db_test = -1;
static int db_balls() { db_load(); return db_test >= 0 ? (1 << db_test) - 1 : db_s.balls; }
static bool db_seven() { return db_on() && db_balls() == 0x7F; }
// prize of a tournament, BT3's Bracket_DrawDragonBall: a random missing ball, by tournament (4 = Yamcha), place and level
static int db_prize(int tour, int level, int second) {
    static const int P[2][2][3] = {{{20, 30, 40}, {5, 10, 15}}, {{40, 50, 60}, {15, 20, 25}}};
    if (!db_on() || db_balls() == 0x7F) return -1;
    int own = db_balls(), n = 0, miss[7], pc = db_easy() ? 100 : P[tour == 4][second != 0][std::min(2, std::max(0, level))], r = rand() % 100;
    for (int i = 0; i < 7; i++) if (!(own >> i & 1)) miss[n++] = i;
    int b = r < pc ? miss[rand() % n] : -1;
    if (b >= 0) { db_s.balls |= 1 << b; db_store(); }
    printf("esferas: premio del torneo %d (%s, nivel %d): sale %d de %d%%, %s %d (0x%02X)\n", tour, second ? "segundo puesto" : "campeon", level, r, pc, b >= 0 ? "esfera" : "sin esfera", b + 1, db_s.balls);
    return b;
}
static bool db_has(const std::string& id) { return db_s.got.count(id) > 0; }
static void db_sync() { db_load(); ro_sync(db_has); st_sync(db_has); }
static bool db_visit() {
    db_sync();
    if (!db_on()) return false;
    if (const char* e = getenv("TTT_DB_BALLS")) if (*e) {
        int n = 0, m = 0;
        sscanf(e, "%d+%d", &n, &m);
        db_test = std::max(0, std::min(7, db_test < 0 ? n : db_test + m));
    }
    int b = db_balls(), n = 0;
    for (int i = 0; i < 7; i++) n += b >> i & 1;
    printf("esferas: %d de 7 en el menu principal (0x%02X)%s\n", n, b, db_test >= 0 ? ", de prueba" : "");
    return b == 0x7F;
}
static uint32_t db_desc(uint32_t lang) {
    static const char* T[2] = {"The seven Dragon Balls are together.|Summon Shenron and make a wish.", "Las siete Esferas del Dragón están reunidas.|Invoca a Shenlong y pide un deseo."};
    cr_setup();
    uint32_t a = cr_u16(T[mpm_li(lang)], 13);
    for (uint32_t p = a; psp_l16(p); p += 2) if (psp_l16(p) == '|') psp_s16(p, '\n');
    return a;
}

static BhTex db_tex{0, 0, 0};
static uint32_t db_w = 0, db_vb = 0;
static float db_a = 0;
static void db_seen_menu(uint32_t w) { db_w = w; db_vb = psp_l32(0x08A78E14u); }
// BT3's tray (256x64) and balls (256x128) at twice their size on one 512x512 texture: smooth edges on a big window
static void db_twice(const std::vector<uint32_t>& s, int w, int h, uint32_t* d, int stride) {
    static const float K[2][4] = {{-0.0703125f, 0.8671875f, 0.2265625f, -0.0234375f}, {-0.0234375f, 0.2265625f, 0.8671875f, -0.0703125f}};
    for (int y = 0; y < 2 * h; y++) for (int x = 0; x < 2 * w; x++) {
        int bx = (x + 1) / 2 - 1, by = (y + 1) / 2 - 1;   // the pixel at the left of this half
        const float *kx = K[x & 1 ? 0 : 1], *ky = K[y & 1 ? 0 : 1];
        float c[4] = {0, 0, 0, 0};
        for (int j = 0; j < 4; j++) for (int i = 0; i < 4; i++) {
            int X = bx - 1 + i, Y = by - 1 + j;
            if (X < 0 || Y < 0 || X >= w || Y >= h) continue;
            uint32_t p = s[(size_t)Y * w + X];
            float a = kx[i] * ky[j] * (float)(p >> 24);
            c[3] += a;
            for (int q = 0; q < 3; q++) c[q] += a * (float)(p >> 8 * q & 0xFF);
        }
        uint32_t o = 0;
        if (c[3] >= 0.5f) {
            for (int q = 0; q < 3; q++) o |= (uint32_t)std::max(0.0f, std::min(255.0f, c[q] / c[3] + 0.5f)) << 8 * q;
            o |= (uint32_t)std::min(255.0f, c[3] + 0.5f) << 24;
        }
        d[(size_t)y * stride + x] = o;
    }
}
static bool db_pic() {
    if (db_tex.a) return true;
    static bool bad = false;
    if (bad) return false;
    std::vector<uint32_t> tray, balls, px(512 * 512, 0);
    int w = 0, h = 0, W = 0, H = 0;
    if (!sm_file(psp_cr_file("DragonBalls/tray.png"), tray, &w, &h) || w != 256 || h != 64 || !sm_file(psp_cr_file("DragonBalls/balls.png"), balls, &W, &H) || W != 256 || H != 128) {
        bad = true;
        printf("esferas: tray.png o balls.png no se pudo leer\n");
        return false;
    }
    uint32_t a = psp_alloc_try(512 * 512 * 4);
    if (!a) return false;
    db_twice(tray, w, h, px.data(), 512);
    db_twice(balls, W, H, px.data() + 128 * 512, 512);
    tn_edges(px, 512, 512);
    memcpy(psp_p(a), px.data(), px.size() * 4);
    db_tex = {a, 512, 512, 512, 512};
    return true;
}
// after the frame's scene: BT3's tray under the wheel, right of its arrow, with a slot per ball
static bool wi_busy();   // wish.inc
static void wi_frame(const Ctx& c);
static void wi_scene(Ctx& c);
static void db_draw(Ctx& c) {
    wi_scene(c);
    if (!db_w) return;
    if (psp_l32(0x08A78E14u) - db_vb > 3 || cr_w || tn_busy()) {   // out of the main menu: the texture goes back to the pool
        if (db_tex.a) { psp_free(db_tex.a); db_tex.a = 0; }
        db_w = 0; db_a = 0;
        return;
    }
    int own = db_balls(), st = mpm_cur_state(psp_l32(db_w + 0x78));
    db_a = st == 1 ? std::min(1.0f, db_a + 0.08f) : std::max(0.0f, db_a - 0.12f);
    if (db_a <= 0 || !db_pic()) return;
    if (!bh_vbuf) bh_vbuf = psp_reserve(BH_VSIZE);
    uint32_t list = mpm_call(c, 0x08838054u, 0);
    if (!list) return;
    mpm_call(c, 0x08A6495Cu, 0, 0, 480, 272);
    float t = (float)(psp_time_us() / 1000 % 3600000) / 1000.0f;
    uint32_t al = (uint32_t)(255 * db_a) << 24;
    const float SX = 0.79f, SY = SX * 6.0f / 7.0f, X0 = 106.0f - 3 * SX, Y0 = 161.6f - 13 * SY + (1.0f - db_a) * 6.0f;   // screen units per BT3 pixel, corner of the tray's image
    bh_begin();
    bh_quad(&db_tex, 0, 512, 0, 128, X0, X0 + 256 * SX, Y0, Y0 + 64 * SY, al | 0xFFFFFFu);
    for (int pass = 0; pass < (own == 0x7F ? 2 : 1); pass++) for (int i = 0; i < 7; i++) {
        if (!(own >> i & 1)) continue;
        float k = own == 0x7F ? std::max(0.0f, std::sin(t * 4.0f - i * 0.7f)) : 0.0f;   // the seven together shine in turn
        float x = X0 + (46.0f + 21.8f * i) * SX, y = Y0 + 34.0f * SY, u = (float)(i % 4 * 128), v = (float)(128 + i / 4 * 128);
        uint32_t g = (uint32_t)(150 * k), col = pass ? al | g << 16 | g << 8 | g : al | 0xFFFFFFu;
        if (!pass || g) bh_quad(&db_tex, u, u + 128, v, v + 128, x - 32 * SX, x + 32 * SX, y - 32 * SY, y + 32 * SY, col, pass != 0);
    }
    bh_end();
    mpm_call(c, 0x08838120u, list);
    mpm_call(c, 0x08837F54u, 0x08B4E690u, list, 0);
}

// Story mode: BT3's rule (BtlStage_DestroyObj). A battle holds the lowest missing ball; an object broken by the player gives it 1 time in 8, kept if the battle is won.
// The game still has this code at 0x089B8210, but its HUD mark writes through a pointer that is never set: its pending ball (setup +0x20) stays 0 and the port does it
struct DbBattle { bool on = false, got = false, kept = false; int pend = 0, ph = -1, broken = 0; };
static DbBattle db_b;
static BhTex db_mk{0, 0, 0};
static uint32_t db_objs(int* n) {
    uint32_t st = psp_l32(0x08A7E678u);
    if (!guest_ptr(st)) return 0;
    *n = (int)psp_l32(st + 0x58);
    uint32_t o = psp_l32(st + 0x5C);
    return guest_ptr(o) && *n > 0 && *n <= 256 ? o : 0;
}
static void db_mark_free() { if (db_mk.a) { psp_free(db_mk.a); db_mk.a = 0; } }
static void db_mark_load() {
    std::vector<uint32_t> s, px(64 * 64, 0); int w = 0, h = 0;
    if (db_mk.a || !sm_file(psp_cr_file("DragonBalls/mark.png"), s, &w, &h) || w != 32 || h != 32) return;
    uint32_t a = psp_alloc_try(64 * 64 * 4);
    if (!a) return;
    db_twice(s, w, h, px.data(), 64);
    tn_edges(px, 64, 64);
    memcpy(psp_p(a), px.data(), px.size() * 4);
    db_mk = {a, 64, 64, 64, 64};
}
static void db_tick(const Ctx& c) {
    wi_frame(c);
    uint32_t m = psp_l32(0x08A7EA50u), sc = guest_ptr(m) ? psp_l32(m + 0x10) : 0;
    if ((sc != 5 && !(db_easy() && sc == 6)) || psp_l32(0x08B48A28u) != 0 || !db_on()) {
        if (db_b.on) { db_b = DbBattle(); db_mark_free(); }
        return;
    }
    int ph = bh_phase();
    if (ph < 0 || ph > 7) return;
    if ((!db_b.on || (ph < 3 && db_b.ph >= 3)) && ph <= 4 && battle_active()) {   // a battle starts, or starts again
        db_b = DbBattle(); db_b.on = true;
        int own = db_balls(), n = 0;
        for (int i = 6; i >= 0; i--) if (!(own >> i & 1)) db_b.pend = i + 1;
        db_objs(&n);
        if (db_b.pend) { db_mark_load(); if (!bh_vbuf) bh_vbuf = psp_reserve(BH_VSIZE); }
        printf("esferas: combate de historia en %s, %d objetos rompibles, esfera pendiente %d\n", dc_map_name(c, 1).c_str(), n, db_b.pend);
    }
    if (!db_b.on) return;
    if (ph != db_b.ph) {
        db_b.ph = ph;
        if (ph >= 5) printf("esferas: fase %d, resultado %u, esfera %s\n", ph, psp_l32(0x08B49028u), db_b.got ? "encontrada" : "no");
    }
    if (db_b.got && !db_b.kept && (psp_l32(0x08B49028u) & 3) == 1) {
        db_b.kept = true;
        db_s.balls |= 1 << (db_b.pend - 1);
        db_store();
        printf("esferas: combate ganado, esfera %d guardada (0x%02X)\n", db_b.pend, db_s.balls);
    }
}
static void db_break(Ctx& c, void (*orig)(Ctx&)) {
    int who = (int)c.r[4], idx = (int)c.r[5], n = 0;
    uint32_t t = db_b.on && db_b.pend && !db_b.got ? db_objs(&n) : 0, o = t && idx >= 0 && idx < n ? t + 0x50u * (uint32_t)idx : 0;
    if (!o || (psp_l32(o) & 1)) { orig(c); return; }
    orig(c);
    if (!(psp_l32(o) & 1)) return;
    bool cpu = who < 0 || (mpm_call(c, 0x0898FCA0u, (uint32_t)who) & 0xFF), marked = false;
    for (int i = 0; i < n; i++) marked = marked || (psp_l32(t + 0x50u * (uint32_t)i + 0x34) & 0x20000000u);   // BT3 maps say which objects can hold it; TTT's say nothing
    bool can = !marked || (psp_l32(o + 0x34) & 0x20000000u);
    db_b.got = !cpu && can && (db_easy() || ((rand() >> 8) & 7) == 0);
    printf("esferas: objeto %d de %d roto por %s%s%s\n", idx + 1, n, who < 0 ? "una rafaga" : cpu ? "la CPU" : "el jugador", can ? "" : ", sin marca de esfera", db_b.got ? ", tiene la esfera" : "");
    if (db_b.got) mpm_call(c, 0x088530B4u, 0, 0x891A);   // BT3's sound, in the empty entry TTT left for it (sfx_empty_2)
}
static void db_mark() {
    if (!db_b.got || !db_mk.a || bh_vpass >= 0 || bh_phase() < 4 || bh_phase() > 5) return;
    float y = !bh_on ? 36.0f : bh_sz ? 42.0f : 53.0f * BH_SY, h = 32.0f * BH_SY, w = 32.0f * BH_SX;
    bh_begin(true);
    bh_quad(&db_mk, 0, 64, 0, 64, 240 - w / 2, 240 + w / 2, y - h / 2, y + h / 2);
    bh_end();
}
