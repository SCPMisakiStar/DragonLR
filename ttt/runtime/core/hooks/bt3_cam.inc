// BT3 fighter camera (decomp ChrCam, btl_char_cam*.c) for Camera type (TTT_CAMERA: 0 original, 1 BT3, 2 SZ, 3 first person): one shadow camera per fighter, updated
// before TTT's own update 0x08919674 from TTT's state (TTT keeps BT3's flags shifted, the cut block +0x4F0, StartCut/EndCut). Output only
// to the view copy 0x0898F130, never to the combatant (movement reads +0x474): local, lockstep safe. TTT mode untouched
#include <cmath>
#include <filesystem>
int psp_input_cam(int k);
uint32_t psp_reserve(uint32_t n);

struct ChrCamS { bool live; uint32_t at; float eye[3], pos[3], rot[3], tgt[3], yaw, ystep, side, yofs, bob, rate, frac; int hit, keys, mode, why; uint32_t cam, pw[4]; float po[4]; bool sz; float sa[3], sp[3], ss, sc, m5; };
static ChrCamS bc_st[8];
static int fp_on = 0;
static int bc_on = 0, bc_preset[4] = {0, 0, 0, 0};
static float bc_m5 = 0.0f;
static uint32_t bc_scr = 0, bc_rng = 0x2545F491u;
static const float BC_PI = 3.14159265f, BC_HPI = 1.5707963f;

static void bc_read() {
    static int n = 0;
    if (n++ % 30) return;
    auto ev = [](const char* k) { const char* e = getenv(k); return e && *e ? atoi(e) : -1; };
    int ty = ev("TTT_CAMERA");
    if (ty < 0) ty = ev("TTT_FIRST_PERSON") > 0 ? 3 : ev("TTT_BT3_CAM") > 0 ? 1 : 0;
    int on = ty == 1 || ty == 2 ? ty : 0;
    if (on != bc_on) { bc_on = on; printf("cam: camara %s\n", on == 2 ? "SZ activa" : on ? "BT3 activa" : "BT3 apagada"); }
    on = ty == 3;
    if (on != fp_on) { fp_on = on; printf("cam: primera persona %s\n", on ? "activa" : "apagada"); }
}

static uint32_t bc_entry(uint32_t slot) {
    uint32_t t = psp_l32(0x08A7DBC8u);
    if (!t) return 0;
    uint32_t base = psp_l32(t + 4);
    int cnt = (int)psp_l32(t);
    for (int i = 0; i < cnt && i < 8; i++) { uint32_t e = base + 0x1A90u * i; if (psp_l32(e + 0xC) && psp_l32(e + 0x2C) == slot) return e; }
    return 0;
}

// CMAN as BT3 (DemoCam_Update): the demo camera update 0x089AAE1C pulls the camera 10 units back along its view axis (lui 0x4120
// at 0x089AB3E8, absent in BT3) and TTT draws it with a narrower field of view; both follow BT3
static const float CM_M5 = 433.0f * 1.1666667f / 224.0f;   // BT3 View: screenDist 433, aspectY 448*4/512/3, half height 224
static bool cm_view(uint32_t cam) {
    uint32_t b = psp_l32(0x08A7E248u);
    return b && cam >= b && (cam - b) % 0x260u == 0 && (cam - b) / 0x260u < 3;
}
static bool cm_after(uint32_t pc, Ctx& c) {
    if (pc != 0x089AB3E8u) return false;
    if (patch_cman_bt3.val) c.r[6] = 0;
    return true;
}
// 0x089ABE54(cam, eye) builds the CPU projections (+0x140, +0x180) from +0x80 and +0xC0: culling, target ring and VFX follow the same view
static void cm_mats(Ctx& c, void (*orig)(Ctx&)) {
    uint32_t cam = c.r[4];
    if (!patch_cman_bt3.val || !cm_view(cam)) { orig(c); return; }
    static const uint32_t OFF[4] = {0x80, 0x94, 0xC0, 0xD4};
    float v[4];
    for (int i = 0; i < 4; i++) v[i] = lf(cam + OFF[i]);
    float k = v[1] > 1.0f ? CM_M5 * 136.0f / v[1] : 1.0f;
    if (k < 0.4f || k > 1.2f) { orig(c); return; }
    bool c0 = v[1] != 0.0f && v[3] != 0.0f && fabsf((v[2] / v[3]) / (v[0] / v[1]) - 1.0f) < 0.1f;
    for (int i = 0; i < 4; i++) ef(cam + OFF[i], v[i] * (i < 2 || c0 ? k : 1.0f));
    orig(c);
    for (int i = 0; i < 4; i++) ef(cam + OFF[i], v[i]);
    static int logs = 0;
    if (logs < 1) { logs++; printf("cman: vista BT3, escala %.3f (+80 %.1f -> %.1f)\n", k, v[1], v[1] * k); }
}


