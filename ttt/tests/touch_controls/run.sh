#!/bin/sh
set -eu
D=$(CDPATH= cd -- "$(dirname "$0")" && pwd)
W=$(mktemp -d)
trap 'rm -rf "$W"' EXIT
c++ -std=c++17 -Wall -Wextra -Werror "$D/touch_test.cpp" "$D/../../android/touch_controls.cpp" -o "$W/touch_test"
"$W/touch_test"
