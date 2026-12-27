# Android NDK core target

This target cross-compiles the TTTRecomp MIPS interpreter, VFPU support, runtime
interpreter glue, PSP boot/scheduler/hooks, Android SDL3 window/input/audio, and GLES 3.0 presentation as ARM64 Android static libraries.

Build with the Android NDK:
```sh
cmake -S ttt/android -B build/ttt-android-arm64 \
  -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-29 \
  -DCMAKE_BUILD_TYPE=Release
cmake --build build/ttt-android-arm64 --parallel
```

The Android build now fetches pinned SDL 3.4.12 and compiles the Android SDL3 window/input/audio layer with GLES 3.0 presentation. The PSP software GE implementation in `runtime/gpu/gpu.cpp` still contains desktop GL-specific code and is not yet included in the Android target; the full renderer and shared runtime package remain pending.

The install package contains the TTT runtime component archive, SDL3 static dependency, presenter headers, public headers, `recomp.txt` and
`psp_nids.json`. It does **not** contain an Android graphics/audio/input backend,
a launcher, EBOOT, ISO, generated game code or game assets. It is a build
milestone, not a playable Android engine and must not be presented as one.
