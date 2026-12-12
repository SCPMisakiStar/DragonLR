// g++ -std=c++11 -Wall -I../../src/gs -I<dir of fight_panels.h> test_skill_panel.cpp && ./a.out
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <chrono>
#include <vector>
#include <string>
#include "skill_panel_layout.h"
using namespace skillpanel;

struct Rec {
    struct Poly { std::vector<float> p; unsigned c; };
    struct Txt { float x, y; std::string s; unsigned c; float size; int align; float fit; unsigned ol; float lean; };
    struct Mesh { std::vector<float> xy; std::vector<unsigned> col; std::vector<unsigned short> idx; };
    std::vector<Poly> polys; std::vector<Txt> texts; std::vector<Mesh> meshes;
    int discs = 0, circles = 0, paths = 0, pills = 0, images = 0, clips = 0, unclips = 0, depth = 0, maxDepth = 0;
    void poly(const float *xy, int n, unsigned c) { polys.push_back({std::vector<float>(xy, xy + n * 2), c}); }
    void path(const float *, int, unsigned, float, bool) { paths++; }
    void circle(float, float, float, unsigned, float) { circles++; }
    void disc(float, float, float, unsigned) { discs++; }
    void pill(float, float, float, float, unsigned, unsigned, float) { pills++; }
    void image(int, float, float, float, float, bool) { images++; }
    void text(float x, float y, const char *s, unsigned c, float size, int al, float fit, unsigned ol, float ln) { texts.push_back({x, y, s, c, size, al, fit, ol, ln}); }
    void mesh(const float *xy, const unsigned *c, int nv, const unsigned short *idx, int ni) {
        meshes.push_back({std::vector<float>(xy, xy + nv * 2), std::vector<unsigned>(c, c + nv), std::vector<unsigned short>(idx, idx + ni)});
    }
    void clip(float, float, float, float) { clips++; if (++depth > maxDepth) maxDepth = depth; }
    void unclip() { unclips++; depth--; }
};
static bool near(float a, float b) { return fabsf(a - b) < 1e-3f; }

static FpSide fighter() {
    FpSide f; memset(&f, 0, sizeof f); f.found = 1; f.count = 2; f.ki = 50000; f.kiMax = 100000; f.blast = 100000;
    const char *n[5] = {"Skill A", "Skill B", "Special A", "Special B", "Ultimate"}; int cost[5] = {100000, 200000, 20000, 60000, 100000};
    for (int i = 0; i < 5; i++) { strcpy(f.moves[i].name, n[i]); f.moves[i].cost = cost[i]; }
    return f;
}
static int count(const Rec &r, unsigned c) { int n = 0; for (auto &p : r.polys) if (p.c == c) n++; return n; }

