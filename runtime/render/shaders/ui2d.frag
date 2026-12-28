#version 450
// P11VK, capa 2D en vivo. Solo el estado que ge_vk.c (p11vk_2d_why) admite: textura modulada o sin
// textura, mezcla alfa normal o ninguna (la fija el pipeline), alpha test GREATER, dither 5551.
layout(push_constant) uniform PC {
    vec4 xf; vec4 zw; vec4 ts; ivec4 tm; ivec4 at; vec4 env2; uvec4 dither;
} pc;
layout(set=0, binding=0) uniform sampler2D u_tex;
layout(location=0) in vec4 v_col;
layout(location=1) flat in vec4 v_flat;
layout(location=2) in vec2 v_uv;
layout(location=0) out vec4 o_col;
void main() {
    vec4 c = pc.tm.w != 0 ? v_flat : v_col;
    if (pc.tm.x != 0) {
        vec4 t = texture(u_tex, v_uv);
        c = vec4(c.rgb * t.rgb, pc.tm.z != 0 ? c.a * t.a : c.a);
    }
    if (pc.at.x != 0 && !((int(c.a * 255.0 + 0.5) & pc.at.w) > (pc.at.z & pc.at.w))) discard;
    if ((pc.dither.x & 0x10000u) != 0u && ((pc.dither.x & 0x20000u) == 0u || c.a > 254.5 / 255.0)) {
        ivec2 p = (ivec2(gl_FragCoord.xy) / int(pc.dither.x >> 24)) & 3;
        int d = bitfieldExtract(int(pc.dither[p.y]), p.x * 4, 4);
        ivec3 q = clamp(ivec3(c.rgb * 255.0 + 0.5) + d, 0, 255) >> 3;
        c.rgb = vec3((q << 3) | (q >> 2)) / 255.0;
    }
    o_col = c;
}
