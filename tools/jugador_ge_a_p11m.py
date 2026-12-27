#!/usr/bin/env python3
"""Convierte un jugador de un volcado GE (P11GEDM2) a .p11m para P11VK.

Toma las primitivas del rango de secuencias indicado del volcado v2
(`runtime/common/ge.c`, PES11_GE_DUMP), decodifica sus vértices con las mismas
reglas que el shader GPU del GE (ge_pull.vert: pesos a 8 bits /128, normales a
16 bits, skinning y proyección del volcado), calcula el color iluminado por
vértice (`ge_drawdump.color_vert`), muestrea las texturas con su CLUT
(PES11_GE_DUMP_TEX) y escribe un `.p11m`:

  - GEOM vfmt 0: posiciones ya en mundo del juego, UV normalizada final
    (u*TEXSCALE+TEXOFFSET), color RGBA8 iluminado; triángulos del dump.
  - MATL: un material por (textura+CLUT, mezcla, alpha test). `flags` lleva el
    estado de muestreo GE (b0 clamp_u, b1 clamp_v, b2 linear, b3 min_linear,
    b4 mip, b5 mip_linear, b6 tex_alpha); la cabecera P11M usa
    P11M_FLAG_GE_TEX (32) para que el motor use esos bits al crear el sampler.
  - TEX: texturas del volcado con cadena de mips generada (el sampler usa solo el
    nivel 0 si el flag GE mip=0, como el jugador real).
  - BOUNDS + META (origen, secuencias, texturas, nota de luces).

También escribe la matriz MVP de Vulkan (16 floats column-major) equivalente a
la proyección/vista del volcado con el convenio de render_test (Y sin invertir
en clip y dither/lectura de render.c):

  M = T * proj * view, con T = diag(1, 1, 0.5, 1) y fila z += 0.5 * w

Uso:
  jugador_ge_a_p11m.py VOLCADO.ged SALIDA.p11m --tex-dir DIR --desde N --hasta M
                       [--mvp SALIDA.mvp] [--permitir-niebla]
  jugador_ge_a_p11m.py --help

Ejemplo (jugador #5 del vblanco 23999):
  jugador_ge_a_p11m.py dump.ged j5.p11m --tex-dir tex --desde 4550 --hasta 4739 --mvp j5.mvp
  render_test j5.p11m j5.ppm --width 480 --height 272 --mvp-file j5.mvp \\
      --fondo 0,0,0,1 --no-cloth --ge-dither 0x1d0c,0xf3e2,0x0c1d,0xe2f3
"""
import argparse
import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import p11m as P
import ge_drawdump as G
from estadio_a_p11m import make_mips


def qweights_gpu(ws):
    """Pesos como ge_pull.vert: q=round(w*128) con tope 255 y wi=q/128."""
    out = []
    for wf in ws:
        if wf <= 0.0:
            q = 0
        elif wf >= 1.992:
            q = 255
        else:
            q = int(wf * 128.0 + 0.5)
        out.append(q / 128.0)
    return out


def dec_vert_gpu(d, lay, raw):
    """dec_vert + cuantizacion de normal/pesos y skinning de ge_pull.vert."""
    v = G.dec_vert(d, lay, raw)
    n = []
    for c in v["n"]:
        q = -32767 if c <= -1.0 else 32767 if c >= 1.0 else int(c * 32767.0)
        n.append(q / 32767.0)
    v["n_gpu"] = n
    v["w_gpu"] = qweights_gpu(v["w"]) if d["fwt"] else v["w"]
    if d["fwt"] and not d["fthrough"]:
        x, y, z = v["p"]
        sx = sy = sz = 0.0
        nx = ny = nz = 0.0
        for i, wi in enumerate(v["w_gpu"]):
            if wi == 0.0:
                continue
            B = d["bone"][i * 12:(i + 1) * 12]
            sx += wi * (x * B[0] + y * B[3] + z * B[6] + B[9])
            sy += wi * (x * B[1] + y * B[4] + z * B[7] + B[10])
            sz += wi * (x * B[2] + y * B[5] + z * B[8] + B[11])
            nx += wi * (n[0] * B[0] + n[1] * B[3] + n[2] * B[6])
            ny += wi * (n[0] * B[1] + n[1] * B[4] + n[2] * B[7])
            nz += wi * (n[0] * B[2] + n[1] * B[5] + n[2] * B[8])
        v["skin_gpu"] = [sx, sy, sz]
        v["n_skinned_gpu"] = [nx, ny, nz]
    else:
        v["skin_gpu"] = list(v["p"])
        v["n_skinned_gpu"] = list(n)
    return v


