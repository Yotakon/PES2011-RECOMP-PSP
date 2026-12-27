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
c09); se conserva el muslo nativo (0x65 c05, y 255..354). La media corta usa
el recorte de la media nativa n0068_c09 hasta su anillo de pantorrilla
existente (y<=156.1; quedan tobillo + pantorrilla, se eliminan los anillos
>=166), sin generar vértices; sus UV V se remapean del tramo nativo
v 0.841..0.935 al atlas completo de media v 0.7422..0.9348 (mismo rango que
la media PES 6 cat 7, para que el puño rojo quede arriba). El borde del
recorte se suelda al anillo inferior de la piel PES 6 y ambos se llevan al
plano mínimo-cuadrado de ese anillo (y = 152,59 - 0,0622*z): elimina el pico
lateral de 4 u (x±67,2, y=148) y deja el contorno continuo. La piel de
pantorrilla (y 148..262) sí se toma de PES 6 cat 7 (misma orientación V que
la textura de piel 256x128 de PES 2011). El recorte nativo conserva la forma,
pesos y esqueleto de PES 2011 (el calcetín PES 6 cat 7 era de 36 tri frente a
94 del nativo y se veía como un tubo).

Uso:
  injertar_media_pes6.py CUERPO.p11m [BODY0996.p6m] --tipo 1|2|3 --salida OUT.p11m
      [--base 0x68 --piel 0x65] [--resumen]
  (BODY0996.p6m solo es necesario para --tipo 3)
