#!/usr/bin/env python3
"""Puntos de entrada del ELF que el propio ELF no delata: lo que otros módulos (overlays) llaman
(`jal`), a lo que saltan (`j`), apuntan (palabra) o construyen con `lui`+`addiu`/`ori`.
Una entrada de más es inofensiva; una de menos corta la ejecución.
Uso: seeds.py  (con EBOOT=...; requiere build/overlays)"""
import os
import struct
import sys

sys.path.append(os.path.dirname(os.path.abspath(__file__)))
import ovl_recomp

LO, HI = 0x08804000, 0x08AA767C   # .text del ELF


def main():
    refs = set(ovl_recomp.external_refs())
    for o in ovl_recomp.read_manifest():
        with open(os.path.join(ovl_recomp.OVL_DIR, o["name"]), "rb") as f:
            data = f.read()
        n = len(data) // 4
        w = struct.unpack_from("<%dI" % n, data)
        for i, x in enumerate(w):
            if x >> 26 == 2:                                  # j
                refs.add(0x08000000 | ((x & 0x03FFFFFF) << 2))
            elif x >> 26 == 0x0F:                             # lui + addiu/ori
                rt = (x >> 16) & 31
                for y in w[i + 1:i + 5]:
                    if y >> 26 in (0x09, 0x0D) and (y >> 21) & 31 == rt:
                        low = y & 0xFFFF
                        refs.add((((x & 0xFFFF) << 16) + low - ((low & 0x8000) << 1)) & 0xFFFFFFFF)
                        break
    for a in sorted(refs):
        if LO <= a < HI and not a & 3:
            print("%08X" % a)


main()
