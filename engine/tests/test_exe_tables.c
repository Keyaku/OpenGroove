/* test_exe_tables.c — the rule tables read from the EXE image.
 *
 * Oracles: (1) structural invariants that tie independent tables together
 * (the matcher lists' step records must be the very records the move
 * tables point at); (2) the frozen battle RAM, whose copy of every table
 * must equal the EXE's; (3) a few values read out of the image by hand.
 */
#include "../src/game/tables.h"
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
		printf("no SCES_013.13 in the disc tree; the test is skipped\nOK\n");
		return 0;
	}
	bust_data d;
	CHECK(bust_data_load(&d, &exe), "the tables load");

	/* Read by hand from the image: ladder row 0, the sentinel record, code 1. */
	static u8 const row0[12] = { 0, 2, 4, 8, 6, 10, 3, 7, 9, 5, 1, 11 };
	CHECK(memcmp(d.ladder[0], row0, 12) == 0, "ladder row 0");
	CHECK(d.move[0].enth == -1 && d.move[0].score == -1, "record 0 is the sentinel");
	CHECK(d.move[1].enth == 3 && d.move[1].score == 100 && d.move[1].prompt == 0x80055a98u,
		"record 1 = {3, 100, 0x80055a98}: %d %d %08x", d.move[1].enth, d.move[1].score, d.move[1].prompt);
	CHECK(d.move[28].enth == 1 && d.move[28].score == 200, "record 28 is the pair of code 27");
	CHECK(d.set[0][0].enth == 10 && d.set[0][0].score == 50 && d.set[0][0].prompt == 0x80055b0cu, "move set 0 entry 0");
	CHECK(d.slot_mask[0] == 5 && d.slot_mask[9] == 2, "slot masks");

	/* Rows 0..3 are a shuffle of 0..10 followed by 11. */
	for (int r = 0; r < 4; r++) {
		int seen[12] = { 0 };
		for (int c = 0; c < 11; c++) {
			seen[d.ladder[r][c] % 12]++;
		}
		for (int i = 0; i < 11; i++) {
			CHECK(seen[i] == 1, "row %d has %d once", r, i);
		}
		CHECK(d.ladder[r][11] == 11, "row %d ends with 11", r);
	}

	/* The matcher lists hold the records the move tables point at. */
	int checked_free = 0, checked_turn = 0;
	for (int m = 0; m < BUST_EXE_DANCERS; m++) {
		for (int s = 0; s < BUST_MATCH_SLOTS; s++) {
			bust_match_slot const *const fs = &d.free_lists[m].slot[s];
			for (int i = 0; i < fs->count; i++) {
				s32 const code = fs->rec[i].code;
				if (code >= 1 && code < BUST_MOVE_CODES) {
					bust_steps st;
					CHECK(bust_steps_read(&exe, d.move[code].prompt, &st) &&
						memcmp(&st, &fs->rec[i].steps, sizeof(st)) == 0,
						"free list %d/%d code %d is its move record's prompt", m, s, code);
					checked_free++;
				}
			}
			bust_match_slot const *const ts = &d.turn_lists[m].slot[s];
			for (int i = 0; i < ts->count; i++) {
				s32 const code = ts->rec[i].code;
				if (code >= 50 && code < 80 && code % 10 < 4) {
					int const idx = (code / 10 - 5) * 4 + code % 10;
					bust_steps st;
					CHECK(bust_steps_read(&exe, d.set[m][idx].prompt, &st) &&
						memcmp(&st, &ts->rec[i].steps, sizeof(st)) == 0,
						"turn list %d/%d code %d is its move set's prompt", m, s, code);
					checked_turn++;
				}
			}
		}
	}
	CHECK(checked_free >= 35 && checked_turn >= 12 * 10, "checked %d free, %d turn entries", checked_free, checked_turn);
	/* Every plain code 1..35 is reachable from the free lists. */
	{
		int seen[BUST_MOVE_CODES] = { 0 };
		for (int s = 0; s < BUST_MATCH_SLOTS; s++) {
			for (int i = 0; i < d.free_lists[0].slot[s].count; i++) {
				s32 c = d.free_lists[0].slot[s].rec[i].code;
				if (c >= 1 && c < BUST_MOVE_CODES) {
					seen[c] = 1;
				}
			}
		}
		for (int c = 1; c < BUST_MOVE_CODES; c++) {
			CHECK(seen[c], "free list has code %d", c);
		}
	}
	printf("  matcher entries checked: %d free, %d turn\n", checked_free, checked_turn);

	/* The frozen RAM's tables equal the EXE's. */
	bust_test_ram ram;
	if (!bust_test_ram_load(&ram)) {
		printf("no battle RAM; the RAM comparison is skipped\n");
	} else {
		struct { u32 a, n; char const *name; } spans[] = {
			{ BUST_ADDR_LADDER, 84, "ladder" },
			{ BUST_ADDR_LEVEL_THRESH, 14, "thresholds" },
			{ BUST_ADDR_SLOT_MASK, 10, "slot masks" },
			{ BUST_ADDR_MOVE_RECORDS, 8 * BUST_MOVE_CODES, "move records" },
			{ 0x80055a98u, 0x80056ce0u - 0x80055a98u, "step records and lists" },
			{ BUST_ADDR_FREE_LISTS, 4 * 14 * 2 + 4 * 14, "list pointers and move sets" },
		};
		for (unsigned i = 0; i < sizeof(spans) / sizeof(spans[0]); i++) {
			bool same = true;
			for (u32 k = 0; k < spans[i].n; k++) {
				if (bust_exe_u8(&exe, spans[i].a + k) != bust_test_ram_u8(&ram, spans[i].a + k)) {
					same = false;
				}
			}
			CHECK(same, "RAM and EXE agree on %s", spans[i].name);
		}
		blob_free(&ram.b);
	}
	bust_data_free(&d);
	blob_free(&eb);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
