#version 450
// P11VK, capa 2D en vivo: primitivas "through" sobre el target compartido con ge_vk.c.
// Las posiciones ya son pixeles de la pantalla 480x272 y las UV son texeles. El bloque de
// constantes y el formato de vertice son los de ge_vk.c (mismo pipeline layout).
layout(location=0) in vec4 a_pos;
layout(location=1) in vec2 a_uv;
layout(location=2) in vec4 a_col;
layout(push_constant) uniform PC {
    vec4 xf; vec4 zw;   // zw.z: margen de panoramico, zw.w: medio ancho del cuadro
    vec4 ts;            // xy: tamano de la textura
    ivec4 tm;           // textura, funcion, alfa de textura, plano
    ivec4 at; vec4 env2; uvec4 dither;
} pc;
layout(location=0) out vec4 v_col;
layout(location=1) flat out vec4 v_flat;
layout(location=2) out vec2 v_uv;
void main() {
    gl_Position = vec4((a_pos.x + pc.zw.z) / pc.zw.w - 1.0, a_pos.y / 136.0 - 1.0, a_pos.z / 65535.0, 1.0);
    v_col = a_col; v_flat = a_col; v_uv = a_uv / pc.ts.xy;
}
