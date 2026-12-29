#!/usr/bin/env python3
"""spv2c.py <ge.vert.spv> <ge.frag.spv> <ov.vert.spv> <ov.frag.spv> [<ge_pull.vert.spv>]
            [<ge_tex.comp.spv>] [<ui2d.vert.spv> <ui2d.frag.spv> <ui2d_pull.vert.spv>
             <p3d.vert.spv> <p3d.frag.spv> <p3d_pull.vert.spv>] <out.h>: SPIR-V binaries as C arrays (glslc/glslangValidator
            output -> ge_vk_spv.h)."""
import struct, sys
def arr(name, path):
    d = open(path, "rb").read()
    w = struct.unpack("<%dI" % (len(d) // 4), d)
    body = ",".join("0x%08x" % x for x in w)
    return "static const uint32_t %s[%d] = {%s};\n" % (name, len(w), body)
names = ["ge_vert_spv", "ge_frag_spv", "ov_vert_spv", "ov_frag_spv",
         "ge_pull_vert_spv", "ge_tex_comp_spv", "ui2d_vert_spv", "ui2d_frag_spv",
         "ui2d_pull_vert_spv", "p3d_vert_spv", "p3d_frag_spv", "p3d_pull_vert_spv", "tela_comp_spv"]
paths = sys.argv[1:-1]
out = sys.argv[-1]
if len(paths) not in (4, 5, 6, 9, 12, 13):
    sys.exit("uso: spv2c.py ge.vert.spv ge.frag.spv ov.vert.spv ov.frag.spv [ge_pull.vert.spv] "
             "[ge_tex.comp.spv] out.h")
names = names[:len(paths)]
open(out, "w").write("#include <stdint.h>\n" + "".join(arr(n, p) for n, p in zip(names, paths)))
