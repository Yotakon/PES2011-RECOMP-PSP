/* Carga del EBOOT descifrado y arranque del juego, común a escritorio y Android. */
#ifndef PES2011_BOOT_H
#define PES2011_BOOT_H
#include <stddef.h>

/* Carga el ELF, inicializa firmware, overlays y GE. `root` es la carpeta de partidas. 0 = bien. */
int pes2011_boot(const unsigned char *elf, size_t size, const char *root);
/* Ejecuta el juego; vuelve cuando no queda ningún hilo. */
void pes2011_run(void);

/* Ritmo de presentación del anfitrión (ver boot.c). */
int  pes2011_present_due(void);
void pes2011_present_done(void);
#endif
