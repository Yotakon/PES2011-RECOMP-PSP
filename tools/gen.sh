#!/bin/sh
# Genera el C recompilado en build/gen y build/gen_ovl.
# Uso: tools/gen.sh EBOOT_descifrado OVER.cpk   (requiere clang, cmake, python3 y zlib)
set -e
[ $# -eq 2 ] || { echo "uso: $0 EBOOT OVER.cpk" >&2; exit 2; }
EBOOT=$(realpath "$1"); CPK=$(realpath "$2")
cd "$(dirname "$0")/.."
export CC=clang          # hace falta musttail; con gcc la pila se desborda
export EBOOT
cmake -S third_party/psprecomp -B build/tk -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_STANDARD_LIBRARIES=-lm -DCMAKE_C_FLAGS=-DPSP_MEM_FAST
cmake --build build/tk --target psprecomp allegrexrecomp
rm -rf build/gen build/gen_ovl
mkdir -p build/gen
python3 tools/overlays_cpk.py "$CPK" build/overlays
python3 tools/ovl_recomp.py
python3 tools/seeds.py > build/seeds.txt
cat tools/seeds_runtime.txt >> build/seeds.txt
ALLEGREX_SEEDS="$PWD/build/seeds.txt" ALLEGREX_HOOKS="$PWD/tools/hooks.txt" build/tk/tools/allegrexrecomp/allegrexrecomp emit "$EBOOT" build/gen pes2011
