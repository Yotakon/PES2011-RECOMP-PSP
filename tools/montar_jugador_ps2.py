#!/usr/bin/env python3
"""Monta cuerpo + cara + pelo PS2 en un .p11m de vista previa (hueso 16).

Montaje medido en el juego real (PES 2011 PSP ULUS10553 en headless, volcado GE
con PES11_GE_DUMP; detalle en docs/ps2-jugadores.md, "Montaje medido en el juego
real"): el juego dibuja cara, pelo, ojos y piel de cabeza con la MISMA matriz que
el hueso de la cabeza (hueso 16) del cuerpo; en los vblancos 15000 y 21000 la
matriz de mundo de cada cara coincide exactamente (diferencia 0.0000) con la
matriz de paleta del hueso de cabeza que skinna el cuello del cuerpo. El pelo,
los ojos y la piel de cabeza comparten esa misma matriz. Las piezas PS2 actuales
se convierten en unidades de modelo (int16/16, igual que el cuerpo), asi que el
montaje en el espacio local del hueso 16 es la identidad:
    local_hueso = v_local
    mundo_bind  = W16_bind * local_hueso,  W16_bind = inversa(inv_bind[16])
(escala 1 y offset 0; --escala/--offset quedan solo para diagnosticos).

Antes se usaba escala 2 + offset (0,71,0) porque los .p11m de cara/pelo de disco
se habian generado con el conversor viejo /32 (mitad de tamano) y el montaje
compensaba esa mitad; con los assets regenerados a /16 (cara 1954: 94,31 u de
alto) la identidad da cara 94,31 u / cuerpo 690,5 u = 13,7 %, acorde al GS 130952
(cara g150 sobre cuerpo 1232 = 13,5 %) y al juego real (13,5 %).

El jugador de referencia del dump GS 130952 (vista cercana) es el cuerpo 1232
(Rooney, grupos g138-g156), con cara 1954 (g150, textura 128x128 identica al
87,2 % al snapshot del GS) y pelo 4021 (g156).

Uso:
  montar_jugador_ps2.py --cuerpo CUERPO.p11m --cara CARA.p11m --pelo PELO.p11m \
      --salida SALIDA.p11m [--hueso 16] [--verificar]

Con --verificar (o siempre si hay --resumen) comprueba la integridad por piezas
del .p11m escrito: cuerpo, cara y pelo se contrastan con sus fuentes (vértices,
índices, secciones, materiales, texturas, SKEL y BOUNDS) y se revisa cada
sección (rangos de índices/vértices, material y textura válidos) y cada vértice
(sin NaN, pesos 4093..4096, joints < huesos).
"""
import argparse
import math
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
    errs, res = P.validate(m)
    if errs:
        raise AssertionError("%s: P11M invalido: %s" % (path, "; ".join(errs)))
    return {
        "raw": m,
        "geom": P.parse_geom(P.block_of(m, P.T_GEOM, 1)),
        "mats": P.parse_matl(P.block_of(m, P.T_MATL, 1)),
        "texs": P.parse_tex(P.block_of(m, P.T_TEX, 1)),
        "skel": P.parse_skel(P.block_of(m, P.T_SKEL, 1)) if P.T_SKEL in m["blocks"] else None,
    }


def mat_tuple(m):
    return (m["name"], m["shader"], m["blend"], m["atest_ref"], m["cull"],
            m["tex_index"], m["flags"], m["src_tex_id"], m["src_slot"],
            m["src_chunk"], tuple(m["base_color"]))


def tex_tuple(t):
    return (t["tex_id"], t["w"], t["h"], t["format"], t["variant"], list(t["mips"]))


