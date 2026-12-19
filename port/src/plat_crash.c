/*
 * Crash report for the PC build: on a fatal signal, writes the signal and a backtrace (function names; the build
 * is linked without PIE and with its symbols) to the terminal and to bt3_crash.txt in the current directory, then
 * lets the default action happen. So a crash someone else hits can be diagnosed from one file.
 */
/* Android: no execinfo before API 33. The unwinder lists the frames; each is printed as library + offset (the
   offsets can be looked up in the unstripped library of the same build). */
#include <dlfcn.h>
#include <stdint.h>
#include <sys/ucontext.h>
#include <unwind.h>
#include "port_addr.h"
struct Frames { void **at; int n, max; };
static _Unwind_Reason_Code one_frame(struct _Unwind_Context *c, void *arg) {
    struct Frames *f = (struct Frames *)arg;
    uintptr_t pc = _Unwind_GetIP(c);
    if (pc != 0 && f->n < f->max) {
        f->at[f->n++] = (void *)pc;
    }
    return f->n < f->max ? _URC_NO_REASON : _URC_END_OF_STACK;
}
static int backtrace(void **at, int max) {
    struct Frames f = {at, 0, max};
    _Unwind_Backtrace(one_frame, &f);
    return f.n;
}
static void hex_text(char b[19], unsigned long long v) {
    int i;
    b[0] = '0';
    b[1] = 'x';
    for (i = 0; i < 16; i++) {
        b[2 + i] = "0123456789abcdef"[(v >> (60 - 4 * i)) & 15];
    }
    b[18] = '\0';
}
#include <fcntl.h>
#include <signal.h>
#include <string.h>
#include <unistd.h>
#include <sys/syscall.h>

extern const char *Port_DataSummary(void); /* plat_verify.c */

static void put(int fd, const char *s) {
    if (write(fd, s, strlen(s)) < 0) {
    }
}


static void backtrace_symbols_fd(void *const *at, int n, int fd) {
    int i;
    for (i = 0; i < n; i++) {
        Dl_info d;
        char b[19];
        const char *file = "?";
        uintptr_t offset = (uintptr_t)at[i];
        if (dladdr(at[i], &d) != 0 && d.dli_fname != NULL) {
            file = strrchr(d.dli_fname, '/') != NULL ? strrchr(d.dli_fname, '/') + 1 : d.dli_fname;
            offset -= (uintptr_t)d.dli_fbase;
        }
        hex_text(b, offset);
        put(fd, file);
        put(fd, " + ");
        put(fd, b);
        put(fd, "\n");
    }
}
static void *sFault;
static uintptr_t sPc, sLr;

static void put_hex_field(int fd, const char *label, unsigned long long value) {
    char b[19];
    put(fd, label);
    hex_text(b, value);
    put(fd, b);
    put(fd, "\n");
}

static void put_uint_field(int fd, const char *label, unsigned int value) {
    char b[11];
    int n = 0;
    put(fd, label);
    do {
        b[n++] = (char)('0' + value % 10u);
        value /= 10u;
    } while (value != 0u && n < (int)sizeof(b));
    while (n > 0) {
        char c[2] = {b[--n], '\0'};
        put(fd, c);
    }
    put(fd, "\n");
}

static void on_crash(int sig, siginfo_t *si, ucontext_t *u) {
    void *frames[48];
    int n = backtrace(frames, 48);
    const char *name = sig == SIGSEGV ? "SIGSEGV (bad memory access)" : sig == SIGFPE ? "SIGFPE (arithmetic)" :
                       sig == SIGILL ? "SIGILL (bad instruction)" : sig == SIGBUS ? "SIGBUS" : "SIGABRT";
    unsigned int tid = (unsigned int)syscall(__NR_gettid);

    /* stderr is redirected by the Android launcher to the active session log. */
    put(2, "\n=== NATIVE CRASH ===\nSignal: ");
    put(2, name);
    put(2, "\n");
    put_uint_field(2, "PID: ", (unsigned int)getpid());
    put_uint_field(2, "TID: ", tid);
    if (si != NULL) put_uint_field(2, "si_code: ", (unsigned int)si->si_code);
    put_hex_field(2, "si_addr: ", (uintptr_t)sFault);
    put_hex_field(2, "PORT_WINDOW: ", PORT_WINDOW);
    put_hex_field(2, "PC: ", sPc);
    put_hex_field(2, "LR: ", sLr);
#if defined(__aarch64__)
    if (u != NULL) {
        int i;
        for (i = 0; i < 8; ++i) {
            char label[5] = {'x', (char)('0' + i), ':', ' ', '\0'};
            put_hex_field(2, label, u->uc_mcontext.regs[i]);
        }
        put_hex_field(2, "FP(x29): ", u->uc_mcontext.regs[29]);
        put_hex_field(2, "SP: ", u->uc_mcontext.sp);
        put_hex_field(2, "PSTATE: ", u->uc_mcontext.pstate);
    }
#endif
    if (Port_DataSummary()[0] != '\0') {
        put(2, "\n=== DATA STATE ===\n");
        put(2, Port_DataSummary());
    }
    {
        void *where[2] = {(void *)sPc, (void *)sLr};
        put(2, "\n=== PC / LR ===\n");
        backtrace_symbols_fd(where, 2, 2);
    }
    put(2, "\n=== BACKTRACE (innermost first) ===\n");
    backtrace_symbols_fd(frames, n, 2);
    put(2, "=== END NATIVE CRASH ===\n");
    signal(sig, SIG_DFL);
    raise(sig);
}

static void on_crash_info(int sig, siginfo_t *si, void *ctx) {
    ucontext_t *u = (ucontext_t *)ctx;
    sFault = si != NULL ? si->si_addr : NULL;
    sPc = u != NULL ? (uintptr_t)u->uc_mcontext.pc : 0;
    sLr = u != NULL ? (uintptr_t)u->uc_mcontext.regs[30] : 0;
    on_crash(sig, si, u);
}

__attribute__((constructor)) static void crash_init(void) {
    static const int sigs[] = {SIGSEGV, SIGFPE, SIGILL, SIGBUS, SIGABRT};
    unsigned i;

    for (i = 0; i < sizeof(sigs) / sizeof(sigs[0]); i++) {
        struct sigaction sa;
        memset(&sa, 0, sizeof(sa));
        sa.sa_sigaction = on_crash_info;
        sa.sa_flags = SA_SIGINFO;
        sigaction(sigs[i], &sa, NULL);
    }
}
