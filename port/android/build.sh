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
SDL_PATCH=$ROOT/port/engines/bt3/android/native/patches/sdl-$SDL_VERSION-bt3-vulkan.patch
SDL_OCCLUSION_PATCH=$ROOT/port/engines/bt3/android/native/patches/sdl-$SDL_VERSION-bt3-occlusion.patch
# (named after the contents of both patches: a changed patch builds SDL again)
SDL_GPU_MARKER=$SDL_OUT/.bt3-vulkan-gpu-$(sha256sum "$SDL_PATCH" "$SDL_OCCLUSION_PATCH" | sha256sum | cut -c1-16)
mkdir -p port/build/android "$LIBS" "$APP/src/main/assets"

echo "== SDL $SDL_VERSION"
if [ ! -f "$SDL_OUT/lib/libSDL3.so" ] || [ ! -f "$SDL_GPU_MARKER" ]; then
    # Reconfigure SDL when upgrading from an APK whose SDL build had no SDL_GPU/Vulkan backend, or another patch.
    rm -rf port/build/android/sdl-build "$SDL_OUT" "$SDL_SRC"
    curl -fsSL -o port/build/android/sdl.tar.gz \
        "https://github.com/libsdl-org/SDL/releases/download/release-$SDL_VERSION/SDL3-$SDL_VERSION.tar.gz"
    # The archive is checked before it is unpacked: a changed or corrupted download must stop the build, not enter it.
    # (SHA-256 of SDL3-3.4.12.tar.gz as GitHub publishes it for the release asset; change it together with SDL_VERSION.)
    SDL_SHA256=f07b958a9ac5020fb7a44cadb957f658b2149c3c8abb4f63145fac9303249db7
    if [ "$(sha256sum port/build/android/sdl.tar.gz | cut -d' ' -f1)" != "$SDL_SHA256" ]; then
        echo "SDL $SDL_VERSION archive does not match the expected SHA-256" >&2
        sha256sum port/build/android/sdl.tar.gz >&2
        exit 1
    fi
    tar -xzf port/build/android/sdl.tar.gz -C port/build/android
    # Match exact source context instead of relying on upstream line numbers or patch fuzz.
    python3 port/tools/apply_sdl_patch.py --check "$SDL_SRC" "$SDL_PATCH"
    python3 port/tools/apply_sdl_patch.py --apply "$SDL_SRC" "$SDL_PATCH"
    python3 port/tools/apply_sdl_patch.py --check "$SDL_SRC" "$SDL_OCCLUSION_PATCH"
    python3 port/tools/apply_sdl_patch.py --apply "$SDL_SRC" "$SDL_OCCLUSION_PATCH"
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

echo "== the game (libbt3.so)"
export BT3_CC=android64 BT3_SKELETON=1 BT3_TARGET=aarch64-linux-android29 BT3_SYSROOT=$TC/sysroot BT3_SDL3=$SDL_OUT
export BT3_LINKER=$TC/bin/aarch64-linux-android29-clang++ BT3_LLVM=${BT3_LLVM:-/usr/lib/llvm-20/bin}
if ! python3 port/tools/undefined.py > port/build/compile_android.txt 2>&1; then tail -40 port/build/compile_android.txt; exit 1; fi
tail -6 port/build/compile_android.txt
if grep -q '^FAILED' port/build/compile_android.txt; then grep '^FAILED' port/build/compile_android.txt | head -60; exit 1; fi
python3 port/tools/link.py

echo "== loader (libmain.so)"
"$TC/bin/aarch64-linux-android29-clang" -c -fPIC -O2 -std=c11 -D_XOPEN_SOURCE=700 -Iinclude -Iport/include \
    port/src/plat_characters.c -o port/build/android/plat_characters_launcher.o

# The launcher owns the recipe-to-package builder and the isolated GLES3 showroom.
# It uses loose extracted pzs3usN files; it never calls into the live battle renderer.
ZW_OBJS=()
for source in \
    port/src/plat_pak_inspector.c \
    port/src/plat_zw_pak.c \
    port/src/plat_zw_compose.c \
    port/src/plat_zw_recipe.c \
    port/src/plat_zw_provider.c \
    port/src/plat_zw_runtime.c; do
    object="port/build/android/$(basename "${source%.c}")_launcher.o"
    "$TC/bin/aarch64-linux-android29-clang" -c -fPIC -O2 -std=c99 -D_XOPEN_SOURCE=700 \
        -Iinclude -Iport/include -Iport/setup "$source" -o "$object"
    ZW_OBJS+=("$object")
done

"$BT3_LINKER" -shared -fPIC -O2 -std=c++17 -DBT3_ANDROID=1 -Iinclude -Iport/setup -Iport/include -I"$SDL_OUT/include" \
    port/engines/bt3/android/native/loader.cpp port/engines/bt3/android/native/loader_game.cpp port/engines/bt3/android/native/loader_input.cpp port/engines/bt3/android/native/loader_api.cpp port/engines/bt3/android/native/loader_installer.cpp port/engines/bt3/android/native/loader_device_info.cpp \
    port/engines/bt3/android/native/zwarriors_preview_bridge.cpp \
    port/engines/bt3/android/native/studio_preview_jni.cpp \
    port/engines/bt3/android/native/studio_preview_stubs.cpp \
    port/setup/native.cpp port/build/android/plat_characters_launcher.o "${ZW_OBJS[@]}" \
    -L"$SDL_OUT/lib" -lSDL3 -lGLESv3 -llog -landroid -lm -static-libstdc++ \
    -Wl,-z,max-page-size=16384 -Wl,--no-undefined -o "$LIBS/libmain.so"

cp "$SDL_OUT/lib/libSDL3.so" "$LIBS/"
"$TC/bin/llvm-strip" --strip-debug -o "$LIBS/libbt3.so" port/build/libbt3.so
cp port/build/libbt3.so.dat "$APP/src/main/assets/bt3.dat"
cp port/build/libbt3.so.mem "$APP/src/main/assets/bt3.mem"
# The engine's TrueType fonts (menu_text.c reads fonts/ in the app folder: the loader copies these there at start)
rm -rf "$APP/src/main/assets/engine_fonts"
cp -r port/third_party/fonts "$APP/src/main/assets/engine_fonts"
# Bundled menu-label and port text catalogs; the Android loader installs them only when absent.
rm -rf "$APP/src/main/assets/engine_translations"
cp -r port/translations "$APP/src/main/assets/engine_translations"
# Only the four controller-button illustrations used by the multiplayer help panel.
# Lossless WebP keeps alpha and moves the Android APK assets below the original PNG size.
if ! python3 -c 'from PIL import Image' >/dev/null 2>&1; then
    python3 -m pip install --user Pillow==11.3.0
fi
python3 port/tools/compress_tbo_webp.py
rm -rf "$APP/src/main/assets/engine_tbo"
mkdir -p "$APP/src/main/assets/engine_tbo/ui"
for art in btn_triangle.webp btn_square.webp btn_circle.webp btn_cross.webp; do
    cp "port/build/android/tbo_webp/$art" "$APP/src/main/assets/engine_tbo/ui/$art"
done
ls -l "$LIBS" "$APP/src/main/assets"
