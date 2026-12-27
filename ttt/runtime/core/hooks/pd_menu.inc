// item 90 mode menu in Training's own selector (overlay 48_30, AGS 68 edited to 3 rows): Tag Team / PD / Battle guide
static uint32_t pdm_obj = 0, pdm_row3 = 0, pdm_mem = 0;
static int pdm_sel = 0;

static uint32_t pdm_name(int k) { return pdm_mem + 0x10 * k; }   // menu_01, menu_02, menu_03, setsumei, text_setsumei
static uint32_t pdm_text_buf() { return pdm_mem + 0x100; }

static void pdm_setup_mem() {
    if (pdm_mem) return;
    pdm_mem = psp_reserve(0x200);
    static const char* n[5] = {"menu_01", "menu_02", "menu_03", "setsumei", "text_setsumei"};
    for (int k = 0; k < 5; k++) memcpy(psp_p(pdm_name(k)), n[k], strlen(n[k]) + 1);
}

static void pdm_state(const Ctx& c, uint32_t h, int st) {
    if (!h) return;
    uint32_t step = cl_call(c, 0x08837A0Cu, 0, 0, 0, 0, 0, 0);
    mpm_wf(h + 0x10, (float)(int32_t)step);
    uint32_t cur = psp_l32(h);
    if (cur) mpm_wf(cur + 0x2C, 0.0f);
    uint32_t list = psp_l32(h + 4), n = psp_l32(h + 0xC), inst = 0;
    for (uint32_t i = 0; i < n; i++) if ((int)psp_l32(list + 8 * i) == st) { inst = psp_l32(list + 8 * i + 4); break; }
    psp_s32(h, inst);
    if (inst) mpm_wf(inst + 0x2C, 0.0f);
}

// 0x08A8EE04: rows attached to the root's menu_0N slots, state 6 + 2 row (+1 under the cursor)
static void pdm_rows(const Ctx& c, uint32_t o) {
    uint32_t root = psp_l32(o + 0x6C), ri = root ? psp_l32(root) : 0, rs = ri ? psp_l32(ri + 0x30) : 0;
    uint32_t h[3] = {psp_l32(o + 0x7C), psp_l32(o + 0x84), pdm_row3};
    for (int k = 0; k < 3; k++) {
        if (!h[k]) continue;
        psp_s32(h[k] + 8, rs ? cl_call(c, 0x08840DC4u, rs, pdm_name(k), 0, 0, 0, 0) : 0);
        pdm_state(c, h[k], 6 + 2 * k + (pdm_sel == k));
    }
}

static int pdm_step(int sel, int d) {
    int s = (sel + d + 3) % 3;
    if (s == 1 && !pd_menu_on()) s = (s + d + 3) % 3;
    return s;
}

// PD: rows 0 and 3 (1 vs 1) set as the team screen's confirm leaves them, start at the character select (G+0x2E8 = 0)
static void pdm_pick(uint32_t o, int mode) {
    uint32_t W = psp_l32(o + 0xA0), G = 0x08B63D88u;
    bool was_pd = pd_choice == 1;
    pd_choice = mode;
    psp_s32(G + 0x2E8, mode ? 0 : 1);
    if (W && (mode || was_pd))
        for (int r = 0; r < 4; r++) {
            uint32_t row = W + 0xBC + 0x6C * r;
            psp_s32(row + 0x44, mode ? (r == 0 || r == 3) : 1);
            if (mode) { psp_s32(row + 0x48, 1); psp_s32(row + 0x58, r ? 0xFFFFFFFFu : 0); }
        }
    printf("menu: entrenamiento, modo %s%s\n", mode ? "PD (1 vs 1, directo a la seleccion)" : "Tag Team", W ? "" : " sin W");
}

