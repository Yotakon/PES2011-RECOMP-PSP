#!/usr/bin/env python3
"""Mide las frases de comentario (MSOUND) a partir del registro de PES 2011.

Uso:
    msound_report.py log.txt [--index build/msound_index.tsv] [--verbose]

Lee las líneas `[voz] ...` que deja runtime/common/atrac.c (ev=inicio, fin,
libera, reset) y las cruza con el índice de tools/msound_index.py por hash.
Informa de frases iniciadas, terminadas, cortadas antes de `fin` (muestras y
ms que faltan por decodificar), solapes entre voces por sus intervalos de
decodificación, y clips repetidos. Si el log trae además las líneas `[audio]`
y `[canal]` de runtime/common/audio.c (PES11_AUDIO_LOG=1), resume también los
cortes de cola al liberar cada canal, underruns y pérdidas del anillo.

Con --verbose lista todas las frases, no solo las dudosas.
El índice es opcional: sin él se identifica cada clip por su hash; con él se
añade el ID de MSOUND y su duración.
"""
import argparse
import re
import sys
from collections import defaultdict

RE_VOZ = re.compile(r"\[voz\] ev=(\w+) t=([0-9.]+) aid=(\d+) hash=([0-9a-f]+)"
                    r" dur=([0-9.]+) muestras=(-?\d+) primer=(-?\d+) cur=(-?\d+) resto=(-?\d+)"
                    r" dec=(-?\d+) fin=(\d+) llam=(\d+) activas=(\d+)")
RE_REL = re.compile(r"\[audio\] t=([0-9.]+) ch(\d+) release with (\d+) frames still queued \(([0-9.]+) ms\)")
RE_UND = re.compile(r"\[audio\] t=([0-9.]+) underrun ch(\d+): (\d+) of (\d+) frames queued")
RE_REND = re.compile(r"\[rendimiento\] ([0-9.]+) fps del juego, ([0-9.]+) imágenes/s, ([0-9.]+) ms por imagen")
RE_CPU = re.compile(r"\[cpu\] por fotograma: juego ([0-9.]+) ms, GE ([0-9.]+) ms[^,]*, espera al GE ([0-9.]+) ms")
RE_CAN = re.compile(r"\[canal\] t=([0-9.]+) ch(\d+): juego (\d+) muestras \(pico (\d+)%\), "
                    r"salida (\d+), en cola (\d+), perdidas (\d+), reservado (\d+)")
RE_PEAK = re.compile(r"\[audio\] t=([0-9.]+) peak (\d+)% of full scale, least queued (\d+) frames "
                     r"\(([0-9.]+) ms\), limited ([0-9.]+)%, over full scale (\d+), underruns (\d+)")


def load_index(path):
    idx = {}
    with open(path, errors="replace") as f:
        head = f.readline().rstrip("\n").split("\t")
        if "hash64" not in head:
            raise SystemExit("índice sin columna hash64: %s" % path)
        for line in f:
            p = line.rstrip("\n").split("\t")
            if len(p) != len(head):
                continue
            r = dict(zip(head, p))
            idx[r["hash64"].lower()] = r
    return idx


def overlaps(a, b):
    """Solape positivo entre dos intervalos [inicio, fin]."""
    return min(a[1], b[1]) - max(a[0], b[0])


