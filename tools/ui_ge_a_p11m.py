#!/usr/bin/env python3
"""Convierte la capa 2D (primitivas "through") de un volcado GE v2 a .p11m + MVP para P11VK.

Las posiciones through ya son pixeles de la pantalla 480x272 y las UV son texeles, asi que no
hay proyeccion: el MVP mapea pixeles al clip de render_test. Sprites (tipo 6) se expanden a dos
triangulos con las mismas reglas que draw_sprite de ge.c (color del segundo vertice). Solo admite
el estado observado en los menus (modulate, mezcla alfa normal, alpha test GREATER 0, sin mips);
cualquier otro estado aborta, no se aproxima. Las primitivas de borrado (clearmode) se omiten:
su color se pasa a render_test con --fondo (se imprime).

Uso: ui_ge_a_p11m.py VOLCADO.ged SALIDA.p11m --tex-dir DIR --mvp SALIDA.mvp [--vblank V]
"""
import argparse
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import p11m as P
import ge_drawdump as G
from estadio_a_p11m import make_mips
from jugador_ge_a_p11m import ruta_textura

# pixel (x, y) -> clip; column-major. render_test voltea filas al escribir el PPM.
MVP = (2 / 480, 0, 0, 0, 0, -2 / 272, 0, 0, 0, 0, 0, 0, -1, 1, 0.5, 1)


def color(d, v):
    if d["fcol"] >= 4:
        return tuple(v["col"])
    a = d["ambient_color"]
    return (a & 255, (a >> 8) & 255, (a >> 16) & 255, (a >> 24) & 255)


