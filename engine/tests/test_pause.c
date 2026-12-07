/* test_pause.c — the pause menu's rules and its layout from the EXE. */
#include <stdio.h>
#include <string.h>

#include "../src/format/assets.h"
#include "../src/game/matcher.h"
#include "../src/game/pause.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

int main(int const argc, char **const argv)
{
	printf("test: the pause menu\n");
	bust_pause p;
	bust_pause_init(&p, NULL);
	bust_pause_open(&p);
	CHECK(p.active && p.choice == 0 && p.cue == BUST_PAUSE_CUE_OPEN, "opens on RETRY with cue 0x23");
	/* A confirm inside the first 30 frames is ignored. */
	CHECK(bust_pause_tick(&p, BUST_PAD_START) == BUST_PAUSE_NONE && p.active, "the opening press does not confirm");
	/* Down selects QUIT (sets, not toggles) and plays cue 0x1f once. */
	bust_pause_tick(&p, BUST_PAD_DOWN);
	CHECK(p.choice == 1 && p.cue == BUST_PAUSE_CUE_MOVE, "Down selects QUIT with cue 0x1f");
	bust_pause_tick(&p, BUST_PAD_DOWN);
	CHECK(p.choice == 1 && p.cue == 0, "Down again changes nothing and is silent");
	bust_pause_tick(&p, BUST_PAD_UP);
	CHECK(p.choice == 0, "Up selects RETRY");
	for (int i = 0; i < 40; i++) {
		bust_pause_tick(&p, 0);
	}
	CHECK(bust_pause_tick(&p, BUST_PAD_CROSS) == BUST_PAUSE_RETRY && !p.active, "Cross confirms RETRY after the lock");
	bust_pause_open(&p);
	bust_pause_tick(&p, BUST_PAD_DOWN);
	for (int i = 0; i < 40; i++) {
		bust_pause_tick(&p, 0);
	}
	CHECK(bust_pause_tick(&p, BUST_PAD_START) == BUST_PAUSE_QUIT, "Start confirms QUIT");

	/* the port's Free Play prompt: three rows, RETRY / EXIT STAGE / QUIT */
	bust_pause fp;
	bust_pause_init_prompt(&fp, NULL);
	bust_pause_open(&fp);
	fp.frames = BUST_PAUSE_LOCK_FRAMES;
	bust_pause_tick(&fp, BUST_PAD_DOWN);
	CHECK(fp.choice == 1 && fp.cue == BUST_PAUSE_CUE_MOVE, "down to EXIT STAGE");
	bust_pause_tick(&fp, BUST_PAD_DOWN);
	bust_pause_tick(&fp, BUST_PAD_DOWN);
	CHECK(fp.choice == 2, "QUIT is the last row");
	bust_pause_tick(&fp, BUST_PAD_UP);
	CHECK(bust_pause_tick(&fp, BUST_PAD_CROSS) == BUST_PAUSE_EXIT && !fp.active, "EXIT STAGE confirms");

	/* Practice's pause (the port's): RETRY / MANUAL / QUIT, locked as the battle's; set back, the battle's two rows */
	bust_pause pp;
	bust_pause_init(&pp, NULL);
	bust_pause_set_manual(&pp, true);
	bust_pause_open(&pp);
	CHECK(pp.prompt && pp.manual && !strcmp(pp.exit, "MANUAL") && pp.choice == 0, "Practice's pause: three rows, MANUAL in the middle");
	bust_pause_tick(&pp, BUST_PAD_DOWN);
	CHECK(bust_pause_tick(&pp, BUST_PAD_CROSS) == BUST_PAUSE_NONE && pp.active, "locked as the battle's pause");
	pp.frames = BUST_PAUSE_LOCK_FRAMES;
	CHECK(bust_pause_tick(&pp, BUST_PAD_CROSS) == BUST_PAUSE_MANUAL && !pp.active, "MANUAL confirms");
	bust_pause_set_manual(&pp, false);
	bust_pause_open(&pp);
	pp.frames = BUST_PAUSE_LOCK_FRAMES;
	bust_pause_tick(&pp, BUST_PAD_DOWN);
	CHECK(!pp.prompt && !pp.manual && pp.choice == 1 && bust_pause_tick(&pp, BUST_PAD_CROSS) == BUST_PAUSE_QUIT, "set back: RETRY / QUIT");

	/* the port's quit dialog: NO first, YES above it, Triangle is NO, no lock */
	bust_pause q;
	bust_pause_init_ask(&q, NULL);
	bust_pause_open(&q);
	CHECK(q.choice == 1 && !strcmp(q.title, "REALLY QUIT?"), "it opens on NO");
	CHECK(bust_pause_tick(&q, BUST_PAD_START) == BUST_PAUSE_NO && !q.active, "a confirm on NO closes it");
	bust_pause_open(&q);
	bust_pause_tick(&q, BUST_PAD_UP);
	CHECK(bust_pause_tick(&q, BUST_PAD_CROSS) == BUST_PAUSE_YES, "YES quits");
	bust_pause_open(&q);
	bust_pause_tick(&q, BUST_PAD_UP);
	CHECK(bust_pause_tick(&q, BUST_PAD_BACK) == BUST_PAUSE_NO, "Circle is NO");

	/* The layout comes from the EXE's English column. */
	bust_assets *const a = bust_assets_open(argc > 1 ? argv[1] : ".");
	bust_exe exe;
	if (a && bust_exe_open(&exe, a)) {
		bust_pause_init(&p, &exe);
		printf("  x1 %#x x2 %#x width %#x \"%s\" \"%s\"\n", p.x1, p.x2, p.width, p.retry, p.quit);
		CHECK(p.x1 == 0xce && p.x2 == 0xd8, "line x from the tables");
		CHECK(!strcmp(p.retry, "RETRY"), "the RETRY string is read from the EXE (%s)", p.retry);
		/* the Dance View's dialog (view_mode_update): CANCEL / QUIT at x 194 / 216, width 124; a confirm acts at once,
		 * CANCEL closes it with cue 0x24 */
		bust_pause v;
		bust_pause_init_view(&v, &exe);
		CHECK(v.x1 == 194 && v.x2 == 216 && v.width == 124 && !strcmp(v.retry, "CANCEL") && !strcmp(v.quit, "QUIT"),
			"the view dialog's layout (%d %d %d %s %s)", v.x1, v.x2, v.width, v.retry, v.quit);
		bust_pause_open(&v);
		bust_pause_tick(&v, 0);
		CHECK(bust_pause_tick(&v, BUST_PAD_CROSS) == BUST_PAUSE_NONE && !v.active && v.cue == BUST_PAUSE_CUE_SELECT, "CANCEL closes it");
		bust_pause_open(&v);
		bust_pause_tick(&v, BUST_PAD_DOWN);
		CHECK(bust_pause_tick(&v, BUST_PAD_START) == BUST_PAUSE_QUIT, "QUIT at once, no lock");
	}
	bust_assets_close(a);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