// W page callback 0x08A8D6CC (a0 W, a1 1 = back, a2 cursor): in PD the character select's back leaves like the team screen's
static bool pdm_page(Ctx& c) {
    uint32_t W = c.r[4], cur = c.r[6];
    if (pd_choice != 1 || !pdm_obj || W != psp_l32(pdm_obj + 0xA0) || c.r[5] != 1) return false;
    if (cl_call(c, 0x08A064F0u, cur, 0, 0, 0, 0, 0) != 1 || cl_call(c, 0x08A065BCu, cur, 5, 0, 0, 0, 0)) return false;
    for (int k = 0; k < 3; k++) cl_call(c, 0x089D161Cu, psp_l32(W + 0x84 + 4 * k), 0, 0, 0, 0, 0);
    cl_call(c, 0x08A064B0u, cur, 0xFFFFFFFFu, 0, 0, 0, 0);
    uint32_t bg = psp_l32(W + 0x2F4);   // W background: back from the select as the game's own select -> team screen (after a battle it is left in the select's state)
    int was = bg ? mpm_cur_state(psp_l32(bg + 0x7C)) : -9;
    int len = -1;
    if (bg) {
        cl_call(c, 0x08A873DCu, bg, 0, 0, 0, 0, 0); cl_call(c, 0x08A8642Cu, bg, 0, 0, 0, 0, 0);
        uint32_t h = psp_l32(bg + 0x7C), in = guest_ptr(h) ? psp_l32(h) : 0, a = guest_ptr(in) ? psp_l32(in + 0x30) : 0;   // its transition at the last frame: the selector shows the background at once
        a = guest_ptr(a) ? psp_l32(a) : 0; a = guest_ptr(a) ? psp_l32(a + 0x198) : 0;
        if (guest_ptr(a)) { len = (int)psp_l32(a + 0x3C); if (len > 1 && len < 600) mpm_wf(in + 0x2C, (float)(len - 1)); }
    }
    cl_call(c, 0x089D161Cu, W, 0, 0, 0, 0, 0);
    printf("menu: entrenamiento PD, atras en la seleccion: vuelve al selector de modo (fondo del W en estado %d -> %d, %d cuadros)\n", was, bg ? mpm_cur_state(psp_l32(bg + 0x7C)) : -9, len);
    c.r[2] = 0;
    return true;
}

// 0x08A8F368: up/down with wrap, confirm 6 (free training) for Tag Team / PD or 4 (guide), back 0xA
static void pdm_input(const Ctx& c, uint32_t o) {
    uint32_t pad = 0x08B4E990u, rep = psp_l32(pad + 0x34);
    if (rep & 0xC) {
        cl_call(c, 0x0881B170u, 1, 3, 0, 0, 0, 0);
        pdm_sel = pdm_step(pdm_sel, (rep & 8) ? -1 : 1);
        pdm_rows(c, o);
        return;
    }
    uint32_t e = psp_l32(pad + 0x30);
    if (e & psp_l32(0x08A793D4u)) {
        cl_call(c, 0x0881B170u, 1, 6, 0, 0, 0, 0);
        psp_s32(o + 0x8C, pdm_sel == 2 ? 4 : 6);
        if (pdm_sel < 2) pdm_pick(o, pdm_sel);
    } else if (e & psp_l32(0x08A793D0u)) {
        cl_call(c, 0x0881B170u, 1, 0, 0, 0, 0, 0);
        psp_s32(o + 0x8C, 0xA);
    }
}

static uint32_t pdm_desc(const Ctx& c, int mode) {
    static const char* T[2][2] = {{"Team battles of up to 2vs2.", "1vs1 battles with teams of up to 5 fighters."},
                                  {"Combate por equipos de hasta 2vs2.", "Combates 1vs1 con equipos de hasta 5 luchadores."}};
    const char* s = T[cl_call(c, 0x0884F328u, 0, 0, 0, 0, 0, 0) == 2 ? 1 : 0][mode & 1];
    uint32_t str = pdm_text_buf();
    int n = 0;
    for (; s[n] && n < 120; n++) psp_s16(str + 2 * n, (uint8_t)s[n]);
    psp_s16(str + 2 * n, 0);
    return str;
}

static void pdm_text(const Ctx& c, uint32_t o) {
    uint32_t box = psp_l32(o + 0xA4);
    if (!box) return;
    uint32_t str = pdm_sel == 2 ? cl_call(c, 0x0883EE74u, 0x59D8, 0xFFFFFFFFu, 0, 0, 0, 0) : pdm_desc(c, pdm_sel);
    if (!str) return;
    uint32_t x = cl_call(c, 0x08A8726Cu, box, 0, 0, 0, 0, 0);
    cl_call(c, 0x08A8FC1Cu, o, 0x08A907D0u, str, x, 0xBE, 0);
}

