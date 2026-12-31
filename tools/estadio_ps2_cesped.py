#!/usr/bin/env python3
"""Cesped de PS2 para cada estadio de PSP (assets/stadiums/cesped_ps2.p11m).

Uso: estadio_ps2_cesped.py <0TEXT.cpk de PSP> <0_text.afs de PS2> <salida.p11m> [<stadium_02.p6pak> <repo PES6-RECOMP-PSP>]

Con los dos ultimos se anyaden las capas blancas de nieve del cesped de PES 6 PS2 (Nou Camp, variantes
de dia y de noche), en el orden en que las dibuja la PS2. El campo mide lo mismo: sus unidades son
las de PES 2011 por 256. GEOM: chunk 2 + capa, slot = 0 dia / 1 noche.
El chunk 6 es el cesped de buen tiempo de cada estadio.

Cada estadio de PSP se empareja con el de PS2 que comparte su geometria (posiciones de los
vertices, sin el cesped). El port reconoce el estadio cargado por sus texturas, asi que META
lleva, por cada textura de estadio, los grupos en los que aparece y el FNV-1a de sus texeles
(nivel 0, tal como estan en la RAM de la PSP). TEX lleva los cespedes de PS2 (variant = cesped) y las mascaras del corte (CORTE, variant = dibujo; R = grupo de la paleta, A = alfa del archivo);
GEOM lleva la malla del corte de cada estadio (seccion: material = mascara, slot = grupo, chunk 0)
y la del cesped de la variante de mal tiempo, con sus colores de vertice (chunk 1).
El cesped de PS2 se repite 2x2 en el juego: sus UV son el doble de las de PSP."""
import os, struct, sys
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import cpk, p11m
import estadio_a_p11m as psp
import estadio_ps2_a_p11m as ps2

CESPED = 0x2710
CORTE = 0x2718          # capa de PS2 con el dibujo del corte: negro, la forma va en el alfa
# La malla del corte del Camp Nou (8959 + 9k) no trae la mitad de estos dos cuadros (delante de cada
# porteria): se cierran con los vertices que ya tiene. (x, z) de las tres esquinas que faltan.
HUECOS = {8959: (((-10.24, -1.28), (-10.24, 1.28), (-7.68, 1.28)), ((7.68, -1.28), (10.24, -1.28), (10.24, 1.28)))}
NIEVE = (0x273D, 0x2712, 0x2713, 0x273C)        # orden de dibujo del volcado GS (docs/52 de PES 6)
PS2_IDS = [8914] + list(range(8923, 9815, 9))
PSP_IDS = range(8879, 9036)


