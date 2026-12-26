#!/usr/bin/env python3
"""Diagnóstico de sub-meshes de PES 2011 PS2 (cuerpos 0_text.afs) y contraste con .p11m.

Uso:
  diagnostico_ps2_jugador.py 0_text.afs 1232 [1234 ...] [--p11m DIR] [--huesos] [--json SALIDA]
  diagnostico_ps2_jugador.py 0_text.afs --todos [--p11m DIR] [--resumen]
  diagnostico_ps2_jugador.py --help

Por cada trozo (sub-mesh) del bloque 0 (LOD alto) imprime:
  - vertexCount (vértices usados por triángulos válidos tras ADC/paridad GS),
    indexCount (índices VIF, contraste con +0x10) y triangles;
  - bounding box en world bind (escala /32);
  - NaN / posiciones cero / normales cero (origen y tras negar);
  - índices fuera de rango o fuera de grupo;
  - rango de UV efectivo (/4096; botín 0x70 con U*2 como en el GS);
  - suma de pesos 12 bits (rango, suma != 4096 y fuera de 4093..4096);
  - winding: área firmada 0.5*dot(cross(e1,e2), normal media) y recuento + / - / 0.

Invariantes (falla con código 1 si hay errores):
  - índices dentro de grupo y con datos, recuento = campo +0x10 del trozo;
  - grupos con fin-inicio = 4*nverts y ranuras de matriz válidas;
  - sin NaN/Inf en posiciones, normales, UV ni pesos;
  - sin posiciones cero; pesos con suma 4093..4096 y sin suma cero;
  - winding: ninguna malla activa 100 % negativa y >= 90 % positivo global.
Las normales cero de origen (p. ej. 8 vértices en 1232/1187) se informan como
aviso: son datos reales del VIF PS2 y el conversor las sustituye por (0,1,0)
en el shader (misma convención que mesh.vert).

Pérdidas de sub-meshes: cuenta trozos con geometría frente a secciones del
.p11m (con --p11m DIR); cara, pelo, ojos/detalles y overlays dinámicos son
entradas/draws aparte del cuerpo (no están en la entrada 1185-1335). Los
pivotes (huesos) se listan con --huesos; el de cabeza es el hueso 16 (0x10).
"""
import argparse
import json
import math
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import jugador_ps2_a_p11m as J  # noqa: E402
from estadio_ps2_a_p11m import Afs  # noqa: E402


def _vertices_trozo(v_run, groups, sk, bones):
    """Datos por direccion de vertice, mismo calculo que el conversor."""
    out = {}
    for v in v_run:
        a = v["a"]
        if a in out:
            continue
        g = next((x for x in groups if x["start"] <= a < x["end"]), None)
        if g is None:
            out[a] = dict(err="fuera de grupo")
            continue
        nb = g["nweights"] // 2 + 1 if g["nweights"] else 1
        if v["p"] is None or v["n"] is None or v["t"] is None:
            out[a] = dict(err="sin datos")
            continue
        if len(g["slots"]) < nb or any(s >= len(bones) for s in g["slots"][:nb]):
            out[a] = dict(err="slots/huesos")
            continue
        ws = ([max(0, min(4096, int(x))) for x in v["w"][:nb]]
              if (nb > 1 and v["w"]) else [4096])
        sw = float(sum(ws))
        loc = (v["p"][0] / 32.0, v["p"][1] / 32.0, v["p"][2] / 32.0)
        nraw = (v["n"][0] / 32767.0, v["n"][1] / 32767.0, v["n"][2] / 32767.0)
        accp = [0.0, 0.0, 0.0]
        accn = [0.0, 0.0, 0.0]
        joints = []
        for k in range(nb):
            ref = bones[g["slots"][k]]
            if ref[0] == "t1":
                marco, hueso = ref[1], ref[1]
            else:
                marco, hueso = sk["t2_bone"][ref[1]]
            M = sk["world"][marco]
            pb = J.mat4_vec(M, loc)
            nr = J.mat3_rot(M, nraw)
            wf = ws[k] / sw if (nb > 1 and sw > 0) else 1.0
            for d in range(3):
                accp[d] += wf * pb[d]
                accn[d] += wf * nr[d]
            joints.append(hueso)
        nn = math.sqrt(sum(x * x for x in accn))
        if not math.isfinite(nn):
            nout = (float("nan"), float("nan"), float("nan"))
            nrm_cero = False
        elif nn < 1e-9:
            nout = (0.0, 1.0, 0.0)
            nrm_cero = True
        else:
            nout = (-accn[0] / nn, -accn[1] / nn, -accn[2] / nn)
            nrm_cero = False
        out[a] = dict(p=accp, n=nout, nrm_cero=nrm_cero, ws=ws, sw=sw,
                      joints=joints, src_p=v["p"], src_n=v["n"], t=v["t"])
    return out


