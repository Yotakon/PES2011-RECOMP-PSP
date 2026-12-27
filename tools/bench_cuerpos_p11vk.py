#!/usr/bin/env python3
"""Benchmark P11VK headless de los cuerpos PS2 (assets/body/*.p11m) con animacion y tela.

Ejecuta tools/render_test (compilado en build/render/render_test) para cada cuerpo, con
--no-readback, y resume ms/cuadro medio y peor cuadro. Sirve para ver que la fisica de tela
(encendida por defecto) no mete tirones y que ningun cuerpo falla.

Uso:
  PES11_VK_LIB=/system/lib64/libvulkan.so \\
      tools/bench_cuerpos_p11vk.py [--bin RUTA] [--dir DIR] [--anim P11M]
                                   [--anim-track N] [--frames N] [--width N] [--height N]
                                   [--no-cloth] [--jobs N] [--quiet]

Notas:
  - Por defecto usa assets/body, animacion assets/animations/body/124.p11m y
    ventana 480x272 con 60 cuadros de animacion.
  - --jobs N lanza varios render_test en paralelo; para medir rendimiento usar 1 (default).
  - Con PES11_VK_LIB apunta a la Vulkan del dispositivo (Adreno) en vez de lavapipe.
"""
import argparse
import glob
import os
import re
import statistics
import subprocess
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
RE_LINE = re.compile(r"render_test: \d+x\d+, (\d+) frames \(.*?\), ([0-9.]+) ms/frame, peor ([0-9.]+) ms")
RE_CLOTH = re.compile(r"tela P11VK activa: (\d+) nodos")


def bench_one(args, path):
    cmd = [args.bin, path, os.devnull,
           "--width", str(args.width), "--height", str(args.height),
           "--yaw", "35", "--pitch", "-10", "--light", "0",
           "--anim-file", args.anim, "--anim-track", str(args.anim_track),
           "--anim-time", "0", "--anim-frames", str(args.frames),
           "--anim-dt", "0.0166667", "--no-readback"]
    if args.no_cloth:
        cmd.append("--no-cloth")
    else:
        cmd.append("--cloth")
    r = subprocess.run(cmd, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    if r.returncode != 0:
        return None, "rc=%d %s" % (r.returncode, r.stderr.strip().splitlines()[-1:] or "")
    m = RE_LINE.search(r.stderr)
    if not m:
        return None, "sin linea de resultado"
    mc = RE_CLOTH.search(r.stderr)
    return (float(m.group(2)), float(m.group(3)), int(mc.group(1)) if mc else 0), None


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--bin", default=os.path.join(ROOT, "build/render/render_test"))
    ap.add_argument("--dir", default=os.path.join(ROOT, "assets/body"))
    ap.add_argument("--anim", default=os.path.join(ROOT, "assets/animations/body/124.p11m"))
    ap.add_argument("--anim-track", type=int, default=0)
    ap.add_argument("--frames", type=int, default=60)
    ap.add_argument("--width", type=int, default=480)
    ap.add_argument("--height", type=int, default=272)
    ap.add_argument("--no-cloth", action="store_true")
    ap.add_argument("--jobs", type=int, default=1)
    ap.add_argument("--quiet", action="store_true")
    args = ap.parse_args()
    if not os.path.isfile(args.bin):
        ap.error("no existe %s (compila runtime/render)" % args.bin)
    if not os.path.isfile(args.anim):
        ap.error("no existe la animacion %s" % args.anim)
    paths = sorted(glob.glob(os.path.join(args.dir, "*.p11m")))
    if not paths:
        ap.error("sin .p11m en %s" % args.dir)
    rows, fails = [], []
    if args.jobs <= 1:
        for p in paths:
            v, err = bench_one(args, p)
            if err:
                fails.append((os.path.basename(p), err))
            else:
                rows.append((os.path.basename(p), *v))
                if not args.quiet:
                    print("%s: %.3f ms/cuadro, peor %.3f, nodos %d" %
                          (os.path.basename(p), v[0], v[1], v[2]))
    else:
        from concurrent.futures import ThreadPoolExecutor
        with ThreadPoolExecutor(max_workers=args.jobs) as ex:
            futs = {ex.submit(bench_one, args, p): p for p in paths}
            for fut in futs:
                p = futs[fut]
                v, err = fut.result()
                if err:
                    fails.append((os.path.basename(p), err))
                else:
                    rows.append((os.path.basename(p), *v))
                    if not args.quiet:
                        print("%s: %.3f ms/cuadro, peor %.3f, nodos %d" %
                              (os.path.basename(p), v[0], v[1], v[2]))
    if rows:
        avg = statistics.mean(r[1] for r in rows)
        mx = max(r[2] for r in rows)
        nod = (min(r[3] for r in rows), max(r[3] for r in rows))
        print("resumen: %d/%d cuerpos, %.3f ms/cuadro medio, peor %.3f ms, nodos %d..%d%s" %
              (len(rows), len(paths), avg, mx, nod[0], nod[1],
               " (sin tela)" if args.no_cloth else ""))
    for n, e in fails:
        print("FALLO %s: %s" % (n, e), file=sys.stderr)
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
