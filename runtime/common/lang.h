/* PES11PORT — the language of the port's own screens (the pre-game menu, the Controls page, the
 * touch controls' editor, the ISO's messages): the phone's or the computer's, English unless it
 * is Spanish. The game's own text is the game's (its language screen at the first start).
 *
 *   L("Play", "Jugar")   the string for the current language; both are literals
 *   PES11_LANG=en|es      forces it (any host) */
#ifndef PES11_LANG_H
#define PES11_LANG_H

enum { PES11_LANG_EN, PES11_LANG_ES, PES11_LANG_COUNT };

extern int pes11_lang;

static inline const char *L(const char *en, const char *es) { return pes11_lang == PES11_LANG_ES ? es : en; }

#endif
