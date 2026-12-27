#!/usr/bin/env python3
"""Injerta la manga interior (inner) de PES 6 adaptada al cuerpo PES 2011 PS2 (.p11m).

Adapta el inner de PES 6 PC (tools/p6m/add_inner.py + runtime/common/inner.c):
  - duplica la piel del brazo (equiv. cats 3/31 de PES6 -> 0x65 c04 de PES2011) como
    nodo 0x65 cat 54, con triangulos max|x|>=140 y desplazamiento radial
    off = -4 + 5.5*clamp((|x|-175)/25,0,1) (igual que add_inner.py);
  - duplica la muneca (equiv. cats 34/35 -> 0x65 c26/c27) como cat 55, con el mismo
    desplazamiento y cortada en |x|<=298 (INNER_CUFF); el tramo de piel junto a la mano
    es la piel nativa 0x65 c28/c29 (equiv. a la cat 56 de PES6);
  - UV cilindricas por triangulo (arm_axis/arm_uv de inner.c) y textura 128x256 = color
    dominante de la manga del kit (pes6_inner_dominant) multiplicado por inner_shade
    (PES6 runtime/common/inner_shade.h, 160 = sin cambio).

El cuerpo destino debe tener atlas de kit (p.ej. assets/bodies, --kit) y la geometria
de piel nativa c28/c29; --origen es un .p11m con toda la geometria del mismo cuerpo
(p. ej. assets/players_ps2/bodies/<ID>.p11m). Para usarlo, la configuracion muestra
0x65 c54/c55 y oculta la piel de brazo/muneca tapada (c04/c26/c27; y variantes).

Uso:
  injertar_inner_pes6.py CUERPO.p11m --origen COMPLETO.p11m --salida OUT.p11m
      [--shade ../PES6-RECOMP-PSP/runtime/common/inner_shade.h] [--margen 4.0]
      [--resumen]
"""
import argparse
import math
import os
import re
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import p11m as P  # noqa: E402
from estadio_a_p11m import make_mips  # noqa: E402

INNER_CUFF = 298.0
KNOTS = 7
# Holgura radial (unidades del modelo) para que el inner no atraviese mangas/puño.
# 4.0 cubre los pliegues de la manga (con 2.0 el interior de un triangulo del
# inner aun asomaba 0.35 u en el pliegue x~168 del 1232).
MARGEN_MANGA = 4.0
SLEEVE_GRUPOS = ((0x68, 3), (0x68, 4), (0x6B, 3), (0x6B, 4),
                 (0x6B, 20), (0x6B, 21), (0x6B, 22), (0x6B, 23), (0x7B, 31))


def parse_shade(path):
    txt = open(path, "r", encoding="latin-1").read()
    i = txt.index("inner_shade")
    a = txt.index("{", i)
    b = txt.index("}", a)
    vals = [int(x) for x in re.findall(r"\d+", txt[a + 1:b])]
    if len(vals) != 256 * 128:
        raise ValueError("inner_shade: %d valores (esperados 32768)" % len(vals))
    return vals


