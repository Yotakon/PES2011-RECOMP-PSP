#!/usr/bin/env python3
"""Monta cuerpo + cara + pelo PS2 en un .p11m de vista previa (hueso 16).

El montaje de cara y pelo en el hueso 16 del cuerpo está verificado contra el
dump GS 130952 (PES 2011 PS2, vista cercana): el jugador de nivel 0 es el cuerpo
1232 (Rooney, grupos g138-g156); su cara es la entrada 1954 (g150, DBP 2080) y
su pelo la 4021 (g156, DBP 2400). Las coordenadas locales de cara y pelo ya
están en el espacio local del hueso 16: proyectadas con la matriz proyectiva
ajustada con los vértices rígidos del hueso 16 del cuerpo 1232 coinciden con
los vértices GS de g150/g156 (error medio < 0,3 px en 640x480; 54 % de los
vértices del pelo y 48 % de la cara a < 0,06 px tras refinar la matriz). El
montaje es, por tanto, identidad en espacio local del hueso 16:
    mundo_bind = W16_bind * local,  W16_bind = inversa(inv_bind[16]).
No se aplica escala ni desplazamiento adicional.

Uso:
  montar_jugador_ps2.py --cuerpo CUERPO.p11m --cara CARA.p11m --pelo PELO.p11m \
      --salida SALIDA.p11m [--hueso 16] [--resumen]

Los adjuntos deben ser vfmt 2 estáticos (cara/pelo). El resultado es vfmt 1 con
el SKEL del cuerpo: los vértices de cara/pelo se escriben con joint=hueso y
peso 4096, y sus materiales/texturas se añaden a los del cuerpo.
"""
import argparse
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import p11m as P


def mat4_inv(M):
    """Inversa de una matriz afín 4x4 fila-mayor (column-vector)."""
    R = [M[0], M[1], M[2], M[4], M[5], M[6], M[8], M[9], M[10]]
    det = (R[0] * (R[4] * R[8] - R[5] * R[7]) - R[1] * (R[3] * R[8] - R[5] * R[6]) +
           R[2] * (R[3] * R[7] - R[4] * R[6]))
    if abs(det) < 1e-9:
        raise ValueError("matriz singular")
    inv = [0.0] * 9
    inv[0] = (R[4] * R[8] - R[5] * R[7]) / det
    inv[1] = (R[2] * R[7] - R[1] * R[8]) / det
    inv[2] = (R[1] * R[5] - R[2] * R[4]) / det
    inv[3] = (R[5] * R[6] - R[3] * R[8]) / det
    inv[4] = (R[0] * R[8] - R[2] * R[6]) / det
    inv[5] = (R[2] * R[3] - R[0] * R[5]) / det
    inv[6] = (R[3] * R[7] - R[4] * R[6]) / det
    inv[7] = (R[1] * R[6] - R[0] * R[7]) / det
    inv[8] = (R[0] * R[4] - R[1] * R[3]) / det
    tx, ty, tz = M[3], M[7], M[11]
    return [inv[0], inv[1], inv[2], -(inv[0] * tx + inv[1] * ty + inv[2] * tz),
            inv[3], inv[4], inv[5], -(inv[3] * tx + inv[4] * ty + inv[5] * tz),
            inv[6], inv[7], inv[8], -(inv[6] * tx + inv[7] * ty + inv[8] * tz),
            0.0, 0.0, 0.0, 1.0]


def inv_bind_row_major(bone):
    """inv_bind del SKEL (column-major) -> matriz fila-mayor 4x4."""
    col = bone["inv_bind"]
    return [col[c * 4 + r] for r in range(4) for c in range(4)]


def xform_point(W, p):
    return (W[0] * p[0] + W[1] * p[1] + W[2] * p[2] + W[3],
            W[4] * p[0] + W[5] * p[1] + W[6] * p[2] + W[7],
            W[8] * p[0] + W[9] * p[1] + W[10] * p[2] + W[11])


