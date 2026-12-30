#!/bin/sh
# Valida el JIT ARM64 (runtime/cpu/jit_a64.cpp) sin dispositivo: el generador crea programas MIPS aleatorios, la referencia
# es la ruta rapida del interprete, y el codigo ARM64 emitido se ejecuta en unicorn (python3 -m pip install unicorn).
# Uso: tests/jit_a64/run.sh [semilla] [casos] [ayudantes 0/1]
set -e
D=$(cd "$(dirname "$0")" && pwd); R="$D/../../runtime"; W=$(mktemp -d); cd "$W"
g++ -O1 -std=c++17 -w -I"$R" -o gen "$D/gen.cpp" "$R/cpu/vfpu.cpp"
./gen "${1:-1}" "${2:-300}" "${3:-0}" cases.bin
python3 -I "$D/run_uc.py" cases.bin
