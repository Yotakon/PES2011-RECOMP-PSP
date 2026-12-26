#!/usr/bin/env python3
"""Genera la previa (hoja de contactos PNG + GIF) de una animacion PS2 sobre un cuerpo.

Usa el motor nativo `render_test` (Vulkan, lavapipe/GPU) con el cuerpo `.p11m`
(`vfmt 1` + SKEL) y una pista de animacion `.p11m` (`ANIM v2` original).

Uso:
  previa_anim_ps2.py --model bodies/1185.p11m --anim animations/124.p11m --track 0 \\
      --out assets/reference/previa_ps2_m0_a124_t0 [--frames 8] [--gif-fps 10]
  previa_anim_ps2.py --help

Opciones de camara/ventana: --render (ruta a render_test), --width, --height, --yaw,
--pitch, --fov, --dist. Requiere Pillow. El GIF muestrea la pista a --gif-fps; la hoja
tiene --cols x --rows (por defecto 4x2) fotogramas equiespaciados con etiqueta.
"""
import argparse
import os
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import p11m as P  # noqa: E402


def clip_info(anim_path, track):
    """(nframes, paso_s, nombre) de la pista track del ANIM v2."""
    m = P.read_p11m(anim_path)
    clips = P.parse_anim_native(P.block_of(m, P.T_ANIM, 2))
    if track < 0 or track >= len(clips):
        raise SystemExit("pista %d fuera (hay %d)" % (track, len(clips)))
    c = clips[track]
    if not (c["flags"] & P.ANIM2_FLAG_VALID) or not c["nframes"]:
        raise SystemExit("pista %d sin fotogramas validos (flags=%d)" % (track, c["flags"]))
    n = c["nframes"]
    fo = c["prefix_len"] + 164 * n
    paso = struct.unpack_from("<f", c["data"], fo + 4)[0]
    if not (0 < paso < 1):
        paso = 1.0 / 30.0
    return n, paso, c["name"]


def render_frame(a, t, out_ppm):
    cmd = [a.render, a.model, out_ppm, "--width", str(a.width), "--height", str(a.height),
           "--yaw", str(a.yaw), "--pitch", str(a.pitch), "--fov", str(a.fov),
           "--dist", str(a.dist), "--light", "0",
           "--anim-file", a.anim, "--anim-track", str(a.track), "--anim-time", "%.5f" % t]
    r = subprocess.run(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True)
    if r.returncode != 0:
        raise SystemExit("render_test fallo: %s" % r.stderr[-400:])
    return out_ppm


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--model", required=True, help="cuerpo .p11m")
    ap.add_argument("--anim", required=True, help="animacion .p11m (ANIM v2)")
    ap.add_argument("--track", type=int, default=0, help="pista/clip a mostrar (0)")
    ap.add_argument("--out", required=True, help="prefijo de salida (sin extension)")
    ap.add_argument("--render", default=os.path.join(HERE, "..", "build", "render", "render_test"),
                    help="binario render_test")
    ap.add_argument("--width", type=int, default=300)
    ap.add_argument("--height", type=int, default=380)
    ap.add_argument("--yaw", type=float, default=25.0)
    ap.add_argument("--pitch", type=float, default=-5.0)
    ap.add_argument("--fov", type=float, default=45.0)
    ap.add_argument("--dist", type=float, default=1.7)
    ap.add_argument("--cols", type=int, default=4)
    ap.add_argument("--rows", type=int, default=2)
    ap.add_argument("--gif-fps", type=float, default=10.0)
    a = ap.parse_args()
    try:
        from PIL import Image, ImageDraw
    except Exception as e:
        raise SystemExit("hace falta Pillow: %s" % e)

    n, paso, cname = clip_info(a.anim, a.track)
    dur = (n - 1) * paso
    print("pista %s: %d fotogramas, paso %.5f s, duracion %.3f s" % (cname, n, paso, dur))
    os.makedirs(os.path.dirname(os.path.abspath(a.out)), exist_ok=True)
    with tempfile.TemporaryDirectory() as td:
        # hoja de contactos
        nsheet = max(1, a.cols * a.rows)
        sheet = Image.new("RGB", (a.width * a.cols, a.height * a.rows), (8, 10, 16))
        dr = ImageDraw.Draw(sheet)
        for k in range(nsheet):
            t = dur * k / max(1, nsheet - 1) if nsheet > 1 else 0.0
            ppm = render_frame(a, t, os.path.join(td, "s%02d.ppm" % k))
            im = Image.open(ppm).convert("RGB")
            x, y = (k % a.cols) * a.width, (k // a.cols) * a.height
            sheet.paste(im, (x, y))
            dr.text((x + 6, y + 5), "t=%.2fs f=%d" % (t, round(t / paso)), fill=(200, 210, 230))
        png = a.out + ".png"
        sheet.save(png)
        print("hoja:", png)
        # gif
        nf = max(2, int(round(dur * a.gif_fps)) + 1)
        frames = []
        for k in range(nf):
            t = dur * k / (nf - 1)
            ppm = render_frame(a, t, os.path.join(td, "g%03d.ppm" % k))
            frames.append(Image.open(ppm).convert("P", palette=Image.Palette.ADAPTIVE))
        gif = a.out + ".gif"
        frames[0].save(gif, save_all=True, append_images=frames[1:],
                       duration=int(1000.0 / a.gif_fps), loop=0, optimize=True)
        print("gif: %s (%d fotogramas @ %.1f fps)" % (gif, len(frames), a.gif_fps))


if __name__ == "__main__":
    main()