// BT3 flag n -> TTT byte index (held +0xDC8, pulse +0xF6A, previous +0x110C / +0x12AE), proven against TTT's twins of BT3's functions
static int bc_fn(int f) { return f == 5 ? 0x12 : f == 0xE ? 0x30 : f < 0xC0 ? f + 0x31 : f + 0x33; }
static bool bc_f(uint32_t cb, int f) { int n = bc_fn(f); return (psp_l8(cb + 0xDC8u + n) | psp_l8(cb + 0xF6Au + n)) != 0; }
static bool bc_pf(uint32_t cb, int f) { int n = bc_fn(f); return (psp_l8(cb + 0x110Cu + n) | psp_l8(cb + 0x12AEu + n)) != 0; }
static bool bc_ok(uint32_t p) { return p >= 0x08800000u && p < 0x10000000u; }
static void bc_v(uint32_t a, float* o) { o[0] = lf(a); o[1] = lf(a + 4); o[2] = lf(a + 8); }
static float bc_len(const float* v) { return sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }
static float bc_lxz(const float* v) { return sqrtf(v[0] * v[0] + v[2] * v[2]); }
static float bc_cl(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
static float bc_ease(float u) { u = u * 2.0f - 1.0f; u = -u * fabsf(u) + u * 2.0f; return u * 0.5f + 0.5f; }
static float bc_appr(float v, float t, float s) { return v < t ? std::min(v + s, t) : std::max(v - s, t); }
static float bc_k() { return battle60() ? 0.5f : 1.0f; }   // BT3 constants are per 1/30 s frame
static float bc_rk(float r) { r = bc_cl(r, 0.0f, 1.0f); return bc_k() < 1.0f ? 1.0f - sqrtf(1.0f - r) : r; }
static void bc_rx(float* o, float a) { float c = cosf(a), s = sinf(a), y = o[1] * c - o[2] * s, z = o[1] * s + o[2] * c; o[1] = y; o[2] = z; }
static void bc_ry(float* o, float a) { float c = cosf(a), s = sinf(a), x = o[0] * c + o[2] * s, z = o[2] * c - o[0] * s; o[0] = x; o[2] = z; }

static uint32_t bc_opp(uint32_t cb) {
    int i = (int)psp_l32(cb + 0x14);
    uint32_t t = psp_l32(0x08A7DBC8u);
    return t ? psp_l32(t + 4) + 0x1A90u * (uint32_t)(i < 0 ? 0 : i) : 0;
}
static float bc_h(uint32_t cb) { uint32_t e = entity_of(cb); float h = e ? lf(e + 0x1034) : 0.0f; return h > 0.5f ? h : 20.0f; }
static void bc_tpos(uint32_t op, float* o) { bc_v(psp_l32(op + 0x3F0) & 0x40 ? op + 0x370 : op + 0x40, o); }   // BtlChar_GetSnapPos(6)
static bool bc_node(uint32_t cb, uint32_t n, float* o) {
    uint32_t e = entity_of(cb), p = e ? psp_l32(e + 0xDACu + 4u * n) : 0;
    if (!bc_ok(p)) { bc_v(cb + 0x40, o); return false; }
    bc_v(p + 0x40, o);
    return true;
}
static void bc_look(uint32_t cb, float* o) { uint32_t e = entity_of(cb), p = e ? psp_l32(e + 0xFE0) : 0; bc_v(bc_ok(p) ? p : cb + 0x40, o); }
static float bc_slim(uint32_t cb) { uint32_t e = entity_of(cb); return std::max(e ? atanf(lf(e + 0x1040)) : 0.0f, 0.785398163f); }
static bool bc_tstop() { uint32_t m = psp_l32(0x08A7DBC8u); return m && psp_l8(m + 0x3EB); }
static float bc_gf(const Ctx& c, uint32_t fn) { Ctx c2 = c; c2.r[31] = 0; psp_call(c2, fn); return c2.f[0].f; }
static float bc_oyaw(uint32_t cb, uint32_t op) {
    float p[3], o[3]; bc_v(cb + 0x40, p); bc_tpos(op, o);
    float dx = o[0] - p[0], dz = o[2] - p[2];
    return fabsf(dx) < 0.0001f && fabsf(dz) < 0.0001f ? 0.0f : atan2f(dx, dz);
}

// ChrCam_GetOffset with BT3's three presets
static float bc_ofs(float h, int m, float* o) {
    static const float P[3][3] = {{1.2f, 2.4f, -0.05f}, {1.5f, 2.8f, -0.06f}, {2.0f, 3.3f, -0.1f}};
    float d = std::max(h * 0.5f + 1.0f, 10.0f);
    o[0] = 0.0f; o[1] = -d * P[m][0]; o[2] = -d * P[m][1];
    return h * -0.001f + P[m][2];
}
static float bc_crate(float h, const float* eye, const float* t) {
    float d[3] = {t[0] - eye[0], t[1] - eye[1], t[2] - eye[2]};
    return std::min(1.0f, bc_len(d) / h * 0.2f + 0.2f);
}
static float bc_bob(ChrCamS& s, uint32_t cb) {
    if (bc_tstop() || !psp_l8(cb + 0x450 + 0x98)) { s.bob = 0.0f; return 0.0f; }
    if (bc_f(cb, 0xE)) s.bob = wrap_angle(s.bob + BC_PI / 75.0f * bc_k());
    else {
        if (s.bob > BC_HPI) s.bob = BC_PI - s.bob;
        if (s.bob < -BC_HPI) s.bob = -BC_PI - s.bob;
        s.bob = bc_appr(s.bob, 0.0f, BC_PI / 30.0f * bc_k());
    }
    return sinf(s.bob) * 1.5f;
}

// pitch blend shared by CalcFixed and CalcLockOn
static void bc_pitch(const float* dir, float mp, float& a, float& b) {
    a = bc_cl(-asinf(bc_cl(dir[1], -1.0f, 1.0f)) / mp, -1.0f, 1.0f);
    b = std::max(a, 0.0f) * 2.0f - 1.0f;
    a = -a * fabsf(a) + a * 2.0f;
    b = (-b * fabsf(b) + b * 2.0f) * 0.5f + 0.5f;
}
static void bc_place(ChrCamS& s, uint32_t cb, const float* pos, const float* O, float bp, float ry, float* eye, float* rot, float* tgt) {
    for (int i = 0; i < 3; i++) tgt[i] += pos[i];
    float sn = sinf(s.yaw), cs = cosf(s.yaw);
    eye[0] = tgt[0] - cs * O[0] + sn * O[2]; eye[1] = tgt[1] + O[1]; eye[2] = tgt[2] + sn * O[0] + cs * O[2];
    rot[0] = bp; rot[1] = ry; rot[2] = 0.0f;
    eye[1] += bc_bob(s, cb);
}

static void bc_fixed(ChrCamS& s, uint32_t cb, uint32_t op, float* eye, float* rot, float* tgt) {
    float h = bc_h(cb), pos[3], o[3], to[3], dir[3] = {0, 0, 1}, a, b;
    bc_v(cb + 0x40, pos); bc_tpos(op, o);
    for (int i = 0; i < 3; i++) to[i] = o[i] - pos[i];
    to[1] += h * 0.5f - bc_h(op) * 0.5f;
    float len = bc_len(to);
    if (len >= 0.01f) for (int i = 0; i < 3; i++) dir[i] = to[i] / len;
    const float mp = BC_PI * 0.35f;
    tgt[0] = 0.0f; tgt[1] = -h * 0.7f; tgt[2] = 0.0f;
    float O[3] = {0.0f, -h * 0.4f - 10.0f - tgt[1], -35.0f};
    bc_pitch(dir, mp, a, b);
    float pitch = a * mp * 0.4f;
    bc_rx(O, pitch);
    for (float& v : O) v *= 1.0f - b * 0.3f;
    float bp = pitch + b * 0.1f - 0.1f;
    bc_ry(O, (s.side < 0.0f ? -1.0f : 1.0f) * BC_PI * 0.4f);
    s.yofs = atan2f(-O[0], bc_lxz(to) * 0.5f - O[2]);
    bc_place(s, cb, pos, O, bp, wrap_angle(s.yaw - s.yofs), eye, rot, tgt);
}

// writes the profile byte straight into the save file that holds this profile (plain DATA.BIN, matched by the player name and the volume bytes)
static void bc_save_byte(uint32_t pf, uint32_t off) {
    const char* e = getenv("TTT_SAVE_DIR");
    std::error_code ec;
    int done = 0;
    for (auto it = std::filesystem::recursive_directory_iterator(e && *e ? e : "save", ec); !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
        if (it->path().filename() != "DATA.BIN") continue;
        FILE* h = fopen(it->path().string().c_str(), "r+b");
        if (!h) continue;
        fseek(h, 0, SEEK_END);
        long n = ftell(h);
        std::vector<uint8_t> f(n > 0 && n < (1 << 23) ? (size_t)n : 0);
        fseek(h, 0, SEEK_SET);
        if (f.empty() || fread(f.data(), 1, f.size(), h) != f.size()) { fclose(h); continue; }
        const uint8_t* m = psp_p(pf);
        for (long o = 0; o + (long)off + 1 <= n; o += 4) {
            if (memcmp(&f[o + 0x40], m + 0x40, 0x14) || memcmp(&f[o + 0x52C0], m + 0x52C0, 6)) continue;
            fseek(h, o + (long)off, SEEK_SET);
            fputc(m[off], h);
            done++;
            break;
        }
        fclose(h);
    }
    printf("cam: distancia guardada en %d partida(s)\n", done);
}

static bool bc_split() { return lmp_hsplit && lmp_hviews >= 2; }
static void bc_lockon(ChrCamS& s, uint32_t cb, uint32_t op, float bottom, float* eye, float* rot, float* tgt) {
    float h = bc_h(cb), pos[3], o[3], to[3], dir[3] = {0, 0, 1}, O[3], a, b;
    bc_v(cb + 0x40, pos);
    pos[1] = std::min(pos[1], bottom + h * 0.5f);
    bc_tpos(op, o);
    for (int i = 0; i < 3; i++) to[i] = o[i] - pos[i];
    to[1] += h * 0.5f - bc_h(op) * 0.5f;
    float len = bc_len(to);
    if (len >= 0.01f) for (int i = 0; i < 3; i++) dir[i] = to[i] / len;
    tgt[0] = 0.0f; tgt[1] = -h * 0.7f; tgt[2] = 0.0f;
    float base = bc_ofs(h, s.mode, O);
    O[1] -= tgt[1];
    float u = bc_ease(bc_cl(len / 100.0f, 0.0f, 1.0f)) * 0.2f + 0.8f;
    for (float& v : O) v *= u;
    tgt[1] *= 1.0f - (1.0f - u) * 0.5f;
    float mp = bc_f(cb, 0xD6) ? BC_PI * 0.99f : BC_PI * 0.35f;
    bc_pitch(dir, mp, a, b);
    float pitch = mp * a * 0.4f;
    bc_rx(O, pitch);
    for (float& v : O) v *= 1.0f - b * 0.3f;
    base = base + (pitch - base * b);
    float lim = bc_slim(cb), hz = bc_lxz(to), ol = bc_lxz(O);
    float fov = atanf((bc_split() ? 256.0f : 512.0f) * 0.5f / 433.0f) * 2.0f, half = fov * 0.7f, tn = tanf(half);
    float spread = hz > 0.01f ? atanf(tn * (ol / hz)) : (tn * ol * hz > 0.0f ? BC_HPI : -BC_HPI);
    float sd = s.side / lim, turn = half + spread * (lim - fov) / lim;
    bc_ry(O, turn * sd);
    turn = (turn + spread * (lim / BC_HPI)) * 0.5f * sd;
    s.yofs = turn;
    bc_place(s, cb, pos, O, base, wrap_angle(s.yaw - turn), eye, rot, tgt);
}

static void bc_free(ChrCamS& s, uint32_t cb, float* eye, float* rot, float* tgt) {
    float h = bc_h(cb), pos[3], O[3];
    bc_v(cb + 0x40, pos);
    float pitch = bc_ofs(h, s.mode, O);
    eye[0] = pos[0] + sinf(s.yaw) * O[2]; eye[1] = pos[1] + O[1]; eye[2] = pos[2] + cosf(s.yaw) * O[2];
    tgt[0] = pos[0]; tgt[1] = pos[1] - h * 0.7f; tgt[2] = pos[2];
    rot[0] = pitch; rot[1] = s.yaw; rot[2] = 0.0f;
    eye[1] += bc_bob(s, cb);
}

// SZ follow camera, measured on SZ: 54.4 degrees across at 16:9, 2.83 heights from the fighter and up to 35 degrees off the line to the
// opponent, on the side the fighter moves to; it looks halfway between both. The body leads the camera (lag up to the caps, in heights)
static const float SZ_M5 = 3.457f, SZ_DIST = 2.83f, SZ_SIDE = 0.61f, SZ_LAG = 0.13f;
static void bc_sz(ChrCamS& s, uint32_t cb, uint32_t op, bool lock, float bottom, float* eye, float* rot, float* tgt) {
    float h = bc_h(cb), p[3], q[3], T = bc_k() / 30.0f;
    bc_v(cb + 0x40, p); bc_tpos(op, q);
    p[1] = std::min(p[1], bottom) - 0.4f * h;
    q[1] -= 0.4f * bc_h(op);
    float dh = q[1] - p[1];
    q[1] = p[1] + (dh > 0.0f ? std::max(dh - 0.5f * h, 0.0f) : std::min(dh + 0.5f * h, 0.0f));   // small height differences do not move it
    if (!s.sz) {
        s.sz = true;
        for (int i = 0; i < 3; i++) s.sa[i] = s.sp[i] = p[i];
        s.ss = s.sc = s.side < 0.0f ? -1.0f : 1.0f;
    }
    float rx = cosf(s.yaw), rz = -sinf(s.yaw), mv = ((p[0] - s.sp[0]) * rx + (p[2] - s.sp[2]) * rz) / h;
    if (fabsf(mv) < 4.0f) s.ss -= 0.8f * mv;
    if (s.keys & 3) s.ss = s.keys & 1 ? -1.0f : 1.0f;
    float g = s.ss < 0.0f ? -1.0f : 1.0f;
    if (fabsf(s.ss) < 0.6f) s.ss += g * T;
    s.ss = bc_cl(s.ss, -1.0f, 1.0f);
    s.sc += (s.ss - s.sc) * (1.0f - expf(-T / 0.12f));
    for (int i = 0; i < 3; i++) s.sp[i] = p[i];
    float dx = q[0] - p[0], dz = q[2] - p[2], hz = sqrtf(dx * dx + dz * dz);
    float w = bc_split() ? 0.5f : 1.0f, ph = -s.sc * w * (lock ? SZ_SIDE * (0.5f + 0.25f * bc_cl(hz / h - 1.0f, 0.0f, 2.0f)) : 0.22f);
    float yw = s.yaw + ph, sn = sinf(yw), cs = cosf(yw), a = 1.0f - expf(-T / SZ_LAG), d[3];
    for (int i = 0; i < 3; i++) d[i] = (p[i] - s.sa[i]) * (1.0f - a) / h;
    float fw = bc_cl(d[0] * sn + d[2] * cs, -0.5f, 2.0f), lt = bc_cl(d[0] * cs - d[2] * sn, -0.45f * w, 0.45f * w), vt = bc_cl(d[1], -0.6f, 0.6f);
    s.sa[0] = p[0] - (fw * sn + lt * cs) * h; s.sa[1] = p[1] - vt * h; s.sa[2] = p[2] - (fw * cs - lt * sn) * h;
    static const float P[3] = {1.0f, 1.15f, 1.35f};
    float ds = SZ_DIST * P[s.mode] * std::max(h, 14.0f), el = 0.12f, th = 0.0f;
    if (lock) {   // higher up close; follows an opponent below, stays by the shoulders under one above
        th = atan2f(q[1] - p[1], std::max(hz, 2.0f * h));
        el = bc_cl(0.17f - 0.05f * bc_cl((hz / h - 6.0f) / 7.0f, 0.0f, 1.0f) + (th > 0.0f ? 0.8f : 0.45f) * th, -0.08f, 1.1f);
    }
    float dn = 0.0f, dq = 0.0f, up = 0.0f, ex = 0.0f, ez = 0.0f;
    auto place = [&](float m) {
        float x = ds * m;
        eye[0] = s.sa[0] - x * cosf(el) * sn; eye[1] = std::min(s.sa[1] - x * sinf(el), bottom - 0.1f * h); eye[2] = s.sa[2] - x * cosf(el) * cs;
        dn = atan2f(s.sa[1] - eye[1], x * cosf(el));
        ex = q[0] - eye[0]; ez = q[2] - eye[2];
        float l = sqrtf(ex * ex + ez * ez);
        dq = atan2f(q[1] - eye[1], l);
        up = std::max(0.25f - 0.5f * bc_h(op) / std::max(sqrtf(l * l + (q[1] - eye[1]) * (q[1] - eye[1])), h), 0.12f);
        return dn - dq <= 0.23f + up;
    };
    if (!place(1.0f) && lock) {   // an opponent high up: as far back as it takes to hold both
        float lo = 1.0f, hi = 3.2f;
        for (int i = 0; i < 9; i++) { float m = 0.5f * (lo + hi); if (place(m)) hi = m; else lo = m; }
        place(hi);
    }
    float ry = s.yaw, rp = dn - 0.08f;
    if (lock) {
        float dv = bc_cl(th / 0.4f, 0.0f, 1.0f);
        ry = yw + bc_cl(0.5f * wrap_angle(atan2f(ex, ez) - yw), -0.27f * w, 0.27f * w);
        rp = bc_cl(dq + 0.015f - 0.065f * dv, dn - 0.23f, dn - 0.075f + 0.035f * dv);   // the opponent at mid height while the fighter stays in the picture
        rp = std::max(std::min(rp, dq + up), dn - 0.34f);
    }
    rot[0] = -rp; rot[1] = wrap_angle(ry); rot[2] = 0.0f;
    for (int i = 0; i < 3; i++) tgt[i] = s.sa[i];
}

// node id of the cut block: own node, CHRCUT_NODE_OPP 0x40000000 the opponent's, CHRCUT_NODE_MID 0x20000000 the midpoint of both
static void bc_cnode(uint32_t cb, uint32_t op, int32_t n, float* o) {
    uint32_t k = (uint32_t)n & 0x9FFFFFFFu;
    if (n & 0x40000000) { bc_node(op, k, o); return; }
    if (n & 0x20000000) { float p[3], q[3]; bc_node(cb, k, p); bc_node(op, k, q); for (int i = 0; i < 3; i++) o[i] = (p[i] + q[i]) * 0.5f; return; }
    bc_node(cb, k, o);
}
// ChrCam_CalcCut on the block TTT's StartCut filled (+0x4F0); read only: the timer and flags are stepped by TTT's own CalcCut
static void bc_cut(ChrCamS& s, uint32_t cb, uint32_t op, float* eye, float* rot, float* tgt, bool& snap, bool& r02) {
    const uint32_t k = cb + 0x4F0;
    int32_t timer = (int32_t)psp_l32(k + 0x98), total = (int32_t)psp_l32(k + 0x9C);
    uint32_t fl = psp_l32(k + 0xA0);
    int32_t n88 = (int32_t)psp_l32(k + 0x88), n8c = (int32_t)psp_l32(k + 0x8C), n90 = (int32_t)psp_l32(k + 0x90), n94 = (int32_t)psp_l32(k + 0x94);
    float t = total > 0 ? 1.0f - (float)timer / (float)total : 0.0f;
    float A[3], AD[3], B[3], BD[3], C[3], CD[3], tmp[3];
    bc_v(k + 0x10, A); bc_v(k + 0x20, AD); bc_v(k + 0x30, B); bc_v(k + 0x40, BD); bc_v(k + 0x50, C); bc_v(k + 0x60, CD);
    bool frozen = bc_f(cb, 0xB4), refreshed = false, usedOpp = false, usedMid = false;
    if (n88 >= 0) {
        usedOpp = n88 & 0x40000000; usedMid = !usedOpp && (n88 & 0x20000000);
        if (!(frozen && usedOpp)) bc_cnode(cb, op, n88, A);
        refreshed = true;
    }
    if (n8c >= 0) {
        if (n88 == n8c) AD[0] = AD[1] = AD[2] = 0.0f;
        else {
            bool o2 = n8c & 0x40000000;
            usedOpp |= o2; usedMid |= !o2 && (n8c & 0x20000000);
            if (!(frozen && o2)) { bc_cnode(cb, op, n8c, tmp); for (int i = 0; i < 3; i++) AD[i] = tmp[i] - A[i]; }
        }
        refreshed = true;
    }
    if (n90 >= 0 && !(frozen && (n90 & 0x40000000))) bc_cnode(cb, op, n90, C);
    if (n94 >= 0) {
        if (n90 == n94) CD[0] = CD[1] = CD[2] = 0.0f;
        else if (!(frozen && (n94 & 0x40000000))) { bc_cnode(cb, op, n94, tmp); for (int i = 0; i < 3; i++) CD[i] = tmp[i] - C[i]; }
    }
    if (refreshed) {
        if (usedOpp) bc_look(op, B);
        else if (usedMid) { float p[3], q[3]; bc_look(op, p); bc_look(cb, q); for (int i = 0; i < 3; i++) B[i] = (p[i] + q[i]) * 0.5f; }
        else bc_look(cb, B);
        BD[0] = BD[1] = BD[2] = 0.0f;
    }
    float look[3];
    for (int i = 0; i < 3; i++) { eye[i] = A[i] + AD[i] * t; tgt[i] = B[i] + BD[i] * t; look[i] = C[i] + CD[i] * t; }
    float yaw = lf(k + 0x70) + lf(k + 0x74) * t, pitch = -(lf(k + 0x78) + lf(k + 0x7C) * t), dist = lf(k + 0x80) + lf(k + 0x84) * t;
    float d[3] = {cosf(pitch) * sinf(yaw) * dist, sinf(pitch) * dist, cosf(pitch) * cosf(yaw) * dist};
    for (int i = 0; i < 3; i++) eye[i] -= d[i];
    rot[0] = rot[1] = rot[2] = 0.0f;
    for (int i = 0; i < 3; i++) d[i] = look[i] - eye[i];
    float len = bc_len(d);
    if (len > 0.001f) {
        for (float& v : d) v = bc_cl(v / len, -1.0f, 1.0f);
        rot[0] = asinf(-d[1]);
        rot[1] = fabsf(d[0]) < 0.001f && fabsf(d[2]) < 0.001f ? 0.0f : atan2f(d[0], d[2]);
    }
    bool ending = timer == 1 && !(fl & 0x80);
    snap = (fl & 0x2) || (ending && (fl & 0x4));
    r02 = (fl & 0x10) || (ending && (fl & 0x20));
    if (fl & 0x100) {
        float p[3]; bc_v(cb + 0x40, p);
        float gx = p[0] - s.eye[0], gz = p[2] - s.eye[2];
        if (fabsf(gx) > 0.001f || fabsf(gz) > 0.001f) { float lim = bc_slim(cb); s.side = bc_cl(-wrap_angle(atan2f(gx, gz) - lf(cb + 0xD4)), -lim, lim); }
    }
}

static void bc_behind(uint32_t cb, float* eye, const float* rot) {
    float nd[3], dir[3] = {sinf(rot[1]), 0.0f, cosf(rot[1])};
    bc_node(cb, 0x30, nd);
    float w = -(dir[0] * nd[0] + dir[2] * nd[2]) + bc_h(cb) * 0.15f * (cosf(rot[0]) + 1.0f) + 10.0f;
    float d = dir[0] * eye[0] + dir[2] * eye[2] + w;
    if (d > 0.0f) { eye[0] -= dir[0] * d; eye[2] -= dir[2] * d; }
}

static void bc_turn(const ChrCamS& s, uint32_t cb, uint32_t op, float* rot) {
    float o[3], p[3]; bc_tpos(op, o); bc_v(cb + 0x40, p);
    float yaw = atan2f(o[0] - s.pos[0], o[2] - s.pos[2]);
    float g[3] = {o[0] - p[0], o[1] - p[1], o[2] - p[2]}, dist = bc_len(g);
    float t = dist < 50.0f ? 1.0f : dist < 1000.0f ? 1.0f - (dist - 50.0f) / 950.0f : 0.0f;
    t = bc_ease(t) * (1.0f - s.frac);
    if (t > 0.0f) rot[1] = wrap_angle(rot[1] + wrap_angle(yaw - rot[1]) * t);
}

static int bc_trace(const Ctx& c, const float* eye, const float* tgt, float* pos, float& frac) {
    if (!bc_scr) bc_scr = psp_reserve(0x40);
    if (!bc_scr) { for (int i = 0; i < 3; i++) pos[i] = eye[i]; frac = 1.0f; return 0; }
    for (int i = 0; i < 3; i++) { ef(bc_scr + 4 * i, eye[i]); ef(bc_scr + 0x10 + 4 * i, tgt[i]); }
    ef(bc_scr + 0xC, 1.0f); ef(bc_scr + 0x1C, 1.0f);
    uint32_t hit = cl_call(c, 0x089AC748u, bc_scr + 0x20, bc_scr, bc_scr + 0x10, bc_scr + 0x30, bc_scr + 0x34, 0) & 0xFF;
    bc_v(bc_scr + 0x20, pos);
    frac = lf(bc_scr + 0x30);
    return (int)hit;
}

// ChrCam_UpdateInput: distance preset and the follow yaw (lock-on: towards the opponent, side by the camera keys or the yaw change)
static void bc_input(ChrCamS& s, const Ctx& c, uint32_t cb, uint32_t op, uint32_t slot) {
    int pk = lmp_player(psp_l32(cb + 4), psp_l32(cb + 8)), keys = pk >= 0 ? psp_input_cam(pk) : 0;
    uint32_t pf = psp_l32(0x08A7F708u);   // player 1: the game's own camera distance option (profile +0x52C6, Options writes 3..5)
    if (pk == 0 && bc_ok(pf)) { int v = psp_l8(pf + 0x52C6); bc_preset[0] = std::min(v >= 3 ? v - 3 : v, 2); }
    if (pk >= 0 && (keys & 4) && !(s.keys & 4)) {
        bc_preset[pk] = (bc_preset[pk] + 1) % 3;
        if (pk == 0 && bc_ok(pf)) { psp_s8(pf + 0x52C6, 3u + (uint32_t)bc_preset[0]); bc_save_byte(pf, 0x52C6); }
        printf("cam: distancia %d%s\n", bc_preset[pk] + 1, pk == 0 ? " (ajuste del juego)" : "");
    }
    s.mode = pk >= 0 ? bc_preset[pk] : 0;
    s.keys = keys;
    if (bc_f(cb, 5)) {
        float step = wrap_angle(bc_oyaw(cb, op) - s.yaw);
        if (!bc_f(cb, 0xCD)) step *= bc_rk(0.25f);
        s.yaw = wrap_angle(s.yaw + step);
        s.ystep = step;
        if (bc_f(cb, 0xD2)) return;
        float lim = bc_slim(cb);
        if ((bc_f(cb, 5) && !bc_pf(cb, 5)) || (!(keys & 3) && bc_f(cb, 0xD5))) s.side = s.side > 0.0f ? lim : -lim;
        else if (keys & 1) s.side = -lim;
        else if (keys & 2) s.side = lim;
        else {
            float d = s.ystep;
            if (d > BC_HPI) d -= BC_PI;
            if (d < -BC_HPI) d += BC_PI;
            s.side = bc_cl(s.side + d, -lim, lim);
        }
    } else if (bc_f(cb, 0xC9)) {
        s.yaw = wrap_angle(s.yaw + lf(cb + 0x790) * 0.0333333333f * bc_k());
        if (hud_guest(c, 0x08932010u, cb, 0x6A, 1)) s.yaw -= BC_PI / 60.0f * bc_k();
        if (hud_guest(c, 0x08932010u, cb, 0x6B, 1)) s.yaw += BC_PI / 60.0f * bc_k();
    } else if (bc_f(cb, 0xCA)) {
        float d = wrap_angle(lf(cb + 0xD4) - s.yaw);
        s.yaw = wrap_angle(bc_appr(s.yaw, s.yaw + d, std::min(sinf(fabsf(d)) * 0.05f, 0.0333333333f) * bc_k()));
    }
}

static void bc_init(ChrCamS& s, uint32_t cb) {
    const uint32_t m = cb + 0x450;
    bc_v(m, s.eye); bc_v(m + 0x10, s.pos); bc_v(m + 0x20, s.rot); bc_v(m + 0x30, s.tgt);
    s.yaw = lf(m + 0x80); s.ystep = 0.0f; s.side = lf(m + 0x88); s.yofs = 0.0f; s.bob = 0.0f; s.frac = 1.0f; s.hit = 0;
    s.rate = bc_crate(bc_h(cb), s.eye, s.tgt);
    s.why = -1;
    s.sz = false; s.m5 = CM_M5;
    s.live = true;
}

// ChrCam_Update, once per battle tick per fighter, before TTT's 0x08919674 sees the same flags
static void bc_frame(const Ctx& c, uint32_t cb) {
    uint32_t slot = psp_l32(cb + 0x2C);
    if (slot >= 8 || !entity_of(cb)) return;
    ChrCamS& s = bc_st[slot];
    uint32_t now = psp_l32(0x08A78E14u);
    bool fresh = !s.live || now - s.at > 3u;
    if (fresh) bc_init(s, cb);
    s.at = now;
    uint32_t op = bc_opp(cb);
    if (!op) return;
    bc_input(s, c, cb, op, slot);
    float eye[3], rot[3], tgt[3], h = bc_h(cb);
    int why;
    bool keep = false, turn = false, snapc = false, r02 = false;
    const uint32_t k = cb + 0x4F0;
    if (bc_f(cb, 0xCC)) { for (int i = 0; i < 3; i++) { eye[i] = s.pos[i]; rot[i] = s.rot[i]; tgt[i] = s.tgt[i]; } why = 0; }
    else if ((int32_t)psp_l32(k + 0x98) > 0 || (psp_l32(k + 0xA0) & 0x80) || bc_f(cb, 0xDB)) { bc_cut(s, cb, op, eye, rot, tgt, snapc, r02); why = 1; }
    else if (bc_on == 2) {
        bool lock = bc_f(cb, 5) || bc_f(cb, 0xDC) || bc_f(cb, 0xB8);
        bc_sz(s, cb, op, lock, bc_gf(c, 0x089B7524u), eye, rot, tgt);
        keep = true; why = lock ? 5 : 6;
    }
    else if (bc_f(cb, 0xDC) || bc_f(cb, 0xB8)) { bc_fixed(s, cb, op, eye, rot, tgt); turn = true; why = 2; }
    else if (bc_f(cb, 5)) { bc_lockon(s, cb, op, bc_gf(c, 0x089B7524u), eye, rot, tgt); keep = turn = true; why = 3; }
    else { bc_free(s, cb, eye, rot, tgt); keep = true; why = 4; }
    float sp[3] = {0, 0, 0}, sr[2] = {0, 0}, st = 0.0f, ss = 0.0f;   // CamShake_Calc on TTT's slots, own generator (the game's rand stays untouched)
    for (int i = 0; i < 4; i++) { float v = lf(cb + 0x4B0 + 4 * i); if (ss < v) { ss = v; st = lf(cb + 0x4A0 + 4 * i); } }
    if (ss > 0.0f) {
        float amp = std::min(st * 0.05f * ss, 0.1f);
        auto rn = [&]() { bc_rng = bc_rng * 1103515245u + 12345u; return (float)((int)((bc_rng >> 16) & 0xFF) - 0x7F); };
        sr[0] = rn() * 0.0078125f * amp; sr[1] = rn() * 0.0078125f * amp;
        for (float& v : sp) v = rn() * 0.5f * amp;
    }
    for (int i = 0; i < 3; i++) eye[i] += sp[i];
    float lim = bc_gf(c, 0x089B7440u), l = bc_lxz(eye);
    if (lim < l) { eye[0] *= lim / l; eye[2] *= lim / l; }
    l = bc_lxz(tgt);
    if (lim < l) { tgt[0] *= lim / l; tgt[2] *= lim / l; }
    bool smooth = !fresh && !bc_f(cb, 0xCD) && !snapc && !bc_pf(cb, 0xCE);
    s.rate = bc_appr(s.rate, bc_crate(h, eye, tgt), 0.4f / 30.0f * bc_k());
    if (bc_f(cb, 0xCF)) s.rate = 0.3f;
    else if (bc_f(cb, 0xD0)) s.rate = 0.25f;
    else if (bc_f(cb, 0xD1) || r02) s.rate = 0.2f;
    else if (bc_tstop()) s.rate = 1.0f;
    float r = bc_rk(s.rate);
    if (smooth) for (int i = 0; i < 3; i++) s.eye[i] = eye[i] * r + s.eye[i] * (1.0f - r);
    else { for (int i = 0; i < 3; i++) s.eye[i] = eye[i]; s.rate = bc_crate(h, eye, tgt); }
    if (why && why < 5) s.sz = false;
    float mt = why >= 5 ? SZ_M5 : why ? CM_M5 : s.m5;
    s.m5 = smooth ? s.m5 + (mt - s.m5) * bc_rk(0.25f) : mt;
    for (int i = 0; i < 3; i++) s.tgt[i] = tgt[i];
    if (keep) bc_behind(cb, s.eye, rot);
    s.hit = bc_trace(c, s.eye, s.tgt, s.pos, s.frac);
    if (s.hit && turn) bc_turn(s, cb, op, rot);
    for (int i = 0; i < 3; i++) s.rot[i] = smooth ? wrap_angle(s.rot[i] + wrap_angle(rot[i] - s.rot[i]) * r) : rot[i];
    s.rot[0] = wrap_angle(s.rot[0] + sr[0]); s.rot[1] = wrap_angle(s.rot[1] + sr[1]);
    static int logs = 0;
    if ((fresh || why != s.why) && logs < 80) {
        logs++;
        static const char* W[7] = {"mantener", "corte", "fija", "fijada", "libre", "SZ fijada", "SZ libre"};
        float p[3]; bc_v(cb + 0x40, p);
        uint32_t e = entity_of(cb);
        printf("cam: luchador %u %s%s (accion 0x%X, corte %d/%d banderas 0x%X tabla %d/%d) altura %.1f lado %.2f yaw %.2f pos (%.0f %.0f %.0f) +950 (%.0f %.0f %.0f)\n",
               slot, W[why], fresh ? ", iniciada" : "", psp_l32(cb + 0x984), (int)psp_l32(k + 0x98), (int)psp_l32(k + 0x9C), psp_l32(k + 0xA0),
               (int)psp_l32(k), (int)psp_l32(k + 4), h, s.side, s.yaw, p[0], p[1], p[2], lf(e + 0x950), lf(e + 0x954), lf(e + 0x958));
    }
    s.why = why;
}

static bool bc_net() { uint32_t m = psp_l32(0x08B48A28u); return m >= 11 && m <= 13; }

// TTT camera: the same keys, side at +0x4D8 while locked on and the distance (+0x4CC, Options' three values 3..5); its pose feeds movement (+0x474),
// so in network battles both stay as the game set them
// network: the local fighter's keys leave as command 9 (1 left, 2 right, 3 distance) and every machine applies them to that
// player's fighter at the same lockstep frame, so the pose that feeds movement stays equal everywhere
static void bc_net_keys(uint32_t cb) {
    static int prev = 0, rep = 0;
    if ((int)psp_l32(cb + 0x2C) != local_slot_cache || !pl_net()) return;
    int k = psp_input_cam(0);
    uint8_t d[1] = {0};
    if ((k & 4) && !(prev & 4)) d[0] = 3;
    else if ((k & 3) && (!(prev & 3) || ++rep >= 10)) { rep = 0; d[0] = k & 1 ? 1 : 2; }
    prev = k;
    if (d[0]) nc_send(9, d);
}
static void bc_net_cmd(int k, int code, uint32_t f) {
    uint32_t tb = psp_l32(0x08A7DBC8u), b = bc_ok(tb) ? psp_l32(tb + 4) : 0, n = bc_ok(tb) ? psp_l32(tb) : 0;
    if (bc_on || !bc_ok(b) || n > 8) return;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t cb = b + 0x1A90u * i, t = psp_l32(cb + 4), m = psp_l32(cb + 8);
        if (!psp_l32(cb + 0xC) || t > 1 || m > 1 || (int32_t)psp_l32(0x08B48E84u + 8 * t + 4 * m) != k || !entity_of(cb)) continue;
        static int logs = 0;
        if (code == 3) {
            uint32_t v = psp_l32(cb + 0x4CC), pf = psp_l32(0x08A7F708u), p = v > 5 ? 0 : (v % 3 + 1) % 3;
            psp_s32(cb + 0x4CC, (v < 3 ? 0 : 3) + p);
            psp_s32(0x08B48A54u + 4u * t, 3 + p);
            if ((int)psp_l32(cb + 0x2C) == local_slot_cache && bc_ok(pf)) { psp_s8(pf + 0x52C6, 3 + p); bc_save_byte(pf, 0x52C6); }
            if (logs++ < 40) printf("cam: red: distancia TTT %u del jugador %d en el cuadro %u\n", p + 1, k + 1, f);
        } else if ((code == 1 || code == 2) && bc_f(cb, 5)) {
            float lim = bc_slim(cb);
            ef(cb + 0x4D8, code == 1 ? -lim : lim);
            if (logs++ < 40) printf("cam: red: lado %s del jugador %d en el cuadro %u\n", code == 1 ? "izquierdo" : "derecho", k + 1, f);
        }
        return;
    }
}
static void bc_ttt(uint32_t cb) {
    uint32_t slot = psp_l32(cb + 0x2C);
    if (slot >= 8 || !entity_of(cb)) return;
    if (bc_net()) { bc_net_keys(cb); return; }
    int pk = lmp_player(psp_l32(cb + 4), psp_l32(cb + 8));
    if (pk < 0) return;
    ChrCamS& s = bc_st[slot];
    int keys = psp_input_cam(pk), prev = s.keys;
    s.keys = keys;
    if (bc_net()) return;
    if ((keys & 4) && !(prev & 4)) {
        // 0..2 are the near variants of 3..5 (0x0891986C swaps them by the table 0x08A6C3EC): the preset moves, the variant stays
        uint32_t m = psp_l32(cb + 0x4CC), pf = psp_l32(0x08A7F708u), p = m > 5 ? 0 : (m % 3 + 1) % 3;
        psp_s32(cb + 0x4CC, (m < 3 ? 0 : 3) + p);
        if (psp_l32(cb + 4) < 2) psp_s32(0x08B48A54u + 4u * psp_l32(cb + 4), 3 + p);   // BattleSide option A, read at each fighter reset
        if (pk == 0 && bc_ok(pf)) { psp_s8(pf + 0x52C6, 3 + p); bc_save_byte(pf, 0x52C6); }
        printf("cam: distancia TTT %u (valor %u -> %u)%s\n", p + 1, m, (m < 3 ? 0 : 3) + p, pk == 0 ? " (ajuste del juego)" : "");
    }
    if ((keys & 3) && bc_f(cb, 5)) { float lim = bc_slim(cb); ef(cb + 0x4D8, keys & 1 ? -lim : lim); }
}

