#!/usr/bin/env python3
"""Convierte las animaciones de cuerpo de PES 2011 PS2 (`0_text.afs`) a `.p11m` (SKEL+ANIM).

Uso:
  anim_ps2_a_p11m.py 0_text.afs ENTRADA SALIDA.p11m
  anim_ps2_a_p11m.py 0_text.afs --lista
  anim_ps2_a_p11m.py 0_text.afs --todos DIR [--resumen]
  anim_ps2_a_p11m.py --help

Formato medido (PES-PSP/kitserver11/docs/animaciones_ps2.md y conv_anim_ps2_psp.py):
  - Entrada AFS: cabecera 32 B (tipo, tamano comprimido, tamano descomprimido) +
    zlib o crudo; cuerpo = contenedor {n, 8, offsets[n]} de 2 bloques.
  - Bloque 0: cabecera 0x20 + u32 n_sub en +0x20 + n_sub+1 offsets u32 en +0x24
    relativos a +0x20 (offs[0]=8, tabla de pistas). Pista k: prefijo + N fotogramas
    de 164 B + cola. En prefijo-12 hay u32 = 164*N + 0x1C. Cola: u32 N + N-1 pares
    (tiempo f32, offset u32) con paso 1/30 s o 1/15 s + par centinela (0, offset).
  - Fotograma (164 B): 19 cuaterniones unitarios int16 (x,y,z,w; /32767) con 3
    float32 de posicion de raiz intercalados tras el cuaternario 0:
    bytes 0..8 raiz, 8..20 posicion raiz (x, y, z; la y va negada), 20..164 los
    18 cuaterniones restantes (huesos 1..18).
  - Cuaterniones: son la rotacion local de cada hueso; la raiz lleva un giro extra
    de 180 grados en z (FLIP = diag(-1,-1,1), docs/animaciones_visor.md): la rotacion
    estandar de la raiz es q0 * (0,0,1,0). La traslacion de la raiz pasa a
    (x, -y, z) en unidades del modelo (mismas que el cuerpo PS2; /32 para metros).
  - Salida `.p11m` tipo animacion: SKEL (los 19 huesos de la entrada 1187, identicos
    en los 73 cuerpos) + ANIM (un clip por pista valida; canales 0..18 path R con
    los cuaterniones locales estandar y hueso 0 path T con la posicion de raiz).
    Bloques META con entrada, pistas, fps y omitidas. No lleva GEOM/MATL/TEX.
  - Pistas sin cola valida (p. ej. pista 9 de 497/501/511/514, parte de 742) se
    omiten y se anotan en META.
"""
import argparse
import math
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import p11m as P  # noqa: E402
from estadio_ps2_a_p11m import Afs, entry_payload  # noqa: E402
from jugador_ps2_a_p11m import read_blocks, load_skeleton, quat_mul, quat_normalize  # noqa: E402

FR = 164
QFLIP = (0.0, 0.0, 1.0, 0.0)
BODY_SKELETON = 1187


def split_blocks_body(body):
    if len(body) < 12:
        return None
    n = struct.unpack_from("<I", body, 0)[0]
    if not (0 < n <= 16 and struct.unpack_from("<I", body, 4)[0] == 8 and 8 + 4 * n <= len(body)):
        return None
    offs = list(struct.unpack_from("<%dI" % n, body, 8)) + [len(body)]
    if not all(offs[k] <= offs[k + 1] <= len(body) for k in range(n)):
        return None
    return [body[offs[k]:offs[k + 1]] for k in range(n)]


def parse_tracks(b0):
    if len(b0) < 0x28:
        return None
    n = struct.unpack_from("<I", b0, 0x20)[0]
    if not (1 <= n <= 512) or 0x24 + 4 * (n + 1) > len(b0):
        return None
    offs = list(struct.unpack_from("<%dI" % (n + 1), b0, 0x24))
    if offs[0] != 8:
        return None
    # Un offset 0 = pista vacia; el fin de una pista es el siguiente offset no nulo.
    tr = []
    for k in range(1, n + 1):
        if offs[k] == 0:
            tr.append(b"")
            continue
        nxt = next((offs[j] for j in range(k + 1, n + 1) if offs[j]), len(b0) - 0x20)
        ini = 0x20 + offs[k]
        fin = 0x20 + nxt
        if ini > fin or fin > len(b0):
            return None
        tr.append(b0[ini:fin])
    return tr


