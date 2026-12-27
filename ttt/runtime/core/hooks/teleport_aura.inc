// support teleport lines: event bit 42 asks 0x088D4CE0 with the support's object id; the request takes its view (+0xC) from the
// fighter owning that object, so a support gets 0 and its lines never match the drawn view: give it the summoner's view (+0x30)
static void sup_tp_view(uint32_t ent, uint32_t chr) {
    static int on = -1;
    if (on < 0) { const char* e = getenv("TTT_SUP_TP"); on = e ? atoi(e) : 1; }
    if (!on || !(psp_l32(ent + 0xCC0 + 0x8C) & 0x400) || chr < 0x08800000u || chr >= 0x10000000u) return;
    uint32_t wk = psp_l32(0x08B40854u), rq = wk ? psp_l32(wk) : 0, id = psp_l32(ent + 0xC), v = psp_l32(chr + 0x30);
    if (rq < 0x08800000u || rq >= 0x10000000u) return;
    for (int i = 0; i < 4; i++) {
        uint32_t r = rq + 0x14 * i;
        if (psp_l32(r + 0x10) && psp_l32(r) == id && psp_l32(r + 0xC) != v) psp_s32(r + 0xC, v);
    }
}
// bit 2 of +0xA60 (aura visible): 0x02000000 turns it off, 0x04000000 on
static void aura_bit(Ctx& c, void (*orig)(Ctx&)) {
    static int on = -1;
    if (on < 0) { const char* e = getenv("TTT_AURA"); on = e ? atoi(e) : 1; }
    static std::unordered_map<uint32_t, int> held;
    uint32_t ent = c.r[4], chr = c.r[5], d = ent + 0xA60u;
    if (!battle60()) { orig(c); sup_tp_view(ent, chr); }
    else {
        auto it = held.find(ent);
        bool pending = it != held.end();
        if (pending) psp_s32(d, psp_l32(d) & ~2u);
        bool before = psp_l32(d) & 2u;
        orig(c);
        sup_tp_view(ent, chr);
        bool ahora = psp_l32(d) & 2u;
        if (pending) {
            if (ahora || --it->second <= 0 || !on) held.erase(it);
            else psp_s32(d, psp_l32(d) | 2u);
        } else if (on && before && !ahora && battle_active()) { held[ent] = 2; psp_s32(d, psp_l32(d) | 2u); }
    }
}