"""
import argparse
import math
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "..", "PES6-RECOMP-PSP", "tools", "p6m"))
import p11m as P  # noqa: E402

# Rectángulo UV de la media nativa PES 2011 (c09/c10: v 0.7422..0.9348) y
# anclas del recorte corto (anillo de pantorrilla de c09 v=0.841..0.935).
UV2011 = (0.6208, 0.9958, 0.7422, 0.9348)  # u0, u1, v0, v1
Y_CORTE_CORTA = 160.0  # corta el nativo c09 antes de los anillos >=166 (conserva tobillo<=74 y pantorrilla 151.9..156.1)


def remapear_v_nativo(v):
    """v de c09 en el tramo tobillo (0.9348) .. anillo pantorrilla (0.841) al atlas completo."""
    return UV2011[2] + (v - 0.841) * (UV2011[3] - UV2011[2]) / (0.9348 - 0.841)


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
    ap.add_argument("--origen", help=".p11m completo del mismo cuerpo si el destino no trae n0068_c09 (p. ej. assets/players_ps2/bodies/ID.p11m)")
    ap.add_argument("--resumen", action="store_true")
    a = ap.parse_args()
    if a.tipo == 3 and not a.p6m:
        ap.error("--tipo 3 necesita BODY0996.p6m (piel de pantorrilla PES 6)")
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
    nat_sock = next((s for s in g["sections"] if mats[s[0]]["name"] == "n0068_c09"), None)
    nat_geom = g
    if nat_sock is None and a.tipo == 3 and a.origen:
        mo = P.read_p11m(a.origen)
        go = P.parse_geom(P.block_of(mo, P.T_GEOM, 1))
        matso = P.parse_matl(P.block_of(mo, P.T_MATL, 1))
        nat_sock = next((s for s in go["sections"] if matso[s[0]]["name"] == "n0068_c09"), None)
        nat_geom = go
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
        if nat_sock is None:
            sys.exit("el cuerpo no tiene n0068_c09 nativo; pasa --origen con la geometria completa")
        skin_mat = next(i for i, x in enumerate(mats) if x[8] == a.piel and x[5] != 0xFFFFFFFF)
        sock_mat = next((i for i, x in enumerate(mats) if x[0] == "n0068_c09"), None)
        if sock_mat is None:
            sock_mat = next((i for i, x in enumerate(mats)
                             if x[5] != 0xFFFFFFFF and x[8] in (0x68, 0x6B, 0x0)), None)
        if sock_mat is None:
            sys.exit("el cuerpo no tiene material de kit para la media")
        ps = p6["sections"][4]
        if ps["node"] != a.piel or ps["cat"] != 7:
            raise ValueError("sección 4 de %s: node/cat %#x/%d != %#x/7" %
                             (a.p6m, ps["node"], ps["cat"], a.piel))
        # Anillo inferior de la piel PES 6 (y<=160): el anillo real tiene un pico
        # lateral (x=±67.2, y=148, 4 u por debajo del resto). Se ajusta su plano
        # mínimo-cuadrado y = a + c*z (simétrico en x) y se aplica a la piel y a
        # la media: contorno continuo, sin recortes en punta.
        _, i0, ic, v0, vc, topo, slot, chunk = nat_sock
        nvs = nat_geom["verts"][v0:v0 + vc]
        used_skin = set(p6["indices"][ps["first_index"]:ps["first_index"] + ps["index_count"]])
        ring_pts = []
        for u in used_skin:
            p = p6["vertices"][u][0]
            if p[1] <= 160.0 and not any(abs(p[0] - q[0]) < 0.05 and abs(p[1] - q[1]) < 0.05 and
                                         abs(p[2] - q[2]) < 0.05 for q in ring_pts):
                ring_pts.append(p)
        nr = len(ring_pts)
        sz = sum(p[2] for p in ring_pts)
        sy = sum(p[1] for p in ring_pts)
        szz = sum(p[2] * p[2] for p in ring_pts)
        szy = sum(p[2] * p[1] for p in ring_pts)
        c_plano = (nr * szy - sz * sy) / (nr * szz - sz * sz)
        a_plano = (sy - c_plano * sz) / nr

        def inclinar(p):
            return (p[0], a_plano + c_plano * p[2], p[2])

        skin_ring = {}
        for p in ring_pts:
            leg = -1 if p[0] < 0 else 1
            skin_ring.setdefault(leg, []).append(inclinar(p))
        # Piel de pantorrilla PES 6 cat 7 (sec 4), UV sin cambios.
        vi = p6["indices"][ps["first_index"]:ps["first_index"] + ps["index_count"]]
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
            if pos[1] <= 160.0:
                px, py, pz = inclinar(pos)
            else:
                px, py, pz = pos
            verts.append((px, py, pz,
                          int(round(max(-1.0, min(1.0, n[0])) * 32767.0)),
                          int(round(max(-1.0, min(1.0, n[1])) * 32767.0)),
                          int(round(max(-1.0, min(1.0, n[2])) * 32767.0)), 0,
                          uv[0], uv[1], 255, 255, 255, 255,
                          js[0], js[1], js[2], js[3], wt[0], wt[1], wt[2], wt[3]))
        for k in range(0, len(vi), 3):
            indices.extend((uniq[vi[k]], uniq[vi[k + 1]], uniq[vi[k + 2]]))
        secs.append((skin_mat, base_i, len(vi), base_v, len(uniq), 3, a.piel, 7))
        if a.resumen:
            print("  piel cat 7 (pantorrilla PES6, borde plano y=%.2f%+.4f*z): %d v, %d tri" %
                  (a_plano, c_plano, len(uniq), len(vi) // 3))
        # Media corta: recorte del nativo c09 hasta el anillo de pantorrilla (y<=156.1).
        nidx = nat_geom["indices"][i0:i0 + ic]
        keep = [i for i, v in enumerate(nvs) if v[1] <= Y_CORTE_CORTA]
        idxmap = {}
        base_v = len(verts)
        base_i = len(indices)
        for i in keep:
            v = nvs[i]
            idxmap[i] = len(verts)
            px, py, pz = v[0], v[1], v[2]
            if py >= 140.0:
                # Soldar el anillo superior al borde inclinado de la piel PES 6
                # (mismos 6 puntos por ángulo al remuestrear c09 por ángulo).
                leg = -1 if px < 0 else 1
                a0 = math.atan2(pz, px)
                best = min(skin_ring[leg],
                           key=lambda q: abs(math.atan2(math.sin(math.atan2(q[2], q[0]) - a0),
                                                        math.cos(math.atan2(q[2], q[0]) - a0))))
                px, py, pz = best
            verts.append((px, py, pz, v[3], v[4], v[5], v[6],
                          v[7], remapear_v_nativo(v[8]),
                          v[9], v[10], v[11], v[12],
                          v[13], v[14], v[15], v[16], v[17], v[18], v[19], v[20]))
        n_add = 0
        for k in range(0, len(nidx), 3):
            tri = [t - v0 for t in nidx[k:k + 3]]
            if all(t in idxmap for t in tri):
                indices.extend(idxmap[t] for t in tri)
                n_add += 1
        secs.append((sock_mat, base_i, n_add * 3, base_v, len(idxmap), 3, a.base, 7))
        if a.resumen:
            print("  media corta (recorte nativo c09, y<=%.0f): %d v, %d tri" %
                  (Y_CORTE_CORTA, len(idxmap), n_add))
        origen = "recorte n0068_c09 (y<=%.0f) + piel %s cat 7" % (Y_CORTE_CORTA, os.path.basename(a.p6m))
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
