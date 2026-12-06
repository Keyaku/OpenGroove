/* test_matcher.c — the pad history ring and the move matcher.
 *
 * The expected values are the semantics written down in
 * decomp/d_80029fb0_pad.c (pad_match_sequence / pad_matcher), applied to
 * hand-built histories; the table-driven part replays every step record of
 * the EXE's matcher lists as button presses.
 */
#include "../src/game/matcher.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

static bust_steps steps_of(int n, ...)
{
	bust_steps s;
	memset(&s, 0, sizeof(s));
	__builtin_va_list ap;
	__builtin_va_start(ap, n);
	for (int i = 0; i < n; i++) {
		s.step[i] = (u8)__builtin_va_arg(ap, int);
	}
	__builtin_va_end(ap);
	s.n = (u8)n;
	s.len = (u8)n;
	return s;
}

static void idle(bust_pad_history *h, int n)
{
	while (n-- > 0) {
		bust_pad_push(h, 0);
	}
}

int main(int const argc, char **const argv)
{
	bust_pad_history h;

	/* The ring: the cursor steps first and wraps at 150; rise/fall are the edges. */
	bust_pad_history_init(&h);
	bust_pad_push(&h, BUST_PSX_CIRCLE);
	CHECK(h.cursor == 1 && h.ring[1].held == BUST_PSX_CIRCLE && h.ring[1].rise == BUST_PSX_CIRCLE, "first push");
	bust_pad_push(&h, BUST_PSX_CIRCLE);
	CHECK(h.ring[2].rise == 0 && h.ring[2].fall == 0, "a held button is not an edge");
	bust_pad_push(&h, 0);
	CHECK(h.ring[3].fall == BUST_PSX_CIRCLE, "release");
	for (int i = 0; i < 150; i++) {
		bust_pad_push(&h, 0);
	}
	CHECK(h.cursor == 3, "the cursor wrapped to %d", h.cursor);

	CHECK(bust_pad_to_psx(BUST_PAD_UP | BUST_PAD_CROSS) == (BUST_PSX_UP | BUST_PSX_CROSS), "logical -> psx");

	/* A single face step. */
	bust_steps const circle = steps_of(1, 2);
	bust_pad_history_init(&h);
	idle(&h, 5);
	bust_pad_push(&h, BUST_PSX_CIRCLE);
	idle(&h, 3);
	CHECK(bust_match_sequence(&h, &circle, 10), "circle matches");
	CHECK(!bust_match_sequence(&h, &circle, 3), "the press is older than the window");
	bust_steps const cross = steps_of(1, 4);
	CHECK(!bust_match_sequence(&h, &cross, 10), "cross does not match a circle");

	/* d-pad then face, in order, not consecutive. */
	bust_steps const up_circle = steps_of(2, 0x10, 2);
	bust_pad_history_init(&h);
	bust_pad_push(&h, BUST_PSX_UP); idle(&h, 4);
	bust_pad_push(&h, BUST_PSX_CIRCLE); idle(&h, 2);
	CHECK(bust_match_sequence(&h, &up_circle, 20), "up ... circle");
	bust_pad_history_init(&h);
	bust_pad_push(&h, BUST_PSX_CIRCLE); idle(&h, 4);
	bust_pad_push(&h, BUST_PSX_UP); idle(&h, 2);
	CHECK(!bust_match_sequence(&h, &up_circle, 20), "circle ... up is the wrong order");

	/* The progress through a row (ENTERED STEPS): the steps found in order from the first, as the arrows come in. */
	{
		bust_steps const row = steps_of(4, 0x10, 0x20, 0x40, 2);
		bust_pad_history_init(&h);
		CHECK(bust_match_progress(&h, &row, 20) == 0, "nothing pressed: no step");
		bust_pad_push(&h, BUST_PSX_UP); idle(&h, 3);
		CHECK(bust_match_progress(&h, &row, 20) == 1, "up: one step (%d)", bust_match_progress(&h, &row, 20));
		bust_pad_push(&h, BUST_PSX_DOWN); idle(&h, 3);
		CHECK(bust_match_progress(&h, &row, 20) == 1, "down out of turn adds nothing");
		bust_pad_push(&h, BUST_PSX_RIGHT); idle(&h, 3);
		bust_pad_push(&h, BUST_PSX_DOWN); idle(&h, 3);
		CHECK(bust_match_progress(&h, &row, 20) == 3 && !bust_match_sequence(&h, &row, 20), "up, right, down: three steps, no match yet");
		CHECK(bust_match_progress(&h, &row, 5) == 0, "a window of 5 frames holds only the last down, not the row's first step");
		bust_pad_push(&h, BUST_PSX_CIRCLE);
		CHECK(bust_match_progress(&h, &row, 20) == 4 && bust_match_sequence(&h, &row, 20), "the confirm: the whole row, a match");
		bust_steps const none = steps_of(0);
		CHECK(bust_match_progress(&h, &none, 20) == 0 && !bust_match_sequence(&h, &none, 20), "an empty record matches nothing");
	}

	/* The quirk: one frame consumes a d-pad step and then a face step. */
	bust_pad_history_init(&h);
	bust_pad_push(&h, BUST_PSX_UP | BUST_PSX_CIRCLE);
	CHECK(bust_match_sequence(&h, &up_circle, 5), "up+circle on one frame advances twice");

	/* The held d-pad nibble must equal the step exactly. */
	bust_pad_history_init(&h);
	bust_pad_push(&h, BUST_PSX_UP | BUST_PSX_RIGHT);
	{
		bust_steps const up = steps_of(1, 0x10), upright = steps_of(1, 0x30);
		CHECK(!bust_match_sequence(&h, &up, 5), "up+right is not up");
		CHECK(bust_match_sequence(&h, &upright, 5), "up+right is 0x30");
	}

	/* A release is an edge too: the face test sees the nibble still held on the release frame. */
	bust_pad_history_init(&h);
	bust_pad_push(&h, BUST_PSX_CIRCLE | BUST_PSX_CROSS);
	bust_pad_push(&h, BUST_PSX_CIRCLE);
	CHECK(bust_match_sequence(&h, &circle, 5), "the release of cross leaves circle held on an edge frame");

	/* The slot mask: a list is searched only when its face nibble allows it. */
	{
		bust_match_set set;
		static u8 const mask[BUST_MATCH_SLOTS] = { 5, 12, 6, 9, 3, 10, 4, 1, 8, 2 };
		memset(&set, 0, sizeof(set));
		set.slot[9].present = true;
		set.slot[9].count = 1;
		set.slot[9].rec[0].steps = circle;
		set.slot[9].rec[0].code = 77;
		bust_pad_history_init(&h);
		bust_pad_push(&h, BUST_PSX_CIRCLE);
		CHECK(bust_matcher_find(&h, &set, mask, 2, 10) == 77, "slot 9 is searched for circle");
		CHECK(bust_matcher_find(&h, &set, mask, 4, 10) == -1, "slot 9 is not searched for cross");
	}

	/* Table-driven: replay every step record of the EXE's lists. */
	bust_exe exe;
	blob eb;
	if (!bust_test_exe_load(&exe, &eb, argc > 1 ? argv[1] : NULL)) {
		printf("no SCES_013.13; the table replay is skipped\n%s\n", failures ? "FAILURES" : "OK");
		return failures ? 1 : 0;
	}
	bust_data d;
	CHECK(bust_data_load(&d, &exe), "tables load");
	int total = 0, own = 0, none = 0;
	for (int set = 0; set < 2; set++) {
		bust_match_set const *const ms = set ? &d.turn_lists[0] : &d.free_lists[0];
		for (int s = 0; s < BUST_MATCH_SLOTS; s++) {
			for (int i = 0; i < ms->slot[s].count; i++) {
				bust_match_rec const *const r = &ms->slot[s].rec[i];
				bust_pad_history_init(&h);
				u32 nib = 0;
				for (int k = 0; k < r->steps.len; k++) {
					u8 const b = r->steps.step[k];
					if (b & 0xf0) {
						u16 w = 0;
						if (b & 0x10) {
							w |= BUST_PSX_UP;
						}
						if (b & 0x20) {
							w |= BUST_PSX_RIGHT;
						}
						if (b & 0x40) {
							w |= BUST_PSX_DOWN;
						}
						if (b & 0x80) {
							w |= BUST_PSX_LEFT;
						}
						bust_pad_push(&h, w);
					} else {
						bust_pad_push(&h, (u16)(b << 4));
						nib = b;
					}
					bust_pad_push(&h, 0);
				}
				CHECK(bust_match_sequence(&h, &r->steps, 60), "set %d slot %d rec %d replays", set, s, i);
				s32 const got = bust_matcher_find(&h, ms, d.slot_mask, nib, 60);
				total++;
				if (got == r->code) {
					own++;
				}
				if (got == -1 && r->code != -1) {
					none++;
				}
			}
		}
	}
	printf("  replayed %d records: %d found their own code, %d found nothing\n", total, own, none);
	CHECK(none == 0, "%d records were not found by the matcher", none);
	CHECK(own * 10 >= total * 8, "most records find themselves (%d of %d)", own, total);
	bust_data_free(&d);
	blob_free(&eb);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
