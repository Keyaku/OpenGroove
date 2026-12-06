/* logos.h — the publisher logos before the opening movie (modes 1/2, ADVER.DBI `0x800a2de0` / `0x800a2c88`).
 *
 * Five logos from DFS1/M_LOGO.BPE, each a pair of 256 x 256 halves (the left at x 0,
 * the right at x 0x100). Per logo: 50 ticks of fade in, one tick, 50 ticks held, 50 ticks of fade out; Start on
 * either port skips all of them. See .claude/docs/decomp/overlay_adver.md and decomp/overlay_adver_flow.c.
 */
#ifndef BUST_GAME_LOGOS_H
#define BUST_GAME_LOGOS_H

#include "../util/bust_a_groove.h"
#include "region.h"

/* five logos (ten half-pictures in M_LOGO.BPE) on PAL and NTSC-U, four on the Japanese disc (eight entries) */
#define BUST_LOGO_COUNT ((int)bust_edition_get()->logos)
#define BUST_LOGO_FADE_TICKS BUST_BY_REGION(50, 60)   /* each stage's length: 0x31 / 0x3b + 1 (adver_logo_step) */

typedef struct {
	int index;     /* the logo now shown (mode_substate); BUST_LOGO_COUNT when finished */
	int stage;     /* 0 fade in, 1 one tick, 2 hold, 3 fade out */
	int step;
} bust_logos;

void bust_logos_init(bust_logos *l);
/* One tick (adver_logo_step); `start` is the Start edge of either port. */
void bust_logos_tick(bust_logos *l, bool start);
bool bust_logos_done(bust_logos const *l);
/* The fade: the grey of the full-screen subtractive tile drawn over the logo (0x800377f8 with mode 2, ABR 2:
 * 0x800a2ed0 fading in, 0x800a2fa0 fading out), 0 the picture as it is, 255 black; the halves themselves keep colour 128. */
int bust_logos_fade(bust_logos const *l);

#endif
