/* Sistema de mandos nativo de PS2 en PES 2011 PSP (ULUS10553).
 *
 * El EBOOT de PSP conserva el módulo de mando de PS2: los 8 puertos de 88 bytes
 * en 0x08B09CE4, el procesado 0x08821B8C (= PS2 0x00150240) y la tabla de
 * repetición 0x08AA9B04 (= PS2 0x003FEA20). Lo que cambia en PSP es el
 * adaptador 0x08A3891C, que convierte SceCtrlData (12 botones, un stick) en el
 * paquete PS2 y, además, genera L2/R2 desde los extremos del nub izquierdo.
 *
 * Este archivo lo sustituye por la entrada nativa de PS2:
 *   - 16 botones (con L2/R2 y L3/R3) en el mapa del DualShock 2;
 *   - dos sticks (izquierdo y derecho);
 *   - presiones 0/255 para los botones digitales (como una pulsación completa).
 * El paquete de 20 bytes que se deja en el scratch (a2) tiene el mismo formato
 * que el original: +0 estado (0 conectado), +1 tipo 0x73 (DualShock 2),
 * +2..3 botones activos a bajo, +4..5 stick derecho, +6..7 stick izquierdo,
 * +8..19 presiones a 0xFF (0x088220EC calcula las 8 primeras según los botones
 * y deja las 4 últimas, L1/R1/L2/R2, a 0xFF).
 *
 * El procesado 0x08821B8C es el de PS2 salvo dos umbrales que en PSP se
 * cambiaron para el nub de PSP: zona muerta 65 -> 38 y bit analógico activo
 * >=129 -> >96 (0x60). Los hooks de sitio 0x08821C34/5C/80/A4 y 0x08821F14
 * aplican los de PS2 sin tocar el código recompilado.
 *
 * A 60 Hz nativos (mode60.c) el módulo se procesa una vez por vblank, como
 * PS2: la repetición 14/4 cuadros (233/67 ms) y los flancos coinciden. */
#include "ps2pad.h"
#include <psprecomp/cpu.h>
#include <psprecomp/hle.h>
#include <psprecomp/mem.h>
#include <stdio.h>

#define PSP_PAD_READ_FN  0x08A3891Cu

/* Generados con tools/hooks.txt: 08A3891C ps2_pad_read. */
void (*psp_hook_ps2_pad_read)(void);
/* Sitios de los cuatro slti del umbral de zona muerta (0x08821C34/5C/80/A4). */
void (*psp_site_pad_deadzone)(void);
/* Sitio del slti del umbral del bit analógico (0x08821F14). */
void (*psp_site_pad_axis_active)(void);

static int g_ps2pad_logged;

static void ps2_pad_read_hook(void) {
    const uint32_t out = psp_cpu.r[PSP_REG_A2];
    uint16_t buttons = 0;
    uint8_t lx = 128, ly = 128, rx = 128, ry = 128;
    psp_ctrl_get_ps2(&buttons, &lx, &ly, &rx, &ry);

    /* El original hace memset(s3, 0xFF, 32) antes de rellenar 0..7. */
    for (uint32_t i = 0; i < 32; i++) psp_write8(out + i, 0xFF);
    psp_write8(out + 0, 0);                       /* conectado */
    psp_write8(out + 1, 0x73);                    /* DualShock 2 */
    psp_write16(out + 2, (uint16_t)~buttons);     /* activo a bajo */
    psp_write8(out + 4, rx);
    psp_write8(out + 5, ry);
    psp_write8(out + 6, lx);
    psp_write8(out + 7, ly);
    psp_cpu.r[PSP_REG_V0] = 1;                    /* sceCtrlReadBufferPositive: 1 leído */

    if (!g_ps2pad_logged) {
        fprintf(stderr, "[mando] entrada PS2 nativa activa (L2/R2, L3/R3 y stick derecho)\n");
        g_ps2pad_logged = 1;
    }
}

/* Antes de slti at,v1,65: el procesado PSP descarta |eje| < 65; PS2 descarta < 38. */
static void pad_deadzone_hook(void) {
    const uint32_t v = psp_cpu.r[PSP_REG_V1];
    if ((int32_t)v >= 38 && v < 65) psp_cpu.r[PSP_REG_V1] = 65;
}

/* Antes de slti at,v1,129: el bit analógico se marca si la presión >= 129 en PSP;
 * en PS2 (0x00150240) se marca si el byte es > 0x60 (>= 97). */
static void pad_axis_active_hook(void) {
    const uint32_t v = psp_cpu.r[PSP_REG_V1];
    if (v >= 97 && v < 129) psp_cpu.r[PSP_REG_V1] = 129;
}

void pes11_ps2pad_enable(void) {
    psp_hook_ps2_pad_read = ps2_pad_read_hook;
    psp_site_pad_deadzone = pad_deadzone_hook;
    psp_site_pad_axis_active = pad_axis_active_hook;
    (void)PSP_PAD_READ_FN;
}
