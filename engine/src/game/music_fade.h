/* music_fade.h — the XA driver's volume ramp (decomp g_8003ca3c_start_music.c,
 * xa_music_fade_start 0x8003cc0c and the fade half of xa_music_tick 0x8003cc30).
 *
 * A fade runs `total` ticks. Each tick the remaining count drops by one and the
 * volume is `(left * 0x1000 * base / total) >> 12` (8 bits); when the count was
 * already zero the music halts (the channel is released and the base volume is
 * restored). The tick is the game tick (20 ms).
 */
#ifndef BUST_GAME_MUSIC_FADE_H
#define BUST_GAME_MUSIC_FADE_H

#include "../util/bust_a_groove.h"

typedef struct bust_music_fade {
	u8 total;
	u8 left;
	bool fading;
} bust_music_fade;

typedef enum bust_music_fade_step {
	BUST_FADE_IDLE,    /* not fading: the caller keeps the base volume */
	BUST_FADE_RAMP,    /* *volume is the ramp's level */
	BUST_FADE_HALT     /* the ramp ran out: stop the music, restore the base volume */
} bust_music_fade_step;

void bust_music_fade_start(bust_music_fade *f, u8 frames);
void bust_music_fade_reset(bust_music_fade *f);
/* One game tick. `base` is the song's volume; `*volume` receives the ramp's level on BUST_FADE_RAMP. */
bust_music_fade_step bust_music_fade_tick(bust_music_fade *f, int base, int *volume);

#endif
