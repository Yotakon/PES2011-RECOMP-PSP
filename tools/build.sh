#!/bin/sh
# Uso: tools/build.sh EBOOT_descifrado ISO [segundos]   (requiere clang, cmake y zlib)
set -e
[ $# -ge 2 ] || { echo "uso: $0 EBOOT ISO [segundos]" >&2; exit 2; }
EBOOT=$(realpath "$1"); ISO=$(realpath "$2"); SECS=${3:-20}
cd "$(dirname "$0")/.."
export CC=clang          # hace falta musttail; con gcc la pila se desborda
cmake -S third_party/psprecomp -B build/tk -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_STANDARD_LIBRARIES=-lm
cmake --build build/tk --target psprecomp allegrexrecomp
mkdir -p build/gen build/run
build/tk/tools/allegrexrecomp/allegrexrecomp emit "$EBOOT" build/gen pes2011
for f in funcs imports; do
    $CC -c -O1 -w -Ithird_party/psprecomp/include -Ibuild/gen build/gen/pes2011_$f.c -o build/$f.o
done
$CC -O1 -g -Ithird_party/psprecomp/include -Ibuild/gen runtime/desktop/main.c build/funcs.o build/imports.o \
    build/tk/libpsprecomp.a -lm -lpthread -lz -o build/run/pes2011
cd build && PES6_DISC_ISO="$ISO" run/pes2011 "$EBOOT" "$SECS"
