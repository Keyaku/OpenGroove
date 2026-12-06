/* test_view_sweep.c — bust_view_for (app/view.h) and the layout frame it feeds (script/layout.h) over a sweep of window shapes,
 * from 320 x 240 to 5120 x 1440: the invariants that hold for any size rather than the values of a few. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/app/view.h"
#include "../src/gfx/gfx.h"
#include "../src/script/layout.h"

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

typedef struct { int w, h; char const *what; } mode;

static mode const MODES[] = {
	{ 320, 240, "320x240 4:3" }, { 640, 480, "640x480 4:3" }, { 1024, 768, "4:3" }, { 1440, 1080, "4:3 large" },
	{ 1280, 800, "16:10" }, { 1280, 720, "16:9" }, { 1920, 1080, "16:9 FHD" }, { 2560, 1440, "16:9 QHD" }, { 3840, 2160, "16:9 UHD" },
	{ 2560, 1080, "21:9" }, { 3440, 1440, "21:9 UW" }, { 5120, 1440, "32:9" },
	{ 1280, 1024, "5:4" }, { 800, 800, "1:1" }, { 1024, 1024, "1:1 large" }, { 768, 1024, "3:4" }, { 600, 1024, "9:16 approx" },
	{ 1080, 1920, "9:16" }, { 480, 800, "3:5" }, { 240, 320, "3:4 small" }, { 320, 320, "1:1 small" }, { 512, 256, "console" },
	{ 1024, 512, "console x2" }, { 455, 256, "16:9 at 256 lines" }, { 513, 256, "just over console shape" }, { 511, 256, "just under" },
	{ 1, 1, "degenerate 1x1" }, { 100, 4000, "very tall" }, { 4000, 100, "very wide" },
};

int main(void)
{
	printf("test: the view across window shapes\n");
	for (int k = 0; k < BUST_ARRAY_LEN(MODES); k++) {
		mode const *const m = &MODES[k];
		bust_view v;
		bust_view_for(m->w, m->h, &v);
		bool const console = bust_view_is_console_shape(m->w, m->h);
		/* the drawing space always holds the console's whole picture */
		CHECK(v.view_w >= BUST_VIEW_BASE_WIDTH && v.view_h >= BUST_VIEW_HEIGHT, "%s: view %dx%d holds 512x256", m->what, v.view_w, v.view_h);
		/* a frame grows its view along one axis only */
		CHECK(v.x_shift == 0 || v.y_shift == 0, "%s: shifts %d, %d (one axis at most)", m->what, v.x_shift, v.y_shift);
		CHECK(v.x_shift >= 0 && v.y_shift >= 0, "%s: shifts are not negative", m->what);
		CHECK(v.view_w == BUST_VIEW_BASE_WIDTH + 2 * v.x_shift || v.view_w == BUST_VIEW_BASE_WIDTH + 2 * v.x_shift + 1, "%s: x shift %d centres %d (512 + 2 shift)", m->what, v.x_shift, v.view_w);
		CHECK(v.view_h == BUST_VIEW_HEIGHT + 2 * v.y_shift || v.view_h == BUST_VIEW_HEIGHT + 2 * v.y_shift + 1, "%s: y shift %d centres %d", m->what, v.y_shift, v.view_h);
		/* wide frames keep the 256 lines, narrow ones the 512 units */
		if (v.x_shift > 0) {
			CHECK(v.view_h == BUST_VIEW_HEIGHT, "%s: a wide frame keeps 256 lines", m->what);
		}
		if (v.y_shift > 0) {
			CHECK(v.view_w == BUST_VIEW_BASE_WIDTH, "%s: a narrow frame keeps 512 units", m->what);
		}
		/* the unit is the console's: the view's shape (units x 2/3) is the picture's, to a unit */
		CHECK(v.unit_aspect > 0.6666f && v.unit_aspect < 0.6667f, "%s: unit aspect %f", m->what, (double)v.unit_aspect);
		if (m->w > 1 && m->h > 1) {
			double const pic = (double)v.picture_aspect;
			double const shown = (double)v.view_w * (2.0 / 3.0) / (double)v.view_h;
			double const tol = 2.0 / 3.0 / v.view_h + 2.0 / 3.0 * (double)v.view_w / ((double)v.view_h * v.view_h) + 1e-6;
			if (v.view_w > BUST_VIEW_BASE_WIDTH || v.view_h > BUST_VIEW_HEIGHT || console || (double)m->w / m->h == 2.0 / 1.5) {
				CHECK(fabs(shown - pic) <= tol + 0.01, "%s: the view shows aspect %.4f, the frame has %.4f", m->what, shown, pic);
			}
		}
		/* only the console's own shape is anamorphic */
		CHECK((console && v.picture_aspect > 1.3332f && v.picture_aspect < 1.3334f) || (!console && v.picture_aspect > 0.0f && fabs((double)v.picture_aspect - (double)m->w / m->h) < 1e-4),
			"%s: picture aspect %.4f", m->what, (double)v.picture_aspect);
		/* a 4:3 picture needs no shift */
		if (m->w * 3 == m->h * 4 || console) {
			CHECK(v.x_shift == 0 && v.y_shift == 0 && v.view_w == 512 && v.view_h == 256, "%s: 4:3 shows 512x256 (%dx%d)", m->what, v.view_w, v.view_h);
		}
		CHECK(v.fb_w == (m->w < 1 ? 1 : m->w) && v.fb_h == (m->h < 1 ? 1 : m->h), "%s: the framebuffer size is kept", m->what);
	}

	/* the shift grows with the frame's width at a fixed height, and with its height at a fixed width, never back */
	int prev = -1;
	for (int w = 512; w <= 4000; w += 8) {
		bust_view v;
		if (bust_view_is_console_shape(w, 600)) {
			continue;   /* the console's 2:1 is a 4:3 picture: a step back by design */
		}
		bust_view_for(w, 600, &v);
		CHECK(v.x_shift >= prev || prev < 0, "x shift at %dx600 is %d after %d", w, v.x_shift, prev);
		prev = v.x_shift;
	}
	prev = -1;
	for (int h = 4000; h >= 300; h -= 8) {
		bust_view v;
		bust_view_for(800, h, &v);
		CHECK(v.y_shift <= prev || prev < 0, "y shift at 800x%d is %d after %d", h, v.y_shift, prev);
		prev = v.y_shift;
	}

	/* the layout frame, through a real renderer at the sizes the UI matrix runs */
	static mode const FR[] = { { 640, 480, "" }, { 1280, 720, "" }, { 1280, 1024, "" }, { 1080, 1920, "" }, { 800, 800, "" }, { 640, 270, "" }, { 320, 240, "" } };
	for (int k = 0; k < BUST_ARRAY_LEN(FR); k++) {
		bust_view v;
		bust_view_for(FR[k].w, FR[k].h, &v);
		bust_renderer *const r = bust_gfx_create(FR[k].w, FR[k].h);
		CHECK(r != NULL, "%dx%d: a renderer", FR[k].w, FR[k].h);
		if (!r) {
			continue;
		}
		bust_gfx_set_view(r, v.view_w, v.view_h);
		bust_gfx_set_view_y0(r, -v.y_shift);
		bust_lay_frame const f = bust_lay_frame_of(r);
		CHECK(f.w == v.view_w && f.top == -v.y_shift && f.bottom == f.top + v.view_h,
			"%dx%d: frame w %d top %d bottom %d (view %dx%d, y shift %d)", FR[k].w, FR[k].h, f.w, f.top, f.bottom, v.view_w, v.view_h, v.y_shift);
		CHECK(bust_gfx_view_top(r) == f.top && bust_gfx_view_bottom(r) == f.bottom, "%dx%d: visible lines %d..%d", FR[k].w, FR[k].h, bust_gfx_view_top(r), bust_gfx_view_bottom(r));
		/* the console's composition (0..511 x 0..255) is inside the visible range, centred */
		int const left_room = v.x_shift, right_room = f.w - 512 - v.x_shift;
		CHECK(left_room >= 0 && right_room >= 0 && abs(left_room - right_room) <= 1, "%dx%d: side room %d / %d", FR[k].w, FR[k].h, left_room, right_room);
		CHECK(f.top <= 0 && f.bottom >= 256, "%dx%d: the frame %d..%d holds the console's lines 0..255", FR[k].w, FR[k].h, f.top, f.bottom);
		/* the anchors' results stay inside the frame for values inside the composition */
		for (int x = 0; x <= 512; x += 64) {
			int const c = bust_lay_ax(0, x, &f), l = bust_lay_ax(BUST_LAY_X_L, x, &f), rr = bust_lay_ax(BUST_LAY_X_R, x, &f);
			CHECK(c >= 0 && c <= f.w && c == x + (f.w - 512) / 2 && l == x && rr == x + f.w - 512, "%dx%d: anchors of x %d: c %d l %d r %d", FR[k].w, FR[k].h, x, c, l, rr);
		}
		for (int y = 0; y <= 256; y += 32) {
			int const c = bust_lay_ay(0, y, &f), t = bust_lay_ay(BUST_LAY_Y_T, y, &f), b = bust_lay_ay(BUST_LAY_Y_B, y, &f);
			CHECK(c == y && t == y + f.top && b == y + f.bottom - 256, "%dx%d: y anchors of %d: c %d t %d b %d", FR[k].w, FR[k].h, y, c, t, b);
		}
		bust_gfx_destroy(r);
	}

	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
