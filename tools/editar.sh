#!/bin/bash
# editar.sh port|original DATA.BIN SALIDA [BINARIO] : lleva el juego desde el arranque hasta
# Editar > Editar jugador > Liga inglesa > primer equipo (North London / Arsenal) y deja capturas
# de la cara de Arshavin, Van Persie, C. Vela, Walcott y Chamakh. Mismas variables que partido.sh.
# Recorrido: tres veces izquierda (Editar), X, X (Editar jugador), abajo (clubes), X, X.
set -eu
d=$(cd "$(dirname "$0")" && pwd)
# original: segundos
press="14:0x4000,20:0x4000,28:0x8,46:0x80,49:0x80,52:0x80,55:0x4000,62:0x4000,68:0x40,71:0x4000,77:0x4000"
press="$press,86:0x40,92:0x40,98:0x40,104:0x40"
shots="84:c1_arshavin.png,90:c2_van_persie.png,96:c3_vela.png,102:c4_walcott.png,108:c5_chamakh.png"
# port: vblanks
pad="1500:0x4000,2400:0x4000,3600:0x8,6000:0x80,6600:0x80,7200:0x80,7800:0x4000,9000:0x4000,10200:0x40,11400:0x4000,12600:0x4000"
pad="$pad,14400:0x40,15600:0x40,16800:0x40,18000:0x40"
PRESS=$press SHOTS=$shots PAD=$pad FIN=110 CADA=600 SEG=${SEG:-320} exec "$d/partido.sh" "$@"
