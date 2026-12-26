#!/usr/bin/env python3
"""Empaqueta las animaciones de cuerpo de PES 2011 PS2 (`0_text.afs`) en `.p11m` (ANIM v2).

Uso:
  anim_ps2_a_p11m.py 0_text.afs ENTRADA SALIDA.p11m
  anim_ps2_a_p11m.py 0_text.afs --lista
  anim_ps2_a_p11m.py 0_text.afs --todos DIR [--resumen]
  anim_ps2_a_p11m.py --help

NO convierte ni transforma las animaciones: son las pistas originales de PES 2011 PS2
hechas para el esqueleto de 19 huesos de sus modelos. El bloque `ANIM v2` del `.p11m`
guarda por pista el nombre, flags, nº de fotogramas, longitud del prefijo y los bytes
ORIGINALES completos de la pista (prefijo + fotogramas de 164 B + cola + relleno), sin
aplicar FLIP a la raiz, sin negar la y, sin normalizar cuaterniones y sin re-muestrear.
El runtime nativo interpreta la convencion PS2 original (raiz q0*FLIP(0,0,1,0),
posicion de raiz (x, -y, z), cuaterniones int16 /32767) al aplicar el clip.

Formato de la pista PS2 (PES-PSP/kitserver11/docs/animaciones_ps2.md):
  - Entrada AFS: cabecera 32 B + zlib/crudo; cuerpo contenedor {n,8,offsets[n]} de 2
    bloques. Bloque 0: cabecera 0x20, n_sub en +0x20, n_sub+1 offsets u32 en +0x24
    relativos a +0x20 (offset 0 = pista vacia; offs[0]=8).
  - Pista: prefijo (prefijo-12 = 164*N + 0x1C) + N fotogramas de 164 B + cola:
    u32 N + N-1 pares (tiempo f32, desplazamiento u32), paso 1/30 o 1/15 s, + centinela.
  - Fotograma: 4 int16 raiz + 3 float32 posicion raiz + 18 cuaterniones int16 (4 cada
    uno). Las pistas sin cola estandar se conservan tambien (flags RAW) sin tocar.
  - SKEL: los 19 huesos de la entrada 1187 (identicos en los 73 cuerpos PS2).
"""
import argparse
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import p11m as P  # noqa: E402
from estadio_ps2_a_p11m import Afs, entry_payload  # noqa: E402
from jugador_ps2_a_p11m import read_blocks, load_skeleton  # noqa: E402

FR = 164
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
    """Lista de pistas con sus bytes originales; b'' para pistas vacias (offset 0)."""
    if len(b0) < 0x28:
        return None
    n = struct.unpack_from("<I", b0, 0x20)[0]
    if not (1 <= n <= 512) or 0x24 + 4 * (n + 1) > len(b0):
        return None
    offs = list(struct.unpack_from("<%dI" % (n + 1), b0, 0x24))
    if offs[0] != 8:
        return None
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
    """(base, nframes, paso) si la pista tiene cola estandar PS2 (1/30 o 1/15 s)."""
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


def skeleton_from_body(afs, body_id):
    bs, _ = read_blocks(afs, body_id)
    return load_skeleton(bs[0])


def convert_tracks(tracks, rid, skel_bytes):
    clips = []
    valid = raw = empty = 0
    keys = 0
    fps = set()
    for k, sb in enumerate(tracks):
        name = "ps2_%d_t%03d" % (rid, k)
        if not sb:
            flags, nframes, prefix = P.ANIM2_FLAG_EMPTY, 0, 0
            empty += 1
        else:
            r = find_tail(sb)
            if r:
                base, cnt, paso = r
                flags, nframes, prefix = P.ANIM2_FLAG_VALID, cnt, base
                valid += 1
                keys += cnt
                fps.add(int(round(1.0 / paso)))
            else:
                flags, nframes, prefix = P.ANIM2_FLAG_RAW, 0, 0
                raw += 1
        clips.append((name, flags, nframes, prefix, sb))
    block = P.build_anim_native(clips)
    kv = [
        ("formato", "P11M 1"),
        ("tipo", "animacion"),
        ("subtipo", "jugador_cuerpo_19_huesos"),
        ("origen", "PES2011 PS2 0_text.afs (2011PS2)"),
        ("entrada", rid),
        ("anim_block", "v2 (pistas originales PS2 sin transformar)"),
        ("esqueleto", "19 huesos de la entrada %d (identico en los 73 cuerpos)" % BODY_SKELETON),
        ("pistas", len(tracks)),
        ("pistas_validas", valid),
        ("pistas_sin_cola", raw),
        ("pistas_vacias", empty),
        ("fotogramas_totales", keys),
        ("fps", ",".join(str(x) for x in sorted(fps)) or "-"),
        ("convencion", "PS2 original: fotograma 164 B, raiz q0*FLIP(0,0,1,0), posicion raiz (x,-y,z), quats int16/32767; el runtime lo aplica nativamente"),
        ("datos", "prefijo + fotogramas + cola + relleno exactos por pista (sin recortar ni re-muestrear)"),
    ]
    blocks = [
        (P.T_SKEL, 1, skel_bytes),
        (P.T_ANIM, 2, block),
        (P.T_META, 1, P.build_meta(kv)),
    ]
    raw_file = P.pack_p11m(blocks, flags=P.FLAG_ANIM)
    return raw_file, dict(id=rid, tracks=len(tracks), valid=valid, raw=raw,
                          empty=empty, keys=keys, tam=len(raw_file), fps=sorted(fps))


def scan_animaciones(afs):
    """{id: pistas} para entradas con bloque 0 de pistas y al menos una cola valida."""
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
                    print("%d: %d/%d validas, %d sin cola, %d vacias, %d claves, %d B fps=%s" % (
                        rid, info["valid"], info["tracks"], info["raw"], info["empty"],
                        info["keys"], info["tam"], ",".join(map(str, info["fps"]))))
            except Exception as e:
                errores += 1
                print("ERROR %d: %s" % (rid, e), file=sys.stderr)
        print("%d animaciones (%d entradas), %d errores, %.1f MB" % (
            nconv, len(an), errores, tot / 1048576.0))
        return 1 if errores else 0
    if not a.id or not a.salida:
        ap.error("hacen falta ID y SALIDA (o --lista / --todos DIR)")
    rid = int(a.id)
    bs = split_blocks_body(entry_payload(afs.raw(rid)))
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
    print("ID %d -> %s: %d/%d pistas validas, %d sin cola, %d vacias, %d claves, %d B" % (
        rid, a.salida, info["valid"], info["tracks"], info["raw"], info["empty"],
        info["keys"], info["tam"]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
