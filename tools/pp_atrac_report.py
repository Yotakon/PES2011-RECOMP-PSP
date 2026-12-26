#!/usr/bin/env python3
"""Mide las pistas ATRAC que reproduce el juego en el registro de PPSSPPHeadless.

Uso:
    pp_atrac_report.py pp.log [--index build/msound_index.tsv] [--voice-only] [--verbose]

Lee el registro de PPSSPPHeadless (`--log -d` o `-v`; basta con conservar las
líneas `[Atrac]`, `[sceAtrac]` y `[sceAudio]`) y reconstruye cada stream de
`sceAtrac`: `sceAtracSetDataAndGetID`, `sceAtracGetSoundSample` (total de
muestras, `end_sample - 1`), `GetChannel` (1 mono / 2 estéreo), `GetBitrate`,
llamadas a `sceAtracDecodeData` (muestras, `finish`, `remain`), `AddStreamData`
y `ReleaseAtracID`.

Una voz de comentario es canal 1 (mono) con bloque de 192 B (`sampleSize: 192`
en la línea `Atrac: ...`). Con `--index` (TSV de msound_index.py) se empareja
cada voz por su total de muestras (`end_sample = soundSample + 1`) y se listan
los IDs de MSOUND candidatos. Informa de voces iniciadas, terminadas
(`finish`), liberadas antes de terminar y solapes por intervalo. Con
`--verbose` lista todos los streams (también música/ambiente).

Probado con el registro de una captura de partido de ULUS10553 en
PPSSPPHeadless (tools/partido.sh original con PP_LOG=d).
"""
import argparse
import re
import sys
from collections import defaultdict

RE_LINE = re.compile(r"^(\d+):(\d+):(\d+)\s+.*?\s+[A-Z]\[(\w+)\]:\s+(.*)$")
RE_SET = re.compile(r"(\w+)=sceAtracSetDataAndGetID\(([0-9a-f]+), ([0-9a-f]+)\)")
RE_SND = re.compile(r"sceAtracGetSoundSample\((\d+), [0-9a-f]+\[([0-9a-f]+)\]")
RE_CH = re.compile(r"sceAtracGetChannel\((\d+), [0-9a-f]+\[([0-9a-f]+)\]")
RE_BR = re.compile(r"sceAtracGetBitrate\((\d+), [0-9a-f]+\[([0-9a-f]+)\]")
RE_ADD = re.compile(r"sceAtracAddStreamData\((\d+), ([0-9a-f]+)\)")
RE_DEC = re.compile(r"sceAtracDecodeData\((\d+), [0-9a-f]+, [0-9a-f]+\[([-0-9a-f]+)\], "
                    r"[0-9a-f]+\[([-0-9a-f]+)\], [0-9a-f]+\[([-0-9a-f]+)\]")
RE_REL = re.compile(r"sceAtracReleaseAtracID\((\d+)\)")
RE_SMP = re.compile(r"Atrac: sampleSize: (\d+) buffer: ([0-9a-f]+) bufferByte: (\d+) "
                    r"firstValidSample: (\d+)")
RE_PAN = re.compile(r"sceAudioOutputPannedBlocking\((\d+), [0-9a-f]+, [0-9a-f]+, [0-9a-f]+\)")
RE_OUT = re.compile(r"[^A-Za-z]sceAudioOutputBlocking\((\d+), [0-9a-f]+, [0-9a-f]+\)")
RE_RES = re.compile(r"sceAudioChReserve\((-?\d+), (\d+), (\d+)\)")


def tsec(m):
    return int(m.group(1)) * 60 + int(m.group(2)) + int(m.group(3)) / 1000.0


