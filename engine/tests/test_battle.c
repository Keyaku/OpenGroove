/* test_battle.c — a whole round of the battle loop, headless.
 *
 * The song is stage 2 (FRIE). The human presses a single circle shortly
 * before each confirm pulse (found by watching the gate); the computer
 * plays by its counter. The round must run to its end, both sides must
 * have scored in the free sections, the scores must decide the result by
 * the original's comparison, and the ladder must step on a win.
 */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "../src/app/battle.h"
#include "../src/game/animmap.h"
#include "../src/game/matcher.h"
#include "../src/script/content.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

static int run_round(bust_battle_state *b, bool const press, int *const turns_human, int *const turns_cpu, int *const turns_free)
{
	int ticks = 0;
	u32 last_gate = 0, bar_ticks = 0;
	while (b->phase != BUST_PHASE_DONE && ticks < 40000) {
		u32 held = 0;
		if (press && bar_ticks) {
			u32 const since = b->clock.tick - last_gate;
			if (since + 6 >= bar_ticks && since + 4 < bar_ticks) {
				held = BUST_PAD_CIRCLE;
			}
		}
		bust_battle_set_pad(b, held);
		bust_battle_tick(b);
		if (b->ctx.gate & BUST_BG_CONFIRM) {
			if (last_gate) {
				bar_ticks = b->clock.tick - last_gate;
			}
			last_gate = b->clock.tick;
			u32 t = BUST_BG_TURN(b->ctx.gate);
			(t == 0 ? turns_free : t == 1 ? turns_human : turns_cpu)[0]++;
		}
		ticks++;
	}
	return ticks;
}

static int start_cues;
static void count_start_cue(void *const user, bust_cue const *const c)
{
	(void)user;
	if (c->sfx_id == 0x3000) {
		start_cues++;
	}
}

/* The intro (dancer_intro_machine): idle, then at pre - 0x1db the ready clip (0x69) and the
 * stage's start cue (player 0 only), then the idle again, then at pre + 5 the dance clip. */
static void test_intro(bust_assets *const a)
{
	bust_battle_state b;
	bust_battle_start(&b, a, 7, 2, 1, 2);
	bust_cue_set_sink(count_start_cue, NULL);
	start_cues = 0;
	s32 const pre = bust_battle_intro_pre(&b);
	u32 const first = bust_beat_time(&b.clock, 0);
	CHECK(pre > 0x1db && (u32)pre < first, "pre %d lies before the first beat %u", pre, first);
	bool saw_ready = false, saw_idle_after = false, saw_dance = false;
	int ready_tick = -1;
	while (b.clock.tick < first) {
		bust_battle_tick(&b);
		if (b.dancer[0].anim == 0x69 && !saw_ready) {
			saw_ready = true; ready_tick = (int)b.clock.tick;
		}
		if (saw_ready && b.dancer[0].anim == 0x6a) {
			saw_idle_after = true;
		}
		if ((s32)b.clock.tick > pre + 6 && b.dancer[0].anim == 0) {
			saw_dance = true;
		}
	}
	CHECK(saw_ready && ready_tick >= pre - 0x1db && ready_tick <= pre - 0x1db + 2, "the ready clip starts at pre - 0x1db (tick %d, want %d)", ready_tick, pre - 0x1db);
	CHECK(start_cues == 1, "the start cue 0x3000 plays once, for player 0 only (%d)", start_cues);
	CHECK(saw_idle_after, "the idle returns when the ready clip ends");
	CHECK(saw_dance, "the dance clip starts at pre + 5");
	bust_cue_set_sink(NULL, NULL);
	bust_battle_free(&b);
}

/* Practice (mode 0x16): no opponent, the start level is kept, the counters feed the result. */
static void test_practice(bust_assets *const a)
{
	bust_battle_state b;
	bust_battle_start_practice(&b, a, 7, 2, 3);
	CHECK(b.practice && b.stage == 2 && b.ctx.ps[0].level == 3, "practice on the dancer's own stage with level 3 (%d)", b.ctx.ps[0].level);
	int th = 0, tc = 0, tf = 0;
	run_round(&b, true, &th, &tc, &tf);
	CHECK(b.phase == BUST_PHASE_DONE, "the practice song ends in DONE without the result clips");
	CHECK(b.ctx.score[1] == 0 && b.ctx.ps[1].level == 0, "no opponent plays (%d)", b.ctx.score[1]);
	CHECK(b.practice_turns > 40 && b.practice_hits > 0 && b.practice_total > 0, "counters: %d turns, %d hits, total %d", b.practice_turns, b.practice_hits, b.practice_total);
	CHECK(bust_practice_rate(&b) == b.practice_hits * 100 / b.practice_turns, "the dance rate is hits * 100 / turns");
	printf("  practice: %d turns, %d hits, %d finish, total %d, rate %d, result total %d\n", b.practice_turns, b.practice_hits, b.practice_finish, b.practice_total, bust_practice_rate(&b), bust_practice_total(&b));
	bust_battle_free(&b);

	/* the start level select runs over the play (practice_level_select): no prompt while it is up, Left / Right move the
	 * level, the first beat keeps the one shown; then only player 1's one prompt row, and the level moves only by a finish
	 * (never by the gauge): an idle-then-pressing run keeps level 4 */
	bust_battle_start_practice(&b, a, 7, 2, 2);
	CHECK(b.practice_select, "the level select is up at the start");
	int saw_rows = 0, saw_p2 = 0, level_moved = 0, ticks = 0, no_row = 0, marked = 0;
	bool sel_cleared_at_beat = false;
	u32 last = 0, bar = 0;
	while (b.phase != BUST_PHASE_DONE && ticks < 40000) {
		u32 held = 0;
		if (ticks == 10) {
			CHECK(bust_battle_practice_input(&b, BUST_PAD_RIGHT) == 0x1f && bust_battle_practice_input(&b, BUST_PAD_RIGHT) == 0x1f &&
				b.ctx.ps[0].level == 4, "Right raises the level (%d)", b.ctx.ps[0].level);
		}
		if (ticks == 20) {
			CHECK(bust_battle_practice_input(&b, BUST_PAD_CROSS) == 0x24 && !bust_practice_select_shown(&b) && b.practice_select,
				"Cross hides the select, the play waits for the first beat");
			CHECK(bust_battle_practice_input(&b, BUST_PAD_RIGHT) == 0 && b.ctx.ps[0].level == 4, "a confirmed level no longer moves");
		}
		if (b.practice_select) {
			CHECK(b.hud_count[0] == 0 && b.hud_count[1] == 0, "no prompt before the first beat (tick %d)", ticks);
		}
		if (bar && !b.practice_select) {
			u32 const since = b.clock.tick - last;
			if (since + 6 >= bar && since + 4 < bar) {
				held = BUST_PAD_CIRCLE;
			}
		}
		bool const was = b.practice_select;
		bust_battle_set_pad(&b, held);
		bust_battle_tick(&b);
		if (was && !b.practice_select) {
			sel_cleared_at_beat = (s32)b.clock.tick >= (s32)bust_beat_time(&b.clock, 0);
		}
		if (b.ctx.gate & BUST_BG_CONFIRM) {
			if (last) {
				bar = b.clock.tick - last;
			}
			last = b.clock.tick;
		}
		if (!b.practice_select && b.phase == BUST_PHASE_PLAY) {
			if (b.hud_count[0] > 1) {
				saw_rows++;
			}
			if (b.hud_count[1] > 0) {
				saw_p2++;
			}
			if (b.ctx.ps[0].level != 4 && b.practice_finish == 0) {
				level_moved++;
			}
			if (b.hud_count[0] != 1) {
				no_row++;
			}
			if (b.practice_mark > 0) {
				marked++;
			}
		}
		ticks++;
	}
	CHECK(sel_cleared_at_beat, "the first beat closes the level select");
	CHECK(saw_rows == 0 && saw_p2 == 0, "one prompt row, player 1's only (%d ticks with two rows, %d with player 2's)", saw_rows, saw_p2);
	CHECK(level_moved == 0, "the level stays without a finish (%d ticks moved)", level_moved);
	CHECK(no_row == 0, "practice's prompt row is there every tick of the play (%d without)", no_row);
	/* beat_bar_hud 0x80032b4c: the mark follows a face button's press (pad word & 0xf0), the playhead's x near the confirm */
	CHECK(marked > 0, "a Circle press moves the bar's mark off its left end (%d ticks)", marked);
	bust_battle_free(&b);
}