int main() {
    FpSide f = fighter();
    Row rows[5]; assert(rows_of(f, rows) == 5);
    assert(rows[0].usable && !rows[1].usable && rows[2].usable && !rows[3].usable && !rows[4].usable); // ki 50000 < 100000
    assert(rows[4].kind == KIND_ULTIMATE && rows[4].button == BTN_R1 && rows[4].dir == DIR_NONE);
    f.moves[4].name[0] = 0; assert(rows_of(f, rows) == 4); f = fighter();

    // ---- the layout: Changes header at y=277; first technique row one normal 31px step below it (y=308).
    Rec L; list(L, f, true, 1.0f, 1.0f, 796.0f, true);
    const Rec::Poly &edge = L.polys[0], &in = L.polys[1];
    float e[8] = {61, 306, 257, 306, 246, 331, 50, 331};
    for (int i = 0; i < 8; i++) assert(near(edge.p[i], e[i]));
    assert(edge.c == PLATE_EDGE && in.c == PLATE);
    float g[8] = {62, 308, 254, 308, 244, 329, 52, 329};
    for (int i = 0; i < 8; i++) assert(near(in.p[i], g[i]));
    assert(L.texts[0].s == "Skill A" && near(L.texts[0].x, 66) && near(L.texts[0].y, 311) && near(L.texts[0].size, 13) && near(L.texts[0].fit, 160) && L.texts[0].align == ALIGN_LEFT);
    assert(L.texts[1].s == "1" && near(L.texts[1].x, 235) && near(L.texts[1].y, 304) && near(L.texts[1].size, 24) && L.texts[1].ol == DIGIT_OUTLINE && near(L.texts[1].lean, 0.12f));
    Rec R; list(R, f, false, 1.0f, 1.0f, 796.0f, true);
    assert(near(R.polys[0].p[0], 796 - 61) && near(R.polys[1].p[6], 796 - 52) && R.texts[0].align == ALIGN_RIGHT && near(R.texts[0].x, 796 - 66));
    Rec H; list(H, f, true, 0.5f, 1.0f, 796.0f, true);
    assert(near(H.polys[0].p[0], 61 - 105));
    Rec B; list(B, f, true, 1.0f, 1.5f, 796.0f, true);
    assert(near(B.polys[0].p[1], 448 - 16 - 6 * 46.5f + 46.5f - 3));
    // ki 50000: Special A (usable) 1 bar, 1 lit; the rows that cannot be paid for use the muted colours (the segments' too)
    assert(count(L, KI_ON) == 1 && count(L, KI_OFF) == 0 && count(L, muted(KI_OFF)) == 3 + 5);
    assert(L.pills == 2 && count(L, muted(ULTIMATE_EDGE)) == 1 && count(L, ULTIMATE_EDGE) == 0); // Changes: L1 + R1
    assert(count(L, 0xFFFFFFFFu) == 3); // Classic profile: all three stick-direction arrows are white
    // ---- Modern profile: the two skills show R-stick directions; Blast 1/2 and Ultimate use the original PNGs.
    Rec M; list(M, f, true, 1.0f, 1.0f, 796.0f, true, 0.0f, 0.0f, 0, 0, true);
    assert(M.images == 3);              // Triangle, Square, Circle: original TBO button artwork
    assert(M.pills == 7);               // five L1 modifiers plus L1 + R1 in the Changes header
    FpSide solo = fighter(); solo.count = 1;
    Rec SoloClassic, SoloModern;
    list(SoloClassic, solo, true, 1.0f, 1.0f, 796.0f, true);
    list(SoloModern, solo, true, 1.0f, 1.0f, 796.0f, true, 0.0f, 0.0f, 0, 0, true);
    for (const auto &t : SoloClassic.texts) assert(t.s != "Cambios");
    for (const auto &t : SoloModern.texts) assert(t.s != "Cambios");
    assert(SoloClassic.pills == 0 && SoloModern.pills == 5); // no team emblem: no Changes header
    assert(M.discs >= 2);                // two right-stick discs, each with its own directional arrow polygon
    assert(count(M, 0xFFFFFFFFu) == 2); // Modern profile: both right-stick direction arrows are white
    int rightStickLabels = 0;
    for (const auto &t : M.texts) if (t.s == "R") rightStickLabels++;
    assert(rightStickLabels == 2);       // both commands identify the right stick, not the left
    assert(L.meshes.empty() && L.clips == 0); // no effect at fx = 0
    FpSide full = fighter(); full.ki = 100000; // Ki full: the Ultimate can be paid for, and every segment is lit
    Rec F0; list(F0, full, true, 1.0f, 1.0f, 796.0f, true);
    assert(count(F0, KI_ON) == 1 + 3 + 5 && count(F0, ULTIMATE_EDGE) == 1);

    // ---- the slide
    float lua = 0, a = 0, b = 0, c = 0;
    for (int i = 0; i < 12; i++) { lua += (1 - lua) * 0.35f; a = slide_step(a, 1, 1 / 60.f); }
    assert(near(lua, a));
    for (int i = 0; i < 12 * 144 / 60; i++) b = slide_step(b, 1, 1 / 144.f);
    for (int i = 0; i < 6; i++) c = slide_step(c, 1, 1 / 30.f);
    assert(fabsf(lua - b) < 2e-3f && near(lua, c));
    FpSide p = fighter(); assert(side_shown(p, 0, 0, 0) && side_shown(p, 1, 1, 0) && !side_shown(p, 1, 2, 0) && side_shown(p, 1, 2, 1)); p.cpu = 1; assert(!side_shown(p, 0, 0, 0));

    // ---- MAX mode: the explicit poweredUp flag, not five full Ki bars or a technique's affordability
    FpSide k = fighter();
    k.ki = 100000; k.poweredUp = 0; assert(!max_mode_active(k)); // full Ki gauge, but MAX mode not activated
    k.ki = 60000; k.poweredUp = 1; assert(max_mode_active(k));  // MAX mode remains the authoritative state
    k.ki = 100000; k.poweredUp = 1; assert(max_mode_active(k));
    k.ki = 60000; k.poweredUp = 0; k.moves[4].cost = 40000;
    rows_of(k, rows); assert(rows[4].usable && !max_mode_active(k)); // can pay, but not in MAX mode

    // ---- the effect's progress: linear in time, in order both ways, the same at any frame rate
    {
        FlameStyle st = flame_style(1);
        float x60 = 0, x144 = 0;
        for (int i = 0; i < 42; i++) x60 = fx_step(x60, true, 1 / 60.f, st.attack, st.release);                // 0.7 s
        for (int i = 0; i < 101; i++) x144 = fx_step(x144, true, 1 / 144.f, st.attack, st.release);           // 0.7 s
        assert(near(x60, 1.0f) && fabsf(x144 - 1.0f) < 0.02f);
        float h1 = fx_step(0, true, 0.08f, 0.7f, 0.6f);
        float h2 = fx_step(fx_step(0, true, 0.04f, 0.7f, 0.6f), true, 0.04f, 0.7f, 0.6f);
        assert(near(h1, h2));                                   // two half steps = one step
        float o = 1; for (int i = 0; i < 36; i++) o = fx_step(o, false, 1 / 60.f, st.attack, st.release); // 0.6 s
        assert(near(o, 0.0f));
        assert(near(fx_step(0.5f, true, 0.2f, 0.7f, 0.6f), 0.5f + 0.2f / 0.7f)); // low FPS: full elapsed frame time
        assert(fx_step(0.5f, true, 5.0f, 0.7f, 0.6f) == 1.0f); // long pause: finish instead of slow catch-up
        assert(fx_step(0.0f, false, 1.0f, 0.7f, 0.6f) == 0.0f && fx_step(1.0f, true, 1.0f, 0.7f, 0.6f) == 1.0f);
    }

    // ---- noise: periodic in 64 cells (the wrapped time does not jump), in 0..1
    for (float x = -70.0f; x < 70.0f; x += 0.37f) {
        for (unsigned sd = 0; sd < 4; sd++) {
            float n0 = noise1(x, sd), n1 = noise1(x + 64.0f, sd);
            assert(fabsf(n0 - n1) < 1e-5f && n0 >= 0.0f && n0 <= 1.0f);
        }
    }

    // ---- the flame's geometry
    {
        const float W = 796.0f, ox = 49.0f, oy = 287.5f, sc = 1.0f;
        FlameStyle st = flame_style(1);
        FlameGeom *gm = new FlameGeom, *gr = new FlameGeom, *g2 = new FlameGeom;
        build_flame(*gm, st, true, W, ox, oy, sc, 0.0f, 1.0f, 0);
        assert(gm->nv == 0 && gm->ni == 0 && gm->nl == 0 && gm->nd == 0);      // fx = 0: nothing
        build_flame(*gm, st, true, W, ox, oy, sc, 1.0f, 1.234f, 0);
        assert(gm->nv == 7 * FL_MAX_N && gm->ni > 0 && gm->ni % 3 == 0 && gm->nl > 0 && gm->nl <= FL_MAX_LINES && gm->nd <= FL_MAX_DISCS);
        for (int i = 0; i < gm->nv; i++) assert(isfinite(gm->xy[2 * i]) && isfinite(gm->xy[2 * i + 1]));
        for (int i = 0; i < gm->ni; i++) assert(gm->idx[i] < gm->nv);
        for (int l = 0; l < gm->nl; l++) for (int q = 0; q < 2 * gm->line[l].n; q++) assert(isfinite(gm->line[l].xy[q]));
        const int N = FL_MAX_N;
        auto width = [&](int i) { return gm->xy[2 * (3 * i + 2) + 1] - gm->xy[2 * (3 * i + 1) + 1]; };
        auto cy = [&](int i) { return 0.5f * (gm->xy[2 * (3 * i + 2) + 1] + gm->xy[2 * (3 * i + 1) + 1]); };
        assert(width(2) > width(N - 8) && width(N - 8) > width(N - 1) && width(N - 1) < 0.5f);   // wide at the origin, a point at the tip
        assert(cy(N - 1) < cy(0) - 30.0f && near(cy(N / 4), cy(0)) == false && fabsf(cy(8) - cy(0)) < 3.0f);                                                       // it rises toward the centre
        assert(near(gm->xy[0], ox) && near(gm->xy[2 * (3 * (N - 1))], ox + st.length));      // from the icon, its whole length out
        for (int i = 0; i < N; i++) assert(width(i) >= 0.0f);
        // growing: out from the icon (the origin stays), longer with fx; the way back is the same shape
        float lastTip = 0;
        for (float fx = 0.1f; fx <= 1.0f; fx += 0.15f) {
            build_flame(*g2, st, true, W, ox, oy, sc, fx, 1.234f, 0);
            float tip = g2->xy[2 * (3 * (N - 1))]; assert(near(g2->xy[0], ox) && tip >= lastTip); lastTip = tip;
        }
        // time: the same input, the same flame; another time, another one; no discharge before its stage
        build_flame(*g2, st, true, W, ox, oy, sc, 1.0f, 1.234f, 0);
        assert(g2->nv == gm->nv && memcmp(g2->xy, gm->xy, sizeof(float) * 2 * gm->nv) == 0 && memcmp(g2->col, gm->col, sizeof(unsigned) * gm->nv) == 0);
        build_flame(*g2, st, true, W, ox, oy, sc, 1.0f, 1.234f + 0.31f, 0);
        assert(memcmp(g2->xy, gm->xy, sizeof(float) * 2 * gm->nv) != 0);
        build_flame(*g2, st, true, W, ox, oy, sc, 0.5f, 1.234f, 0);
        for (int i = 0; i < g2->nl; i++) assert((g2->line[i].col & 0xFF) < 0x80 && g2->line[i].col != fade(st.boltCore, 1.0f)); // veins only at 0.5
        // the right side is the left's mirror
        build_flame(*gr, st, false, W, ox, oy, sc, 1.0f, 1.234f, 0);
        for (int i = 0; i < gm->nv; i++) assert(near(gr->xy[2 * i], W - gm->xy[2 * i]) && near(gr->xy[2 * i + 1], gm->xy[2 * i + 1]));
        // light quality: fewer vertices and lines
        FlameStyle lo = flame_style(0);
        build_flame(*g2, lo, true, W, ox, oy, sc, 1.0f, 1.234f, 0);
        assert(g2->nv < gm->nv && g2->nl <= gm->nl);
        printf("quality 1: %d vertices, %d indices (%d triangles), %d lines, %d discs\n", gm->nv, gm->ni, gm->ni / 3, gm->nl, gm->nd);
        printf("quality 0: %d vertices, %d indices (%d triangles), %d lines, %d discs\n", g2->nv, g2->ni, g2->ni / 3, g2->nl, g2->nd);
        auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < 2000; i++) build_flame(*g2, st, true, W, ox, oy, sc, 1.0f, 0.01f * (float)i, i & 1);
        double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() / 2000.0;
        printf("build_flame on this host: %.1f us (indicative only, not a phone)\n", us);
        delete gm; delete gr; delete g2;
    }

    // ---- the effect in the list: the Ultimate's row only
    {
        FpSide f5 = fighter(); f5.ki = 100000;
        Rec A, Bq; list(A, f5, true, 1.0f, 1.0f, 796.0f, true, 0.0f, 3.0f, 0); list(Bq, f5, true, 1.0f, 1.0f, 796.0f, true, 1.0f, 3.0f, 0);
        const float yu = 448 - 16 - 6 * 31 + 31 + 4 * 31; // header + four technique rows above the Ultimate
        auto above = [&](const Rec &r) { std::vector<Rec::Poly> v; for (auto &q : r.polys) { bool all = true; for (size_t i = 1; i < q.p.size(); i += 2) all = all && q.p[i] < yu - 3; if (all) v.push_back(q); } return v; };
        auto va = above(A), vb = above(Bq);
        assert(va.size() > 10 && va.size() == vb.size());
        for (size_t i = 0; i < va.size(); i++) assert(va[i].c == vb[i].c && va[i].p == vb[i].p);        // the four other rows' plates and segments: the same
        std::vector<Rec::Txt> ta, tb; for (auto &t : A.texts) if (t.y < yu) ta.push_back(t); for (auto &t : Bq.texts) if (t.y < yu) tb.push_back(t);
        assert(ta.size() == tb.size() && ta.size() >= 6);
        for (size_t i = 0; i < ta.size(); i++) assert(ta[i].s == tb[i].s && ta[i].x == tb[i].x && ta[i].y == tb[i].y && ta[i].c == tb[i].c && ta[i].ol == tb[i].ol);
        assert(Bq.meshes.size() == 2 && Bq.clips == 2 && Bq.unclips == 2 && Bq.maxDepth == 1);          // two clipped passes, balanced
        assert(A.meshes.empty() && A.clips == 0);
        // the Ultimate's plate: the gold frame is gone and the plate dims (it stays as a backing for the name)
        assert(count(Bq, fade(ULTIMATE_EDGE, 0.0f)) == 1 && count(Bq, ULTIMATE_EDGE) == 0);
        int dim = 0; for (auto &q : Bq.polys) if ((q.c & 0xFFFFFF00u) == (PLATE & 0xFFFFFF00u) && (q.c & 0xFF) > 0x20 && (q.c & 0xFF) < 0x40) dim++;
        assert(dim == 1);
        // half way: the frame is half faded, and the name is outlined from the first moment
        Rec Hh; list(Hh, f5, true, 1.0f, 1.0f, 796.0f, true, 0.3f, 3.0f, 0);
        assert(Hh.meshes.size() == 2);
        bool outlined = false; for (auto &t : Hh.texts) if (t.s == "Ultimate" && t.ol != 0) outlined = true; assert(outlined);
        bool plain = true; for (auto &t : A.texts) if (t.s == "Ultimate" && t.ol != 0) plain = false; assert(plain);
        // no ultimate in the fighter's list: fx changes nothing at all
        FpSide f4 = fighter(); f4.moves[4].name[0] = 0;
        Rec C0, C1; list(C0, f4, true, 1.0f, 1.0f, 796.0f, true, 0.0f, 3.0f, 0); list(C1, f4, true, 1.0f, 1.0f, 796.0f, true, 1.0f, 3.0f, 0);
        assert(C1.meshes.empty() && C1.clips == 0 && C0.polys.size() == C1.polys.size());
        for (size_t i = 0; i < C0.polys.size(); i++) assert(C0.polys[i].c == C1.polys[i].c && C0.polys[i].p == C1.polys[i].p);
        // the right side: the same, mirrored
        Rec Rr; list(Rr, f5, false, 1.0f, 1.0f, 796.0f, true, 1.0f, 3.0f, 0);
        assert(Rr.meshes.size() == 2 && Rr.clips == 2 && Rr.maxDepth == 1);
        for (size_t i = 0; i < Bq.meshes[0].xy.size(); i += 2) assert(near(Rr.meshes[0].xy[i], 796.0f - Bq.meshes[0].xy[i]));
    }
    puts("all ok");
}
