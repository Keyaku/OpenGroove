/* test_ui_modes.c — the 2D layers' geometry in every screen mode, from the numbers the screens lay out with (no disc, no
 * drawing): for each window shape the frame is what bust_view_for and the renderer give (the units 512 wide at 4:3 or
 * narrower, wider on wide frames, taller on tall ones), and in it
 *   - the menus' lists keep their rows, their frames and their columns inside the frame and above the bottom bar, the cursor
 *     row shown, at every list length and cursor, stacked or not;
 *   - the settings screen's columns, rows and footer fit;
 *   - the touch overlay's buttons sit inside the frame and never overlap one another.
 * The running game's own numbers for the same modes are checked by tests/ui_modes.sh (.claude/docs/engine/TESTING.md). */
#include <stdio.h>
#include <stdlib.h>

#include "../src/app/frontend_draw.h"
#include "../src/app/option_page.h"
#include "../src/app/touch_overlay.h"
#include "../src/app/view.h"
#include "../src/game/region.h"
#include "../src/gfx/gfx.h"
#include "../src/script/layout.h"

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

typedef struct { int w, h; } size;
static size const MODES[] = {
	{ 320, 240 }, { 640, 480 }, { 1024, 768 }, { 1280, 720 }, { 1920, 1080 }, { 2560, 1440 }, { 2560, 1080 }, { 3440, 1440 }, { 5120, 1440 },
	{ 1280, 1024 }, { 800, 800 }, { 768, 1024 }, { 1080, 1920 }, { 480, 800 }, { 512, 256 }, { 1280, 800 },
};

static bool overlap(int const ax, int const ay, int const aw, int const ah, int const bx, int const by, int const bw, int const bh)
{
	return ax < bx + bw && bx < ax + aw && ay < by + bh && by < ay + ah;
}

