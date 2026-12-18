/*
 * Crash report for the PC build: on a fatal signal, writes the signal and a backtrace (function names; the build
 * is linked without PIE and with its symbols) to the terminal and to bt3_crash.txt in the current directory, then
 * lets the default action happen. So a crash someone else hits can be diagnosed from one file.
 */
#ifdef BT3_ANDROID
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
#else
#include <execinfo.h>
#endif
#include <fcntl.h>
#include <signal.h>
#include <string.h>
#include <unistd.h>

extern const char *Port_DataSummary(void); /* plat_verify.c */

static void put(int fd, const char *s) {
    if (write(fd, s, strlen(s)) < 0) {
    }
}


#ifdef BT3_ANDROID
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
#endif

static void on_crash(int sig) {
    void *frames[48];
    int n = backtrace(frames, 48), fd = open("bt3_crash.txt", O_WRONLY | O_CREAT | O_TRUNC, 0644), k;
    const char *name = sig == SIGSEGV ? "SIGSEGV (bad memory access)" : sig == SIGFPE ? "SIGFPE (arithmetic)" :
                       sig == SIGILL ? "SIGILL (bad instruction)" : sig == SIGBUS ? "SIGBUS" : "SIGABRT";

    for (k = 0; k < 2; k++) {
        int out = k == 0 ? 2 : fd;
        if (out < 0) {
            continue;
        }
        put(out, "bt3: crashed: ");
        put(out, name);
        if (Port_DataSummary()[0] != '\0') { /* (plat_verify.c: not the original disc's data) */
            put(out, "\n");
            put(out, Port_DataSummary());
        }
#ifdef BT3_ANDROID
        {
            char b[19];
            put(out, "\naddress ");
            hex_text(b, (uintptr_t)sFault);
            put(out, b);
            put(out, " window ");
            hex_text(b, PORT_WINDOW);
            put(out, b);
            put(out, "\nat ");
            {
                void *where[2] = {(void *)sPc, (void *)sLr};
                backtrace_symbols_fd(where, 2, out);
            }
        }
#endif
        put(out, "\nbacktrace (innermost first):\n");
        backtrace_symbols_fd(frames, n, out);
    }
    if (fd >= 0) {
        close(fd);
        put(2, "bt3: the same report is in bt3_crash.txt\n");
    }
    signal(sig, SIG_DFL);
    raise(sig);
}


#ifdef BT3_ANDROID
static void on_crash_info(int sig, siginfo_t *si, void *ctx) {
    ucontext_t *u = (ucontext_t *)ctx;
    sFault = si->si_addr;
    sPc = (uintptr_t)u->uc_mcontext.pc;
    sLr = (uintptr_t)u->uc_mcontext.regs[30];
    on_crash(sig);
}
#endif

__attribute__((constructor)) static void crash_init(void) {
    static const int sigs[] = {SIGSEGV, SIGFPE, SIGILL, SIGBUS, SIGABRT};
    unsigned i;

    for (i = 0; i < sizeof(sigs) / sizeof(sigs[0]); i++) {
#if defined(BT3_ANDROID)
        struct sigaction sa;
        memset(&sa, 0, sizeof(sa));
        sa.sa_sigaction = on_crash_info;
        sa.sa_flags = SA_SIGINFO;
        sigaction(sigs[i], &sa, NULL);
#else
        signal(sigs[i], on_crash);
#endif
    }
}