/* Versus (mode 0x12): two humans; both score from their own pad, and the same dancer twice gets costume B. */
static void test_versus(bust_assets *const a)
{
	bust_battle_state b;
	bust_battle_start_versus(&b, a, 7, 2, 2, 0, 0, 2);
	CHECK(b.versus && b.ladder.moveset[1] == 2 && b.ladder.alt_costume[1] == 1, "the second FRIE gets costume B");
	u32 last = 0, bar = 0;
	int ticks = 0;
	while (b.phase != BUST_PHASE_DONE && ticks < 40000) {
		u32 held = 0;
		if (bar) {
			u32 const since = b.clock.tick - last;
			if (since + 6 >= bar && since + 4 < bar) {
				held = BUST_PAD_CIRCLE;
			}
		}
		bust_battle_set_pad(&b, held);
		bust_battle_set_pad2(&b, held);
		bust_battle_tick(&b);
		if (b.ctx.gate & BUST_BG_CONFIRM) {
			if (last) {
				bar = b.clock.tick - last;
			}
			last = b.clock.tick;
		}
		ticks++;
	}
	CHECK(b.phase == BUST_PHASE_DONE, "the versus round ends");
	CHECK(b.ctx.score[0] > 0 && b.ctx.score[1] > 0, "both humans score (%d - %d)", b.ctx.score[0], b.ctx.score[1]);
	printf("  versus: %d ticks, scores %d - %d\n", ticks, b.ctx.score[0], b.ctx.score[1]);
	bust_battle_free(&b);
}

/* The 1P ending against the real game (FRIE's stage, player 1 idle; the RAM: the stream ends at music clock 7066, both
 * end states reach 1 a bar later at 7166, the result shot at 7242): one more bar of dancing, then the active dancer's line
 * and, 76 frames later without the app's report, the result. */
static void test_ending_timing(bust_assets *const a)
{
	static bust_battle_state b;
	bust_battle_start(&b, a, 7, 2, 1, 2);
	u32 end = 0, st1 = 0, res = 0;
	for (int t = 0; t < 40000 && b.phase != BUST_PHASE_DONE; t++) {
		bust_battle_set_pad(&b, 0);
		bust_battle_tick(&b);
		if (!end && (b.ctx.gate & BUST_BG_STREAM_END)) {
			end = b.clock.tick;
		}
		if (!st1 && b.end_state[0] == 1 && b.end_state[1] == 1) {
			st1 = b.clock.tick;
		}
		if (!res && b.phase == BUST_PHASE_RESULT) {
			res = b.clock.tick;
		}
	}
	printf("  ending: stream end %u, end states %u (+%u), result %u (+%u)\n", end, st1, st1 - end, res, res - st1);
	CHECK(st1 - end >= 98 && st1 - end <= 102, "the dancers dance one more bar after the stream's end (%u ticks; the real game 100)", st1 - end);
	CHECK(res - st1 >= 74 && res - st1 <= 78, "the result follows the active dancer's line (%u ticks; the real game 76)", res - st1);
	bust_battle_free(&b);
}

/* The last bar's input counts: with the autoplay entering the prompted move, the confirm
 * that ends the stream scores the human's move (a freeze or an attack there is refused by the room rule). */
static void test_last_bar(bust_assets *const a)
{
	static bust_battle_state b;
	bust_battle_start(&b, a, 7, 2, 1, 2);
	b.autoplay = BUST_AUTO_BEST;
	s32 before = -1, after = -1;
	u16 flags = 0;
	for (int t = 0; t < 40000 && b.phase != BUST_PHASE_DONE; t++) {
		s32 const s = b.ctx.score[b.human];
		bust_battle_set_pad(&b, 0);
		bust_battle_tick(&b);
		if (b.ctx.gate & BUST_BG_STREAM_END) {
			before = s; after = b.ctx.score[b.human]; flags = b.ctx.ps[b.human].flags; break;
		}
	}
	printf("  last bar: score %d -> %d (flags %04x)\n", before, after, flags);
	CHECK(before >= 0 && (after > before || (flags & BUST_PF_REJECTED)), "the last bar's move is evaluated (%d -> %d)", before, after);
	bust_battle_free(&b);
}

