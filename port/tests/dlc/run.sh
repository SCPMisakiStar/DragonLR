#!/usr/bin/env sh
set -eu
ROOT=$(CDPATH= cd -- "$(dirname "$0")/../../.." && pwd)
OUT=$(mktemp "${TMPDIR:-/tmp}/dlc-core-test.XXXXXX")
trap 'rm -f "$OUT"' EXIT HUP INT TERM
"${CC:-cc}" -std=c99 -D_XOPEN_SOURCE=700 -Wall -Wextra -Werror -I"$ROOT/port/include" \
    "$ROOT/port/src/dlc_core.c" "$ROOT/port/tests/dlc/test_dlc_core.c" -o "$OUT"
"$OUT"
