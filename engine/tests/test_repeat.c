/* test_repeat.c — the menus' hold-repeat (game/repeat.h): a press fires, then BUST_REPEAT_FIRST ticks held, then every BUST_REPEAT_NEXT, per direction,
 * the same for every screen. */
#include <stdio.h>

#include "../src/game/matcher.h"
#include "../src/game/repeat.h"

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

int main(void)
{
	printf("test: the hold-repeat\n");
	bust_dir_repeat r = { 0 };
	/* held Down from tick 0: fires on the press, at FIRST, FIRST + NEXT, FIRST + 2 NEXT */
	enum { F = BUST_REPEAT_FIRST, N = BUST_REPEAT_NEXT };
	int fires[8], n = 0;
	for (int t = 0; t < F + 2 * N + 5; t++) {
		u32 f = bust_dir_repeat_step(&r, t == 0 ? BUST_PAD_DOWN : 0, BUST_PAD_DOWN);
		if (f & BUST_PAD_DOWN) {
			if (n < 8) {
				fires[n] = t;
			}
			n++;
		}
		CHECK(!(f & ~(u32)BUST_PAD_DOWN), "only Down fires (tick %d: %x)", t, f);
	}
	CHECK(n == 4 && fires[0] == 0 && fires[1] == F && fires[2] == F + N && fires[3] == F + 2 * N, "press, then FIRST ticks, then every NEXT (%d fires: %d %d %d)", n, fires[0], fires[1], fires[2]);
	/* released, then pressed again: starts over */
	CHECK(bust_dir_repeat_step(&r, 0, 0) == 0, "a release fires nothing");
	n = 0;
	for (int t = 0; t < F - 1; t++) {
		if (bust_dir_repeat_step(&r, t == 0 ? BUST_PAD_UP : 0, BUST_PAD_UP) & BUST_PAD_UP) {
			n++;
		}
	}
	CHECK(n == 1, "a new press waits the full FIRST again (%d fires in FIRST - 1 ticks)", n);
	/* directions count on their own */
	bust_dir_repeat q = { 0 };
	u32 got = 0;
	for (int t = 0; t < F + 15; t++) {
		got |= bust_dir_repeat_step(&q, t == 0 ? BUST_PAD_LEFT : t == 10 ? BUST_PAD_RIGHT : 0, BUST_PAD_LEFT | (t >= 10 ? BUST_PAD_RIGHT : 0));
	}
	CHECK((got & BUST_PAD_LEFT) && (got & BUST_PAD_RIGHT), "both directions fire");
	if (failures) {
		printf("FAILURES\n"); return 1;
	}
	printf("OK\n");
	return 0;
}
