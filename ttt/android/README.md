# Android NDK core target

This target cross-compiles the TTTRecomp MIPS interpreter, VFPU support, runtime
interpreter glue, and GLES 3.0 framebuffer presenter as an ARM64 Android static library.

Build with the Android NDK:
```sh
cmake -S ttt/android -B build/ttt-android-arm64 \
  -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-29 \
  -DCMAKE_BUILD_TYPE=Release
cmake --build build/ttt-android-arm64 --parallel
```

The GLES presenter expects a current GLES 3.0 context supplied by a future SDL3/Android platform layer. It preserves the source framebuffer aspect ratio but is not yet connected to the live PSP GE output.

The install package contains the static core, presenter headers, public headers, `recomp.txt` and
`psp_nids.json`. It does **not** contain an Android graphics/audio/input backend,
a launcher, EBOOT, ISO, generated game code or game assets. It is a build
milestone, not a playable Android engine and must not be presented as one.
