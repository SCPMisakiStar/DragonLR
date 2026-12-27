// Mock minimo del runtime para probar interp.cpp frente al C++ del emisor
#include "psp.h"
#include "cpu/vfpu_exec.h"
#include "cpu/interp.h"
#include <cstdio>
#include <cstdlib>
uint8_t* psp_mem; uint32_t psp_mem_mask = 0x0FFFFFFF;
bool psp_st_on = false; bool psp_fn_census = false; bool psp_cov_on=false;
std::atomic<int> watchdog_pause;
void psp_fn_count_slow(uint32_t, uint32_t) {}
uint32_t psp_st_slow(int, uint32_t, uint32_t, uint32_t v) { return v; }
void psp_vfpu(Ctx&, uint32_t pc, uint32_t w) { fprintf(stderr, "vfpu no soportado en el mock 0x%08x %08x\n", pc, w); exit(3); }
bool psp_vfpu_cc(Ctx&, int) { return false; }
void psp_fault(const char* w, uint32_t v) { fprintf(stderr, "fault %s %08x\n", w, v); exit(4); }
void psp_syscall(Ctx&, uint32_t) {}
void psp_break(Ctx&, uint32_t) {}
void psp_hook(uint32_t, Ctx&) {}
void psp_wrap(uint32_t, Ctx& c, void (*o)(Ctx&)) { o(c); }
void psp_probe(uint32_t, Ctx&) {}
void psp_after(uint32_t, Ctx&) {}
void psp_sp_bad(uint32_t, uint32_t, Ctx&) {}
uint32_t psp_half(uint32_t, uint32_t, uint32_t v) { return v; }
void psp_hle(Ctx& c, int id) { c.r[2] = 0x1000 + id; c.r[3] = c.r[4] ^ 0x55; }
// la llamada a subfuncion: f_xxxx del emisor o el interprete segun el modo
extern void (*test_callee)(Ctx&, uint32_t);
void psp_call(Ctx& c, uint32_t d) { test_callee(c, d); }
void psp_jump(Ctx& c, uint32_t d) { test_callee(c, d); }
