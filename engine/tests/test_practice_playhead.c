/* test_practice_playhead.c — the practice bar's playhead (bust_practice_playhead, after beat_bar_hud 0x80032b4c):
 * ((clock - t0) * 0x1000 / span) * 0xaa >> 12 over the window beat_times[cursor - 4 .. cursor], 0 at the window's start
 * and 0xaa at its end. Far from the window the original's 32-bit multiplies wrap: the port keeps their low words
 * without a signed overflow (a long Tutorial's endless clock reaches there). No disc needed.
 */
#include <stdio.h>
#include <string.h>

#include "../src/app/battle.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

/* The MIPS arithmetic, by hand: the products' low words, the quotient unsigned, the shift arithmetic. */
static s32 wrapped(u32 const tick, u32 const t0, u32 const span)
{
	u32 const scaled = (u32)(((u64)(u32)(tick - t0) * 0x1000u) & 0xffffffffu);
	u32 const prod = (u32)(((u64)(scaled / span) * 0xaau) & 0xffffffffu);
	s32 px = prod > 0x7fffffffu ? -(s32)(~prod) - 1 : (s32)prod;
	if (px < 0) {
		px += 0xfff;
	}
	return (s16)(px >> 12);
}

int main(void)
{
	static bust_battle_state b;
	memset(&b, 0, sizeof b);
	b.clock.start_tick = 1000;
	b.clock.total_ticks = 4000;
	b.clock.beats = 100;   /* a beat every 40 ticks */
	b.practice_cursor = 8;
	u32 const t0 = bust_beat_time(&b.clock, 4), t1 = bust_beat_time(&b.clock, 8);
	CHECK(t0 == 1160 && t1 == 1320, "the window's beats (%u, %u)", t0, t1);

	b.clock.tick = t0;
	CHECK(bust_practice_playhead(&b) == 0, "0 at the window's start (%d)", bust_practice_playhead(&b));
	b.clock.tick = t0 + (t1 - t0) / 2;
	CHECK(bust_practice_playhead(&b) == 0x55, "half way 0x55 (%d)", bust_practice_playhead(&b));
	b.clock.tick = t1;
	CHECK(bust_practice_playhead(&b) == 0xaa, "0xaa at the window's end (%d)", bust_practice_playhead(&b));
	s32 last = -1;
	bool rising = true;
	for (u32 t = t0; t <= t1; t++) {
		b.clock.tick = t;
		s32 const h = bust_practice_playhead(&b);
		rising = rising && h >= last;
		last = h;
	}
	CHECK(rising, "it rises over the window");

	/* before the window and far past it: the products wrap as on the console */
	u32 const far[] = { 0, t0 - 1, t1 + 600000, t1 + 5000000, 0xfffffff0u };
	for (size_t i = 0; i < sizeof far / sizeof far[0]; i++) {
		b.clock.tick = far[i];
		CHECK(bust_practice_playhead(&b) == wrapped(far[i], t0, t1 - t0), "tick %u: the wrapped value (%d, %d)", far[i],
			bust_practice_playhead(&b), wrapped(far[i], t0, t1 - t0));
	}

	/* a window of no length draws nothing */
	b.clock.beats = 0;
	b.clock.tick = 5;
	CHECK(bust_practice_playhead(&b) == 0, "no beats: 0");

	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
