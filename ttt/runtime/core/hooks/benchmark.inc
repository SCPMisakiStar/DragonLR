// benchmark (TTT_BENCHMARK=1: --benchmark or Graphics > Performance): fixed 2v2 COM battle on Island, 60 s, benchmark.txt, then quits
#if defined(__x86_64__) || defined(__i386__)
#include <cpuid.h>
#endif
extern volatile uint32_t psp_ctrl_inject;
std::string psp_gpu_bm(bool reset);
std::string psp_gpu_bm_cpu(bool reset);
std::string psp_gpu_bm_tex();
void psp_window_bm_end(const char* path);
uint32_t psp_window_ram_mb();
void psp_window_target(int* w, int* h);

enum { BM_OFF, BM_BOOT, BM_MENU, BM_SELECT, BM_LOAD, BM_WARM, BM_RUN, BM_DONE };
struct BmState {
    int st = -1, f = 0, menu_f = 0, map = -1, side_sys[4] = {-1, -1, -1, -1}, n = 0;
    bool es = true, ko = false, detail = false;
    std::string fail;
    std::chrono::steady_clock::time_point t0, ts, tl, tw, tr;
    double boot_s = -1, load_s = -1;
    std::vector<float> dt, work;
    uint64_t acc[PZ_N] = {}, prev[PZ_N] = {}, base = ~0ull, sub[64] = {};
    double last = 0, t_run = 0;
    int slow_n = 0;
    uint64_t tsub_prev = 0;
};
static BmState bm;
static const auto bm_proc_t0 = std::chrono::steady_clock::now();
static double bm_secs(std::chrono::steady_clock::time_point a) { return std::chrono::duration<double>(std::chrono::steady_clock::now() - a).count(); }
static bool bm_active() {
    if (bm.st < 0) { const char* e = getenv("TTT_BENCHMARK"); bm.st = e && (*e == '1' || *e == '2') ? BM_BOOT : BM_OFF; bm.detail = e && *e == '2'; if (bm.st) { bm.t0 = std::chrono::steady_clock::now(); printf("benchmark: activo, va solo al combate de prueba\n"); } }
    return bm.st > BM_OFF && bm.st < BM_DONE;
}
static bool tr_sel();   // tournament.inc: the battles of a tournament take the same automatic select
static void tr_pick(Ctx& c);
static bool tr_map(Ctx& c);
static bool bm_style_on() { return tr_sel() || (bm_active() && bm.st <= BM_LOAD); }