static bool pdm_wrap(uint32_t dir, Ctx& c, void (*orig)(Ctx&)) {
    uint32_t o = c.r[4];
    Ctx c0 = c;
    if (dir == 0x08A8EAFCu) {
        orig(c);
        pdm_setup_mem();
        pdm_obj = o;
        pdm_row3 = cl_call(c0, 0x089BFDF4u, 0x54, 0, 0, 0, 0, 0);
        if (pdm_row3) cl_call(c0, 0x089D1EE8u, pdm_row3, psp_l32(o + 0x80), 0, 11, 0, 0);
        psp_s32(o + 0x94, 2);   // no native description: the port draws the three
        pdm_sel = psp_l32(o + 0x8C) == 2 ? 0 : pd_choice;
        if (pdm_sel == 1 && !pd_menu_on()) pdm_sel = 0;
        printf("menu: entrenamiento, selector de modo con 3 filas (fila 3 en 0x%08X), fila %d\n", pdm_row3, pdm_sel);
        return true;
    }
    if (dir == 0x08A8D6CCu) return pdm_page(c);
    if (o != pdm_obj || !o) return false;
    if (dir == 0x08A8E950u) {
        if (pdm_row3) cl_call(c, 0x089D248Cu, pdm_row3, 3, 0, 0, 0, 0);
        pdm_row3 = pdm_obj = 0;
        orig(c);
        return true;
    }
    if (dir == 0x08A8EE04u) { pdm_rows(c, o); return true; }
    if (dir == 0x08A8F368u) { pdm_input(c, o); return true; }
    bool live = !psp_l8(o + 0x9C) && pdm_row3;
    if (live) { uint32_t r2 = psp_l32(o + 0x84); psp_s8(pdm_row3 + 0x15, r2 ? psp_l8(r2 + 0x15) : 0); }
    if (dir == 0x08A8FA08u) { orig(c); if (live) mpm_advance(c0, pdm_row3); return true; }
    if (dir == 0x08A8FD0Cu) { psp_s32(o + 0x94, 2); orig(c); if (live) { mpm_draw_holder(c0, pdm_row3); pdm_text(c0, o); } return true; }
    return false;
}

// item 90 mode menu in Free battle (overlay 24_18, W vtable 0x08A83C50): AGS 16 / RHG 17 of menu_free_battle (root 0..4, box 5,
// Tag Team 6/7, PD 8/9) drawn over W's own background before its team screen
enum { FB_OFF, FB_OPEN, FB_NORMAL, FB_NEXT, FB_CLOSE };
static uint32_t fbm_w = 0, fbm_hnd = 0, fbm_h[4];   // root, box, Tag Team, PD
static int fbm_phase = FB_OFF, fbm_sel = 0;
static bool fbm_arm = false;

static uint32_t fbm_cur(int p) { return psp_l32(fbm_w + 0x70 + 4 * p); }
static bool fbm_hidden(const Ctx& c) {
    uint32_t e = psp_l32(fbm_w + 0x40) + 0x40;
    return cl_call(c, psp_l32(e + 4), fbm_w + (uint32_t)(int32_t)(int16_t)psp_l16(e), 0, 0, 0, 0, 0) != 0;
}

