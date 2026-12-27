#!/usr/bin/env python3
"""Verifica la integridad de la pieza de botines (nodo 0x70) de un cuerpo PS2 .p11m.

Comprueba en el .p11m:
  - validación global del formato P11M;
  - materiales del nodo de botín (por defecto 0x70): blend=1 y atest_ref=1
    (estado GS de PES 2011 PS2: ALPHA=0x44 src-over, TEST ATST GREATER/AREF 0);
  - secciones que usan esos materiales: rangos de índices y vértices dentro del
    modelo, triángulos sin degenerar, índices dentro de la sección, UV dentro de
    0..1, normales no nulas y pesos que suman 4094..4096 (12 bits);
  - textura referenciada: 256x256, cadena completa de mips (256..1), y si se
    pasa --png, mip 0 idéntico byte a byte al RGBA del PNG;
  - si se pasa --gs-uv U0 U1 V0 V1, el rango UV efectivo del botín coincide con
    el rango ST del draw GS (tolerancia 1e-4; p. ej. dump 130952 g142:
    U 0.0034..0.6562, V 0.0039..0.9958).

Uso:
  verificar_botin_ps2.py P11M [--slot 0x70] [--png BOTIN.png]
      [--gs-uv U0 U1 V0 V1] [--json SALIDA]
"""
import argparse
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import p11m as P


