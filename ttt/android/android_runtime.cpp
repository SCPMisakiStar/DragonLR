#include "android_runtime.h"
#include "vulkan_probe.h"
#include "psp.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <csignal>
#include <exception>
#include <filesystem>
#include <string>
#if defined(__ANDROID__)
#include <unistd.h>
#include <fcntl.h>
#include <dlfcn.h>
#include <ucontext.h>
#include <android/log.h>
#endif
#if defined(__ANDROID__)
extern int ttt_runtime_main(int argc, char** argv);
#endif
namespace { static std::atomic<bool> running{false};
static bool set_runtime_path(const char* key, const char* value) {
    if (!value || !*value) return true;
    if (setenv(key, value, 1) == 0) return true;
    std::fprintf(stderr, "TTT Android: no se pudo configurar %s\n", key); return false;
}
#if defined(__ANDROID__)
static bool configure_save_directory(const char* game_directory) {
    const char* configured = std::getenv("TTT_SAVE_DIR");
    if (configured && *configured) {
        std::printf("TTT Android: directorio de guardado personalizado: %s\n", configured);
        return true;
    }
    if (!game_directory || !*game_directory) {
        std::fprintf(stderr, "TTT Android: falta game_directory para configurar los guardados\n");
        return false;
    }
    std::error_code ec;
    const auto game = std::filesystem::u8path(game_directory);
    const auto save = game.parent_path() / "savedata";
    std::filesystem::create_directories(save, ec);
    if (ec) {
        std::fprintf(stderr, "TTT Android: no se pudo crear el directorio de guardado %s: %s\n",
                     save.u8string().c_str(), ec.message().c_str());
        return false;
    }
    const std::string path = save.u8string();
    if (setenv("TTT_SAVE_DIR", path.c_str(), 1) != 0) {
        std::fprintf(stderr, "TTT Android: no se pudo configurar TTT_SAVE_DIR=%s\n", path.c_str());
        return false;
    }
    std::printf("TTT Android: guardados persistentes en %s\n", path.c_str());
    return true;
}
#endif
}
extern "C" __attribute__((visibility("default")))
int ttt_android_run(const char* eboot_path, const char* game_directory, const char* recomp_table, const char* nids_table) {
#if !defined(__ANDROID__)
    (void)eboot_path; (void)game_directory; (void)recomp_table; (void)nids_table; return -1;
#else
    if (running.exchange(true)) return -2;
    psp_runtime_reset();
    if (!eboot_path || !*eboot_path || !set_runtime_path("TTT_GAME_DIR", game_directory) ||
        !set_runtime_path("TTT_RECOMP", recomp_table) || !set_runtime_path("TTT_NIDS", nids_table) ||
        !set_runtime_path("TTT_RENDER_DIAG", "1") || !configure_save_directory(game_directory)) { running.store(false); return -3; }
    std::printf("TTT Android: diagnostico de texturas/renderizado activado (TTT_RENDER_DIAG)\n");
    { const char* e = std::getenv("TTT_VK_PROBE"); if (!(e && *e == '0')) ttt_vulkan_probe(); }   // H0: log only, drawing is unchanged
    char program[] = "tttrecomp"; char* argv[] = {program, const_cast<char*>(eboot_path), nullptr};
    const int result = ttt_runtime_main(2, argv); running.store(false); return result;
#endif
}
extern "C" __attribute__((visibility("default"))) void ttt_android_request_stop(void) { psp_request_stop(); }
extern "C" __attribute__((visibility("default"))) int ttt_android_is_running(void) { return running.load() ? 1 : 0; }
extern "C" __attribute__((visibility("default"))) uint32_t ttt_android_abi_version(void) { return 1; }

