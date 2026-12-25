/* Cámara de PS2. PES 2011 de PSP proyecta la escena 3D sobre una pantalla de cámara de 480x272 y la de
 * PS2 sobre una de 384 de alto (misma focal, ojo y objetivo), así que la PSP la ve 384/272 veces más
 * cerca. Se cambia esa resolución solo mientras el juego rehace sus matrices de proyección. */
#include "camera.h"
#include <psprecomp/mem.h>
#include <string.h>

#define SCENE    0x08B0A9FCu   /* 9 partido, 15 entrenamiento, 17 estado de partido */
#define SCREEN_W 0x08B01F54u   /* pantalla de cámara que lee la función de proyección */
#define SCREEN_H 0x08B01F58u
#define PIXEL_PROJ     0x08B02000u   /* proyección en píxeles de pantalla (indicador, nombres) */
#define PIXEL_VIEWPROJ 0x08B02100u   /* vista x proyección en píxeles */
#define PS2_H 384u
#define PS2_W 678u                   /* 384 * 480 / 272 */

extern void psp_orig_projection_update(void);
static void camera_ps2(void);
void (*psp_hook_projection_update)(void) = camera_ps2;
static int g_ps2 = 1;

void pes_camera_set_ps2(int on) { g_ps2 = on; }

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

static void camera_ps2(void) {
    const uint32_t scene = psp_read32(SCENE);
    const uint32_t w = psp_read32(SCREEN_W), h = psp_read32(SCREEN_H);
    if (!g_ps2 || (scene != 9 && scene != 15 && scene != 17) || w != 480 || h != 272) {
        psp_orig_projection_update();
        return;
    }
    psp_write32(SCREEN_W, PS2_W);
    psp_write32(SCREEN_H, PS2_H);
    psp_orig_projection_update();
    psp_write32(SCREEN_W, w);
    psp_write32(SCREEN_H, h);
    for (int i = 0; i < 2; i++) {
        const uint32_t m = i ? PIXEL_VIEWPROJ : PIXEL_PROJ;
        scale_column(m, 0, 480.0f / (float)PS2_W);
        scale_column(m, 1, 272.0f / (float)PS2_H);
    }
}
