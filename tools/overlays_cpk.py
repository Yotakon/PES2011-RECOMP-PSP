#!/usr/bin/env python3
"""Extrae los overlays MWo3 de OVER.cpk (PES 2011 PSP).  Uso: overlays_cpk.py OVER.cpk SALIDA"""
import os
import struct
import sys

sys.path.append(os.path.dirname(os.path.abspath(__file__)))
from cpk import _chiper, crilayla, parse_utf


def cpk_by_id(d):
    """(offset, size) de cada entrada de un CPK indexado por ID (ITOC, sin TOC): los ficheros van
    seguidos desde ContentOffset en orden de ID, cada uno alineado a Align."""
    hdr = parse_utf(d, 0x10)[0]
    itoc = hdr["ItocOffset"] + 0x10
    table = d[itoc:itoc + hdr["ItocSize"]]
    if table[:4] != b"@UTF":
        table = _chiper(table)
    outer = parse_utf(table, 0)[0]
    data_area = 8 + struct.unpack_from(">L", table, 16)[0]
    rows = []
    for k in ("DataL", "DataH"):
        rows += parse_utf(table, data_area + outer[k][0])
    if len(rows) != hdr["Files"]:
        sys.exit("ITOC: %d filas, se esperaban %d" % (len(rows), hdr["Files"]))
    off = hdr["ContentOffset"]
    for r in sorted(rows, key=lambda r: r["ID"]):
        yield off, r["FileSize"]
        off += (r["FileSize"] + hdr["Align"] - 1) // hdr["Align"] * hdr["Align"]


def main():
    path, out = sys.argv[1], sys.argv[2]
    os.makedirs(out, exist_ok=True)
    d = open(path, "rb").read()
    manifest, skipped = [], []
    for off, size in cpk_by_id(d):
        data = d[off:off + size]
        name = "offset 0x%X" % off
        if data[:8] == b"CRILAYLA":
            data = crilayla(data)
        if data[:4] != b"MWo3":
            skipped.append(name)
            continue
        ov_id, load, code, dsz, bss = struct.unpack_from("<5I", data, 4)
        ov_name = data[0x20:0x80].split(b"\0")[0].decode("latin-1")
        # En PES 2011 code y data se cuentan desde +0x40 (el fichero mide al menos 0x40 + code + data); las
        # instrucciones empiezan en +0x80, como en PES 2011, así que el código útil es code - 0x40.
        if len(data) < 0x40 + code + dsz or any(data[0x40:0x80]) or code < 0x40:
            sys.exit("%s: cabecera inesperada (len=0x%X code=0x%X data=0x%X)" % (ov_name, len(data), code, dsz))
        code -= 0x40
        image = data[0x80:0x80 + code + dsz]
        # Constructores (cabecera +0x18..+0x1C: tabla de punteros). En game.ovl y netlib.ovl apuntan a
        # funciones puestas después de "code": esa zona, hasta la tabla, también es código.
        ctor, ctor_end = struct.unpack_from("<2I", data, 0x18)
        outside = [w for a in range(ctor, ctor_end, 4)
                   for w in [struct.unpack_from("<I", data, a - load)[0]] if w >= load + 0x80 + code]
        init, init_size = 0, 0
        if outside:
            init, init_size = min(outside), ctor - min(outside)
            if init_size <= 0 or max(outside) >= ctor:
                sys.exit("%s: constructores en un sitio inesperado" % ov_name)
            with open(os.path.join(out, ov_name + ".init"), "wb") as f:
                f.write(data[init - load:ctor - load])
        with open(os.path.join(out, ov_name), "wb") as f:
            f.write(image)
        manifest.append((ov_id, ov_name, load, code, dsz, bss, init, init_size))
    manifest.sort()
    with open(os.path.join(out, "overlays.tsv"), "w") as f:
        f.write("id\tname\tload_addr\tcode_size\tdata_size\tbss_size\tend_addr\tslot\timage_size\tinit_addr\tinit_size\n")
        for i, n, load, code, dsz, bss, init, isz in manifest:
            f.write("0x%02X\t%s\t0x%08X\t0x%06X\t0x%06X\t0x%06X\t0\t0\t0x%X\t0x%08X\t0x%X\n" % (i, n, load, code, dsz, bss, code + dsz, init, isz))
    print("%d overlays; sin cabecera MWo3: %s" % (len(manifest), skipped or "ninguno"))


if __name__ == "__main__":
    main()
