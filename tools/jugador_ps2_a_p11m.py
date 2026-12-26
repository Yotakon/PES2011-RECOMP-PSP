#!/usr/bin/env python3
"""Convierte un cuerpo de jugador de PES 2011 PS2 (`0_text.afs`, 2011PS2) a `.p11m`.

Uso:
  jugador_ps2_a_p11m.py 0_text.afs ENTRADA SALIDA.p11m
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
    quadwords: +0 pos int16 x3 (/32 = unidades de mundo), +1 normal int16 x3 (/32767),
    +2 pesos 12 bits (nweights 0/2/4/6 = 1/2/3/4 huesos), +3 UV u16 x2 (/4096).
    Indices V4-16 (bit 15 = ADC). Rachas de ADC=0 con paridad global -> triangulos
    (regla GS, igual que kitserver11/pes6_boots_port.ps2_triangle_runs).
  - Huesos: los 19 huesos de cuerpo tienen la misma tabla 1 y padres en los 73 cuerpos
    (comprobado). Slot de tabla 1 i -> hueso i y marco i. Slot de tabla 2 j -> par
    (marco, padre) de +0x18: el cuerpo se ata al hueso padre y su punto de bind se
    transforma con la matriz de tabla 1 del marco (comprobado en los 73: L_j * T1[k]
    = T1[marco] con k unico = padre).
  - Salida `.p11m`: GEOM vfmt 1 (pos, normal, uv, color, joints, weights), MATL por
    (nodo, categoria), TEX vacio (las texturas de kit/piel son externas), SKEL de 19
    huesos (TRS local de reposo + inversa de bind), BOUNDS y META. Vertices en pose de
    bind (mundo): p = sum w_i * (M1[marco_i] * (p_local)); misma convencion que
    anim_malla.py de PES 2011: escala /32, x derecha, y arriba, -y de la posicion de
    animacion. Normales negadas (la normal de PS2 es la opuesta a la de PSP, medido en
    PES6; pendiente de contrastar en PES 2011).
  - Se omiten triangulos degenerados (indices repetidos o area nula). El bloque 1
    (LOD bajo) no se convierte en este hito.
"""
import argparse
import math
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import p11m as P  # noqa: E402
from estadio_ps2_a_p11m import Afs, entry_payload  # noqa: E402

BODY_FIRST, BODY_LAST = 1185, 1335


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


def convertir(afs, rid):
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
        key = (node_id, cat)
        if key not in mat_by_key:
            mat_by_key[key] = len(mats)
            mats.append(("n%04x_c%02d" % (node_id, cat), 0, 0, 0, 1, 0xFFFFFFFF,
                         raw_flags & 0xFFFFFF, 0, node_id, cat, (1.0, 1.0, 1.0, 1.0)))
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
                loc = (v["p"][0] / 32.0, v["p"][1] / 32.0, v["p"][2] / 32.0)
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
        ("texturas", "ninguna embebida (kit/piel externos, pendientes de empaquetar)"),
        ("chunks", len(chunks)),
        ("chunks_con_geometria", stats["trozos"]),
        ("escala_posicion", "/32 (convencion PES 2011; igual que anim_malla.py)"),
        ("uv", "u,v raw/4096"),
        ("normales", "negadas (PS2 opuesta a PSP, medido en PES6; validar en PES 2011)"),
        ("pesos", "u16 relativos sin normalizar (12 bits originales; suma 4093..4096)"),
        ("tabla2", "slots t2: marco/padre de +0x18; L_m * T1[padre] = T1[marco] comprobado"),
        ("faltan", "texturas de kit/piel, categoria/estado de material PS2 y LOD bajo"),
    ]
    blocks = [
        (P.T_GEOM, 1, P.build_geom(verts, indices, sections, vertex_format=1)),
        (P.T_MATL, 1, P.build_matl(mats)),
        (P.T_TEX, 1, P.build_tex([])),
        (P.T_SKEL, 1, P.build_skel(sk["bones"])),
        (P.T_BOUNDS, 1, P.build_bounds(mn, mx)),
        (P.T_META, 1, P.build_meta(kv)),
    ]
    raw = P.pack_p11m(blocks, flags=P.FLAG_SKIN)
    return raw, dict(id=rid, verts=len(verts), tris=len(indices) // 3,
                     sections=len(sections), mats=len(mats), deg=stats["tris_deg"],
                     tam=len(raw), bounds=(mn, mx))


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("afs", nargs="?", help="0_text.afs de PES 2011 PS2 (2011PS2)")
    ap.add_argument("id", nargs="?", help="ID de entrada del cuerpo (1185..1335)")
    ap.add_argument("salida", nargs="?", help="salida .p11m")
    ap.add_argument("--lista", action="store_true", help="lista los cuerpos reales del AFS")
    ap.add_argument("--todos", metavar="DIR", help="convierte los cuerpos reales a DIR/<ID>.p11m")
    ap.add_argument("--resumen", action="store_true", help="imprime una linea por cuerpo")
    a = ap.parse_args()
    if not a.afs:
        ap.error("hace falta 0_text.afs")
    afs = Afs(a.afs)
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
                raw, info = convertir(afs, rid)
                ruta = os.path.join(a.todos, "%d.p11m" % rid)
                open(ruta, "wb").write(raw)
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
    raw, info = convertir(afs, int(a.id))
    open(a.salida, "wb").write(raw)
    print("ID %d -> %s: %d verts, %d tris, %d secs, %d mats, %d B (degenerados omitidos %d)" % (
        info["id"], a.salida, info["verts"], info["tris"], info["sections"],
        info["mats"], info["tam"], info["deg"]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