/* The port's ON LOSS PROMPT: a lost ladder round asks instead of counting down (cd_state 4) and waits; RETRY is the
 * countdown's continue (the round again), QUIT its end (the GAME OVER tail, then the round lost). Without it: the countdown. */
static void test_loss_prompt(bust_assets *const a)
{
	for (int answer = 0; answer < 3; answer++) {   /* 0 RETRY, 1 QUIT, 2 the countdown (no prompt) */
		bust_battle_state b;
		bust_battle_start(&b, a, 7, 0, 1, 2);
		if (!b.rules) {
			bust_battle_free(&b);
			return;
		}
		b.loss_prompt = answer < 2;
		bust_battle_force_end(&b, false);
		int ticks = 0, asked = -1, over = -1;
		while (b.phase != BUST_PHASE_DONE && ticks < 4000) {
			bust_battle_tick(&b);
			ticks++;
			if (b.cd_state == 4 && asked < 0) {
				asked = ticks;
			}
			if (asked >= 0 && ticks == asked + 300) {
				CHECK(b.cd_state == 4 && b.phase == BUST_PHASE_RESULT, "the prompt waits (state %d)", b.cd_state);
				bust_battle_loss_answer(&b, answer == 0);
			}
			if (b.cd_state == 2 && over < 0) {
				over = ticks;
			}
		}
		if (answer == 0) {
			CHECK(asked > 0 && b.phase == BUST_PHASE_DONE && b.result == BUST_ROUND_RETRY && over < 0, "RETRY: the round again, no GAME OVER (asked %d, result %d)", asked, (int)b.result);
		} else if (answer == 1) {
			CHECK(asked > 0 && over >= asked + 300 && b.phase == BUST_PHASE_DONE && b.result != BUST_ROUND_RETRY && b.result != BUST_ROUND_NEXT,
				"QUIT: GAME OVER, then the round lost (asked %d, over %d, result %d)", asked, over, (int)b.result);
			CHECK(ticks - over >= 200, "GAME OVER stands for its 100 game frames (%d ticks)", ticks - over);
		} else {
			CHECK(asked < 0 && over > 0 && b.result != BUST_ROUND_RETRY, "the countdown: no prompt, it runs out into GAME OVER (asked %d, over %d)", asked, over);
		}
		bust_battle_free(&b);
	}
}

/* The port's Free Play: HEAT (0) against the CPU on KAPO (4), on KAPO's stage; an idle human loses the one round with no
 * continue and no ladder step. */
static void test_free_play(bust_assets *const a)
{
	bust_battle_state b;
	bust_battle_start_free(&b, a, 7, 0, 4, 1);
	CHECK(b.free_play && !b.versus && b.stage == bust_battle_vs_stage(4) && b.ladder.moveset[0] == 0 && b.ladder.moveset[1] == 4 &&
		b.ctx.moveset[1] == 4, "Free Play: HEAT against KAPO on its stage (stage %d)", b.stage);
	int ticks = 0;
	while (b.phase != BUST_PHASE_DONE && ticks < 40000) {
		bust_battle_set_pad(&b, 0); bust_battle_tick(&b); ticks++;
	}
	CHECK(b.phase == BUST_PHASE_DONE && b.result == BUST_ROUND_LOST && b.cd_state == 0 && b.ladder.cursor == 0 && b.ctx.score[1] > 0,
		"the round ends lost, no countdown, the ladder unmoved (result %d, cd %d, CPU %d)", b.result, b.cd_state, b.ctx.score[1]);
	/* both dancers hold their result clip's last pose under the prompt (the port's: no idle comes back) */
	{
		int pose0[2], pose1[2];
		for (int p = 0; p < 2; p++) {
			int c, f1, bl; f32 fr; bust_battle_dancer_pose(&b, p, &c, &pose0[p], &f1, &fr, &bl);
		}
		bool const result_clips = b.dancer[0].anim >= 0x8c && b.dancer[1].anim >= 0x8c;
		for (int t = 0; t < 300; t++) {
			bust_battle_set_pad(&b, 0); bust_battle_tick(&b);
		}
		for (int p = 0; p < 2; p++) {
			int c, f1, bl; f32 fr; bust_battle_dancer_pose(&b, p, &c, &pose1[p], &f1, &fr, &bl);
		}
		CHECK(result_clips && pose0[0] == pose1[0] && pose0[1] == pose1[1], "the result poses hold (anims %#x %#x, keys %d %d -> %d %d)",
			b.dancer[0].anim, b.dancer[1].anim, pose0[0], pose0[1], pose1[0], pose1[1]);
	}
	bust_battle_free(&b);
}

/* The attract battle (mode 7): the chart row's first byte is the stage and player 1's dancer, player 0 a different one,
 * both CPU driven: in 1500 ticks (the demo's length) both sides score with no pad at all. */
static void test_demo(bust_assets *const a)
{
	for (int row = 0; row < 4; row++) {
		bust_battle_state b;
		bust_battle_start_demo(&b, a, 11 + (u32)row, row);
		int const stage = b.data.ladder[row][0];
		CHECK(b.demo && b.stage == stage && b.ladder.moveset[1] == stage && b.ladder.moveset[0] != stage && b.ladder.moveset[0] < 10,
			"demo row %d: stage %d, dancers %d / %d", row, b.stage, b.ladder.moveset[0], b.ladder.moveset[1]);
		for (int t = 0; t < 0x5dc && b.phase != BUST_PHASE_DONE; t++) {
			bust_battle_set_pad(&b, 0); bust_battle_tick(&b);
		}
		CHECK(b.ctx.score[0] > 0 && b.ctx.score[1] > 0, "demo row %d: both CPU sides score (%d - %d)", row, b.ctx.score[0], b.ctx.score[1]);
		bust_battle_free(&b);
	}
}

