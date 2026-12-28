#version 450
// P11VK, capa 2D en vivo con vertices crudos de la PSP (modo through): decodifica posicion, UV y
// color desde el buffer de vertices del cuadro. Sin transformacion, luces ni niebla.
layout(location=0) out vec4 v_col;
layout(location=1) flat out vec4 v_flat;
layout(location=2) out vec2 v_uv;
layout(push_constant) uniform PC {
    vec4 xf; vec4 zw; vec4 ts; ivec4 tm; ivec4 at; vec4 env2; uvec4 dither;
    uvec4 raw;          // x: base en bytes, y: paso del vertice
} pc;
// Mismo bloque por dibujo que llena ge.c (xf_block_new); aqui solo se usa el formato del vertice.
layout(set = 1, binding = 0) uniform DrawData {
    vec4 prev[64];
    uvec4 vfmt0;        // offsets: pos, tc, col, nrm
    uvec4 vfmt1;        // z: tipos empaquetados
    uvec4 vfmt2;        // y: color ambiente
} dd;
layout(std430, set = 1, binding = 1) readonly buffer RawVerts { uint w[]; } raw;
uint u8at(uint o)  { return (raw.w[o >> 2] >> ((o & 3u) * 8u)) & 255u; }
uint u16at(uint o) { return (raw.w[o >> 2] >> ((o & 3u) * 8u)) & 65535u; }
uint u32at(uint o) { return raw.w[o >> 2]; }
float f32at(uint o) { return uintBitsToFloat(raw.w[o >> 2]); }
int i8at(uint o)  { uint v = u8at(o); return v >= 128u ? int(v) - 256 : int(v); }
int i16at(uint o) { uint v = u16at(o); return v >= 32768u ? int(v) - 65536 : int(v); }
vec4 rgba8(uint r, uint g, uint b, uint a) { return vec4(float(r), float(g), float(b), float(a)) / 255.0; }
void main() {
    const uint voff = pc.raw.x + uint(gl_VertexIndex) * pc.raw.y;
    const uint ptype = dd.vfmt1.z & 15u, ttype = (dd.vfmt1.z >> 4) & 15u, ctype = (dd.vfmt1.z >> 8) & 15u;
    vec3 p = vec3(0.0);
    const uint po = voff + dd.vfmt0.x;
    if (ptype == 1u)      p = vec3(float(i8at(po)), float(i8at(po + 1u)), float(i8at(po + 2u)));
    else if (ptype == 2u) p = vec3(float(i16at(po)), float(i16at(po + 2u)), float(u16at(po + 4u)));
    else if (ptype == 3u) p = vec3(f32at(po), f32at(po + 4u), f32at(po + 8u));
    vec2 uv = vec2(0.0);
    const uint to = voff + dd.vfmt0.y;
    if (ttype == 1u)      uv = vec2(float(u8at(to)), float(u8at(to + 1u)));
    else if (ttype == 2u) uv = vec2(float(u16at(to)), float(u16at(to + 2u)));
    else if (ttype == 3u) uv = vec2(f32at(to), f32at(to + 4u));
    vec4 col;
    const uint co = voff + dd.vfmt0.z;
    if (ctype == 4u) {
        uint q = u16at(co), r = q & 31u, g = (q >> 5) & 63u, b = (q >> 11) & 31u;
        col = rgba8((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2), 255u);
    } else if (ctype == 5u) {
        uint q = u16at(co), r = q & 31u, g = (q >> 5) & 31u, b = (q >> 10) & 31u;
        col = rgba8((r << 3) | (r >> 2), (g << 3) | (g >> 2), (b << 3) | (b >> 2), (q & 0x8000u) != 0u ? 255u : 0u);
    } else if (ctype == 6u) {
        uint q = u16at(co);
        col = rgba8((q & 15u) * 17u, ((q >> 4) & 15u) * 17u, ((q >> 8) & 15u) * 17u, ((q >> 12) & 15u) * 17u);
    } else {
        uint q = ctype == 7u ? u32at(co) : dd.vfmt2.y;
        col = rgba8(q & 255u, (q >> 8) & 255u, (q >> 16) & 255u, q >> 24);
    }
    gl_Position = vec4((p.x + pc.zw.z) / pc.zw.w - 1.0, p.y / 136.0 - 1.0, p.z / 65535.0, 1.0);
    v_col = col; v_flat = col; v_uv = uv / pc.ts.xy;
}
