#!/usr/bin/env python3
"""Convierte las manos/guantes deformables PS2 (0_text.afs entrada 6246) a .p11m.

Entrada 6246 = 4 bloques con esqueleto de 1 hueso identidad (local al hueso de mano):
  bloque 0: mano derecha   (nodo 0x65 cat 0) -> hueso 18
  bloque 1: mano izquierda (nodo 0x65 cat 0 + pieza 0x71 cat 0) -> hueso 17
  bloque 2: guante de portero derecho (nodo 0x7b cat 0) -> hueso 18
  bloque 3: guante de portero izquierdo (nodo 0x7b cat 0) -> hueso 17
Los vertices se llevan a la pose de bind mundial con la matriz de mundo del hueso de
mano del esqueleto PS2 de 19 huesos (el mismo de los 73 cuerpos), con joint = 18/17 y
peso 4096, para que sigan la animacion del cuerpo. Salidas:
  manos_deformables.p11m        (bloques 0+1; jugadores de campo)
  guantes_portero_deformables.p11m (bloques 2+3 + puños 0x7b c31 del cuerpo; solo portero)
  guantes_portero_estaticos.p11m (0x7b c01+c31 estaticos; solo portero)
Los guantes para el frio NO son malla aparte: son la paleta de piel +6 (tonos 6..11
de 6383, tira negra u 0.14..0.26) sobre las manos normales; con --piel 6 la mano
deformable sale con guantes negros.
Texturas: piel 6383 (--piel, por defecto 0) para 0x65; kit K (--kit, por defecto 6685)
para 0x71 y para los guantes 0x7b con color base negro (0.05).

Uso:
  manos_ps2_a_p11m.py AFS --manos OUT1.p11m --guantes OUT2.p11m [--cuerpo 1232]
      [--piel 6] [--kit 6685] [--resumen]
"""
import argparse
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import p11m as P  # noqa: E402
import jugador_ps2_a_p11m as J  # noqa: E402
from estadio_a_p11m import make_mips  # noqa: E402


def cargar_bloques(afs, eid):
    bs, _ = J.read_blocks(afs, eid)
    return bs


def convertir_bloques(afs, bloques, bones_tuple, sk, skin_tex, kit_tex, tipo):
    """Devuelve verts, indices, secs, mats, texs para los bloques dados."""
    bone_of = {0: 18, 1: 17, 2: 18, 3: 17}
    texs = []
    tex_index = {}
    mats = []
    mat_by_key = {}

    def add_tex(eid, w, h, rgba, key):
        if key not in tex_index:
            tex_index[key] = len(texs)
            texs.append((eid, w, h, 0, 0, make_mips(w, h, rgba)))

    def get_mat(node, cat):
        key = (node, cat)
        if key in mat_by_key:
            return mat_by_key[key]
        if node == 0x65:
            add_tex(6383 if tipo == "manos" else 0x7B, skin_tex[0], skin_tex[1], skin_tex[2], "piel")
            ti = tex_index["piel"]; color = (1.0, 1.0, 1.0, 1.0)
        elif node == 0x7B:
            add_tex(6685, kit_tex[0], kit_tex[1], kit_tex[2], "kit")
            ti = tex_index["kit"]; color = (0.05, 0.05, 0.05, 1.0)
        else:
            add_tex(6685, kit_tex[0], kit_tex[1], kit_tex[2], "kit")
            ti = tex_index["kit"]; color = (1.0, 1.0, 1.0, 1.0)
        mat_by_key[key] = len(mats)
        mats.append(("n%04x_c%02d" % (node, cat), 0, 1, 1, 1, ti, 0, 0, node, cat, color))
        return mat_by_key[key]

    verts = []
    indices = []
    secs = []
    for bi in bloques:
        b = bloques[bi]
        joint = bone_of[bi]
        M = sk["world"][joint]
        nn = struct.unpack_from("<I", b, 0x38)[0]
        on = struct.unpack_from("<I", b, 0x3C)[0]
        nodes = list(struct.unpack_from("<%dI" % nn, b, on))
        for c, size in J.ps2_chunks(b):
            ni = struct.unpack_from("<I", b, c + 0x34)[0]
            rf = struct.unpack_from("<I", b, c + 0x40)[0]
            cat = (rf >> 24) & 0xFF
            node = nodes[ni]
            runs = J.ps2_triangle_runs(b, c, size)
            local = {}
            base_v = len(verts); base_i = len(indices)
            for run in runs:
                # cada racha es una tira independiente: la paridad de triangulos
                # se reinicia en cada una (no concatenar rachas consecutivas)
                idx_local = []
                for v in run:
                    if v["p"] is None or v["n"] is None or v["t"] is None:
                        continue
                    a = v["a"]
                    if a not in local:
                        loc = (v["p"][0] / 16.0, v["p"][1] / 16.0, v["p"][2] / 16.0)
                        wp = J.mat4_vec(M, loc)
                        nr = J.mat3_rot(M, (v["n"][0] / 32767.0, v["n"][1] / 32767.0, v["n"][2] / 32767.0))
                        nn_ = (nr[0] ** 2 + nr[1] ** 2 + nr[2] ** 2) ** 0.5
                        nout = (0.0, 1.0, 0.0) if nn_ < 1e-9 else (-nr[0] / nn_, -nr[1] / nn_, -nr[2] / nn_)
                        uv = (v["t"][0] / 4096.0, v["t"][1] / 4096.0)
                        local[a] = len(verts)
                        verts.append((wp[0], wp[1], wp[2],
                                      int(round(nout[0] * 32767)), int(round(nout[1] * 32767)),
                                      int(round(nout[2] * 32767)), 0,
                                      uv[0], uv[1], 255, 255, 255, 255,
                                      joint, 0, 0, 0, 4096, 0, 0, 0))
                    idx_local.append(local[a])
                for k in range(2, len(idx_local)):
                    a, bb, cc = idx_local[k - 2], idx_local[k - 1], idx_local[k]
                    if k % 2 == 1:
                        bb, cc = cc, bb
                    if a == bb or bb == cc or a == cc:
                        continue
                    indices.extend((a, bb, cc))
            if len(indices) > base_i:
                secs.append((get_mat(node, cat), base_i, len(indices) - base_i,
                             base_v, len(verts) - base_v, 3, node, cat))
    return verts, indices, secs, mats, texs


