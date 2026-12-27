/* PES11PORT — modo High LOD de PES 2011 PSP (ULUS10553), portado del parche de la
 * rama PES2011PSP de PES-PSP (kitserver11/eboot/EBOOT_Ultimate.BIN, generado por
 * tools/patch_camara_pes2011.py --lod).
 *
 * El nivel de detalle de los jugadores lo elige una tabla de 6 punteros en
 * 0x08AD67A0 (seguida del float 0x3D656042); la entrada 0 es el LOD alto. El
 * parche deja las 6 entradas apuntando a la 0 (0x0884F140): todos los jugadores
 * usan siempre la malla y la textura de mayor detalle, sea cual sea la distancia
 * (comprobado en PES-PSP: todos los PRIM de cuerpo piden la piel 256x128).
 * Se aplica en la memoria del EBOOT tras cargarlo y antes de arrancar el juego.
 * Solo afecta al dibujo de los jugadores (no al entorno); por defecto va activo. */
#include "highlod.h"
#include <psprecomp/mem.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>

#define LOD_TABLE 0x08AD67A0u
#define LOD_ALTO  0x0884F140u

/* Valores del ULUS10553_EBOOT.BIN original (md5 c10b048b923d95a5ef9c0b90116cd400). */
static const uint32_t k_lod_orig[6] = {
    0x0884F140u, 0x0884EFD0u, 0x0884EE60u, 0x0884ED0Cu, 0x0884EBC8u, 0x0884EA84u,
};

void pes11_highlod_enable(void) {
    /* La tabla de 0x08AD67A0 son los 6 estados de dibujo de jugador (cuerpo, cara/pelo y
     * accesorios por distancia). Forzar la entrada 0 solo cambia dibujos de jugador: el
     * escenario, estadio, HUD y sprites no usan esta tabla (comprobado con volcados GE
     * de un mismo cuadro: 3991 primitivas de entorno identicas; todas las diferencias
     * son vtypes de jugador 0x1122/0x122/0x*522). Por defecto queda activo para que los
     * jugadores carguen su detalle y accesorios maximos a cualquier distancia;
     * PES11_HIGHLOD=0 lo desactiva (LOD de jugador por distancia original). */
    const char *e = getenv("PES11_HIGHLOD");
    if (e && (*e == '0' || *e == 'n' || *e == 'N')) {
        fprintf(stderr, "[highlod] desactivado: jugadores con LOD original por distancia (PES11_HIGHLOD=0)\n");
        return;
    }
    uint32_t v[6];
    int orig = 1, alto = 1;
    for (int i = 0; i < 6; i++) {
        v[i] = psp_read32(LOD_TABLE + 4u * (uint32_t)i);
        if (v[i] != k_lod_orig[i]) orig = 0;
        if (v[i] != LOD_ALTO) alto = 0;
    }
    if (alto) {
        fprintf(stderr, "[highlod] jugadores: 6/6 estados de 0x%08X al LOD alto (solo jugadores; entorno con LOD original)\n", LOD_TABLE);
        return;
    }
    if (!orig) {
        fprintf(stderr, "[highlod] tabla 0x%08X inesperada: %08X %08X %08X %08X %08X %08X; no se toca\n",
                LOD_TABLE, v[0], v[1], v[2], v[3], v[4], v[5]);
        return;
    }
    for (int i = 1; i < 6; i++) psp_write32(LOD_TABLE + 4u * (uint32_t)i, LOD_ALTO);
    int ok = 1;
    for (int i = 0; i < 6; i++)
        if (psp_read32(LOD_TABLE + 4u * (uint32_t)i) != LOD_ALTO) ok = 0;
    if (ok)
        fprintf(stderr, "[highlod] jugadores: 6/6 estados de 0x%08X al LOD alto (solo jugadores; entorno con LOD original)\n", LOD_TABLE);
    else
        fprintf(stderr, "[highlod] error: la tabla 0x%08X no quedo toda en 0x%08X\n", LOD_TABLE, LOD_ALTO);
}