def analizar_trozo(m, c, size, sk, bones, node_id, cat, chunk_idx):
    errs, warns = [], []
    res = dict(chunk=chunk_idx, node=node_id, cat=cat, off=c, size=size,
               vertexCount=0, indexCount=0, triangles=0, bbox=None,
               nan=0, pos0=0, nrm_src0=0, nrm_out0=0, out_of_range=0,
               uv=None, w_min=None, w_max=None, w_bad=0, w_zero=0,
               wind_pos=0, wind_neg=0, wind_zero=0, signed_area=0.0,
               active=False)
    try:
        ops = J.decode_vif(m, c + 0xB0, c + size)
        groups = J.ps2_groups(m, c, size)
        mem, idx = J.chunk_mesh(m, c, size)
        runs = J.ps2_triangle_runs(m, c, size)
    except Exception as e:
        errs.append("VIF/indices: %s" % e)
        res["errors"] = errs
        res["warnings"] = warns
        return res

    # indices y campo declarado +0x10
    res["indexCount"] = len(idx)
    decl = struct.unpack_from("<I", m, c + 0x10)[0]
    if decl != len(idx):
        errs.append("indices %d != campo +0x10 %d" % (len(idx), decl))
    for a, _f in idx:
        if not any(g["start"] <= a < g["end"] for g in groups):
            res["out_of_range"] += 1
        elif mem.get(a) is None or mem.get(a + 1) is None or mem.get(a + 3) is None:
            res["out_of_range"] += 1
    if res["out_of_range"]:
        errs.append("indices fuera de rango/sin datos: %d" % res["out_of_range"])

    # grupos: fin-inicio = 4*nverts y slots validos
    nslots = len(bones)
    for gi, g in enumerate(groups):
        if g["end"] - g["start"] != 4 * g["nverts"]:
            errs.append("grupo %d: fin-inicio %d != 4*nverts %d" %
                        (gi, g["end"] - g["start"], 4 * g["nverts"]))
        nb = g["nweights"] // 2 + 1 if g["nweights"] else 1
        if len(g["slots"]) < nb or any(s >= nslots for s in g["slots"][:nb]):
            errs.append("grupo %d: %d slots para %d pesos" % (gi, len(g["slots"]), nb))

    # evitar recalcular: recorre una vez todas las tiras
    allv = [v for run in runs for v in run]
    vd = _vertices_trozo(allv, groups, sk, bones)
    pts = []
    us, vs = [], []
    ws_min, ws_max = None, None
    for a, v in vd.items():
        if "err" in v:
            errs.append("vertice %d: %s" % (a, v["err"]))
            continue
        accp, nout = v["p"], v["n"]
        if v["src_p"] == (0, 0, 0):
            res["pos0"] += 1
        if v["src_n"] == (0, 0, 0):
            res["nrm_src0"] += 1
        if v["nrm_cero"]:
            res["nrm_out0"] += 1
        if not all(math.isfinite(x) for x in list(accp) + list(nout) + list(v["ws"])):
            res["nan"] += 1
        sw = v["sw"]
        if ws_min is None or sw < ws_min:
            ws_min = sw
        if ws_max is None or sw > ws_max:
            ws_max = sw
        if sw <= 0:
            res["w_zero"] += 1
            errs.append("vertice %d: suma de pesos 0" % a)
        elif not (4093 <= sw <= 4096):
            res["w_bad"] += 1
            errs.append("vertice %d: suma de pesos %d fuera de 4093..4096" % (a, sw))
        u, vv = v["t"][0] / 4096.0, v["t"][1] / 4096.0
        if node_id == 0x70:
            u *= 2.0
        if not (math.isfinite(u) and math.isfinite(vv)):
            res["nan"] += 1
        us.append(u)
        vs.append(vv)
        pts.append(accp)
    res["vertexCount"] = len(pts)
    res["w_min"], res["w_max"] = ws_min, ws_max
    res["w_bad_total"] = res["w_bad"]
    if res["nan"]:
        errs.append("NaN/Inf en %d valores" % res["nan"])
    if res["pos0"]:
        errs.append("posiciones (0,0,0): %d" % res["pos0"])
    if res["nrm_src0"]:
        warns.append("normales de origen (0,0,0): %d (se usa (0,1,0) como en el shader)" %
                     res["nrm_src0"])
    if pts:
        mn = [min(p[d] for p in pts) for d in range(3)]
        mx = [max(p[d] for p in pts) for d in range(3)]
        res["bbox"] = (mn, mx)
    if us:
        res["uv"] = (min(us), max(us), min(vs), max(vs))

    # triangulos: misma regla de paridad que el conversor; winding vs normal media
    for run in runs:
        seq = [vd.get(v["a"]) for v in run]
        for k in range(2, len(seq)):
            A, B, C = seq[k - 2], seq[k - 1], seq[k]
            if k % 2 == 1:
                B, C = C, B
            if A is None or B is None or C is None:
                continue
            # mismos indices repetidos = degenerado (por direccion)
            if run[k - 2]["a"] == run[k - 1]["a"] or run[k - 1]["a"] == run[k]["a"] or \
                    run[k - 2]["a"] == run[k]["a"]:
                continue
            pa, pb, pc = A["p"], B["p"], C["p"]
            e1 = (pb[0] - pa[0], pb[1] - pa[1], pb[2] - pa[2])
            e2 = (pc[0] - pa[0], pc[1] - pa[1], pc[2] - pa[2])
            cr = (e1[1] * e2[2] - e1[2] * e2[1],
                  e1[2] * e2[0] - e1[0] * e2[2],
                  e1[0] * e2[1] - e1[1] * e2[0])
            area2 = math.sqrt(sum(x * x for x in cr))
            if area2 < 1e-9:
                continue
            res["triangles"] += 1
            n = (A["n"][0] + B["n"][0] + C["n"][0],
                 A["n"][1] + B["n"][1] + C["n"][1],
                 A["n"][2] + B["n"][2] + C["n"][2])
            dot = cr[0] * n[0] + cr[1] * n[1] + cr[2] * n[2]
            if dot > 1e-9:
                res["wind_pos"] += 1
                res["signed_area"] += area2 / 2.0
            elif dot < -1e-9:
                res["wind_neg"] += 1
                res["signed_area"] -= area2 / 2.0
            else:
                res["wind_zero"] += 1
    res["active"] = res["triangles"] > 0
    nz = res["wind_pos"] + res["wind_neg"]
    if res["active"] and nz and res["wind_pos"] == 0 and res["wind_neg"] > 0:
        errs.append("winding 100%% negativo (%d tri)" % res["wind_neg"])
    res["errors"] = errs
    res["warnings"] = warns
    return res


