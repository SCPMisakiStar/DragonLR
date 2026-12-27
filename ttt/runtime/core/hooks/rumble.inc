// fighter slot of the local player (0x0885862C), asked once per 8 ms
static int local_slot_cache = 0;
static int rumble_local_slot(const Ctx& c) {
    static uint64_t key = ~0ull;
    int& slot = local_slot_cache;
    uint64_t k = psp_time_us() >> 13;
    if (k == key) return slot;
    key = k;
    Ctx c2 = c;
    c2.r[31] = 0;
    psp_call(c2, 0x0885862Cu);
    slot = (int)c2.r[2];
    return slot;
}

int psp_input_local(int k, uint32_t* b, uint8_t* x, uint8_t* y);
static int rumble_humans() {
    uint32_t mode = psp_l32(0x08B48A28u), b; uint8_t x, y;
    return mode >= 11 && mode <= 13 ? 1 : psp_input_local(0, &b, &x, &y);
}
// local multiplayer: fighter slot of each player, set per battle by local_mp.inc (team sizes)
static int LMP_SLOT[4] = {0, 2, 1, 3};
// BT3 rumble: TTT keeps BT3's per-fighter block at +0x1A10 (+4 power, +8 frames, +0xC small motor frames) and every request
// (SetVibration 0x08942974, SetSmallVibration 0x089429EC, Vibrate 0x08942A1C, RumbleNear 0x0898EFBC); its update 0x08942A48
// has the switch at 0 and clears them each tick. The wrapper reads them first and runs BtlChar_UpdateVibration as BT3 does.
// TTT_RUMBLE=0 off; TTT_RUMBLE_SMALL small motor level (0.6); TTT_RUMBLE_LOG=1 requests
static int rumble_mode() { static int m = -1; if (m < 0) { const char* e = getenv("TTT_RUMBLE"); m = e ? atoi(e) : 1; } return m; }
void psp_window_rumble_set(int k, float strong, float weak, int ms);
struct VibShadow { uint32_t ent = 0; float power = 0, time = 0, small = 0, phase = 0; int dest = -2; bool sent = false; };
static VibShadow vib_sh[4];
static int vib_humans() {
    static uint32_t vb = ~0u; static int n = 1;
    uint32_t v = psp_l32(0x08A78E14u);
    if (v != vb) { vb = v; n = rumble_humans(); }
    return n;
}
static void vib_update(Ctx& c, void (*orig)(Ctx&), bool half) {
    uint32_t ent = c.r[4], v = ent + 0x1A10u, u = psp_l32(v + 4);
    float p; memcpy(&p, &u, 4);
    int t = (int)psp_l32(v + 8), s = (int)psp_l32(v + 0xC);
    orig(c);
    if (!rumble_mode()) return;
    uint32_t tb = psp_l32(0x08A7DBC8u), base = tb ? psp_l32(tb + 4) : 0;
    int nc = tb ? (int)psp_l32(tb) : 0, slot = -1;
    if (base && ent >= base && ent < base + 0x1A90u * (uint32_t)nc && (ent - base) % 0x1A90u == 0) slot = (int)psp_l32(ent + 0x2C);
    static int log = -1, logs = 0, first = 0;
    if (!first) { first = 1; printf("vibra: actualizacion BT3 activa, luchador 0x%08X, puesto %d de %d\n", ent, slot, nc); }
    if (slot < 0 || slot > 3) return;
    static float small_lv = -1;
    if (log < 0) { const char* e = getenv("TTT_RUMBLE_LOG"); log = e ? atoi(e) : 0; e = getenv("TTT_RUMBLE_SMALL"); small_lv = e ? (float)atof(e) : 0.6f; }
    VibShadow& h = vib_sh[slot];
    if (h.ent != ent) { if (h.sent) psp_window_rumble_set(h.dest, 0, 0, 0); h = VibShadow(); h.ent = ent; }
    if (p > 1.0f) p = 1.0f;
    if (t > 0 && (h.time <= 0 || h.power < p)) { h.power = p; h.time = (float)t; }
    if (s > h.small) h.small = (float)s;
    int dest = -2;   // CPU fighters (+0x1690) and remote players get none; -1 the single local pad, k local player k
    if (!psp_l8(ent + 0x1690)) {
        int nh = vib_humans();
        if (nh >= 2) { for (int k = 0; k < nh && k < 4; k++) if (LMP_SLOT[k] == slot) dest = k; }
        else if ((patch_rumble_local.val ? rumble_local_slot(c) : 0) == slot) dest = -1;
    }
    if (log && (t > 0 || s > 0) && logs < 300) { logs++; printf("vibra: luchador %d pide %.2f %d cuadros, motor pequeno %d, destino %d\n", slot, p, t, s, dest); }
    if (dest == -2) {
        if (h.sent) psp_window_rumble_set(h.dest, 0, 0, 0);
        h.time = h.small = h.phase = 0; h.sent = false;
        return;
    }
    float step = half ? 0.5f : 1.0f, big = 0;
    if (h.time > 0) { big = h.power * ((std::sin(h.phase * 37.6991118f / 30.0f) * 0.5f + 0.5f) * 0.5f + 0.5f); h.phase += step; }
    else h.phase = 0;
    big = std::floor(big * 64.0f + 0.5f) / 64.0f;
    float weak = h.small > 0 ? small_lv : 0;
    if (h.sent && h.dest != dest) psp_window_rumble_set(h.dest, 0, 0, 0);
    if (big > 0 || weak > 0 || h.sent) { psp_window_rumble_set(dest, big, weak, 150); h.sent = big > 0 || weak > 0; h.dest = dest; }
    h.time = std::max(0.0f, h.time - step);
    h.small = std::max(0.0f, h.small - step);
}