// ---- Diagnostics: a log of its own for TTT (never mixed with the BT3 log) -----------------------------------------
// The launcher passes the log path; stdout/stderr of the engine go there, and fatal signals / uncaught C++ exceptions
// leave a note (signal, fault address, PC/LR relative to the library base so they can be symbolized offline).
#if defined(__ANDROID__)
namespace {
int g_log_fd = -1;
uintptr_t g_lib_base = 0;
void log_line(const char* text) {
    __android_log_write(ANDROID_LOG_INFO, "TTTRecomp", text);
    if (g_log_fd >= 0) { ssize_t r = write(g_log_fd, text, strlen(text)); (void)r; }
}
void on_fatal_signal(int sig, siginfo_t* info, void* ctx) {
    char buf[400];
    uintptr_t pc = 0, lr = 0, sp = 0;
#if defined(__aarch64__)
    ucontext_t* uc = static_cast<ucontext_t*>(ctx);
    pc = uc->uc_mcontext.pc; lr = uc->uc_mcontext.regs[30]; sp = uc->uc_mcontext.sp;
#else
    (void)ctx;
#endif
    snprintf(buf, sizeof(buf),
             "\n=== SENAL NATIVA %d code=%d addr=%p ===\nlib_base=0x%lx pc=0x%lx (lib+0x%lx) lr=0x%lx (lib+0x%lx) sp=0x%lx\n",
             sig, info ? info->si_code : 0, info ? info->si_addr : nullptr, (unsigned long)g_lib_base,
             (unsigned long)pc, (unsigned long)(pc - g_lib_base), (unsigned long)lr, (unsigned long)(lr - g_lib_base),
             (unsigned long)sp);
    log_line(buf);
    if (g_log_fd >= 0) fsync(g_log_fd);
    signal(sig, SIG_DFL);
    raise(sig);
}
void on_terminate() {
    std::exception_ptr e = std::current_exception();
    log_line("\n=== EXCEPCION C++ NO CAPTURADA ===\n");
    if (e) {
        try { std::rethrow_exception(e); }
        catch (const std::exception& ex) { log_line(ex.what()); log_line("\n"); }
        catch (...) { log_line("(tipo desconocido)\n"); }
    }
    if (g_log_fd >= 0) fsync(g_log_fd);
    std::abort();
}
void setup_diagnostics(const char* path) {
    Dl_info di;
    if (dladdr(reinterpret_cast<void*>(&setup_diagnostics), &di)) g_lib_base = reinterpret_cast<uintptr_t>(di.dli_fbase);
    if (path && *path) {
        g_log_fd = open(path, O_WRONLY | O_APPEND | O_CREAT, 0644);
        if (g_log_fd >= 0) { dup2(g_log_fd, 2); dup2(g_log_fd, 1); }   // everything the engine prints goes to the TTT log
    }
    setvbuf(stderr, nullptr, _IONBF, 0);
    struct sigaction sa; memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = on_fatal_signal; sa.sa_flags = SA_SIGINFO; sigemptyset(&sa.sa_mask);
    const int sigs[] = {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT, SIGTRAP};
    for (int sg : sigs) sigaction(sg, &sa, nullptr);
    std::set_terminate(on_terminate);
}
}  // namespace
#endif

// Entry point for SDLActivity (SDL3 dlopens this library and calls the named function on its "SDL main" thread).
// argv: [0]=program, [1]=EBOOT (decrypted ELF), [2]=game directory, [3]=recomp.txt, [4]=psp_nids.json, [5]=log file, [6..8]=display/touch settings.
extern "C" __attribute__((visibility("default")))
int ttt_sdl_main(int argc, char** argv) {
#if defined(__ANDROID__)
    setup_diagnostics(argc > 5 ? argv[5] : nullptr);
    char line[900];
    snprintf(line, sizeof(line), "[TTTRecomp] ttt_sdl_main: abi=%u eboot=%s dir=%s recomp=%s nids=%s\n", ttt_android_abi_version(),
             argc > 1 ? argv[1] : "(null)", argc > 2 ? argv[2] : "(null)", argc > 3 ? argv[3] : "(null)", argc > 4 ? argv[4] : "(null)");
    log_line(line);
#endif
    if (argc < 2) { std::fprintf(stderr, "TTT Android: faltan argumentos (EBOOT)\n"); return -4; }
    // Launcher settings: [6]=screen mode (stretch|fit), [7]=touch opacity 0..100 (0 = off), [8]=touch size 60..160 %, [9]=music volume 0..100.
    if (argc > 6 && argv[6] && *argv[6]) setenv("TTT_SCALE_MODE", argv[6], 1);
    if (argc > 7 && argv[7] && *argv[7]) setenv("TTT_TOUCH_ALPHA", argv[7], 1);
    if (argc > 8 && argv[8] && *argv[8]) setenv("TTT_TOUCH_SCALE", argv[8], 1);
    if (argc > 9 && argv[9] && *argv[9]) setenv("TTT_MUSIC_VOL", argv[9], 1);   // music volume 0..100
    if (argc > 11 && argv[11] && *argv[11]) setenv("TTT_GFX_API", argv[11], 1);   // "vulkan" | "gles" (default gles)
    if (argc > 12 && argv[12] && *argv[12]) setenv("TTT_LANGUAGE", argv[12], 1);   // "en" | "es" (empty = the game's own saved setting, English by default)
    if (argc > 13 && argv[13] && *argv[13]) setenv("TTT_PRESENT_FILTER", argv[13], 1);   // "auto" | "linear" | "nearest"
    if (argc > 5 && argv[5] && *argv[5]) {   // ttt_ajustes.cfg lives in the app's external files dir, the parent of logs_ttt/
        std::string lp = argv[5];
        for (int up = 0; up < 2; up++) { size_t sl = lp.find_last_of('/'); if (sl == std::string::npos) { lp.clear(); break; } lp.resize(sl); }
        if (!lp.empty()) setenv("TTT_AJUSTES_FILE", (lp + "/ttt_ajustes.cfg").c_str(), 1);
    }
    if (argc > 10 && argv[10] && *argv[10] == '1') setenv("TTT_JIT", "1", 1);   // experimental MIPS->ARM64 JIT (launcher setting)
    const int rc = ttt_android_run(argv[1], argc > 2 ? argv[2] : nullptr, argc > 3 ? argv[3] : nullptr, argc > 4 ? argv[4] : nullptr);
#if defined(__ANDROID__)
    snprintf(line, sizeof(line), "[TTTRecomp] el motor termino con codigo %d%s\n", rc,
             rc == -2 ? " (ya estaba en ejecucion)" : rc == -3 ? " (argumentos/rutas invalidos)" : "");
    log_line(line);
#endif
    return rc;
}
