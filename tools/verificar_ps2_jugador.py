#!/usr/bin/env python3
"""Verifica que los cuerpos y animaciones PS2 de `.p11m` forman un conjunto completo.

Comprueba:
  - Todos los cuerpos y todas las animaciones comparten exactamente el mismo bloque SKEL
    (19 huesos, padres, TRS local e inv_bind): las animaciones se hicieron para ese
    esqueleto y se aplican sin retarget ni transformacion.
  - En cada pista valida (ANIM v2) los fotogramas originales tienen 19 cuaterniones
    unitarios y posicion de raiz finita; se evalua la pose completa (convencion PS2:
    raiz q0*FLIP(0,0,1,0), posicion (x,-y,z)) en el primer, medio y ultimo fotograma y
    se comprueba que rotaciones/posiciones son finitas y acotadas.
  - Cada cuerpo: GEOM vfmt 1 valido, SKEL de 19 huesos y todos los joints < 19, y el
    botin completo: nodo 0x70 cat 0 (bota) y cat 37 (tacos, 32 triangulos).

Uso:
  verificar_ps2_jugador.py [--bodies DIR] [--anims DIR] [--faces DIR] [--hair DIR]
"""
import argparse
import math
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import p11m as P  # noqa: E402

ROOT = os.path.dirname(HERE)


def q2m(q):
    x, y, z, w = q
    return ((1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)),
            (2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)),
            (2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)))


def mm(A, B):
    return tuple(tuple(sum(A[r][k] * B[k][c] for k in range(3)) for c in range(3)) for r in range(3))


