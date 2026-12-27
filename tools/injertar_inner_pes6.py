#!/usr/bin/env python3
"""Injerta la manga interior (inner) de PES 6 adaptada al cuerpo PES 2011 PS2 (.p11m),
con las arrugas de PES 2021 aplicadas con la UV real de PES 2021.

La geometria es la de PES 2011 PS2 (sin deformar el brazo ni el inner):
  - `0x65 c54`: copia exacta de la piel del brazo 0x65 c04 + c22 + c23 del cuerpo
    (todos sus triangulos; misma posicion/normal/pesos; SIN desplazamiento PES 6);
  - `0x65 c55`: copia exacta de la muneca 0x65 c26/c27 cortada en el anillo nativo de
    c28/c29 del cuerpo (1232: +298.892 / -298.960; si no existen, +-298), dejando la
    piel nativa c28/c29 (o c56 generada) junto a la mano.

Las arrugas y su UV salen del inner real de PES 2021 (`inner.fmdl`, malla `accessory`) y
de su mapa normal `accessory_nrm`:
  - se mide en PES 2021 el marco de cada brazo (eje hombro->muneca, frente +Z, arriba +Y)
    y la costura UV real (vertices duplicados con distinta v); las coordenadas
    cilindricas normalizadas (t a lo largo del brazo, theta alrededor) se llevan a la UV
    de PES 2021 interpolando sobre sus propios triangulos en (t, theta) (test de
    autoverificacion en cada arranque);
  - la misma UV se aplica a la piel PES 2011 con su marco de brazo (`arm_axis`), cortando
    los triangulos que cruzan la costura para no interpolar a traves de ella;
  - textura 128x256 (atlas de la region UV de los dos brazos de PES 2021): sombreado de
    arrugas del mapa normal `accessory_nrm` con luz fija (lambda_t = (0.35,0.45,0.82),
    normal N = (A, G, Z) de accessory_nrm: X en canal alfa, Y en verde, Z reconstruida),
    factor = 160 + 170*(N.L - Lz), recortado 0..255; 160 = sin cambio.

Uso:
  injertar_inner_pes6.py CUERPO.p11m --origen COMPLETO.p11m --salida OUT.p11m
      [--inner2021 inner.fmdl] [--nrm2021 accessory_nrm.ftex|accessory_nrm.png]
      [--resumen]
"""
import argparse
import io
import math
import os
import struct
import sys
import zlib

try:
    from PIL import Image
except Exception:  # pragma: no cover
    Image = None

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import p11m as P  # noqa: E402
from estadio_a_p11m import make_mips  # noqa: E402

INNER_CUFF = 298.0
KNOTS = 7

# Luz fija en el espacio de la textura de PES 2021 (u = largo del brazo, v = vuelta).
LIGHT_T = (0.35, 0.45, 0.82)
SHADE_BASE = 160.0
SHADE_K = 170.0
ATLAS_W, ATLAS_H = 128, 256

DEF_INNER2021 = os.path.normpath(os.path.join(HERE, "..", "..", "PES6-RECOMP-PSP", "tmp",
                                              "pes2021_body", "default_common", "inner.fmdl"))
DEF_NRM2021 = os.path.normpath(os.path.join(HERE, "..", "..", "PES6-RECOMP-PSP", "tmp",
                                            "pes2021_body", "default_common", "accessory_nrm.ftex"))


# --------------------------------------------------------------------------- FMDL PES 2021
def fmdl_mesh(path, mesh_index=0):
    """Malla de un FMDL de PES 2021: (verts [(x,y,z)], uvs [(u,v)], tris [(a,b,c)])."""
    d = open(path, "rb").read()
    if len(d) < 64:
        raise ValueError("FMDL demasiado corto: %s" % path)
    desc = struct.unpack_from("<Q", d, 8)[0]
    n0, n1, o0, _l0, o1 = struct.unpack_from("<IIIII", d, 32)
    S = {}
    for i in range(n0):
        t, c, o = struct.unpack_from("<HHI", d, desc + 8 * i)
        S[t] = (c, o0 + o)
    B1 = {}
    for i in range(n1):
        t, o, l = struct.unpack_from("<III", d, desc + 8 * n0 + 12 * i)
        B1[t] = (o1 + o, l)
    if 2 not in B1 or 3 not in S or 14 not in S or 9 not in S or 10 not in S or 11 not in S:
        raise ValueError("FMDL sin bloques de malla: %s" % path)
    buf = B1[2][0]
    bo = [struct.unpack_from("<III", d, S[14][1] + 16 * i) for i in range(S[14][0])]
    p = S[3][1] + 48 * mesh_index
    nv = struct.unpack_from("<H", d, p + 10)[0]
    first, nf = struct.unpack_from("<II", d, p + 16)
    nm, nvf, _a, _b, fm, fv = struct.unpack_from("<4B2H", d, S[9][1] + 8 * mesh_index)
    pos = None
    uv = None
    for j in range(nm):
        bi, cnt, stride, typ, off = struct.unpack_from("<4BI", d, S[10][1] + 8 * (fm + j))
        for _q in range(cnt):
            use, dt, vo = struct.unpack_from("<BBH", d, S[11][1] + 4 * fv)
            fv += 1
            base = buf + bo[bi][2] + off + vo
            if use == 0:
                if dt != 1:
                    raise ValueError("posicion FMDL dt=%d no soportada" % dt)
                pos = [struct.unpack_from("<3f", d, base + stride * v) for v in range(nv)]
            elif use == 8:
                if dt != 7:
                    raise ValueError("UV FMDL dt=%d no soportada" % dt)
                uv = [struct.unpack_from("<2e", d, base + stride * v) for v in range(nv)]
    if pos is None or uv is None:
        raise ValueError("malla FMDL %d sin posicion/UV" % mesh_index)
    fb = [b for b in bo if b[0] == 1][0]
    ib = buf + fb[2] + 2 * first
    if nf % 3:
        raise ValueError("FMDL: nf=%d no es multiplo de 3" % nf)
    idx = struct.unpack_from("<%dH" % nf, d, ib)
    tris = [(idx[k], idx[k + 1], idx[k + 2]) for k in range(0, nf, 3)]
    return pos, uv, tris


