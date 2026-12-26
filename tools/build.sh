#!/bin/sh
# Compila y prueba en escritorio (sin ventana; deja build/run/fb.ppm).
# Uso: tools/build.sh EBOOT_descifrado ISO OVER.cpk [segundos]
set -e
[ $# -ge 3 ] || { echo "uso: $0 EBOOT ISO OVER.cpk [segundos]" >&2; exit 2; }
EBOOT=$(realpath "$1"); ISO=$(realpath "$2"); CPK=$(realpath "$3"); SECS=${4:-20}
cd "$(dirname "$0")/.."
tools/gen.sh "$EBOOT" "$CPK"
CC=clang
INC="-DPSP_MEM_FAST -Ithird_party/psprecomp/include -Iruntime/desktop -Iruntime/common -Ibuild/gen"
rm -rf build/obj
mkdir -p build/obj build/run
ls build/gen/*.c build/gen_ovl/*.c | xargs -P"$(nproc)" -I{} sh -c \
    "$CC -c -O0 -w $INC -Ibuild/gen_ovl {} -o build/obj/\$(basename {} .c).o"
for f in ge boot mpeg h264 osk at3 audio atrac camera mode60 highlod ps2pad; do
    $CC -c -O2 -w $INC runtime/common/$f.c -o build/obj/$f.o
done
$CC -O1 -g $INC runtime/desktop/main.c runtime/desktop/overlays.c build/obj/*.o \
    build/tk/libpsprecomp.a -lm -lpthread -lz -o build/run/pes2011
cd build && PES11_DISC_ISO="$ISO" run/pes2011 "$EBOOT" "$SECS"
