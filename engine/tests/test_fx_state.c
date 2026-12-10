/* test_fx_state.c — the game's state a shader effect sees (app/fx_state.h): the beat runs on smoothly through the onsets and
 * agrees with the clock's counter on the ticks it steps, a scored move and a miss start their players' ages, who leads,
 * Fever Time, and a new round starts the events again. No data. */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../src/app/fx_state.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

static bust_battle_state b;

int main(void)
{
	f32 st[BUST_GL_FX_STATE];
	bust_fx_state_none(st);
	CHECK(st[BUST_FX_BEAT] == 0.0f && st[BUST_FX_ROUND] == 0.0f && st[BUST_FX_HIT1] >= 1000.0f && st[BUST_FX_MISS2] >= 1000.0f,
		"off a round: 0, the ages large");

	bust_beat_start(&b.clock, 64);   /* 64/3 ticks a beat */
	b.clock.start_tick = 30;          /* the first beat after an intro, as a round's */
	bust_fx_watch w;
	memset(&w, 0, sizeof w);
	f32 last = -1.0f, worst_step = 0.0f;
	int disagree = 0, back = 0;
	for (int tick = 0; tick < 400; tick++) {
		for (int s = 0; s < 4; s++) {
			b.render_sub = (f32)s * 0.25f;
			bust_fx_state_round(&w, &b, st);
			f32 const beat = st[BUST_FX_BEAT];
			if (beat < last) {
				back++;
			}
			if (last >= 0.0f && beat - last > worst_step) {
				worst_step = beat - last;
			}
			last = beat;
			if (s == 0 && (b.clock.tick & 1u) == 0 && (int)floorf(beat) != (int)b.clock.phase) {
				disagree++;
			}
		}
		bust_beat_tick(&b.clock);
	}
	CHECK(back == 0, "the beat never goes back (%d times)", back);
	CHECK(worst_step < 0.02f, "the beat runs on smoothly: a quarter tick moves it %.4f at most (a beat is 21.3 ticks)", (double)worst_step);
	CHECK(disagree == 0, "on the even ticks its whole part is the clock's counter (%d apart)", disagree);
	CHECK(st[BUST_FX_ROUND] == 1.0f && st[BUST_FX_FEVER] == 0.0f && st[BUST_FX_LEAD] == 0.0f, "in a round, no Fever Time, nobody leads");
	CHECK(st[BUST_FX_HIT1] >= 1000.0f && st[BUST_FX_MISS1] >= 1000.0f, "no event yet: the ages are large");

	/* player 2 scores, player 1 misses: their ages start from the drawn time and count seconds of game time */
	b.render_sub = 0.0f;
	b.ctx.score[1] = 300;
	b.miss_on[0] = true;
	bust_fx_state_round(&w, &b, st);
	CHECK(st[BUST_FX_HIT2] == 0.0f && st[BUST_FX_HIT1] >= 1000.0f, "player 2's scored move: its age 0 (%f), player 1 none", (double)st[BUST_FX_HIT2]);
	CHECK(st[BUST_FX_MISS1] == 0.0f && st[BUST_FX_MISS2] >= 1000.0f, "player 1's miss: its age 0");
	CHECK(fabsf(st[BUST_FX_LEAD] + 1.0f) < 1e-6f, "player 2 alone has scored: the lead is -1 (%f)", (double)st[BUST_FX_LEAD]);
	for (int k = 0; k < 50; k++) {
		bust_beat_tick(&b.clock);
	}
	b.ctx.score[0] = 900;
	bust_fx_state_round(&w, &b, st);
	f32 const sec = 50.0f / (f32)BUST_TICK_HZ;
	CHECK(fabsf(st[BUST_FX_HIT2] - sec) < 1e-3f && fabsf(st[BUST_FX_MISS1] - sec) < 1e-3f, "50 ticks later both are %.3f s old (%f, %f)",
		(double)sec, (double)st[BUST_FX_HIT2], (double)st[BUST_FX_MISS1]);
	CHECK(st[BUST_FX_HIT1] == 0.0f, "player 1's scored move now");
	CHECK(fabsf(st[BUST_FX_LEAD] - 0.5f) < 1e-6f, "900 against 300: the lead is 0.5 (%f)", (double)st[BUST_FX_LEAD]);
	b.miss_on[0] = false;
	bust_fx_state_round(&w, &b, st);
	b.miss_on[0] = true;
	bust_beat_tick(&b.clock);
	bust_fx_state_round(&w, &b, st);
	CHECK(st[BUST_FX_MISS1] == 0.0f, "a second miss starts its age again");

	b.fin_state = 2;
	bust_fx_state_round(&w, &b, st);
	CHECK(st[BUST_FX_FEVER] == 1.0f, "Fever Time");
	b.fin_state = 0;

	/* a new round: the events start again */
	b.round_index++;
	bust_beat_start(&b.clock, 64);
	b.clock.start_tick = 30;
	bust_fx_state_round(&w, &b, st);
	CHECK(st[BUST_FX_HIT1] >= 1000.0f && st[BUST_FX_MISS1] >= 1000.0f, "a new round has no events yet");
	CHECK(st[BUST_FX_BEAT] < 1.0f, "a new round's beat starts again (%f)", (double)st[BUST_FX_BEAT]);

	printf("test_fx_state: %s\n", failures ? "FAILED" : "ok");
	return failures ? 1 : 0;
}
