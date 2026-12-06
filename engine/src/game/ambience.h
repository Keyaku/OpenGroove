/* ambience.h — the crowd's volume fader (decomp c_80022958_fx.c, 0x8002673c..0x800268a8).
 *
 * Two looping sounds (cues 0xc and 0xd on voice slots 0x15 and 0x16, hard left and hard right) play for the
 * whole round. One level (0..255, in practice 0..0x55) is eased between a start and a target over a number of
 * ticks and written to both: (level, 0) to slot 0x15 and (0, level) to slot 0x16.
 */
#ifndef BUST_GAME_AMBIENCE_H
#define BUST_GAME_AMBIENCE_H

#include "../util/bust_a_groove.h"

enum {
	BUST_AMBIENCE_BASE = 7,
	BUST_AMBIENCE_SLOT_L = 0x15,
	BUST_AMBIENCE_SLOT_R = 0x16,
	BUST_AMBIENCE_CUE_L = 0xc,
	BUST_AMBIENCE_CUE_R = 0xd,
};

typedef struct bust_ambience {
	s16 mode;     /* -1 idle, 0 swell (up then down), 1 rise, 2 fall */
	s16 tick, len;
	u8 target, cur, from, floor;
} bust_ambience;

void bust_ambience_init(bust_ambience *a);                                   /* 0x8002673c: level 7, idle */
void bust_ambience_swell(bust_ambience *a, u16 frames, u8 target, u8 floor);  /* 0x800267ec */
void bust_ambience_rise(bust_ambience *a, u16 frames, u8 target);            /* 0x80026828 */
void bust_ambience_fall(bust_ambience *a, u16 frames, u8 target);            /* 0x80026868 */
/* 0x800268a8, one game tick. Returns the level to write to both sounds, or -1 when it did not change. */
int bust_ambience_update(bust_ambience *a);

#endif
