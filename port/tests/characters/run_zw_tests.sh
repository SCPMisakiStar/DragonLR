#!/usr/bin/env sh
set -eu
ROOT=$(CDPATH= cd -- "$(dirname "$0")/../../.." && pwd)
OUT=$(mktemp -d "${TMPDIR:-/tmp}/zw-tests.XXXXXX")
trap 'rm -rf "$OUT"' EXIT HUP INT TERM
CC="${CC:-cc}"
CFLAGS="-std=c99 -D_XOPEN_SOURCE=700 -Wall -Wextra -I$ROOT/include -I$ROOT/port/include"
"$CC" $CFLAGS \
    "$ROOT/port/src/plat_pak_inspector.c" \
    "$ROOT/port/src/plat_zw_pak.c" \
    "$ROOT/port/tests/characters/test_zw_pak.c" \
    -lm -o "$OUT/test_zw_pak"
"$OUT/test_zw_pak"
"$CC" $CFLAGS \
    "$ROOT/port/src/plat_pak_inspector.c" \
    "$ROOT/port/src/plat_zw_pak.c" \
    "$ROOT/port/src/plat_zw_compose.c" \
    "$ROOT/port/tests/characters/test_zw_compose.c" \
    -lm -o "$OUT/test_zw_compose"
"$OUT/test_zw_compose"
"$CC" $CFLAGS \
    "$ROOT/port/tests/characters/test_character_decode.c" \
    "$ROOT/port/src/plat_character_decode.c" \
    -o "$OUT/test_character_decode"
"$OUT/test_character_decode"
"$CC" $CFLAGS \
    "$ROOT/port/tests/characters/test_character_loader.c" \
    "$ROOT/port/src/plat_character_loader.c" \
    "$ROOT/port/src/plat_character_decode.c" \
    -o "$OUT/test_character_loader"
"$OUT/test_character_loader"
"$CC" $CFLAGS \
    "$ROOT/port/tests/characters/test_character_identity.c" \
    "$ROOT/port/src/plat_characters.c" \
    -o "$OUT/test_character_identity"
"$OUT/test_character_identity"
"$CC" $CFLAGS \
    "$ROOT/port/src/plat_characters.c" \
    "$ROOT/port/src/plat_character_loader.c" \
    "$ROOT/port/src/plat_character_decode.c" \
    "$ROOT/port/src/plat_character_runtime.c" \
    "$ROOT/port/tests/characters/test_character_runtime.c" \
    -o "$OUT/test_character_runtime"
"$OUT/test_character_runtime"
"$CC" $CFLAGS \
    "$ROOT/port/src/plat_pak_inspector.c" \
    "$ROOT/port/src/plat_zw_recipe.c" \
    "$ROOT/port/src/plat_zw_provider.c" \
    "$ROOT/port/tests/characters/test_zw_recipe.c" \
    -o "$OUT/test_zw_recipe"
"$OUT/test_zw_recipe"
"$CC" $CFLAGS \
    "$ROOT/port/src/plat_pak_inspector.c" \
    "$ROOT/port/src/plat_zw_pak.c" \
    "$ROOT/port/src/plat_zw_compose.c" \
    "$ROOT/port/src/plat_zw_recipe.c" \
    "$ROOT/port/src/plat_zw_provider.c" \
    "$ROOT/port/src/plat_characters.c" \
    "$ROOT/port/src/plat_zw_runtime.c" \
    "$ROOT/port/tests/characters/test_zw_runtime.c" \
    -lm -o "$OUT/test_zw_runtime"
"$OUT/test_zw_runtime"
CXX="${CXX:-c++}"
"$CXX" -std=c++17 -I"$ROOT/port/include" -c \
    "$ROOT/port/tests/characters/test_zw_cpp_link.cpp" -o "$OUT/test_zw_cpp_link.o"
nm -u "$OUT/test_zw_cpp_link.o" | grep -q 'PortZwRuntime_InstallRecipePackageFromAndroidEx'
nm -u "$OUT/test_zw_cpp_link.o" | grep -q 'PortZwProvider_ResolveResource'
echo "Z Warriors parser, composer, decoder, loader, optional resources, filesystem provider, AFS loading, package install/update, preview IDs, and JNI C ABI passed."
