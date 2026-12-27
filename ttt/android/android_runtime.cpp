#include "android_runtime.h"
#include "psp.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#if defined(__ANDROID__)
extern int ttt_runtime_main(int argc, char** argv);
#endif
namespace { static std::atomic<bool> running{false};
static bool set_runtime_path(const char* key, const char* value) {
    if (!value || !*value) return true;
    if (setenv(key, value, 1) == 0) return true;
    std::fprintf(stderr, "TTT Android: no se pudo configurar %s\\n", key); return false;
} }
extern "C" __attribute__((visibility("default")))
int ttt_android_run(const char* eboot_path, const char* game_directory, const char* recomp_table, const char* nids_table) {
#if !defined(__ANDROID__)
    (void)eboot_path; (void)game_directory; (void)recomp_table; (void)nids_table; return -1;
#else
    if (running.exchange(true)) return -2;
    psp_runtime_reset();
    if (!eboot_path || !*eboot_path || !set_runtime_path("TTT_GAME_DIR", game_directory) ||
        !set_runtime_path("TTT_RECOMP", recomp_table) || !set_runtime_path("TTT_NIDS", nids_table)) { running.store(false); return -3; }
    char program[] = "tttrecomp"; char* argv[] = {program, const_cast<char*>(eboot_path), nullptr};
    const int result = ttt_runtime_main(2, argv); running.store(false); return result;
#endif
}
extern "C" __attribute__((visibility("default"))) void ttt_android_request_stop(void) { psp_request_stop(); }
extern "C" __attribute__((visibility("default"))) int ttt_android_is_running(void) { return running.load() ? 1 : 0; }
extern "C" __attribute__((visibility("default"))) uint32_t ttt_android_abi_version(void) { return 1; }
