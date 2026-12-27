#!/usr/bin/env python3
"""Previa P11VK de un jugador: cuerpo + cara + pelo en una hoja de contactos PNG.

Renderiza con el motor propio (`build/render/render_test`, Vulkan/lavapipe) el cuerpo
`.p11m` con la cara y el pelo montados en el hueso 16 con la transformacion identidad
medida en el juego real (ver docs/ps2-jugadores.md): las piezas PS2 actuales ya estan
convertidas en unidades de modelo (int16/16) y comparten el espacio local del hueso.
La ultima fila (opcional, --sin-cabeza para omitirla) es un primer plano de la cabeza
encuadrado con --centro/--radio sobre la caja de cara+pelo.

Uso:
  previa_jugador_p11vk.py --cuerpo assets/body/1232.p11m \
      --cara assets/players_ps2/faces/1954.p11m \
      --pelo assets/players_ps2/hair/4021.p11m \
      --salida assets/reference/previa_rooney_1232_p11vk_cara_pelo.png
  previa_jugador_p11vk.py --cuerpo assets/body/1232.p11m \
      --salida assets/reference/previa_cuerpo_1232_p11vk.png    # solo cuerpo, sin cabeza
  previa_jugador_p11vk.py --help

Opciones de diagnostico: --sin-textura quita todas las texturas (materiales sin TEX) y
--verde-piezas pinta en verde los vertices de cara+pelo (el cuerpo queda en gris claro)
para revisar la geometria y la posicion del montaje sin la textura.

Requiere Pillow y `render_test` compilado (--render, por defecto build/render/render_test).
"""
import argparse
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import p11m as P  # noqa: E402
import montar_jugador_ps2 as M  # noqa: E402


def bounds_montado(cuerpo, hueso, piezas, escala, off):
    """Caja en mundo bind de las piezas montadas (identidad en el hueso)."""
    b = M.leer_modelo(cuerpo)
    W = M.mat4_inv(M.inv_bind_row_major(b["skel"][hueso]))
    lo = [1e9, 1e9, 1e9]
    hi = [-1e9, -1e9, -1e9]
    n = 0
    for path in piezas:
        if not path:
            continue
        m = M.leer_modelo(path)
        for v in m["geom"]["verts"]:
            p = M.xform_point(W, (v[0] * escala + off[0], v[1] * escala + off[1],
                                  v[2] * escala + off[2]))
            for k in range(3):
                lo[k] = min(lo[k], p[k])
                hi[k] = max(hi[k], p[k])
            n += 1
    if not n:
        return None, None
    return [(lo[k] + hi[k]) * 0.5 for k in range(3)], max(hi[k] - lo[k] for k in range(3))


def modelo_diagnostico(cuerpo, cara, pelo, hueso, escala, off, td, verde):
    """Monta el jugador y reescribe el .p11m sin texturas (y piezas en verde si verde=True)."""
    tmp = os.path.join(td, "diag.p11m")
    if cara or pelo:
        old = sys.stdout
        try:
            import io
            sys.stdout = io.StringIO()
            M.montar(cuerpo, cara, pelo, hueso, tmp, False, escala, off)
        finally:
            sys.stdout = old
        m = P.read_p11m(tmp)
    else:
        m = P.read_p11m(cuerpo)
    g = P.parse_geom(P.block_of(m, P.T_GEOM, 1))
    body = M.leer_modelo(cuerpo)
    nbody = body["geom"]["nverts"]
    verts = []
    for i, v in enumerate(g["verts"]):
        v = list(v)
        if verde and i >= nbody:
            v[9], v[10], v[11], v[12] = 0, 255, 0, 255
        elif not verde or True:
            if i < nbody:
                v[9], v[10], v[11], v[12] = 190, 190, 190, 255
        verts.append(tuple(v))
    mats = []
    for mt in P.parse_matl(P.block_of(m, P.T_MATL, 1)):
        mats.append((mt["name"], mt["shader"], mt["blend"], mt["atest_ref"], mt["cull"],
                     0xFFFFFFFF, mt["flags"], mt["src_tex_id"], mt["src_slot"], mt["src_chunk"],
                     (1.0, 1.0, 1.0, 1.0)))
    bloques = [
        (P.T_GEOM, 1, P.build_geom(verts, g["indices"], g["sections"], vertex_format=1)),
        (P.T_MATL, 1, P.build_matl(mats)),
    ]
    for typ in (P.T_TEX, P.T_SKEL, P.T_BOUNDS, P.T_META):
        if P.block_of(m, typ, 1) is not None:
            if typ == P.T_TEX:
                bloques.append((typ, 1, P.build_tex([])))
            else:
                bloques.append((typ, 1, P.block_of(m, typ, 1)))
    raw = P.pack_p11m(bloques, flags=P.FLAG_SKIN)
    out = os.path.join(td, "diag_flat.p11m")
    open(out, "wb").write(raw)
    mm = {"version": 1, "flags": P.FLAG_SKIN, "blocks": {}}
    _, _, blocks = P.unpack_p11m(raw)
    for typ, bver, data, boff, size in blocks:
        mm["blocks"].setdefault(typ, []).append(
            {"version": bver, "data": data, "offset": boff, "size": size})
    errs, _ = P.validate(mm)
    if errs:
        raise SystemExit("p11m de diagnostico invalido: " + "; ".join(errs))
    return out


