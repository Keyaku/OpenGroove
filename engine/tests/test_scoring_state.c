/* test_scoring_state.c — the battle context's own bookkeeping (game/scoring.h), on hand-made tables and a hand-made clock: the
 * PsyQ rand's range and determinism, the event list's cap, the beat table's helpers (ticks to a beat, the match window), the
 * flag algebra of player_reset and the beat housekeeping, the gauge's level thresholds at their edges. No disc. */
#include <stdio.h>
#include <string.h>

#include "../src/game/scoring.h"

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

static bust_data data;

static void test_rand(void)
{
	bust_rng a, b;
	bust_rng_seed(&a, 1234);
	bust_rng_seed(&b, 1234);
	int same = 1, lo = 1 << 30, hi = -1;
	long sum = 0;
	for (int i = 0; i < 20000; i++) {
		s32 const x = bust_rand(&a), y = bust_rand(&b);
		if (x != y) {
			same = 0;
		}
		if (x < lo) {
			lo = x;
		}
		if (x > hi) {
			hi = x;
		}
		sum += x;
	}
	CHECK(same, "the same seed gives the same sequence");
	CHECK(lo >= 0 && hi <= 0x7fff && lo < 200 && hi > 32500, "the range 0..32767 (%d..%d)", lo, hi);
	CHECK(sum / 20000 > 15500 && sum / 20000 < 17300, "the mean is mid-range (%ld)", sum / 20000);
	bust_rng c;
	bust_rng_seed(&a, 1234);
	bust_rng_seed(&c, 1235);
	CHECK(bust_rand(&a) != bust_rand(&c), "another seed, another first value");
	bust_rng_seed(&a, 1);
	CHECK(bust_rand(&a) == 16838, "seed 1's first value");
	/* the low bits mod 8, which pick an idle pose, reach every value */
	int seen[8] = { 0 };
	bust_rng_seed(&a, 7);
	for (int i = 0; i < 400; i++) {
		seen[bust_rand(&a) % 8]++;
	}
	int all = 1;
	for (int i = 0; i < 8; i++) {
		if (!seen[i]) {
			all = 0;
		}
	}
	CHECK(all, "rand %% 8 takes every value");
}

static void test_context(void)
{
	bust_beat_clock clk;
	bust_region_set(BUST_REGION_PAL);
	/* onsets at 100 + 24 k: 100 124 148 172 196 ... */
	memset(&clk, 0, sizeof clk);
	clk.start_tick = 100;
	clk.total_ticks = 24 * 64;
	clk.beats = 64;
	clk.threshold = 4;
	bust_battle_ctx c;
	bust_ctx_init(&c, &data, &clk);
	CHECK(c.data == &data && c.clock == &clk && c.pad_scan_frames == 10 && c.ev_count == 0 && c.gate == 0, "init binds the tables and the clock");
	CHECK(c.ps[0].energy == 2 && c.ps[1].energy == 2 && c.ps[0].level == 0, "init: two attack bars, level 0");
	CHECK(c.score[0] == 0 && c.gauge[1] == 0 && c.ai_counter == 0, "init clears the scores");
	/* the match window: (t4 - t3) / 2 + (t3 - t0) = 12 + 72 */
	CHECK(bust_ctx_match_param(&clk) == 84 && c.pad_match_param == 84, "the match window %d", c.pad_match_param);
	/* ticks to a beat: beat_times[counter + k] - snapshot + 5 */
	c.beat_counter = 2;
	c.snapshot = 130;
	CHECK(bust_ctx_ticks_to_beat(&c, 0) == 100 + 48 - 130 + 5 && bust_ctx_ticks_to_beat(&c, 3) == 100 + 24 * 5 - 130 + 5, "ticks to a beat (%d, %d)", bust_ctx_ticks_to_beat(&c, 0), bust_ctx_ticks_to_beat(&c, 3));
	/* the event list: appended in order, capped */
	for (int i = 0; i < BUST_EVENTS_MAX + 10; i++) {
		bust_ctx_event(&c, BUST_EV_REACTION, i & 1, i);
	}
	CHECK(c.ev_count == BUST_EVENTS_MAX, "the event list caps at %d (%d)", BUST_EVENTS_MAX, c.ev_count);
	CHECK(c.ev[0].arg == 0 && c.ev[BUST_EVENTS_MAX - 1].arg == BUST_EVENTS_MAX - 1 && c.ev[5].player == 1 && c.ev[5].type == BUST_EV_REACTION, "events keep their order and fields");
}

