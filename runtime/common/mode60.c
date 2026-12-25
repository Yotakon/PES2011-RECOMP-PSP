/* Modo 60 Hz nativo de PES 2011 PSP (ULUS10553), tomado de cómo lo implementa PES 2011 PS2.
 *
 * PS2, SLUS_219.42:
 *   - 0x0026E5B0 guarda el modo y llama a 0x0026E4A0 con (modo == 1): el modo 0 es 60 Hz.
 *   - 0x0026E4A0 escribe 60 en 0x005D03B0, 60/Hz=1.0 en el factor global, 256*Hz/60=256
 *     en 0x005D01AC y las constantes de física.
 * PSP original:
 *   - 0x088FD954 es el mismo selector, pero llama a 0x088FD868 con modo 2 (30 Hz) salvo
 *     que el modo sea 1 (50 Hz). Por eso el partido corre a 30 Hz.
 *   - 0x08810D48 es el limitador que espera un segundo vblank en partido.
 *   - 0x08AA92B4 es la tabla de pasos por segundo (30 para el modo normal, 25 para 50 Hz).
 *     En PS2 la tabla equivalente (0x003FD838, leída por 0x001BFD30 y 0x001F6B50) es
 *     {60, 50}; la PSP usa la mitad porque su partido corre a 30 Hz.
 * Esta versión conserva la lógica del juego y cambia solo esas decisiones:
 *   - engancha 0x088FD868 y traduce la petición de 30 Hz (modo 2) al modo 0 de 60 Hz;
 *   - en el site hook de 0x08810D44 pone $v1 = $v0 antes del addiu $v1,$v1,1; el
 *     resultado ($v1 = $v0+1) hace que 0x08810D48 salte la espera;
 *   - deja 0x08AA92B4 como en PS2: {60, 50} (60 pasos/s en el modo normal y 50 en el de
 *     50 Hz), para que el reloj y la duración de las partes se calculen con 60 pasos/s.
 *
 * Mando: el PS2 actualiza el mando una vez por pasada del bucle principal
 * (0x0014FA70 -> 0x00150150 -> 8 puertos -> 0x00150240); la tabla de repetición
 * de la PSP (0x08AA9B04) es la misma que la de PS2 (0x003FEA20), con (14,4)
 * cuadros en su perfil 1. Al correr el bucle a 60 Hz, el mando se lee una vez
 * por cuadro (16,7 ms) como en PS2; no se añade retardo ni se duplica el paso. */
#include "mode60.h"
#include <psprecomp/cpu.h>
#include <psprecomp/mem.h>
#include <stdio.h>

#define PSP_FRAME_RATE_FN 0x088FD868u
#define PSP_STEP_TABLE    0x08AA92B4u   /* {30, 25} PSP -> {60, 50} PS2: pasos de lógica por segundo */

/* Generados por allegrexrecomp con tools/hooks.txt. */
extern void psp_orig_frame_rate60(void);
void (*psp_hook_frame_rate60)(void);
void (*psp_site_limiter_skip)(void);

/* Lo usan algunas lecturas con desplazamiento escalado del generador (ALLEGREX_MEM_SCALE). */
int pes11_match_at_60;

static int g_rate_logged;
static int g_limiter_logged;

static void frame_rate60_hook(void) {
    const uint32_t requested = psp_cpu.r[PSP_REG_A0];
    if (requested == 2) {
        psp_cpu.r[PSP_REG_A0] = 0;             /* PS2: modo 0 = 60 Hz */
    }
    if (!g_rate_logged) {
        fprintf(stderr, "[60fps] reloj nativo: modo %u -> modo %u\n",
                (unsigned)requested, (unsigned)psp_cpu.r[PSP_REG_A0]);
        g_rate_logged = 1;
    }
    psp_orig_frame_rate60();
}

static void limiter_skip_hook(void) {
    /* Sitio 0x08810D44, antes de addiu $v1,$v1,1. Con $v1=$v0, el addiu deja
     * $v1=$v0+1 != $v0: el bne de 0x08810D48 salta a 0x08810D60 y no espera el
     * segundo vblank. */
    psp_cpu.r[PSP_REG_V1] = psp_cpu.r[PSP_REG_V0];
    if (!g_limiter_logged) {
        fprintf(stderr, "[60fps] limitador de 30 Hz desactivado\n");
        g_limiter_logged = 1;
    }
}

void pes11_mode60_enable(void) {
    const uint8_t old0 = psp_read8(PSP_STEP_TABLE), old1 = psp_read8(PSP_STEP_TABLE + 1);
    if (old0 == 30) psp_write8(PSP_STEP_TABLE, 60);
    if (old1 == 25) psp_write8(PSP_STEP_TABLE + 1, 50);
    const uint8_t now0 = psp_read8(PSP_STEP_TABLE), now1 = psp_read8(PSP_STEP_TABLE + 1);
    if (now0 != 60 || now1 != 50) {
        fprintf(stderr, "[60fps] tabla 0x%08X inesperada: {%u, %u} (se esperaba {30, 25} o {60, 50})\n",
                PSP_STEP_TABLE, (unsigned)now0, (unsigned)now1);
    }
    pes11_match_at_60 = 1;
    psp_hook_frame_rate60 = frame_rate60_hook;
    psp_site_limiter_skip = limiter_skip_hook;
    fprintf(stderr, "[60fps] modo nativo activo (60 pasos/s, sin doble paso)\n");
}
