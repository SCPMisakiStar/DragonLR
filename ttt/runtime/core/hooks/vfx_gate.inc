extern bool psp_watch_nodes;
void psp_watch_node(uint32_t upd, uint32_t node);
static bool battle_class(uint32_t upd) { return upd >= 0x08800000u && upd < 0x089C0000u; }
// games/ttt/recomp.txt [conv60] and [free_classes], emitted into generated game_data.cpp
extern const uint32_t GAME_CONV60[]; extern const int GAME_CONV60_N;
extern const char* const GAME_FREE_CLASSES;
static bool class60(uint32_t upd) {
    if (!patch_vfx_conv60.val) return false;
    for (int i = 0; i < GAME_CONV60_N; i++) if (GAME_CONV60[i] == upd) return true;
    return false;
}
static bool slots_on() { return patch_vfx_slots.val; }
// TTT_VFX_FREE=0xA-0xB,...: classes whose update falls in those ranges leave the gate; 0 disables the default list
static bool free_class(uint32_t upd) {
    static std::vector<std::pair<uint32_t, uint32_t>> r; static bool parsed = false;
    if (!parsed) {
        parsed = true;
        const char* e = getenv("TTT_VFX_FREE");
        for (const char* q = e ? e : GAME_FREE_CLASSES; q && *q;) {
            unsigned a = 0, b = 0;
            if (sscanf(q, "%x-%x", &a, &b) == 2) r.push_back({a, b});
            q = strchr(q, ','); if (q) q++;
        }
    }
    for (auto& x : r) if (upd >= x.first && upd <= x.second) return true;
    return false;
}
static bool skip_class(uint32_t upd) { return vfx_mode() != 60 && battle_class(upd) && !class60(upd) && !free_class(upd) && tick_odd; }
static bool half_active = false;
// TTT_HALF_EXCLUDE=0xA-0xB,...: stores in those ranges go back to the full step (to isolate sites)
static bool half_excluded(uint32_t pc) {
    static std::vector<std::pair<uint32_t, uint32_t>> r; static bool parsed = false;
    if (!parsed) {
        parsed = true;
        for (const char* q = getenv("TTT_HALF_EXCLUDE"); q && *q;) {
            unsigned a = 0, b = 0;
            if (sscanf(q, "%x-%x", &a, &b) == 2) r.push_back({a, b});
            q = strchr(q, ','); if (q) q++;
        }
    }
    for (auto& x : r) if (pc >= x.first && pc <= x.second) return true;
    return false;
}
uint32_t psp_half(uint32_t pc, uint32_t dir, uint32_t v) {
    if (!half_active || half_excluded(pc)) return v;
    uint32_t u = psp_l32(dir); float o, n; memcpy(&o, &u, 4); memcpy(&n, &v, 4);
    if (!std::isfinite(o) || !std::isfinite(n)) return v;
    float r = o + (n - o) * 0.5f; memcpy(&u, &r, 4);
    return u;
}

uint32_t psp_battle_tick() { return battle_tick; }

