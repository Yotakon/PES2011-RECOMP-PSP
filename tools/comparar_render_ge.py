#!/usr/bin/env python3
"""Compara un render P11VK (PPM) con una captura GE (PPM) del mismo cuadro.

Pensado para el puente de un jugador High LOD: el render P11VK sale sobre fondo
negro y solo se compara la zona interior de su silueta (la máscara de píxeles no
negros del render, erosionada N píxeles para no mezclar el borde con el fondo del
GE). Opcionalmente `--solo-opacos-ge` restringe a píxeles del GE que caen en la
rejilla 5-5-5 del framebuffer 5551 (fragmentos opacos con dither activo; descarta
los que el GE mezcló con su fondo o con texturas alfa).

Uso:
  comparar_render_ge.py CAPTURA_GE.ppm RENDER_P11VK.ppm [--erosion N]
                        [--box x0,y0,x1,y1] [--solo-opacos-ge] [--json]
                        [--diff SALIDA.png] [--min-exact P]
  comparar_render_ge.py --help

Métricas: exact_all (RGB idéntico), exact_frac, mean_abs (media de |d| por canal),
mean_max (media del máximo |d| de los 3 canales), p95/p99 de ese máximo, sesgo
medio R,G,B y los 10 valores de error máximo más frecuentes.
"""
import argparse
import collections
import json
import sys

try:
    from PIL import Image, ImageFilter
except Exception as e:  # pragma: no cover
    sys.exit("comparar_render_ge: falta Pillow (PIL): %s" % e)


def cargar_ppm(path):
    im = Image.open(path).convert("RGB")
    return im


def erosionar(mask_img, n):
    if n <= 0:
        return mask_img
    return mask_img.filter(ImageFilter.MinFilter(2 * n + 1))


def main():
    ap = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("ge", help="captura GE en PPM del mismo cuadro")
    ap.add_argument("vk", help="render P11VK en PPM (fondo negro)")
    ap.add_argument("--erosion", type=int, default=2,
                    help="erosión de la máscara P11VK en píxeles (por defecto 2)")
    ap.add_argument("--box", default=None, help="caja x0,y0,x1,y1 (por defecto, imagen entera)")
    ap.add_argument("--solo-opacos-ge", action="store_true",
                    help="solo píxeles GE en la rejilla 5551 (opacos con dither)")
    ap.add_argument("--diff", default=None, help="PNG de diferencias (rojo=max|d|*8, verde=máscara)")
    ap.add_argument("--json", action="store_true", help="salida JSON")
    ap.add_argument("--min-exact", type=float, default=None,
                    help="devuelve 1 si exact_frac < este valor (0..1)")
    a = ap.parse_args()
    if a.erosion < 0:
        ap.error("--erosion debe ser >= 0")
    ge = cargar_ppm(a.ge)
    vk = cargar_ppm(a.vk)
    if ge.size != vk.size:
        sys.exit("comparar_render_ge: tamaños distintos GE %s vs P11VK %s" % (ge.size, vk.size))
    W, H = ge.size
    rg = ge.load()
    rv = vk.load()
    if a.box:
        try:
            x0, y0, x1, y1 = [int(v) for v in a.box.split(",")]
        except Exception:
            ap.error("--box necesita x0,y0,x1,y1")
        x0 = max(0, x0); y0 = max(0, y0); x1 = min(W, x1); y1 = min(H, y1)
    else:
        x0, y0, x1, y1 = 0, 0, W, H
    # máscara P11VK (no negro) y erosión
    mask = Image.new("L", (W, H), 0)
    mp = mask.load()
    for y in range(H):
        for x in range(W):
            r, g, b = rv[x, y]
            if r or g or b:
                mp[x, y] = 255
    mask = erosionar(mask, a.erosion)
    mp = mask.load()
    grid = set(((q << 3) | (q >> 2)) for q in range(32))
    hist = collections.Counter()
    n = exact = 0
    suma_abs = [0, 0, 0]
    suma_sgn = [0, 0, 0]
    suma_max = 0
    maximos = []
    diff_img = Image.new("RGB", (W, H), (0, 0, 0)) if a.diff else None
    dp = diff_img.load() if diff_img else None
    for y in range(y0, y1):
        for x in range(x0, x1):
            if not mp[x, y]:
                continue
            cr = rg[x, y]; cv = rv[x, y]
            if a.solo_opacos_ge and not (cr[0] in grid and cr[1] in grid and cr[2] in grid):
                continue
            n += 1
            d = [cv[i] - cr[i] for i in range(3)]
            ad = [abs(v) for v in d]
            mx = max(ad)
            if mx == 0:
                exact += 1
            suma_max += mx
            maximos.append(mx)
            for i in range(3):
                suma_abs[i] += ad[i]
                suma_sgn[i] += d[i]
            hist[mx] += 1
            if dp:
                dp[x, y] = (min(255, mx * 8), 48 if mp[x, y] else 0, 0)
    if n == 0:
        sys.exit("comparar_render_ge: máscara vacía (revisa --erosion/--box)")
    maximos.sort()
    p95 = maximos[min(n - 1, int(0.95 * (n - 1)))]
    p99 = maximos[min(n - 1, int(0.99 * (n - 1)))]
    res = {
        "imagen": [W, H],
        "box": [x0, y0, x1, y1],
        "erosion": a.erosion,
        "solo_opacos_ge": bool(a.solo_opacos_ge),
        "pixeles": n,
        "exact_all": exact,
        "exact_frac": exact / n,
        "mean_abs": sum(suma_abs) / (3.0 * n),
        "mean_abs_rgb": [v / n for v in suma_abs],
        "bias_rgb": [v / n for v in suma_sgn],
        "mean_max": suma_max / n,
        "p95_max": p95,
        "p99_max": p99,
        "max_hist_top": hist.most_common(10),
    }
    if a.diff and diff_img:
        diff_img.save(a.diff)
        res["diff"] = a.diff
    if a.json:
        print(json.dumps(res, ensure_ascii=False))
    else:
        print("pixeles=%d exactos=%d (%.4f%%) mean_abs=%.4f mean_max=%.4f p95=%d p99=%d"
              % (n, exact, 100.0 * exact / n, res["mean_abs"], res["mean_max"], p95, p99))
        print("abs_rgb=(%.4f, %.4f, %.4f) sesgo_rgb=(%.4f, %.4f, %.4f)"
              % tuple(res["mean_abs_rgb"] + res["bias_rgb"]))
        print("max_hist_top=%s" % hist.most_common(8))
    if a.min_exact is not None and res["exact_frac"] < a.min_exact:
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
