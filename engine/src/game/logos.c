#include "logos.h"

#include "region.h"

void bust_logos_init(bust_logos *const l) { l->index = 0; l->stage = 0; l->step = 0; }

bool bust_logos_done(bust_logos const *const l) { return l->index >= BUST_LOGO_COUNT; }

void bust_logos_tick(bust_logos *const l, bool const start)
{
	if (bust_logos_done(l)) {
		return;
	}
	l->step++;
	if (l->stage == 1) {
		l->stage = 2;
		l->step = 0;
	} else if (l->stage == 0) {
		if (l->step > BUST_LOGO_FADE_TICKS - 1) {
			l->step = 0; l->stage = 1;
		}
	} else if (l->stage == 2) {
		if (l->step > BUST_LOGO_FADE_TICKS - 1) {
			l->step = 0; l->stage = 3;
		}
	} else if (l->stage == 3 && l->step > BUST_LOGO_FADE_TICKS - 1) {
		l->index++;
		l->stage = 0;
		l->step = 0;
		return;
	}
	if (start) {
		l->index = BUST_LOGO_COUNT; l->stage = 0; l->step = 0;
	}   /* both editions (NTSC-U's adver_logo_step has no Start test) */
}

int bust_logos_fade(bust_logos const *const l)
{
	/* x = step * 255 / the fade's ticks, at most 255 (0x800a2e60..0x800a2e90, 0x800a2f40..0x800a2f6c): the tile's grey is
	 * 255 - x while fading in, x while fading out */
	int x = l->step * 255 / BUST_LOGO_FADE_TICKS;
	if (x > 255) {
		x = 255;
	}
	if (l->stage == 0) {
		return 255 - x;
	}
	if (l->stage == 3) {
		return x;
	}
	return 0;
}
