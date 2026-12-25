#!/usr/bin/env python3
"""Índice de las pistas de un CPK de sonido de PES 2011 PSP (MSOUND/0SOUND/BSOUND).

Uso:
    msound_index.py MSOUND.cpk [--out indice.tsv] [--summary] [--voice]

Cada entrada del CPK se identifica por su ID, desplazamiento y tamaño (ITOC),
y se lee su cabecera RIFF/WAVE: códec, canales, frecuencia, tamaño de bloque,
muestras (`fact`), primer sample y duración. También calcula el FNV-1a 64 de
todo el archivo para emparejarlo con el hash que registra el runtime en
`[voz] ev=inicio ... hash=...`.

`--voice` filtra solo las pistas de voz (ATRAC3plus mono 44.1 kHz, 192 B de
bloque, que es como vienen los 5388 comentarios de MSOUND.cpk).
Sin `--out` escribe la tabla TSV por la salida estándar; el resumen va a
stderr. Con `--out` guarda el TSV y escribe el resumen por stdout.

Probado con MSOUND.cpk y 0SOUND.cpk de ULUS10553 (release 2011).
"""
import argparse
import os
import struct
import sys

FNV_OFFSET = 0xCBF29CE484222325
FNV_PRIME = 0x100000001B3


def fnv1a64(data, h=FNV_OFFSET):
    for b in data:
        h ^= b
        h = (h * FNV_PRIME) & 0xFFFFFFFFFFFFFFFF
    return h


def fnv1a64_file(f, offset, size, chunk=1 << 16):
    f.seek(offset)
    h = FNV_OFFSET
    left = size
    while left > 0:
        b = f.read(min(chunk, left))
        if not b:
            break
        h = fnv1a64(b, h)
        left -= len(b)
    return h


def _chiper(data):
    c, m = 0x5F, 0x15
    out = bytearray(len(data))
    for i, x in enumerate(data):
        out[i] = x ^ c
        c = (c * m) & 0xFF
    return bytes(out)


def _cstr(data, p):
    e = data.index(b"\x00", p)
    return data[p:e].decode("utf-8", "replace")


def read_utf(data, pos):
    """Lee una tabla @UTF (con el cifrado XOR de CRI) en data[pos:]."""
    raw = data[pos:pos + 8]
    if raw[:4] == b"\x1f\x9e\xf3\xf5":
        raw = _chiper(data[pos:pos + 8])
        size = struct.unpack(">I", raw[4:8])[0]
        raw = _chiper(data[pos:pos + 8 + size])
    else:
        size = struct.unpack(">I", raw[4:8])[0]
        raw = data[pos:pos + 8 + size]
    if raw[:4] != b"@UTF":
        raise ValueError("no @UTF en 0x%x: %r" % (pos, raw[:4]))
    content = raw[8:]
    rows_off, str_off, data_off, _name, ncols, row_w, nrows = struct.unpack(
        ">IIIIHHI", content[:0x18])
    cols, p = [], 0x18
    fmt = {0: ">B", 1: ">b", 2: ">H", 3: ">h", 4: ">I", 5: ">i", 6: ">Q", 7: ">q", 8: ">f"}
    for _ in range(ncols):
        flags = content[p]
        p += 1
        name = _cstr(content, str_off + struct.unpack_from(">I", content, p)[0])
        p += 4
        storage, typ = flags & 0xF0, flags & 0x0F
        const = None
        if storage == 0x30:
            if typ == 0x0A:
                const = _cstr(content, str_off + struct.unpack_from(">I", content, p)[0])
                p += 4
            elif typ == 0x0B:
                off, size = struct.unpack_from(">II", content, p)
                const = (pos + 8 + data_off + off, size)
                p += 8
            else:
                const = struct.unpack_from(fmt[typ], content, p)[0]
                p += struct.calcsize(fmt[typ])
        cols.append((name, storage, typ, const))
    rows = []
    for r in range(nrows):
        p = rows_off + r * row_w
        row = {}
        for name, storage, typ, const in cols:
            if storage == 0x50:
                if typ == 0x0A:
                    row[name] = _cstr(content, str_off + struct.unpack_from(">I", content, p)[0])
                    p += 4
                elif typ == 0x0B:
                    off, size = struct.unpack_from(">II", content, p)
                    row[name] = (pos + 8 + data_off + off, size)
                    p += 8
                else:
                    row[name] = struct.unpack_from(fmt[typ], content, p)[0]
                    p += struct.calcsize(fmt[typ])
            elif storage == 0x30:
                row[name] = const
            else:
                row[name] = None
        rows.append(row)
    return rows


