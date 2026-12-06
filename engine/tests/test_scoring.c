/* test_scoring.c — the two scoring handlers, the player update and the
 * move-id helpers.
 *
 * Expected values are worked out by hand from the EXE's tables and the
 * formulas of decomp/c_80022958_turn.c and decomp/b_8001be08_turn.c:
 *   score[p] += record.score * c        c = max(combo, 1)
 *   gauge[p] += record.enth * 0x100 * (1 + c / 2)
 */
#include "../src/game/region.h"
#include "../src/game/turn.h"
#include "../src/script/content.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

static int has_event(bust_battle_ctx const *const c, int const type)
{
	for (int i = 0; i < c->ev_count; i++) {
		if (c->ev[i].type == type) {
			return 1;
		}
	}
	return 0;
}

int main(int const argc, char **const argv)
{
	{
		/* the charts and the stages are content scripts (CONTENT.md) */
		bust_assets *const ca = bust_assets_open(argc > 1 ? argv[1] : ".");
		if (!ca || !bust_content_ensure_default(ca)) {
			printf("no disc or content; skipped\nOK\n"); return 0;
		}
	}
	/* The move-id helpers against the closed form: plain moves 1..28 sit in
	 * rows of 1, 2, ... 7; row n holds T(n-1)+1 .. T(n). */
	for (int id = 1; id <= 28; id++) {
		int row = 1, tri = 1;
		while (id > tri) {
			row++; tri += row;
		}
		CHECK(bust_move_row_index(id) == id + row, "row index of %d", id);
		CHECK(bust_move_level_info(id) == (row - 1) * 256 + (tri - id), "level info of %d", id);
	}
	for (int id = 0x1d; id <= 0x23; id++) {
		CHECK(bust_move_level_info(id) == 0x723 - id, "special %d level info", id);
		CHECK(bust_move_row_index(id) == -10, "special %d has no row", id);
	}
	CHECK(bust_move_level_info(0) == -1 && bust_move_level_info(0x25) == -1, "out of range");

	bust_exe exe;
	blob eb;
	if (!bust_test_exe_load(&exe, &eb, argc > 1 ? argv[1] : NULL)) {
		printf("no SCES_013.13; the table-driven checks are skipped\n%s\n", failures ? "FAILURES" : "OK");
		return failures ? 1 : 0;
	}
	bust_data d;
	CHECK(bust_data_load(&d, &exe), "tables load");
	bust_beat_clock clk;
	bust_beat_start_stage(&clk, 2);   /* FRIE */
	bust_battle_ctx c;

	/* The rand(): the PsyQ LCG. */
	{
		bust_rng r;
		bust_rng_seed(&r, 1);
		/* 1 * 1103515245 + 12345 = 1103527590; >> 16 = 16838; & 0x7fff = 16838 */
		CHECK(bust_rand(&r) == 16838, "rand #1");
	}

	/* A chain on the player's own turn: 50, 51, 52, 53 of move set 0. */
	bust_ctx_init(&c, &d, &clk);
	c.moveset[0] = 0;
	c.gate = 1u << 2;   /* turn 1: bits 2-3 = 1 */
	bust_score_active_turn(&c, 0, 51);
	CHECK(c.score[0] == 0 && c.ps[0].combo == 0, "a chain cannot start on 51");
	bust_score_active_turn(&c, 0, 50);
	CHECK(c.score[0] == 50 && c.gauge[0] == 2560, "50: %d %d", c.score[0], c.gauge[0]);
	CHECK((c.ps[0].flags & (BUST_PF_CHAIN_ACTIVE | BUST_PF_SCORED)) == (BUST_PF_CHAIN_ACTIVE | BUST_PF_SCORED), "chain flags");
	bust_score_active_turn(&c, 0, 53);
	CHECK(c.score[0] == 50, "53 cannot follow 50");
	bust_score_active_turn(&c, 0, 51);
	CHECK(c.score[0] == 150 && c.ps[0].combo == 1 && c.gauge[0] == 5120, "51: %d %d %d", c.score[0], c.ps[0].combo, c.gauge[0]);
	bust_score_active_turn(&c, 0, 52);
	CHECK(c.score[0] == 150 + 2000 * 2 && c.ps[0].combo == 2, "52: %d", c.score[0]);
	CHECK(c.gauge[0] == 5120 + 3840 + 3840, "52 gauge %d", c.gauge[0]);
	CHECK(!has_event(&c, BUST_EV_HEAT), "no heat at combo 2");
	bust_score_active_turn(&c, 0, 53);
	CHECK(c.score[0] == 4150 + 2500 * 3 && c.score[0] == 11650, "53: %d", c.score[0]);
	CHECK(c.gauge[0] == 20480, "chain gauge %d (0x5000)", c.gauge[0]);
	CHECK(has_event(&c, BUST_EV_HEAT) && has_event(&c, BUST_EV_REACTION), "combo 3 events");

	/* The lead change: gaining past the opponent raises the overtake event. */
	bust_ctx_init(&c, &d, &clk);
	c.gate = 1u << 2;
	c.score[1] = 30;
	bust_score_active_turn(&c, 0, 50);   /* +50 passes 30 */
	CHECK(has_event(&c, BUST_EV_OVERTAKE), "overtake");
	bust_ctx_init(&c, &d, &clk);
	c.gate = 1u << 2;
	c.score[1] = 50;                      /* not strictly below own + 50 */
	bust_score_active_turn(&c, 0, 50);
	CHECK(!has_event(&c, BUST_EV_OVERTAKE), "opp 50 is not below own 0 + gain 50");
	bust_ctx_init(&c, &d, &clk);
	c.gate = 1u << 2;
	c.score[1] = 100;
	bust_score_active_turn(&c, 0, 50);
	CHECK(!has_event(&c, BUST_EV_OVERTAKE), "100 is not below 0 + 50");

	/* A plain code through the move-result handler (record 1: enth 3, score 100). */
	bust_ctx_init(&c, &d, &clk);
	bust_score_move_result(&c, 0, 1);
	CHECK(c.score[0] == 100 && c.gauge[0] == 768, "code 1: %d %d", c.score[0], c.gauge[0]);
	CHECK(c.ps[0].combo == 0 && (c.ps[0].flags & BUST_PF_SCORED), "code 1 starts no combo");
	/* A move above the player's level is refused: code 2 needs level 1. */
	bust_ctx_init(&c, &d, &clk);
	c.ps[0].last_move = 1;
	bust_score_move_result(&c, 0, 2);
	CHECK(c.score[0] == 0 && (c.ps[0].flags & BUST_PF_RESET), "code 2 needs level 1");
	c.ps[0].level = 1;
	c.ps[0].flags = 0;
	c.ps[0].last_move = 1;
	bust_score_move_result(&c, 0, 2);
	CHECK(c.score[0] == d.move[2].score && c.ps[0].combo == 1, "code 2 follows code 1: score %d combo %d", c.score[0], c.ps[0].combo);
	/* A special that is not a continuation is refused. */
	bust_ctx_init(&c, &d, &clk);
	c.ps[0].level = 6;
	c.beat_countdown = 20;
	bust_score_move_result(&c, 0, 30);
	CHECK(c.score[0] == 0, "a special must continue a chain");
	/* The attack needs energy. */
	bust_ctx_init(&c, &d, &clk);
	bust_score_move_result(&c, 0, 110);
	CHECK((c.ps[0].flags & BUST_PF_ATTACK_QUEUED) == 0, "no energy, no attack");
	c.ps[0].energy = 2;
	c.beat_countdown = 20;
	bust_score_move_result(&c, 0, 110);
	CHECK((c.ps[0].flags & BUST_PF_ATTACK_QUEUED) && c.ps[0].energy == 1 && c.ps[0].countdown == 3, "attack queued");
	/* Too late in the beat (beat_countdown + 3 < 8): rejected; PAL arms it (its miss costs g/5 and plays clip 0x7c), the
	 * Japanese edition does not (.claude/docs/decomp/japan.md "The rules"). */
	for (int ja = 0; ja < 2; ja++) {
		bust_region_set(ja ? BUST_REGION_JA : BUST_REGION_PAL);
		bust_ctx_init(&c, &d, &clk);
		c.ps[0].energy = 2;
		c.beat_countdown = 2;
		bust_score_move_result(&c, 0, 110);
		CHECK((c.ps[0].flags & BUST_PF_REJECTED) && !(c.ps[0].flags & BUST_PF_ATTACK_QUEUED), "%s: the late attack is rejected", ja ? "JA" : "PAL");
		CHECK(((c.ps[0].flags & BUST_PF_MOVE_ARMED) == 0) == (ja != 0), "%s: the rejected attack is %sarmed", ja ? "JA" : "PAL", ja ? "not " : "");
	}
	bust_region_set(BUST_REGION_PAL);
	bust_ctx_init(&c, &d, &clk);
	c.ps[0].energy = 2;
	c.beat_countdown = 20;
	bust_score_move_result(&c, 0, 110);

	/* The attack lands on the other player at the confirm pulse, and the
	 * stolen gauge moves 4/5. */
	c.gate = BUST_BG_CONFIRM;
	bust_attack_promote(&c);
	CHECK((c.ps[1].flags & BUST_PF_STEAL_PENDING) && c.ps[1].countdown == 3, "promoted");
	c.gauge[1] = 1000;
	bust_steal_transfer(&c);
	CHECK(c.gauge[1] == 200 && c.gauge[0] == 800, "steal: %d %d", c.gauge[0], c.gauge[1]);

	/* The human update, free section: one circle press in the window is code 1. */
	bust_ctx_init(&c, &d, &clk);
	c.moveset[0] = 0;
	clk.tick = 600;
	c.snapshot = 600;
	bust_pad_push(&c.pad[0], 0);
	bust_pad_push(&c.pad[0], bust_pad_to_psx(BUST_PAD_CIRCLE));
	bust_pad_push(&c.pad[0], 0);
	c.gate = BUST_BG_CONFIRM;   /* turn 0 */
	bust_turn_human_update(&c, 0);
	CHECK(c.score[0] == 100 && c.gauge[0] == 768, "human circle -> code 1: %d %d", c.score[0], c.gauge[0]);
	CHECK(c.cmd[0].valid && c.cmd[0].start == 1 && c.cmd[0].anim == 1, "dancer command anim %d", c.cmd[0].anim);
	/* PRESS TIMING: a circle 11 samples before the confirm is outside the original's ten; two ticks earlier it counts */
	for (int skip = 0; skip <= 2; skip += 2) {
		bust_ctx_init(&c, &d, &clk);
		c.moveset[0] = 0;
		clk.tick = 600;
		c.snapshot = 600;
		c.pad_scan_skip = skip;
		bust_pad_push(&c.pad[0], 0);
		bust_pad_push(&c.pad[0], bust_pad_to_psx(BUST_PAD_CIRCLE));
		for (int i = 0; i < 10; i++) {
			bust_pad_push(&c.pad[0], 0);
		}
		c.gate = BUST_BG_CONFIRM;
		bust_turn_human_update(&c, 0);
		CHECK((c.score[0] == 100) == (skip == 2), "press timing %d: score %d", skip, c.score[0]);
	}
	/* No press: the miss costs a flat 0x300 and drops the combo. */
	bust_ctx_init(&c, &d, &clk);
	c.gauge[0] = 0x1000;
	c.ps[0].combo = 3;
	c.gate = BUST_BG_CONFIRM;
	bust_turn_human_update(&c, 0);
	CHECK(c.gauge[0] == 0x1000 - 0x300 && c.ps[0].combo == 0, "idle miss: %d", c.gauge[0]);
	/* An armed miss (the decoy match) costs a fifth of the gauge. */
	bust_ctx_init(&c, &d, &clk);
	c.gauge[0] = 1000;
	/* Three circle presses are the decoy record at the head of the circle list: a match with code -1. */
	for (int i = 0; i < 3; i++) {
		bust_pad_push(&c.pad[0], bust_pad_to_psx(BUST_PAD_CIRCLE));
		bust_pad_push(&c.pad[0], 0);
	}
	c.gate = BUST_BG_CONFIRM;
	bust_turn_human_update(&c, 0);
	/* The newest rising edge is 1 sample back from the newest: age = 1 - 5, error 4. */
	CHECK(c.ps[0].timing_err == 4 || c.ps[0].timing_err == 5, "timing error %d", c.ps[0].timing_err);
	CHECK(c.ps[0].flags & BUST_PF_MOVE_ARMED, "the press armed a move");
	CHECK(c.gauge[0] == 800 && c.score[0] == 0, "armed miss costs a fifth: gauge %d score %d", c.gauge[0], c.score[0]);
	/* The opponent's turn takes no input. */
	bust_ctx_init(&c, &d, &clk);
	bust_pad_push(&c.pad[0], bust_pad_to_psx(BUST_PAD_CIRCLE));
	c.gate = BUST_BG_CONFIRM | (2u << 2);
	c.gauge[0] = 0x1000;
	bust_turn_human_update(&c, 0);
	CHECK(c.score[0] == 0 && c.gauge[0] == 0x1000, "no input on the other's turn");

	/* The level refresh follows the table at 0x80054f80 (0, 2560, 5120, 8960, 12800, 20480, 25600). */
	bust_ctx_init(&c, &d, &clk);
	static struct { s32 g; int lv; } const lv[] = { { 0, 0 }, { 2559, 0 }, { 2560, 1 }, { 8960, 3 }, { 20479, 4 }, { 25600, 6 } };
	for (unsigned i = 0; i < sizeof(lv) / sizeof(lv[0]); i++) {
		c.gauge[0] = lv[i].g;
		bust_refresh_level(&c, 0);
		CHECK(c.ps[0].level == lv[i].lv, "gauge %d -> level %d (got %d)", lv[i].g, lv[i].lv, c.ps[0].level);
	}

	bust_data_free(&d);
	blob_free(&eb);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
