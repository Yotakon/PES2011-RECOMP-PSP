/* Cámara de PS2. PES 2011 de PSP proyecta la escena 3D sobre una pantalla de cámara de 480x272 y la de
 * PS2 sobre una de 384 de alto (misma focal, ojo y objetivo), así que la PSP la ve 384/272 veces más
 * cerca. Se cambia esa resolución solo mientras el juego rehace sus matrices de proyección. */
#include "camera.h"
#include <psprecomp/mem.h>
#include <stdatomic.h>
#include <string.h>

#define SCENE    0x08B0A9FCu   /* 9 partido, 15 entrenamiento, 17 estado de partido */
#define SCREEN_W 0x08B01F54u   /* pantalla de cámara que lee la función de proyección */
#define SCREEN_H 0x08B01F58u
#define PIXEL_PROJ     0x08B02000u   /* proyección en píxeles de pantalla (indicador, nombres) */
#define PIXEL_VIEWPROJ 0x08B02100u   /* vista x proyección en píxeles */
#define PSP_H 272u
#define PS2_H 384u

extern void psp_orig_projection_update(void);
static void camera_update(void);
void (*psp_hook_projection_update)(void) = camera_update;
static int g_ps2 = 1;
static atomic_int g_wide = 480;

void pes_camera_set_ps2(int on) { g_ps2 = on; }
void pes_camera_set_wide(int width) {
    width = width < 480 ? 480 : width > 1024 ? 1024 : width & ~1;
    atomic_store(&g_wide, width);
}

static float rd_f(uint32_t a) { const uint32_t u = psp_read32(a); float f; memcpy(&f, &u, 4); return f; }
static void wr_f(uint32_t a, float f) { uint32_t u; memcpy(&u, &f, 4); psp_write32(a, u); }

/* Columna c (0: x, 1: y) de una matriz en píxeles: la parte que depende de la focal se escala por k;
 * el centro (2048) queda donde estaba. */
static void scale_column(uint32_t m, int c, float k) {
    for (int r = 0; r < 4; r++) {
        const uint32_t row = m + 16u * (uint32_t)r, a = row + 4u * (uint32_t)c;
        wr_f(a, k * rd_f(a) + (1.0f - k) * 2048.0f * rd_f(row + 12u));
    }
}

static void camera_update(void) {
    const uint32_t scene = psp_read32(SCENE);
    const uint32_t w = psp_read32(SCREEN_W), h = psp_read32(SCREEN_H);
    const int wide = atomic_load(&g_wide);
    const int match = scene == 9 || scene == 15 || scene == 17;
    const int ps2 = g_ps2 && match;
    const int widescreen = wide > 480 && match;
    if ((!ps2 && !widescreen) || w != 480 || h != 272) {
        psp_orig_projection_update();
        return;
    }
    /* La cámara recibe el alto de PS2 (384) o el de PSP (272) y el ancho que le toca por la
     * forma del cuadro; el resto de pantallas (menús, 2D) sigue en 480x272. */
    const uint32_t cam_h = ps2 ? PS2_H : PSP_H;
    const uint32_t cam_w = ps2 ? (((uint32_t)(PS2_H * (uint32_t)wide) + PSP_H / 2u) / PSP_H) & ~1u
                               : (uint32_t)wide;
    psp_write32(SCREEN_W, cam_w);
    psp_write32(SCREEN_H, cam_h);
    psp_orig_projection_update();
    psp_write32(SCREEN_W, w);
    psp_write32(SCREEN_H, h);
    /* Las matrices de proyección en píxeles del juego (indicador, nombres) usan la focal; el
     * rasterizador ya ensancha el viewport, así que solo se ajusta el alto efectivo. */
    const float k = (float)PSP_H / (float)cam_h;
    if (k == 1.0f) return;
    for (int i = 0; i < 2; i++) {
        const uint32_t m = i ? PIXEL_VIEWPROJ : PIXEL_PROJ;
        scale_column(m, 0, k);
        scale_column(m, 1, k);
    }
}
