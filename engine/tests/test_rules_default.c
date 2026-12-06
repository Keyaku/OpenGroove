/* test_rules_default.c — the engine's default rule set and the matcher lists derived from a move list (script/rules.h,
 * .claude/docs/engine/RULES.md "The engine's default rules").
 *
 * Without a disc: a content root with no rules.bdat loads engine/scripts/data/rules_default.bdat; every plain move and every
 * chain move is found by the matcher from its own presses, and a dancer without rows gets the default chains.
 * With a disc tree (argv[1]): the lists derived from the EXE's own move records resolve every record of the EXE's own lists
 * to the same code, and hold the same records per slot (the oracle for the derivation).
 */
#include "../src/game/exe.h"
#include "../src/game/matcher.h"
#include "../src/script/content.h"
#include "../src/script/mod_files.h"
#include "../src/script/rules.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

/* A pad history holding exactly the presses of `s`: each step held 3 samples, released 3, the last face still held. */
static u32 press(bust_pad_history *const h, bust_steps const *const s)
{
	bust_pad_history_init(h);
	for (int i = 0; i < 4; i++) {
		bust_pad_push(h, 0);
	}
	u16 held = 0;
	for (int i = 0; i < s->len; i++) {
		u8 const b = s->step[i];
		held = (u16)(b & 0xf0 ? (u16)b << 8 : (u16)b << 4);
		for (int k = 0; k < 3; k++) {
			bust_pad_push(h, held);
		}
		if (i + 1 < s->len) {
			for (int k = 0; k < 3; k++) {
				bust_pad_push(h, 0);
			}
		}
	}
	return (u32)(held >> 4) & 0xf;
}

static s32 find(bust_match_set const *const set, u8 const *const mask, bust_steps const *s)
{
	static bust_pad_history h;
	u32 const face = press(&h, s);
	return bust_matcher_find(&h, set, mask, face, BUST_PAD_RING_LEN);
}

static bool has_rec(bust_match_slot const *const m, bust_match_rec const *const r)
{
	for (int i = 0; i < m->count; i++) {
		if (m->rec[i].code == r->code && m->rec[i].steps.len == r->steps.len && !memcmp(m->rec[i].steps.step, r->steps.step, r->steps.len)) {
			return true;
		}
	}
	return false;
}

/* Every record of `want` resolves to its own code in `got` as in `want`, and the two hold the same records per slot. */
static void compare_sets(bust_match_set const *const want, bust_match_set const *const got, u8 const *const mask, char const *const what, int m)
{
	for (int s = 0; s < BUST_MATCH_SLOTS; s++) {
		bust_match_slot const *const a = &want->slot[s], *const b = &got->slot[s];
		CHECK(a->present == b->present && a->count == b->count, "%s %d slot %d: present %d / %d, %d / %d records", what, m, s, a->present, b->present, a->count, b->count);
		for (int i = 0; a->present && i < a->count; i++) {
			bust_match_rec const *const r = &a->rec[i];
			CHECK(has_rec(b, r), "%s %d slot %d: code %d is derived", what, m, s, (int)r->code);
			if (r->code < 0) {
				CHECK(b->count && b->rec[0].code == -1 && b->rec[0].steps.len == r->steps.len, "%s %d slot %d: the decoy leads", what, m, s); continue;
			}
			s32 const w = find(want, mask, &r->steps), g = find(got, mask, &r->steps);
			CHECK(w == g, "%s %d slot %d: the presses of code %d find %d, derived %d", what, m, s, (int)r->code, (int)w, (int)g);
		}
	}
}

static int code_none(char const *const code, void *const user) { (void)code; (void)user; return -1; }

int main(int const argc, char **const argv)
{
	bust_content_set_engine_scripts("scripts");
	bust_modfiles_reset();

	/* no rules.bdat in the content root: the engine's set */
	char err[300];
	bust_rules_begin();
	CHECK(bust_rules_load_shared("build", code_none, NULL, err, sizeof err), "the defaults load: %s", err);
	CHECK(!bust_rules_staged_dancer(3), "dancer 3 has no rows of its own");
	bust_rules_default_dancer(3);
	CHECK(bust_rules_staged_dancer(3), "dancer 3 takes the default rows");
	int const ids[] = { 3, 5, 1 };
	bust_rules_default_ladder(ids, 3);
	bust_rules_commit();
	CHECK(bust_rules_present() && bust_rules_defaults(), "the shared tables are the engine's defaults");
	static bust_data d;
	CHECK(bust_rules_data(&d), "the tables copy");
	if (failures) {
		printf("FAILED\n"); return 1;
	}
	CHECK(d.ladder_rows == 1 && d.ladder_len[0] == 3 && d.ladder[0][0] == 3 && d.ladder[0][2] == 1, "one ladder row of the roster");
	CHECK(d.level_thresh[6] == 25600 && d.level_thresh[0] == 0, "the gauge's thresholds end at 100.0");
	for (int i = 1; i < 7; i++) {
		CHECK(d.level_thresh[i] > d.level_thresh[i - 1], "threshold %d rises", i);
	}
	for (int k = 1; k < BUST_MOVE_CODES; k++) {
		CHECK(d.move_steps[k].len > 0 && d.move[k].score > 0 && d.move[k].enth > 0, "move %d has steps and worth", k);
		CHECK(find(&d.free_lists[3], d.slot_mask, &d.move_steps[k]) == k, "move %d's presses find it", k);
		for (int j = 1; j < k; j++) {
			CHECK(d.move_steps[j].len != d.move_steps[k].len || memcmp(d.move_steps[j].step, d.move_steps[k].step, d.move_steps[k].len), "moves %d and %d differ", j, k);
		}
	}
	static bust_steps const tri = { 1, { 1 }, 1 }, sq = { 1, { 8 }, 1 };
	CHECK(find(&d.free_lists[3], d.slot_mask, &tri) == 110, "triangle attacks");
	CHECK(find(&d.free_lists[3], d.slot_mask, &sq) == 170, "square steals");
	for (int i = 0; i < BUST_SET_ENTRIES; i++) {
		s32 const code = 50 + 10 * (i / 4) + i % 4;
		CHECK(find(&d.turn_lists[3], d.slot_mask, &d.set_steps[3][i]) == code, "chain entry %d's presses find %d", i, (int)code);
	}
	bust_data_free(&d);

	/* the derivation against the original's own lists */
	bust_assets *const a = bust_assets_open(argc > 1 ? argv[1] : ".");
	bust_exe exe;
	if (a && bust_exe_open(&exe, a)) {
		static bust_data e;
		static bust_match_set got;
		CHECK(bust_data_load(&e, &exe), "the EXE's tables load");
		for (int m = 0; m < BUST_EXE_DANCERS; m++) {
			bust_rules_derive_free(&e, &got);
			compare_sets(&e.free_lists[m], &got, e.slot_mask, "free lists of dancer", m);
			bust_rules_derive_turn(&e, m, &got);
			compare_sets(&e.turn_lists[m], &got, e.slot_mask, "turn lists of dancer", m);
		}
		bust_data_free(&e);
	} else {
		printf("no disc tree; the derivation's oracle is skipped\n");
	}

	printf(failures ? "FAILED\n" : "OK\n");
	return failures != 0;
}