def refinar_hash(s, h, idx):
    """Un clip cargado en streaming cambia de hash al añadir datos: el de fin/libera es el completo."""
    if h == s["hash"]:
        return
    s["hash"] = h
    s["id"] = idx[h]["id"] if h in idx else None


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("log", help="log.txt con líneas [voz] (y [audio]/[canal])")
    ap.add_argument("--index", help="TSV de msound_index.py")
    ap.add_argument("--verbose", action="store_true")
    a = ap.parse_args()
    idx = load_index(a.index) if a.index else {}

    streams = []
    open_by_aid = {}
    releases = defaultdict(lambda: {"n": 0, "ms": 0.0, "max_ms": 0.0})
    underruns = defaultdict(int)
    und_frames = defaultdict(int)
    lost = defaultdict(int)
    last_underruns = 0
    least_q = None
    rend, cpu = [], []
    for ln in open(a.log, errors="replace"):
        m = RE_VOZ.search(ln)
        if m:
            ev, t, aid, h, dur, samples, first, cur, resto, dec, fin, llam, activas = m.groups()
            t = float(t); aid = int(aid); h = h.lower(); dur = float(dur)
            if ev == "reset":
                if aid in open_by_aid:
                    s = open_by_aid[aid]
                    s["events"].append((t, "reset", int(cur), int(dec), int(llam), None))
                continue
            if ev == "inicio":
                s = {"aid": aid, "hash": h, "dur": dur, "samples": int(samples), "first": int(first),
                     "t0": t, "t_fin": None, "t_end": None, "fin": False, "dec": 0, "llam": 0,
                     "resto": None, "activas": int(activas), "events": [], "id": None}
                if h in idx:
                    s["id"] = idx[h]["id"]
                streams.append(s)
                open_by_aid[aid] = s
            elif ev == "fin":
                if aid in open_by_aid:
                    s = open_by_aid[aid]
                    s["t_fin"] = t; s["fin"] = True
                    refinar_hash(s, h, idx)
                    s["events"].append((t, "fin", int(cur), int(dec), int(llam), int(activas)))
            elif ev == "carga":
                if aid in open_by_aid:
                    s = open_by_aid[aid]
                    s["hash"] = h
                    s["id"] = idx[h]["id"] if h in idx else None
            elif ev == "libera":
                s = open_by_aid.pop(aid, None)
                if s is None:
                    continue
                s["t_end"] = t; s["resto"] = int(resto); s["dec"] = int(dec); s["llam"] = int(llam)
                refinar_hash(s, h, idx)
                s["events"].append((t, "libera", int(cur), int(dec), int(llam), int(activas)))
            continue
        m = RE_REL.search(ln)
        if m:
            ch = int(m.group(2))
            ms = float(m.group(4))
            d = releases[ch]
            d["n"] += 1; d["ms"] += ms; d["max_ms"] = max(d["max_ms"], ms)
            continue
        m = RE_UND.search(ln)
        if m:
            ch = int(m.group(2))
            underruns[ch] += 1
            und_frames[ch] += max(0, int(m.group(4)) - int(m.group(3)))
            continue
        m = RE_REND.search(ln)
        if m:
            rend.append((float(m.group(1)), float(m.group(3))))
            continue
        m = RE_CPU.search(ln)
        if m:
            cpu.append((float(m.group(1)), float(m.group(2)), float(m.group(3))))
            continue
        m = RE_CAN.search(ln)
        if m:
            lost[int(m.group(2))] += int(m.group(7))
            continue
        m = RE_PEAK.search(ln)
        if m:
            q = int(m.group(3))
            least_q = q if least_q is None else min(least_q, q)
            last_underruns = int(m.group(7))
            continue

    abiertas = len(open_by_aid)
    # intervalo en el que la voz estuvo decodificando: inicio -> fin (o libera si no llegó a fin)
    for s in streams:
        end = s["t_fin"] if (s["fin"] and s["t_fin"] is not None) else s["t_end"]
        s["dec_end"] = end

    per = defaultdict(lambda: {"n": 0, "fin": 0, "cortadas": 0, "solapes": 0, "perdidas_ms": 0.0})
    rows = []
    for s in streams:
        rate = 44100.0
        rest_samples = max(0, s["resto"] or 0)
        rest_ms = rest_samples * 1000.0 / rate
        trunc = (not s["fin"]) and (s["t_end"] is not None)
        if s["fin"]:
            per[s["hash"]]["fin"] += 1
        if trunc:
            per[s["hash"]]["cortadas"] += 1
            per[s["hash"]]["perdidas_ms"] += rest_ms
        if s["activas"] > 0:
            per[s["hash"]]["solapes"] += 1
        per[s["hash"]]["n"] += 1
        rows.append((s, trunc, rest_ms, rest_samples))

    # solapes por intervalos de decodificación (pares de frases simultáneas)
    activas = [s for s in streams if s["dec_end"] is not None]
    activas.sort(key=lambda s: s["t0"])
    pares = []
    for i, s in enumerate(activas):
        for o in activas[i + 1:]:
            if o["t0"] >= s["dec_end"]:
                break
            ov = overlaps((s["t0"], s["dec_end"]), (o["t0"], o["dec_end"]))
            if ov > 0:
                pares.append((s, o, ov))

    total = len(streams)
    finished = sum(1 for s in streams if s["fin"])
    trunc_n = sum(1 for s, t, _, _ in rows if t)
    overlap_n = sum(1 for s in streams if s["activas"] > 0)
    print("Frases MSOUND: %d iniciadas, %d terminadas (fin), %d cortadas antes de fin, %d sin liberar (log cortado), "
          "%d con otra voz activa al empezar" % (total, finished, trunc_n, abiertas, overlap_n))
    if total:
        missing = sum(rs for _, t, _, rs in rows if t)
        print("Muestras sin decodificar en las cortadas: %d (%.1f ms)" % (missing, missing * 1000.0 / 44100.0))
    print("Pares de voces con decodificación simultánea: %d (solape total %.1f ms)"
          % (len(pares), sum(p[2] for p in pares) * 1000.0))
    print("Clips distintos: %d" % len(per))
    if any(s["id"] for s in streams):
        print("Con índice MSOUND: %d clips con ID" % sum(1 for s in streams if s["id"]))
    if releases:
        print("Cortes de cola al liberar canal ([audio] release con muestras en cola):")
        for ch in sorted(releases):
            d = releases[ch]
            print("  ch%d: %d veces, max %.1f ms, total %.1f ms" % (ch, d["n"], d["max_ms"], d["ms"]))
    if underruns or any(lost.values()) or least_q is not None:
        ms = {ch: n * 1000.0 / 44100.0 for ch, n in und_frames.items()}
        print("Audio: underruns por canal %s (total %d) = %s ms sin datos; pérdidas de anillo %s; "
              "menor cola %s; contador del log %d"
              % (dict(underruns), sum(underruns.values()),
                 {ch: round(ms[ch], 1) for ch in sorted(ms)}, dict(lost),
                 ("%.0f ms" % (least_q * 1000.0 / 44100.0)) if least_q is not None else "-",
                 last_underruns))
    if rend:
        print("Rendimiento por bloques de 15 s: fps " + " ".join("%.1f" % f for f, _ in rend))
        print("  ms/imagen " + " ".join("%.1f" % d for _, d in rend))
    if cpu:
        print("CPU por cuadro (juego/GE/espera GE ms): " + " ".join(
            "%.1f/%.1f/%.1f" % c for c in cpu))
    print()
    print("Por clip: hash\tid\tn\tfin\tcortadas\tsolapes\tperdidas_ms")
    for h, d in sorted(per.items(), key=lambda kv: (-kv[1]["cortadas"], -kv[1]["n"], kv[0])):
        iid = idx.get(h, {}).get("id", "?")
        print("%s\t%s\t%d\t%d\t%d\t%d\t%.1f" % (h, iid, d["n"], d["fin"], d["cortadas"], d["solapes"], d["perdidas_ms"]))
    if pares:
        print()
        print("Pares solapados (inicio, inicio, solape_ms):")
        for s, o, ov in sorted(pares, key=lambda p: -p[2])[:20]:
            print("  %.3f id=%s + %.3f id=%s: %.1f ms" %
                  (s["t0"], s["id"] or "?", o["t0"], o["id"] or "?", ov * 1000.0))
    print()
    print("Frases cortadas o solapadas" if not a.verbose else "Todas las frases")
    for s, trunc, rest_ms, _rest_samples in rows:
        if not a.verbose and not trunc and s["activas"] == 0:
            continue
        iid = s["id"] if s["id"] is not None else "?"
        dur = s["dur"]
        print("%.3f-%.3f aid=%d id=%s hash=%s dur=%.2fs fin=%d cortada=%d resto=%.1fms dec=%d activas=%d"
              % (s["t0"], s["t_end"] if s["t_end"] is not None else -1, s["aid"], iid, s["hash"],
                 dur, int(s["fin"]), int(trunc), rest_ms, s["dec"], s["activas"]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
