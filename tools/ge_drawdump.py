#!/usr/bin/env python3
"""Lector de volcados GE del juego real (PES11_GE_DUMP del anfitrión).

El anfitrión (`runtime/common/ge.c`, volcado ge_dump_prim) escribe, para cada primitiva
dibujable de los vblancos pedidos, su estado completo: tipo, recuento, vtype, vaddr/iaddr,
textura, matrices mundo/vista/proyección, las 8 matrices de hueso (96 floats) y los bytes
crudos de cada vértice referenciado. Este lector lo resume, decodifica vértices con las
mismas reglas que el GE (incluido el skinning) y exporta primitivas a OBJ.

Uso:
  ge_drawdump.py VOLCADO                          resumen por vblanco
  ge_drawdump.py VOLCADO --list [--vblank V] [--wt 1] [--tex-ancho N] [--min-count N] [--max-count N]
  ge_drawdump.py VOLCADO --seq N [--verts]
  ge_drawdump.py VOLCADO --seq N --obj SALIDA.obj [--world]
  ge_drawdump.py --help

Formato del volcado (little-endian):
  cabecera "P11GEDM2" (v2, actual): por primitiva un registro empaquetado de 1052 B
  (campos de REC_FMT + muestreo, luces, material y niebla; ver EXTRA_CAMPOS) y
  `count` vértices crudos {u32 índice, u32 nbytes, nbytes}.
  "P11GEDMP" (v1, legado): registro de 740 B sin luces ni muestreo.
  La textura usada se escribe aparte como PPM/RGBA con PES11_GE_DUMP_TEX, con nombre
  tex_<dirección>_clut<CLUT>_<ancho>x<alto>_f<fmt>: el mismo patrón con otra paleta
  (pelo, cara, botas) es otra textura.
"""
import argparse
import math
import os
import struct
import sys

REC_FMT = "<Q8I10i9I4f16I136f"
REC_SZ = struct.calcsize(REC_FMT)
assert REC_SZ == 740, REC_SZ
CAMPOS = [
    "vblank", "magic", "seq", "type", "count", "vtype", "stride", "vaddr", "iaddr",
    "ftc", "fcol", "fnrm", "fpos", "fwt", "fidx", "fnw", "fmorph", "fthrough", "fsize",
    "tex_en", "tex_addr", "tex_clut", "tex_w", "tex_h", "tex_fmt", "tex_bufw", "tex_swz",
    "tex_func", "texsu", "texou", "texsv", "texov",
    "blend", "blend_a", "blend_b", "blend_eq", "atest", "atest_func", "atest_ref",
    "ztest", "ztest_func", "zwrite", "cull_en", "cull", "lighting", "fog", "clearmode", "fb_fmt",
]
MAT0 = len(CAMPOS)
# v2: campos extra entre fb_fmt y las matrices (mismo orden que ge_dump_rec en ge.c).
EXTRA_LAYOUT = [
    ("tex_flags", "I", 1), ("dither_enable", "I", 1), ("dither_mat", "I", 4),
    ("ambient_color", "I", 1), ("mat_update", "I", 1), ("nsign", "f", 1),
    ("mat_emissive", "f", 3), ("ambient_global", "f", 3), ("mat_ambient", "f", 3),
    ("mat_diffuse", "f", 3), ("mat_alpha", "f", 1),
    ("fog_end", "f", 1), ("fog_scale", "f", 1), ("fog_col", "I", 1),
    ("nlights", "I", 1), ("light_point", "I", 4),
    ("light_pos", "f", 12), ("light_att", "f", 12), ("light_amb", "f", 12), ("light_dif", "f", 12),
]
EXTRA_FMT = "".join(t * n for _, t, n in EXTRA_LAYOUT)
EXTRA_CAMPOS = [(name, n) for name, _, n in EXTRA_LAYOUT]
REC2_FMT = "<Q8I10i9I4f16I" + EXTRA_FMT + "136f"
REC2_SZ = struct.calcsize(REC2_FMT)
assert REC2_SZ == 1052, REC2_SZ
MATRICES = ["world", "view", "proj", "bone"]
MATRICES_N = [12, 12, 16, 96]


