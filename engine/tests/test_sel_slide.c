/* test_sel_slide.c — the 1P select's portrait slide against the real game (pcsx-redux, select_intro_probe.lua with Down
 * tapped at frame 300, then Up at 400, then three Downs 8 frames apart; the portrait packets from select_frame.py on each
 * frame's dump, which select_frame.py runs one frame on: the packets of dump n are frame n + 1's; .claude/docs/decomp/overlay_select.md "The portrait's slide"). HEAT (half width 46) at rest x 50, STRI (44) at 52. */
#include "../src/game/sel_slide.h"
#include "../src/game/select_intro.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

int main(void)
{
	/* the real frames 301..321: HEAT out to the right (cut at 185), STRI in from the left */
	static int const heat_x[] = { 55, 62, 72, 84, 99, 115, 133, 152, 171, 185 };
	static int const heat_w[] = { 92, 92, 92, 92, 86, 70, 52, 33, 14, 0 };
	static int const stri_x[] = { -30, -17, -3, 9, 20, 30, 38, 44, 49, 51, 52 };
	static int const rest[2] = { 50, 52 }, half[2] = { 46, 44 };
	bust_sel_slide s;
	bust_sel_slide_init(&s, 0);
	bust_sel_slide_step(&s, 0, 0);
	CHECK(s.phase == BUST_SLIDE_IDLE && s.shown == 0, "idle while the cursor stays");
	bust_sel_slide_step(&s, 1, 0);   /* frame 301 (the press's): not dumped */
	for (int f = 0; f < 21; f++) {
		bust_sel_slide_step(&s, 1, 0);
		int k = s.shown, x, w;
		bust_sel_slide_place(&s, rest[k], half[k], 185, &x, &w);
		if (f < 10) {
			CHECK(k == 0 && x == heat_x[f] && w == heat_w[f], "frame %d: HEAT at %d width %d (real %d, %d)", 302 + f, x, w, heat_x[f], heat_w[f]);
		} else {
			CHECK(k == 1 && x == stri_x[f - 10] && w == 88, "frame %d: STRI at %d width %d (real %d)", 302 + f, x, w, stri_x[f - 10]);
		}
	}
	bust_sel_slide_step(&s, 1, 0);
	CHECK(s.phase == BUST_SLIDE_IDLE, "idle again at frame 323");
	/* frames 501..: Down to 1 at 501, to 2 at 509 (mid-slide): the latch at 512 takes 2, slot 1 is never shown */
	bust_sel_slide_init(&s, 0);
	int cursor = 0, seen1 = 0;
	for (int f = 501; f < 560; f++) {
		if (f == 501) {
			cursor = 1;
		}
		if (f == 509) {
			cursor = 2;
		}
		bust_sel_slide_step(&s, cursor, 0);
		if (s.shown == 1) {
			seen1 = 1;
		}
		if (f == 512) {
			CHECK(s.shown == 2 && s.phase == BUST_SLIDE_IN, "the latch at 512 takes the cursor of that moment (%d)", s.shown);
		}
	}
	CHECK(!seen1 && s.shown == 2 && s.phase == BUST_SLIDE_IDLE, "the passed slot is skipped");
	/* the port's quick swap (every preset but ORIGINAL): 6 ticks a half, 12 in all (the move sound's 0.249 s at 50 Hz), and the
	 * static behind the portrait is dark before the new dancer rests */
	bust_sel_slide_init(&s, 0);
	s.step = BUST_SEL_SLIDE_STEP_QUICK;
	bust_sel_intro si = { 0 };
	si.tv_quick = true;
	si.tv_angle[0] = 0x400;
	int ticks = 0, dark_at = -1, rest_at = -1;
	for (int t = 0; t < 40; t++) {
		if (rest_at >= 0) {
			break;
		}
		bust_sel_slide_step(&s, 1, 0);
		bust_sel_side_step(&si, 0, s.phase == BUST_SLIDE_OUT, s.phase == BUST_SLIDE_IDLE, 1);
		if (s.phase != BUST_SLIDE_IDLE) {
			ticks++;
		}
		if (dark_at < 0 && si.tv_draw_mode[0] == 3) {
			dark_at = t;
		}
		if (s.phase == BUST_SLIDE_IDLE) {
			rest_at = t;
		}
	}
	CHECK(ticks == 12, "the quick swap takes %d ticks (12)", ticks);
	CHECK(dark_at >= 0 && dark_at < rest_at, "the quick switch-off is dark at %d, before the rest at %d", dark_at, rest_at);
	printf(failures ? "FAILED\n" : "OK\n");
	return failures ? 1 : 0;
}
