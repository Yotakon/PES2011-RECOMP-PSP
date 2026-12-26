#!/usr/bin/env python3
"""Extrae banderas, escudos y plantillas de bandera de 0TEXT.cpk (PES 2011 PSP).

Entradas del banco (cabecera 03 05 00 00):
  566  banderas 32x32 (142) + escudos 32x32 (209) + 12 plantillas
  567  solo banderas 32x32      568  solo escudos 32x32      569  solo plantillas 32x32
  570  banderas 64x64 (142) + escudos 64x64 (207) + 12 plantillas
  571  solo banderas 64x64      572  solo escudos 64x64      573  solo plantillas 64x64

Formato medido: cabecera; +0x24 = lado (32/64); +0x30 = n banderas; +0x38 = n escudos;
+0x40 = n plantillas (12). Los datos son flujos zlib consecutivos que descomprimen a
lado*lado bytes de indices de 8 bits; al final de la entrada hay 3 paletas RGBA de
256 colores (1024 B cada una): paleta 0 banderas, paleta 1 escudos, paleta 2 plantillas
(patrones de estilo de bandera en gris). 569/573 son 12 mascaras binarias de estilo
(1/2) sin paleta y se exportan como PNG en gris (0/255). Los indices van en orden
lineal (el primer byte es el pixel (0,0)).

Uso:
  escudos_0text.py info 0TEXT.cpk
  escudos_0text.py extract 0TEXT.cpk DIR [--id 566|570|...]
  escudos_0text.py extract 0TEXT.cpk DIR --todos
"""
import argparse
import os
import struct
import sys
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import cpk  # noqa: E402

IDS = [566, 567, 568, 569, 570, 571, 572, 573]
PAL_SIZE = 256 * 4


def load_entry(cpk_path, rid):
    d, _h, rows, add = cpk.read_cpk(cpk_path)
    r = rows[rid]
    off = add + int(r["FileOffset"])
    return d[off:off + int(r["FileSize"])]


def parse_header(b):
    if len(b) < 0x58 or b[:4] != b"\x03\x05\x00\x00":
        raise ValueError("cabecera de banco 03 05 00 00 esperada")
    side = b[0x24]
    if side not in (32, 64) or b[0x25] != side or b[0x26] != side or b[0x27] != side:
        raise ValueError("lado %d x %d no valido" % (b[0x24], b[0x25]))
    return {"side": side,
            "nflags": struct.unpack_from("<I", b, 0x30)[0],
            "nemblems": struct.unpack_from("<I", b, 0x38)[0],
            "ntemplates": struct.unpack_from("<I", b, 0x40)[0]}


def find_streams(b, outlen):
    """Flujos zlib consecutivos que descomprimen a outlen bytes."""
    out = []
    p = 0
    while True:
        p = b.find(b"\x78\xda", p)
        if p < 0:
            break
        try:
            o = zlib.decompressobj()
            buf = b[p:p + outlen + 2048]
            u = o.decompress(buf)
            if len(u) == outlen:
                consumed = len(buf) - len(o.unused_data)
                out.append((p, u))
                p += consumed
                continue
        except zlib.error:
            pass
        p += 2
    return out


def csm1(pal):
    """Deshace el reordenamiento CSM1 de paleta (grupos de 32: intercambia los
    bloques 8..15 y 16..23), el mismo de las texturas de PES."""
    out = bytearray(len(pal))
    for g in range(0, 256, 32):
        for i in range(32):
            j = i + 8 if 8 <= i < 16 else i - 8 if 16 <= i < 24 else i
            out[(g + i) * 4:(g + i) * 4 + 4] = pal[(g + j) * 4:(g + j) * 4 + 4]
    return bytes(out)


def palettes(b):
    if len(b) < 3 * PAL_SIZE:
        raise ValueError("sin las 3 paletas finales")
    return [csm1(b[len(b) - 3 * PAL_SIZE + i * PAL_SIZE:len(b) - (2 - i) * PAL_SIZE])
            for i in range(3)]


