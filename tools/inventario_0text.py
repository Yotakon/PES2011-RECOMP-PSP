#!/usr/bin/env python3
"""Fase 0: inventario de las entradas de 0TEXT.cpk de PES 2011 PSP (ULUS10553).

Lee el CPK por ITOC (solo ID, sin nombres), mide cada entrada almacenada y, cuando
lleva el contenedor `00 06 ...` de PES 2011 (32 B de cabecera + zlib en +32 o carga
cruda), calcula el tamano desempaquetado. Clasifica por los rangos documentados en
`PES-PSP/kitserver11/docs/mapa_0text.md` (rama PES2011PSP) y marca lo que no tiene
rango conocido.

Uso:
  inventario_0text.py 0TEXT.cpk [--tsv SALIDA.tsv] [--resumen]
  inventario_0text.py --help

Salida TSV: id, offset, almacenado, desempaquetado, comprimido, cabecera, categoria.
No modifica el CPK ni extrae datos del juego.
"""
import argparse
import struct
import sys
import zlib

sys.path.insert(0, __file__.rsplit("/", 1)[0])
import cpk  # noqa: E402

# Rangos de PES-PSP/kitserver11/docs/mapa_0text.md (PSP, 0TEXT.cpk)
RANGOS = [
    (0, 41, "balones"),
    (43, 55, "datos/base de equipos o jugadores"),
    (67, 67, "textura uniforme 2D"),
    (96, 173, "animaciones (huella; sin decodificar)"),
    (197, 197, "animaciones (huella; sin decodificar)"),
    (264, 291, "animaciones (huella; sin decodificar)"),
    (353, 389, "animaciones (huella; sin decodificar)"),
    (391, 421, "animaciones (huella; sin decodificar)"),
    (424, 495, "animaciones (huella; sin decodificar)"),
    (403, 521, "S_Text/mini kits (sin comprobar)"),
    (550, 550, "botas"),
    (562, 562, "camiseta 2D (uni_pl_shirts_2d)"),
    (1108, 1112, "texturas uniforme 2D"),
    (1207, 1214, "animaciones (huella; sin decodificar)"),
    (1216, 1370, "modelos de cuerpo de jugador (19 huesos)"),
    (1372, 1372, "animacion (huella; sin decodificar)"),
    (1389, 1394, "guantes"),
    (1396, 1532, "capas de kit (kitlayers)"),
    (1533, 3133, "caras"),
    (3134, 3599, "caras"),
    (3600, 3600, "peinado de cara"),
    (3601, 5158, "pelo"),
    (5202, 6280, "caras genericas / pelo"),
    (6279, 6279, "mano deformable"),
    (6287, 6408, "botas"),
    (6410, 6419, "texturas del cuerpo"),
    (6424, 6441, "parches de mangas"),
    (6460, 8499, "kits por ligas/selecciones"),
    (8500, 8730, "kits Champions/entrenamiento"),
    (8732, 8812, "modelos de 22 KB (sin identificar)"),
    (8840, 8877, "vallas"),
    (8879, 9035, "estadios"),
]


def categoria(rid):
    for a, b, nombre in RANGOS:
        if a <= rid <= b:
            return nombre
    return "sin clasificar"


def analizar(b):
    """(desempaquetado, comprimido, cabecera) de una entrada cruda de 0TEXT."""
    if len(b) >= 8 and b[:8] == b"CRILAYLA":
        try:
            u = cpk.crilayla(b)
            return len(u), "crilayla", u[:8].hex()
        except Exception:
            return -1, "crilayla?", b[:8].hex()
    if len(b) >= 32:
        w0, cs, ds = struct.unpack_from("<III", b, 0)
        # Contenedor PES 2011: +4 = bytes de carga, +8 = tamano descomprimido (0 si crudo).
        if ds and len(b) >= 32 + cs:
            try:
                u = zlib.decompress(b[32:32 + cs])
                return len(u), "zlib", "%08x" % w0
            except zlib.error:
                return -1, "contenedor?", "%08x" % w0
        return len(b) - 32, "crudo", "%08x" % w0
    return len(b), "corto", b[:8].hex()


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cpk", help="0TEXT.cpk de ULUS10553")
    ap.add_argument("--tsv", help="escribe el inventario completo en este TSV")
    ap.add_argument("--resumen", action="store_true", help="imprime resumen por categoria")
    a = ap.parse_args()
    d, hdr, rows, add = cpk.read_cpk(a.cpk)
    out = []
    tot_s = tot_u = 0
    cats = {}
    comp = {}
    for r in rows:
        rid = int(r["ID"])
        off = add + int(r["FileOffset"])
        sz = int(r["FileSize"])
        b = d[off:off + sz]
        u, c, cab = analizar(b)
        uu = u if u >= 0 else 0
        tot_s += sz
        tot_u += uu
        comp[c] = comp.get(c, 0) + 1
        k = categoria(rid)
        cc = cats.setdefault(k, [0, 0, 0])
        cc[0] += 1
        cc[1] += sz
        cc[2] += uu
        out.append((rid, off, sz, u, c, cab, k))
    if a.tsv:
        with open(a.tsv, "w") as f:
            f.write("id\toffset\talmacenado\tdesempaquetado\tcomprimido\tcabecera\tcategoria\n")
            for x in out:
                f.write("%d\t0x%x\t%d\t%d\t%s\t%s\t%s\n" % x)
    print("entradas=%d almacenado=%d desempaquetado=%d" % (len(out), tot_s, tot_u))
    print("comprimido: " + ", ".join("%s=%d" % kv for kv in sorted(comp.items())))
    if a.resumen:
        for k in sorted(cats, key=lambda k: -cats[k][1]):
            n, s, u = cats[k]
            print("%-48s %5d entradas  %10d B  (%7.1f MB)" % (k, n, s, s / 1048576.0))
    return 0


if __name__ == "__main__":
    sys.exit(main())
