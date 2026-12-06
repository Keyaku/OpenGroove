/* test_hit_roster.c — three small modules with no disc: the mouse targets (app/hit.h: double-buffered sets, the frontmost
 * target wins, half-open rectangles, the prompt's modality, drag and wheel), the roster's code table (game/roster.h) and the
 * clear record (game/records.h: the flags, the save payload's bytes). With no content loaded a dancer has no unlock rule. */
#include <stdio.h>
#include <string.h>

#include "../src/app/hit.h"
#include "../src/game/records.h"
#include "../src/game/roster.h"

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

static void test_hit(void)
{
	bust_hit_kind k;
	int idx;
	bust_hit_begin();
	bust_hit_add(BUST_HIT_MENU, 0, 10, 10, 100, 30);
	bust_hit_add(BUST_HIT_MENU, 1, 10, 30, 100, 50);
	/* the set being drawn is not the one looked up */
	CHECK(!bust_hit_find(20, 20, &k, &idx), "the frame being drawn is not looked up yet");
	bust_hit_begin();
	CHECK(bust_hit_find(20, 20, &k, &idx) && k == BUST_HIT_MENU && idx == 0, "the finished set: row 0");
	CHECK(bust_hit_find(20, 40, &k, &idx) && idx == 1, "row 1");
	/* half-open: the top-left in, the bottom-right out; the rows meet with no gap */
	CHECK(bust_hit_find(10, 10, &k, &idx) && idx == 0, "the top-left corner is in");
	CHECK(!bust_hit_find(100, 20, &k, &idx) && !bust_hit_find(20, 50, &k, &idx), "the right and bottom edges are out");
	CHECK(bust_hit_find(20, 29, &k, &idx) && idx == 0 && bust_hit_find(20, 30, &k, &idx) && idx == 1, "the rows meet at y 30");
	CHECK(!bust_hit_find(9, 20, &k, &idx) && !bust_hit_find(20, 9, &k, &idx), "outside is nothing");

	/* the frontmost (added last) wins over an overlapping earlier one */
	bust_hit_begin();
	bust_hit_add(BUST_HIT_LIST, 3, 0, 0, 200, 200);
	bust_hit_add(BUST_HIT_PAD, 7, 50, 50, 80, 80);
	bust_hit_begin();
	CHECK(bust_hit_find(60, 60, &k, &idx) && k == BUST_HIT_PAD && idx == 7, "the later target is in front");
	CHECK(bust_hit_find(5, 5, &k, &idx) && k == BUST_HIT_LIST && idx == 3, "and the earlier one shows where the later is not");

	/* the set holds 64 targets; a 65th is dropped, the rest stay */
	bust_hit_begin();
	for (int i = 0; i < 70; i++) {
		bust_hit_add(BUST_HIT_OPTION, i, i * 4, 0, i * 4 + 4, 4);
	}
	bust_hit_begin();
	CHECK(bust_hit_find(63 * 4 + 1, 1, &k, &idx) && idx == 63, "the 64th target is kept");
	CHECK(!bust_hit_find(64 * 4 + 1, 1, &k, &idx), "the 65th is dropped");

	/* a prompt is modal: only BUST_HIT_PAUSE targets answer */
	bust_hit_begin();
	bust_hit_add(BUST_HIT_MENU, 0, 0, 0, 100, 100);
	bust_hit_add(BUST_HIT_PAUSE, 1, 20, 20, 60, 60);
	bust_hit_begin();
	bust_hit_set_under_prompt(true);
	CHECK(bust_hit_under_prompt() && !bust_hit_find(5, 5, &k, &idx), "under a prompt the screen's rows do not answer");
	CHECK(bust_hit_find(30, 30, &k, &idx) && k == BUST_HIT_PAUSE && idx == 1, "the prompt's rows do");
	bust_hit_add_drag(9);
	bust_hit_add_wheel(2);
	CHECK(bust_hit_take_drag() == 0 && bust_hit_take_wheel() == 0, "under a prompt a drag and the wheel are dropped");
	bust_hit_set_under_prompt(false);
	CHECK(!bust_hit_under_prompt() && bust_hit_find(5, 5, &k, &idx), "the prompt down: the rows answer again");

	/* drag and wheel accumulate and are taken once; a frame's start drops what no list took */
	bust_hit_add_drag(5);
	bust_hit_add_drag(-2);
	CHECK(bust_hit_take_drag() == 3 && bust_hit_take_drag() == 0, "a drag sums and is taken once");
	bust_hit_add_wheel(1);
	bust_hit_add_wheel(1);
	CHECK(bust_hit_take_wheel() == 2 && bust_hit_take_wheel() == 0, "the wheel's notches sum and are taken once");
	bust_hit_add_drag(4);
	bust_hit_add_wheel(4);
	bust_hit_begin();
	CHECK(bust_hit_take_drag() == 0 && bust_hit_take_wheel() == 0, "a new frame drops the untaken drag and wheel");

	/* as a list's rows: the drag's part of a row is kept for the next frame, up and down alike */
	int part = 0;
	bust_hit_add_drag(-10);
	CHECK(bust_hit_take_rows(14, &part) == 0 && part == 10, "10 px up of a 14 px row: no row yet (%d)", part);
	bust_hit_add_drag(-20);
	bust_hit_add_wheel(1);
	CHECK(bust_hit_take_rows(14, &part) == 3 && part == 2, "20 more and a notch: 3 rows, 2 px kept (%d)", part);
	bust_hit_add_drag(32);
	CHECK(bust_hit_take_rows(14, &part) == -2 && part == -2, "32 px down: 2 rows back (%d)", part);

	/* the cursor's hidden flag */
	bust_hit_set_cursor_hidden(true);
	CHECK(bust_hit_cursor_hidden(), "cursor hidden");
	bust_hit_set_cursor_hidden(false);
	CHECK(!bust_hit_cursor_hidden(), "cursor shown");
	/* coordinates beyond s16 do not wrap into a target */
	bust_hit_begin();
	bust_hit_add(BUST_HIT_MENU, 0, 0, 0, 100, 100);
	bust_hit_begin();
	CHECK(!bust_hit_find(100000, 50, &k, &idx) && !bust_hit_find(-100000, 50, &k, &idx), "far-away points find nothing");
}