static const char* bm_name(int sys) {
    static const std::pair<int, const char*> N[] = {{3, "Goku (End)"}, {4, "Goku (End) SS"}, {34, "Vegeta (End)"}, {35, "Vegeta (End) SS"}, {33, "Super Vegeta"},
                                                    {94, "Frieza (Final Form)"}, {91, "Frieza (1st Form)"}, {92, "Frieza (2nd Form)"}, {107, "Cell (Perfect Form)"}, {108, "Perfect Cell"}, {106, "Cell (2nd Form)"}, {105, "Cell (1st Form)"}};
    for (auto& p : N) if (p.first == sys) return p.second;
    return nullptr;
}
static void bm_pick(Ctx& c) {
    if (tr_sel()) { tr_pick(c); return; }
    if (!bm_active() || bm.st != BM_SELECT) return;
    static const std::vector<int> CAND[4] = {{3, 4}, {34, 35, 33}, {94, 91, 92}, {107, 108, 106, 105}};
    std::vector<int> used;
    int ti[2] = {0, 0};
    for (int k = 0; k < sm.n; k++) {
        SmSide& d = sm.s[k];
        int slot = d.team * 2 + (ti[d.team] < 2 ? ti[d.team] : 1), pos = -1, form = 0, sys = -1;
        ti[d.team]++;
        for (int want : CAND[slot]) {
            for (int p = 0; p < sm_cells() && pos < 0; p++) {
                if (sm_random(p) || !sm_open(p) || std::find(used.begin(), used.end(), p) != used.end()) continue;
                const RosterCell& cl = sm_cell(p);
                for (int f = 0; f < cl.n; f++) if (s3d_sys_of_menu(cl.ids[f]) == want) { pos = p; form = f; sys = want; break; }
            }
            if (pos >= 0) break;
        }
        for (int p = 0; p < sm_cells() && pos < 0; p++) if (!sm_random(p) && sm_open(p) && std::find(used.begin(), used.end(), p) == used.end()) { pos = p; form = 0; sys = s3d_sys_of_menu(sm_cell(p).ids[0]); }
        if (pos < 0) pos = 0;
        used.push_back(pos);
        d.pos = pos; d.form = form; d.col = 0; d.dmg = 0; d.cus = 0; d.rp = -1; d.st = SM_DONE;
        if (k < 4) bm.side_sys[k] = sys;
        uint32_t row = sm_row(sm.w, d.row);
        psp_s32(row + 0x4C, 1); psp_s32(row + 0x50, 2);
        printf("benchmark: lado %d fila %d equipo %d: casilla %d forma %d (id %d %s), COM nivel Normal\n", k, d.row, d.team, pos, form, sys, bm_name(sys) ? bm_name(sys) : "?");
    }
    bm.n = sm.n;
    if (sm.n != 4) printf("benchmark: aviso: %d puestos en la seleccion (se esperaban 4)\n", sm.n);
}
static bool bm_map(Ctx& c) {
    if (tr_sel()) return tr_map(c);
    if (!bm_active() || bm.st != BM_SELECT) return false;
    int m = -1;
    for (size_t i = 0; i + 1 < mp.ids.size(); i++) if (mp.ids[i] == 2) m = 2;
    if (m < 0 && mp.ids.size() > 1) m = mp.ids[0];
    if (m < 0) return false;
    mp.song = 0; mp.tsel = 4; mp.sz[0] = mp.sz[1] = 2;
    for (int r = 0; r < 4; r++) { uint32_t row = sm_row(sm.w, r); if (psp_l32(row + 0x44)) psp_s32(row + 0x50, 2); }
    bm.map = m; bm.st = BM_LOAD; bm.tl = std::chrono::steady_clock::now();
    printf("benchmark: mapa %d, sin limite de tiempo, 2 semillas por equipo; empieza la carga\n", m);
    mp_go(c, m);
    return true;
}

static void bm_frame() {
#if TTT_PERF
    double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    if (bm.last > 0) bm.dt.push_back((float)((now - bm.last) * 1000.0));
    bm.last = now;
    if (bm.base != perf_frames_base) { bm.base = perf_frames_base; for (auto& x : bm.prev) x = 0; }
    uint64_t w = 0, all = 0, fz[PZ_N];
    for (int z = 0; z < PZ_N; z++) {
        uint64_t cur = perf_cycles[z], d = cur >= bm.prev[z] ? cur - bm.prev[z] : cur;
        bm.prev[z] = cur; bm.acc[z] += d; fz[z] = d; all += d;
        if (z != PZ_WAIT) w += d;
    }
    if (bm.detail) {
        for (int i = 0; i < perf_sub_n; i++) bm.sub[i] += perf_sub[i].cyc;
        uint64_t ts = perf_count[PC_TEXSUB], up = ts >= bm.tsub_prev ? ts - bm.tsub_prev : ts;
        bm.tsub_prev = ts;
        std::string tx = psp_gpu_bm_tex();
        double fms = bm.dt.empty() ? 0 : bm.dt.back(), mpc = all ? fms / (double)all : 0, wms = w * mpc;
        if (wms >= 9.0 && bm.slow_n < 80) {   // slow frame by its own work, waits excluded
            bm.slow_n++;
            static const char* ZN[PZ_N] = {"generado", "resolucion", "hle", "ge", "raster", "texturas", "presenta", "planif", "espera", "intercambio"};
            std::string l; char b[160];
            snprintf(b, sizeof b, "bmpico: %.2f s, trabajo %.1f ms |", now - bm.t_run, wms); l += b;
            for (int z = 0; z < PZ_N; z++) if (z != PZ_WAIT && fz[z] * mpc >= 0.4) { snprintf(b, sizeof b, " %s %.1f", ZN[z], fz[z] * mpc); l += b; }
            l += " | partes:";
            for (int i = 0; i < perf_sub_n; i++) if (perf_sub[i].cyc * mpc >= 0.3) { snprintf(b, sizeof b, " %s %.1f (%llu)", perf_sub[i].name, perf_sub[i].cyc * mpc, (unsigned long long)perf_sub[i].n); l += b; }
            snprintf(b, sizeof b, " | subidas %llu | texturas:%s", (unsigned long long)up, tx.c_str()); l += b;
            printf("%s\n", l.c_str());
        }
    }
    bm.work.push_back((float)w);
#endif
}
static void bm_start_run() {
    bm.dt.clear(); bm.work.clear(); bm.dt.reserve(20000); bm.work.reserve(20000);
    for (auto& x : bm.acc) x = 0;
#if TTT_PERF
    for (int z = 0; z < PZ_N; z++) bm.prev[z] = perf_cycles[z];
    bm.base = perf_frames_base; bm.tsub_prev = perf_count[PC_TEXSUB];
#endif
    bm.last = 0; bm.slow_n = 0;
    bm.t_run = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    if (bm.detail) psp_gpu_bm_tex();
    psp_gpu_bm(true); psp_gpu_bm_cpu(true);
    for (auto& x : bm.sub) x = 0;
    if (bm.detail) perf_pico_ms = 1e9;   // bm_frame logs the slow frames of the run by their own work
    perf_frame_hook = bm_frame;
    bm.tr = std::chrono::steady_clock::now(); bm.st = BM_RUN;
    printf("benchmark: medicion iniciada\n");
    perf_pico_lines = 0; perf_pico_big = 0;   // the peak lines go to the measured window
}

