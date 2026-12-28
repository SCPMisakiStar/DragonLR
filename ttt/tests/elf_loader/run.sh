#!/bin/sh
set -eu
D=$(CDPATH= cd -- "$(dirname "$0")" && pwd)
W=$(mktemp -d)
trap 'rm -rf "$W"' EXIT
c++ -std=c++17 -Wall -Wextra -Werror "$D/validate_test.cpp" -o "$W/elf_validate"
"$W/elf_validate"
