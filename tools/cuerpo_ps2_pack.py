#!/usr/bin/env python3
"""Convierte el cuerpo PS2 a .p11m para dibujarlo en lugar del cuerpo PSP (runtime/common/ge_cuerpo.c).

Salida (assets/body; contiene datos del juego, no se versiona):
  ID.p11m       cuerpo PS2 ID (sustituye al PSP ID+33): sus piezas y el bloque PSPM con los trozos
                PSP que sustituyen (bytes de vertice, huesos e inversas de bind)
  manos_deformables.p11m            manos (PS2 6246) con sus 9 formas en MORPH
  guantes_portero_deformables.p11m  guante de portero con sus 9 formas; el puno (0x7b c31) va en cada cuerpo

MANOS.p11m y GUANTES.p11m de entrada van con sus *_forma{1..9}.p11m (manos_ps2_a_p11m.py --forma).

Uso: cuerpo_ps2_pack.py DIR_CON_N.bin MANOS.p11m GUANTES.p11m SALIDA_DIR 1220:PS2_1187.p11m [N:PS2.p11m ...]
Requiere el repo PES-PSP en ~/PES-PSP (psp_malla, quitar_manos_fijas).
"""
import os
import struct
import sys

import numpy as np

AQUI = os.path.dirname(os.path.abspath(__file__))
PSP = os.path.expanduser("~/PES-PSP")
for p in ("kitserver11/tools", "kitserver11/tools/pes6_port", "pes2011-ramdump/tools/comparar",
          "pes2011-ramdump/tools/analisis"):
    sys.path.insert(0, os.path.join(PSP, p))
sys.path.insert(0, AQUI)
import pes6_models as PM  # noqa: E402
import psp_malla as M  # noqa: E402
import quitar_manos_fijas as Q  # noqa: E402
import p11m as P  # noqa: E402

PIEL, KIT, BOTIN, GUANTE = 0, 1, 2, 3
CLASE = {0x65: PIEL, 0x68: KIT, 0x6B: KIT, 0x6C: KIT, 0x71: KIT, 0x70: BOTIN, 0x7B: GUANTE}
MANO = 0x100  # categoria de las manos deformables: MANO + hueso (17 o 18)
PSP_PS2 = 33  # el cuerpo PSP N es el PS2 N-33
LIB_PROPIA, LIB_MANOS, LIB_GUANTE = 0, 1, 2  # archivo donde esta la pieza PS2 de un trozo
NFORMAS = 9   # formas de 6246 = canales de mano del juego; el motor las mezcla con sus pesos


def trozos_psp(carpeta, modelo):
    m = M.cargar_modelo(carpeta, modelo)
    v21 = struct.unpack_from("<21I", m, 0)
    nodos = struct.unpack_from("<%dI" % v21[14], m, v21[15])
    for (off, _, idx), ch in zip(Q.trozos(m), M.trozos(m)):
        start = struct.unpack_from("<I", m, off + 0x30)[0]
        p = off + (start if 0x80 <= start <= 0xB0 and start % 4 == 0 else 0xB0)
        vt = org = va = 0
        while True:
            w = struct.unpack_from("<I", m, p)[0]
            c, a = w >> 24, w & 0xFFFFFF
            if c == 0x12:
                vt = a
            elif c == 0x14:
                org = p
            elif c == 0x01:
                va = a
            elif c == 0x0B:
                break
            p += 4
        vsz = PM.vtype_layout(vt)[0]
        ini = org + va
        yield nodos[idx], m[off + 0x43], vt, vsz, m[ini:ini + len(ch["verts"]) * vsz], ch["calls"]