def analizar_cuerpo(afs, rid, p11m_dir=None):
    bs, rawlen = J.read_blocks(afs, rid)
    if len(bs) < 1 or len(bs[0]) <= 0x80:
        raise ValueError("entrada %d: sin bloque de modelo" % rid)
    m = bs[0]
    if m[:12] != b"\x03\x00\xff\xff\x08\x00\x00\x00\x80\x00\x00\x00":
        raise ValueError("entrada %d: bloque 0 sin cabecera 03 00 FF FF" % rid)
    sk = J.load_skeleton(m)
    n_nodes = struct.unpack_from("<I", m, 0x38)[0]
    o_nodes = struct.unpack_from("<I", m, 0x3C)[0]
    nodes = list(struct.unpack_from("<%dI" % n_nodes, m, o_nodes))
    chunks = J.ps2_chunks(m)
    decl = struct.unpack_from("<I", m, 0x20)[0]
    out = dict(id=rid, raw=rawlen, blocks=[len(b) for b in bs], chunks=len(chunks),
               chunks_decl=decl, nodes=nodes, subs=[], errors=[], warnings=[])
    if len(chunks) != decl:
        out["errors"].append("%d trozos leidos != %d declarados" % (len(chunks), decl))
    for ci, (c, size) in enumerate(chunks):
        ni = struct.unpack_from("<I", m, c + 0x34)[0]
        node_id = nodes[ni] if ni < len(nodes) else 0xFFFFFFFF
        if ni >= len(nodes):
            out["errors"].append("trozo %d: nodo %d fuera (%d nodos)" % (ci, ni, len(nodes)))
        raw_flags = struct.unpack_from("<I", m, c + 0x40)[0]
        cat = (raw_flags >> 24) & 0xFF
        bones = J.chunk_bones(m, c)
        r = analizar_trozo(m, c, size, sk, bones, node_id, cat, ci)
        out["subs"].append(r)
        out["errors"].extend("c%d: %s" % (ci, e) for e in r["errors"])
        out["warnings"].extend("c%d: %s" % (ci, w) for w in r["warnings"])
    act = [s for s in out["subs"] if s["active"]]
    out["active_chunks"] = len(act)
    out["vertices"] = sum(s["vertexCount"] for s in act)
    out["triangles"] = sum(s["triangles"] for s in act)
    out["wind_pos"] = sum(s["wind_pos"] for s in act)
    out["wind_neg"] = sum(s["wind_neg"] for s in act)
    out["wind_zero"] = sum(s["wind_zero"] for s in act)
    out["signed_area"] = sum(s["signed_area"] for s in act)
    out["norm_zero_src"] = sum(s["nrm_src0"] for s in act)
    nz = out["wind_pos"] + out["wind_neg"]
    out["wind_pct_pos"] = (100.0 * out["wind_pos"] / nz) if nz else 100.0
    if nz and out["wind_pct_pos"] < 90.0:
        out["errors"].append("winding global positivo %.1f %% < 90 %%" % out["wind_pct_pos"])
    out["bones"] = []
    for i, b in enumerate(sk["bones"]):
        name, parent, t, q, s, inv = b
        out["bones"].append(dict(i=i, parent=parent, t=t, q=q))
    # invariante de rig: world_rest * inv_bind = I y rotaciones propias (det +1)
    rig_err = 0.0
    det_bad = []
    for i, b in enumerate(sk["bones"]):
        invflat = b[5]
        invrow = [invflat[c * 4 + r] for r in range(4) for c in range(4)]
        prod = J.mat4_mul(sk["world"][i], invrow)
        for r in range(4):
            for c in range(4):
                e = abs(prod[r * 4 + c] - (1.0 if r == c else 0.0))
                if e > rig_err:
                    rig_err = e
        M = sk["world"][i]
        det = (M[0] * (M[5] * M[10] - M[6] * M[9]) -
               M[1] * (M[4] * M[10] - M[6] * M[8]) +
               M[2] * (M[4] * M[9] - M[5] * M[8]))
        if det < 0.9:
            det_bad.append((i, det))
    out["rig_error"] = rig_err
    if rig_err > 1e-3:
        out["errors"].append("rig: max |world*inv_bind - I| = %.6f" % rig_err)
    if det_bad:
        out["errors"].append("rig: rotaciones no propias %s" % det_bad)
    out["p11m"] = None
    if p11m_dir:
        path = os.path.join(p11m_dir, "%d.p11m" % rid)
        if os.path.isfile(path):
            import p11m as P
            raw = open(path, "rb").read()
            model = P.read_p11m(path)
            errs, res = P.validate(model)
            pin = dict(path=path, size=len(raw), validate_errors=errs,
                       vfmt=res.get("vertex_format"), bones=res.get("bones"))
            if errs:
                out["errors"].extend("p11m: " + e for e in errs)
            try:
                geom = P.parse_geom(P.block_of(model, P.T_GEOM, 1))
                mats = P.parse_matl(P.block_of(model, P.T_MATL, 1))
                secs = geom["sections"]
                pin["sections"] = len(secs)
                pin["active_sections"] = sum(1 for s in secs if s[2] > 0)
                pin["verts"] = geom["nverts"]
                pin["indices"] = geom["nindices"]
                pin["mats"] = len(mats)
                if len(secs) != len(act):
                    out["errors"].append(
                        "p11m: %d secciones != %d trozos con geometria (posible perdida)"
                        % (len(secs), len(act)))
                if geom["nverts"] != out["vertices"]:
                    out["errors"].append(
                        "p11m: %d vertices != %d reconstruidos"
                        % (geom["nverts"], out["vertices"]))
                if geom["nindices"] != out["triangles"] * 3:
                    out["errors"].append(
                        "p11m: %d indices != %d tri*3"
                        % (geom["nindices"], out["triangles"] * 3))
                pb = P.parse_bounds(P.block_of(model, P.T_BOUNDS, 1))
                if act:
                    mn = [min(s["bbox"][0][d] for s in act) for d in range(3)]
                    mx = [max(s["bbox"][1][d] for s in act) for d in range(3)]
                    berr = max(max(abs(pb["min"][d] - mn[d]), abs(pb["max"][d] - mx[d]))
                               for d in range(3))
                    pin["bounds_err"] = berr
                    if berr > 1e-3:
                        out["errors"].append("p11m: BOUNDS difiere %.4f" % berr)
                pidx = geom["indices"]
                pbad = sum(1 for i in pidx if i >= geom["nverts"])
                pin["indices_out_of_range"] = pbad
                if pbad:
                    out["errors"].append("p11m: %d indices fuera de rango" % pbad)
                wbad = wzero = jbad = 0
                nnorm_zero = 0
                for v in geom["verts"]:
                    sw = sum(v[17:21])
                    if sw <= 0:
                        wzero += 1
                    elif not (4093 <= sw <= 4096):
                        wbad += 1
                    for j in v[13:17]:
                        if j >= 19:
                            jbad += 1
                    if v[3] == 0 and v[4] == 0 and v[5] == 0:
                        nnorm_zero += 1
                if wzero or wbad or jbad:
                    out["errors"].append(
                        "p11m: pesos malos (suma0=%d fuera=%d) joints>=19=%d"
                        % (wzero, wbad, jbad))
                pin["weight_zero"] = wzero
                pin["weight_bad"] = wbad
                pin["joints_bad"] = jbad
                pin["normal_zero"] = nnorm_zero
            except Exception as e:
                out["errors"].append("p11m: al analizar geometria: %s" % e)
            out["p11m"] = pin
        else:
            out["warnings"].append("p11m no encontrado: %s" % path)
    return out


