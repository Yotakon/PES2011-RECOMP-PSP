#!/usr/bin/env python3
"""Elige el tipo de media (larga/media/corta) de un cuerpo PS2 .p11m.

En PES 2011 PS2 el cuerpo 1232 ya trae dos medias nativas:
  tipo 1 = larga  -> n0068_c10 (y 70..257, cubre la rodilla)   (nativa)
  tipo 2 = media  -> n0068_c09 (y 70..217, bajo la rodilla)    (nativa)
La tipo 3 (corta, media pantorrilla) no existe en PES 2011 PS2; se injerta del
PES 6 PS2 body0996 (convertido a P6M), que trae las 3:
  cat 5 = larga  (y 70..262)  [no se usa: la nativa es c10]
  cat 6 = media  (y 70..217) + piel de rodilla 0x65 cat 6  [no se usa: la nativa es c09]
  cat 7 = corta  (y 70..155) + piel de pantorrilla 0x65 cat 7 (y 148..262)
Para la corta se retiran las medias nativas y la piel de rodilla nativa (0x65
c09); se conserva el muslo nativo (0x65 c05, y 255..354). La media PES 6 se
remapea linealmente al rectángulo UV de la media nativa de PES 2011:
  PES 6 cat 5/6/7: u 0.7207..0.9473, v 0.0011..0.2461 (v alta = tobillo)
  PES 2011 c09/c10: u 0.6208..0.9958, v 0.7422..0.9348 (v alta = tobillo)
sin invertir V. La piel PES 6 comparte la orientación de la textura de piel
256x128 de PES 2011 (UV sin cambios).

Uso:
  injertar_media_pes6.py CUERPO.p11m [BODY0996.p6m] --tipo 1|2|3 --salida OUT.p11m
      [--base 0x68 --piel 0x65] [--resumen]
  (BODY0996.p6m solo es necesario para --tipo 3)
"""
import argparse
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "..", "PES6-RECOMP-PSP", "tools", "p6m"))
import p11m as P  # noqa: E402

# Rectángulo UV de la media nativa PES 2011 (c09/c10) y de la media PES 6 cat 7.
UV2011 = (0.6208, 0.9958, 0.7422, 0.9348)  # u0, u1, v0, v1
UV_P6 = (0.7207, 0.9473, 0.0011, 0.2461)   # u0, u1, v0, v1


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cuerpo", help="cuerpo .p11m vfmt 1 (p. ej. 1232)")
    ap.add_argument("p6m", nargs="?", help="body0996.p6m de PES 6 PS2 (solo tipo 3)")
    ap.add_argument("--tipo", type=int, choices=(1, 2, 3), required=True,
                    help="1=larga nativa (c10), 2=media nativa (c09), 3=corta PES6 cat 7")
    ap.add_argument("--salida", required=True)
    ap.add_argument("--base", type=lambda x: int(x, 0), default=0x68,
                    help="nodo de la media (0x68)")
    ap.add_argument("--piel", type=lambda x: int(x, 0), default=0x65,
                    help="nodo de la piel (0x65)")
    ap.add_argument("--resumen", action="store_true")
    a = ap.parse_args()
    if a.tipo == 3 and not a.p6m:
        ap.error("--tipo 3 necesita BODY0996.p6m (media corta PES 6)")
    p6 = None
    if a.tipo == 3:
        try:
            import p6m_lib as P6M
        except ImportError:
            sys.exit("falta tools/p6m/p6m_lib.py del port PES6")
        p6 = P6M.read_p6m(open(a.p6m, "rb").read())
    m = P.read_p11m(a.cuerpo)
    g = P.parse_geom(P.block_of(m, P.T_GEOM, 1))
    mats = P.parse_matl(P.block_of(m, P.T_MATL, 1))
    names = [x["name"] for x in mats]
    if a.tipo == 1:
        quit = {"n0068_c09", "n0065_c09"}  # larga: queda c10; piel de rodilla dentro
    elif a.tipo == 2:
        quit = {"n0068_c10"}               # media: queda c09; piel de rodilla visible
    else:
        quit = {"n0068_c09", "n0068_c10", "n0065_c09"}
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
    origen = "nativa"
    if a.tipo == 3:
        skin_mat = next(i for i, x in enumerate(mats) if x[8] == a.piel and x[5] != 0xFFFFFFFF)
        sock_mat = next(i for i, x in enumerate(mats) if x[8] == a.base and x[5] != 0xFFFFFFFF)
        piezas = [
            (4, "piel cat 7 (pantorrilla)", skin_mat, a.piel, 7),
            (28, "media cat 7 (corta)", sock_mat, a.base, 7),
        ]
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
                if node == a.base:
                    # Media: remapear al rectángulo UV de la media nativa PES 2011
                    uu = UV2011[0] + (uv[0] - UV_P6[0]) * (UV2011[1] - UV2011[0]) / (UV_P6[1] - UV_P6[0])
                    vv = UV2011[2] + (uv[1] - UV_P6[2]) * (UV2011[3] - UV2011[2]) / (UV_P6[3] - UV_P6[2])
                    uu = max(UV2011[0], min(UV2011[1], uu))
                    vv = max(UV2011[2], min(UV2011[3], vv))
                else:
                    uu, vv = uv[0], uv[1]  # piel: misma orientación que 2011
                verts.append((pos[0], pos[1], pos[2],
                              int(round(max(-1.0, min(1.0, n[0])) * 32767.0)),
                              int(round(max(-1.0, min(1.0, n[1])) * 32767.0)),
                              int(round(max(-1.0, min(1.0, n[2])) * 32767.0)), 0,
                              uu, vv, 255, 255, 255, 255,
                              js[0], js[1], js[2], js[3], wt[0], wt[1], wt[2], wt[3]))
            for k in range(0, len(vi), 3):
                indices.extend((uniq[vi[k]], uniq[vi[k + 1]], uniq[vi[k + 2]]))
            secs.append((mi, base_i, len(vi), base_v, len(uniq), 3, node, ccat))
            if a.resumen:
                print("  %s: %d v, %d tri" % (etiqueta, len(uniq), len(vi) // 3))
        origen = "%s secs cat 7" % os.path.basename(a.p6m)
    elif a.resumen:
        print("  media %s nativa (%s)" % ({1: "larga", 2: "media"}[a.tipo],
              "n0068_c10" if a.tipo == 1 else "n0068_c09"))
    used = set()
    for s in secs:
        used.update(range(s[3], s[3] + s[4]))
    mn = tuple(min(verts[i][k] for i in used) for k in range(3))
    mx = tuple(max(verts[i][k] for i in used) for k in range(3))
    label = {1: "larga", 2: "media", 3: "corta"}[a.tipo]
    blocks = [
        (P.T_GEOM, 1, P.build_geom(verts, indices, secs, vertex_format=1)),
        (P.T_MATL, 1, P.build_matl(mats)),
        (P.T_TEX, 1, P.build_tex(texs)),
        (P.T_SKEL, 1, P.block_of(m, P.T_SKEL, 1)),
        (P.T_BOUNDS, 1, P.build_bounds(mn, mx)),
        (P.T_META, 1, P.build_meta([
            ("formato", "P11M 1"), ("tipo", "jugador_cuerpo_media_%d" % a.tipo),
            ("media", label), ("origen_media", origen)])),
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
        a.salida, a.tipo, label, len(verts), len(indices) // 3, len(secs), len(raw)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