def main():
    carpeta, manos, guantes, salida = sys.argv[1:5]
    pares = [(int(a.split(":")[0]), a.split(":", 1)[1]) for a in sys.argv[5:]]
    assert 1 <= len(pares) <= 128
    piezas = []          # (nodo, cat, [vertices])
    indice = {}          # (nodo, cat, bytes) -> numero de pieza, para no repetirlas

    def anadir(fichero, es_mano, es_guante=False, unica=False):
        g = P.parse_geom(P.block_of(P.read_p11m(fichero), 1))
        secciones = {}
        for s in g["sections"]:
            nodo, cat = s[6], s[7]
            if es_guante:
                cat = 1  # los dos guantes PS2 sustituyen a la pieza PSP 0x7b c01
            elif nodo == 0x7B and cat != 31:
                continue  # guante estatico del cuerpo PS2: no se carga (si su puno, c31)
            if nodo not in CLASE or (es_mano and nodo != 0x65):
                continue
            tris = np.array(g["indices"][s[1]:s[1] + s[2]]).reshape(-1, 3)
            if nodo == 0x70 and cat == 37:
                cat = 0  # tacos PS2: PSP no tiene esa pieza; van con la bota (misma textura)
            if es_mano:
                cat = MANO + int(max(g["verts"][tris[0][0]][13:17], key=int))
            elif nodo == 0x65 and cat in (2, 32):
                continue  # manos fijas del cuerpo: el juego usa la mano deformable
            lst = secciones.setdefault((nodo, cat), [])
            for i in tris.ravel():
                v = g["verts"][i]
                j, w = v[13:17], v[17:21]
                tot = float(sum(w))
                lst.append(struct.pack("<8f4B4f", v[7], v[8], v[3], v[4], v[5], v[0], v[1], v[2],
                                       *[int(x) for x in j], *[x / tot for x in w]))
        mapa = {}
        for (nodo, cat), lst in sorted(secciones.items()):
            clave = (nodo, cat, b"".join(lst))
            if unica:  # copia temporal de una forma: se quita despues
                mapa[(nodo, cat)] = len(piezas)
                piezas.append((nodo, cat, lst))
                continue
            if clave not in indice:
                indice[clave] = len(piezas)
                piezas.append((nodo, cat, lst))
            mapa[(nodo, cat)] = indice[clave]
        return mapa

    mapas = [anadir(f, False) for _, f in pares]
    mano = anadir(manos, True)
    guante = anadir(guantes, False, True)
    assert list(guante) == [(0x7B, 1)]
    # formas: la misma conversion con la forma puesta; se guarda la diferencia de posicion
    deltas = {}  # pieza deformable -> NFORMAS x [dx, dy, dz por vertice]
    base = len(piezas)
    for fichero, mapa, es_mano in ((manos, mano, True), (guantes, guante, False)):
        for forma in range(1, NFORMAS + 1):
            otra = "%s_forma%d.p11m" % (fichero[:-len(".p11m")], forma)
            for clave, i in anadir(otra, es_mano, not es_mano, unica=True).items():
                b = np.frombuffer(b"".join(piezas[mapa[clave]][2]), np.uint8).reshape(-1, 52)
                v = np.frombuffer(b"".join(piezas[i][2]), np.uint8).reshape(-1, 52)
                assert b.shape == v.shape and (b[:, :8] == v[:, :8]).all() and (b[:, 32:] == v[:, 32:]).all()
                d = (np.frombuffer(v[:, 20:32].tobytes(), "<f4") - np.frombuffer(b[:, 20:32].tobytes(), "<f4"))
                deltas.setdefault(mapa[clave], []).append(d.reshape(-1, 3))
    del piezas[base:]

    os.makedirs(salida, exist_ok=True)
    lib_manos = sorted(set(mano.values()))
    escribir(os.path.join(salida, "manos_deformables.p11m"), [piezas[i] for i in lib_manos],
             [deltas[i] for i in lib_manos])
    g = guante[(0x7B, 1)]
    escribir(os.path.join(salida, "guantes_portero_deformables.p11m"), [piezas[g]], [deltas[g]])

    for n, (modelo, _) in enumerate(pares):
        cu = M.Cuerpo(carpeta, modelo)

        def inv(hueso):
            a = np.eye(4)
            a[:3, :3] = np.array(cu.Rb[hueso])
            a[:3, 3] = cu.Tb[hueso]
            return np.linalg.inv(a @ np.diag([2048.0, 2048, 2048, 1]))[:3].astype("<f4")

        m = M.cargar_modelo(carpeta, modelo)

        def par(s):
            # la tabla de pares (marco, padre) esta en +0x570; algun cuerpo tiene mas de 20
            marco, padre = struct.unpack_from("<2H", m, 0x570 + 4 * (s - 19))
            assert 0 < padre < 19 and marco < 19, (modelo, s, marco, padre)
            return marco, padre

        secciones = []  # piezas de este cuerpo; en el guante va solo el puno (c31)
        seccion = {}

        def propia(i):
            if i not in seccion:
                seccion[i] = len(secciones)
                secciones.append(piezas[i])
            return seccion[i]

        registros = []
        for k, (nodo, cat, vt, vsz, raw, calls) in enumerate(trozos_psp(carpeta, modelo)):
            slots, hueso_mano = [], 0
            if not calls and nodo == 0x65 and 31 <= cat <= 40:
                hueso_mano = 17 if cat <= 35 else 18
                slots = [(hueso_mano, hueso_mano)]
            else:
                for s in calls[:8]:
                    slots.append((s, s) if s < 19 else par(s))
            if hueso_mano:
                lib, sec = LIB_MANOS, lib_manos.index(mano[(0x65, MANO + hueso_mano)])
            elif (nodo, cat) == (0x7B, 1):
                puno = mapas[n].get((0x7B, 31))  # la PS2 1190 no trae 0x7b: guante solo
                lib, sec = LIB_GUANTE, -1 if puno is None else propia(puno)
            elif (nodo, cat) in mapas[n] and (nodo, cat) != (0x7B, 31):
                lib, sec = LIB_PROPIA, propia(mapas[n][(nodo, cat)])
            else:
                lib, sec = LIB_PROPIA, -1
            cuerpo = struct.pack("<6I", nodo, cat, vt, vsz, len(raw) // vsz, len(slots)) + struct.pack("<I", hueso_mano)
            cuerpo += b"".join(struct.pack("<I", padre) + inv(marco).tobytes() for marco, padre in slots) + raw
            registros.append(struct.pack("<Ii", lib, sec) + cuerpo + bytes(-len(raw) & 3))

        pspm = struct.pack("<I", len(registros)) + b"".join(registros)
        escribir(os.path.join(salida, "%d.p11m" % (modelo - PSP_PS2)), secciones, [None] * len(secciones), pspm)
    print("%s: %d cuerpos, manos y guantes deformables" % (salida, len(pares)))


def escribir(ruta, piezas, deltas, pspm=None):
    """Un .p11m: una seccion GEOM por pieza (nodo en source_slot, categoria en source_chunk)."""
    verts, secciones, mats, morfos = [], [], [], [([], []) for _ in range(NFORMAS)]
    for s, ((nodo, cat, lst), formas) in enumerate(zip(piezas, deltas)):
        ini = len(verts)
        for i, crudo in enumerate(lst):
            v = struct.unpack("<8f4B4f", crudo)
            # nor: int16 tal como venia; el motor la normaliza tras los huesos
            uv, nor, pos, j, w = v[0:2], v[2:5], v[5:8], v[8:12], v[12:16]
            verts.append(pos + tuple(int(x) for x in nor) + (0,) + uv +
                         (255, 255, 255, 255) + j + tuple(int(round(x * 65535)) for x in w))
            for f, d in enumerate(formas or []):
                if d[i].any():
                    morfos[f][0].append(ini + i)
                    morfos[f][1].extend(float(x) for x in d[i])
        secciones.append((s, ini, len(lst), ini, len(lst), 3, nodo, cat))
        mats.append(("cuerpo_%02x_%d" % (nodo, cat), 0, 0, 0, 0, 0xFFFFFFFF, 0, 0, nodo, cat, (1.0, 1.0, 1.0, 1.0)))
    huesos = [("psp%02d" % b, 0xFFFFFFFF, (0, 0, 0), (0, 0, 0, 1), (1, 1, 1),
               (1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1)) for b in range(19)]
    bloques = [(P.T_GEOM, 1, P.build_geom(verts, list(range(len(verts))), secciones, 1)),
               (P.T_MATL, 1, P.build_matl(mats)), (P.T_TEX, 1, P.build_tex([])),
               (P.T_SKEL, 1, P.build_skel(huesos))]
    banderas = P.FLAG_SKIN
    if any(m[0] for m in morfos):
        banderas |= P.FLAG_MORPH
        bloques.append((P.T_MORPH, 1, P.build_morph(
            [("mano_forma%d" % (f + 1), 1, 0.0, vi, dp, None, None) for f, (vi, dp) in enumerate(morfos)])))
    if pspm:
        bloques.append((P.T_PSPM, 1, pspm))
    with open(ruta, "wb") as f:
        f.write(P.pack_p11m(bloques, banderas))
    errores, _ = P.validate(P.read_p11m(ruta))
    assert not errores, (ruta, errores)


if __name__ == "__main__":
    main()
