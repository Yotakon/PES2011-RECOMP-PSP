#!/usr/bin/env python3
"""Convierte caras y pelos de PES 2011 PS2 (`0_text.afs`, 2011PS2) a `.p11m`.

Uso:
  cara_pelo_ps2_a_p11m.py 0_text.afs ENTRADA SALIDA.p11m [--lod 0|1]
  cara_pelo_ps2_a_p11m.py 0_text.afs ENTRADA --obj SALIDA.obj [--lod 0|1]
  cara_pelo_ps2_a_p11m.py 0_text.afs ENTRADA --vif [--chunk N --vif-detalle --vif-hex F]
  cara_pelo_ps2_a_p11m.py 0_text.afs --lista [--tipo cara|pelo]
  cara_pelo_ps2_a_p11m.py 0_text.afs --todos DIR [--tipo cara|pelo] [--resumen]
  cara_pelo_ps2_a_p11m.py --help

Datos medidos en `0_text.afs` (2011PS2), mismo contenedor VIF que los cuerpos:
  - Caras: 1501-3100 (1600) y 8699-8779 (81, bloque 0 modelo + bloque 1 textura,
    sin LOD bajo). En 1501-3100: bloque 0 = modelo principal (1 hueso, 5 nodos,
    6-7 trozos), bloque 1 = segundo modelo/LOD bajo (1 hueso, 3 nodos, 3 trozos;
    158 vertices / 273 triangulos, misma caja), bloque 2 = textura 128x128 8 bits
    (cabecera 0x80 + paleta CSM1 0x400 + indices 0x4000) seguida de 4096 bytes =
    mip 64x64 con la misma paleta. Modelo local de cabeza en unidades de modelo
    (int16/16; p. ej. 1954: 57x94x82 unidades), igual que el cuerpo PS2.
  - Pelos: 3568-5167 (1600). Bloque 0 = modelo (1 hueso, 2 nodos, 1-22 trozos),
    bloque 1 = textura 128x128 8 bits con paleta, bloque 2 = mip 64x64 (4224 B sin
    paleta si fmt no trae 0x400; usa la paleta del bloque 1; si la trae, se decodifica
    con su propia paleta, p. ej. 5248 B en 6213-6223). Los bloques 5169+ sin textura
    no se incluyen en este hito.
  - Geometria: V3-16 posicion int16 (/16), V3-16 normal int16 (/32767; se niega como
    en cuerpos; las normales PS2 apuntan hacia dentro: 337/351 en 1501, 64/64 en 5169,
    312/312 en 6213), V2-16 UV (/4096), indices V4-16 con ADC y paridad GS/PES6.
    Caras y pelos no traen V4-8/V1-16 de colores: RGBA de vertice = blanco.
  - Salida: GEOM vfmt 2 (estatico con normales y color), MATL por (nodo,categoria) con
    la textura embebida, TEX con mip0 128x128 y mip1 64x64 reales + mips inferiores
    generados desde mip1, BOUNDS y META (coordenadas locales de cabeza; el montaje en
    el hueso 16 es identidad, medido en el juego real: docs/ps2-jugadores.md). El binario se verifica
    contra la reconstruccion antes de devolverlo y se relee tras escribirlo.
"""
import argparse
import math
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import p11m as P  # noqa: E402
from estadio_ps2_a_p11m import Afs, _paleta_ps2_8, tex_slot_info  # noqa: E402
from estadio_a_p11m import make_mips  # noqa: E402
import jugador_ps2_a_p11m as J  # noqa: E402

FACE_FIRST, FACE_LAST = 1501, 3100
FACE_EXTRA_FIRST, FACE_EXTRA_LAST = 8699, 8779
HAIR_FIRST, HAIR_LAST = 3568, 5167
SIG = b"\x03\x00\xff\xff\x08\x00\x00\x00\x80\x00\x00\x00"


