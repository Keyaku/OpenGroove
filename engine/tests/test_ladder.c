/* test_ladder.c — the run: opponent ladder, the AI counter's seed, clamp and
 * raise, the mirror costume, and the frozen RAM's copy of the same state.
 *
 * The RAM is a mode-13 battle right after the init: row 1, cursor 0, the
 * counter at its difficulty-2 seed 0x32, both dancers move set 2 (FRIE) and
 * the opponent in costume B.
 */
#include "../src/format/assets.h"
#include "../src/game/ladder.h"
#include "../src/script/content.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

int main(int const argc, char **const argv)
{
	bust_exe exe;
	blob eb;
	if (!bust_test_exe_load(&exe, &eb, argc > 1 ? argv[1] : NULL)) {
		printf("no SCES_013.13; the test is skipped\nOK\n");
		return 0;
	}
	bust_data d;
	CHECK(bust_data_load(&d, &exe), "tables load");
	bust_rng rng;
	bust_rng_seed(&rng, 1);
	bust_ladder l;

	/* The seeds per difficulty (mode13_init). */
	static u8 const seed[3] = { 0, 0x14, 0x32 };
	for (int df = 0; df < 3; df++) {
		bust_ladder_init(&l, &rng, df, 0, 3);
		CHECK(l.ai_level == seed[df] && l.cursor == 0 && l.row < 4, "difficulty %d: counter %d row %d", df, l.ai_level, l.row);
	}

	/* The clamp windows (mode13_run). */
	bust_ladder_init(&l, &rng, 0, 0, 3);
	l.ai_level = 0x90; bust_ladder_clamp(&l); CHECK(l.ai_level == 0x28, "difficulty 0 upper bound");
	l.ai_level = 3; bust_ladder_clamp(&l); CHECK(l.ai_level == 3, "difficulty 0 has no lower bound");
	bust_ladder_init(&l, &rng, 1, 0, 3);
	l.ai_level = 0x90; bust_ladder_clamp(&l); CHECK(l.ai_level == 0x46, "difficulty 1 upper");
	l.ai_level = 1; bust_ladder_clamp(&l); CHECK(l.ai_level == 0x14, "difficulty 1 lower");
	bust_ladder_init(&l, &rng, 2, 0, 3);
	l.ai_level = 200; bust_ladder_clamp(&l); CHECK(l.ai_level == 99, "difficulty 2 upper");
	l.ai_level = 1; bust_ladder_clamp(&l); CHECK(l.ai_level == 0x32, "difficulty 2 lower");

	/* The opponent at the cursor, the secret-dancer remap and the mirror costume. */
	bust_ladder_init(&l, &rng, 1, 0, 3);
	l.row = 0;
	CHECK(bust_ladder_opponent(&l, &d) == 0 && l.stage_id == 0 && l.moveset[1] == 0 && l.alt_costume[1] == 0, "row 0 cursor 0 -> id 0");
	l.cursor = 1;
	CHECK(bust_ladder_opponent(&l, &d) == 2 && l.stage_id == 2, "row 0 cursor 1 -> id 2");
	bust_ladder_init(&l, &rng, 1, 0, 2);   /* the human is dancer 2 */
	l.row = 0; l.cursor = 1;
	bust_ladder_opponent(&l, &d);
	CHECK(l.alt_costume[1] == 1, "dancer 2 against dancer 2: the opponent wears costume B");
	bust_assets *const ca = bust_assets_open(argc > 1 ? argv[1] : ".");   /* PET's mirror_as is a data/dancers trait */
	bool const content = ca && bust_content_ensure_default(ca);
	bust_ladder_init(&l, &rng, 1, 0, 12);  /* the secret dancer plays as 5 */
	l.row = 0; l.cursor = 9;               /* id 5 */
	if (content) {
		CHECK(bust_ladder_opponent(&l, &d) == 5 && l.alt_costume[1] == 1, "secret dancer 12 matches opponent 5");
	}
	l.cursor = 0;
	bust_ladder_opponent(&l, &d);
	CHECK(l.alt_costume[1] == 0, "and no one else");
	/* The human on the other side: the roles swap. */
	bust_ladder_init(&l, &rng, 1, 1, 4);
	l.row = 0; l.cursor = 0;
	bust_ladder_opponent(&l, &d);
	CHECK(l.moveset[0] == 0 && l.moveset[1] == 4, "the opponent takes the other player");

	/* Round ends: lost, then twelve wins. Score 0 keeps the raise to the nudges
	 * (cursor 2: +5, 3: -4, 4: +7, 5: -5, 11: +7). */
	bust_ladder_init(&l, &rng, 1, 0, 3);
	CHECK(bust_ladder_round_end(&l, false, 99999) == BUST_ROUND_LOST && l.cursor == 0 && l.ai_level == 0x14, "a loss changes nothing");
	static int const expect[12] = { 0x14, 0x19, 0x15, 0x1c, 0x17, 0x17, 0x17, 0x17, 0x17, 0x17, 0x1e, 0x1e };
	for (int i = 0; i < 12; i++) {
		bust_round_result const r = bust_ladder_round_end(&l, true, 0);
		CHECK(l.ai_level == expect[i], "after win %d the counter is %d, want %d", i + 1, l.ai_level, expect[i]);
		CHECK(r == (i == 11 ? BUST_ROUND_CLEARED : BUST_ROUND_NEXT), "result after win %d", i + 1);
	}
	/* The score raises by score / 15000, in a byte. */
	bust_ladder_init(&l, &rng, 1, 0, 3);
	bust_ladder_round_end(&l, true, 45000);
	CHECK(l.ai_level == 0x14 + 3, "45000 / 15000 = 3");
	l.ai_level = 250;
	bust_ladder_round_end(&l, true, 45000);
	CHECK(l.ai_level == (u8)(250 + 3 + 5), "the counter is a byte: %d", l.ai_level);

	/* The frozen RAM. */
	bust_test_ram ram;
	if (!bust_test_ram_load(&ram)) {
		printf("no battle RAM; the RAM comparison is skipped\n");
	} else {
		bust_ladder_init(&l, &rng, (int)(s8)bust_test_ram_u8(&ram, 0x80068762), 0,
			(int)bust_test_ram_u32(&ram, 0x80068770));
		l.row = bust_test_ram_u8(&ram, 0x80068750);
		l.cursor = (s8)bust_test_ram_u8(&ram, 0x80068763);
		CHECK(l.ai_level == bust_test_ram_u8(&ram, 0x80068751), "the seed for the RAM's difficulty %d: %d vs RAM %d",
			l.difficulty, l.ai_level, bust_test_ram_u8(&ram, 0x80068751));
		int const opp = bust_ladder_opponent(&l, &d);
		printf("  RAM: row %d cursor %d difficulty %d -> opponent %d\n", l.row, l.cursor, l.difficulty, opp);
		CHECK(opp == (int)(s16)bust_test_ram_u16(&ram, 0x80068752), "the opponent is the RAM's stage id %d", bust_test_ram_u16(&ram, 0x80068752));
		CHECK((u32)l.moveset[1] == bust_test_ram_u32(&ram, 0x80068774), "moveset[1]");
		CHECK(l.alt_costume[0] == bust_test_ram_u8(&ram, 0x80068754) && l.alt_costume[1] == bust_test_ram_u8(&ram, 0x80068755),
			"the mirror costume: %d %d", l.alt_costume[0], l.alt_costume[1]);
		blob_free(&ram.b);
	}
	/* Free Play's curve (Runs.md): the Story counter at the opponent's places, averaged; 45000 a won round = +3 */
	CHECK(bust_ladder_story_level(&d, 1, 10, 45000) == 38, "KAPO (stage 6 in every row) on NORMAL: 20 + 5 x 3 + 3 (%d)", bust_ladder_story_level(&d, 1, 10, 45000));
	CHECK(bust_ladder_story_level(&d, 1, 0, 45000) == 40, "HEAT (stages 1, 10, 9, 7): mean of 20, 50, 47, 41 (%d)", bust_ladder_story_level(&d, 1, 0, 45000));
	CHECK(bust_ladder_story_level(&d, 1, 11, 45000) == 63, "ROBO (stage 12): 20 + 33 + 10 (%d)", bust_ladder_story_level(&d, 1, 11, 45000));
	CHECK(bust_ladder_story_level(&d, 1, 10, 0) == 23, "KAPO with no score term: the nudges only (%d)", bust_ladder_story_level(&d, 1, 10, 0));
	CHECK(bust_ladder_story_level(&d, 2, 11, 45000) == 93, "ROBO on HARD: 50 + 43 (%d)", bust_ladder_story_level(&d, 2, 11, 45000));
	CHECK(bust_ladder_story_level(&d, 0, 10, 45000) == 18, "KAPO on EASY (%d)", bust_ladder_story_level(&d, 0, 10, 45000));
	CHECK(bust_ladder_story_level(&d, 2, 11, 300000) == 99, "the difficulty's clamp (%d)", bust_ladder_story_level(&d, 2, 11, 300000));
	CHECK(bust_ladder_story_level(&d, 1, 12, 45000) == 0x14, "a stage in no row: the seed");

	{   /* the port's weighted order: ROBO last, every stage once, the places kept with spread 0, mixed with a spread */
		f32 place[BUST_ROSTER_MAX];
		for (int id = 0; id < BUST_ROSTER_MAX; id++) {
			place[id] = (f32)id;   /* id order */
		}
		bust_rng r2;
		bust_rng_seed(&r2, 3);
		s8 o[BUST_LADDER_COLS];
		int len = bust_ladder_weighted_order(&d, place, 0.0f, &r2, o);
		bool by_place = len == 12 && o[11] == 11;
		for (int k = 0; k < 11; k++) {
			if (o[k] != k) {
				by_place = false;
			}
		}
		CHECK(by_place, "spread 0: the places' order, ROBO last (%d rounds)", len);
		int first_heat = 0, first_kery = 0, robo_last = 1, all_once = 1;
		f32 const means[BUST_ROSTER_MAX] = { 6.75f, 10.25f, 6.0f, 7.0f, 4.0f, 7.0f, 4.0f, 5.75f, 5.0f, 4.25f, 6.0f, 12.0f };
		for (int t = 0; t < 2000; t++) {
			len = bust_ladder_weighted_order(&d, means, 3.0f, &r2, o);
			int seen = 0;
			for (int k = 0; k < len; k++) {
				seen |= 1 << o[k];
			}
			if (len != 12 || seen != 0xfff) {
				all_once = 0;
			}
			if (o[11] != 11) {
				robo_last = 0;
			}
			first_heat += o[0] == 0;
			first_kery += o[0] == 4;
		}
		CHECK(all_once && robo_last, "every stage once, ROBO last");
		CHECK(first_kery > first_heat && first_heat > 0, "an early place leads more often: KERY first %d, HEAT first %d of 2000", first_kery, first_heat);

		/* the custom stages' venues: none without slots or at weight 0; each slot at most once, never the last round;
		 * a heavier weight shows them more */
		s8 v[BUST_LADDER_COLS];
		s16 const slots[3] = { 12, 13, 14 };
		bust_ladder_weighted_venues(o, len, slots, 0, 3.0f, &r2, v);
		bool none = true;
		for (int k = 0; k < BUST_LADDER_COLS; k++) {
			none &= v[k] == -1;
		}
		bust_ladder_weighted_venues(o, len, slots, 3, 0.0f, &r2, v);
		for (int k = 0; k < BUST_LADDER_COLS; k++) {
			none &= v[k] == -1;
		}
		CHECK(none, "no custom stage: every round on its own stage");
		int shown[2] = { 0, 0 }, ok = 1;
		f32 const w[2] = { 1.0f, 3.0f };
		for (int pass = 0; pass < 2; pass++) {
			for (int t = 0; t < 2000; t++) {
				bust_ladder_weighted_venues(o, len, slots, 3, w[pass], &r2, v);
				int seen = 0;
				for (int k = 0; k < len; k++) {
					if (v[k] >= 0) {
						if (v[k] < 12 || v[k] > 14 || (seen & (1 << v[k])) || k == len - 1) {
							ok = 0;
						}
						seen |= 1 << v[k];
						shown[pass]++;
					}
				}
			}
		}
		CHECK(ok, "a custom stage at most once a run, among the slots, never the last round");
		/* weight 1: each of the 14 entries is in with chance 11/14, so 3 x 11/14 = 2.36 slots a run */
		printf("  custom stages a run: weight 1 %.2f, weight 3 %.2f\n", shown[0] / 2000.0, shown[1] / 2000.0);
		CHECK(shown[0] > 2000 * 2 && shown[0] < 2000 * 2.7, "weight 1: %.2f custom stages a run (2.36 expected)", shown[0] / 2000.0);
		CHECK(shown[1] > shown[0] && shown[1] > 2000 * 2.7, "weight 3: %.2f custom stages a run, more than weight 1's", shown[1] / 2000.0);

		bust_ladder l2;
		bust_ladder_init(&l2, &r2, 1, 0, 3);
		v[0] = 13;
		bust_ladder_set_order(&l2, o, v, len);
		CHECK(bust_ladder_peek(&l2, &d) == o[0], "the run takes the order");
		CHECK(bust_ladder_stage(&l2, o[0]) == 13, "the first round on its custom venue");
		l2.cursor = 11;
		CHECK(l2.len == 12 && bust_ladder_stage(&l2, 11) == 11, "the last round on its own stage");
		u8 const kapo = bust_ladder_story_level_weighted(&d, 1, 10, 45000, means, 3.0f, 256);
		CHECK(kapo >= 30 && kapo <= 46, "Free Play's curve over the weighted order: KAPO near the original's 38 (%d)", kapo);
	}
	bust_data_free(&d);
	blob_free(&eb);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
