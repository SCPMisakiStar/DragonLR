// CPU level "Maestro" (item 87): row +0x50 = 5. The mapper 0x089CE9D4 turns it into AI_MASTER_TAG, SetLevel 0x08871394 keeps 29 in
// the AI work (the level/6 tables stay in range) and marks the side; ScaleByLevel 0x08863850 extrapolates past level 29 for it
#include <cstring>
static const uint32_t AI_MASTER_TAG = 0x101Du;
static const float AI_MASTER_EXT = 9.0f;   // per decision; the rates built by SetLevel / SetType stay the game's level 29 (as measured in test 2)
static bool ai_master[4];
static int ai_side = -1, ai_logs = 0;
static bool ai_building = false;

static void ai_map(Ctx& c, void (*orig)(Ctx&)) {
    if ((int32_t)c.r[4] == 5) { c.r[2] = AI_MASTER_TAG; return; }
    orig(c);
}

static void ai_setlv(Ctx& c, void (*orig)(Ctx&)) {
    int s = (int)c.r[4];
    bool m = c.r[5] == AI_MASTER_TAG;
    if (m) c.r[5] = 29;
    if (s >= 0 && s < 4) {
        ai_master[s] = m;
        if (m && ai_logs < 8) { ai_logs++; printf("ia: lado %d en nivel Maestro\n", s); }
    }
    int prev = ai_side;
    ai_side = s; ai_building = true;
    orig(c);
    ai_side = prev; ai_building = false;
}

static void ai_settype(Ctx& c, void (*orig)(Ctx&)) {   // SetType 0x08871430 rebuilds the rates too
    bool was = ai_building;
    ai_building = true;
    orig(c);
    ai_building = was;
}

static void ai_side_tick(Ctx& c, void (*orig)(Ctx&)) {
    uint32_t base = psp_l32(0x08A7B878u);
    uint32_t off = c.r[4] - base - 0xD0u;
    ai_side = base && off % 0x5B0u == 0 && off / 0x5B0u < 4 ? (int)(off / 0x5B0u) : -1;
    orig(c);
}

static void ai_scale(Ctx& c, void (*orig)(Ctx&)) {
    if (ai_building || ai_side < 0 || !ai_master[ai_side] || (int32_t)c.r[4] < 29) { orig(c); return; }
    int lo = (int32_t)c.r[5], hi = (int32_t)c.r[6];
    int v = hi + (int)((float)(hi - lo) * AI_MASTER_EXT + (hi >= lo ? 0.5f : -0.5f));
    int top = (lo >= 0 && hi >= 0 && lo <= 100 && hi <= 100) ? 100 : 255;
    int bot = (lo >= 0 && hi >= 0) ? 0 : -128;
    c.r[2] = (uint32_t)(v < bot ? bot : v > top ? top : v);
}

// original menus: game room overview 0x08A09BF4 (rows [arg+0x68]+4+0x6C*r, +0x50 level, wrap min..4 -> min..5) and its label
// (text 0x1FA + level from 0x08A06248), training pause CPU submenu (GetLevel 0x08871C2C -> index 0x089CEA44, label from 0x08A26A80/B0)
int psp_window_language();
uint32_t psp_reserve(uint32_t n);
static uint32_t ai_label() {
    static uint32_t mem = 0;
    if (!mem) mem = psp_reserve(64);
    const char* s = psp_window_language() == 3 ? "Maestro" : "Master";
    int n = 0;
    for (; s[n]; n++) psp_s16(mem + 2u * (uint32_t)n, (uint16_t)(uint8_t)s[n]);
    psp_s16(mem + 2u * (uint32_t)n, 0);
    return mem;
}

static void ai_room(Ctx& c, void (*orig)(Ctx&)) {
    uint32_t d = psp_l32(c.r[4] + 0x68);
    int b[4];
    for (int r = 0; r < 4; r++) b[r] = d ? (int32_t)psp_l32(d + 4 + 0x6Cu * (uint32_t)r + 0x50) : 0;
    orig(c);
    if (!d) return;
    for (int r = 0; r < 4; r++) {
        uint32_t a = d + 4 + 0x6Cu * (uint32_t)r + 0x50;
        int v = (int32_t)psp_l32(a);
        if ((b[r] == 4 && v <= 0) || (b[r] <= 0 && v == 4)) psp_s32(a, 5u);
    }
}

