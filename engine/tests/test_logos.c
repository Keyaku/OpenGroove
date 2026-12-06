/* test_logos.c — the publisher logos' timing (adver_logo_step, ADVER.DBI 0x800a2de0). */
#include <stdio.h>

#include "../src/game/logos.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

int main(void)
{
	bust_logos l;
	bust_logos_init(&l);
	int ticks = 0, first_full = -1, logo0_end = -1;
	while (!bust_logos_done(&l) && ticks < 5000) {
		bust_logos_tick(&l, false);
		ticks++;
		if (first_full < 0 && bust_logos_fade(&l) == 0) {
			first_full = ticks;
		}
		if (logo0_end < 0 && l.index == 1) {
			logo0_end = ticks;
		}
	}
	/* a logo: 50 ticks of fade (steps 1..0x32), one tick, 50 held, 50 fade out: 0x32 + 1 + 0x32 + 0x32 = 151 */
	CHECK(logo0_end == 151, "one logo lasts %d ticks", logo0_end);
	CHECK(ticks == 5 * 151, "five logos last %d ticks", ticks);
	CHECK(first_full >= 50 && first_full <= 52, "full brightness after the fade in (tick %d)", first_full);

	bust_logos_init(&l);
	for (int i = 0; i < 80; i++) {
		bust_logos_tick(&l, false);
	}
	bust_logos_tick(&l, true);
	CHECK(bust_logos_done(&l), "Start skips every logo");

	bust_logos_init(&l);
	/* the subtractive tile's grey: 255 - step * 255 / 50 fading in, step * 255 / 50 fading out (0x800a2e60, 0x800a2f40) */
	CHECK(bust_logos_fade(&l) == 255, "the first tick starts black (%d)", bust_logos_fade(&l));
	for (int i = 0; i < 25; i++) {
		bust_logos_tick(&l, false);
	}
	CHECK(bust_logos_fade(&l) == 255 - l.step * 255 / BUST_LOGO_FADE_TICKS && bust_logos_fade(&l) > 120 && bust_logos_fade(&l) < 135,
		"half way through the fade in (%d)", bust_logos_fade(&l));
	while (l.stage != 3) {
		bust_logos_tick(&l, false);
	}
	for (int i = 0; i < 10; i++) {
		bust_logos_tick(&l, false);
	}
	CHECK(bust_logos_fade(&l) == l.step * 255 / BUST_LOGO_FADE_TICKS, "the fade out's grey rises with the step (%d at %d)", bust_logos_fade(&l), l.step);
	if (failures) {
		return 1;
	}
	printf("OK\n");
	return 0;
}