static void test_roster(void)
{
	for (int i = 0; i < BUST_ROSTER_MAX; i++) {
		bust_roster_set_code(i, "");
	}
	CHECK(bust_roster_count() == 0 && !bust_roster_has(0) && bust_roster_id("AAAA") == -1, "an empty roster");
	bust_roster_set_code(0, "AAAA");
	bust_roster_set_code(2, "CCCC");
	CHECK(bust_roster_count() == 3 && bust_roster_has(0) && !bust_roster_has(1) && bust_roster_has(2), "a hole at 1: count 3 (%d)", bust_roster_count());
	CHECK(bust_roster_id("CCCC") == 2 && bust_roster_id("AAAA") == 0 && bust_roster_id("BBBB") == -1 && bust_roster_id(NULL) == -1 && bust_roster_id("") == -1, "ids by code");
	CHECK(!strcmp(bust_roster_codes[2], "CCCC"), "the table's text");
	bust_roster_set_code(5, "LONGERTHAN7");
	CHECK(strlen(bust_roster_codes[5]) == 7, "a code is cut to the 8-byte cell (%zu)", strlen(bust_roster_codes[5]));
	bust_roster_set_code(5, NULL);
	CHECK(!bust_roster_has(5) && bust_roster_count() == 3, "NULL removes a code and the count falls back");
	bust_roster_set_code(2, "");
	CHECK(bust_roster_count() == 1, "removing the last leaves count 1");
	bust_roster_set_code(-1, "NOPE");
	bust_roster_set_code(BUST_ROSTER_MAX, "NOPE");
	CHECK(bust_roster_count() == 1 && !bust_roster_has(-1) && !bust_roster_has(BUST_ROSTER_MAX), "out-of-range ids are ignored");
	bust_roster_set_code(BUST_ROSTER_MAX - 1, "LAST");
	CHECK(bust_roster_count() == BUST_ROSTER_MAX && bust_roster_id("LAST") == BUST_ROSTER_MAX - 1, "the last id is usable");
	/* the loader's selector byte: the id's low nibble, bit 4 for costume B */
	CHECK(bust_roster_selector(2, 0) == 2 && bust_roster_selector(2, 1) == 0x12 && bust_roster_selector(13, 1) == 0x1d && bust_roster_selector(0x1f, 0) == 0xf, "the selector byte");
	char path[64];
	CHECK(!bust_roster_path(path, sizeof path, 0, 0, 0, false) && !bust_roster_path(path, sizeof path, -1, 0, 0, true), "no content: no paths");
	for (int i = 0; i < BUST_ROSTER_MAX; i++) {
		bust_roster_set_code(i, "");
	}
}

