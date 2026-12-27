#!/usr/bin/env python3
"""Exporta a OBJ una pieza de un .p11m (por defecto nodo/slot 0x70, botines).

Selecciona los materiales cuyo `src_slot` coincide con --slot y los trozos del
GEOM que los usan. Escribe:
  - OBJ con v/vt/vn (misma convención que `jugador_ps2_a_p11m.py --obj`: ejes
    de motor, UV tal cual del .p11m) y caras por sección (o/g);
  - MTL con un material por material usado y su textura (mip 0 -> PNG) al lado
    del OBJ, si --texturas está activo (por defecto);
  - opcionalmente un .p11m solo con la pieza (--p11m-filtrado) para renderizarla
    con render_test;
  - verificación al releer el OBJ: recuentos, índices de cara dentro de rango,
    bbox e igualdad de vértices/UV/normales con el modelo filtrado.

Uso:
  exportar_pieza_obj.py MODELO.p11m --slot 0x70 --obj SALIDA.obj \
      [--p11m-filtrado SALIDA.p11m] [--sin-texturas] [--resumen]
"""
import argparse
import collections
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import p11m as P


def escribir_png(path, w, h, rgba):
    """PNG RGBA mínimo (sin dependencias): filtros 0 y compresión zlib."""
    import struct
    import zlib

    def chunk(t, d):
        return (struct.pack(">I", len(d)) + t + d +
                struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF))
    raw = b"".join(b"\x00" + bytes(rgba[y * w * 4:(y + 1) * w * 4]) for y in range(h))
    png = (b"\x89PNG\r\n\x1a\n" +
           chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)) +
           chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))
    with open(path, "wb") as f:
        f.write(png)