// animation events of each entity (+0xCC0, recomputed by 0x089B1A58 every 60 Hz tick): the 30 Hz tree
// sees in its tick those of the skipped tick plus the current ones, and after the walk the block is restored
// TTT_EVENTS=0 turns it off
static const uint32_t EV_BLOQUE = 0xCC0u, EV_TAM = 0x98u;
struct EvHeld { uint32_t gen = 0, seen = 0, sgen = 0, tick = 0; bool snap_taken = false, merged = false; uint8_t s[EV_TAM], o[EV_TAM]; };
static std::unordered_map<uint32_t, EvHeld> ev_ent;
static bool in_tree = false;
static bool events_on() { return patch_anim_events.val && vfx_mode() != 60; }
static void events_note(uint32_t ent) {
    if (in_tree || ent < 0x08800000u || ent >= 0x10000000u) return;
    EvHeld& r = ev_ent[ent]; r.gen++; r.tick = battle_tick;
}
static bool ev_group(const uint8_t* b, int n, uint32_t mlo, uint32_t mhi) {
    for (int i = 0; i < n; i++) { uint32_t lo, hi; memcpy(&lo, b + 40 + 8 * i, 4); memcpy(&hi, b + 44 + 8 * i, 4); if ((lo & mlo) | (hi & mhi)) return true; }
    return false;
}
static int ev_merge(uint8_t* b, const uint8_t* s, uint64_t* marks) {
    int n = (int8_t)b[30], m = (int8_t)s[30], added_n = 0;
    n = n < 0 ? 0 : n > 8 ? 8 : n; m = m < 0 ? 0 : m > 8 ? 8 : m;
    uint32_t mlo = psp_l32(0x08A6FEA0u), mhi = psp_l32(0x08A6FEA4u);
    bool group_b = ev_group(b, n, mlo, mhi), group_s = ev_group(s, m, mlo, mhi);
    for (int j = 0; j < m; j++) {
        uint64_t f; uint32_t p; memcpy(&f, s + 40 + 8 * j, 8); memcpy(&p, s + 104 + 4 * j, 4);
        int i = 0;
        while (i < n && memcmp(b + 40 + 8 * i, &f, 8)) i++;
        if (i < n) continue;
        if (n >= 8) break;
        memcpy(b + 40 + 8 * n, &f, 8); memcpy(b + 104 + 4 * n, &p, 4); n++; added_n++; *marks |= f;
    }
    b[30] = (uint8_t)n;
    if (!group_b && group_s) memcpy(b + 32, s + 32, 4);
    uint32_t a_lo = psp_l32(0x08A6FE80u), a_hi = psp_l32(0x08A6FE84u);
    for (int i = 0; i < n; i++) { uint32_t lo, hi; memcpy(&lo, b + 40 + 8 * i, 4); memcpy(&hi, b + 44 + 8 * i, 4); a_lo |= lo; a_hi |= hi; }
    memcpy(b + 136, &a_lo, 4); memcpy(b + 140, &a_hi, 4);
    return added_n;
}
static void ev_take() {
    for (auto it = ev_ent.begin(); it != ev_ent.end();) {
        EvHeld& r = it->second;
        if (battle_tick - r.tick > 8u) { it = ev_ent.erase(it); continue; }
        if (r.gen != r.seen) { memcpy(r.s, psp_p(it->first + EV_BLOQUE), EV_TAM); r.sgen = r.gen; r.snap_taken = true; }
        ++it;
    }
}
static bool in_update = false;
static void ev_apply() {
    for (auto& kv : ev_ent) {
        EvHeld& r = kv.second;
        r.merged = false;
        if (!r.snap_taken || r.sgen == r.gen) continue;
        uint8_t* b = psp_p(kv.first + EV_BLOQUE);
        memcpy(r.o, b, EV_TAM);
        uint64_t marks = 0;
        int n = ev_merge(b, r.s, &marks);
        r.merged = true;
    }
}
static void ev_remove() { for (auto& kv : ev_ent) if (kv.second.merged) { memcpy(psp_p(kv.first + EV_BLOQUE), kv.second.o, EV_TAM); kv.second.merged = false; } }
// one-tick combatant flags (+0xDD8..+0x111C: two 0x1A2 tables, e.g. +0xE92/+0x1034 rush camera,
// power clash prompts): gated classes also see those of the skipped tick. TTT_FLAGS=0 keeps only the two old ones
static const uint32_t BAND_INI = 0xDD8u, BAND_TAM = 0x344u;
static uint8_t band_val[4][0x344], band_orig[4][0x344];
static bool band_applied = false;
static uint32_t combatant(int i) {
    uint32_t t = psp_l32(0x08A7DBC8u); if (!t) return 0;
    uint32_t n = psp_l32(t), b = psp_l32(t + 4);
    return (uint32_t)i < n && b ? b + i * 0x1A90u : 0;
}
static bool band_all() { return patch_tick_flags.val; }
static bool band_used(uint32_t k) { return band_all() || k == 0xE92u - BAND_INI || k == 0x1034u - BAND_INI; }
static void band_take() { for (int i = 0; i < 4; i++) { uint32_t cb = combatant(i); if (cb) memcpy(band_val[i], psp_p(cb + BAND_INI), BAND_TAM); else memset(band_val[i], 0, BAND_TAM); } }
static void band_apply() {
    if (band_applied) return;
    for (int i = 0; i < 4; i++) {
        uint32_t cb = combatant(i); if (!cb) continue;
        uint8_t* b = psp_p(cb + BAND_INI);
        memcpy(band_orig[i], b, BAND_TAM);
        for (uint32_t k = 0; k < BAND_TAM; k++) if (!b[k] && band_val[i][k] && band_used(k)) b[k] = band_val[i][k];
    }
    band_applied = true;
}
static void band_remove() {
    if (!band_applied) return;
    for (int i = 0; i < 4; i++) {
        uint32_t cb = combatant(i); if (!cb) continue;
        uint8_t* b = psp_p(cb + BAND_INI);
        for (uint32_t k = 0; k < BAND_TAM; k++) if (!band_orig[i][k] && band_val[i][k] && band_used(k) && b[k] == band_val[i][k]) b[k] = 0;
    }
    band_applied = false;
}
// retention applies only while a gated class runs on an even tick
static bool ev_modo = false, blended = false;
static void blend_events(bool want) {
    if (!ev_modo || tick_odd || want == blended) return;
    if (want) { ev_apply(); band_apply(); } else { ev_remove(); band_remove(); }
    blended = want;
}
static void ev_close() { for (auto& kv : ev_ent) { kv.second.snap_taken = false; kv.second.seen = kv.second.gen; } }

