#!/usr/bin/env python3
"""Crea y comprueba la estructura de carpetas de `assets/` del port PES 2011.

Uso:
  estructura_assets.py [--root CARPETA] [--check]
  estructura_assets.py --help

Estructura (los datos grandes no se suben; `assets/` está en .gitignore):
  assets/
    stadiums/              estadios convertidos .p11m  (<ID>.p11m)
    body/                  cuerpos PES 2011 PS2 .p11m (<ID>.p11m) con piel 6 + kit 6685 Manchester United
    players/
      faces/               caras .p11m                 (<ID>.p11m)
      hair/                pelo .p11m                  (<ID>.p11m)
      bodies/              cuerpos .p11m               (<ID>.p11m)
      kits/                equipaciones .p11m
    animations/
      body/                animaciones PS2 .p11m (212, solo SKEL+ANIM v2)
    textures/              texturas sueltas compartidas (PNG/RGBA)
    balls/                 balones .p11m
    audio/                 audio convertido
    packs/                 packs .p11p
    source/
      cpk/                 CPK originales (0TEXT.cpk, ...)
      extractions/         entradas extraidas sin convertir
      inventory/           inventarios TSV/resumenes
    reference/
      ge/                  capturas del GE actual
      textures/            texturas decodificadas de muestra
"""
import argparse
import os
import sys

DIRS = [
    "stadiums",
    "body",
    "players/faces",
    "players/hair",
    "players/bodies",
    "players/kits",
    "animations/body",
    "textures",
    "balls",
    "audio",
    "packs",
    "source/cpk",
    "source/extractions",
    "source/inventory",
    "reference/ge",
    "reference/textures",
]


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    aqui = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    ap.add_argument("--root", default=os.path.join(aqui, "assets"),
                    help="carpeta raiz de assets (por defecto <repo>/assets)")
    ap.add_argument("--check", action="store_true",
                    help="solo comprueba que existan todas las carpetas")
    a = ap.parse_args()
    faltan = []
    for d in DIRS:
        p = os.path.join(a.root, d)
        if not os.path.isdir(p):
            if a.check:
                faltan.append(d)
            else:
                os.makedirs(p, exist_ok=True)
    if a.check:
        if faltan:
            print("faltan: " + ", ".join(faltan))
            return 1
        print("OK: %d carpetas en %s" % (len(DIRS), a.root))
        return 0
    print("estructura creada en %s (%d carpetas)" % (a.root, len(DIRS)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
