#!/usr/bin/env python3
"""Compara dos volcados GE (P11GEDMP/P11GEDM2) primitiva a primitiva.

Sirve para experimentos de LOD/estado: dice que dibujos son iguales en los dos
volcados (mismo estado, textura, matrices de mundo/vista/proyeccion y bytes
crudos de los vertices) y agrupa los que solo aparecen en uno por vtype, tamano
de textura y direccion de textura.

Por defecto ignora `seq`, `vblank`, `vaddr`, `iaddr` y el bloque de huesos:
las direcciones de las listas de dibujo pueden moverse entre volcados sin
cambiar la imagen, y los huesos son estado global del GE que puede arrastrar
la ultima matriz de jugador aunque la primitiva sea estatica. `--con-huesos`
los incluye en la firma (comparacion estricta de skinning).

Uso:
  tools/comparar_volcados_ge.py A.ged B.ged [--con-huesos] [--json] [--max N]

Requiere los volcados hechos con PES11_GE_DUMP / PES11_GE_DUMP_AT /
PES11_GE_DUMP_N del anfitrion (ver tools/ge_drawdump.py).
"""
import argparse
import collections
import hashlib
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ge_drawdump import leer  # noqa: E402

CAMPOS = [
    "type", "count", "vtype", "stride", "ftc", "fcol", "fnrm", "fpos", "fwt", "fidx",
    "fnw", "fmorph", "fthrough", "fsize", "tex_en", "tex_addr", "tex_clut", "tex_w",
    "tex_h", "tex_fmt", "tex_bufw", "tex_swz", "tex_func", "texsu", "texou", "texsv",
    "texov", "blend", "blend_a", "blend_b", "blend_eq", "atest", "atest_func",
    "atest_ref", "ztest", "ztest_func", "zwrite", "cull_en", "cull", "lighting", "fog",
    "clearmode", "fb_fmt",
]


def firma(d, con_huesos=False):
    h = hashlib.blake2b(digest_size=16)
    for k in CAMPOS:
        h.update(repr(d[k]).encode())
    for k in ("world", "view", "proj"):
        h.update(repr(tuple(round(x, 5) for x in d[k])).encode())
    if con_huesos:
        h.update(repr(tuple(round(x, 5) for x in d["bone"])).encode())
    for idx, raw in d["verts_raw"]:
        h.update(idx.to_bytes(4, "little") + raw)
    return h.digest()


def grupos(counter, muestras, max_n):
    g = collections.Counter()
    byte = collections.Counter()
    textos = collections.defaultdict(collections.Counter)
    for s, n in counter.items():
        if n <= 0:
            continue
        d = muestras[s]
        k = (d["type"], d["vtype"], d["tex_en"], d["tex_w"], d["tex_h"], d["tex_fmt"], d["fidx"],
             d["count"], d["tex_addr"])
        g[k] += n
        byte[k] += n * sum(len(r) for _, r in d["verts_raw"])
        textos[k][d["tex_addr"]] += n
    filas = []
    for k, n in sorted(g.items(), key=lambda kv: -kv[1])[:max_n]:
        filas.append({
            "type": k[0], "vtype": "0x%X" % k[1], "tex_en": k[2], "tex_w": k[3], "tex_h": k[4],
            "tex_fmt": k[5], "fidx": k[6], "count": k[7], "tex_addr": "0x%08X" % k[8],
            "prims": n, "bytes": byte[k],
        })
    return filas


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("a", help="primer volcado P11GEDMP/P11GEDM2")
    ap.add_argument("b", help="segundo volcado P11GEDMP/P11GEDM2")
    ap.add_argument("--con-huesos", action="store_true", help="incluye las matrices de huesos en la firma")
    ap.add_argument("--json", action="store_true", help="salida JSON")
    ap.add_argument("--max", type=int, default=25, help="filas por tabla de diferencias (25)")
    args = ap.parse_args()
    A = leer(args.a)
    B = leer(args.b)
    ma = {firma(d, args.con_huesos): d for d in A}
    mb = {firma(d, args.con_huesos): d for d in B}
    ca = collections.Counter(firma(d, args.con_huesos) for d in A)
    cb = collections.Counter(firma(d, args.con_huesos) for d in B)
    solo_a = ca - cb
    solo_b = cb - ca
    comun = sum((ca & cb).values())
    res = {
        "a": args.a, "b": args.b, "registros_a": len(A), "registros_b": len(B),
        "comunes": comun, "solo_a": sum(solo_a.values()), "solo_b": sum(solo_b.values()),
        "bytes_a": sum(sum(len(r) for _, r in d["verts_raw"]) for d in A),
        "bytes_b": sum(sum(len(r) for _, r in d["verts_raw"]) for d in B),
        "grupos_solo_a": grupos(solo_a, ma, args.max),
        "grupos_solo_b": grupos(solo_b, mb, args.max),
    }
    if args.json:
        print(json.dumps(res, indent=2))
        return 0
    print("%s: %d primitivas, %d bytes" % (args.a, len(A), res["bytes_a"]))
    print("%s: %d primitivas, %d bytes" % (args.b, len(B), res["bytes_b"]))
    print("iguales: %d | solo en A: %d | solo en B: %d%s" % (
        comun, res["solo_a"], res["solo_b"], " (con huesos)" if args.con_huesos else ""))
    for titulo, filas in (("Solo en A", res["grupos_solo_a"]), ("Solo en B", res["grupos_solo_b"])):
        if not filas:
            continue
        print("-- %s (type, vtype, tex, w x h, fmt, fidx, count, tex_addr): prims, bytes" % titulo)
        for r in filas:
            print("  (%d, %s, %d, %dx%d, f%d, %d, %d, %s): %d, %d" % (
                r["type"], r["vtype"], r["tex_en"], r["tex_w"], r["tex_h"], r["tex_fmt"],
                r["fidx"], r["count"], r["tex_addr"], r["prims"], r["bytes"]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
