/* PES11PORT — red ad hoc propia para instancias de este Recomp en la misma LAN.
 *
 * Formato de cable propio ("P11N1"), sin compatibilidad con PSP/PPSSPP. */
#ifndef PES11_NET_H
#define PES11_NET_H

#include <stdio.h>

/* Registra las funciones de red (sceNet*, sceNetAdhoc*, Matching, Wlan).
 * Llamar una vez después de psp_hle_init(). */
void pes11_net_init(void);
void pes11_net_tick(void);
void pes11_net_report(FILE *out);

#endif
