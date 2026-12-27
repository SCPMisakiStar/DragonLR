// Auditoria de cobertura de vfpu_exec: para cada forma de instruccion VFPU de forms.txt genera
// codificaciones aleatorias que respetan los bits fijos y comprueba si alguna cae en una rama
// "sin modelar". Una forma que aparece aqui NO esta implementada, aunque este en una tabla de decodificacion.
#include "cpu/vfpu_exec.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <vector>

uint8_t* psp_mem;
uint32_t psp_mem_mask = 0x0FFFFFFFu;

int main(int argc, char** argv) {
    const char* path = argc > 1 ? argv[1] : "forms.txt";
    FILE* f = fopen(path, "r");
    if (!f) { fprintf(stderr, "no puedo abrir %s\n", path); return 2; }
    psp_mem = (uint8_t*)calloc(0x10000000u, 1);
    std::mt19937 rng(2026);
    char line[256];
    int forms = 0, missing = 0, ok = 0, unexpected = 0;
    // This is the only documented VFPU form still intentionally pending.
    // Keep the allowlist exact: new gaps must fail CI, and completed forms
    // must be removed from this list.
    const char* allowlist[] = {"vwbn.s"};
    bool allow_seen[sizeof(allowlist) / sizeof(allowlist[0])] = {};
    std::vector<std::string> gaps;
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '#') continue;
        char name[64]; unsigned op, mask;
        if (sscanf(line, "%63s %x %x", name, &op, &mask) != 3) continue;
        // bvf/bvt/bvfl/bvtl son saltos: los resuelve el interprete (interp.cpp), no vfpu_exec
        if (!strncmp(name, "bv", 2)) { ok++; forms++; continue; }
        forms++;
        unsigned bad = 0;
        for (int t = 0; t < 200; t++) {
            Ctx c; memset(&c, 0, sizeof c);
            for (int i = 0; i < 128; i++) { float v = (float)(int)(rng() % 2001 - 1000) / 8.0f; if (rng() % 9 == 0) v = (rng() & 1) ? 0.0f : NAN; c.v[i].f = v; }
            c.vctrl[CTRL_SPFX] = PFX_IDENT; c.vctrl[CTRL_TPFX] = PFX_IDENT; c.vctrl[CTRL_DPFX] = 0; c.vctrl[CTRL_CC] = rng() & 0x3F;
            for (int i = 1; i < 32; i++) c.r[i] = 0x08900000u + ((rng() & 0xFF) << 4);
            uint32_t w = op | (rng() & ~mask);
            unsigned before = psp_vfpu_unmodeled;
            vfpu_exec(c, 0x08804000u, w);
            if (psp_vfpu_unmodeled != before) bad++;
        }
        if (bad) {
            missing++;
            bool allowed = false;
            for (size_t i = 0; i < sizeof(allowlist) / sizeof(allowlist[0]); ++i) {
                if (name == std::string(allowlist[i])) {
                    allow_seen[i] = true;
                    allowed = true;
                    break;
                }
            }
            if (!allowed) unexpected++;
            char b[128];
            snprintf(b, sizeof b, "%s (0x%08X, %u/200 codificaciones sin modelar)%s",
                     name, op, bad, allowed ? " [pendiente permitida]" : " [NUEVO FALLO]");
            gaps.push_back(b);
        } else ok++;
    }
    bool stale_allowlist = false;
    for (size_t i = 0; i < sizeof(allowlist) / sizeof(allowlist[0]); ++i) {
        if (!allow_seen[i]) {
            fprintf(stderr, "ALLOWLIST OBSOLETA: %s ya no presenta ramas sin modelar; elimina la excepcion.\n", allowlist[i]);
            stale_allowlist = true;
        }
    }
    printf("%d formas, %d cubiertas, %d con ramas sin modelar (%d inesperadas)\n",
           forms, ok, missing, unexpected);
    for (auto& g : gaps) printf("  SIN MODELAR: %s\n", g.c_str());
    return (unexpected || stale_allowlist) ? 1 : 0;
}