def find_tail(sb):
    """(base, nframes, paso) de la cola PS2 valida (paso 1/30 o 1/15)."""
    if len(sb) < 4:
        return None
    for paso in (1.0 / 30.0, 1.0 / 15.0):
        pat = struct.pack("<fI", paso, 0x1C)
        idx = sb.find(pat)
        while idx != -1:
            p = idx
            if p >= 4:
                cnt = struct.unpack_from("<I", sb, p - 4)[0]
                if 2 <= cnt <= 8192:
                    base = p - 4 - FR * cnt
                    if base >= 0 and p + 8 * cnt <= len(sb):
                        ok = True
                        for i in range(cnt - 1):
                            t, off = struct.unpack_from("<fI", sb, p + 8 * i)
                            if abs(t - (i + 1) * paso) > 1e-4 or off != 0x1C + FR * i:
                                ok = False
                                break
                        if ok:
                            t, off = struct.unpack_from("<fI", sb, p + 8 * (cnt - 1))
                            if abs(t) < 1e-4 and off == 0x1C + FR * (cnt - 1):
                                return base, cnt, paso
            idx = sb.find(pat, idx + 1)
    return None


def decode_track(sb):
    """Pista -> (tiempos, frames[list of (root_pos3, 19 quats)) o error."""
    r = find_tail(sb)
    if not r:
        return None, "notail"
    base, cnt, paso = r
    if base + FR * cnt > len(sb):
        return None, "frames fuera"
    p = base + FR * cnt + 4      # tras el u32 de cuenta
    times = [0.0]
    for i in range(cnt - 1):
        t = struct.unpack_from("<f", sb, p + 8 * i)[0]
        times.append(float(t))
    frames = []
    for i in range(cnt):
        fr = sb[base + FR * i:base + FR * (i + 1)]
        rq = struct.unpack_from("<4h", fr, 0)
        rp = struct.unpack_from("<3f", fr, 8)
        qs = []
        rawq = [rq] + [struct.unpack_from("<4h", fr, 20 + 8 * k) for k in range(18)]
        for q in rawq:
            if not all(-32768 <= x <= 32767 for x in q):
                return None, "cuaternion fuera"
            v = tuple(x / 32767.0 for x in q)
            if sum(x * x for x in v) < 1e-8:
                return None, "cuaternion nulo"
            qs.append(quat_normalize(v))
        # raiz: rotacion estandar = q0 * FLIP
        qs[0] = quat_normalize(quat_mul(qs[0], QFLIP))
        pos = (float(rp[0]), float(-rp[1]), float(rp[2]))
        if not all(math.isfinite(x) for x in pos):
            return None, "posicion no finita"
        frames.append((pos, qs))
    return (times, frames, paso, cnt), None


def skeleton_from_body(afs, body_id):
    bs, _ = read_blocks(afs, body_id)
    sk = load_skeleton(bs[0])
    return sk


def convert_tracks(tracks, rid, skel_bytes):
    clips = []
    omitted = []
    for k, sb in enumerate(tracks):
        if not sb:
            omitted.append("t%d:vacia" % k)
            continue
        dec, err = decode_track(sb)
        if dec is None:
            omitted.append("t%d:%s" % (k, err))
            continue
        times, frames, paso, cnt = dec
        fps = int(round(1.0 / paso))
        times = [i * paso for i in range(cnt)] if all(
            abs(times[i] - i * paso) < 1e-4 for i in range(cnt)) else times
        chans = []
        # raiz traslacion
        chans.append((0, 0, 0, list(times),
                      [c for f in frames for c in (f[0][0], f[0][1], f[0][2], 1.0)]))
        # 19 rotaciones locales
        for b in range(19):
            chans.append((b, 1, 0, list(times),
                          [c for f in frames for c in f[1][b]]))
        duracion = cnt * paso
        clips.append(("ps2_%d_t%d" % (rid, k), duracion, float(fps), chans))
    blocks = [
        (P.T_SKEL, 1, skel_bytes),
        (P.T_ANIM, 1, P.build_anim(clips)),
    ]
    kv = [
        ("formato", "P11M 1"),
        ("tipo", "animacion"),
        ("subtipo", "jugador_cuerpo_19_huesos"),
        ("origen", "PES2011 PS2 0_text.afs (2011PS2)"),
        ("entrada", rid),
        ("esqueleto", "19 huesos de la entrada %d (identico en los 73 cuerpos)" % BODY_SKELETON),
        ("pistas", len(tracks)),
        ("pistas_validas", len(clips)),
        ("pistas_omitidas", ",".join(omitted) or "ninguna"),
        ("fotogramas_totales", sum(len(c[3][0][3]) for c in clips)),
        ("fps", ",".join(sorted(set(str(int(round(c[2]))) for c in clips))) or "-"),
        ("conversion_raiz", "cuaternion q0*FLIP(0,0,1,0); posicion raiz (x,-y,z)"),
        ("canales", "path 0=T hueso 0; path 1=R huesos 0..18; interp 0 lineal/slerp"),
    ]
    blocks.append((P.T_META, 1, P.build_meta(kv)))
    raw = P.pack_p11m(blocks, flags=P.FLAG_ANIM)
    return raw, dict(id=rid, tracks=len(tracks), valid=len(clips),
                     omitted=omitted, keys=sum(len(c[3][0][3]) for c in clips),
                     tam=len(raw), fps=sorted(set(int(round(c[2])) for c in clips)))


