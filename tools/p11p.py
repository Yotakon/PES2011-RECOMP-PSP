#!/usr/bin/env python3
"""Empaquetador/lector del pack nativo `.p11p` del motor PES 2011.

Formato (little-endian), ver docs/p11m-formato.md:
  cabecera 16 B: "P11P", u32 version=1, u32 nentries, u32 platform
  índice: nentries × 32 B: u32 id, type, flags, offset, size, crc32, version, reserved
  datos: payloads alineados a 16 B; flags bit0 = zlib (reserved = tamano sin comprimir)

Tipos: 1 textura nativa, 2 modelo .p11m, 3 audio, 4 UI/2D, 5 otro.
El runtime solo lee este pack y los formatos nativos; nada de CPK/PS2/PC.

Uso:
  p11p.py pack SALIDA.p11p --platform 0 --add TIPO:ID:ARCHIVO [...]
  p11p.py info PACK.p11p
  p11p.py validate PACK.p11p
  p11p.py extract PACK.p11p DIR [--id ID] [--hex]
  p11p.py hexdump ARCHIVO [--entry ID] [--offset N] [--length N] [--raw]
"""
import argparse
import os
import struct
import sys
import zlib

MAGIC = b"P11P"
VERSION = 1
HDR = struct.Struct("<4s3I")
ENT = struct.Struct("<8I")
ENT_SIZE = ENT.size
ALIGN = 16
TYPES = {1: "textura", 2: "modelo", 3: "audio", 4: "ui", 5: "otro"}


