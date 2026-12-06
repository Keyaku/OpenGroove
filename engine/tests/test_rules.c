/* test_rules.c — the rule tables as content (script/rules.h).
 *
 * Oracle: the EXE's own tables (bust_data_load, bust_camdir_load): what the extraction writes into rules.bdat and the
 * dancers' files and the registry reads back must equal them, on whichever edition the disc tree is.
 */
#include "../src/game/roster.h"
#include "../src/script/content.h"
#include "../src/script/rules.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

int main(int const argc, char **const argv)
{
	bust_assets *const a = bust_assets_open(argc > 1 ? argv[1] : ".");
	bust_exe exe;
	if (!a || !bust_exe_open(&exe, a)) {
		printf("no disc tree; the test is skipped\nOK\n"); return 0;
	}
	CHECK(bust_content_ensure_default(a), "the content loads");
	CHECK(bust_rules_present(), "the content has the rule tables");
	static bust_data e, c;
	CHECK(bust_data_load(&e, &exe), "the EXE's tables load");
	CHECK(bust_rules_data(&c), "the content's tables copy");
	if (failures) {
		printf("FAILED\n"); return 1;
	}

	for (int r = 0; r < 4; r++) {
		CHECK(c.ladder_len[r] == BUST_LADDER_COLS, "ladder row %d has 12 opponents", r);
		CHECK(!memcmp(c.ladder[r], e.ladder[r], BUST_LADDER_COLS), "ladder row %d", r);
	}
	CHECK(c.ladder_rows == 4, "four ladder rows");
	CHECK(!memcmp(c.level_thresh, e.level_thresh, sizeof e.level_thresh), "the gauge thresholds");
	CHECK(!memcmp(c.slot_mask, e.slot_mask, sizeof e.slot_mask), "the slot masks");
	CHECK(!memcmp(c.combo_effect, e.combo_effect, sizeof e.combo_effect), "the combo reactions");
	CHECK(!memcmp(c.signature, e.signature, sizeof e.signature), "the signature rows");
	CHECK(!memcmp(&c.dummy_steps, &e.dummy_steps, sizeof e.dummy_steps), "the dummy prompt");
	for (int k = 0; k < BUST_MOVE_CODES; k++) {
		CHECK(c.move[k].enth == e.move[k].enth && c.move[k].score == e.move[k].score, "move %d's bases", k);
		CHECK(!memcmp(&c.move_steps[k], &e.move_steps[k], sizeof e.move_steps[k]), "move %d's steps", k);
	}
	for (int m = 0; m < BUST_EXE_DANCERS; m++) {
		CHECK(bust_rules_dancer(m), "dancer %d has its rows", m);
		for (int i = 0; i < BUST_SET_ENTRIES; i++) {
			CHECK(c.set[m][i].enth == e.set[m][i].enth && c.set[m][i].score == e.set[m][i].score, "dancer %d set entry %d", m, i);
			CHECK(!memcmp(&c.set_steps[m][i], &e.set_steps[m][i], sizeof e.set_steps[m][i]), "dancer %d set entry %d's steps", m, i);
		}
		CHECK(!memcmp(c.idle_anim[m], e.idle_anim[m], 8), "dancer %d's miss clips", m);
		CHECK(!memcmp(c.attack_anim[m], e.attack_anim[m], 2), "dancer %d's attack clip", m);
		CHECK(c.win_reaction[m] == e.win_reaction[m], "dancer %d's win reaction", m);
		CHECK(!strcmp(c.name[m], e.name[m]), "dancer %d's HUD name '%s' / '%s'", m, c.name[m], e.name[m]);
		CHECK(c.name_x_p1[m] == e.name_x_p1[m], "dancer %d's name x", m);
		CHECK(!memcmp(&c.free_lists[m], &e.free_lists[m], sizeof(bust_match_set)), "dancer %d's free lists", m);
		CHECK(!memcmp(&c.turn_lists[m], &e.turn_lists[m], sizeof(bust_match_set)), "dancer %d's turn lists", m);
	}

	static bust_camdir ce, cc;
	CHECK(bust_camdir_load(&ce, &exe), "the EXE's camera tables load");
	CHECK(bust_rules_camdir(&cc), "the content's camera tables");
	CHECK(!memcmp(cc.sin_table, ce.sin_table, sizeof ce.sin_table), "the sine table is round(4096 sin)");
	CHECK(!memcmp(cc.tl_tab, ce.tl_tab, sizeof ce.tl_tab), "the timeline");
	CHECK(cc.cut_row_count == ce.cut_row_count && !memcmp(cc.cut_rows, ce.cut_rows, sizeof ce.cut_rows), "the cut rows");
	CHECK(!memcmp(cc.neutral_eye, ce.neutral_eye, sizeof ce.neutral_eye) && !memcmp(cc.neutral_target, ce.neutral_target, sizeof ce.neutral_target), "the neutral pose");

	/* ratan2's table: the content's values are the EXE's (the load installs them) */
	for (int i = 0; i <= 1024; i += 37) {
		s32 const want = bust_exe_s16(&exe, BUST_ADDR_RATAN_TABLE + 2u * (u32)i);
		CHECK(bust_ratan2(i, 1024) == want, "ratan2(%d, 1024) = %d, the table's %d", i, (int)bust_ratan2(i, 1024), (int)want);
	}

	bust_data_free(&e);
	bust_data_free(&c);
	printf(failures ? "FAILED\n" : "OK\n");
	return failures != 0;
}
