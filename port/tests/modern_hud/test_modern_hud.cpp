// g++ -std=c++11 -Wall -I../../src/gs test_modern_hud.cpp && ./a.out
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>
#include "modern_hud_layout.h"
using namespace modernhud;

struct Rec {
    struct Band { std::vector<float> top, bot; std::vector<Rgba> ct, cb; };
    struct Txt { float x, y, size; std::string s; Rgba c; int align; TextOpts o; };
    struct Por { int side; float x, y, w, heightScale; Rgba tint; bool flip; float win[4], fade[4]; };
    std::vector<Band> bands; std::vector<Txt> texts; std::vector<Por> por; std::vector<std::vector<float>> pathPoints;
    int paths = 0, polys = 0, glows = 0, discs = 0;
    std::vector<Rgba> polyColors;
    void band(const float *t, const float *b, const Rgba *ct, const Rgba *cb, int n) {
        bands.push_back({std::vector<float>(t, t + 2 * n), std::vector<float>(b, b + 2 * n), std::vector<Rgba>(ct, ct + n), std::vector<Rgba>(cb, cb + n)});
    }
    void path(const float *xy, int n, Rgba, float, bool) { paths++; pathPoints.push_back(std::vector<float>(xy, xy + 2 * n)); }
    void poly(const float *, int, Rgba color) { polys++; polyColors.push_back(color); }
    void glow(float, float, float, Rgba, Rgba) { glows++; }
    void disc(float, float, float, Rgba) { discs++; }
    void portrait(int side, float x, float y, float w, bool flip, const float *win, const float *fade, Rgba tint, float heightScale = 1.0f) {
        Por p; p.side = side; p.x = x; p.y = y; p.w = w; p.heightScale = heightScale; p.tint = tint; p.flip = flip; memcpy(p.win, win, 16); memcpy(p.fade, fade, 16); por.push_back(p);
    }
    void text(float x, float y, const char *s, float size, Rgba c, int al, const TextOpts &o) { texts.push_back({x, y, size, s, c, al, o}); }
};
static bool near(float a, float b, float e = 1e-3f) { return fabsf(a - b) < e; }
static int alpha(Rgba c) { return (int)(c & 255u); }

static FpSide fighter(int hp, int hpMax, int ki) {
    FpSide f; memset(&f, 0, sizeof f); f.found = 1; f.active = 0; f.count = 1; f.kiMax = 100000; f.blastMax = 700000; f.ki = ki; f.blast = 250000; f.next = -1;
    f.m[0].present = 1; f.m[0].chara = 3; f.m[0].hp = hp; f.m[0].hpMax = hpMax; f.hudDamage = -1;
    return f;
}
static FpState state(FpSide a, FpSide b) { FpState st; memset(&st, 0, sizeof st); st.battle = 1; st.gauges = 1; st.side[0] = a; st.side[1] = b; st.timerSet = 1; st.timer = 99; st.timerClock = 1; return st; }
static Labels labels() { Labels l; l.hits = "HITS"; l.damage = "DAMAGE"; l.dot = false; const char *m[5] = {"Counter!", "MAX POWER!", "Lock on", "First Attack!", "BOOST!"}; for (int i = 0; i < 5; i++) l.msg[i] = m[i]; return l; }
static Options opts() { Options o; o.opacity = 1.0f; o.gauges = true; o.timer = true; o.combo = true; o.portraits = true; o.health = true; o.ki = true; o.stocks = true; o.stats = true; return o; }
static const float U = 1.0f, W = 640.0f;
static int count_text(const Rec &r, const char *s) { int n = 0; for (auto &t : r.texts) if (t.s == s) n++; return n; }
static int reserve_pips(const Rec &r, bool right, bool lit) {
    int count = 0;
    for (const auto &b : r.bands) {
        if (b.top.size() < 4 || b.cb.empty()) continue;
        const float x = b.top[0];
        const float y = b.top[1];
        if (!near(y, curve(right ? W - x : x) + kPipY, 0.1f)) continue;
        if (right ? x < W / 2.0f : x > W / 2.0f) continue;
        const Rgba c = b.cb[0];
        const bool dark = ((c >> 24) & 255u) == 8u && ((c >> 16) & 255u) == 18u && ((c >> 8) & 255u) == 40u;
        if (lit ? !dark : dark) count++;
    }
    return count;
}