static void bc_update(Ctx& c, void (*orig)(Ctx&)) {
    bc_read();
    if (!bc_on) bc_ttt(c.r[4]);
    if (bc_on) {
        auto t0 = std::chrono::steady_clock::now();
        bc_frame(c, c.r[4]);
        static double acc = 0.0;
        static int n = 0;
        acc += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
        if (++n == 3600) { printf("cam: BT3 coste medio %.1f us por luchador y tick\n", acc / n); acc = 0.0; n = 0; }
    }
    orig(c);
}

// First person (TTT_CAMERA 3, not in LAN / online / local): every battle camera (follow, special, CMAN) ends in 0x089ABE54(cam, eye) with its
// view matrix at +0x40; phases 3 and 4 replace it by the eyes of the local fighter. The skeleton is posed after the cameras, so the
// battle draw 0x0885AD48 builds it again. Models face -Z with -Y up
static const float FP_M5 = 1.376f, FP_NEAR = 0.6f;   // 72 degrees vertical
void psp_gpu_fig_off(const float* d);
static uint32_t fp_hide = 0;   // fighter drawn with arms and legs only in the current battle draw
static uint32_t fp_c[8], fp_ct[8];
static float fp_o[8][20];   // the game's own view matrix and eye of each replaced camera

static bool fp_gate() {
    if (!fp_on || pl_net() || bc_net() || lmp_n() >= 2) return false;
    uint32_t m = psp_l32(0x08A7D880u);
    return bc_ok(m) && (psp_l32(m) == 3 || psp_l32(m) == 4) && psp_l32(0x08A7E260u) && psp_l32(0x08A7DBC8u);
}
static int fp_idx(uint32_t cam) {
    for (int i = 0; i < 8; i++) if (cam && fp_c[i] == cam) return i;
    return -1;
}
static bool fp_is(uint32_t cam) { int k = fp_idx(cam); return k >= 0 && psp_l32(0x08A78E14u) - fp_ct[k] <= 4u; }
static void fp_note(uint32_t cam, bool on) {
    int k = -1;
    for (int i = 0; i < 8; i++) if (fp_c[i] == cam) k = i;
    if (!on) { if (k >= 0) fp_c[k] = 0; return; }
    uint32_t t = psp_l32(0x08A78E14u);
    for (int i = 0; i < 8 && k < 0; i++) if (!fp_c[i] || t - fp_ct[i] > 4u) k = i;
    if (k >= 0) { fp_c[k] = cam; fp_ct[k] = t; }
}
static bool fp_rows(uint32_t a, float* m, float* sc) {
    for (int i = 0; i < 12; i++) m[i] = lf(a + 16 * (i / 3) + 4 * (i % 3));
    for (int r = 0; r < 3; r++) {
        sc[r] = bc_len(m + 3 * r);
        if (!std::isfinite(sc[r]) || sc[r] < 1e-3f) return false;
        for (int k = 0; k < 3; k++) m[3 * r + k] /= sc[r];
    }
    return std::isfinite(m[9]) && std::isfinite(m[10]) && std::isfinite(m[11]);
}
static bool fp_special(uint32_t cam, uint32_t cb) {   // CMAN, Power Impact and the cuts of skills, ultimates and transformations
    if (cm_view(cam) || pw_shared()) return true;
    uint32_t k = cb + 0x4F0;
    bool cut = (int32_t)psp_l32(k + 0x98) > 0 || (psp_l32(k + 0xA0) & 0x80) || bc_f(cb, 0xDB);
    return cut && psp_l32(cb + 0x984) >= 0x100u;
}
// hidden by the animation (event bits 25 / 26, visibility bit 2 of the draw flags) for 3 frames in a special camera: the game's camera
static bool fp_hidden(int slot, uint32_t e, uint32_t cb) {
    static uint32_t t0[8], tl[8];
    uint32_t t = psp_l32(0x08A78E14u);
    bool h = !(psp_l32(e + 0xA60) & 2) || psp_l8(cb + 0xE1B) || psp_l8(cb + 0xFBD);
    if (!h) { t0[slot] = 0; return false; }
    if (!t0[slot] || t - tl[slot] > 8) t0[slot] = t ? t : 1;
    tl[slot] = t;
    return t - t0[slot] >= 3;
}
// eye and axes (right, down, forward). Special cameras: the head as animated. Combat: half head, half rival, level horizon, and the eye
// between the head and a fixed point over the waist; a head turned far from the rival takes the whole view
static bool fp_pose(int slot, uint32_t cam, float* eye, float ax[3][3], uint32_t& ent) {
    if (slot < 0 || slot >= 8) return false;
    uint32_t e = psp_l32(0x08B61178u + 4 * slot), hdr = bc_ok(e) ? psp_l32(e + 0x14) : 0, cb = bc_entry((uint32_t)slot);
    if (!cb || !bc_ok(hdr) || psp_l32(hdr) != 0x6C644D70u) return false;
    uint32_t bt = psp_l32(hdr + 0x50), nb = psp_l32(hdr + 8), nd = psp_l32(e + 0xDACu + 4 * 0x2F), nw = psp_l32(e + 0xDACu + 4 * 0x03);
    if (bt < 0x08000000u) bt += hdr;
    if (!bc_ok(bt) || !bc_ok(nd) || !bc_ok(nw) || nb > 256) return false;
    bool spc = fp_special(cam, cb), hidden = fp_hidden(slot, e, cb);
    if (spc && hidden) return false;
    float neck = 0.0f, top = 0.0f, head = 0.0f, waist = 0.0f;
    for (uint32_t i = 0; i < nb; i++) {
        uint32_t r = bt + 0xA0 * i, id = psp_l16(r + 0xA) & 0xFF;
        float y = lf(r + 0x14);
        top = std::min(top, y);
        if (id == 0x2E) neck = y;
        if (id == 0x2F) head = y;
        if (id == 0x03) waist = y;
    }
    float n[12], ns[3], W[3], h = -top * 1.08f;
    if (top > -0.5f || head > -0.5f || !fp_rows(nd + 0x10, n, ns)) return false;
    bc_v(nw + 0x40, W);
    float hf[3], hd[3], T[9];
    for (int k = 0; k < 3; k++) { hf[k] = -n[6 + k]; hd[k] = n[3 + k]; }
    for (int k = 0; k < 3; k++) { T[k] = hd[k]; T[3 + k] = hf[k]; T[6 + k] = n[9 + k] - W[k]; }
    if (!spc) {
        uint32_t op = bc_opp(cb);
        float O[3] = {0, 0, 0}, lo = 0.0f, s = 0.0f;
        if (op && op != cb && psp_l32(op + 0xC) && entity_of(op)) { bc_look(op, O); for (int k = 0; k < 3; k++) O[k] -= n[9 + k]; lo = bc_len(O); }
        if (lo > 1.0f) {
            float a = acosf(bc_cl((O[0] * hf[0] + O[1] * hf[1] + O[2] * hf[2]) / lo, -1.0f, 1.0f));
            s = bc_cl((a - 1.3f) / 0.8f, 0.0f, 1.0f);   // 75 to 120 degrees
            s = s * s * (3.0f - 2.0f * s);
            float wo = 0.5f * (1.0f - s);
            for (int k = 0; k < 3; k++) T[3 + k] = hf[k] * (1.0f - wo) + O[k] / lo * wo;
        }
        float wr = 0.1f + 0.9f * s, len = 0.95f * (waist - head) * ns[1];
        for (int k = 0; k < 3; k++) {
            T[k] = hd[k] * wr + (k == 1 ? 1.0f - wr : 0.0f);
            T[6 + k] = 0.5f * T[6 + k] + (k == 1 ? -0.5f * len : 0.0f);
        }
        float l = bc_len(T + 3);
        if (l > 1e-3f) for (int k = 0; k < 3; k++) T[3 + k] /= l;
    }
    static struct { uint32_t t; float a[9], b[9], pa, pb, qa, qb; } S[8];
    uint32_t t = psp_l32(0x08A78E14u), dt = t - S[slot].t;
    float *o = S[slot].a, *p = S[slot].b;
    if (dt) { S[slot].pb = S[slot].pa; S[slot].qb = S[slot].qa; memcpy(p, o, sizeof S[slot].a); S[slot].t = t; if (dt > 8) memset(p, 0, sizeof S[slot].b); }
    float w = 1.0f, wp = 1.0f, wu = 1.0f, wd = 1.0f, wq = 1.0f;
    if (bc_len(p + 3) > 0.5f) {
        float a = acosf(bc_cl(p[3] * T[3] + p[4] * T[4] + p[5] * T[5], -1.0f, 1.0f)), st = (float)std::max(1u, std::min(dt, 8u));
        w = spc ? 0.35f : 0.07f + 0.23f * std::min(1.0f, a / 1.2f);
        wp = spc ? 0.5f : 0.12f;
        w = 1.0f - powf(1.0f - w, st); wp = 1.0f - powf(1.0f - wp, st); wu = 1.0f - powf(0.5f, st); wd = 1.0f - powf(0.85f, st); wq = 1.0f - powf(0.88f, st);
    }
    for (int k = 0; k < 9; k++) o[k] = p[k] + (T[k] - p[k]) * (k < 6 ? w : wp);
    float l = bc_len(o + 3);
    if (l < 0.1f) { for (int k = 0; k < 6; k++) o[k] = T[k]; l = bc_len(o + 3); }
    if (l < 1e-3f) return false;
    for (int k = 0; k < 3; k++) ax[2][k] = o[3 + k] /= l;
    for (int pass = 0; ; pass++) {
        const float* q = pass ? hd : o;   // looking straight up or down: the head's own vertical
        float dp = q[0] * ax[2][0] + q[1] * ax[2][1] + q[2] * ax[2][2];
        for (int k = 0; k < 3; k++) ax[1][k] = q[k] - dp * ax[2][k];
        l = bc_len(ax[1]);
        if (l > 0.05f) break;
        if (pass) return false;
    }
    for (int k = 0; k < 3; k++) ax[1][k] /= l;
    for (int k = 0; k < 3; k++) ax[0][k] = ax[1][(k + 1) % 3] * ax[2][(k + 2) % 3] - ax[1][(k + 2) % 3] * ax[2][(k + 1) % 3];
    float up = (neck < 0.0f ? std::max(0.02f * h, head - neck + 0.105f * h) : 0.07f * h) * ns[1], fw = 0.0f, hw = h * ns[1], rr = 0.055f * hw;
    for (int k = 0; k < 3; k++) eye[k] = W[k] + o[6 + k] - ax[1][k] * up - ax[2][k] * 0.12f * hw;
    for (uint32_t b : {0x13u, 0x21u}) {   // only as far forward as it takes to leave the cut of the arms (radius rr) under or beside the view
        uint32_t q = psp_l32(e + 0xDACu + 4 * b);
        if (!bc_ok(q)) continue;
        float J[3], v[3] = {0, 0, 0};
        bc_v(q + 0x40, J);
        for (int a = 0; a < 3; a++) for (int k = 0; k < 3; k++) v[a] += (J[k] - eye[k]) * ax[a][k];
        float free = std::max((v[1] - 1.24f * rr) * FP_M5, (fabsf(v[0]) - 1.63f * rr) * FP_M5 * 9.0f / 16.0f);
        fw = std::max(fw, std::min(v[2] - bc_cl(free, -rr, 0.15f * hw), 0.45f * hw));
    }
    S[slot].pa = S[slot].pb + (fw - S[slot].pb) * (fw > S[slot].pb ? wu : wd);
    // combat: the camera further back, with the own arms and legs moved the same so that they stay in the view
    S[slot].qa = S[slot].qb + ((spc ? 0.0f : 0.22f * hw) - S[slot].qb) * wq;
    float off[3];
    for (int k = 0; k < 3; k++) off[k] = -ax[2][k] * S[slot].qa;
    psp_gpu_fig_off(off);
    for (int k = 0; k < 3; k++) {
        eye[k] += ax[2][k] * S[slot].pa + off[k];
        if (!std::isfinite(eye[k]) || !std::isfinite(ax[2][k])) { S[slot].t = t - 100; return false; }
    }
    ent = e;
    static int logs = 0; static int ls = -1;
    if (ls != (int)spc && logs < 2) { ls = spc; logs++; printf("cam: primera persona, luchador %d, %s, accion 0x%X, altura %.1f, escala %.2f\n", slot, spc ? "camara especial" : "combate", psp_l32(cb + 0x984), h, ns[1]); }
    return true;
}
static bool fp_view(Ctx& c, void (*orig)(Ctx&), int slot, uint32_t& ent) {
    uint32_t cam = c.r[4];
    float eye[3], ax[3][3], v[4];
    if (!fp_pose(slot, cam, eye, ax, ent)) { fp_note(cam, false); return false; }
    for (int j = 0; j < 3; j++) {
        for (int i = 0; i < 3; i++) ef(cam + 0x40 + 16 * i + 4 * j, ax[j][i]);
        ef(cam + 0x70 + 4 * j, -(eye[0] * ax[j][0] + eye[1] * ax[j][1] + eye[2] * ax[j][2]));
    }
    for (int i = 0; i < 4; i++) ef(cam + 0x4C + 16 * i, i == 3 ? 1.0f : 0.0f);
    static const uint32_t OFF[4] = {0x80, 0x94, 0xC0, 0xD4};
    for (int i = 0; i < 4; i++) v[i] = lf(cam + OFF[i]);
    float k = v[1] > 1.0f ? FP_M5 * 136.0f / v[1] : 1.0f;
    bool c0 = v[1] != 0.0f && v[3] != 0.0f && fabsf((v[2] / v[3]) / (v[0] / v[1]) - 1.0f) < 0.1f;
    for (int i = 0; i < 4; i++) ef(cam + OFF[i], v[i] * (i < 2 || c0 ? k : 1.0f));
    fp_note(cam, true);
    orig(c);
    for (int i = 0; i < 4; i++) ef(cam + OFF[i], v[i]);
    for (int i = 0; i < 3; i++) ef(cam + 0x220 + 4 * i, eye[i]);
    return true;
}
static int fp_busy = 0;   // 1: the replaced matrix goes to the game as it is, 2: the game's own camera again
static bool fp_fcam(uint32_t cam) {
    uint32_t o = cam - psp_l32(0x08A7E260u) - 0x720u;
    return o < 4 * 0x290u && o % 0x290u == 0;
}
static bool fp_mats(Ctx& c, void (*orig)(Ctx&)) {
    uint32_t cam = c.r[4];
    if (fp_busy == 1) { orig(c); return true; }
    if (!fp_on || fp_busy) return false;
    if (!fp_gate() || (!fp_fcam(cam) && !cm_view(cam))) { fp_note(cam, false); return false; }
    float o[20];
    for (int i = 0; i < 16; i++) o[i] = lf(cam + 0x40 + 4 * i);
    for (int i = 0; i < 4; i++) o[16 + i] = lf(c.r[5] + 4 * i);
    uint32_t ent;
    if (!fp_view(c, orig, (int)cl_call(c, 0x089ACA2Cu, 0, 0, 0, 0, 0, 0), ent)) return false;
    int k = fp_idx(cam);
    if (k >= 0) memcpy(fp_o[k], o, sizeof o);
    return true;
}
static void fp_abe54(Ctx& c) { fp_busy = 1; cl_call(c, 0x089ABE54u, c.r[4], c.r[5], 0, 0, 0, 0); fp_busy = 0; }
// before the battle draw: the camera again with the pose that is drawn
static void fp_draw(const Ctx& c, uint32_t cam) {
    fp_hide = 0;
    if (!fp_gate() || (!fp_fcam(cam) && !cm_view(cam))) return;
    int k = fp_is(cam) ? fp_idx(cam) : -1;
    Ctx c2 = c;
    c2.r[4] = cam; c2.r[5] = cam + 0x220u;
    uint32_t ent;
    if (fp_view(c2, fp_abe54, (int)cl_call(c, 0x089ACA2Cu, 0, 0, 0, 0, 0, 0), ent)) fp_hide = ent;
    static bool own = false; static int lg = 0;
    if (own != (fp_hide != 0)) { own = !own; if (lg++ < 24) printf("cam: %s\n", own ? "vista en primera persona" : "luchador oculto, camara del juego"); }
    if (fp_hide) {
    } else if (k >= 0) {
        for (int i = 0; i < 16; i++) ef(cam + 0x40 + 4 * i, fp_o[k][i]);
        for (int i = 0; i < 4; i++) ef(cam + 0x220 + 4 * i, fp_o[k][16 + i]);
        fp_busy = 2; cl_call(c, 0x089ABE54u, cam, cam + 0x220u, 0, 0, 0, 0); fp_busy = 0;
    } else return;
    cl_call(c, 0x089AC060u, cam, 1, 0, 0, 0, 0); cl_call(c, 0x089AF33Cu, 0, 0, 0, 0, 0, 0); cl_call(c, 0x089AF48Cu, 0, 0, 0, 0, 0, 0);
}
// 0x0887FCAC: the 5 planes every effect quad is clipped against on the CPU (0x08B407E0), fixed at 30 degrees up and down whatever the
// camera's projection: 40 in first person
static void fp_planes(Ctx& c, void (*orig)(Ctx&)) {
    orig(c);
    if (!fp_on || !fp_is(psp_l32(0x08A7E25Cu))) return;
    const uint32_t P = 0x08B407E0u;
    const float cs = 0.76604f, sn = 0.64279f;
    for (int k = 0; k < 4; k++) {
        float a = lf(P + 4 * k), b = lf(P + 16 + 4 * k);
        float y = (a - b) / 1.7320508f, z = a + b;
        ef(P + 4 * k, cs * y + sn * z);
        ef(P + 16 + 4 * k, sn * z - cs * y);
    }
}
static bool fp_aura(uint32_t owner) { return fp_hide && owner < 8 && psp_l32(0x08B61178u + 4 * owner) == fp_hide; }

