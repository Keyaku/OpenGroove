/* intro_math.h — the arithmetic the front end's intros share (menu_intro.c, vs_intro.c, select_intro.c), as their overlays
 * compute it. */
#ifndef BUST_GAME_INTRO_MATH_H
#define BUST_GAME_INTRO_MATH_H

#include "../util/bust_a_groove.h"

/* The shift-by-12 fixed point the overlays use everywhere (arithmetic: the values go negative). */
static inline s16 bust_fx12(s32 v) { return (s16)(v >> 12); }

/* A drift direction from a random value (0 .. 0x7fff): one of the four diagonals, 0x200 + k * 0x400 in 4096ths of a turn. */
static inline s16 bust_intro_dir(s32 r) { return (s16)((r >> 13) * 0x400 + 0x200); }

#endif
