#!/usr/bin/env python3
"""Lector, escritor y validador del formato de modelos propio `.p11m` (motor PES 2011).

Formato (ver docs/p11m-formato.md), little-endian:
  cabecera 16 B: "P11M", u32 version=1, u32 flags, u32 nblocks
  bloque:        u32 tipo, u32 tamaño, u32 versión, datos, relleno a 4 B

Bloques implementados:
  1 GEOM   vértices (vfmt 0, 24 B: pos f32x3, uv f32x2, color RGBA8; vfmt 1, 44 B:
           pos f32x3, normal i16x4, uv f32x2, color RGBA8, joints u8x4, weights u16x4;
           vfmt 2, 32 B: estático con normal i16x4, pos f32x3, uv f32x2, color RGBA8),
           índices u16/u32, secciones (material, rango de índices, rango de vértices,
           topología, origen)
  2 MATL   materiales (shader, mezcla, alpha test, cull, textura, flags crudos, origen)
  3 TEX    texturas RGBA8 con cadena completa de mips
  8 BOUNDS caja envolvente global
  4 SKEL   huesos (TRS local + inv_bind)
  6 ANIM   v1: clips genericos por canales; v2: pistas originales PS2 tal cual
  7 LOD, 8 BOUNDS, 9 META

Uso como biblioteca (lo usa tools/estadio_a_p11m.py) o como CLI:
  p11m.py validate ARCHIVO.p11m
  p11m.py info ARCHIVO.p11m
  p11m.py --help
"""
import argparse
import math
import os
import struct
import sys

MAGIC = b"P11M"
VERSION = 1
FLAG_LOD = 1
FLAG_SKIN = 2
FLAG_MORPH = 4
FLAG_ANIM = 8
FLAG_TEX_GPU = 16
FLAG_GE_TEX = 32   # MATL.flags = estado de muestreo GE (clamp/linear/mip)

T_GEOM = 1
T_MATL = 2
T_TEX = 3
T_SKEL = 4
T_MORPH = 5
T_ANIM = 6
T_LOD = 7
T_BOUNDS = 8
T_META = 9
T_SHADER = 10
T_PSPM = 11      # trozos PSP que sustituye el cuerpo (cuerpo_ps2_pack.py)

# Vértice GEOM vfmt 0 (estático): (x, y, z, u, v, r, g, b, a)
VERTEX_FMT = "<3f2f4B"
VERTEX_SIZE = struct.calcsize(VERTEX_FMT)
# Vértice GEOM vfmt 1 (con skin): pos f32x3, normal i16x4, uv f32x2, rgba4,
# joints u8x4 (índices a SKEL), weights u16x4 (relativos; se normalizan al usar).
VERTEX_FMT1 = "<3f4h2f4B4B4H"
VERTEX_SIZE1 = struct.calcsize(VERTEX_FMT1)
# Vértice GEOM vfmt 2 (estático con normales): mismo prefijo que vfmt 1 sin skin.
VERTEX_FMT2 = "<3f4h2f4B"
VERTEX_SIZE2 = struct.calcsize(VERTEX_FMT2)
SEC_FMT = "<8I"
SEC_SIZE = struct.calcsize(SEC_FMT)
MAT_FMT = "<32s9I4f"
MAT_SIZE = struct.calcsize(MAT_FMT)
TEXH_FMT = "<6I"
TEXH_SIZE = struct.calcsize(TEXH_FMT)


# ------------------------------------------------------------------ bloques

def _pad4(b):
    return b + b"\0" * ((-len(b)) & 3)


def pack_p11m(blocks, flags=0):
    """blocks: [(tipo, version, bytes)] -> bytes de un .p11m completo."""
    out = bytearray(struct.pack("<4s3I", MAGIC, VERSION, flags, len(blocks)))
    for typ, ver, data in blocks:
        out += struct.pack("<3I", typ, len(data), ver)
        out += _pad4(data)
    return bytes(out)