def imprimir_cuerpo(o, huesos=False, verbose=False):
    print("=== cuerpo %d: %d trozos (%d activos), %d v, %d tri, raw=%d B, bloques=%s" % (
        o["id"], o["chunks"], o["active_chunks"], o["vertices"], o["triangles"],
        o["raw"], ",".join(str(x) for x in o["blocks"])))
    print("  nodos: %s" % ",".join("%#x" % x for x in o["nodes"]))
    if not verbose:
        print("  c  nodo cat  v    i    t  bbox(x0..x1 y0..y1 z0..z1)                         "
              "nan/p0/nc  oor  UV(u0..u1 v0..v1)          w[min..max] bad  wind +/-/0 area")
    for s in o["subs"]:
        if not s["active"] and not verbose:
            continue
        if s.get("bbox"):
            mn, mx = s["bbox"]
            bb = "x[%.1f,%.1f] y[%.1f,%.1f] z[%.1f,%.1f]" % (
                mn[0], mx[0], mn[1], mx[1], mn[2], mx[2])
        else:
            bb = "."
        uv = s.get("uv")
        uvs = "U[%.3f,%.3f] V[%.3f,%.3f]" % uv if uv else "."
        w = "%d..%d" % (s["w_min"], s["w_max"]) if s["w_min"] is not None else "."
        print("  c%02d n%04x c%02d %4d %4d %4d  %-38s %3d/%2d/%2d %3d  %-26s %-9s %3d  %3d/%3d/%3d %+10.1f" % (
            s["chunk"], s["node"], s["cat"], s["vertexCount"], s["indexCount"],
            s["triangles"], bb, s["nan"], s["pos0"], s["nrm_src0"],
            s["out_of_range"], uvs, w, s["w_bad"] + s["w_zero"],
            s["wind_pos"], s["wind_neg"], s["wind_zero"], s["signed_area"]))
    print("  rig: max |world_rest * inv_bind - I| = %.2e" % o["rig_error"])
    print("  winding global: +%d -%d 0=%d (positivo %.1f%%), area firmada %.1f" % (
        o["wind_pos"], o["wind_neg"], o["wind_zero"], o["wind_pct_pos"], o["signed_area"]))
    if o["norm_zero_src"]:
        print("  aviso: normales de origen (0,0,0): %d (convencion del conversor: (0,1,0))" %
              o["norm_zero_src"])
    if o["p11m"]:
        p = o["p11m"]
        print("  .p11m %s: vfmt=%s huesos=%s sec=%s activas=%s v=%s i=%s mat=%s %d B" % (
            os.path.basename(p["path"]), p.get("vfmt"), p.get("bones"),
            p.get("sections"), p.get("active_sections"), p.get("verts"),
            p.get("indices"), p.get("mats"), p["size"]))
    if huesos:
        print("  huesos (pivotes, TRS local de reposo):")
        for b in o["bones"]:
            print("    b%02d padre=%-4s t=(%.2f, %.2f, %.2f)" % (
                b["i"], "-" if b["parent"] is None else str(b["parent"]),
                b["t"][0], b["t"][1], b["t"][2]))
    if o["errors"]:
        print("  ERRORES (%d):" % len(o["errors"]))
        for e in o["errors"][:40]:
            print("    - " + e)
        if len(o["errors"]) > 40:
            print("    ... %d mas" % (len(o["errors"]) - 40))
    if o["warnings"]:
        print("  avisos (%d):" % len(o["warnings"]))
        for w in o["warnings"][:20]:
            print("    - " + w)
        if len(o["warnings"]) > 20:
            print("    ... %d mas" % (len(o["warnings"]) - 20))