/* Two idle versus players end level: end_machine state 0x14/0x15 (both droop, the round ends with the clip). */
static void test_versus_tie(bust_assets *const a)
{
	bust_battle_state b;
	bust_battle_start_versus(&b, a, 7, 2, 2, 0, 0, 2);
	int ticks = 0;
	bool saw_tie = false;
	while (b.phase != BUST_PHASE_DONE && ticks < 40000) {
		bust_battle_set_pad(&b, 0);
		bust_battle_set_pad2(&b, 0);
		bust_battle_tick(&b);
		if (b.phase == BUST_PHASE_RESULT && b.tie) {
			saw_tie = true;
		}
		ticks++;
	}
	CHECK(b.phase == BUST_PHASE_DONE && b.ctx.score[0] == 0 && b.ctx.score[1] == 0, "idle players end 0 - 0 (%d - %d)", b.ctx.score[0], b.ctx.score[1]);
	CHECK(saw_tie && b.tie, "the level score takes the tie path");
	bust_battle_free(&b);
}

/* The alternate song (alt_song_flag): chart stage + 12, XA channel stage + 0x10, the base stage's move codes. */
static void test_alt_song(bust_assets *const a)
{
	bust_chart_header h;
	CHECK(bust_chart_header_get(19, &h) && h.start_tick == 890 && h.total_ticks == 6142 && h.beats == 272, "chart 19 is KITY's alternate");
	CHECK(bust_chart_alt_music_channel(7, false) == 7 && bust_chart_alt_music_channel(7, true) == 0x17, "channel +0x10");
	CHECK(bust_chart_stream_length(19) == bust_chart_stream_length(7) && bust_chart_stream_level(19, 1) == bust_chart_stream_level(7, 1), "the alternate chart shares the codes");
	bust_battle_set_alt_song(true);
	bust_battle_state b;
	bust_battle_start_versus(&b, a, 7, 2, 2, 0, 0, 7);
	CHECK(b.chart == 19 && b.clock.start_tick == 890, "the round runs the alternate chart (%d, start %u)", b.chart, b.clock.start_tick);
	bust_battle_free(&b);
	bust_battle_set_alt_song(false);
	bust_battle_start_versus(&b, a, 7, 2, 2, 0, 0, 7);
	CHECK(b.chart == 7 && b.clock.start_tick == 723, "and the base chart without the flag (%d, start %u)", b.chart, b.clock.start_tick);
	bust_battle_free(&b);
}

/* The EXE's alternate clips depend on the dancer's current clip; two-part moves have two clips. */
static void test_animmap(void)
{
	CHECK(bust_anim_clip_in_context(5, 0) == 5, "move 5 (E) plays clip 5 from the neutral");
	CHECK(bust_anim_clip_in_context(5, 3) == 6, "move 5 (E) plays its alternate, clip 6, after clip 3 (C)");
	CHECK(bust_anim_clip_in_context(8, 6) == 10, "move 8 (H) after clip 6 plays 10");
	CHECK(bust_anim_clip_in_context(8, 7) == 9, "move 8 (H) after clip 7 plays 9");
	CHECK(bust_anim_clip_in_context(0x6a, 3) == bust_anim_clip_for_id(0x6a), "states have no alternates");
	CHECK(bust_anim_pair_first(200) == 71 && bust_anim_pair_second(200) == 72, "pair 200: clips 71 then 72");
	CHECK(bust_anim_pair_first(202) == 75 && bust_anim_pair_second(202) == 76, "pair 202: clips 75 then 76");
	CHECK(bust_anim_pair_first(203) == -1 && bust_anim_pair_first(50) == -1, "unused pair entries and other ids are not pairs");
}

/* Drawn between ticks (battle.h render_sub): the clip sampled at 0.999 of the way to the next tick is where the next tick's
 * sample starts, for every clip that goes on into that tick (a new clip, or a restart, may jump). */
static void test_pose_between_ticks(bust_assets *const a)
{
	bust_battle_state b;
	bust_battle_start(&b, a, 7, 2, 1, 2);
	int checked = 0, off = 0;
	f32 worst = 0.0f;
	for (int t = 0; t < 3000 && b.phase != BUST_PHASE_DONE; t++) {
		int c0[2], s0[2];
		f32 late[2];
		for (int p = 0; p < 2; p++) {
			int f0, f1, bl;
			f32 fr;
			bust_battle_dancer_pose_at(&b, p, 0.999f, &c0[p], &f0, &f1, &fr, &bl);
			late[p] = (f32)f0 + (f32)(f1 - f0) * fr;
			s0[p] = (int)b.dancer[p].start_tick;
		}
		bust_battle_set_pad(&b, 0);
		bust_battle_tick(&b);
		for (int p = 0; p < 2; p++) {
			int c, f0, f1, bl;
			f32 fr;
			bust_battle_dancer_pose(&b, p, &c, &f0, &f1, &fr, &bl);
			if (c != c0[p] || (int)b.dancer[p].start_tick != s0[p]) {
				continue;
			}
			f32 const now = (f32)f0 + (f32)(f1 - f0) * fr, d = fabsf(now - late[p]);
			if (now < late[p] - 0.5f) {
				continue;   /* a loop's wrap */
			}
			checked++;
			if (d > worst) {
				worst = d;
			}
			if (d > 0.05f) {
				off++;
			}
		}
	}
	CHECK(checked > 1000 && off == 0, "a draw just before a tick samples the clip where the tick does (%d checked, %d off, worst %.3f keys)",
		checked, off, worst);
	bust_battle_free(&b);
}

/* The effects drawn between game frames (battle.h fx_next): the copy run ahead lists the sprites the next game frame does
 * (same cells, places within 8 units: its root is the dancer's next step guessed), and drawing leaves the effect, the
 * generator and the sprites of the game as they are. */