def load_index(path):
    idx = defaultdict(list)
    with open(path, errors="replace") as f:
        head = f.readline().rstrip("\n").split("\t")
        if "samples" not in head or "hash64" not in head:
            raise SystemExit("índice sin columna samples/hash64: %s" % path)
        for line in f:
            p = line.rstrip("\n").split("\t")
            if len(p) != len(head):
                continue
            r = dict(zip(head, p))
            idx[int(r["samples"])].append(r)
    return idx


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("log", help="registro de PPSSPPHeadless (con --log -d/-v)")
    ap.add_argument("--index", help="TSV de tools/msound_index.py")
    ap.add_argument("--voice-only", action="store_true", help="solo pistas de voz (mono, bloque 192)")
    ap.add_argument("--verbose", action="store_true")
    a = ap.parse_args()
    idx = load_index(a.index) if a.index else {}

    streams = []
    by_aid = {}
    pending_smp = None
    out_ch = defaultdict(int)
    reserve_len = {}
    for ln in open(a.log, errors="replace"):
        ln = ln.rstrip("\n")
        m = RE_LINE.match(ln)
        if not m:
            continue
        t = tsec(m)
        msg = m.group(5)
        ms = RE_SMP.search(msg)
        if ms:
            pending_smp = (int(ms.group(1)), int(ms.group(3)), int(ms.group(4)))
            continue
        ms = RE_SET.search(msg)
        if ms:
            aid = int(ms.group(1))
            n_stream = {"aid": aid, "t_set": t, "buf": ms.group(2), "buf_bytes": int(ms.group(3), 16),
                        "snd": None, "chan": None, "br": None, "sample_size": None, "first": None,
                        "stream": 0, "dec": 0, "calls": 0, "finish": 0, "remain": None,
                        "t_dec0": None, "t_dec1": None, "t_rel": None, "released": False}
            if pending_smp:
                n_stream["sample_size"], _bb, n_stream["first"] = pending_smp
                pending_smp = None
            streams.append(n_stream)
            by_aid[aid] = n_stream
            continue
        ms = RE_SND.search(msg)
        if ms and int(ms.group(1)) in by_aid:
            by_aid[int(ms.group(1))]["snd"] = int(ms.group(2), 16)
            continue
        ms = RE_CH.search(msg)
        if ms and int(ms.group(1)) in by_aid:
            by_aid[int(ms.group(1))]["chan"] = int(ms.group(2), 16)
            continue
        ms = RE_BR.search(msg)
        if ms and int(ms.group(1)) in by_aid:
            by_aid[int(ms.group(1))]["br"] = int(ms.group(2), 16)
            continue
        ms = RE_ADD.search(msg)
        if ms:
            s = by_aid.get(int(ms.group(1)))
            if s:
                s["stream"] += 1
            continue
        ms = RE_DEC.search(msg)
        if ms:
            s = by_aid.get(int(ms.group(1)))
            if s:
                s["dec"] += int(ms.group(2), 16)
                s["calls"] += 1
                s["finish"] = int(ms.group(3), 16)
                s["remain"] = int(ms.group(4), 16)
                if s["t_dec0"] is None:
                    s["t_dec0"] = t
                s["t_dec1"] = t
            continue
        ms = RE_REL.search(msg)
        if ms:
            s = by_aid.pop(int(ms.group(1)), None)
            if s:
                s["t_rel"] = t
                s["released"] = True
            continue
        ms = RE_RES.search(msg)
        if ms:
            ch = int(ms.group(1))
            reserve_len[ch] = int(ms.group(2))
            continue
        ms = RE_PAN.search(msg) or RE_OUT.search(msg)
        if ms:
            out_ch[int(ms.group(1))] += 1
            continue

    for s in streams:
        s["voice"] = (s["chan"] == 1 and s["sample_size"] == 192)
        end = s["snd"] + 1 if s["snd"] is not None else None
        s["end"] = end
        s["ids"] = idx.get(end, []) if end is not None else []
    if a.voice_only:
        streams = [s for s in streams if s["voice"]]

    voices = [s for s in streams if s["voice"]]
    term = [s for s in voices if s["finish"]]
    early = [s for s in voices if s["released"] and not s["finish"]]
    print("Streams ATRAC: %d, voces (mono, bloque 192): %d" % (len(streams), len(voices)))
    if voices:
        print("Voces: %d con finish, %d liberadas sin finish" % (len(term), len(early)))
        datos = sum(s["snd"] or 0 for s in voices)
        dec = sum(s["dec"] for s in voices)
        print("Muestras de voz: %d declaradas (soundSample+1), %d decodificadas (%.1f ms menos)" %
              (datos, dec, (datos - dec) * 1000.0 / 44100.0))
    # solapes por intervalo [SetData, Release]
    activos = sorted([s for s in voices if s["t_rel"] is not None], key=lambda s: s["t_set"])
    pares = []
    for i, s in enumerate(activos):
        for o in activos[i + 1:]:
            if o["t_set"] >= s["t_rel"]:
                break
            ov = min(s["t_rel"], o["t_rel"]) - o["t_set"]
            if ov > 0:
                pares.append((s, o, ov))
    print("Pares de voces con stream abierto a la vez: %d (solape total %.2f s)" %
          (len(pares), sum(p[2] for p in pares)))
    if out_ch:
        print("Llamadas de salida por canal: " + ", ".join(
            "ch%d=%d%s" % (c, n, (" (bloque %d)" % reserve_len[c]) if c in reserve_len else "")
            for c, n in sorted(out_ch.items())))
    if any(s["voice"] for s in streams):
        print("Voces con ID por end_sample (índice): %d de %d" %
              (sum(1 for s in voices if s["ids"]), len(voices)))
    print()
    print("t_set     dur_s  dec_s  finish  t_rel     fin?  dec_ms_faltan  ids_candidatos")
    for s in streams:
        if not a.verbose and not s["voice"]:
            continue
        dur = (s["end"] or 0) / 44100.0
        dec = s["dec"] / 44100.0
        ids = ",".join(r["id"] for r in s["ids"]) if s["ids"] else "?"
        falta = ((s["end"] or 0) - s["dec"]) * 1000.0 / 44100.0
        print("%8.2f %6.2f %6.2f  %6d  %8s  %4s  %11.1f  %s" %
              (s["t_set"], dur, dec, s["finish"],
               ("%.2f" % s["t_rel"]) if s["t_rel"] is not None else "-",
               "si" if s["released"] else "no", falta, ids))
    if pares:
        print()
        print("Solapes (voz A, voz B, inicio B - inicio A, solape s):")
        for s, o, ov in sorted(pares, key=lambda p: -p[2])[:20]:
            print("  %.2f -> %.2f / %.2f -> %s: %.2f s" %
                  (s["t_set"], o["t_set"], s["t_rel"], o["t_rel"], ov))
    return 0


if __name__ == "__main__":
    sys.exit(main())