def tipo_por_id(rid):
    if (FACE_FIRST <= rid <= FACE_LAST) or (FACE_EXTRA_FIRST <= rid <= FACE_EXTRA_LAST):
        return "cara"
    if HAIR_FIRST <= rid <= HAIR_LAST:
        return "pelo"
    raise ValueError("ID %d fuera de caras 1501-3100/8699-8779 o pelos 3568-5167" % rid)


def _f32(x):
    return struct.unpack("<f", struct.pack("<f", x))[0]


def _rgba_idx(idx, pal):
    out = bytearray(len(idx) * 4)
    for i, v in enumerate(idx):
        out[4 * i:4 * i + 4] = pal[4 * v:4 * v + 4]
    return bytes(out)


def _tex_info(b, esperado_w, esperado_h, bloque):
    info = tex_slot_info(b)
    if not info:
        raise ValueError("bloque %d: textura sin magic 0x29857294" % bloque)
    ident, w, h, fmt, stored = info
    if (w, h) != (esperado_w, esperado_h):
        raise ValueError("bloque %d: textura %dx%d (se esperaba %dx%d)" % (
            bloque, w, h, esperado_w, esperado_h))
    if stored != 0x4480 and (w, h) == (128, 128):
        raise ValueError("bloque %d: tamano de textura %#x inesperado" % (bloque, stored))
    return ident, w, h, fmt, stored


def decodificar_textura(blocks, tipo):
    """Devuelve (mips completos, min_alpha, texto_meta) de la textura de la entrada."""
    if tipo == "cara":
        if len(blocks) == 3:
            b, bi = blocks[2], 2
        elif len(blocks) == 2:
            b, bi = blocks[1], 1
        else:
            raise ValueError("cara: %d bloques" % len(blocks))
        if len(b) != 0x4480 + 0x1000:
            raise ValueError("cara: bloque de textura de %d B (se esperaba 21632)" % len(b))
        _id, w, h, fmt, stored = _tex_info(b, 128, 128, bi)
        if not (fmt & 0x400):
            raise ValueError("cara: textura sin paleta de 256 (%#x)" % fmt)
        pal = _paleta_ps2_8(b)
        idx0 = b[0x480:0x480 + 128 * 128]
        idx1 = b[stored:stored + 64 * 64]
        if len(idx0) != 128 * 128 or len(idx1) != 64 * 64:
            raise ValueError("cara: pixeles/mip truncados")
        rgba0, rgba1 = _rgba_idx(idx0, pal), _rgba_idx(idx1, pal)
        meta = "128x128 8b CSM1 + mip 64x64 real al final del bloque 2"
    else:
        b1, b2 = blocks[1], blocks[2]
        if len(b1) != 0x4480:
            raise ValueError("pelo: bloque 1 de %d B (se esperaba 17536)" % len(b1))
        _id, w, h, fmt1, stored1 = _tex_info(b1, 128, 128, 1)
        if not (fmt1 & 0x400):
            raise ValueError("pelo: textura principal sin paleta de 256 (%#x)" % fmt1)
        pal1 = _paleta_ps2_8(b1)
        rgba0 = _rgba_idx(b1[0x480:0x480 + 128 * 128], pal1)
        info2 = tex_slot_info(b2)
        if not info2:
            raise ValueError("pelo: bloque 2 sin textura")
        _id2, w2, h2, fmt2, stored2 = info2
        if (w2, h2) != (64, 64):
            raise ValueError("pelo: mip bloque 2 de %dx%d (se esperaba 64x64)" % (w2, h2))
        if len(b2) not in (0x80 + 64 * 64, 0x480 + 64 * 64):
            raise ValueError("pelo: bloque 2 de %d B inesperado" % len(b2))
        if fmt2 & 0x400:
            if len(b2) != 0x480 + 64 * 64:
                raise ValueError("pelo: mip con paleta propio de %d B" % len(b2))
            pal2 = _paleta_ps2_8(b2)
            idx1 = b2[0x480:0x480 + 64 * 64]
            det = "mip 64x64 con paleta propia"
        else:
            pal2 = pal1
            idx1 = b2[0x80:0x80 + 64 * 64]
            det = "mip 64x64 sin paleta (reutiliza la del bloque 1)"
        if len(rgba0) != 128 * 128 * 4 or len(idx1) != 64 * 64:
            raise ValueError("pelo: pixeles/mip truncados")
        rgba1 = _rgba_idx(idx1, pal2)
        meta = "128x128 8b CSM1 (bloque 1) + " + det + " (bloque 2)"
    lower = make_mips(64, 64, rgba1)
    if len(lower) != 7 or lower[0] != rgba1:
        raise ValueError("make_mips(64x64) inesperado: %d niveles" % len(lower))
    mips = [rgba0, rgba1] + list(lower[1:])
    if len(mips) != 8:
        raise ValueError("cadena de mips inesperada: %d" % len(mips))
    min_a = min(min(rgba0[3::4]), min(rgba1[3::4]))
    return mips, min_a, meta


