/* PES11PORT — sceMpeg (PSMF player library). See mpeg.c. */
#ifndef PES11_MPEG_H
#define PES11_MPEG_H

#include <stdio.h>

/* Register the sceMpeg firmware calls. Call once, after psp_hle_init(). */
void pes11_mpeg_init(void);
void pes11_mpeg_report(FILE *out);
#include <stdint.h>
uint64_t pes11_mpeg_frames(void);   /* fotogramas de video entregados */

#endif
