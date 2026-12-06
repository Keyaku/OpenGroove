/* test_slot_screen.c — the SAVES screen (app/slot_screen): the slot list with its names and completion, a slot's actions
 * (LOAD, COPY CURRENT HERE, RENAME, ERASE, CANCEL: those that apply; an empty slot a fresh game), the NO / YES confirmations, RENAME by the pad
 * and by typing, and Back a level. */
#include "../src/app/slot_screen.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

static int rows(bust_slot_screen const *sc, char out[8][48], int *const cursor)
{
	char title[64];
	return bust_slot_screen_rows(sc, out, 8, cursor, title, (int)sizeof title);
}

int main(void)
{
	printf("test: the saves screen\n");
	bust_slots *const s = bust_slots_create();
	snprintf(s->dir, sizeof s->dir, "build/test_slot_screen_dir");   /* nothing is written: the screen only selects and deletes */
	s->slots[0].used = true;
	s->slots[2].used = true;
	bust_slots_select(s, 0);
	bust_slot_screen sc;
	bust_slot_screen_open(&sc, s);
	char r[8][48];
	int cur = -1, n = rows(&sc, r, &cur);
	CHECK(n == BUST_SLOT_COUNT && cur == 0 && !strcmp(r[0], "SLOT 1") && !strcmp(r[1], "SLOT 2") && !strstr(r[n - 1], "BACK"),
		"the slots by their default names (BACK is the bar's), the current marked (%d)", n);
	{   /* the right column: a used slot's completion (no content here: unknown), an empty one's EMPTY */
		char v[8][16], title[64];
		bust_slot_screen_rows_v(&sc, r, v, 8, &cur, title, (int)sizeof title);
		CHECK(!strcmp(v[0], "??%") && !strcmp(v[1], "EMPTY"), "the completion column (%s, %s)", v[0], v[1]);
		CHECK(bust_slot_screen_icons_slot(&sc) == 0, "the bar shows the slot under the cursor's dancers");
	}
	/* the current slot: no LOAD, no COPY; RENAME, ERASE, CANCEL */
	bust_slot_screen_input(&sc, BUST_PAD_CROSS);
	n = rows(&sc, r, &cur);
	CHECK(sc.mode == BUST_SLOT_ACTION && n == 3 && strstr(r[0], "RENAME") && strstr(r[1], "ERASE") && strstr(r[2], "CANCEL"),
		"the current slot's actions (%d)", n);
	/* RENAME by the pad (the grid, slot_screen.h): Cross writes A, Right then Cross B, Square deletes it, L1 back to the first
	 * place and Cross writes B over the A, Cross again a second B */
	bust_slot_screen_input(&sc, BUST_PAD_CROSS);
	CHECK(sc.mode == BUST_SLOT_RENAME && bust_slot_screen_typing(&sc) && sc.place == 0, "RENAME edits the name");
	bust_slot_screen_input(&sc, BUST_PAD_CROSS);
	CHECK(!strcmp(sc.edit, "A") && sc.place == 1 && sc.cue == BUST_FE_SEL_CUE_MOVE, "Cross writes the grid's A, the soft sound (%s)", sc.edit);
	bust_slot_screen_input(&sc, BUST_PAD_RIGHT);
	bust_slot_screen_input(&sc, BUST_PAD_CROSS);
	bust_slot_screen_input(&sc, BUST_PAD_SQUARE);
	CHECK(!strcmp(sc.edit, "A") && sc.place == 1, "Square deletes the last (%s)", sc.edit);
	bust_slot_screen_input(&sc, BUST_PAD_L1);
	bust_slot_screen_input(&sc, BUST_PAD_CROSS);
	bust_slot_screen_input(&sc, BUST_PAD_CROSS);
	n = rows(&sc, r, &cur);
	CHECK(!strcmp(sc.edit, "BB") && n == 1 && !strcmp(r[0], "BB"), "written over and on (%s)", sc.edit);
	/* Start goes to FINISH, a second Start asks; NO stays, YES keeps */
	bust_slot_screen_input(&sc, BUST_PAD_START);
	CHECK(sc.gy == BUST_SLOT_GRID_ROWS && sc.gx == BUST_SLOT_GRID_FINISH && !sc.ask, "Start: to FINISH");
	bust_slot_screen_input(&sc, BUST_PAD_START);
	CHECK(sc.ask == 2 && sc.sub == 0, "a second Start asks");
	{   /* the question's rows have no value: whatever the caller's buffer held is cleared */
		char qr[8][48], qv[8][16], title[64];
		int qc = -1;
		memset(qv, 'x', sizeof qv);
		int const qn = bust_slot_screen_rows_v(&sc, qr, qv, 8, &qc, title, (int)sizeof title);
		CHECK(qn == 3 && qc == 1 && bust_slot_screen_asking(&sc) && !strcmp(qr[0], "RENAME TO BB?") && !strcmp(title, "RENAME") && !qv[0][0] && !qv[1][0] && !qv[2][0],
			"RENAME's title, the question's line, NO and YES without a value (%d %s / %s)", qn, title, qr[0]);
	}
	bust_slot_screen_input(&sc, BUST_PAD_CROSS);
	CHECK(sc.mode == BUST_SLOT_RENAME && !sc.ask, "NO stays");
	bust_slot_screen_input(&sc, BUST_PAD_START);
	bust_slot_screen_input(&sc, BUST_PAD_DOWN);
	bust_slot_screen_input(&sc, BUST_PAD_CROSS);
	CHECK(sc.mode == BUST_SLOT_ACTION && sc.renamed && !strcmp(s->slots[0].name, "BB"), "YES keeps the name (%s)", s->slots[0].name);
	/* BACK goes to EXIT, a second BACK asks, YES leaves without the new name; a full name: Cross is an error */
	bust_slot_screen_input(&sc, BUST_PAD_CROSS);
	for (int k = 0; k < 8; k++) {
		bust_slot_screen_input(&sc, BUST_PAD_CROSS);
	}
	CHECK(strlen(sc.edit) == 10 && sc.cue == BUST_FE_SEL_CUE_MOVE, "ten places (%s)", sc.edit);
	bust_slot_screen_input(&sc, BUST_PAD_CROSS);
	CHECK(strlen(sc.edit) == 10 && sc.cue == bust_fe_leave_cue(), "past the last place: the error sound");
	sc.gy = BUST_SLOT_GRID_ROWS;
	sc.gx = BUST_SLOT_GRID_BACKSPACE;
	bust_slot_screen_input(&sc, BUST_PAD_CROSS);
	CHECK(strlen(sc.edit) == 9 && sc.cue == BUST_FE_SEL_CUE_MOVE && !sc.ask, "BACKSPACE erases the character before the place (%s)", sc.edit);
	bust_slot_screen_input(&sc, BUST_PAD_BACK);
	CHECK(sc.ask == 1 && sc.sub == 0, "BACK asks at once, NO first");
	bust_slot_screen_input(&sc, BUST_PAD_DOWN);
	bust_slot_screen_input(&sc, BUST_PAD_CROSS);
	CHECK(sc.mode == BUST_SLOT_ACTION && !strcmp(s->slots[0].name, "BB"), "BACK's YES leaves the name as it was (%s)", s->slots[0].name);
	/* RENAME by typing: lower case upper-cased, what names cannot hold dropped, cut at 10; Esc leaves the name as it was */
	bust_slot_screen_input(&sc, BUST_PAD_CROSS);
	CHECK(bust_slot_screen_type(&sc, "x\xc3\xa9_y z-1234567890", false, false, false) && !strcmp(sc.edit, "BBXY Z-123"), "typed (%s)", sc.edit);
	bust_slot_screen_type(&sc, "", true, false, false);
	CHECK(!strcmp(sc.edit, "BBXY Z-12"), "Backspace (%s)", sc.edit);
	bust_slot_screen_type(&sc, "", false, false, true);
	CHECK(sc.mode == BUST_SLOT_ACTION && !strcmp(s->slots[0].name, "BB"), "Esc leaves it (%s)", s->slots[0].name);
	bust_slot_screen_input(&sc, BUST_PAD_CROSS);
	bust_slot_screen_type(&sc, "  my  save  ", false, true, false);
	CHECK(!strcmp(s->slots[0].name, "BB  MY  SA"), "Enter keeps it, cut at 10 (%s)", s->slots[0].name);
	bust_slot_screen_input(&sc, BUST_PAD_CROSS);
	for (int k = 0; k < 12; k++) {
		bust_slot_screen_type(&sc, "", true, false, false);
	}
	bust_slot_screen_type(&sc, "   ", false, true, false);
	CHECK(!s->slots[0].name[0], "an empty name is the default");
	rows(&sc, r, &cur);
	CHECK(sc.mode == BUST_SLOT_ACTION && cur == 0, "back on the actions, on RENAME");
	bust_slot_screen_input(&sc, BUST_PAD_CIRCLE);
	CHECK(sc.mode == BUST_SLOT_PICK && sc.open, "Circle goes back to the list");
	/* another used slot: LOAD, COPY, RENAME, ERASE, CANCEL */
	bust_slot_screen_input(&sc, BUST_PAD_DOWN);
	bust_slot_screen_input(&sc, BUST_PAD_DOWN);
	bust_slot_screen_input(&sc, BUST_PAD_START);
	n = rows(&sc, r, &cur);
	CHECK(n == 5 && strstr(r[0], "LOAD") && strstr(r[1], "COPY CURRENT HERE") && strstr(r[2], "RENAME") && strstr(r[3], "ERASE"), "a used slot's actions (%d)", n);
	/* ERASE asks, NO by default */
	for (int k = 0; k < 3; k++) {
		bust_slot_screen_input(&sc, BUST_PAD_DOWN);
	}
	bust_slot_screen_input(&sc, BUST_PAD_CROSS);
	n = rows(&sc, r, &cur);
	CHECK(sc.mode == BUST_SLOT_ERASE && n == 3 && cur == 1 && !strcmp(r[0], "ERASE SLOT 3?") && !strcmp(r[1], "NO"), "ERASE asks, on NO (%s)", r[0]);
	CHECK(!bust_slot_screen_point(&sc, 0) && bust_slot_screen_point(&sc, 1) && sc.sub == 0, "the question's line is no target, NO is");
	bust_slot_screen_input(&sc, BUST_PAD_RIGHT);
	CHECK(sc.sub == 1, "Right goes to YES beside it");
	bust_slot_screen_input(&sc, BUST_PAD_LEFT);
	bust_slot_screen_input(&sc, BUST_PAD_CROSS);
	CHECK(sc.mode == BUST_SLOT_ACTION && s->slots[2].used, "NO keeps the slot");
	for (int k = 0; k < 3; k++) {
		bust_slot_screen_input(&sc, BUST_PAD_DOWN);
	}
	bust_slot_screen_input(&sc, BUST_PAD_CROSS);
	bust_slot_screen_input(&sc, BUST_PAD_DOWN);
	bust_slot_screen_input(&sc, BUST_PAD_CROSS);
	CHECK(sc.mode == BUST_SLOT_PICK && !s->slots[2].used && sc.open, "YES erases and returns to the list");
	CHECK(bust_slot_screen_icons_slot(&sc) == -1, "an empty slot shows no dancers");
	/* an empty slot: NEW GAME (a fresh game, at once) or COPY CURRENT HERE (at once) */
	bust_slot_screen_input(&sc, BUST_PAD_CROSS);
	n = rows(&sc, r, &cur);
	CHECK(n == 3 && strstr(r[0], "NEW GAME") && strstr(r[1], "COPY CURRENT HERE") && strstr(r[2], "CANCEL"), "an empty slot's actions (%d)", n);
	bust_slot_screen_input(&sc, BUST_PAD_CROSS);
	CHECK(sc.open && sc.mode == BUST_SLOT_PICK && sc.cursor == 2 && sc.taken && s->current == 2 && s->slots[2].used,
		"NEW GAME starts a fresh game in it, back on the slots with the cursor on it, the caller to take it");
	/* COPY CURRENT HERE over a used slot asks first, then takes it */
	bust_slot_screen_open(&sc, s);
	CHECK(bust_slot_screen_point(&sc, 0), "slot 1 pointed");
	bust_slot_screen_input(&sc, BUST_PAD_CROSS);
	bust_slot_screen_input(&sc, BUST_PAD_DOWN);
	bust_slot_screen_input(&sc, BUST_PAD_CROSS);
	n = rows(&sc, r, &cur);
	CHECK(sc.mode == BUST_SLOT_COPY && n == 3 && strstr(r[0], "COPY THE CURRENT SAVE OVER") && cur == 1, "COPY asks over a used slot (%s)", r[0]);
	bust_slot_screen_input(&sc, BUST_PAD_RIGHT);
	bust_slot_screen_input(&sc, BUST_PAD_CROSS);
	CHECK(sc.open && sc.mode == BUST_SLOT_PICK && sc.cursor == 0 && sc.taken && s->current == 0 && s->slots[0].used,
		"the copy takes the slot, back on the slots");
	bust_slot_screen_input(&sc, BUST_PAD_DOWN);
	CHECK(!sc.taken, "taken is the one input's");
	/* BACK closes, with the back sound */
	bust_slot_screen_open(&sc, s);
	bust_slot_screen_input(&sc, BUST_PAD_BACK);
	CHECK(!sc.open && sc.cue == BUST_FE_CUE_BACK, "BACK closes");
	bust_slots_destroy(s);
	{   /* RESTORE: the slots marked at load asked in turn, NO first; BACK and NO keep the slot; then the screen closes */
		bust_slots *const m = bust_slots_create();
		snprintf(m->dir, sizeof m->dir, "/tmp/bust-test-slot-screen-restore");
		CHECK(system("rm -rf /tmp/bust-test-slot-screen-restore && mkdir -p /tmp/bust-test-slot-screen-restore") == 0, "a scratch directory");
		m->slots[0].used = m->slots[3].used = true;
		bust_slots_select(m, 0);
		bust_slot_screen q;
		bust_slot_screen_open_restore(&q, m, true);
		CHECK(!q.open, "nothing marked: nothing asked");
		m->conflict[0] = m->conflict[3] = true;
		bust_slot_screen_open_restore(&q, m, true);
		char qr[8][48];
		int qc = -1, qn = rows(&q, qr, &qc);
		CHECK(q.open && q.mode == BUST_SLOT_RESTORE && qn == 3 && strstr(qr[0], "AUTOSAVE") && strstr(qr[0], "SLOT 1") && qc == 1,
			"the first marked slot asked, NO under the cursor (%s, %d)", qr[0], qc);
		CHECK(bust_slot_screen_asking(&q), "a question is up");
		bust_slot_screen_input(&q, BUST_PAD_BACK);
		qn = rows(&q, qr, &qc);
		CHECK(q.open && !m->conflict[0] && strstr(qr[0], "SLOT 4"), "BACK keeps slot 1 and asks slot 4 next (%s)", qr[0]);
		bust_slot_screen_input(&q, BUST_PAD_CROSS);
		CHECK(!q.open && bust_slots_conflict(m) < 0, "NO keeps slot 4; none left: the screen closes");
		system("rm -rf /tmp/bust-test-slot-screen-restore");
		bust_slots_destroy(m);
	}
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
