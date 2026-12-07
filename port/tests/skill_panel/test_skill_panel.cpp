// g++ -std=c++11 -I../../src/gs -I<dir of fight_panels.h> test_skill_panel.cpp && ./a.out
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <vector>
#include <string>
#include "skill_panel_layout.h"
using namespace skillpanel;

struct Rec {
    struct Poly { std::vector<float> p; unsigned c; };
    struct Txt { float x, y; std::string s; unsigned c; float size; int align; float fit; unsigned ol; float lean; };
    std::vector<Poly> polys; std::vector<Txt> texts; int discs = 0, circles = 0, paths = 0, pills = 0;
    void poly(const float *xy, int n, unsigned c) { polys.push_back({std::vector<float>(xy, xy + n * 2), c}); }
    void path(const float *, int, unsigned, float, bool) { paths++; }
    void circle(float, float, float, unsigned, float) { circles++; }
    void disc(float, float, float, unsigned) { discs++; }
    void pill(float, float, float, float, unsigned, unsigned, float) { pills++; }
    void text(float x, float y, const char *s, unsigned c, float size, int al, float fit, unsigned ol, float ln) { texts.push_back({x, y, s, c, size, al, fit, ol, ln}); }
};
static bool near(float a, float b) { return fabsf(a - b) < 1e-3f; }

static FpSide fighter() {
    FpSide f; memset(&f, 0, sizeof f); f.found = 1; f.ki = 50000; f.blast = 100000;
    const char *n[5] = {"Skill A", "Skill B", "Special A", "Special B", "Ultimate"}; int cost[5] = {100000, 200000, 20000, 60000, 100000};
    for (int i = 0; i < 5; i++) { strcpy(f.moves[i].name, n[i]); f.moves[i].cost = cost[i]; }
    return f;
}

int main() {
    FpSide f = fighter();
    Row rows[5]; assert(rows_of(f, rows) == 5);
    assert(rows[0].usable && !rows[1].usable && rows[2].usable && !rows[3].usable && !rows[4].usable); // ki 50000 < 100000
    assert(rows[4].kind == KIND_ULTIMATE && rows[4].button == BTN_R1 && rows[4].dir == DIR_NONE);
    f.moves[4].name[0] = 0; assert(rows_of(f, rows) == 4); f = fighter();

    // left, S = 1, fully in, W = 796 (16:9): first row. y0 = 448 - 16 - 5*31 = 277, x = 16 + 12 + 24 = 52
    Rec L; list(L, f, true, 1.0f, 1.0f, 796.0f, true);
    const Rec::Poly &edge = L.polys[0], &in = L.polys[1];
    float e[8] = {61, 275, 257, 275, 246, 300, 50, 300};
    for (int i = 0; i < 8; i++) assert(near(edge.p[i], e[i]));
    assert(edge.c == PLATE_EDGE && in.c == PLATE);
    float g[8] = {62, 277, 254, 277, 244, 298, 52, 298};
    for (int i = 0; i < 8; i++) assert(near(in.p[i], g[i]));
    assert(L.texts[0].s == "Skill A" && near(L.texts[0].x, 66) && near(L.texts[0].y, 280) && near(L.texts[0].size, 13) && near(L.texts[0].fit, 160) && L.texts[0].align == ALIGN_LEFT);
    assert(L.texts[1].s == "1" && near(L.texts[1].x, 235) && near(L.texts[1].y, 273) && near(L.texts[1].size, 24) && L.texts[1].ol == DIGIT_OUTLINE && near(L.texts[1].lean, 0.12f));
    // the right side is the mirror: X' = W - X, text right aligned
    Rec R; list(R, f, false, 1.0f, 1.0f, 796.0f, true);
    assert(near(R.polys[0].p[0], 796 - 61) && near(R.polys[1].p[6], 796 - 52) && R.texts[0].align == ALIGN_RIGHT && near(R.texts[0].x, 796 - 66));
    // slide: off = (1 - t) * -210 * S shifts every x
    Rec H; list(H, f, true, 0.5f, 1.0f, 796.0f, true);
    assert(near(H.polys[0].p[0], 61 - 105));
    // S scales rows and margin: step 31 S, bottom margin 16 (not scaled)
    Rec B; list(B, f, true, 1.0f, 1.5f, 796.0f, true);
    assert(near(B.polys[0].p[1], 448 - 16 - 5 * 46.5f - 3));
    // ki segments of the specials: a segment each bar, lit while ki >= k*20000 (ultimate: 5 segments, 3 lit? ki 50000 -> 2)
    int on = 0, off = 0; for (auto &p : L.polys) { if (p.c == KI_ON) on++; if (p.c == KI_OFF) off++; }
    assert(on == 5 && off == 4); // Special A 1 bar (1 lit), Special B 3 bars (2 lit), Ultimate 5 bars (2 lit)
    printf("ki segments on=%d off=%d\n", on, off);
    assert(L.pills == 1);        // R1
    int ult = 0; for (auto &p : L.polys) if (p.c == ULTIMATE_EDGE) ult++; assert(ult == 1);

    // animation: the Lua's per-blank recurrence at 60 Hz, our time step at 60, 144 and 30 Hz
    float lua = 0, a = 0, b = 0, c = 0;
    for (int i = 0; i < 12; i++) { lua += (1 - lua) * 0.35f; a = slide_step(a, 1, 1 / 60.f); }
    assert(near(lua, a));
    for (int i = 0; i < 12 * 144 / 60; i++) b = slide_step(b, 1, 1 / 144.f);
    for (int i = 0; i < 6; i++) c = slide_step(c, 1, 1 / 30.f);
    assert(fabsf(lua - b) < 2e-3f && near(lua, c));
    float o = 1; int n = 0; while (o > 0) { o = slide_step(o, 0, 1 / 60.f); n++; assert(n < 100); } printf("out in %d blanks\n", n);
    // independence: two sides are two numbers
    float s0 = 0, s1 = 0; for (int i = 0; i < 30; i++) s0 = slide_step(s0, 1, 1 / 60.f); s1 = slide_step(s1, 0, 1 / 60.f);
    assert(s0 > 0.99f && s1 == 0);
    // side_shown: not the computer's; online only this copy's player
    FpSide p = fighter(); assert(side_shown(p, 0, 0, 0) && side_shown(p, 1, 1, 0) && !side_shown(p, 1, 2, 0) && side_shown(p, 1, 2, 1)); p.cpu = 1; assert(!side_shown(p, 0, 0, 0));
    puts("all ok");
}