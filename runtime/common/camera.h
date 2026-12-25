#pragma once
/* 1 (por defecto): cámara de PS2 en partido y entrenamiento. 0: la de PSP. */
void pes_camera_set_ps2(int on);
/* Ancho del cuadro en píxeles PSP (par, 480..1024). 480: cámara original de PSP; más ancho:
 * en partido y entrenamiento la cámara recibe ese ancho para abrir el campo a los lados. */
void pes_camera_set_wide(int width);