def cpk_entries(path):
    """Lista (id, offset, size) de un CPK con TOC o solo ITOC."""
    f = open(path, "rb")
    d = f.read(0x40000)
    if d[:4] != b"CPK ":
        raise ValueError("no es CPK: %r" % d[:4])
    hdr = read_utf(d, 0x10)[0]
    align = hdr.get("Align") or 512
    content = hdr["ContentOffset"]
    entries = []
    toc_off = hdr.get("TocOffset") or 0
    if toc_off:
        toc = read_utf(d, toc_off + 0x10)
        base = min(toc_off, content)
        for e in toc:
            entries.append((e.get("FileName") or "", base + int(e["FileOffset"]), int(e["FileSize"]),
                            int(e.get("ExtractSize") or e["FileSize"])))
    else:
        itch = hdr["ItocOffset"]
        top = read_utf(d, itch + 0x10)[0]
        rows = []
        for key in ("DataL", "DataH"):
            val = top.get(key)
            if val:
                a, s = val
                rows += [(int(r["ID"]), int(r["FileSize"]), int(r.get("ExtractSize") or r["FileSize"]))
                         for r in read_utf(d, a)]
        rows.sort()
        cur = content
        for fid, size, esize in rows:
            entries.append(("%04d.bin" % fid, cur, size, esize))
            cur += (esize + align - 1) // align * align
    f.close()
    return hdr, entries


def parse_wave_header(f, off, size):
    f.seek(off)
    head = f.read(min(size, 4096))
    info = {"riff": 0, "codec": -1, "channels": -1, "rate": -1, "block": -1,
            "samples": -1, "first": -1, "data_off": -1, "data_size": -1}
    if head[:4] != b"RIFF" or head[8:12] != b"WAVE":
        return info
    info["riff"] = 1
    p = 12
    while p + 8 <= len(head):
        tag = head[p:p + 4]
        n = struct.unpack_from("<I", head, p + 4)[0]
        if tag == b"data":
            info["data_off"] = p + 8
            info["data_size"] = n
            break
        q = p + 8
        if q + n > len(head):
            break
        if tag == b"fmt " and n >= 14:
            codec, ch, rate, _avg, block = struct.unpack_from("<HHIIH", head, q)
            info.update(codec=codec, channels=ch, rate=rate, block=block)
        elif tag == b"fact" and n >= 12:
            samples, first, _extra = struct.unpack_from("<III", head, q)
            info["samples"] = samples
            info["first"] = first
        p = q + n + (n & 1)
    return info


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cpk", help="MSOUND.cpk, 0SOUND.cpk o BS0UND.cpk")
    ap.add_argument("--out", help="guardar la tabla TSV en este archivo")
    ap.add_argument("--summary", action="store_true", help="solo el resumen")
    ap.add_argument("--voice", action="store_true", help="solo pistas de voz (ATRAC3plus mono 44.1k/192)")
    a = ap.parse_args()

    hdr, entries = cpk_entries(a.cpk)
    f = open(a.cpk, "rb")
    rows = []
    cols = ["id", "offset", "size", "codec", "channels", "rate", "block", "samples", "first",
            "duration_s", "data_off", "data_size", "hash64"]
    for name, off, size, esize in entries:
        if esize != size:
            # las entradas de sonido no van comprimidas; si lo estuvieran se marca aparte
            hash64 = 0
        else:
            hash64 = fnv1a64_file(f, off, size)
        wi = parse_wave_header(f, off, size)
        if wi["riff"] and wi["samples"] > 0 and wi["rate"] > 0:
            dur = wi["samples"] / wi["rate"]
        else:
            dur = 0.0
        if a.voice and not (wi["codec"] == 0xFFFE and wi["channels"] == 1 and
                            wi["rate"] == 44100 and wi["block"] == 192):
            continue
        fid = int(name[:-4]) if name.endswith(".bin") and name[:-4].isdigit() else name
        rows.append((fid, off, size, wi["codec"], wi["channels"], wi["rate"], wi["block"],
                     wi["samples"], wi["first"], dur, wi["data_off"], wi["data_size"], hash64))
    f.close()

    out = open(a.out, "w") if a.out else sys.stdout
    if not a.summary:
        out.write("\t".join(cols) + "\n")
        for r in rows:
            out.write("%s\t%d\t%d\t0x%04x\t%d\t%d\t%d\t%d\t%d\t%.6f\t%d\t%d\t%016x\n" % r)
    if a.out:
        out.close()

    voice = [r for r in rows if r[3] == 0xFFFE and r[4] == 1 and r[5] == 44100 and r[6] == 192]
    durs = sorted(r[9] for r in rows if r[9] > 0)
    summ = ["%s: %d entradas, %d con RIFF/WAVE, %d de voz (ATRAC3plus mono 44.1k/192)" %
            (os.path.basename(a.cpk), len(entries), sum(1 for r in rows if r[3] != -1), len(voice))]
    if durs:
        summ.append("duración: total %.2f h, mín %.3f s, mediana %.3f s, máx %.3f s" %
                    (sum(durs) / 3600.0, durs[0], durs[len(durs) // 2], durs[-1]))
    summ.append("columnas: " + " ".join(cols))
    dest = sys.stdout if a.out else sys.stderr
    for line in summ:
        print(line, file=dest)
    return 0


if __name__ == "__main__":
    sys.exit(main())
