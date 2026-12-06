/* test_beat_clock.c — the beat clock (game/beat.h) on its default step and on hand-set spans, with no disc: the beat table's
 * rounding and monotonicity, bar / beat / sub-tick bookkeeping, the confirm gate's cadence, the bar's length on both
 * editions, a clock jumped forward, NULL clocks. */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../src/game/beat.h"

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

static void test_table(bust_region const reg)
{
	bust_region_set(reg);
	char const *const name = bust_region_name(reg);
	bust_beat_clock c;
	bust_beat_start(&c, 256);
	CHECK(c.beats == 256 && c.phase == 0 && c.tick == 0 && c.threshold == 4 && !c.gate && c.start_tick == 0, "%s: start state", name);
	/* total = beats x the step */
	u64 const want = (u64)256 * BUST_TICKS_PER_BEAT_NUM / BUST_TICKS_PER_BEAT_DEN;
	CHECK(c.total_ticks == want, "%s: span %u want %llu", name, c.total_ticks, (unsigned long long)want);
	/* the table: beat 0 at the start, the last beat at the end, strictly rising, steps within one tick of the mean */
	CHECK(bust_beat_time(&c, 0) == c.start_tick, "%s: beat 0 is the start", name);
	CHECK(bust_beat_time(&c, c.beats) == c.start_tick + c.total_ticks, "%s: the table ends at the span", name);
	double const mean = (double)c.total_ticks / c.beats;
	int bad = 0;
	for (u32 b = 1; b <= c.beats; b++) {
		u32 const d = bust_beat_time(&c, b) - bust_beat_time(&c, b - 1);
		if (d == 0 || fabs((double)d - mean) > 1.0) {
			bad++;
		}
	}
	CHECK(bad == 0, "%s: %d steps off the mean %.3f by more than a tick (or zero)", name, bad, mean);
	/* the step's default is 64/3 on PAL, 128/5 on NTSC */
	CHECK(fabs(mean - (reg == BUST_REGION_PAL ? 64.0 / 3 : 128.0 / 5)) < 0.01, "%s: mean step %.3f", name, mean);
	/* a bar is four steps: the bar's seconds agree with the clock's own */
	CHECK(fabs(bust_beat_bar_seconds() - bust_beat_bar_seconds_of(&c)) < 1e-3, "%s: the default bar %.4f s vs the clock's %.4f s", name,
		bust_beat_bar_seconds(), bust_beat_bar_seconds_of(&c));
	/* the same bar's length on both editions: the tick rates differ, the song's seconds do not */
	CHECK(fabs(bust_beat_bar_seconds() - 1.7151) < 0.004, "%s: the bar is %.4f s", name, bust_beat_bar_seconds());
}

static void test_run(void)
{
	bust_region_set(BUST_REGION_PAL);
	bust_beat_clock c;
	bust_beat_start(&c, 64);
	int turns = 0, gates = 0;
	u32 last_gate_phase = 0;
	bool phase_never_back = true;
	u32 prev_phase = 0;
	u32 sub_max = 0;
	for (int t = 0; t < 2000; t++) {
		bool const turned = bust_beat_tick(&c);
		if (c.phase < prev_phase) {
			phase_never_back = false;
		}
		if (turned) {
			turns++;
			CHECK(c.phase % 4 == 0 || c.phase / 4 != prev_phase / 4, "a turn means the bar index moved");
		}
		prev_phase = c.phase;
		if (bust_beat_confirm(&c)) {
			gates++;
			CHECK(c.phase % 4 == 0 && c.phase > last_gate_phase, "gate %d at phase %u after %u", gates, c.phase, last_gate_phase);
			CHECK(bust_beat_sub_tick(&c) >= 5, "the gate's sub-tick %u", bust_beat_sub_tick(&c));
			CHECK(bust_beat_in_bar(&c) == 0 && bust_beat_bar(&c) == (int)(c.phase / 4), "bar %d beat %d at phase %u", bust_beat_bar(&c), bust_beat_in_bar(&c), c.phase);
			last_gate_phase = c.phase;
		}
		if (bust_beat_sub_tick(&c) > sub_max) {
			sub_max = bust_beat_sub_tick(&c);
		}
	}
	CHECK(phase_never_back, "the phase never goes back");
	CHECK(c.phase == c.beats, "after 2000 ticks a 64-beat song has passed every beat (phase %u of %u)", c.phase, c.beats);
	CHECK(turns == 16, "a 64-beat song turns 16 bars (%d)", turns);
	CHECK(gates == 16, "and gates 16 times (%d)", gates);
	CHECK(sub_max < 2000, "sub-tick stays finite");
	/* past the last beat the clock keeps counting ticks without a new gate */
	int more = 0;
	for (int t = 0; t < 400; t++) {
		bust_beat_tick(&c);
		if (bust_beat_confirm(&c)) {
			more++;
		}
	}
	CHECK(more == 0 && c.phase == c.beats, "no gate after the song's end (%d)", more);
}