// TTT draws from 10.3 units (BT3's 0.3 plus the 10 its cameras are pulled back): what is closer loses its depth order and the camera
// sees through the model. Near plane by the closest bone, down to BT3's 0.3; far shots keep TTT's
static float bc_near(uint32_t cam, float n) {
    if (wi_3d) return std::min(n, 1.0f);   // the balls of the wish screen are close
    static uint32_t kc = 0, kt = 0, km[4] = {0, 0, 0, 0};
    static float kn = 0.0f;
    uint32_t t = psp_l32(0x08A78E14u), m[4];
    for (int i = 0; i < 4; i++) m[i] = psp_l32(cam + (i < 3 ? 0x70u + 4 * i : 0x60u));
    if (cam == kc && t == kt && !memcmp(m, km, sizeof m)) return kn;
    kc = cam; kt = t; memcpy(km, m, sizeof m); kn = n;
    float v[12];
    for (int r = 0; r < 4; r++) for (int k = 0; k < 3; k++) v[3 * r + k] = lf(cam + 0x40u + 16 * r + 4 * k);
    uint32_t tb = psp_l32(0x08A7DBC8u);
    int cnt = tb ? (int)psp_l32(tb) : 0;
    if (cnt < 1 || cnt > 8) return kn;
    for (int i = 0; i < cnt; i++) {
        uint32_t cb = psp_l32(tb + 4) + 0x1A90u * i, e = psp_l32(cb + 0xC) ? entity_of(cb) : 0;
        if (!bc_ok(e)) continue;
        float mg = 0.35f * bc_h(cb), lim = 2.0f * n + mg, best = lim * lim;
        for (uint32_t b = 0; b < 60; b++) {
            uint32_t p = psp_l32(e + 0xDACu + 4 * b);
            if (!bc_ok(p)) continue;
            float x = lf(p + 0x40), y = lf(p + 0x44), z = lf(p + 0x48), d2 = 0.0f;
            for (int k = 0; k < 3; k++) { float q = x * v[k] + y * v[3 + k] + z * v[6 + k] + v[9 + k]; d2 += q * q; }
            if (d2 < best) best = d2;
        }
        kn = std::min(kn, std::max(0.3f, 0.5f * (sqrtf(best) - mg)));
    }
    return kn;
}

