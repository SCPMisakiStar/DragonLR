#include "psp.h"
#include "perf.h"
#include "patches/all.h"
#include "boot/elf_validate.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <csetjmp>
#include <ctime>
#include <thread>
#include <chrono>
#include <atomic>
#include <csignal>
#ifdef __linux__
#include <execinfo.h>
#endif

// boot probe: runs module_start and records which imports are requested and in what order

static uint32_t GP = 0;
static uint32_t STACK_SIZE = 0x0A000000u;
static uint32_t brk_free = 0x08C00000u;
static const uint32_t VOL_LO = 0x0E000000u, VOL_HI = 0x0F400000u;   // the game's part of the volatile zone (20 MB): the reserve goes on above it
static jmp_buf exit_jmp;
static int last_hle = -1;
static long total_hle = 0;
static long order_n = 0;
static int order[256];

struct Block { uint32_t dir, size_b; };
static Block blocks[512];
static int n_blocks = 0;



uint32_t psp_imp_begin = 0, psp_imp_end = 0;   // tabla de importaciones del modulo (para el interprete)
bool psp_interp_init(const char* recomp_path, const char* nids_path, uint32_t imp_begin, uint32_t imp_end);

static bool load_elf(const char* file_path, uint32_t* gp_out) {
    if (!file_path || !*file_path || !psp_mem) return false;
    FILE* f = fopen(file_path, "rb");
    if (!f) { fprintf(stderr, "ELF: no se puede abrir %s\\n", file_path); return false; }
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return false; }
    const long file_size = ftell(f);
    if (file_size < 52 || file_size > (512L << 20) || fseek(f, 0, SEEK_SET) != 0) {
        fprintf(stderr, "ELF: tamano no valido (%ld bytes)\\n", file_size);
        fclose(f);
        return false;
    }
    const size_t n = (size_t)file_size;
    uint8_t* d = (uint8_t*)malloc(n);
    if (!d) { fclose(f); return false; }
    const bool read_ok = fread(d, 1, n, f) == n;
    fclose(f);
    if (!read_ok) { free(d); return false; }

    auto reject = [&](const char* why) {
        fprintf(stderr, "ELF: %s\\n", why);
        free(d);
        return false;
    };
    ttt_elf::ImageInfo info;
    const char* why = nullptr;
    if (!ttt_elf::validate(d, n, psp_mem_mask, &info, &why))
        return reject(why ? why : "imagen ELF invalida");

    // Validate the complete image before touching guest RAM: malformed later
    // segments must not leave a partially loaded executable behind.
    for (uint32_t i = 0; i < info.phnum; ++i) {
        const uint8_t* ph = d + info.phoff + (size_t)32u * i;
        if (ttt_elf::read32(ph) != 1u) continue;
        const uint32_t off = ttt_elf::read32(ph + 4);
        const uint32_t va = ttt_elf::read32(ph + 8);
        const uint32_t filesz = ttt_elf::read32(ph + 16);
        const uint32_t memsz = ttt_elf::read32(ph + 20);
        const uint32_t dst = va & psp_mem_mask;
        memcpy(psp_mem + dst, d + off, filesz);
        if (memsz > filesz) memset(psp_mem + dst + filesz, 0, memsz - filesz);
    }

    psp_imp_begin = info.import_begin;
    psp_imp_end = info.import_end;
    if (gp_out) *gp_out = info.gp;
    free(d);
    return true;
}
#include <map>
static std::map<uint32_t, uint32_t> pa_free, pa_used;
static uint32_t pa_total = 0;
static bool pa_in = false, pa_soft = false;
void (*psp_on_low)() = nullptr;   // port caches that can be dropped (select menu textures) before the game runs out
static void pa_trim();
// a block for good out of the port pool's free runs (the pool sits under later blocks and cannot always shrink)
static uint32_t pa_take(uint32_t n, uint32_t align) {
    for (auto it = pa_free.begin(); it != pa_free.end(); ++it) {
        uint32_t b = it->first, len = it->second, a = (b + align - 1) & ~(align - 1);
        if (a + n > b + len) continue;
        pa_free.erase(it);
        if (a > b) pa_free[b] = a - b;
        if (a + n < b + len) pa_free[a + n] = b + len - (a + n);
        return a;
    }
    return 0;
}
static uint32_t reserve_mem(uint32_t size_b, uint32_t align) {
    if (align < 64) align = 64;
    uint32_t n = (size_b + 63) & ~63u, d = (brk_free + align - 1) & ~(align - 1);
    auto over = [&](uint32_t x) { return x + n > VOL_LO && x < VOL_HI; };
    if (over(d) && !pa_in) {   // no room under the volatile zone: droppable caches first, then the pool's free runs
        static int logs = 0;
        if (psp_on_low) psp_on_low();
        pa_trim();
        d = (brk_free + align - 1) & ~(align - 1);
        uint32_t p = over(d) ? pa_take(n, align) : 0;
        if (logs++ < 30) { printf("memoria: bloque de %u KB sin sitio bajo 0x0E000000 (tope 0x%08X): %s\n", size_b / 1024, brk_free, p ? "servido del fondo del port" : over(d) ? "va sobre la zona volatil del juego" : "servido tras liberar"); fflush(stdout); }
        if (p) {
            if (n_blocks < 512) { blocks[n_blocks].dir = p; blocks[n_blocks].size_b = size_b; n_blocks++; }
            return p;
        }
    }
    if (over(d)) {
        d = (VOL_HI + align - 1) & ~(align - 1);
        static bool told = false;
        if (!told) { told = true; printf("memoria: reserva llena bajo 0x0E000000 (tope 0x%08X), sigue en 0x%08X\n", brk_free, d); }
    }
    brk_free = d + n;
    if (brk_free > 0x10000000u) printf("aviso: la memoria del port pasa de 0x10000000 (baja TTT_HEAP_KB)\n");
    if (n_blocks < 512) { blocks[n_blocks].dir = d; blocks[n_blocks].size_b = size_b; n_blocks++; }
    return d;
}

