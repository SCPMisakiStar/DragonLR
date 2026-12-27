#pragma once
// BT3 menu movies (FODL): decoded once at load, played as a list of quads per frame (screen of 512x448, 4:3)
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace fod {

struct Mtx { float a = 1, b = 0, c = 0, d = 1, x = 0, y = 0; };
struct Cx { float m[4] = {1, 1, 1, 1}; int a[4] = {0, 0, 0, 0}; };

// img >= 0 texture slot of the file, -1 flat colour, -2 mark of a clip (its place in the order, p = its box origin and axes)
struct Quad { int img, sub, clip, top; float uv[4], p[4][2]; int c[4]; bool uvset; };

enum { OV_TEX = 1, OV_POS = 2, OV_UV = 4, OV_ALPHA = 8, OV_SCALE = 16, OV_COLOR = 32 };
enum { ST_PLAY = 1, ST_GOTO = 2, ST_SEEK = 4, ST_KEEP = 8, ST_HOLD = 16 };

struct Movie {
    struct Img { int w, h; };
    struct Piece { int img; uint32_t c; float x0, x1, y0, y1; };
    struct Act { int op, frame; std::string s, t; };
    struct Cmd { int op, depth, kind, id; bool hm, hc; Mtx m; Cx c; std::string name; std::vector<Act> acts; };
    struct Frame { std::string label; std::vector<Cmd> cmds; };
    struct Line { int depths = 0; std::vector<Frame> frames; };
    struct Shape { int id; Mtx m; Cx c; };
    struct Slot { Shape sh{-1, {}, {}}; int clip = -1; };
    struct Tl { int line = -1; std::vector<Slot> s; int frame = 0, prev = 0, st = 0; };
    struct Clip {
        std::string name; int id = 0; bool used = false, vis = false, run = false, mark = false;
        int ov = 0, tex = 0; float x = 0, y = 0, alpha = 1, sx = 1, sy = 1, col = 1, uv[4] = {0, 0, 0, 0};
        Mtx m; Cx c; Tl tl;
        void clear() { int i = id; Tl t = std::move(tl); *this = Clip(); id = i; tl = std::move(t); }
    };

    std::vector<Img> imgs;
    std::vector<std::vector<Piece>> shapes;
    std::vector<Line> lines;   // the sprites, then the root
    std::vector<Clip> clips;
    Tl root;
    bool pad = false, end = false, ok = false;
    uint32_t se = 0, trig = 0;
    float ox = 0, oy = 0;

    bool load(const uint8_t* d, size_t n) {
        *this = Movie();
        if (n < 16 || memcmp(d, "FOD\x11LIT", 7)) return false;
        std::vector<int> inst;
        Line rl; bool hr = false;
        for (size_t o = 8; o + 8 <= n;) {
            int code = d[o], cnt = u16(d + o + 2); size_t sz = u32(d + o + 4), p = o + 8, e = p + sz;
            if (!code) break;
            if (e > n) return false;
            for (int i = 0; i < cnt; i++) {
                if (p + 8 > e) return false;
                int aux = u16(d + p + 2); size_t rs = u32(d + p + 4); const uint8_t* r = d + p + 8;
                if (p + 8 + rs > e) return false;
                if (code == 2 && rs >= 2) inst.push_back(u16(r));
                else if (code == 3 && rs >= 4) imgs.push_back({u16(r), u16(r + 2)});
                else if (code == 4 && rs >= 2) {
                    std::vector<Piece> v; int q = u16(r);
                    if (2 + 24 * (size_t)q > rs) return false;
                    for (int k = 0; k < q; k++) {
                        const uint8_t* t = r + 2 + 24 * k;
                        v.push_back({(int16_t)u16(t), u32(t + 4), (float)(int32_t)u32(t + 8), (float)(int32_t)u32(t + 12), (float)(int32_t)u32(t + 16), (float)(int32_t)u32(t + 20)});
                    }
                    shapes.push_back(std::move(v));
                } else if (code == 6 || code == 7) {
                    Line l; l.depths = aux;
                    if (!read_line(r, rs, l)) return false;
                    if (code == 6) lines.push_back(std::move(l)); else if (!hr) { rl = std::move(l); hr = true; }
                }
                p += 8 + rs;
            }
            o = e;
        }
        if (!hr) return false;
        int nl = (int)lines.size();
        lines.push_back(std::move(rl));
        for (int id : inst) { if (id >= nl) return false; Clip c; c.id = id; c.tl.line = id; c.tl.s.resize(lines[id].depths); clips.push_back(std::move(c)); }
        root.line = nl; root.s.resize(lines[nl].depths); root.st = ST_PLAY;
        return ok = true;
    }

    void advance(int n = 1) {
        se = trig = 0; end = false;
        if (!ok) return;
        for (int i = 0; i < n; i++) if (root.st & (ST_PLAY | ST_GOTO)) step(root);
        for (size_t i = 0; i < root.s.size(); i++) if (root.s[i].clip >= 0) for (int k = 0; k < n; k++) tick(root.s[i].clip);
    }
    bool go(const char* label, bool restart = true) { return go_tl(root, label, restart); }
    bool has(const char* label) const { return ok && find_label(lines[root.line], label) >= 0; }
    // -1 = not on screen
    int find(const char* name, const char* parent = nullptr) const {
        if (!parent) { for (size_t i = 0; i < clips.size(); i++) if (clips[i].name == name) return (int)i; return -1; }
        int p = find(parent);
        if (p >= 0) for (auto& s : clips[p].tl.s) if (s.clip >= 0 && clips[s.clip].name == name) return s.clip;
        return -1;
    }
    template <class F> void each(const char* name, const char* parent, F f) {
        int i = find(name, parent);
        if (i < 0) return;
        f(clips[i]);
        if (!parent) for (size_t k = i + 1; k < clips.size(); k++) if (clips[k].name == name) f(clips[k]);
    }
    void clip_go(const char* name, const char* label) { each(name, nullptr, [&](Clip& c) { if (go_tl(c.tl, label, true)) tick((int)(&c - clips.data())); }); }
    void uv(const char* name, float x, float y, float w, float h, const char* parent = nullptr) {
        each(name, parent, [&](Clip& c) { c.ov |= OV_UV; c.uv[0] = x; c.uv[1] = y; c.uv[2] = x + w; c.uv[3] = y + h; });
    }
    void tex(const char* name, int k, const char* parent = nullptr) { each(name, parent, [&](Clip& c) { c.ov |= OV_TEX; c.tex = k; }); }
    void color(const char* name, float v, const char* parent = nullptr) { each(name, parent, [&](Clip& c) { c.ov |= OV_COLOR; c.col = v; }); }
    void alpha(const char* name, float v, const char* parent = nullptr) { each(name, parent, [&](Clip& c) { c.ov |= OV_ALPHA; c.alpha = v; }); }
    void move(const char* name, float x, float y, const char* parent = nullptr) { each(name, parent, [&](Clip& c) { c.ov |= OV_POS; c.x = x; c.y = y; }); }
    void show(const char* name, bool on, const char* parent = nullptr) { each(name, parent, [&](Clip& c) { c.vis = on; }); }
    void mark(const char* name, const char* parent = nullptr) { each(name, parent, [&](Clip& c) { c.mark = true; }); }

    void draw(std::vector<Quad>& out) const { if (ok) for (auto& s : root.s) slot(s, nullptr, out); }

private:
    static int u16(const uint8_t* p) { return p[0] | p[1] << 8; }
    static uint32_t u32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

    struct Bits {
        const uint8_t* d; size_t n, p = 0;
        uint32_t u(int k) { uint32_t v = 0; for (int i = 0; i < k; i++, p++) v = v << 1 | (p / 8 < n ? d[p / 8] >> (7 - p % 8) & 1 : 0); return v; }
        int s(int k) { if (!k) return 0; uint32_t v = u(k); return k < 32 && (v >> (k - 1) & 1) ? (int)(v | ~0u << k) : (int)v; }
    };
    static bool str(const uint8_t* d, size_t n, size_t& o, std::string& s) {
        s.clear();
        while (o < n && d[o]) s += (char)d[o++];
        return o++ < n;
    }
    static void read_mtx(const uint8_t* d, size_t n, size_t& o, Mtx& m) {
        if (o >= n) return;
        int f = d[o++]; Bits b{d + o, n - o};
        if (f & 0x11) { int k = b.u(5); if (f & 1) m.a = b.s(k) / 65536.0f; if (f & 0x10) m.d = b.s(k) / 65536.0f; }
        if (f & 0x0A) { int k = b.u(5); if (f & 2) m.b = b.s(k) / 65536.0f; if (f & 8) m.c = b.s(k) / 65536.0f; }
        if (f & 0x24) { int k = b.u(5); if (f & 4) m.x = b.s(k) * 0.05f; if (f & 0x20) m.y = b.s(k) * 0.05f; }
        o += (b.p + 7) / 8;
    }
    static void read_cx(const uint8_t* d, size_t n, size_t& o, Cx& c) {
        if (o >= n) return;
        int f = d[o++];
        if (!f) return;
        Bits b{d + o, n - o}; int k = b.u(4);
        for (int i = 0; i < 4; i++) if (f >> i & 1) c.m[i] = b.s(k) / 256.0f;
        for (int i = 0; i < 4; i++) if (f >> (4 + i) & 1) c.a[i] = b.s(k);
        o += (b.p + 7) / 8;
    }
    static bool read_line(const uint8_t* d, size_t n, Line& l) {
        for (size_t o = 0;;) {
            Frame f;
            if (!str(d, n, o, f.label) || o + 2 > n) return false;
            size_t sz = u16(d + o), e = (o += 2) + sz;
            if (!sz) return true;
            if (e > n) return false;
            while (o + 2 <= e) {
                Cmd c{}; c.op = u16(d + o); o += 2;
                if (c.op == 1) break;
                if (c.op == 26) {
                    int fl = d[o]; c.depth = u16(d + o + 1); o += 3; c.kind = 0;
                    if (fl & 2) { c.kind = d[o]; c.id = u16(d + o + 1); o += 3; }
                    if ((c.hm = (fl & 4) != 0)) read_mtx(d, e, o, c.m);
                    if ((c.hc = (fl & 8) != 0)) read_cx(d, e, o, c.c);
                    if (fl & 0x20 && !str(d, e, o, c.name)) return false;
                } else if (c.op == 28) { c.depth = u16(d + o); o += 2; }
                else if (c.op == 12) {
                    for (int op; o < e && (op = d[o++]);) {
                        Act a{op, 0, {}, {}};
                        if (op == 0x81) { a.frame = u16(d + o); o += 2; }
                        else if (op == 0x8A) o += 3;
                        else if (op == 0x83) { if (!str(d, e, o, a.s) || !str(d, e, o, a.t)) return false; }
                        else if (op == 0x8B || op == 0x8C) { if (!str(d, e, o, a.s)) return false; }
                        c.acts.push_back(std::move(a));
                    }
                } else return false;
                if (c.op != 12 && (c.depth < 1 || c.depth > l.depths)) return false;
                f.cmds.push_back(std::move(c));
            }
            o = e;
            l.frames.push_back(std::move(f));
        }
    }

    static int find_label(const Line& l, const char* s) { for (size_t i = 0; i < l.frames.size(); i++) if (l.frames[i].label == s) return (int)i; return -1; }
    bool go_tl(Tl& t, const char* s, bool restart) {
        int f = ok ? find_label(lines[t.line], s) : -1;
        if (f < 0) return false;
        t.prev = t.frame; t.frame = f; t.st |= ST_GOTO;
        if (!restart) t.st |= ST_KEEP;
        return true;
    }
    void empty(Slot& s) { s.sh.id = -1; if (s.clip >= 0) clips[s.clip].used = false; s.clip = -1; }
    void rewind(Tl& t) { t.prev = t.frame = t.st = 0; for (auto& s : t.s) empty(s); }
    void reset(int k) { clips[k].clear(); rewind(clips[k].tl); }
    void place(Slot& s, const Cmd& c) {
        if (c.kind == 4) { s.sh = {c.id < (int)shapes.size() ? c.id : -1, c.m, c.c}; return; }
        if (c.kind != 6) {
            if (s.sh.id >= 0) { if (c.hm) s.sh.m = c.m; if (c.hc) s.sh.c = c.c; }
            if (s.clip >= 0) { if (c.hm) clips[s.clip].m = c.m; if (c.hc) clips[s.clip].c = c.c; }
            return;
        }
        if (s.clip >= 0) reset(s.clip);
        s.clip = -1;
        for (size_t i = 0; i < clips.size(); i++) if (!clips[i].used && clips[i].id == c.id) { s.clip = (int)i; break; }
        if (s.clip < 0) return;
        Clip& k = clips[s.clip];
        bool run = k.run;
        k.clear();
        k.name = c.name; k.used = k.vis = true; k.run = run; k.m = c.m; k.c = c.c;
        k.tl.st |= ST_PLAY;
        if (k.tl.prev) { k.tl.frame = k.tl.prev; k.tl.st |= ST_GOTO; k.tl.prev = 0; }
    }
    void act(Tl& t, const std::vector<Act>& v) {
        Tl* q = &t;
        for (auto& a : v) switch (a.op) {
            case 4: q->frame++; q->st |= ST_HOLD; break;
            case 5: if (q->frame) q->frame--; q->st |= ST_HOLD; break;
            case 6: q->st |= ST_PLAY; break;
            case 7: q->st &= ~ST_PLAY; break;
            case 0x81: q->frame = a.frame ? a.frame - 1 : 0; q->st |= ST_GOTO; break;
            case 0x83:
                if (a.s == "pad") pad = a.t == "true";
                else if (a.s == "trig") trig |= 1u << (atoi(a.t.c_str()) & 31);
                else if (a.s == "se") se |= 1u << (atoi(a.t.c_str()) & 31);
                else if (a.s == "trigger" && a.t == "end") end = true;
                break;
            case 0x8B: { int k = a.s.empty() ? -1 : find(a.s.c_str()); q = k >= 0 ? &clips[k].tl : &t; break; }
            case 0x8C: { int f = find_label(lines[q->line], a.s.c_str()); if (f >= 0) { q->frame = f; q->st |= ST_GOTO; } break; }
        }
    }
    void run(Tl& t, int f) {
        const Line& l = lines[t.line];
        if (f < 0 || f >= (int)l.frames.size()) { t.st &= ~ST_PLAY; if (t.frame) t.frame--; return; }
        for (auto& c : l.frames[f].cmds) {
            if (c.op == 26) place(t.s[c.depth - 1], c);
            else if (c.op == 28) empty(t.s[c.depth - 1]);
            else if (!(t.st & ST_SEEK)) act(t, c.acts);
        }
    }
    void step(Tl& t) {
        if (t.st & ST_GOTO) {
            int to = t.frame, from = 0;
            if (t.st & ST_KEEP) from = t.prev; else rewind(t);
            t.st |= ST_PLAY | ST_SEEK;
            for (int i = from; i < to; i++) run(t, i);
            t.frame = to;
            t.st &= ~(ST_GOTO | ST_SEEK | ST_KEEP);
        }
        run(t, t.frame);
        if (!(t.st & (ST_GOTO | ST_HOLD)) && t.st & ST_PLAY) t.frame++;
    }
    void tick(int k) {
        Tl& t = clips[k].tl;
        bool go = (t.st & (ST_PLAY | ST_GOTO)) != 0;
        if (go) step(t);
        if (go || clips[k].run) for (size_t i = 0; i < t.s.size(); i++) if (t.s[i].clip >= 0) tick(t.s[i].clip);
    }

    struct Prop { const Clip* k; int top; Mtx m; Cx c; };
    static int c255(float v) { return v < 0 ? 0 : v > 255 ? 255 : (int)v; }
    static void map(const Mtx& m, float& x, float& y) { float a = x * m.a + y * m.c + m.x, b = x * m.b + y * m.d + m.y; x = a; y = b; }
    void slot(const Slot& s, const Prop* up, std::vector<Quad>& out) const {
        if (s.sh.id >= 0) for (auto& p : shapes[s.sh.id]) {
            Quad q{};
            q.img = p.img; q.clip = up ? (int)(up->k - clips.data()) : -1; q.top = up ? up->top : -1;
            if (p.img >= (int)imgs.size()) continue;
            if (p.img >= 0) { q.uv[2] = (float)imgs[p.img].w; q.uv[3] = (float)imgs[p.img].h; }
            const float xs[3] = {p.x0, p.x1, p.x0}, ys[3] = {p.y0, p.y0, p.y1};
            for (int i = 0; i < 3; i++) {
                float x = xs[i], y = ys[i];
                map(s.sh.m, x, y);
                if (up) {
                    Mtx m = up->m;
                    if (up->k->ov & OV_SCALE) { m.a *= up->k->sx; m.d *= up->k->sy; }
                    map(m, x, y);
                    if (up->k->ov & OV_POS) { x += up->k->x; y += up->k->y; }
                }
                q.p[i][0] = x + ox; q.p[i][1] = y + oy;
            }
            for (int i = 0; i < 2; i++) q.p[3][i] = q.p[1][i] + q.p[2][i] - q.p[0][i];
            for (int i = 0; i < 4; i++) {
                int v = c255((float)(p.c >> (24 - 8 * i) & 255) * s.sh.c.m[i] + s.sh.c.a[i]);
                if (up) {
                    v = c255(v * up->c.m[i] + up->c.a[i]);
                    if (i < 3 && up->k->ov & OV_COLOR) v = c255(v * up->k->col);
                    if (i == 3 && up->k->ov & OV_ALPHA) v = c255(v * up->k->alpha);
                }
                q.c[i] = v;
            }
            if (up && up->k->ov & OV_UV) { memcpy(q.uv, up->k->uv, sizeof q.uv); q.uvset = true; }
            if (up && up->k->ov & OV_TEX) q.sub = up->k->tex;
            if (q.c[3]) out.push_back(q);
        }
        if (s.clip < 0 || !clips[s.clip].vis) return;
        const Clip& k = clips[s.clip];
        Prop p{&k, up ? up->top : s.clip, k.m, k.c};
        if (up) {
            const Mtx &a = k.m, &b = up->m;
            p.m.a = a.a * b.a + a.c * b.b; p.m.b = a.b * b.a + a.d * b.b;   // BT3's own order for turned parents
            p.m.c = a.a * b.c + a.c * b.d; p.m.d = a.b * b.c + a.d * b.d;
            p.m.x = a.x * b.a + a.y * b.b + b.x; p.m.y = a.x * b.c + a.y * b.d + b.y;
            if (up->k->ov & OV_POS) { p.m.x += up->k->x; p.m.y += up->k->y; }
            for (int i = 0; i < 4; i++) {
                float v = k.c.m[i] * up->c.m[i];
                if (i < 3 && up->k->ov & OV_COLOR) v *= up->k->col;
                if (i == 3 && up->k->ov & OV_ALPHA) v *= up->k->alpha;
                p.c.m[i] = v < 0 ? 0 : v > 1 ? 1 : v;
                int s = k.c.a[i] + up->c.a[i];
                p.c.a[i] = s < 0 ? 0 : s > 255 ? 255 : s;
            }
        }
        for (auto& t : k.tl.s) slot(t, &p, out);
        if (k.mark) {
            Quad q{}; q.img = -2; q.clip = s.clip; q.top = p.top; q.c[3] = c255(128 * p.c.m[3] + p.c.a[3]);
            q.p[0][0] = p.m.x + ox + (k.ov & OV_POS ? k.x : 0); q.p[0][1] = p.m.y + oy + (k.ov & OV_POS ? k.y : 0); q.p[1][0] = p.m.a; q.p[1][1] = p.m.b; q.p[2][0] = p.m.c; q.p[2][1] = p.m.d;
            out.push_back(q);
        }
    }
};

}
