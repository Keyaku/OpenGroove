/* repeat.h — the menus' hold-repeat, one implementation for every screen that moves a cursor with the pad (`0x800a18e4`, the
 * select's cursor; the main menu's and the option pages' are the same counters): a direction fires on its press, then after
 * BUST_REPEAT_FIRST ticks held, then every BUST_REPEAT_NEXT (the original's are 20 and 10). */
#ifndef BUST_GAME_REPEAT_H
#define BUST_GAME_REPEAT_H

#include "../util/bust_a_groove.h"

enum {
	BUST_REPEAT_FIRST = 18,   /* ticks held before the first repeat (0.36 s at 50 Hz) */
	BUST_REPEAT_NEXT = 9,     /* ticks between the following ones (0.18 s) */
};

typedef struct { u8 timer; bool fast; } bust_repeat;
typedef struct { bust_repeat dir[4]; } bust_dir_repeat;   /* up, down, left, right */

/* One game tick of one direction: true when it fires (its press, or a repeat). */
bool bust_repeat_step(bust_repeat *r, bool pressed, bool held);

/* One game tick of the four directions (BUST_PAD_UP / DOWN / LEFT / RIGHT): `pressed` the tick's presses, `held` the buttons
 * held now. Returns the directions that fire, presses included. */
u32 bust_dir_repeat_step(bust_dir_repeat *r, u32 pressed, u32 held);

#endif
