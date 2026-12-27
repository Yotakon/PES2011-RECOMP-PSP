/* P11VK — motor gráfico propio (docs/motor-3d.md).
 *
 * Núcleo Vulkan 1.1 independiente del GE y del juego: dispositivo, target de color/
 * profundidad, mallas p11m, materiales/texturas, pipeline y lectura de píxeles.
 * El primer hito es render_test: un p11m real a PPM sin ventana.
 */
#ifndef PES11_RENDER_H
#define PES11_RENDER_H

#include <stddef.h>
#include <stdint.h>

typedef struct render_engine render_engine;
typedef struct render_mesh render_mesh;
typedef struct render_texture render_texture;

/* Crea el motor con un target offscreen de width x height. PES11_VK_LIB fuerza el cargador
 * Vulkan (p. ej. /system/lib64/libvulkan.so en Termux). */
render_engine *render_engine_create(int width, int height, char *err, size_t errlen);
/* Android: crea el motor con swapchain sobre un ANativeWindow* y permite presentar. */
render_engine *render_engine_create_window(void *native_window, int width, int height, char *err, size_t errlen);
void render_engine_destroy(render_engine *e);
/* Copia el último frame al swapchain y lo presenta (solo con create_window). */
int render_engine_present(render_engine *e, char *err, size_t errlen);

/* Carga un p11m suelto o una entrada type=2 (modelo) de un p11p v1. entry_id < 0: primera. */
render_mesh *render_mesh_load(render_engine *e, const char *path, long entry_id, char *err, size_t errlen);

/* Pieza hija (cara, pelo, ...) que se monta en un hueso del cuerpo al cargarlo: sus vertices
 * (vfmt 2 del p11m) pasan a mundo bind por W(hueso) * (scale*v + offset) y quedan con peso
 * total en ese hueso, igual que montar_jugador_ps2.py. */
typedef struct {
    const char *path;       /* .p11m/.p11p de la pieza */
    long entry_id;          /* -1: primera malla del pack */
    uint32_t bone;          /* hueso del cuerpo (caras/pelo PS2: 16) */
    float scale;            /* 1.0 */
    float offset[3];        /* 0,0,0 */
} render_mount;

/* Carga un cuerpo (vfmt 1 con SKEL) y le monta las piezas en sus huesos antes de subir la malla. */
render_mesh *render_mesh_load_mounted(render_engine *e, const char *body_path, long body_entry,
                                      const render_mount *parts, uint32_t nparts,
                                      char *err, size_t errlen);
void render_mesh_destroy(render_engine *e, render_mesh *m);
void render_mesh_bounds(const render_mesh *m, float lo[3], float hi[3]);

/* Animaciones ANIM v2 (pistas PS2 originales): carga un .p11m de animacion y aplica
 * un clip en un tiempo (segundos) escribiendo las matrices de skin en la malla.
 * La convencion PS2 (raiz q0*FLIP, posicion (x,-y,z)) se aplica aqui, en el runtime. */
uint32_t render_mesh_anim_count(const render_mesh *m);
const char *render_mesh_anim_name(const render_mesh *m, uint32_t index);
int render_mesh_load_animation(render_mesh *m, const char *path, char *err, size_t errlen);
int render_mesh_pose_animation(render_mesh *m, uint32_t clip, float time, char *err, size_t errlen);

/* Fisica de camiseta y pantaloneta en P11VK (cloth.h), encendida por defecto (se apaga
 * con PES11_NO_CLOTH=1 o PES11_CLOTH=0): al cargar un cuerpo vfmt 1 con SKEL se
 * subdividen en memoria las secciones de kit nodo 0x68/0x0 cat 0; los assets no se tocan.
 * render_mesh_cloth_step avanza la simulacion con las matrices de piel
 * actuales (las de render_mesh_pose_animation) al vblank dado (60 Hz) y actualiza el
 * buffer de vertices. Devuelve 1 si simulo. */
int render_mesh_has_cloth(const render_mesh *m);
int render_mesh_cloth_step(render_mesh *m, uint64_t vblank);
uint32_t render_mesh_cloth_nodes(const render_mesh *m);
const float *render_mesh_cloth_q(const render_mesh *m);     /* desplazamiento mundo por nodo */
const float *render_mesh_cloth_wt(const render_mesh *m);    /* peso de tela por nodo */
float render_mesh_cloth_unit(const render_mesh *m);         /* unidades de modelo por metro */

/* Dibuja la malla en el target con la matriz MVP column-major y una luz direccional. */
int render_frame(render_engine *e, const render_mesh *m, const float mvp[16],
                 const float light_dir[3], float light_strength, char *err, size_t errlen);

/* Escena mínima: varias mallas con su matriz de modelo (column-major) y una vista-proyección. */
typedef struct {
    const render_mesh *mesh;
    float model[16];                 /* column-major; identidad si no se cambia */
} render_instance;

int render_frame_scene(render_engine *e, const render_instance *inst, uint32_t count,
                       const float view_proj[16], const float light_dir[3], float light_strength,
                       char *err, size_t errlen);

/* Capa 2D propia: texturas RGBA8 y quads en píxeles con origen arriba-izquierda. Se dibujan
 * encima de la escena 3D dentro del mismo render pass. */
render_texture *render_texture_create(render_engine *e, const uint8_t *rgba, int w, int h,
                                      char *err, size_t errlen);
void render_texture_destroy(render_engine *e, render_texture *t);
typedef struct {
    const render_texture *tex;       /* NULL = blanca 1x1 */
    float x, y, w, h;                /* píxeles, origen arriba-izquierda */
    float u0, v0, u1, v1;
    float color[4];                  /* RGBA 0..1 */
} render_quad;

int render_frame_scene_quads(render_engine *e, const render_instance *inst, uint32_t count,
                             const float view_proj[16], const float light_dir[3], float light_strength,
                             const render_quad *quads, uint32_t nquads, char *err, size_t errlen);
int render_frame_2d(render_engine *e, const render_quad *quads, uint32_t nquads,
                    char *err, size_t errlen);

/* Lectura de píxeles a CPU: por defecto sí (capturas/CI); en tiempo real se puede apagar
 * para no copiar el target cada cuadro (el present usa la imagen del target directamente). */
void render_engine_set_readback(render_engine *e, int on);
/* Color de fondo del render (por defecto 0.07, 0.09, 0.13, 1.0). */
void render_engine_set_clear_color(render_engine *e, float r, float g, float b, float a);
/* Dither + cuantizacion 5551 del GE (fb_fmt 1) en el shader de malla.
 * rows[4] = registros C_DITHER0..3; opaque_only=1 solo con alfa > 254.5/255;
 * scale = escala interna del target (1 en 480x272); flip_y=1 indexa la matriz por
 * fila invertida (target volcado en vertical, como el PPM de render_test);
 * flip_y=0 usa gl_FragCoord.y directo (target compartido con el GE). enable=0 lo apaga. */
void render_engine_set_ge_dither(render_engine *e, int enable, const uint32_t rows[4],
                                 int opaque_only, int flip_y, int scale);
const uint8_t *render_engine_pixels(const render_engine *e, int *w, int *h);
int render_engine_save_ppm(const render_engine *e, const char *path, char *err, size_t errlen);
uint64_t render_engine_draw_calls(const render_engine *e);

#endif
