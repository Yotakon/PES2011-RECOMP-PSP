#!/usr/bin/env python3
"""Lista e identifica los accesorios y configuraciones de los cuerpos PS2 de PES 2011.

Lee los 73 cuerpos reales de 0_text.afs (rango 1185-1335; las otras 78 entradas
son plantillas vacias de 1632 B) y clasifica sus trozos por (nodo, categoria).

Uso:
  listar_partes_ps2.py AFS --catalogo [--json SALIDA]   catalogo de (nodo,cat)
  listar_partes_ps2.py AFS --cuerpo ID [--json SALIDA]  trozos de un cuerpo
  listar_partes_ps2.py AFS --familias                   familias por firma de categorias
  listar_partes_ps2.py AFS --todo                       catalogo + familias

Cada trozo VIF del cuerpo es una malla parcial; el material es la pareja
(nodo, categoria). Texturas: 0x65 piel (entrada 6383 + paleta de tono), 0x68 y
0x6b atlas de kit (K 512x256), 0x70 botin, 0x71 y 0x6c usan el atlas de kit
(accesorios coloreados por zonas del kit), 0x7b guantes (piel/guante), 0x41a
insignia 32x32 (img0 id 0x41a de la entrada 6383), y los nodos 0x6a/0x6d/0x6e/
0x79/0x82 (y 0x7c/0x7d en algunos cuerpos) son capas de overlay con textura
dinamica (UV fuera de 0..1 o normalizadas 0..1). Las cajas van en unidades /16.
"""
import argparse
import collections
import json
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import jugador_ps2_a_p11m as J  # noqa: E402

