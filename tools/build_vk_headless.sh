#!/bin/sh
# Compila el anfitrión sin ventana con GE Vulkan (PES11_USE_VK + PES11_VK_HEADLESS) para pruebas
# en el dispositivo. Usa clang y, si existe, glslangValidator (target vulkan1.1) + spv2c.py.
#
# Uso: tools/build_vk_headless.sh [opciones]
#   --jobs N       procesos de compilación (por defecto 2)
#   --parts N      trozos del C principal recompilado (por defecto 16)
#   --obj DIR      caché de objetos (por defecto build/vkobj)
#   --out BIN      binario de salida (por defecto build/run/pes2011_vk)
#   --gen-only     compila sólo el código recompilado (caché) y sale
#   --force-gen    recompila el código recompilado aunque la caché esté al día
#   --no-pin       no fijar a los núcleos pequeños 0-3 ni nice 19
#   -h, --help     esta ayuda
#
# El C principal (build/gen/pes2011_funcs.c, ~90 MB) se divide con tools/split_funcs.py para
# compilarlo en paralelo; los objetos se guardan en --obj y se reutilizan mientras no cambie
# el código generado (build/gen, build/gen_ovl o build/gen_split).
# Variables: CC (clang), GLSLC (glslangValidator), PELIGRO: --force-gen borra gen_*.o.
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
JOBS=2
PARTS=16
OBJ="$ROOT/build/vkobj"
OUT="$ROOT/build/run/pes2011_vk"
GEN_ONLY=0
FORCE_GEN=0
PIN=1
while [ $# -gt 0 ]; do
    case "$1" in
        --jobs) shift; [ $# -gt 0 ] || { echo "falta valor para --jobs" >&2; exit 2; }; JOBS=$1 ;;
        --parts) shift; [ $# -gt 0 ] || { echo "falta valor para --parts" >&2; exit 2; }; PARTS=$1 ;;
        --obj) shift; [ $# -gt 0 ] || { echo "falta valor para --obj" >&2; exit 2; }; OBJ=$1 ;;
        --out) shift; [ $# -gt 0 ] || { echo "falta valor para --out" >&2; exit 2; }; OUT=$1 ;;
        --gen-only) GEN_ONLY=1 ;;
        --force-gen) FORCE_GEN=1 ;;
        --no-pin) PIN=0 ;;
        -h|--help) sed -n '2,18p' "$0"; exit 0 ;;
        *) echo "opción desconocida: $1" >&2; exit 2 ;;
    esac
    shift
done
case "$JOBS" in ''|*[!0-9]*) echo "--jobs debe ser un entero" >&2; exit 2 ;; esac
case "$PARTS" in ''|*[!0-9]*) echo "--parts debe ser un entero" >&2; exit 2 ;; esac
[ "$JOBS" -ge 1 ] || { echo "--jobs debe ser >= 1" >&2; exit 2; }
[ "$PARTS" -ge 1 ] || { echo "--parts debe ser >= 1" >&2; exit 2; }
[ -f "$ROOT/build/gen/pes2011_funcs.c" ] || { echo "falta build/gen/pes2011_funcs.c (tools/gen.sh)" >&2; exit 1; }
[ -f "$ROOT/third_party/psprecomp/include/psprecomp/hle.h" ] || { echo "faltan las cabeceras de psprecomp" >&2; exit 1; }
CC=${CC:-clang}
GLSLC=${GLSLC:-glslangValidator}
command -v "$CC" >/dev/null 2>&1 || { echo "no encuentro $CC" >&2; exit 1; }
command -v "$GLSLC" >/dev/null 2>&1 || { echo "no encuentro $GLSLC" >&2; exit 1; }
mkdir -p "$OBJ" "$ROOT/build/spv" "$(dirname "$OUT")"

# nice 19 y núcleos pequeños (0-3) para no calentar el dispositivo; --no-pin lo desactiva.
if [ "$PIN" = 1 ] && command -v taskset >/dev/null 2>&1; then
    PINCMD="nice -n 19 taskset -c 0-3"
elif [ "$PIN" = 1 ]; then
    PINCMD="nice -n 19"
else
    PINCMD=""
