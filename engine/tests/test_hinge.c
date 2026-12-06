/* test_hinge.c — a fold's hinge or two screens' gap as the layout's separator (platform/sdl.h bust_hinge_parse,
 * bust_hinge_fit; .claude/docs/engine/ANDROID.md "Folds and two screens"). */
#include <stdio.h>
#include <string.h>

#include "../src/platform/sdl.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { failures++; printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); } } while (0)

int main(void)
{
	int h[4], x, y, w, ht;
	bool across;
	printf("test: a flip phone half open (1080 x 2640, a 40-pixel fold at half its height)\n");
	CHECK(bust_hinge_parse("across 0.5,40", 1080, 2640, h, &across) && across && h[0] == 0 && h[1] == 1300 && h[2] == 1080 && h[3] == 40,
		"across at 1300, 40 thick (%d %d %d %d)", h[0], h[1], h[2], h[3]);
	bust_hinge_fit(h, across, 1080, 2640, 4.0f / 3.0f, 60, &x, &y, &w, &ht);
	CHECK(w == 1080 && ht == 810 && x == 0 && y == 60 && y + ht <= h[1], "the 4:3 picture over the whole width, above the fold (%d %d %d %d)", x, y, w, ht);
	printf("test: a book-style phone held wide, half open (2208 x 1768, the fold along it)\n");
	CHECK(bust_hinge_parse("along 0.5", 2208, 1768, h, &across) && !across && h[0] == 1104 && h[3] == 1768, "along at 1104 (%d %d %d %d)", h[0], h[1], h[2], h[3]);
	bust_hinge_fit(h, across, 2208, 1768, 4.0f / 3.0f, 0, &x, &y, &w, &ht);
	CHECK(x + w <= 1104 && w == 1104 && ht == 828 && y == (1768 - 828) / 2, "the picture in the left half, centred (%d %d %d %d)", x, y, w, ht);
	printf("test: two screens one above the other, a gap between (1920 x 2200: 1080 + 40 + 1080)\n");
	CHECK(bust_hinge_parse("0,1080,1920,40", 1920, 2200, h, &across) && across, "a gap of 40 is a hinge across");
	bust_hinge_fit(h, across, 1920, 2200, 4.0f / 3.0f, 0, &x, &y, &w, &ht);
	CHECK(ht == 1080 && w == 1440 && x == 240 && y == 0, "the picture fills the top screen's height (%d %d %d %d)", x, y, w, ht);
	printf("test: what is not a hinge\n");
	CHECK(!bust_hinge_parse("across 0", 1000, 1000, h, &across) && !bust_hinge_parse("0,500,300,10", 1000, 1000, h, &across)
		&& !bust_hinge_parse("", 1000, 1000, h, &across) && !bust_hinge_parse("nonsense", 1000, 1000, h, &across) && !h[2] && !h[3],
		"at an edge, a third of the width, empty or unreadable: none");
	{   /* a window's size stays inside BUST_WINDOW_SIDE_MAX a side with its shape (bust_window_size_fit) */
		int ww = 20480, wh = 11520;
		bust_window_size_fit(&ww, &wh);
		CHECK(ww == BUST_WINDOW_SIDE_MAX && wh == 9216, "a 20480 x 11520 window fits as %d x %d", ww, wh);
		ww = 9216; wh = 16386;
		bust_window_size_fit(&ww, &wh);
		CHECK(ww == 9214 && wh == BUST_WINDOW_SIDE_MAX, "a tall one fits as %d x %d", ww, wh);
		ww = 16384; wh = 16384;
		bust_window_size_fit(&ww, &wh);
		CHECK(ww == 16384 && wh == 16384, "the largest stays (%d x %d)", ww, wh);
		ww = 0; wh = -3;
		bust_window_size_fit(&ww, &wh);
		CHECK(ww == 1 && wh == 1, "no size is 1 x 1 (%d x %d)", ww, wh);
	}
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
