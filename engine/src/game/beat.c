/* beat.c — the battle's beat clock. */
#include "beat.h"

#include "chart.h"

/* The confirm gate fires this many ticks after the beat's onset. */
enum { BUST_CONFIRM_DELAY_TICKS = 5 };

void bust_beat_start(bust_beat_clock *const c, u32 const beats)
{
	if (!c) {
		return;
	}
	c->tick = 0;
	c->loop = 0;
	c->phase = 0;
	c->start_tick = 0;
	c->beats = beats ? beats : BUST_BEATS_PER_BAR;
	/* The table's span: the song lasts M ticks over N beats, and the step
	 * M/N is the constant 64/3 ticks per beat. So M = N * 64/3. */
	c->total_ticks = (u32)(((u64)c->beats * BUST_TICKS_PER_BEAT_NUM) /
		BUST_TICKS_PER_BEAT_DEN);
	/* The first confirm gate is armed at the fourth beat. */
	c->threshold = BUST_BEATS_PER_BAR;
	c->gate = false;
}

void bust_beat_start_stage(bust_beat_clock *const c, int const stage)
{
	bust_chart_header h;
	if (!c) {
		return;
	}
	if (!bust_chart_header_get(stage, &h)) {
		bust_beat_start(c, BUST_BEATS_PER_BAR);
		return;
	}
	c->tick = 0;
	c->loop = 0;
	c->phase = 0;
	c->start_tick = h.start_tick;
	c->beats = h.beats;
	/* The stage's own span: M ticks over N beats. */
	c->total_ticks = h.total_ticks;
	c->threshold = BUST_BEATS_PER_BAR;
	c->gate = false;
}

u32 bust_beat_time(bust_beat_clock const *const c, u32 const beat)
{
	if (!c || !c->beats) {
		return c ? c->tick : 0;
	}
	/* The table the chart's setup builds (0x80025598): entry[i] = start + (i * total_ticks + beats / 2) / beats for
	 * i = 0 .. beats */
	if (c->loop && beat >= c->loop) {
		return bust_beat_time(c, beat % c->loop) + beat / c->loop * bust_beat_loop_ticks(c);
	}
	if (beat <= c->beats) {
		u64 const num = (u64)beat * c->total_ticks;
		return c->start_tick + (u32)((num + c->beats / 2) / c->beats);
	}
	/* then six more at the first beat's spacing, stored as halfwords (0x800255dc .. 0x80025614): entry[beats + j] =
	 * entry[beats] + j * (entry[1] - entry[0]), j = 1 .. 6, so the turn's lookups past the last onset (counter + 3, + 7)
	 * stay on the grid; nothing writes past them, and the battle RAM holds 0 there */
	u32 const j = beat - c->beats;
	if (j > BUST_BEAT_TABLE_TAIL) {
		return 0;
	}
	s32 const step = (s32)bust_beat_time(c, 1) - (s32)bust_beat_time(c, 0);
	return (u16)(bust_beat_time(c, c->beats) + (u32)((s32)j * step));
}

void bust_beat_set_loop(bust_beat_clock *const c, bool const on)
{
	if (c) {
		c->loop = on ? c->beats / BUST_BEATS_PER_BAR * BUST_BEATS_PER_BAR : 0;
	}
}

u32 bust_beat_loop_ticks(bust_beat_clock const *const c)
{
	if (!c || !c->loop || !c->beats) {
		return 0;
	}
	return (u32)(((u64)c->loop * c->total_ticks + c->beats / 2) / c->beats);
}

bool bust_beat_tick(bust_beat_clock *const c)
{
	if (!c) {
		return false;
	}
	c->tick++;
	c->gate = false;
	/* beat_handler runs once a game frame, two vblanks (frame_dt 2): it reads the clock on the even ticks only, so the
	 * counter steps and the confirm pulse comes on the first even tick at or past their instants (a played round's
	 * capture: every change of the gate and of the counter on an even clock, the confirm of an odd instant a tick late;
	 * tests/test_play_oracle.c) */
	if (c->tick & 1u) {
		return false;
	}

	/* beat_handler 0x80021a28: the counter is the number of onsets passed (+1 once the tick reaches beat_times[counter]). */
	u32 const before = c->phase;
	while ((c->loop || c->phase < c->beats) && c->tick >= bust_beat_time(c, c->phase)) {
		c->phase++;
	}

	/* The confirm pulse: counter % 4 == 0, >= 5 ticks past the last onset, once per threshold (threshold += 4; set from the
	 * counter so a clock moved forward cannot fire twice). */
	c->gate = false;
	if ((c->phase % BUST_BEATS_PER_BAR) == 0 && c->phase >= c->threshold &&
		bust_beat_sub_tick(c) >= BUST_CONFIRM_DELAY_TICKS) {
		c->gate = true;
		c->threshold = c->phase + BUST_BEATS_PER_BAR;
	}

	/* A bar turned over when the phase crossed a multiple of four. */
	return (c->phase / BUST_BEATS_PER_BAR) != (before / BUST_BEATS_PER_BAR);
}

int bust_beat_bar(bust_beat_clock const *const c)
{
	if (!c) {
		return 0;
	}
	return (int)(c->phase / BUST_BEATS_PER_BAR);
}

int bust_beat_in_bar(bust_beat_clock const *const c)
{
	if (!c) {
		return 0;
	}
	return (int)(c->phase % BUST_BEATS_PER_BAR);
}

u32 bust_beat_sub_tick(bust_beat_clock const *const c)
{
	if (!c) {
		return 0;
	}
	/* ticks since the last onset passed (beat_times[counter - 1]; 0 before the first) */
	if (c->phase == 0) {
		return c->tick;
	}
	return c->tick - bust_beat_time(c, c->phase - 1);
}

u32 bust_beat_next_confirm(bust_beat_clock const *const c)
{
	if (!c || c->threshold == 0) {
		return 0;
	}
	u32 const t = bust_beat_time(c, c->threshold - 1) + BUST_CONFIRM_DELAY_TICKS;
	return t + (t & 1u);
}

bool bust_beat_confirm(bust_beat_clock const *const c)
{
	if (!c) {
		return false;
	}
	/* The gate's pulse, latched by the last tick. */
	return c->gate;
}

f64 bust_beat_bar_seconds(void)
{
	return (f64)BUST_TICKS_PER_BAR_NUM / (f64)BUST_TICKS_PER_BAR_DEN /
		BUST_TICKS_PER_SECOND;
}

f64 bust_beat_bar_seconds_of(bust_beat_clock const *const c)
{
	if (!c || !c->beats) {
		return bust_beat_bar_seconds();
	}
	return (f64)BUST_BEATS_PER_BAR * (f64)c->total_ticks / (f64)c->beats /
		BUST_TICKS_PER_SECOND;
}
