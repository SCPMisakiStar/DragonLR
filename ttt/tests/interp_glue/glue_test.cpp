#include "psp.h"
#include "cpu/interp.h"
#include <cstdio>
#include <cstdlib>
uint8_t* psp_mem; uint32_t psp_mem_mask = 0x0FFFFFFF;
bool psp_interp_active = false;
bool psp_interp_init(const char*, const char*, uint32_t, uint32_t);
extern uint32_t GAME_CONV60[]; extern int GAME_CONV60_N; extern const char* GAME_FREE_CLASSES; extern int GAME_LEGACY_ENV_N;
void psp_fault(const char*, uint32_t) {}
int main() {
    psp_mem = (uint8_t*)calloc(0x10000000, 1);
    // tabla de importaciones sintetica: libreria "sceCtrl", 2 funciones
    uint32_t A = 0x08900000, NAME = 0x08900100, NIDS = 0x08900200, STUB = 0x08900300;
    psp_s32(A, NAME); psp_s16(A + 4, 1); psp_s16(A + 6, 0); psp_s8(A + 8, 5); psp_s8(A + 9, 0); psp_s16(A + 10, 2);
    psp_s32(A + 12, NIDS); psp_s32(A + 16, STUB);
    const char* nm = "sceCtrl"; for (int i = 0; nm[i]; i++) psp_s8(NAME + i, nm[i]);
    psp_s32(NIDS, 0x1F803938); psp_s32(NIDS + 4, 0xDEADBEEF);
    if (!psp_mem) return 1;
    const char* recomp = getenv("TTT_RECOMP");
    const char* nids = getenv("TTT_NIDS");
    // El cargador debe rechazar tablas truncadas y punteros de NID que cruzan el fin de RAM.
    psp_s32(A + 12, 0x0FFFFFFCu);
    if (psp_interp_init(recomp, nids, A, A + 20)) return 2;
    psp_s32(A + 12, NIDS);
    if (psp_interp_init(recomp, nids, A, A + 16)) return 3;
    if (!psp_interp_init(recomp, nids, A, A + 20)) return 1;
    printf("imports %d: %s %s stub %08x | %s '%s' stub %08x\n", IMPORTS_N, IMPORTS[0].lib, IMPORTS[0].nombre, IMPORTS[0].stub, IMPORTS[1].lib, IMPORTS[1].nombre, IMPORTS[1].stub);
    int h = 0, w = 0, hv = 0, pr = 0, af = 0, ow = 0;
    for (uint32_t a = 0x08800000; a < 0x0A000000; a += 4) { uint8_t f = interp_flags(a); h += !!(f & IF_HOOK); w += !!(f & IF_WRAP); hv += !!(f & IF_HALF); pr += !!(f & IF_PROBE); af += !!(f & IF_AFTER); ow += !!(f & IF_OVLWRAP); }
    printf("hooks %d wrappers %d halves %d probes %d after %d ovl %d conv60 %d free '%s' legacy %d\n", h, w, hv, pr, af, ow, GAME_CONV60_N, GAME_FREE_CLASSES, GAME_LEGACY_ENV_N);
}
bool psp_fn_census = false; bool psp_st_on = false;
void psp_fn_count_slow(uint32_t, uint32_t) {}
uint32_t psp_st_slow(int, uint32_t, uint32_t, uint32_t v) { return v; }
void psp_syscall(Ctx&, uint32_t) {} void psp_break(Ctx&, uint32_t) {}
uint32_t psp_half(uint32_t, uint32_t, uint32_t v) { return v; }
void psp_vfpu(Ctx&, uint32_t, uint32_t) {} void psp_after(uint32_t, Ctx&) {} void psp_probe(uint32_t, Ctx&) {}
bool psp_vfpu_cc(Ctx&, int) { return false; } void psp_hook(uint32_t, Ctx&) {} void psp_wrap(uint32_t, Ctx&, void (*)(Ctx&)) {}
void psp_call(Ctx&, uint32_t) {} void psp_jump(Ctx&, uint32_t) {}