static void fbm_attach(const Ctx& c) {
    uint32_t ri = psp_l32(fbm_h[0]), rs = ri ? psp_l32(ri + 0x30) : 0;
    static const int nm[4] = {-1, 3, 0, 1};
    for (int k = 1; k < 4; k++) psp_s32(fbm_h[k] + 8, rs ? cl_call(c, 0x08840DC4u, rs, pdm_name(nm[k]), 0, 0, 0, 0) : 0);
}
static void fbm_rows(const Ctx& c) {
    for (int k = 0; k < 2; k++) pdm_state(c, fbm_h[2 + k], 6 + 2 * k + (fbm_sel == k));
    fbm_attach(c);
}
// navbar of W (+0x2FC) on the 'guide' slot of its background: confirm and back, as the multiplayer selector
static void fbm_nav(const Ctx& c, bool first) {
    uint32_t nav = psp_l32(fbm_w + 0x2FC), bg = psp_l32(fbm_w + 0x2F4), bi = bg ? psp_l32(bg) : 0;
    uint32_t slot = bi ? cl_call(c, 0x08840DC4u, psp_l32(bi + 0x30), 0x08A83D78u, 0, 0, 0, 0) : 0, tb = pdm_mem + 0x80;
    if (!nav || !slot) return;
    psp_s32(tb, 6); psp_s32(tb + 4, 1); mpm_wf(tb + 8, 1.0f);
    psp_s32(tb + 12, 5); psp_s32(tb + 16, 0); mpm_wf(tb + 20, 1.0f);
    cl_call(c, first ? 0x08A10CFCu : 0x08A10DE8u, nav, slot, 2, tb, 0, 0);
}
static int fbm_ticks = 0, fbm_draws = 0;
static void fbm_probe(const Ctx& c, const char* where) {
    static int logs = 0;
    if (logs++ >= 2) return;
    printf("menu: batalla libre, sonda %s: %d cuadros, %d dibujos, oculto %d\n", where, fbm_ticks, fbm_draws, (int)fbm_hidden(c));
    for (int k = 0; k < 5; k++) {
        uint32_t h = k < 4 ? fbm_h[k] : psp_l32(fbm_w + 0x2F4), i = h ? psp_l32(h) : 0, sl = h ? psp_l32(h + 8) : 0;
        printf("  holder %d 0x%08X: inst 0x%08X estado %d cuadro %.1f vis %u/%u ranura 0x%08X (%d, %d) pos %.1f %.1f escala %.2f %.2f color %.2f %.2f %.2f %.2f z %u obj 0x%08X\n",
               k, h, i, mpm_cur_state(h), i ? mpm_f(i + 0x2C) : -1.0f, h ? psp_l8(h + 0x14) : 0, h ? psp_l8(h + 0x15) : 0, sl, sl ? (int)psp_l32(sl + 0xE4) : 0, sl ? (int)psp_l32(sl + 0xE8) : 0,
               h ? mpm_f(h + 0x18) : 0, h ? mpm_f(h + 0x1C) : 0, h ? mpm_f(h + 0x20) : 0, h ? mpm_f(h + 0x24) : 0, h ? mpm_f(h + 0x40) : 0, h ? mpm_f(h + 0x44) : 0,
               h ? mpm_f(h + 0x48) : 0, h ? mpm_f(h + 0x4C) : 0, h ? psp_l32(h + 0x50) : 0, i ? psp_l32(i + 0x30) : 0);
    }
}

// W's character background (W+0x300, class 0x089FFDDC): state +0x48 0 in, 1 shown, 3 / 4 the plain select background. W asks for it only once,
// in its first state (0x08A8179C): a W that starts on the select (after a battle) leaves it in 4, so the mode menu asks for 0 (0x08A006CC)
static void fbm_bg_show(const Ctx& c) {
    uint32_t bg = fbm_w ? psp_l32(fbm_w + 0x300) : 0;
    if (!guest_ptr(bg)) return;
    uint32_t st = psp_l32(bg + 0x48), nx = psp_l32(bg + 0x50);
    if (st > 1 || nx > 1) cl_call(c, 0x08A006CCu, bg, 0, 0, 0, 0, 0);
    static int logs = 0;
    if (logs++ < 8) printf("menu: batalla libre, fondo de personajes en estado %d (siguiente %d)%s\n", (int)st, (int)nx, st > 1 || nx > 1 ? ": pedido el estado 0" : "");
}

static void fbm_open(const Ctx& c, int st) {
    fbm_bg_show(c);
    fbm_nav(c, st == 0);
    pdm_state(c, fbm_h[0], st);
    pdm_state(c, fbm_h[1], 5);
    fbm_rows(c);
    fbm_phase = FB_OPEN;
}

static void fbm_cursors(const Ctx& c, uint32_t st) { for (int p = 0; p < 4; p++) if (fbm_cur(p)) cl_call(c, 0x08A064B0u, fbm_cur(p), st, 0, 0, 0, 0); }

