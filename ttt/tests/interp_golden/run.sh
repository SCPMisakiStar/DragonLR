#!/bin/sh
set -eu
D=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
R="$D/../../runtime"
W=$(mktemp -d)
trap 'rm -rf "$W"' EXIT
c++ -O1 -std=c++17 -Wall -Wextra -I"$R" -o "$W/golden" "$D/golden_test.cpp" "$R/cpu/interp.cpp" "$R/cpu/jit_a64.cpp"
"$W/golden"