// TTT_C6_LOG=1: the class 6 node (update 0x088A065C) after its tick: state, model block D+0x5B0, anchor 0, head and the model object
extern uint32_t psp_c6_ent; extern int psp_c6_calls;
static uint32_t c6_obj = 0, c6_obj_tick = 0;
static int c6_log_on() { static int on = -1; if (on < 0) { const char* e = getenv("TTT_C6_LOG"); on = e && *e == '1'; } return on; }
// class 6 node kept alive by flags1 0x20 while its owner plays the hit cinematic (0x13C..0x14A): the model hides, the head stays where
// it hit and it cannot hit again, so the VFX events of the cinematic keep spawning its records; it ends when the owner leaves the
// cinematic, as the slot's kill bit does. TTT_C6_CINE=0 leaves the game's behaviour (the model flies on and the node dies off the map)
static uint32_t tk_fighter(uint32_t slot);
static void c6_cine(uint32_t o) {
    static int on = -1;
    if (on < 0) { const char* e = getenv("TTT_C6_CINE"); on = !(e && *e == '0'); }
    if (!on) return;
    struct Hold { uint32_t o = 0, n4 = 0, hit = 0, held = 0, tick = 0, pos[4] = {}; };
    static Hold tab[4];
    static uint32_t act0[8];
    auto ok = [](uint32_t p) { return p >= 0x08800000u && p < 0x10000000u; };
    uint32_t D = psp_l32(o + 0x38), ty = psp_l32(o + 0x28);
    if (!ok(D) || !ok(ty)) return;
    uint32_t fl = psp_l32(D), atk = psp_l32(D + 0x80), own = ok(atk) ? psp_l32(atk) : 99u;
    uint32_t cb = own < 64 ? tk_fighter(own) : 0, act = ok(cb) ? psp_l32(cb + 0x984) : 0;
    if (own < 8 && act0[own] != act) {
        if (c6_log_on()) { printf("c6: tick %u luchador %u accion 0x%X -> 0x%X, nodo fl 0x%X\n", battle_tick, own, act0[own], act, fl); fflush(stdout); }
        act0[own] = act;
    }
    Hold* h = nullptr;
    for (auto& x : tab) if (x.o && battle_tick - x.tick > 90u) x = Hold();   // its node died out of here (END, battle over): a new one may take its address
    for (auto& x : tab) if (x.o == o) h = &x;
    if (h) h->tick = battle_tick;
    if (fl & 1u) { if (h) *h = Hold(); return; }
    if (!(fl & 0x40u) || !(psp_l32(ty + 0x3C) & 0x20u)) return;
    if (!h) {
        for (auto& x : tab) if (!x.o && !h) h = &x;
        if (!h) return;
        *h = Hold(); h->o = o; h->n4 = psp_l32(o + 4); h->tick = battle_tick;
    }
    uint32_t n4 = psp_l32(o + 4);
    if (!h->hit && !h->held && (n4 & ~h->n4 & 0x200u)) { h->hit = 1; for (int i = 0; i < 4; i++) h->pos[i] = psp_l32(D + 0x50 + 4 * i); }
    h->n4 = n4;
    bool cine = act >= 0x13Cu && act <= 0x14Au;
    if (cine) {
        if (!h->held) {
            h->held = 1;
            if (!h->hit) for (int i = 0; i < 4; i++) h->pos[i] = psp_l32(D + 0x50 + 4 * i);
            if (c6_log_on()) { printf("c6: tick %u nodo 0x%08X retenido en la cinematica (accion 0x%X, punto del golpe %s)\n", battle_tick, o, act, h->hit ? "si" : "no"); fflush(stdout); }
        }
        for (int i = 0; i < 4; i++) psp_s32(D + 0x50 + 4 * i, h->pos[i]);
        psp_s32(D, fl & ~0x10u);
        psp_s32(D + 0x5F8, psp_l32(D + 0x5F8) & ~0x40u);
    } else if (h->held) {
        psp_s32(D, fl | 5u);
        if (c6_log_on()) { printf("c6: tick %u nodo 0x%08X termina al salir de la cinematica (accion 0x%X)\n", battle_tick, o, act); fflush(stdout); }
        *h = Hold();
    }
}
// TTT_C6_LOG=1: the support (extra character) of a cinematic per drawn frame: view verdict, body submissions, its animation, its
// matrix and bones against the right hand of its owner
extern uint32_t psp_sup_ent; extern int psp_sup_calls;
static uint32_t sup_last_obj = 0;
static uint32_t sup_owner(uint32_t ent) {
    uint32_t ft = psp_l32(0x08A7DBC8u);
    if (ft < 0x08800000u || ft >= 0x10000000u) return 0;
    uint32_t fn = psp_l32(ft), fb = psp_l32(ft + 4), cine = 0;
    if (fb < 0x08800000u || fb >= 0x10000000u) return 0;
    for (uint32_t i = 0; i < fn && i < 8; i++) {
        uint32_t f = fb + 0x1A90u * i, id = psp_l32(f + 0x1778), act = psp_l32(f + 0x984);
        if (act >= 0x13Cu && act <= 0x147u && !cine) cine = f;
        if (psp_l8(f + 0x1770) && id < 64 && psp_l32(0x08B61178u + 4u * id) == ent) return f;
    }
    return ent == sup_last_obj ? cine : 0;
}
static void sup_log(uint32_t ent, uint32_t cb) {
    static int ln = 0;
    psp_sup_ent = ent;
    if (ln >= 500) return;
    ln++;
    auto ok = [](uint32_t p) { return p >= 0x08800000u && p < 0x10000000u; };
    auto fv = [](uint32_t p) { uint32_t u = psp_l32(p); float x; memcpy(&x, &u, 4); return (double)x; };
    auto node = [&](uint32_t e, uint32_t b) { uint32_t n = ok(e) ? psp_l32(e + 0xDAC + 4u * b) : 0; return ok(n) ? n + 0x40u : 0u; };
    auto p3 = [&](uint32_t a, double* v) { for (int i = 0; i < 3; i++) v[i] = a ? fv(a + 4 * i) : 0.0; };
    uint32_t vp = psp_l32(ent + 0xB10), vf = ok(vp) ? psp_l32(vp) : 0, oid = psp_l32(cb + 0x2C), oe = oid < 64 ? psp_l32(0x08B61178u + 4u * oid) : 0;
    uint32_t tb = psp_l32(ent + 0x16B0), ix = psp_l32(ent + 0x16B4), cp = psp_l32(0x08A7E25Cu);
    tb = ok(tb) && ix < 8 ? psp_l32(tb + 4u * ix + 0xC) : 0;
    double n0[3], n3[3], n40[3], s40[3], hd[3], rt[3], cm[3];
    p3(node(ent, 0), n0); p3(node(ent, 3), n3); p3(node(ent, 0x40), n40); p3(ok(tb) ? tb + 0x40u * 0x80u + 0x30u : 0u, s40);
    p3(node(oe, 0x15), hd); p3(ok(oe) ? oe + 0x9F0 : 0u, rt); p3(ok(cp) ? cp + 544 : 0u, cm);
    double sx = fv(ent + 0x9C0), sy = fv(ent + 0x9C4), sz = fv(ent + 0x9C8);
    printf("sup: tick %u A60 0x%X vista 0x%X (%s) cuerpos %d | anim %d cuadro %.1f de %.0f | matriz (%.1f %.1f %.1f) escala %.2f | nodo0 (%.1f %.1f %.1f) nodo3 (%.1f %.1f %.1f) nodo40 (%.1f %.1f %.1f) piel40 (%.1f %.1f %.1f) | caja (%.1f %.1f %.1f) (%.1f %.1f %.1f)\n",
           battle_tick, psp_l32(ent + 0xA60), vf, vf & 2u ? "se dibuja" : "recortado", psp_sup_calls, (int)(int16_t)psp_l16(ent + 0xB68), fv(ent + 0xC98), fv(ent + 0xB64),
           fv(ent + 0x9F0), fv(ent + 0x9F4), fv(ent + 0x9F8), std::sqrt(sx * sx + sy * sy + sz * sz), n0[0], n0[1], n0[2], n3[0], n3[1], n3[2], n40[0], n40[1], n40[2], s40[0], s40[1], s40[2],
           fv(ent + 0xB14), fv(ent + 0xB18), fv(ent + 0xB1C), fv(ent + 0xB20), fv(ent + 0xB24), fv(ent + 0xB28));
    printf("sup:   Panzy accion 0x%X anim %d cuadro %.1f de %.0f raiz (%.1f %.1f %.1f) mano der (%.1f %.1f %.1f) | camara (%.1f %.1f %.1f)\n",
           psp_l32(cb + 0x984), ok(oe) ? (int)(int16_t)psp_l16(oe + 0xB68) : -1, ok(oe) ? fv(oe + 0xC98) : 0.0, ok(oe) ? fv(oe + 0xB64) : 0.0, rt[0], rt[1], rt[2], hd[0], hd[1], hd[2], cm[0], cm[1], cm[2]);
    fflush(stdout);
}
static void c6_probe(uint32_t o) {
    static int n = 0, vis = 0;
    static uint32_t last[4];
    if (!c6_log_on()) return;
    auto ok = [](uint32_t p) { return p >= 0x08800000u && p < 0x10000000u; };
    auto f = [](uint32_t a) { uint32_t u = psp_l32(a); float v; memcpy(&v, &u, 4); return (double)v; };
    uint32_t D = psp_l32(o + 0x38);
    if (!ok(D)) return;
    uint32_t m = D + 0x5B0, fl = psp_l32(D), mf = psp_l32(m + 0x48), st = psp_l8(o + 1), h = psp_l32(m + 0x44);
    uint32_t obj = h < 64 ? psp_l32(0x08B61178u + 4u * h) : 0;
    if (ok(obj)) { c6_obj = obj; c6_obj_tick = battle_tick; psp_c6_ent = obj; }
    if (n >= 240) return;
    bool chg = fl != last[0] || mf != last[1] || st != last[2] || o != last[3];
    last[0] = fl; last[1] = mf; last[2] = st; last[3] = o;
    if (!chg && !((mf & 0x40) && vis < 120)) return;
    if (mf & 0x40) vis++;
    n++;
    uint32_t atk = psp_l32(D + 0x80), own = ok(atk) ? psp_l32(atk) : 99u;
    uint32_t fe = own < 64 ? psp_l32(0x08B61178u + 4u * own) : 0;
    printf("c6: tick %u nodo 0x%08X st %u fl 0x%X n4 0x%X n8 0x%X | modelo f 0x%X id %d escala %.2f / %.2f pos (%.1f %.1f %.1f %.2f) | ancla0 mascara 0x%X hueso %d (%.1f %.1f %.1f) cabeza (%.1f %.1f %.1f) dir (%.2f %.2f %.2f)\n",
           battle_tick, o, st, fl, psp_l32(o + 4), psp_l32(o + 8) & 0xFFFFu, mf, (int)h, f(m + 0x30), f(m + 0x34), f(m + 0x10), f(m + 0x14), f(m + 0x18), f(m + 0x1C),
           psp_l32(D + 0x350), (int)psp_l32(D + 0x360), f(D + 0x370), f(D + 0x374), f(D + 0x378), f(D + 0x50), f(D + 0x54), f(D + 0x58), f(D + 0x30), f(D + 0x34), f(D + 0x38));
    if (ok(obj)) {
        uint32_t tb = psp_l32(obj + 0x16B0);
        tb = ok(tb) && psp_l32(obj + 0x16B4) < 8 ? psp_l32(tb + 4u * psp_l32(obj + 0x16B4) + 0xC) : 0;
        uint32_t b8 = ok(tb) ? tb + 8u * 0x80u : 0;
        printf("c6:   objeto 0x%08X A60 0x%X matriz fila0 (%.2f %.2f %.2f) fila3 (%.1f %.1f %.1f %.2f) hueso 8 fila0 (%.2f %.2f %.2f) fila3 (%.1f %.1f %.1f)\n",
               obj, psp_l32(obj + 0xA60), f(obj + 0x9C0), f(obj + 0x9C4), f(obj + 0x9C8), f(obj + 0x9F0), f(obj + 0x9F4), f(obj + 0x9F8), f(obj + 0x9FC),
               b8 ? f(b8) : 0.0, b8 ? f(b8 + 4) : 0.0, b8 ? f(b8 + 8) : 0.0, b8 ? f(b8 + 0x30) : 0.0, b8 ? f(b8 + 0x34) : 0.0, b8 ? f(b8 + 0x38) : 0.0);
    }
    if (ok(fe)) printf("c6:   luchador %u A60 0x%X raiz (%.1f %.1f %.1f)\n", own, psp_l32(fe + 0xA60), f(fe + 0x9F0), f(fe + 0x9F4), f(fe + 0x9F8));
    uint32_t ft = psp_l32(0x08A7DBC8u), fn = ok(ft) ? psp_l32(ft) : 0, fb = ok(ft) ? psp_l32(ft + 4) : 0;
    for (uint32_t i = 0; ok(fb) && i < fn && i < 8; i++) {
        uint32_t rid = psp_l32(fb + 0x1A90u * i + 0x2C), re = rid < 64 && rid != own ? psp_l32(0x08B61178u + 4u * rid) : 0;
        if (!ok(re)) continue;
        double dx = f(re + 0x9F0) - f(D + 0x50), dy = f(re + 0x9F4) - f(D + 0x54), dz = f(re + 0x9F8) - f(D + 0x58);
        printf("c6:   rival %u raiz (%.1f %.1f %.1f) distancia a la cabeza del nodo %.1f (horizontal %.1f, altura %.1f)\n", rid, f(re + 0x9F0), f(re + 0x9F4), f(re + 0x9F8), std::sqrt(dx * dx + dy * dy + dz * dz), std::sqrt(dx * dx + dz * dz), dy);
    }
    fflush(stdout);
}