def main():
    ap = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("afs", help="0_text.afs de PES 2011 PS2 (2011PS2)")
    ap.add_argument("ids", nargs="*", type=int, help="IDs de cuerpo (1185..1335)")
    ap.add_argument("--todos", action="store_true", help="analiza los 73 cuerpos reales")
    ap.add_argument("--p11m", metavar="DIR", default=None,
                    help="contrasta con DIR/<ID>.p11m (secciones, validacion, pesos)")
    ap.add_argument("--huesos", action="store_true", help="muestra pivotes/esqueleto")
    ap.add_argument("--resumen", action="store_true",
                    help="con --todos: una linea por cuerpo (sin sub-meshes)")
    ap.add_argument("--verbose", action="store_true",
                    help="incluye trozos sin geometria")
    ap.add_argument("--json", metavar="ARCHIVO", default=None)
    a = ap.parse_args()
    if not a.ids and not a.todos:
        ap.error("indica al menos un ID o --todos")
    afs = Afs(a.afs)
    ids = J.body_ids(afs) if a.todos else a.ids
    salidas = []
    errores = 0
    for rid in ids:
        try:
            o = analizar_cuerpo(afs, rid, p11m_dir=a.p11m)
        except Exception as e:
            print("ERROR cuerpo %d: %s" % (rid, e), file=sys.stderr)
            errores += 1
            continue
        salidas.append(o)
        if o["errors"]:
            errores += 1
        if a.resumen:
            print("%d: chunks=%d act=%d v=%d tri=%d wind+=%.1f%% rig=%.1e err=%d warn=%d%s" % (
                rid, o["chunks"], o["active_chunks"], o["vertices"], o["triangles"],
                o["wind_pct_pos"], o["rig_error"], len(o["errors"]), len(o["warnings"]),
                (" p11m_sec=%s" % o["p11m"].get("sections")) if o["p11m"] else ""))
        else:
            imprimir_cuerpo(o, huesos=a.huesos, verbose=a.verbose)
    if a.json:
        with open(a.json, "w") as f:
            json.dump(salidas, f)
    if a.todos or len(ids) > 1:
        print("TOTAL %d cuerpos, %d con errores" % (len(salidas), errores))
    return 1 if errores else 0


if __name__ == "__main__":
    sys.exit(main())