def comprobar(d):
    def mal(que):
        sys.exit("ui_ge_a_p11m: %s no soportado (seq %d)" % (que, d["seq"]))
    if d["type"] not in (3, 4, 5, 6):
        mal("tipo de primitiva %d" % d["type"])
    if d["blend"] and (d["blend_a"], d["blend_b"], d["blend_eq"]) != (2, 3, 0):
        mal("mezcla")
    if d["atest"] and (d["atest_func"], d["atest_ref"]) != (6, 0):
        mal("alpha test")
    if d["tex_en"] and (d["tex_func"] != 0 or d["tex_flags"] & 16):
        mal("funcion de textura o mipmap")
    if d["fog"] and not d["fthrough"]:
        mal("niebla")


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("volcado")
    ap.add_argument("salida")
    ap.add_argument("--tex-dir", required=True)
    ap.add_argument("--mvp", required=True)
    ap.add_argument("--vblank", type=int, help="por defecto, el primero del volcado")
    a = ap.parse_args()
    ps = G.leer(a.volcado)
    if not ps or not ps[0].get("v2"):
        sys.exit("ui_ge_a_p11m: se necesita un volcado P11GEDM2")
    vb = a.vblank if a.vblank is not None else ps[0]["vblank"]
    ps = [d for d in ps if d["vblank"] == vb]
    verts, idx, sections, mats, texs, matkeys, texkeys = [], [], [], [], [], {}, {}
    fondo, dithers, omitidas3d = None, set(), 0
    for d in ps:
        if not d["fthrough"]:
            omitidas3d += 1
            continue
        lay = G.layout(d)
        vs = [G.dec_vert(d, lay, raw) for _, raw in d["verts_raw"]]
        if d["clearmode"] & 1:
            if idx:
                sys.exit("ui_ge_a_p11m: borrado despues de dibujar (seq %d) no soportado" % d["seq"])
            fondo = color(d, vs[-1])
            continue
        comprobar(d)
        if d["dither_enable"]:
            dithers.add(tuple(d["dither_mat"]))
        tkey = None
        if d["tex_en"]:
            tkey = (d["tex_addr"], d["tex_clut"], d["tex_w"], d["tex_h"], d["tex_fmt"])
            if tkey not in texkeys:
                raw = open(ruta_textura(a.tex_dir, d), "rb").read()
                if len(raw) != d["tex_w"] * d["tex_h"] * 4:
                    sys.exit("ui_ge_a_p11m: textura de tamano inesperado (seq %d)" % d["seq"])
                texkeys[tkey] = len(texs)
                texs.append((d["tex_addr"], d["tex_w"], d["tex_h"], 0, 0,
                             make_mips(d["tex_w"], d["tex_h"], raw)))
        key = (tkey, d["blend"], d["atest"], d["tex_flags"] if tkey else 0)
        if key not in matkeys:
            matkeys[key] = len(mats)
            mats.append(("ui%d" % len(mats), 0, int(bool(d["blend"])), int(bool(d["atest"])), 0,
                         texkeys[tkey] if tkey else 0xFFFFFFFF, key[3],
                         d["tex_addr"] if tkey else 0, 0, 0, (1.0, 1.0, 1.0, 1.0)))

        def vert(x, y, u, v, c):
            tw, th = (d["tex_w"], d["tex_h"]) if tkey else (1, 1)
            return (x, y, 0.0, u / tw, v / th) + c

        base_v, base_i, n = len(verts), len(idx), len(vs)
        if d["type"] == 6:
            for i in range(0, n - 1, 2):
                p, q = vs[i], vs[i + 1]
                (x0, y0), (x1, y1) = p["p"][:2], q["p"][:2]
                (u0, v0), (u1, v1) = p["uv"], q["uv"]
                c = color(d, q)
                k = len(verts)
                verts += [vert(x0, y0, u0, v0, c), vert(x1, y0, u1, v0, c),
                          vert(x1, y1, u1, v1, c), vert(x0, y1, u0, v1, c)]
                idx += [k, k + 1, k + 2, k, k + 2, k + 3]
        else:
            verts += [vert(v["p"][0], v["p"][1], v["uv"][0], v["uv"][1], color(d, v)) for v in vs]
            if d["type"] == 3:
                tris = [(i, i + 1, i + 2) for i in range(0, n - 2, 3)]
            elif d["type"] == 4:
                tris = [(i, i + 1, i + 2) if i % 2 == 0 else (i + 1, i, i + 2) for i in range(n - 2)]
            else:
                tris = [(0, i, i + 1) for i in range(1, n - 1)]
            idx += [base_v + k for t in tris for k in t]
        if len(idx) > base_i:
            sections.append((matkeys[key], base_i, len(idx) - base_i, base_v,
                             len(verts) - base_v, 3, 0, d["seq"]))
    if not idx:
        sys.exit("ui_ge_a_p11m: no hay primitivas 2D en el vblank %d" % vb)
    if len(dithers) > 1:
        sys.exit("ui_ge_a_p11m: varias matrices de dither en el cuadro")
    mn = [min(v[k] for v in verts) for k in range(3)]
    mx = [max(v[k] for v in verts) for k in range(3)]
    blob = P.pack_p11m([
        (P.T_GEOM, 1, P.build_geom(verts, idx, sections, vertex_format=0)),
        (P.T_MATL, 1, P.build_matl(mats)),
        (P.T_TEX, 1, P.build_tex(texs)),
        (P.T_BOUNDS, 1, P.build_bounds(mn, mx)),
        (P.T_META, 1, P.build_meta([("origen", "GE 2D vblank %d" % vb)])),
    ], flags=getattr(P, "FLAG_GE_TEX", 32))
    with open(a.salida, "wb") as f:
        f.write(blob)
    errs, _ = P.validate(P.read_p11m(a.salida))
    if errs:
        sys.exit("ui_ge_a_p11m: .p11m invalido: " + "; ".join(errs))
    with open(a.mvp, "w") as f:
        f.write(" ".join("%.9g" % x for x in MVP) + "\n")
    print("2D: %d vertices, %d triangulos, %d materiales, %d texturas; 3D omitidas %d"
          % (len(verts), len(idx) // 3, len(mats), len(texs), omitidas3d))
    print("fondo=%s" % ",".join("%.6f" % (c / 255) for c in (fondo or (0, 0, 0, 255))))
    print("dither=%s" % (",".join("0x%04x" % x for x in dithers.pop()) if dithers else ""))


if __name__ == "__main__":
    main()