def escribir(path, verts, indices, secs, mats, texs, sk, meta_kv):
    used = set()
    for s in secs:
        used.update(range(s[3], s[3] + s[4]))
    mn = tuple(min(verts[i][k] for i in used) for k in range(3))
    mx = tuple(max(verts[i][k] for i in used) for k in range(3))
    blocks = [
        (P.T_GEOM, 1, P.build_geom(verts, indices, secs, vertex_format=1)),
        (P.T_MATL, 1, P.build_matl(mats)),
        (P.T_TEX, 1, P.build_tex(texs)),
        (P.T_SKEL, 1, P.build_skel(sk["bones"])),
        (P.T_BOUNDS, 1, P.build_bounds(mn, mx)),
        (P.T_META, 1, P.build_meta(meta_kv)),
    ]
    raw = P.pack_p11m(blocks, flags=P.FLAG_SKIN)
    open(path, "wb").write(raw)
    ver, fl, bl = P.unpack_p11m(raw)
    model = {"version": ver, "flags": fl, "size": len(raw), "blocks": {}}
    for typ, bver, data, off, size in bl:
        model["blocks"].setdefault(typ, []).append(
            {"version": bver, "data": data, "offset": off, "size": size})
    errs, _ = P.validate(model)
    if errs:
        sys.exit("P11M invalido %s: %s" % (path, "; ".join(errs)))
    print("%s: %d v, %d tri, %d secs, %d mats, %d tex, %d B" % (
        path, len(verts), len(indices) // 3, len(secs), len(mats), len(texs), len(raw)))


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("afs", help="0_text.afs PES 2011 PS2")
    ap.add_argument("--manos", required=True, help="salida .p11m manos deformables (bloques 0+1)")
    ap.add_argument("--guantes", required=True, help="salida .p11m guantes portero deformables (bloques 2+3 + puños 0x7b c31)")
    ap.add_argument("--portero-estatico", dest="portero_estatico", help="salida opcional .p11m guante de portero estatico (0x7b c01+c31 del cuerpo; NO es guante de frio)")
    ap.add_argument("--cuerpo", type=int, default=1232, help="cuerpo PS2 de referencia para el esqueleto (1232)")
    ap.add_argument("--piel", type=int, default=0, help="tono de piel 0..11 (0; 6..11 llevan la tira de guantes negros)")
    ap.add_argument("--kit", type=int, default=6685, help="entrada K de kit para 0x71/guantes (6685)")
    ap.add_argument("--resumen", action="store_true")
    a = ap.parse_args()
    afs = J.Afs(a.afs)
    bs, _ = J.read_blocks(afs, a.cuerpo)
    sk = J.load_skeleton(bs[0])
    bones_tuple = sk["bones"]
    skin_rgba, (sw, sh) = J.decode_skin_rgba(afs, a.piel)
    kit_rgba, (kw, kh) = J.decode_kit_rgba(afs, a.kit)
    skin_tex = (sw, sh, skin_rgba)
    kit_tex = (kw, kh, kit_rgba)
    bloques = cargar_bloques(afs, 6246)
    if len(bloques) != 4:
        sys.exit("entrada 6246: %d bloques (esperados 4)" % len(bloques))
    vh, ih, sh_, mh, th = convertir_bloques(afs, {0: bloques[0], 1: bloques[1]}, bones_tuple, sk,
                                            skin_tex, kit_tex, "manos")
    escribir(a.manos, vh, ih, sh_, mh, th, {"bones": bones_tuple},
             [("formato", "P11M 1"), ("tipo", "manos_deformables_ps2"),
              ("origen", "0_text.afs 6246 bloques 0/1"), ("huesos", "18 dcha / 17 izq")])
    vg, ig, sg, mg, tg = convertir_bloques(afs, {2: bloques[2], 3: bloques[3]}, bones_tuple, sk,
                                           skin_tex, kit_tex, "guantes")
    # puños de guante estaticos del cuerpo (0x7b c31) para que el guante de portero
    # cubra la muneca como el guante estatico; --portero-estatico exporta el estatico completo
    datos = {}
    J.convertir(afs, a.cuerpo, kit=a.kit, accesorios=True, datos=datos)
    gdat = {"verts": datos["verts"], "indices": datos["indices"]}
    datos["geom"] = gdat
    mats_dat = datos["mats"]
    # localizar textura kit en guantes: ultimo tex de tipo kit (idx 1 en convertir_bloques)
    tex_kit_idx = next((i for i, t in enumerate(tg) if t[0] == a.kit), None)
    if tex_kit_idx is None:
        sys.exit("sin textura de kit en guantes")
    def copiar_0x7b(cats, mats_dst, texs_dst, verts_dst, indices_dst, secs_dst):
        mat_idx = None
        for x in mats_dst:
            if x[8] == 0x7B:
                mat_idx = len(mats_dst) - 1 if x is mats_dst[-1] else None
                break
        # material por categoria 0x7b
        added = 0
        for (mi, i0, ic, v0, vc, topo, slot, chunk) in datos["sections"]:
            if slot != 0x7B or chunk not in cats:
                continue
            old = datos["indices"][i0:i0 + ic]
            mp = {}
            base_v = len(verts_dst); base_i = len(indices_dst)
            for o in old:
                if o not in mp:
                    q = datos["verts"][o]
                    mp[o] = len(verts_dst)
                    verts_dst.append((q[0], q[1], q[2], q[3], q[4], q[5], q[6],
                                      q[7], q[8], q[9], q[10], q[11], q[12],
                                      q[13], q[14], q[15], q[16],
                                      q[17], q[18], q[19], q[20]))
            indices_dst.extend(mp[o] for o in old)
            # reutilizar material 0x7b c00 si existe; si no crear
            m_idx = next((i for i, x in enumerate(mats_dst) if x[8] == 0x7B and x[9] == chunk), None)
            if m_idx is None:
                m_idx = len(mats_dst)
                mats_dst.append(("n007b_c%02d" % chunk, 0, 1, 1, 1, tex_kit_idx, 0, 0,
                                 0x7B, chunk, (0.05, 0.05, 0.05, 1.0)))
            secs_dst.append((m_idx, base_i, len(old), base_v, len(verts_dst) - base_v,
                             3, 0x7B, chunk))
            added += 1
        return added
    n_cuff = copiar_0x7b({31}, mg, tg, vg, ig, sg)
    escribir(a.guantes, vg, ig, sg, mg, tg, {"bones": bones_tuple},
             [("formato", "P11M 1"), ("tipo", "guantes_portero_deformables_ps2"),
              ("origen", "0_text.afs 6246 bloques 2/3 + cuerpo 0x7b c31 (puños)"),
              ("huesos", "18 dcha / 17 izq"), ("regla", "solo posicion de portero")])
    if a.portero_estatico:
        vf = []; inf = []; sf = []; mf = []; tf = []
        # textura kit + material 0x7b negro
        tf.append((a.kit, kw, kh, 0, 0, make_mips(kw, kh, kit_rgba)))
        mf.append(("n007b_c00", 0, 1, 1, 1, 0, 0, 0, 0x7B, 0, (0.05, 0.05, 0.05, 1.0)))
        tex_kit_idx_orig = tex_kit_idx
        n = 0
        for (mi, i0, ic, v0, vc, topo, slot, chunk) in datos["sections"]:
            if slot != 0x7B or chunk not in (1, 31):
                continue
            old = datos["indices"][i0:i0 + ic]
            mp = {}; base_v = len(vf); base_i = len(inf)
            for o in old:
                if o not in mp:
                    q = datos["verts"][o]
                    mp[o] = len(vf)
                    vf.append((q[0], q[1], q[2], q[3], q[4], q[5], q[6],
                               q[7], q[8], q[9], q[10], q[11], q[12],
                               q[13], q[14], q[15], q[16],
                               q[17], q[18], q[19], q[20]))
            inf.extend(mp[o] for o in old)
            m_idx = next((i for i, x in enumerate(mf) if x[8] == 0x7B and x[9] == chunk), None)
            if m_idx is None:
                m_idx = len(mf)
                mf.append(("n007b_c%02d" % chunk, 0, 1, 1, 1, 0, 0, 0, 0x7B, chunk,
                           (0.05, 0.05, 0.05, 1.0)))
            sf.append((m_idx, base_i, len(old), base_v, len(vf) - base_v, 3, 0x7B, chunk))
            n += 1
        escribir(a.portero_estatico, vf, inf, sf, mf, tf, {"bones": bones_tuple},
                 [("formato", "P11M 1"), ("tipo", "guantes_portero_estaticos_ps2"),
                  ("origen", "cuerpo 0x7b c01+c31 (guante de portero estatico)"),
                  ("regla", "solo posicion de portero; los guantes de frio son paleta de piel +6")])
    return 0


if __name__ == "__main__":
    import struct
    sys.exit(main())
