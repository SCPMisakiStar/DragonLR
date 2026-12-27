# Android NDK core target

This target cross-compiles the TTTRecomp MIPS interpreter, VFPU support, runtime
interpreter glue, PSP boot/scheduler/hooks, software GE, Android SDL3 window/input/audio, and GLES 3.0 presentation as ARM64 Android static libraries.

Build with the Android NDK:
```sh
cmake -S ttt/android -B build/ttt-android-arm64 \
  -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-29 \
  -DCMAKE_BUILD_TYPE=Release
cmake --build build/ttt-android-arm64 --parallel
```

The Android build now fetches the pinned SDL 3.4.12 source release and compiles the SDL3 Android window backend from `runtime/ui/window.cpp`. The backend creates an ES 3.0 context, handles SDL window/events, reads gamepad input, maps two-thumb touchscreen zones to PSP controls, converts the software canvas to RGBA8, and presents it through the GLES presenter with aspect-preserving letterboxing. The presenter is connected to the Android window backend, but the current interpreter-only target does not yet execute the complete game boot path or feed it a verified live GE frame.

The install package contains the TTT runtime component archive, SDL3 static dependency, presenter headers, public headers, `recomp.txt` and
`psp_nids.json`. It does **not** contain an Android graphics/audio/input backend,
a launcher, EBOOT, ISO, generated game code or game assets. It is a build
milestone, not a playable Android engine and must not be presented as one.
