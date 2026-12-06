/* test_ui_tree.c — the container layout (app/ui_tree.h) on small trees whose boxes are worked out by hand: each size rule,
 * the room shared among boxes that fill (evened out from the narrowest, taken from the widest down to their floors, a unit
 * left over to the first), each alignment's rounding, shared columns, floating anchors, moves after the layout, scrolling,
 * and a tree past its capacity. */
#include <stdio.h>

#include "../src/app/ui_tree.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)

enum { MAX = 64 };
static bust_ui_box g_box[MAX];
static bust_ui_tree g_t;

#define FIX(w, h) .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED), .min_w = (s16)(w), .min_h = (s16)(h)
#define BOX(...) BUST_UI_BOX(&g_t, { __VA_ARGS__ })

static bool box_is(int const i, int const x, int const y, int const w, int const h)
{
	bust_ui_box const *const b = &g_box[i];
	bool const ok = b->x == x && b->y == y && b->w == w && b->h == h;
	if (!ok) {
		printf("  box %d is %d %d %d %d, wanted %d %d %d %d\n", i, b->x, b->y, b->w, b->h, x, y, w, h);
	}
	return ok;
}

static void check_rules(void)
{
	bust_ui_tree_begin(&g_t, g_box, MAX);
	BOX(.dir = BUST_UI_ROW, .pad = { 5, 5, 2, 2 }, .gap = 4) {
		bust_ui_leaf(&g_t, (bust_ui_box){ FIX(10, 8) });
		bust_ui_leaf(&g_t, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_CONTENT, BUST_UI_CONTENT), .min_w = 20, .min_h = 8 });
		bust_ui_leaf(&g_t, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FILL, BUST_UI_FILL) });
	}
	CHECK(bust_ui_tree_run(&g_t, 0, 0, 100, 20), "the tree runs");
	CHECK(box_is(1, 5, 2, 10, 8) && box_is(2, 19, 2, 20, 8) && box_is(3, 43, 2, 52, 16),
		"fixed, content, then fill taking the rest of the 90 inside (52) and the height inside");
}

/* three boxes that fill, their content 10, 20 and 50 wide, in a row `w` wide */
static void even_row(int const w, int const floor, int const c0, int const c1, int const c2)
{
	bust_ui_tree_begin(&g_t, g_box, MAX);
	int const content[3] = { c0, c1, c2 };
	BOX(.dir = BUST_UI_ROW) {
		for (int k = 0; k < 3; k++) {
			BOX(.size = BUST_UI_SIZE(BUST_UI_FILL, BUST_UI_FIXED), .min_w = (s16)floor, .min_h = 4) {
				bust_ui_leaf(&g_t, (bust_ui_box){ FIX(content[k], 4) });
			}
		}
	}
	bust_ui_tree_run(&g_t, 0, 0, w, 4);
}

static void check_sharing(void)
{
	even_row(100, 0, 10, 20, 50);
	CHECK(g_box[1].w == 25 && g_box[3].w == 25 && g_box[5].w == 50, "20 more: the 10 grows to 20, then both to 25 (%d %d %d)", g_box[1].w, g_box[3].w,
		g_box[5].w);
	even_row(101, 0, 10, 20, 50);
	CHECK(g_box[1].w == 26 && g_box[3].w == 25 && g_box[5].w == 50 && g_box[3].x == 26 && g_box[5].x == 51,
		"21 more: the odd unit to the first (%d %d %d)", g_box[1].w, g_box[3].w, g_box[5].w);
	even_row(200, 0, 10, 20, 50);
	CHECK(g_box[1].w == 67 && g_box[3].w == 67 && g_box[5].w == 66, "120 more: all three even, 200 = 67 + 67 + 66 (%d %d %d)", g_box[1].w, g_box[3].w,
		g_box[5].w);
	even_row(60, 10, 40, 40, 0);
	CHECK(g_box[1].w == 25 && g_box[3].w == 25 && g_box[5].w == 10, "20 less: the two widest give 15 each, the third stays at its floor (%d %d %d)",
		g_box[1].w, g_box[3].w, g_box[5].w);
	even_row(30, 10, 40, 40, 0);
	CHECK(g_box[1].w == 10 && g_box[3].w == 10 && g_box[5].w == 10, "too little room: all at their floor, the rest overflows (%d %d %d)", g_box[1].w,
		g_box[3].w, g_box[5].w);
	bust_ui_tree_begin(&g_t, g_box, MAX);
	BOX(.dir = BUST_UI_ROW) {
		BOX(.size = BUST_UI_SIZE(BUST_UI_FILL, BUST_UI_FIXED), .min_w = 35, .min_h = 4) {
			bust_ui_leaf(&g_t, (bust_ui_box){ FIX(40, 4) });
		}
		BOX(.size = BUST_UI_SIZE(BUST_UI_FILL, BUST_UI_FIXED), .min_w = 10, .min_h = 4) {
			bust_ui_leaf(&g_t, (bust_ui_box){ FIX(40, 4) });
		}
	}
	bust_ui_tree_run(&g_t, 0, 0, 60, 4);
	CHECK(g_box[1].w == 35 && g_box[3].w == 25, "20 less, one floor at 35: both give 5, then the other gives the last 10 (%d %d)", g_box[1].w, g_box[3].w);
}

