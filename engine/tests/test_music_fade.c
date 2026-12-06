/* test_music_fade.c — the XA driver's ramp (xa_music_tick, 0x8003cc30). */
#include <stdio.h>

#include "../src/game/music_fade.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

int main(void)
{
	bust_music_fade f = {0};
	int v = -1;
	CHECK(bust_music_fade_tick(&f, 96, &v) == BUST_FADE_IDLE, "idle before start");

	bust_music_fade_start(&f, 0x32);
	/* tick 1: left 50 -> 49, volume 49/50 of the base */
	CHECK(bust_music_fade_tick(&f, 96, &v) == BUST_FADE_RAMP && v == 96 * 49 / 50, "first tick %d", v);
	int prev = v, ticks = 1;
	for (;;) {
		bust_music_fade_step s = bust_music_fade_tick(&f, 96, &v);
		ticks++;
		if (s == BUST_FADE_HALT) {
			break;
		}
		CHECK(s == BUST_FADE_RAMP && v <= prev, "monotone, tick %d v %d prev %d", ticks, v, prev);
		prev = v;
		if (ticks > 200) {
			CHECK(0, "never halts"); break;
		}
	}
	/* 50 ramp ticks (49..0) then the halt on the 51st call */
	CHECK(ticks == 51, "halts after %d calls", ticks);
	CHECK(prev == 0, "last ramp level %d", prev);
	CHECK(bust_music_fade_tick(&f, 96, &v) == BUST_FADE_IDLE, "idle after halt");
	if (failures) {
		return 1;
	}
	printf("OK\n");
	return 0;
}