static void walk_update(Ctx& c, uint32_t root) {
    uint32_t o = psp_l32(root + 4);
    while (o) {
        uint32_t cls = psp_l32(o + 0x28), upd = psp_l32(cls);
        if (psp_watch_nodes) psp_watch_node(upd, o);
        if (upd && !skip_class(upd)) {
            bool c60 = class60(upd);
            blend_events(!c60);
            psp_s32(0x08A7D7D4u, o);
            c.r[4] = o;
            half_active = c60;
            psp_call(c, upd);
            half_active = false;
            if (upd == 0x088A065Cu) { c6_cine(o); c6_probe(o); }
            if (psp_l32(psp_l32(o + 0x28) + 0x14)) psp_s8(o, psp_l8(o) | 2);
        }
        uint32_t sig = psp_l32(o + 0x30);
        if (psp_l8(o) & 1) { c.r[4] = o; psp_call(c, 0x08901D5Cu); o = sig; continue; }
        uint32_t h = psp_l32(o + 0x24);
        if (h) walk_update(c, h);
        o = sig;
    }
}

static void walk_post(Ctx& c, uint32_t root) {
    uint32_t o = psp_l32(root + 4);
    while (o) {
        uint32_t cls = psp_l32(o + 0x28), fn = psp_l32(cls + 0xC);
        uint32_t upd = psp_l32(cls);
        if (fn && !skip_class(upd)) {
            bool c60 = class60(upd);
            blend_events(!c60);
            c.r[4] = o;
            half_active = c60;
            psp_call(c, fn);
            half_active = false;
        }
        uint32_t sig = psp_l32(o + 0x30);
        if (!(psp_l8(o) & 1)) { uint32_t h = psp_l32(o + 0x24); if (h) walk_post(c, h); }
        o = sig;
    }
}