def pose_frame(fr, parents):
    """Convencion PS2 original (la que aplicara el runtime). Devuelve (W[19], P[19])."""
    rq = struct.unpack_from("<4h", fr, 0)
    rp = struct.unpack_from("<3f", fr, 8)
    raw = [rq] + [struct.unpack_from("<4h", fr, 20 + 8 * k) for k in range(18)]
    qs = []
    for q in raw:
        v = [x / 32767.0 for x in q]
        n = math.sqrt(sum(x * x for x in v))
        if n < 1e-6:
            raise ValueError("cuaternion nulo")
        qs.append([x / n for x in v])
    # matrices locales (huesos 1..18)
    L = [q2m(q) for q in qs]
    W = [None] * 19
    P = [None] * 19
    # raiz: q2m(q0*FLIP) = q2m(q0) @ FLIP (FLIP = diag(-1,-1,1))
    r0 = q2m(qs[0])
    W[0] = tuple(tuple(r0[r][c] * (-1.0 if c < 2 else 1.0) for c in range(3)) for r in range(3))
    P[0] = (rp[0], -rp[1], rp[2])
    for i in range(1, 19):
        p = parents[i]
        if p >= i:
            raise ValueError("padre %d >= hijo %d" % (p, i))
        W[i] = mm(W[p], L[i])
        P[i] = P[p]  # solo se valida la jerarquia rotacional y la raiz; offsets en el modelo
    return W, P


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--bodies", default=os.path.join(ROOT, "assets/players_ps2/bodies"))
    ap.add_argument("--anims", default=os.path.join(ROOT, "assets/animations/body"))
    ap.add_argument("--faces", default=os.path.join(ROOT, "assets/players_ps2/faces"))
    ap.add_argument("--hair", default=os.path.join(ROOT, "assets/players_ps2/hair"))
    a = ap.parse_args()

    bodies = sorted(f for f in os.listdir(a.bodies) if f.endswith(".p11m"))
    anims = sorted(f for f in os.listdir(a.anims) if f.endswith(".p11m"))
    if not bodies or not anims:
        print("faltan assets en %s / %s" % (a.bodies, a.anims), file=sys.stderr)
        return 2
    skel_ref = None
    errs = []
    # Cuerpos
    nb = 0
    for f in bodies:
        m = P.read_p11m(os.path.join(a.bodies, f))
        e, r = P.validate(m)
        if e:
            errs.append("cuerpo %s: %s" % (f, "; ".join(e)))
            continue
        if r.get("vertex_format") != 1 or r.get("bones") != 19:
            errs.append("cuerpo %s: vfmt=%s huesos=%s" % (f, r.get("vertex_format"), r.get("bones")))
        g = P.parse_geom(P.block_of(m, P.T_GEOM, 1))
        secs = g["sections"]
        boot = [s for s in secs if s[6] == 0x70 and s[7] == 0]
        studs = [s for s in secs if s[6] == 0x70 and s[7] == 37]
        if not boot:
            errs.append("cuerpo %s: sin botin (0x70 c0)" % f)
        if not studs or sum(s[2] for s in studs) // 3 != 32:
            errs.append("cuerpo %s: tacos (0x70 c37) ausentes o no son 32 triangulos" % f)
        sk = P.block_of(m, P.T_SKEL)
        if skel_ref is None:
            skel_ref = sk
        elif sk != skel_ref:
            errs.append("cuerpo %s: SKEL distinto al de referencia" % f)
        nb += 1
    bones = P.parse_skel(skel_ref) if skel_ref else []
    parents = [-1 if b["parent"] == 0xFFFFFFFF else b["parent"] for b in bones]
    print("cuerpos=%d validos=%d SKEL_bytes=%d huesos=%d" % (len(bodies), nb, len(skel_ref or b""), len(bones)))

    # Animaciones
    na = ntracks = nvalid = nframes = nraw = nempty = 0
    for f in anims:
        m = P.read_p11m(os.path.join(a.anims, f))
        e, r = P.validate(m)
        if e:
            errs.append("animacion %s: %s" % (f, "; ".join(e)))
            continue
        if P.block_of(m, P.T_SKEL) != skel_ref:
            errs.append("animacion %s: SKEL distinto al del cuerpo" % f)
        clips = P.parse_anim_native(P.block_of(m, P.T_ANIM, 2))
        na += 1
        for c in clips:
            ntracks += 1
            if c["flags"] & P.ANIM2_FLAG_EMPTY:
                nempty += 1
                continue
            if not (c["flags"] & P.ANIM2_FLAG_VALID):
                nraw += 1
                continue
            nvalid += 1
            n = c["nframes"]
            nframes += n
            data = c["data"]
            pre = c["prefix_len"]
            # Validar todos los fotogramas: cuaterniones unitarios y posicion finita
            for k in range(n):
                fr = data[pre + 164 * k:pre + 164 * (k + 1)]
                rp = struct.unpack_from("<3f", fr, 8)
                if not all(math.isfinite(x) for x in rp):
                    errs.append("anim %s %s f%d: posicion no finita" % (f, c["name"], k))
                    break
                for q in range(19):
                    off = 0 if q == 0 else 20 + 8 * (q - 1)
                    qq = struct.unpack_from("<4h", fr, off)
                    nq = math.sqrt(sum((x / 32767.0) ** 2 for x in qq))
                    if abs(nq - 1.0) > 0.03:
                        errs.append("anim %s %s f%d q%d: norma %.4f" % (f, c["name"], k, q, nq))
                        break
                if errs and errs[-1].startswith("anim "):
                    break
            # Evaluar pose en primer/medio/ultimo fotograma
            for k in (0, n // 2, n - 1):
                fr = data[pre + 164 * k:pre + 164 * (k + 1)]
                try:
                    W, Pp = pose_frame(fr, parents)
                except Exception as ex:
                    errs.append("anim %s %s f%d: %s" % (f, c["name"], k, ex))
                    break
                if any(not math.isfinite(x) for M in W for row in M for x in row):
                    errs.append("anim %s %s f%d: rotacion no finita" % (f, c["name"], k))
                    break
                if any(abs(x) > 1e5 for x in Pp[0]):
                    errs.append("anim %s %s f%d: raiz fuera de rango" % (f, c["name"], k))
                    break
    print("animaciones=%d pistas=%d validas=%d sin_cola=%d vacias=%d fotogramas=%d" % (
        na, ntracks, nvalid, nraw, nempty, nframes))
    for nombre, dirp in (("caras", a.faces), ("pelos", a.hair)):
        if not dirp or not os.path.isdir(dirp):
            continue
        files = sorted(f for f in os.listdir(dirp) if f.endswith(".p11m"))
        if not files:
            continue
        ok = 0
        for f in files:
            m = P.read_p11m(os.path.join(dirp, f))
            e, r = P.validate(m)
            if e:
                errs.append("%s %s: %s" % (nombre, f, "; ".join(e)))
            elif r.get("vertex_format") != 2 or r.get("ntextures") != 1:
                errs.append("%s %s: vfmt=%s tex=%s" % (
                    nombre, f, r.get("vertex_format"), r.get("ntextures")))
            else:
                ok += 1
        print("%s=%d validos=%d" % (nombre, len(files), ok))
    if errs:
        print("ERRORES: %d" % len(errs))
        for x in errs[:30]:
            print("  " + x)
        return 1
    print("OK: cuerpos/animaciones/caras/pelos validados sin errores")
    return 0


if __name__ == "__main__":
    sys.exit(main())
