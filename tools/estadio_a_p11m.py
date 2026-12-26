#!/usr/bin/env python3
"""Convierte un estadio de PES 2011 PSP (0TEXT.cpk) a nuestro formato `.p11m`.

Uso:
  estadio_a_p11m.py 0TEXT.cpk ID SALIDA.p11m [--aux-entries 8837,8838,9038,9039]
  estadio_a_p11m.py --bin ENTRADA.bin ID SALIDA.p11m
  estadio_a_p11m.py 0TEXT.cpk --todos DIR [--resumen]
  estadio_a_p11m.py --help

Entrada: entrada de 0TEXT de un modelo de estadio (8879..9035; ver
PES-PSP/kitserver11/docs/estadios/psp_resumen.csv). El contenedor de la entrada
tiene bloques `00 06` (0 = texturas, 4..6 = variantes de texturas de publicidad,
1 = geometria, 2/3 = datos). Las texturas que faltan en la entrada del modelo se
buscan por ID en las entradas auxiliares medidas 8837/8838 (publico 0x2778) y
9038/9039 (0x2745 y 0x2748).

Geometria de cada ranura (formato comprobado con psp_a_obj.py de PES-PSP):
  cabecera del modelo 03 00 FF FF ...; +0x18 = lista de IDs de textura (n en +0x38),
  +0x20 = numero de trozos dibujables, +0x24 = primer trozo, +0x2C = tamano declarado.
  Trozo: +0x10 = vertices, +0x2C = VERTEXTYPE, lista de GPU desde +0xB0 hasta RET (0x0B),
  vertices detras; +0x34 = indice en la lista de texturas, +0x40 = flags crudos.
  Vertice: UV u16 (si tex=2), color RGBA8 (si col=7), posicion float x3 al final
  (escala /256, ejes (x, -y, z)); UV = (raw-0x8000)/4096.
  PRIM: 3 lista, 4 tira, 5 abanico. Se conservan los indices ya triangulados.
Texturas PSP: cabecera 0x29857294, +0x0C ID, +0x10 formato, +0x14 ancho/alto u16,
  +0x40 paleta (16 colores si 4 bits; 256 si 8 bits), datos con swizzle 16x8.
  Se decodifican a RGBA8 y se generan mips en el conversor.

Salida: .p11m con bloques GEOM/MATL/TEX/BOUNDS/META (ver docs/p11m-formato.md).
Los flags crudos +0x40 se guardan en MATL; la correspondencia flag->mezcla queda
pendiente de descifrar (Ghidra) y se documenta en META. Las variantes repetidas de
un mismo ID de textura (bloques 4..6, auxiliares) se guardan todas; el material usa
la primera aparicion. `--strict` falla si queda algun ID de textura sin resolver.
"""
import argparse
import math
import os
import struct
import sys
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import cpk  # noqa: E402
import p11m as P  # noqa: E402

SIG = b"\x03\x00\xff\xff\x08\x00\x00\x00\x80\x00\x00\x00"
TEX_MAGIC = b"\x94\x72\x85\x29"
PSP_MODEL_IDS = [8879, 8885, 8888, 8891, 8894, 8897, 8900, 8903, 8906, 8909,
                 8912, 8915, 8918, 8921, 8924, 8927, 8930, 8933, 8936, 8939,
                 8942, 8945, 8948, 8951, 8954, 8957, 8960, 8963, 8966, 8969,
                 8972, 8975, 8978, 8981, 8984, 8987, 8990, 8993, 8996, 8999,
                 9002, 9005, 9008, 9011, 9014, 9017, 9020, 9023, 9026, 9029,
                 9032, 9035]
AUX_DEFAULT = "8837,8838,9038,9039"


# ------------------------------------------------------------------ contenedor CPK / entradas

def entry_from_cpk(cpk_data, rows, rid):
    r = rows[rid]
    off = int(r["FileOffset"])
    return cpk_data[off:off + int(r["FileSize"])]


def entry_payload(ent):
    """Contenido de un contenedor 00 06 de entrada de 0TEXT (descomprime si flag=1)."""
    if len(ent) < 32 or ent[:2] != b"\x00\x06":
        raise ValueError("no es contenedor 00 06")
    _w0, cs, _ds = struct.unpack_from("<III", ent, 0)
    if ent[2] == 1:
        return zlib.decompress(ent[32:32 + cs])
    return ent[32:32 + cs]