// the free run of the port pool that ends at the top goes back to the game's reserve
static void pa_trim() {
    if (pa_free.empty()) return;
    auto pv = std::prev(pa_free.end());
    if (pv->first + pv->second != brk_free) return;
    brk_free = pv->first; pa_free.erase(pv);
    while (n_blocks > 0 && blocks[n_blocks - 1].dir >= brk_free) n_blocks--;
}
// port reserve: grows from the game's blocks up to the volatile zone (0x0E000000)
uint32_t psp_reserve_left() {
    uint32_t hi = brk_free > VOL_HI ? brk_free : VOL_HI;
    return (brk_free < VOL_LO ? VOL_LO - brk_free : 0) + (hi < 0x10000000u ? 0x10000000u - hi : 0);
}
uint32_t psp_reserve(uint32_t n) {
    static int logs = 0;
    pa_trim();
    if (n > psp_reserve_left() && pa_in && logs++ < 20) { printf("memoria: el fondo del port pide %u KB con solo %u KB libres (tope 0x%08X)\n", n / 1024, psp_reserve_left() / 1024, brk_free); fflush(stdout); }
    uint32_t rb = brk_free + n + 128 > VOL_LO && brk_free < VOL_HI ? VOL_HI : brk_free;
    if ((uint64_t)rb + n + 128 > 0x10000000ull) { printf("memoria: reserva de %u KB imposible, no se da\n", n / 1024); fflush(stdout); return 0; }
    uint32_t d = reserve_mem(n, 64); memset(psp_p(d), 0, n); return d;
}
uint32_t psp_alloc(uint32_t n) {
    n = (n + 63) & ~63u;
    bool low = false;
    for (int pass = 0; pass < 3; pass++) {
        for (auto it = pa_free.begin(); it != pa_free.end(); ++it) {
            if (it->second < n) continue;
            uint32_t a = it->first, left = it->second - n;
            pa_free.erase(it);
            if (left) pa_free[a + n] = left;
            pa_used[a] = n; pa_total += n;
            memset(psp_p(a), 0, n);
            return a;
        }
        if (!low && n > psp_reserve_left() && psp_on_low) { low = true; psp_on_low(); pa_trim(); continue; }   // droppable caches go before the pool grows past the limit
        if (pa_soft && n > psp_reserve_left()) return 0;
        uint32_t chunk = n > 0x400000u ? n : 0x400000u;
        if (chunk > psp_reserve_left()) chunk = n;
        pa_in = true;
        uint32_t r = psp_reserve(chunk);
        pa_in = false;
        if (!r) return 0;
        auto pv = pa_free.empty() ? pa_free.end() : std::prev(pa_free.end());
        if (pv != pa_free.end() && pv->first + pv->second == r) pv->second += chunk; else pa_free[r] = chunk;   // chunks are contiguous: one free run
    }
    return 0;
}
// as psp_alloc, but 0 instead of growing past the limit (a cache can wait)
uint32_t psp_alloc_try(uint32_t n) { pa_soft = true; uint32_t r = psp_alloc(n); pa_soft = false; return r; }
void psp_gpu_tex_forget(uint32_t a, uint32_t n);
void psp_free(uint32_t a) {
    auto it = pa_used.find(a);
    if (it == pa_used.end()) return;
    uint32_t b = a, n = it->second;
    psp_gpu_tex_forget(a, n);
    pa_total -= n; pa_used.erase(it);
    auto nx = pa_free.find(b + n);
    if (nx != pa_free.end()) { n += nx->second; pa_free.erase(nx); }
    auto pv = pa_free.lower_bound(b);
    if (pv != pa_free.begin()) { --pv; if (pv->first + pv->second == b) { b = pv->first; n += pv->second; pa_free.erase(pv); } }
    pa_free[b] = n;
}
uint32_t psp_alloc_used() { return pa_total; }
uint32_t psp_alloc_free() { uint32_t t = 0; for (auto& e : pa_free) t += e.second; return t; }
// the game heap arena (the partition block whose size is the KB word 0x08A785D0)
bool psp_heap_arena(uint32_t* a, uint32_t* e) {
    uint32_t want = psp_l32(0x08A785D0u) * 1024u;
    for (int i = 0; i < n_blocks; i++) if (blocks[i].size_b == want) { *a = blocks[i].dir; *e = blocks[i].dir + blocks[i].size_b; return true; }
    return false;
}