static void test_flags(void)
{
	bust_beat_clock clk = { .start_tick = 0, .total_ticks = 640, .beats = 64, .threshold = 4 };
	bust_battle_ctx c;
	bust_ctx_init(&c, &data, &clk);
	bust_player_state *const ps = &c.ps[1];
	ps->combo = 5; ps->last_move = 12; ps->chain_state = 3;
	ps->flags = BUST_PF_CHAIN_ACTIVE | BUST_PF_SCORED | BUST_PF_WINDUP | BUST_PF_TURN_DANCER;
	bust_player_reset(&c, 1);
	CHECK(ps->combo == 0 && ps->last_move == 0 && ps->chain_state == 0, "reset clears the combo, the last move and the chain state");
	CHECK(!(ps->flags & BUST_PF_CHAIN_ACTIVE) && (ps->flags & BUST_PF_RESET), "reset drops CHAIN_ACTIVE and raises RESET");
	CHECK((ps->flags & BUST_PF_SCORED) && (ps->flags & BUST_PF_WINDUP) && (ps->flags & BUST_PF_TURN_DANCER), "reset leaves the other flags");
	CHECK(c.ps[0].combo == 0 && c.ps[0].flags == 0, "reset touches one player only");

	/* the housekeeping clears RESET / SCORED / REJECTED; a code edge also the combo and chain */
	ps->combo = 4; ps->chain_state = 2;
	ps->flags = BUST_PF_RESET | BUST_PF_SCORED | BUST_PF_REJECTED | BUST_PF_CHAIN_ACTIVE | BUST_PF_AHEAD;
	c.gate = 0;
	bust_beat_housekeeping(&c, 1);
	CHECK(!(ps->flags & (BUST_PF_RESET | BUST_PF_SCORED | BUST_PF_REJECTED)) && (ps->flags & BUST_PF_AHEAD) && (ps->flags & BUST_PF_CHAIN_ACTIVE), "housekeeping: the three one-beat flags go");
	CHECK(ps->combo == 4 && ps->chain_state == 2, "housekeeping without an edge keeps the combo");
	c.gate = BUST_BG_CODE_EDGE;
	bust_beat_housekeeping(&c, 1);
	CHECK(ps->combo == 0 && ps->chain_state == 0 && !(ps->flags & BUST_PF_CHAIN_ACTIVE) && (ps->flags & BUST_PF_AHEAD), "housekeeping on a code edge drops the combo and the chain");
	CHECK(BUST_BG_TURN(0x0c) == 3 && BUST_BG_TURN(0x04) == 1 && BUST_BG_TURN(0x13) == 0, "the gate word's turn field");
}

static void test_levels(void)
{
	bust_beat_clock clk = { .start_tick = 0, .total_ticks = 640, .beats = 64, .threshold = 4 };
	for (int i = 0; i < 7; i++) {
		data.level_thresh[i] = (s16)(i * 1000);
	}
	bust_battle_ctx c;
	bust_ctx_init(&c, &data, &clk);
	static struct { s32 gauge; int level; } const T[] = {
		{ 0, 0 }, { 999, 0 }, { 1000, 1 }, { 1999, 1 }, { 2000, 2 }, { 5999, 5 }, { 6000, 6 }, { 99999, 6 }, { 3000, 3 },
	};
	for (int i = 0; i < BUST_ARRAY_LEN(T); i++) {
		c.gauge[0] = T[i].gauge;
		bust_refresh_level(&c, 0);
		CHECK(c.ps[0].level == T[i].level, "gauge %d is level %d (got %d)", T[i].gauge, T[i].level, c.ps[0].level);
	}
	/* a gauge below every threshold keeps the old level */
	data.level_thresh[0] = 50;
	c.ps[1].level = 3;
	c.gauge[1] = 10;
	bust_refresh_level(&c, 1);
	CHECK(c.ps[1].level == 3, "a gauge under every threshold changes nothing (%d)", c.ps[1].level);
	/* each player has their own */
	c.gauge[1] = 4500;
	bust_refresh_level(&c, 1);
	CHECK(c.ps[1].level == 4 && c.ps[0].level == 3, "player 1's level follows player 1's gauge (%d)", c.ps[1].level);
}

int main(void)
{
	printf("test: the battle context's bookkeeping\n");
	test_rand();
	test_context();
	test_flags();
	test_levels();
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