def _extra_campos(d, vals):
    k = 0
    for name, n in EXTRA_CAMPOS:
        if n == 1:
            d[name] = vals[k]
        else:
            d[name] = list(vals[k:k + n])
        k += n
    return k


def leer(path):
    """Devuelve la lista de primitivas: dict con campos, matrices y lista (idx, bytes)."""
    with open(path, "rb") as f:
        magic = f.read(8)
        if magic not in (b"P11GEDMP", b"P11GEDM2"):
            raise ValueError("no es un volcado P11GEDMP/P11GEDM2")
        data = f.read()
    v2 = magic == b"P11GEDM2"
    fmt, rsz = (REC2_FMT, REC2_SZ) if v2 else (REC_FMT, REC_SZ)
    out = []
    p = 0
    n = len(data)
    while p + 4 <= n:
        if p + rsz > n:
            break
        vals = struct.unpack_from(fmt, data, p)
        p += rsz
        d = dict(zip(CAMPOS, vals[:MAT0]))
        d["v2"] = v2
        if v2:
            k = _extra_campos(d, vals[MAT0:MAT0 + sum(n for _, n in EXTRA_CAMPOS)])
            rest = vals[MAT0 + k:]
        else:
            rest = vals[MAT0:]
        o = 0
        for name, cnt in zip(MATRICES, MATRICES_N):
            d[name] = list(rest[o:o + cnt])
            o += cnt
        verts = []
        for _ in range(d["count"]):
            if p + 8 > n:
                break
            idx, nb = struct.unpack_from("<II", data, p)
            p += 8
            raw = data[p:p + nb]
            p += nb
            verts.append((idx, raw))
        d["verts_raw"] = verts
        out.append(d)
    return out


def alinear(o, a):
    return (o + a - 1) & ~(a - 1)


def layout(d):
    """Mismos desplazamientos que vformat_decode de ge.c."""
    tc, col, nrm, pos, wt, idx = d["ftc"], d["fcol"], d["fnrm"], d["fpos"], d["fwt"], d["fidx"]
    nw = d["fnw"]
    SZ = {0: 0, 1: 1, 2: 2, 3: 4}
    off = 0
    maxa = 1
    lay = {}
    if wt:
        a = SZ[wt]; off = alinear(off, a); lay["wt"] = off; off += a * nw; maxa = max(maxa, a)
    if tc:
        a = SZ[tc]; off = alinear(off, a); lay["tc"] = off; off += 2 * a; maxa = max(maxa, a)
    if col:
        a = 4 if col == 7 else 2; off = alinear(off, a); lay["col"] = off; off += a; maxa = max(maxa, a)
    if nrm:
        a = SZ[nrm]; off = alinear(off, a); lay["nrm"] = off; off += 3 * a; maxa = max(maxa, a)
    if pos:
        a = SZ[pos]; off = alinear(off, a); lay["pos"] = off; off += 3 * a; maxa = max(maxa, a)
    lay["size"] = alinear(off, maxa)
    return lay


def rd_f32(b, o):
    return struct.unpack_from("<f", b, o)[0]