/* a 4 (or 5) wide box in an 11 (or 10) wide row, aligned */
static int aligned(int const align, int const room, int const w)
{
	bust_ui_tree_begin(&g_t, g_box, MAX);
	BOX(.dir = BUST_UI_ROW, .align_x = (u8)align) {
		bust_ui_leaf(&g_t, (bust_ui_box){ FIX(w, 1) });
	}
	bust_ui_tree_run(&g_t, 0, 0, room, 1);
	return g_box[1].x;
}

static void check_alignments(void)
{
	CHECK(aligned(BUST_UI_START, 11, 4) == 0 && aligned(BUST_UI_END, 11, 4) == 7, "start and end");
	CHECK(aligned(BUST_UI_CENTRE, 11, 4) == 3 && aligned(BUST_UI_CENTRE_UP, 11, 4) == 4 && aligned(BUST_UI_MIDDLE, 11, 4) == 3, "7 spare: 3, 4, 11/2 - 4/2 = 3");
	CHECK(aligned(BUST_UI_CENTRE, 10, 5) == 2 && aligned(BUST_UI_CENTRE_UP, 10, 5) == 3 && aligned(BUST_UI_MIDDLE, 10, 5) == 3, "5 spare: 2, 3, 10/2 - 5/2 = 3");
	CHECK(aligned(BUST_UI_CENTRE, 10, 14) == -2, "a wider box overflows both sides (C's division: -4 / 2)");
}

static void check_nesting(void)
{
	bust_ui_tree_begin(&g_t, g_box, MAX);
	BOX(.dir = BUST_UI_COLUMN, .gap = 2, .align_x = BUST_UI_CENTRE) {
		BOX(.size = BUST_UI_SIZE(BUST_UI_CONTENT, BUST_UI_CONTENT), .dir = BUST_UI_ROW, .pad = { 1, 1, 1, 1 }, .gap = 3, .align_y = BUST_UI_END) {
			bust_ui_leaf(&g_t, (bust_ui_box){ FIX(10, 5) });
			bust_ui_leaf(&g_t, (bust_ui_box){ FIX(7, 9) });
		}
		bust_ui_leaf(&g_t, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FILL, BUST_UI_FILL) });
	}
	bust_ui_tree_run(&g_t, 0, 0, 50, 100);
	CHECK(box_is(1, 14, 0, 22, 11), "a row as wide as its content and padding (22 x 11), centred in the column");
	CHECK(box_is(2, 15, 5, 10, 5) && box_is(3, 28, 1, 7, 9), "its children inside the padding, 3 apart, at its bottom");
	CHECK(box_is(4, 0, 13, 50, 87), "the column's filler: below the row and the gap, the rest of the height, the width across");
}

static void check_shared(void)
{
	bust_ui_tree_begin(&g_t, g_box, MAX);
	int const name[2] = { 30, 50 };
	BOX(.dir = BUST_UI_COLUMN) {
		for (int k = 0; k < 2; k++) {
			BOX(.size = BUST_UI_SIZE(BUST_UI_FILL, BUST_UI_FIXED), .min_h = 10, .dir = BUST_UI_ROW, .gap = 6) {
				BOX(.size = BUST_UI_SIZE(BUST_UI_SHARED, BUST_UI_FIXED), .share = 1, .min_h = 10, .pad = { 4, 4, 0, 0 }) {
					bust_ui_leaf(&g_t, (bust_ui_box){ FIX(name[k], 8) });
				}
				bust_ui_leaf(&g_t, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FILL, BUST_UI_FILL) });
			}
		}
	}
	bust_ui_tree_run(&g_t, 0, 0, 200, 20);
	CHECK(g_box[2].w == 58 && g_box[6].w == 58, "both names' plates as wide as the widest, 50 + 8 (%d %d)", g_box[2].w, g_box[6].w);
	CHECK(box_is(4, 64, 0, 136, 10) && box_is(8, 64, 10, 136, 10), "the values start at one column");
}

