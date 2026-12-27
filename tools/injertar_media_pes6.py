#!/usr/bin/env python3
"""Injerta un tipo de media (calcetín) de PES 6 PS2 en un cuerpo PS2 .p11m.

PES 6 PS2 (cuerpo 0996, convertido a P6M) trae las 3 categorías de medias que
faltan en PES 2011 PS2 1232 (solo tiene media y larga):
  cat 5 = media larga  (hasta y≈262, sobre la rodilla)
  cat 6 = media media  (hasta y≈217, en la rodilla) + piel de rodilla (0x65 cat 6)
  cat 7 = media corta  (hasta y≈155, media pantorrilla) + piel de pantorrilla
          (0x65 cat 7, y 148..262)
Las piezas se copian del P6M (ya en unidades /16 y con el mismo esqueleto de 19
huesos) y se convierten a vfmt 1; las UV se invierten en V (PES 6 v=0..0.25
equivale a la zona de medias del atlas PES 2011 v=0.74..1.0). El cuerpo base
debe tener ya las medias propias ocultas (p. ej. con --ocultar 0x68:9) o se
retiran aquí si existen (materiales n0068_c09/n0068_c10).

Uso:
  injertar_media_pes6.py CUERPO.p11m BODY0996.p6m --tipo 1|2|3 --salida OUT.p11m
      [--base 0x68 --piel 0x65] [--resumen]
"""
import argparse
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "..", "PES6-RECOMP-PSP", "tools", "p6m"))
import p11m as P  # noqa: E402


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cuerpo", help="cuerpo .p11m vfmt 1 (p. ej. 1232)")
    ap.add_argument("p6m", help="body0996.p6m de PES 6 PS2 (PES6 port)")
    ap.add_argument("--tipo", type=int, choices=(1, 2, 3), required=True,
                    help="1=larga (cat 5), 2=media (cat 6), 3=corta (cat 7)")
    ap.add_argument("--salida", required=True)
    ap.add_argument("--base", type=lambda x: int(x, 0), default=0x68)
    ap.add_argument("--piel", type=lambda x: int(x, 0), default=0x65)
    ap.add_argument("--resumen", action="store_true")
    a = ap.parse_args()
    try:
        import p6m_lib as P6M
    except ImportError:
        sys.exit("falta tools/p6m/p6m_lib.py del port PES6")
    m = P.read_p11m(a.cuerpo)
    g = P.parse_geom(P.block_of(m, P.T_GEOM, 1))
    mats = P.parse_matl(P.block_of(m, P.T_MATL, 1))
    p6 = P6M.read_p6m(open(a.p6m, "rb").read())
    cat = {1: 5, 2: 6, 3: 7}[a.tipo]
    # retirar medias propias del cuerpo base si están
    quit = {"n0068_c09", "n0068_c10"}
    secs = []
    verts = list(g["verts"])
    indices = []
    for s in g["sections"]:
        if mats[s[0]]["name"] in quit:
            continue
        mi, i0, ic, v0, vc, topo, slot, chunk = s
        ni0 = len(indices)
        indices.extend(g["indices"][i0:i0 + ic])
        secs.append((mi, ni0, ic, v0, vc, topo, slot, chunk))
    mats = [(x["name"], x["shader"], x["blend"], x["atest_ref"], x["cull"], x["tex_index"],
             x["flags"], x["src_tex_id"], x["src_slot"], x["src_chunk"],
             tuple(x["base_color"])) for x in mats]
    texs = [(t["tex_id"], t["w"], t["h"], t["format"], t["variant"], list(t["mips"]))
            for t in P.parse_tex(P.block_of(m, P.T_TEX, 1))]
    skin_mat = next(i for i, x in enumerate(mats) if x[8] == 0x65 and x[5] != 0xFFFFFFFF)
    sock_mat = next(i for i, x in enumerate(mats) if x[8] == 0x68 and x[5] != 0xFFFFFFFF)
    piezas = []
    if a.tipo == 3:
        piezas.append((4, "piel cat 7 (pantorrilla)", skin_mat, 0x65, 7))
    elif a.tipo == 2:
        piezas.append((3, "piel cat 6 (rodilla)", skin_mat, 0x65, 6))
    piezas.append({1: 26, 2: 27, 3: 28}[a.tipo] and
                  ({1: 26, 2: 27, 3: 28}[a.tipo], "media cat %d" % cat, sock_mat, 0x68, cat))
    for si, etiqueta, mi, node, ccat in piezas:
        s = p6["sections"][si]
        if s["node"] != node or s["cat"] != ccat:
            raise ValueError("sección %d de %s: node/cat %#x/%d != %#x/%d" %
                             (si, a.p6m, s["node"], s["cat"], node, ccat))
        vi = p6["indices"][s["first_index"]:s["first_index"] + s["index_count"]]
        uniq = {}
        base_v = len(verts)
        base_i = len(indices)
        for u in vi:
            if u in uniq:
                continue
            pos, n, uv, rgba, j, w = p6["vertices"][u]
            js = list(j) + [0] * (4 - len(j))
            ws = list(w) + [0] * (4 - len(w))
            wt = [int(round(x * 32)) for x in ws]
            uniq[u] = len(verts)
            # Solo la media (0x68) invierte V; la piel PES 6 comparte la
            # orientación V de la piel 256x128 de PES 2011 (sin invertir).
            vv = (1.0 - uv[1]) if node == 0x68 else uv[1]
            verts.append((pos[0], pos[1], pos[2],
                          int(round(max(-1.0, min(1.0, n[0])) * 32767.0)),
                          int(round(max(-1.0, min(1.0, n[1])) * 32767.0)),
                          int(round(max(-1.0, min(1.0, n[2])) * 32767.0)), 0,
                          uv[0], vv, 255, 255, 255, 255,
                          js[0], js[1], js[2], js[3], wt[0], wt[1], wt[2], wt[3]))
        for k in range(0, len(vi), 3):
            indices.extend((uniq[vi[k]], uniq[vi[k + 1]], uniq[vi[k + 2]]))
        secs.append((mi, base_i, len(vi), base_v, len(uniq), 3, node, ccat))
        if a.resumen:
            print("  %s: %d v, %d tri" % (etiqueta, len(uniq), len(vi) // 3))
    used = set()
    for s in secs:
        used.update(range(s[3], s[3] + s[4]))
    mn = tuple(min(verts[i][k] for i in used) for k in range(3))
    mx = tuple(max(verts[i][k] for i in used) for k in range(3))
    blocks = [
        (P.T_GEOM, 1, P.build_geom(verts, indices, secs, vertex_format=1)),
        (P.T_MATL, 1, P.build_matl(mats)),
        (P.T_TEX, 1, P.build_tex(texs)),
        (P.T_SKEL, 1, P.block_of(m, P.T_SKEL, 1)),
        (P.T_BOUNDS, 1, P.build_bounds(mn, mx)),
        (P.T_META, 1, P.build_meta([
            ("formato", "P11M 1"), ("tipo", "jugador_cuerpo_media_%d" % a.tipo),
            ("media_pes6", "cat %d (%s)" % (cat, {1: "larga", 2: "media", 3: "corta"}[a.tipo])),
            ("origen_media", "%s secs cat %d" % (os.path.basename(a.p6m), cat))])),
    ]
    raw = P.pack_p11m(blocks, flags=P.FLAG_SKIN)
    open(a.salida, "wb").write(raw)
    ver, flags, bl = P.unpack_p11m(raw)
    model = {"version": ver, "flags": flags, "size": len(raw), "blocks": {}}
    for typ, bver, data, off, size in bl:
        model["blocks"].setdefault(typ, []).append(
            {"version": bver, "data": data, "offset": off, "size": size})
    errs, res = P.validate(model)
    if errs:
        sys.exit("P11M inválido: " + "; ".join(errs))
    print("%s: tipo %d (media %s), %d v, %d tri, %d secs, %d B" % (
        a.salida, a.tipo, {1: "larga", 2: "media", 3: "corta"}[a.tipo],
        len(verts), len(indices) // 3, len(secs), len(raw)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
