#!/usr/bin/env python3
"""Convierte un cuerpo de jugador de PES 2011 PS2 (`0_text.afs`, 2011PS2) a `.p11m`.

Uso:
  jugador_ps2_a_p11m.py 0_text.afs ENTRADA SALIDA.p11m [--kit ID] [--piel TONO] [--botin PNG]
  jugador_ps2_a_p11m.py 0_text.afs ENTRADA --vif [--chunk N --vif-detalle --vif-hex ARCHIVO]
  jugador_ps2_a_p11m.py 0_text.afs ENTRADA --obj SALIDA.obj
  jugador_ps2_a_p11m.py 0_text.afs ENTRADA --glb SALIDA.glb [--kit ID --piel TONO --botin PNG]
  jugador_ps2_a_p11m.py 0_text.afs --lista
  jugador_ps2_a_p11m.py 0_text.afs --todos DIR [--resumen]
  jugador_ps2_a_p11m.py --help

Entradas 1185-1335: 73 cuerpos reales (2 bloques: LOD alto y LOD bajo) y 78
plantillas de 546 B. Se convierte el bloque 0 (LOD alto); el bloque 1 queda anotado.

Formato medido (PES-PSP/kitserver11/docs/mapa_0text_ps2.md y modelos_ps2_vif.md;
lectura VIF contrastada con tools/pes6_port de kitserver11, 2026-12-10):
  - Contenedor de 2 bloques {u32 n, u32 8, offsets[n]}; bloque 0 = modelo VIF.
  - Cabecera del modelo (0x80): +0x0C = 19 matrices tabla 1 (desde +0x80, 4x4 f32
    fila-vector: x_mundo = x_local * M, traslacion en [12:15]); +0x10 = offset de la
    tabla de padres (19 u16, 0xFFFF = raiz); +0x14 = n2 (28); +0x18 = offset de pares
    (u16 marco, u16 padre); +0x1C = offset de las n2 matrices locales tabla 2;
    +0x20 = n trozos, +0x24 = primer trozo; +0x38/+0x3C = n/offset de ids de nodo.
  - Trozo: +0x00 tam, +0x34 indice de nodo, +0x40 flags (byte +0x43 = categoria);
    VIF1 desde +0xB0. Grupos: cabecera V4-16 con inicio/fin de vertices y direcciones
    de matrices (slots (addr-base)//4), V2-16 con (nverts, nweights). Vertices a 4
    quadwords: +0 pos int16 x3 (/16 = unidades de modelo), +1 normal int16 x3 (/32767),
    +2 pesos 12 bits (nweights 0/2/4/6 = 1/2/3/4 huesos), +3 UV u16 x2 (/4096).
    Cada trozo trae ademas un UNPACK V1-32 auxiliar en addr 0 (valor 1..0x0a) que no
    se usa; no hay V4-8/V1-16 de colores en cuerpos (RGBA de vertice = blanco).
    Indices V4-16 (bit 15 = ADC). Rachas de ADC=0 con paridad global -> triangulos
    (regla GS, igual que kitserver11/pes6_boots_port.ps2_triangle_runs).
  - Huesos: los 19 huesos de cuerpo tienen la misma tabla 1 y padres en los 73 cuerpos
    (comprobado). Slot de tabla 1 i -> hueso i y marco i. Slot de tabla 2 j -> par
    (marco, padre) de +0x18: el cuerpo se ata al hueso padre y su punto de bind se
    transforma con la matriz de tabla 1 del marco (comprobado en los 73: L_j * T1[k]
    = T1[marco] con k unico = padre).
  - Salida `.p11m`: GEOM vfmt 1 (pos, normal, uv, color, joints, weights), MATL por
    (nodo, categoria), TEX vacio salvo --kit/--piel/--botin, SKEL de 19
    huesos (TRS local de reposo + inversa de bind), BOUNDS y META. Vertices en pose de
    bind (mundo): p = sum w_i * (M1[marco_i] * (p_local)); misma convencion que
    anim_malla.py de PES 2011: escala /16, x derecha, y arriba, -y de la posicion de
    animacion. Normales negadas (convencion PSP; comprobado contra el winding en los
    73 cuerpos: dot(normal, cara)>0 en el 96,2 % de los vertices referenciados).
  - Se omiten triangulos degenerados (indices repetidos o area nula). El bloque 1
    (LOD bajo) no se convierte en este hito.
  - El escritor verifica el binario contra la reconstruccion (GEOM vfmt 1, indices,
    secciones, SKEL, MATL, TEX y BOUNDS) antes de devolverlo y relee el archivo.
"""
import argparse
import math
import os
import struct
import sys
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import p11m as P  # noqa: E402
from estadio_ps2_a_p11m import Afs, entry_payload, hexdump  # noqa: E402
from estadio_a_p11m import make_mips  # noqa: E402

BODY_FIRST, BODY_LAST = 1185, 1335
SKIN_ENTRY = 6383
K_MASK = b"\x00\x06\x01\x00"


# ------------------------------------------------------------------ texturas PS2 -> RGBA
def _decode_k(entry):
    """Entrada K de 0_text.afs (cabecera 32 B + zlib tras XOR de 4 palabras)."""
    if len(entry) <= 0x20 or entry[:4] != K_MASK:
        raise ValueError("no es una entrada K")
    b = bytearray(entry)
    k10, k14, k18, k1c = struct.unpack_from("<4I", b, 0x10)
    masks = {
        0x20: ((k18 + k1c) & 0xFFFFFFFF) & 0x2DD795AC,
        0x24: ((k1c - k14) & 0xFFFFFFFF) & 0x5D54FC78,
        0x2C: ((k14 & 0xF7B5B641) + k10) & 0xFFFFFFFF,
        0x34: (k10 - (k18 & 0x78D50165)) & 0xFFFFFFFF,
    }
    for o, m in masks.items():
        struct.pack_into("<I", b, o, struct.unpack_from("<I", b, o)[0] ^ m)
    comp, orig = struct.unpack_from("<II", entry, 4)
    if comp > len(entry) - 0x20:
        raise ValueError("entrada K truncada")
    out = zlib.decompress(bytes(b[0x20:0x20 + comp]))
    if len(out) != orig:
        raise ValueError("entrada K: %d != %d" % (len(out), orig))
    return out


def _image_header(im):
    if len(im) < 0x20 or im[:4] != b"\x94\x72\x85\x29":
        raise ValueError("imagen PS2 sin firma")
    data_off, pal_off, w, h = struct.unpack_from("<4H", im, 0x10)
    return data_off, pal_off, w, h, im[0x19]