static void test_jump(void)
{
	/* a clock moved forward fires the gate once, not once per bar skipped */
	bust_region_set(BUST_REGION_PAL);
	bust_beat_clock c;
	bust_beat_start(&c, 128);
	c.tick = 1000;
	int gates = 0;
	u32 gate_phase = 0;
	for (int t = 0; t < 12; t++) {
		bust_beat_tick(&c);
		if (bust_beat_confirm(&c)) {
			gates++; gate_phase = c.phase;
		}
	}
	CHECK(gates == 1, "a jumped clock gates %d times in 12 ticks", gates);
	CHECK(gate_phase % 4 == 0 && gate_phase >= 44, "the gate's phase %u", gate_phase);
	CHECK(c.threshold == gate_phase + 4, "the threshold follows the counter (phase %u, threshold %u)", gate_phase, c.threshold);
}

static void test_spans(void)
{
	/* a hand-made table: 100 ticks of 4 beats from tick 10 -> onsets 10, 35, 60, 85, 110 */
	bust_beat_clock c = { .start_tick = 10, .total_ticks = 100, .beats = 4, .threshold = 4 };
	static u32 const want[5] = { 10, 35, 60, 85, 110 };
	for (int i = 0; i < 5; i++) {
		CHECK(bust_beat_time(&c, (u32)i) == want[i], "onset %d: %u want %u", i, bust_beat_time(&c, (u32)i), want[i]);
	}
	/* rounding: 10 ticks over 4 beats = 2.5 -> 0, 3, 5, 8, 10 (round half up) */
	bust_beat_clock const r = { .total_ticks = 10, .beats = 4 };
	static u32 const wr[5] = { 0, 3, 5, 8, 10 };
	for (int i = 0; i < 5; i++) {
		CHECK(bust_beat_time(&r, (u32)i) == wr[i], "rounded onset %d: %u want %u", i, bust_beat_time(&r, (u32)i), wr[i]);
	}
	/* a tick before the first onset: phase 0, sub-tick the tick itself */
	bust_beat_tick(&c);
	CHECK(c.phase == 0 && bust_beat_sub_tick(&c) == c.tick, "before the first onset: phase %u sub %u", c.phase, bust_beat_sub_tick(&c));
	/* the onset tick: phase moves to 1, sub-tick 0 */
	while (c.tick < 10) {
		bust_beat_tick(&c);
	}
	CHECK(c.phase == 1 && bust_beat_sub_tick(&c) == 0, "on the first onset: phase %u sub %u", c.phase, bust_beat_sub_tick(&c));
	while (c.tick < 37) {
		bust_beat_tick(&c);
	}
	CHECK(c.phase == 2 && bust_beat_sub_tick(&c) == 2, "two ticks past the second onset: phase %u sub %u", c.phase, bust_beat_sub_tick(&c));
	/* bar seconds of a hand-made clock: 4 beats x 25 ticks at the edition's tick rate */
	CHECK(fabs(bust_beat_bar_seconds_of(&c) - 100.0 / BUST_TICKS_PER_SECOND) < 1e-9, "bar seconds of a 25-tick beat %.5f", bust_beat_bar_seconds_of(&c));
	/* a zero-beat clock reads as the default */
	bust_beat_clock z = { 0 };
	CHECK(fabs(bust_beat_bar_seconds_of(&z) - bust_beat_bar_seconds()) < 1e-12, "a clock with no beats uses the default bar");
	CHECK(bust_beat_time(&z, 7) == 0, "its table reads the tick");
	/* past the last onset: six entries at the first beat's spacing, then 0 (0x800255dc) */
	bust_beat_clock t;
	bust_beat_start(&t, 64);
	t.start_tick = 500;
	t.total_ticks = 1367;   /* steps of 21 and 22 */
	u32 const first = bust_beat_time(&t, 1) - bust_beat_time(&t, 0), end = bust_beat_time(&t, 64);
	int off = 0;
	for (u32 j = 1; j <= BUST_BEAT_TABLE_TAIL; j++) {
		off += bust_beat_time(&t, 64 + j) != end + j * first;
	}
	CHECK(end == 1867 && off == 0, "the six entries past the last onset step by the first beat's %u ticks (%d off)", first, off);
	CHECK(bust_beat_time(&t, 64 + BUST_BEAT_TABLE_TAIL + 1) == 0 && bust_beat_time(&t, 1000) == 0, "past those the table reads 0");
	/* starting with 0 beats gives one bar */
	bust_beat_start(&z, 0);
	CHECK(z.beats == 4, "0 beats starts as one bar (%u)", z.beats);
}

static void test_null(void)
{
	bust_beat_start(NULL, 4);
	bust_beat_start_stage(NULL, 1);
	CHECK(!bust_beat_tick(NULL) && !bust_beat_confirm(NULL), "NULL clock: no tick, no gate");
	CHECK(bust_beat_bar(NULL) == 0 && bust_beat_in_bar(NULL) == 0 && bust_beat_sub_tick(NULL) == 0 && bust_beat_time(NULL, 3) == 0, "NULL clock: zeros");
	CHECK(bust_beat_bar_seconds_of(NULL) > 1.0, "NULL clock: the default bar");
}

int main(void)
{
	printf("test: the beat clock without a disc\n");
	test_table(BUST_REGION_PAL);
	test_table(BUST_REGION_NTSC_U);
	test_run();
	test_jump();
	test_spans();
	test_null();
	bust_region_set(BUST_REGION_PAL);
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