fi
run() { # run comando...
    if [ -n "$PINCMD" ]; then $PINCMD "$@"; else "$@"; fi
}

# 1. Shaders a build/spv/ge_vk_spv.h (sólo si falta o ha cambiado algún GLSL o el conversor).
SPV="$ROOT/build/spv"
SH="$ROOT/runtime/common/shaders"
need_spv=0
[ -f "$SPV/ge_vk_spv.h" ] || need_spv=1
for f in ge.vert ge.frag ov.vert ov.frag ge_pull.vert ge_tex.comp tela.comp; do
    [ -f "$SPV/$f.spv" ] || need_spv=1
    [ "$SH/$f" -nt "$SPV/$f.spv" ] && need_spv=1
done
for f in ui2d.vert ui2d.frag ui2d_pull.vert p3d.vert p3d.frag p3d_pull.vert; do
    [ -f "$SPV/$f.spv" ] || need_spv=1
    [ "$ROOT/runtime/render/shaders/$f" -nt "$SPV/$f.spv" ] && need_spv=1
done
[ "$ROOT/tools/spv2c.py" -nt "$SPV/ge_vk_spv.h" ] && need_spv=1
if [ "$need_spv" = 1 ]; then
    echo "build_vk_headless: compilando shaders ($GLSLC, vulkan1.1)" >&2
    for f in ge.vert ge.frag ov.vert ov.frag ge_pull.vert ge_tex.comp tela.comp; do
        "$GLSLC" -V --target-env vulkan1.1 -o "$SPV/$f.spv" "$SH/$f" >/dev/null
    done
    for f in ui2d.vert ui2d.frag ui2d_pull.vert p3d.vert p3d.frag p3d_pull.vert; do
        "$GLSLC" -V --target-env vulkan1.1 -o "$SPV/$f.spv" "$ROOT/runtime/render/shaders/$f" >/dev/null
    done
    python3 "$ROOT/tools/spv2c.py" "$SPV/ge.vert.spv" "$SPV/ge.frag.spv" "$SPV/ov.vert.spv" \
        "$SPV/ov.frag.spv" "$SPV/ge_pull.vert.spv" "$SPV/ge_tex.comp.spv" \
        "$SPV/ui2d.vert.spv" "$SPV/ui2d.frag.spv" "$SPV/ui2d_pull.vert.spv" \
        "$SPV/p3d.vert.spv" "$SPV/p3d.frag.spv" "$SPV/p3d_pull.vert.spv" "$SPV/tela.comp.spv" "$SPV/ge_vk_spv.h"
fi

# 2. Código recompilado: dividir el principal si hace falta y compilar a caché.
GEN="$ROOT/build/gen"
GENOVL="$ROOT/build/gen_ovl"
SPLIT="$ROOT/build/gen_split"
GENSTAMP="$OBJ/gen.stamp"
if [ -f "$GENSTAMP" ]; then
    if find "$GEN" "$GENOVL" -type f -newer "$GENSTAMP" | grep -q .; then
        FORCE_GEN=1
    fi
    for p in "$SPLIT"/pes2011_part*.c; do
        [ -f "$p" ] || continue
        if [ "$p" -nt "$GENSTAMP" ]; then FORCE_GEN=1; fi
    done
else
    FORCE_GEN=1
fi
if [ ! -f "$SPLIT/pes2011_part00.c" ] || [ "$GEN/pes2011_funcs.c" -nt "$SPLIT/pes2011_part00.c" ]; then
    python3 "$ROOT/tools/split_funcs.py" "$GEN/pes2011_funcs.c" "$SPLIT" pes2011 --parts "$PARTS"
fi
# El trozo de tablas no depende de las funciones; siempre se recompila si cambia su C.
INC="-DPSP_MEM_FAST -DPES11_USE_VK -DPES11_VK_HEADLESS -I$ROOT/third_party/psprecomp/include -I$ROOT/runtime/desktop -I$ROOT/runtime/common -I$GEN -I$GENOVL -I$SPLIT -I$SPV -w"
if [ "$FORCE_GEN" = 1 ]; then
    rm -f "$OBJ"/gen_*.o
