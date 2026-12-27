#!/usr/bin/env python3
"""Convierte el cuerpo original PES 2011 PSP (entrada 1220 de 0TEXT.cpk) a un .p11m
de vista previa en pose bind, con colores planos por nodo, para compararlo con los
cuerpos PES 2011 PS2.

Usa los lectores probados de PES-PSP (pes6_models/pes6_malla):
  - entrada 1220 extraida de 0TEXT.cpk como fichero .bin (formato contenedor cpk),
    p. ej. en ~/PES2011-RECOMP-PSP/tmp/psp_models/1220.bin;
  - posiciones int16/32768*2048 (raw/16, misma escala que PS2), bind world de la
    tabla 1 (+0x80) ponderado por CALL/slots (misma matematica que psp_malla.py
    pero con la escala correcta: raw/32 dejaba el cuerpo a media anchura);
  - configuracion manga corta (--config corta): camiseta 0x68 c00/c30/c04 + torso,
    manga corta 0x82 c04 / 0x6b c04+c22, piel 0x65 c00/c04/c05/c09/c11/c22/c23/
    c25/c26/c27/c30, pantalon/cintas 0x68 c07/c08/c09/c10/c12/c24 y 0x71 c11,
    botin 0x70 c00 y manos fijas chunks 12 (derecha, hueso 18) y 17 (izquierda,
    hueso 17). Los trozos sin CALL de manos se colocan con el bind del hueso de su
    lado; el resto de trozos sin CALL no se incluyen.
  - colores planos para comparar SOLO geometria: piel (0.80,0.62,0.50), kit
    (0.72,0.10,0.13), botin (0.15,0.15,0.18), resto gris claro. Textura blanca 4x4.
  - SKEL: se reutiliza el bloque SKEL de un cuerpo PS2 (19 huesos, mismo bind);
    todos los vertices van con joint 0 y peso 4096 porque las posiciones ya estan
    en bind world (el render en pose bind no altera la geometria).

Requiere ~/PES-PSP/kitserver11/tools (pes6_models.py, pes6_port, psp_malla.py,
quitar_manos_fijas.py) y los modulos de PES2011-RECOMP-PSP/tools.

Uso:
  psp_cuerpo_previa.py ENTRADA_1220.bin --salida psp_1220_corta.p11m
      [--config corta|larga] [--skel assets/bodies/1232.p11m]
"""
import argparse
import math
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
PES_PSP = os.path.expanduser("~/PES-PSP")
for p in (HERE,
          os.path.join(PES_PSP, "kitserver11", "tools"),
          os.path.join(PES_PSP, "kitserver11", "tools", "pes6_port"),
          os.path.join(PES_PSP, "pes2011-ramdump", "tools", "comparar"),
          os.path.join(PES_PSP, "pes2011-ramdump", "tools", "kits"),
          os.path.join(PES_PSP, "pes2011-ramdump", "tools", "caras"),
          os.path.join(PES_PSP, "pes2011-ramdump", "tools", "analisis")):
    sys.path.insert(0, p)
import p11m as P  # noqa: E402
from estadio_a_p11m import make_mips  # noqa: E402
import psp_malla as M  # noqa: E402
import quitar_manos_fijas as Q  # noqa: E402

PIEL = (0.80, 0.62, 0.50, 1.0)
KIT = (0.72, 0.10, 0.13, 1.0)
BOTIN = (0.15, 0.15, 0.18, 1.0)
OTRO = (0.85, 0.85, 0.85, 1.0)

SEL_CORTA = {
    (0x68, 0): True, (0x68, 30): True, (0x68, 4): True,
    (0x68, 9): True, (0x68, 10): True, (0x68, 12): True, (0x68, 24): True,
    (0x68, 7): True, (0x68, 8): True,
    (0x82, 4): True, (0x6b, 4): True, (0x6b, 22): True,
    (0x65, 0): True, (0x65, 4): True, (0x65, 5): True, (0x65, 9): True,
    (0x65, 11): True, (0x65, 22): True, (0x65, 23): True, (0x65, 25): True,
    (0x65, 26): True, (0x65, 27): True, (0x65, 30): True,
    (0x71, 11): True, (0x70, 0): True,
}