def to_rgba(indices, pal):
    """Indices -> RGBA8. El alfa de estas paletas es de 7 bits (0x80 = opaco):
    se escala x2 (0x80 -> 0xFF) como en las texturas de PES; si no, el PNG sale
    semitransparente y el color se ve lavado/distorsionado."""
    out = bytearray(len(indices) * 4)
    for i, idx in enumerate(indices):
        r, g, b, a = pal[4 * idx:4 * idx + 4]
        out[4 * i:4 * i + 4] = bytes((r, g, b, min(255, a * 2)))
    return bytes(out)


def save_png(path, rgba, side):
    from PIL import Image
    Image.frombytes("RGBA", (side, side), rgba).save(path)


def save_png_l(d, name, gray, side):
    from PIL import Image
    Image.frombytes("L", (side, side), gray).save(os.path.join(d, name))


def info(cpk_path):
    for rid in IDS:
        b = load_entry(cpk_path, rid)
        h = parse_header(b)
        try:
            p = palettes(b)
            npal = sum(1 for x in p if len(set(x)) > 3)
        except ValueError:
            npal = 0
        print("%d: %dx%d  banderas=%d escudos=%d plantillas=%d  %d B  paletas_utiles=%d" % (
            rid, h["side"], h["side"], h["nflags"], h["nemblems"], h["ntemplates"],
            len(b), npal))


def extract_one(b, rid, outdir):
    h = parse_header(b)
    side = h["side"]
    if h["nflags"] and h["nemblems"]:
        # 566/570: 3 paletas al final (0 banderas, 1 escudos, 2 plantillas).
        pal = palettes(b)
    elif h["nflags"] or h["nemblems"]:
        # 567/568/571/572: una sola paleta al final, la del grupo presente.
        one = csm1(b[-PAL_SIZE:])
        pal = [one if h["nflags"] else None, one if h["nemblems"] else None, None]
    else:
        # 569/573: 12 mascaras de estilo de bandera sin paleta (indices 1/2).
        streams = find_streams(b, side * side)
        if len(streams) != h["ntemplates"]:
            raise ValueError("%d: %d flujos de mascara, se esperaban %d" % (
                rid, len(streams), h["ntemplates"]))
        d = os.path.join(outdir, "%d_masks" % side)
        os.makedirs(d, exist_ok=True)
        for i, (_p, idx) in enumerate(streams):
            px = bytes(0 if v == 1 else 255 for v in idx)
            save_png_l(d, "%03d.png" % i, px, side)
        return h, len(streams)
    streams = find_streams(b, side * side)
    want = h["nflags"] + h["nemblems"] + h["ntemplates"]
    if len(streams) != want:
        raise ValueError("%d: %d flujos, se esperaban %d" % (rid, len(streams), want))
    groups = [("flags", 0, h["nflags"]), ("emblems", 1, h["nemblems"]),
              ("templates", 2, h["ntemplates"])]
    k = 0
    total = 0
    for name, pi, n in groups:
        if not n:
            continue
        d = os.path.join(outdir, "%d_%s" % (side, name))
        os.makedirs(d, exist_ok=True)
        for i in range(n):
            _p, idx = streams[k]
            k += 1
            save_png(os.path.join(d, "%03d.png" % i), to_rgba(idx, pal[pi]), side)
            total += 1
    return h, total


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("info", help="resumen de las entradas 566-573")
    p.add_argument("cpk")
    p = sub.add_parser("extract", help="extrae PNG a DIR/<lado>_<grupo>/<indice>.png")
    p.add_argument("cpk")
    p.add_argument("dir")
    p.add_argument("--id", action="append", type=int, default=[], help="entrada (repetible)")
    p.add_argument("--todos", action="store_true", help="las 8 entradas 566-573")
    a = ap.parse_args()
    if a.cmd == "info":
        info(a.cpk)
        return 0
    ids = IDS if a.todos else (a.id or [566, 570])
    for rid in ids:
        b = load_entry(a.cpk, rid)
        try:
            h, n = extract_one(b, rid, a.dir)
            print("%d: %dx%d extraidas=%d (banderas %d, escudos %d, plantillas %d)" % (
                rid, h["side"], h["side"], n, h["nflags"], h["nemblems"], h["ntemplates"])
                + ("" if n else " [sin paleta: mascara omitida]"))
        except Exception as e:
            print("%d: ERROR %s" % (rid, e), file=sys.stderr)
            return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
