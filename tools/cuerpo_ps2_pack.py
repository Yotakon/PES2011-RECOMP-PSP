#!/usr/bin/env python3
"""Empaqueta el cuerpo PS2 para dibujarlo en lugar del cuerpo PSP (runtime/common/ge_cuerpo.c).

El paquete lleva (1) los trozos del cuerpo PSP (entrada 1220 de 0TEXT.cpk): bytes de vertice
para reconocerlos en el GE y la inversa de la pose de bind de cada slot de hueso, y (2) las
piezas PS2 por (nodo, categoria): cuerpo (jugador_ps2_a_p11m.py --accesorios) y manos
deformables y el guante de portero (manos_ps2_a_p11m.py). El 0x7b c01 de PSP es guante y puno
en una pieza; en PS2 son dos: el deformable (6246) y el puno 0x7b c31 del cuerpo. Contiene datos del juego: no se versiona.

Cada modelo de cuerpo PSP (el que carga el juego segun el uniforme: cuello, etc.) va con su
entrada PS2 (la PSP N es la PS2 N-33: 1220 = 1187, 1265 = 1232). Hasta 128 modelos.

MANOS.p11m y GUANTES.p11m van con sus *_forma{1..9}.p11m al lado (manos_ps2_a_p11m.py --forma).

Uso: cuerpo_ps2_pack.py DIR_CON_N.bin MANOS.p11m GUANTES.p11m SALIDA.p11c 1220:PS2_1187.p11m [N:PS2.p11m ...]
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
    # formas: la misma conversion con la forma puesta; se guarda la diferencia de posicion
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
                deltas.setdefault(mapa[clave], []).append(d.astype("<f4").tobytes())
    del piezas[base:]
    juntas = {}  # puno del cuerpo -> pieza guante + puno
    for mapa in mapas:
        puno = mapa.pop((0x7B, 31), None)
        if puno is None:  # la PS2 1190 no trae 0x7b: queda el deformable solo
            mapa.update(guante)
            continue
        if puno not in juntas:
            juntas[puno] = len(piezas)
            cero = bytes(12 * len(piezas[puno][2]))  # el puno no se deforma
            deltas[len(piezas)] = [d + cero for d in deltas[guante[(0x7B, 1)]]]
            piezas.append((0x7B, 1, piezas[guante[(0x7B, 1)]][2] + piezas[puno][2]))
        mapa[(0x7B, 1)] = juntas[puno]

    trozos = []          # [{modelo: posicion en su orden de dibujo}, clave de pieza, registro]
    por_clave = {}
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

        veces = {}
        for k, (nodo, cat, vt, vsz, raw, calls) in enumerate(trozos_psp(carpeta, modelo)):
            rep = veces[(nodo, cat)] = veces.get((nodo, cat), -1) + 1
            slots, hueso_mano = [], 0
            if not calls and nodo == 0x65 and 31 <= cat <= 40:
                hueso_mano = 17 if cat <= 35 else 18
                slots = [(hueso_mano, hueso_mano)]
            else:
                for s in calls[:8]:
                    slots.append((s, s) if s < 19 else par(s))
            cuerpo = struct.pack("<6I", nodo, cat, vt, vsz, len(raw) // vsz, len(slots)) + struct.pack("<I", hueso_mano)
            cuerpo += b"".join(struct.pack("<I", padre) + inv(marco).tobytes() for marco, padre in slots) + raw
            if (rep, cuerpo) not in por_clave:
                por_clave[(rep, cuerpo)] = len(trozos)
                clave = (0x65, MANO + hueso_mano) if hueso_mano else (nodo, cat)
                trozos.append([{}, clave, cuerpo])
            trozos[por_clave[(rep, cuerpo)]][0][n] = k

    assert len(trozos) <= 512 and len(piezas) <= 512

    out = [b"P11F", struct.pack("<2I", len(pares), len(trozos))]
    out += [cuerpo for _, _, cuerpo in trozos]
    # por modelo: posicion de cada trozo en su orden de dibujo (-1 = no lo tiene) y pieza PS2
    for n in range(len(pares)):
        out.append(struct.pack("<%dh" % len(trozos), *[pos.get(n, -1) for pos, _, _ in trozos]))
    for n in range(len(pares)):
        out.append(struct.pack("<%dh" % len(trozos), *[
            (mano if clave[1] >= MANO else mapas[n]).get(clave, -1) if n in pos else -1
            for pos, clave, _ in trozos]))
    out.append(struct.pack("<I", len(piezas)))
    for i, (nodo, cat, lst) in enumerate(piezas):
        formas = deltas.get(i, [])
        assert len(formas) in (0, NFORMAS)
        out.append(struct.pack("<5I", nodo, cat, CLASE[nodo], len(lst), len(formas)) + b"".join(lst) + b"".join(formas))
    with open(salida, "wb") as f:
        f.write(b"".join(out))
    print("%s: %d modelos, %d trozos PSP, %d piezas PS2" % (salida, len(pares), len(trozos), len(piezas)))


if __name__ == "__main__":
    main()
