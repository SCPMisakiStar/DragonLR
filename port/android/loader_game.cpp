#include "loader_game.h"

#include <android/dlext.h>
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/mman.h>

void *Android_LoadGame(std::string &why) {

    const uint64_t kSize = 1ull << 32, kGameAt = 0x20000000ull, kGameMax = 0x40000000ull;
    for (uint64_t w = 0x2000000000ull; w < 0x7000000000ull; w += kSize) {
        void *p = mmap((void *)w, kSize, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        if (p != (void *)w) {
            if (p != MAP_FAILED) {
                munmap(p, kSize);
            }
            continue;
        }
        fprintf(stderr, "bt3: window at %p\n", p);
        android_dlextinfo info = {};
        info.flags = ANDROID_DLEXT_RESERVED_ADDRESS;
        info.reserved_addr = (void *)(w + kGameAt);
        info.reserved_size = (size_t)kGameMax;
        void *h = android_dlopen_ext("libbt3.so", RTLD_NOW, &info);
        if (h == NULL) {
            const char *e = dlerror();
            // Release the reservation before allocating the error message, so even
            // an allocation failure cannot leave the 4 GB address-space window mapped.
            munmap(p, kSize);
            why = std::string("No se pudo cargar el juego: ") + (e != NULL ? e : "?");
        }
        return h;
    }
    why = "No hay un espacio de memoria libre de 4 GB para el juego.";
    return NULL;

}