def fnv64(b):
    h = 1469598103934665603
    for (w,) in struct.iter_unpack("<Q", b):
        h = ((h ^ w) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return h


def texturas_ps2(data, nivel=0):
    """Texturas de una entrada de estadio de PS2 (contenedores anidados)."""
    if data[:4] == psp.TEX_MAGIC:
        yield data
    elif data[:2] == b"\x00\x06":
        try:
            u = ps2.block_payload(data)
        except Exception:
            return
        yield from texturas_ps2(u, nivel + 1)
    elif nivel < 3:
        for sl in ps2.container_slots(data):
            yield from texturas_ps2(sl, nivel + 1)


def pos(p):
    return tuple(np.round(np.array(p) * 4).astype(int))


def texturas_psp(ent):
    """[(tex_id, texeles de nivel 0)] de todos los bloques de una entrada de estadio."""
    out = []
    for sl in psp.entry_slots(ent):
        u = psp.block_data(sl) if sl[:2] == b"\x00\x06" else sl
        i = u.find(psp.TEX_MAGIC)
        while i >= 0:
            if i + 0x18 <= len(u):
                tid = struct.unpack_from("<I", u, i + 12)[0]
                fmt = struct.unpack_from("<I", u, i + 0x10)[0]
                w, h = struct.unpack_from("<HH", u, i + 0x14)
                ini, n = (0x440, w * h) if fmt & 0x400 else (0x80, w * h // 2)
                if tid == CESPED:      # DXT1 sin paleta: los texeles empiezan tras la cabecera (comprobado en VRAM)
                    ini, n = 0x40, w * h // 2
                if n >= 8 and i + ini + n <= len(u):
                    out.append((tid, bytes(u[i + ini:i + ini + n])))
            i = u.find(psp.TEX_MAGIC, i + 4)
    return out


def grupos_corte(t):
    """La mascara del corte sin hornear: R = grupo de la paleta (1..3; 0 = nada), A = alfa del archivo
    (128 = opaco). La PS2 reescribe las alfas de la paleta segun la camara: tres grupos de 5 indices,
    contados desde 0 o desde 1 segun cual sea la entrada transparente de esa paleta."""
    _id, w, h, _fmt, total = ps2.tex_slot_info(t)
    assert total == 0x80 + w * h // 2, "el corte no es de 4 bits"
    px = np.frombuffer(t[0x80:total], np.uint8)
    ix = np.stack([px & 15, px >> 4], 1).ravel().astype(int)
    alfa = np.array([t[0x43 + 4 * k] for k in range(16)])
    base = 1 if alfa[0] == 0 else 0
    assert base == 1 or alfa[15] == 0, "paleta del corte sin entrada transparente"
    grupo = np.where((ix >= base) & (ix < base + 15) & (alfa[ix] > 0), (ix - base) // 5 + 1, 0)
    out = np.zeros((h * w, 4), np.uint8)
    out[:, 0], out[:, 3] = grupo, alfa[ix]
    return w, h, out.tobytes()


def limites_corte(afs, rid):
    """{(estacion, mal tiempo): (lo, hi)} del registro de suelo (bloque 3, subbloque 4) de las cuatro
    variantes del estadio: [dia, dia con mal tiempo, noche, noche con mal tiempo]."""
    out = {}
    for var in range(4):
        bloque = ps2.block_payload(ps2.container_slots(ps2.entry_payload(afs.raw(rid + 9 * var)))[3])
        h = struct.unpack_from("<I", bloque, 0x18)[0]
        reg = h + struct.unpack_from("<I", bloque, h)[0]
        for estacion in (0, 1):
            hi, lo = bloque[reg + 28 + 10 * estacion], bloque[reg + 29 + 10 * estacion]
            assert out.setdefault((estacion, var & 1), (lo, hi)) == (lo, hi), "limites distintos de dia y de noche"
    return out


def dibujo(malla, mascara):
    """El corte visto desde arriba (opaco / transparente), para comparar mallas trianguladas distinto."""
    w, h, rgba = mascara
    alfa = np.frombuffer(rgba, np.uint8).reshape(h, w, 4)[:, :, 3]     # alfa del archivo, 128 = opaco
    out = np.zeros((200, 320), bool)
    for s in malla:
        for t in s["tris"]:
            p = np.array([((s["verts"][i][0][0] + 16) * 10, (s["verts"][i][0][2] + 10) * 10) for i in t])
            m = np.array([p[1] - p[0], p[2] - p[0]]).T
            if abs(np.linalg.det(m)) < 1e-6:
                continue
            x0, y0 = np.maximum(np.floor(p.min(0)).astype(int), 0)
            x1, y1 = np.minimum(np.ceil(p.max(0)).astype(int), (320, 200))
            gx, gy = np.meshgrid(np.arange(x0, x1) + .5, np.arange(y0, y1) + .5)
            b = np.linalg.inv(m) @ np.vstack([(gx - p[0, 0]).ravel(), (gy - p[0, 1]).ravel()])
            pesos = np.vstack([1 - b[0] - b[1], b])
            dentro = (pesos >= -1e-4).all(0)
            u, v = np.array([s["verts"][i][1] for i in t]).T @ pesos[:, dentro]
            out[gy.ravel()[dentro].astype(int), gx.ravel()[dentro].astype(int)] = \
                alfa[np.floor(v * h).astype(int) % h, np.floor(u * w).astype(int) % w] > 63
    return out


def cerrar_huecos(q, malla):
    for esquinas in HUECOS.get(q, ()):
        s = malla[0]
        ids = [next(i for i, v in enumerate(s["verts"]) if abs(v[0][0] - x) < 0.01 and abs(v[0][2] - z) < 0.01)
               for x, z in esquinas]
        # mismo sentido de giro que el resto de la malla (normal hacia abajo)
        a, b, c = (np.array(s["verts"][i][0]) for i in ids)
        if np.cross(b - a, c - a)[1] > 0:
            ids[1], ids[2] = ids[2], ids[1]
        assert not any(set(t) == set(ids) for t in s["tris"]), "el hueco ya esta cubierto"
        s["tris"].append(tuple(ids))
    return malla


def capas_nieve(pak, repo, verts, indices, secciones, texs, mats):
    """Anyade a verts/indices/secciones las capas de nieve (planas, y = 0) del campo de PES 6."""
    sys.path[:0] = [os.path.join(repo, "tools"), os.path.join(repo, "tools", "p6m")]
    from kits_ps2_pack import read_p6pak
    import p6m_lib
    entradas = {e["id"]: e for e in read_p6pak(pak)}
    vistas = []
    for noche, eid in enumerate((0x02020208, 0x02050208)):
        m = p6m_lib.read_p6m(entradas[eid]["payload"])
        for capa, tid in enumerate(NIEVE):
            fv, fi, tex = len(verts), len(indices), None
            for sec in m["sections"]:
                mat = m["materials"][sec["mat"]]
                if mat["name"] != "tex_%x" % (0x1000000 | tid):
                    continue
                idx = m["indices"][sec["first_index"]:sec["first_index"] + sec["index_count"]]
                if any(abs(m["vertices"][i][0][1]) > 2 for i in idx):
                    continue                            # la nieve de la cubierta va aparte
                tex = mat["tex"]
                for i in idx:
                    p, _n, uv, rgba = m["vertices"][i][:4]
                    indices.append(len(verts))
                    verts.append((p[0] / 256, -p[1] / 256, p[2] / 256, *uv, *rgba))
            assert tex is not None, "falta la capa de nieve 0x%x" % tid
            t = m["textures"][tex]
            clave = (t["w"], t["h"], bytes(t["rgba"]))
            assert clave[:2] == (128, 128), "textura de nieve de %dx%d" % clave[:2]
            if clave not in vistas:
                vistas.append(clave)
                mats.append(("nieve%d" % (len(vistas) - 1), 0, 1, 0, 0, len(texs), 0, tid, 0, 0, (1.0, 1.0, 1.0, 1.0)))
                texs.append((tid, 128, 128, 0, len(vistas) - 1, psp.make_mips(128, 128, clave[2])))
            secciones.append((vistas.index(clave), fi, len(indices) - fi, fv, len(verts) - fv, 3, noche, 2 + capa))
    print("nieve: %d texturas" % len(vistas))


def main():
    cpk_psp, afs_ps2, salida = sys.argv[1:4]
    f = ps2.Fuente(afs_ps2, [])
    d, _h, rows, _a = cpk.read_cpk(cpk_psp)

    geo_ps2, cesped_de, imagenes = {}, {}, []
    corte_de, mascaras, mallas = {}, [], {}
    for r in PS2_IDS:
        subs = ps2.reconstruir_geometria(f.afs, r, f)[0]
        geo_ps2[r] = {pos(v[0]) for s in subs if s["tid"] != CESPED for v in s["verts"]}
        for sl in texturas_ps2(ps2.entry_payload(f.afs.raw(r))):
            info = ps2.tex_slot_info(sl)
            if info and info[0] in (CESPED, CORTE):
                if info[0] == CESPED:
                    w, h, rgba, _ = ps2.decode_ps2_texture(sl[:info[4]])
                else:
                    w, h, rgba = grupos_corte(sl[:info[4]])
                clave = (w, h, bytes(rgba))
                lista, de = (imagenes, cesped_de) if info[0] == CESPED else (mascaras, corte_de)
                if clave not in lista:
                    lista.append(clave)
                de[r] = lista.index(clave)
        mallas[r] = [s for s in subs if s["tid"] == CORTE and max(abs(v[0][1]) for v in s["verts"]) < 0.3]
        cerrar_huecos(r, mallas[r])

    estadios, texturas, psp_cesped = {}, {}, set()
    limites = {}
    for r in range(8923, 9815, 36):
        for k, v in limites_corte(f.afs, r).items():
            assert limites.setdefault(k, v) == v, "limites del corte distintos entre estadios"
    for r in PSP_IDS:
        ent = psp.entry_from_cpk(d, rows, r)
        if len(ent) < 100000:
            continue
        verts = set()
        for sl in psp.entry_slots(ent):
            u = psp.block_data(sl) if sl[:2] == b"\x00\x06" else sl
            if psp.SIG not in u:
                continue
            n = struct.unpack_from("<I", u, 0)[0]
            offs = [o for o in struct.unpack_from("<%dI" % n, u, 8) if o and u[o:o + 12] == psp.SIG]
            for k, o in enumerate(offs):
                nxt = [p for p in offs if p > o]
                m = u[o:(min(nxt) if nxt else len(u))]
                ntex, toff = struct.unpack_from("<I", m, 0x38)[0], struct.unpack_from("<I", m, 0x18)[0]
                tids = list(struct.unpack_from("<%dI" % ntex, m, toff))
                res = psp.parse_slot_chunks(m, k, tids)
                if res is None:
                    continue
                v, idx, secs, _met = res
                for s in secs:
                    if s["tex_id"] != CESPED:
                        verts.update(pos(x[:3]) for x in v[s["first_v"]:s["first_v"] + s["count_v"]])
        notas = sorted(((len(verts & g) / len(verts), q) for q, g in geo_ps2.items()), reverse=True)
        mejor = notas[0][0]
        iguales = [q for s, q in notas if s >= mejor - 0.002]
        # Un empate solo vale si los candidatos tienen el mismo cesped y el mismo corte.
        iguales.sort()
        claves = {(cesped_de.get(q), corte_de.get(q)) for q in iguales}
        distinto = 0.0
        if len(claves) == 1 and None not in next(iter(claves)):
            base = dibujo(mallas[iguales[0]], mascaras[corte_de[iguales[0]]])
            distinto = max(float((dibujo(mallas[q], mascaras[corte_de[q]]) != base).mean()) for q in iguales)
        if len(claves) != 1 or None in next(iter(claves)) or distinto > 0.02:
            print("estadio %d: ambiguo entre %s (%.1f %% distinto), se deja el de PSP" % (r, iguales, 100 * distinto))
            continue
        cesped = cesped_de[iguales[0]]
        grupo = PS2_IDS.index(iguales[0])
        estadios[r] = (grupo, iguales[0], mejor)
        for tid, texeles in texturas_psp(ent):
            if tid == CESPED:
                psp_cesped.add(fnv64(texeles))
            else:
                texturas.setdefault(fnv64(texeles), set()).add(grupo)

    grupos = sorted({g for g, _q, _n in estadios.values()})
    verts, indices, secciones = [], [], []
    for g in grupos:
        q = PS2_IDS[g]
        fv, fi = len(verts), len(indices)
        for s in mallas[q]:
            base = len(verts)
            verts += [(*v[0], *v[1], *v[3]) for v in s["verts"]]
            indices += [base + i for t in s["tris"] for i in t]
        secciones.append((corte_de[q], fi, len(indices) - fi, fv, len(verts) - fv, 3, g, 0))
        # chunk 6: el cesped de buen tiempo, cuyos colores de vertice traen los tonos y la tierra del estadio
        fv, fi = len(verts), len(indices)
        for s in ps2.reconstruir_geometria(f.afs, q, f)[0]:
            if s["tid"] == CESPED:
                base = len(verts)
                verts += [(*v[0], *v[1], *v[3]) for v in s["verts"]]
                indices += [base + i for t in s["tris"] for i in t]
        secciones.append((0, fi, len(indices) - fi, fv, len(verts) - fv, 3, g, 6))
        if q == 8914:           # Club House: el cesped no cambia con el clima
            continue
        mal = 8923 + 9 * (((q - 8923) // 9) | 1)      # la variante de mal tiempo del mismo dia o noche
        fv, fi = len(verts), len(indices)
        for s in ps2.reconstruir_geometria(f.afs, mal, f)[0]:
            if s["tid"] == CESPED:
                base = len(verts)
                verts += [(*v[0], *v[1], *v[3]) for v in s["verts"]]
                indices += [base + i for t in s["tris"] for i in t]
        secciones.append((0, fi, len(indices) - fi, fv, len(verts) - fv, 3, g, 1))   # chunk 1: cesped mojado
    mats = [("corte%d" % i, 0, 1, 0, 0, len(imagenes) + i, 0, CORTE, 0, 0, (1.0, 1.0, 1.0, 1.0))
            for i in range(len(mascaras))]
    meta = [("psp_cesped", "%016x" % h) for h in sorted(psp_cesped)]
    meta += [("grupo", "%d,%d" % (g, cesped_de[PS2_IDS[g]])) for g in grupos]
    meta += [("corte_lim", "%d,%d,%d,%d" % (e, m, lo, hi)) for (e, m), (lo, hi) in sorted(limites.items())]
    # Cada textura lleva el conjunto de grupos en los que aparece (128 bits): el port los va cruzando.
    mascara_de = {h: sum(1 << g for g in c) for h, c in texturas.items() if len(c) < len(grupos)}
    for g in grupos:
        inter = -1
        for m in mascara_de.values():
            if m >> g & 1:
                inter &= m
        assert inter == 1 << g, "el estadio %d no se distingue por sus texturas" % PS2_IDS[g]
    meta += [("tex", "%016x,%x,%x" % (h, m >> 64, m & (1 << 64) - 1)) for h, m in sorted(mascara_de.items())]
    texs = [(CESPED, w, h, 0, i, psp.make_mips(w, h, rgba)) for i, (w, h, rgba) in enumerate(imagenes)]
    texs += [(CORTE, w, h, 0, i, [np.frombuffer(rgba, np.uint8).reshape(h, w, 4)[::1 << l, ::1 << l].tobytes() for l in range(8)]) for i, (w, h, rgba) in enumerate(mascaras)]      # son indices: se usa el nivel 0
    if len(sys.argv) > 5:
        capas_nieve(sys.argv[4], sys.argv[5], verts, indices, secciones, texs, mats)
    open(salida, "wb").write(p11m.pack_p11m([(1, 1, p11m.build_geom(verts, indices, secciones)),
                                             (2, 1, p11m.build_matl(mats)), (3, 1, p11m.build_tex(texs)),
                                             (9, 1, p11m.build_meta(meta))]))
    print("limites", limites, "mascaras", len(mascaras), "vertices", len(verts))
    for r, (c, q, n) in estadios.items():
        print("PSP %d -> PS2 %d (%.0f %% de vertices) grupo %d" % (r, q, n * 100, c))
    print("%d estadios, %d cespedes, %d texturas que identifican" % (len(estadios), len(imagenes), len(mascara_de)))


if __name__ == "__main__":
    main()