def unpack_p11m(raw):
    """bytes -> (version, flags, [(tipo, version, data, offset, size)])."""
    if len(raw) < 16:
        raise ValueError("archivo demasiado corto")
    magic, ver, flags, nb = struct.unpack_from("<4s3I", raw, 0)
    if magic != MAGIC:
        raise ValueError("magic %r != %r" % (magic, MAGIC))
    if ver != VERSION:
        raise ValueError("version %d no soportada" % ver)
    pos = 16
    blocks = []
    for i in range(nb):
        if pos + 12 > len(raw):
            raise ValueError("bloque %d truncado" % i)
        typ, size, bver = struct.unpack_from("<3I", raw, pos)
        pos += 12
        if pos + size > len(raw):
            raise ValueError("bloque %d: datos fuera del archivo" % i)
        blocks.append((typ, bver, raw[pos:pos + size], pos, size))
        pos += (size + 3) & ~3
    if pos != len(raw):
        raise ValueError("bytes extra al final (%d != %d)" % (pos, len(raw)))
    return ver, flags, blocks


def read_p11m(path):
    with open(path, "rb") as f:
        raw = f.read()
    ver, flags, blocks = unpack_p11m(raw)
    out = {"version": ver, "flags": flags, "size": len(raw), "blocks": {}}
    for typ, bver, data, off, size in blocks:
        out["blocks"].setdefault(typ, []).append(
            {"version": bver, "data": data, "offset": off, "size": size})
    return out


def block_of(model, typ, version=1):
    for b in model["blocks"].get(typ, []):
        if b["version"] == version:
            return b["data"]
    raise KeyError("falta bloque %d v%d" % (typ, version))


# ------------------------------------------------------------------ GEOM

def build_geom(verts, indices, sections, vertex_format=0, index_type=None):
    """verts vfmt 0: [(x,y,z,u,v,r,g,b,a)] (9);
    verts vfmt 1: [(x,y,z,nx,ny,nz,nw,u,v,r,g,b,a,j0,j1,j2,j3,w0,w1,w2,w3)] (21);
    verts vfmt 2: [(x,y,z,nx,ny,nz,nw,u,v,r,g,b,a)] (13);
    indices: [int]; sections: [(mat, first_index, index_count, first_vertex,
    vertex_count, topo, slot, chunk)]."""
    if vertex_format == 0:
        vfmt, vsize = VERTEX_FMT, VERTEX_SIZE
    elif vertex_format == 1:
        vfmt, vsize = VERTEX_FMT1, VERTEX_SIZE1
    elif vertex_format == 2:
        vfmt, vsize = VERTEX_FMT2, VERTEX_SIZE2
    else:
        raise ValueError("vertex_format no soportado")
    if index_type is None:
        index_type = 1 if (max(indices) if indices else 0) > 65535 else 0
    if index_type not in (0, 1):
        raise ValueError("index_type inválido")
    nfields = 9 if vertex_format == 0 else (21 if vertex_format == 1 else 13)
    vbuf = bytearray()
    for v in verts:
        if len(v) != nfields:
            raise ValueError("vertice vfmt %d con %d campos" % (vertex_format, len(v)))
        vbuf += struct.pack(vfmt, *v)
    ifmt = "<H" if index_type == 0 else "<I"
    ibuf = b"".join(struct.pack(ifmt, i) for i in indices)
    sbuf = b"".join(struct.pack(SEC_FMT, *s) for s in sections)
    head = struct.pack("<6I", vertex_format, vsize, len(verts), len(indices),
                       index_type, len(sections))
    return head + vbuf + _pad4(ibuf) + sbuf


