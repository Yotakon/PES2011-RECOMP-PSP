/* PES11PORT — sceAudio output channels. See audio.c. */
#ifndef PES11_AUDIO_H
#define PES11_AUDIO_H

#include <stdint.h>
#include <stdio.h>

/* Take over the sceAudio calls. Call once, after psp_hle_init(). */
void pes11_audio_init(void);

/* A host with an audio device: enable the sink, then call pes11_audio_pull
 * from the device's callback for `frames` stereo 16-bit frames at 44.1 kHz. */
void pes11_audio_set_sink(int active);
void pes11_audio_flush(void);
unsigned pes11_audio_underruns(void);
/* Keep a deeper cushion for a few seconds after a load, a slow frame or a hitch. */
void pes11_audio_boost(int seconds);
void pes11_audio_pull(int16_t *out, int frames);
#endif