def entry_slots(ent):
    """Lista de slots (bytes desde su offset) de un contenedor 00 06."""
    p = entry_payload(ent)
    if len(p) < 8:
        raise ValueError("contenedor vacio")
    n = struct.unpack_from("<I", p, 0)[0]
    if n > 512 or 8 + 4 * n > len(p):
        raise ValueError("tabla de slots invalida (%d)" % n)
    offs = struct.unpack_from("<%dI" % n, p, 8)
    return [p[o:] for o in offs if o]


def block_data(slot):
    """Datos de un bloque 00 06 (descomprime si flag=1)."""
    if len(slot) < 32 or slot[:2] != b"\x00\x06":
        raise ValueError("slot no es bloque 00 06")
    _w0, cs, _ds = struct.unpack_from("<III", slot, 0)
    if slot[2] == 1:
        return zlib.decompress(slot[32:32 + cs])
    return slot[32:32 + cs]


# ------------------------------------------------------------------ texturas PSP

def _deswizzle(data, rowbytes, height):
    """Deshace el swizzle PSP (bloques de 16 B de ancho x 8 filas)."""
    out = bytearray(len(data))
    o = 0
    for by in range(0, height, 8):
        for bx in range(0, rowbytes, 16):
            for y in range(8):
                d = (by + y) * rowbytes + bx
                out[d:d + 16] = data[o:o + 16]
                o += 16
    return bytes(out)


