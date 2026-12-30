#!/bin/sh
set -eu
D=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
W=$(mktemp -d)
trap 'rm -rf "$W"' EXIT
g++ -O2 -std=c++17 -Wall -Wextra -I"$D/../../runtime" "$D/vfpu_golden_test.cpp" -o "$W/vfpu-golden"
"$W/vfpu-golden"