def color_vert_gpu(d, v):
    """Color RGBA8 del vertice (ge.c light_vertex) con la posicion/normal GPU."""
    has_col = d["fcol"] >= 4
    if has_col:
        raw_rgba = tuple(v["col"])
    else:
        a = d["ambient_color"]
        raw_rgba = (a & 255, (a >> 8) & 255, (a >> 16) & 255, (a >> 24) & 255)
    if not d["lighting"] or d["fthrough"]:
        return raw_rgba
    raw = raw_rgba[0] | (raw_rgba[1] << 8) | (raw_rgba[2] << 16) | (raw_rgba[3] << 24)
    W = d["world"]
    x, y, z = v["skin_gpu"]
    nx, ny, nz = v["n_skinned_gpu"]
    sign = d["nsign"]
    wn = [(nx * W[k] + ny * W[3 + k] + nz * W[6 + k]) * sign for k in range(3)]
    wp = [x * W[k] + y * W[3 + k] + z * W[6 + k] + W[9 + k] for k in range(3)]
    nl = math.sqrt(wn[0] ** 2 + wn[1] ** 2 + wn[2] ** 2)
    if nl > 0:
        wn = [wn[0] / nl, wn[1] / nl, wn[2] / nl]
    vc = G._rgb01(raw)
    mu = d["mat_update"]
    amb = [vc[k] if (has_col and (mu & 1)) else d["mat_ambient"][k] for k in range(3)]
    dif = [vc[k] if (has_col and (mu & 2)) else d["mat_diffuse"][k] for k in range(3)]
    out = [d["mat_emissive"][k] + d["ambient_global"][k] * amb[k] for k in range(3)]
    a = d["mat_alpha"]
    if has_col and (mu & 1):
        a *= float(raw_rgba[3]) / float(((d["ambient_color"] >> 24) & 255) | 1)
    for i in range(d["nlights"]):
        L = d["light_pos"][i * 3:i * 3 + 3]
        if d["light_point"][i]:
            L = [L[0] - wp[0], L[1] - wp[1], L[2] - wp[2]]
        dist = math.sqrt(L[0] ** 2 + L[1] ** 2 + L[2] ** 2)
        att = 1.0
        if d["light_point"][i]:
            A = d["light_att"][i * 3:i * 3 + 3]
            q = A[0] + A[1] * dist + A[2] * dist * dist
            att = 1.0 / q if q > 0 else 1.0
            if att > 1.0:
                att = 1.0
        dot = (L[0] * wn[0] + L[1] * wn[1] + L[2] * wn[2]) / dist if dist > 0 else 0.0
        if dot < 0:
            dot = 0.0
        for k in range(3):
            out[k] += att * (d["light_amb"][i * 3 + k] * amb[k] +
                             d["light_dif"][i * 3 + k] * dif[k] * dot)
    return (G._clamp255(int(out[0] * 255.0)), G._clamp255(int(out[1] * 255.0)),
            G._clamp255(int(out[2] * 255.0)), G._clamp255(int(a * 255.0 + 0.5)))


def fog_factor_gpu(d, v):
    """Factor de niebla del vertice (ge_pull.vert) con skin_gpu."""
    if not d.get("fog") or d["fthrough"] or not d.get("v2"):
        return 1.0
    W, V = d["world"], d["view"]
    fz = [V[2] * W[k * 3] + V[5] * W[k * 3 + 1] + V[8] * W[k * 3 + 2] +
          (V[11] if k == 3 else 0.0) for k in range(4)]
    x, y, z = v["skin_gpu"]
    vz = x * fz[0] + y * fz[1] + z * fz[2] + fz[3]
    k = (vz + d["fog_end"]) * d["fog_scale"]
    return 0.0 if k <= 0 else 1.0 if k >= 1 else k


def matriz_mvp(d):
    """T * proj * view (column-major) para render.c/render_test."""
    Pv = [[d["proj"][c * 4 + r] for c in range(4)] for r in range(4)]
    Vv = [[d["view"][c * 3 + r] if c < 3 else (d["view"][9 + r] if r < 3 else 1.0)
           for c in range(4)] for r in range(4)]
    PV = [[sum(Pv[r][k] * Vv[k][c] for k in range(4)) for c in range(4)] for r in range(4)]
    M = [[0.0] * 4 for _ in range(4)]
    for r in range(4):
        for c in range(4):
            if r == 0:
                M[r][c] = PV[0][c]
            elif r == 1:
                M[r][c] = PV[1][c]
            elif r == 2:
                M[r][c] = 0.5 * PV[2][c] + 0.5 * PV[3][c]
            else:
                M[r][c] = PV[3][c]
    return [M[r][c] for c in range(4) for r in range(4)]