// confirm: Tag Team = the team screen as the game opens it; PD = rows 0 and 3 straight to the character select (state 0 ok path)
static void fbm_go(const Ctx& c) {
    uint32_t W = fbm_w;
    bool was_pd = pd_choice == 1;
    pd_choice = fbm_sel;
    for (int r = 0; r < 4 && (fbm_sel || was_pd); r++) {
        uint32_t row = W + 0xBC + 0x6C * r;
        psp_s32(row + 0x44, fbm_sel ? (r == 0 || r == 3) : 1);
        if (fbm_sel) { psp_s32(row + 0x48, 1); psp_s32(row + 0x58, r ? 0xFFFFFFFFu : 0); }
    }
    if (!fbm_sel) {
        fbm_cursors(c, 0);
        cl_call(c, 0x089D15F0u, psp_l32(W + 0x80), 0, 0, 0, 0, 0);
        cl_call(c, 0x08A8195Cu, W, 0, 0, 0, 0, 0);
    } else {
        if (fbm_cur(0)) cl_call(c, 0x08A064B0u, fbm_cur(0), 1, 0, 0, 0, 0);   // J1 only, as the team screen's confirm: the select is driven by his pad
        uint32_t e = psp_l32(W + 0x40) + 0x110;
        cl_call(c, psp_l32(e + 4), W + (uint32_t)(int32_t)(int16_t)psp_l16(e), 0, 0, 0, 0, 0);
        for (int k : {0x84, 0x8C, 0x88}) cl_call(c, 0x089D15F0u, psp_l32(W + k), 0, 0, 0, 0, 0);
        cl_call(c, 0x08A8195Cu, W, 0, 1, 0, 0, 0);
    }
    printf("menu: batalla libre, modo %s\n", fbm_sel ? "PD (1 vs 1, directo a la seleccion)" : "Tag Team");
}

static void fbm_input(const Ctx& c) {
    uint32_t pad = 0x08B4E990u, rep = psp_l32(pad + 0x34), e = psp_l32(pad + 0x30);
    if (rep & 0xC) {
        cl_call(c, 0x0881B170u, 1, 3, 0, 0, 0, 0);
        fbm_sel ^= 1;   // two rows: up on the first goes to the last and down on the last to the first
        fbm_rows(c);
    } else if (e & psp_l32(0x08A793D4u)) {
        cl_call(c, 0x0881B170u, 1, 6, 0, 0, 0, 0);
        pdm_state(c, fbm_h[0], 3);
        fbm_phase = FB_NEXT;
    } else if (e & psp_l32(0x08A793D0u)) {
        cl_call(c, 0x0881B170u, 1, 0, 0, 0, 0, 0);
        pdm_state(c, fbm_h[0], 2);
        fbm_phase = FB_CLOSE;
    }
}

static void fbm_tick(const Ctx& c) {
    if (++fbm_ticks == 40) fbm_probe(c, "en el cuadro 40");
    for (int k = 0; k < 4; k++) mpm_advance(c, fbm_h[k]);
    bool end = mpm_ended(c, fbm_h[0]);
    if (fbm_phase == FB_OPEN && end) { pdm_state(c, fbm_h[0], 1); fbm_phase = FB_NORMAL; }
    else if (fbm_phase == FB_NORMAL) fbm_input(c);
    else if (fbm_phase == FB_NEXT && end) { fbm_phase = FB_OFF; fbm_go(c); }
    else if (fbm_phase == FB_CLOSE && end) {
        fbm_phase = FB_OFF;
        cl_call(c, 0x089D161Cu, fbm_w, 0, 0, 0, 0, 0);
        printf("menu: batalla libre, atras en el selector de modo: sale al menu principal\n");
    }
    fbm_attach(c);
}

static void fbm_draw(const Ctx& c) {
    fbm_draws++;
    for (int k = 0; k < 4; k++) mpm_draw_holder(c, fbm_h[k]);
    uint32_t font = psp_l32(0x08A78EECu), bi = psp_l32(fbm_h[1]);
    if (!font || !bi || (fbm_phase != FB_OPEN && fbm_phase != FB_NORMAL)) return;
    uint32_t slot = cl_call(c, 0x08840DC4u, psp_l32(bi + 0x30), pdm_name(4), 0, 0, 0, 0);
    cl_call(c, 0x08832448u, font, 0, 0, 0, 0, 0);
    mpm_font_at(c, font, slot, pdm_desc(c, fbm_sel));
    cl_call(c, 0x08832500u, font, 0, 0, 0, 0, 0);
}