def pack(path, adds, platform=0):
    """adds: [(type, id, filepath)]."""
    entries = []
    for typ, eid, src in adds:
        raw = open(src, "rb").read()
        entries.append({"id": eid, "type": typ, "flags": 0, "data": raw,
                        "crc": zlib.crc32(raw) & 0xFFFFFFFF, "version": 1,
                        "reserved": 0, "src": src})
    n = len(entries)
    hdr_size = HDR.size + n * ENT_SIZE
    off = (hdr_size + ALIGN - 1) // ALIGN * ALIGN
    out = bytearray(off)
    for i, e in enumerate(entries):
        e["offset"] = off
        e["size"] = len(e["data"])
        off += (e["size"] + ALIGN - 1) // ALIGN * ALIGN
    for e in entries:
        out += e["data"]
        out += b"\0" * (((len(e["data"]) + ALIGN - 1) // ALIGN * ALIGN) - len(e["data"]))
    HDR.pack_into(out, 0, MAGIC, VERSION, n, platform)
    for i, e in enumerate(entries):
        ENT.pack_into(out, HDR.size + i * ENT_SIZE, e["id"], e["type"], e["flags"],
                      e["offset"], e["size"], e["crc"], e["version"], e["reserved"])
    open(path, "wb").write(out)
    return len(out), entries


def read_pack(path):
    raw = open(path, "rb").read()
    if len(raw) < HDR.size:
        raise ValueError("pack demasiado corto")
    magic, ver, n, plat = HDR.unpack_from(raw, 0)
    if magic != MAGIC or ver != VERSION:
        raise ValueError("no es P11P v1")
    if HDR.size + n * ENT_SIZE > len(raw):
        raise ValueError("indice fuera del archivo")
    ents = []
    for i in range(n):
        eid, typ, flags, off, size, crc, v, res = ENT.unpack_from(raw, HDR.size + i * ENT_SIZE)
        if off < HDR.size + n * ENT_SIZE or off + size > len(raw):
            raise ValueError("entrada %d: datos fuera" % i)
        ents.append({"id": eid, "type": typ, "flags": flags, "offset": off,
                     "size": size, "crc": crc, "version": v, "reserved": res})
    return {"raw": raw, "platform": plat, "entries": ents}


def entry_data(pk, e):
    data = pk["raw"][e["offset"]:e["offset"] + e["size"]]
    if e["flags"] & 1:
        data = zlib.decompress(data)
    return data


def validate(path):
    errs = []
    try:
        pk = read_pack(path)
    except Exception as ex:
        return ["%s" % ex]
    seen = set()
    for i, e in enumerate(pk["entries"]):
        if e["id"] in seen:
            errs.append("entrada %d: id %#x repetido" % (i, e["id"]))
        seen.add(e["id"])
        if e["version"] != 1:
            errs.append("entrada %d: version %d" % (i, e["version"]))
        if e["type"] not in TYPES:
            errs.append("entrada %d: tipo %d desconocido" % (i, e["type"]))
        try:
            data = entry_data(pk, e)
        except Exception as ex:
            errs.append("entrada %d: zlib %s" % (i, ex))
            continue
        if e["flags"] & 1 and e["reserved"] and len(data) != e["reserved"]:
            errs.append("entrada %d: tamano descomprimido != reserved" % i)
        if e["crc"] and (zlib.crc32(data) & 0xFFFFFFFF) != e["crc"]:
            errs.append("entrada %d (%#x): CRC malo" % (i, e["id"]))
        if e["type"] == 2:
            if len(data) < 16 or data[:4] != b"P11M":
                errs.append("entrada %d (%#x): modelo sin cabecera P11M" % (i, e["id"]))
    return errs


def cmd_info(path):
    pk = read_pack(path)
    print("pack=%s bytes=%d platform=%d entradas=%d" % (
        path, len(pk["raw"]), pk["platform"], len(pk["entries"])))
    counts = {}
    for e in pk["entries"]:
        counts[e["type"]] = counts.get(e["type"], 0) + 1
    print("por tipo: " + ", ".join("%s(%d)=%d" % (TYPES.get(t, "?"), t, c)
                                   for t, c in sorted(counts.items())))
    for e in pk["entries"][:20]:
        print("  id=%#010x tipo=%s off=%#x size=%d crc=%08x" % (
            e["id"], TYPES.get(e["type"], "?"), e["offset"], e["size"], e["crc"]))
    if len(pk["entries"]) > 20:
        print("  ... %d mas" % (len(pk["entries"]) - 20))
    return 0


def hexdump(data, base=0, width=16, length=None):
    """Hex dump con offset, 16 bytes por fila y columna ASCII."""
    if length is not None:
        data = data[:length]
    lines = []
    for i in range(0, len(data), width):
        row = data[i:i + width]
        hx = " ".join("%02x" % b for b in row)
        asc = "".join(chr(b) if 32 <= b < 127 else "." for b in row)
        lines.append("%08x  %-*s  |%s|" % (base + i, width * 3 - 1, hx, asc))
    return "\n".join(lines)


def cmd_hexdump(path, entry_id=None, offset=0, length=None, raw=False):
    if entry_id is None:
        data = open(path, "rb").read()
        print("%s: %d B, offset=%#x" % (path, len(data), offset))
        print(hexdump(data[offset:], base=offset, length=length))
        return 0
    pk = read_pack(path)
    for e in pk["entries"]:
        if e["id"] == entry_id:
            data = pk["raw"][e["offset"]:e["offset"] + e["size"]] if raw else entry_data(pk, e)
            frm = "payload crudo" if raw else "payload descomprimido"
            print("%s: entrada id=%#x tipo=%s off=%#x size=%d (%s, %d B)" % (
                path, e["id"], TYPES.get(e["type"], "?"), e["offset"],
                e["size"], frm, len(data)))
            print(hexdump(data[offset:], base=offset, length=length))
            return 0
    print("p11p: entrada %#x no encontrada" % entry_id, file=sys.stderr)
    return 1


def cmd_extract(path, outdir, only_id=None, with_hex=False):
    pk = read_pack(path)
    os.makedirs(outdir, exist_ok=True)
    n = 0
    for e in pk["entries"]:
        if only_id is not None and e["id"] != only_id:
            continue
        data = entry_data(pk, e)
        ext = {1: ".tex", 2: ".p11m", 3: ".aud", 4: ".ui"}.get(e["type"], ".bin")
        dst = os.path.join(outdir, "%02d_%08x%s" % (e["type"], e["id"], ext))
        open(dst, "wb").write(data)
        if with_hex:
            open(dst + ".hex.txt", "w").write(
                "%s id=%#x type=%s off=%#x size=%d\n%s\n" % (
                    path, e["id"], TYPES.get(e["type"], "?"), e["offset"],
                    e["size"], hexdump(data)))
        n += 1
    print("extraidas %d entradas a %s" % (n, outdir))
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("pack", help="crea un .p11p")
    p.add_argument("out")
    p.add_argument("--platform", type=int, default=0)
    p.add_argument("--add", action="append", required=True,
                   help="TIPO:ID:ARCHIVO (TIPO/ID en decimal o 0x)")
    p = sub.add_parser("info", help="lista cabecera y entradas")
    p.add_argument("pack")
    p = sub.add_parser("validate", help="valida indice, CRC y cabeceras P11M")
    p.add_argument("pack")
    p = sub.add_parser("extract", help="extrae las entradas a DIR")
    p.add_argument("pack")
    p.add_argument("dir")
    p.add_argument("--id", type=lambda x: int(x, 0), default=None,
                   help="extrae solo la entrada con este id")
    p.add_argument("--hex", action="store_true", help="escribe <archivo>.hex.txt por entrada")
    p = sub.add_parser("hexdump", help="hex dump de bytes del pack o de una entrada")
    p.add_argument("path")
    p.add_argument("--entry", type=lambda x: int(x, 0), default=None,
                   help="id de entrada P11P (si se omite, dump del archivo/modo crudo)")
    p.add_argument("--offset", type=lambda x: int(x, 0), default=0)
    p.add_argument("--length", type=lambda x: int(x, 0), default=None)
    p.add_argument("--raw", action="store_true",
                   help="con --entry: dump del payload almacenado en vez de descomprimido")
    a = ap.parse_args()
    if a.cmd == "pack":
        adds = []
        for spec in a.add:
            parts = spec.split(":", 2)
            if len(parts) != 3:
                ap.error("--add espera TIPO:ID:ARCHIVO")
            adds.append((int(parts[0], 0), int(parts[1], 0), parts[2]))
        size, entries = pack(a.out, adds, a.platform)
        print("%s: %d entradas, %d B" % (a.out, len(entries), size))
        return 0
    if a.cmd == "info":
        return cmd_info(a.pack)
    if a.cmd == "validate":
        errs = validate(a.pack)
        if errs:
            print("INVALIDO: " + "; ".join(errs))
            return 1
        print("VALIDO %s" % a.pack)
        return 0
    if a.cmd == "extract":
        return cmd_extract(a.pack, a.dir, only_id=a.id, with_hex=a.hex)
    if a.cmd == "hexdump":
        return cmd_hexdump(a.path, entry_id=a.entry, offset=a.offset,
                            length=a.length, raw=a.raw)
    return 0


if __name__ == "__main__":
    sys.exit(main())