def ruta_textura(texdir, d):
    return os.path.join(texdir, "tex_%08X_clut%08X_%dx%d_f%d.rgba" % (
        d["tex_addr"], d["tex_clut"], d["tex_w"], d["tex_h"], d["tex_fmt"]))


def main():
    ap = argparse.ArgumentParser(
        description="Convierte primitivas de un jugador de un volcado GE v2 a .p11m + MVP.",
        epilog="El volcado se genera con PES11_GE_DUMP/PES11_GE_DUMP_AT/PES11_GE_DUMP_TEX; "
               "el rango --desde/--hasta son las secuencias GE del jugador (ver ge_drawdump.py --list).")
    ap.add_argument("volcado", help="volcado P11GEDM2")
    ap.add_argument("salida", help=".p11m de salida")
    ap.add_argument("--tex-dir", required=True, help="directorio de texturas .rgba del volcado")
    ap.add_argument("--desde", type=int, required=True, help="secuencia GE inicial (incluida)")
    ap.add_argument("--hasta", type=int, required=True, help="secuencia GE final (incluida)")
    ap.add_argument("--mvp", default=None, help="archivo de salida con los 16 floats del MVP")
    ap.add_argument("--permitir-niebla", action="store_true",
                    help="no fallar si algun vertice tiene niebla < 1 (P11VK aun no la aplica)")
    a = ap.parse_args()
    if a.desde > a.hasta:
        ap.error("--desde debe ser <= --hasta")
    ps = G.leer(a.volcado)
    if not ps or not ps[0].get("v2"):
        sys.exit("jugador_ge_a_p11m: se necesita un volcado P11GEDM2 (v2)")
    sel = [d for d in ps if a.desde <= d["seq"] <= a.hasta]
    if not sel:
        sys.exit("jugador_ge_a_p11m: no hay primitivas en %d..%d" % (a.desde, a.hasta))
    d0 = sel[0]
    for d in sel:
        if d["view"] != d0["view"] or d["proj"] != d0["proj"]:
            sys.exit("jugador_ge_a_p11m: proj/view cambian dentro del rango (seq %d)" % d["seq"])
        if d["type"] not in (3, 4, 5):
            sys.exit("jugador_ge_a_p11m: tipo de primitiva %d no soportado (seq %d)" % (d["type"], d["seq"]))
        if d["atest"] and (d["atest_func"] != 6 or d["atest_ref"] != 0):
            sys.exit("jugador_ge_a_p11m: alpha test no soportado (f%d ref%d seq %d)" %
                     (d["atest_func"], d["atest_ref"], d["seq"]))
        if d["blend"] and (d["blend_a"] != 2 or d["blend_b"] != 3 or d["blend_eq"] != 0):
            sys.exit("jugador_ge_a_p11m: mezcla no soportada (%d,%d,%d seq %d)" %
                     (d["blend_a"], d["blend_b"], d["blend_eq"], d["seq"]))
        if d["tex_en"] and (d["tex_flags"] & 16):
            sys.exit("jugador_ge_a_p11m: textura con mipmaps en seq %d no soportada" % d["seq"])

    mats = {}
    matlist = []
    texs = {}
    texlist = []
    for d in sel:
        key = (d["tex_addr"], d["tex_clut"], d["tex_w"], d["tex_h"], d["tex_fmt"],
               d["tex_en"], d["blend"], d["atest"])
        if key in mats:
            continue
        texi = None
        if d["tex_en"]:
            tkey = (d["tex_addr"], d["tex_clut"], d["tex_w"], d["tex_h"], d["tex_fmt"])
            if tkey not in texs:
                fn = ruta_textura(a.tex_dir, d)
                if not os.path.exists(fn):
                    sys.exit("jugador_ge_a_p11m: falta textura %s" % fn)
                raw = open(fn, "rb").read()
                n = d["tex_w"] * d["tex_h"] * 4
                if len(raw) != n:
                    sys.exit("jugador_ge_a_p11m: %s mide %d, se esperaban %d" % (fn, len(raw), n))
                texi = len(texlist)
                texs[tkey] = texi
                texlist.append((d["tex_addr"], d["tex_w"], d["tex_h"], 0, 0,
                                make_mips(d["tex_w"], d["tex_h"], raw)))
            else:
                texi = texs[tkey]
        mi = len(matlist)
        mats[key] = mi
        matlist.append(("s%d_t%08x" % (d["seq"], d["tex_addr"]), 0,
                        1 if d["blend"] else 0, 1 if d["atest"] else 0, 0,
                        texi if texi is not None else 0xFFFFFFFF, d["tex_flags"],
                        d["tex_addr"], 0, 0, (1.0, 1.0, 1.0, 1.0)))

    verts = []
    indices = []
    sections = []
    max_fog = 0.0
    fog_bad = 0
    for d in sel:
        key = (d["tex_addr"], d["tex_clut"], d["tex_w"], d["tex_h"], d["tex_fmt"],
               d["tex_en"], d["blend"], d["atest"])
        mi = mats[key]
        lay = G.layout(d)
        base_v = len(verts)
        base_i = len(indices)
        for idx, raw in d["verts_raw"]:
            vg = dec_vert_gpu(d, lay, raw)
            p = G.world_point(d, vg["skin_gpu"])
            u = (vg["uv"][0] * d["texsu"] + d["texou"]) if d["tex_en"] else 0.0
            w = (vg["uv"][1] * d["texsv"] + d["texov"]) if d["tex_en"] else 0.0
            col = color_vert_gpu(d, vg)
            fog = fog_factor_gpu(d, vg)
            if fog > max_fog:
                max_fog = fog
            if fog < 1.0:
                fog_bad += 1
            verts.append((p[0], p[1], p[2], u, w) + col)
        n = len(d["verts_raw"])
        if d["type"] == 3:
            for i in range(0, n - 2, 3):
                indices.extend([base_v + i, base_v + i + 1, base_v + i + 2])
        elif d["type"] == 4:
            for i in range(n - 2):
                a0, b0, c0 = (i, i + 1, i + 2) if i % 2 == 0 else (i + 1, i, i + 2)
                indices.extend([base_v + a0, base_v + b0, base_v + c0])
        else:
            for i in range(1, n - 1):
                indices.extend([base_v, base_v + i, base_v + i + 1])
        sections.append((mi, base_i, len(indices) - base_i, base_v, n, 3, 0, d["seq"]))
    if fog_bad and not a.permitir_niebla:
        sys.exit("jugador_ge_a_p11m: %d vertices con niebla < 1 (max %.3f); P11VK aun no aplica "
                 "niebla (usar --permitir-niebla para omitirla)" % (fog_bad, max_fog))

    mn = [min(v[k] for v in verts) for k in range(3)]
    mx = [max(v[k] for v in verts) for k in range(3)]
    meta = [
        ("origen", "GE P11GEDM2 %s seq %d..%d" % (os.path.basename(a.volcado), a.desde, a.hasta)),
        ("prims", str(len(sel))),
        ("verts", str(len(verts))),
        ("tris", str(len(indices) // 3)),
        ("texturas", str(len(texlist))),
        ("luces", "color iluminado por vertice (ge_pull.vert/light_vertex)"),
        ("muestreo", "flags GE por material; cabecera P11M_FLAG_GE_TEX"),
        ("niebla", "max %.3f%s" % (max_fog, " (omitida)" if fog_bad else "")),
    ]
    raw = P.pack_p11m([
        (P.T_GEOM, 1, P.build_geom(verts, indices, sections, vertex_format=0)),
        (P.T_MATL, 1, P.build_matl(matlist)),
        (P.T_TEX, 1, P.build_tex(texlist)),
        (P.T_BOUNDS, 1, P.build_bounds(mn, mx)),
        (P.T_META, 1, P.build_meta(meta)),
    ], flags=getattr(P, "FLAG_GE_TEX", 32))
    with open(a.salida, "wb") as f:
        f.write(raw)
    # Verificacion del binario escrito (relee y valida).
    model = P.read_p11m(a.salida)
    errs, r = P.validate(model)
    if errs:
        sys.exit("jugador_ge_a_p11m: .p11m invalido: " + "; ".join(errs))
    print("escrito %s: %d bytes, %d primitivas, %d vertices, %d triangulos, %d materiales, %d texturas"
          % (a.salida, len(raw), len(sel), len(verts), len(indices) // 3, len(matlist), len(texlist)))
    print("bounds: (%.3f, %.3f, %.3f) .. (%.3f, %.3f, %.3f); niebla max %.3f%s"
          % (mn[0], mn[1], mn[2], mx[0], mx[1], mx[2], max_fog,
             " (%d vertices con niebla < 1)" % fog_bad if fog_bad else ""))
    if a.mvp:
        mvp = matriz_mvp(d0)
        with open(a.mvp, "w") as f:
            f.write(" ".join("%.9g" % x for x in mvp) + "\n")
        print("mvp: %s" % " ".join("%.6f" % x for x in mvp))
    return 0


if __name__ == "__main__":
    sys.exit(main())