def decode_psp_texture(t):
    """Textura PSP (cabecera 0x29857294) -> (w, h, rgba_bytes, fmt)."""
    if t[:4] != TEX_MAGIC:
        raise ValueError("textura sin magic PSP")
    stored, ident = struct.unpack_from("<II", t, 8)
    fmt = struct.unpack_from("<I", t, 0x10)[0]
    w, h = struct.unpack_from("<HH", t, 0x14)
    if w == 0 or h == 0 or w & (w - 1) or h & (h - 1):
        raise ValueError("textura %#x: tamano no potencia de dos %dx%d" % (ident, w, h))
    if fmt & 0x400:  # 8 bits indizados (256 colores)
        base = 0x440 + w * h
        if stored < base or len(t) < base:
            raise ValueError("textura %#x: 8 bits incompleta" % ident)
        pal = t[0x40:0x440]
        lin = _deswizzle(t[0x440:0x440 + w * h], w, h)
        rgba = bytearray(w * h * 4)
        for i, idx in enumerate(lin):
            rgba[4 * i:4 * i + 4] = pal[4 * idx:4 * idx + 4]
        return w, h, bytes(rgba), "%02x8" % (fmt >> 16)
    else:  # 4 bits indizados (16 colores)
        base = 0x80 + w * h // 2
        if stored < base or len(t) < base:
            raise ValueError("textura %#x: 4 bits incompleta" % ident)
        pal = t[0x40:0x80]
        lin = _deswizzle(t[0x80:0x80 + w * h // 2], w // 2, h)
        rgba = bytearray(w * h * 4)
        k = 0
        for v in lin:
            for idx in (v & 15, v >> 4):
                if k >= w * h:
                    break
                rgba[4 * k:4 * k + 4] = pal[4 * idx:4 * idx + 4]
                k += 1
        return w, h, bytes(rgba), "%02x4" % (fmt >> 16)


def make_mips(w, h, rgba):
    """Cadena de mips RGBA8 con promedio 2x2 ponderado por alfa (premultiplicado)."""
    mips = [rgba]
    cw, ch, cur = w, h, rgba
    while cw > 1 or ch > 1:
        nw, nh = max(1, cw // 2), max(1, ch // 2)
        out = bytearray(nw * nh * 4)
        for y in range(nh):
            y0 = min(ch - 1, 2 * y)
            y1 = min(ch - 1, 2 * y + 1)
            for x in range(nw):
                x0 = min(cw - 1, 2 * x)
                x1 = min(cw - 1, 2 * x + 1)
                sa = sr = sg = sb = 0
                for yy in (y0, y1):
                    for xx in (x0, x1):
                        o = (yy * cw + xx) * 4
                        r, g, b, a = cur[o:o + 4]
                        sa += a
                        sr += r * a
                        sg += g * a
                        sb += b * a
                o = (y * nw + x) * 4
                if sa:
                    out[o:o + 4] = bytes((sr // sa, sg // sa, sb // sa, sa // 4))
                else:
                    out[o:o + 4] = b"\0\0\0\0"
        mips.append(bytes(out))
        cur, cw, ch = bytes(out), nw, nh
    return mips


def tex_slot_header(slot):
    """(id, w, h, fmt, stored) si el slot es una textura PSP; None si no."""
    if len(slot) < 0x18 or slot[:4] != TEX_MAGIC:
        return None
    stored, ident = struct.unpack_from("<II", slot, 8)
    fmt = struct.unpack_from("<I", slot, 0x10)[0]
    w, h = struct.unpack_from("<HH", slot, 0x14)
    return ident, w, h, fmt, stored


# ------------------------------------------------------------------ geometria

def layout(vt):
    """Distribucion de campos de un vertice PSP (misma que psp_a_obj.py)."""
    sz = {0: 0, 1: 1, 2: 2, 3: 4}
    tex, col, nor, pos, wt = vt & 3, (vt >> 2) & 7, (vt >> 5) & 3, (vt >> 7) & 3, (vt >> 9) & 3
    nw = ((vt >> 14) & 7) + 1
    off, mx, o = 0, 1, {}

    def add(nombre, n, a):
        nonlocal off, mx
        off = (off + a - 1) // a * a
        o[nombre] = off
        off += n
        mx = max(mx, a)
    colsz = {4: 2, 5: 2, 6: 2, 7: 4}.get(col, 0)
    if wt:
        add("pesos", sz[wt] * nw, sz[wt])
    if tex:
        add("uv", {1: 2, 2: 4, 3: 8}.get(tex, 0), sz[tex])
    if col:
        add("col", colsz, min(colsz, 4))
    if nor:
        add("nor", {1: 3, 2: 6, 3: 12}[nor], sz[nor])
    if pos:
        add("pos", {1: 3, 2: 6, 3: 12}[pos], sz[pos])
    o["tam"] = (off + mx - 1) // mx * mx
    o["tex"], o["colv"], o["pos_t"] = tex, col, pos
    return o


def parse_slot_chunks(m, slot_idx, tex_ids):
    """Devuelve (verts, indices, sections, metas) de una ranura de geometria."""
    if m[:12] != SIG:
        return None
    decl = struct.unpack_from("<I", m, 0x2C)[0]
    ntex = struct.unpack_from("<I", m, 0x38)[0]
    toff = struct.unpack_from("<I", m, 0x18)[0]
    if ntex != len(tex_ids) or decl > len(m):
        raise ValueError("ranura %d: cabecera incoherente (tex %d/%d decl %d/%d)" % (
            slot_idx, ntex, len(tex_ids), decl, len(m)))
    nchunks = struct.unpack_from("<I", m, 0x20)[0]
    cc = struct.unpack_from("<I", m, 0x24)[0]
    verts, indices, sections, metas = [], [], [], []
    for ci in range(nchunks):
        if cc + 0xB0 > decl:
            raise ValueError("ranura %d trozo %d: fuera del modelo" % (slot_idx, ci))
        size = struct.unpack_from("<I", m, cc)[0]
        if size == 0 or cc + size > decl:
            raise ValueError("ranura %d trozo %d: tamano 0x%x fuera (decl 0x%x)" % (
                slot_idx, ci, size, decl))
        vt = struct.unpack_from("<I", m, cc + 0x2C)[0]
        tex_i = struct.unpack_from("<I", m, cc + 0x34)[0]
        flags = struct.unpack_from("<I", m, cc + 0x40)[0]
        # comandos de la lista (hasta RET 0x0B)
        p = cc + 0xB0
        va = ia = va0 = None
        prims = []
        while p + 4 <= cc + size:
            w = struct.unpack_from("<I", m, p)[0]
            p += 4
            cmd = w >> 24
            if cmd == 0x0B:
                break
            if cmd == 0x12:
                vt = w & 0xFFFFFF
            elif cmd == 0x01:
                va = w & 0xFFFFFF
            elif cmd == 0x02:
                ia = w & 0xFFFFFF
            elif cmd == 0x04:
                if va0 is None:
                    va0 = va
                prims.append(((w >> 16) & 7, w & 0xFFFF, va, ia))
                if vt is not None and (vt >> 11) & 3 == 2 and ia is not None:
                    ia += 2 * (w & 0xFFFF)
        datos = p
        lo = layout(vt)
        idxfmt = (vt >> 11) & 3
        if lo["pos_t"] != 3 or idxfmt not in (0, 2):
            metas.append(("omitido", "slot%d trozo%d vt=%#x" % (slot_idx, ci, vt)))
            cc += size
            continue
        tam = lo["tam"]
        # Como psp_a_obj.py: los vertices ocupan desde el final de la lista hasta el
        # inicio de los indices (si los hay) o hasta el final del trozo.
        fin = cc + size
        if idxfmt == 2 and ia is not None and va0 is not None and prims:
            fin = min(fin, datos + (min(q[3] for q in prims) - va0))
        nvcab = max(0, (fin - datos) // tam)
        if nvcab == 0:
            metas.append(("omitido", "slot%d trozo%d sin vertices" % (slot_idx, ci)))
            cc += size
            continue
        base = len(verts)
        for k in range(nvcab):
            q = datos + tam * k
            x, y, z = struct.unpack_from("<3f", m, q + tam - 12)
            if lo["tex"] == 2:
                u, v = struct.unpack_from("<2H", m, q + lo["uv"])
                u = ((u - 0x8000) & 0xFFFF) / 4096.0
                v = ((v - 0x8000) & 0xFFFF) / 4096.0
            else:
                u = v = 0.0
            if lo["colv"] == 7:
                r, g, b, a = m[q + lo["col"]:q + lo["col"] + 4]
            else:
                r = g = b = a = 255
            verts.append((x / 256.0, -y / 256.0, z / 256.0, u, v, r, g, b, a))
        # triangulos del trozo
        tris = []
        kseq = 0
        for tipo, n, _pva, pia in prims:
            if idxfmt == 2:
                o = datos + (pia - va0)
                if o < datos or o + 2 * n > len(m):
                    metas.append(("omitido", "slot%d trozo%d indices fuera" % (slot_idx, ci)))
                    continue
                ids = list(struct.unpack_from("<%dH" % n, m, o))
            else:
                ids = list(range(kseq, kseq + n))
                kseq += n
            if len(ids) < 3:
                continue
            if any(i >= nvcab for i in ids):
                metas.append(("omitido", "slot%d trozo%d indice>=nv" % (slot_idx, ci)))
                continue
            g = [base + i for i in ids]
            if tipo == 3:
                for j in range(2, len(g), 3):
                    tris.append((g[j - 2], g[j - 1], g[j]))
            elif tipo == 4:
                for j in range(2, len(g)):
                    t = (g[j - 2], g[j - 1], g[j]) if j % 2 == 0 else (g[j - 1], g[j - 2], g[j])
                    if len(set(t)) == 3:
                        tris.append(t)
            elif tipo == 5:
                for j in range(2, len(g)):
                    tris.append((g[0], g[j - 1], g[j]))
        first_i = len(indices)
        for t in tris:
            indices.extend(t)
        if not tris:
            # sin triangulos: no se crea seccion pero se conservan los vertices solo si otra los usa
            # (no ocurre en los estadios medidos; se anota)
            metas.append(("omitido", "slot%d trozo%d sin triangulos" % (slot_idx, ci)))
            del verts[base:]
            cc += size
            continue
        if tex_i >= len(tex_ids):
            raise ValueError("ranura %d trozo %d: tex_i %d >= %d" % (
                slot_idx, ci, tex_i, len(tex_ids)))
        sections.append({"mat_key": (tex_ids[tex_i], flags), "first_i": first_i,
                         "count_i": len(indices) - first_i, "first_v": base,
                         "count_v": nvcab, "slot": slot_idx, "chunk": ci,
                         "tex_id": tex_ids[tex_i], "flags": flags, "vt": vt})
        cc += size
    return verts, indices, sections, metas


# ------------------------------------------------------------------ conversion

class Fuente:
    def __init__(self, cpk_path=None, bin_path=None, aux_ids=None):
        self.d = None
        self.rows = None
        if cpk_path:
            self.d, _h, self.rows, _add = cpk.read_cpk(cpk_path)
        self.bin_path = bin_path
        self.aux_ids = aux_ids or []
        self.aux_tex = None

    def entry(self, rid):
        if self.d is not None:
            return entry_from_cpk(self.d, self.rows, rid)
        raise ValueError("sin CPK para leer la entrada %d" % rid)

    def bin_entry(self):
        return open(self.bin_path, "rb").read()

    def cargar_aux(self):
        """Carga texturas de las entradas auxiliares (por defecto 8837/8838/9038/9039)."""
        if self.aux_tex is not None:
            return self.aux_tex
        self.aux_tex = {}
        for rid in self.aux_ids:
            try:
                ent = self.entry(rid)
                for sl in entry_slots(ent):
                    h = tex_slot_header(sl)
                    if h:
                        self.aux_tex.setdefault(h[0], []).append((rid, decode_psp_texture(sl)))
            except Exception as e:
                print("aviso: entrada auxiliar %d: %s" % (rid, e), file=sys.stderr)
        return self.aux_tex


def convertir(fuente, rid, strict=False):
    ent = fuente.entry(rid) if rid is not None and fuente.d is not None else fuente.bin_entry()
    if fuente.bin_path and fuente.d is not None:
        ent = fuente.bin_entry()
    slots = entry_slots(ent)
    if len(slots) < 7:
        raise ValueError("se esperaban 7 bloques en la entrada %s y hay %d" % (rid, len(slots)))
    bloques = [block_data(sl) if sl[:2] == b"\x00\x06" else sl for sl in slots]
    # bloque de geometria = el que contiene modelos 03 00 FF FF
    gidx = next((i for i, b in enumerate(bloques) if SIG in b), None)
    if gidx is None:
        raise ValueError("sin bloque de geometria")
    geom_block = bloques[gidx]

    # texturas del modelo (bloques 0 y 4..6; cada uno puede ser tabla de slots)
    tex_por_id = {}   # id -> [(origen, w,h,mips, fmt)]
    for bi, u in enumerate(bloques):
        if bi == gidx:
            continue
        if len(u) < 8:
            continue
        cnt = struct.unpack_from("<I", u, 0)[0]
        if cnt == 0 or cnt > 256 or 8 + 4 * cnt > len(u):
            continue
        try:
            so = struct.unpack_from("<%dI" % cnt, u, 8)
        except Exception:
            continue
        for o in so:
            if not o or o + 0x18 > len(u) or u[o:o + 4] != TEX_MAGIC:
                continue
            sid = struct.unpack_from("<I", u, o + 0xC)[0]
            try:
                w, h, rgba, fmts = decode_psp_texture(u[o:])
            except Exception as e:
                raise ValueError("bloque %d textura %#x: %s" % (bi, sid, e))
            tex_por_id.setdefault(sid, []).append(("blk%d" % bi, w, h, make_mips(w, h, rgba), fmts))

    # geometria: ranuras 03 00 FF FF del bloque de geometria
    gcnt = struct.unpack_from("<I", geom_block, 0)[0]
    if gcnt > 128 or 8 + 4 * gcnt > len(geom_block):
        raise ValueError("tabla de ranuras de geometria invalida")
    goffs = struct.unpack_from("<%dI" % gcnt, geom_block, 8)
    sig_pos = sorted(o for o in goffs if o and geom_block[o:o + 12] == SIG)
    all_verts, all_indices, sections, metas = [], [], [], []
    for k, o in enumerate(goffs):
        if not o or geom_block[o:o + 12] != SIG:
            continue
        nxt = [p for p in sig_pos if p > o]
        m = geom_block[o:(nxt[0] if nxt else len(geom_block))]
        ntex = struct.unpack_from("<I", m, 0x38)[0]
        toff = struct.unpack_from("<I", m, 0x18)[0]
        if ntex > 64 or toff + 4 * ntex > len(m):
            raise ValueError("ranura %d: lista de texturas invalida" % k)
        tids = list(struct.unpack_from("<%dI" % ntex, m, toff))
        res = parse_slot_chunks(m, k, tids)
        if res is None:
            continue
        v, idx, secs, met = res
        metas += met
        base_v, base_i = len(all_verts), len(all_indices)
        all_verts += v
        all_indices += [x + base_v for x in idx]
        for s in secs:
            s = dict(s)
            s["first_i"] += base_i
            s["first_v"] += base_v
            sections.append(s)

    if not all_indices:
        raise ValueError("sin geometria dibujable")

    # texturas referenciadas y auxiliares
    ref_ids = sorted({s["tex_id"] for s in sections})
    aux = fuente.cargar_aux()
    texs = []          # [(id, w,h, fmt, variant, mips)]
    tex_index_id = {}  # id -> primer indice en TEX
    variantes = {}
    for tid in ref_ids:
        lst = tex_por_id.get(tid, [])
        if not lst and tid in aux:
            lst = []
            for arid, dec in aux[tid]:
                w, h, rgba, fmts = dec
                lst.append(("aux%d" % arid, w, h, make_mips(w, h, rgba), fmts))
        if not lst:
            continue
        variantes[tid] = len(lst)
        for vi, (org, w, h, mips, fmts) in enumerate(lst):
            if tid not in tex_index_id:
                tex_index_id[tid] = len(texs)
            texs.append((tid, w, h, 0, vi, mips))

    # materiales (dedup por tex_id+flags) y secciones
    mat_idx = {}
    mats = []
    p11m_secs = []
    for s in sections:
        key = (s["tex_id"], s["flags"])
        mi = mat_idx.get(key)
        if mi is None:
            mi = len(mats)
            mat_idx[key] = mi
            ti = tex_index_id.get(s["tex_id"], 0xFFFFFFFF)
            mats.append(("s%d_c%d_tex%04x" % (s["slot"], s["chunk"], s["tex_id"]),
                         0, 0, 0, 1, ti, s["flags"], s["tex_id"], s["slot"], s["chunk"],
                         (1.0, 1.0, 1.0, 1.0)))
        p11m_secs.append((mi, s["first_i"], s["count_i"], s["first_v"], s["count_v"],
                          3, s["slot"], s["chunk"]))

    # bounds
    xs = [v[0] for v in all_verts]
    ys = [v[1] for v in all_verts]
    zs = [v[2] for v in all_verts]
    mn = (min(xs), min(ys), min(zs))
    mx = (max(xs), max(ys), max(zs))
    unresolved = [tid for tid in ref_ids if tid not in tex_index_id]
    if strict and unresolved:
        raise ValueError("texturas sin resolver: %s" % ", ".join("%#x" % x for x in unresolved))

    kv = [
        ("formato", "P11M 1"),
        ("tipo", "estadio"),
        ("origen", "PES2011 PSP 0TEXT.cpk"),
        ("entrada", rid if rid is not None else fuente.bin_path),
        ("bloque_geometria", gidx),
        ("bloques", len(bloques)),
        ("vertices", len(all_verts)),
        ("indices", len(all_indices)),
        ("triangulos", len(all_indices) // 3),
        ("secciones", len(p11m_secs)),
        ("materiales", len(mats)),
        ("texturas", len(texs)),
        ("variantes_textura", ",".join("%#x:%d" % (k, variantes[k]) for k in sorted(variantes))),
        ("texturas_sin_resolver", ",".join("%#x" % x for x in unresolved) or "ninguna"),
        ("flags_crudos_trozo", "pendiente de descifrar (+0x40; se conserva en MATL.flags)"),
        ("variante_usada", "primera aparicion del ID (bloque 0/4/5/6, luego auxiliar)"),
        ("nota_opt", "texturas duplicadas por ID se guardan como variantes; MATL usa la primera"),
    ]
    for m in metas[:32]:
        kv.append(("omision_" + m[0], m[1]))
    if len(metas) > 32:
        kv.append(("omisiones_resto", len(metas) - 32))

    blocks = [
        (P.T_GEOM, 1, P.build_geom(all_verts, all_indices, p11m_secs)),
        (P.T_MATL, 1, P.build_matl(mats)),
        (P.T_TEX, 1, P.build_tex(texs)),
        (P.T_BOUNDS, 1, P.build_bounds(mn, mx)),
        (P.T_META, 1, P.build_meta(kv)),
    ]
    raw = P.pack_p11m(blocks, flags=0)
    return raw, {
        "id": rid, "verts": len(all_verts), "indices": len(all_indices),
        "tris": len(all_indices) // 3, "sections": len(p11m_secs),
        "materials": len(mats), "textures": len(texs),
        "variants": variantes, "unresolved": unresolved,
        "bounds": (mn, mx), "tam": len(raw),
    }


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cpk", nargs="?", help="0TEXT.cpk")
    ap.add_argument("id", nargs="?", help="ID de entrada del estadio (8879, 8885, ...)")
    ap.add_argument("salida", nargs="?", help="salida .p11m")
    ap.add_argument("--bin", help="entrada ya extraida (en vez de CPK)")
    ap.add_argument("--aux-entries", default=AUX_DEFAULT,
                    help="entradas auxiliares de texturas (por defecto %s)" % AUX_DEFAULT)
    ap.add_argument("--todos", metavar="DIR", help="convierte los 52 estadios a DIR/<ID>.p11m")
    ap.add_argument("--strict", action="store_true", help="falla si hay texturas sin resolver")
    ap.add_argument("--resumen", action="store_true", help="imprime una linea por estadio")
    a = ap.parse_args()
    aux = [int(x, 0) for x in a.aux_entries.split(",") if x.strip()]

    if a.bin:
        if not a.id or not a.salida:
            ap.error("con --bin hacen falta ID y SALIDA")
        f = Fuente(cpk_path=a.cpk, bin_path=a.bin, aux_ids=aux)
        raw, info = convertir(f, int(a.id), a.strict)
        open(a.salida, "wb").write(raw)
        print("ID %d -> %s: %d verts, %d tris, %d secs, %d mats, %d texs, %d B, sin resolver=%s" % (
            info["id"], a.salida, info["verts"], info["tris"], info["sections"],
            info["materials"], info["textures"], info["tam"],
            ",".join("%#x" % x for x in info["unresolved"]) or "ninguna"))
        return 0
    if not a.cpk:
        ap.error("falta 0TEXT.cpk (o --bin)")
    f = Fuente(cpk_path=a.cpk, aux_ids=aux)
    if a.todos:
        os.makedirs(a.todos, exist_ok=True)
        errores = 0
        tot = 0
        for rid in PSP_MODEL_IDS:
            try:
                raw, info = convertir(f, rid, a.strict)
                open(os.path.join(a.todos, "%d.p11m" % rid), "wb").write(raw)
                m = P.read_p11m(os.path.join(a.todos, "%d.p11m" % rid))
                errs, _r = P.validate(m)
                if errs:
                    raise ValueError("validacion: " + "; ".join(errs))
                tot += info["tam"]
                if a.resumen:
                    print("%d: %d v %d t %d sec %d mat %d tex %d B sinresolver=%s" % (
                        rid, info["verts"], info["tris"], info["sections"], info["materials"],
                        info["textures"], info["tam"],
                        ",".join("%#x" % x for x in info["unresolved"]) or "-"))
            except Exception as e:
                errores += 1
                print("ERROR %d: %s" % (rid, e), file=sys.stderr)
        print("%d estadios, %d errores, %.1f MB" % (len(PSP_MODEL_IDS) - errores, errores, tot / 1048576.0))
        return 1 if errores else 0
    if not a.id or not a.salida:
        ap.error("hacen falta ID y SALIDA (o --todos DIR)")
    raw, info = convertir(f, int(a.id), a.strict)
    open(a.salida, "wb").write(raw)
    print("ID %d -> %s: %d verts, %d tris, %d secs, %d mats, %d texs, %d B, sin resolver=%s" % (
        info["id"], a.salida, info["verts"], info["tris"], info["sections"],
        info["materials"], info["textures"], info["tam"],
        ",".join("%#x" % x for x in info["unresolved"]) or "ninguna"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
