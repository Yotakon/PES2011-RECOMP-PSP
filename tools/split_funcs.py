#!/usr/bin/env python3
"""Divide el C principal generado por allegrexrecomp en trozos compilables por separado.

Uso:
    tools/split_funcs.py build/gen/pes2011_funcs.c build/gen_split pes2011 [--parts N]

El fichero que emite allegrexrecomp para el EBOOT tiene 25 000 funciones en un solo TU
(90 MB): clang tarda decenas de minutos en analizarlo y no se paraleliza. Cada función
generada tiene un cuerpo `static` y un envoltorio `psp_func_XXXX` declarado en la cabecera
del módulo, así que el fichero se puede cortar por cabeceras de función: los trozos sólo
se llaman entre sí por los envoltorios declarados en la cabecera. Las tablas del final
se llevan a un trozo propio con las declaraciones de los envoltorios `psp_at_*`.

La salida es determinista: `<prefijo>_partNN.c` y `<prefijo>_parts.txt` con la lista.
Códigos de salida: 0 bien, 1 formato inesperado, 2 uso.
"""
import os
import re
import sys

USAGE = __doc__.strip()


def usage_exit(code):
    (sys.stdout if code == 0 else sys.stderr).write(USAGE + "\n")
    sys.exit(code)


def fail(msg):
    sys.stderr.write("split_funcs: " + msg + "\n")
    sys.exit(1)


def main(argv):
    parts = 16
    pos = []
    i = 1
    while i < len(argv):
        a = argv[i]
        if a in ("-h", "--help"):
            usage_exit(0)
        if a == "--parts":
            i += 1
            if i >= len(argv):
                usage_exit(2)
            try:
                parts = int(argv[i])
            except ValueError:
                fail("--parts necesita un entero")
        elif a.startswith("--parts="):
            try:
                parts = int(a.split("=", 1)[1])
            except ValueError:
                fail("--parts necesita un entero")
        elif a.startswith("-"):
            fail("opción desconocida: " + a)
        else:
            pos.append(a)
        i += 1
    if len(pos) != 3:
        usage_exit(2)
    if parts < 1 or parts > 256:
        fail("--parts debe estar entre 1 y 256")
    src_path, out_dir, prefix = pos

    with open(src_path, "r", encoding="utf-8", errors="surrogateescape") as f:
        lines = f.readlines()

    # Cada función empieza por una cabecera "/* ---" seguida de " * psp_func_XXXX  -- ...".
    mark = [k for k in range(len(lines) - 1)
            if lines[k].startswith("/* ---") and lines[k + 1].startswith(" * psp_func_")]
    if not mark:
        fail("no encuentro cabeceras de función psp_func_*")

    # Las tablas de despacho van al final, precedidas de su comentario y un typedef.
    table_start = None
    for k in range(mark[-1] + 1, len(lines) - 2):
        if lines[k].startswith("/* ---") and lines[k + 1].startswith(" * Populate the dispatch table"):
            table_start = k
            break
    if table_start is None:
        fail("no encuentro el comentario de las tablas de despacho")

    # Prefijo: comentario del módulo + #include de su cabecera (antes de la primera función).
    prefix_head = "".join(lines[:mark[0]])
    if "#include" not in prefix_head:
        fail("el prefijo no incluye la cabecera del módulo")

    # Trozos equilibrados por bytes, cortando sólo entre funciones.
    spans = []
    for j, start in enumerate(mark):
        end = mark[j + 1] if j + 1 < len(mark) else table_start
        spans.append((start, end, sum(len(lines[k]) for k in range(start, end))))
    total = sum(s[2] for s in spans)
    nparts = max(1, min(parts, len(spans)))
    chunks = [[] for _ in range(nparts)]
    ci = 0
    acc = 0
    target = total / nparts
    for si, (_, _, sz) in enumerate(spans):
        left_funcs = len(spans) - si
        left_parts = nparts - ci
        if ci < nparts - 1 and chunks[ci] and acc >= target and left_funcs >= left_parts:
            ci += 1
            acc = 0
        chunks[ci].append(si)
        acc += sz
    chunks = [c for c in chunks if c]
    nparts = len(chunks)

    # Declaraciones de los envoltorios psp_at_* que usan las tablas (no están en la cabecera).
    at_names = []
    seen = set()
    for ln in lines[:table_start]:
        m = re.match(r"^void (psp_at_[0-9A-Fa-f]+)\(void\)", ln)
        if m and m.group(1) not in seen:
            seen.add(m.group(1))
            at_names.append(m.group(1))

    os.makedirs(out_dir, exist_ok=True)
    for old in os.listdir(out_dir):
        if old.startswith(prefix + "_part") and old.endswith(".c"):
            os.remove(os.path.join(out_dir, old))
    listing = []
    for pi, secs in enumerate(chunks):
        path = os.path.join(out_dir, "%s_part%02d.c" % (prefix, pi))
        with open(path, "w", encoding="utf-8", errors="surrogateescape") as f:
            f.write(prefix_head)
            f.write("/* trozo %d/%d: %d funciones */\n\n" % (pi + 1, nparts + 1, len(secs)))
            for si in secs:
                a, b, _ = spans[si]
                f.writelines(lines[a:b])
        listing.append(os.path.abspath(path))
    tpath = os.path.join(out_dir, "%s_part%02d.c" % (prefix, nparts))
    with open(tpath, "w", encoding="utf-8", errors="surrogateescape") as f:
        f.write(prefix_head)
        f.write("/* despacho: %d etiquetas psp_at_* y tablas */\n\n" % len(at_names))
        for name in at_names:
            f.write("void %s(void);\n" % name)
        f.write("\n")
        f.writelines(lines[table_start:])
    listing.append(os.path.abspath(tpath))
    with open(os.path.join(out_dir, prefix + "_parts.txt"), "w", encoding="utf-8") as f:
        for p in listing:
            f.write(p + "\n")
    print("split_funcs: %d funciones en %d trozos + tablas -> %s (%d ficheros)" %
          (len(spans), nparts, out_dir, len(listing)), file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