// Second charge phase, measured on SZ: field of view x1.3 and the camera 1.35 times as far, a little higher and tilted down; in 0.3 s,
// back 0.75 s after the charge ends (sparking does not end it). View only, on top of TTT's or BT3's follow camera
static const float CZ_FOV = 1.3f, CZ_DIST = 0.35f, CZ_UP = 0.3f, CZ_TILT = 0.05f, CZ_IN = 0.3f, CZ_OUT = 0.75f;
static uint8_t cz_ph[8];
static bool cz_far[8];
static float cz_u[8], cz_z[8] = {1, 1, 1, 1, 1, 1, 1, 1};
static float cz_fov(uint32_t cam) {
    for (int i = 0; i < 8; i++) if (cam && bc_st[i].cam == cam) return cz_z[i];
    return 1.0f;
}
static float cz_apply(const Ctx& c, uint32_t slot, uint32_t pe, uint32_t pa) {
    static uint32_t vb[8];
    static std::chrono::steady_clock::time_point tm[8];
    uint32_t now = psp_l32(0x08A78E14u), cb = bc_entry(slot);
    if (now != vb[slot]) {
        auto t = std::chrono::steady_clock::now();
        float dt = std::chrono::duration<float>(t - tm[slot]).count();
        tm[slot] = t; vb[slot] = now;
        if (dt > 1.0f) { cz_u[slot] = 0.0f; cz_far[slot] = false; }
        dt = std::min(dt, 0.05f);
        bool far = cb && (cz_ph[slot] == 2 || (cz_far[slot] && cz_ph[slot] == 3 && psp_l32(cb + 0x984) == 60));
        static int lg = 0;
        if (far != cz_far[slot] && lg < 24) { lg++; printf("cam: carga fase 2, casilla %u %s\n", slot, far ? "se aleja" : "vuelve"); }
        cz_far[slot] = far;
        cz_u[slot] = bc_appr(cz_u[slot], far ? 1.0f : 0.0f, dt / (far ? CZ_IN : CZ_OUT));
    }
    float u = cz_u[slot];
    if (u <= 0.0f || !cb) return cz_z[slot] = 1.0f;
    float k = u * u * (3.0f - 2.0f * u), h = bc_h(cb), eye[3], p[3], a[2] = {lf(pa), lf(pa + 4)}, to[3], pos[3], fr;
    bc_v(pe, eye); bc_v(cb + 0x40, p);
    float d[3] = {eye[0] - p[0], eye[1] - p[1], eye[2] - p[2]}, b = k * bc_cl(bc_len(d) * CZ_DIST, 0.5f * h, 1.5f * h);
    to[0] = eye[0] - b * cosf(a[0]) * sinf(a[1]);
    to[1] = eye[1] + b * sinf(a[0]) - k * CZ_UP * h;
    to[2] = eye[2] - b * cosf(a[0]) * cosf(a[1]);
    float lim = bc_gf(c, 0x089B7440u), l = bc_lxz(to);
    if (lim > 1.0f && lim < l) { to[0] *= lim / l; to[2] *= lim / l; }
    bc_trace(c, to, eye, pos, fr);
    for (int i = 0; i < 3; i++) ef(pe + 4 * i, pos[i]);
    ef(pa, a[0] - k * CZ_TILT);
    return cz_z[slot] = 1.0f + (CZ_FOV - 1.0f) * k;
}

