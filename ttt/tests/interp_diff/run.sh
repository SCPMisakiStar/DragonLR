#!/bin/sh
# Prueba diferencial del interprete MIPS (runtime/cpu/interp.cpp) contra el C++ que genera
# recompiler/emitter.py: programas aleatorios (ALU, memoria, FPU, ramas con hueco de retardo,
# ramas "likely", llamadas internas con bal, jal/jalr, stubs de importacion) se ejecutan de las dos
# formas y se compara todo el estado. Uso: tests/interp_diff/run.sh [semilla] [programas] [ejecuciones]
set -e
D=$(cd "$(dirname "$0")" && pwd)
R="$D/../../runtime"
W=$(mktemp -d)
cd "$W"
python3 "$D/gen.py" "${1:-1}" "${2:-200}"
g++ -O1 -std=c++17 -w -I"$R" -o difftest "$D/mock.cpp" "$D/harness.cpp" emitted.cpp "$R/cpu/interp.cpp" "$R/cpu/jit_a64.cpp" "$R/cpu/vfpu.cpp"
./difftest "${3:-6}"
