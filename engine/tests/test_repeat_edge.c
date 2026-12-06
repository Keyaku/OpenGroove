/* test_repeat_edge.c — the hold-repeat's counters (game/repeat.h) at their edges: held with no press, a press in the middle of a
 * hold, long holds' spacing, the timer's cap, directions apart, a held direction while another is pressed. */
#include <stdio.h>

#include "../src/game/matcher.h"
#include "../src/game/repeat.h"

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

int main(void)
{
	printf("test: the hold-repeat's edges\n");
	CHECK(BUST_REPEAT_NEXT > 0 && BUST_REPEAT_NEXT <= BUST_REPEAT_FIRST && BUST_REPEAT_FIRST < 255, "the constants: first %d, next %d", BUST_REPEAT_FIRST, BUST_REPEAT_NEXT);

	/* one counter: nothing held fires nothing, however long */
	bust_repeat r = { 0 };
	int fires = 0;
	for (int t = 0; t < 1000; t++) {
		fires += bust_repeat_step(&r, false, false);
	}
	CHECK(fires == 0 && r.timer == 0, "not held: no fire");

	/* held without a press edge (a screen entered with the button down): it still repeats, after FIRST ticks */
	r = (bust_repeat){ 0 };
	int first = -1;
	for (int t = 1; t < 100; t++) {
		if (first >= 0) {
			break;
		}
		if (bust_repeat_step(&r, false, true)) {
			first = t;
		}
	}
	CHECK(first == BUST_REPEAT_FIRST, "held with no press fires at tick %d (want %d)", first, BUST_REPEAT_FIRST);

	/* a long hold: the press, FIRST, then evenly every NEXT */
	r = (bust_repeat){ 0 };
	int at[64], n = 0;
	for (int t = 0; t < 600; t++) {
		if (n >= 64) {
			break;
		}
		if (bust_repeat_step(&r, t == 0, true)) {
			at[n++] = t;
		}
	}
	CHECK(n >= 40 && at[0] == 0 && at[1] == BUST_REPEAT_FIRST, "the press, then the first repeat at %d", at[1]);
	int even = 1;
	for (int i = 2; i < n; i++) {
		if (at[i] - at[i - 1] != BUST_REPEAT_NEXT) {
			even = 0;
		}
	}
	CHECK(even, "every later repeat is %d ticks after the last", BUST_REPEAT_NEXT);

	/* a press in the middle of a hold fires at once and starts over at FIRST */
	r = (bust_repeat){ 0 };
	bust_repeat_step(&r, true, true);
	for (int t = 0; t < BUST_REPEAT_FIRST + 3; t++) {
		bust_repeat_step(&r, false, true);   /* fast now */
	}
	CHECK(r.fast, "in the fast phase");
	CHECK(bust_repeat_step(&r, true, true) && !r.fast && r.timer == 0, "a new press fires and drops the fast phase");
	int again = -1;
	for (int t = 1; t < 100; t++) {
		if (again >= 0) {
			break;
		}
		if (bust_repeat_step(&r, false, true)) {
			again = t;
		}
	}
	CHECK(again == BUST_REPEAT_FIRST, "and waits FIRST again (%d)", again);

	/* a release in the fast phase also starts over */
	for (int t = 0; t < BUST_REPEAT_FIRST + 3; t++) {
		bust_repeat_step(&r, false, true);
	}
	CHECK(!bust_repeat_step(&r, false, false) && !r.fast && r.timer == 0, "a release clears the phase");
	CHECK(!bust_repeat_step(&r, false, true), "held again with no press: not at once");

	/* a press with the button reported not held (a tap inside one tick) still fires */
	r = (bust_repeat){ 0 };
	CHECK(bust_repeat_step(&r, true, false), "a press fires even if already released");
	CHECK(!bust_repeat_step(&r, false, false), "and nothing follows");

	/* the four directions are independent */
	bust_dir_repeat d = { { { 0 } } };
	u32 got = bust_dir_repeat_step(&d, BUST_PAD_UP | BUST_PAD_LEFT, BUST_PAD_UP | BUST_PAD_LEFT);
	CHECK(got == (BUST_PAD_UP | BUST_PAD_LEFT), "two presses fire two directions (%x)", got);
	/* Left is released, Down pressed: Up keeps counting, Down fires at once, Left is gone */
	int up_at = -1;
	u32 down_first = 0;
	for (int t = 1; t < 60; t++) {
		u32 f = bust_dir_repeat_step(&d, t == 5 ? BUST_PAD_DOWN : 0, BUST_PAD_UP | (t >= 5 ? BUST_PAD_DOWN : 0));
		if (t == 5) {
			down_first = f;
		}
		if ((f & BUST_PAD_UP) && up_at < 0) {
			up_at = t;
		}
		CHECK(!(f & BUST_PAD_LEFT), "a released direction never fires (tick %d)", t);
	}
	CHECK(down_first == (BUST_PAD_DOWN), "Down fires on its press while Up is held (%x)", down_first);
	CHECK(up_at == BUST_REPEAT_FIRST, "Up's first repeat is unmoved by the others (tick %d)", up_at);
	/* a bit that is not a direction is ignored */
	bust_dir_repeat e = { { { 0 } } };
	CHECK(bust_dir_repeat_step(&e, BUST_PAD_CROSS | BUST_PAD_START, BUST_PAD_CROSS | BUST_PAD_START) == 0, "buttons that are not directions never fire");
	/* all four at once fire all four, then repeat together */
	bust_dir_repeat f4 = { { { 0 } } };
	u32 all = BUST_PAD_UP | BUST_PAD_DOWN | BUST_PAD_LEFT | BUST_PAD_RIGHT;
	CHECK(bust_dir_repeat_step(&f4, all, all) == all, "four presses fire four");
	u32 last = 0;
	for (int t = 1; t <= BUST_REPEAT_FIRST; t++) {
		last = bust_dir_repeat_step(&f4, 0, all);
	}
	CHECK(last == all, "and repeat together at FIRST (%x)", last);

	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
