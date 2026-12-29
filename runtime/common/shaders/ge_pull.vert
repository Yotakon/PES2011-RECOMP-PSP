#version 450
// Vertex stage for the GPU vertex pull (PES11_GPU_PULL, default on): decodes the raw PSP vertex
// that the index buffer points at (a byte offset in the raw buffer), then does the same skinning,
// lighting, fog and projection as ge.vert. No vertex attributes are bound to this pipeline.
layout(location=0) out vec4 v_col;
layout(location=1) flat out vec4 v_flat;
layout(location=2) out vec2 v_uv;
layout(location=3) out float v_fog;     // 1 = no fog
layout(push_constant) uniform PC {
    vec4 xf;        // x scale, x offset, y scale, y offset (GE viewport)
    vec4 zw;        // z scale, z offset, widescreen: x added to the 480 wide picture, half the frame's width
    vec4 ts;        // tex size (xy), env colour (zw = r, g)
    ivec4 tm;       // texture enabled, function, use texture alpha, flat
    ivec4 at;       // alpha test: enabled, function, reference, mask
    vec4 env2;      // env colour b (x), fog colour (yzw)
    uvec4 dither;   // a row each: 4 signed nibbles, bit 16 = on, 17 = opaque pixels only, bits 24.. = internal scale
    uvec4 raw;      // x: raw vertex byte base, y: vertex stride (indices are vertex numbers), z: through flag, w: 0
} pc;
layout(set = 1, binding = 0) uniform DrawData {
    vec4 bone[32];
    vec4 world[4];
    vec4 lightv[4];
    vec4 lighta[4];
    vec4 lightamb[4];
    vec4 lightdif[4];
    vec4 m0;
    vec4 m1;
    vec4 m2;
    vec4 m3;
    vec4 fogz;
    vec4 fog2;
    vec4 m4;
    vec4 xm[4];
    vec4 mode;
    uvec4 vfmt0;        // pos, tc, col, nrm offsets
    uvec4 vfmt1;        // wt offset, weight count, packed types, textured
    uvec4 vfmt2;        // compact stride, ambient colour bits, float weights, 0
    vec4 uvx;           // texture scale/offset u, v
    vec4 uvt;           // texture size w, h
} dd;
layout(std430, set = 1, binding = 1) readonly buffer RawVerts { uint w[]; } raw;
uint u8at(uint o)  { return (raw.w[o >> 2] >> ((o & 3u) * 8u)) & 255u; }
uint u16at(uint o) { return (raw.w[o >> 2] >> ((o & 3u) * 8u)) & 65535u; }
uint u32at(uint o) { return raw.w[o >> 2]; }
float f32at(uint o) { return uintBitsToFloat(raw.w[o >> 2]); }
int i8at(uint o)  { uint v = u8at(o); return v >= 128u ? int(v) - 256 : int(v); }
int i16at(uint o) { uint v = u16at(o); return v >= 32768u ? int(v) - 65536 : int(v); }
void main() {
    const uint voff = pc.raw.x + uint(gl_VertexIndex) * pc.raw.y;
    const bool through = (pc.raw.z & 1u) != 0u;
    const uint packed = dd.vfmt1.z;
    const uint ptype = packed & 15u, ttype = (packed >> 4) & 15u,
               ctype = (packed >> 8) & 15u, ntype = (packed >> 12) & 15u, wtype = (packed >> 16) & 15u;
    // Position: 8-bit / 128, 16-bit signed / 32768 or float (ge.c vertex_transform, !through).
    float x = 0.0, y = 0.0, z = 0.0;
    const uint po = voff + dd.vfmt0.x;
    if (ptype == 1u) {
        x = float(i8at(po)); y = float(i8at(po + 1u)); z = float(i8at(po + 2u));
        if (!through) { x /= 128.0; y /= 128.0; z /= 128.0; }
    } else if (ptype == 2u) {
        if (through) {
            x = float(i16at(po)); y = float(i16at(po + 2u)); z = float(u16at(po + 4u));
        } else {
            x = float(i16at(po)) / 32768.0; y = float(i16at(po + 2u)) / 32768.0; z = float(i16at(po + 4u)) / 32768.0;
        }
    } else if (ptype == 3u) {
        x = f32at(po); y = f32at(po + 4u); z = f32at(po + 8u);
    }
    // Texture coordinates.
    float u = 0.0, v = 0.0;
    const uint to = voff + dd.vfmt0.y;
    if (ttype == 1u) {
        u = float(u8at(to)); v = float(u8at(to + 1u));
        if (!through) { u /= 128.0; v /= 128.0; }
    } else if (ttype == 2u) {
        u = float(u16at(to)); v = float(u16at(to + 2u));
        if (!through) { u /= 32768.0; v /= 32768.0; }
    } else if (ttype == 3u) {
        u = f32at(to); v = f32at(to + 4u);
    }
    // Colour (0xAABBGGRR in memory, the PSP's 8888 layout).
    vec4 acol;
    const uint co = voff + dd.vfmt0.z;
    if (ctype == 4u) {
        uint q = u16at(co);
        uint r = q & 31u, g = (q >> 5) & 63u, b = (q >> 11) & 31u;
        r = (r << 3) | (r >> 2); g = (g << 2) | (g >> 4); b = (b << 3) | (b >> 2);
        acol = vec4(float(r), float(g), float(b), 255.0) / 255.0;
    } else if (ctype == 5u) {
        uint q = u16at(co);
        uint r = q & 31u, g = (q >> 5) & 31u, b = (q >> 10) & 31u, a = (q & 0x8000u) != 0u ? 255u : 0u;
        r = (r << 3) | (r >> 2); g = (g << 3) | (g >> 2); b = (b << 3) | (b >> 2);
        acol = vec4(float(r), float(g), float(b), float(a)) / 255.0;
    } else if (ctype == 6u) {
        uint q = u16at(co);
        uint r = (q & 15u) * 17u, g = ((q >> 4) & 15u) * 17u, b = ((q >> 8) & 15u) * 17u, a = ((q >> 12) & 15u) * 17u;
        acol = vec4(float(r), float(g), float(b), float(a)) / 255.0;
    } else if (ctype == 7u) {
        uint q = u32at(co);
        acol = vec4(float(q & 255u), float((q >> 8) & 255u), float((q >> 16) & 255u), float(q >> 24)) / 255.0;
    } else {
        uint q = dd.vfmt2.y;
        acol = vec4(float(q & 255u), float((q >> 8) & 255u), float((q >> 16) & 255u), float(q >> 24)) / 255.0;
    }
    // Normal: only the lit path reads it (ge.c leaves 0, 0, 1 otherwise).
    float nx = 0.0, ny = 0.0, nz = 1.0;
    if (dd.fog2.w != 0.0) {
        const uint no = voff + dd.vfmt0.w;
        if (ntype == 1u) {
            nx = float(i8at(no)) / 127.0; ny = float(i8at(no + 1u)) / 127.0; nz = float(i8at(no + 2u)) / 127.0;
        } else if (ntype == 2u) {
            nx = float(i16at(no)) / 32767.0; ny = float(i16at(no + 2u)) / 32767.0; nz = float(i16at(no + 4u)) / 32767.0;
        } else if (ntype == 3u) {
            nx = f32at(no); ny = f32at(no + 4u); nz = f32at(no + 8u);
        }
    }
    // The skinned path carries the normal and the eight weights as the same 8-bit values ge.c stores
    // (weights at the GE's /128 scale, up to 1.992).
    int qx = nx <= -1.0 ? -32767 : nx >= 1.0 ? 32767 : int(nx * 32767.0);
    int qy = ny <= -1.0 ? -32767 : ny >= 1.0 ? 32767 : int(ny * 32767.0);
    int qz = nz <= -1.0 ? -32767 : nz >= 1.0 ? 32767 : int(nz * 32767.0);
    vec3 sn = max(vec3(float(qx), float(qy), float(qz)) / 32767.0, vec3(-1.0));
    float w[8] = float[8](0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0);
    vec3 sp = vec3(x, y, z);
    if (!through && dd.mode.x == 2.0) {
        const uint nw = dd.vfmt1.y;
        const uint wo = voff + dd.vfmt1.x;
        for (int i = 0; i < 8; i++) {
            if (i >= int(nw)) break;
            float wf = 0.0;
            if (wtype == 1u)      wf = float(u8at(wo + uint(i))) / 128.0;
            else if (wtype == 2u) wf = float(u16at(wo + uint(i) * 2u)) / 32768.0;
            else if (wtype == 3u) wf = f32at(wo + uint(i) * 4u);
            int q = wf <= 0.0 ? 0 : wf >= 1.992 ? 255 : int(wf * 128.0 + 0.5);
            w[i] = dd.vfmt2.z != 0u ? wf : float(q) / 255.0;
        }
        const float KW = dd.vfmt2.z != 0u ? 1.0 : 255.0 / 128.0;
        vec3 qn = sn;
        if (dd.vfmt2.z != 0u) {
            // Cuerpo PS2: pesos y normal float, en el mismo orden que el camino por CPU de ge_cuerpo.c
            // (primero se mezclan las matrices y despues se aplican).
            vec3 m0 = vec3(0.0), m1 = vec3(0.0), m2 = vec3(0.0), m3 = vec3(0.0);
            for (int i = 0; i < 8; i++) {
                if (w[i] == 0.0) continue;
                m0 += w[i] * dd.bone[i * 4 + 0].xyz; m1 += w[i] * dd.bone[i * 4 + 1].xyz;
                m2 += w[i] * dd.bone[i * 4 + 2].xyz; m3 += w[i] * dd.bone[i * 4 + 3].xyz;
            }
            sp = x * m0 + y * m1 + z * m2 + m3;
            sn = nx * m0 + ny * m1 + nz * m2;
            float ls = length(sn);
            if (ls > 0.0) sn /= ls;
        } else {
            sp = vec3(0.0); sn = vec3(0.0);
            for (int i = 0; i < 8; i++) {
                float wi = w[i] * KW;
                if (wi == 0.0) continue;
                vec4 c0 = dd.bone[i * 4 + 0], c1 = dd.bone[i * 4 + 1], c2 = dd.bone[i * 4 + 2], c3 = dd.bone[i * 4 + 3];
                sp += wi * (x * c0.xyz + y * c1.xyz + z * c2.xyz + c3.xyz);
                sn += wi * (qn.x * c0.xyz + qn.y * c1.xyz + qn.z * c2.xyz);
            }
        }
    }
    vec4 p = through ? vec4(x, y, z, 1.0) : mat4(dd.xm[0], dd.xm[1], dd.xm[2], dd.xm[3]) * vec4(sp, 1.0);
    vec4 col = acol;
    float fog = 1.0;
    // Light the vertex exactly as ge.vert does.
    if (!through && dd.fog2.w != 0.0) {
        vec3 vc = acol.rgb;
        int mu = int(dd.m1.w + 0.5);
        bool has = dd.m4.x != 0.0;
        vec3 amb = (has && (mu & 1) != 0) ? vc : dd.m2.rgb;
        vec3 dif = (has && (mu & 2) != 0) ? vc : dd.m3.rgb;
        vec3 wn = (sn.x * dd.world[0].xyz + sn.y * dd.world[1].xyz + sn.z * dd.world[2].xyz) * dd.m2.w;
        float nl = length(wn);
        if (nl > 0.0) wn /= nl;
        vec3 wp = sp.x * dd.world[0].xyz + sp.y * dd.world[1].xyz + sp.z * dd.world[2].xyz + dd.world[3].xyz;
        vec3 out3 = dd.m0.rgb + dd.m1.rgb * amb;
        float a = dd.m0.w;
        if (has && (mu & 1) != 0) a *= (acol.a * 255.0) / dd.m4.y;
        int n = int(dd.m3.w + 0.5);
        for (int i = 0; i < 4; i++) {
            if (i >= n) break;
            bool point = dd.lightv[i].w != 0.0;
            vec3 L = dd.lightv[i].xyz;
            if (point) L -= wp;
            float d = length(L);
            float att = 1.0;
            if (point) {
                float q = dd.lighta[i].x + dd.lighta[i].y * d + dd.lighta[i].z * d * d;
                att = q > 0.0 ? 1.0 / q : 1.0;
                att = min(att, 1.0);
            }
            float dt = d > 0.0 ? dot(L / d, wn) : 0.0;
            dt = max(dt, 0.0);
            out3 += att * (dd.lightamb[i].rgb * amb + dd.lightdif[i].rgb * dif * dt);
        }
        col = vec4(floor(clamp(out3, 0.0, 1.0) * 255.0) / 255.0,
                   floor(clamp(a, 0.0, 1.0) * 255.0 + 0.5) / 255.0);
    }
    if (!through && dd.fog2.z != 0.0) {
        float vz = dot(sp, dd.fogz.xyz) + dd.fogz.w;
        fog = clamp((vz + dd.fog2.x) * dd.fog2.y, 0.0, 1.0);
    }
    float sx = p.x * pc.xf.x + pc.xf.y * p.w;
    float sy = p.y * pc.xf.z + pc.xf.w * p.w;
    float sz = p.z * pc.zw.x + pc.zw.y * p.w;
    gl_Position = vec4((sx + pc.zw.z * p.w) / pc.zw.w - p.w, sy / 136.0 - p.w, sz / 65535.0, p.w);
    float uu = 0.0, vv = 0.0;
    if (through) {
        uu = u; vv = v;
    } else if (dd.vfmt1.w != 0u) {
        uu = (u * dd.uvx.x + dd.uvx.y) * dd.uvt.x;
        vv = (v * dd.uvx.z + dd.uvx.w) * dd.uvt.y;
    }
    v_col = col; v_flat = col; v_uv = vec2(uu, vv) / pc.ts.xy; v_fog = fog;
}
