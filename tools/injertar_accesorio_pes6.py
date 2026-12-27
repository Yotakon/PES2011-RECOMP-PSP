#!/usr/bin/env python3
"""Injerta la banda del cuello (cuello alto / snood) de PES 6 PS2 en un cuerpo PES 2011 PS2.

PES 2011 PS2 no trae banda del cuello. PES 6 PS2 (cuerpo 0996, convertido a P6M)
la trae en el nodo 0x71, categoria 16 (45 vertices, 51 triangulos, y 587..670,
x±40.4, z -43.9..36.0). Sus UV (u 0.9395..0.9980, v 0.2216..0.3078) caen sobre
el atlas de kit, igual que los demas accesorios 0x71 (polaina, muñequeras,
cintas): en PES 6 esa zona del kit es negra: la banda es siempre negra, asi que se
fuerza color negro (0.05) con la textura solo como sombreado.

La pieza se copia con esqueleto de 19 huesos y unidades /16 comunes a PES 6 y
PES 2011; el cuerpo destino debe tener el atlas de kit embebido (--kit).

Uso:
  injertar_accesorio_pes6.py CUERPO.p11m BODY0996.p6m --tipo cuello --salida OUT.p11m
      [--resumen]
"""
import argparse
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "..", "PES6-RECOMP-PSP", "tools", "p6m"))
import p11m as P  # noqa: E402