static void test_fx_ahead(bust_assets *const a)
{
	bust_battle_state b;
	bust_battle_start(&b, a, 7, 2, 1, 2);
	for (int t = 0; t < 600; t++) {
		bust_battle_set_pad(&b, 0); bust_battle_tick(&b);
	}
	bust_fx_start(&b.fx[0], 8, b.dancer[0].pos, BUST_FX_INTENSITY, 0, false, &b.ctx.rng);
	int frames = 0, matched = 0, cells_off = 0;
	s32 worst = 0;
	bool untouched = true;
	for (int t = 0; t < 120; t++) {
		bust_fx_sprite next[BUST_FX_SPRITES];
		int const nn = b.fx_next_count[0];
		memcpy(next, b.fx_next[0], sizeof next);
		bool const frame = ((b.clock.tick + 1) & 1) == 0;
		bust_battle_set_pad(&b, 0);
		bust_battle_tick(&b);
		/* a draw half-way: the game's effect stays */
		bust_rng const rng0 = b.ctx.rng;
		int const n0 = b.fx_sprite_count[0];
		b.render_sub = 0.5f;
		for (int i = 0; i < n0; i++) {
			(void)bust_battle_fx_sprite_at(&b, 0, i);
		}
		bust_fx_ring ring;
		(void)bust_battle_fx_ring_at(&b, 0, &ring);
		b.render_sub = 0.0f;
		if (b.ctx.rng.state != rng0.state || b.fx_sprite_count[0] != n0) {
			untouched = false;
		}
		if (!frame || !nn) {
			continue;
		}
		frames++;
		if (nn != b.fx_sprite_count[0]) {
			continue;
		}
		matched++;
		for (int i = 0; i < nn; i++) {
			bust_fx_sprite const *const x = &next[i], *const y = &b.fx_sprites[0][i];
			if (x->u != y->u || x->v != y->v || x->clut_row != y->clut_row) {
				cells_off++; continue;
			}
			s32 const d = abs(x->x - y->x) + abs(x->y - y->y) + abs(x->z - y->z);
			if (d > worst) {
				worst = d;
			}
		}
	}
	CHECK(frames > 20 && matched * 10 >= frames * 9 && cells_off == 0 && worst <= 8 && untouched,
		"the effect run ahead is the next frame's (%d frames, %d matched, %d cells off, worst %d units; game untouched %d)",
		frames, matched, cells_off, worst, untouched);
	bust_battle_free(&b);
}

/* A step's press on side 0's pad history: the step held one entry, then released. */
static void press_step(bust_battle_state *const b, u8 const step)
{
	bust_pad_push(&b->ctx.pad[0], step & 0xf0 ? (u16)(step << 8) : (u16)(step << 4));
	bust_pad_push(&b->ctx.pad[0], 0);
}

/* ENTERED STEPS (battle.h bust_battle_steps_entered): a press counts only if the next confirm's window will still hold it,
 * and the confirm's own step is never marked. */
static void test_steps_entered(bust_assets *const a)
{
	bust_battle_state b;
	bust_battle_start(&b, a, 7, 2, 1, 2);
	b.human = 0;
	int t = 0;
	while (t < 6000 && !(b.ctx.gate & BUST_BG_CONFIRM)) {
		bust_battle_set_pad(&b, 0); bust_battle_tick(&b); t++;
	}
	CHECK(t < 6000, "a confirm comes");
	static u8 const row[4] = { 0x10, 0x20, 0x40, 2 };   /* up, right, down, then the confirm's circle */
	b.hud_count[0] = 1;
	b.hud[0][0].steps.len = 4;
	memcpy(b.hud[0][0].steps.step, row, sizeof row);
	bust_steps const *const st = &b.hud[0][0].steps;
	int const window = (int)b.ctx.pad_match_param + b.ctx.pad_scan_skip;
	int const ahead = (int)bust_beat_next_confirm(&b.clock) - (int)b.clock.tick;
	CHECK(ahead > window, "just past a confirm, the next one (%d ticks) is further than the match window (%d)", ahead, window);

	bust_battle_state c = b;
	press_step(&c, row[0]);   /* the previous move's last arrow, the new row's first */
	CHECK(bust_match_progress(&c.ctx.pad[0], st, window) == 1, "a match at this tick would take the press");
	CHECK(bust_battle_steps_entered(&c, 0, 0) == 0, "the next confirm's will not: not marked (%d)", bust_battle_steps_entered(&c, 0, 0));

	c = b;
	c.clock.tick = bust_beat_next_confirm(&c.clock) - 8;
	press_step(&c, row[0]);
	CHECK(bust_battle_steps_entered(&c, 0, 0) == 1, "a press the confirm will see is marked (%d)", bust_battle_steps_entered(&c, 0, 0));
	for (int i = 1; i < 4; i++) {
		press_step(&c, row[i]);
	}
	CHECK(bust_match_progress(&c.ctx.pad[0], st, window) == 4, "the whole row pressed");
	CHECK(bust_battle_steps_entered(&c, 0, 0) == 3, "the confirm's step is never marked (%d)", bust_battle_steps_entered(&c, 0, 0));
	bust_battle_free(&b);
}

/* ATTACK BUTTON's rule (battle.h bust_battle_attack_ready): the attack's face is Triangle (the free list's slot 7, code 110); it
 * is ready in a free section with stock and room before the section's end, and each of those taken away turns it off. */
static void test_attack_ready(bust_assets *const a)
{
	bust_battle_state b;
	bust_battle_start(&b, a, 7, 2, 1, 2);
	CHECK(bust_battle_code_face(&b, 0, BUST_CODE_ATTACK) == 1 && bust_battle_code_face(&b, 1, BUST_CODE_ATTACK) == 1, "the attack is Triangle's");
	CHECK(bust_battle_code_face(&b, 0, 0x7fff) == 0 && bust_battle_code_face(&b, 2, BUST_CODE_ATTACK) == 0, "no face for no code, nor for no side");
	CHECK(bust_battle_attack_button_side(&b, b.human) && !bust_battle_attack_button_side(&b, 1 - b.human), "the human's side shows it, the CPU's not");
	int t = 0;
	while (t < 6000 && !(BUST_BG_TURN(b.ctx.gate) == 0 && b.ctx.beat_countdown >= 5 && b.ctx.ps[0].energy > 0 && !(b.ctx.ps[0].flags & (BUST_PF_WINDUP | BUST_PF_SPECIAL_DONE)))) {
		bust_battle_set_pad(&b, 0); bust_battle_tick(&b); t++;
	}
	CHECK(t < 6000, "a free section with room comes");
	CHECK(bust_battle_attack_ready(&b, 0), "ready in a free section with stock and room");
	bust_battle_state c = b;
	c.ctx.ps[0].energy = 0;
	CHECK(!bust_battle_attack_ready(&c, 0), "no stock: not ready");
	c = b; c.ctx.beat_countdown = 4;
	CHECK(!bust_battle_attack_ready(&c, 0), "too late in the section: not ready");
	c = b; c.ctx.gate = (c.ctx.gate & ~(u32)BUST_BG_TURN_MASK) | (2u << 2);
	CHECK(!bust_battle_attack_ready(&c, 0), "the opponent's solo: not ready");
	c = b; c.ctx.ps[0].flags |= BUST_PF_WINDUP;
	CHECK(!bust_battle_attack_ready(&c, 0), "in wind-up: not ready");
	c = b; c.tutorial = true; c.tut_attack_off[0] = true;
	CHECK(!bust_battle_attack_ready(&c, 0), "the Tutorial's attacks off: not ready");
	bust_battle_free(&b);
}

