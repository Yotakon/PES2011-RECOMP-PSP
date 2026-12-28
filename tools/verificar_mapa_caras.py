#!/usr/bin/env python3
"""verificar_mapa_caras.py DIR_0TEXT_PSP DIR_CARAS_P11M DIR_PELOS_P11M

Comprueba que la cara/pelo PSP (entrada N de 0TEXT.cpk, extraida con cpk.py) es la PS2 N-33 de
0_text.afs (convertida con cara_pelo_ps2_a_p11m.py --todos): todas las posiciones int16 del modelo
PS2 deben estar en los bytes de la entrada PSP. Sale con error si alguna no cumple.
"""
import glob, os, struct, sys, zlib
import p11m as P

DESPLAZAMIENTO = 33


def psp(carpeta, i):
    with open(os.path.join(carpeta, "ID%05d.bin" % i), "rb") as f:
        d = f.read()
    if len(d) > 34 and d[32] == 0x78 and ((d[32] << 8 | d[33]) % 31) == 0:
        return zlib.decompressobj().decompress(d[32:])
    return d


def posiciones(ruta):
    g = P.parse_geom(P.block_of(P.read_p11m(ruta), 1))
    return {tuple(round(v[k] * 16) for k in range(3)) for v in g["verts"]}


def main():
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    fallos = 0
    for nombre, carpeta, primero, ultimo in (("caras", sys.argv[2], 1534, 3100), ("pelos", sys.argv[3], 3601, 5200)):
        modelos = {int(os.path.basename(f)[:-5]): f
                   for f in glob.glob(os.path.join(carpeta, "**", "*.p11m"), recursive=True)}
        ok = mal = 0
        for i in range(primero, ultimo + 1):
            b = psp(sys.argv[1], i)
            hay = {struct.unpack_from("<3h", b, o) for o in range(0, len(b) - 5, 2)}
            if posiciones(modelos[i - DESPLAZAMIENTO]) <= hay:
                ok += 1
            else:
                mal += 1
        print("%s: %d exactas, %d no" % (nombre, ok, mal))
        fallos += mal
    sys.exit(1 if fallos else 0)


if __name__ == "__main__":
    main()
