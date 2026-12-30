#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
int ttt_android_run(const char* eboot_path, const char* game_directory, const char* recomp_table, const char* nids_table);
void ttt_android_request_stop(void);
int ttt_android_is_running(void);
uint32_t ttt_android_abi_version(void);
int ttt_sdl_main(int argc, char** argv);
#ifdef __cplusplus
}
#endif
