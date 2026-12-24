#!/bin/sh
# Uso: tools/build.sh EBOOT_descifrado ISO OVER.cpk [segundos]   (requiere clang, cmake, python3 y zlib)
set -e
[ $# -ge 3 ] || { echo "uso: $0 EBOOT ISO OVER.cpk [segundos]" >&2; exit 2; }
EBOOT=$(realpath "$1"); ISO=$(realpath "$2"); CPK=$(realpath "$3"); SECS=${4:-20}
cd "$(dirname "$0")/.."
export CC=clang          # hace falta musttail; con gcc la pila se desborda
export EBOOT
INC="-Ithird_party/psprecomp/include -Iruntime/desktop -Iruntime/common"
cmake -S third_party/psprecomp -B build/tk -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_STANDARD_LIBRARIES=-lm
cmake --build build/tk --target psprecomp allegrexrecomp
rm -rf build/gen build/gen_ovl build/obj
mkdir -p build/gen build/obj build/run
python3 tools/overlays_cpk.py "$CPK" build/overlays
python3 tools/ovl_recomp.py
python3 tools/seeds.py > build/seeds.txt
cat tools/seeds_runtime.txt >> build/seeds.txt
ALLEGREX_SEEDS="$PWD/build/seeds.txt" build/tk/tools/allegrexrecomp/allegrexrecomp emit "$EBOOT" build/gen pes2011
ls build/gen/*.c build/gen_ovl/*.c | xargs -P"$(nproc)" -I{} sh -c \
    "$CC -c -O0 -w $INC -Ibuild/gen -Ibuild/gen_ovl {} -o build/obj/\$(basename {} .c).o"
for f in ge inner png; do
    $CC -c -O2 -w $INC runtime/common/$f.c -o build/obj/$f.o
done
$CC -O1 -g $INC -Ibuild/gen runtime/desktop/main.c runtime/desktop/overlays.c build/obj/*.o \
    build/tk/libpsprecomp.a -lm -lpthread -lz -o build/run/pes2011
cd build && PES6_DISC_ISO="$ISO" run/pes2011 "$EBOOT" "$SECS"