static std::string bm_cpu() {
    char b[49] = {};
#if defined(__x86_64__) || defined(__i386__)
    unsigned r[4];
    for (unsigned i = 0; i < 3; i++) if (__get_cpuid(0x80000002u + i, &r[0], &r[1], &r[2], &r[3])) memcpy(b + 16 * i, r, 16);
#endif
    std::string s = b;
    while (!s.empty() && s[0] == ' ') s.erase(0, 1);
    return s.empty() ? "?" : s;
}
static std::string bm_read(const char* path) {
    std::string t;
    if (FILE* f = fopen(path, "rb")) { char b[4096]; size_t n; while ((n = fread(b, 1, sizeof b, f)) > 0) t.append(b, n); fclose(f); }
    t.erase(std::remove(t.begin(), t.end(), '\r'), t.end());
    return t;
}
static std::string bm_kv(const std::string& t, const char* key) {
    size_t k = t.find(std::string(key) + "=");
    if (k == std::string::npos) return "";
    k += strlen(key) + 1;
    return t.substr(k, t.find('\n', k) - k);
}

static void bm_finish(const char* why) {
    perf_frame_hook = nullptr;
    psp_ctrl_inject = 0;
    bm.st = BM_DONE;
    const bool es = bm.es;
    auto L = [es](const char* e, const char* s) { return es ? s : e; };
    std::string o;
    char b[512];
    auto add = [&](const char* fmt, auto... a) { snprintf(b, sizeof b, fmt, a...); o += b; o += "\n"; };
    std::string setup = bm_read("../../setup.cfg"), gfx = bm_read("graphics.cfg"), gpu = psp_gpu_bm(false);
    std::string ver = bm_kv(setup, "version");
    time_t tt = time(nullptr);
    char day[32]; strftime(day, sizeof day, "%Y-%m-%d %H:%M", localtime(&tt));
    add("TTTRecomp benchmark %s | %s", ver.empty() ? "(dev)" : ver.c_str(), day);
    add("%s: %s, %u %s | RAM %u MB", "CPU", bm_cpu().c_str(), std::thread::hardware_concurrency(), L("threads", "hilos"), psp_window_ram_mb());
    add("GPU: %s", bm_kv(gpu, "gl").c_str());
    int ww = 0, wh = 0; psp_window_target(&ww, &wh);
    add("%s %dx%d, %s x%d", L("Output", "Salida"), ww, wh, L("internal scale", "escala interna"), psp_scale());
    if (!bm.fail.empty() || bm.dt.size() < 30) {
        add("%s: %s", L("FAILED", "FALLO"), bm.fail.empty() ? why : bm.fail.c_str());
    } else {
        std::string nm;
        for (int k = 0; k < bm.n && k < 4; k++) { const char* x = bm_name(bm.side_sys[k]); nm += (k ? ", " : ""); nm += x ? x : ("id " + std::to_string(bm.side_sys[k])); }
        add("%s: %s 2vs2 COM (Normal), %s %d | %s", L("Scene", "Escena"), L("Free Battle", "Batalla libre"), L("map", "mapa"), bm.map, nm.c_str());
        size_t n = bm.dt.size();
        double wall = 0; for (float x : bm.dt) wall += x;
        uint64_t tot = 0; for (auto x : bm.acc) tot += x;
        double cyc_ms = tot ? wall / (double)tot : 0;   // ms per profiler tick, measured over the run
        std::vector<float> s = bm.dt; std::sort(s.begin(), s.end(), std::greater<float>());
        size_t p1 = std::max<size_t>(1, n / 100);
        double w1 = 0; for (size_t i = 0; i < p1; i++) w1 += s[i];
        std::vector<float> wk = bm.work; std::sort(wk.begin(), wk.end(), std::greater<float>());
        double wsum = 0; for (float x : bm.work) wsum += x;
        double wk1 = 0; for (size_t i = 0; i < p1 && i < wk.size(); i++) wk1 += wk[i];
        double work_ms = wsum * cyc_ms / (double)n, work1_ms = wk1 * cyc_ms / (double)p1;
        add("%s: %.1f s, %zu %s%s", L("Measured", "Medido"), wall / 1000.0, n, L("frames", "cuadros"), bm.ko ? L(" (the battle ended before 60 s)", " (el combate termino antes de 60 s)") : "");
        o += "\n";
        add("%s: %.1f | 1%% %s: %.1f | %s: %.1f ms", L("FPS average", "FPS promedio"), n * 1000.0 / wall, L("low", "bajo"), p1 * 1000.0 / w1, L("worst frame", "peor cuadro"), s[0]);
        add("%s: %.1f FPS | 1%% %s: %.1f FPS", L("Capacity without waits (headroom over the 30/60 limit)", "Capacidad sin esperas (margen sobre el limite de 30/60)"), work_ms > 0 ? 1000.0 / work_ms : 0.0, L("low", "bajo"), work1_ms > 0 ? 1000.0 / work1_ms : 0.0);
        add("%s: %.2f ms %s, %.2f ms %s 1%%", L("Work per frame", "Trabajo por cuadro"), work_ms, L("average", "promedio"), work1_ms, L("in the worst", "en el peor"));
        std::string wst;
        for (size_t i = 0; i < 5 && i < n; i++) { snprintf(b, sizeof b, "%s%.1f", i ? ", " : "", s[i]); wst += b; }
        add("%s: %s ms", L("5 worst frames", "5 peores cuadros"), wst.c_str());
        o += "\n";
        static const char* ZN[PZ_N] = {"generado", "resolucion", "hle", "ge", "raster", "texturas", "presenta", "planif", "espera", "intercambio"};
        add("%s:", L("CPU per zone (ms per frame, share)", "CPU por zona (ms por cuadro, parte)"));
        for (int z = 0; z < PZ_N; z++) if (bm.acc[z]) add("  %-12s %6.2f ms  %5.1f%%", ZN[z], bm.acc[z] * cyc_ms / (double)n, 100.0 * bm.acc[z] / (double)tot);
        o += "\n";
        std::string gn = bm_kv(gpu, "gpu_n");
        if (gn.empty() || gn == "0") add("GPU: %s", L("measured only in detail mode (TTT_BENCHMARK=2)", "solo se mide en el modo detalle (TTT_BENCHMARK=2)"));
        else {
            add("GPU: %s ms %s (%s %s ms, %s %s)", bm_kv(gpu, "gpu_ms").c_str(), L("per frame", "por cuadro"), L("worst", "peor"), bm_kv(gpu, "gpu_worst").c_str(), gn.c_str(), L("frames sampled", "cuadros medidos"));
            for (size_t k = 0; (k = gpu.find("gpu_z=", k)) != std::string::npos; k++) {
                std::string l = gpu.substr(k + 6, gpu.find('\n', k) - k - 6);
                size_t bar = l.find('|');
                add("  %-20s %s ms", l.substr(0, bar).c_str(), l.substr(bar + 1).c_str());
            }
            std::string ts = bm_kv(gpu, "gpu_ts"), pr = bm_kv(gpu, "gpu_pres");
            if (!ts.empty()) add("%s: %s ms %s (%s %s ms), %s %.2f ms", L("Whole GPU frame (timestamps)", "GPU cuadro completo (marcas de tiempo)"), ts.c_str(), L("per frame", "por cuadro"), L("worst", "peor"), bm_kv(gpu, "gpu_ts_worst").c_str(), L("outside zones", "fuera de zonas"), atof(ts.c_str()) - atof(bm_kv(gpu, "gpu_ms").c_str()) - (pr.empty() ? 0.0 : atof(pr.c_str())));
            if (!pr.empty()) add("  %-20s %s ms", L("window present", "presentacion"), pr.c_str());
            std::string sp = bm_kv(gpu, "gpu_sp");
            if (!sp.empty()) add("  %-20s %s ms (%s %s ms, %s %.2f ms)", L("GL flushes", "vaciados GL"), sp.c_str(), L("draw zones", "zonas de dibujo"), bm_kv(gpu, "gpu_sp_draw").c_str(), L("rest: uploads, clears, binds", "resto: subidas, borrados, cambios de destino"), atof(sp.c_str()) - atof(bm_kv(gpu, "gpu_sp_draw").c_str()));
        }
    }
    if (bm.detail && bm.dt.size() >= 30) {
        size_t n = bm.dt.size();
        double wall = 0; for (float x : bm.dt) wall += x;
        uint64_t tot = 0; for (auto x : bm.acc) tot += x;
        double cm = tot ? wall / (double)tot / (double)n : 0;
        o += "\n";
        add("%s:", L("Vertex work by class (ms per frame; vertices per frame)", "Trabajo de vertices por clase (ms por cuadro; vertices por cuadro)"));
        std::string v = psp_gpu_bm_cpu(false);
        for (int k = 0; k < 2; k++) {
            unsigned long long q[6] = {};
            size_t at = v.find("v" + std::to_string(k) + "=");
            if (at != std::string::npos) sscanf(v.c_str() + at + 3, "%llu|%llu|%llu|%llu|%llu|%llu", &q[0], &q[1], &q[2], &q[3], &q[4], &q[5]);
            add("  %s: %s %.2f ms (%.0f prims) | %s %.2f ms (%.0f v) | %s %.2f ms (%.0f v)", k ? L("skinned (fighters)", "con huesos (luchadores)") : L("no bones (maps, effects)", "sin huesos (mapas, efectos)"),
                L("GE thread", "hilo GE"), q[0] * cm, q[1] / (double)n, L("all threads", "todos los hilos"), q[2] * cm, q[3] / (double)n, L("CPU path", "ruta CPU"), q[4] * cm, q[5] / (double)n);
        }
        add("%s:", L("GE parts (ms per frame)", "Partes del GE (ms por cuadro)"));
        for (int i = 0; i < perf_sub_n; i++) if (bm.sub[i] * cm >= 0.01) add("  %-34s %6.3f ms", perf_sub[i].name, bm.sub[i] * cm);
    }
    o += "\n";
    if (bm.boot_s >= 0) add("%s: %.1f s", L("Start to main menu (with the automatic presses)", "Inicio hasta el menu principal (con las pulsaciones automaticas)"), bm.boot_s);
    if (bm.load_s >= 0) add("%s: %.1f s", L("Battle load (map confirm to intro)", "Carga del combate (confirmacion del mapa a la intro)"), bm.load_s);
    std::string root; std::vector<std::string> ids;
    psp_mods_info(root, ids);
    std::string ml;
    for (auto& i : ids) ml += (ml.empty() ? "" : ", ") + i;
    add("%s (%zu): %s", L("Active mods", "Mods activos"), ids.size(), ml.empty() ? "-" : ml.c_str());
    o += "\n";
    add("%s:", L("Settings (graphics.cfg)", "Ajustes (graphics.cfg)"));
    for (size_t i = 0; i < gfx.size();) { size_t j = gfx.find('\n', i); std::string l = gfx.substr(i, j == std::string::npos ? std::string::npos : j - i); i = j == std::string::npos ? gfx.size() : j + 1; if (!l.empty()) add("  %s", l.c_str()); }
    for (size_t i = 0; i < o.size();) { size_t j = o.find('\n', i); printf("benchmark: %s\n", o.substr(i, j - i).c_str()); i = j + 1; }
    const char* path = "../../benchmark.txt";
    FILE* f = fopen(path, "wb");
    if (!f) { path = "benchmark.txt"; f = fopen(path, "wb"); }
    if (f) { fwrite(o.data(), 1, o.size(), f); fclose(f); }
    std::error_code ec;
    std::string full = f ? std::filesystem::absolute(path, ec).string() : "";
    printf("benchmark: terminado (%s), informe en %s\n", why, f ? full.c_str() : "(no se pudo escribir)");
    fflush(stdout);
    psp_window_bm_end(f ? full.c_str() : nullptr);
}
static void bm_fail(const char* why) { bm.fail = why; printf("benchmark: fallo: %s\n", why); bm_finish(why); }