static void fbm_free(const Ctx& c) {
    for (int k = 0; k < 4; k++) if (fbm_h[k]) cl_call(c, 0x089D248Cu, fbm_h[k], 3, 0, 0, 0, 0);
    if (fbm_hnd) cl_call(c, 0x08840640u, 0x08B48200u, fbm_hnd, 0, 0, 0, 0);
    memset(fbm_h, 0, sizeof fbm_h);
    fbm_w = fbm_hnd = 0;
    fbm_phase = FB_OFF;
}

// W's children draw after W itself: the background with characters (W+0x300, class 0x089FFDDC) would cover the menu
static bool fbm_bg_draw(Ctx& c, void (*orig)(Ctx&)) {
    if (!fbm_w || fbm_phase == FB_OFF || c.r[4] != psp_l32(fbm_w + 0x300)) return false;
    Ctx c0 = c;
    orig(c);
    if (!fbm_hidden(c0)) fbm_draw(c0);
    return true;
}

static bool fbm_wrap(uint32_t dir, Ctx& c, void (*orig)(Ctx&)) {
    uint32_t W = c.r[4];
    Ctx c0 = c;
    if (dir == 0x08A82578u) {   // W setup (pak loaded)
        bool on = pd_menu_on() && !lmp_cfg_on, fresh = psp_l32(0x08B63D88u + 0x2E8) != 0;
        fbm_arm = on && fresh;
        orig(c);
        fbm_arm = false;
        if (!on) return true;
        if (fbm_w) fbm_free(c0);
        pdm_setup_mem();
        fbm_w = W;
        uint32_t pak = psp_l32(psp_l32(W + 0x60) + 0x14);
        if (!psp_l32(0x08B48A08u)) { psp_s32(0x08B48A08u, 1); cl_call(c0, 0x088402C0u, 0x08B48200u, 0, 0, 0, 0, 0); }
        fbm_hnd = cl_call(c0, 0x088404D8u, 0x08B48200u, pak, 16, 17, 0, 0);
        for (int k = 0; k < 4; k++) {
            fbm_h[k] = fbm_hnd ? cl_call(c0, 0x089BFDF4u, 0x54, 0, 0, 0, 0, 0) : 0;
            if (fbm_h[k]) cl_call(c0, 0x089D1EE8u, fbm_h[k], fbm_hnd, 0, 9, 0, 0);
        }
        if (!fbm_h[0] || !fbm_h[3]) {
            printf("menu: batalla libre, sin selector de modo (AGS 16 handle 0x%08X)\n", fbm_hnd);
            fbm_free(c0);
            if (fresh) cl_call(c0, 0x089D15F0u, psp_l32(W + 0x80), 0, 0, 0, 0, 0);
            return true;
        }
        fbm_sel = pd_choice;
        if (fresh) { fbm_cursors(c0, 0xFFFFFFFFu); fbm_open(c0, 0); }
        printf("menu: batalla libre, selector de modo %s (AGS 16 handle 0x%08X)\n", fresh ? "abierto" : "listo para volver", fbm_hnd);
        return true;
    }
    if (!fbm_w || W != fbm_w) return false;
    if (dir == 0x08A83638u) { fbm_free(c0); orig(c); return true; }
    if (dir == 0x08A822E8u) { orig(c); if (fbm_phase != FB_OFF && !fbm_hidden(c0)) fbm_tick(c0); return true; }
    if (dir == 0x08A82F74u && c.r[5] == 1) {   // back on the team screen (Tag Team) or on the character select (PD) returns here
        uint32_t cur = c.r[6], st = cl_call(c, 0x08A064F0u, cur, 0, 0, 0, 0, 0);
        if (st == 0) {
            cl_call(c, 0x089D161Cu, psp_l32(W + 0x80), 0, 0, 0, 0, 0);
            fbm_cursors(c0, 0xFFFFFFFFu);
        } else if (st == 1 && pd_choice == 1) {
            for (int k : {0x84, 0x88, 0x8C}) cl_call(c, 0x089D161Cu, psp_l32(W + k), 0, 0, 0, 0, 0);
            fbm_cursors(c0, 0xFFFFFFFFu);
            cl_call(c, 0x08A8195Cu, W, 0, 0, 0, 0, 0);
        } else {
            static int logs = 0;
            if (logs++ < 6) printf("menu: batalla libre, atras en el estado %u (modo %d): sigue el juego\n", st, pd_choice);
            return false;
        }
        fbm_sel = pd_choice;
        fbm_open(c0, 4);
        printf("menu: batalla libre, atras desde %s: vuelve al selector de modo\n", st ? "la seleccion PD" : "la pantalla de equipos");
        c.r[2] = 0;
        return true;
    }
    return false;
}

