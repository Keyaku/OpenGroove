/* test_beat.c — validates the beat clock against the original's timing.
 *
 * The original is PAL: a vblank tick is 20.1018 ms (49.7468 Hz), the beat table's step is M/N ≈ 21.32 ticks per beat, and the
 * bar is four beats, so a bar is ≈1.715 s. The confirm gate fires on the fourth beat, at least 5 ticks
 * past its onset, and is a one-frame pulse.
 */
#include <math.h>
#include <stdio.h>

#include "../src/game/beat.h"
#include "../src/script/content.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

int main(int const argc, char **const argv)
{
	{
		/* the charts and the stages are content scripts (CONTENT.md) */
		bust_assets *const ca = bust_assets_open(argc > 1 ? argv[1] : ".");
		if (!ca || !bust_content_ensure_default(ca)) {
			printf("no disc or content; skipped\nOK\n"); return 0;
		}
	}
	/* The bar's length. */
	f64 const bar = bust_beat_bar_seconds();
	printf("  a bar is %.4f s\n", bar);
	CHECK(fabs(bar - 1.7151) < 0.001, "the bar is 1.7151 s, 256/3 ticks at 49.7468 Hz (got %.4f)", bar);
	/* A bar is four beats, so the tempo is 4 beats per bar. */
	double const bpm = 4.0 * 60.0 / bar;
	printf("  the tempo is %.2f BPM\n", bpm);
	CHECK(fabs(bpm - 140.7) < 1.0, "the tempo is 140.7 BPM (got %.2f)", bpm);

	/* Run the clock and measure the bars. */
	bust_beat_clock c;
	bust_beat_start(&c, 64 * 4);
	CHECK(c.phase == 0, "the clock starts at the first beat");
	CHECK(c.threshold == 4, "the first gate is armed at the fourth beat");

	int bars = 0;
	int bar_ticks = -1;
	u32 last_bar_tick = 0;
	int confirms = 0;
	int confirm_phases[16];
	int nconfirm = 0;

	for (int i = 0; i < 20000; i++) {
		bool const turned = bust_beat_tick(&c);
		if (turned) {
			if (bars == 1) {
				bar_ticks = (int)(c.tick - last_bar_tick);   /* the counter's first turn is at onset 3 */
			}
			last_bar_tick = c.tick;
			bars++;
		}
		if (bust_beat_confirm(&c)) {
			confirms++;
			if (nconfirm < 16) {
				confirm_phases[nconfirm++] = (int)(c.phase % 4);
			}
		}
	}
	printf("  %d bars in %u ticks; the first bar is %d ticks\n", bars, c.tick,
		bar_ticks);
	CHECK(bars > 50, "the clock ran for many bars (%d)", bars);
	/* A bar is 256/3 ticks: 85 or 86 ticks depending on the rounding. */
	CHECK(bar_ticks == 85 || bar_ticks == 86, "a bar is 85 or 86 ticks (got %d)",
		bar_ticks);

	/* The confirm gate: it fires on the fourth beat only, and it fires
	 * once per bar. */
	printf("  the confirm gate fired %d times\n", confirms);
	CHECK(confirms > 40, "the gate fired for each bar (%d)", confirms);
	int bad = 0;
	for (int i = 0; i < nconfirm; i++) {
		if (confirm_phases[i] != 0) {
			bad++;
		}
	}
	CHECK(bad == 0, "the gate fires on the fourth beat (%d wrong)", bad);

	/* The gate's offset: it fires 5 ticks or more past the onset. */
	bust_beat_start(&c, 64 * 4);
	int min_offset = 999;
	for (int i = 0; i < 20000; i++) {
		bust_beat_tick(&c);
		if (bust_beat_confirm(&c)) {
			u32 const off = bust_beat_sub_tick(&c);
			if ((int)off < min_offset) {
				min_offset = (int)off;
			}
		}
	}
	printf("  the gate's earliest offset is %d ticks\n", min_offset);
	CHECK(min_offset >= 5, "the gate fires at least 5 ticks late (got %d)",
		min_offset);

	/* The gate is a one-frame pulse: it does not fire on the next frame
	 * at the same phase. */
	bust_beat_start(&c, 64 * 4);
	int consecutive = 0;
	for (int i = 0; i < 20000; i++) {
		bust_beat_tick(&c);
		if (bust_beat_confirm(&c)) {
			consecutive++;
		} else if (consecutive) {
			break;
		}
	}
	CHECK(consecutive == 1, "the gate is a one-frame pulse (%d frames)",
		consecutive);

	/* The sub-beat offset resets at each beat. */
	bust_beat_start(&c, 64 * 4);
	u32 max_sub = 0;
	for (int i = 0; i < 2000; i++) {
		bust_beat_tick(&c);
		u32 const sub = bust_beat_sub_tick(&c);
		if (sub > max_sub) {
			max_sub = sub;
		}
	}
	printf("  the sub-beat offset reaches %u ticks\n", max_sub);
	CHECK(max_sub <= 22, "the sub-beat offset stays under a beat (%u)", max_sub);

	/* The counter against a battle RAM (stage 8, beat_times 623 649 675 701 ...): beat_counter 3 at music_clock 676 and
	 * 14 at 976, threshold 16; the first confirm 5 ticks past beat_times[3], then every 4 beats. */
	bust_beat_start_stage(&c, 8);
	int first_confirm = -1, second_confirm = -1;
	u32 at676 = 0, at976 = 0, thr976 = 0;
	bool all_phases[4] = { false };
	while (c.tick < 1200) {
		bust_beat_tick(&c);
		if (c.tick == 676) {
			at676 = c.phase;
		}
		if (c.tick == 976) {
			at976 = c.phase; thr976 = c.threshold;
		}
		if (c.tick > 623) {
			all_phases[c.phase % 4] = true;
		}
		if (bust_beat_confirm(&c)) {
			if (first_confirm < 0) {
				first_confirm = (int)c.tick;
			} else if (second_confirm < 0) {
				second_confirm = (int)c.tick;
			}
		}
	}
	printf("  stage 8: counter %u at 676, %u at 976 (threshold %u); confirms at %d, %d\n", at676, at976, thr976,
		first_confirm, second_confirm);
	CHECK(at676 == 3 && at976 == 14 && thr976 == 16, "the counter matches the RAM");
	CHECK(first_confirm == (int)bust_beat_time(&c, 3) + 5 && second_confirm == (int)bust_beat_time(&c, 7) + 5,
		"the confirms are 5 ticks past beats 3 and 7");
	CHECK(all_phases[0] && all_phases[1] && all_phases[2] && all_phases[3], "the counter takes every beat of the bar");

	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