# --------------------------------------------------------------------------- accessory_nrm
def _dds_dxt(w, h, fmt, data):
    """Cabecera DDS minima (DXT1=fmt 2, DXT5=fmt 4) para que lo decodifique Pillow."""
    fourcc = b"DXT1" if fmt == 2 else b"DXT5"
    hdr = (b"DDS " + struct.pack("<I", 124) + struct.pack("<I", 0x81007) +
           struct.pack("<II", h, w) + struct.pack("<I", 0) + struct.pack("<I", 0) +
           struct.pack("<I", 1) + b"\0" * 44)
    pf = struct.pack("<I", 32) + struct.pack("<I", 4) + fourcc + b"\0" * 20
    caps = struct.pack("<I", 0x1000) + b"\0" * 16
    return hdr + pf + caps + data


def load_accessory_nrm(path):
    """Carga accessory_nrm (FTEX de PES 2021 o PNG): (ancho, alto, bytes_alfa, bytes_verde)."""
    if Image is None:
        raise RuntimeError("se necesita Pillow para leer accessory_nrm")
    d = open(path, "rb").read()
    if d[:4] == b"FTEX":
        if len(d) < 0x40:
            raise ValueError("FTEX demasiado corto: %s" % path)
        w_fmt = struct.unpack_from("<I", d, 0x08)[0]
        w, fmt = w_fmt >> 16, w_fmt & 0xFFFF
        h = struct.unpack_from("<I", d, 0x0C)[0] & 0xFFFF
        # flujos zlib independientes; la cadena de mips se guarda de menor a mayor y el
        # mip base son los ultimos bytes (FTEX de dt00_x64: bloques de hasta 64 KiB).
        raw = bytearray()
        i = 0x40
        while i < len(d) - 1:
            if d[i] == 0x78 and d[i + 1] in (0x9C, 0xDA, 0x01):
                try:
                    z = zlib.decompressobj()
                    b = z.decompress(d[i:])
                    if z.eof:
                        raw.extend(b)
                        i = len(d) - len(z.unused_data)
                        continue
                except zlib.error:
                    pass
            i += 1
        if fmt == 4:
            base = ((w + 3) // 4) * ((h + 3) // 4) * 16
        elif fmt == 2:
            base = ((w + 3) // 4) * ((h + 3) // 4) * 8
        else:
            raise ValueError("FTEX formato %d no soportado para accessory_nrm" % fmt)
        if len(raw) < base:
            raise ValueError("FTEX %s: %d B, faltan datos para %dx%d" % (path, len(raw), w, h))
        rgba = Image.open(io.BytesIO(_dds_dxt(w, h, fmt, bytes(raw[-base:])))).convert("RGBA")
        w, h = rgba.size
    else:
        rgba = Image.open(path).convert("RGBA")
        w, h = rgba.size
    r, g, b, a = rgba.split()
    return w, h, a.tobytes(), g.tobytes()


def make_shade_texture(nrm_w, nrm_h, alpha, green):
    """Textura de arrugas 128x256: sombreado del mapa normal en la region UV de los brazos."""
    lx, ly, lz = LIGHT_T
    ln = math.sqrt(lx * lx + ly * ly + lz * lz)
    lx, ly, lz = lx / ln, ly / ln, lz / ln

    def sample(cha, x, y):
        x0 = int(math.floor(x))
        y0 = int(math.floor(y))
        fx = x - x0
        fy = y - y0
        x1 = min(nrm_w - 1, max(0, x0 + 1))
        y1 = min(nrm_h - 1, max(0, y0 + 1))
        x0 = min(nrm_w - 1, max(0, x0))
        y0 = min(nrm_h - 1, max(0, y0))
        r0 = y0 * nrm_w
        r1 = y1 * nrm_w
        return (cha[r0 + x0] * (1 - fx) * (1 - fy) + cha[r0 + x1] * fx * (1 - fy) +
                cha[r1 + x0] * (1 - fx) * fy + cha[r1 + x1] * fx * fy)

    out = bytearray(ATLAS_W * ATLAS_H)
    for py in range(ATLAS_H):
        v = PES_UVRECT[2] + (py + 0.5) / ATLAS_H * (PES_UVRECT[3] - PES_UVRECT[2])
        sy = v * nrm_h - 0.5
        row = py * ATLAS_W
        for px in range(ATLAS_W):
            u = PES_UVRECT[0] + (px + 0.5) / ATLAS_W * (PES_UVRECT[1] - PES_UVRECT[0])
            sx = u * nrm_w - 0.5
            nx = (sample(alpha, sx, sy) - 127.5) / 127.5
            ny = (sample(green, sx, sy) - 127.5) / 127.5
            nz2 = 1.0 - nx * nx - ny * ny
            nz = math.sqrt(nz2) if nz2 > 0.0 else 0.0
            delta = nx * lx + ny * ly + nz * lz - lz
            s = int(round(SHADE_BASE + SHADE_K * delta))
            out[row + px] = 0 if s < 0 else 255 if s > 255 else s
    return bytes(out)


# --------------------------------------------------------------------------- geometria PES 2021
PES_UVRECT = (0.0, 1.0, 0.0, 1.0)   # se fija con la UV real de los brazos en Inner2021UV


def _cross(a, b):
    return (a[1] * b[2] - a[2] * b[1],
            a[2] * b[0] - a[0] * b[2],
            a[0] * b[1] - a[1] * b[0])


def _dot(a, b):
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def _norm(a):
    l = math.sqrt(_dot(a, a))
    return (a[0] / l, a[1] / l, a[2] / l) if l > 1e-12 else (0.0, 0.0, 0.0)


def _principal_axis(pts):
    """Eje principal (mayor autovalor de la covarianza) por iteracion de potencia."""
    n = len(pts)
    cx = sum(p[0] for p in pts) / n
    cy = sum(p[1] for p in pts) / n
    cz = sum(p[2] for p in pts) / n
    xx = xy = xz = yy = yz = zz = 0.0
    for p in pts:
        x, y, z = p[0] - cx, p[1] - cy, p[2] - cz
        xx += x * x; xy += x * y; xz += x * z
        yy += y * y; yz += y * z; zz += z * z
    v = (0.7, -0.6, 0.1)
    for _ in range(64):
        w = (xx * v[0] + xy * v[1] + xz * v[2],
             xy * v[0] + yy * v[1] + yz * v[2],
             xz * v[0] + yz * v[1] + zz * v[2])
        v = _norm(w)
    return (cx, cy, cz), v


class Inner2021UV:
    """UV real de la malla inner.fmdl (accessory) de PES 2021 por brazo.

    Marco por brazo: eje hombro->muneca, frente +Z, arriba +Y (igual que arm_axis/arm_uv
    de PES 2011). t = posicion normalizada a lo largo del brazo, theta = angulo alrededor;
    theta' = (theta - theta_costura(t)) mod 2*pi desenrolla el tubo cortando por la costura
    real de PES 2021 (vertices duplicados con distinta v). Sobre (t, theta') se interpolan
    los triangulos de PES 2021 y su UV.
    """

    def __init__(self, fmdl_path):
        pos, uv, tris = fmdl_mesh(fmdl_path, 0)
        self.projected = 0
        self.max_proj = 0.0
        self.arms = {}
        for side in (1, -1):
            vsel = [i for i, p in enumerate(pos) if (p[0] > 0.0) == (side > 0)]
            if not vsel:
                raise ValueError("inner.fmdl sin brazo lado %+d" % side)
            remap = {g: k for k, g in enumerate(vsel)}
            pts = [pos[g] for g in vsel]
            uvs = [uv[g] for g in vsel]
            ctris = [tuple(remap[t] for t in tr) for tr in tris if all((pos[t][0] > 0.0) == (side > 0) for t in tr)]
            c, ax = _principal_axis(pts)
            tgt = (1.0 if side > 0 else -1.0, -1.0, 0.0)
            if _dot(ax, tgt) < 0.0:
                ax = (-ax[0], -ax[1], -ax[2])
            z = (0.0, 0.0, 1.0)
            zd = _dot(z, ax)
            front = _norm((z[0] - zd * ax[0], z[1] - zd * ax[1], z[2] - zd * ax[2]))
            y = (0.0, 1.0, 0.0)
            yd = _dot(y, ax)
            up0 = (y[0] - yd * ax[0], y[1] - yd * ax[1], y[2] - yd * ax[2])
            ud = _dot(up0, front)
            up = _norm((up0[0] - ud * front[0], up0[1] - ud * front[1], up0[2] - ud * front[2]))
            s = [_dot((p[0] - c[0], p[1] - c[1], p[2] - c[2]), ax) for p in pts]
            smin, smax = min(s), max(s)
            t = [(q - smin) / (smax - smin) for q in s]
            th = []
            for p in pts:
                q = (p[0] - c[0], p[1] - c[1], p[2] - c[2])
                th.append(math.atan2(_dot(q, up), _dot(q, front)))
            # costura: mismo punto duplicado con distinta v (|dv| > 0.1)
            groups = {}
            for k, p in enumerate(pts):
                key = (round(p[0], 5), round(p[1], 5), round(p[2], 5))
                groups.setdefault(key, []).append(k)
            seam_marks = {}
            seam_pts = []
            for g in groups.values():
                if len(g) < 2:
                    continue
                imin = min(g, key=lambda k: uvs[k][1])
                imax = max(g, key=lambda k: uvs[k][1])
                if uvs[imax][1] - uvs[imin][1] > 0.1:
                    # cada copia pertenece a un lado; v menor -> theta'=0, v mayor -> 2*pi
                    for k in g:
                        if k == imin or uvs[k][1] < uvs[imax][1]:
                            seam_marks[k] = 0
                        else:
                            seam_marks[k] = 1
                    seam_pts.append((t[imin], th[imin]))
            if len(seam_pts) < 4:
                raise ValueError("costura de inner.fmdl no encontrada en lado %+d" % side)
            seam_pts.sort()
            st = []
            for a, b in seam_pts:
                if st and abs(a - st[-1][0]) < 1e-6:
                    st[-1] = (a, (st[-1][1] + b) * 0.5)
                else:
                    st.append((a, b))
            self.arms[side] = dict(pts=pts, uvs=uvs, tris=ctris, t=t, th=th,
                                   seam_t=[q[0] for q in st], seam_th=[q[1] for q in st],
                                   seam_marks=seam_marks)
            self._build_lookup(side)
        # rectangulo UV real de los dos brazos (atlas)
        allu = [q[0] for a in self.arms.values() for q in a["uvs"]]
        allv = [q[1] for a in self.arms.values() for q in a["uvs"]]
        global PES_UVRECT
        if PES_UVRECT == (0.0, 1.0, 0.0, 1.0):
            PES_UVRECT = (min(allu), max(allu), min(allv), max(allv))
        self.uvrect = PES_UVRECT
        self._self_test()

    def seam_theta(self, side, t):
        arm = self.arms[side]
        ts, ths = arm["seam_t"], arm["seam_th"]
        if t <= ts[0]:
            return ths[0]
        if t >= ts[-1]:
            return ths[-1]
        lo, hi = 0, len(ts) - 1
        while hi - lo > 1:
            mid = (lo + hi) // 2
            if ts[mid] <= t:
                lo = mid
            else:
                hi = mid
        s = (t - ts[lo]) / (ts[hi] - ts[lo])
        return ths[lo] + s * (ths[hi] - ths[lo])

    def theta_p(self, side, t, theta):
        return (theta - self.seam_theta(side, t)) % (2.0 * math.pi)

    def _build_lookup(self, side):
        arm = self.arms[side]
        t, th = arm["t"], arm["th"]
        arm["tp"] = [(th[k] - self.seam_theta(side, t[k])) % (2.0 * math.pi) for k in range(len(t))]
        tris = []
        for tri in arm["tris"]:
            tt = [t[k] for k in tri]
            uu = [arm["uvs"][k] for k in tri]
            # desenrollar el angulo de los 3 vertices alrededor del primero
            h0 = th[tri[0]]
            hh = [h0] + [h0 + ((th[k] - h0 + math.pi) % (2.0 * math.pi)) - math.pi
                         for k in tri[1:]]
            if max(hh) - min(hh) > math.pi:
                raise ValueError("triangulo inner.fmdl con arco > pi: %r" % (tri,))
            tris.append((tt, hh, uu))
        arm["param_tris"] = tris
        # rejilla de aceleracion solo en t (el angulo es periodico)
        G = 24
        grid = [[] for _ in range(G)]
        for ti, (tt, _hh, _uu) in enumerate(tris):
            t0, t1 = min(tt), max(tt)
            gx0 = max(0, min(G - 1, int(t0 * G)))
            gx1 = max(0, min(G - 1, int(t1 * G) + (1 if t1 * G % 1.0 == 0.0 else 0)))
            for gx in range(gx0, gx1 + 1):
                grid[gx].append(ti)
        arm["grid"] = grid

    @staticmethod
    def _closest_bary(qx, qy, p):
        """Baricentricas (w0,w1,w2) del punto mas cercano de un triangulo 2D y distancia^2."""
        x0, y0 = p[0]; x1, y1 = p[1]; x2, y2 = p[2]
        abx, aby = x1 - x0, y1 - y0
        acx, acy = x2 - x0, y2 - y0
        apx, apy = qx - x0, qy - y0
        d1 = abx * apx + aby * apy
        d2 = acx * apx + acy * apy
        if d1 <= 0.0 and d2 <= 0.0:
            w = (1.0, 0.0, 0.0); cx, cy = x0, y0
        else:
            bpx, bpy = qx - x1, qy - y1
            d3 = abx * bpx + aby * bpy
            d4 = acx * bpx + acy * bpy
            if d3 >= 0.0 and d4 <= d3:
                w = (0.0, 1.0, 0.0); cx, cy = x1, y1
            else:
                vc = d1 * d4 - d3 * d2
                if vc <= 0.0 and d1 >= 0.0 and d3 <= 0.0:
                    v = d1 / (d1 - d3); w = (1.0 - v, v, 0.0)
                    cx, cy = x0 + v * abx, y0 + v * aby
                else:
                    cpx, cpy = qx - x2, qy - y2
                    d5 = abx * cpx + aby * cpy
                    d6 = acx * cpx + acy * cpy
                    if d6 >= 0.0 and d5 <= d6:
                        w = (0.0, 0.0, 1.0); cx, cy = x2, y2
                    else:
                        vb = d5 * d2 - d1 * d6
                        if vb <= 0.0 and d2 >= 0.0 and d6 <= 0.0:
                            v = d2 / (d2 - d6); w = (1.0 - v, 0.0, v)
                            cx, cy = x0 + v * acx, y0 + v * acy
                        else:
                            va = d3 * d6 - d5 * d4
                            if va <= 0.0 and (d4 - d3) >= 0.0 and (d5 - d6) >= 0.0:
                                v = (d4 - d3) / ((d4 - d3) + (d5 - d6))
                                w = (0.0, 1.0 - v, v)
                                cx, cy = x1 + v * (x2 - x1), y1 + v * (y2 - y1)
                            else:
                                den = 1.0 / (va + vb + vc)
                                v = vb * den; u = vc * den
                                w = (1.0 - v - u, v, u)
                                cx, cy = x0 + u * abx + v * acx, y0 + u * aby + v * acy
        dx, dy = qx - cx, qy - cy
        return w, dx * dx + dy * dy

    def _locate(self, side, t, theta, allow_project=False):
        arm = self.arms[side]
        G = 24
        tc = 0.0 if t < 0.0 else 1.0 if t > 1.0 else t
        gx = min(G - 1, int(tc * G))
        best = None
        nearest = None
        for ti in arm["grid"][gx]:
            tt, hh, uu = arm["param_tris"][ti]
            k2 = round((theta - hh[0]) / (2.0 * math.pi))
            shift = 2.0 * math.pi * k2
            y0, y1, y2 = hh[0] + shift, hh[1] + shift, hh[2] + shift
            x0, x1, x2 = tt
            den = (y1 - y2) * (x0 - x2) + (x2 - x1) * (y0 - y2)
            if abs(den) < 1e-14:
                continue
            w0 = ((y1 - y2) * (tc - x2) + (x2 - x1) * (theta - y2)) / den
            w1 = ((y2 - y0) * (tc - x2) + (x0 - x2) * (theta - y2)) / den
            w2 = 1.0 - w0 - w1
            m = min(w0, w1, w2)
            if m >= -1e-5:
                if best is None or m > best[0]:
                    best = (m, w0, w1, w2, uu)
            elif allow_project:
                w, d2 = self._closest_bary(tc, theta, ((x0, y0), (x1, y1), (x2, y2)))
                if nearest is None or d2 < nearest[0]:
                    nearest = (d2, w, uu)
        if best is not None:
            _m, w0, w1, w2, uu = best
            return (w0 * uu[0][0] + w1 * uu[1][0] + w2 * uu[2][0],
                    w0 * uu[0][1] + w1 * uu[1][1] + w2 * uu[2][1])
        if allow_project and nearest is not None:
            d2, w, uu = nearest
            self.projected += 1
            if d2 > self.max_proj:
                self.max_proj = d2
            return (w[0] * uu[0][0] + w[1] * uu[1][0] + w[2] * uu[2][0],
                    w[0] * uu[0][1] + w[1] * uu[1][1] + w[2] * uu[2][1])
        return None

    def lookup(self, side, t, theta):
        """UV de PES 2021 para el punto (t, theta) del marco cilindrico del brazo.

        Si el punto cae fuera del contorno real de la malla inner de PES 2021 (borde del
        hombro, recortado en diagonal respecto a la piel PES 2011), se usa el punto mas
        proximo de la malla en el espacio (t, theta), sin inventar coordenadas.
        """
        r = self._locate(side, t, theta, allow_project=False)
        if r is None:
            r = self._locate(side, t, theta, allow_project=True)
        if r is None:
            raise ValueError("punto fuera del inner PES 2021: lado %+d t=%.3f theta=%.3f" % (side, t, theta))
        return r

    def _self_test(self):
        """Cada vertice no-costura debe recuperar su UV y cada arista de costura sus dos UV."""
        maxerr = 0.0
        for side, arm in self.arms.items():
            for k, p in enumerate(arm["pts"]):
                if k in arm["seam_marks"]:
                    continue
                r = self.lookup(side, arm["t"][k], arm["th"][k])
                if r is None:
                    raise ValueError("autotest inner PES 2021: vertice sin triangulo")
                e = max(abs(r[0] - arm["uvs"][k][0]), abs(r[1] - arm["uvs"][k][1]))
                if e > maxerr:
                    maxerr = e
        if maxerr > 2e-3:
            raise ValueError("autotest UV inner PES 2021: error %.5f" % maxerr)
        self.uv_max_err = maxerr


# --------------------------------------------------------------------------- arm_axis PES 2011
def arm_axis(pts):
    lo = min(abs(p[0]) for p in pts)
    hi = max(abs(p[0]) for p in pts)
    my = sum(p[1] for p in pts) / len(pts)
    mz = sum(p[2] for p in pts) / len(pts)
    cy = []
    cz = []
    for k in range(KNOTS):
        band = [p for p in pts if abs((abs(p[0]) - lo) / (hi - lo) - k / (KNOTS - 1)) < 0.11]
        if band:
            ys = [p[1] - my for p in band]
            zs = [p[2] - mz for p in band]
            cy.append(my + (min(ys) + max(ys)) / 2.0)
            cz.append(mz + (min(zs) + max(zs)) / 2.0)
        else:
            cy.append(my)
            cz.append(mz)
    return lo, hi, cy, cz


def arm_t_theta(frame, p):
    lo, hi, cy, cz = frame
    t = (abs(p[0]) - lo) / (hi - lo)
    t = 0.0 if t < 0.0 else 1.0 if t > 1.0 else t
    k = int(t * (KNOTS - 1))
    if k > KNOTS - 2:
        k = KNOTS - 2
    s = t * (KNOTS - 1) - k
    y = cy[k] + s * (cy[k + 1] - cy[k])
    z = cz[k] + s * (cz[k + 1] - cz[k])
    theta = math.atan2(p[1] - y, p[2] - z)
    return t, theta


# --------------------------------------------------------------------------- utilidades p11m
def dominant_color(texels):
    hist = {}
    for c in texels:
        r, g, b = c & 255, (c >> 8) & 255, (c >> 16) & 255
        key = ((r >> 4) & 0xF) | ((g >> 4) & 0xF) << 4 | ((b >> 4) & 0xF) << 8
        hist[key] = hist.get(key, 0) + 1
    best = max(hist, key=lambda k: hist[k])
    r = g = b = n = 0
    for c in texels:
        cr, cg, cb = c & 255, (c >> 8) & 255, (c >> 16) & 255
        key = ((cr >> 4) & 0xF) | ((cg >> 4) & 0xF) << 4 | ((cb >> 4) & 0xF) << 8
        if key == best:
            r += cr; g += cg; b += cb; n += 1
    return (r // n, g // n, b // n)


def sample_sleeve_texels(mats, g, texs, kit_idx):
    t = texs[kit_idx]
    w, h = t["w"], t["h"]
    mip = t["mips"][0]
    texels = []
    seen = set()
    for si, sec in enumerate(g["sections"]):
        mi, i0, ic, v0, vc, topo, slot, chunk = sec
        mt = mats[mi]
        if mt["tex_index"] != kit_idx or mt["src_slot"] not in (0x68, 0x6B, 0x0):
            continue
        if mt["src_chunk"] not in (3, 4, 20, 21, 22, 23):
            continue
        vs = g["verts"][v0:v0 + vc]
        idx = g["indices"][i0:i0 + ic]
        for k in range(0, len(idx), 3):
            tri = [idx[k + j] - v0 for j in range(3)]
            uv = [vs[t_][7:9] for t_ in tri]
            px = [(u * (w - 1), v * (h - 1)) for u, v in uv]
            minx = max(0, int(min(p[0] for p in px))); maxx = min(w - 1, int(max(p[0] for p in px)) + 1)
            miny = max(0, int(min(p[1] for p in px))); maxy = min(h - 1, int(max(p[1] for p in px)) + 1)
            x0, y0 = px[0]; x1, y1 = px[1]; x2, y2 = px[2]
            den = (y1 - y2) * (x0 - x2) + (x2 - x1) * (y0 - y2)
            if abs(den) < 1e-9:
                continue
            for y in range(miny, maxy + 1):
                for x in range(minx, maxx + 1):
                    if (x, y) in seen:
                        continue
                    w0 = ((y1 - y2) * (x - x2) + (x2 - x1) * (y - y2)) / den
                    w1 = ((y2 - y0) * (x - x2) + (x0 - x2) * (y - y2)) / den
                    w2 = 1.0 - w0 - w1
                    if w0 < -0.02 or w1 < -0.02 or w2 < -0.02:
                        continue
                    seen.add((x, y))
                    o = (y * w + x) * 4
                    r, gg, b = mip[o], mip[o + 1], mip[o + 2]
                    texels.append(r | (gg << 8) | (b << 16))
    return texels


# --------------------------------------------------------------------------- principal
def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cuerpo", help="cuerpo PES 2011 .p11m con textura de kit (p. ej. assets/bodies/ID.p11m)")
    ap.add_argument("--origen", required=True, help=".p11m completo del mismo cuerpo (assets/players_ps2/bodies/ID.p11m)")
    ap.add_argument("--salida", required=True)
    ap.add_argument("--inner2021", default=DEF_INNER2021, help="inner.fmdl de PES 2021 (malla accessory)")
    ap.add_argument("--nrm2021", default=DEF_NRM2021, help="accessory_nrm.ftex (dt00 PES 2021) o PNG")
    ap.add_argument("--resumen", action="store_true")
    a = ap.parse_args()
    for pth in (a.inner2021, a.nrm2021):
        if not os.path.isfile(pth):
            sys.exit("falta %s (ver --inner2021/--nrm2021)" % pth)
    uvmap = Inner2021UV(a.inner2021)
    nw, nh, nalpha, ngreen = load_accessory_nrm(a.nrm2021)
    shade_tex = make_shade_texture(nw, nh, nalpha, ngreen)

    m = P.read_p11m(a.cuerpo)
    g = P.parse_geom(P.block_of(m, P.T_GEOM, 1))
    mats = P.parse_matl(P.block_of(m, P.T_MATL, 1))
    texs = P.parse_tex(P.block_of(m, P.T_TEX, 1))
    mo = P.read_p11m(a.origen)
    go = P.parse_geom(P.block_of(mo, P.T_GEOM, 1))
    matso = P.parse_matl(P.block_of(mo, P.T_MATL, 1))
    if any(x["src_slot"] == 0x65 and x["src_chunk"] in (54, 55) for x in mats):
        sys.exit("el cuerpo ya tiene inner (0x65 c54/c55)")
    tiene_28 = any(x["src_slot"] == 0x65 and x["src_chunk"] in (28, 29) for x in mats)
    kit_idx = next((x["tex_index"] for x in mats
                    if x["tex_index"] != 0xFFFFFFFF and x["src_slot"] in (0x68, 0x6B, 0x0)), None)
    if kit_idx is None:
        sys.exit("el cuerpo no tiene textura de kit embebida")
    src = {}
    for sec in go["sections"]:
        mt = matso[sec[0]]
        if mt["src_slot"] == 0x65 and mt["src_chunk"] in (4, 22, 23, 26, 27):
            src.setdefault(mt["src_chunk"], []).append(sec)
    if set(src) != {4, 22, 23, 26, 27}:
        sys.exit("faltan secciones de piel fuente c04/c22/c23/c26/c27 en --origen")
    color = dominant_color(sample_sleeve_texels(mats, g, texs, kit_idx))
    rgba = bytearray(ATLAS_W * ATLAS_H * 4)
    for i in range(ATLAS_W * ATLAS_H):
        s = shade_tex[i]
        rgba[4 * i] = min(255, color[0] * s // 160)
        rgba[4 * i + 1] = min(255, color[1] * s // 160)
        rgba[4 * i + 2] = min(255, color[2] * s // 160)
        rgba[4 * i + 3] = 255
    new_tex = {"tex_id": 0x494E4E52, "w": ATLAS_W, "h": ATLAS_H, "format": 0, "variant": 0,
               "mips": make_mips(ATLAS_W, ATLAS_H, bytes(rgba))}
    new_tex_idx = len(texs)
    verts = list(g["verts"])
    indices = []
    secs = []
    for sec in g["sections"]:
        mi, i0, ic, v0, vc, topo, slot, chunk = sec
        ni0 = len(indices)
        indices.extend(g["indices"][i0:i0 + ic])
        secs.append((mi, ni0, ic, v0, vc, topo, slot, chunk))

    def src_sections(chunks):
        out = []
        for c in chunks:
            for sec in src[c]:
                mi, i0, ic, v0, vc, topo, slot, chunk = sec
                out.append((i0, ic, v0, vc))
        return out

    all_pts = []
    for c in (4, 22, 23, 26, 27):
        for sec in src[c]:
            v0, vc = sec[3], sec[4]
            all_pts.extend((v[0], v[1], v[2]) for v in go["verts"][v0:v0 + vc])
    frame = arm_axis(all_pts)
    corte_pos = None
    corte_neg = None
    for sec in go["sections"]:
        mt = matso[sec[0]]
        if mt["src_slot"] == 0x65 and mt["src_chunk"] in (28, 29):
            for v in range(sec[3], sec[3] + sec[4]):
                xv = go["verts"][v][0]
                if xv > 0:
                    corte_pos = xv if corte_pos is None else min(corte_pos, xv)
                else:
                    corte_neg = xv if corte_neg is None else max(corte_neg, xv)
    if corte_pos is None:
        corte_pos = INNER_CUFF
    if corte_neg is None:
        corte_neg = -INNER_CUFF

    def dent_corte(x):
        return (x <= corte_pos) if x >= 0 else (x >= corte_neg)

    def vfields(v):
        return list(v)

    def mix_v(a_v, b_v, s):
        vals = []
        for k in range(3):
            vals.append(a_v[k] + s * (b_v[k] - a_v[k]))
        nrm = [a_v[3 + k] + s * (b_v[3 + k] - a_v[3 + k]) for k in range(3)]
        uv = [a_v[7 + k] + s * (b_v[7 + k] - a_v[7 + k]) for k in range(2)]
        rgba = [int(a_v[9 + k] + s * (b_v[9 + k] - a_v[9 + k]) + 0.5) for k in range(4)]
        wj = {}
        for src_v, f in ((a_v, 1.0 - s), (b_v, s)):
            for k in range(4):
                j = src_v[13 + k]; w = src_v[17 + k] * f
                if w > 0:
                    wj[j] = wj.get(j, 0.0) + w
        top = sorted(wj.items(), key=lambda kv: -kv[1])[:4]
        tot = sum(w for _, w in top) or 1.0
        joints = [0, 0, 0, 0]; weights = [0, 0, 0, 0]
        left = 4096
        for k, (j, w) in enumerate(top):
            q = left if k == len(top) - 1 else int(round(w * 4096.0 / tot))
            joints[k] = j; weights[k] = q; left -= q
        return (vals[0], vals[1], vals[2],
                int(round(nrm[0])), int(round(nrm[1])), int(round(nrm[2])), 0,
                uv[0], uv[1], rgba[0], rgba[1], rgba[2], rgba[3],
                joints[0], joints[1], joints[2], joints[3],
                weights[0], weights[1], weights[2], weights[3])

    stats = {"fuera": 0, "cortes": 0, "maxerr": uvmap.uv_max_err}
    U0, U1, V0, V1 = uvmap.uvrect

    def emit_tri(side, tri_fields, tri_tt, tri_th):
        nonlocal indices, verts
        uvs = []
        for k in range(3):
            try:
                uu, vv = atlas_uv(side, tri_tt[k], tri_th[k])
            except ValueError:
                stats["fuera"] += 1
                uu, vv = 0.0, 0.0
            uvs.append((uu, vv))
        if len({(round(q[0], 3), round(q[1], 3), round(q[2], 3)) for q in tri_fields}) < 3:
            return 0
        base = len(verts)
        for q, (uu, vv) in zip(tri_fields, uvs):
            verts.append((q[0], q[1], q[2], q[3], q[4], q[5], q[6],
                          uu, vv, q[9], q[10], q[11], q[12],
                          q[13], q[14], q[15], q[16],
                          q[17], q[18], q[19], q[20]))
        indices.extend((base, base + 1, base + 2))
        return 1

    def atlas_uv(side, t, th):
        u, v = uvmap.lookup(side, t, th)
        return ((u - U0) / (U1 - U0), (v - V0) / (V1 - V0))

    def add_tri(fields):
        """Anade un triangulo de piel (3 campos) con UV de PES 2021, cortando la costura."""
        nonlocal indices, verts
        xs = [q[0] for q in fields]
        side = 1 if sum(xs) >= 0 else -1
        tt = []
        ths = []
        tps = []
        for q in fields:
            t, th = arm_t_theta(frame, q)
            tt.append(t); ths.append(th)
            tps.append(uvmap.theta_p(side, t, th))
        if max(tps) - min(tps) <= math.pi:
            return emit_tri(side, fields, tt, ths)
        stats["cortes"] += 1
        # cruza la costura: desenrollar sumando 2*pi a los theta' bajos y cortar en 2*pi
        tp2 = [p + 2.0 * math.pi if p < math.pi else p for p in tps]
        poly = [(fields[k], tt[k], ths[k], tp2[k], False) for k in range(3)]
        pieces = []
        for keep_le in (True, False):
            out = []
            n = len(poly)
            for i in range(n):
                a = poly[i]; b = poly[(i + 1) % n]
                ina = (a[3] <= 2.0 * math.pi + 1e-12) if keep_le else (a[3] >= 2.0 * math.pi - 1e-12)
                inb = (b[3] <= 2.0 * math.pi + 1e-12) if keep_le else (b[3] >= 2.0 * math.pi - 1e-12)
                if ina:
                    out.append(a)
                if ina != inb:
                    s = (2.0 * math.pi - a[3]) / (b[3] - a[3])
                    f = mix_v(a[0], b[0], s)
                    tf, thf = arm_t_theta(frame, f)
                    out.append((f, tf, thf, 2.0 * math.pi, True))
            if len(out) >= 3:
                pieces.append((out, keep_le))
        add = 0
        for out, keep_le in pieces:
            # el lado A (theta'=0+) es el que se paso de 2*pi: >2pi; el B queda <=2pi
            mean_tp = sum(v[3] for v in out) / len(out)
            is_a = (mean_tp > 2.0 * math.pi) if abs(mean_tp - 2.0 * math.pi) > 1e-9 else (not keep_le)
            for i in range(1, len(out) - 1):
                tri = [out[0], out[i], out[i + 1]]
                fields3 = []
                t3 = []
                th3 = []
                for f, tf, thf, tpv, boundary in tri:
                    fields3.append(f)
                    t3.append(tf)
                    if boundary:
                        # muestrear justo al lado correcto de la costura
                        st = uvmap.seam_theta(side, tf)
                        th3.append(st + 1e-4 if is_a else st - 1e-4)
                    else:
                        th3.append(thf)
                add += emit_tri(side, fields3, t3, th3)
        return add

    def add_inner_section(chunks, cat, clip_cuff):
        nonlocal verts, indices
        base_v = len(verts); base_i = len(indices); ntri_added = 0
        for i0, ic, v0, vc in src_sections(chunks):
            idx = go["indices"][i0:i0 + ic]
            for k in range(0, len(idx), 3):
                tri = [idx[k + j] - v0 for j in range(3)]
                vs = [go["verts"][v0 + t] for t in tri]
                fields = [vfields(v) for v in vs]
                if clip_cuff:
                    poly = []
                    for e in range(3):
                        i = fields[e]; j = fields[(e + 1) % 3]
                        ini = dent_corte(i[0]); inj = dent_corte(j[0])
                        if ini:
                            poly.append(i)
                        if ini != inj and i[0] * j[0] >= 0:
                            b = corte_pos if i[0] >= 0 else corte_neg
                            poly.append(mix_v(i, j, (b - i[0]) / (j[0] - i[0])))
                    if len(poly) < 3:
                        continue
                    tris = [(poly[0], poly[t], poly[t + 1]) for t in range(1, len(poly) - 1)]
                else:
                    tris = [(fields[0], fields[1], fields[2])]
                for tri_v in tris:
                    ntri_added += add_tri(tri_v)
        secs.append((len(mats2) - 1, base_i, len(indices) - base_i, base_v, len(verts) - base_v,
                     3, 0x65, cat))
        return len(verts) - base_v, ntri_added

    mats2 = [(x["name"], x["shader"], x["blend"], x["atest_ref"], x["cull"], x["tex_index"],
              x["flags"], x["src_tex_id"], x["src_slot"], x["src_chunk"],
              tuple(x["base_color"])) for x in mats]
    mats2.append(("n0065_c54_inner", 0, 1, 1, 1, new_tex_idx, 0, 0, 0x65, 54, (1.0, 1.0, 1.0, 1.0)))
    v54, t54 = add_inner_section((4, 22, 23), 54, False)
    mats2.append(("n0065_c55_inner", 0, 1, 1, 1, new_tex_idx, 0, 0, 0x65, 55, (1.0, 1.0, 1.0, 1.0)))
    v55, t55 = add_inner_section((26, 27), 55, True)
    v56 = t56 = 0
    notas_inner = "0x65 c54 (brazo) + c55 (muneca hasta c28/c29: %.3f/%.3f)" % (corte_pos, corte_neg)
    if not tiene_28:
        skin_tex = next((x["tex_index"] for x in mats if x["src_slot"] == 0x65 and x["tex_index"] != 0xFFFFFFFF), None)
        if skin_tex is None:
            sys.exit("el cuerpo no tiene piel c28/c29 ni textura de piel para el tramo tras el puno")
        mats2.append(("n0065_c56_inner_wrist", 0, 1, 1, 1, skin_tex, 0, 0, 0x65, 56, (1.0, 1.0, 1.0, 1.0)))
        base_v56 = len(verts); base_i56 = len(indices); nt56 = 0
        for i0, ic, v0, vc in src_sections((26, 27)):
            idx = go["indices"][i0:i0 + ic]
            for k in range(0, len(idx), 3):
                tri = [idx[k + j] - v0 for j in range(3)]
                fs = [vfields(go["verts"][v0 + t]) for t in tri]
                poly = []
                for e in range(3):
                    i = fs[e]; j = fs[(e + 1) % 3]
                    ini = not dent_corte(i[0]); inj = not dent_corte(j[0])
                    if ini:
                        poly.append(i)
                    if ini != inj and i[0] * j[0] >= 0:
                        b = corte_pos if i[0] >= 0 else corte_neg
                        poly.append(mix_v(i, j, (b - i[0]) / (j[0] - i[0])))
                if len(poly) < 3:
                    continue
                for t in range(1, len(poly) - 1):
                    for q in (poly[0], poly[t], poly[t + 1]):
                        verts.append((q[0], q[1], q[2], q[3], q[4], q[5], q[6], q[7], q[8],
                                      q[9], q[10], q[11], q[12], q[13], q[14], q[15], q[16],
                                      q[17], q[18], q[19], q[20]))
                    indices.extend((len(verts) - 3, len(verts) - 2, len(verts) - 1))
                    nt56 += 1
        if nt56:
            secs.append((len(mats2) - 1, base_i56, len(indices) - base_i56, base_v56,
                         len(verts) - base_v56, 3, 0x65, 56))
            v56, t56 = len(verts) - base_v56, nt56
            notas_inner += " + c56 (piel tras puño, generada de c26/c27)"
    if stats["fuera"]:
        sys.exit("inner: %d triangulos sin UV de PES 2021 (fuera de la malla inner.fmdl)" % stats["fuera"])
    texs2 = [(t["tex_id"], t["w"], t["h"], t["format"], t["variant"], list(t["mips"])) for t in texs]
    texs2.append((new_tex["tex_id"], new_tex["w"], new_tex["h"], new_tex["format"],
                  new_tex["variant"], list(new_tex["mips"])))
    used = set()
    for s in secs:
        used.update(range(s[3], s[3] + s[4]))
    mn = tuple(min(verts[i][k] for i in used) for k in range(3))
    mx = tuple(max(verts[i][k] for i in used) for k in range(3))
    meta = [
        ("formato", "P11M 1"), ("tipo", "jugador_cuerpo_inner_pes6"),
        ("color_manga", "%02x%02x%02x" % color),
        ("inner", notas_inner),
        ("arrugas", "PES2021 accessory_nrm UV real inner.fmdl"),
    ]
    blocks = [
        (P.T_GEOM, 1, P.build_geom(verts, indices, secs, vertex_format=1)),
        (P.T_MATL, 1, P.build_matl(mats2)),
        (P.T_TEX, 1, P.build_tex(texs2)),
        (P.T_SKEL, 1, P.block_of(m, P.T_SKEL, 1)),
        (P.T_BOUNDS, 1, P.build_bounds(mn, mx)),
        (P.T_META, 1, P.build_meta(meta)),
    ]
    raw = P.pack_p11m(blocks, flags=P.FLAG_SKIN)
    open(a.salida, "wb").write(raw)
    ver, fl, bl = P.unpack_p11m(raw)
    model = {"version": ver, "flags": fl, "size": len(raw), "blocks": {}}
    for typ, bver, data, off, size in bl:
        model["blocks"].setdefault(typ, []).append(
            {"version": bver, "data": data, "offset": off, "size": size})
    errs, _ = P.validate(model)
    if errs:
        sys.exit("P11M invalido: " + "; ".join(errs))
    print("%s: inner PES6+PES2021, color manga #%02x%02x%02x, c54 %d v/%d t, c55 %d v/%d t%s, %d B" % (
        a.salida, color[0], color[1], color[2], v54, t54, v55, t55,
        (", c56 %d v/%d t" % (v56, t56)) if t56 else "", len(raw)))
    if a.resumen:
        print("  frame brazo: |x| %.1f..%.1f, corte c55: %.3f / %.3f" % (frame[0], frame[1], corte_pos, corte_neg))
        print("  atlas UV PES2021: u %.5f..%.5f, v %.5f..%.5f; autotest UV err %.5f; costura: %d tri partidos, %d muestras proyectadas (max dist %.5f)" % (
            U0, U1, V0, V1, stats["maxerr"], stats["cortes"], uvmap.projected, math.sqrt(uvmap.max_proj)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