int main(void)
{
	printf("test: the layouts in every screen mode\n");
	bust_region_set(BUST_REGION_PAL);
	int const bar_h = BUST_FE_BAR_H;
	CHECK(bar_h >= 24 && bar_h <= 64, "the bar's height %d", bar_h);

	for (int k = 0; k < BUST_ARRAY_LEN(MODES); k++) {
		int const W = MODES[k].w, H = MODES[k].h;
		bust_view v;
		bust_view_for(W, H, &v);
		bust_renderer *const r = bust_gfx_create(W, H);
		if (!r) {
			printf("FAIL: no renderer at %dx%d\n", W, H); failures++; continue;
		}
		bust_gfx_set_view(r, v.view_w, v.view_h);
		bust_gfx_set_view_y0(r, -v.y_shift);
		int const w = bust_gfx_width(r), top = bust_gfx_view_top(r), bottom = bust_gfx_view_bottom(r);
		CHECK(w == v.view_w && bottom - top == v.view_h, "%dx%d: frame %d x %d..%d", W, H, w, top, bottom);

		/* the menus' lists */
		static int const lens[] = { 1, 2, 3, 4, 5, 6, 8, 9, 10, 12, 16, 30, 120 };
		int bad = 0, shown_min = 99;
		for (int li = 0; li < BUST_ARRAY_LEN(lens); li++) {
			for (int stacked = 0; stacked < 2; stacked++) {
				int const n = lens[li];
				int const step = n > 30 ? 7 : 1;
				for (int cur = 0; cur < n; cur += step) {
					bust_fe_list_layout_t l;
					bust_fe_list_layout(w, bottom, n, cur, stacked != 0, &l);
					int const last_y = l.top + l.pitch * (l.shown - 1);
					int const frame_below = stacked ? 41 : 23;      /* the last row's frame under its y */
					bool const ok = l.shown >= 1 && l.shown <= n && l.first >= 0 && l.first + l.shown <= n && cur >= l.first && cur < l.first + l.shown
						&& l.top - 5 >= 33                          /* under the title band */
						&& last_y + frame_below <= bottom - bar_h   /* above the bar */
						&& l.x0 - 11 >= 0 && l.x1 + 12 <= w && l.x1 - l.x0 >= 100
						&& l.pitch >= 1 && (l.shown < 2 || l.pitch >= 18);
					if (!ok) {
						if (bad < 3) {
							printf("  list %dx%d n %d cur %d stacked %d: first %d shown %d top %d pitch %d x %d..%d\n", W, H, n, cur, stacked, l.first, l.shown, l.top, l.pitch, l.x0, l.x1);
						}
						bad++;
					}
					if (l.shown < shown_min) {
						shown_min = l.shown;
					}
				}
			}
		}
		CHECK(bad == 0, "%dx%d: %d list cases outside the frame or under the bar", W, H, bad);
		/* a long list shows several rows, however small the frame */
		bust_fe_list_layout_t big;
		bust_fe_list_layout(w, bottom, 120, 60, false, &big);
		CHECK(big.shown >= 5, "%dx%d: a long list shows %d rows", W, H, big.shown);
		/* the layout is symmetric: the rows centred in the frame */
		CHECK(abs((big.x0 - 0) - (w - big.x1)) <= 14, "%dx%d: the rows' columns %d..%d in a frame %d wide", W, H, big.x0, big.x1, w);
		/* a taller frame shows at least as many rows as a shorter one of the same width */
		bust_fe_list_layout_t base;
		bust_fe_list_layout(w, 256, 120, 60, false, &base);
		CHECK(big.shown >= base.shown, "%dx%d: %d rows at the frame's height, %d at 256", W, H, big.shown, base.shown);

		/* the settings screen, in the HUD's 6-pixel font, in the whole frame */
		bust_option_page_layout_t sl;
		bust_option_page_layout(w, bottom, &sl);
		bool const fits = sl.value_x + sl.value_chars * 6 <= w && sl.footer_y + 7 <= bottom && sl.fit >= 1 && sl.x >= 12
			&& sl.rows_y + sl.fit * sl.row_pitch <= sl.footer_y + sl.line && (sl.stacked || sl.value_x >= sl.x + 16 * 6);
		CHECK(fits, "%dx%d: the settings layout (value x %d, %d chars, footer %d, %d rows, x %d)", W, H, sl.value_x, sl.value_chars, sl.footer_y, sl.fit, sl.x);

		/* the touch overlay: the buttons inside the frame (its own coordinates 0..view_h) and apart */
		for (int pause = 0; pause < 2; pause++) {
			bust_touch_button b[BUST_TOUCH_BUTTONS_MAX];
			f32 const xs = v.unit_aspect;   /* a unit's height over its width, the picture's own shape */
			f32 const xs_list[2] = { 1.0f, xs };
			for (int xi = 0; xi < 2; xi++) {
				int const nb = bust_touch_overlay_layout_xs(BUST_TOUCH_CTX_BATTLE, pause != 0, w, v.view_h, xs_list[xi], b);
				CHECK(nb == (pause ? 6 : 5), "%dx%d: %d battle buttons (pause %d)", W, H, nb, pause);
				int out = 0, hit = 0;
				for (int i = 0; i < nb; i++) {
					if (b[i].x < 0 || b[i].y < 0 || b[i].x + b[i].w > w || b[i].y + b[i].h > v.view_h || b[i].w <= 0 || b[i].h <= 0) {
						out++;
					}
					for (int j = i + 1; j < nb; j++) {
						if (overlap(b[i].x, b[i].y, b[i].w, b[i].h, b[j].x, b[j].y, b[j].w, b[j].h)) {
							hit++;
						}
					}
				}
				CHECK(out == 0, "%dx%d: %d touch buttons outside the frame (xs %.2f)", W, H, out, (double)xs_list[xi]);
				CHECK(hit == 0, "%dx%d: %d touch buttons overlap (xs %.2f)", W, H, hit, (double)xs_list[xi]);
				/* the d-pad on the left half, the faces on the right half */
				for (int i = 0; i < nb; i++) {
					if (b[i].bits == BUST_TOUCH_DPAD) {
						CHECK(b[i].x + b[i].w / 2 < w / 2, "%dx%d: the d-pad is on the left", W, H);
					} else if (b[i].bits != BUST_TOUCH_PAUSE) {
						CHECK(b[i].x + b[i].w / 2 > w / 2, "%dx%d: a face button is on the right", W, H);
					}
				}
			}
		}
		bust_gfx_destroy(r);
	}

	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