def _palette_csm1(pal, n):
    """Paleta RGBA PS2 en orden logico (CSM1) y alfa 0x80 -> opaco."""
    out = bytearray(4 * n)
    for i in range(n):
        rk = (i & 0xE7) | ((i & 0x08) << 1) | ((i & 0x10) >> 1)
        if 4 * rk + 4 > len(pal):
            raise ValueError("paleta truncada")
        r, g, b, a = pal[4 * rk:4 * rk + 4]
        out[4 * i:4 * i + 4] = bytes((r, g, b, min(255, (a * 255 + 64) // 128)))
    return bytes(out)


def _rgba_indices(idx, pal, ncolors=256):
    out = bytearray(len(idx) * 4)
    for k, v in enumerate(idx):
        if v >= ncolors:
            raise ValueError("indice %d fuera de paleta" % v)
        out[4 * k:4 * k + 4] = pal[4 * v:4 * v + 4]
    return bytes(out)


def decode_kit_rgba(afs, eid):
    """K de kit -> (512x256 RGBA, mip0 + mip1/mip2 compartidos por paleta)."""
    cont = _decode_k(afs.raw(eid))
    n = struct.unpack_from("<I", cont, 0)[0]
    if n < 1 or n > 8:
        raise ValueError("entrada K %d: %d imagenes" % (eid, n))
    offs = list(struct.unpack_from("<%dI" % n, cont, 8)) + [len(cont)]
    ims = [cont[offs[k]:offs[k + 1]] for k in range(n)]
    data_off, pal_off, w, h, psm = _image_header(ims[0])
    if psm != 19 or (w, h) != (512, 256):
        raise ValueError("entrada K %d: imagen0 %dx%d psm %d" % (eid, w, h, psm))
    pal = _palette_csm1(ims[0][pal_off:pal_off + 1024], 256)
    idx = ims[0][data_off:data_off + w * h]
    if len(idx) != w * h:
        raise ValueError("entrada K %d: pixeles truncados" % eid)
    return _rgba_indices(idx, pal), (w, h)


def decode_skin_rgba(afs, tono):
    """Textura global de piel (entrada 6383 img6) + paleta img7+tono."""
    if not (0 <= tono < 12):
        raise ValueError("tono de piel fuera de 0..11")
    p = entry_payload(afs.raw(SKIN_ENTRY))
    n = struct.unpack_from("<I", p, 0)[0]
    offs = list(struct.unpack_from("<%dI" % n, p, 8)) + [len(p)]
    ims = [p[offs[k]:offs[k + 1]] for k in range(n)]
    if n < 19:
        raise ValueError("entrada 6383: %d imagenes (esperadas 19)" % n)
    data_off, pal_off, w, h, psm = _image_header(ims[6])
    if psm != 19 or (w, h) != (256, 128):
        raise ValueError("piel 6383: imagen6 %dx%d psm %d" % (w, h, psm))
    idx = ims[6][data_off:data_off + w * h]
    if len(idx) != w * h:
        raise ValueError("piel 6383: pixeles truncados")
    pim = ims[7 + tono]
    _, ppo, _, _, _ = _image_header(pim)
    if ppo + 1024 > len(pim):
        raise ValueError("piel 6383: paleta %d truncada" % tono)
    pal = _palette_csm1(pim[ppo:ppo + 1024], 256)
    return _rgba_indices(idx, pal), (w, h)


def load_boot_rgba(path):
    from PIL import Image
    im = Image.open(path).convert("RGBA")
    if im.size != (256, 256):
        raise ValueError("botin %s: %dx%d (se espera 256x256)" % (path, im.size[0], im.size[1]))
    return im.tobytes(), (256, 256)


def _texturas_embebidas(afs, kit, piel, botin):
    """Devuelve (lista TEX, ndx_skin, ndx_kit, ndx_boot)."""
    texs = []
    ndx_skin = ndx_kit = ndx_boot = None
    if piel is not None:
        rgba, (w, h) = decode_skin_rgba(afs, piel)
        ndx_skin = len(texs)
        texs.append((SKIN_ENTRY, w, h, 0, piel, make_mips(w, h, rgba)))
    if kit is not None:
        rgba, (w, h) = decode_kit_rgba(afs, kit)
        ndx_kit = len(texs)
        texs.append((kit, w, h, 0, 0, make_mips(w, h, rgba)))
    if botin:
        rgba, (w, h) = load_boot_rgba(botin)
        ndx_boot = len(texs)
        texs.append((0xB007, w, h, 0, 0, make_mips(w, h, rgba)))
    return texs, ndx_skin, ndx_kit, ndx_boot


# ------------------------------------------------------------------ utilidades 3D

def mat4_mul(A, B):
    return [sum(A[r * 4 + k] * B[k * 4 + c] for k in range(4)) for r in range(4) for c in range(4)]


def mat4_vec(M, v):
    return (M[0] * v[0] + M[1] * v[1] + M[2] * v[2] + M[3],
            M[4] * v[0] + M[5] * v[1] + M[6] * v[2] + M[7],
            M[8] * v[0] + M[9] * v[1] + M[10] * v[2] + M[11])


def mat3_rot(M, v):
    return (M[0] * v[0] + M[1] * v[1] + M[2] * v[2],
            M[4] * v[0] + M[5] * v[1] + M[6] * v[2],
            M[8] * v[0] + M[9] * v[1] + M[10] * v[2])


def mat4_inv(M):
    """Inversa de una matriz afín 4x4 (fila-mayor, convencion columna)."""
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
    out = [inv[0], inv[1], inv[2], -(inv[0] * tx + inv[1] * ty + inv[2] * tz),
           inv[3], inv[4], inv[5], -(inv[3] * tx + inv[4] * ty + inv[5] * tz),
           inv[6], inv[7], inv[8], -(inv[6] * tx + inv[7] * ty + inv[8] * tz),
           0.0, 0.0, 0.0, 1.0]
    return out


def flatten_col(M):
    """Matriz 4x4 fila-mayor -> 16 floats column-major (como pide SKEL.inv_bind)."""
    return [M[r * 4 + c] for c in range(4) for r in range(4)]


def quat_from_mat(R):
    """Matriz de rotacion 3x3 (fila-mayor, column-vector) -> cuaternion xyzw."""
    t = R[0] + R[4] + R[8]
    if t > 0:
        s = math.sqrt(t + 1.0) * 2.0
        q = [(R[7] - R[5]) / s, (R[2] - R[6]) / s, (R[3] - R[1]) / s, s / 4.0]
    elif R[0] > R[4] and R[0] > R[8]:
        s = math.sqrt(1.0 + R[0] - R[4] - R[8]) * 2.0
        q = [s / 4.0, (R[1] + R[3]) / s, (R[2] + R[6]) / s, (R[7] - R[5]) / s]
    elif R[4] > R[8]:
        s = math.sqrt(1.0 + R[4] - R[0] - R[8]) * 2.0
        q = [(R[1] + R[3]) / s, s / 4.0, (R[5] + R[7]) / s, (R[2] - R[6]) / s]
    else:
        s = math.sqrt(1.0 + R[8] - R[0] - R[4]) * 2.0
        q = [(R[2] + R[6]) / s, (R[5] + R[7]) / s, s / 4.0, (R[3] - R[1]) / s]
    n = math.sqrt(sum(x * x for x in q))
    q = [x / n for x in q]
    if q[3] < 0:
        q = [-x for x in q]
    return q


def quat_mul(a, b):
    x1, y1, z1, w1 = a
    x2, y2, z2, w2 = b
    return (w1 * x2 + x1 * w2 + y1 * z2 - z1 * y2,
            w1 * y2 - x1 * z2 + y1 * w2 + z1 * x2,
            w1 * z2 + x1 * y2 - y1 * x2 + z1 * w2,
            w1 * w2 - x1 * x2 - y1 * y2 - z1 * z2)


def quat_normalize(q):
    n = math.sqrt(sum(x * x for x in q))
    if n < 1e-12:
        raise ValueError("cuaternion nulo")
    return tuple(x / n for x in q)


# ------------------------------------------------------------------ VIF (cuerpo PS2)

def decode_vif(m, start, end):
    out, p, cl, wl = [], start, 1, 1
    while p + 4 <= end:
        w = struct.unpack_from("<I", m, p)[0]
        imm, num, cmd = w & 0xFFFF, (w >> 16) & 0xFF, (w >> 24) & 0x7F
        if w == 0:
            p += 4
        elif cmd == 0x01:
            cl, wl = imm & 0xFF, imm >> 8
            p += 4
        elif cmd in (0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x10, 0x11, 0x13, 0x14, 0x15, 0x17):
            p += 4
        elif cmd == 0x20:
            p += 8
        elif cmd in (0x30, 0x31):
            p += 20
        elif cmd == 0x4A:
            p += 4 + (num or 256) * 8
        elif cmd >= 0x60:
            vn, vl = ((cmd >> 2) & 3) + 1, cmd & 3
            n = num or 256
            bits = {0: 32, 1: 16, 2: 8, 3: 5}[vl]
            size = 2 if bits == 5 else vn * bits // 8
            nbytes = (n * size + 3) & ~3
            out.append(dict(off=p, addr=imm & 0x3FF, usn=(imm >> 14) & 1, vn=vn,
                            bits=bits, n=n, cl=cl, wl=wl, data=p + 4))
            p += 4 + nbytes
        else:
            p += 4
    return out


def read_unpack(m, u):
    fmt = {16: "H" if u["usn"] else "h", 8: "B" if u["usn"] else "b",
           32: "I" if u["usn"] else "i"}[u["bits"]]
    step = u["vn"] * u["bits"] // 8
    return [struct.unpack_from("<%d%s" % (u["vn"], fmt), m, u["data"] + i * step)
            for i in range(u["n"])]


def ps2_chunks(m):
    c, out = struct.unpack_from("<I", m, 0x24)[0], []
    while c < len(m) - 0x80:
        size = struct.unpack_from("<I", m, c)[0]
        if size == 0 or c + size > len(m):
            break
        out.append((c, size))
        c += size
    return out


def _f32(x):
    """Redondea un float Python a float32 (comparacion exacta contra el binario)."""
    return struct.unpack("<f", struct.pack("<f", x))[0]


def _vif_size(u):
    size = 2 if u["bits"] == 5 else u["vn"] * u["bits"] // 8
    return (u["n"] * size + 3) & ~3


def vif_clase_modelo(u, groups=None):
    """Clasifica un UNPACK VIF1 de modelo (cl=4, wl=1; columnas relativas al grupo)."""
    vn, bits, usn, cl, wl = u["vn"], u["bits"], u["usn"], u["cl"], u["wl"]
    addr = u["addr"]
    if cl == 1 and wl == 1:
        if vn == 4 and bits == 16 and usn == 1 and addr == 0 and u["n"] == 2:
            return "grupo"
        if vn == 2 and bits == 16 and usn == 1 and u["n"] == 1:
            return "grupo_info"
        if vn == 4 and bits == 16 and usn == 1:
            return "indices"
        if vn == 1 and bits == 32:
            return "aux32"
        if vn == 1 and bits == 16:
            return "color_idx"
        if vn == 4 and bits == 8:
            return "color"
    if cl == 4 and wl == 1:
        r = addr % 4
        if groups:
            for g in groups:
                if g["start"] <= addr < g["end"]:
                    r = (addr - g["start"]) % 4
                    break
        if r == 0:
            return "pos" if (vn == 3 and bits in (16, 32)) else "otro_TODO_VERIFICAR"
        if r == 1:
            return "normal" if (vn == 3 and bits == 16) else "otro_TODO_VERIFICAR"
        if r == 2:
            return "pesos"
        if r == 3:
            return "uv" if (vn == 2 and bits == 16) else "otro_TODO_VERIFICAR"
    if vn == 3 and bits == 32:
        return "pos32"
    if vn == 4 and bits == 8:
        return "color"
    if vn == 1 and bits == 16:
        return "color_idx"
    return "otro_TODO_VERIFICAR"


def inspeccionar_vif_modelo(afs, rid, chunk=None, detalle=False, hex_path=None,
                            hex_limit=None):
    """Resumen/hex dump de los VIF de un modelo (mismo proceso que el estadio)."""
    bs, rawlen = read_blocks(afs, rid)
    if not bs or len(bs[0]) <= 0x80:
        raise ValueError("entrada %d: sin bloque de modelo" % rid)
    m = bs[0]
    if m[:12] != b"\x03\x00\xff\xff\x08\x00\x00\x00\x80\x00\x00\x00":
        raise ValueError("entrada %d: bloque 0 sin cabecera 03 00 FF FF" % rid)
    n1 = struct.unpack_from("<I", m, 0x0C)[0]
    n2 = struct.unpack_from("<I", m, 0x14)[0]
    n_nodes = struct.unpack_from("<I", m, 0x38)[0]
    o_nodes = struct.unpack_from("<I", m, 0x3C)[0]
    node_ids = list(struct.unpack_from("<%dI" % n_nodes, m, o_nodes))
    chunks = ps2_chunks(m)
    nchunks_decl = struct.unpack_from("<I", m, 0x20)[0]
    print("modelo %d: raw=%d bloques=%d tamaños=%s" % (
        rid, rawlen, len(bs), ",".join(str(len(b)) for b in bs)))
    print("  cabecera: huesos=%d pares=%d trozos=%d (declarados %d) nodos=%d [%s]" % (
        n1, n2, len(chunks), nchunks_decl, n_nodes,
        ",".join("%#x" % x for x in node_ids)))
    total_ops = {}
    total_tris = total_runs = total_idx = 0
    hex_out = [] if hex_path is not None else None
    for ci, (c, size) in enumerate(chunks):
        if chunk is not None and ci != chunk:
            continue
        node_i = struct.unpack_from("<I", m, c + 0x34)[0]
        node_id = node_ids[node_i] if node_i < len(node_ids) else None
        raw_flags = struct.unpack_from("<I", m, c + 0x40)[0]
        cat = (raw_flags >> 24) & 0xFF
        try:
            ops = decode_vif(m, c + 0xB0, c + size)
            groups = ps2_groups(m, c, size)
        except Exception as e:
            print("  trozo %d: ERROR VIF: %s" % (ci, e))
            continue
        cls = {}
        for u in ops:
            k = vif_clase_modelo(u, groups)
            cls[k] = cls.get(k, 0) + 1
            total_ops[k] = total_ops.get(k, 0) + 1
        try:
            runs = ps2_triangle_runs(m, c, size)
            tris = sum(max(0, len(r) - 2) for r in runs)
            nidx = sum(1 for _ in runs)  # resumen; indices exactos abajo si detalle
            mem, idx = chunk_mesh(m, c, size)
            nidx = len(idx)
        except Exception as e:
            runs, tris, nidx = [], 0, 0
            err = str(e)
        else:
            err = None
        total_tris += tris
        total_runs += len(runs)
        total_idx += nidx
        print("  trozo %d: off=%#x size=%d node=%d(%s) cat=%d flags=%#x"
              " vif=%d B ops=%s indices=%d tiras=%d tris=%d%s" % (
                  ci, c, size, node_i,
                  ("%#x" % node_id) if node_id is not None else "?",
                  cat, raw_flags, size - 0xB0,
                  " ".join("%s:%d" % kv for kv in sorted(cls.items())),
                  nidx, len(runs), tris, (" ERROR=" + err) if err else ""))
        if detalle:
            for oi, u in enumerate(ops):
                cl = vif_clase_modelo(u, groups)
                extra = ""
                if cl == "aux32":
                    extra = " valor=%d" % struct.unpack_from("<I", m, u["data"])[0]
                elif cl == "grupo_info":
                    extra = " nverts=%d nweights=%d" % struct.unpack_from("<2H", m, u["data"])
                elif cl == "grupo":
                    vals = struct.unpack_from("<8H", m, u["data"])
                    extra = " u16=%s" % ",".join(str(x) for x in vals)
                print("      [%02d] %s addr=%#x vn=%d bits=%d n=%d usn=%d cl=%d wl=%d bytes=%d%s" % (
                    oi, cl, u["addr"], u["vn"], u["bits"], u["n"], u["usn"],
                    u["cl"], u["wl"], _vif_size(u), extra))
        if hex_out is not None:
            vdata = m[c + 0xB0:c + size]
            hex_out.append("== trozo %d off=%#x size=%d vif_off=%#x vif_len=%d node=%s cat=%d flags=%#x ==" % (
                ci, c, size, c + 0xB0, size - 0xB0,
                ("%#x" % node_id) if node_id is not None else "?", cat, raw_flags))
            hex_out.append(hexdump(vdata, base=c + 0xB0, limit=hex_limit))
    print("total: trozos=%d indices=%d tiras=%d tris=%d ops=%s" % (
        len(chunks) if chunk is None else 1, total_idx, total_runs, total_tris,
        " ".join("%s=%d" % kv for kv in sorted(total_ops.items()))))
    if hex_out is not None:
        txt = "\n".join(hex_out) + "\n"
        if hex_path == "-":
            sys.stdout.write(txt)
        else:
            open(hex_path, "w").write(txt)
            print("hex dump VIF -> %s (%d B)" % (hex_path, len(txt)))
    return 0


def chunk_mesh(m, c, s):
    """(mem {direccion: tupla}, indices [(direccion, adc)])."""
    ops = decode_vif(m, c + 0xB0, c + s)
    i0 = 0x40
    for u in ops:
        if u["addr"] == 0 and u["vn"] == 4 and u["bits"] == 16 and u["n"] == 2:
            vals = read_unpack(m, u)
            if 0 < vals[1][2] < 0x400:
                i0 = vals[1][2]
            break
    mem, idx = {}, []
    for u in ops:
        vals = read_unpack(m, u)
        if (u["cl"] == 1 and u["wl"] == 1 and u["vn"] == 4 and u["bits"] == 16 and
                u["usn"] == 1 and u["addr"] >= i0):
            idx.extend((x & 0x7FFF, x >> 15) for v in vals for x in v)
            continue
        for j, v in enumerate(vals):
            a = u["addr"] + (j // u["wl"]) * u["cl"] + (j % u["wl"]) if u["cl"] >= u["wl"] else u["addr"] + j
            mem[a] = v
    return mem, idx


def ps2_groups(m, c, s):
    """Grupos VIF: start/end en quadwords, nverts, nweights, slots de matriz."""
    ops = decode_vif(m, c + 0xB0, c + s)
    i0 = 0x40
    for u in ops:
        if u["addr"] == 0 and u["vn"] == 4 and u["bits"] == 16 and u["n"] == 2:
            vals = read_unpack(m, u)
            if 0 < vals[1][2] < 0x400:
                i0 = vals[1][2]
            break
    ops2 = [u for u in ops if u["addr"] < i0]
    ctrl = [u for u in ops2 if u["vn"] == 4 and u["bits"] == 16 and u["n"] == 2 and u["cl"] == 1 and u["wl"] == 1]
    info = [u for u in ops2 if u["vn"] == 2 and u["bits"] == 16 and u["n"] == 1 and u["cl"] == 1 and u["wl"] == 1]
    if not ctrl or len(info) != len(ctrl) - 1:
        raise ValueError("grupos VIF incoherentes (%d cabeceras, %d fichas)" % (len(ctrl), len(info)))
    base = read_unpack(m, ctrl[0])[0][3]
    out = []
    for u, inf in zip(ctrl[1:], info):
        vec = read_unpack(m, u)
        n, nw = read_unpack(m, inf)[0]
        addrs = [a for a in vec[1][:4] if a]
        out.append(dict(start=vec[0][2], end=vec[0][3], nverts=n, nweights=nw,
                        slots=[(a - base) // 4 for a in addrs]))
    return out


def ps2_triangle_runs(m, c, s):
    """Rachas de triangulos (regla GS/ADC con paridad global; kitserver11)."""
    mem, idx = chunk_mesh(m, c, s)
    groups = ps2_groups(m, c, s)
    vs = []
    for a, f in idx:
        g = next((x for x in groups if x["start"] <= a < x["end"]), None)
        if g is None:
            raise ValueError("vertice %d fuera de grupo" % a)
        vs.append(dict(a=a, adc=f, p=mem.get(a), n=mem.get(a + 1),
                       w=mem.get(a + 2), t=mem.get(a + 3), g=g))
    runs, i, n = [], 2, len(vs)
    while i < n:
        if vs[i]["adc"]:
            i += 1
            continue
        i0 = i
        while i < n and not vs[i]["adc"]:
            i += 1
        seq = vs[i0 - 2:i]
        if i0 % 2:
            seq = [seq[0]] + seq
        runs.append(seq)
    return runs


# ------------------------------------------------------------------ AFS / cuerpo

def read_blocks(afs, rid):
    ent = afs.raw(rid)
    body = entry_payload(ent)
    n = struct.unpack_from("<I", body, 0)[0]
    if not (0 < n <= 16 and struct.unpack_from("<I", body, 4)[0] == 8):
        raise ValueError("entrada %d: contenedor inesperado" % rid)
    offs = list(struct.unpack_from("<%dI" % n, body, 8)) + [len(body)]
    return [body[offs[k]:offs[k + 1]] for k in range(n)], len(ent)


def body_ids(afs):
    out = []
    for i in range(BODY_FIRST, BODY_LAST + 1):
        try:
            bs, rawlen = read_blocks(afs, i)
        except Exception:
            continue
        if len(bs) == 2 and len(bs[0]) > 10000:
            out.append(i)
    return out


def chunk_bones(m, c):
    n1 = struct.unpack_from("<I", m, c + 0x1C)[0]
    n2 = struct.unpack_from("<I", m, c + 0x24)[0]
    lst = struct.unpack_from("<%dH" % (n1 + n2), m, c + 0x90)
    return [("t1", lst[k]) if k < n1 else ("t2", lst[k]) for k in range(n1 + n2)]


def load_skeleton(m):
    """Esqueleto del bloque 0: 19 huesos, padres, bind columna-vector, tabla 2."""
    n1 = struct.unpack_from("<I", m, 0x0C)[0]
    n2 = struct.unpack_from("<I", m, 0x14)[0]
    if n1 != 19:
        raise ValueError("se esperaban 19 huesos y hay %d" % n1)
    poff = struct.unpack_from("<I", m, 0x10)[0]
    o18 = struct.unpack_from("<I", m, 0x18)[0]
    o1c = struct.unpack_from("<I", m, 0x1C)[0]
    parents = list(struct.unpack_from("<19H", m, poff))
    parents = [None if p == 0xFFFF else p for p in parents]
    T1 = []
    world = []
    for i in range(19):
        B = struct.unpack_from("<16f", m, 0x80 + 64 * i)  # fila-vector, fila-mayor
        T1.append(list(B))
        # mundo columna-vector = B^T
        M = [0.0] * 16
        for r in range(3):
            for c in range(3):
                M[r * 4 + c] = B[c * 4 + r]
            M[r * 4 + 3] = B[12 + r]
        M[15] = 1.0
        world.append(M)
    T2 = [list(struct.unpack_from("<16f", m, o1c + 64 * j)) for j in range(n2)]
    pairs = [struct.unpack_from("<hh", m, o18 + 4 * j) for j in range(n2)]
    # Validar/derivar el hueso de cada ranura de tabla 2: L_j * T1[k] = T1[marco]
    t2_bone = []
    for j, (marco, padre) in enumerate(pairs):
        L = T2[j]
        target = T1[marco]
        ks = []
        for k in range(19):
            A = struct.unpack_from("<16f", m, 0x80 + 64 * k)
            okm = True
            for r in range(4):
                for c in range(4):
                    s = sum(L[r * 4 + q] * A[q * 4 + c] for q in range(4))
                    if abs(s - target[r * 4 + c]) > 0.06:
                        okm = False
                        break
                if not okm:
                    break
            if okm:
                ks.append(k)
        if len(ks) != 1 or ks[0] != padre:
            raise ValueError("tabla 2 ranura %d (marco %d, padre %d): hueso real %s" %
                             (j, marco, padre, ks))
        t2_bone.append((marco, padre))
    # SKEL: TRS local + inversa de bind
    bones_skel = []
    for i in range(19):
        p = parents[i]
        local = world[i] if p is None else mat4_mul(mat4_inv(world[p]), world[i])
        R = [local[0], local[1], local[2], local[4], local[5], local[6], local[8], local[9], local[10]]
        q = quat_from_mat(R)
        t = (local[3], local[7], local[11])
        inv = mat4_inv(world[i])
        bones_skel.append(("b%02d" % i, 0xFFFFFFFF if p is None else p,
                           t, q, (1.0, 1.0, 1.0), flatten_col(inv)))
    return dict(parents=parents, world=world, t2_bone=t2_bone,
                bones=bones_skel, parents_list=parents)


def verificar_p11m(raw, verts, indices, sections, skel_bytes, mats, texs, bounds):
    """Comprueba que el binario P11M coincide con la reconstruccion del cuerpo."""
    ver, flags, blocks = P.unpack_p11m(raw)
    model = {"version": ver, "flags": flags, "size": len(raw), "blocks": {}}
    for typ, bver, data, off, size in blocks:
        model["blocks"].setdefault(typ, []).append(
            {"version": bver, "data": data, "offset": off, "size": size})
    errs, res = P.validate(model)
    if errs:
        raise AssertionError("P11M invalido: " + "; ".join(errs))
    if res.get("vertex_format") != 1 or res.get("bones") != 19:
        raise AssertionError("P11M: se esperaba vfmt 1 con 19 huesos")
    geom = P.parse_geom(P.block_of(model, P.T_GEOM, 1))
    if geom["nverts"] != len(verts) or geom["nindices"] != len(indices):
        raise AssertionError("P11M: recuento verts/indices no coincide")
    if geom["indices"] != list(indices):
        raise AssertionError("P11M: indices distintos de la reconstruccion")
    if len(geom["sections"]) != len(sections):
        raise AssertionError("P11M: secciones %d != %d" % (len(geom["sections"]), len(sections)))
    for si, (got, exp) in enumerate(zip(geom["sections"], sections)):
        if tuple(got) != tuple(exp):
            raise AssertionError("P11M: seccion %d %s != %s" % (si, got, exp))
    for i, v in enumerate(verts):
        exp = (_f32(v[0]), _f32(v[1]), _f32(v[2]), v[3], v[4], v[5], v[6],
               _f32(v[7]), _f32(v[8]), v[9], v[10], v[11], v[12],
               v[13], v[14], v[15], v[16], v[17], v[18], v[19], v[20])
        if geom["verts"][i] != exp:
            raise AssertionError("P11M: vertice %d distinto" % i)
    if P.block_of(model, P.T_SKEL, 1) != skel_bytes:
        raise AssertionError("P11M: SKEL distinto de la reconstruccion")
    if P.block_of(model, P.T_MATL, 1) != P.build_matl(mats):
        raise AssertionError("P11M: MATL distinto de la reconstruccion")
    if P.block_of(model, P.T_TEX, 1) != P.build_tex(texs):
        raise AssertionError("P11M: TEX distinto de la reconstruccion")
    b = P.parse_bounds(P.block_of(model, P.T_BOUNDS, 1))
    mn, mx = bounds
    exp_b = (_f32(mn[0]), _f32(mn[1]), _f32(mn[2]), _f32(mx[0]), _f32(mx[1]), _f32(mx[2]))
    if tuple(b["min"]) + tuple(b["max"]) != exp_b:
        raise AssertionError("P11M: BOUNDS no coincide")
    return True


def escribir_p11m(path, raw):
    """Escribe el .p11m y comprueba la lectura exacta desde disco."""
    with open(path, "wb") as f:
        f.write(raw)
    with open(path, "rb") as f:
        if f.read() != raw:
            raise IOError("escritura P11M no coincide en %s" % path)
    return len(raw)


def exportar_obj_modelo(afs, rid, path):
    """Convierte en memoria y exporta la Geometria en pose de bind a OBJ."""
    raw, info = convertir(afs, rid)
    ver, flags, blocks = P.unpack_p11m(raw)
    model = {"version": ver, "flags": flags, "size": len(raw), "blocks": {}}
    for typ, bver, data, off, size in blocks:
        model["blocks"].setdefault(typ, []).append(
            {"version": bver, "data": data, "offset": off, "size": size})
    geom = P.parse_geom(P.block_of(model, P.T_GEOM, 1))
    mats = P.parse_matl(P.block_of(model, P.T_MATL, 1))
    out = ["# PES 2011 PS2 cuerpo %d reconstruido (pose bind)" % rid,
           "# ejes de motor, escala /16 (unidades de modelo), normales negadas (convencion PSP)"]
    for v in geom["verts"]:
        nx, ny, nz = v[3] / 32767.0, v[4] / 32767.0, v[5] / 32767.0
        out.append("v %.6f %.6f %.6f" % (v[0], v[1], v[2]))
        out.append("vt %.6f %.6f" % (v[7], v[8]))
        out.append("vn %.6f %.6f %.6f" % (nx, ny, nz))
    for si, s in enumerate(geom["sections"]):
        mat, fi, ic, fv, vc, topo, slot, chunk = s
        name = "%s_s%d" % (mats[mat]["name"], si)
        out.append("o %s" % name)
        out.append("g %s" % name)
        for k in range(0, ic, 3):
            idx = [geom["indices"][fi + k + q] + 1 for q in range(3)]
            out.append("f %d/%d/%d %d/%d/%d %d/%d/%d" % (
                idx[0], idx[0], idx[0], idx[1], idx[1], idx[1],
                idx[2], idx[2], idx[2]))
    open(path, "w").write("\n".join(out) + "\n")
    mn, mx = info["bounds"]
    print("cuerpo %d: %d verts, %d tris, %d secciones, bbox min=(%.4f,%.4f,%.4f) max=(%.4f,%.4f,%.4f)" % (
        rid, info["verts"], info["tris"], info["sections"], mn[0], mn[1], mn[2],
        mx[0], mx[1], mx[2]))
    print("OBJ -> %s" % path)
    return 0


def parse_ocultar(items):
    """['0x65:3,4,9', ...] -> {0x65: {3,4,9}}"""
    out = {}
    for it in (items or []):
        nodo, _, cats = it.partition(":")
        n = int(nodo, 0)
        out.setdefault(n, set()).update(int(c, 0) for c in cats.split(",") if c)
    return out


def convertir(afs, rid, kit=None, piel=None, botin=None, sin_overlays=False, datos=None,
              ocultar=None, accesorios=False):
    bs, rawlen = read_blocks(afs, rid)
    if len(bs) < 1 or len(bs[0]) <= 0x80:
        raise ValueError("entrada %d: sin bloque de modelo" % rid)
    m = bs[0]
    if m[:12] != b"\x03\x00\xff\xff\x08\x00\x00\x00\x80\x00\x00\x00":
        raise ValueError("entrada %d: bloque 0 sin cabecera 03 00 FF FF" % rid)
    sk = load_skeleton(m)
    n_nodes = struct.unpack_from("<I", m, 0x38)[0]
    o_nodes = struct.unpack_from("<I", m, 0x3C)[0]
    node_ids = list(struct.unpack_from("<%dI" % n_nodes, m, o_nodes))
    chunks = ps2_chunks(m)
    nchunks_decl = struct.unpack_from("<I", m, 0x20)[0]
    if len(chunks) != nchunks_decl:
        raise ValueError("entrada %d: %d trozos leidos != %d declarados" %
                         (rid, len(chunks), nchunks_decl))

    texs, ndx_skin, ndx_kit, ndx_boot = _texturas_embebidas(afs, kit, piel, botin)
    verts, indices, sections = [], [], []
    mats = []
    mat_by_key = {}
    cats = {}
    stats = dict(tris_deg=0, tris=0, vertices=0, trozos=0, runs=0)
    for ci, (c, size) in enumerate(chunks):
        node_i = struct.unpack_from("<I", m, c + 0x34)[0]
        raw_flags = struct.unpack_from("<I", m, c + 0x40)[0]
        cat = (raw_flags >> 24) & 0xFF
        if node_i >= len(node_ids):
            raise ValueError("trozo %d: nodo %d fuera" % (ci, node_i))
        node_id = node_ids[node_i]
        if ocultar and cat in ocultar.get(node_id, ()):
            continue
        key = (node_id, cat)
        if key not in mat_by_key:
            if node_id == 0x65 and ndx_skin is not None:
                ti = ndx_skin
            elif node_id in (0x68, 0x6B, 0x0) and ndx_kit is not None:
                # 0x0: kit del cuerpo 1193 (mismo atlas/UV que 0x68)
                ti = ndx_kit
            elif accesorios and node_id in (0x71, 0x6C, 0x7B) and ndx_kit is not None:
                # 0x71 (polaina, muñequeras, cintas) y 0x6C (brazalete) se
                # colorean con zonas de color del atlas de kit (UV de kit);
                # 0x7B c01/c31 es la malla de guantes para el frio sobre las
                # manos normales, siempre negra (ver base_color abajo). Los
                # guantes de portero son otra cosa: entrada 6246 bloques 2/3.
                ti = ndx_kit
            elif node_id == 0x70 and ndx_boot is not None:
                ti = ndx_boot
            else:
                ti = 0xFFFFFFFF
            # GS 2011 PS2 (dump 130952, ejemplo: jugador LOD 0 1232, g138-g156):
            # ABE=1 ALPHA=0x44 (src-over) y TEST ate=1 atst=GREATER aref=0 (descarta alfa 0).
            mat_by_key[key] = len(mats)
            color = ((0.05, 0.05, 0.05, 1.0) if (accesorios and node_id == 0x7B)
                     else (1.0, 1.0, 1.0, 1.0))
            mats.append(("n%04x_c%02d" % (node_id, cat), 0, 1, 1, 1, ti,
                         raw_flags & 0xFFFFFF, 0, node_id, cat, color))
        if sin_overlays and mats[mat_by_key[key]][5] == 0xFFFFFFFF:
            continue
        try:
            runs = ps2_triangle_runs(m, c, size)
        except Exception as e:
            raise ValueError("trozo %d: %s" % (ci, e))
        bones = chunk_bones(m, c)
        local = {}       # direccion -> indice global
        base_v = len(verts)
        base_i = len(indices)
        for run in runs:
            stats["runs"] += 1
            loc_idx = []
            for v in run:
                a = v["a"]
                if a in local:
                    loc_idx.append(local[a])
                    continue
                if v["p"] is None or v["n"] is None or v["t"] is None:
                    raise ValueError("trozo %d vertice %d sin datos" % (ci, a))
                g = v["g"]
                nb = g["nweights"] // 2 + 1 if g["nweights"] else 1
                if nb > 4 or len(g["slots"]) < nb:
                    raise ValueError("trozo %d vertice %d: %d pesos / %d slots" %
                                     (ci, a, nb, len(g["slots"])))
                if nb > 1 and v["w"]:
                    ws = [max(0, min(4096, int(x))) for x in v["w"][:nb]]
                else:
                    ws = [4096]
                sw = float(sum(ws))
                if sw <= 0:
                    raise ValueError("trozo %d vertice %d: pesos nulos" % (ci, a))
                loc = (v["p"][0] / 16.0, v["p"][1] / 16.0, v["p"][2] / 16.0)  # escala PS2 real (PES6 port vif_to_p6m: /16)
                nraw = (v["n"][0] / 32767.0, v["n"][1] / 32767.0, v["n"][2] / 32767.0)
                accp = [0.0, 0.0, 0.0]
                accn = [0.0, 0.0, 0.0]
                joints = [0, 0, 0, 0]
                weights = [0, 0, 0, 0]
                for k in range(nb):
                    sl = g["slots"][k]
                    if sl >= len(bones):
                        raise ValueError("trozo %d: slot %d >= %d" % (ci, sl, len(bones)))
                    ref = bones[sl]
                    if ref[0] == "t1":
                        marco = hueso = ref[1]
                    else:
                        marco, hueso = sk["t2_bone"][ref[1]]
                    M = sk["world"][marco]
                    pb = mat4_vec(M, loc)
                    nrm = mat3_rot(M, nraw)
                    wf = ws[k] / sw if nb > 1 else 1.0
                    for d in range(3):
                        accp[d] += wf * pb[d]
                        accn[d] += wf * nrm[d]
                    joints[k] = hueso
                    weights[k] = ws[k] if nb > 1 else 4096
                # normal: negar (convencion PSP; PS2 es la opuesta)
                nn = math.sqrt(accn[0] ** 2 + accn[1] ** 2 + accn[2] ** 2)
                if nn < 1e-9:
                    nout = (0.0, 1.0, 0.0)
                else:
                    nout = (-accn[0] / nn, -accn[1] / nn, -accn[2] / nn)
                u = v["t"][0] / 4096.0
                vv = v["t"][1] / 4096.0
                if node_id == 0x70:
                    u *= 2.0  # GS: botin escala U x2 sobre el atlas 256x256
                verts.append((accp[0], accp[1], accp[2],
                              int(round(nout[0] * 32767.0)),
                              int(round(nout[1] * 32767.0)),
                              int(round(nout[2] * 32767.0)), 0,
                              u, vv, 255, 255, 255, 255,
                              joints[0], joints[1], joints[2], joints[3],
                              weights[0], weights[1], weights[2], weights[3]))
                local[a] = len(verts) - 1
                loc_idx.append(local[a])
            # tiras -> triangulos con paridad local
            for k in range(2, len(loc_idx)):
                a, b, cc = loc_idx[k - 2], loc_idx[k - 1], loc_idx[k]
                if k % 2 == 1:
                    b, cc = cc, b
                if a == b or b == cc or a == cc:
                    stats["tris_deg"] += 1
                    continue
                pa, pb_, pc = verts[a][:3], verts[b][:3], verts[cc][:3]
                e1 = (pb_[0] - pa[0], pb_[1] - pa[1], pb_[2] - pa[2])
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
        ni = len(indices) - base_i
        if ni:
            sections.append((mat_by_key[key], base_i, ni, base_v, nv, 3, node_id, cat))
            stats["trozos"] += 1
            stats["vertices"] += nv
        else:
            # trozo sin geometria: quitar los vertices que se hubieran anadido
            del verts[base_v:]
            del indices[base_i:]
    if not indices:
        raise ValueError("entrada %d: sin geometria" % rid)

    xs = [v[0] for v in verts]
    ys = [v[1] for v in verts]
    zs = [v[2] for v in verts]
    mn = (min(xs), min(ys), min(zs))
    mx = (max(xs), max(ys), max(zs))
    kv = [
        ("formato", "P11M 1"),
        ("tipo", "jugador_cuerpo"),
        ("origen", "PES2011 PS2 0_text.afs (2011PS2)"),
        ("entrada", rid),
        ("bloque", "0 (LOD alto; bloque 1 LOD bajo no convertido)"),
        ("huesos", 19),
        ("padres", ",".join("-" if p is None else str(p) for p in sk["parents"])),
        ("nodos", ",".join("%#x" % x for x in node_ids)),
        ("vertices", len(verts)),
        ("indices", len(indices)),
        ("triangulos", len(indices) // 3),
        ("triangulos_degenerados_omitidos", stats["tris_deg"]),
        ("secciones", len(sections)),
        ("materiales", len(mats)),
        ("texturas", "skin=%s kit=%s boot=%s" % (
            "si" if ndx_skin is not None else "no",
            str(kit) if ndx_kit is not None else "no",
            "si" if ndx_boot is not None else "no")),
        ("chunks", len(chunks)),
        ("chunks_con_geometria", stats["trozos"]),
        ("escala_posicion", "/16 (PS2; igual que PES6 port vif_to_p6m; antes /32 daba el cuerpo estrecho)"),
        ("uv", "u,v raw/4096"),
        ("normales", "negadas (PS2 opuesta a PSP, medido en PES6; validar en PES 2011)"),
        ("pesos", "u16 relativos sin normalizar (12 bits originales; suma 4093..4096)"),
        ("tabla2", "slots t2: marco/padre de +0x18; L_m * T1[padre] = T1[marco] comprobado"),
        ("estado_material", "GS 130952: blend=1 ALPHA=0x44, atest_ref=1 (ATST GREATER, AREF 0)"),
        ("faltan", "LOD bajo y montaje en hueso 0x10 (pendiente de verificar contra el GS)"),
    ]
    skel_bytes = P.build_skel(sk["bones"])
    if datos is not None:
        datos.update(verts=verts, indices=indices, sections=sections, mats=mats,
                     texs=texs, sk=sk, bounds=(mn, mx), node_ids=node_ids,
                     info=dict(id=rid))
    blocks = [
        (P.T_GEOM, 1, P.build_geom(verts, indices, sections, vertex_format=1)),
        (P.T_MATL, 1, P.build_matl(mats)),
        (P.T_TEX, 1, P.build_tex(texs)),
        (P.T_SKEL, 1, skel_bytes),
        (P.T_BOUNDS, 1, P.build_bounds(mn, mx)),
        (P.T_META, 1, P.build_meta(kv)),
    ]
    raw = P.pack_p11m(blocks, flags=P.FLAG_SKIN)
    verificar_p11m(raw, verts, indices, sections, skel_bytes, mats, texs, (mn, mx))
    return raw, dict(id=rid, verts=len(verts), tris=len(indices) // 3,
                     sections=len(sections), mats=len(mats), deg=stats["tris_deg"],
                     tam=len(raw), bounds=(mn, mx), ntex=len(texs), verificado=True)


def exportar_glb(afs, rid, path, kit=None, piel=None, botin=None, sin_overlays=False):
    """Puente estándar: reconstruye desde PS2 y escribe un GLB 2.0 con skin, huesos,
    materiales y texturas embebidas (misma geometria VIF que el .p11m, sin pasar por
    el serializador P11M). Verifica el GLB releyendolo."""
    import io
    import json
    from PIL import Image
    datos = {}
    raw, info = convertir(afs, rid, kit=kit, piel=piel, botin=botin,
                          sin_overlays=sin_overlays, datos=datos)
    verts = datos["verts"]
    indices = datos["indices"]
    sections = datos["sections"]
    mats = datos["mats"]
    texs = datos["texs"]
    sk = datos["sk"]
    binb = bytearray()
    views = []
    accessors = []

    def add_view(data, target=None):
        while len(binb) % 4:
            binb.append(0)
        off = len(binb)
        binb.extend(data)
        v = {"buffer": 0, "byteOffset": off, "byteLength": len(data)}
        if target is not None:
            v["target"] = target
        views.append(v)
        return len(views) - 1

    def add_acc(data, comp, count, typ, target=None, mn=None, mx=None, norm=False):
        bv = add_view(data, target)
        a = {"bufferView": bv, "componentType": comp, "count": count, "type": typ}
        if norm:
            a["normalized"] = True
        if mn is not None:
            a["min"] = mn
            a["max"] = mx
        accessors.append(a)
        return len(accessors) - 1

    # texturas (mip 0 -> PNG)
    images = []
    textures = []
    for ti, tex in enumerate(texs):
        tid, w, h, _fmt, _var, mips = tex
        im = Image.frombytes("RGBA", (w, h), mips[0])
        bio = io.BytesIO()
        im.save(bio, format="PNG")
        bv = add_view(bio.getvalue())
        images.append({"bufferView": bv, "mimeType": "image/png",
                       "name": "tex_%04x" % tid})
        textures.append({"source": ti, "sampler": 0})

    # materiales
    gmats = []
    for m in mats:
        name, shader, blend, atest, cull, texi, flags, src_tex, slot, chunk, col = m
        pbr = {"baseColorFactor": list(col), "metallicFactor": 0.0, "roughnessFactor": 1.0}
        if texi != 0xFFFFFFFF and texi < len(textures):
            pbr["baseColorTexture"] = {"index": texi}
            pbr["baseColorFactor"] = [1.0, 1.0, 1.0, 1.0]
        gm = {"name": name, "pbrMetallicRoughness": pbr, "doubleSided": True}
        if blend:
            gm["alphaMode"] = "BLEND"
        gm["extras"] = {"flags": flags, "node": slot, "cat": chunk,
                        "src_tex": src_tex, "shader": shader}
        gmats.append(gm)

    # primitivas: una por seccion (sub-mesh) con su material
    prims = []
    prim_verts = 0
    prim_indices = 0
    for s in sections:
        mat_i, fi, ic, fv, vc, topo, node_id, cat = s
        if ic == 0 or vc == 0:
            continue
        vs = verts[fv:fv + vc]
        pos = bytearray()
        nrm = bytearray()
        uvs = bytearray()
        jnt = bytearray()
        wgt = bytearray()
        mn = [1e30, 1e30, 1e30]
        mx = [-1e30, -1e30, -1e30]
        for v in vs:
            p = (float(v[0]), float(v[1]), float(v[2]))
            pos += struct.pack("<3f", *p)
            for d in range(3):
                if p[d] < mn[d]:
                    mn[d] = p[d]
                if p[d] > mx[d]:
                    mx[d] = p[d]
            nx, ny, nz = v[3] / 32767.0, v[4] / 32767.0, v[5] / 32767.0
            nl = math.sqrt(nx * nx + ny * ny + nz * nz)
            if nl < 1e-9:
                nx, ny, nz = 0.0, 1.0, 0.0
            else:
                nx, ny, nz = nx / nl, ny / nl, nz / nl
            nrm += struct.pack("<3f", nx, ny, nz)
            uvs += struct.pack("<2f", float(v[7]), float(v[8]))
            jnt += struct.pack("<4B", *v[13:17])
            ws = [float(v[17]), float(v[18]), float(v[19]), float(v[20])]
            sw = sum(ws)
            if sw <= 0:
                ws = [1.0, 0.0, 0.0, 0.0]
            else:
                ws = [x / sw for x in ws]
            wgt += struct.pack("<4f", *ws)
        a_pos = add_acc(bytes(pos), 5126, vc, "VEC3", target=34962, mn=mn, mx=mx)
        a_nrm = add_acc(bytes(nrm), 5126, vc, "VEC3", target=34962)
        a_uv = add_acc(bytes(uvs), 5126, vc, "VEC2", target=34962)
        a_jnt = add_acc(bytes(jnt), 5121, vc, "VEC4", target=34962)
        a_wgt = add_acc(bytes(wgt), 5126, vc, "VEC4", target=34962)
        il = [indices[i] - fv for i in range(fi, fi + ic)]
        if vc <= 65535:
            idata = struct.pack("<%dH" % len(il), *il)
            a_idx = add_acc(idata, 5123, len(il), "SCALAR", target=34963)
        else:
            idata = struct.pack("<%dI" % len(il), *il)
            a_idx = add_acc(idata, 5125, len(il), "SCALAR", target=34963)
        prims.append({"attributes": {"POSITION": a_pos, "NORMAL": a_nrm,
                                     "TEXCOORD_0": a_uv, "JOINTS_0": a_jnt,
                                     "WEIGHTS_0": a_wgt},
                      "indices": a_idx, "material": mat_i, "mode": 4})
        prim_verts += vc
        prim_indices += ic

    # esqueleto (nodos 0..18) + nodo de malla (19)
    bones = sk["bones"]
    nb = len(bones)
    nodes = []
    children = [[] for _ in range(nb)]
    for i, b in enumerate(bones):
        name, parent, t, q, sc, inv = b
        if parent != 0xFFFFFFFF:
            children[parent].append(i)
    roots = []
    for i, b in enumerate(bones):
        name, parent, t, q, sc, inv = b
        n = {"name": name, "translation": list(t), "rotation": list(q)}
        if children[i]:
            n["children"] = children[i]
        nodes.append(n)
        if parent == 0xFFFFFFFF:
            roots.append(i)
    ibm = bytearray()
    for b in bones:
        ibm += struct.pack("<16f", *b[5])
    a_ibm = add_acc(bytes(ibm), 5126, nb, "MAT4")
    mesh_node = len(nodes)
    nodes.append({"name": "cuerpo_%d" % rid, "mesh": 0,
                  "skin": 0})
    roots.append(mesh_node)
    gltf = {
        "asset": {"version": "2.0", "generator": "PES2011-RECOMP-PSP jugador_ps2_a_p11m.py"},
        "scene": 0,
        "scenes": [{"nodes": roots}],
        "nodes": nodes,
        "skins": [{"name": "skeleton_b19", "joints": list(range(nb)),
                   "inverseBindMatrices": a_ibm, "skeleton": 0}],
        "meshes": [{"name": "cuerpo_%d" % rid, "primitives": prims}],
        "materials": gmats,
        "accessors": accessors,
        "bufferViews": views,
        "buffers": [{"byteLength": len(binb)}],
    }
    if textures:
        gltf["textures"] = textures
        gltf["images"] = images
        gltf["samplers"] = [{"magFilter": 9729, "minFilter": 9987,
                             "wrapS": 10497, "wrapT": 10497}]
    binb += b"\0" * ((4 - len(binb) % 4) % 4)
    gltf["buffers"][0]["byteLength"] = len(binb)
    js = json.dumps(gltf, separators=(",", ":")).encode("utf-8")
    while len(js) % 4:
        js += b" "
    total = 12 + 8 + len(js) + 8 + len(binb)
    with open(path, "wb") as f:
        f.write(struct.pack("<4sII", b"glTF", 2, total))
        f.write(struct.pack("<I4s", len(js), b"JSON"))
        f.write(js)
        f.write(struct.pack("<I4s", len(binb), b"BIN\0"))
        f.write(binb)
    # verificacion: releer el GLB y comprobar estructura, accessors y recuentos
    fb = open(path, "rb").read()
    magic, ver, flen = struct.unpack_from("<4sII", fb, 0)
    if magic != b"glTF" or ver != 2 or flen != len(fb):
        raise AssertionError("GLB cabecera invalida")
    jl, jt = struct.unpack_from("<I4s", fb, 12)
    if jt != b"JSON":
        raise AssertionError("GLB sin bloque JSON")
    gj = json.loads(fb[20:20 + jl].decode("utf-8"))
    bl, bt = struct.unpack_from("<I4s", fb, 20 + jl)
    if bt != b"BIN\0" or 28 + jl + bl != len(fb):
        raise AssertionError("GLB bloque BIN invalido")
    gbin = fb[28 + jl:28 + jl + bl]
    for bv in gj["bufferViews"]:
        if bv["byteOffset"] + bv["byteLength"] > len(gbin):
            raise AssertionError("GLB bufferView fuera de rango")
    for ac in gj["accessors"]:
        if "bufferView" not in ac:
            continue
        bv = gj["bufferViews"][ac["bufferView"]]
        comp = {5120: 1, 5121: 1, 5122: 2, 5123: 2, 5125: 4, 5126: 4}[ac["componentType"]]
        ncomp = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}[ac["type"]]
        if ac["count"] * comp * ncomp > bv["byteLength"]:
            raise AssertionError("GLB accessor %d excede bufferView" % gj["accessors"].index(ac))
    if len(gj["meshes"][0]["primitives"]) != len(prims):
        raise AssertionError("GLB primitivas distintas")
    if sum(gj["accessors"][p["attributes"]["POSITION"]]["count"]
           for p in gj["meshes"][0]["primitives"]) != prim_verts:
        raise AssertionError("GLB vertices no coinciden")
    if sum(gj["accessors"][p["indices"]]["count"]
           for p in gj["meshes"][0]["primitives"]) != prim_indices:
        raise AssertionError("GLB indices no coinciden")

    def _acc_bytes(ai):
        ac = gj["accessors"][ai]
        bv = gj["bufferViews"][ac["bufferView"]]
        off = bv.get("byteOffset", 0) + ac.get("byteOffset", 0)
        return ac, gbin[off:off + bv["byteLength"]]

    # skinning: matrices de nodo (TRS) * inverseBind = I; pesos suman 1; joints<19
    wm = {}

    def _local_mat(n):
        t = n.get("translation", [0.0, 0.0, 0.0])
        x, y, z, w = n.get("rotation", [0.0, 0.0, 0.0, 1.0])
        R = [1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w),
             2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w),
             2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]
        return [R[0], R[1], R[2], t[0], R[3], R[4], R[5], t[1],
                R[6], R[7], R[8], t[2], 0.0, 0.0, 0.0, 1.0]

    def _world(ni, parent):
        M = _local_mat(gj["nodes"][ni])
        W = M if parent is None else mat4_mul(wm[parent], M)
        wm[ni] = W
        for ch in gj["nodes"][ni].get("children", []):
            _world(ch, ni)

    for r in gj["scenes"][0]["nodes"]:
        _world(r, None)
    jnts = gj["skins"][0]["joints"]
    ac, ibm_bytes = _acc_bytes(gj["skins"][0]["inverseBindMatrices"])
    rig_err = 0.0
    for ji, node_i in enumerate(jnts):
        vals = struct.unpack_from("<16f", ibm_bytes, ji * 64)
        ibm = [vals[c * 4 + r] for r in range(4) for c in range(4)]
        prod = mat4_mul(wm[node_i], ibm)
        for r in range(4):
            for c in range(4):
                e = abs(prod[r * 4 + c] - (1.0 if r == c else 0.0))
                rig_err = max(rig_err, e)
    if rig_err > 1e-3:
        raise AssertionError("GLB skin: max |world*IBM - I| = %.6f" % rig_err)
    for p in gj["meshes"][0]["primitives"]:
        ac_p, pb = _acc_bytes(p["attributes"]["POSITION"])
        ac_j, jb = _acc_bytes(p["attributes"]["JOINTS_0"])
        ac_w, wb = _acc_bytes(p["attributes"]["WEIGHTS_0"])
        for i in range(ac_j["count"]):
            j4 = jb[i * 4:i * 4 + 4]
            if any(j >= nb for j in j4):
                raise AssertionError("GLB joint >= %d" % nb)
            w4 = struct.unpack_from("<4f", wb, i * 16)
            if abs(sum(w4) - 1.0) > 1e-4:
                raise AssertionError("GLB pesos no normalizados")
        for i in range(ac_p["count"]):
            xyz = struct.unpack_from("<3f", pb, i * 12)
            if not all(math.isfinite(x) for x in xyz):
                raise AssertionError("GLB posicion no finita")
        ac_i, ib = _acc_bytes(p["indices"])
        if ac_i["componentType"] == 5123:
            iv = struct.unpack_from("<%dH" % ac_i["count"], ib, 0)
        else:
            iv = struct.unpack_from("<%dI" % ac_i["count"], ib, 0)
        if iv and max(iv) >= ac_p["count"]:
            raise AssertionError("GLB indice fuera de rango")
    print("GLB -> %s: %d B, nodos=%d, huesos=%d, primitivas=%d, materiales=%d, "
          "texturas=%d, v=%d, tri=%d, skin_err=%.1e (verificado)" % (
              path, len(fb), len(gj["nodes"]), nb, len(prims), len(gmats),
              len(textures), prim_verts, prim_indices // 3, rig_err))
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("afs", nargs="?", help="0_text.afs de PES 2011 PS2 (2011PS2)")
    ap.add_argument("id", nargs="?", help="ID de entrada del cuerpo (1185..1335)")
    ap.add_argument("salida", nargs="?", help="salida .p11m")
    ap.add_argument("--lista", action="store_true", help="lista los cuerpos reales del AFS")
    ap.add_argument("--todos", metavar="DIR", help="convierte los cuerpos reales a DIR/<ID>.p11m")
    ap.add_argument("--resumen", action="store_true", help="imprime una linea por cuerpo")
    ap.add_argument("--kit", type=int, metavar="ID", help="entrada K de kit a incrustar (p. ej. 6685)")
    ap.add_argument("--piel", type=int, metavar="TONO", help="tono de piel 0..11 (entrada 6383)")
    ap.add_argument("--botin", metavar="PNG", help="PNG 256x256 del botin simple a incrustar")
    ap.add_argument("--ocultar", action="append", default=[], metavar="NODO:CATS",
                    help="oculta trozos por (nodo, categoria), p.ej. --ocultar 0x65:3,4,9 "
                         "--ocultar 0x68:9 (variantes de piel/medias que atraviesan el kit)")
    ap.add_argument("--sin-overlays", action="store_true",
                    help="omite trozos sin textura (impresiones/overlays dinamicos) solo para previa")
    ap.add_argument("--accesorios", action="store_true",
                    help="incluye accesorios 0x71/0x6C (polaina, muñequeras, cintas, brazalete) con textura de kit y guantes para el frio 0x7B c01/c31 negros (solo jugadores de campo; el portero usa entrada 6246 bloques 2/3 y no carga estos); sin --ocultar se dibujan todos")
    ap.add_argument("--vif", action="store_true",
                    help="inspecciona la cadena VIF del modelo (no convierte)")
    ap.add_argument("--chunk", type=lambda x: int(x, 0), default=None,
                    help="con --vif: limita a un trozo")
    ap.add_argument("--vif-detalle", action="store_true",
                    help="con --vif: lista cada UNPACK VIF del trozo")
    ap.add_argument("--vif-hex", metavar="ARCHIVO", default=None,
                    help="con --vif: escribe hex dump VIF (ARCHIVO o - para stdout)")
    ap.add_argument("--hex-limit", type=lambda x: int(x, 0), default=None,
                    help="con --vif-hex: limita bytes por trozo")
    ap.add_argument("--obj", metavar="ARCHIVO", default=None,
                    help="exporta la geometria reconstruida a OBJ (no escribe P11M si no hay SALIDA)")
    ap.add_argument("--glb", metavar="ARCHIVO", default=None,
                    help="exporta puente estandar GLB 2.0 con skin/huesos/texturas (en vez de P11M si no hay SALIDA)")
    a = ap.parse_args()
    if not a.afs:
        ap.error("hace falta 0_text.afs")
    afs = Afs(a.afs)
    if a.vif or a.vif_hex or a.vif_detalle:
        if not a.id:
            ap.error("--vif necesita el ID de la entrada")
        return inspeccionar_vif_modelo(afs, int(a.id), chunk=a.chunk, detalle=a.vif_detalle,
                                       hex_path=a.vif_hex, hex_limit=a.hex_limit)
    if a.obj:
        if not a.id:
            ap.error("--obj necesita el ID de la entrada")
        exportar_obj_modelo(afs, int(a.id), a.obj)
        if not a.salida:
            return 0
    if a.glb:
        if not a.id:
            ap.error("--glb necesita el ID de la entrada")
        exportar_glb(afs, int(a.id), a.glb, kit=a.kit, piel=a.piel, botin=a.botin,
                     sin_overlays=a.sin_overlays)
        if not a.salida:
            return 0
    if a.lista:
        ids = body_ids(afs)
        print("%d cuerpos reales: %s" % (len(ids), " ".join(map(str, ids))))
        return 0
    if a.todos:
        os.makedirs(a.todos, exist_ok=True)
        errores = 0
        tot = 0
        ids = body_ids(afs)
        for rid in ids:
            try:
                raw, info = convertir(afs, rid, kit=a.kit, piel=a.piel, botin=a.botin,
                                      sin_overlays=a.sin_overlays,
                                      ocultar=parse_ocultar(a.ocultar),
                                      accesorios=a.accesorios)
                ruta = os.path.join(a.todos, "%d.p11m" % rid)
                escribir_p11m(ruta, raw)
                m = P.read_p11m(ruta)
                errs, _r = P.validate(m)
                if errs:
                    raise ValueError("validacion: " + "; ".join(errs))
                tot += info["tam"]
                if a.resumen:
                    print("%d: %d v %d t %d sec %d mat %d B deg=%d" % (
                        rid, info["verts"], info["tris"], info["sections"],
                        info["mats"], info["tam"], info["deg"]))
            except Exception as e:
                errores += 1
                print("ERROR %d: %s" % (rid, e), file=sys.stderr)
        print("%d cuerpos, %d errores, %.1f MB" % (len(ids) - errores, errores, tot / 1048576.0))
        return 1 if errores else 0
    if not a.id or not a.salida:
        ap.error("hacen falta ID y SALIDA (o --lista / --todos DIR)")
    raw, info = convertir(afs, int(a.id), kit=a.kit, piel=a.piel, botin=a.botin,
                          sin_overlays=a.sin_overlays,
                          ocultar=parse_ocultar(a.ocultar),
                          accesorios=a.accesorios)
    escribir_p11m(a.salida, raw)
    print("ID %d -> %s: %d verts, %d tris, %d secs, %d mats, %d tex, %d B"
          " (degenerados omitidos %d, verificado=%s)" % (
              info["id"], a.salida, info["verts"], info["tris"], info["sections"],
              info["mats"], info["ntex"], info["tam"], info["deg"],
              info.get("verificado", False)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
