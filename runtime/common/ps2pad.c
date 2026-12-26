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
 *   - presiones de 16 botones por puerto (0..255; por defecto 255 al pulsar).
 * El paquete de 32 bytes que se deja en el scratch (a2) tiene el mismo formato
 * que el original: +0 estado (0 conectado), +1 tipo 0x73 (DualShock 2),
 * +2..3 botones activos a bajo, +4..5 stick derecho, +6..7 stick izquierdo,
 * +8..19 presiones (0x088220EC calcula las 8 primeras según los bits digitales
 * y conserva las presiones de L1/R1/L2/R2 en +16..19).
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

/* Tabla de expansión de los 28 bits de entrada de game.ovl (0x09298F98).
 * En PSP el bit 8 (0x100) sale de SELECT (bit 0 del mando) y el bit 25 de L1;
 * en PS2 (game.ovl 0x00D11870) el bit 8 sale de L2 (bit 8), el 25 de R2 y los
 * alias 20..23 son los botones de acción girados. Se deja la de PS2 para que
 * L2 y los combos de estrategia/ataque-defensa respondan como en PS2 2011. */
static const uint32_t k_ps2_action_table[28] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15,
    12, 13, 14, 15, 13, 14, 15, 12, 11, 9, 14, 12
};

/* Generados con tools/hooks_ovl/game.ovl.txt (recompilación de game.ovl). */
extern void psp_orig_ps2_snapshot(void);
void (*psp_hook_ps2_snapshot)(void);
void (*psp_site_ps2_no_r1_convert)(void);

static void ps2_snapshot_hook(void) {
    for (unsigned i = 0; i < 28; i++) {
        const uint32_t a = 0x09298F98u + i * 4u;
        if (psp_read32(a) != k_ps2_action_table[i]) psp_write32(a, k_ps2_action_table[i]);
    }
    psp_orig_ps2_snapshot();
}

/* El bloque 0x08FA5B0C..0x08FA5BE4 de PSP (dentro de 0x08FA5830) convierte
 * dos pulsaciones de R1 en 16 pasos en un bit R2 (0x200), para emular R2 sin
 * gatillo. En PS2 0xA119E0 no existe: R1 sigue siendo R1 y el contador +0x50
 * del estado de jugador (PSP 0x90B7B78) sube con cada pulsación (hasta 3).
 * Forzar $t0=0 en el bucle 0x08FA5B24 hace que sólo cuente el cuadro actual
 * (nunca llega a 2) y deja intacto el resto de la función. */
static void ps2_no_r1_convert_hook(void) {
    psp_cpu.r[PSP_REG_T0] = 0;
}

/* 0x08A3891C recibe (a0=s1, a1=s2) con s4=(s1<<2)|s2 ya mapeado por
 * 0x088220EC; la tabla 0x8AA9B1C relaciona el puerto lógico 0..7 con s4:
 * {0,4,1,2,3,5,6,7}. La inversa devuelve el puerto lógico. */
static const uint8_t k_phys_to_logical[8] = { 0, 2, 3, 4, 1, 5, 6, 7 };

static void ps2_pad_read_hook(void) {
    const uint32_t out = psp_cpu.r[PSP_REG_A2];
    const uint32_t phys = ((psp_cpu.r[PSP_REG_A0] & 3u) << 2) | (psp_cpu.r[PSP_REG_A1] & 3u);
    const uint32_t port = phys < 8 ? k_phys_to_logical[phys] : 0;
    uint16_t buttons = 0;
    uint8_t lx = 128, ly = 128, rx = 128, ry = 128, press[16];
    psp_ctrl_get_ps2_port((int)port, &buttons, &lx, &ly, &rx, &ry, press);

    /* El original hace memset(s3, 0xFF, 32) antes de rellenar 0..7. */
    for (uint32_t i = 0; i < 32; i++) psp_write8(out + i, 0xFF);
    psp_write8(out + 0, 0);                       /* conectado */
    psp_write8(out + 1, 0x73);                    /* DualShock 2 */
    psp_write16(out + 2, (uint16_t)~buttons);     /* activo a bajo */
    psp_write8(out + 4, rx);
    psp_write8(out + 5, ry);
    psp_write8(out + 6, lx);
    psp_write8(out + 7, ly);
    /* 0x088220EC conserva sólo las presiones de L1/R1/L2/R2 (bytes 16..19);
     * las otras ocho las sintetiza de los bits digitales. Orden del paquete:
     * +16 L1 (bit 10), +17 R1 (bit 11), +18 L2 (bit 8), +19 R2 (bit 9). */
    psp_write8(out + 16, (buttons & 0x400u) ? 255 : 0);          /* L1 digital */
    psp_write8(out + 17, (buttons & 0x800u) ? 255 : 0);          /* R1 digital */
    psp_write8(out + 18, (buttons & 0x100u) ? press[8] : 0);     /* L2 analógico opcional */
    psp_write8(out + 19, (buttons & 0x200u) ? press[9] : 0);     /* R2 analógico opcional */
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
    psp_hook_ps2_snapshot = ps2_snapshot_hook;
    psp_site_ps2_no_r1_convert = ps2_no_r1_convert_hook;
    (void)PSP_PAD_READ_FN;
}
