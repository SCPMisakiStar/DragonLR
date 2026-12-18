#!/usr/bin/env bash
# Builds everything Gradle packages into the APK, on Linux, from the repository alone (no disc image):
#   libSDL3.so, libbt3.so (the game), libmain.so (loader and installer), bt3.dat, bt3.mem, SDL's Java sources.
# Needs: ANDROID_NDK_HOME, LLVM 20 (clang, opt, llc, llvm-config, its headers), lld, glslangValidator, cmake,
# ninja, python3 with the libclang module.
# Then: gradle -p port/android assembleRelease
set -euo pipefail
cd "$(dirname "$0")/../.."
ROOT=$PWD
NDK=${ANDROID_NDK_HOME:?set ANDROID_NDK_HOME}
TC=$NDK/toolchains/llvm/prebuilt/linux-x86_64
SDL_VERSION=3.4.12
SDL_SRC=$ROOT/port/build/android/SDL3-$SDL_VERSION
SDL_OUT=$ROOT/port/build/android/sdl3
APP=$ROOT/port/android/app
LIBS=$APP/src/main/jniLibs/arm64-v8a
SDL_PATCH=$ROOT/port/android/patches/sdl-$SDL_VERSION-bt3-vulkan.patch
# (named after the patch's contents: a changed patch builds SDL again)
SDL_GPU_MARKER=$SDL_OUT/.bt3-vulkan-gpu-$(sha256sum "$SDL_PATCH" | cut -c1-16)
mkdir -p port/build/android "$LIBS" "$APP/src/main/assets"

echo "== SDL $SDL_VERSION"
if [ ! -f "$SDL_OUT/lib/libSDL3.so" ] || [ ! -f "$SDL_GPU_MARKER" ]; then
    # Reconfigure SDL when upgrading from an APK whose SDL build had no SDL_GPU/Vulkan backend, or another patch.
    rm -rf port/build/android/sdl-build "$SDL_OUT" "$SDL_SRC"
    curl -fsSL -o port/build/android/sdl.tar.gz \
        "https://github.com/libsdl-org/SDL/releases/download/release-$SDL_VERSION/SDL3-$SDL_VERSION.tar.gz"
    tar -xzf port/build/android/sdl.tar.gz -C port/build/android
    patch -p1 --forward --fuzz=0 -d "$SDL_SRC" -i "$SDL_PATCH"
    cmake -S "$SDL_SRC" -B port/build/android/sdl-build -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" -DANDROID_ABI=arm64-v8a \
        -DANDROID_PLATFORM=android-29 -DCMAKE_INSTALL_PREFIX="$SDL_OUT" -DCMAKE_INSTALL_LIBDIR=lib \
        -DCMAKE_SHARED_LINKER_FLAGS=-Wl,-z,max-page-size=16384 \
        -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TESTS=OFF -DSDL_TEST_LIBRARY=OFF -DSDL_EXAMPLES=OFF \
        -DSDL_GPU=ON -DSDL_VULKAN=ON -DSDL_OPENGLES=ON
    cmake --build port/build/android/sdl-build
    cmake --install port/build/android/sdl-build
    touch "$SDL_GPU_MARKER"
fi
rm -rf "$APP/sdl-java"
cp -r "$SDL_SRC/android-project/app/src/main/java" "$APP/sdl-java"

echo "== the game (two isolated render variants)"
export BT3_CC=android64 BT3_SKELETON=1 BT3_TARGET=aarch64-linux-android29 BT3_SYSROOT=$TC/sysroot BT3_SDL3=$SDL_OUT
export BT3_LINKER=$TC/bin/aarch64-linux-android29-clang++ BT3_LLVM=${BT3_LLVM:-/usr/lib/llvm-20/bin}

copy_render_sources() {
    local variant="$1"
    local src="$ROOT/port/render/$variant"
    for file in gs_draw.c gs_draw.h gs_gpu.c gs_gl.c ui.cpp ui.h; do
        cp "$src/gs/$file" "$ROOT/port/src/gs/$file"
    done
    cp "$src/plat_stub.c" "$ROOT/port/src/plat_stub.c"
    cp "$src/plat_settings.c" "$ROOT/port/src/plat_settings.c"
    # Battle, camera, projection, effects, and native HUD code also differs between
    # the two implementations. Keep every changed battle source in the same variant.
    for file in battle.c btl_cam.c btl_char_mgr.c btl_input.c eft_a.c hud_a.c hud_c_b.c hud_e_b.c stg_a.c; do
        cp "$src/game/battle/$file" "$ROOT/src/battle/$file"
    done
}

build_render_variant() {
    local variant="$1"
    echo "== compiling render variant: $variant"
    copy_render_sources "$variant"
    # Object names are shared by the existing build scripts. Never let objects from the other
    # renderer variant leak into this link.
    rm -rf "$ROOT/port/build/obj_android64" "$ROOT/port/build/gen/src"
    if ! python3 port/tools/undefined.py > "port/build/compile_android_$variant.txt" 2>&1; then
        tail -40 "port/build/compile_android_$variant.txt"
        return 1
    fi
    tail -6 "port/build/compile_android_$variant.txt"
    if grep -q '^FAILED' "port/build/compile_android_$variant.txt"; then
        grep '^FAILED' "port/build/compile_android_$variant.txt" | head -60
        return 1
    fi
    python3 port/tools/link.py
    cp port/build/libbt3.so "port/build/libbt3_$variant.so"
    cp port/build/libbt3.so.map "port/build/libbt3_$variant.so.map"
    cp port/build/libbt3.so.dat "port/build/libbt3_$variant.dat"
    cp port/build/libbt3.so.mem "port/build/libbt3_$variant.mem"
}

# The CI workspace is disposable. Restore Alxcs sources even if either variant fails to compile.
trap 'copy_render_sources alxcs' EXIT
build_render_variant main
build_render_variant alxcs
copy_render_sources alxcs
trap - EXIT

echo "== loader (libmain.so)"
"$BT3_LINKER" -shared -fPIC -O2 -std=c++17 -DBT3_ANDROID=1 -Iport/setup -I"$SDL_OUT/include" \
    port/android/loader.cpp port/setup/native.cpp -L"$SDL_OUT/lib" -lSDL3 -llog -landroid -static-libstdc++ \
    -Wl,-z,max-page-size=16384 -Wl,--no-undefined -o "$LIBS/libmain.so"

cp "$SDL_OUT/lib/libSDL3.so" "$LIBS/"
rm -f "$LIBS/libbt3.so" "$APP/src/main/assets/bt3.dat" "$APP/src/main/assets/bt3.mem"
"$TC/bin/llvm-strip" --strip-debug -o "$LIBS/libbt3_main.so" port/build/libbt3_main.so
"$TC/bin/llvm-strip" --strip-debug -o "$LIBS/libbt3_alxcs.so" port/build/libbt3_alxcs.so
cp port/build/libbt3_main.dat "$APP/src/main/assets/bt3_main.dat"
cp port/build/libbt3_main.mem "$APP/src/main/assets/bt3_main.mem"
cp port/build/libbt3_alxcs.dat "$APP/src/main/assets/bt3_alxcs.dat"
cp port/build/libbt3_alxcs.mem "$APP/src/main/assets/bt3_alxcs.mem"
ls -l "$LIBS" "$APP/src/main/assets"
