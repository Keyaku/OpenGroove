/* fx_state.c — see fx_state.h. */
#include "fx_state.h"

#include <string.h>

#include "../game/beat.h"
#include "../game/chart.h"

enum { NONE_AGE = 10000 };   /* the seconds an event that has not happened reads as */

void bust_fx_state_none(f32 st[BUST_GL_FX_STATE])
{
	memset(st, 0, BUST_GL_FX_STATE * sizeof st[0]);
	st[BUST_FX_HIT1] = st[BUST_FX_HIT2] = st[BUST_FX_MISS1] = st[BUST_FX_MISS2] = (f32)NONE_AGE;
}

/* The song's beats passed at time t (ticks), the way to the next onset as the fraction: n onsets passed, between onset n - 1
 * and onset n; before the first onset, from one beat's spacing ahead of it. The clock's counter (phase) steps on the even
 * ticks only (bust_beat_tick): an onset already reached counts from its own time, so the value runs on through every
 * onset. */
static f64 beat_now(bust_beat_clock const *const c, f64 const t)
{
	u32 n = c->phase;
	for (int k = 0; k < 4 && (c->loop || n < c->beats) && t >= (f64)bust_beat_time(c, n); k++) {
		n++;
	}
	f64 const t1 = (f64)bust_beat_time(c, n);
	f64 const t0 = n > 0 ? (f64)bust_beat_time(c, n - 1) : t1 - ((f64)bust_beat_time(c, 1) - (f64)bust_beat_time(c, 0));
	f64 f = t1 > t0 ? (t - t0) / (t1 - t0) : 0.0;
	f = f < 0.0 ? 0.0 : f > 0.9999 ? 0.9999 : f;
	return (f64)n + f;
}

void bust_fx_state_round(bust_fx_watch *const w, bust_battle_state const *const b, f32 st[BUST_GL_FX_STATE])
{
	bust_fx_state_none(st);
	if (!b) {
		return;
	}
	f64 const t = (f64)b->clock.tick + (f64)b->render_sub;
	if (!w->on || w->round != b->round_index || b->clock.tick < w->tick) {
		memset(w, 0, sizeof *w);
		w->on = true;
		w->round = b->round_index;
		for (int p = 0; p < 2; p++) {
			w->score[p] = b->ctx.score[p];
			w->miss[p] = b->miss_on[p];
			w->hit_at[p] = w->miss_at[p] = -1.0;
		}
	}
	w->tick = b->clock.tick;
	for (int p = 0; p < 2; p++) {
		if (b->ctx.score[p] > w->score[p]) {
			w->hit_at[p] = t;
		}
		if (b->miss_on[p] && !w->miss[p]) {
			w->miss_at[p] = t;
		}
		w->score[p] = b->ctx.score[p];
		w->miss[p] = b->miss_on[p];
	}
	st[BUST_FX_BEAT] = (f32)beat_now(&b->clock, t);
	st[BUST_FX_ROUND] = 1.0f;
	st[BUST_FX_FEVER] = bust_battle_in_finale(b) ? 1.0f : 0.0f;
	{   /* the scores' difference over their sum: player 1 ahead over 0 */
		f64 const s0 = b->ctx.score[0] > 0 ? b->ctx.score[0] : 0, s1 = b->ctx.score[1] > 0 ? b->ctx.score[1] : 0;
		st[BUST_FX_LEAD] = s0 + s1 > 0.0 ? (f32)((s0 - s1) / (s0 + s1)) : 0.0f;
	}
	st[BUST_FX_SECTION] = (f32)(bust_chart_stream_section(&b->stream, b->chart) + 1);
	st[BUST_FX_TURN] = (f32)((b->ctx.gate >> 2) & 3);   /* the gate's bits 2-3, as the scripts' ctx.turn */
	f64 const hz = BUST_TICK_HZ;
	for (int p = 0; p < 2; p++) {
		if (w->hit_at[p] >= 0.0) {
			st[BUST_FX_HIT1 + p] = (f32)((t - w->hit_at[p]) / hz);
		}
		if (w->miss_at[p] >= 0.0) {
			st[BUST_FX_MISS1 + p] = (f32)((t - w->miss_at[p]) / hz);
		}
	}
}