static void bc_proj(Ctx& c, void (*orig)(Ctx&)) {
    uint32_t m = c.r[5];
    if (c.r[4] != 0 || !m) { orig(c); return; }
    float m0 = lf(m), m5 = lf(m + 20), m11 = lf(m + 44);
    if (!(m11 < -0.5f && m5 > 0.5f && m5 < 8.0f)) { orig(c); return; }
    uint32_t cur = psp_l32(0x08A7E25Cu);
    bool ours = false;
    float m5w = CM_M5;
    for (auto& s : bc_st) if (s.live && s.cam == cur) { ours = true; m5w = s.m5; }
    if (fabsf(m5 - CM_M5) < 0.02f) { orig(c); return; }
    bc_m5 = m5;
    bool fp = fp_on && fp_is(cur);
    float tgt = fp ? FP_M5 : ours && bc_on ? m5w : patch_cman_bt3.val && cm_view(cur) ? CM_M5 : 0.0f;
    float z2 = fp ? 1.0f : cz_fov(cur);
    if (tgt == 0.0f && z2 <= 1.0f) { orig(c); return; }
    float k = (tgt > 0.0f ? tgt / m5 : 1.0f) / z2;
    float m10 = lf(m + 40), m14 = lf(m + 56), n0 = lf(cur + 0x250), f0 = lf(cur + 0x254), n1 = n0;
    if (tgt > 0.0f && fabsf(n0 - 10.3f) < 0.1f && f0 > 100.0f) n1 = fp ? FP_NEAR : bc_near(cur, n0);
    ef(m, m0 * k); ef(m + 20, m5 * k);
    if (n1 < n0) {
        float z = m14 * (1.0f / n0 - 1.0f / f0) / (1.0f / n1 - 1.0f / f0);
        ef(m + 56, z); ef(m + 40, m10 + (z - m14) / f0);
    }
    orig(c);
    ef(m, m0); ef(m + 20, m5); ef(m + 40, m10); ef(m + 56, m14);
    static float low = 1000.0f;
    if (n1 < low - 1.0f || (n1 <= 0.3f && low > 0.3f)) { low = n1; printf("cam: plano cercano %.2f -> %.2f (lejano %.0f, m10 %.4f, m14 %.3f)\n", n0, n1, f0, m10, m14); }
    static int logs = 0;
    if (tgt > 0.0f && logs < 4) { logs++; printf("cam: campo de vision BT3 %s(m5 %.3f -> %.3f)\n", fp ? "en primera persona " : ours ? "" : "en cman ", m5, m5 * k); }
}