// screen effects from animation events (gpu_gl.h fx_frame): bit 12 VFX4 turns the rush blur on, bit 13 VFX5 turns it off
// (BT3 EftFollow_UpdateLight); bit 46 camera shake and bit 33 rush damage are heavy impacts
extern float psp_fx_ev[8];
// the rush ends with the attacker: blur off when the victim left its animations or nobody else is in that skill's attack animations
static void rush_end_check() {
    int c = (int)psp_fx_ev[0] - 1;
    if (c < 0 || c > 3) return;
    uint32_t t = psp_l32(0x08B61178u + c * 4);
    int e = t ? psp_l16(t + 0xB68) : -1, b = -1;
    for (int k = 0; k < 3; k++) if (e >= 289 + 34 * k && e <= 294 + 34 * k) b = k;
    bool atk = false;
    for (int k = 0; k < 4 && b >= 0; k++) {
        uint32_t o = psp_l32(0x08B61178u + k * 4);
        if (k == c || !o) continue;
        int a = psp_l16(o + 0xB68);
        if (a >= 261 + 34 * b && a < 289 + 34 * b) atk = true;
    }
    {   // diagnosis (item 2, session 66): every change of the animations while the blur is on
        static int prev[5] = {-2, -2, -2, -2, -2}, dlogs = 0;
        int cur[5] = {c, -1, -1, -1, -1};
        for (int k = 0; k < 4; k++) { uint32_t o = psp_l32(0x08B61178u + k * 4); cur[k + 1] = o ? psp_l16(o + 0xB68) : -1; }
        if (memcmp(cur, prev, sizeof(cur)) && dlogs < 120) {
            dlogs++; memcpy(prev, cur, sizeof(cur));
            printf("fx: blur de acometida activo, victima %d: animaciones %d %d %d %d%s\n", c, cur[1], cur[2], cur[3], cur[4], b >= 0 && atk ? "" : " (se apaga)");
        }
    }
    if (b >= 0 && atk) return;
    psp_fx_ev[0] = 0;
    static int logs = 0;
    if (logs < 40) { logs++; printf("fx: fin de la acometida contra el luchador %d (%s): fin del blur\n", c, b < 0 ? "salio de la animacion" : "el atacante termino"); }
}
// effects called from animation events: an event whose flags are only bit 63 (never read by TTT/BT3 code nor used by their data);
// bones = RGB (R byte 0) | effect << 24 (1 impact frame, 2 aura outline, 3 afterimage trail, 4 metallic body) | 0x80000000 off
uint32_t psp_afx[4][4], psp_afx_dbg[4]; uint64_t psp_afx_t[4]; float psp_afx_pos[4][3];   // positions: the trail moves its ghosts with the camera
static void afx_events(uint32_t target, uint32_t anim, int n, int slot, int id0, bool fresh, int s2, int s4) {
    static const char* NAME[4] = {"impact frame", "contorno", "estela", "metalico"};
    static uint32_t ent[4];
    static int logs = 0;
    psp_afx_t[slot] = psp_time_us();
    for (int j = 0; j < 3; j++) { uint32_t u = psp_l32(target + 0x950 + 4 * j); memcpy(&psp_afx_pos[slot][j], &u, 4); }
    if (ent[slot] != target) { ent[slot] = target; memset(psp_afx[slot], 0, sizeof(psp_afx[slot])); }
    uint32_t m = psp_l32(0x08A7D880u);
    int ph = (m >= 0x08800000u && m < 0x10000000u) ? (int)psp_l32(m) : -1;
    static int lph = -1;
    if (ph >= 0 && ph <= 3 && (lph == 4 || lph == 5)) {   // training restart / next round: combat phase back to <= 3
        memset(psp_afx, 0, sizeof(psp_afx));
        if (logs < 60) { logs++; printf("efectos: combate reiniciado (fase %d -> %d), todos apagados\n", lph, ph); }
    }
    if (ph != 99) lph = ph;
    bool dmg = (id0 >= 158 && id0 <= 211) || (id0 >= 215 && id0 <= 225) || (id0 >= 232 && id0 <= 239) || id0 == 151 || id0 == 154 ||
               (id0 >= 289 && id0 <= 294) || (id0 >= 323 && id0 <= 328) || (id0 >= 357 && id0 <= 362);
    if (fresh && dmg) for (int k = 0; k < 4; k++) if (psp_afx[slot][k]) {
        psp_afx[slot][k] = 0;
        if (logs < 60) { logs++; printf("efectos: luchador %d apaga %s al recibir dano (animacion %d)\n", slot, NAME[k], id0); }
    }
    for (int i = 0; i < n && i < 255; i++) {
        uint32_t ev = anim + 0x94 + i * 16;
        if (psp_l32(ev + 4) != 0x80000000u || psp_l32(ev)) continue;
        int fr = psp_l16(ev + 8);
        if (fr <= s2 || fr > s4) continue;
        uint32_t b = psp_l32(ev + 12), rgb = (b & 0xFF) << 16 | (b & 0xFF00) | ((b >> 16) & 0xFF);
        int k = (int)((b >> 24) & 0x7F) - 1;
        if (k < 0 || k > 3) continue;
        bool off = b >> 31;
        uint32_t v = off ? 0 : 0x01000000u | rgb;
        if (psp_afx[slot][k] == v) continue;
        psp_afx[slot][k] = v;
        if (logs < 60) { logs++; printf("efectos: luchador %d %s %s color %06X (animacion %d cuadro %d)\n", slot, off ? "apaga" : "enciende", NAME[k], rgb, id0, fr); }
    }
}
static void events_fx(const Ctx& c, uint32_t target) {
    rush_end_check();
    uint32_t st = target + 0xB60, anim = psp_l32(st);
    if (!anim || anim < 0x08800000u || anim >= 0x0A000000u) return;
    int slot = -1;
    for (int k = 0; k < 4; k++) if (psp_l32(0x08B61178u + k * 4) == target) slot = k;
    if (slot < 0) return;
    static uint32_t last_anim[4];
    bool fresh = anim != last_anim[slot];
    last_anim[slot] = anim;
    int n = psp_l8(anim + 1), id0 = psp_l16(target + 0xB68), id1 = psp_l16(target + 0xC00);
    static int logs = 0;
    {   // dashes (rumble ids): to the rival, up, down, and the rush flight of each blast; a flight id only counts while the
        // fighter really moves (another character can use that slot for a still pose): per tick at least TTT_FX_SPEEDMIN of the distance to the nearest rival
        static const int DASH[] = {25, 26, 47, 50}, FLIGHT[] = {264, 271, 278, 298, 305, 312, 332, 339, 346};
        static float pos[4][3], minr = -1;
        static bool have[4], was[4];
        if (minr < 0) { const char* ev = getenv("TTT_FX_SPEEDMIN"); minr = ev ? (float)atof(ev) : 0.02f; }
        auto rd = [](uint32_t a) { uint32_t u = psp_l32(a); float f; memcpy(&f, &u, 4); return f; };
        float p[3] = {rd(target + 0x950), rd(target + 0x954), rd(target + 0x958)}, step = 0, dist = 1e30f;
        if (have[slot]) step = std::sqrt((p[0] - pos[slot][0]) * (p[0] - pos[slot][0]) + (p[1] - pos[slot][1]) * (p[1] - pos[slot][1]) + (p[2] - pos[slot][2]) * (p[2] - pos[slot][2]));
        memcpy(pos[slot], p, sizeof(p)); have[slot] = true;
        for (int k = 0; k < 4; k++) {
            uint32_t o = psp_l32(0x08B61178u + k * 4);
            if (k == slot || !o) continue;
            float q[3] = {rd(o + 0x950), rd(o + 0x954), rd(o + 0x958)};
            dist = std::min(dist, std::sqrt((p[0] - q[0]) * (p[0] - q[0]) + (p[1] - q[1]) * (p[1] - q[1]) + (p[2] - q[2]) * (p[2] - q[2])));
        }
        bool d = false, fl = false;
        for (int a : DASH) if (id0 == a || id1 == a) d = true;
        for (int a : FLIGHT) if (id0 == a || id1 == a) fl = true;
        bool moving = dist < 1e29f && dist > 0 && step >= minr * dist;
        if (fl && moving) d = true;
        {   // only the local players' own dashes and flights blur the screen (TTT_FX_SPEEDALL=1: every fighter, old)
            static int all = -1;
            if (all < 0) { const char* ev = getenv("TTT_FX_SPEEDALL"); all = ev && *ev == '1'; }
            int nh = rumble_humans(); bool own = false;
            if (nh >= 2) { for (int k = 0; k < nh && k < 4; k++) if (LMP_SLOT[k] == slot) own = true; }
            else own = rumble_local_slot(c) == slot;
            static int ologs = 0;
            if (d && !own && !all && fresh && ologs < 20) { ologs++; printf("fx: dash o vuelo del luchador %d (no es del jugador local): sin blur\n", slot); }
            if (!own && !all) d = false;
        }
        static int slogs = 0;
        if (fl && (moving != was[slot] || fresh) && slogs < 40) { slogs++; printf("fx: luchador %d en animacion de vuelo %d, avance %.3f de %.3f (%.3f): %s\n", slot, id0, step, dist, dist > 0 ? step / dist : 0.0f, moving ? "blur" : "quieto, sin blur"); }
        was[slot] = fl && moving;
        int m = (int)psp_fx_ev[4];
        m = d ? m | 1 << slot : m & ~(1 << slot);
        psp_fx_ev[4] = (float)m;
    }
    // the rush victim's animations (skill_003/004/005_enemy_1..5 and _assault): the only ones whose VFX4/VFX5 drive the rush blur
    int e = id0;
    bool enemy = (e >= 289 && e <= 294) || (e >= 323 && e <= 328) || (e >= 357 && e <= 362);
    if (enemy && fresh && (int)psp_fx_ev[0] != slot + 1) {   // the rush starts with the victim's animation, VFX4 or not
        psp_fx_ev[0] = (float)(slot + 1); psp_fx_ev[1] += 1.0f;
        if (logs < 40) { logs++; printf("fx: acometida contra el luchador %d (animacion %d): blur de acometida\n", slot, id0); }
    }
    float cur, prev; uint32_t u;
    u = psp_l32(st + 0x138); memcpy(&cur, &u, 4);
    u = psp_l32(st + 0x13C); memcpy(&prev, &u, 4);
    int s4 = (int)(cur + 1.0f / 60.0f), s2 = (int)(prev + 1.0f / 60.0f);
    if (s4 == s2) s2--;
    if (fresh) s2 = -1;   // a new animation: its frame 0 counts
    afx_events(target, anim, n, slot, id0, fresh, s2, s4);
    float shake = 0, hit = 0;
    bool thr = (id0 >= 148 && id0 <= 157) || (id0 >= 390 && id0 <= 394);   // throws
    for (int i = 0; i < n && i < 255; i++) {
        uint32_t ev = anim + 0x94 + i * 16;
        int fr = psp_l16(ev + 8);
        if (fr <= s2 || fr > s4) continue;
        uint64_t f = (uint64_t)psp_l32(ev) | ((uint64_t)psp_l32(ev + 4) << 32);
        if ((f >> 12 & 1) && enemy) { psp_fx_ev[0] = (float)(slot + 1); psp_fx_ev[1] += 1.0f; if (logs < 40) { logs++; printf("fx: VFX4 en el luchador %d, animacion %d cuadro %d: blur de acometida\n", slot, id0, fr); } }
        if ((f >> 13 & 1) && enemy) { psp_fx_ev[0] = 0; if (logs < 40) { logs++; printf("fx: VFX5 en el luchador %d, animacion %d cuadro %d: fin del blur\n", slot, id0, fr); } }
        if (f >> 46 & 1) shake = 0.8f;
        if ((f >> 1 & 1) && !thr) hit = std::max(hit, 0.5f);   // combo hit
        if ((f >> 33 & 1) && !thr) hit = 1.0f;                  // rush hit
    }
    if (shake > 0) { psp_fx_ev[6] += 1.0f; psp_fx_ev[7] = shake; }
    // a hit counts when both happen within 0.4 s, in any order: a hit event in the animation of a human fighter and a life
    // loss of a fighter of the other team (ki blasts, throws and the CPU partner's hits do not count)
    struct Drop { uint64_t t = 0; int vs = -1, team = -1, dmg = 0, was = 0, life = 0; };
    static Drop drops[8];
    static uint64_t hit_t[4]; static float hit_k[4];
    static int last_life[8] = {-1, -1, -1, -1, -1, -1, -1, -1};
    static int cur_anim[4][2]; static uint64_t blast_t[8];
    cur_anim[slot][0] = id0; cur_anim[slot][1] = id1;
    uint32_t tb = psp_l32(0x08A7DBC8u);
    int nc = tb ? (int)psp_l32(tb) : 0;
    uint32_t base = tb ? psp_l32(tb + 4) : 0;
    if (nc < 1 || nc > 8 || !base) return;
    uint64_t now = psp_time_us();
    auto team_of = [&](int es, bool* human) { for (int j = 0; j < nc; j++) { uint32_t a = base + 0x1A90u * j; if ((int)psp_l32(a + 0x2C) == es) { if (human) *human = psp_l32(a + 0x1690) == 0; return (int)psp_l32(a + 4); } } return -1; };
    auto fire = [&](int att, const Drop& d, float k0) {
        float k = k0 >= 1.0f ? 1.0f : std::min(std::max(d.dmg / 900.0f, 0.5f), 1.0f);
        psp_fx_ev[2] += 1.0f; psp_fx_ev[3] = k; psp_fx_ev[5] = (float)(d.vs + 1);
        if (logs < 60) { logs++; printf("fx: golpe del luchador %d al %d (vida %d -> %d, dano %d), impacto %.2f\n", att, d.vs, d.was, d.life, d.dmg, k); }
    };
    if (hit > 0) {
        bool human = false; int t = team_of(slot, &human);
        if (human) {
            int best = -1;
            for (int i = 0; i < 8; i++) if (drops[i].t && now - drops[i].t < 400000ull && drops[i].team != t && (best < 0 || drops[i].t > drops[best].t)) best = i;
            if (best >= 0) { fire(slot, drops[best], hit); drops[best] = Drop(); }
            else { hit_t[slot] = now; hit_k[slot] = hit; }
        }
    }
    for (int i = 0; i < nc; i++) {
        uint32_t e = base + 0x1A90u * i;
        int life = (int)psp_l32(e + 0x1A34), was = last_life[i];
        last_life[i] = life;
        if (was < 0 || life >= was || life < 0 || was > 1000000) continue;
        Drop d; d.t = now; d.vs = (int)psp_l32(e + 0x2C); d.team = (int)psp_l32(e + 4); d.dmg = was - life; d.was = was; d.life = life;
        int att = -1;
        for (int k = 0; k < 4; k++) {
            bool human = false;
            if (hit_t[k] && now - hit_t[k] < 400000ull && team_of(k, &human) != d.team && human && (att < 0 || hit_t[k] > hit_t[att])) att = k;
        }
        if (att >= 0) { fire(att, d, hit_k[att]); hit_t[att] = 0; continue; }
        // blasts (kamehameha, genkidama...): a human attacker of the other team in one of the 3 blast blocks (261..362,
        // not the rush victim animations); ki volleys (412) are outside; beams hit in ticks: one impact each 250 ms
        for (int k = 0; k < 4 && att < 0; k++) {
            bool human = false;
            if (team_of(k, &human) == d.team || !human) continue;
            for (int l = 0; l < 2; l++) {
                int a = cur_anim[k][l], rel = a - 261;
                bool vict = (a >= 289 && a <= 294) || (a >= 323 && a <= 328) || (a >= 357 && a <= 362);
                if (rel >= 0 && rel < 102 && !vict) att = k;
            }
        }
        if (att >= 0) { if (now - blast_t[i] > 250000ull) { blast_t[i] = now; fire(att, d, 0.0f); } continue; }
        drops[i] = d;
    }
}