int main() {
    // ---- data: what each element reads (FpSide -> SideIn)
    {
        FpSide f = fighter(35000, 70000, 68000); f.poweredUp = 1; f.maxPower = 12000; f.hudHits = 7; f.hudDamage = 12345; f.hitSeq = 5; f.msg = 3; f.msgSeq = 2;
        f.statMask = 0x5; f.statUp = 0x1; f.m[0].chara = 17;
        SideIn in = side_in(f);
        assert(in.hp == 35000 && in.hpMax == 70000 && in.ki == 68000 && in.kiMax == 100000 && in.blast == 250000 && in.blastMax == 700000);
        assert(in.maxPower == 12000 && in.poweredUp && in.chara == 17 && in.hudHits == 7 && in.hudDamage == 12345 && in.hitSeq == 5 && in.msg == 3 && in.msgSeq == 2);
        assert(in.status[0] == 1 && in.status[1] == 0 && in.status[2] == -1 && in.status[3] == 0); // bit set + up = raised, bit set only = lowered
        f.poweredUp = 0; assert(!side_in(f).poweredUp);                                            // MAX is poweredUp, never "ki is full"
        f.ki = 100000; assert(!side_in(f).poweredUp);
    }
    // ---- numbers
    { char t[24]; damage_text(t, 24, 999, false); assert(!strcmp(t, "999")); damage_text(t, 24, 12345, false); assert(!strcmp(t, "12,345"));
      damage_text(t, 24, 12345, true); assert(!strcmp(t, "12.345")); damage_text(t, 24, 1005, false); assert(!strcmp(t, "1,005")); }
    // ---- per-component switches and independent offsets
    {
        FpState s = state(fighter(50000, 70000, 60000), fighter(50000, 70000, 60000));
        Hud baseHud; Rec base; Options baseOptions = opts();
        draw_hud(base, baseHud, s, 10.0, U, 0, 0, W, baseOptions, labels(), false);
        assert(!base.bands.empty());

        Options noHealth = opts(); noHealth.health = false;
        Hud h1; Rec r1; draw_hud(r1, h1, s, 10.0, U, 0, 0, W, noHealth, labels(), false);
        Options noKi = opts(); noKi.ki = false;
        Hud h2; Rec r2; draw_hud(r2, h2, s, 10.0, U, 0, 0, W, noKi, labels(), false);
        Options noStocks = opts(); noStocks.stocks = false;
        Hud h3; Rec r3; draw_hud(r3, h3, s, 10.0, U, 0, 0, W, noStocks, labels(), false);
        assert(r1.bands.size() < base.bands.size());
        assert(r2.bands.size() < base.bands.size());
        assert(r3.bands.size() < base.bands.size());

        Options moved = opts(); moved.stocks = false; moved.ki = false; moved.stats = false; moved.combo = false;
        moved.offsets.healthX = 35.0f; moved.offsets.healthY = 12.0f;
        Hud hm; Rec rm; draw_hud(rm, hm, s, 10.0, U, 0, 0, W, moved, labels(), false);
        Options fixed = moved; fixed.offsets.healthX = 0.0f; fixed.offsets.healthY = 0.0f;
        Hud hf; Rec rf; draw_hud(rf, hf, s, 10.0, U, 0, 0, W, fixed, labels(), false);
        assert(!rm.bands.empty() && !rf.bands.empty());
        assert(near(rm.bands[0].top[0] - rf.bands[0].top[0], 35.0f));
        assert(near(rm.bands[0].top[1] - rf.bands[0].top[1], 12.0f));
    }
    // ---- the strip's geometry, left and right
    {
        Rec r; Painter<Rec> p(r, U, 0, 0, W, 1.0f, 0.0);
        Strip st; View L = p.view(false), R = p.view(true);
        p.strip(st, L, kBarX0, kBarX1, 18, 16, 10, 8, 12, 0x11223344u, 0x55667788u);
        assert(st.n == 41 && r.bands.size() == 1);
        assert(near(st.bot[0], kBarX0) && near(st.top[0], kBarX0 + 8) && near(st.top[1], curve(kBarX0 + 8) + 18) && near(st.bot[1], curve(kBarX0) + 18 + 16));
        Strip sr; p.strip(sr, R, kBarX0, kBarX1, 18, 16, 10, 8, 12, 0x11223344u, 0x55667788u);
        for (int i = 0; i < st.n; i++) assert(near(sr.top[2 * i], W - st.top[2 * i]) && near(sr.bot[2 * i], W - st.bot[2 * i]) && near(sr.top[2 * i + 1], st.top[2 * i + 1]));
        // gradient across: left end the first colour, right end the second
        Strip sg; p.strip(sg, L, 206, 606, 18, 16, 10, 8, 12, 0xFF000000u, 0x00FF0000u, true, 206, 606);
        assert(sg.ct[0] == 0xFF000000u && sg.ct[sg.n - 1] == 0x00FF0000u);
        // a short strip has at least two points
        p.strip(st, L, 100, 103, 4, 8, 8, 4, 4, 1, 1); assert(st.n == 2);
    }
    // ---- health: the bar's pieces by what is left
    {
        Hud h; Rec r; FpState s = state(fighter(70000, 70000, 100000), fighter(70000, 70000, 100000));
        draw_hud(r, h, s, 10.0, U, 0, 0, W, opts(), labels(), false);
        size_t full = r.bands.size();
        Hud h2; Rec r2; FpState s2 = state(fighter(25000, 70000, 100000), fighter(70000, 70000, 100000));
        draw_hud(r2, h2, s2, 10.0, U, 0, 0, W, opts(), labels(), false);
        assert(full > 0 && r2.bands.size() > 0);
        // Always draw six reserve slots per side: seven-bar fighter = six lit; 25000 HP = two lit and four dark.
        assert(reserve_pips(r, false, true) == 6 && reserve_pips(r, false, false) == 0);
        assert(reserve_pips(r, true, true) == 6 && reserve_pips(r, true, false) == 0);
        assert(reserve_pips(r2, false, true) == 2 && reserve_pips(r2, false, false) == 4);
        assert(reserve_pips(r2, true, true) == 6 && reserve_pips(r2, true, false) == 0);
        // Five-bar maximum: four reserve pips lit, two permanently visible but inactive.
        Hud h4; Rec r4; FpState s4 = state(fighter(50000, 50000, 100000), fighter(50000, 50000, 100000));
        draw_hud(r4, h4, s4, 10.0, U, 0, 0, W, opts(), labels(), false);
        assert(reserve_pips(r4, false, true) == 4 && reserve_pips(r4, false, false) == 2);
        assert(reserve_pips(r4, true, true) == 4 && reserve_pips(r4, true, false) == 2);
        // Dead fighter: all six reserve slots remain visible and inactive.
        Hud h3; Rec r3; FpState s3 = state(fighter(0, 70000, 0), fighter(0, 70000, 0));
        draw_hud(r3, h3, s3, 10.0, U, 0, 0, W, opts(), labels(), false);
        assert(reserve_pips(r3, false, true) == 0 && reserve_pips(r3, false, false) == 6);
        assert(reserve_pips(r3, true, true) == 0 && reserve_pips(r3, true, false) == 6);
        // The inverted bow keeps the health line's outer endpoints fixed and puts its midpoint
        // below the straight chord (screen Y grows downward).
        const float curveMid = (kPipX + kBarX1) * 0.5f;
        const float curveChordMid = (curve(kPipX) + curve(kBarX1)) * 0.5f;
        assert(near(curve(kPipX), 20.430720f, 0.001f));
        assert(near(curve(kBarX1), 56.674505f, 0.001f));
        assert(curve(curveMid) > curveChordMid + 7.29f && curve(curveMid) < curveChordMid + 7.31f);
        // Six reserve segments are 14.5x17 with 5 units between them,
        // leaving a 15-unit gap before the main health bar.
        const float lastReserveEnd = kPipX + 5.0f * kPipStep + kPipW;
        assert(near(kPipW, 14.5f));
        assert(near(kPipH, 17.0f));
        assert(near(kPipStep - kPipW, 5.0f));
        assert(near(kBarX0 - lastReserveEnd, 15.0f));
        bool foundReserve = false;
        for (const auto &band : r.bands) {
            if (band.top.size() < 4 || band.cb.empty()) continue;
            const float x = band.top[0];
            if (near(x, kPipX + 4.0f) && near(band.top[1], curve(x) + kPipY)) {
                assert(near(band.bot[2 * (band.bot.size() / 2 - 1)] - band.bot[0], kPipW));
                assert(near(band.bot[1], curve(kPipX) + kPipY + 17.0f));
                foundReserve = true;
                break;
            }
        }
        assert(foundReserve);
    }
    // ---- health trail: the damage stands, then runs down; a hit keeps it standing
    {
        Hud h; Rec r; FpState s = state(fighter(50000, 70000, 100000), fighter(70000, 70000, 100000));
        double t = 10.0; draw_hud(r, h, s, t, U, 0, 0, W, opts(), labels(), false);
        assert(near(h.an[0].trail, 50000));
        s.side[0].m[0].hp = 40000; t += 1.0 / 60; draw_hud(r, h, s, t, U, 0, 0, W, opts(), labels(), false);
        assert(near(h.an[0].trail, 50000) && h.an[0].hitAt == t);       // the red part: 50000 behind the real 40000
        for (int i = 0; i < 20; i++) { t += 1.0 / 60; draw_hud(r, h, s, t, U, 0, 0, W, opts(), labels(), false); }
        assert(near(h.an[0].trail, 50000));                              // still standing (0.33 s < 0.45 s)
        for (int i = 0; i < 20; i++) { t += 1.0 / 60; draw_hud(r, h, s, t, U, 0, 0, W, opts(), labels(), false); }
        assert(h.an[0].trail < 50000 && h.an[0].trail > 40000);          // running down
        for (int i = 0; i < 180; i++) { t += 1.0 / 60; draw_hud(r, h, s, t, U, 0, 0, W, opts(), labels(), false); }
        assert(near(h.an[0].trail, 40000));                              // arrived
        s.side[0].m[0].hp = 60000; t += 1.0 / 60; draw_hud(r, h, s, t, U, 0, 0, W, opts(), labels(), false);
        assert(near(h.an[0].trail, 60000));                              // healed: no red
    }
    // ---- a change of fighter (transformation, switch) starts the side's animation again
    {
        Hud h; Rec r; FpState s = state(fighter(50000, 70000, 100000), fighter(70000, 70000, 100000));
        double t = 10.0; draw_hud(r, h, s, t, U, 0, 0, W, opts(), labels(), false);
        s.side[0].m[0].hp = 20000; t += 1.0 / 60; draw_hud(r, h, s, t, U, 0, 0, W, opts(), labels(), false); assert(h.an[0].trail > 20000);
        s.side[0].m[0].chara = 4; s.side[0].m[0].hp = 30000; t += 1.0 / 60; draw_hud(r, h, s, t, U, 0, 0, W, opts(), labels(), false);
        assert(near(h.an[0].trail, 30000));                              // no trail from the other fighter's health
    }
    // ---- ki: dark-gold styling applies only to normal ki; Max Power remains original
    {
        Hud h; Rec r; FpState s = state(fighter(70000, 70000, 100000), fighter(70000, 70000, 100000));
        double t = 10.0; draw_hud(r, h, s, t, U, 0, 0, W, opts(), labels(), false);
        s.side[0].ki = 40000; for (int i = 0; i < 30; i++) { t += 1.0 / 60; draw_hud(r, h, s, t, U, 0, 0, W, opts(), labels(), false); }
        assert(near(h.an[0].kiTrail, 100000));
        for (int i = 0; i < 90; i++) { t += 1.0 / 60; draw_hud(r, h, s, t, U, 0, 0, W, opts(), labels(), false); }
        assert(h.an[0].kiTrail < 100000 && h.an[0].kiTrail > 40000 && near(h.an[0].ki, 40000, 1.0f));
        for (int i = 0; i < 300; i++) { t += 1.0 / 60; draw_hud(r, h, s, t, U, 0, 0, W, opts(), labels(), false); }
        assert(near(h.an[0].kiTrail, 40000, 1.0f));
        struct Cnt { int gold, yellow, blue, red; };
        auto kiFills = [](const Rec &rr) {
            Cnt c = {0, 0, 0, 0};
            for (auto &b : rr.bands) {
                if (!near(b.top[1], curve(b.top[0]) + 46.5f, 0.05f)) continue;
                const Rgba k = b.cb[0]; const int R = (int)(k >> 24 & 255u), G = (int)(k >> 16 & 255u), B = (int)(k >> 8 & 255u);
                if (R > 90 && G > 45 && G < 150 && B < 45) c.gold++;
                else if (R > 200 && G > 140 && B < 120) c.yellow++;
                else if (B > 120 && R < 100) c.blue++;
                else if (R > 200 && G < 60) c.red++;
            }
            return c;
        };
        // Powered Up retains its original blue appearance.
        Hud hp; Rec rp; FpState sp = state(fighter(70000, 70000, 100000), fighter(70000, 70000, 100000)); sp.side[0].poweredUp = 1; sp.side[0].maxPower = 30000;
        { Rec warm; draw_hud(warm, hp, sp, 10.0, U, 0, 0, W, opts(), labels(), false); } draw_hud(rp, hp, sp, 10.5, U, 0, 0, W, opts(), labels(), false);
        Cnt cp = kiFills(rp); assert(cp.blue == 5 && cp.gold == 0);
        // Full ki uses the dark-gold fill.
        Hud hn; Rec rn; FpState sn = state(fighter(70000, 70000, 100000), fighter(70000, 70000, 100000));
        { Rec warm; draw_hud(warm, hn, sn, 10.0, U, 0, 0, W, opts(), labels(), false); } draw_hud(rn, hn, sn, 10.5, U, 0, 0, W, opts(), labels(), false);
        Cnt cn = kiFills(rn); assert(cn.gold == 5 && cn.blue == 0);
        // Max Power charging retains the original yellow ki and blue progress overlay.
        Hud hm; Rec rm; FpState sm = state(fighter(70000, 70000, 100000), fighter(70000, 70000, 100000)); sm.side[0].maxPower = 15000;
        { Rec warm; draw_hud(warm, hm, sm, 10.0, U, 0, 0, W, opts(), labels(), false); } draw_hud(rm, hm, sm, 10.5, U, 0, 0, W, opts(), labels(), false);
        Cnt cm = kiFills(rm); assert(cm.blue >= 1 && cm.yellow >= 1 && cm.gold == 0);
        // Ki spent still shows its red trail.
        Hud hr; Rec rr; FpState sr = state(fighter(70000, 70000, 100000), fighter(70000, 70000, 100000));
        { Rec warm; draw_hud(warm, hr, sr, 10.0, U, 0, 0, W, opts(), labels(), false); }
        sr.side[0].ki = 30000; { Rec w2; draw_hud(w2, hr, sr, 10.5, U, 0, 0, W, opts(), labels(), false); } draw_hud(rr, hr, sr, 10.52, U, 0, 0, W, opts(), labels(), false);
        assert(kiFills(rr).red >= 1);
    }
    // ---- the character-switch gold edge glow is exclusive to actively charging normal ki
    {
        Options go = opts(); go.stats = go.stocks = go.combo = go.timer = false;
        Hud h; Rec idle, charging, settled;
        FpState s = state(fighter(70000, 70000, 0), fighter(70000, 70000, 0));
        draw_hud(idle, h, s, 30.0, U, 0, 0, W, go, labels(), false);
        s.side[0].ki = 20000;
        draw_hud(charging, h, s, 30.02, U, 0, 0, W, go, labels(), false);
        assert(charging.polys - idle.polys == 12); // only the first cell, which is filling, receives the 12-layer halo
        Hud hSteady; Rec steady;
        draw_hud(steady, hSteady, s, 30.03, U, 0, 0, W, go, labels(), false);
        assert(steady.polys - idle.polys == 12); // one cell glows at constant intensity while its fill advances
        draw_hud(settled, h, s, 30.8, U, 0, 0, W, go, labels(), false);
        assert(settled.polys - idle.polys == 12); // a partially filled cell keeps glowing after charging stops

        // A completed cell keeps its halo while the next cell is the one charging.
        Hud hn; Rec nWarm, nCharging, nSettled;
        FpState sn = state(fighter(70000, 70000, 0), fighter(70000, 70000, 0));
        draw_hud(nWarm, hn, sn, 32.0, U, 0, 0, W, go, labels(), false);
        sn.side[0].ki = 20000;
        Rec nFirst; draw_hud(nFirst, hn, sn, 32.8, U, 0, 0, W, go, labels(), false); // settle the first cell
        sn.side[0].ki = 40000;
        draw_hud(nCharging, hn, sn, 32.82, U, 0, 0, W, go, labels(), false);
        assert(nCharging.polys - nWarm.polys == 24); // first cell full + second cell charging
        sn.side[0].ki = 25600; // stop charging at the second cell's current partial fill
        draw_hud(nSettled, hn, sn, 33.8, U, 0, 0, W, go, labels(), false);
        assert(nSettled.polys - nWarm.polys == 24); // the interrupted second cell keeps its halo beside the completed first

        // Fully charged ordinary ki keeps its halo after the charging interval ends.
        Hud hf; Rec fullWarm, fullCharging, fullSettled;
        FpState sf = state(fighter(70000, 70000, 0), fighter(70000, 70000, 0));
        draw_hud(fullWarm, hf, sf, 35.0, U, 0, 0, W, go, labels(), false);
        sf.side[0].ki = 100000;
        draw_hud(fullCharging, hf, sf, 35.02, U, 0, 0, W, go, labels(), false);
        draw_hud(fullSettled, hf, sf, 35.8, U, 0, 0, W, go, labels(), false);
        assert(fullCharging.polys - fullWarm.polys == 24); // first cell full, second cell charging
        assert(fullSettled.polys - fullWarm.polys == 60); // all five completed cells retain their halos

        Hud hm; Rec mpWarm, mpCharge;
        FpState sm = state(fighter(70000, 70000, 0), fighter(70000, 70000, 0));
        draw_hud(mpWarm, hm, sm, 40.0, U, 0, 0, W, go, labels(), false);
        sm.side[0].maxPower = 15000;
        draw_hud(mpCharge, hm, sm, 40.2, U, 0, 0, W, go, labels(), false);
        assert(mpCharge.polys == mpWarm.polys); // Max Power never receives the gold halo

        Hud hp; Rec upWarm, up;
        FpState sp = state(fighter(70000, 70000, 0), fighter(70000, 70000, 0));
        sp.side[0].poweredUp = 1;
        draw_hud(upWarm, hp, sp, 50.0, U, 0, 0, W, go, labels(), false);
        draw_hud(up, hp, sp, 50.2, U, 0, 0, W, go, labels(), false);
        assert(up.polys == upWarm.polys); // Powered Up remains visually unchanged
    }
    // ---- Max Power: charging is navy/blue; Powered Up drain is violet/gold
    {
        Hud h; Rec normal;
        FpState s = state(fighter(70000, 70000, 100000), fighter(70000, 70000, 100000));
        Options o = opts(); o.portraits = o.stocks = o.health = o.stats = o.combo = o.timer = false;
        draw_hud(normal, h, s, 10.0, U, 0, 0, W, o, labels(), false);
        assert(near(h.an[0].mpMode, 0.0f));
        s.side[0].maxPower = 15000;
        Rec transition; draw_hud(transition, h, s, 10.02, U, 0, 0, W, o, labels(), false);
        assert(h.an[0].mpMode > 0.0f && h.an[0].mpMode < 1.0f); // both layouts cross-fade
        Rec unified;
        for (int i = 1; i <= 60; ++i) {
            Rec frame; draw_hud(frame, h, s, 10.1 + i / 60.0, U, 0, 0, W, o, labels(), false);
            if (i == 60) unified = frame;
        }
        assert(h.an[0].mpMode > 0.99f);
        int navyBars = 0, blueLines = 0;
        for (const auto &band : unified.bands) {
            if (band.top.size() < 4 || band.cb.empty()) continue;
            const Rgba topColour = band.ct[0];
            const int red = (int)(topColour >> 24 & 255u), green = (int)(topColour >> 16 & 255u), blue = (int)(topColour >> 8 & 255u);
            if (red == 8 && green == 27 && blue == 68) navyBars++;
            if (red > 90 && green > 140 && blue > 180) blueLines++;
        }
        assert(navyBars == 1 && blueLines >= 1); // charging uses one continuous navy bar with a blue progress line
        s.side[0].poweredUp = 1; s.side[0].maxPower = 0;
        Rec powered; draw_hud(powered, h, s, 12.0, U, 0, 0, W, o, labels(), false);
        assert(h.an[0].mpMode > 0.99f); // unified gauge remains while Powered Up is active
        int violetBackings = 0;
        float backingHeights[5] = {};
        for (const auto &band : powered.bands) {
            if (band.top.size() < 4 || band.cb.empty() || band.ct.empty()) continue;
            const Rgba colour = band.ct[0];
            if (((colour >> 24) & 255u) == 48 && ((colour >> 16) & 255u) == 24 && ((colour >> 8) & 255u) == 82) {
                assert(violetBackings < 5);
                const int pointCount = (int)(band.top.size() / 2);
                const int middle = pointCount / 2;
                const float topX = band.top[2 * middle];
            const float bottomX = band.bot[2 * middle];
            const float measured = band.bot[2 * middle + 1] - band.top[2 * middle + 1];
            // The first and last strips have slanted end cuts, so top and
            // bottom samples at the same index can have different X values.
            // Remove the curve's Y delta to measure the actual strip thickness.
            backingHeights[violetBackings++] = measured - (curve(bottomX) - curve(topX));
            }
        }
        assert(violetBackings == 5);
        const float startHeights[5] = {16.0f, 18.0f, 20.0f, 22.5f, 25.0f};
        const float endHeights[5] = {18.0f, 20.0f, 22.5f, 25.0f, 25.0f};
        const int sampleCount = 8; // each section spans 69.4 units, sampled at 10-unit intervals
        const float sampleT = (float)(sampleCount / 2) / (float)(sampleCount - 1);
        for (int i = 0; i < 5; ++i) {
            const float expected = startHeights[i] + (endHeights[i] - startHeights[i]) * sampleT;
            assert(near(backingHeights[i], expected, 0.1f));
        }
    }
    // ---- blast: the number and its blade
    {
        Hud h; Rec r; FpState s = state(fighter(70000, 70000, 100000), fighter(70000, 70000, 100000));
        draw_hud(r, h, s, 10.0, U, 0, 0, W, opts(), labels(), false);
        assert(count_text(r, "2") >= 1); // 250000 = 2 stocks
        Hud h2; Rec r2; s.side[0].blast = 700000; draw_hud(r2, h2, s, 10.0, U, 0, 0, W, opts(), labels(), false);
        assert(count_text(r2, "7") >= 1);
    }
    // ---- status chips: only the ones raised or lowered; a short word each
    {
        Hud h; Rec r; FpState s = state(fighter(70000, 70000, 100000), fighter(70000, 70000, 100000));
        s.side[0].statMask = 0x3; s.side[0].statUp = 0x1;
        double t = 10.0; for (int i = 0; i < 40; i++) { draw_hud(r, h, s, t, U, 0, 0, W, opts(), labels(), false); t += 1.0 / 60; }
        Rec r2; draw_hud(r2, h, s, t, U, 0, 0, W, opts(), labels(), false);
        assert(count_text(r2, "ATK") == 1 && count_text(r2, "SPD") == 1 && count_text(r2, "DEF") == 0 && count_text(r2, "KI") == 0);
        s.side[0].statMask = 0; for (int i = 0; i < 90; i++) { t += 1.0 / 60; Rec rr; draw_hud(rr, h, s, t, U, 0, 0, W, opts(), labels(), false); }
        Rec r3; draw_hud(r3, h, s, t, U, 0, 0, W, opts(), labels(), false); assert(count_text(r3, "ATK") == 0);   // faded out
    }
    // ---- combo: hudHits / hudDamage, the sequence, the messages
    {
        Hud h; Rec r; FpState s = state(fighter(70000, 70000, 100000), fighter(70000, 70000, 100000));
        double t = 10.0; draw_hud(r, h, s, t, U, 0, 0, W, opts(), labels(), false);
        Rec r0; draw_hud(r0, h, s, t, U, 0, 0, W, opts(), labels(), false); assert(count_text(r0, "HITS") == 0);
        s.side[0].hudHits = 5; s.side[0].hitSeq++; s.side[0].hudDamage = 8000; t += 1.0 / 60;
        { Rec rf; draw_hud(rf, h, s, t, U, 0, 0, W, opts(), labels(), false); assert(count_text(rf, "HITS") == 0); } // (in 0.15 s: nothing the first blank)
        for (int i = 0; i < 12; i++) { t += 1.0 / 60; Rec rr; draw_hud(rr, h, s, t, U, 0, 0, W, opts(), labels(), false); }
        Rec r1; draw_hud(r1, h, s, t, U, 0, 0, W, opts(), labels(), false);
        assert(count_text(r1, "5") >= 1 && count_text(r1, "HITS") == 1 && count_text(r1, "DAMAGE") == 1 && h.an[0].comboOn);
        for (int i = 0; i < 40; i++) { t += 1.0 / 60; Rec rr; draw_hud(rr, h, s, t, U, 0, 0, W, opts(), labels(), false); }
        Rec r2; draw_hud(r2, h, s, t, U, 0, 0, W, opts(), labels(), false); assert(count_text(r2, "8,000") == 1);       // counted up
        // the damage counts from the old to the new value; a big jump takes longer, capped at 1.5 s
        s.side[0].hudHits = 6; s.side[0].hitSeq++; s.side[0].hudDamage = 20000; t += 1.0 / 60; Rec r3; draw_hud(r3, h, s, t, U, 0, 0, W, opts(), labels(), false);
        assert(near(h.an[0].dmgFrom, 8000, 50.0f) && near(h.an[0].dmgFor, 12000.0f / 9500.0f, 1e-3f));
        for (int i = 0; i < 200; i++) { t += 1.0 / 60; Rec rr; draw_hud(rr, h, s, t, U, 0, 0, W, opts(), labels(), false); }
        Rec r4; draw_hud(r4, h, s, t, U, 0, 0, W, opts(), labels(), false); assert(count_text(r4, "20,000") == 1);
        // the combo ends: the plate slides out in 0.25 s
        s.side[0].hudHits = 0; s.side[0].hitSeq++; t += 1.0 / 60; Rec r5; draw_hud(r5, h, s, t, U, 0, 0, W, opts(), labels(), false); assert(!h.an[0].comboOn);
        for (int i = 0; i < 30; i++) { t += 1.0 / 60; Rec rr; draw_hud(rr, h, s, t, U, 0, 0, W, opts(), labels(), false); }
        Rec r6; draw_hud(r6, h, s, t, U, 0, 0, W, opts(), labels(), false); assert(count_text(r6, "HITS") == 0);
        // messages: a sequence number already there is not shown; a new one is, for 1.4 s
        s.side[1].msg = 2; s.side[1].msgSeq = 7; Hud hm; Rec rm; double tm = 20.0;
        draw_hud(rm, hm, s, tm, U, 0, 0, W, opts(), labels(), false); Rec rm0; draw_hud(rm0, hm, s, tm + 0.01, U, 0, 0, W, opts(), labels(), false);
        assert(count_text(rm0, "Lock on") == 0);
        s.side[1].msg = 4; s.side[1].msgSeq = 8; Rec rm1; draw_hud(rm1, hm, s, tm + 1.0, U, 0, 0, W, opts(), labels(), false); assert(count_text(rm1, "BOOST!") == 1);
        Rec rm2; draw_hud(rm2, hm, s, tm + 2.0, U, 0, 0, W, opts(), labels(), false); assert(count_text(rm2, "BOOST!") == 1);
        Rec rm3; draw_hud(rm3, hm, s, tm + 2.5, U, 0, 0, W, opts(), labels(), false); assert(count_text(rm3, "BOOST!") == 0);
        // combo off: the game's counter stays, so nothing of it is drawn and no event is taken from it
        Hud hc; Rec rc; Options oc = opts(); oc.combo = false; FpState sc = state(fighter(70000, 70000, 100000), fighter(70000, 70000, 100000));
        draw_hud(rc, hc, sc, 30.0, U, 0, 0, W, oc, labels(), false);
        sc.side[0].hudHits = 9; sc.side[0].hitSeq = 3; sc.side[0].hudDamage = 9000; sc.side[1].msg = 1; sc.side[1].msgSeq = 4;
        Rec rc2; draw_hud(rc2, hc, sc, 30.5, U, 0, 0, W, oc, labels(), false);
        assert(count_text(rc2, "HITS") == 0 && count_text(rc2, "MAX POWER!") == 0 && !hc.an[0].comboOn);
    }
    // ---- combo position mirrors the Player 1 offset onto Player 2 (hits and event banners)
    {
        FpState s = state(fighter(70000, 70000, 100000), fighter(70000, 70000, 100000));
        s.side[0].hudHits = 5; s.side[0].hitSeq = 1; s.side[0].hudDamage = 8000;
        s.side[1].hudHits = 7; s.side[1].hitSeq = 1; s.side[1].hudDamage = 9000;
        Options o = opts(); o.gauges = false; o.offsets.comboX = -174.0f; o.offsets.comboY = 100.0f;
        Hud h; Rec warm; draw_hud(warm, h, s, 10.0, U, 0, 0, W, o, labels(), false);
        for (int i = 1; i <= 12; i++) { Rec rr; draw_hud(rr, h, s, 10.0 + i / 60.0, U, 0, 0, W, o, labels(), false); }
        Rec r; draw_hud(r, h, s, 10.25, U, 0, 0, W, o, labels(), false);
        const Rec::Txt *p1 = nullptr, *p2 = nullptr;
        for (const auto &t : r.texts) {
            if (t.s == "5") p1 = &t;
            if (t.s == "7") p2 = &t;
        }
        assert(p1 && p2 && near(p1->x, 66.0f) && near(p2->x, W - p1->x));
        // The same mirrored placement must hold for the First Attack event banner.
        // Trigger both banners in the same frame so their entry-slide offsets match.
        s.side[0].msg = 3; s.side[0].msgSeq = 1;
        s.side[1].msg = 3; s.side[1].msgSeq = 1;
        Rec m0; draw_hud(m0, h, s, 10.26, U, 0, 0, W, o, labels(), false);
        Rec m1; draw_hud(m1, h, s, 10.27, U, 0, 0, W, o, labels(), false);
        const Rec::Txt *firstLeft = nullptr, *firstRight = nullptr;
        for (const auto &t : m1.texts) if (t.s == "First Attack!") {
            if (t.align == 0) firstLeft = &t;
            if (t.align == 2) firstRight = &t;
        }
        assert(firstLeft && firstRight && near(firstLeft->x + firstRight->x, W));
    }
    // ---- the timer
    {
        Hud h; Rec r; FpState s = state(fighter(70000, 70000, 100000), fighter(70000, 70000, 100000));
        draw_hud(r, h, s, 10.0, U, 0, 0, W, opts(), labels(), false);
        bool found = false; for (auto &t : r.texts) if (t.s == "99") { found = true; assert(near(t.x, W / 2) && near(t.y, 56) && near(t.size, 52) && t.o.baseline && t.align == 1); } assert(found);
        // low: below 10 seconds the number pulses and turns red; infinite: no number, a lemniscate path
        Rec r2; s.timer = 7; draw_hud(r2, h, s, 10.1, U, 0, 0, W, opts(), labels(), false); assert(count_text(r2, "7") >= 1);
        Rec r3; s.timer = -1; draw_hud(r3, h, s, 10.2, U, 0, 0, W, opts(), labels(), false);
        for (auto &t : r3.texts) assert(t.size != 52 * U || t.s != "-1");
        assert(r3.paths > r2.paths);
        // a count (not a clock) is never "low" and never infinite
        Rec r4; s.timer = 5; s.timerClock = 0; draw_hud(r4, h, s, 10.3, U, 0, 0, W, opts(), labels(), false); assert(count_text(r4, "5") >= 1);
        // the game's own timer stays when this is off: nothing of the timer is drawn
        Options ot = opts(); ot.timer = false; Rec r5; s.timer = 99; s.timerClock = 1; draw_hud(r5, h, s, 10.4, U, 0, 0, W, ot, labels(), false);
        for (auto &t : r5.texts) assert(!(t.s == "99"));
        // no timer set this fight: none drawn
        s.timerSet = 0; Rec r6; draw_hud(r6, h, s, 10.5, U, 0, 0, W, opts(), labels(), false); for (auto &t : r6.texts) assert(!(t.s == "99"));
    }
    // ---- the two sides, the swap, the portraits
    {
        Hud h; Rec r; FpState s = state(fighter(70000, 70000, 100000), fighter(70000, 70000, 100000));
        draw_hud(r, h, s, 10.0, U, 0, 0, W, opts(), labels(), false);
        assert(r.por.size() == 2 && r.por[0].side == 0 && !r.por[0].flip && r.por[1].side == 1 && r.por[1].flip);
        assert(near(r.por[0].x, kFaceX) && near(r.por[1].x, W - kFaceX) && near(r.por[0].y, kFaceY) && near(r.por[0].w, kArtW));
        assert(near(r.por[0].win[0], 0) && near(r.por[0].win[2], 230) && near(r.por[0].win[3], 210) && near(r.por[1].win[0], W - 230) && near(r.por[1].win[2], W));
        assert(near(r.por[0].fade[0], kFaceX + 8) && near(r.por[0].fade[1], kFaceY - 10) && near(r.por[0].fade[2], 52) && near(r.por[0].fade[3], 116));
        Hud hs; Rec rs; draw_hud(rs, hs, s, 10.0, U, 0, 0, W, opts(), labels(), true); // the sides swapped (online, player 2's copy)
        assert(rs.por[0].side == 1 && !rs.por[0].flip && rs.por[1].side == 0 && rs.por[1].flip);
        Options np = opts(); np.portraits = false; Hud hn; Rec rn; draw_hud(rn, hn, s, 10.0, U, 0, 0, W, np, labels(), false); assert(rn.por.empty());
    }
    // ---- fading in and out; only while the gauges are shown
    {
        Hud h; FpState s = state(fighter(70000, 70000, 100000), fighter(70000, 70000, 100000));
        FpState off; memset(&off, 0, sizeof off);
        Rec none; assert(!draw_hud(none, h, off, 5.0, U, 0, 0, W, opts(), labels(), false) && none.bands.empty() && !visible(h, off, 5.0));
        assert(visible(h, s, 5.0));
        Rec a; draw_hud(a, h, s, 10.0, U, 0, 0, W, opts(), labels(), false);                    // fading in: the alpha grows over 0.25 s
        Rec b; draw_hud(b, h, s, 10.125, U, 0, 0, W, opts(), labels(), false);
        Rec c; draw_hud(c, h, s, 10.5, U, 0, 0, W, opts(), labels(), false);
        int a0 = alpha(a.bands[0].cb[0]), a1 = alpha(b.bands[0].cb[0]), a2 = alpha(c.bands[0].cb[0]);
        assert(a0 <= 1 && a1 > a0 && a2 > a1);
        FpState gone = s; gone.gauges = 0;                                                         // gauges not shown (a cut-scene): fades out
        assert(visible(h, gone, 11.0));                                                            // (has not drawn the leaving yet)
        Rec d; assert(draw_hud(d, h, gone, 11.0, U, 0, 0, W, opts(), labels(), false));
        assert(visible(h, gone, 11.1) && !visible(h, gone, 11.3));
        Rec e; draw_hud(e, h, gone, 11.1, U, 0, 0, W, opts(), labels(), false); assert(alpha(e.bands[0].cb[0]) < a2);
        Rec f; assert(!draw_hud(f, h, gone, 11.25, U, 0, 0, W, opts(), labels(), false));
        // opacity setting: half of the alpha
        Hud h2; Options half = opts(); half.opacity = 0.5f; Rec g1, g2; draw_hud(g1, h2, s, 20.0, U, 0, 0, W, opts(), labels(), false);
        Hud h3; draw_hud(g2, h3, s, 20.0, U, 0, 0, W, half, labels(), false);
        draw_hud(g1, h2, s, 21.0, U, 0, 0, W, opts(), labels(), false); draw_hud(g2, h3, s, 21.0, U, 0, 0, W, half, labels(), false);
        Rec k1, k2; draw_hud(k1, h2, s, 22.0, U, 0, 0, W, opts(), labels(), false); draw_hud(k2, h3, s, 22.0, U, 0, 0, W, half, labels(), false);
        assert(near((float)alpha(k2.bands[0].cb[0]), alpha(k1.bands[0].cb[0]) * 0.5f, 1.01f));
    }
    // ---- scale: the layout follows the picture's height (the same HUD in any resolution and shape)
    {
        FpState s = state(fighter(35000, 70000, 60000), fighter(70000, 70000, 100000));
        Hud h1, h2, h3; Rec a, b, c;
        draw_hud(a, h1, s, 10.0, 1.0f, 0, 0, 640.0f, opts(), labels(), false);
        draw_hud(b, h2, s, 10.0, 2.0f, 0, 0, 1280.0f, opts(), labels(), false);               // twice the size, the same shape
        assert(a.bands.size() == b.bands.size());
        for (size_t i = 0; i < a.bands.size(); i++) for (size_t j = 0; j < a.bands[i].top.size(); j++) assert(near(b.bands[i].top[j], a.bands[i].top[j] * 2.0f, 2e-2f));
        draw_hud(c, h3, s, 10.0, 1.0f, 100, 50, 640.0f, opts(), labels(), false);             // a picture offset in the window (bars at the sides)
        for (size_t i = 0; i < a.bands.size(); i++) for (size_t j = 0; j < a.bands[i].top.size(); j += 2) assert(near(c.bands[i].top[j], a.bands[i].top[j] + 100) && near(c.bands[i].top[j + 1], a.bands[i].top[j + 1] + 50));
        // a wider picture (16:9: W = 940 * 16/9 units): the left side keeps its place, the right moves with the edge
        Hud h4; Rec d; float w169 = 940.0f * 16.0f / 9.0f; draw_hud(d, h4, s, 10.0, 1.0f, 0, 0, w169, opts(), labels(), false);
        assert(near(d.por[0].x, kFaceX) && near(d.por[1].x, w169 - kFaceX));
    }
    // ---- independent component scale and opacity (defaults preserve the original geometry)
    {
        FpState fs = state(fighter(70000, 70000, 100000), fighter(70000, 70000, 100000));
        Options base = opts(); base.stocks = base.health = base.ki = base.stats = base.combo = base.timer = false;
        Hud hp0, hp1; Rec init0, init1, rp0, rp1;
        draw_hud(init0, hp0, fs, 10.0, U, 0, 0, W, base, labels(), false);
        draw_hud(init1, hp1, fs, 10.0, U, 0, 0, W, base, labels(), false);
        Options halfPortrait = base; halfPortrait.offsets.portraitScale = 0.5f;
        draw_hud(rp0, hp0, fs, 11.0, U, 0, 0, W, base, labels(), false);
        draw_hud(rp1, hp1, fs, 11.0, U, 0, 0, W, halfPortrait, labels(), false);
        assert(rp0.por.size() == 2 && rp1.por.size() == 2);
        assert(near(rp1.por[0].w, rp0.por[0].w * 0.5f));
    }
    {
        FpState fs = state(fighter(70000, 70000, 100000), fighter(70000, 70000, 100000));
        Options base = opts(); base.portraits = base.stocks = base.ki = base.stats = base.combo = base.timer = false;
        Hud h0, h1; Rec init0, init1, r0, r1;
        draw_hud(init0, h0, fs, 10.0, U, 0, 0, W, base, labels(), false);
        draw_hud(init1, h1, fs, 10.0, U, 0, 0, W, base, labels(), false);
        Options half = base; half.offsets.healthScale = 0.5f; half.offsets.healthAlpha = 0.5f;
        draw_hud(r0, h0, fs, 11.0, U, 0, 0, W, base, labels(), false);
        draw_hud(r1, h1, fs, 11.0, U, 0, 0, W, half, labels(), false);
        assert(!r0.bands.empty() && r0.bands.size() == r1.bands.size());
        assert(near(r1.bands[0].top[0], r0.bands[0].top[0] * 0.5f));
        assert(near((float)alpha(r1.bands[0].cb[0]), alpha(r0.bands[0].cb[0]) * 0.5f, 1.01f));
    }
    {
        FpState fs = state(fighter(70000, 70000, 100000), fighter(70000, 70000, 100000));
        Options base = opts(); base.gauges = base.portraits = base.health = base.ki = base.stocks = base.stats = base.combo = false;
        Hud h0, h1; Rec init0, init1, r0, r1;
        draw_hud(init0, h0, fs, 10.0, U, 0, 0, W, base, labels(), false);
        draw_hud(init1, h1, fs, 10.0, U, 0, 0, W, base, labels(), false);
        Options half = base; half.offsets.timerScale = 0.5f; half.offsets.timerAlpha = 0.5f;
        draw_hud(r0, h0, fs, 11.0, U, 0, 0, W, base, labels(), false);
        draw_hud(r1, h1, fs, 11.0, U, 0, 0, W, half, labels(), false);
        const Rec::Txt *a = nullptr, *b = nullptr;
        for (const auto &x : r0.texts) if (x.s == "99") a = &x;
        for (const auto &x : r1.texts) if (x.s == "99") b = &x;
        assert(a && b && near(b->size, a->size * 0.5f));
        assert(near((float)alpha(b->c), alpha(a->c) * 0.5f, 1.01f));
    }
    // ---- independent width, height and component tint
    {
        FpState fs = state(fighter(70000, 70000, 100000), fighter(70000, 70000, 100000));
        Options base = opts(); base.stocks = base.health = base.ki = base.stats = base.combo = base.timer = false;
        Hud h0, h1; Rec init0, init1, r0, r1;
        draw_hud(init0, h0, fs, 10.0, U, 0, 0, W, base, labels(), false);
        draw_hud(init1, h1, fs, 10.0, U, 0, 0, W, base, labels(), false);
        Options shaped = base; shaped.offsets.portraitWidth = 0.8f; shaped.offsets.portraitHeight = 1.25f; shaped.offsets.portraitColor = 0x00FF00u;
        draw_hud(r0, h0, fs, 11.0, U, 0, 0, W, base, labels(), false);
        draw_hud(r1, h1, fs, 11.0, U, 0, 0, W, shaped, labels(), false);
        assert(r0.por.size() == 2 && r1.por.size() == 2);
        assert(near(r1.por[0].w, r0.por[0].w * 0.8f));
        assert(near(r1.por[0].heightScale, 1.25f));
        assert(((r1.por[0].tint >> 24) & 255u) == 0u && ((r1.por[0].tint >> 16) & 255u) > 0u && ((r1.por[0].tint >> 8) & 255u) == 0u);
    }
    {
        FpState fs = state(fighter(8000, 10000, 100000), fighter(8000, 10000, 100000));
        Options base = opts(); base.portraits = base.stocks = base.ki = base.stats = base.combo = base.timer = false;
        Hud h0, h1; Rec init0, init1, r0, r1;
        draw_hud(init0, h0, fs, 10.0, U, 0, 0, W, base, labels(), false);
        draw_hud(init1, h1, fs, 10.0, U, 0, 0, W, base, labels(), false);
        Options shaped = base; shaped.offsets.healthWidth = 0.5f; shaped.offsets.healthHeight = 1.5f; shaped.offsets.healthColor = 0x00FF00u;
        draw_hud(r0, h0, fs, 11.0, U, 0, 0, W, base, labels(), false);
        draw_hud(r1, h1, fs, 11.0, U, 0, 0, W, shaped, labels(), false);
        assert(!r0.bands.empty() && r0.bands.size() == r1.bands.size());
        const float w0 = r0.bands[0].top[2] - r0.bands[0].top[0], w1 = r1.bands[0].top[2] - r1.bands[0].top[0];
        const float h0v = r0.bands[0].bot[1] - r0.bands[0].top[1], h1v = r1.bands[0].bot[1] - r1.bands[0].top[1];
        assert(near(w1, w0 * 0.5f));
        assert(near(h1v, h0v * 1.5f));
        assert(((r1.bands[0].cb[0] >> 24) & 255u) == 0u && ((r1.bands[0].cb[0] >> 16) & 255u) > 0u && ((r1.bands[0].cb[0] >> 8) & 255u) == 0u);
    }
    {
        FpState fs = state(fighter(70000, 70000, 100000), fighter(70000, 70000, 100000));
        Options base = opts(); base.gauges = base.portraits = base.health = base.ki = base.stocks = base.stats = base.combo = false;
        Hud h0, h1; Rec init0, init1, r0, r1;
        draw_hud(init0, h0, fs, 10.0, U, 0, 0, W, base, labels(), false);
        draw_hud(init1, h1, fs, 10.0, U, 0, 0, W, base, labels(), false);
        Options shaped = base; shaped.offsets.timerWidth = 0.5f; shaped.offsets.timerHeight = 1.5f; shaped.offsets.timerColor = 0x00FF00u;
        draw_hud(r0, h0, fs, 11.0, U, 0, 0, W, base, labels(), false);
        draw_hud(r1, h1, fs, 11.0, U, 0, 0, W, shaped, labels(), false);
        assert(!r0.pathPoints.empty() && !r1.pathPoints.empty());
        const float w0 = r0.pathPoints[0][2] - r0.pathPoints[0][0], w1 = r1.pathPoints[0][2] - r1.pathPoints[0][0];
        const float h0v = r0.pathPoints[0][5] - r0.pathPoints[0][1], h1v = r1.pathPoints[0][5] - r1.pathPoints[0][1];
        assert(near(w1, w0 * 0.5f));
        assert(near(h1v, h0v * 1.5f));
    }
    puts("all ok");
}