int main(int const argc, char **const argv)
{
	if (argc < 2 || !argv[1][0]) {
		printf("no disc tree; skipped\nOK\n"); return 0;
	}
	bust_assets *const a = bust_assets_open(argv[1]);
	bust_exe exe;
	if (!a || !bust_exe_open(&exe, a)) {
		printf("no SCES_013.13; skipped\nOK\n"); return 0;
	}
	if (!bust_content_ensure_default(a)) {
		printf("FAIL: the content scripts\n"); return 1;
	}

	test_animmap();
	test_intro(a);
	test_practice(a);
	test_last_bar(a);
	test_ending_timing(a);
	test_free_play(a);
	test_loss_prompt(a);
	test_pose_between_ticks(a);
	test_fx_ahead(a);
	test_versus(a);
	test_versus_tie(a);
	test_demo(a);
	test_alt_song(a);
	test_attack_ready(a);
	test_steps_entered(a);

	/* The human plays dancer 2 on the FRIE stage (stage 2): a mirror match. */
	bust_battle_state b;
	bust_battle_start(&b, a, 7, 2, 1, 2);
	CHECK(b.rules && b.stage == 2 && b.ladder.alt_costume[1] == 1, "started: stage %d mirror %d", b.stage, b.ladder.alt_costume[1]);
	CHECK(b.ctx.ai_counter == 0x14, "difficulty 1 seeds the counter with 0x14");
	for (int m = 0; m < BUST_EXE_DANCERS; m++) {
		CHECK(b.data.name[m][0] != 0, "dancer %d has a name plate from the EXE", m);
	}
	int th = 0, tc = 0, tf = 0;
	int ticks = run_round(&b, true, &th, &tc, &tf);
	printf("  round: %d ticks, confirm pulses: %d free, %d human, %d cpu; scores %d - %d; result %d\n", ticks, tf, th, tc,
		b.ctx.score[0], b.ctx.score[1], b.result);
	CHECK(b.phase == BUST_PHASE_DONE, "the round ends");
	/* Stage 2's stream: 1/16 2/16 0/64 2/16 1/16 beats = 4 + 4 + 4 + 4 pulses of turns, the rest free
	 * (the 65-beat lead-in, the 64-beat middle and the tail after the -1 marker); 66 bars in all. */
	CHECK(th == 8 && tc == 8 && tf + th + tc == 66, "pulses by turn: %d free, %d human, %d cpu", tf, th, tc);
	CHECK(b.ctx.score[0] > 0, "a circle before each pulse scores in the free sections");
	CHECK(b.ctx.score[1] > 0, "the computer scores");
	/* The decision is the original's comparison. */
	bool const ahead = (b.ctx.ps[0].flags & BUST_PF_AHEAD) != 0;
	CHECK(ahead == (b.ctx.score[1] < b.ctx.score[0]), "ahead flag = strictly more points (tie goes to the computer)");
	CHECK((b.result == BUST_ROUND_NEXT) == ahead, "a win steps the ladder");

	/* A human who never presses loses to a computer that scored. */
	bust_battle_free(&b);
	bust_battle_start(&b, a, 7, 2, 1, 2);
	th = tc = tf = 0;
	run_round(&b, false, &th, &tc, &tf);
	CHECK(b.phase == BUST_PHASE_DONE && b.ctx.score[0] == 0, "no input, no points (%d)", b.ctx.score[0]);
	CHECK(b.result == (b.ctx.score[1] > 0 ? BUST_ROUND_LOST : BUST_ROUND_LOST), "an idle human does not win");
	CHECK(b.ladder.cursor == 0, "a loss does not step the ladder");
	/* The human behind gets the continue countdown: 499 ticks and a 100-tick tail after the clips. */
	CHECK(b.clock.tick - b.result_tick >= 599, "the continue countdown ran (%u ticks of result)", b.clock.tick - b.result_tick);

	/* The bonus finale: 50000+ points, level 6, ahead. */
	bust_battle_free(&b);
	bust_battle_start(&b, a, 7, 2, 1, 2);
	{
		int n = 0, seen_song = -1, seen_cheer = 0, fade = 0, held_frames = 0, moved_in_idle = 0, last_f0 = -1, idle_ticks = 0;
		bool no_countdown = true, parked = false, clock_restarted = false;
		bool near_before = bust_battle_finale_near(&b), near_play = false, near_due = false, near_on = false;
		while (b.phase != BUST_PHASE_DONE && n < 40000) {
			if (b.phase == BUST_PHASE_PLAY) {
				b.ctx.score[0] = 60000; b.ctx.gauge[0] = 0x6400; b.ctx.ps[0].level = 6;
				near_play = bust_battle_finale_near(&b);
			}   /* the level follows the gauge */
			near_due = near_due || (b.fin_due && b.fin_state == 0 && bust_battle_finale_near(&b));
			near_on = near_on || (b.fin_state != 0 && bust_battle_finale_near(&b));
			if (b.song_request >= 0) {
				seen_song = b.song_request, b.song_request = -1;
			}
			if (b.fin_state == 4 && b.dancer[0].anim >= 0xa0) {
				seen_cheer = b.dancer[0].length == 0x2e9 && b.dancer[0].blend_cap == 0x1000 ? 1 : -1;
			}
			if (b.music_fade_request == 0x50) {
				fade = 1;
			}
			if (b.cd_state) {
				no_countdown = false;
			}
			if (b.fin_state == 4 && b.fin_parked) {
				parked = true;
			}
			if (b.fin_state == 4 && b.fin_music_clock >= 0x5d && b.fin_music_clock < 0x80) {
				clock_restarted = true;
			}
			if (b.fin_state == 5) {
				/* DS_FINALE_IDLE: the cheer's last pose is held (no new clip) until the song ends */
				int clip, f0, f1, bl; f32 fr;
				bust_battle_dancer_pose(&b, 0, &clip, &f0, &f1, &fr, &bl);
				if (last_f0 >= 0 && f0 != last_f0) {
					moved_in_idle++;
				}
				if (b.dancer[0].anim >= 0xa0) {
					held_frames++;
				}
				last_f0 = f0;
				if (++idle_ticks > 200) {
					b.music_ended = true;
				}
			}
			bust_battle_set_pad(&b, 0);
			bust_battle_tick(&b);
			n++;
		}
		CHECK(!near_before && near_play && near_due && !near_on,
			"the finale is near from the score and level that bring it until it starts (%d %d %d %d)", near_before, near_play, near_due, near_on);
		CHECK(parked, "the other player is parked (DS_DONE) once the cheer starts");
		CHECK(clock_restarted, "the finale's music clock restarts with its song");
		CHECK(held_frames > 150 && moved_in_idle == 0, "the cheer's last pose is held after it ends (%d ticks, %d moves)", held_frames, moved_in_idle);
		CHECK(b.phase == BUST_PHASE_DONE && b.result == BUST_ROUND_NEXT, "the finale round is won");
		CHECK(seen_song == 0xe, "the finale opens song 0xe (%d)", seen_song);
		CHECK(seen_cheer == 1, "the cheer clip plays over 0x2e9 ticks, uncapped (dancer_cmd's duration)");
		CHECK(fade, "the 0x50 fade follows the cheer");
		CHECK(no_countdown && b.fin_state == 6, "no continue countdown; the finale ended (%d)", b.fin_state);
	}

	/* Start skips the finale: pressed once the cheer runs, the round is won once the skip's fade
	 * (BUST_FIN_SKIP_TICKS) has run. */
	bust_battle_free(&b);
	bust_battle_start(&b, a, 7, 2, 1, 2);
	{
		int n = 0, cheer_n = -1, done_n = -1;
		u32 pad = 0;
		while (b.phase != BUST_PHASE_DONE && n < 40000) {
			if (b.phase == BUST_PHASE_PLAY) {
				b.ctx.score[0] = 60000; b.ctx.gauge[0] = 0x6400; b.ctx.ps[0].level = 6;
			}   /* the level follows the gauge */
			if (b.song_request >= 0) {
				b.song_request = -1;
			}
			if (b.fin_state == 4 && cheer_n < 0) {
				cheer_n = n;
			}
			pad = cheer_n >= 0 && n == cheer_n + 10 ? BUST_PAD_START : 0;
			bust_battle_set_pad(&b, pad);
			bust_battle_tick(&b);
			if (b.fin_state == 6 && done_n < 0) {
				done_n = n;
			}
			n++;
		}
		CHECK(cheer_n >= 0 && done_n == cheer_n + 10 + BUST_FIN_SKIP_TICKS - 1 && b.result == BUST_ROUND_NEXT, "Start skips the finale (cheer %d, ended %d)", cheer_n, done_n);
	}
	/* Any face button skips from the finale's opening, before the cheer */
	bust_battle_free(&b);
	bust_battle_start(&b, a, 7, 2, 1, 2);
	{
		int n = 0, open_n = -1, done_n = -1;
		bool cheered = false;
		while (b.phase != BUST_PHASE_DONE && n < 40000) {
			if (b.phase == BUST_PHASE_PLAY) {
				b.ctx.score[0] = 60000; b.ctx.gauge[0] = 0x6400; b.ctx.ps[0].level = 6;
			}   /* the level follows the gauge */
			if (b.song_request >= 0) {
				b.song_request = -1;
			}
			if (b.fin_state == 3 && open_n < 0) {
				open_n = n;
			}
			if (b.fin_state == 4) {
				cheered = true;
			}
			bust_battle_set_pad(&b, open_n >= 0 && n == open_n + 5 ? BUST_PAD_CIRCLE : 0);
			bust_battle_tick(&b);
			if (b.fin_state == 6 && done_n < 0) {
				done_n = n;
			}
			n++;
		}
		CHECK(open_n >= 0 && done_n == open_n + 5 + BUST_FIN_SKIP_TICKS - 1 && !cheered && b.result == BUST_ROUND_NEXT, "Circle skips the finale's opening (%d, %d)", open_n, done_n);
	}
	/* A press in the result's reaction that leads into the finale (still fin_state 0; this harness's reaction is two ticks)
	 * skips it too, fading out */
	bust_battle_free(&b);
	bust_battle_start(&b, a, 7, 2, 1, 2);
	{
		int n = 0, due_n = -1, done_n = -1, fades = 0, last_fade = -1;
		bool opened = false, monotone = true;
		while (b.phase != BUST_PHASE_DONE && n < 40000) {
			if (b.phase == BUST_PHASE_PLAY) {
				b.ctx.score[0] = 60000; b.ctx.gauge[0] = 0x6400; b.ctx.ps[0].level = 6;
			}   /* the level follows the gauge */
			if (b.song_request >= 0) {
				if (due_n >= 0) {
					opened = true;
				}
				b.song_request = -1;
			}
			if (b.fin_due && b.fin_state == 0 && due_n < 0) {
				due_n = n;
			}
			bust_battle_set_pad(&b, due_n >= 0 && n == due_n + 1 ? BUST_PAD_CROSS : 0);
			bust_battle_tick(&b);
			int const f = bust_battle_skip_fade(&b);
			if (f > 0) {
				fades++;
				if (f < last_fade) {
					monotone = false;
				}
				last_fade = f;
			}
			if (b.fin_state == 6 && done_n < 0) {
				done_n = n;
			}
			n++;
		}
		CHECK(due_n >= 0 && done_n == due_n + 1 + BUST_FIN_SKIP_TICKS - 1 && !opened && b.result == BUST_ROUND_NEXT,
			"Cross in the reaction skips the finale (%d, %d, song %d)", due_n, done_n, opened);
		CHECK(monotone && last_fade == 255 && fades >= BUST_FIN_SKIP_TICKS - 2, "the skip fades to black (%d ticks, last %d)", fades, last_fade);
	}
	/* In Free Play no stage follows: the skip ends the finale at once, with no fade (the round's prompt shows over the stage) */
	bust_battle_free(&b);
	bust_battle_start(&b, a, 7, 2, 1, 2);
	b.free_play = true;
	{
		int n = 0, cheer_n = -1, done_n = -1, fades = 0;
		while (b.phase != BUST_PHASE_DONE && n < 40000) {
			if (b.phase == BUST_PHASE_PLAY) {
				b.ctx.score[0] = 60000; b.ctx.gauge[0] = 0x6400; b.ctx.ps[0].level = 6;
			}   /* the level follows the gauge */
			if (b.song_request >= 0) {
				b.song_request = -1;
			}
			if (b.fin_state == 4 && cheer_n < 0) {
				cheer_n = n;
			}
			bust_battle_set_pad(&b, cheer_n >= 0 && n == cheer_n + 10 ? BUST_PAD_START : 0);
			bust_battle_tick(&b);
			if (bust_battle_skip_fade(&b) > 0) {
				fades++;
			}
			if (b.fin_state == 6 && done_n < 0) {
				done_n = n;
			}
			n++;
		}
		CHECK(cheer_n >= 0 && done_n == cheer_n + 10 && fades == 0, "Free Play's skip ends the finale at once, unfaded (cheer %d, ended %d, %d faded)", cheer_n, done_n, fades);
	}

	/* Start in the countdown asks for a retry: the same round again, nothing stepped. */
	bust_battle_free(&b);
	bust_battle_start(&b, a, 7, 2, 1, 2);
	{
		int n = 0;
		u32 prev = 0;
		while (b.phase != BUST_PHASE_DONE && n < 40000) {
			u32 const held = (b.cd_state == 1 && prev == 0) ? BUST_PAD_START : 0;
			prev = held;
			bust_battle_set_pad(&b, held);
			bust_battle_tick(&b);
			n++;
		}
		CHECK(b.phase == BUST_PHASE_DONE && b.result == BUST_ROUND_RETRY, "Start in the countdown is a retry (%d)", b.result);
		CHECK(b.cd_state == 3 && b.cd_step > 400, "the retry is at once, no 100-frame tail (0x800207d4: mode_stage 2; step %d)", (int)b.cd_step);
		CHECK(b.ladder.cursor == 0, "a retry does not step the ladder");
	}

	/* The countdown steps once a game frame: 500 frames (1000 ticks), a digit every 100 ticks, then a 100-frame tail (the
	 * real Japanese game: digit 9 / 5 / 1 at 400-vblank intervals, .claude/docs/mechanics/Enthusiasm.md). */
	bust_battle_free(&b);
	bust_battle_start(&b, a, 7, 2, 1, 2);
	{
		u32 t1 = 0, t2 = 0, t3 = 0;
		int n = 0;
		while (b.phase != BUST_PHASE_DONE && n < 40000) {
			bust_battle_set_pad(&b, 0);
			bust_battle_tick(&b);
			if (b.cd_state == 1 && !t1) {
				t1 = b.clock.tick;
			}
			if (b.cd_state == 2 && !t2) {
				t2 = b.clock.tick;
			}
			if (b.cd_state == 3 && !t3) {
				t3 = b.clock.tick;
			}
			n++;
		}
		CHECK(t1 && t2 - t1 >= 998 && t2 - t1 <= 1002 && t3 - t2 >= 199 && t3 - t2 <= 203,
			"the countdown runs 1000 ticks and its tail 200 (%u, %u)", t2 - t1, t3 - t2);
	}

	/* Cross takes 50 frames off the count a press. */
	bust_battle_free(&b);
	bust_battle_start(&b, a, 7, 2, 1, 2);
	{
		int n = 0;
		while (b.phase != BUST_PHASE_DONE && n < 40000) {
			bust_battle_set_pad(&b, (b.cd_state == 1 && (n & 1)) ? BUST_PAD_CROSS : 0);
			bust_battle_tick(&b);
			n++;
		}
		CHECK(b.phase == BUST_PHASE_DONE && b.clock.tick - b.result_tick < 400, "mashing Cross shortens the countdown (%u ticks)", b.clock.tick - b.result_tick);
	}

	/* A win: the ladder steps, the next round starts on the ladder's opponent. */
	bust_battle_free(&b);
	bust_battle_start(&b, a, 7, 2, 1, -1);
	int const first = b.stage;
	CHECK(first == bust_ladder_peek(&b.ladder, &b.data), "the unforced first opponent is the ladder's");
	th = tc = tf = 0;
	b.ctx.ai_counter = 0xf0;   /* the AI counter is one byte: an in-round value is clamped by the next frame */
	run_round(&b, false, &th, &tc, &tf);
	b.ctx.score[0] = 1000000;   /* force the comparison's outcome for the step */
	u8 const clamped = b.ctx.ai_counter;
	CHECK(clamped <= 99 && clamped == b.ladder.ai_level, "the in-round counter is clamped (%d, ladder %d)", clamped, b.ladder.ai_level);
	b.phase = BUST_PHASE_SONG_END;
	b.dancer[0].finished = b.dancer[1].finished = false;
	for (int p = 0; p < 2; p++) {
		b.dancer[p].looping = false; b.dancer[p].start_tick = b.clock.tick; b.dancer[p].length = 1; b.end_state[p] = 0;
	}
	for (int i = 0; i < 3000 && b.phase != BUST_PHASE_DONE; i++) {
		bust_battle_tick(&b);   /* the result phase: the clips and 60 ticks */
	}
	CHECK(b.phase == BUST_PHASE_DONE && b.result == BUST_ROUND_NEXT && b.ladder.cursor == 1, "a win steps the cursor (%d)", b.ladder.cursor);
	CHECK(b.ladder.ai_level >= (u8)(clamped + 66) && b.ladder.ai_level < 0xf0, "the round's counter carries into the ladder (%d from %d)", b.ladder.ai_level, clamped);
	int const next = bust_battle_next_round(&b);
	CHECK(b.ctx.ai_counter == b.ladder.ai_level, "the next round starts on the carried counter (%d vs %d)", b.ctx.ai_counter, b.ladder.ai_level);
	CHECK(next >= 0 && next == b.stage && b.phase == BUST_PHASE_PLAY && b.ctx.score[0] == 0, "the next round starts: opponent %d", next);
	bust_battle_free(&b);
	bust_assets_close(a);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
