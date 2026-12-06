/* test_view.c — the view that fits the console's picture to any framebuffer. */
#include <stdio.h>
#include <string.h>

#include "../src/app/projection.h"
#include "../src/app/view.h"
#include "../src/gfx/gfx.h"

static int failures;

#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

static void check_view(int const w, int const h, int const view_w, int const shift)
{
	bust_view v;
	bust_view_for(w, h, &v);
	CHECK(v.view_w == view_w && v.view_h == 256 && v.x_shift == shift,
		"%dx%d: view %dx%d shift %d (want %dx256, %d)", w, h, v.view_w, v.view_h, v.x_shift,
		view_w, shift);
}

static u32 px(bust_renderer *const r, int x, int const y)
{
	return bust_gfx_pixels(r)[(size_t)y * (size_t)bust_gfx_pixel_width(r) + (size_t)x] & 0xffffffu;
}

int main(void)
{
	printf("test: view sizes\n");
	bust_view v0;
	/* The console's own shape, and its multiples, keep the 4:3 picture. */
	check_view(512, 256, 512, 0);
	check_view(1024, 512, 512, 0);
	check_view(1280, 640, 512, 0);
	/* Square pixels: 4:3 is the same picture; wider shows more to the sides. */
	check_view(1440, 1080, 512, 0);
	check_view(1280, 720, 683, 85);
	check_view(1920, 1080, 683, 85);
	check_view(3840, 2160, 683, 85);
	check_view(2560, 1080, 910, 199);
	/* Narrower than 4:3 keeps the 512 units and shows more height, the 256 lines centred (the fit, .claude/docs/engine/LAYOUT.md). */
	{
		static int const fit[][4] = { { 1280, 1024, 273, 8 }, { 1080, 1920, 607, 175 } };   /* w h -> view_h, y_shift */
		for (int k = 0; k < 2; k++) {
			bust_view_for(fit[k][0], fit[k][1], &v0);
			CHECK(v0.view_w == 512 && v0.view_h == fit[k][2] && v0.x_shift == 0 && v0.y_shift == fit[k][3],
				"%dx%d: view %dx%d, y shift %d (want 512x%d, %d)", fit[k][0], fit[k][1], v0.view_w, v0.view_h, v0.y_shift, fit[k][2], fit[k][3]);
		}
		bust_view_for(1920, 1080, &v0);
		CHECK(v0.y_shift == 0, "a wide frame: no y shift");
	}
	CHECK(bust_view_is_console_shape(512, 256) && bust_view_is_console_shape(1280, 640)
		&& !bust_view_is_console_shape(1920, 1080), "the console's shape");

	/* The unit is always the console's: 2/3 wide. */
	bust_view v;
	bust_view_for(1920, 1080, &v);
	CHECK(v.unit_aspect > 0.6666f && v.unit_aspect < 0.6667f, "unit aspect %f", (double)v.unit_aspect);
	/* The picture's proportions survive: view_w * 2/3 / 256 is the aspect. */
	CHECK((double)v.view_w * (2.0 / 3.0) / 256.0 > 1.77 && (double)v.view_w * (2.0 / 3.0) / 256.0 < 1.78,
		"the 16:9 picture's aspect");

	printf("test: the renderer's view mapping\n");
	bust_renderer *const r = bust_gfx_create(1920, 1080);
	CHECK(bust_gfx_width(r) == 1920 && bust_gfx_height(r) == 1080, "no view: the framebuffer's size");
	bust_view_for(1920, 1080, &v);
	bust_gfx_set_view(r, v.view_w, v.view_h);
	CHECK(bust_gfx_width(r) == 683 && bust_gfx_height(r) == 256, "the view's size %dx%d",
		bust_gfx_width(r), bust_gfx_height(r));
	{   /* a taller view with its y origin above 0: the visible range and the console's band centred (origin_y 0) */
		bust_renderer *const t = bust_gfx_create(1280, 1024);
		bust_view_for(1280, 1024, &v0);
		bust_gfx_set_view(t, v0.view_w, v0.view_h);
		bust_gfx_set_view_y0(t, -v0.y_shift);
		CHECK(bust_gfx_view_top(t) == -8 && bust_gfx_view_bottom(t) == 265 && bust_gfx_origin_y(t) == 0,
			"the fit's visible range %d..%d, origin %d", bust_gfx_view_top(t), bust_gfx_view_bottom(t), bust_gfx_origin_y(t));
		bust_gfx_destroy(t);
	}
	CHECK(bust_gfx_pixel_width(r) == 1920 && bust_gfx_pixel_height(r) == 1080, "the pixel size");

	/* A rectangle over the whole view fills the framebuffer. */
	bust_gfx_begin(r, 0xff000000u);
	bust_gfx_end(r);
	bust_gfx_draw_rect(r, 0, 0, 683, 256, 0x00336699u);
	CHECK(px(r, 0, 0) == 0x336699u && px(r, 1919, 1079) == 0x336699u && px(r, 960, 540) == 0x336699u,
		"a full-view rectangle fills the framebuffer");

	/* Two neighbouring rectangles meet with no gap. */
	bust_gfx_begin(r, 0xff000000u);
	bust_gfx_end(r);
	bust_gfx_draw_rect(r, 0, 0, 100, 256, 0x00ff0000u);
	bust_gfx_draw_rect(r, 100, 0, 583, 256, 0x0000ff00u);
	int gap = 0;
	for (int x = 0; x < 1920; x++) {
		if (px(r, x, 500) == 0) {
			gap++;
		}
	}
	CHECK(gap == 0, "neighbouring rectangles leave %d black columns", gap);

	/* A polygon is mapped the same way: a view-space quad over the view. */
	bust_poly p;
	memset(&p, 0, sizeof(p));
	p.nverts = 4;
	s16 const xs[4] = { 0, 683, 683, 0 }, ys[4] = { 0, 0, 256, 256 };
	for (int i = 0; i < 4; i++) {
		p.x[i] = xs[i]; p.y[i] = ys[i];
		p.r[i] = p.g[i] = p.b[i] = 200;
		p.depth[i] = 100;
	}
	p.double_sided = true;
	bust_gfx_begin(r, 0xff000000u);
	bust_gfx_submit(r, &p);
	bust_gfx_end(r);
	CHECK(px(r, 5, 5) == 0xc8c8c8u && px(r, 1914, 1074) == 0xc8c8c8u, "a view-space quad fills the framebuffer");

	/* The GPU's polygon size limit applies in the view's own units. */
	p.x[1] = p.x[2] = 1100;   /* wider than 1023 units */
	bust_gfx_begin(r, 0xff000000u);
	bust_gfx_submit(r, &p);
	bust_gfx_end(r);
	CHECK(px(r, 960, 540) == 0, "a polygon over 1023 units wide is dropped");

	/* A resize clears the view. */
	bust_gfx_resize(r, 1280, 720);
	CHECK(bust_gfx_width(r) == 1280, "a resize clears the view");
	bust_gfx_destroy(r);

	printf("test: the projection's x shift\n");
	bust_projection const a = bust_projection_original();
	bust_projection b = bust_projection_original();
	b.x_shift = 85;
	mat4 const world = mat_identity();
	bust_projected pa, pb;
	vec3 const pt = v3(100.0f, 50.0f, 2000.0f);
	a.project(&a, &world, pt, &pa, a.user);
	b.project(&b, &world, pt, &pb, b.user);
	CHECK(pb.x == pa.x + 85 && pb.y == pa.y && pb.depth == pa.depth,
		"the shift moves x only (%g vs %g)", pa.x, pb.x);
	bust_projection o = bust_projection_overlay();
	o.x_shift = -16;
	bust_projected po, pn;
	bust_projection const o0 = bust_projection_overlay();
	o0.project(&o0, &world, pt, &po, NULL);
	o.project(&o, &world, pt, &pn, NULL);
	CHECK(pn.x == po.x - 16, "the overlay projection shifts too");

	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