def dec_vert(d, lay, raw):
    """Decodifica un vértice crudo: posición, uv, normal, pesos, color (como ge.c)."""
    tc, col, nrm, pos, wt = d["ftc"], d["fcol"], d["fnrm"], d["fpos"], d["fwt"]
    thr = d["fthrough"]
    v = {"p": [0.0, 0.0, 0.0], "uv": [0.0, 0.0], "n": [0.0, 0.0, 1.0], "w": [], "col": None}
    if pos == 1:
        v["p"] = [struct.unpack_from("<b", raw, lay["pos"] + k)[0] / (1.0 if thr else 128.0) for k in range(3)]
    elif pos == 2:
        if thr:
            x, y = struct.unpack_from("<hh", raw, lay["pos"])
            z = struct.unpack_from("<H", raw, lay["pos"] + 4)[0]
            v["p"] = [float(x), float(y), float(z)]
        else:
            v["p"] = [struct.unpack_from("<h", raw, lay["pos"] + 2 * k)[0] / 32768.0 for k in range(3)]
    elif pos == 3:
        v["p"] = [rd_f32(raw, lay["pos"] + 4 * k) for k in range(3)]
    if tc == 1:
        v["uv"] = [raw[lay["tc"]] / (1.0 if thr else 128.0), raw[lay["tc"] + 1] / (1.0 if thr else 128.0)]
    elif tc == 2:
        u, w = struct.unpack_from("<HH", raw, lay["tc"])
        v["uv"] = [u / (1.0 if thr else 32768.0), w / (1.0 if thr else 32768.0)]
    elif tc == 3:
        v["uv"] = [rd_f32(raw, lay["tc"]), rd_f32(raw, lay["tc"] + 4)]
    if col == 4:
        c = struct.unpack_from("<H", raw, lay["col"])[0]
        v["col"] = ((c & 31) * 255 // 31, ((c >> 5) & 63) * 255 // 63, ((c >> 11) & 31) * 255 // 31, 255)
    elif col == 5:
        c = struct.unpack_from("<H", raw, lay["col"])[0]
        v["col"] = ((c & 31) * 255 // 31, ((c >> 5) & 31) * 255 // 31, ((c >> 10) & 31) * 255 // 31,
                    255 if (c >> 15) else 0)
    elif col == 6:
        c = struct.unpack_from("<H", raw, lay["col"])[0]
        v["col"] = tuple(((c >> (4 * k)) & 15) * 17 for k in (0, 1, 2, 3))
    elif col == 7:
        r, g, b, a = raw[lay["col"]:lay["col"] + 4]
        v["col"] = (r, g, b, a)
    if wt:
        ws = []
        for k in range(d["fnw"]):
            if wt == 1:
                ws.append(raw[lay["wt"] + k] / 128.0)
            elif wt == 2:
                ws.append(struct.unpack_from("<H", raw, lay["wt"] + 2 * k)[0] / 32768.0)
            else:
                ws.append(rd_f32(raw, lay["wt"] + 4 * k))
        v["w"] = ws
    if nrm == 1:
        v["n"] = [struct.unpack_from("<b", raw, lay["nrm"] + k)[0] / 127.0 for k in range(3)]
    elif nrm == 2:
        v["n"] = [struct.unpack_from("<h", raw, lay["nrm"] + 2 * k)[0] / 32767.0 for k in range(3)]
    elif nrm == 3:
        v["n"] = [rd_f32(raw, lay["nrm"] + 4 * k) for k in range(3)]
    return v


def skin_point(d, p, ws):
    """Punto tras el skinning (sin la matriz de mundo), como ge.c vertex_transform."""
    x, y, z = p
    if not d["fwt"] or d["fthrough"]:
        return [x, y, z]
    sx = sy = sz = 0.0
    for i, w in enumerate(ws):
        if w == 0:
            continue
        B = d["bone"][i * 12:(i + 1) * 12]
        sx += w * (x * B[0] + y * B[3] + z * B[6] + B[9])
        sy += w * (x * B[1] + y * B[4] + z * B[7] + B[10])
        sz += w * (x * B[2] + y * B[5] + z * B[8] + B[11])
    return [sx, sy, sz]


def world_point(d, p):
    W = d["world"]
    x, y, z = p
    return [x * W[0] + y * W[3] + z * W[6] + W[9],
            x * W[1] + y * W[4] + z * W[7] + W[10],
            x * W[2] + y * W[5] + z * W[8] + W[11]]


def f32(x):
    """Redondea a float32 (las operaciones del GE y sus shaders son float32)."""
    return struct.unpack("<f", struct.pack("<f", x))[0]


def _clamp255(v):
    return 0 if v < 0 else 255 if v > 255 else int(v)


def _rgb01(c):
    return ((c & 255) / 255.0, ((c >> 8) & 255) / 255.0, ((c >> 16) & 255) / 255.0)


def color_vert(d, v):
    """Color RGBA8 del vértice como ge.c (vertex_transform + light_vertex), a partir del
    volcado v2. v necesita: skin (modelo tras skinning), n (normal tras skinning), col
    (color crudo o None). Devuelve (r,g,b,a) o None si el volcado es v1."""
    if not d.get("v2"):
        return None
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
    x, y, z = v["skin"]
    nx, ny, nz = v["n"]
    if d["fwt"] and not d["fthrough"]:
        tx = ty = tz = 0.0
        for i, w in enumerate(v["w"]):
            if w == 0:
                continue
            B = d["bone"][i * 12:(i + 1) * 12]
            tx += w * (nx * B[0] + ny * B[3] + nz * B[6])
            ty += w * (nx * B[1] + ny * B[4] + nz * B[7])
            tz += w * (nx * B[2] + ny * B[5] + nz * B[8])
        nx, ny, nz = tx, ty, tz
    sign = d["nsign"]
    wn = [(nx * W[k] + ny * W[3 + k] + nz * W[6 + k]) * sign for k in range(3)]
    wp = [x * W[k] + y * W[3 + k] + z * W[6 + k] + W[9 + k] for k in range(3)]
    nl = math.sqrt(wn[0] ** 2 + wn[1] ** 2 + wn[2] ** 2)
    if nl > 0:
        wn = [wn[0] / nl, wn[1] / nl, wn[2] / nl]
    vc = _rgb01(raw)
    mu = d["mat_update"]
    amb = [vc[k] if (has_col and (mu & 1)) else d["mat_ambient"][k] for k in range(3)]
    dif = [vc[k] if (has_col and (mu & 2)) else d["mat_diffuse"][k] for k in range(3)]
    out = [d["mat_emissive"][k] + d["ambient_global"][k] * amb[k] for k in range(3)]
    a = d["mat_alpha"]
    if has_col and (mu & 1):
        a *= float(raw[3]) / float(((d["ambient_color"] >> 24) & 255) | 1)
    nl_n = d["nlights"]
    for i in range(nl_n):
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
    return (_clamp255(int(out[0] * 255.0)), _clamp255(int(out[1] * 255.0)),
            _clamp255(int(out[2] * 255.0)), _clamp255(int(a * 255.0 + 0.5)))


def fog_factor_vert(d, v):
    """Factor de niebla [0,1] del vértice (1 = sin niebla), como ge.c/ge_pull.vert."""
    if not d.get("fog") or d["fthrough"] or not d.get("v2"):
        return 1.0
    W, V = d["world"], d["view"]
    fz = [V[2] * W[k * 3] + V[5] * W[k * 3 + 1] + V[8] * W[k * 3 + 2] +
          (V[11] if k == 3 else 0.0) for k in range(4)]
    x, y, z = v["skin"]
    vz = x * fz[0] + y * fz[1] + z * fz[2] + fz[3]
    k = (vz + d["fog_end"]) * d["fog_scale"]
    return 0.0 if k <= 0 else 1.0 if k >= 1 else k


def decodificar(d):
    lay = layout(d)
    vs = []
    for idx, raw in d["verts_raw"]:
        v = dec_vert(d, lay, raw)
        v["idx"] = idx
        v["skin"] = skin_point(d, v["p"], v["w"])
        v["world"] = world_point(d, v["skin"])
        if d.get("v2"):
            v["col_lit"] = color_vert(d, v)
            v["fog"] = fog_factor_vert(d, v)
        vs.append(v)
    return vs


def bounds(pts):
    if not pts:
        return [0, 0, 0], [0, 0, 0]
    mn = [min(p[k] for p in pts) for k in range(3)]
    mx = [max(p[k] for p in pts) for k in range(3)]
    return mn, mx


def resumen(ps):
    frames = {}
    for d in ps:
        frames.setdefault(d["vblank"], []).append(d)
    print("primitivas: %d, vblancos: %d" % (len(ps), len(frames)))
    for vb in sorted(frames):
        ds = frames[vb]
        skins = sum(1 for d in ds if d["fwt"])
        texs = sum(1 for d in ds if d["tex_en"])
        verts = sum(d["count"] for d in ds)
        tipos = {}
        for d in ds:
            tipos[d["type"]] = tipos.get(d["type"], 0) + 1
        print("  vblanco %d: %d prim, %d tex, %d skin, %d verts, tipos %s" % (
            vb, len(ds), texs, skins, verts, tipos))


def listar(ps, a):
    for d in ps:
        if a.vblank is not None and d["vblank"] != a.vblank:
            continue
        if a.wt is not None and bool(d["fwt"]) != bool(a.wt):
            continue
        if a.tex_ancho is not None and (not d["tex_en"] or d["tex_w"] != a.tex_ancho):
            continue
        if a.tex_alto is not None and (not d["tex_en"] or d["tex_h"] != a.tex_alto):
            continue
        if a.min_count is not None and d["count"] < a.min_count:
            continue
        if a.max_count is not None and d["count"] > a.max_count:
            continue
        print("seq %d vb %d type %d n %d vtype %06X stride %d vaddr %08X tex %s %dx%d f%d addr %08X wt%d" % (
            d["seq"], d["vblank"], d["type"], d["count"], d["vtype"], d["stride"], d["vaddr"],
            "on" if d["tex_en"] else "off", d["tex_w"], d["tex_h"], d["tex_fmt"], d["tex_addr"], d["fwt"]))


def detalle(d, ver_verts):
    print("seq %d vblanco %d tipo %d count %d vtype %06X stride %d vaddr %08X iaddr %08X" % (
        d["seq"], d["vblank"], d["type"], d["count"], d["vtype"], d["stride"], d["vaddr"], d["iaddr"]))
    print("  f: tc=%d col=%d nrm=%d pos=%d wt=%d idx=%d nw=%d morph=%d through=%d size=%d" % (
        d["ftc"], d["fcol"], d["fnrm"], d["fpos"], d["fwt"], d["fidx"], d["fnw"],
        d["fmorph"], d["fthrough"], d["fsize"]))
    print("  tex: en=%d addr=%08X %dx%d fmt=%d bufw=%d swz=%d func=%d clut=%08X" % (
        d["tex_en"], d["tex_addr"], d["tex_w"], d["tex_h"], d["tex_fmt"], d["tex_bufw"],
        d["tex_swz"], d["tex_func"], d["tex_clut"]))
    print("  state: blend=%d(%d,%d,%d) atest=%d(f%d ref%d) ztest=%d(f%d) zwrite=%d cull=%d/%d lit=%d fog=%d clear=%X fb_fmt=%d" % (
        d["blend"], d["blend_a"], d["blend_b"], d["blend_eq"], d["atest"], d["atest_func"],
        d["atest_ref"], d["ztest"], d["ztest_func"], d["zwrite"], d["cull_en"], d["cull"],
        d["lighting"], d["fog"], d["clearmode"], d["fb_fmt"]))
    if d.get("v2"):
        fl = d["tex_flags"]
        print("  tex: clamp=%d/%d linear=%d/%d mip=%d/%d alpha=%d" % (
            fl & 1, (fl >> 1) & 1, (fl >> 2) & 1, (fl >> 3) & 1,
            (fl >> 4) & 1, (fl >> 5) & 1, (fl >> 6) & 1))
        print("  light: n=%d update=%d amb=%08X alpha=%.4f emissive=%s ambient=%s" % (
            d["nlights"], d["mat_update"], d["ambient_color"], d["mat_alpha"],
            [round(x, 3) for x in d["mat_emissive"]], [round(x, 3) for x in d["ambient_global"]]))
        print("  world:", [round(x, 4) for x in d["world"]])
    print("  view :", [round(x, 4) for x in d["view"]])
    print("  proj :", [round(x, 4) for x in d["proj"]])
    for i in range(8):
        B = d["bone"][i * 12:(i + 1) * 12]
        if any(abs(x) > 1e-9 for x in B):
            print("  bone%d:" % i, [round(x, 4) for x in B])
    vs = decodificar(d)
    mn, mx = bounds([v["skin"] for v in vs])
    print("  skin bounds: (%.3f, %.3f, %.3f) .. (%.3f, %.3f, %.3f) ext (%.3f, %.3f, %.3f)" % (
        mn[0], mn[1], mn[2], mx[0], mx[1], mx[2], mx[0] - mn[0], mx[1] - mn[1], mx[2] - mn[2]))
    mnw, mxw = bounds([v["world"] for v in vs])
    print("  world bounds: (%.3f, %.3f, %.3f) .. (%.3f, %.3f, %.3f) ext (%.3f, %.3f, %.3f)" % (
        mnw[0], mnw[1], mnw[2], mxw[0], mxw[1], mxw[2], mxw[0] - mnw[0], mxw[1] - mnw[1], mxw[2] - mnw[2]))
    if ver_verts:
        for j, v in enumerate(vs[:16]):
            print("  v%d idx=%d p=%s uv=%s w=%s skin=%s world=%s" % (
                j, v["idx"], [round(x, 5) for x in v["p"]], [round(x, 4) for x in v["uv"]],
                [round(x, 4) for x in v["w"]], [round(x, 3) for x in v["skin"]],
                [round(x, 3) for x in v["world"]]))


def triangulos(d, vs, n):
    """Triángulos (índices a la lista vs) según el tipo de primitiva GE 3/4/5."""
    t = d["type"]
    ii = []
    if t == 3:
        for i in range(0, n - 2, 3):
            ii.append((i, i + 1, i + 2))
    elif t == 4:
        for i in range(n - 2):
            ii.append((i, i + 1, i + 2) if i % 2 == 0 else (i + 1, i, i + 2))
    elif t == 5:
        for i in range(1, n - 1):
            ii.append((0, i, i + 1))
    return ii


def exportar_obj(d, path, world):
    vs = decodificar(d)
    tris = triangulos(d, vs, len(vs))
    with open(path, "w") as f:
        f.write("# ge_drawdump seq %d vblanco %d type %d vtype 0x%06X\n" % (
            d["seq"], d["vblank"], d["type"], d["vtype"]))
        f.write("o prim_%d_%d\n" % (d["vblank"], d["seq"]))
        for v in vs:
            p = v["world"] if world else v["skin"]
            f.write("v %.6f %.6f %.6f\n" % (p[0], p[1], p[2]))
            f.write("vt %.6f %.6f\n" % (v["uv"][0], -v["uv"][1]))
            f.write("vn %.6f %.6f %.6f\n" % (v["n"][0], v["n"][1], v["n"][2]))
        for a, b, c in tris:
            f.write("f %d/%d/%d %d/%d/%d %d/%d/%d\n" % (
                a + 1, a + 1, a + 1, b + 1, b + 1, b + 1, c + 1, c + 1, c + 1))
    print("escrito %s: %d vértices, %d triángulos (%s)" % (
        path, len(vs), len(tris), "mundo" if world else "skin/modelo"))


def main():
    ap = argparse.ArgumentParser(
        description="Lector de volcados PES11_GE_DUMP del GE del juego (ver cabecera).",
        epilog="El volcado se genera en el anfitrión con PES11_GE_DUMP=archivo, "
               "PES11_GE_DUMP_AT=vblanco, PES11_GE_DUMP_N=cuadros y PES11_GE_DUMP_TEX=dir.")
    ap.add_argument("volcado", help="archivo escrito por PES11_GE_DUMP")
    ap.add_argument("--list", action="store_true", help="lista primitivas con filtros")
    ap.add_argument("--vblank", type=int, default=None)
    ap.add_argument("--wt", type=int, default=None, help="1 con skinning, 0 sin él")
    ap.add_argument("--tex-ancho", type=int, default=None)
    ap.add_argument("--tex-alto", type=int, default=None)
    ap.add_argument("--min-count", type=int, default=None)
    ap.add_argument("--max-count", type=int, default=None)
    ap.add_argument("--seq", type=int, default=None, help="detalle de la primitiva seq")
    ap.add_argument("--verts", action="store_true", help="con --seq: imprime vértices decodificados")
    ap.add_argument("--obj", default=None, help="con --seq: exporta esa primitiva a OBJ")
    ap.add_argument("--world", action="store_true", help="con --obj: escribe coordenadas de mundo")
    a = ap.parse_args()
    ps = leer(a.volcado)
    if a.seq is not None:
        sel = [d for d in ps if d["seq"] == a.seq]
        if not sel:
            sys.exit("ge_drawdump: no existe seq %d" % a.seq)
        detalle(sel[0], a.verts)
        if a.obj:
            exportar_obj(sel[0], a.obj, a.world)
        return
    if a.list:
        listar(ps, a)
    else:
        resumen(ps)


if __name__ == "__main__":
    main()