def reconstruir_modelo(m, textura_idx, blend):
    """Reconstruye un modelo de 1 hueso: devuelve verts vfmt2, indices, secciones, mats, stats."""
    if len(m) < 0x80 or m[:12] != SIG:
        raise ValueError("bloque de modelo sin cabecera 03 00 FF FF")
    n1 = struct.unpack_from("<I", m, 0x0C)[0]
    n2 = struct.unpack_from("<I", m, 0x14)[0]
    if n1 != 1 or n2 != 0:
        raise ValueError("modelo de cabeza con %d huesos y %d pares (se esperaba 1/0)" % (n1, n2))
    n_nodes = struct.unpack_from("<I", m, 0x38)[0]
    o_nodes = struct.unpack_from("<I", m, 0x3C)[0]
    node_ids = list(struct.unpack_from("<%dI" % n_nodes, m, o_nodes))
    chunks = J.ps2_chunks(m)
    nd = struct.unpack_from("<I", m, 0x20)[0]
    if len(chunks) != nd:
        raise ValueError("%d trozos leidos != %d declarados" % (len(chunks), nd))
    verts, indices, secciones = [], [], []
    mats, mat_by_key = [], {}
    stats = dict(verts=0, tris=0, tris_deg=0, normal_cero=0, chunks=len(chunks), secs=0)
    for ci, (c, size) in enumerate(chunks):
        node_i = struct.unpack_from("<I", m, c + 0x34)[0]
        if node_i >= len(node_ids):
            raise ValueError("trozo %d: nodo %d fuera" % (ci, node_i))
        node_id = node_ids[node_i]
        raw_flags = struct.unpack_from("<I", m, c + 0x40)[0]
        cat = (raw_flags >> 24) & 0xFF
        key = (node_id, cat)
        if key not in mat_by_key:
            mat_by_key[key] = len(mats)
            # GS 2011 PS2 (dump 130952, ejemplo: jugador LOD 0 1232, cara g150/g151/g152,
            # pelo g156): ABE=1 ALPHA=0x44 (src-over) y TEST ate=1 atst=GREATER aref=0.
            mats.append(("n%04x_c%02d" % (node_id, cat), 0, 1, 1, 1,
                         textura_idx, raw_flags & 0xFFFFFF, 0, node_id, cat,
                         (1.0, 1.0, 1.0, 1.0)))
        runs = J.ps2_triangle_runs(m, c, size)
        local = {}
        base_v, base_i = len(verts), len(indices)
        for run in runs:
            idx_local = []
            for v in run:
                a = v["a"]
                if a in local:
                    idx_local.append(local[a])
                    continue
                if v["p"] is None or v["n"] is None or v["t"] is None:
                    raise ValueError("trozo %d vertice %d sin datos" % (ci, a))
                px, py, pz = v["p"]
                nx, ny, nz = v["n"]
                nn = math.sqrt(nx * nx + ny * ny + nz * nz)
                if nn < 1e-9:
                    ni = (0, 0, 0)
                    stats["normal_cero"] += 1
                else:
                    ni = (int(round(-nx / nn * 32767.0)),
                          int(round(-ny / nn * 32767.0)),
                          int(round(-nz / nn * 32767.0)))
                    ni = tuple(max(-32768, min(32767, x)) for x in ni)
                u, vv = v["t"][0] / 4096.0, v["t"][1] / 4096.0
                verts.append((px / 16.0, py / 16.0, pz / 16.0,
                              ni[0], ni[1], ni[2], 0, u, vv,
                              255, 255, 255, 255))
                local[a] = len(verts) - 1
                idx_local.append(local[a])
            for k in range(2, len(idx_local)):
                a, b, cc = idx_local[k - 2], idx_local[k - 1], idx_local[k]
                if k % 2 == 1:
                    b, cc = cc, b
                if a == b or b == cc or a == cc:
                    stats["tris_deg"] += 1
                    continue
                pa, pb, pc = verts[a][:3], verts[b][:3], verts[cc][:3]
                e1 = (pb[0] - pa[0], pb[1] - pa[1], pb[2] - pa[2])
                e2 = (pc[0] - pa[0], pc[1] - pa[1], pc[2] - pa[2])
                cr = (e1[1] * e2[2] - e1[2] * e2[1],
                      e1[2] * e2[0] - e1[0] * e2[2],
                      e1[0] * e2[1] - e1[1] * e2[0])
                if abs(cr[0]) + abs(cr[1]) + abs(cr[2]) < 1e-9:
                    stats["tris_deg"] += 1
                    continue
                indices.extend((a, b, cc))
                stats["tris"] += 1
        nv = len(verts) - base_v
        ni_ = len(indices) - base_i
        if ni_:
            secciones.append((mat_by_key[key], base_i, ni_, base_v, nv, 3, node_id, cat))
            stats["secs"] += 1
            stats["verts"] += nv
        else:
            del verts[base_v:]
    if not indices:
        raise ValueError("modelo sin geometria")
    xs = [v[0] for v in verts]; ys = [v[1] for v in verts]; zs = [v[2] for v in verts]
    bounds = ((min(xs), min(ys), min(zs)), (max(xs), max(ys), max(zs)))
    return verts, indices, secciones, mats, bounds, stats, chunks


