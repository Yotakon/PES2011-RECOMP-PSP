#pragma once

/* Modo 60 Hz nativo (ULUS10553). Activa el modo 0 de 60 Hz del propio juego PSP,
 * el mismo que usa PES 2011 PS2 con su selector (PS2 0x0026E5B0 -> 0x0026E4A0 modo 0):
 * un paso de lógica y una lectura de mando por vblank, sin doble paso. */
void pes11_mode60_set(int on);
int pes11_mode60_enabled(void);
