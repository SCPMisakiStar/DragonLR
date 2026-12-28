#!/bin/sh
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../../.." && pwd)
OUT=$(mktemp)
trap 'rm -f "$OUT"' EXIT
cc -std=c99 -Wall -Wextra -Werror -fsanitize=address,undefined \
  -I"$ROOT/port/src/gs" \
  "$ROOT/port/tests/input_stick/test_input_stick.c" \
  "$ROOT/port/src/gs/gs_input_stick.c" -lm -o "$OUT"
"$OUT"