def xform_normal(W, n):
    return (W[0] * n[0] + W[1] * n[1] + W[2] * n[2],
            W[4] * n[0] + W[5] * n[1] + W[6] * n[2],
            W[8] * n[0] + W[9] * n[1] + W[10] * n[2])


def leer_modelo(path):
    m = P.read_p11m(path)
    return {
        "geom": P.parse_geom(P.block_of(m, P.T_GEOM, 1)),
        "mats": P.parse_matl(P.block_of(m, P.T_MATL, 1)),
        "texs": P.parse_tex(P.block_of(m, P.T_TEX, 1)),
        "skel": P.parse_skel(P.block_of(m, P.T_SKEL, 1)) if P.T_SKEL in m["blocks"] else None,
    }


def montar(cuerpo_path, cara_path, pelo_path, hueso, salida, resumen):
    b = leer_modelo(cuerpo_path)
    if b["geom"]["vertex_format"] != 1:
        raise ValueError("el cuerpo debe ser vfmt 1 (skin), es vfmt %d" % b["geom"]["vertex_format"])
    if b["skel"] is None or not (0 <= hueso < len(b["skel"])):
        raise ValueError("hueso %d fuera del SKEL del cuerpo" % hueso)
    W = mat4_inv(inv_bind_row_major(b["skel"][hueso]))
    verts = list(b["geom"]["verts"])
    indices = list(b["geom"]["indices"])
    sections = list(b["geom"]["sections"])
    mats = []
    for m in b["mats"]:
        mats.append((m["name"], m["shader"], m["blend"], m["atest_ref"], m["cull"],
                     m["tex_index"], m["flags"], m["src_tex_id"], m["src_slot"],
                     m["src_chunk"], tuple(m["base_color"])))
    texs = []
    for t in b["texs"]:
        texs.append((t["tex_id"], t["w"], t["h"], t["format"], t["variant"],
                     list(t["mips"])))
    resumen_lines = []
    for etiqueta, path in (("cara", cara_path), ("pelo", pelo_path)):
        if not path:
            continue
        a = leer_modelo(path)
        if a["geom"]["vertex_format"] != 2:
            raise ValueError("%s: se esperaba vfmt 2, es vfmt %d" %
                             (etiqueta, a["geom"]["vertex_format"]))
        base_v = len(verts)
        base_i = len(indices)
        base_mat = len(mats)
        tex_off = len(texs)
        for t in a["texs"]:
            texs.append((t["tex_id"], t["w"], t["h"], t["format"], t["variant"],
                         list(t["mips"])))
        for m in a["mats"]:
            ti = -1 if m["tex_index"] == 0xFFFFFFFF else m["tex_index"] + tex_off
            mats.append(("+%s_%s" % (etiqueta, m["name"]), m["shader"], m["blend"],
                         m["atest_ref"], m["cull"], ti, m["flags"], m["src_tex_id"],
                         m["src_slot"], m["src_chunk"], tuple(m["base_color"])))
        for v in a["geom"]["verts"]:
            p = xform_point(W, (v[0], v[1], v[2]))
            n = xform_normal(W, (v[3] / 32767.0, v[4] / 32767.0, v[5] / 32767.0))
            verts.append((p[0], p[1], p[2],
                          int(round(max(-1.0, min(1.0, n[0])) * 32767.0)),
                          int(round(max(-1.0, min(1.0, n[1])) * 32767.0)),
                          int(round(max(-1.0, min(1.0, n[2])) * 32767.0)),
                          v[6], v[7], v[8], v[9], v[10], v[11], v[12],
                          hueso, 0, 0, 0, 4096, 0, 0, 0))
        for idx in a["geom"]["indices"]:
            indices.append(idx + base_v)
        for s in a["geom"]["sections"]:
            sections.append((s[0] + base_mat, s[1] + base_i, s[2], s[3] + base_v,
                             s[4], s[5], s[6], s[7]))
        resumen_lines.append("%s: %d v, %d t, %d mats, %d tex (fichero %s)" %
                             (etiqueta, a["geom"]["nverts"],
                              a["geom"]["nindices"] // 3, len(a["mats"]),
                              len(a["texs"]), os.path.basename(path)))
    xs = [v[0] for v in verts]
    ys = [v[1] for v in verts]
    zs = [v[2] for v in verts]
    mn, mx = (min(xs), min(ys), min(zs)), (max(xs), max(ys), max(zs))
    kv = [
        ("formato", "P11M 1"),
        ("tipo", "jugador_armado"),
        ("origen", "cuerpo+cara+pelo PS2 montados en hueso %d" % hueso),
        ("cuerpo", os.path.basename(cuerpo_path)),
        ("cara", os.path.basename(cara_path) if cara_path else "-"),
        ("pelo", os.path.basename(pelo_path) if pelo_path else "-"),
        ("hueso_montaje", hueso),
        ("montaje", "identidad en espacio local del hueso; mundo_bind = W[%d]*local" % hueso),
        ("vertices", len(verts)),
        ("triangulos", len(indices) // 3),
        ("secciones", len(sections)),
        ("materiales", len(mats)),
        ("texturas", len(texs)),
    ]
    bloques = [
        (P.T_GEOM, 1, P.build_geom(verts, indices, sections, vertex_format=1)),
        (P.T_MATL, 1, P.build_matl(mats)),
        (P.T_TEX, 1, P.build_tex(texs)),
        (P.T_SKEL, 1, P.block_of(P.read_p11m(cuerpo_path), P.T_SKEL, 1)),
        (P.T_BOUNDS, 1, P.build_bounds(mn, mx)),
        (P.T_META, 1, P.build_meta(kv)),
    ]
    raw = P.pack_p11m(bloques, flags=P.FLAG_SKIN)
    m = {"version": 1, "flags": P.FLAG_SKIN, "size": len(raw), "blocks": {}}
    ver, flags, blocks = P.unpack_p11m(raw)
    for typ, bver, data, off, size in blocks:
        m["blocks"].setdefault(typ, []).append(
            {"version": bver, "data": data, "offset": off, "size": size})
    errs, res = P.validate(m)
    if errs:
        raise AssertionError("P11M invalido: " + "; ".join(errs))
    with open(salida, "wb") as f:
        f.write(raw)
    with open(salida, "rb") as f:
        if f.read() != raw:
            raise IOError("escritura no coincide en %s" % salida)
    if resumen:
        for line in resumen_lines:
            print(" ", line)
        print("montado -> %s: %d v, %d t, %d sec, %d mats, %d tex, %d B" %
              (salida, len(verts), len(indices) // 3, len(sections), len(mats),
               len(texs), len(raw)))
    else:
        print("%s: %d v, %d t, %d mats, %d tex, %d B" %
              (salida, len(verts), len(indices) // 3, len(mats), len(texs), len(raw)))
    return 0


def main():
    ap = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--cuerpo", required=True, help="cuerpo .p11m vfmt 1 con SKEL")
    ap.add_argument("--cara", help="cara .p11m vfmt 2 (opcional)")
    ap.add_argument("--pelo", help="pelo .p11m vfmt 2 (opcional)")
    ap.add_argument("--salida", required=True, help=".p11m de salida")
    ap.add_argument("--hueso", type=int, default=16, help="hueso de montaje (por defecto 16)")
    ap.add_argument("--resumen", action="store_true", help="detalle de cada adjunto")
    a = ap.parse_args()
    if not a.cara and not a.pelo:
        ap.error("hay que indicar --cara y/o --pelo")
    return montar(a.cuerpo, a.cara, a.pelo, a.hueso, a.salida, a.resumen)


if __name__ == "__main__":
    sys.exit(main())
