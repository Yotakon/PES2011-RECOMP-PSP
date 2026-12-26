#!/usr/bin/env python3
"""Convierte un estadio de PES 2011 PS2 (`0_text.afs` release 2011PS2) a `.p11m`.

Uso:
  estadio_ps2_a_p11m.py 0_text.afs ENTRADA SALIDA.p11m [--aux-entries 9817,9818,8907] [--strict]
  estadio_ps2_a_p11m.py 0_text.afs ENTRADA SALIDA.p11m --tex-de DIR_TEX
  estadio_ps2_a_p11m.py 0_text.afs --lista
  estadio_ps2_a_p11m.py 0_text.afs --todos DIR [--resumen] [--strict] [--tex-de DIR_TEX]
  estadio_ps2_a_p11m.py --help

Estructura medida (ver PES-PSP/kitserver11/docs/mapa_0text_ps2.md y
PES-PSP/estadios/README.md):
  - Grupos de 9 entradas desde 8914: entrada principal + 8 auxiliares.
  - La entrada principal es un contenedor de 8 bloques (cabecera 0x20 de la entrada
    AFS + contenedor {n, 8, offsets}); el bloque 2 (indice 2) lleva la geometria y los
    demas bloques pueden llevar texturas (contenedores de slots con magic
    0x29857294). Bloques 0,1,5,6,7 = texturas; 3,4 = datos.
  - Geometria: contenedor `{n, 8, offsets}` de ranuras; cada ranura empieza con
    03 00 FF FF 08 00 00 00 80 00 00 00; +0x18 = lista de IDs de textura (n en
    +0x38), +0x24 = primer trozo, +0x20 = numero de trozos.
  - Trozo PS2: +0x00 tamano, +0x34 indice de textura, +0x40 flags crudos (byte +0x43
    = categoria); cadena VIF1 desde +0xB0 con posicion V3-32 (int32, 4096 = 1,0),
    normal V3-16, UV V2-16 (4096 = 1,0), V1-16 (punteros por vertice a la tabla V4-8
    de colores RGBA; STMASK 0x20 ocupa 8 B, no 20), V4-8 (tabla de colores por
    direccion addr+i), V1-32 auxiliar en addr 0 (1..5, sin interpretar) e indices
    V4-16 (u16 = direccion de vertice, bit 15 = ADC: 1 = no dibuja el triangulo).
  - Triangulos: regla GS/PES6 comprobada en PES6: para j>=2 con ADC(j)==0 se forma
    (idx[j-2], idx[j-1], idx[j]) y se invierte el giro si j es impar; se descartan
    degenerados y los que tocan vertices sin posicion/UV. Paridad de la tira = la del
    GS de PS2.
  - Ejes: (x, -y, z), escala /4096 (coincide con la caja de PSP: 8923 == 8885).
  - Texturas PS2 (cabecera 0x40): +0x00 magic 0x29857294, +0x08 tamano, +0x0C ID,
    +0x10 fmt, +0x14 u16 ancho, +0x16 u16 alto. 8 bits (fmt & 0x400): paleta RGBA8
    de 256 en +0x80 (reordenada por grupos de 32: bloques 8-15 y 16-23 intercambiados),
    indices lineales en +0x480; alfa 0x80 = opaco -> x2. 4 bits: paleta de 16 en +0x40,
    nibbles lineales en +0x80 (nibble bajo primero), alfa x2.
  - Entradas auxiliares de texturas por defecto: 9817,9818 (0x2748 y 0x2745), como las
    auxiliares de PSP (8837/8838/9038/9039), y 8907 (compartidas 0x2af8..0x2b03; su slot
    0x2afb es un marcador con tamano 128 que no se referencia ni decodifica). Las
    texturas auxiliares se decodifican de forma perezosa solo para los IDs pedidos.
  - Color de vertice: RGBA8 por vertice = tabla V4-8[puntero V1-16], canales x2
    (PS2 0x80 = 1,0/opaco); si algun vertice del trozo tiene alfa PS2 < 0x80 se marca
    el material con blend=1 (capas translucidas/sombras). Normales: V3-16 del VIF
    (ejes (x,-y,z), /32767) en GEOM vfmt 2 (`<3f4h2f4B`, 32 B: pos, normal i16x4, uv,
    rgba); los VIF reales pueden traer alguna normal (0,0,0) y se conserva tal cual.
  - Las 8 entradas auxiliares de cada grupo (cesped y gradas) no se incluyen en este
    hito: referencian texturas ausentes en `0_text.afs` (p. ej. 0x2774..0x2778,
    0x27d8..0x27da, 0x283c..0x2869) y quedan pendientes de resolver.

Salida: `.p11m` con GEOM/MATL/TEX/BOUNDS/META (docs/p11m-formato.md). `--strict` falla
si queda algun ID de textura sin resolver. El escritor (Etapa 4) usa la misma
reconstruccion que `--obj` y valida el binario generado contra ella (`verificar_p11m`:
GEOM/secciones/indices/vertices/BOUNDS y `p11m.validate`); despues relee el archivo.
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
from estadio_a_p11m import make_mips  # noqa: E402

SIG = b"\x03\x00\xff\xff\x08\x00\x00\x00\x80\x00\x00\x00"
TEX_MAGIC = 0x29857294
AUX_DEFAULT = "9817,9818,8907"


# ------------------------------------------------------------------ AFS

class Afs:
    """Lector del AFS de PES 2011 PS2 (cabecera de 8 B + tabla n*(offset,size))."""

    def __init__(self, path):
        self.f = open(path, "rb")
        h = self.f.read(8)
        if len(h) < 8:
            raise ValueError("AFS demasiado corto")
        self.n = struct.unpack_from("<I", h, 4)[0]
        t = struct.unpack("<%dI" % (2 * self.n), self.f.read(8 * self.n))
        self.ent = [(t[2 * i], t[2 * i + 1]) for i in range(self.n)]

    def raw(self, i):
        o, s = self.ent[i]
        self.f.seek(o)
        return self.f.read(s)

    def cab(self, i):
        o, s = self.ent[i]
        self.f.seek(o)
        return self.f.read(4)


def stadium_ids(afs):
    """Entradas principales de estadio: >150 KB, 00060000, seguidas de dos pequenas."""
    out = []
    for i in range(8700, min(afs.n - 9, 10000)):
        if (afs.ent[i][1] > 150000 and afs.cab(i) == b"\x00\x06\x00\x00"
                and afs.ent[i + 1][1] < 15000 and afs.ent[i + 2][1] < 15000
                and afs.cab(i + 1) == b"\x00\x06\x00\x00"
                and afs.cab(i + 2) == b"\x00\x06\x00\x00"):
            out.append(i)
    return out


def entry_payload(ent):
    """Cuerpo de una entrada AFS: 32 B de cabecera + zlib (flag=1) o crudo."""
    if len(ent) < 32 or ent[:2] != b"\x00\x06":
        raise ValueError("entrada sin cabecera 0006")
    comp = struct.unpack_from("<I", ent, 4)[0]
    if ent[2] == 1:
        return zlib.decompress(ent[32:32 + comp])
    return ent[32:32 + comp]


def container_slots(data):
    """Slots de un contenedor {u32 n, u32 8, u32 offsets[n]}; lista de bytes."""
    if len(data) < 8:
        return []
    n = struct.unpack_from("<I", data, 0)[0]
    if n == 0 or n > 512 or 8 + 4 * n > len(data):
        return []
    offs = struct.unpack_from("<%dI" % n, data, 8)
    return [data[o:] for o in offs if o]


def block_payload(b):
    """Datos de un bloque 00 06 (cabecera 0x20 + zlib si flag=1)."""
    if len(b) < 32 or b[:2] != b"\x00\x06":
        raise ValueError("bloque sin cabecera 0006")
    comp = struct.unpack_from("<I", b, 4)[0]
    if b[2] == 1:
        return zlib.decompress(b[32:32 + comp])
    return b[32:32 + comp]


# ------------------------------------------------------------------ texturas PS2

def _paleta_ps2_8(t):
    raw = t[0x80:0x480]
    out = bytearray()
    for g in range(0, 256, 32):
        for i in range(32):
            j = i + 8 if 8 <= i < 16 else i - 8 if 16 <= i < 24 else i
            r, gg, b, a = raw[(g + j) * 4:(g + j) * 4 + 4]
            out += bytes((r, gg, b, min(255, a * 2)))
    return bytes(out)


def tex_slot_info(t):
    """(id, w, h, fmt, stored) si el slot es una textura PS2 valida."""
    if len(t) < 0x40 or struct.unpack_from("<I", t, 0)[0] != TEX_MAGIC:
        return None
    stored, ident = struct.unpack_from("<II", t, 8)
    fmt = struct.unpack_from("<I", t, 0x10)[0]
    w, h = struct.unpack_from("<HH", t, 0x14)
    return ident, w, h, fmt, stored


def decode_ps2_texture(t):
    """Textura PS2 (0x29857294) -> (w, h, rgba_bytes, descripcion)."""
    info = tex_slot_info(t)
    if not info:
        raise ValueError("textura PS2 sin magic 0x29857294")
    ident, w, h, fmt, stored = info
    if w == 0 or h == 0 or w & (w - 1) or h & (h - 1):
        raise ValueError("textura %#x: tamano no potencia de dos %dx%d" % (ident, w, h))
    if len(t) < stored:
        raise ValueError("textura %#x: truncada (%d < %d)" % (ident, len(t), stored))
    if fmt & 0x400:   # 8 bits/indice, paleta de 256
        esperado = 0x480 + w * h
        if stored != esperado:
            raise ValueError("textura %#x: 8 bits con tamano %d != %d" % (ident, stored, esperado))
        pal = _paleta_ps2_8(t)
        idx = t[0x480:0x480 + w * h]
        rgba = bytearray(w * h * 4)
        for i, v in enumerate(idx):
            rgba[4 * i:4 * i + 4] = pal[4 * v:4 * v + 4]
        return w, h, bytes(rgba), "8b"
    else:             # 4 bits/indice, paleta de 16
        esperado = 0x80 + w * h // 2
        if stored != esperado:
            raise ValueError("textura %#x: 4 bits con tamano %d != %d" % (ident, stored, esperado))
        pal = bytearray()
        for i in range(16):
            r, gg, b, a = t[0x40 + 4 * i:0x44 + 4 * i]
            pal += bytes((r, gg, b, min(255, a * 2)))
        raw = t[0x80:0x80 + w * h // 2]
        rgba = bytearray(w * h * 4)
        k = 0
        for v in raw:
            for ix in (v & 15, v >> 4):
                if k >= w * h:
                    break
                rgba[4 * k:4 * k + 4] = pal[4 * ix:4 * ix + 4]
                k += 1
        return w, h, bytes(rgba), "4b"


# ------------------------------------------------------------------ geometria PS2

def vif_walk(m, p, end):
    """Cadena VIF1 -> (addr, vn, bits, n, usn, datos). Misma lectura que ps2_a_obj.py."""
    out = []
    while p + 4 <= end:
        w = struct.unpack_from("<I", m, p)[0]
        cmd, num, imm = (w >> 24) & 0x7F, (w >> 16) & 0xFF, w & 0xFFFF
        if cmd >= 0x60:
            vn, bits = ((cmd >> 2) & 3) + 1, (32, 16, 8, 5)[cmd & 3]
            sz = ((bits * vn * (num or 256) + 31) // 32) * 4
            out.append((imm & 0x3FF, vn, bits, num, (imm >> 14) & 1, m[p + 4:p + 4 + sz]))
            p += 4 + sz
        elif cmd == 0x20:              # STMASK: cmd + mascara (8 B, no 20)
            p += 8
        elif cmd in (0x30, 0x31):      # STROW/STCOL: cmd + 4 palabras
            p += 20
        elif cmd == 0x4A:              # MPG: cmd + num*8 B
            p += 4 + (num or 256) * 8
        elif cmd in (0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
                     0x10, 0x11, 0x13, 0x14, 0x15, 0x17):
            p += 4
        else:
            break
    return out


def parse_slice(m, c, s):
    """(pos, nor, uv, idx, vcol) de un trozo PS2.

    pos/nor/uv van indexados por direccion VIF (pos: 4+4i, nor: pos+1, uv: pos+3);
    idx = [(direccion_vertice, adc), ...]. vcol = {direccion_pos: RGBA8} leido de la
    tabla V4-8 (addr+i) mediante los punteros V1-16 en orden de V3-32, con la escala
    PS2 x2 en cada canal (0x80 = opaco/blanco, 0xFF = opaco en RGBA8).
    """
    ops = vif_walk(m, c + 0xB0, c + s)
    pos, nor, uv, idx = {}, {}, {}, []
    colors_raw, vptrs, vorder = {}, [], []
    ini_idx = None
    for addr, vn, bits, n, usn, data in ops:
        if addr == 0 and (vn, bits, n) == (4, 16, 2):
            ini_idx = struct.unpack_from("<4H", data, 8)[2]
            break
    if ini_idx is None:
        raise ValueError("trozo sin cabecera VIF (addr 0)")
    for addr, vn, bits, n, usn, data in ops:
        if (vn, bits) == (3, 32) and addr >= 4 and n >= 1:
            for i in range(n):
                k = addr + 4 * i
                pos[k] = struct.unpack_from("<3i", data, 12 * i)
                vorder.append(k)
        elif (vn, bits) == (3, 16) and addr >= 4 and n >= 1:
            for i in range(n):
                nor[addr + 4 * i] = struct.unpack_from("<3h", data, 6 * i)
        elif (vn, bits) == (2, 16) and addr >= 4 and n >= 1:
            for i in range(n):
                uv[addr + 4 * i] = struct.unpack_from("<2H", data, 4 * i)
        elif (vn, bits) == (1, 16) and n >= 1:
            for i in range(n):
                vptrs.append(struct.unpack_from("<H", data, 2 * i)[0])
        elif (vn, bits) == (4, 8) and n > 0:
            for i in range(n):
                colors_raw[addr + i] = struct.unpack_from("<4B", data, 4 * i)
        elif (vn, bits) == (4, 16) and addr >= ini_idx and usn == 1 and addr != 0:
            for i in range(n):
                for x in struct.unpack_from("<4H", data, 8 * i):
                    idx.append((x & 0x7FFF, x >> 15))
    vcol = {}
    if vptrs or vorder:
        if len(vptrs) != len(vorder):
            raise ValueError("trozo: %d punteros V1-16 != %d vertices V3-32" % (
                len(vptrs), len(vorder)))
        for k, p in zip(vorder, vptrs):
            col = colors_raw.get(p)
            if col is None:
                raise ValueError("trozo: vertice %d apunta a color %#x inexistente" % (k, p))
            vcol[k] = tuple(min(255, ch * 2) for ch in col)
    return pos, nor, uv, idx, vcol


def triangulos(idx):
    """Triangulos de una tira PS2 con el bit ADC (regla GS, ver docstring).

    Para j>=2 con ADC=0: (idx[j-2], idx[j-1], idx[j]); giro invertido si j es impar.
    """
    tris = []
    for j in range(2, len(idx)):
        if idx[j][1]:
            continue
        a, b, c = idx[j - 2][0], idx[j - 1][0], idx[j][0]
        if j % 2 == 1:
            b, c = c, b
        tris.append((a, b, c))
    return tris


def modelos(geom):
    """Ranuras de geometria: {indice: bytes_modelo} a partir de los offsets de sig."""
    pos = []
    p = 0
    while True:
        p = geom.find(SIG, p)
        if p < 0:
            break
        pos.append(p)
        p += 4
    pos.append(len(geom))
    return {k: geom[pos[k]:pos[k + 1]] for k in range(len(pos) - 1)}


def parse_model(m, slot_idx, metas):
    """Geometria de una ranura -> verts, indices, secciones y omisiones."""
    if len(m) < 0x40 or m[:12] != SIG:
        return None
    ntex = struct.unpack_from("<I", m, 0x38)[0]
    toff = struct.unpack_from("<I", m, 0x18)[0]
    if ntex > 64 or toff + 4 * ntex > len(m):
        raise ValueError("ranura %d: lista de texturas invalida" % slot_idx)
    tids = list(struct.unpack_from("<%dI" % ntex, m, toff))
    c = struct.unpack_from("<I", m, 0x24)[0]
    verts, indices, secs = [], [], []
    ci = 0
    while c + 0xB0 <= len(m):
        s = struct.unpack_from("<I", m, c)[0]
        if s == 0 or c + s > len(m):
            break
        try:
            tex_i = struct.unpack_from("<I", m, c + 0x34)[0]
            flags = struct.unpack_from("<I", m, c + 0x40)[0]
            pos, nor, uv, idx, vcol = parse_slice(m, c, s)
        except Exception as e:
            metas.append(("omitido", "slot%d trozo%d: %s" % (slot_idx, ci, e)))
            c += s
            ci += 1
            continue
        if not pos or not idx:
            metas.append(("omitido", "slot%d trozo%d sin geometria" % (slot_idx, ci)))
            c += s
            ci += 1
            continue
        keys = sorted(pos)
        base_v = len(verts)
        base_i = len(indices)
        local = {}
        for i, k in enumerate(keys):
            local[k] = base_v + i
            px, py, pz = pos[k]
            if (k + 3) in uv:
                u, v = uv[k + 3]
            else:
                u = v = 0
                metas.append(("omitido", "slot%d trozo%d vert %d sin UV" % (slot_idx, ci, k)))
            col = vcol.get(k)
            if col is None:
                col = (255, 255, 255, 255)
                metas.append(("omitido", "slot%d trozo%d vert %d sin color" % (slot_idx, ci, k)))
            verts.append((px / 4096.0, -py / 4096.0, pz / 4096.0,
                          u / 4096.0, v / 4096.0, col[0], col[1], col[2], col[3]))
        ntri = 0
        hue = 0
        for a, b, cc in triangulos(idx):
            if a == b or b == cc or a == cc:
                continue
            if a not in local or b not in local or cc not in local:
                hue += 1
                continue
            if (a + 3) not in uv or (b + 3) not in uv or (cc + 3) not in uv:
                hue += 1
                continue
            indices.extend((local[a], local[b], local[cc]))
            ntri += 1
        if hue:
            metas.append(("huerfanos", "slot%d trozo%d: %d triangulos sin vertice/UV"
                          % (slot_idx, ci, hue)))
        if not ntri:
            metas.append(("omitido", "slot%d trozo%d sin triangulos" % (slot_idx, ci)))
            del verts[base_v:]
            c += s
            ci += 1
            continue
        if tex_i >= len(tids):
            raise ValueError("ranura %d trozo %d: tex_i %d >= %d" % (slot_idx, ci, tex_i, len(tids)))
        secs.append({"mat_key": (tids[tex_i], flags), "first_i": base_i,
                     "count_i": len(indices) - base_i, "first_v": base_v,
                     "count_v": len(keys), "slot": slot_idx, "chunk": ci,
                     "tex_id": tids[tex_i], "flags": flags})
        c += s
        ci += 1
    return tids, verts, indices, secs


# ------------------------------------------------------------------ inspeccion VIF (Etapa 2)

def hexdump(data, base=0, width=16, limit=None):
    """Hex dump: offset hex, 16 bytes por fila y columna ASCII."""
    if limit is not None and limit >= 0:
        data = data[:limit]
    lines = []
    for i in range(0, len(data), width):
        row = data[i:i + width]
        hx = " ".join("%02x" % b for b in row)
        asc = "".join(chr(b) if 32 <= b < 127 else "." for b in row)
        lines.append("%08x  %-*s  |%s|" % (base + i, width * 3 - 1, hx, asc))
    return "\n".join(lines)


def vif_clase(addr, vn, bits, n, usn, data):
    """Clasifica un UNPACK VIF1 segun el formato medido del estadio PS2."""
    if addr == 0 and (vn, bits, n) == (4, 16, 2):
        return "grupo"
    if (vn, bits) == (3, 32):
        return "pos"
    if (vn, bits) == (3, 16):
        return "normal"
    if (vn, bits) == (2, 16):
        return "uv"
    if (vn, bits) == (1, 16):
        return "color_idx"
    if (vn, bits) == (1, 32) and addr == 0:
        return "aux32_TODO_VERIFICAR"
    if (vn, bits) == (4, 8):
        return "luz"
    if (vn, bits) == (4, 16) and usn == 1 and addr != 0:
        return "indices"
    return "otro_TODO_VERIFICAR"


def vif_resumen_slot(m, slot_idx):
    """Resumen de un modelo de ranura: texturas, trozos, paquetes VIF y submeshes."""
    out = dict(slot=slot_idx, len=len(m), texs=[], chunks=[], ok=False,
               packets={}, verts=0, tris=0, npos=0, nnor=0, nuv=0, nidx=0, ntri=0,
               deg=0, err=None, tids=[])
    if len(m) < 0x40 or m[:12] != SIG:
        out["err"] = "ranura sin cabecera 03 00 FF FF"
        return out
    out["ok"] = True
    ntex = struct.unpack_from("<I", m, 0x38)[0]
    toff = struct.unpack_from("<I", m, 0x18)[0]
    if ntex > 64 or toff + 4 * ntex > len(m):
        out["err"] = "lista de texturas invalida (n=%d off=%#x)" % (ntex, toff)
    else:
        out["tids"] = list(struct.unpack_from("<%dI" % ntex, m, toff))
    c = struct.unpack_from("<I", m, 0x24)[0]
    ci = 0
    while c + 0xB0 <= len(m):
        s = struct.unpack_from("<I", m, c)[0]
        if s == 0 or c + s > len(m):
            break
        tex_i = struct.unpack_from("<I", m, c + 0x34)[0]
        flags = struct.unpack_from("<I", m, c + 0x40)[0]
        vif_off = c + 0xB0
        vif_len = s - 0xB0
        ch = dict(slot=slot_idx, chunk=ci, off=c, size=s, vif_off=vif_off,
                  vif_len=vif_len, tex_i=tex_i, flags=flags,
                  tid=(out["tids"][tex_i] if tex_i < len(out["tids"]) else None),
                  packets={}, npos=0, nnor=0, nuv=0, nidx=0, ntri=0, deg=0,
                  vpos=0, vnor=0, vuv=0, err=None)
        try:
            ops = vif_walk(m, vif_off, c + s)
            for addr, vn, bits, n, usn, data in ops:
                cl = vif_clase(addr, vn, bits, n, usn, data)
                ch["packets"][cl] = ch["packets"].get(cl, 0) + 1
                out["packets"][cl] = out["packets"].get(cl, 0) + 1
            pos, nor, uv, idx, _vcol = parse_slice(m, c, s)
            tri = triangulos(idx)
            deg = 0
            good = 0
            for a, b, cc in tri:
                if a == b or b == cc or a == cc:
                    deg += 1
                    continue
                if a not in pos or b not in pos or cc not in pos:
                    continue
                if (a + 3) not in uv or (b + 3) not in uv or (cc + 3) not in uv:
                    continue
                good += 1
            ch["npos"], ch["nnor"], ch["nuv"], ch["nidx"] = len(pos), len(nor), len(uv), len(idx)
            ch["ntri"], ch["deg"] = good, deg
            out["npos"] += len(pos); out["nnor"] += len(nor); out["nuv"] += len(uv)
            out["nidx"] += len(idx); out["ntri"] += good; out["deg"] += deg
            out["verts"] += len(pos)
            out["tris"] += good
        except Exception as e:
            ch["err"] = str(e)
        out["chunks"].append(ch)
        c += s
        ci += 1
    return out


def inspeccionar_vif(afs, rid, slot=None, chunk=None, detalle=False, hex_path=None,
                     hex_limit=None):
    """Resumen/hex dump de los VIF de un estadio (Etapa 2), sin convertirlo a P11M."""
    fuente = Fuente(afs, [])
    bloques = fuente.main_blocks(rid)
    gidx = next((bi for bi, p in bloques if p.find(SIG) >= 0), None)
    if gidx is None:
        raise ValueError("bloque de geometria 03 00 FF FF no encontrado")
    geom = next(p for bi, p in bloques if bi == gidx)
    modelos_slots = modelos(geom)
    print("estadio %d: bloques=%d geom_bloque=%d slots=%d" % (
        rid, len(bloques), gidx, len(modelos_slots)))
    for bi, p in bloques:
        print("  bloque %d: %d B%s" % (bi, len(p), " (geometria)" if bi == gidx else ""))
    total = dict(chunks=0, vif=0, verts=0, tris=0, npos=0, nnor=0, nuv=0, nidx=0, deg=0)
    pkt_total = {}
    hex_out = [] if hex_path is not None else None
    for k, m in sorted(modelos_slots.items()):
        if slot is not None and k != slot:
            continue
        r = vif_resumen_slot(m, k)
        print("  slot %d: %d B, %d texturas%s, %d trozos, %d B VIF,"
              " pos=%d nor=%d uv=%d idx=%d tris=%d deg=%d" % (
                  k, r["len"], len(r.get("tids", [])),
                  (" [%s]" % ",".join("%#x" % x for x in r["tids"])) if r.get("tids") else "",
                  len(r["chunks"]), sum(c["vif_len"] for c in r["chunks"]),
                  r["npos"], r["nnor"], r["nuv"], r["nidx"], r["ntri"], r["deg"]))
        if r["err"]:
            print("    ERROR: %s" % r["err"])
            continue
        for c in r["chunks"]:
            if chunk is not None and c["chunk"] != chunk:
                continue
            total["chunks"] += 1
            total["vif"] += c["vif_len"]
            total["verts"] += c["npos"]
            total["tris"] += c["ntri"]
            total["npos"] += c["npos"]; total["nnor"] += c["nnor"]
            total["nuv"] += c["nuv"]; total["nidx"] += c["nidx"]
            total["deg"] += c["deg"]
            for pkt, cnt in c["packets"].items():
                pkt_total[pkt] = pkt_total.get(pkt, 0) + cnt
            if hex_out is not None:
                vdata = m[c["vif_off"]:c["off"] + c["size"]]
                hex_out.append("== slot %d chunk %d off=%#x size=%d vif_off=%#x vif_len=%d"
                               " tex_i=%d tid=%s flags=%#x ==" % (
                                   k, c["chunk"], c["off"], c["size"], c["vif_off"],
                                   c["vif_len"], c["tex_i"],
                                   ("%#x" % c["tid"]) if c["tid"] is not None else "?",
                                   c["flags"]))
                hex_out.append(hexdump(vdata, base=c["vif_off"], limit=hex_limit))
            if detalle:
                print("    chunk %d: off=%#x size=%d vif+0xB0=%#x vif_len=%d"
                      " tex_i=%d tid=%s flags=%#x" % (
                          c["chunk"], c["off"], c["size"], c["vif_off"], c["vif_len"],
                          c["tex_i"],
                          ("%#x" % c["tid"]) if c["tid"] is not None else "?",
                          c["flags"]))
                if c["err"]:
                    print("      ERROR: %s" % c["err"])
                else:
                    print("      paquetes=%s pos=%d nor=%d uv=%d idx=%d tris=%d deg=%d" % (
                        " ".join("%s:%d" % kv for kv in sorted(c["packets"].items())),
                        c["npos"], c["nnor"], c["nuv"], c["nidx"], c["ntri"], c["deg"]))
                    ops = vif_walk(m, c["vif_off"], c["off"] + c["size"])
                    for oi, (addr, vn, bits, n, usn, data) in enumerate(ops):
                        cl = vif_clase(addr, vn, bits, n, usn, data)
                        extra = ""
                        if cl == "grupo":
                            try:
                                extra = " u16=%s" % ",".join(
                                    str(x) for x in struct.unpack_from("<8H", data, 0))
                            except Exception:
                                pass
                        print("        [%02d] %s addr=%#x vn=%d bits=%d n=%d usn=%d bytes=%d%s" % (
                            oi, cl, addr, vn, bits, n, usn, len(data), extra))
    print("total: trozos=%d vif=%d B pos=%d nor=%d uv=%d idx=%d tris=%d deg=%d" % (
        total["chunks"], total["vif"], total["npos"], total["nnor"], total["nuv"],
        total["nidx"], total["tris"], total["deg"]))
    print("paquetes VIF: " + " ".join("%s=%d" % kv for kv in sorted(pkt_total.items())))
    if hex_path is not None:
        txt = "\n".join(hex_out) + "\n"
        if hex_path == "-":
            sys.stdout.write(txt)
        else:
            open(hex_path, "w").write(txt)
            print("hex dump VIF -> %s (%d B)" % (hex_path, len(txt)))
    return 0


# ------------------------------------------------------------------ conversion

def ids_texturas(blocks_payload):
    """IDs de textura presentes en los bloques, sin decodificar ni generar mips."""
    ids = set()
    for bi, p in blocks_payload:
        slots = [p] if p[:4] == b"\x94\x72\x85\x29" else container_slots(p)
        for sl in slots:
            info = tex_slot_info(sl)
            if info:
                ids.add(info[0])
    return ids


def collect_textures(blocks_payload, origin_prefix, ignorar_errores=False):
    """Texturas PS2 de los bloques que son contenedor de slots con magic 0x29857294."""
    out = {}
    for bi, p in blocks_payload:
        if p[:4] == b"\x94\x72\x85\x29":
            slots = [p]
        else:
            slots = container_slots(p)
        for sl in slots:
            info = tex_slot_info(sl)
            if not info:
                continue
            ident, w, h, fmt, stored = info
            try:
                if len(sl) < stored:
                    raise ValueError("textura %#x truncada (%d < %d)" % (ident, len(sl), stored))
                w, h, rgba, desc = decode_ps2_texture(sl[:stored])
            except Exception as e:
                if ignorar_errores:
                    print("aviso: textura %#x omitida en %s: %s" % (
                        ident, origin_prefix, e), file=sys.stderr)
                    continue
                raise
            out.setdefault(ident, []).append(("%s_b%d" % (origin_prefix, bi), w, h,
                                              make_mips(w, h, rgba), desc))
    return out


class Fuente:
    def __init__(self, afs_path, aux_ids):
        self.afs = Afs(afs_path)
        self.aux_ids = aux_ids
        self.aux_idx = None
        self.aux_tex = {}

    def main_blocks(self, rid):
        ent = self.afs.raw(rid)
        c = entry_payload(ent)
        offs = [o for o in struct.unpack_from("<%dI" % struct.unpack_from("<I", c, 0)[0], c, 8)
                if o] if len(c) >= 8 else []
        return [(bi, block_payload(c[o:])) for bi, o in enumerate(offs)]

    def _indexar_aux(self):
        if self.aux_idx is not None:
            return
        self.aux_idx = {}
        for rid in self.aux_ids:
            try:
                body = entry_payload(self.afs.raw(rid))
                slots = [body] if body[:4] == b"\x94\x72\x85\x29" else container_slots(body)
                for sl in slots:
                    info = tex_slot_info(sl)
                    if not info:
                        continue
                    self.aux_idx.setdefault(info[0], []).append((rid, sl, info))
            except Exception as e:
                print("aviso: entrada auxiliar %d: %s" % (rid, e), file=sys.stderr)

    def cargar_aux(self, solo_ids=None):
        """Decodifica solo las texturas auxiliares pedidas (o todas si solo_ids=None)."""
        self._indexar_aux()
        ids = list(self.aux_idx) if solo_ids is None else [
            tid for tid in solo_ids if tid in self.aux_idx]
        for ident in ids:
            if ident in self.aux_tex:
                continue
            for rid, sl, info in self.aux_idx[ident]:
                _ident, _w, _h, _fmt, stored = info
                try:
                    if len(sl) < stored:
                        raise ValueError("textura %#x truncada (%d < %d)" % (
                            ident, len(sl), stored))
                    w, h, rgba, desc = decode_ps2_texture(sl[:stored])
                except Exception as e:
                    print("aviso: textura %#x omitida en aux%d: %s" % (
                        ident, rid, e), file=sys.stderr)
                    continue
                self.aux_tex.setdefault(ident, []).append(
                    ("aux%d_b0" % rid, w, h, make_mips(w, h, rgba), desc))
        return self.aux_tex


def convertir(fuente, rid, strict=False, tex_cache=None):
    bloques = fuente.main_blocks(rid)
    # geometria = bloque que contiene modelos 03 00 FF FF
    gidx = next((bi for bi, p in bloques if p.find(SIG) >= 0), None)
    if gidx is None:
        raise ValueError("bloque de geometria (03 00 FF FF) no encontrado")
    geom = next(p for bi, p in bloques if bi == gidx)
    bloques_tex = [(bi, p) for bi, p in bloques if bi != gidx]
    ids_bloques = ids_texturas(bloques_tex)
    tex_por_id = None

    all_verts, all_indices, sections = [], [], []
    submeshes, stats, metas = _reconstruir_geom(geom)
    if not submeshes:
        raise ValueError("sin geometria dibujable")
    if stats["sin_normal"]:
        raise ValueError("%d vertices sin normal V3-16: no se puede escribir vfmt 2" %
                         stats["sin_normal"])
    if stats["sin_color"]:
        raise ValueError("%d vertices sin color V4-8/V1-16" % stats["sin_color"])
    for sm in submeshes:
        bv, bi = len(all_verts), len(all_indices)
        for pos, uv, nrm, col in sm["verts"]:
            ni = _normal_i16(nrm)
            all_verts.append((pos[0], pos[1], pos[2], ni[0], ni[1], ni[2], ni[3],
                              uv[0], uv[1], col[0], col[1], col[2], col[3]))
        for a, b, c in sm["tris"]:
            all_indices.extend((bv + a, bv + b, bv + c))
        min_alpha = min(v[3][3] for v in sm["verts"])
        sections.append(dict(tex_id=sm["tid"], flags=sm["flags"],
                             blend=1 if min_alpha < 255 else 0,
                             first_i=bi, count_i=3 * len(sm["tris"]),
                             first_v=bv, count_v=len(sm["verts"]),
                             slot=sm["slot"], chunk=sm["chunk"]))

    ref_ids = sorted({s["tex_id"] for s in sections})
    aux = fuente.cargar_aux(ref_ids)
    texs = []
    tex_index_id = {}
    variantes = {}
    esperados = sorted(tid for tid in ref_ids if tid in ids_bloques or tid in aux)
    cache_ok = False
    if tex_cache is not None:
        ruta_cache = os.path.join(tex_cache, "%d.p11m" % rid)
        if os.path.exists(ruta_cache):
            try:
                viejo = P.read_p11m(ruta_cache)
                viejas = P.parse_tex(P.block_of(viejo, P.T_TEX))
                por_id = {}
                for t in viejas:
                    por_id.setdefault(t["tex_id"], []).append(t)
                if set(por_id) != set(esperados):
                    raise ValueError("conjunto de texturas distinto")
                for tid in esperados:
                    lst = por_id[tid]
                    variantes[tid] = len(lst)
                    for t in lst:
                        if tid not in tex_index_id:
                            tex_index_id[tid] = len(texs)
                        texs.append((tid, t["w"], t["h"], t["format"],
                                     t["variant"], t["mips"]))
                cache_ok = True
            except Exception as e:
                print("aviso: TEX en cache %s no vale (%s); se decodifica de AFS" % (
                    ruta_cache, e), file=sys.stderr)
    if not cache_ok:
        tex_por_id = collect_textures(bloques_tex, "blk%d")
        for tid in ref_ids:
            lst = tex_por_id.get(tid, [])
            if not lst and tid in aux:
                lst = list(aux[tid])
            if not lst:
                continue
            variantes[tid] = len(lst)
            for vi, (org, w, h, mips, desc) in enumerate(lst):
                if tid not in tex_index_id:
                    tex_index_id[tid] = len(texs)
                texs.append((tid, w, h, 0, vi, mips))

    mat_idx, mats, p11m_secs = {}, [], []
    for s in sections:
        key = (s["tex_id"], s["flags"], s["blend"])
        mi = mat_idx.get(key)
        if mi is None:
            mi = len(mats)
            mat_idx[key] = mi
            ti = tex_index_id.get(s["tex_id"], 0xFFFFFFFF)
            mats.append(("s%d_c%d_tex%04x" % (s["slot"], s["chunk"], s["tex_id"]),
                         0, s["blend"], 0, 1, ti, s["flags"], s["tex_id"],
                         s["slot"], s["chunk"], (1.0, 1.0, 1.0, 1.0)))
        p11m_secs.append((mi, s["first_i"], s["count_i"], s["first_v"], s["count_v"],
                          3, s["slot"], s["chunk"]))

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
        ("origen", "PES2011 PS2 0_text.afs (2011PS2)"),
        ("entrada", rid),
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
        ("flags_crudos_trozo", "se conserva u32 +0x40 en MATL.flags; byte +0x43 = categoria; resto TODO: VERIFICAR"),
        ("variante_usada", "primera aparicion del ID (bloques de la entrada, luego auxiliar)"),
        ("color_vertice", "RGBA por vertice de V4-8 indexado por V1-16, canales x2 (PS2 0x80=1.0)"),
        ("blend_alfa", "MATL.blend=1 en secciones con algun vertice con alfa PS2 < 0x80; resto opaco"),
        ("normales", "V3-16 del VIF en GEOM vfmt 2 (i16 /32767, ejes (x,-y,z)); "
                     "verificadas contra OBJ"),
        ("geometria_reconstruida", "sin_uv=%d sin_normal=%d normal_cero=%d sin_color=%d degenerados=%d omitidos=%d" % (
            stats["sin_uv"], stats["sin_normal"], stats["normal_cero"],
            stats["sin_color"], stats["deg"], stats["omitidos"])),
        ("auxiliares", ",".join(str(x) for x in fuente.aux_ids)),
        ("nota_aux", "los 8 bloques auxiliares del grupo (cesped/gradas) no se incluyen: texturas ausentes"),
    ]
    for m in metas[:32]:
        kv.append(("omision_" + m[0], m[1]))
    if len(metas) > 32:
        kv.append(("omisiones_resto", len(metas) - 32))

    blocks = [
        (P.T_GEOM, 1, P.build_geom(all_verts, all_indices, p11m_secs,
                                   vertex_format=2)),
        (P.T_MATL, 1, P.build_matl(mats)),
        (P.T_TEX, 1, P.build_tex(texs)),
        (P.T_BOUNDS, 1, P.build_bounds(mn, mx)),
        (P.T_META, 1, P.build_meta(kv)),
    ]
    raw = P.pack_p11m(blocks, flags=0)
    verificar_p11m(raw, submeshes, stats, len(mats), len(texs))
    return raw, {
        "id": rid, "verts": len(all_verts), "indices": len(all_indices),
        "tris": len(all_indices) // 3, "sections": len(p11m_secs),
        "materials": len(mats), "textures": len(texs), "tam": len(raw),
        "unresolved": unresolved, "bounds": (mn, mx), "verificado": True,
    }


def verificar_p11m(raw, submeshes, stats, nmats, ntexs):
    """Comprueba que el binario P11M coincide exactamente con la reconstruccion."""
    ver, flags, blocks = P.unpack_p11m(raw)
    model = {"version": ver, "flags": flags, "size": len(raw), "blocks": {}}
    for typ, bver, data, off, size in blocks:
        model["blocks"].setdefault(typ, []).append(
            {"version": bver, "data": data, "offset": off, "size": size})
    errs, res = P.validate(model)
    if errs:
        raise AssertionError("P11M invalido: " + "; ".join(errs))
    geom = P.parse_geom(P.block_of(model, P.T_GEOM, 1))
    if geom["vertex_format"] != 2:
        raise AssertionError("P11M: se esperaba vfmt 2 (estatico con normales)")
    if geom["nverts"] != stats["verts"] or geom["nindices"] != stats["tris"] * 3:
        raise AssertionError("P11M: recuento verts/indices no coincide con la reconstruccion")
    if len(geom["sections"]) != len(submeshes):
        raise AssertionError("P11M: secciones %d != submeshes %d" % (
            len(geom["sections"]), len(submeshes)))
    if res.get("ntextures") != ntexs or res.get("nmaterials") != nmats:
        raise AssertionError("P11M: materiales/texturas no coinciden")
    ci = cv = 0
    mats = P.parse_matl(P.block_of(model, P.T_MATL))
    for si, sm in enumerate(submeshes):
        mat, fi, ic, fv, vc, topo, slot, chunk = geom["sections"][si]
        exp = (ci, 3 * len(sm["tris"]), cv, len(sm["verts"]), 3,
               sm["slot"], sm["chunk"])
        got = (fi, ic, fv, vc, topo, slot, chunk)
        if got != exp:
            raise AssertionError("P11M: seccion %d %s != %s" % (si, got, exp))
        min_alpha = min(v[3][3] for v in sm["verts"])
        if mats[mat]["blend"] != (1 if min_alpha < 255 else 0):
            raise AssertionError("P11M: blend del material %d no coincide con alfa" % mat)
        exp_idx = []
        for a, b, c in sm["tris"]:
            exp_idx.extend((fv + a, fv + b, fv + c))
        if geom["indices"][fi:fi + ic] != exp_idx:
            raise AssertionError("P11M: indices distintos en seccion %d" % si)
        for vi, (pos, uv, nrm, col) in enumerate(sm["verts"]):
            v = geom["verts"][fv + vi]
            ni = _normal_i16(nrm)
            exp_v = (pos[0], pos[1], pos[2], ni[0], ni[1], ni[2], ni[3],
                     uv[0], uv[1], col[0], col[1], col[2], col[3])
            if v != exp_v:
                raise AssertionError("P11M: vertice %d distinto en seccion %d" % (vi, si))
        ci += ic
        cv += vc
    if ci != geom["nindices"] or cv != geom["nverts"]:
        raise AssertionError("P11M: secciones no cubren todo el GEOM")
    bounds = P.parse_bounds(P.block_of(model, P.T_BOUNDS, 1))
    mn, mx = stats["bounds"]
    if tuple(bounds["min"]) != tuple(mn) or tuple(bounds["max"]) != tuple(mx):
        raise AssertionError("P11M: BOUNDS no coincide con la reconstruccion")
    return True


def escribir_p11m(path, raw):
    """Escribe el .p11m y comprueba la lectura exacta desde disco."""
    with open(path, "wb") as f:
        f.write(raw)
    with open(path, "rb") as f:
        if f.read() != raw:
            raise IOError("escritura P11M no coincide en %s" % path)
    return len(raw)


# ------------------------------------------------------------------ reconstruccion / OBJ (Etapa 3)

def _normal_i16(n):
    """Normal float (ejes de motor) -> i16x4 del layout vfmt 2/1 (w=0)."""
    out = []
    for c in n:
        q = int(round(c * 32767.0))
        if q < -32768 or q > 32767:
            raise ValueError("componente de normal fuera de i16: %r" % (c,))
        out.append(q)
    out.append(0)
    return tuple(out)


def reconstruir_geometria(afs, rid, fuente=None):
    """Reconstruye submeshes PS2: pos/normal/UV, triangulos, escala/ejes.

    Ejes (x, -y, z), posicion /4096, normal V3-16 /32767 con los mismos ejes,
    UV V2-16 /4096 (raw; puede salir de 0..1). Normales: signo/orden verificados
    contra el winding (mayoria dot(normal, cara)>0 en 8914/8923/9814); se guardan en
    P11M vfmt 2.
    """
    if fuente is None:
        fuente = Fuente(afs, [])
    bloques = fuente.main_blocks(rid)
    gidx = next((bi for bi, p in bloques if p.find(SIG) >= 0), None)
    if gidx is None:
        raise ValueError("bloque de geometria 03 00 FF FF no encontrado")
    geom = next(p for bi, p in bloques if bi == gidx)
    return _reconstruir_geom(geom)


def _reconstruir_geom(geom):
    """Reconstruye submeshes desde el bloque de geometria ya extraido."""
    submeshes, metas = [], []
    stats = dict(slots=0, chunks=0, submeshes=0, verts=0, tris=0, deg=0,
                 sin_uv=0, sin_normal=0, sin_color=0, normal_cero=0, omitidos=0)
    for slot, m in sorted(modelos(geom).items()):
        if len(m) < 0x40 or m[:12] != SIG:
            metas.append(("omitido", "slot%d sin cabecera 03 00 FF FF" % slot))
            continue
        stats["slots"] += 1
        ntex = struct.unpack_from("<I", m, 0x38)[0]
        toff = struct.unpack_from("<I", m, 0x18)[0]
        if ntex > 64 or toff + 4 * ntex > len(m):
            raise ValueError("slot %d: lista de texturas invalida" % slot)
        tids = list(struct.unpack_from("<%dI" % ntex, m, toff))
        c = struct.unpack_from("<I", m, 0x24)[0]
        ci = 0
        while c + 0xB0 <= len(m):
            s = struct.unpack_from("<I", m, c)[0]
            if s == 0 or c + s > len(m):
                break
            stats["chunks"] += 1
            tex_i = struct.unpack_from("<I", m, c + 0x34)[0]
            flags = struct.unpack_from("<I", m, c + 0x40)[0]
            if tex_i >= len(tids):
                raise ValueError("slot %d trozo %d: tex_i %d >= %d" % (slot, ci, tex_i, len(tids)))
            tid = tids[tex_i]
            try:
                pos, nor, uv, idx, vcol = parse_slice(m, c, s)
            except Exception as e:
                metas.append(("omitido", "slot%d trozo%d: %s" % (slot, ci, e)))
                stats["omitidos"] += 1
                c += s
                ci += 1
                continue
            keys = sorted(pos)
            local = {k: i for i, k in enumerate(keys)}
            verts = []
            for k in keys:
                px, py, pz = pos[k]
                if (k + 1) in nor:
                    nx, ny, nz = nor[k + 1]
                    if (nx, ny, nz) == (0, 0, 0):
                        stats["normal_cero"] += 1
                    n = (nx / 32767.0, -ny / 32767.0, nz / 32767.0)
                else:
                    n = (0.0, 0.0, 0.0)
                    stats["sin_normal"] += 1
                if (k + 3) in uv:
                    u, v = uv[k + 3]
                    t = (u / 4096.0, v / 4096.0)
                else:
                    t = (0.0, 0.0)
                    stats["sin_uv"] += 1
                col = vcol.get(k)
                if col is None:
                    col = (255, 255, 255, 255)
                    stats["sin_color"] += 1
                verts.append(((px / 4096.0, -py / 4096.0, pz / 4096.0), t, n, col))
            tris = []
            deg = 0
            for a, b, cc in triangulos(idx):
                if a == b or b == cc or a == cc:
                    deg += 1
                    continue
                if a not in local or b not in local or cc not in local:
                    deg += 1
                    continue
                if (a + 3) not in uv or (b + 3) not in uv or (cc + 3) not in uv:
                    deg += 1
                    continue
                ia, ib, ic = local[a], local[b], local[cc]
                # assert de rango local y global (se validara al sumar)
                if not (0 <= ia < len(verts) and 0 <= ib < len(verts) and 0 <= ic < len(verts)):
                    raise AssertionError("indice fuera de rango en slot %d trozo %d" % (slot, ci))
                tris.append((ia, ib, ic))
            stats["deg"] += deg
            if not tris:
                metas.append(("omitido", "slot%d trozo%d sin triangulos" % (slot, ci)))
                stats["omitidos"] += 1
                c += s
                ci += 1
                continue
            submeshes.append(dict(slot=slot, chunk=ci, tid=tid, tex_i=tex_i,
                                  flags=flags, verts=verts, tris=tris))
            stats["submeshes"] += 1
            stats["verts"] += len(verts)
            stats["tris"] += len(tris)
            c += s
            ci += 1
    # validacion global de indices y bbox
    xs = [v[0][0] for sm in submeshes for v in sm["verts"]]
    ys = [v[0][1] for sm in submeshes for v in sm["verts"]]
    zs = [v[0][2] for sm in submeshes for v in sm["verts"]]
    if not xs:
        raise ValueError("sin geometria reconstruida")
    for sm in submeshes:
        nv = len(sm["verts"])
        for tri in sm["tris"]:
            if not all(0 <= i < nv for i in tri):
                raise AssertionError("indice fuera de rango en slot %d trozo %d" % (
                    sm["slot"], sm["chunk"]))
    stats["bounds"] = ((min(xs), min(ys), min(zs)), (max(xs), max(ys), max(zs)))
    return submeshes, stats, metas


def exportar_obj_estadio(afs, rid, path):
    """Reconstruye y escribe OBJ (submeshes separados por o/g) con v/vt/vn/f."""
    submeshes, stats, metas = reconstruir_geometria(afs, rid)
    out = []
    out.append("# PES 2011 PS2 estadio %d reconstruido (Etapa 3)" % rid)
    out.append("# ejes=(x,-y,z) pos/4096 normal V3-16/32767 UV V2-16/4096")
    out.append("# normales: signo conservado, ejes (x,-y,z); alineacion con winding comprobada")
    for sm in submeshes:
        name = "s%d_c%d_tex%04x" % (sm["slot"], sm["chunk"], sm["tid"])
        out.append("o %s" % name)
        out.append("g %s" % name)
        for pos, uv, n, _col in sm["verts"]:
            out.append("v %.6f %.6f %.6f" % pos)
            out.append("vt %.6f %.6f" % uv)
            out.append("vn %.6f %.6f %.6f" % n)
        for a, b, c in sm["tris"]:
            ia, ib, ic = a + 1, b + 1, c + 1
            out.append("f %d/%d/%d %d/%d/%d %d/%d/%d" % (
                ia, ia, ia, ib, ib, ib, ic, ic, ic))
    open(path, "w").write("\n".join(out) + "\n")
    mn, mx = stats["bounds"]
    print("estadio %d: submeshes=%d verts=%d tris=%d deg=%d sin_uv=%d sin_normal=%d normal_cero=%d sin_color=%d omitidos=%d" % (
        rid, stats["submeshes"], stats["verts"], stats["tris"], stats["deg"],
        stats["sin_uv"], stats["sin_normal"], stats["normal_cero"],
        stats["sin_color"], stats["omitidos"]))
    print("bbox min=(%.4f,%.4f,%.4f) max=(%.4f,%.4f,%.4f)" % (
        mn[0], mn[1], mn[2], mx[0], mx[1], mx[2]))
    for k, v in metas[:8]:
        print("  %s: %s" % (k, v))
    print("OBJ -> %s" % path)
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("afs", nargs="?", help="0_text.afs de PES 2011 PS2 (2011PS2)")
    ap.add_argument("id", nargs="?", help="ID de entrada principal del estadio (8914, 8923, ...)")
    ap.add_argument("salida", nargs="?", help="salida .p11m")
    ap.add_argument("--aux-entries", default=AUX_DEFAULT,
                    help="entradas auxiliares de texturas (por defecto %s)" % AUX_DEFAULT)
    ap.add_argument("--lista", action="store_true", help="lista los IDs de estadio del AFS")
    ap.add_argument("--todos", metavar="DIR", help="convierte los 101 estadios a DIR/<ID>.p11m")
    ap.add_argument("--strict", action="store_true", help="falla si hay texturas sin resolver")
    ap.add_argument("--resumen", action="store_true", help="imprime una linea por estadio")
    ap.add_argument("--vif", action="store_true",
                    help="Etapa 2: inspecciona VIF/submeshes del estadio (no convierte)")
    ap.add_argument("--slot", type=lambda x: int(x, 0), default=None,
                    help="con --vif: limita a una ranura")
    ap.add_argument("--chunk", type=lambda x: int(x, 0), default=None,
                    help="con --vif: limita a un trozo")
    ap.add_argument("--vif-detalle", action="store_true",
                    help="con --vif: lista paquetes VIF de cada trozo")
    ap.add_argument("--vif-hex", metavar="ARCHIVO", default=None,
                    help="con --vif: escribe hex dump VIF (ARCHIVO o - para stdout)")
    ap.add_argument("--hex-limit", type=lambda x: int(x, 0), default=None,
                    help="con --vif-hex: limita bytes por trozo (por defecto completo)")
    ap.add_argument("--obj", metavar="ARCHIVO", default=None,
                    help="Etapa 3: reconstruye geometria y escribe OBJ (opcionalmente convierte si hay SALIDA)")
    ap.add_argument("--tex-de", metavar="DIR", default=None,
                    help="reutiliza el bloque TEX ya convertido de DIR/<ID>.p11m si sus tex_id coinciden (acelera reconvertir)")
    a = ap.parse_args()
    if not a.afs:
        ap.error("hace falta 0_text.afs")
    if a.obj:
        if not a.id:
            ap.error("--obj necesita el ID del estadio")
        exportar_obj_estadio(a.afs, int(a.id), a.obj)
        if not a.salida:
            return 0
    if a.vif or a.vif_hex or a.vif_detalle:
        if not a.id:
            ap.error("--vif necesita el ID del estadio")
        return inspeccionar_vif(a.afs, int(a.id), slot=a.slot, chunk=a.chunk,
                                detalle=a.vif_detalle, hex_path=a.vif_hex,
                                hex_limit=a.hex_limit)
    aux = [int(x, 0) for x in a.aux_entries.split(",") if x.strip()]
    f = Fuente(a.afs, aux)
    if a.lista:
        ids = stadium_ids(f.afs)
        print("%d estadios: %s" % (len(ids), " ".join(map(str, ids))))
        return 0
    if a.todos:
        os.makedirs(a.todos, exist_ok=True)
        errores = 0
        tot = 0
        ids = stadium_ids(f.afs)
        for rid in ids:
            try:
                raw, info = convertir(f, rid, a.strict, tex_cache=a.tex_de)
                ruta = os.path.join(a.todos, "%d.p11m" % rid)
                escribir_p11m(ruta, raw)
                m = P.read_p11m(ruta)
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
        print("%d estadios, %d errores, %.1f MB" % (len(ids) - errores, errores, tot / 1048576.0))
        return 1 if errores else 0
    if not a.id or not a.salida:
        ap.error("hacen falta ID y SALIDA (o --lista / --todos DIR)")
    raw, info = convertir(f, int(a.id), a.strict, tex_cache=a.tex_de)
    escribir_p11m(a.salida, raw)
    print("ID %d -> %s: %d verts, %d tris, %d secs, %d mats, %d texs, %d B,"
          " sin resolver=%s, verificado=%s" % (
              info["id"], a.salida, info["verts"], info["tris"], info["sections"],
              info["materials"], info["textures"], info["tam"],
              ",".join("%#x" % x for x in info["unresolved"]) or "ninguna",
              info.get("verificado", False)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