static void test_records(void)
{
	bust_records r;
	bust_records_init(&r);
	CHECK(!r.clear_a && !r.clear_b && !r.unlock5 && !r.unlock3 && bust_records_all_cleared(&r), "a fresh record (an empty roster is all cleared)");
	/* clears above easy set the two flags in order; easy sets neither */
	bust_records_mark_clear(&r, 3, 0);
	CHECK(r.cleared[3] == 1 && r.clear_a == 0 && r.clear_b == 0, "an easy clear marks the dancer only");
	bust_records_mark_clear(&r, 4, 1);
	CHECK(r.clear_a == 1 && r.clear_b == 0 && r.cleared[4] == 1, "the first clear above easy sets flag A");
	bust_records_mark_clear(&r, 5, 2);
	CHECK(r.clear_a == 1 && r.clear_b == 1, "the second sets flag B");
	bust_records_mark_clear(&r, 6, 2);
	CHECK(r.clear_a == 1 && r.clear_b == 1 && r.unlock5 == 0 && r.unlock3 == 0, "with both flags set and no content, no unlock");
	bust_records_mark_clear(&r, -1, 1);
	bust_records_mark_clear(&r, BUST_ROSTER_MAX, 1);
	bust_records_mark_clear(&r, BUST_ROSTER_MAX - 1, 0);
	CHECK(r.cleared[BUST_ROSTER_MAX - 1] == 1, "the last id marks");

	CHECK(bust_records_clear_met(&r, -1) && bust_records_clear_met(&r, 0) && bust_records_clear_met(&r, 1), "requirements met after both clears");
	bust_records f;
	bust_records_init(&f);
	CHECK(bust_records_clear_met(&f, -1) && !bust_records_clear_met(&f, 0) && !bust_records_clear_met(&f, 1) && bust_records_clear_met(&f, 7), "a fresh record meets only 'none' (and an unknown need)");
	CHECK(!bust_records_clear_met(NULL, 0) && bust_records_clear_met(NULL, -1), "NULL records");
	CHECK(bust_records_dancer_unlocked(&f, 3) && !bust_records_dancer_unlocked(&f, -1) && !bust_records_dancer_unlocked(&f, BUST_ROSTER_MAX), "no content: any dancer in range is unlocked");

	/* the payload: bytes at +0x10.., values normalised to 0 / 1 */
	u8 payload[0x40];
	memset(payload, 0xaa, sizeof payload);
	bust_records w;
	bust_records_init(&w);
	w.clear_a = 1; w.unlock3 = 1;
	w.cleared[0] = 1; w.cleared[13] = 1;
	bust_records_pack(&w, payload);
	CHECK(payload[0x10] == 1 && payload[0x11] == 0 && payload[0x12] == 0 && payload[0x13] == 1, "flags at +0x10..+0x13");
	CHECK(payload[0x14] == 1 && payload[0x14 + 13] == 1 && payload[0x14 + 5] == 0, "the cleared bytes from +0x14");
	CHECK(payload[0x0f] == 0xaa && payload[0x14 + BUST_ROSTER_DISC] == 0xaa, "nothing outside the record's bytes is written");
	CHECK(BUST_RECORDS_OFFSET + BUST_RECORDS_SIZE == 0x22 && 4 + BUST_ROSTER_DISC == BUST_RECORDS_SIZE, "the record is 0x12 bytes at 0x10");
	bust_records u;
	memset(payload + 0x10, 0x7f, 0x12);   /* any nonzero byte reads as set */
	bust_records_unpack(&u, payload);
	CHECK(u.clear_a == 1 && u.clear_b == 1 && u.unlock5 == 1 && u.unlock3 == 1 && u.cleared[0] == 1 && u.cleared[13] == 1, "unpack: nonzero is 1");
	bust_records_pack(&w, payload);
	bust_records_unpack(&u, payload);
	CHECK(u.clear_a == 1 && u.clear_b == 0 && u.unlock3 == 1 && u.cleared[13] == 1 && u.cleared[5] == 0, "pack then unpack round trips");
	/* all_cleared follows the roster: every dancer present has its byte 1 */
	bust_roster_set_code(0, "AAAA");
	bust_roster_set_code(1, "BBBB");
	bust_records_init(&f);
	f.cleared[0] = 1;
	CHECK(!bust_records_all_cleared(&f), "one of two cleared is not all");
	f.cleared[1] = 1;
	CHECK(bust_records_all_cleared(&f), "both cleared is all");
	for (int i = 0; i < BUST_ROSTER_MAX; i++) {
		bust_roster_set_code(i, "");
	}
}

/* The selects' dancers: a press or a drag leaves the cursor, the release without a drag and a free pointer move it. */
static void test_points(void)
{
	bust_hit_kind const sel[2] = { BUST_HIT_SELECT, BUST_HIT_VERSUS };
	for (int i = 0; i < 2; i++) {
		CHECK(!bust_hit_points(sel[i], true, false), "a press on a dancer does not pick");
		CHECK(bust_hit_points(sel[i], false, true), "the release of a tap picks");
		CHECK(bust_hit_points(sel[i], true, true), "a tap down and up within a frame picks");
		CHECK(bust_hit_points(sel[i], false, false), "a mouse with no button held points");
	}
	CHECK(bust_hit_points(BUST_HIT_MENU, true, false), "a press points on the menu's rows");
}

int main(void)
{
	printf("test: mouse targets, the roster table and the clear record\n");
	test_hit();
	test_points();
	test_roster();
	test_records();
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