# Identificacion comprobada por caja, UV, textura y contraste con PES 6 PS2.
IDENT = {
    (0x00, 0): "kit con nodo 0x0 (equivalente a 0x68; solo cuerpo 1193)",
    (0x00, 3): "kit: manga larga (nodo 0x0)",
    (0x00, 4): "kit: manga corta derecha (nodo 0x0)",
    (0x00, 7): "kit: pretina pantalon (nodo 0x0)",
    (0x00, 8): "kit: cadera pantalon (nodo 0x0)",
    (0x00, 9): "kit: media (nodo 0x0)",
    (0x00, 10): "kit: media larga (nodo 0x0)",
    (0x00, 12): "kit: pie de media (nodo 0x0)",
    (0x00, 20): "kit: manga izquierda (nodo 0x0)",
    (0x00, 21): "kit: manga izquierda (nodo 0x0)",
    (0x00, 22): "kit: manga izquierda (nodo 0x0)",
    (0x00, 23): "kit: manga izquierda (nodo 0x0)",
    (0x00, 24): "kit: pie de media (nodo 0x0)",
    (0x00, 30): "kit: cuello (nodo 0x0)",
    (0x65, 0): "piel: base de cabeza (y 625..674)",
    (0x65, 2): "piel: mano derecha",
    (0x65, 3): "piel: banda/antebrazos (variante de manga)",
    (0x65, 4): "piel: brazos completos (manga corta)",
    (0x65, 5): "piel: muslos",
    (0x65, 9): "piel: rodillas",
    (0x65, 22): "piel: brazo superior izquierdo (39 tri)",
    (0x65, 23): "piel: brazo superior izquierdo, pieza menor (23 tri)",
    (0x65, 25): "piel: antebrazos ambos (101 tri, variante de manga)",
    (0x65, 26): "piel: antebrazo izquierdo",
    (0x65, 27): "piel: antebrazo derecho",
    (0x65, 28): "piel: munequera/antebrazo izquierdo (variante de manga)",
    (0x65, 29): "piel: munequera/antebrazo derecho (variante de manga)",
    (0x65, 30): "piel: cuello",
    (0x65, 32): "piel: mano izquierda",
    (0x68, 0): "kit: camiseta + pantalon corto (torso 433..648, pantalon 258..434, remates)",
    (0x68, 3): "kit: manga larga (derecha completa + antebrazo izquierdo)",
    (0x68, 4): "kit: manga corta derecha",
    (0x68, 7): "kit: pretina del pantalon (y 427..439)",
    (0x68, 8): "kit: cadera del pantalon (y 392..439)",
    (0x68, 9): "kit: media hasta debajo de rodilla (y 70..217, 94 tri)",
    (0x68, 10): "kit: media larga hasta encima de rodilla (y 70..257)",
    (0x68, 12): "kit: pie de media/tobillo (y 36..74; identico a c24, UV v 0.93..0.99)",
    (0x68, 20): "kit: manga izquierda en modelos sin 0x6b; en 1208/1209/1210/1241 coincide con piel brazo sup. izq. (capa extra, sin confirmar)",
    (0x68, 21): "kit: manga izquierda en modelos sin 0x6b; en 1208/1209/1210/1241 pieza extra (capa, sin confirmar)",
    (0x68, 22): "kit: manga izquierda en modelos sin nodo 0x6b",
    (0x68, 23): "kit: manga izquierda en modelos sin nodo 0x6b",
    (0x68, 24): "kit: pie de media/tobillo (y 36..74; identico a c12, UV v 0.56..0.99)",
    (0x68, 30): "kit: cuello de camiseta (y 606..660; 1 o 2 trozos)",
    (0x6A, 6): "overlay dinamico: torso delantero, capa 1 (x±82, y 433..645, z+)",
    (0x6B, 3): "kit: manga izquierda (hombro/brazo, larga)",
    (0x6B, 4): "kit: manga corta izquierda",
    (0x6B, 20): "kit: manga larga izquierda, pieza superior (variante A)",
    (0x6B, 21): "kit: manga larga izquierda, pieza superior (variante B, radio menor)",
    (0x6B, 22): "kit: manga corta izquierda, pieza superior (variante A)",
    (0x6B, 23): "kit: manga corta izquierda, pieza superior (variante B, mas densa)",
    (0x6C, 21): "accesorio: brazalete de capitan, variante A (brazo sup. izq.; UV zona amarilla del kit)",
    (0x6C, 23): "accesorio: brazalete de capitan, variante B",
    (0x6D, 15): "overlay dinamico: espalda (dorsal/nombre; y 465..621, z-)",
    (0x6E, 13): "overlay dinamico: pantalon, mitad izquierda",
    (0x6E, 14): "overlay dinamico: pantalon, mitad derecha",
    (0x70, 0): "botin (2 trozos)",
    (0x70, 37): "botin: suela/tacos (y -17..3)",
    (0x71, 11): "accesorio: polaina/calzon de compresion (geometria identica al muslo 0x65 c05)",
    (0x71, 28): "accesorio: munequera izquierda (UV kit u 0.971..0.982 v 0.159..0.214)",
    (0x71, 29): "accesorio: munequera derecha",
    (0x71, 33): "accesorio: cinta fina/vendaje de muneca izquierda (UV kit u 0.986..0.998)",
    (0x71, 34): "accesorio: cinta fina/vendaje de muneca derecha",
    (0x79, 17): "overlay dinamico: torso delantero, capa 2 (misma caja que 0x6a c06)",
    (0x7B, 1): "guantes para el frio (cuerpo): malla sobre las manos normales, negros, rigidos a mano 17/18; guantes de portero = entrada 6246 bloques 2/3 (node 0x7b cat 0)",
    (0x7B, 31): "guantes de portero: puños/cinchas (ambas munecas, x±282..314)",
    (0x7C, 0): "overlay dinamico (UV 0..1): espalda torso (solo cuerpos 1185-1187)",
    (0x7C, 16): "overlay dinamico (UV 0..1): pecho",
    (0x7C, 18): "overlay dinamico (UV 0..1): cintura delantera",
    (0x7C, 19): "overlay dinamico (UV 0..1): cintura delantera",
    (0x7D, 35): "overlay dinamico (UV 0..1): pantalon trasero izquierdo",
    (0x7D, 36): "overlay dinamico (UV 0..1): pantalon trasero derecho",
    (0x82, 3): "overlay dinamico: manga derecha, variante A (104 tri)",
    (0x82, 4): "overlay dinamico: manga derecha, variante B (72 tri)",
    (0x41A, 9): "insignia/escudo 32x32 (img0 0x41a de 6383; GS g148): pantalon delantero y medias",
    (0x41A, 10): "insignia/escudo 32x32: variante (mismos sitios)",
}