def scan_animaciones(afs):
    """Devuelve {id: (bloques, pistas)} para entradas con bloque0 de pistas."""
    out = {}
    for i in range(afs.n):
        if afs.ent[i][1] < 100:
            continue
        try:
            body = entry_payload(afs.raw(i))
        except Exception:
            continue
        bs = split_blocks_body(body)
        if not bs:
            continue
        tr = parse_tracks(bs[0])
        if not tr:
            continue
        # al menos una pista con cola valida
        if any(find_tail(sb) for sb in tr if sb):
            out[i] = tr
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("afs", nargs="?", help="0_text.afs de PES 2011 PS2 (2011PS2)")
    ap.add_argument("id", nargs="?", help="ID de entrada de animacion (p. ej. 124)")
    ap.add_argument("salida", nargs="?", help="salida .p11m")
    ap.add_argument("--body", type=int, default=BODY_SKELETON, help="entrada del cuerpo para el SKEL (1187)")
    ap.add_argument("--lista", action="store_true", help="lista entradas con pistas de animacion")
    ap.add_argument("--todos", metavar="DIR", help="convierte todas las animaciones a DIR/<ID>.p11m")
    ap.add_argument("--resumen", action="store_true", help="imprime una linea por entrada")
    a = ap.parse_args()
    if not a.afs:
        ap.error("hace falta 0_text.afs")
    afs = Afs(a.afs)
    if a.lista:
        an = scan_animaciones(afs)
        print("%d entradas de animacion: %s" % (len(an), " ".join(map(str, sorted(an)))))
        return 0
    sk = skeleton_from_body(afs, a.body)
    skel_bytes = P.build_skel(sk["bones"])
    if a.todos:
        os.makedirs(a.todos, exist_ok=True)
        an = scan_animaciones(afs)
        errores = 0
        tot = 0
        nconv = 0
        for rid in sorted(an):
            try:
                raw, info = convert_tracks(an[rid], rid, skel_bytes)
                ruta = os.path.join(a.todos, "%d.p11m" % rid)
                open(ruta, "wb").write(raw)
                m = P.read_p11m(ruta)
                errs, _r = P.validate(m)
                if errs:
                    raise ValueError("validacion: " + "; ".join(errs))
                tot += info["tam"]
                nconv += 1
                if a.resumen:
                    print("%d: %d/%d pistas %d claves %d B fps=%s omit=%s" % (
                        rid, info["valid"], info["tracks"], info["keys"], info["tam"],
                        ",".join(map(str, info["fps"])),
                        ",".join(info["omitted"]) or "-"))
            except Exception as e:
                errores += 1
                print("ERROR %d: %s" % (rid, e), file=sys.stderr)
        print("%d animaciones (%d entradas), %d errores, %.1f MB" % (
            nconv, len(an), errores, tot / 1048576.0))
        return 1 if errores else 0
    if not a.id or not a.salida:
        ap.error("hacen falta ID y SALIDA (o --lista / --todos DIR)")
    rid = int(a.id)
    ent = afs.raw(rid)
    bs = split_blocks_body(entry_payload(ent))
    if not bs:
        raise SystemExit("entrada %d sin bloques" % rid)
    tr = parse_tracks(bs[0])
    if not tr:
        raise SystemExit("entrada %d sin pistas" % rid)
    raw, info = convert_tracks(tr, rid, skel_bytes)
    open(a.salida, "wb").write(raw)
    m = P.read_p11m(a.salida)
    errs, _r = P.validate(m)
    if errs:
        print("INVALIDO: " + "; ".join(errs), file=sys.stderr)
        return 1
    print("ID %d -> %s: %d/%d pistas validas, %d claves, %d B, omitidas=%s" % (
        rid, a.salida, info["valid"], info["tracks"], info["keys"], info["tam"],
        ",".join(info["omitted"]) or "ninguna"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