def verificar_p11m(raw, verts, indices, secciones, mats, texs, bounds):
    ver, flags, blocks = P.unpack_p11m(raw)
    model = {"version": ver, "flags": flags, "size": len(raw), "blocks": {}}
    for typ, bver, data, off, size in blocks:
        model["blocks"].setdefault(typ, []).append(
            {"version": bver, "data": data, "offset": off, "size": size})
    errs, res = P.validate(model)
    if errs:
        raise AssertionError("P11M invalido: " + "; ".join(errs))
    if res.get("vertex_format") != 2:
        raise AssertionError("P11M: se esperaba vfmt 2")
    g = P.parse_geom(P.block_of(model, P.T_GEOM, 1))
    if g["nverts"] != len(verts) or g["nindices"] != len(indices):
        raise AssertionError("P11M: recuento verts/indices no coincide")
    if g["indices"] != list(indices):
        raise AssertionError("P11M: indices distintos")
    if [tuple(s) for s in g["sections"]] != [tuple(s) for s in secciones]:
        raise AssertionError("P11M: secciones distintas")
    for i, v in enumerate(verts):
        exp = (_f32(v[0]), _f32(v[1]), _f32(v[2]), v[3], v[4], v[5], v[6],
               _f32(v[7]), _f32(v[8]), v[9], v[10], v[11], v[12])
        if g["verts"][i] != exp:
            raise AssertionError("P11M: vertice %d distinto" % i)
    if P.block_of(model, P.T_MATL, 1) != P.build_matl(mats):
        raise AssertionError("P11M: MATL distinto")
    if P.block_of(model, P.T_TEX, 1) != P.build_tex(texs):
        raise AssertionError("P11M: TEX distinto")
    b = P.parse_bounds(P.block_of(model, P.T_BOUNDS, 1))
    mn, mx = bounds
    exp_b = (_f32(mn[0]), _f32(mn[1]), _f32(mn[2]), _f32(mx[0]), _f32(mx[1]), _f32(mx[2]))
    if tuple(b["min"]) + tuple(b["max"]) != exp_b:
        raise AssertionError("P11M: BOUNDS no coincide")
    return True