def body_ids(afs):
    out = []
    for rid in range(1185, 1336):
        try:
            bs, _ = J.read_blocks(afs, rid)
            m = bs[0]
            if m[:12] != b"\x03\x00\xff\xff\x08\x00\x00\x00\x80\x00\x00\x00":
                continue
            if J.ps2_chunks(m):
                out.append(rid)
        except Exception:
            continue
    return out


def vpos(v, bones, g, sk):
    nb = g["nweights"] // 2 + 1 if g["nweights"] else 1
    ws = [4096] if nb == 1 else [max(0, min(4096, int(x))) for x in v["w"][:nb]]
    sw = sum(ws) or 1
    loc = (v["p"][0] / 16.0, v["p"][1] / 16.0, v["p"][2] / 16.0)
    acc = [0.0, 0.0, 0.0]
    for k in range(nb):
        ref = bones[g["slots"][k]]
        marco = ref[1] if ref[0] == "t1" else sk["t2_bone"][ref[1]][0]
        pb = J.mat4_vec(sk["world"][marco], loc)
        wf = ws[k] / sw
        for d in range(3):
            acc[d] += wf * pb[d]
    return acc


def scan_body(afs, rid):
    bs, _ = J.read_blocks(afs, rid)
    m = bs[0]
    sk = J.load_skeleton(m)
    nn = struct.unpack_from("<I", m, 0x38)[0]
    on = struct.unpack_from("<I", m, 0x3C)[0]
    nodes = list(struct.unpack_from("<%dI" % nn, m, on))
    out = []
    for ci, (c, size) in enumerate(J.ps2_chunks(m)):
        ni = struct.unpack_from("<I", m, c + 0x34)[0]
        rf = struct.unpack_from("<I", m, c + 0x40)[0]
        cat = (rf >> 24) & 0xFF
        runs = J.ps2_triangle_runs(m, c, size)
        bones = J.chunk_bones(m, c)
        tris = len(runs) and sum(max(0, len(r) - 2) for r in runs)
        pts = []
        uvs = []
        for run in runs:
            for v in run:
                if v["p"] is None:
                    continue
                pts.append(vpos(v, bones, v["g"], sk))
                if v["t"] is not None:
                    uvs.append((v["t"][0] / 4096.0, v["t"][1] / 4096.0))
        if not pts:
            continue
        xs = [p[0] for p in pts]
        ys = [p[1] for p in pts]
        zs = [p[2] for p in pts]
        out.append(dict(ci=ci, node=nodes[ni], cat=cat, tris=tris, verts=len(pts),
                        bbox=(min(xs), max(xs), min(ys), max(ys), min(zs), max(zs)),
                        uv=(min(u for u, v in uvs), max(u for u, v in uvs),
                            min(v for u, v in uvs), max(v for u, v in uvs))))
    return out