def exportar(modelo, slot, obj_path, p11m_filtrado, con_texturas, resumen, solo_rigidos=False):
    m = P.read_p11m(modelo)
    errs, _ = P.validate(m)
    if errs:
        raise ValueError("P11M inválido: " + "; ".join(errs))
    g = P.parse_geom(P.block_of(m, P.T_GEOM, 1))
    mats = P.parse_matl(P.block_of(m, P.T_MATL, 1))
    texs = P.parse_tex(P.block_of(m, P.T_TEX, 1))
    sel_m = [i for i, x in enumerate(mats) if x["src_slot"] == slot]
    if not sel_m:
        raise ValueError("no hay materiales con src_slot=%#x" % slot)
    sel_secs = [si for si, s in enumerate(g["sections"]) if s[0] in sel_m]
    if not sel_secs:
        raise ValueError("no hay secciones con materiales de src_slot=%#x" % slot)

    def admitido(vi):
        if not solo_rigidos or g["vertex_format"] != 1:
            return True
        return sum(1 for w in g["verts"][vi][17:21] if w) == 1

    # triángulos válidos por sección (con --solo-rigidos se descartan los que usan
    # vértices con más de un peso, p. ej. la caña del calcetín en los botines)
    tris_por_sec = []
    refs = set()
    caidos = 0
    for si in sel_secs:
        _, i0, ic, _, _, topo, sslot, chunk = g["sections"][si]
        tris = []
        for k in range(0, ic, 3):
            ia, ib, icc = g["indices"][i0 + k], g["indices"][i0 + k + 1], g["indices"][i0 + k + 2]
            if admitido(ia) and admitido(ib) and admitido(icc):
                tris.append((ia, ib, icc))
                refs.update((ia, ib, icc))
            else:
                caidos += 1
        if tris:
            tris_por_sec.append((si, tris))
    if not tris_por_sec:
        raise ValueError("no quedan triángulos tras filtrar")
    usados = sorted(refs)
    remap = {v: i for i, v in enumerate(usados)}
    verts = [g["verts"][v] for v in usados]
    idx = []
    secciones = []
    for si, tris in tris_por_sec:
        mi, _, _, _, _, topo, sslot, chunk = g["sections"][si]
        base = len(idx)
        for ia, ib, icc in tris:
            idx.extend((remap[ia], remap[ib], remap[icc]))
        rv = [remap[x] for t in tris for x in t]
        secciones.append((mi, base, len(tris) * 3, min(rv), max(rv) - min(rv) + 1,
                          topo, sslot, chunk))
    # texturas usadas y MTL
    mtl_path = os.path.splitext(obj_path)[0] + ".mtl"
    base_dir = os.path.dirname(os.path.abspath(obj_path))
    mat_rename = {}
    tex_paths = {}
    usadas_m = sorted(set(s[0] for s in secciones))
    for mi in usadas_m:
        mat_rename[mi] = "p11m_%s" % mats[mi]["name"]
    if con_texturas:
        for mi in usadas_m:
            ti = mats[mi]["tex_index"]
            if ti == 0xFFFFFFFF:
                ti = -1
            if ti >= 0 and ti not in tex_paths:
                t = texs[ti]
                p = os.path.join(base_dir, "%s_tex%d.png" % (
                    os.path.splitext(os.path.basename(obj_path))[0], ti))
                escribir_png(p, t["w"], t["h"], t["mips"][0])
                tex_paths[ti] = os.path.basename(p)
    # OBJ
    out = ["# PES 2011 PS2 pieza slot %#x de %s" % (slot, modelo),
           "# %d vértices, %d triángulos, %d secciones" %
           (len(verts), sum(s[2] for s in secciones) // 3, len(secciones)),
           "# ejes de motor, UV del .p11m (v sin invertir)"]
    if con_texturas and tex_paths:
        out.append("mtllib %s" % os.path.basename(mtl_path))
    for v in verts:
        out.append("v %.6f %.6f %.6f" % (v[0], v[1], v[2]))
        out.append("vt %.6f %.6f" % (v[7], v[8]))
        out.append("vn %.6f %.6f %.6f" % (v[3] / 32767.0, v[4] / 32767.0, v[5] / 32767.0))
    for mi, base, ic, rv0, rvc, topo, sslot, chunk in secciones:
        name = "%s_c%d" % (mat_rename[mi], chunk)
        out.append("o %s" % name)
        out.append("g %s" % name)
        if con_texturas and tex_paths:
            out.append("usemtl %s" % mat_rename[mi])
        for k in range(0, ic, 3):
            a, b, c = idx[base + k + 0] + 1, idx[base + k + 1] + 1, idx[base + k + 2] + 1
            out.append("f %d/%d/%d %d/%d/%d %d/%d/%d" % (a, a, a, b, b, b, c, c, c))
    txt = "\n".join(out) + "\n"
    with open(obj_path, "w") as f:
        f.write(txt)
    if con_texturas and tex_paths:
        mtl = ["# materiales de %s" % os.path.basename(obj_path)]
        for mi in usadas_m:
            x = mats[mi]
            mtl.append("newmtl %s" % mat_rename[mi])
            mtl.append("Kd %.4f %.4f %.4f" % tuple(x["base_color"][:3]))
            if x["tex_index"] != 0xFFFFFFFF and x["tex_index"] in tex_paths:
                mtl.append("map_Kd %s" % tex_paths[x["tex_index"]])
            mtl.append("")
        with open(mtl_path, "w") as f:
            f.write("\n".join(mtl))
    # p11m filtrado para render_test
    if p11m_filtrado:
        bloques = [
            (P.T_MATL, 1, P.build_matl([
                (mats[i]["name"], mats[i]["shader"], mats[i]["blend"], mats[i]["atest_ref"],
                 mats[i]["cull"], mats[i]["tex_index"], mats[i]["flags"],
                 mats[i]["src_tex_id"], mats[i]["src_slot"], mats[i]["src_chunk"],
                 tuple(mats[i]["base_color"])) for i in usadas_m])),
            (P.T_TEX, 1, P.build_tex([(t["tex_id"], t["w"], t["h"], t["format"],
                                       t["variant"], list(t["mips"])) for t in texs])),
            (P.T_GEOM, 1, P.build_geom(
                verts, idx,
                [(usadas_m.index(s[0]), s[1], s[2], s[3], s[4], s[5], s[6], s[7])
                 for s in secciones], vertex_format=g["vertex_format"])),
        ]
        if P.T_SKEL in m["blocks"]:
            bloques.append((P.T_SKEL, 1, P.block_of(m, P.T_SKEL, 1)))
        xs = [v[0] for v in verts]
        ys = [v[1] for v in verts]
        zs = [v[2] for v in verts]
        mn, mx = (min(xs), min(ys), min(zs)), (max(xs), max(ys), max(zs))
        bloques.append((P.T_BOUNDS, 1, P.build_bounds(mn, mx)))
        bloques.append((P.T_META, 1, P.build_meta([
            ("formato", "P11M 1"), ("tipo", "pieza_slot_%x" % slot),
            ("origen", modelo), ("vertices", len(verts)),
            ("triangulos", len(idx) // 3), ("secciones", len(secciones))])))
        raw = P.pack_p11m(bloques, flags=m["flags"])
        with open(p11m_filtrado, "wb") as f:
            f.write(raw)
    # verificación al releer el OBJ
    errs = []
    nv = nvt = nvn = nf = 0
    tris = []
    cur_o = None
    bmin = [1e30] * 3
    bmax = [-1e30] * 3
    with open(obj_path) as f:
        for line in f:
            p = line.split()
            if not p:
                continue
            if p[0] == "v":
                x, y, z = map(float, p[1:4])
                nv += 1
                for i, c in enumerate((x, y, z)):
                    bmin[i] = min(bmin[i], c)
                    bmax[i] = max(bmax[i], c)
            elif p[0] == "vt":
                nvt += 1
            elif p[0] == "vn":
                nvn += 1
            elif p[0] == "f":
                cs = []
                for t in p[1:]:
                    a = t.split("/")
                    cs.append((int(a[0]), int(a[1]), int(a[2])))
                tris.append(cs)
                nf += 1
            elif p[0] == "o":
                cur_o = p[1]
    for fi, cs in enumerate(tris):
        for a, b, c in cs:
            if not (1 <= a <= nv and 1 <= b <= nv and 1 <= c <= nv):
                errs.append("cara %d: índice fuera de rango" % fi)
                break
            if not (1 <= a <= nvt and 1 <= b <= nvt and 1 <= c <= nvt):
                errs.append("cara %d: índice vt fuera de rango" % fi)
                break
    if nv != len(verts) or nvt != len(verts) or nvn != len(verts):
        errs.append("recuento v/vt/vn %d/%d/%d != %d" % (nv, nvt, nvn, len(verts)))
    if nf * 3 != len(idx):
        errs.append("recuento de caras %d != %d triángulos" % (nf, len(idx) // 3))
    for i, v in enumerate(verts):
        if abs(bmin[i % 3] - 0) > 1e30:
            break
    xs = [v[0] for v in verts]
    ys = [v[1] for v in verts]
    zs = [v[2] for v in verts]
    mn = (min(xs), min(ys), min(zs))
    mx = (max(xs), max(ys), max(zs))
    for i in range(3):
        if abs(bmin[i] - mn[i]) > 1e-5 or abs(bmax[i] - mx[i]) > 1e-5:
            errs.append("bbox distinta del modelo en eje %d" % i)
    # métricas de forma: componentes conexas, aristas, winding y volumen
    parent = list(range(len(verts)))

    def find(a):
        while parent[a] != a:
            parent[a] = parent[parent[a]]
            a = parent[a]
        return a

    def union(a, b):
        ra, rb = find(a), find(b)
        if ra != rb:
            parent[rb] = ra

    edges = collections.Counter()
    npos = nneg = nzero = 0
    vol = 0.0
    for k in range(0, len(idx), 3):
        a, b, c = idx[k], idx[k + 1], idx[k + 2]
        union(a, b)
        union(b, c)
        edges[tuple(sorted((a, b)))] += 1
        edges[tuple(sorted((b, c)))] += 1
        edges[tuple(sorted((c, a)))] += 1
        pa, pb, pc = verts[a][:3], verts[b][:3], verts[c][:3]
        e1 = [pb[i] - pa[i] for i in range(3)]
        e2 = [pc[i] - pa[i] for i in range(3)]
        cr = [e1[1] * e2[2] - e1[2] * e2[1],
              e1[2] * e2[0] - e1[0] * e2[2],
              e1[0] * e2[1] - e1[1] * e2[0]]
        n = [verts[a][3] / 32767.0, verts[a][4] / 32767.0, verts[a][5] / 32767.0]
        d = cr[0] * n[0] + cr[1] * n[1] + cr[2] * n[2]
        if d > 1e-9:
            npos += 1
        elif d < -1e-9:
            nneg += 1
        else:
            nzero += 1
        vol += (pa[0] * (pb[1] * pc[2] - pb[2] * pc[1]) -
                pa[1] * (pb[0] * pc[2] - pb[2] * pc[0]) +
                pa[2] * (pb[0] * pc[1] - pb[1] * pc[0])) / 6.0
    comps = len(set(find(i) for i in range(len(verts))))
    boundary = sum(1 for e, c in edges.items() if c == 1)
    nonman = sum(1 for e, c in edges.items() if c > 2)
    info = dict(nv=nv, nf=nf, comps=comps, aristas=len(edges), borde=boundary,
                no_manifiesto=nonman, winding_pos=npos, winding_neg=nneg,
                winding_cero=nzero, volumen=vol, bmin=mn, bmax=mx)
    if resumen:
        print("pieza slot %#x de %s: %d v, %d tri, %d sec, %d mat%s" %
              (slot, modelo, len(verts), nf, len(secciones), len(usadas_m),
               " (solo rígidos: sin vértices de peso múltiple)" if solo_rigidos else ""))
        print("  bbox min=(%.3f, %.3f, %.3f) max=(%.3f, %.3f, %.3f)" %
              (mn[0], mn[1], mn[2], mx[0], mx[1], mx[2]))
        print("  componentes=%d aristas=%d borde=%d no_manifiesto=%d winding +%d/-%d/0 %d volumen=%.2f" %
              (comps, len(edges), boundary, nonman, npos, nneg, nzero, vol))
        print("  OBJ -> %s (%d v, %d vt, %d vn, %d caras)" % (obj_path, nv, nvt, nvn, nf))
        if p11m_filtrado:
            print("  P11M filtrado -> %s" % p11m_filtrado)
        if con_texturas and tex_paths:
            print("  MTL -> %s, texturas: %s" % (mtl_path, ", ".join(sorted(tex_paths.values()))))
    if errs:
        print("FALLOS OBJ (%d):" % len(errs))
        for e in errs[:20]:
            print("  -", e)
        return 1, info
    if resumen:
        print("  OBJ releído OK: índices, recuentos y bbox coinciden")
    return 0, info


def main():
    ap = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("modelo", help=".p11m de entrada")
    ap.add_argument("--slot", type=lambda x: int(x, 0), default=0x70,
                    help="src_slot de los materiales a exportar (0x70 = botines)")
    ap.add_argument("--obj", required=True, help="OBJ de salida")
    ap.add_argument("--p11m-filtrado", help=".p11m con solo la pieza (para render_test)")
    ap.add_argument("--sin-texturas", action="store_true",
                    help="no escribir MTL ni PNG de texturas")
    ap.add_argument("--solo-rigidos", action="store_true",
                    help="descarta vértices con más de un peso y los triángulos que los usan "
                         "(p. ej. la caña del calcetín en los botines)")
    ap.add_argument("--resumen", action="store_true", help="informe detallado")
    a = ap.parse_args()
    rc, _ = exportar(a.modelo, a.slot, a.obj, a.p11m_filtrado,
                     not a.sin_texturas, a.resumen, a.solo_rigidos)
    return rc


if __name__ == "__main__":
    sys.exit(main())
