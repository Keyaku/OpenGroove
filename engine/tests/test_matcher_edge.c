/* test_matcher_edge.c — the pad history and matcher (game/matcher.h) at their edges, on hand-made step records: the ring's wrap
 * at 150, the scan window's clamp, chords split over frames, a step interrupted by another press, repeats, the first match in
 * slot order, the logical -> PS1 word for every button. No disc. */
#include <stdio.h>
#include <string.h>

#include "../src/game/matcher.h"

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

static bust_steps mk(u8 const *const b, int const n)
{
	bust_steps s;
	memset(&s, 0, sizeof s);
	memcpy(s.step, b, (size_t)n);
	s.len = (u8)n;
	return s;
}

static void idle(bust_pad_history *const h, int const n)
{
	for (int i = 0; i < n; i++) {
		bust_pad_push(h, 0);
	}
}

int main(void)
{
	printf("test: the pad history and the matcher at their edges\n");
	bust_pad_history h;

	/* every logical button maps to its PS1 bit, and only that */
	static struct { u32 logical; u16 psx; } const MAP[] = {
		{ BUST_PAD_UP, BUST_PSX_UP }, { BUST_PAD_DOWN, BUST_PSX_DOWN }, { BUST_PAD_LEFT, BUST_PSX_LEFT }, { BUST_PAD_RIGHT, BUST_PSX_RIGHT },
		{ BUST_PAD_START, BUST_PSX_START }, { BUST_PAD_TRIANGLE, BUST_PSX_TRIANGLE }, { BUST_PAD_CIRCLE, BUST_PSX_CIRCLE },
		{ BUST_PAD_CROSS, BUST_PSX_CROSS }, { BUST_PAD_SQUARE, BUST_PSX_SQUARE }, { BUST_PAD_L2, BUST_PSX_L2 }, { BUST_PAD_SELECT, BUST_PSX_SELECT },
	};
	u16 all = 0;
	for (int i = 0; i < BUST_ARRAY_LEN(MAP); i++) {
		CHECK(bust_pad_to_psx(MAP[i].logical) == MAP[i].psx, "logical %x -> psx %x (got %x)", MAP[i].logical, MAP[i].psx, bust_pad_to_psx(MAP[i].logical));
		CHECK(__builtin_popcount(MAP[i].psx) == 1 && !(all & MAP[i].psx), "psx bit %x is its own", MAP[i].psx);
		all |= MAP[i].psx;
	}
	CHECK(bust_pad_to_psx(0) == 0 && bust_pad_to_psx(BUST_PAD_L1 | BUST_PAD_R1) == 0, "no bits, and the shoulders have no PS1 bit here");
	CHECK(bust_pad_to_psx(BUST_PAD_UP | BUST_PAD_CIRCLE) == (BUST_PSX_UP | BUST_PSX_CIRCLE), "chords map bitwise");

	/* the ring: 150 entries, the cursor wraps, an old press drops out of the window it does not fill */
	bust_pad_history_init(&h);
	CHECK(h.cursor == 0 && h.prev == 0, "init clears the ring");
	for (int i = 0; i < BUST_PAD_RING_LEN; i++) {
		bust_pad_push(&h, 0);
	}
	CHECK(h.cursor == 0, "150 pushes bring the cursor round (%d)", h.cursor);
	bust_pad_push(&h, BUST_PSX_CIRCLE);
	CHECK(h.cursor == 1 && h.ring[1].rise == BUST_PSX_CIRCLE, "the next push is entry 1");
	bust_pad_push(&h, BUST_PSX_CIRCLE | BUST_PSX_CROSS);
	CHECK(h.ring[2].rise == BUST_PSX_CROSS && h.ring[2].fall == 0, "a second button rises alone");
	bust_pad_push(&h, BUST_PSX_CROSS);
	CHECK(h.ring[3].fall == BUST_PSX_CIRCLE && h.ring[3].rise == 0, "a release falls alone");

	/* the window: 1 frame sees only the newest entry; 150 the whole ring; beyond it clamps; 0 and negative see nothing */
	u8 const circle_b[] = { 0x02 };
	bust_steps const circle = mk(circle_b, 1);
	bust_pad_history_init(&h);
	bust_pad_push(&h, BUST_PSX_CIRCLE);
	CHECK(bust_match_sequence(&h, &circle, 1), "a press on the newest entry is seen by a 1-frame window");
	idle(&h, 1);
	CHECK(!bust_match_sequence(&h, &circle, 1) && bust_match_sequence(&h, &circle, 2), "one entry later it takes a 2-frame window");
	CHECK(!bust_match_sequence(&h, &circle, 0) && !bust_match_sequence(&h, &circle, -5), "a window of 0 or less sees nothing");
	idle(&h, 147);
	CHECK(bust_match_sequence(&h, &circle, 149), "a press 148 entries back is in a 149 window");
	CHECK(bust_match_sequence(&h, &circle, 150) && bust_match_sequence(&h, &circle, 100000), "a window over 150 clamps to the ring");
	idle(&h, 1);
	CHECK(bust_match_sequence(&h, &circle, 150), "the press is the ring's oldest entry, still in a full window");
	idle(&h, 1);
	CHECK(!bust_match_sequence(&h, &circle, 150), "one more push overwrites the press");

	/* a three-step sequence: Down, Right, Circle (dpad steps 0x40, 0x20; face 0x02) */
	u8 const hadou_b[] = { 0x40, 0x20, 0x02 };
	bust_steps const hadou = mk(hadou_b, 3);
	bust_pad_history_init(&h);
	bust_pad_push(&h, BUST_PSX_DOWN);
	bust_pad_push(&h, BUST_PSX_DOWN | BUST_PSX_RIGHT);
	bust_pad_push(&h, BUST_PSX_RIGHT);
	bust_pad_push(&h, BUST_PSX_RIGHT | BUST_PSX_CIRCLE);
	CHECK(bust_match_sequence(&h, &hadou, 20), "a rolled Down, Down+Right, Right, Right+Circle: the mixed frame matches no step, the Right step still follows");
	bust_pad_history_init(&h);
	bust_pad_push(&h, BUST_PSX_DOWN);
	bust_pad_push(&h, 0);
	bust_pad_push(&h, BUST_PSX_RIGHT);
	bust_pad_push(&h, 0);
	bust_pad_push(&h, BUST_PSX_CIRCLE);
	CHECK(bust_match_sequence(&h, &hadou, 20), "Down, Right, Circle with releases between");
	CHECK(!bust_match_sequence(&h, &hadou, 3), "the first step is outside a 3-frame window");
	bust_pad_push(&h, BUST_PSX_CIRCLE | BUST_PSX_CROSS);
	CHECK(bust_match_sequence(&h, &hadou, 20), "an extra button later does not undo the match");
	/* the wrong order */
	bust_pad_history_init(&h);
	bust_pad_push(&h, BUST_PSX_RIGHT); bust_pad_push(&h, 0);
	bust_pad_push(&h, BUST_PSX_DOWN); bust_pad_push(&h, 0);
	bust_pad_push(&h, BUST_PSX_CIRCLE);
	CHECK(!bust_match_sequence(&h, &hadou, 20), "Right before Down is not the sequence");
	/* a sequence spanning the ring's wrap */
	bust_pad_history_init(&h);
	idle(&h, 147);
	bust_pad_push(&h, BUST_PSX_DOWN); bust_pad_push(&h, 0);
	bust_pad_push(&h, BUST_PSX_RIGHT); bust_pad_push(&h, 0);
	bust_pad_push(&h, BUST_PSX_CIRCLE);
	CHECK(h.cursor < 6 && bust_match_sequence(&h, &hadou, 12), "a sequence across the ring's end (cursor %d)", h.cursor);

	/* a dpad direction held through the face step: the step compares the dpad nibble only on dpad edges */
	u8 const dc_b[] = { 0x10, 0x01 };
	bust_steps const up_tri = mk(dc_b, 2);
	bust_pad_history_init(&h);
	bust_pad_push(&h, BUST_PSX_UP);
	bust_pad_push(&h, BUST_PSX_UP | BUST_PSX_TRIANGLE);
	CHECK(bust_match_sequence(&h, &up_tri, 5), "Up held, then Triangle added");
	bust_pad_history_init(&h);
	bust_pad_push(&h, BUST_PSX_TRIANGLE);
	bust_pad_push(&h, BUST_PSX_TRIANGLE | BUST_PSX_UP);
	CHECK(!bust_match_sequence(&h, &up_tri, 5), "Triangle then Up is the other order");

	/* the finder: the first matching record in slot order wins; a slot whose mask misses the face nibble is skipped; an absent slot too */
	static bust_match_set set;
	static u8 mask[BUST_MATCH_SLOTS];
	memset(&set, 0, sizeof set);
	memset(mask, 0, sizeof mask);
	for (int s = 0; s < BUST_MATCH_SLOTS; s++) {
		mask[s] = 0x0f;
	}
	set.slot[2].present = true;
	set.slot[2].count = 2;
	set.slot[2].rec[0].steps = mk(circle_b, 1);
	set.slot[2].rec[0].code = 20;
	set.slot[2].rec[1].steps = mk(circle_b, 1);
	set.slot[2].rec[1].code = 21;
	set.slot[5].present = true;
	set.slot[5].count = 1;
	set.slot[5].rec[0].steps = mk(circle_b, 1);
	set.slot[5].rec[0].code = 50;
	set.slot[1].present = false;
	set.slot[1].count = 1;
	set.slot[1].rec[0].steps = mk(circle_b, 1);
	set.slot[1].rec[0].code = 10;
	bust_pad_history_init(&h);
	bust_pad_push(&h, BUST_PSX_CIRCLE);
	CHECK(bust_matcher_find(&h, &set, mask, 2, 10) == 20, "the first record of the first present slot (%d)", bust_matcher_find(&h, &set, mask, 2, 10));
	mask[2] = 0x04;
	CHECK(bust_matcher_find(&h, &set, mask, 2, 10) == 50, "slot 2's mask excludes this face: the next slot answers (%d)", bust_matcher_find(&h, &set, mask, 2, 10));
	CHECK(bust_matcher_find(&h, &set, mask, 0, 10) == -1, "no face bit: no slot is searched");
	set.slot[5].present = false;
	CHECK(bust_matcher_find(&h, &set, mask, 2, 10) == -1, "an absent slot is skipped");
	mask[2] = 0x0f;
	set.slot[2].rec[0].code = -1;   /* the decoy entry at a list's head */
	set.slot[2].rec[0].steps = mk((u8 const *)"\x04", 1);
	CHECK(bust_matcher_find(&h, &set, mask, 2, 10) == 21, "a record that does not match is passed over (%d)", bust_matcher_find(&h, &set, mask, 2, 10));
	idle(&h, 12);
	CHECK(bust_matcher_find(&h, &set, mask, 2, 10) == -1 && bust_matcher_find(&h, &set, mask, 2, 20) == 21, "the press leaves a 10-entry window and stays in a 20");

	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
