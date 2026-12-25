/* PES11PORT — sceAtrac3plus (ATRAC3 / ATRAC3plus stream decoder). See atrac.c. */
#ifndef PES11_ATRAC_H
#define PES11_ATRAC_H

#include <stdio.h>

/* Register the sceAtrac firmware calls. Call once, after psp_hle_init(). */
void pes11_atrac_init(void);

#endif