def dominant_color(texels):
    hist = {}
    for c in texels:
        r, g, b = c & 255, (c >> 8) & 255, (c >> 16) & 255
        key = ((r >> 4) & 0xF) | ((g >> 4) & 0xF) << 4 | ((b >> 4) & 0xF) << 8
        hist[key] = hist.get(key, 0) + 1
    best = max(hist, key=lambda k: hist[k])
    r = g = b = n = 0
    for c in texels:
        cr, cg, cb = c & 255, (c >> 8) & 255, (c >> 16) & 255
        key = ((cr >> 4) & 0xF) | ((cg >> 4) & 0xF) << 4 | ((cb >> 4) & 0xF) << 8
        if key == best:
            r += cr; g += cg; b += cb; n += 1
    return (r // n, g // n, b // n)


def sample_sleeve_texels(mats, g, texs, kit_idx):
    t = texs[kit_idx]
    w, h = t["w"], t["h"]
    mip = t["mips"][0]
    texels = []
    seen = set()
    for si, sec in enumerate(g["sections"]):
        mi, i0, ic, v0, vc, topo, slot, chunk = sec
        mt = mats[mi]
        if mt["tex_index"] != kit_idx or mt["src_slot"] not in (0x68, 0x6B, 0x0):
            continue
        if mt["src_chunk"] not in (3, 4, 20, 21, 22, 23):
            continue
        vs = g["verts"][v0:v0 + vc]
        idx = g["indices"][i0:i0 + ic]
        for k in range(0, len(idx), 3):
            tri = [idx[k + j] - v0 for j in range(3)]
            uv = [vs[t_][7:9] for t_ in tri]
            px = [(u * (w - 1), v * (h - 1)) for u, v in uv]
            minx = max(0, int(min(p[0] for p in px))); maxx = min(w - 1, int(max(p[0] for p in px)) + 1)
            miny = max(0, int(min(p[1] for p in px))); maxy = min(h - 1, int(max(p[1] for p in px)) + 1)
            x0, y0 = px[0]; x1, y1 = px[1]; x2, y2 = px[2]
            den = (y1 - y2) * (x0 - x2) + (x2 - x1) * (y0 - y2)
            if abs(den) < 1e-9:
                continue
            for y in range(miny, maxy + 1):
                for x in range(minx, maxx + 1):
                    if (x, y) in seen:
                        continue
                    w0 = ((y1 - y2) * (x - x2) + (x2 - x1) * (y - y2)) / den
                    w1 = ((y2 - y0) * (x - x2) + (x0 - x2) * (y - y2)) / den
                    w2 = 1.0 - w0 - w1
                    if w0 < -0.02 or w1 < -0.02 or w2 < -0.02:
                        continue
                    seen.add((x, y))
                    o = (y * w + x) * 4
                    r, gg, b = mip[o], mip[o + 1], mip[o + 2]
                    texels.append(r | (gg << 8) | (b << 16))
    return texels


def arm_axis(pts):
    lo = min(abs(p[0]) for p in pts); hi = max(abs(p[0]) for p in pts)
    my = sum(p[1] for p in pts) / len(pts); mz = sum(p[2] for p in pts) / len(pts)
    cy = []; cz = []
    for k in range(KNOTS):
        band = [p for p in pts if abs((abs(p[0]) - lo) / (hi - lo) - k / (KNOTS - 1)) < 0.11]
        if band:
            ys = [p[1] - my for p in band]; zs = [p[2] - mz for p in band]
            cy.append(my + (min(ys) + max(ys)) / 2.0)
            cz.append(mz + (min(zs) + max(zs)) / 2.0)
        else:
            cy.append(my); cz.append(mz)
    return lo, hi, cy, cz


def arm_uv(frame, p):
    import math
    lo, hi, cy, cz = frame
    t = (abs(p[0]) - lo) / (hi - lo)
    t = 0.0 if t < 0 else 1.0 if t > 1 else t
    k = int(t * (KNOTS - 1))
    if k > KNOTS - 2:
        k = KNOTS - 2
    s = t * (KNOTS - 1) - k
    y = cy[k] + s * (cy[k + 1] - cy[k]); z = cz[k] + s * (cz[k + 1] - cz[k])
    u = math.atan2(y - p[1], p[2] - z) / 6.2831853 + 0.5
    return u, t




def arm_center(frame, x):
    """Centro (y, z) del eje del brazo a la altura x."""
    lo, hi, cy, cz = frame
    t = (abs(x) - lo) / (hi - lo)
    t = 0.0 if t < 0 else 1.0 if t > 1 else t
    k = int(t * (KNOTS - 1))
    if k > KNOTS - 2:
        k = KNOTS - 2
    s = t * (KNOTS - 1) - k
    return cy[k] + s * (cy[k + 1] - cy[k]), cz[k] + s * (cz[k + 1] - cz[k])


def _ray_tri(o, d, a, b, c):
    """Interseccion rayo-triangulo; t>0 o None."""
    e1 = (b[0] - a[0], b[1] - a[1], b[2] - a[2])
    e2 = (c[0] - a[0], c[1] - a[1], c[2] - a[2])
    h = (d[1] * e2[2] - d[2] * e2[1], d[2] * e2[0] - d[0] * e2[2],
         d[0] * e2[1] - d[1] * e2[0])
    det = e1[0] * h[0] + e1[1] * h[1] + e1[2] * h[2]
    if abs(det) < 1e-10:
        return None
    f = 1.0 / det
    sv = (o[0] - a[0], o[1] - a[1], o[2] - a[2])
    u = f * (sv[0] * h[0] + sv[1] * h[1] + sv[2] * h[2])
    if u < -1e-6 or u > 1.0 + 1e-6:
        return None
    q = (sv[1] * e1[2] - sv[2] * e1[1], sv[2] * e1[0] - sv[0] * e1[2],
         sv[0] * e1[1] - sv[1] * e1[0])
    v = f * (d[0] * q[0] + d[1] * q[1] + d[2] * q[2])
    if v < -1e-6 or u + v > 1.0 + 1e-6:
        return None
    t = f * (e2[0] * q[0] + e2[1] * q[1] + e2[2] * q[2])
    return t if t > 1e-6 else None


def _triangulos_grupo(geom, mats, key):
    out = []
    V = geom["verts"]; I = geom["indices"]
    for sec in geom["sections"]:
        mt = mats[sec[0]]
        if (mt["src_slot"], mt["src_chunk"]) != key:
            continue
        for k in range(sec[1], sec[1] + sec[2], 3):
            out.append((V[I[k]][:3], V[I[k + 1]][:3], V[I[k + 2]][:3]))
    return out


def cargar_mangas(g, mats, go, matso):
    """Superficies que el inner no debe atravesar: mangas del cuerpo destino
    (0x68/0x6b) y puño del guante (0x7b c31) del origen."""
    grupos = {}
    for key in SLEEVE_GRUPOS:
        tris = _triangulos_grupo(g, mats, key) if key != (0x7B, 31) else []
        if not tris:
            tris = _triangulos_grupo(go, matso, key)
        if tris:
            grupos[key] = tris
    return grupos


def limitar_a_mangas(p, frame, grupos, margen):
    """Limita el radio del inner al de la superficie exterior mas interna de
    manga/puño a ese x y angulo, con holgura margen. No cambia |x| ni la longitud."""
    x, y, z = p
    a, b = arm_center(frame, x)
    dy, dz = y - a, z - b
    r = math.hypot(dy, dz)
    if r < 1e-6:
        return p, False
    d = (0.0, dy / r, dz / r)
    o = (x, a, b)
    nuevo = r
    for tris in grupos.values():
        hits = []
        for tri in tris:
            t = _ray_tri(o, d, tri[0], tri[1], tri[2])
            if t is not None:
                hits.append(t)
        if hits:
            nuevo = min(nuevo, max(hits) - margen)
    if nuevo < 0.5:
        nuevo = 0.5
    if nuevo < r - 1e-6:
        s = nuevo / r
        return (x, a + dy * s, b + dz * s), True
    return p, False


def main():
    global INNER_CUFF
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cuerpo", help="cuerpo PES 2011 .p11m con textura de kit (p. ej. assets/bodies/ID.p11m)")
    ap.add_argument("--origen", required=True, help=".p11m completo del mismo cuerpo (assets/players_ps2/bodies/ID.p11m)")
    ap.add_argument("--salida", required=True)
    ap.add_argument("--shade", default=os.path.join(os.path.dirname(HERE), "..", "PES6-RECOMP-PSP",
                                                   "runtime", "common", "inner_shade.h"))
    ap.add_argument("--margen", type=float, default=MARGEN_MANGA,
                    help="holgura radial minima dentro de mangas/puño (%.2f)" % MARGEN_MANGA)
    ap.add_argument("--resumen", action="store_true")
    a = ap.parse_args()
    shade = parse_shade(a.shade)
    m = P.read_p11m(a.cuerpo)
    g = P.parse_geom(P.block_of(m, P.T_GEOM, 1))
    mats = P.parse_matl(P.block_of(m, P.T_MATL, 1))
    texs = P.parse_tex(P.block_of(m, P.T_TEX, 1))
    mo = P.read_p11m(a.origen)
    go = P.parse_geom(P.block_of(mo, P.T_GEOM, 1))
    matso = P.parse_matl(P.block_of(mo, P.T_MATL, 1))
    names = [x["name"] for x in mats]
    if any(x["src_slot"] == 0x65 and x["src_chunk"] in (54, 55) for x in mats):
        sys.exit("el cuerpo ya tiene inner (0x65 c54/c55)")
    tiene_28 = any(x["src_slot"] == 0x65 and x["src_chunk"] in (28, 29) for x in mats)
    kit_idx = next((x["tex_index"] for x in mats
                    if x["tex_index"] != 0xFFFFFFFF and x["src_slot"] in (0x68, 0x6B, 0x0)), None)
    if kit_idx is None:
        sys.exit("el cuerpo no tiene textura de kit embebida")
    # geometria fuente de PES2011 PS2 (piel de brazos c04 y munecas c26/c27)
    src = {}
    for sec in go["sections"]:
        mt = matso[sec[0]]
        if mt["src_slot"] == 0x65 and mt["src_chunk"] in (4, 26, 27):
            src.setdefault(mt["src_chunk"], []).append(sec)
    if set(src) != {4, 26, 27}:
        sys.exit("faltan secciones de piel fuente c04/c26/c27 en --origen")
    # color dominante de la manga del kit (texeles reales de las secciones de manga)
    color = dominant_color(sample_sleeve_texels(mats, g, texs, kit_idx))
    # textura inner 128x256 (u vuelta al brazo, v hombro->mano)
    rgba = bytearray(128 * 256 * 4)
    for i in range(128 * 256):
        s = shade[i]
        rgba[4 * i] = min(255, color[0] * s // 160)
        rgba[4 * i + 1] = min(255, color[1] * s // 160)
        rgba[4 * i + 2] = min(255, color[2] * s // 160)
        rgba[4 * i + 3] = 255
    new_tex = {"tex_id": 0x494E4E52, "w": 128, "h": 256, "format": 0, "variant": 0,
               "mips": make_mips(128, 256, bytes(rgba))}
    new_tex_idx = len(texs)
    # preparar geometria nueva
    verts = list(g["verts"])
    indices = []
    secs = []
    for sec in g["sections"]:
        mi, i0, ic, v0, vc, topo, slot, chunk = sec
        ni0 = len(indices)
        indices.extend(g["indices"][i0:i0 + ic])
        secs.append((mi, ni0, ic, v0, vc, topo, slot, chunk))
    # vertices fuente por id global -> dict campos
    def src_sections(chunks):
        out = []
        for c in chunks:
            for sec in src[c]:
                mi, i0, ic, v0, vc, topo, slot, chunk = sec
                out.append((i0, ic, v0, vc))
        return out
    # frame de brazo con todas las secciones fuente c04/c26/c27 (equiv. 3/31/34/35 de PES6)
    all_pts = []
    for c in (4, 26, 27):
        for sec in src[c]:
            v0, vc = sec[3], sec[4]
            all_pts.extend((v[0], v[1], v[2]) for v in go["verts"][v0:v0 + vc])
    frame = arm_axis(all_pts)
    mangas = cargar_mangas(g, mats, go, matso)
    ajustes = [0, 0.0]

    def off_radial(p):
        x, y, z = p
        ring = [q for q in all_pts if abs(q[0] - x) < 20.0]
        if not ring:
            ring = [p]
        my = sum(q[1] for q in ring) / len(ring); mz = sum(q[2] for q in ring) / len(ring)
        dy, dz = y - my, z - mz
        n = (dy * dy + dz * dz) ** 0.5
        if n < 1e-6:
            return (x, y, z)
        off = -4.0 + 5.5 * min(max((abs(x) - 175.0) / 25.0, 0.0), 1.0)
        return (x, y + off * dy / n, z + off * dz / n)

    def vfields(v):
        return list(v)

    def mix_v(a_v, b_v, s):
        vals = []
        for k in range(3):
            vals.append(a_v[k] + s * (b_v[k] - a_v[k]))
        nrm = [a_v[3 + k] + s * (b_v[3 + k] - a_v[3 + k]) for k in range(3)]
        uv = [a_v[7 + k] + s * (b_v[7 + k] - a_v[7 + k]) for k in range(2)]
        rgba = [int(a_v[9 + k] + s * (b_v[9 + k] - a_v[9 + k]) + 0.5) for k in range(4)]
        # mezcla de pesos/joints como inner.c mix, escala 4096
        wj = {}
        for src_v, f in ((a_v, 1.0 - s), (b_v, s)):
            for k in range(4):
                j = src_v[13 + k]; w = src_v[17 + k] * f
                if w > 0:
                    wj[j] = wj.get(j, 0.0) + w
        top = sorted(wj.items(), key=lambda kv: -kv[1])[:4]
        tot = sum(w for _, w in top) or 1.0
        joints = [0, 0, 0, 0]; weights = [0, 0, 0, 0]
        left = 4096
        for k, (j, w) in enumerate(top):
            q = left if k == len(top) - 1 else int(round(w * 4096.0 / tot))
            joints[k] = j; weights[k] = q; left -= q
        return (vals[0], vals[1], vals[2],
                int(round(nrm[0])), int(round(nrm[1])), int(round(nrm[2])), 0,
                uv[0], uv[1], rgba[0], rgba[1], rgba[2], rgba[3],
                joints[0], joints[1], joints[2], joints[3],
                weights[0], weights[1], weights[2], weights[3])

    def add_inner_section(chunks, cat, clip_cuff):
        nonlocal verts, indices
        base_v = len(verts); base_i = len(indices); ntri_added = 0
        for i0, ic, v0, vc in src_sections(chunks):
            idx = go["indices"][i0:i0 + ic]
            for k in range(0, len(idx), 3):
                tri = [idx[k + j] - v0 for j in range(3)]
                vs = [go["verts"][v0 + t] for t in tri]
                if not clip_cuff and max(abs(v[0]) for v in vs) < 140.0:
                    continue
                ps = [off_radial(v[:3]) for v in vs]
                fields = [vfields(v) for v in vs]
                for f, p in zip(fields, ps):
                    f[0], f[1], f[2] = p
                if clip_cuff:
                    poly = []
                    for e in range(3):
                        i = fields[e]; j = fields[(e + 1) % 3]
                        xi, xj = abs(i[0]), abs(j[0])
                        ini = xi <= INNER_CUFF; inj = xj <= INNER_CUFF
                        if ini:
                            poly.append(i)
                        if ini != inj and xi != INNER_CUFF and xj != INNER_CUFF:
                            poly.append(mix_v(i, j, (INNER_CUFF - xi) / (xj - xi)))
                    if len(poly) < 3:
                        continue
                    tris = [(poly[0], poly[t], poly[t + 1]) for t in range(1, len(poly) - 1)]
                else:
                    tris = [(fields[0], fields[1], fields[2])]
                for tri_v in tris:
                    if len({(round(q[0], 3), round(q[1], 3), round(q[2], 3)) for q in tri_v}) < 3:
                        continue
                    # limitar el inner dentro de mangas/puño (sin cambiar |x|)
                    tri_aj = []
                    for q in tri_v:
                        pn, ch = limitar_a_mangas(q[:3], frame, mangas, a.margen)
                        if ch:
                            ajustes[0] += 1
                            dist = ((pn[0] - q[0]) ** 2 + (pn[1] - q[1]) ** 2 +
                                    (pn[2] - q[2]) ** 2) ** 0.5
                            if dist > ajustes[1]:
                                ajustes[1] = dist
                            q = (pn[0], pn[1], pn[2]) + tuple(q[3:])
                        tri_aj.append(q)
                    tri_v = tri_aj
                    # UV cilindricas por triangulo con costura
                    uvs = [arm_uv(frame, q[:3]) for q in tri_v]
                    us = [u for u, v in uvs]; lo = min(us); hi = max(us)
                    for q, (u, v) in zip(tri_v, uvs):
                        uu = u + (1.0 if hi - lo > 0.5 and u < 0.5 else 0.0)
                        verts.append((q[0], q[1], q[2], q[3], q[4], q[5], q[6],
                                      uu, v, q[9], q[10], q[11], q[12],
                                      q[13], q[14], q[15], q[16],
                                      q[17], q[18], q[19], q[20]))
                    indices.extend((len(verts) - 3, len(verts) - 2, len(verts) - 1))
                    ntri_added += 1
        secs.append((len(mats), base_i, len(indices) - base_i, base_v, len(verts) - base_v,
                     3, 0x65, cat))
        return len(verts) - base_v, ntri_added

    mats2 = [(x["name"], x["shader"], x["blend"], x["atest_ref"], x["cull"], x["tex_index"],
              x["flags"], x["src_tex_id"], x["src_slot"], x["src_chunk"],
              tuple(x["base_color"])) for x in mats]
    mats2.append(("n0065_c54_inner", 0, 1, 1, 1, new_tex_idx, 0, 0, 0x65, 54, (1.0, 1.0, 1.0, 1.0)))
    v54, t54 = add_inner_section((4,), 54, False)
    mats2.append(("n0065_c55_inner", 0, 1, 1, 1, new_tex_idx, 0, 0, 0x65, 55, (1.0, 1.0, 1.0, 1.0)))
    v55, t55 = add_inner_section((26, 27), 55, True)
    v56 = t56 = 0
    notas_inner = "0x65 c54 (brazo) + c55 (muneca |x|<=298)"
    if not tiene_28:
        # fallback PES6 exacto: piel desde el puño hasta la mano como cat 56 (de c26/c27, |x|>=298)
        skin_tex = next((x["tex_index"] for x in mats if x["src_slot"] == 0x65 and x["tex_index"] != 0xFFFFFFFF), None)
        if skin_tex is None:
            sys.exit("el cuerpo no tiene piel c28/c29 ni textura de piel para el tramo tras el puño")
        mats2.append(("n0065_c56_inner_wrist", 0, 1, 1, 1, skin_tex, 0, 0, 0x65, 56, (1.0, 1.0, 1.0, 1.0)))
        base_v56 = len(verts); base_i56 = len(indices); nt56 = 0
        for i0, ic, v0, vc in src_sections((26, 27)):
            idx = go["indices"][i0:i0 + ic]
            for k in range(0, len(idx), 3):
                tri = [idx[k + j] - v0 for j in range(3)]
                fs = [vfields(go["verts"][v0 + t]) for t in tri]
                poly = []
                for e in range(3):
                    i = fs[e]; j = fs[(e + 1) % 3]
                    xi, xj = abs(i[0]), abs(j[0])
                    ini = xi >= INNER_CUFF; inj = xj >= INNER_CUFF
                    if ini:
                        poly.append(i)
                    if ini != inj and xi != INNER_CUFF and xj != INNER_CUFF:
                        poly.append(mix_v(i, j, (INNER_CUFF - xi) / (xj - xi)))
                if len(poly) < 3:
                    continue
                for t in range(1, len(poly) - 1):
                    for q in (poly[0], poly[t], poly[t + 1]):
                        verts.append((q[0], q[1], q[2], q[3], q[4], q[5], q[6], q[7], q[8],
                                      q[9], q[10], q[11], q[12], q[13], q[14], q[15], q[16],
                                      q[17], q[18], q[19], q[20]))
                    indices.extend((len(verts) - 3, len(verts) - 2, len(verts) - 1))
                    nt56 += 1
        if nt56:
            secs.append((len(mats2) - 1, base_i56, len(indices) - base_i56, base_v56,
                         len(verts) - base_v56, 3, 0x65, 56))
            v56, t56 = len(verts) - base_v56, nt56
            notas_inner += " + c56 (piel tras puño, generada de c26/c27)"
    texs2 = [(t["tex_id"], t["w"], t["h"], t["format"], t["variant"], list(t["mips"])) for t in texs]
    texs2.append((new_tex["tex_id"], new_tex["w"], new_tex["h"], new_tex["format"],
                  new_tex["variant"], list(new_tex["mips"])))
    used = set()
    for s in secs:
        used.update(range(s[3], s[3] + s[4]))
    mn = tuple(min(verts[i][k] for i in used) for k in range(3))
    mx = tuple(max(verts[i][k] for i in used) for k in range(3))
    meta = [(k, v) for k, v in P.parse_meta(P.block_of(m, P.T_META, 1))] if hasattr(P, "parse_meta") else []
    meta = [
        ("formato", "P11M 1"), ("tipo", "jugador_cuerpo_inner_pes6"),
        ("color_manga", "%02x%02x%02x" % color),
        ("inner", notas_inner),
    ]
    blocks = [
        (P.T_GEOM, 1, P.build_geom(verts, indices, secs, vertex_format=1)),
        (P.T_MATL, 1, P.build_matl(mats2)),
        (P.T_TEX, 1, P.build_tex(texs2)),
        (P.T_SKEL, 1, P.block_of(m, P.T_SKEL, 1)),
        (P.T_BOUNDS, 1, P.build_bounds(mn, mx)),
        (P.T_META, 1, P.build_meta(meta)),
    ]
    raw = P.pack_p11m(blocks, flags=P.FLAG_SKIN)
    open(a.salida, "wb").write(raw)
    ver, fl, bl = P.unpack_p11m(raw)
    model = {"version": ver, "flags": fl, "size": len(raw), "blocks": {}}
    for typ, bver, data, off, size in bl:
        model["blocks"].setdefault(typ, []).append(
            {"version": bver, "data": data, "offset": off, "size": size})
    errs, _ = P.validate(model)
    if errs:
        sys.exit("P11M invalido: " + "; ".join(errs))
    print("%s: inner PES6 adaptado, color manga #%02x%02x%02x, c54 %d v/%d t, c55 %d v/%d t%s, %d B" % (
        a.salida, color[0], color[1], color[2], v54, t54, v55, t55,
        (", c56 %d v/%d t" % (v56, t56)) if t56 else "", len(raw)))
    if a.resumen:
        print("  frame brazo: |x| %.1f..%.1f, puño %.0f" % (frame[0], frame[1], INNER_CUFF))
        print("  inner limitado a mangas/puño: %d vertices (max %.2f u, margen %.2f)" % (
            ajustes[0], ajustes[1], a.margen))
    return 0


if __name__ == "__main__":
    sys.exit(main())