def escribir_p11m(path, raw):
    with open(path, "wb") as f:
        f.write(raw)
    with open(path, "rb") as f:
        if f.read() != raw:
            raise IOError("escritura P11M no coincide en %s" % path)
    return len(raw)


def convertir(afs, rid, lod=0):
    tipo = tipo_por_id(rid)
    bs, rawlen = J.read_blocks(afs, rid)
    if tipo == "cara":
        if len(bs) == 3 and bs[1][:12] == SIG:
            if lod not in (0, 1):
                raise ValueError("--lod de cara debe ser 0 o 1")
            m = bs[lod]
            lod1 = None
            if lod == 0:
                v1, i1, s1, _m1, _b1, st1, _c1 = reconstruir_modelo(bs[1], 0, 0)
                lod1 = st1
        elif len(bs) == 2 and bs[0][:12] == SIG:
            if lod != 0:
                raise ValueError("cara %d no tiene LOD bajo (bloque 1)" % rid)
            m = bs[0]
            lod1 = None
        else:
            raise ValueError("cara %d: bloques inesperados (%d)" % (rid, len(bs)))
    else:
        if len(bs) != 3:
            raise ValueError("pelo %d: bloques inesperados (%d)" % (rid, len(bs)))
        if lod != 0:
            raise ValueError("los pelos solo tienen lod 0")
        m = bs[0]
        lod1 = None
    mips, min_a, tex_det = decodificar_textura(bs, tipo)
    verts, indices, secciones, mats, bounds, stats, chunks = reconstruir_modelo(
        m, 0, 1)
    texs = [(rid, 128, 128, 0, lod, mips)]
    mn, mx = bounds
    kv = [
        ("formato", "P11M 1"),
        ("tipo", tipo),
        ("origen", "PES2011 PS2 0_text.afs (2011PS2)"),
        ("entrada", rid),
        ("bloque_modelo", lod),
        ("huesos_modelo", 1),
        ("tipo_geometria", "vfmt 2 estatico con normales, sin SKEL (coordenadas locales de cabeza)"),
        ("vertices", len(verts)),
        ("indices", len(indices)),
        ("triangulos", len(indices) // 3),
        ("triangulos_degenerados_omitidos", stats["tris_deg"]),
        ("normales_cero", stats["normal_cero"]),
        ("secciones", len(secciones)),
        ("materiales", len(mats)),
        ("estado_material", "GS 130952: blend=1 ALPHA=0x44, atest_ref=1 (ATST GREATER, AREF 0)"),
        ("texturas", 1),
        ("textura", tex_det),
        ("textura_alfa_min", min_a),
        ("escala_posicion", "/16 (PS2; mismo espacio que el cuerpo; antes /32)"),
        ("uv", "u,v raw/4096"),
        ("colores", "blanco (estos modelos no traen V4-8/V1-16)"),
        ("montaje", "coordenadas locales de cabeza; montaje en hueso 0x10 pendiente"),
    ]
    if lod1:
        kv.append(("lod_bajo_bloque1", "%d v %d t" % (lod1["verts"], lod1["tris"])))
        kv.append(("lod_bajo_degenerados", lod1["tris_deg"]))
    blocks = [
        (P.T_GEOM, 1, P.build_geom(verts, indices, secciones, vertex_format=2)),
        (P.T_MATL, 1, P.build_matl(mats)),
        (P.T_TEX, 1, P.build_tex(texs)),
        (P.T_BOUNDS, 1, P.build_bounds(mn, mx)),
        (P.T_META, 1, P.build_meta(kv)),
    ]
    raw = P.pack_p11m(blocks, flags=0)
    verificar_p11m(raw, verts, indices, secciones, mats, texs, bounds)
    info = dict(id=rid, tipo=tipo, verts=len(verts), tris=len(indices) // 3,
                secs=len(secciones), mats=len(mats), tam=len(raw),
                bounds=bounds, deg=stats["tris_deg"], verificado=True)
    return raw, info


def exportar_obj(afs, rid, path, lod=0):
    raw, info = convertir(afs, rid, lod=lod)
    ver, flags, blocks = P.unpack_p11m(raw)
    model = {"version": ver, "flags": flags, "size": len(raw), "blocks": {}}
    for typ, bver, data, off, size in blocks:
        model["blocks"].setdefault(typ, []).append(
            {"version": bver, "data": data, "offset": off, "size": size})
    g = P.parse_geom(P.block_of(model, P.T_GEOM, 1))
    mats = P.parse_matl(P.block_of(model, P.T_MATL, 1))
    out = ["# PES 2011 PS2 %s %d (bloque %d) reconstruido" % (info["tipo"], rid, lod),
           "# coordenadas locales de cabeza, normales negadas, UV /4096"]
    for v in g["verts"]:
        out.append("v %.6f %.6f %.6f" % (v[0], v[1], v[2]))
        out.append("vt %.6f %.6f" % (v[7], v[8]))
        out.append("vn %.6f %.6f %.6f" % (v[3] / 32767.0, v[4] / 32767.0, v[5] / 32767.0))
    for si, s in enumerate(g["sections"]):
        mat, fi, ic, fv, vc, topo, slot, chunk = s
        name = "%s_s%d" % (mats[mat]["name"], si)
        out.append("o %s" % name)
        out.append("g %s" % name)
        for k in range(0, ic, 3):
            ix = [g["indices"][fi + k + q] + 1 for q in range(3)]
            out.append("f %d/%d/%d %d/%d/%d %d/%d/%d" % (
                ix[0], ix[0], ix[0], ix[1], ix[1], ix[1], ix[2], ix[2], ix[2]))
    open(path, "w").write("\n".join(out) + "\n")
    mn, mx = info["bounds"]
    print("%s %d: %d v, %d t, %d secs, bbox min=(%.4f,%.4f,%.4f) max=(%.4f,%.4f,%.4f)" % (
        info["tipo"], rid, info["verts"], info["tris"], info["secs"],
        mn[0], mn[1], mn[2], mx[0], mx[1], mx[2]))
    print("OBJ -> %s" % path)
    return 0


def ids_tipo(tipo):
    if tipo == "cara":
        return list(range(FACE_FIRST, FACE_LAST + 1)) + list(range(FACE_EXTRA_FIRST, FACE_EXTRA_LAST + 1))
    if tipo == "pelo":
        return list(range(HAIR_FIRST, HAIR_LAST + 1))
    return (list(range(FACE_FIRST, FACE_LAST + 1)) +
            list(range(FACE_EXTRA_FIRST, FACE_EXTRA_LAST + 1)) +
            list(range(HAIR_FIRST, HAIR_LAST + 1)))


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("afs", nargs="?", help="0_text.afs de PES 2011 PS2 (2011PS2)")
    ap.add_argument("id", nargs="?", help="ID de entrada (caras 1501-3100/8699-8779, pelos 3568-5167)")
    ap.add_argument("salida", nargs="?", help="salida .p11m")
    ap.add_argument("--tipo", choices=("auto", "cara", "pelo"), default="auto",
                    help="filtro para --lista/--todos (auto = caras y pelos)")
    ap.add_argument("--lod", type=int, choices=(0, 1), default=0,
                    help="0 = modelo principal; 1 = segundo modelo/LOD bajo (solo caras)")
    ap.add_argument("--lista", action="store_true", help="lista IDs de caras/pelos")
    ap.add_argument("--todos", metavar="DIR", help="convierte a DIR/faces y DIR/hair")
    ap.add_argument("--resumen", action="store_true", help="imprime una linea por modelo")
    ap.add_argument("--obj", metavar="ARCHIVO", default=None, help="exporta recon. a OBJ")
    ap.add_argument("--vif", action="store_true", help="inspecciona VIF (no convierte)")
    ap.add_argument("--chunk", type=lambda x: int(x, 0), default=None)
    ap.add_argument("--vif-detalle", action="store_true")
    ap.add_argument("--vif-hex", metavar="ARCHIVO", default=None)
    ap.add_argument("--hex-limit", type=lambda x: int(x, 0), default=None)
    a = ap.parse_args()
    if not a.afs:
        ap.error("hace falta 0_text.afs")
    afs = Afs(a.afs)
    if a.vif or a.vif_hex or a.vif_detalle:
        if not a.id:
            ap.error("--vif necesita el ID")
        return J.inspeccionar_vif_modelo(afs, int(a.id), chunk=a.chunk,
                                         detalle=a.vif_detalle, hex_path=a.vif_hex,
                                         hex_limit=a.hex_limit)
    if a.lista:
        ids = []
        for t in (("cara",) if a.tipo == "cara" else ("pelo",) if a.tipo == "pelo"
                  else ("cara", "pelo")):
            ids += ids_tipo(t)
        print("%d modelos: %s" % (len(ids), " ".join(map(str, ids))))
        return 0
    if a.todos:
        os.makedirs(a.todos, exist_ok=True)
        tipos = ("cara", "pelo") if a.tipo == "auto" else (a.tipo,)
        errores = 0
        for tipo in tipos:
            sub = os.path.join(a.todos, "faces" if tipo == "cara" else "hair")
            os.makedirs(sub, exist_ok=True)
            tot = 0
            ids = ids_tipo(tipo)
            for rid in ids:
                try:
                    raw, info = convertir(afs, rid)
                    ruta = os.path.join(sub, "%d.p11m" % rid)
                    escribir_p11m(ruta, raw)
                    m = P.read_p11m(ruta)
                    errs, _r = P.validate(m)
                    if errs:
                        raise ValueError("validacion: " + "; ".join(errs))
                    tot += info["tam"]
                    if a.resumen:
                        print("%d %s: %d v %d t %d sec %d mat %d B" % (
                            rid, tipo, info["verts"], info["tris"], info["secs"],
                            info["mats"], info["tam"]))
                except Exception as e:
                    errores += 1
                    print("ERROR %s %d: %s" % (tipo, rid, e), file=sys.stderr)
            print("%s: %d modelos, %.1f MB" % (tipo, len(ids), tot / 1048576.0))
        return 1 if errores else 0
    if a.obj:
        if not a.id:
            ap.error("--obj necesita el ID")
        exportar_obj(afs, int(a.id), a.obj, lod=a.lod)
        if not a.salida:
            return 0
    if not a.id or not a.salida:
        ap.error("hacen falta ID y SALIDA (o --lista / --todos DIR)")
    raw, info = convertir(afs, int(a.id), lod=a.lod)
    escribir_p11m(a.salida, raw)
    print("%s %d -> %s: %d verts, %d tris, %d secs, %d mats, %d B"
          " (degenerados omitidos %d, verificado=%s)" % (
              info["tipo"], info["id"], a.salida, info["verts"], info["tris"],
              info["secs"], info["mats"], info["tam"], info["deg"],
              info.get("verificado", False)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