// item 100: an event camera (0x089ACCC4: the one fighter with the highest +0x9A8) draws view 0, but the effects of its sequence are born in
// that fighter's view (+0x30, 1 or 2) and the draw walk 0x08902134 skipped them all; BT3 has no views. s2 = the walk's mask
static bool ev_view_after(uint32_t pc, Ctx& c) {
    if (pc == 0x08971454u || pc == 0x08971464u) {   // compared with the action's tick (+0x9A0): at 60 the cut to the attacker came at half its time
        uint32_t& t = c.r[pc == 0x08971454u ? 16 : 17];
        if (battle60() && (int32_t)t > 0) t *= 2;
        return true;
    }
    if (pc != 0x0890215Cu) return false;
    if (psp_l32(0x08B4E5F4u)) return true;
    uint32_t cams = psp_l32(0x08A7E260u);
    if (!guest_ptr(cams)) return true;
    int best = -9999, who = -1, same = 0;
    for (int i = 0; i < 4; i++) {
        int p = (int)psp_l32(cams + 0x290u * i + 0x9A8);
        if (p > best) { best = p; who = i; same = 1; } else if (p == best) same++;
    }
    if (who < 0 || (same > 1 && best <= 0)) return true;
    uint32_t cb = tk_fighter((uint32_t)who), v = guest_ptr(cb) ? psp_l32(cb + 0x30) : 0;
    if (v == 1 || v == 2) {
        c.r[18] |= 0x200000u << v;
        static uint32_t last = 0; static int lg = 0;
        uint32_t now = psp_l32(0x08A78E14u);
        if (now - last > 30u && lg < 20) { lg++; printf("vfx: camara de evento del luchador %d, sus efectos en la vista %u\n", who, v); }
        last = now;
    }
    return true;
}
// item 100: the model of a technique (object type, no bones) has an empty view box: it was cut as soon as its centre left the screen
struct ObjBox {
    uint32_t a = 0, k[6];
    explicit ObjBox(uint32_t ent) {
        if (!guest_ptr(ent) || !psp_l32(ent)) return;
        float b[6], s[3];
        for (int i = 0; i < 6; i++) { k[i] = psp_l32(ent + 0xB14 + 4 * i); memcpy(&b[i], &k[i], 4); }
        for (int i = 0; i < 3; i++) if (!(std::fabs(b[i + 3] - b[i]) < 0.01f)) return;
        for (int i = 0; i < 3; i++) { uint32_t u = psp_l32(ent + 0x9C0 + 4 * i); memcpy(&s[i], &u, 4); }
        float r = 150.0f * std::max(1.0f, std::sqrt(s[0] * s[0] + s[1] * s[1] + s[2] * s[2]));
        a = ent + 0xB14;
        for (int i = 0; i < 6; i++) { float v = b[i] + (i < 3 ? -r : r); uint32_t u; memcpy(&u, &v, 4); psp_s32(a + 4 * i, u); }
    }
    ~ObjBox() { if (a) for (int i = 0; i < 6; i++) psp_s32(a + 4 * i, k[i]); }
};