static void bm_tick(Ctx& c) {
    if (!bm_active()) return;
    int b = psp_bank_current(), idx = b >= 0 ? BANKS[b].indice : -1;
    bm.f++;
    switch (bm.st) {
    case BM_BOOT: {
        if (idx == 16) { psp_ctrl_inject = 0; bm.st = BM_MENU; bm.menu_f = 0; bm.boot_s = std::chrono::duration<double>(std::chrono::steady_clock::now() - bm_proc_t0).count(); bm.es = mpm_li(mpm_lang(c)) == 1; printf("benchmark: menu principal tras %.1f s\n", bm.boot_s); break; }
        if (bm_secs(bm.t0) > 120) { bm_fail("no main menu after 120 s / sin menu principal tras 120 s"); break; }
        int ph = bm.f % 40;   // Start, then Cross: credits, press start, Continue
        psp_ctrl_inject = (idx == 6 || idx == 12) && !ac_busy() ? (ph < 4 ? 0x0008u : ph >= 20 && ph < 24 ? 0x4000u : 0u) : 0u;
        break;
    }
    case BM_MENU:
        if (idx != 16) { bm.menu_f = 0; break; }
        if (++bm.menu_f < 45 || mpm_battle || mpm_back_local || mpm_mode == MP_SUB || ac_busy()) break;
        {
            uint32_t mgr = psp_l32(0x08A7EA50u);
            static const int SL[4] = {0, 1, 2, 3};
            mpm_callf(c, 0x0883A6E8u, psp_l32(0x08A78EE8u), 0, 1000.0f);
            mpm_scene_prep(c, mgr, 3);
            mpm_team_rows(SL);
            for (int p = 0; p < 4; p++) psp_s32(0x08B63D88u + 0xC4 + 0x6C * p + 0x50, 2);
            bm.st = BM_SELECT; bm.ts = std::chrono::steady_clock::now();
            printf("benchmark: pide Batalla libre (escena 3), 4 filas activas\n");
            mpm_call(c, 0x089C34ACu, mgr, 3);
        }
        break;
    case BM_SELECT:
        if (bm_secs(bm.ts) > 60) bm_fail("the select did not finish in 60 s / la seleccion no termino en 60 s");
        break;
    case BM_LOAD: {
        int ph = bh_phase();
        if (ph >= 0 && ph <= 2) {
            if (bm.load_s < 0) { bm.load_s = bm_secs(bm.tl); printf("benchmark: combate cargado en %.1f s, se saltan las intros\n", bm.load_s); }
            psp_ctrl_inject = bm.f % 16 < 3 ? 0x0008u : 0u;
        } else psp_ctrl_inject = 0;
        if (ph == 4) { bm.st = BM_WARM; bm.tw = std::chrono::steady_clock::now(); printf("benchmark: combate en curso\n"); }
        else if (bm_secs(bm.tl) > 150) bm_fail("the battle did not start in 150 s / el combate no empezo en 150 s");
        break;
    }
    case BM_WARM:
        psp_ctrl_inject = 0;
        if (bh_phase() >= 5) { bm_fail("the battle ended before the measure / el combate termino antes de medir"); break; }
        if (bm_secs(bm.tw) >= 1.0) bm_start_run();
        break;
    case BM_RUN: {
        int ph = bh_phase();
        if (ph >= 5 || ph < 0) { bm.ko = true; bm_finish("fin del combate"); }
        else if (bm_secs(bm.tr) >= 60.0) bm_finish("60 s");
        break;
    }
    }
}