def mv(A, v):
    return [sum(A[i][k] * v[k] for k in range(3)) for i in range(3)]


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("bin", help="entrada 1220 extraida de 0TEXT.cpk (.bin contenedor cpk)")
    ap.add_argument("--salida", required=True, help=".p11m de salida")
    ap.add_argument("--config", choices=("corta", "larga"), default="corta")
    ap.add_argument("--skel", default=os.path.join(HERE, "..", "assets", "bodies", "1232.p11m"),
                    help="cuerpo .p11m del que tomar el bloque SKEL de 19 huesos")
    a = ap.parse_args()
    carpeta = os.path.dirname(os.path.abspath(a.bin))
    nombre = os.path.basename(a.bin)
    base = os.path.splitext(nombre)[0]
    if not base.isdigit():
        sys.exit("el fichero debe llamarse <id>.bin (p. ej. 1220.bin)")
    eid = int(base)
    m = M.cargar_modelo(carpeta, eid)
    v21 = struct.unpack_from("<21I", m, 0)
    nn, no = v21[14], v21[15]
    nodos = struct.unpack_from("<%dI" % nn, m, no)
    tz = list(Q.trozos(m))
    cu = M.Cuerpo(carpeta, eid)
    sel = []
    meta = []
    for k, c in enumerate(cu.ch):
        off, size, idx = tz[k]
        node = nodos[idx] if idx < nn else None
        cat = m[off + 0x43]
        meta.append((node, cat))
        if a.config == "corta":
            if SEL_CORTA.get((node, cat)):
                sel.append(k)
        else:
            # manga larga: mangas 0x68 c03 y 0x6b c03/c20; piel del mismo conjunto
            if (node, cat) in ((0x68, 0), (0x68, 30), (0x68, 3), (0x6b, 3), (0x6b, 20),
                               (0x68, 9), (0x68, 10), (0x68, 12), (0x68, 24),
                               (0x70, 0), (0x71, 11)) or node == 0x65:
                sel.append(k)
    sel += [12, 17]

    verts = []
    indices = []
    secs = []
    mats = []
    matidx = {}
    mips = make_mips(4, 4, bytes([255, 255, 255, 255]) * 16)

    def color(node):
        if node == 0x65:
            return PIEL
        if node in (0x68, 0x6B, 0x82):
            return KIT
        if node == 0x70:
            return BOTIN
        return OTRO

    for k in sorted(sel):
        node, cat = meta[k]
        c = cu.ch[k]
        if not c["verts"] or not c["tris"]:
            continue
        pos = []
        if k in (12, 17):
            bone = 18 if k == 12 else 17
            for v in c["verts"]:
                loc = [x * 32768 / 16.0 for x in v["p"]]
                pos.append([mv(cu.Rb[bone], loc)[i] + cu.Tb[bone][i] for i in range(3)])
        elif not c["calls"]:
            continue
        else:
            for v in c["verts"]:
                loc = [x * 32768 / 16.0 for x in v["p"]]
                ws = v.get("w", [1.0])
                acc = [0.0, 0.0, 0.0]
                tot = 0.0
                for j, wj in enumerate(ws):
                    if wj <= 0 or j >= len(c["calls"]):
                        continue
                    kk = c["calls"][j]
                    marco = kk if kk < 19 else cu.pares[kk - 19][0]
                    wb = [mv(cu.Rb[marco], loc)[i] + cu.Tb[marco][i] for i in range(3)]
                    for i in range(3):
                        acc[i] += wj * wb[i]
                    tot += wj
                pos.append([acc[i] / tot for i in range(3)] if tot > 1e-9 else wb)
        tris = list(c["tris"])
        nrm = [[0.0, 0.0, 0.0] for _ in pos]
        for ia, ib, ic in tris:
            p0, p1, p2 = pos[ia], pos[ib], pos[ic]
            ux, uy, uz = p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2]
            vx, vy, vz = p2[0] - p0[0], p2[1] - p0[1], p2[2] - p0[2]
            nx, ny, nz = uy * vz - uz * vy, uz * vx - ux * vz, ux * vy - uy * vx
            for v in (ia, ib, ic):
                nrm[v][0] += nx; nrm[v][1] += ny; nrm[v][2] += nz
        key = (node, cat)
        if key not in matidx:
            matidx[key] = len(mats)
            mats.append(("n%04x_c%02d" % (node, cat), 0, 1, 1, 1, 0, 0, 0, node, cat, color(node)))
        mi = matidx[key]
        v0, i0 = len(verts), len(indices)
        for p, n in zip(pos, nrm):
            ln = math.sqrt(n[0] ** 2 + n[1] ** 2 + n[2] ** 2) or 1.0
            verts.append((p[0], p[1], p[2],
                          int(round(n[0] / ln * 32767)), int(round(n[1] / ln * 32767)),
                          int(round(n[2] / ln * 32767)), 0, 0.0, 0.0, 255, 255, 255, 255,
                          0, 0, 0, 0, 4096, 0, 0, 0))
        for ia, ib, ic in tris:
            indices.extend((v0 + ia, v0 + ib, v0 + ic))
        secs.append((mi, i0, len(indices) - i0, v0, len(verts) - v0, 3, node, cat))
    skel = P.block_of(P.read_p11m(a.skel), P.T_SKEL, 1)
    used = set()
    for s in secs:
        used.update(range(s[3], s[3] + s[4]))
    mn = tuple(min(verts[i][k] for i in used) for k in range(3))
    mx = tuple(max(verts[i][k] for i in used) for k in range(3))
    blocks = [
        (P.T_GEOM, 1, P.build_geom(verts, indices, secs, vertex_format=1)),
        (P.T_MATL, 1, P.build_matl(mats)),
        (P.T_TEX, 1, P.build_tex([(0x50535031, 4, 4, 0, 0, mips)])),
        (P.T_SKEL, 1, skel),
        (P.T_BOUNDS, 1, P.build_bounds(mn, mx)),
        (P.T_META, 1, P.build_meta([("formato", "P11M 1"),
                                    ("tipo", "psp_original_%d_manga_%s" % (eid, a.config)),
                                    ("colores", "planos: piel/kit/botin/resto")])),
    ]
    open(a.salida, "wb").write(P.pack_p11m(blocks, flags=P.FLAG_SKIN))
    print("%s: PSP %d manga %s, %d v, %d tri, %d secs, %d mats, bounds %s..%s" % (
        a.salida, eid, a.config, len(verts), len(indices) // 3, len(secs), len(mats),
        tuple(round(x, 1) for x in mn), tuple(round(x, 1) for x in mx)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
