#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "skill_panel_layout.h"
using namespace skillpanel;
struct J {
    FILE *o; bool first = true;
    void sep() { fputs(first ? "" : ",\n", o); first = false; }
    void poly(const float *xy, int n, unsigned c) { sep(); fprintf(o, "[\"poly\",%u,[", c); for (int i = 0; i < 2 * n; i++) fprintf(o, "%s%g", i ? "," : "", xy[i]); fputs("]]", o); }
    void path(const float *xy, int n, unsigned c, float th, bool cl) { sep(); fprintf(o, "[\"path\",%u,%g,%d,[", c, th, cl); for (int i = 0; i < 2 * n; i++) fprintf(o, "%s%g", i ? "," : "", xy[i]); fputs("]]", o); }
    void circle(float x, float y, float r, unsigned c, float th) { sep(); fprintf(o, "[\"circle\",%g,%g,%g,%u,%g]", x, y, r, c, th); }
    void disc(float x, float y, float r, unsigned c) { sep(); fprintf(o, "[\"disc\",%g,%g,%g,%u]", x, y, r, c); }
    void pill(float x, float y, float w, float h, unsigned a, unsigned b, float th) { sep(); fprintf(o, "[\"pill\",%g,%g,%g,%g,%u,%u,%g]", x, y, w, h, a, b, th); }
    void text(float x, float y, const char *s, unsigned c, float size, int al, float fit, unsigned ol, float ln) { sep(); fprintf(o, "[\"text\",%g,%g,\"%s\",%u,%g,%d,%g,%u]", x, y, s, c, size, al, fit, ol); (void)ln; }
    void mesh(const float *xy, const unsigned *c, int nv, const unsigned short *idx, int ni) {
        sep(); fprintf(o, "[\"mesh\",["); for (int i = 0; i < nv; i++) fprintf(o, "%s[%g,%g,%u]", i ? "," : "", xy[2 * i], xy[2 * i + 1], c[i]);
        fputs("],[", o); for (int i = 0; i < ni; i++) fprintf(o, "%s%d", i ? "," : "", idx[i]); fputs("]]", o);
    }
    void clip(float a, float b, float c, float d) { sep(); fprintf(o, "[\"clip\",%g,%g,%g,%g]", a, b, c, d); }
    void unclip() { sep(); fputs("[\"unclip\"]", o); }
};
int main(int argc, char **argv) {
    float fx = atof(argv[1]), t = atof(argv[2]); int left = atoi(argv[3]); float W = atof(argv[4]); int full = atoi(argv[5]);
    FpSide f; memset(&f, 0, sizeof f); f.found = 1; f.ki = full ? 100000 : 60000; f.kiMax = 100000; f.blast = 200000;
    const char *n[5] = {"Spirit Bomb", "Kamehameha", "Instant Move", "Solar Flare", "Final Flash"}; int cost[5] = {100000, 200000, 20000, 60000, 100000};
    for (int i = 0; i < 5; i++) { strcpy(f.moves[i].name, n[i]); f.moves[i].cost = cost[i]; }
    J j; j.o = stdout; fputs("[\n", stdout);
    list(j, f, left != 0, 1.0f, 1.0f, W, true, fx, t, 0);
    fputs("\n]\n", stdout);
}
