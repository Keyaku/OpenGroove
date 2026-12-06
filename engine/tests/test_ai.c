/* test_ai.c — the computer opponent (decomp/b_8001be08_turn.c).
 *
 * The decisions that are random in the original are checked as properties
 * (which codes are possible), the deterministic ones by value.
 */
#include "../src/game/ai.h"
#include "../src/script/content.h"
#include "testutil.h"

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
	/* The tiers of the counter: <0x1e, <0x32, <0x50, else. */
	static struct { u32 cnt; int seg; } const segs[] = {
		{ 0, 0 }, { 0x1d, 0 }, { 0x1e, 1 }, { 0x31, 1 }, { 0x32, 2 }, { 0x4f, 2 }, { 0x50, 3 }, { 0xff, 3 }
	};
	for (unsigned i = 0; i < sizeof(segs) / sizeof(segs[0]); i++) {
		CHECK(bust_ai_segment(segs[i].cnt) == segs[i].seg, "counter %#x -> segment %d", segs[i].cnt, segs[i].seg);
	}

	bust_exe exe;
	blob eb;
	if (!bust_test_exe_load(&exe, &eb, argc > 1 ? argv[1] : NULL)) {
		printf("no SCES_013.13; the table-driven checks are skipped\n%s\n", failures ? "FAILURES" : "OK");
		return failures ? 1 : 0;
	}
	bust_data d;
	CHECK(bust_data_load(&d, &exe), "tables load");
	bust_beat_clock clk;
	bust_beat_start_stage(&clk, 2);
	bust_battle_ctx c;

	/* The chain pick: no previous move -> 1; otherwise the row index + 1 (hard 0). */
	bust_ctx_init(&c, &d, &clk);
	CHECK(bust_ai_pick_chain_move(&c, 1, 0) == 1, "no previous move starts at 1");
	c.ps[1].last_move = 3;     /* row index 3 + 2 = 5 */
	CHECK(bust_ai_pick_chain_move(&c, 1, 0) == 6, "the move after code 3's row index");
	c.ps[1].level = 6;
	CHECK(bust_ai_pick_chain_move(&c, 1, 1) == 5, "hard, within the level: repeat the row");
	c.ps[1].level = 0;
	CHECK(bust_ai_pick_chain_move(&c, 1, 1) == 6, "hard, above the level: the next");

	/* The hardest tier with nothing to attack with and a zero score: code 1. */
	bust_ctx_init(&c, &d, &clk);
	c.ai_counter = 0x60;
	CHECK(bust_ai_decide_move(&c, 1) == 1, "free section, hardest tier, no history -> 1");

	/* Continuing a chain returns the next chain code (no random stop at a high counter). */
	bust_ctx_init(&c, &d, &clk);
	c.ai_counter = 0x60;
	c.ps[1].flags |= BUST_PF_CHAIN_ACTIVE;
	c.ps[1].chain_state = 60;
	CHECK(bust_ai_continue_move(&c, 1) == 61, "chain 60 -> 61");
	c.ps[1].flags = 0;
	c.score[1] = 100000;
	for (int i = 0; i < 50; i++) {
		s32 const code = bust_ai_continue_move(&c, 1);
		CHECK(code == 0x46 || code == 0x32, "a high score starts chain 70 (or the 1-in-20 chain 50): %#x", code);
	}
	c.score[1] = 0;
	for (int i = 0; i < 50; i++) {
		s32 const code = bust_ai_continue_move(&c, 1);
		CHECK(code == 0x3c || code == 0x32, "a low score starts chain 60: %#x", code);
	}

	/* The hard attack needs energy, the active player's last move at level >= 3 and a lower score. */
	int launched = 0, wrong = 0;
	for (u32 seed = 1; seed < 200; seed++) {
		bust_ctx_init(&c, &d, &clk);
		bust_rng_seed(&c.rng, seed);
		c.active_player = 0;
		c.ps[1].energy = 1;
		c.ps[0].last_move = 22;   /* first move of row 7: level info low byte 6 */
		c.score[0] = 500;
		c.score[1] = 100;
		if (bust_ai_try_attack_hard(&c, 1) == BUST_CODE_ATTACK) {
			launched++;
		}
		bust_ctx_init(&c, &d, &clk);
		bust_rng_seed(&c.rng, seed);
		c.active_player = 0;
		c.ps[1].energy = 1;
		c.ps[0].last_move = 22;
		c.score[0] = 100;
		c.score[1] = 500;         /* the computer leads: no attack */
		if (bust_ai_try_attack_hard(&c, 1) != -1) {
			wrong++;
		}
		bust_ctx_init(&c, &d, &clk);
		bust_rng_seed(&c.rng, seed);
		c.ps[1].energy = 0;
		if (bust_ai_try_attack_hard(&c, 1) != -1) {
			wrong++;
		}
	}
	CHECK(launched > 60 && launched < 140, "about half of the draws launch (%d of 199)", launched);
	CHECK(wrong == 0, "no attack without the conditions (%d)", wrong);

	/* The easy attack fires once per player (ai_used bit 0). */
	int fired = 0;
	bust_ctx_init(&c, &d, &clk);
	c.active_player = 0;
	c.ps[0].combo = 4;
	c.ps[0].last_move = 22;
	for (int i = 0; i < 100; i++) {
		if (bust_ai_try_attack_easy(&c, 1) == BUST_CODE_ATTACK) {
			fired++;
		}
	}
	CHECK(fired == 1 && (c.ai_used[1] & 1), "the easy attack fires once (%d)", fired);

	bust_data_free(&d);
	blob_free(&eb);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
