/* PES11PORT — ATRAC3 / ATRAC3plus frame decoder. See at3.c. */
#ifndef PES11_AT3_H
#define PES11_AT3_H

#include <stdint.h>

typedef struct pes11_at3 pes11_at3;

/* `plus` selects ATRAC3plus; `extra` is the codec data after WAVEFORMATEX
 * (needed for plain ATRAC3 only). NULL if the decoder is unavailable. */
pes11_at3 *pes11_at3_open(int plus, int channels, int sample_rate, int frame_bytes,
                        const uint8_t *extra, int extra_len);
void pes11_at3_close(pes11_at3 *d);

/* Decode one frame to interleaved stereo. Returns the samples written
 * (per channel), 0 when the frame produced none. */
int pes11_at3_decode(pes11_at3 *d, const uint8_t *frame, int len, int16_t *out, int max_samples);
void pes11_at3_flush(pes11_at3 *d);


#endif
