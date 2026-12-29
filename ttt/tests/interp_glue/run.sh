#!/bin/sh
# Comprueba que la lectura de recomp.txt / psp_nids.json / tabla de importaciones del interprete
# (runtime/core/interp_glue.cpp) coincide con la del generador en Python.
# Esperado con el recomp.txt actual: hooks 17 wrappers 230 halves 28 probes 15 after 169 ovl 28 conv60 2 legacy 94
set -e
D=$(cd "$(dirname "$0")" && pwd); T="$D/../.."; R="$T/runtime"
W=$(mktemp -d)
g++ -std=c++17 -w -I"$R" -o "$W/glue" "$D/glue_test.cpp" "$R/core/interp_glue.cpp" "$R/cpu/interp.cpp" "$R/cpu/jit_a64.cpp"
TTT_RECOMP="$T/games/ttt/recomp.txt" TTT_NIDS="$T/recompiler/psp_nids.json" "$W/glue"