# (nodo, cat, etiqueta) en body0996.p6m
TIPOS = {
    "cuello": (0x71, 16, "banda del cuello (snood) PES6 0x71 c16"),
}


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cuerpo", help="cuerpo PES 2011 .p11m con textura de kit (--kit)")
    ap.add_argument("p6m", help="body0996.p6m de PES 6 PS2 (PES6 port)")
    ap.add_argument("--tipo", choices=sorted(TIPOS), default="cuello")
    ap.add_argument("--salida", required=True)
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
    node, cat, etiqueta = TIPOS[a.tipo]
    si = next((i for i, s in enumerate(p6["sections"])
               if s["node"] == node and s["cat"] == cat), None)
    if si is None:
        sys.exit("no existe (0x%x, %d) en %s" % (node, cat, a.p6m))
    kit_idx = next((x["tex_index"] for x in mats
                    if x["tex_index"] != 0xFFFFFFFF and x["src_slot"] in (0x68, 0x6B, 0x0)), None)
    if kit_idx is None:
        sys.exit("el cuerpo no tiene textura de kit embebida: conviertelo con --kit ID")
    s = p6["sections"][si]
    vi = p6["indices"][s["first_index"]:s["first_index"] + s["index_count"]]
    # Ajuste al cuello de la camiseta destino: perfil del borde superior del
    # cuello (n0068_c30) por sector angular (radio interior y altura del borde).
    # Por debajo del borde la banda se mete dentro del cuello (no lo atraviesa);
    # por encima se mantiene visible.
    cx, cz = 0.0, 2.0
    rim = {}
    if a.tipo == "cuello":
        col = [v for sec in g["sections"]
               if (mats[sec[0]]["src_slot"] in (0x68, 0x0) and mats[sec[0]]["src_chunk"] == 30)
               for v in g["verts"][sec[3]:sec[3] + sec[4]]]
        if not col:
            sys.exit("el cuerpo no tiene cuello n0068_c30 para ajustar la banda")
        import math
        bins = {}
        for v in col:
            ang = math.degrees(math.atan2(v[2] - cz, v[0] - cx))
            b = round(ang / 15.0) * 15
            bins.setdefault(b, []).append(v)
        for b, ps in bins.items():
            top = max(p[1] for p in ps)
            band = [p for p in ps if p[1] >= top - 8.0]
            rmin = min(math.hypot(p[0] - cx, p[2] - cz) for p in band)
            rim[b] = (top, rmin)
        # rellena sectores vacios con el vecino mas cercano
        for k in range(-180, 181, 15):
            if k not in rim:
                cand = min(rim, key=lambda x: abs(((x - k + 180) % 360) - 180))
                rim[k] = rim[cand]

    def ajustar_cuello(pos):
        import math
        x, y, z = pos
        ang = math.degrees(math.atan2(z - cz, x - cx))
        b = round(ang / 15.0) * 15
        if b == 180:
            b = -180
        top, rmin = rim[b]
        r = math.hypot(x - cx, z - cz)
        # Toda la banda por dentro del radio interior del cuello (margen 2.5 u):
        # no puede cruzar el cuello ni la camisa; el borde superior asoma por
        # encima del cuello pero sin salirse de su abertura.
        allowed = max(1.0, rmin - 2.5)
        if r > allowed and r > 1e-6:
            f = allowed / r
            x = cx + (x - cx) * f
            z = cz + (z - cz) * f
        return (x, y, z)

    verts = list(g["verts"])
    indices = []
    secs = []
    for sec in g["sections"]:
        mi, i0, ic, v0, vc, topo, slot, chunk = sec
        ni0 = len(indices)
        indices.extend(g["indices"][i0:i0 + ic])
        secs.append((mi, ni0, ic, v0, vc, topo, slot, chunk))
    mats2 = [(x["name"], x["shader"], x["blend"], x["atest_ref"], x["cull"], x["tex_index"],
              x["flags"], x["src_tex_id"], x["src_slot"], x["src_chunk"],
              tuple(x["base_color"])) for x in mats]
    # El snood de PES 6 usa una zona del atlas de kit que alli es negra; el atlas
    # de PES 2011 no tiene esa zona (cae sobre tela del kit), asi que se fuerza
    # color negro (la textura solo aporta el sombreado).
    color = (0.05, 0.05, 0.05, 1.0) if a.tipo == "cuello" else (1.0, 1.0, 1.0, 1.0)
    mats2.append((a.tipo + "_pes6", 0, 1, 1, 1, kit_idx, 0, 0, node, cat, color))
    uniq = {}
    base_v = len(verts)
    base_i = len(indices)
    for u in vi:
        if u in uniq:
            continue
        pos, n, uv, rgba, j, w = p6["vertices"][u]
        if a.tipo == "cuello":
            pos = ajustar_cuello(pos)
        js = list(j) + [0] * (4 - len(j))
        ws = list(w) + [0] * (4 - len(w))
        wt = [int(round(x * 32)) for x in ws]
        uniq[u] = len(verts)
        verts.append((pos[0], pos[1], pos[2],
                      int(round(max(-1.0, min(1.0, n[0])) * 32767.0)),
                      int(round(max(-1.0, min(1.0, n[1])) * 32767.0)),
                      int(round(max(-1.0, min(1.0, n[2])) * 32767.0)), 0,
                      uv[0], uv[1], 255, 255, 255, 255,
                      js[0], js[1], js[2], js[3], wt[0], wt[1], wt[2], wt[3]))
    for k in range(0, len(vi), 3):
        indices.extend((uniq[vi[k]], uniq[vi[k + 1]], uniq[vi[k + 2]]))
    secs.append((len(mats2) - 1, base_i, len(vi), base_v, len(uniq), 3, node, cat))
    used = set()
    for x in secs:
        used.update(range(x[3], x[3] + x[4]))
    mn = tuple(min(verts[i][k] for i in used) for k in range(3))
    mx = tuple(max(verts[i][k] for i in used) for k in range(3))
    blocks = [
        (P.T_GEOM, 1, P.build_geom(verts, indices, secs, vertex_format=1)),
        (P.T_MATL, 1, P.build_matl(mats2)),
        (P.T_TEX, 1, P.block_of(m, P.T_TEX, 1)),
        (P.T_SKEL, 1, P.block_of(m, P.T_SKEL, 1)),
        (P.T_BOUNDS, 1, P.build_bounds(mn, mx)),
        (P.T_META, 1, P.build_meta([
            ("formato", "P11M 1"), ("tipo", "jugador_cuerpo_" + a.tipo),
            ("accesorio", etiqueta), ("origen", os.path.basename(a.p6m))])),
    ]
    raw = P.pack_p11m(blocks, flags=P.FLAG_SKIN)
    open(a.salida, "wb").write(raw)
    ver, flags, bl = P.unpack_p11m(raw)
    model = {"version": ver, "flags": flags, "size": len(raw), "blocks": {}}
    for typ, bver, data, off, size in bl:
        model["blocks"].setdefault(typ, []).append(
            {"version": bver, "data": data, "offset": off, "size": size})
    errs, _r = P.validate(model)
    if errs:
        sys.exit("P11M invalido: " + "; ".join(errs))
    print("%s: %s, %d v, %d tri, %d secs, %d B" % (
        a.salida, etiqueta, len(uniq), len(vi) // 3, len(secs), len(raw)))
    if a.resumen:
        print("  material kit idx %d, UV tal cual PES6 (kit)" % kit_idx)
    return 0


if __name__ == "__main__":
    sys.exit(main())
