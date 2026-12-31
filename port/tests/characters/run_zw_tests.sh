#!/usr/bin/env sh
set -eu
ROOT=$(CDPATH= cd -- "$(dirname "$0")/../../.." && pwd)
OUT=$(mktemp -d "${TMPDIR:-/tmp}/zw-tests.XXXXXX")
trap 'rm -rf "$OUT"' EXIT HUP INT TERM
CC="${CC:-cc}"
CFLAGS="-std=c99 -D_XOPEN_SOURCE=700 -Wall -Wextra -I$ROOT/port/include"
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
echo "Z Warriors parser and composer tests passed."