static void bc_mats(ChrCamS& s, float f) {
    static const uint32_t OFF[4] = {0x80, 0x94, 0xC0, 0xD4};
    for (int i = 0; i < 4; i++) {
        uint32_t a = s.cam + OFF[i], u = psp_l32(a);
        if (u != s.pw[i]) { FReg r; r.u = u; s.po[i] = r.f; }
    }
    bool c0 = s.po[1] != 0.0f && s.po[3] != 0.0f && fabsf((s.po[2] / s.po[3]) / (s.po[0] / s.po[1]) - 1.0f) < 0.1f;
    for (int i = 0; i < 4; i++) {
        uint32_t a = s.cam + OFF[i];
        ef(a, s.po[i] * (i < 2 || c0 ? f : 1.0f));
        s.pw[i] = psp_l32(a);
    }
}

// Power Impact camera (SZ), timed from the start of power_in: 0..0.40 s medium shot behind fighter A (wind-up), 0.47..0.87 s tight
// tilted shot over A's shoulder (palms locked), then a high wide shot of both with their auras. Every view copy takes it
static bool pw_cam(const Ctx& c, uint32_t pe, uint32_t pa) {
    if (!pwc_on || !pw_shared()) { pwc_on = false; return false; }
    float A[3], B[3], LA[3], LB[3];
    bc_v(pwc_a + 0x40, A); bc_v(pwc_b + 0x40, B); bc_look(pwc_a, LA); bc_look(pwc_b, LB);
    float M[3] = {(A[0] + B[0]) * 0.5f, (LA[1] + LB[1]) * 0.5f, (A[2] + B[2]) * 0.5f};
    if (pw_midok) { M[0] = pw_mid[0]; M[2] = pw_mid[1]; }   // the palms, not the middle of two bodies of different size
    float h = std::max(bc_h(pwc_a), bc_h(pwc_b)), dx = B[0] - A[0], dz = B[2] - A[2], l = sqrtf(dx * dx + dz * dz);
    float ux = l > 0.01f ? dx / l : 0.0f, uz = l > 0.01f ? dz / l : 1.0f, nx = uz, nz = -ux;
    if (pwc_side == 0.0f) {
        pwc_side = 1.0f;   // fighter A on the left of the screen, as in SZ (measured: -1 mirrors it)
        printf("power: camara del evento, altura %.1f, separacion %.1f, lado %.0f, inicio %d de %d\n", h, l, pwc_side, pwc_t0, pwc_t);
    }
    float t = pwc_t0 < 0 ? 0.0f : (float)std::max(0, pwc_t - pwc_t0) / (battle60() ? 60.0f : 30.0f);
    auto sm = [](float x) { x = bc_cl(x, 0.0f, 1.0f); return x * x * (3.0f - 2.0f * x); };
    // per shot: along A->B, side, up, target along A->B, roll
    float k1 = 1.0f - 0.10f * bc_cl(t / 0.40f, 0.0f, 1.0f), k2 = 1.0f - 0.08f * bc_cl((t - 0.40f) / 0.47f, 0.0f, 1.0f);
    float x3 = bc_cl((t - 1.07f) / 3.0f, 0.0f, 1.0f), a3 = 0.855f - 0.995f * x3, e3 = 0.70f - 0.23f * x3, d3 = (4.4f - 0.9f * x3) * h;   // wide shot: orbits from behind A to the side, lower and closer (SZ)
    float S1[5] = {-(0.5f * l + 0.9f * h) * k1, 0.55f * h * k1, 0.15f * h, 0.15f * l, 0.0f};
    float S2[5] = {-0.75f * h * k2, 0.45f * h * k2, 0.2f * h, 0.0f, 0.35f};
    float S3[5] = {-d3 * cosf(e3) * sinf(a3), d3 * cosf(e3) * cosf(a3), d3 * sinf(e3), 0.0f, 0.0f};
    float w12 = sm((t - 0.40f) / 0.07f), w23 = sm((t - 0.87f) / 0.20f), P[5];
    for (int i = 0; i < 5; i++) { P[i] = S1[i] + (S2[i] - S1[i]) * w12; P[i] += (S3[i] - P[i]) * w23; }
    float eye[3] = {M[0] + ux * P[0] + nx * pwc_side * P[1], M[1] - P[2], M[2] + uz * P[0] + nz * pwc_side * P[1]};
    float lim = bc_gf(c, 0x089B7440u), le = bc_lxz(eye);
    if (lim > 1.0f && lim < le) { eye[0] *= lim / le; eye[2] *= lim / le; }
    float d[3] = {M[0] + ux * P[3] - eye[0], M[1] - eye[1], M[2] + uz * P[3] - eye[2]}, len = bc_len(d);
    if (len < 0.001f) return false;
    for (float& v : d) v = bc_cl(v / len, -1.0f, 1.0f);
    for (int i = 0; i < 3; i++) ef(pe + 4 * i, eye[i]);
    ef(pa, asinf(-d[1])); ef(pa + 4, atan2f(d[0], d[2])); ef(pa + 8, P[4] * pwc_side);
    return true;
}