def montar(cuerpo_path, cara_path, pelo_path, hueso, salida, resumen,
           escala=1.0, off=(0.0, 0.0, 0.0)):
    b = leer_modelo(cuerpo_path)
    if b["geom"]["vertex_format"] != 1:
        raise ValueError("el cuerpo debe ser vfmt 1 (skin), es vfmt %d" % b["geom"]["vertex_format"])
    if b["skel"] is None or not (0 <= hueso < len(b["skel"])):
        raise ValueError("hueso %d fuera del SKEL del cuerpo" % hueso)
    W = mat4_inv(inv_bind_row_major(b["skel"][hueso]))
    verts = list(b["geom"]["verts"])
    indices = list(b["geom"]["indices"])
    sections = list(b["geom"]["sections"])
    mats = [mat_tuple(m) for m in b["mats"]]
    texs = [tex_tuple(t) for t in b["texs"]]
    piezas = [{"nombre": "cuerpo", "path": cuerpo_path, "src": b,
               "v0": 0, "nv": len(verts), "i0": 0, "ni": len(indices),
               "m0": 0, "nm": len(mats), "t0": 0, "nt": len(texs),
               "s0": 0, "ns": len(sections), "tipo": "base"}]
    for etiqueta, path in (("cara", cara_path), ("pelo", pelo_path)):
        if not path:
            continue
        a = leer_modelo(path)
        if a["geom"]["vertex_format"] != 2:
            raise ValueError("%s: se esperaba vfmt 2, es vfmt %d" %
                             (etiqueta, a["geom"]["vertex_format"]))
        piezas.append({"nombre": etiqueta, "path": path, "src": a,
                       "v0": len(verts), "nv": a["geom"]["nverts"],
                       "i0": len(indices), "ni": a["geom"]["nindices"],
                       "m0": len(mats), "nm": len(a["mats"]),
                       "t0": len(texs), "nt": len(a["texs"]),
                       "s0": len(sections), "ns": len(a["geom"]["sections"]),
                       "tipo": "adjunto"})
        tex_off = len(texs)
        for t in a["texs"]:
            texs.append(tex_tuple(t))
        for m in a["mats"]:
            ti = -1 if m["tex_index"] == 0xFFFFFFFF else m["tex_index"] + tex_off
            mats.append(("+%s_%s" % (etiqueta, m["name"]), m["shader"], m["blend"],
                         m["atest_ref"], m["cull"], ti, m["flags"], m["src_tex_id"],
                         m["src_slot"], m["src_chunk"], tuple(m["base_color"])))
        for v in a["geom"]["verts"]:
            loc = (v[0] * escala + off[0], v[1] * escala + off[1],
                   v[2] * escala + off[2])
            p = xform_point(W, loc)
            n = xform_normal(W, (v[3] / 32767.0, v[4] / 32767.0, v[5] / 32767.0))
            verts.append((p[0], p[1], p[2],
                          int(round(max(-1.0, min(1.0, n[0])) * 32767.0)),
                          int(round(max(-1.0, min(1.0, n[1])) * 32767.0)),
                          int(round(max(-1.0, min(1.0, n[2])) * 32767.0)),
                          v[6], v[7], v[8], v[9], v[10], v[11], v[12],
                          hueso, 0, 0, 0, 4096, 0, 0, 0))
        for idx in a["geom"]["indices"]:
            indices.append(idx + piezas[-1]["v0"])
        for s in a["geom"]["sections"]:
            sections.append((s[0] + piezas[-1]["m0"], s[1] + piezas[-1]["i0"], s[2],
                             s[3] + piezas[-1]["v0"], s[4], s[5], s[6], s[7]))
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
        ("montaje", "local = %g*v + (%g,%g,%g); mundo_bind = W[%d]*local" % (
            escala, off[0], off[1], off[2], hueso)),
        ("vertices", len(verts)),
        ("triangulos", len(indices) // 3),
        ("secciones", len(sections)),
        ("materiales", len(mats)),
        ("texturas", len(texs)),
    ]
    skel_bytes = P.block_of(b["raw"], P.T_SKEL, 1)
    bloques = [
        (P.T_GEOM, 1, P.build_geom(verts, indices, sections, vertex_format=1)),
        (P.T_MATL, 1, P.build_matl(mats)),
        (P.T_TEX, 1, P.build_tex(texs)),
        (P.T_SKEL, 1, skel_bytes),
        (P.T_BOUNDS, 1, P.build_bounds(mn, mx)),
        (P.T_META, 1, P.build_meta(kv)),
    ]
    raw = P.pack_p11m(bloques, flags=P.FLAG_SKIN)
    m = {"version": 1, "flags": P.FLAG_SKIN, "size": len(raw), "blocks": {}}
    ver, flags, blocks = P.unpack_p11m(raw)
    for typ, bver, data, boff, size in blocks:
        m["blocks"].setdefault(typ, []).append(
            {"version": bver, "data": data, "offset": boff, "size": size})
    errs, res = P.validate(m)
    if errs:
        raise AssertionError("P11M invalido: " + "; ".join(errs))
    with open(salida, "wb") as f:
        f.write(raw)
    with open(salida, "rb") as f:
        if f.read() != raw:
            raise IOError("escritura no coincide en %s" % salida)
    ok = verificar_piezas(salida, piezas, W, hueso, mn, mx, skel_bytes, resumen,
                          escala, off)
    if not ok:
        raise AssertionError("integridad por piezas: hay fallos")
    if not resumen:
        print("%s: %d v, %d t, %d mats, %d tex, %d B" %
              (salida, len(verts), len(indices) // 3, len(mats), len(texs), len(raw)))
    return 0


def verificar_piezas(salida, piezas, W, hueso, mn, mx, skel_bytes, informe,
                     escala=1.0, off=(0.0, 0.0, 0.0)):
    """Comprueba el .p11m escrito contra cada pieza fuente y por secciones."""
    m = P.read_p11m(salida)
    g = P.parse_geom(P.block_of(m, P.T_GEOM, 1))
    mats = P.parse_matl(P.block_of(m, P.T_MATL, 1))
    texs = P.parse_tex(P.block_of(m, P.T_TEX, 1))
    skel = P.parse_skel(P.block_of(m, P.T_SKEL, 1))
    bounds = P.parse_bounds(P.block_of(m, P.T_BOUNDS, 1))
    lineas = [] if informe else None
    errores = []

    def fallo(msg):
        errores.append(msg)

    # --- integridad global del archivo ---
    if g["vertex_format"] != 1:
        fallo("vfmt %d != 1" % g["vertex_format"])
    if P.block_of(m, P.T_SKEL, 1) != skel_bytes:
        fallo("SKEL distinto del cuerpo")
    if any(abs(a - b) > 1e-3 for a, b in zip(
            tuple(bounds["min"]) + tuple(bounds["max"]), tuple(mn) + tuple(mx))):
        fallo("BOUNDS no coincide con la caja de los vértices")
    nv, ni = len(g["verts"]), len(g["indices"])
    if nv < 1 or ni % 3 != 0:
        fallo("recuento de vértices/índices incoherente (%d/%d)" % (nv, ni))
    # vértices: sin NaN/inf, pesos que suman 4096, joints < huesos
    for i, v in enumerate(g["verts"]):
        for k in range(3):
            if not (math.isfinite(v[k]) and math.isfinite(v[7 + k])):
                fallo("vértice %d: posición/UV no finita" % i)
                break
        # pesos 12 bits relativos del VIF: 4093..4096 (redondeo de origen); adjuntos 4096
        if not (4093 <= sum(v[17:21]) <= 4096):
            fallo("vértice %d: pesos suman %d" % (i, sum(v[17:21])))
        for k in range(4):
            if v[17 + k] and not (0 <= v[13 + k] < len(skel)):
                fallo("vértice %d: joint %d fuera de SKEL" % (i, v[13 + k]))
    # secciones: rangos, índices, material y textura
    for si, s in enumerate(g["sections"]):
        mi, i0, ic, v0, vc, topo, slot, chunk = s
        if not (0 <= mi < len(mats)):
            fallo("sección %d: material %d inválido" % (si, mi))
        elif mats[mi]["tex_index"] != 0xFFFFFFFF and not (0 <= mats[mi]["tex_index"] < len(texs)):
            fallo("sección %d: textura %d inválida" % (si, mats[mi]["tex_index"]))
        if i0 + ic > ni or ic % 3:
            fallo("sección %d: rango de índices %d+%d fuera" % (si, i0, ic))
        if v0 + vc > nv:
            fallo("sección %d: rango de vértices %d+%d fuera" % (si, v0, vc))
        if topo != 3:
            fallo("sección %d: topología %d != 3" % (si, topo))
        if ic:
            seg = g["indices"][i0:i0 + ic]
            if min(seg) < v0 or max(seg) >= v0 + vc:
                fallo("sección %d: índices fuera de [%d,%d)" % (si, v0, v0 + vc))

    # --- contraste pieza a pieza con las fuentes ---
    for pz in piezas:
        src = pz["src"]
        sg = src["geom"]
        nom = pz["nombre"]
        n = pz["nv"]
        # vértices
        if pz["tipo"] == "base":
            if list(g["verts"][pz["v0"]:pz["v0"] + n]) != list(sg["verts"]):
                fallo("%s: vértices distintos de la fuente" % nom)
        else:
            maxp = maxn = 0.0
            for j, v in enumerate(sg["verts"]):
                o = g["verts"][pz["v0"] + j]
                e = xform_point(W, (v[0] * escala + off[0], v[1] * escala + off[1],
                                    v[2] * escala + off[2]))
                maxp = max(maxp, max(abs(o[k] - e[k]) for k in range(3)))
                e3 = xform_normal(W, (v[3] / 32767.0, v[4] / 32767.0, v[5] / 32767.0))
                for k in range(3):
                    want = int(round(max(-1.0, min(1.0, e3[k])) * 32767.0))
                    maxn = max(maxn, abs(o[3 + k] - want))
                if tuple(o[6:13]) != tuple(v[6:13]):
                    fallo("%s: vértice %d: UV/color/nw cambiados" % (nom, j))
                    break
                if tuple(o[13:17]) != (hueso, 0, 0, 0) or tuple(o[17:21]) != (4096, 0, 0, 0):
                    fallo("%s: vértice %d: joint/peso != hueso %d 4096" % (nom, j, hueso))
                    break
            if maxp > 1e-4:
                fallo("%s: posición transformada difiere %.6g" % (nom, maxp))
            if maxn > 0:
                fallo("%s: normal transformada difiere %d/32767" % (nom, maxn))
            if lineas is not None:
                lineas.append("  %-6s v=%-5d t=%-5d sec=%-3d mat=%-3d tex=%-2d  "
                              "pos_err=%.2g norm_err=%d/32767  joint=%d peso=4096" %
                              (nom, n, pz["ni"] // 3, pz["ns"], pz["nm"], pz["nt"],
                               maxp, maxn, hueso))
        # índices
        if list(g["indices"][pz["i0"]:pz["i0"] + pz["ni"]]) != [i + pz["v0"] for i in sg["indices"]]:
            fallo("%s: índices distintos de la fuente" % nom)
        # secciones
        for j, s in enumerate(sg["sections"]):
            o = g["sections"][pz["s0"] + j]
            esperado = (s[0] + pz["m0"], s[1] + pz["i0"], s[2], s[3] + pz["v0"],
                        s[4], s[5], s[6], s[7])
            if tuple(o) != esperado:
                fallo("%s: sección %d no coincide con la fuente" % (nom, j))
        # materiales (sin contar desplazamiento de textura/índice/nombre)
        for j, sm in enumerate(src["mats"]):
            om = mats[pz["m0"] + j]
            st = mat_tuple(sm)
            ot = mat_tuple(om)
            if pz["tipo"] == "base":
                if ot != st:
                    fallo("%s: material %d distinto de la fuente" % (nom, j))
            else:
                want = ("+%s_%s" % (nom, sm["name"]),) + st[1:5] + \
                       (-1 if sm["tex_index"] == 0xFFFFFFFF else sm["tex_index"] + pz["t0"],) + st[6:]
                if ot != want:
                    fallo("%s: material %d distinto de la fuente" % (nom, j))
        # texturas byte a byte
        for j, st in enumerate(src["texs"]):
            if tex_tuple(texs[pz["t0"] + j]) != tex_tuple(st):
                fallo("%s: textura %d distinta de la fuente" % (nom, j))
        if pz["tipo"] == "base" and informe:
            lineas.append("  %-6s v=%-5d t=%-5d sec=%-3d mat=%-3d tex=%-2d  "
                          "idéntico a la fuente" % (nom, n, pz["ni"] // 3,
                                                    pz["ns"], pz["nm"], pz["nt"]))
        elif informe:
            lineas.append("%s" % "")
    if informe:
        print("integridad por piezas: %d piezas, %d secciones, %d materiales, %d texturas" %
              (len(piezas), len(g["sections"]), len(mats), len(texs)))
        for l in lineas:
            if l:
                print(l)
    if errores:
        print("FALLOS (%d):" % len(errores))
        for e in errores[:20]:
            print("  -", e)
        return False
    if informe:
        print("OK: cuerpo + adjuntos conservan geometría, índices, secciones, materiales, "
              "texturas, SKEL y BOUNDS; %d vértices y %d secciones válidos" %
              (nv, len(g["sections"])))
    return True


def main():
    ap = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--cuerpo", required=True, help="cuerpo .p11m vfmt 1 con SKEL")
    ap.add_argument("--cara", help="cara .p11m vfmt 2 (opcional)")
    ap.add_argument("--pelo", help="pelo .p11m vfmt 2 (opcional)")
    ap.add_argument("--salida", required=True, help=".p11m de salida")
    ap.add_argument("--hueso", type=int, default=16, help="hueso de montaje (por defecto 16)")
    ap.add_argument("--escala", type=float, default=1.0,
                    help="escala de cara/pelo en espacio local del hueso (1.0; las mallas ya usan /16)")
    ap.add_argument("--offset", default="0,0,0",
                    help="desplazamiento local de cara/pelo x,y,z (0,0,0 para modelos PS2 /16)")
    ap.add_argument("--resumen", action="store_true", help="informe de integridad por piezas")
    ap.add_argument("--verificar", action="store_true", help="igual que --resumen")
    a = ap.parse_args()
    if not a.cara and not a.pelo:
        ap.error("hay que indicar --cara y/o --pelo")
    off = tuple(float(x) for x in a.offset.split(","))
    if len(off) != 3:
        ap.error("--offset necesita tres valores x,y,z")
    return montar(a.cuerpo, a.cara, a.pelo, a.hueso, a.salida,
                  a.resumen or a.verificar, a.escala, off)


if __name__ == "__main__":
    sys.exit(main())
