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


def pair(refs, w, i):
    """Direcciones que salen de un `lui` en w[i] y los `addiu`/`ori` sobre ese registro. El compilador puede
    separarlos muchas instrucciones (llena otros registros entre medias), así que se sigue hasta otro `lui`
    sobre el mismo registro o el `jr $ra` que cierra la función, sin un tope fijo de instrucciones."""
    rt = (w[i] >> 16) & 31
    end = len(w)
    j = i + 1
    while j < end:
        y = w[j]
        # Las 16 primeras se miran siempre (el `lui` puede estar en una rama); más allá, solo mientras
        # el registro siga siendo el mismo.
        if j > i + 16 and y >> 26 == 0x0F and (y >> 16) & 31 == rt:
            break
        if j > i + 16 and y == 0x03E00008:                    # jr $ra: queda su hueco de retardo
            end = min(end, j + 2)
        if y >> 26 in (0x09, 0x0D) and (y >> 21) & 31 == rt:
            low = y & 0xFFFF
            if y >> 26 == 0x09:
                low -= (low & 0x8000) << 1
            refs.add((((w[i] & 0xFFFF) << 16) + low) & 0xFFFFFFFF)
        j += 1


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
                pair(refs, w, i)
    # El propio ELF también construye punteros a función así, y el análisis no sigue todas las parejas.
    with open(os.environ["EBOOT"], "rb") as f:
        elf = f.read()
    _, off, _, _, filesz = struct.unpack_from("<IIIII", elf, struct.unpack_from("<I", elf, 28)[0])
    w = struct.unpack_from("<%dI" % (filesz // 4), elf, off)
    for i, x in enumerate(w):
        if x >> 26 == 0x0F:
            pair(refs, w, i)
    for a in sorted(refs):
        if LO <= a < HI and not a & 3:
            print("%08X" % a)


main()