// ---- LAN room rule (item 90): Crear nueva sala (56_38 child +0x254) cycles Tag Team / Batalla PD / Supervivencia on its mode
// row. The game keeps its two modes (+0xA4: 0 free battle, 1 battle select); PD is free battle limited to 2 players, the rule
// travels with the host's HELLO (P_RULE). Mode values: AGS 32 of 57_menu_multiplayer.pak, states 0/1 Supervivencia, 2/3 Tag
// Team, 8/9 Batalla PD (focused / not focused).
static void cr_setup();
bool psp_net_lan_pd();
bool psp_net_lan_host_pd();
bool net_online_on();
static uint32_t cr_u16(const std::string& s, int buf);
void psp_net_lan_rule(int pd);
int psp_net_rule_of(const uint8_t* mac);
static int lan_mode = 0;   // 0 Tag Team, 1 PD battle, 2 Survival
static uint32_t lan_o = 0, lan_h = 0;   // the game's mode holder (+0x84) only has states 0..3: a holder of ours keeps 8/9
static void lan_sync(uint32_t o) { if (psp_l8(o + 0xA4)) lan_mode = 2; else if (lan_mode == 2) lan_mode = 0; }
static uint32_t lan_find(uint32_t h, uint32_t id) {
    if (!h) return 0;
    uint32_t tb = psp_l32(h + 4);
    int n = (int)psp_l32(h + 0xC);
    for (int i = 0; i < n && i < 64; i++) if (psp_l32(tb + 8 * i) == id) return psp_l32(tb + 8 * i + 4);
    return 0;
}
static void lan_state(uint32_t o) {
    uint32_t p = psp_l32(o + 0x84);
    if (lan_mode != 1 || p < 0x08800000u || p >= 0x10000000u) return;
    uint32_t want = psp_l32(o + 0xA0) == 1 ? 9 : 8, tb = o == lan_o ? psp_l32(lan_h + 4) : psp_l32(p + 4);
    int n = o == lan_o ? (int)psp_l32(lan_h + 0xC) : (int)psp_l32(p + 0xC);
    for (int i = 0; i < n && i < 64; i++) if (psp_l32(tb + 8 * i) == want) {
        uint32_t e = psp_l32(tb + 8 * i + 4);
        psp_s32(p, e);
        if (e) psp_s32(e + 0x2C, 0);
        return;
    }
    static int warned = 0;
    if (!warned++) printf("menu: crear sala LAN, el AGS 32 no tiene el estado %u de Batalla PD\n", want);
}
static bool lan_wrap(uint32_t dir, Ctx& c, void (*orig)(Ctx&)) {
    uint32_t o = c.r[4];
    Ctx c0 = c;
    if (dir == 0x08AA9124u) {   // room state 6: a room of 2 goes to Seleccion de batalla (result 3); the PD room is a free battle (2, page 1)
        uint32_t was = psp_l32(o + 0x68);
        orig(c);
        if (was != 3 && psp_l32(o + 0x68) == 3 && !net_online_on() && psp_net_lan_pd()) {
            uint32_t gd = cl_call(c0, 0x08A816E8u, 0, 0, 0, 0, 0, 0);
            psp_s32(o + 0x68, 2);
            if (gd) psp_s8(gd + 0x1958, 1);
            printf("menu: sala LAN de Batalla PD, partida como batalla libre (pagina 1)\n");
        }
        return true;
    }
    if (dir == 0x08AB0DDCu) {   // destructor: our holder goes first, the mode holder back on a state of its own
        if (o == lan_o && lan_h) {
            uint32_t p = psp_l32(o + 0x84), e = lan_find(p, 2);
            if (p && e) psp_s32(p, e);
            cl_call(c0, 0x089D248Cu, lan_h, 3, 0, 0, 0, 0);
            lan_o = lan_h = 0;
        }
        orig(c);
        return true;
    }
    if (dir == 0x08AB26ACu) {
        if (o != lan_o && psp_l32(o + 0x74)) {
            lan_h = cl_call(c0, 0x089BFDF4u, 0x54, 0, 0, 0, 0, 0);
            if (lan_h) cl_call(c0, 0x089D1EE8u, lan_h, psp_l32(o + 0x74), 8, 9, 0, 0);
            lan_o = lan_h ? o : 0;
            printf("menu: crear sala LAN, estados de Batalla PD en 0x%08X (%u)\n", lan_h, lan_h ? psp_l32(lan_h + 0xC) : 0);
        }
        lan_sync(o); orig(c); lan_state(o); return true;
    }
    uint32_t edge = psp_l32(0x08B4E990u + 0x30);
    lan_sync(o);
    if (psp_l32(o + 0xA0) == 0 && (edge & 3) && !(edge & 0x100C)) {
        lan_mode = (lan_mode + (edge & 2 ? 1 : 2)) % 3;
        psp_s8(o + 0xA4, lan_mode == 2 ? 1 : 0);
        mpm_call(c, 0x0881B170u, 1, 3);
        mpm_call(c, 0x08AB26ACu, o, 1);
        lan_state(o);
        static const char* N[3] = {"Tag Team", "Batalla PD", "Supervivencia"};
        printf("menu: crear sala LAN, modo %s\n", N[lan_mode]);
        return true;
    }
    orig(c);
    if (psp_l32(o + 0x9C) == 3) {
        psp_net_lan_rule(lan_mode == 1);
        printf("menu: crear sala LAN, sala creada (%s)\n", lan_mode == 1 ? "Batalla PD" : lan_mode == 2 ? "Supervivencia" : "Tag Team");
    }
    return true;
}
// mode texts 0x19A / 0x19B of the room list row, the join box and the request box: Tag Team / Supervivencia, Batalla PD by the host's
// rule; 0x19F the help of the mode row in Crear nueva sala
static bool lan_text(Ctx& c) {
    uint32_t id = c.r[4], ra = c.r[31], info = 0;
    if (id == 0x19Fu && ra == 0x08AB22A4u) {
        static const char* H[2] = {"Choose Tag Team, PD Battle or Survival.", "Elige Tag Team, Batalla PD o Supervivencia."};
        cr_setup();
        c.r[2] = cr_u16(H[mpm_li(mpm_lang(c))], 39);
        return true;
    }
    if (id != 0x19Au && id != 0x19Bu) return false;
    if (ra == 0x08AAC270u) info = psp_l32(c.r[29] + 0xC0);
    else if (ra == 0x08AA6E00u || ra == 0x08AA7AE8u) info = c.r[23] + 0x98;
    else return false;
    bool pd = false, panel = ra != 0x08AAC270u;   // host = member 0 of the room info, MAC at +0x40 (58.4)
    if (info >= 0x08800000u && info < 0x10000000u) {
        const uint8_t* mac = (const uint8_t*)psp_p(info + 0x40);
        static const uint8_t z[6] = {};
        pd = memcmp(mac, z, 6) ? psp_net_rule_of(mac) == 1 : panel && psp_net_lan_pd();
    }
    // the host's PD room is a free battle of 2: the game's room info (0x088118AC) takes the maximum, as the online rooms do
    if (pd && panel && !net_online_on() && psp_net_lan_host_pd()) {
        uint32_t net = cl_call(c, 0x08811A58u, 0, 0, 0, 0, 0, 0), ri = net ? cl_call(c, 0x088118ACu, net, 0, 0, 0, 0, 0) : 0;
        if (ri >= 0x08800000u && ri < 0x10000000u && psp_l8(ri + 0x1D0) == 1 && (int8_t)psp_l8(ri + 0x1D2) > 2) {
            printf("menu: sala LAN de Batalla PD, maximo del juego %d -> 2 jugadores\n", (int8_t)psp_l8(ri + 0x1D2));
            psp_s8(ri + 0x1D2, 2);
        }
    }
    static const char* T[3][2] = {{"Tag Team", "Tag Team"}, {"Survival", "Supervivencia"}, {"PD Battle", "Batalla PD"}};
    int k = pd ? 2 : id == 0x19Bu ? 1 : 0;
    cr_setup();
    c.r[2] = cr_u16(T[k][mpm_li(mpm_lang(c))], 40 + k);
    return true;
}