static void check_floating(void)
{
	bust_ui_tree_begin(&g_t, g_box, MAX);
	BOX(.dir = BUST_UI_ROW, .gap = 50) {
		bust_ui_leaf(&g_t, (bust_ui_box){ FIX(20, 10), .floating = BUST_UI_ON_ROOT, .anchor = BUST_UI_ANCHOR(2, 2), .fx = -3, .fy = -4 });
		bust_ui_leaf(&g_t, (bust_ui_box){ FIX(10, 10) });
		BOX(FIX(60, 40), .pad = { 7, 7, 7, 7 }, .dx = 5, .dy = 6) {
			bust_ui_leaf(&g_t, (bust_ui_box){ FIX(21, 9), .floating = BUST_UI_ON_PARENT, .anchor = BUST_UI_ANCHOR(1, 1) });
			bust_ui_leaf(&g_t, (bust_ui_box){ .size = BUST_UI_SIZE(BUST_UI_FILL, BUST_UI_FIXED), .min_h = 3, .floating = BUST_UI_ON_PARENT, .anchor = BUST_UI_ANCHOR(0, 2) });
			bust_ui_leaf(&g_t, (bust_ui_box){ FIX(4, 4), .dx = 1 });
		}
	}
	bust_ui_tree_run(&g_t, 0, 0, 200, 100);
	CHECK(box_is(1, 177, 86, 20, 10), "on the root's bottom right, 3 and 4 in");
	CHECK(box_is(2, 0, 0, 10, 10) && box_is(3, 65, 6, 60, 40), "the floating box takes no room or gap: the next ones at 0 and 10 + 50, the last moved 5, 6");
	CHECK(box_is(4, 85, 22, 21, 9), "centred on its moved parent, each half rounded down: 65 + 30 - 10, 6 + 20 - 4");
	CHECK(box_is(5, 65, 43, 60, 3), "on its parent's bottom, as wide as it");
	CHECK(box_is(6, 73, 13, 4, 4), "a child moves with its parent, and by its own move");
}

static void check_scroll(void)
{
	bust_ui_tree_begin(&g_t, g_box, MAX);
	BOX(.dir = BUST_UI_COLUMN, .pad = { 0, 0, 3, 0 }, .scroll = 7, .flags = BUST_UI_CLIP) {
		bust_ui_leaf(&g_t, (bust_ui_box){ FIX(10, 10) });
		bust_ui_leaf(&g_t, (bust_ui_box){ FIX(10, 10) });
	}
	bust_ui_tree_run(&g_t, 0, 0, 10, 15);
	CHECK(g_box[1].y == -4 && g_box[2].y == 6, "scrolled 7: the children at 3 - 7 and 13 - 7 (%d %d)", g_box[1].y, g_box[2].y);
}

static void check_capacity(void)
{
	bust_ui_tree_begin(&g_t, g_box, 3);
	BOX(.dir = BUST_UI_ROW) {
		BOX(FIX(1, 1)) {
			bust_ui_leaf(&g_t, (bust_ui_box){ FIX(1, 1) });
			BOX(FIX(1, 1)) {
				CHECK(bust_ui_leaf(&g_t, (bust_ui_box){ FIX(1, 1) }) < 0, "past the capacity: no box");
			}
		}
		bust_ui_leaf(&g_t, (bust_ui_box){ FIX(1, 1) });
	}
	CHECK(g_t.full && g_t.count == 3 && g_t.open == -1 && g_t.lost == 0, "cut at 3, every box closed (%d, open %d, lost %d)", g_t.count, g_t.open, g_t.lost);
	CHECK(!bust_ui_tree_run(&g_t, 0, 0, 10, 10), "a cut tree is not laid out");
}

int main(void)
{
	check_rules();
	check_sharing();
	check_alignments();
	check_nesting();
	check_shared();
	check_floating();
	check_scroll();
	check_capacity();
	printf(failures ? "%d failures\n" : "OK\n", failures);
	return failures != 0;
}
