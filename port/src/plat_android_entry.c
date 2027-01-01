/* Android game-thread entry point. Memory mapping and fixed-address ownership remain in plat_mem.c. */
#include "port_host.h"
#include "port_thread.h"
#include "port_addr.h"
#include "plat_characters.h"
#include "plat_zw_provider.h"
#include "plat_device.h"
#include "gs/gs_texpack.h"
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#define STACK_BASE 0x02000000u
#define STACK_SIZE 0x01000000u

struct Fix { uint32_t *slot; const void *target; };
extern const struct Fix __start_bt3_fix[] __attribute__((visibility("hidden")));
extern const struct Fix __stop_bt3_fix[] __attribute__((visibility("hidden")));

extern void *Port_AndroidMapAt(uint32_t addr, uint32_t size);
extern void Port_MemorySetGameStackTop(uint8_t *top);
extern const char *volatile gPortStage;
extern int main(int argc, char **argv);

PORT_HOST static int sArgc = 0, sResult = 0;
PORT_HOST static char **sArgv = NULL;
/* Keep the bounded Z Warriors mod registry alive for the native creator runtime.
   Missing/invalid user folders never prevent the vanilla game from starting. */
static PortZwProviderFilesystem sZwProviderFilesystem;
static PortZwProviderRegistry sZwProviderRegistry;

/* fn() with the stack pointer at top (gs/state.c: the copy back of a saved state). */
__asm__(".text\n.globl Port_CallOnStack\n.hidden Port_CallOnStack\n.p2align 2\nPort_CallOnStack:\n"
        "    stp x29, x30, [sp, #-16]!\n    mov x29, sp\n    mov sp, x1\n    blr x0\n"
        "    mov sp, x29\n    ldp x29, x30, [sp], #16\n    ret\n");

/* Apply the loader's conservative device budget before the game can request replacement textures.
   This only bounds the reclaimable decoded CPU cache; it does not resize the game's fixed-address
   arena, alter GPU resources, or change texture-pack formats. */
static void apply_android_memory_budget(void) {
    PortDeviceInfo info;
    PortMemoryBudget budget;
    if (Port_DeviceInfoGet(&info) && Port_MemoryBudgetGet(&info, &budget) &&
            budget.cache_bytes != 0 && budget.cache_bytes <= (uint64_t)SIZE_MAX) {
        TexPack_SetBudget((size_t)budget.cache_bytes);
    }
}

static void *game_thread(void *arg) {
    Port_ThreadName("bt3-game");
    (void)arg;
    Port_MemorySetGameStackTop((uint8_t *)__builtin_frame_address(0));
    apply_android_memory_budget();

    /* loader.cpp establishes BT3_MODS before entering the game. Scan custom-character
       package metadata once on the game thread, outside battle loading and before main()
       can start gameplay work. Resource reads remain explicit and caller-owned. */
    PortCharacters_Init();
    if (PortZwProvider_InitSharedRegistry(&sZwProviderFilesystem, &sZwProviderRegistry)) {
        fprintf(stderr, "z-warriors: %u shared mod folders registered from BT3_MODS\\n",
                (unsigned)sZwProviderRegistry.count);
    } else {
        fprintf(stderr, "z-warriors: shared mod registry unavailable; vanilla startup continues\\n");
    }

    sResult = main(sArgc, sArgv);
    return NULL;
}

/* Closing the game calls exit() from the game's thread while the system's audio client (AAudio) still has a callback
   thread of its own: exit() then runs the destructors of the system libraries and that thread locks a mutex that
   is already destroyed (SIGABRT "pthread_mutex_lock called on a destroyed mutex", seen on several phones).
   Registered first, this runs after the game's own exit handlers and before the system libraries' ones, and ends
   the process without them. */
static void android_fast_exit(void) {
    fflush(NULL);
    _exit(0);
}

__attribute__((visibility("default"))) int Port_AndroidMain(int argc, char **argv) {
    const struct Fix *f;
    pthread_attr_t attr;
    pthread_t th;
    void *stack;
    int createResult;

    if ((PORT_WINDOW & 0xFFFFFFFFu) != 0) {
        fprintf(stderr, "bt3: the library was not loaded at the address it needs (window at %p)\n", (void *)PORT_WINDOW);
        return 4;
    }
    for (f = __start_bt3_fix; f < __stop_bt3_fix; f++) {
        *f->slot = (uint32_t)(uintptr_t)f->target;
    }
    atexit(android_fast_exit);
    sArgc = argc;
    sArgv = argv;
    stack = Port_AndroidMapAt(STACK_BASE, STACK_SIZE);
    if (stack == NULL || pthread_attr_init(&attr) != 0) {
        fprintf(stderr, "bt3: no room for the game's stack\n");
        return 2;
    }
    if (pthread_attr_setstack(&attr, stack, STACK_SIZE) != 0) {
        pthread_attr_destroy(&attr);
        fprintf(stderr, "bt3: no room for the game's stack\n");
        return 2;
    }
    gPortStage = "the game is running (on its stack in the window)";
    createResult = pthread_create(&th, &attr, game_thread, NULL);
    pthread_attr_destroy(&attr);
    if (createResult != 0) {
        fprintf(stderr, "bt3: cannot start the game thread\n");
        return 2;
    }
    pthread_join(th, NULL);
    return sResult;
}