static void dc_battle_frame(const Ctx& c);
static void tasks(Ctx& c, uint32_t dir) {
    uint32_t sp = c.r[29], ra = c.r[31], root = c.r[4];
    c.r[29] = sp - 0x10;
    bool ev = events_on();
    ev_modo = ev;
    if (dir == 0x08901E10u) {
        nt_sample(root);
        if (psp_l32(0x08A78E14u) - battle_frame > 90u) { rand_n = 0; rand_pos = 0; tick_local = 0; }
        else rand_close();
        tick_local++;
        tick_odd = !tick_odd;
        {   // in the WLAN session (phases 13/14) parity comes from the session frame, identical in every instance
            static uint32_t last_v = 0xFFFFFFFFu;
            uint32_t o = psp_l32(0x08A78A28u), f = o ? psp_l32(o + 0x2950) : 0;
            if (o && (f == 13 || f == 14)) { uint32_t q = psp_l32(o + 0x10); if (q != last_v) tick_odd = q & 1; last_v = q; }
        }
        battle_tick++;
        battle_frame = psp_l32(0x08A78E14u);
        st_tick();
        dc_battle_frame(c);
        if (ev && tick_odd) { ev_take(); band_take(); }
        in_update = true;
        in_tree = true;
        walk_update(c, root);
        in_tree = false;
        in_update = false;
        blend_events(false);
    } else {
        in_tree = true;
        walk_post(c, root);
        in_tree = false;
        blend_events(false);
        if (ev && !tick_odd) ev_close();
    }
    c.r[29] = sp; c.r[31] = ra;
}

