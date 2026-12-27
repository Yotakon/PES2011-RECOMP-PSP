#version 450
/* PES11PORT — fragment shader de malla: textura * color de vértice/material y alpha test. */
layout(set = 0, binding = 0) uniform sampler2D tex;
layout(set = 0, binding = 1) uniform Bones {
    mat4 bone[64];
    uvec4 ge_dither;
    uvec4 ge_cfg;
} bones;
layout(location = 0) in vec2 v_uv;
layout(location = 1) in vec4 v_col;
layout(location = 2) in float v_shade;

layout(push_constant) uniform PC {
    mat4 mvp;
    vec4 light;
    vec4 base_color;
    vec4 uv_xf;
    vec4 params;
} pc;

layout(location = 0) out vec4 out_color;

void main() {
    vec4 c = texture(tex, v_uv) * v_col;
    if (pc.params.y > 0.5 && c.a < pc.params.x) discard;
    vec3 rgb = c.rgb * v_shade;
    /* Dither y cuantizacion 5551 del GE (ge.frag): el shader del GE lo aplica al color
     * antes de mezclar, y solo a fragmentos opacos cuando el blend es alfa normal. */
    if (bones.ge_cfg.x != 0u &&
        (bones.ge_cfg.y == 0u || c.a > 254.5 / 255.0)) {
        ivec2 p = ivec2(gl_FragCoord.xy);
        if (bones.ge_cfg.w != 0u) p.y = int(bones.ge_cfg.w) - 1 - p.y;
        p = (p / int(bones.ge_cfg.z)) & 3;
        int d = bitfieldExtract(int(bones.ge_dither[p.y]), p.x * 4, 4);
        ivec3 q = clamp(ivec3(rgb * 255.0 + 0.5) + d, 0, 255) >> 3;
        rgb = vec3((q << 3) | (q >> 2)) / 255.0;
    }
    out_color = vec4(rgb, c.a);
}