def parse_geom(data):
    if len(data) < 24:
        raise ValueError("GEOM demasiado corto")
    vfmt, stride, nv, ni, itype, nsec = struct.unpack_from("<6I", data, 0)
    if vfmt == 0:
        fmt, vsize = VERTEX_FMT, VERTEX_SIZE
    elif vfmt == 1:
        fmt, vsize = VERTEX_FMT1, VERTEX_SIZE1
    elif vfmt == 2:
        fmt, vsize = VERTEX_FMT2, VERTEX_SIZE2
    else:
        raise ValueError("GEOM: vertex_format %d no soportado" % vfmt)
    if stride != vsize:
        raise ValueError("GEOM: stride %d != %d para vfmt %d" % (stride, vsize, vfmt))
    if itype not in (0, 1):
        raise ValueError("GEOM: index_type inválido %d" % itype)
    p = 24
    vbytes = nv * vsize
    if p + vbytes > len(data):
        raise ValueError("GEOM: vértices fuera del bloque")
    verts = [struct.unpack_from(fmt, data, p + i * vsize) for i in range(nv)]
    p += vbytes
    isz = 2 if itype == 0 else 4
    ibytes = ni * isz
    if p + ibytes > len(data):
        raise ValueError("GEOM: índices fuera del bloque")
    ifmt = "<%d%s" % (ni, "H" if itype == 0 else "I")
    indices = list(struct.unpack_from(ifmt, data, p)) if ni else []
    p += (ibytes + 3) & ~3
    if p + nsec * SEC_SIZE > len(data):
        raise ValueError("GEOM: secciones fuera del bloque")
    sections = [struct.unpack_from(SEC_FMT, data, p + i * SEC_SIZE) for i in range(nsec)]
    return {"vertex_format": vfmt, "stride": stride, "nverts": nv, "nindices": ni,
            "index_type": itype, "verts": verts, "indices": indices, "sections": sections}


# ------------------------------------------------------------------ MATL

def build_matl(mats):
    """mats: [(name, shader, blend, atest_ref, cull, tex_index, flags, src_tex_id,
               src_slot, src_chunk, rgba4)]."""
    out = bytearray(struct.pack("<I", len(mats)))
    for m in mats:
        name, shader, blend, atest, cull, texi, flags, src_tex, slot, chunk, col = m
        nb = name.encode("utf-8")[:31]
        out += struct.pack(MAT_FMT, nb, shader, blend, atest, cull, texi, flags,
                           src_tex, slot, chunk, *col)
    return bytes(out)


def parse_matl(data):
    if len(data) < 4:
        raise ValueError("MATL demasiado corto")
    n = struct.unpack_from("<I", data, 0)[0]
    if len(data) != 4 + n * MAT_SIZE:
        raise ValueError("MATL: tamaño incoherente")
    out = []
    for i in range(n):
        w = struct.unpack_from(MAT_FMT, data, 4 + i * MAT_SIZE)
        out.append({
            "name": w[0].split(b"\0", 1)[0].decode("utf-8", "replace"),
            "shader": w[1], "blend": w[2], "atest_ref": w[3], "cull": w[4],
            "tex_index": w[5], "flags": w[6], "src_tex_id": w[7],
            "src_slot": w[8], "src_chunk": w[9], "base_color": w[10:14],
        })
    return out


# ------------------------------------------------------------------ TEX

def build_tex(texs):
    """texs: [(tex_id, w, h, format, variant, mips)] con mips = [bytes RGBA8 por nivel]."""
    out = bytearray(struct.pack("<I", len(texs)))
    for tid, w, h, fmt, var, mips in texs:
        out += struct.pack(TEXH_FMT, tid, w, h, fmt, len(mips), var)
        for m in mips:
            out += m
    return bytes(out)


