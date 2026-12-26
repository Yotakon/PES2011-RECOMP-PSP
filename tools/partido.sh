#!/bin/bash
# partido.sh port|original DATA.BIN SALIDA [BINARIO] : lleva el juego desde el arranque hasta un amistoso
# (Partido > Amistoso > Austria-Austria > Iniciar partido) usando un guardado ya creado, y deja capturas.
# Estadio, estación y hora quedan fijos (primer estadio, verano, día) para comparar la misma escena.
# Variables: ISO (imagen), EBOOT (ELF descifrado, port), PARAM_BIN (port). BINARIO: recomp o PPSSPPHeadless.
set -eu
CFG="0x10 0x4000 0x20 0x4000 0x10 0x4000 0x40 0x4000 0x10 0x4000 0x40 0x4000 0x40 0x40 0x40 0x4000"
modo=$1 save=$(realpath "$2") out=$3 bin=$(realpath "$4")
: "${ISO:?falta ISO}"
id=ULUS1055300008000
mkdir -p "$out"; cd "$out"
if [ "$modo" = original ]; then
    # Segundos: logos, título, START, y una X cada 6 s. A los 102 s empieza el partido; el resto salta escenas.
    press="14:0x4000,20:0x4000,28:0x8"
    for t in $(seq 48 6 90); do press="$press,$t:0x4000"; done
    t=95; for b in $CFG; do press="$press,$t:$b"; t=$(( t + 2 )); done
    for t in $(seq 132 6 ${FIN:-300}); do press="$press,$t:0x4000"; done
    shots=""; for t in $(seq 46 6 ${FIN:-300}); do shots="$shots$t:s$(printf %03d $t).png,"; done
    press=${PRESS:-$press}; shots=${SHOTS:-$shots}      # otro recorrido (tools/editar.sh)
    mkdir -p ms/PSP/SAVEDATA/$id ms/PSP/SYSTEM
    cp "$save" ms/PSP/SAVEDATA/$id/DATA.BIN
    # PARAM.SFO que declara el guardado sin cifrar (sin él, PPSSPP lo da por dañado).
    python3 -I - ms/PSP/SAVEDATA/$id/PARAM.SFO <<'P'
import struct, sys
s = lambda v, n: (0x0204, v.encode() + b'\0', n)
items = [('CATEGORY', s('MS', 4)), ('PARENTAL_LEVEL', (0x0404, struct.pack('<I', 1), 4)),
         ('SAVEDATA_DETAIL', s('', 1024)), ('SAVEDATA_DIRECTORY', s('ULUS1055300008000', 64)),
         ('SAVEDATA_FILE_LIST', (0x0004, b'DATA.BIN'.ljust(3168, b'\0'), 3168)),
         ('SAVEDATA_PARAMS', (0x0004, bytes(128), 128)), ('SAVEDATA_TITLE', s('PES 2011', 128)), ('TITLE', s('PES 2011', 128))]
keys = data = ix = b''
for k, (fmt, v, mx) in items:
    ix += struct.pack('<HHIII', len(keys), fmt, len(v), mx, len(data))
    keys += k.encode() + b'\0'; data += v.ljust(mx, b'\0')
keys = keys.ljust((len(keys) + 3) & ~3, b'\0'); kt = 20 + len(ix)
open(sys.argv[1], 'wb').write(struct.pack('<4sIIII', b'\0PSF', 0x101, kt, kt + len(keys), len(items)) + ix + keys + data)
P
    printf '[General]\nEncryptSave = False\n' > ms/PSP/SYSTEM/ppsspp.ini; cp ms/PSP/SYSTEM/ppsspp.ini extra.ini
    # PP_DUMP_AUDIO=out.wav graba la mezcla final del emulador. PP_LOG=d|v guarda en log solo las líneas
    # de audio/ATRAC del emulador (--log -d/-v) y los avisos de captura, en vez de todo su registro.
    # PP_REALTIME=1 emula a velocidad PSP (sin él, los hilos de audio se desacoplan del reloj real).
    extra=(); rt=()
    [ -n "${PP_DUMP_AUDIO:-}" ] && extra+=("--dump-audio" "$PP_DUMP_AUDIO")
    [ -n "${PP_REALTIME:-}" ] && rt+=("--realtime")
    if [ -n "${PP_LOG:-}" ]; then
        timeout 1200 "$bin" --log "-${PP_LOG}" --graphics=software --memstick "$PWD/ms" "${rt[@]}" "${extra[@]}" \
            --appendconfig="$PWD/extra.ini" --press "$press" --screenshot-at "${shots%,}" \
            --timeout-emulated $(( ${FIN:-300} + 1 )) --timeout-wall 1180 "$ISO" 2>&1 \
            | grep --line-buffered -E '\[(Atrac|sceAtrac|sceAudio)\]|Screenshot saved|TIMEOUT' > log || true
    else
        timeout 1200 "$bin" --graphics=software --memstick "$PWD/ms" "${rt[@]}" "${extra[@]}" \
            --appendconfig="$PWD/extra.ini" --press "$press" --screenshot-at "${shots%,}" \
            --timeout-emulated $(( ${FIN:-300} + 1 )) --timeout-wall 1180 "$ISO" > log 2>&1 || true
    fi
else
    # Vblanks de la recompilación: X, X, START y luego una X cada 1800.
    # Secuencia con la que se entro a un amistoso y se capturaron comentarios (docs/comentarios_msound.md):
    # 1500:X, 2400:X, 3600:START, X cada 900, los 16 botones de CFG cada 120 desde 11400 y X/START cada 300.
    # Con el reloj nativo de 60 Hz la secuencia de arriba (30 Hz) dura la mitad; se puede cambiar con PAD=...
    pad="1500:0x4000,2400:0x4000,3600:0x8"
    for k in $(seq 0 7); do pad="$pad,$(( 6000 + k * 1800 )):0x4000"; done
    t=20400; for b in $CFG; do pad="$pad,$t:$b"; t=$(( t + 600 )); done
    for k in $(seq 0 ${PULSOS:-40}); do pad="$pad,$(( 31200 + k * 1800 )):0x4000"; done
    pad=${PAD:-$pad}
    mkdir -p run/SAVEDATA/$id
    cp "$save" run/SAVEDATA/$id/DATA.BIN; cp "${PARAM_BIN:?falta PARAM_BIN}" run/SAVEDATA/$id/PARAM.BIN
    chmod u+w run/SAVEDATA/$id/*
    PES2011_SHOTS=${CADA:-900} PES2011_PAD="$pad" PES11_DISC_ISO="$ISO" timeout 1200 "$bin" "${EBOOT:?falta EBOOT}" ${SEG:-600} > log 2>&1 || true
fi