def verificar(path, slot, png, gs_uv):
    errores = []
    m = P.read_p11m(path)
    errs, res = P.validate(m)
    if errs:
        return None, ["P11M inválido: " + "; ".join(errs)]
    g = P.parse_geom(P.block_of(m, P.T_GEOM, 1))
    mats = P.parse_matl(P.block_of(m, P.T_MATL, 1))
    texs = P.parse_tex(P.block_of(m, P.T_TEX, 1))
    if g["vertex_format"] != 1:
        return None, ["se esperaba vfmt 1 (cuerpo), es vfmt %d" % g["vertex_format"]]
    boot_m = [i for i, x in enumerate(mats) if x["src_slot"] == slot]
    if not boot_m:
        return None, ["no hay materiales con src_slot=%#x" % slot]
    tex_idx = set()
    for i in boot_m:
        x = mats[i]
        if x["blend"] != 1 or x["atest_ref"] != 1:
            errores.append("material %d (%s): blend=%d atest_ref=%d (se espera 1/1)" %
                           (i, x["name"], x["blend"], x["atest_ref"]))
        if x["tex_index"] == 0xFFFFFFFF or not (0 <= x["tex_index"] < len(texs)):
            errores.append("material %d (%s): textura %d inválida" %
                           (i, x["name"], x["tex_index"]))
        else:
            tex_idx.add(x["tex_index"])
    secs = []
    verts = set()
    tris = 0
    for si, s in enumerate(g["sections"]):
        mi, i0, ic, v0, vc, topo, sslot, chunk = s
        if mi not in boot_m:
            continue
        secs.append(si)
        if ic % 3 or i0 + ic > len(g["indices"]):
            errores.append("sección %d: rango de índices %d+%d inválido" % (si, i0, ic))
        if v0 + vc > len(g["verts"]):
            errores.append("sección %d: rango de vértices %d+%d inválido" % (si, v0, vc))
        seg = g["indices"][i0:i0 + ic]
        tris += ic // 3
        for a in range(0, ic, 3):
            ia, ib, icc = seg[a:a + 3]
            if ia == ib or ib == icc or ia == icc:
                errores.append("sección %d: triángulo degenerado en %d" % (si, a // 3))
                break
            if min(ia, ib, icc) < v0 or max(ia, ib, icc) >= v0 + vc:
                errores.append("sección %d: índice fuera de [%d,%d)" % (si, v0, v0 + vc))
                break
        for vi in range(v0, v0 + vc):
            v = g["verts"][vi]
            verts.add(vi)
            if not all(tuple(v[7:9])[k] == tuple(v[7:9])[k] for k in range(2)):
                errores.append("vértice %d: UV NaN" % vi)
            if not (0.0 - 1e-6 <= v[7] <= 1.0 + 1e-6 and 0.0 - 1e-6 <= v[8] <= 1.0 + 1e-6):
                errores.append("vértice %d: UV fuera de 0..1 (%.5f, %.5f)" % (vi, v[7], v[8]))
                break
            if v[3] == 0 and v[4] == 0 and v[5] == 0:
                errores.append("vértice %d: normal nula" % vi)
                break
            sw = sum(v[17:21])
            if not (4094 <= sw <= 4096):
                errores.append("vértice %d: peso suma %d" % (vi, sw))
                break
    if not secs:
        errores.append("no hay secciones del botín en GEOM")
    tex_info = []
    for ti in sorted(tex_idx):
        t = texs[ti]
        nm = len(t["mips"])
        if t["w"] != 256 or t["h"] != 256:
            errores.append("textura %d: %dx%d (se espera 256x256)" % (ti, t["w"], t["h"]))
        if nm != 9:
            errores.append("textura %d: %d mips (se espera 9)" % (ti, nm))
        mw, mh = t["w"], t["h"]
        for k, mp in enumerate(t["mips"]):
            if len(mp) != mw * mh * 4:
                errores.append("textura %d: mip %d mide %d (se espera %d)" %
                               (ti, k, len(mp), mw * mh * 4))
            mw, mh = max(1, mw // 2), max(1, mh // 2)
        if png:
            try:
                from PIL import Image
                im = Image.open(png).convert("RGBA")
                if im.size != (t["w"], t["h"]):
                    errores.append("PNG %s: tamaño %s != %dx%d" % (png, im.size, t["w"], t["h"]))
                elif im.tobytes() != t["mips"][0]:
                    dif = sum(1 for a, b in zip(im.tobytes(), t["mips"][0]) if a != b)
                    errores.append("mip 0 difiere de %s (%d bytes distintos)" % (png, dif))
            except Exception as e:
                errores.append("no se pudo leer el PNG %s: %s" % (png, e))
        tex_info.append({"indice": ti, "tex_id": t["tex_id"], "w": t["w"], "h": t["h"],
                         "mips": nm})
    us = [g["verts"][i][7] for i in verts]
    vs = [g["verts"][i][8] for i in verts]
    uv = [min(us), max(us), min(vs), max(vs)] if us else None
    gs_ok = None
    if gs_uv and uv:
        gs_ok = all(abs(a - b) <= 1e-4 for a, b in zip(uv, gs_uv))
        if not gs_ok:
            errores.append("rango UV %.5f..%.5f %.5f..%.5f != GS %.5f..%.5f %.5f..%.5f" %
                           (uv[0], uv[1], uv[2], uv[3], *gs_uv))
    info = {
        "archivo": path, "slot": slot,
        "materiales": [{"indice": i, "nombre": mats[i]["name"],
                        "tex_index": mats[i]["tex_index"],
                        "flags": mats[i]["flags"],
                        "blend": mats[i]["blend"], "atest_ref": mats[i]["atest_ref"]}
                       for i in boot_m],
        "secciones": secs, "secciones_n": len(secs), "vertices": len(verts),
        "triangulos": tris,
        "uv": {"u_min": uv[0], "u_max": uv[1], "v_min": uv[2], "v_max": uv[3]} if uv else None,
        "gs_uv_coincide": gs_ok, "texturas": tex_info,
        "png_identico": bool(png) and not any("PNG" in e or "mip 0" in e for e in errores),
    }
    return info, errores


def main():
    ap = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("p11m", help="cuerpo .p11m vfmt 1")
    ap.add_argument("--slot", type=lambda x: int(x, 0), default=0x70,
                    help="nodo/slot del botín en el cuerpo (0x70 por defecto)")
    ap.add_argument("--png", help="PNG RGBA de referencia (textura subida por el GS)")
    ap.add_argument("--gs-uv", nargs=4, type=float, metavar=("U0", "U1", "V0", "V1"),
                    help="rango ST efectivo del draw de botines en el GS")
    ap.add_argument("--json", help="guarda el informe en este JSON")
    a = ap.parse_args()
    info, errs = verificar(a.p11m, a.slot, a.png, a.gs_uv)
    if info:
        if a.json:
            with open(a.json, "w") as f:
                json.dump({"info": info, "errores": errs}, f, indent=1)
        print("botines %s: %d secciones, %d vértices, %d triángulos, %d materiales" %
              (a.p11m, info["secciones_n"], info["vertices"], info["triangulos"],
               len(info["materiales"])))
        for mi in info["materiales"]:
            print("  mat %d %s tex=%d flags=%#x blend=%d atest_ref=%d" %
                  (mi["indice"], mi["nombre"], mi["tex_index"], mi["flags"],
                   mi["blend"], mi["atest_ref"]))
        for t in info["texturas"]:
            print("  tex %d id=%#x %dx%d mips=%d" %
                  (t["indice"], t["tex_id"], t["w"], t["h"], t["mips"]))
        if info["uv"]:
            print("  UV U %.5f..%.5f V %.5f..%.5f%s" %
                  (info["uv"]["u_min"], info["uv"]["u_max"], info["uv"]["v_min"],
                   info["uv"]["v_max"],
                   "" if a.gs_uv is None else (" (coincide con GS)" if info["gs_uv_coincide"]
                                               else " (NO coincide con GS)")))
        if a.png:
            print("  mip 0 %s al PNG %s" % ("idéntico" if info["png_identico"] else "DIFIERE",
                                            a.png))
    if errs:
        print("FALLOS (%d):" % len(errs))
        for e in errs[:30]:
            print("  -", e)
        return 1
    print("OK: pieza de botines íntegra")
    return 0


if __name__ == "__main__":
    sys.exit(main())
