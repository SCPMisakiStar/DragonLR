// Android SDL entrypoint for the separately downloaded TTTRecomp runtime.
extern "C" int ttt_runtime_main(int argc, char** argv);

#if defined(__GNUC__)
#define TTT_EXPORT __attribute__((visibility("default")))
#else
#define TTT_EXPORT
#endif

extern "C" TTT_EXPORT int SDL_main(int argc, char** argv) {
    return ttt_runtime_main(argc, argv);
}

extern "C" TTT_EXPORT int ttt_android_runtime_abi_version() {
    return 1;
}
