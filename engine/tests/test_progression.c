/* test_progression.c — the clear/unlock record, the difficulty and how the
 * slot's save block holds them.
 *
 * Oracles: mode_record_clear (0x800212ac) as the raw decompiler listing reads
 * it (the truth table below follows that listing, not the engine), and the
 * frozen battle RAM's record at 0x80051c14 (a real save's flags and cleared
 * bytes) and difficulty byte at 0x80068762. The slot layout is the original's
 * card payload: the record at +0x10..+0x21, the difficulty at +0x28
 * (decomp d_80029fb0_card.c PAYLOAD_SETTING_C).
 */
#include "../src/app/option_page.h"
#include "../src/app/slots.h"
#include "../src/format/assets.h"
#include "../src/game/records.h"
#include "../src/script/content.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

static char const *DIR = "/tmp/bust-test-progression";

static bool same(bust_records const *const a, bust_records const *const b)
{
	return !memcmp(a, b, sizeof(*a));
}

int main(int const argc, char **const argv)
{
	bust_assets *const ca = bust_assets_open(argc > 1 ? argv[1] : ".");   /* the unlocks are data/dancers traits */
	if (!ca || !bust_content_ensure_default(ca)) {
		printf("no disc or content; skipped\nOK\n"); return 0;
	}
	bust_records r;

	/* mode_record_clear, case by case. */
	bust_records_init(&r);
	bust_records_mark_clear(&r, 7, 0);
	CHECK(r.cleared[7] == 1 && r.clear_a == 0 && r.clear_b == 0, "easy: the dancer is marked, no flag");
	bust_records_mark_clear(&r, 7, 1);
	CHECK(r.clear_a == 1 && r.clear_b == 0, "the first clear above easy sets flag a only");
	bust_records_mark_clear(&r, 5, 2);
	CHECK(r.clear_a == 1 && r.clear_b == 1 && r.unlock5 == 0, "the second sets flag b, and does not unlock yet");
	bust_records_mark_clear(&r, 3, 0);
	CHECK(r.unlock3 == 1 && r.unlock5 == 0, "with both flags set, dancer 3 unlocks flag 3 (even on easy)");
	bust_records_mark_clear(&r, 5, 0);
	CHECK(r.unlock5 == 1, "and dancer 5 flag 5");
	bust_records_mark_clear(&r, 12, 2);
	CHECK(r.cleared[12] == 1 && r.cleared[13] == 0, "a secret dancer's own clear is marked (index 12)");
	bust_records_mark_clear(&r, 14, 2);
	bust_records_mark_clear(&r, -1, 2);
	CHECK(!bust_records_all_cleared(&r), "not everyone is cleared");
	for (int i = 0; i < BUST_ROSTER_DISC; i++) {
		bust_records_mark_clear(&r, i, 2);
	}
	CHECK(bust_records_all_cleared(&r), "all_chars_cleared once the fourteen bytes are 1");
	/* An easy first clear with a single flag set takes neither branch twice. */
	bust_records_init(&r);
	r.clear_a = 1;
	bust_records_mark_clear(&r, 0, 1);
	CHECK(r.clear_b == 1 && r.clear_a == 1, "flag a set: the next clear sets b");
	/* The secret dancers' availability (the pairing of dancers is inferred). */
	bust_records_init(&r);
	CHECK(bust_records_dancer_unlocked(&r, 11) && !bust_records_dancer_unlocked(&r, 12)
		&& !bust_records_dancer_unlocked(&r, 13), "12 and 13 are locked at the start");
	r.unlock5 = 1;
	CHECK(bust_records_dancer_unlocked(&r, 12) && !bust_records_dancer_unlocked(&r, 13), "flag 5 opens 12");

	/* The frozen RAM's real record. */
	bust_test_ram ram;
	if (!bust_test_ram_load(&ram)) {
		printf("no battle RAM; the RAM record is skipped\n");
	} else {
		u8 payload[BUST_RECORDS_OFFSET + BUST_RECORDS_SIZE];
		memset(payload, 0, sizeof(payload));
		for (u32 i = 0; i < BUST_RECORDS_SIZE; i++) {
			payload[BUST_RECORDS_OFFSET + i] = bust_test_ram_u8(&ram, 0x80051c14u + i);
		}
		bust_records rr;
		bust_records_unpack(&rr, payload);
		CHECK(rr.clear_a == 1 && rr.clear_b == 1 && rr.cleared[0] == 1 && rr.cleared[2] == 1 && rr.cleared[1] == 0,
			"the RAM's record: flags %d%d, cleared[0..2] = %d%d%d", rr.clear_a, rr.clear_b, rr.cleared[0], rr.cleared[1],
			rr.cleared[2]);
		u8 back[BUST_RECORDS_OFFSET + BUST_RECORDS_SIZE];
		memset(back, 0, sizeof(back));
		bust_records_pack(&rr, back);
		CHECK(!memcmp(back, payload, sizeof(back)), "pack(unpack(RAM record)) is the RAM's bytes");
		/* Clearing as dancer 5 on that save does what mode_record_clear does. */
		bust_records_mark_clear(&rr, 5, 2);
		CHECK(rr.unlock5 == 1 && rr.cleared[5] == 1, "the RAM's flags are 0x101: clearing as 5 sets unlock_char5");
		int const diff = (s8)bust_test_ram_u8(&ram, 0x80068762u);
		CHECK(diff >= 0 && diff < BUST_DIFFICULTY_COUNT, "the RAM's difficulty is %d", diff);
		/* The slot's block holds it at +0x28, as the card's payload does. */
		bust_save sv;
		bust_save_init(&sv);
		bust_save_set_difficulty(&sv, (u8)diff);
		CHECK(sv.payload[0x28] == diff && bust_save_difficulty(&sv) == diff, "the difficulty byte is at +0x28");
		blob_free(&ram.b);
	}
	{
		bust_save sv;
		bust_save_init(&sv);
		sv.payload[0x28] = 9;
		CHECK(bust_save_difficulty(&sv) == 1, "an invalid difficulty byte reads as the default");
	}

	/* The setting: default, range, file. */
	bust_settings *const st = bust_settings_create();
	CHECK(bust_settings_difficulty(st) == 1 && BUST_DIFFICULTY_DEFAULT == 1, "difficulty defaults to 1 (normal)");
	bust_settings_set_difficulty(st, 7);
	CHECK(bust_settings_difficulty(st) == 2, "clamped to 2");
	bust_settings_set_difficulty(st, -3);
	CHECK(bust_settings_difficulty(st) == 0, "clamped to 0");
	/* (the difficulty is the GAME page's row, scripts/data/menus/game.bdat; the PC settings do not repeat it) */
	bust_settings_destroy(st);

	/* The slot: the record and the difficulty survive a save and a load, per
	 * slot, and a slot's difficulty comes back into the settings when taken. */
	char cmd[256];
	snprintf(cmd, sizeof(cmd), "rm -rf %s && mkdir -p %s", DIR, DIR);
	if (system(cmd) != 0) {
		printf("cannot make %s\n", DIR); return 1;
	}
	bust_slots *s = bust_slots_create();
	bust_slots_load(s, DIR);
	bust_slots_select(s, 1);
	bust_slot *const a = bust_slots_current(s);
	a->used = true;
	CHECK(a->progress.difficulty == BUST_DIFFICULTY_DEFAULT, "a fresh slot is on the default difficulty");
	bust_settings_set_difficulty(s->settings, 2);
	bust_records_mark_clear(&a->progress.records, 5, 2);
	bust_records_mark_clear(&a->progress.records, 5, 2);
	bust_records_mark_clear(&a->progress.records, 2, 2);
	bust_slots_select(s, 3);                       /* leaving slot 1 keeps what was set on it */
	CHECK(s->slots[1].progress.difficulty == 2, "leaving a slot keeps its difficulty");
	bust_slot *const b = bust_slots_current(s);
	b->used = true;
	bust_settings_set_difficulty(s->settings, 0);
	bust_records_mark_clear(&b->progress.records, 0, 0);
	CHECK(bust_slots_save(s, DIR), "the slots save");
	bust_slots_destroy(s);

	s = bust_slots_create();
	CHECK(bust_slots_load(s, DIR), "the slots load");
	CHECK(s->slots[1].used && s->slots[3].used, "both slots are back");
	CHECK(s->slots[1].progress.difficulty == 2 && s->slots[3].progress.difficulty == 0, "each slot's difficulty: %d %d",
		s->slots[1].progress.difficulty, s->slots[3].progress.difficulty);
	CHECK(s->slots[1].progress.records.cleared[5] == 1 && s->slots[1].progress.records.cleared[2] == 1
		&& s->slots[1].progress.records.clear_a == 1 && s->slots[1].progress.records.clear_b == 1,
		"slot 1's record is back");
	CHECK(s->slots[3].progress.records.cleared[0] == 1 && s->slots[3].progress.records.clear_a == 0, "slot 3's own record");
	CHECK(!same(&s->slots[1].progress.records, &s->slots[3].progress.records), "the records are per slot");
	bust_slots_select(s, 1);
	CHECK(bust_settings_difficulty(s->settings) == 2, "taking slot 1 loads its difficulty into the settings");
	bust_slots_select(s, 3);
	CHECK(bust_settings_difficulty(s->settings) == 0, "taking slot 3 loads its own");
	bust_slots_destroy(s);

	/* The block's shape: the original's bytes are where the card puts them. */
	{
		bust_save sv;
		CHECK(bust_save_read(&sv, "/tmp/bust-test-progression/slot1.bin"), "slot 1's file reads as a save block");
		CHECK(!memcmp(sv.payload, "BUST_A_GROOVE", 13), "the signature");
		CHECK(sv.payload[0x10] == 1 && sv.payload[0x11] == 1 && sv.payload[0x14 + 5] == 1 && sv.payload[0x14 + 2] == 1,
			"the record sits at +0x10..+0x21");
		CHECK(sv.payload[0x28] == 2, "the difficulty at +0x28");
	}
	snprintf(cmd, sizeof(cmd), "rm -rf %s", DIR);
	if (system(cmd) != 0) {
		printf("cannot remove %s\n", DIR);
	}
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