def sig_of(chunks):
    return tuple(sorted(set((c["node"], c["cat"]) for c in chunks)))


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("afs", help="0_text.afs de PES 2011 PS2")
    ap.add_argument("--catalogo", action="store_true", help="catalogo de (nodo,categoria)")
    ap.add_argument("--cuerpo", type=int, metavar="ID", help="trozos de un cuerpo")
    ap.add_argument("--familias", action="store_true", help="familias por firma de categorias")
    ap.add_argument("--todo", action="store_true", help="catalogo + familias")
    ap.add_argument("--json", metavar="SALIDA", help="vuelca el resultado a JSON")
    a = ap.parse_args()
    if not (a.catalogo or a.cuerpo or a.familias or a.todo):
        ap.print_help()
        return 0
    afs = J.Afs(a.afs)
    ids = body_ids(afs)
    data = {}
    if a.cuerpo is not None:
        ids_scan = [a.cuerpo] if a.cuerpo in ids else ids
    else:
        ids_scan = ids
    for rid in ids_scan:
        data[rid] = scan_body(afs, rid)
    res = {}
    if a.cuerpo is not None:
        print("cuerpo %d: %d trozos" % (a.cuerpo, len(data.get(a.cuerpo, []))))
        for c in data.get(a.cuerpo, []):
            b = c["bbox"]
            u = c["uv"]
            print(" c%02d n%04x c%02d t%3d v%3d x %6.1f..%6.1f y %6.1f..%6.1f z %6.1f..%6.1f uv %.3f..%.3f %.3f..%.3f  %s" % (
                c["ci"], c["node"], c["cat"], c["tris"], c["verts"],
                b[0], b[1], b[2], b[3], b[4], b[5],
                u[0], u[1], u[2], u[3], IDENT.get((c["node"], c["cat"]), "")))
        res["cuerpo"] = data[a.cuerpo]
    if a.catalogo or a.todo:
        agg = collections.defaultdict(list)
        for rid, chs in data.items():
            for c in chs:
                agg[(c["node"], c["cat"])].append((rid, c))
        print("catalogo: %d cuerpos reales, %d pares (nodo,categoria)" % (len(ids), len(agg)))
        print("%-12s %6s %7s %-24s %s" % ("nodo/cat", "cuerp", "trozos", "ejemplo caja (x,y,z)", "identificacion"))
        cat_out = []
        for k in sorted(agg):
            items = agg[k]
            exrid = 1232 if any(r == 1232 for r, _ in items) else items[0][0]
            ex = [c for r, c in items if r == exrid]
            xs0 = min(c["bbox"][0] for c in ex); xs1 = max(c["bbox"][1] for c in ex)
            ys0 = min(c["bbox"][2] for c in ex); ys1 = max(c["bbox"][3] for c in ex)
            zs0 = min(c["bbox"][4] for c in ex); zs1 = max(c["bbox"][5] for c in ex)
            print("n%04x c%02d  %5d %3d..%-3d x%6.1f..%6.1f y%6.1f..%6.1f z%6.1f..%6.1f  %s" % (
                k[0], k[1], len(set(r for r, _ in items)),
                min(sum(1 for cc in data[r] if (cc["node"], cc["cat"]) == k) for r, _ in items),
                max(sum(1 for cc in data[r] if (cc["node"], cc["cat"]) == k) for r, _ in items),
                xs0, xs1, ys0, ys1, zs0, zs1, IDENT.get(k, "sin identificar")))
            cat_out.append(dict(node=k[0], cat=k[1], modelos=len(set(r for r, _ in items)),
                                ejemplo=exrid, bbox=[xs0, xs1, ys0, ys1, zs0, zs1],
                                identificacion=IDENT.get(k, "sin identificar")))
        res["catalogo"] = cat_out
    if a.familias or a.todo:
        groups = collections.defaultdict(list)
        for rid, chs in data.items():
            groups[sig_of(chs)].append(rid)
        print("familias: %d firmas de categorias distintas" % len(groups))
        maj = max(groups, key=lambda s: len(groups[s]))
        majset = set(maj)
        fam_out = []
        for sig, rids in sorted(groups.items(), key=lambda kv: -len(kv[1])):
            s = set(sig)
            extra = sorted(s - majset)
            falta = sorted(majset - s)
            print(" familia %d cuerpos (%s): extra %s; faltan %s" % (
                len(rids), ",".join(str(x) for x in rids[:8]) + ("..." if len(rids) > 8 else ""),
                ["n%04x:c%02d" % (x[0], x[1]) for x in extra[:12]],
                ["n%04x:c%02d" % (x[0], x[1]) for x in falta[:12]]))
            fam_out.append(dict(cuerpos=rids, extra=["n%04x:c%02d" % (x[0], x[1]) for x in extra],
                                faltan=["n%04x:c%02d" % (x[0], x[1]) for x in falta]))
        res["familias"] = fam_out
    if a.json:
        open(a.json, "w").write(json.dumps(res, indent=1))
    return 0


if __name__ == "__main__":
    sys.exit(main())
