/* PES11PORT — the PSP's on-screen keyboard (sceUtilityOsk*), answered by the
 * host. See osk.c. */
#ifndef PES11_OSK_H
#define PES11_OSK_H

#include <stdint.h>

/* Register sceUtilityOsk*, replacing the toolkit's. Call after psp_hle_init(). */
void pes11_osk_init(void);

/* Set by a host that can ask the player (Android): show a text prompt titled
 * `title` holding `initial`, at most `max_chars` long. Called from a game
 * thread; it must not block. The answer comes back through pes11_osk_answer.
 * Left NULL, the keyboard "types" PES11_OSK_TEXT at once. */
extern void (*pes11_osk_show)(const char *title, const char *initial, int max_chars);

/* From any thread: the player's answer (ok = 0: cancelled), UTF-16. */
void pes11_osk_answer(int ok, const uint16_t *text, int len);

#endif
