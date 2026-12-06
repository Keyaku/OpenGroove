/* test_ambience.c — the crowd fader (ambience_update, 0x800268a8). */
#include <stdio.h>

#include "../src/game/ambience.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

int main(void)
{
	bust_ambience a;
	bust_ambience_init(&a);
	CHECK(a.cur == 7 && a.mode == -1 && bust_ambience_update(&a) == -1, "idle at level 7");

	/* rise(6, 0x2d): 7 -> 45 in six ticks, linear with truncation, then idle at the target. */
	bust_ambience_rise(&a, 6, 0x2d);
	int prev = 7, last = 0;
	for (int i = 1; i <= 6; i++) {
		int l = bust_ambience_update(&a);
		CHECK(l >= prev, "rise is monotone (%d after %d)", l, prev);
		prev = l; last = l;
	}
	CHECK(last == 0x2d, "the rise ends at the target (%d)", last);
	CHECK(bust_ambience_update(&a) == -1 && a.mode == -1, "a reached target ends the rise");

	/* fall(0x32, 7): 45 -> 7 over 50 ticks, ending early once at or below the target. */
	bust_ambience_fall(&a, 0x32, 7);
	int n = 0, l = 0;
	while (a.mode != -1 && n < 100) {
		int const r = bust_ambience_update(&a);
		if (r >= 0) {
			l = r;
		}
		n++;
	}
	CHECK(l <= 8 && a.cur <= 8, "the fall reaches the floor (%d)", l);
	CHECK(n <= 52, "the fall takes about 50 ticks (%d)", n);

	/* swell(100, 0x55, 0x14): up to the target by tick 50, then back to the floor. */
	bust_ambience_init(&a);
	bust_ambience_swell(&a, 100, 0x55, 0x14);
	int peak = 0;
	for (int i = 1; i <= 100; i++) {
		int const r = bust_ambience_update(&a);
		if (r > peak) {
			peak = r;
		}
	}
	CHECK(peak >= 0x50, "the swell peaks near the target (%d)", peak);
	CHECK(a.cur == 0x14, "the swell ends on the floor (%d)", a.cur);
	if (failures) {
		return 1;
	}
	printf("OK\n");
	return 0;
}
