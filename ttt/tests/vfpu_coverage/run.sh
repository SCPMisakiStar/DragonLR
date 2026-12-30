#!/bin/sh
# Exige que todas las formas VFPU documentadas estén modeladas; cualquier hueco falla CI.
set -eu
D=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
W=$(mktemp -d)
trap 'rm -rf "$W"' EXIT
g++ -O1 -std=c++17 -w -I"$D/../../runtime" "$D/coverage_test.cpp" -o "$W/vfpu-coverage"
"$W/vfpu-coverage" "$D/forms.txt" 2>/dev/null