fi
list="$OBJ/.gen_list"
: > "$list"
for p in "$SPLIT"/pes2011_part*.c; do
    o="$OBJ/gen_$(basename "$p" .c).o"
    if [ "$FORCE_GEN" = 1 ] || [ ! -f "$o" ] || [ "$p" -nt "$o" ]; then
        printf '%s\n' "$p" >> "$list"
    fi
done
for p in "$GEN"/pes2011_imports.c "$GENOVL"/*.c; do
    [ -f "$p" ] || continue
    o="$OBJ/gen_$(basename "$p" .c).o"
    if [ "$FORCE_GEN" = 1 ] || [ ! -f "$o" ] || [ "$p" -nt "$o" ]; then
        printf '%s\n' "$p" >> "$list"
    fi
done
n=$(wc -l < "$list")
if [ "$n" -gt 0 ]; then
    echo "build_vk_headless: compilando $n fuentes recompiladas ($JOBS procesos)" >&2
    export CC INC OBJ PINCMD ROOT
    xargs -P"$JOBS" -I{} sh -c '
        p="$1"; o="$OBJ/gen_$(basename "$p" .c).o"
        if [ -n "$PINCMD" ]; then $PINCMD "$CC" -c -O0 $INC "$p" -o "$o.tmp"; else "$CC" -c -O0 $INC "$p" -o "$o.tmp"; fi
        mv "$o.tmp" "$o"
    ' _ {} < "$list"
    touch "$GENSTAMP"
fi
[ "$GEN_ONLY" = 1 ] && { echo "build_vk_headless: caché recompilada lista" >&2; exit 0; }

# 3. Runtime (siempre se compila; son ficheros pequeños) y enlace.
RTOBJ="$OBJ"
for f in ge boot mpeg h264 osk at3 audio atrac camera mode60 ps2pad highlod net; do
    o="$RTOBJ/rt_$f.o"
    if [ ! -f "$o" ] || [ "$ROOT/runtime/common/$f.c" -nt "$o" ] || [ "$ROOT/runtime/common/$f.h" -nt "$o" ] 2>/dev/null; then
        run "$CC" -c -O2 $INC "$ROOT/runtime/common/$f.c" -o "$o"
    fi
done
# ge.c incluye ge_vk.c, ge_cuerpo.c y la cabecera de shaders: recompilar si cambia cualquiera.
if [ "$ROOT/runtime/common/ge_vk.c" -nt "$RTOBJ/rt_ge.o" ] || [ "$ROOT/runtime/common/ge_cuerpo.c" -nt "$RTOBJ/rt_ge.o" ] || [ "$ROOT/runtime/common/ge_tela.c" -nt "$RTOBJ/rt_ge.o" ] || [ "$ROOT/runtime/render/cloth.c" -nt "$RTOBJ/rt_ge.o" ] || [ "$ROOT/runtime/common/ge_tela_vk.h" -nt "$RTOBJ/rt_ge.o" ] || [ "$ROOT/runtime/common/ge_perfil.h" -nt "$RTOBJ/rt_ge.o" ] || [ "$ROOT/runtime/common/ge_fases.h" -nt "$RTOBJ/rt_ge.o" ] || [ "$SPV/ge_vk_spv.h" -nt "$RTOBJ/rt_ge.o" ] || \
   [ "$ROOT/runtime/common/ge.c" -nt "$RTOBJ/rt_ge.o" ]; then
    run "$CC" -c -O2 $INC "$ROOT/runtime/common/ge.c" -o "$RTOBJ/rt_ge.o"
fi
run "$CC" -c -O1 -g $INC "$ROOT/runtime/desktop/main.c" -o "$RTOBJ/rt_main.o"
run "$CC" -c -O1 -g $INC "$ROOT/runtime/desktop/overlays.c" -o "$RTOBJ/rt_overlays.o"
set -- "$RTOBJ"/gen_*.o "$RTOBJ"/rt_*.o
echo "build_vk_headless: enlazando $OUT" >&2
run "$CC" -rdynamic "$@" "$ROOT/build/tk/libpsprecomp.a" -lm -lpthread -lz -ldl -o "$OUT"
echo "build_vk_headless: OK $OUT" >&2