def main():
    ap = argparse.ArgumentParser(
        description="Hoja de contactos P11VK de cuerpo+cara+pelo (ver cabecera).",
        epilog="Ejemplo: previa_jugador_p11vk.py --cuerpo assets/body/1232.p11m "
               "--cara assets/players_ps2/faces/1954.p11m --pelo assets/players_ps2/hair/4021.p11m "
               "--salida assets/reference/previa_rooney_1232_p11vk_cara_pelo.png")
    ap.add_argument("--cuerpo", required=True, help="cuerpo .p11m vfmt 1 con SKEL")
    ap.add_argument("--cara", help="cara .p11m vfmt 2 (en unidades /16); opcional (solo cuerpo si se omite)")
    ap.add_argument("--pelo", help="pelo .p11m vfmt 2 (en unidades /16)")
    ap.add_argument("--salida", required=True, help="PNG de salida")
    ap.add_argument("--render", default=os.path.join(HERE, "..", "build", "render", "render_test"))
    ap.add_argument("--lado", type=int, default=480, help="lado de cada panel en pixeles (480)")
    ap.add_argument("--fov", type=float, default=55.0)
    ap.add_argument("--dist", type=float, default=1.25, help="distancia / radio de encuadre (1.25)")
    ap.add_argument("--pitch", type=float, default=-8.0)
    ap.add_argument("--luz", type=float, default=0.0)
    ap.add_argument("--hueso", type=int, default=16)
    ap.add_argument("--escala", type=float, default=1.0)
    ap.add_argument("--offset", default="0,0,0")
    ap.add_argument("--fondo", default="#080a10")
    ap.add_argument("--sin-textura", action="store_true", help="quita todas las texturas (diagnostico)")
    ap.add_argument("--verde-piezas", action="store_true",
                    help="pinta cara+pelo en verde (cuerpo en gris) para revisar la geometria")
    ap.add_argument("--sin-cabeza", action="store_true", help="omite los dos paneles de primer plano")
    ap.add_argument("--perfil-cercano", action="store_true",
                    help="solo un panel de cabeza de perfil (yaw 90, primer plano)")
    ap.add_argument("--font", default=None, help="TTF para las etiquetas (por defecto Montserrat-Bold si existe)")
    a = ap.parse_args()

    if a.cara and not os.path.exists(a.cara):
        raise SystemExit("no existe la cara: %s" % a.cara)
    if a.pelo and not os.path.exists(a.pelo):
        raise SystemExit("no existe el pelo: %s" % a.pelo)
    off = tuple(float(x) for x in a.offset.split(","))
    if len(off) != 3:
        raise SystemExit("--offset necesita x,y,z")
    from PIL import Image, ImageDraw, ImageFont
    render_bin = os.path.abspath(a.render)
    if not os.path.exists(render_bin):
        raise SystemExit("no existe render_test: %s (compila runtime/render)" % render_bin)
    L = a.lado
    vistas = [("Frontal", 0.0), ("3/4", 35.0), ("Lateral", 90.0), ("Espalda", 180.0)]
    cab = []
    hay_cabeza = bool(a.cara or a.pelo)
    if a.perfil_cercano:
        if not hay_cabeza:
            raise SystemExit("--perfil-cercano necesita --cara y/o --pelo")
        c, r = bounds_montado(a.cuerpo, a.hueso, [a.cara, a.pelo], a.escala, off)
        if c is None:
            raise SystemExit("sin geometria de cara/pelo para el encuadre de cabeza")
        vistas = []
        cab = [("Cabeza perfil", 90.0, c, r)]
    elif not a.sin_cabeza and hay_cabeza:
        c, r = bounds_montado(a.cuerpo, a.hueso, [a.cara, a.pelo], a.escala, off)
        if c is None:
            raise SystemExit("sin geometria de cara/pelo para el encuadre de cabeza")
        # mirar ligeramente al centro de la cara, no al pelo de atras
        cab = [("Cabeza (cara+pelo)", 0.0, c, r), ("Cabeza 3/4", 35.0, c, r)]
    panels = []
    with tempfile.TemporaryDirectory(prefix="previa_p11vk_") as td:
        flat = a.sin_textura or a.verde_piezas
        asset = None
        if flat:
            asset = modelo_diagnostico(os.path.abspath(a.cuerpo), os.path.abspath(a.cara),
                                       os.path.abspath(a.pelo) if a.pelo else None,
                                       a.hueso, a.escala, off, td, a.verde_piezas)
        for i, (titulo, yaw) in enumerate(vistas):
            ppm = os.path.join(td, "v%d.ppm" % i)
            if flat:
                cmd = [render_bin, asset, ppm, "--width", str(L), "--height", str(L),
                       "--yaw", str(yaw), "--pitch", str(a.pitch), "--fov", str(a.fov),
                       "--dist", str(a.dist), "--light", str(a.luz)]
            else:
                cmd = [render_bin, os.path.abspath(a.cuerpo), ppm, "--hueso", str(a.hueso),
                       "--escala", str(a.escala), "--offset", a.offset, "--width", str(L),
                       "--height", str(L), "--yaw", str(yaw), "--pitch", str(a.pitch), "--fov", str(a.fov),
                       "--dist", str(a.dist), "--light", str(a.luz)]
                if a.cara:
                    cmd += ["--cara", os.path.abspath(a.cara)]
                if a.pelo:
                    cmd += ["--pelo", os.path.abspath(a.pelo)]
            rr = subprocess.run(cmd, cwd=os.path.dirname(os.path.abspath(a.salida)) or ".",
                                stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
            if rr.returncode != 0:
                raise SystemExit("render_test fallo (%s): %s" % (titulo, rr.stderr.strip()))
            panels.append((titulo, Image.open(ppm).convert("RGB")))
        for i, (titulo, yaw, c, r) in enumerate(cab):
            ppm = os.path.join(td, "h%d.ppm" % i)
            if flat:
                cmd = [render_bin, asset, ppm, "--width", str(L), "--height", str(L),
                       "--yaw", str(yaw), "--pitch", str(a.pitch), "--fov", str(a.fov),
                       "--dist", str(a.dist), "--light", str(a.luz),
                       "--centro", "%.4f,%.4f,%.4f" % tuple(c), "--radio", "%.4f" % r]
            else:
                cmd = [render_bin, os.path.abspath(a.cuerpo), ppm, "--hueso", str(a.hueso),
                       "--escala", str(a.escala), "--offset", a.offset, "--width", str(L),
                       "--height", str(L), "--yaw", str(yaw), "--pitch", str(a.pitch),
                       "--fov", str(a.fov), "--dist", str(a.dist), "--light", str(a.luz),
                       "--centro", "%.4f,%.4f,%.4f" % tuple(c), "--radio", "%.4f" % r]
                if a.cara:
                    cmd += ["--cara", os.path.abspath(a.cara)]
                if a.pelo:
                    cmd += ["--pelo", os.path.abspath(a.pelo)]
            rr = subprocess.run(cmd, cwd=os.path.dirname(os.path.abspath(a.salida)) or ".",
                                stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
            if rr.returncode != 0:
                raise SystemExit("render_test fallo (%s): %s" % (titulo, rr.stderr.strip()))
            panels.append((titulo, Image.open(ppm).convert("RGB")))

    cols = 1 if a.perfil_cercano else 3
    rows = (len(panels) + cols - 1) // cols
    sheet = Image.new("RGB", (cols * L, rows * L), a.fondo)
    dr = ImageDraw.Draw(sheet)
    font = None
    cands = [a.font] if a.font else [
        os.path.join(HERE, "..", "build", "Montserrat-Bold.ttf"),
        os.path.join(HERE, "..", "assets", "Montserrat-Bold.ttf"),
    ]
    for f in cands:
        if f and os.path.exists(f):
            try:
                font = ImageFont.truetype(f, max(12, L // 27))
                break
            except Exception:
                pass
    if font is None:
        font = ImageFont.load_default()
    for i, (titulo, im) in enumerate(panels):
        x, y = (i % cols) * L, (i // cols) * L
        sheet.paste(im, (x, y))
        dr.text((x + 10, y + 8), titulo, fill=(235, 238, 245), font=font)
    os.makedirs(os.path.dirname(os.path.abspath(a.salida)), exist_ok=True)
    sheet.save(a.salida)
    print("previa: %s (%dx%d, %d paneles)" % (a.salida, sheet.size[0], sheet.size[1], len(panels)))


if __name__ == "__main__":
    main()