// training pause CPU submenu (input 0x08A24EDC: +0x70 open, +0x74 cursor 0..5 = level -1..4, pad 0 repeat bits 8 up / 4 down,
// confirm key [0x08A793D4]); a 7th row (cursor 6) = Maestro, the list wraps (up from De pie, down from Maestro), drawn after row 5 of the list loop in 0x08A26400 (x [sp+0x10], y +0x14)
static void ai_pause_in(Ctx& c, void (*orig)(Ctx&)) {
    uint32_t o = c.r[4];
    bool open = psp_l32(o + 0x70) != 0;
    int cur = (int32_t)psp_l32(o + 0x74);
    uint32_t rep = psp_l32(0x08B4E9C4u), ok = psp_l32(0x08B4E9C0u) & psp_l32(0x08A793D4u);
    orig(c);
    if (!open) return;
    if (cur == 6) {
        if (rep & 8) return;
        if (ok) { psp_s32(o + 0x84 + 8u * psp_l32(o + 0x68), 5u); psp_s32(o + 0x74, 6u); }
        else psp_s32(o + 0x74, (rep & 4) ? 0u : 6u);
    } else if (!ok && psp_l32(o + 0x70) && ((cur == 5 && (rep & 4) && !(rep & 8)) || (cur == 0 && (rep & 8) && !(rep & 4)))) psp_s32(o + 0x74, 6u);
}

static const uint32_t AI_PANEL_DY = (uint32_t)-10;   // the rows are centred in the text slot, 20 px taller: back to the original start
static void ai_pause_row(Ctx& c, void (*orig)(Ctx&)) {
    c.r[6] += AI_PANEL_DY;
    orig(c);
    if (c.r[31] != 0x08A269F0u || c.r[16] != 5u) return;
    uint32_t sp = c.r[29], u = psp_l32(sp + 0x2C);
    float a; memcpy(&a, &u, 4);
    uint32_t al = (uint32_t)(int)(a * 255.0f);
    uint32_t col = (int32_t)c.r[22] == 6 ? (al << 24) | 0x32F0u : ((al & 0xFFu) << 24) | 0x00FFFFFFu;
    uint32_t g = psp_l32(sp + 0x88) & 0xFFu;
    psp_s32(sp + 0x88, (al << 24) | (g << 16) | (g << 8) | g);
    psp_s32(sp + 0x78, col);
    kai_guest(c, 0x088321ECu, psp_l32(0x08A78EECu), sp + 0x70);
    kai_guest(c, 0x08834518u, psp_l32(0x08A78EECu), psp_l32(sp + 0x10), psp_l32(sp + 0x14) + 0x14u + AI_PANEL_DY, ai_label());
}

static bool ai_text(Ctx& c) {
    uint32_t ra = c.r[31];
    bool hit = (ra == 0x08A06250u && c.r[4] == 0x1FFu && psp_l32(c.r[19] + 0x50) == 5u) ||
               ((ra == 0x08A26A88u || ra == 0x08A26BB8u) && psp_l32(c.r[17] + 0x84) == 5u);
    if (hit) c.r[2] = ai_label();
    return hit;
}

static void ai_getlv(Ctx& c, void (*orig)(Ctx&)) {
    int s = (int)c.r[4];
    orig(c);
    if (s >= 0 && s < 4 && ai_master[s]) c.r[2] = AI_MASTER_TAG;
}

static void ai_unmap(Ctx& c, void (*orig)(Ctx&)) {
    if (c.r[4] == AI_MASTER_TAG) { c.r[2] = 5; return; }
    orig(c);
}

// the cursor bar (holder obj +0xC0, drawn from 0x08A268E8) follows the level list rows; "Choose CPU" keeps the game's own place
static void ai_pause_panel(Ctx& c, void (*orig)(Ctx&)) {
    if (!psp_l32(c.r[17] + 0x70)) { orig(c); return; }
    uint32_t a = c.r[4] + 0xC, y = psp_l32(a);   // int offset added to the position
    psp_s32(a, y + AI_PANEL_DY);
    orig(c);
    psp_s32(a, y);
}