def parse_tex(data):
    if len(data) < 4:
        raise ValueError("TEX demasiado corto")
    n = struct.unpack_from("<I", data, 0)[0]
    p = 4
    out = []
    for i in range(n):
        if p + TEXH_SIZE > len(data):
            raise ValueError("TEX: cabecera %d truncada" % i)
        tid, w, h, fmt, nm, var = struct.unpack_from(TEXH_FMT, data, p)
        p += TEXH_SIZE
        if fmt != 0:
            raise ValueError("TEX %d: formato %d no soportado" % (i, fmt))
        if w == 0 or h == 0 or (w & (w - 1)) or (h & (h - 1)):
            raise ValueError("TEX %d (%#x): tamaño no potencia de dos %dx%d" % (i, tid, w, h))
        mips = []
        mw, mh = w, h
        for _ in range(nm):
            sz = mw * mh * 4
            if p + sz > len(data):
                raise ValueError("TEX %d (%#x): mip fuera del bloque" % (i, tid))
            mips.append(data[p:p + sz])
            p += sz
            mw = max(1, mw // 2)
            mh = max(1, mh // 2)
        out.append({"tex_id": tid, "w": w, "h": h, "format": fmt,
                    "variant": var, "mips": mips})
    if p != len(data):
        raise ValueError("TEX: bytes extra (%d != %d)" % (p, len(data)))
    return out


# ------------------------------------------------------------------ BOUNDS / META

def build_bounds(mn, mx):
    return struct.pack("<6f", *mn, *mx)


def parse_bounds(data):
    if len(data) != 24:
        raise ValueError("BOUNDS debe medir 24 B")
    v = struct.unpack("<6f", data)
    return {"min": v[:3], "max": v[3:]}


def build_meta(kv):
    return "".join("%s=%s\n" % (k, v) for k, v in kv).encode("utf-8")


# ------------------------------------------------------------------ SKEL (4)

SKEL_BONE_FMT = "<32sI3f4f3f16f"
SKEL_BONE_SIZE = struct.calcsize(SKEL_BONE_FMT)


def build_skel(bones):
    """bones: [(name, parent(0xFFFFFFFF raiz), t3, r4 quat xyzw, s3, inv_bind16)]."""
    out = bytearray(struct.pack("<II", len(bones), 0))
    for name, parent, t, r, s, inv in bones:
        out += struct.pack(SKEL_BONE_FMT, name.encode("utf-8")[:31], parent,
                           *t, *r, *s, *inv)
    return bytes(out)


def parse_skel(data):
    if len(data) < 8:
        raise ValueError("SKEL demasiado corto")
    n, res = struct.unpack_from("<II", data, 0)
    if res != 0 or len(data) != 8 + n * SKEL_BONE_SIZE:
        raise ValueError("SKEL: tamano incoherente")
    out = []
    for i in range(n):
        w = struct.unpack_from(SKEL_BONE_FMT, data, 8 + i * SKEL_BONE_SIZE)
        out.append({"name": w[0].split(b"\0", 1)[0].decode("utf-8", "replace"),
                    "parent": w[1], "t": w[2:5], "r": w[5:9], "s": w[9:12],
                    "inv_bind": w[12:28]})
    return out


# ------------------------------------------------------------------ MORPH (5)

def build_morph(morphs):
    """morphs: [(name, flags, weight, vidx[], dpos[], dnorm|None, duv|None)]."""
    out = bytearray(struct.pack("<I", len(morphs)))
    for name, flags, weight, vidx, dpos, dnorm, duv in morphs:
        n = len(vidx)
        out += struct.pack("<32sIIf", name.encode("utf-8")[:31], flags, n, weight)
        out += struct.pack("<%dI" % n, *vidx)
        out += struct.pack("<%df" % (n * 3), *dpos)
        if flags & 2:
            out += struct.pack("<%df" % (n * 3), *dnorm)
        if flags & 4:
            out += struct.pack("<%df" % (n * 2), *duv)
    return bytes(out)


def parse_morph(data):
    if len(data) < 4:
        raise ValueError("MORPH demasiado corto")
    n = struct.unpack_from("<I", data, 0)[0]
    p = 4
    out = []
    for i in range(n):
        if p + 44 > len(data):
            raise ValueError("MORPH: cabecera %d truncada" % i)
        name, flags, cnt, w = struct.unpack_from("<32sIIf", data, p)
        p += 44
        if cnt > 1 << 24:
            raise ValueError("MORPH %d: count enorme" % i)
        if p + cnt * (4 + 12 + (12 if flags & 2 else 0) + (8 if flags & 4 else 0)) > len(data):
            raise ValueError("MORPH %d: datos fuera" % i)
        vidx = list(struct.unpack_from("<%dI" % cnt, data, p)) if cnt else []
        p += 4 * cnt
        dpos = list(struct.unpack_from("<%df" % (cnt * 3), data, p)) if cnt else []
        p += 12 * cnt
        dnorm = None
        if flags & 2:
            dnorm = list(struct.unpack_from("<%df" % (cnt * 3), data, p)) if cnt else []
            p += 12 * cnt
        duv = None
        if flags & 4:
            duv = list(struct.unpack_from("<%df" % (cnt * 2), data, p)) if cnt else []
            p += 8 * cnt
        out.append({"name": name.split(b"\0", 1)[0].decode("utf-8", "replace"),
                    "flags": flags, "weight": w, "vidx": vidx, "dpos": dpos,
                    "dnorm": dnorm, "duv": duv})
    if p != len(data):
        raise ValueError("MORPH: bytes extra")
    return out


# ------------------------------------------------------------------ ANIM (6)

def build_anim(clips):
    """clips: [(name, duration, fps, [(bone, path, interp, times[], vals4[])])]."""
    out = bytearray(struct.pack("<I", len(clips)))
    for name, dur, fps, chans in clips:
        out += struct.pack("<32sffI", name.encode("utf-8")[:31], dur, fps, len(chans))
        for bone, path, interp, times, vals in chans:
            nk = len(times)
            out += struct.pack("<IIIII", bone, path, nk, interp, 0)
            out += struct.pack("<%df" % nk, *times)
            out += struct.pack("<%df" % (nk * 4), *vals)
    return bytes(out)


def parse_anim(data):
    if len(data) < 4:
        raise ValueError("ANIM demasiado corto")
    n = struct.unpack_from("<I", data, 0)[0]
    p = 4
    out = []
    for i in range(n):
        if p + 44 > len(data):
            raise ValueError("ANIM: clip %d truncado" % i)
        name, dur, fps, nch = struct.unpack_from("<32sffI", data, p)
        p += 44
        chans = []
        for c in range(nch):
            if p + 20 > len(data):
                raise ValueError("ANIM: canal truncado")
            bone, path, nk, interp, res = struct.unpack_from("<IIIII", data, p)
            p += 20
            if path > 2 or nk > 1 << 20 or p + nk * 20 > len(data):
                raise ValueError("ANIM: canal invalido")
            times = list(struct.unpack_from("<%df" % nk, data, p)) if nk else []
            p += 4 * nk
            vals = list(struct.unpack_from("<%df" % (nk * 4), data, p)) if nk else []
            p += 16 * nk
            chans.append((bone, path, interp, times, vals))
        out.append({"name": name.split(b"\0", 1)[0].decode("utf-8", "replace"),
                    "duration": dur, "fps": fps, "chans": chans})
    if p != len(data):
        raise ValueError("ANIM: bytes extra")
    return out


# ------------------------------------------------------------------ ANIM v2 (PS2 nativo)

ANIM2_CLIP_FMT = "<32s4I"
ANIM2_CLIP_SIZE = struct.calcsize(ANIM2_CLIP_FMT)
ANIM2_FLAG_VALID = 1     # pista con cola estandar (nframes/prefix_len validos)
ANIM2_FLAG_EMPTY = 2     # pista vacia (offset 0 en la tabla PS2)
ANIM2_FLAG_RAW = 4       # bytes originales sin cola estandar; se conservan tal cual


def build_anim_native(clips):
    """ANIM v2: pistas originales de PES 2011 PS2 tal cual, sin transformar.

    clips: [(name, flags, nframes, prefix_len, raw_bytes)] donde raw_bytes es la
    pista PS2 completa (prefijo + fotogramas de 164 B + cola + relleno).
    """
    out = bytearray(struct.pack("<I", len(clips)))
    for name, flags, nframes, prefix_len, raw in clips:
        nb = name.encode("utf-8")[:31]
        out += struct.pack(ANIM2_CLIP_FMT, nb, flags, nframes, prefix_len, len(raw))
        out += raw
        out += b"\0" * ((-len(raw)) & 3)
    return bytes(out)


def parse_anim_native(data):
    if len(data) < 4:
        raise ValueError("ANIM v2 demasiado corto")
    n = struct.unpack_from("<I", data, 0)[0]
    p = 4
    out = []
    for i in range(n):
        if p + ANIM2_CLIP_SIZE > len(data):
            raise ValueError("ANIM v2: clip %d truncado" % i)
        name, flags, nframes, prefix_len, dlen = struct.unpack_from(ANIM2_CLIP_FMT, data, p)
        p += ANIM2_CLIP_SIZE
        if p + dlen > len(data):
            raise ValueError("ANIM v2: datos del clip %d fuera" % i)
        raw = data[p:p + dlen]
        p += dlen + ((-dlen) & 3)
        out.append({"name": name.split(b"\0", 1)[0].decode("utf-8", "replace"),
                    "flags": flags, "nframes": nframes, "prefix_len": prefix_len,
                    "data": raw})
    if p != len(data):
        raise ValueError("ANIM v2: bytes extra")
    return out


# ------------------------------------------------------------------ LOD (7)

def build_lod(lods):
    """lods: [(max_dist, first_section, section_count, first_index, index_count, vertex_count)]."""
    out = bytearray(struct.pack("<I", len(lods)))
    for maxd, fs, ns, fi, ic, vc in lods:
        out += struct.pack("<f6I", maxd, fs, ns, fi, ic, vc, 0)
    return bytes(out)


def parse_lod(data):
    if len(data) < 4:
        raise ValueError("LOD demasiado corto")
    n = struct.unpack_from("<I", data, 0)[0]
    if len(data) != 4 + n * 28:
        raise ValueError("LOD: tamano incoherente")
    out = []
    for i in range(n):
        w = struct.unpack_from("<f6I", data, 4 + i * 28)
        out.append({"max_distance": w[0], "first_section": w[1], "section_count": w[2],
                    "first_index": w[3], "index_count": w[4], "vertex_count": w[5]})
    return out


# ------------------------------------------------------------------ validación

def validate(model):
    """Devuelve (lista_errores, resumen dict).

    Acepta modelos completos (GEOM/MATL/TEX) y, para bancos de animación, modelos
    `tipo=animacion` con SKEL+ANIM y sin GEOM/MATL/TEX.
    """
    errs = []
    res = {}
    blocks = model["blocks"]
    has_geom = T_GEOM in blocks
    has_skel = T_SKEL in blocks
    has_anim = T_ANIM in blocks
    anim_only = (not has_geom) and has_skel and has_anim
    if not anim_only:
        for typ in (T_GEOM, T_MATL, T_TEX):
            if typ not in blocks:
                errs.append("falta bloque obligatorio %d" % typ)
        if errs:
            return errs, res

    # SKEL primero: GEOM vfmt 1 necesita el numero de huesos para validar joints.
    nbones = 0
    if has_skel:
        try:
            bones = parse_skel(block_of(model, T_SKEL))
            nbones = len(bones)
            res["bones"] = nbones
            for i, b in enumerate(bones):
                p = b["parent"]
                if p != 0xFFFFFFFF and p >= nbones:
                    errs.append("SKEL: padre %d del hueso %d fuera" % (p, i))
                elif p == i:
                    errs.append("SKEL: hueso %d es su propio padre" % i)
                if not all(math.isfinite(x) for x in list(b["t"]) + list(b["r"]) +
                           list(b["s"]) + list(b["inv_bind"])):
                    errs.append("SKEL: hueso %d con valores no finitos" % i)
        except Exception as e:
            errs.append("SKEL: %s" % e)

    nv = ni = nsec = ntex = nmat = 0
    triangles = 0
    if not anim_only:
        try:
            geom = parse_geom(block_of(model, T_GEOM))
            mats = parse_matl(block_of(model, T_MATL))
            texs = parse_tex(block_of(model, T_TEX))
        except Exception as e:
            return ["%s" % e], res
        nv, ni, nsec = geom["nverts"], geom["nindices"], len(geom["sections"])
        vfmt = geom["vertex_format"]
        ntex, nmat = len(texs), len(mats)
        res.update(nverts=nv, nindices=ni, nsections=nsec, nmaterials=nmat,
                   ntextures=ntex, index_bits=16 if geom["index_type"] == 0 else 32,
                   vertex_format=vfmt)
        if geom["index_type"] == 0 and nv > 65536:
            errs.append("GEOM: índices u16 con %d vértices" % nv)
        if vfmt == 1 and not has_skel:
            errs.append("GEOM: vfmt 1 (skin) sin bloque SKEL")
        nan = 0
        for i, v in enumerate(geom["verts"]):
            if vfmt == 0:
                floats = v[:5]
                cols = v[5:9]
            elif vfmt == 2:
                floats = (v[0], v[1], v[2], v[7], v[8])
                cols = v[9:13]
                # normal (0,0,0) es valida en vfmt 2: aparece en datos VIF PS2 reales
            else:
                floats = (v[0], v[1], v[2], v[7], v[8])
                cols = v[9:13]
                joints = v[13:17]
                weights = v[17:21]
                if sum(weights) <= 0:
                    errs.append("GEOM: vertice %d con suma de pesos 0" % i)
                    break
                for jx, wx in zip(joints, weights):
                    if wx and jx >= nbones:
                        errs.append("GEOM: vertice %d joint %d >= %d" % (i, jx, nbones))
                        break
                else:
                    pass
                # normal: al menos un componente distinto de cero
                if v[3] == 0 and v[4] == 0 and v[5] == 0:
                    errs.append("GEOM: vertice %d con normal nula" % i)
                    break
            for x in floats:
                if not math.isfinite(x):
                    nan += 1
            if not all(0 <= c <= 255 for c in cols):
                errs.append("GEOM: color fuera de rango en vértice %d" % i)
                break
            if errs and errs[-1].startswith("GEOM: vertice"):
                break
        if nan:
            errs.append("GEOM: %d floats no finitos" % nan)
        bad = [i for i in geom["indices"] if i >= nv]
        if bad:
            errs.append("GEOM: %d índices fuera de rango (p. ej. %d >= %d)" % (len(bad), bad[0], nv))
        covered = bytearray(ni)
        for si, s in enumerate(geom["sections"]):
            mat, fi, ic, fv, vc, topo, slot, chunk = s
            if mat >= nmat:
                errs.append("sección %d: material %d >= %d" % (si, mat, nmat))
            if topo != 3:
                errs.append("sección %d: topología %d no soportada" % (si, topo))
            if ic % 3:
                errs.append("sección %d: índice_count %d no múltiplo de 3" % (si, ic))
            if fi + ic > ni or fv + vc > nv:
                errs.append("sección %d: rango fuera de buffers" % si)
                continue
            for k in range(ic):
                covered[fi + k] = 1
            triangles += ic // 3
        if ni and not all(covered):
            errs.append("GEOM: %d índices sin sección" % covered.count(0))
        refs_tex = 0
        for i, m in enumerate(mats):
            if m["tex_index"] != 0xFFFFFFFF and m["tex_index"] >= ntex:
                errs.append("material %d: tex_index %d >= %d" % (i, m["tex_index"], ntex))
            if m["tex_index"] != 0xFFFFFFFF:
                refs_tex += 1
            if m["shader"] != 0:
                errs.append("material %d: shader %d desconocido" % (i, m["shader"]))
            if m["blend"] not in (0, 1):
                errs.append("material %d: blend %d desconocido" % (i, m["blend"]))
        for i, t in enumerate(texs):
            mw, mh = t["w"], t["h"]
            if len(t["mips"]) < 1:
                errs.append("textura %d: sin mips" % i)
                continue
            for lv, m in enumerate(t["mips"]):
                if len(m) != mw * mh * 4:
                    errs.append("textura %d mip %d: tamaño incorrecto" % (i, lv))
                    break
                mw = max(1, mw // 2)
                mh = max(1, mh // 2)
            if mw != 1 or mh != 1:
                errs.append("textura %d: cadena de mips incompleta" % i)
        if ntex == 0 and refs_tex:
            errs.append("TEX: sin texturas pero %d materiales las referencian" % refs_tex)

    if T_MORPH in blocks:
        try:
            morphs = parse_morph(block_of(model, T_MORPH))
            res["morphs"] = len(morphs)
            for mi, mo in enumerate(morphs):
                if any(vi >= nv for vi in mo["vidx"]):
                    errs.append("MORPH %d: indice de vertice fuera" % mi)
                if not math.isfinite(mo["weight"]):
                    errs.append("MORPH %d: peso no finito" % mi)
        except Exception as e:
            errs.append("MORPH: %s" % e)
    anim_blks = blocks.get(T_ANIM, [])
    if anim_blks:
        try:
            ver = anim_blks[0]["version"]
            if ver == 1:
                anims = parse_anim(block_of(model, T_ANIM, 1))
                res["animations"] = len(anims)
                res["anim_version"] = 1
                for ai, an in enumerate(anims):
                    if not math.isfinite(an["duration"]) or an["duration"] < 0:
                        errs.append("ANIM %d: duracion invalida" % ai)
                    for bone, path, interp, times, vals in an["chans"]:
                        if bone >= max(nbones, 1):
                            errs.append("ANIM %d: hueso %d >= %d" % (ai, bone, nbones))
                        if path > 2 or interp > 1:
                            errs.append("ANIM %d: path/interp invalido" % ai)
                        if len(vals) != 4 * len(times):
                            errs.append("ANIM %d: valores/tiempos incoherentes" % ai)
                        if any(not math.isfinite(t) for t in times) or any(
                                times[k] > times[k + 1] for k in range(len(times) - 1)):
                            errs.append("ANIM %d: tiempos no crecientes" % ai)
                        if any(not math.isfinite(x) for x in vals):
                            errs.append("ANIM %d: valores no finitos" % ai)
            elif ver == 2:
                clips = parse_anim_native(block_of(model, T_ANIM, 2))
                res["animations"] = len(clips)
                res["anim_version"] = 2
                nfr = 0
                for ai, c in enumerate(clips):
                    if c["flags"] & ANIM2_FLAG_VALID:
                        if c["nframes"] <= 0 or c["prefix_len"] + 164 * c["nframes"] > len(c["data"]):
                            errs.append("ANIM v2 %d: nframes/prefix_len fuera de datos" % ai)
                        nfr += c["nframes"]
                    if not (c["flags"] & (ANIM2_FLAG_VALID | ANIM2_FLAG_EMPTY | ANIM2_FLAG_RAW)):
                        errs.append("ANIM v2 %d: flags invalidos" % ai)
                res["anim_frames"] = nfr
            else:
                errs.append("ANIM: version %d no soportada" % ver)
        except Exception as e:
            errs.append("ANIM: %s" % e)
    if T_LOD in blocks:
        try:
            lods = parse_lod(block_of(model, T_LOD))
            res["lods"] = len(lods)
            for li, ld in enumerate(lods):
                if ld["first_section"] + ld["section_count"] > nsec:
                    errs.append("LOD %d: secciones fuera" % li)
                if ld["first_index"] + ld["index_count"] > ni:
                    errs.append("LOD %d: indices fuera" % li)
                if ld["vertex_count"] > nv:
                    errs.append("LOD %d: vertices fuera" % li)
        except Exception as e:
            errs.append("LOD: %s" % e)
    res["triangles"] = triangles
    return errs, res


def cmd_info(path):
    m = read_p11m(path)
    errs, r = validate(m)
    print("archivo=%s bytes=%d version=%d flags=%d bloques=%s" % (
        path, m["size"], m["version"], m["flags"],
        ",".join("%d:%d" % (t, len(v)) for t, v in sorted(m["blocks"].items()))))
    print(" ".join("%s=%s" % kv for kv in sorted(r.items())))
    if T_MATL in m["blocks"]:
        mats = parse_matl(block_of(m, T_MATL))
        refs = {}
        for x in mats:
            k = (x["src_tex_id"], x["flags"])
            refs[k] = refs.get(k, 0) + 1
        print("materiales (tex_id, flags): " + ", ".join(
            "%#x/%#x x%d" % (k[0], k[1], v) for k, v in sorted(refs.items())))
    if T_META in m["blocks"]:
        for ln in block_of(m, T_META).decode("utf-8", "replace").splitlines():
            print("meta " + ln)
    if errs:
        print("INVALIDO: " + "; ".join(errs))
        return 1
    print("VALIDO")
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("info", help="resumen y validación del .p11m")
    p.add_argument("archivo")
    p = sub.add_parser("validate", help="solo valida (código 0 = válido)")
    p.add_argument("archivo")
    a = ap.parse_args()
    if a.cmd == "info":
        return cmd_info(a.archivo)
    m = read_p11m(a.archivo)
    errs, r = validate(m)
    if errs:
        print("INVALIDO: " + "; ".join(errs))
        return 1
    print("VALIDO %s" % a.archivo)
    return 0


if __name__ == "__main__":
    sys.exit(main())