// 0x0898F130(slot, eye*, angles*): view copy of the fighter camera; the BT3 shadow camera replaces it while it is live
static void bc_wrap(Ctx& c, void (*orig)(Ctx&)) {
    uint32_t slot = c.r[4], pe = c.r[5], pa = c.r[6];
    orig(c);
    if (slot >= 8 || !pe || !pa) return;
    ChrCamS& s = bc_st[slot];
    uint32_t cam = pe - 0x260u;
    bool use = bc_on && s.live && psp_l32(0x08A78E14u) - s.at <= 3u;
    if (!use && !bc_on) s.live = false;
    if (use) for (int i = 0; i < 3; i++) { ef(pe + 4 * i, s.pos[i]); ef(pa + 4 * i, s.rot[i]); }
    float z = cz_apply(c, slot, pe, pa);
    if (!use && z <= 1.0f) {
        if (s.cam) bc_mats(s, 1.0f);
        s.cam = 0;
        pw_cam(c, pe, pa);
        return;
    }
    if (s.cam != cam) { s.cam = cam; for (int i = 0; i < 4; i++) s.pw[i] = ~psp_l32(cam + (i < 2 ? 0x80 + 0x14 * i : 0xC0 + 0x14 * (i - 2))); }
    bc_mats(s, (use && bc_m5 > 0.5f ? s.m5 / bc_m5 : 1.0f) / z);
    pw_cam(c, pe, pa);
}
