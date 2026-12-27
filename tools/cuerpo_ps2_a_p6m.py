#!/usr/bin/env python3
"""Convierte cuerpos de PES 2011 PS2 (0_text.afs, 1185-1335) a P6M nativo.

Los cuerpos P6M van en assets/bodies/body<ID>.p6m (esqueleto de 19 huesos,
geometria en reposo con joints/pesos u8 que suman 128, secciones por
(nodo,categoria) y un material default sin texturas, igual que los cuerpos P6M
del port). Son los cuerpos de PES 2011 PS2, no los de PES 6 PC.

Uso:
  cuerpo_ps2_a_p6m.py AFS ID [ID..] --dir SALIDA [--resumen]
  cuerpo_ps2_a_p6m.py AFS --todos DIR [--resumen]
  cuerpo_ps2_a_p6m.py --help
"""
import argparse
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "..", "PES6-RECOMP-PSP", "tools", "p6m"))
import jugador_ps2_a_p11m as J  # noqa: E402
import p6m_lib as P6M  # noqa: E402


def pesos128(ws):
    """Pesos 0..4096 de P11M -> 4 u8 que suman 128 (0 -> 128 en joint 0)."""
    tot = sum(ws)
    if tot <= 0:
        return [128, 0, 0, 0]
    out = [int(round(w * 128.0 / tot)) for w in ws]
    diff = 128 - sum(out)
    if diff:
        i = max(range(4), key=lambda k: out[k])
        out[i] += diff
    return out


def normal_unit(n):
    x, y, z = n[0] / 32767.0, n[1] / 32767.0, n[2] / 32767.0
    l = (x * x + y * y + z * z) ** 0.5
    if l < 1e-9:
        return (0.0, 1.0, 0.0)
    return (x / l, y / l, z / l)


def convertir(afs, rid, outpath):
    datos = {}
    raw, info = J.convertir(afs, rid, datos=datos)
    verts = []
    for v in datos["verts"]:
        ws = pesos128([v[17], v[18], v[19], v[20]])
        verts.append((tuple(v[0:3]), normal_unit(v[3:6]),
                      (v[7], v[8]), (v[9], v[10], v[11], v[12]),
                      (v[13], v[14], v[15], v[16]), tuple(ws)))
    indices = list(datos["indices"])
    secs = []
    for (mi, i0, ic, v0, vc, topo, node, cat) in datos["sections"]:
        secs.append(P6M.section_default(node=node, cat=cat, mat=0,
                                        first_index=i0, index_count=ic,
                                        flags=0, src34=0, src40=0))
    bones = []
    for i, (nm, parent, t, q, s, inv) in enumerate(datos["sk"]["bones"]):
        bones.append(dict(parent=parent, name="t1_%02d" % i, t=tuple(t),
                          r=tuple(q), s=tuple(s), inv_bind=tuple(inv)))
    model = dict(vertices=verts, indices=indices, sections=secs,
                 materials=[P6M.mat_default()], textures=[], bones=bones,
                 profile=P6M.PROFILE_FULL,
                 source="PES2011 PS2 0_text.afs entrada %d" % rid)
    blob = P6M.write_p6m(outpath, model)
    chk = P6M.read_p6m(blob)
    if len(chk["vertices"]) != len(verts) or len(chk["indices"]) != len(indices):
        raise ValueError("relectura P6M inconsistente %d" % rid)
    if len(chk.get("bones", [])) != 19:
        raise ValueError("P6M sin 19 huesos %d" % rid)
    return dict(id=rid, verts=len(verts), tris=len(indices) // 3,
                secs=len(secs), tam=len(blob))


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("afs", help="0_text.afs de PES 2011 PS2")
    ap.add_argument("ids", nargs="*", type=int, help="IDs de cuerpo (p. ej. 1232)")
    ap.add_argument("--todos", metavar="DIR", help="convierte los 73 cuerpos reales")
    ap.add_argument("--dir", metavar="DIR", help="carpeta de salida para IDs")
    ap.add_argument("--resumen", action="store_true")
    a = ap.parse_args()
    afs = J.Afs(a.afs)
    if a.todos:
        outdir, ids = a.todos, J.body_ids(afs)
    elif a.ids and a.dir:
        outdir, ids = a.dir, a.ids
    else:
        ap.error("usa IDs --dir DIR o --todos DIR")
    os.makedirs(outdir, exist_ok=True)
    tot = 0
    for rid in ids:
        ruta = os.path.join(outdir, "body%04d.p6m" % rid)
        r = convertir(afs, rid, ruta)
        tot += r["tam"]
        if a.resumen:
            print("%d: %d v %d t %d sec %d B" % (rid, r["verts"], r["tris"], r["secs"], r["tam"]))
    print("%d cuerpos -> %s (%.1f MB)" % (len(ids), outdir, tot / 1048576.0))
    return 0


if __name__ == "__main__":
    sys.exit(main())
