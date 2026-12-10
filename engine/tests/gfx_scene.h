/* gfx_scene.h — the synthetic scene the GPU back ends' tests draw (test_gfx_gl.c, test_gfx_vk.c) and compare with the
 * software rasteriser: Gouraud, two palette rows, a perspective-correct polygon, a row past the palette, the five blend
 * modes, the mask bit, the order of two triangles, a culled back face, the rectangles under and over the polygons; the STP
 * bit's scene; the comparison (the interior must agree, the edges may differ by the rasterisers' sub-pixel rules). */
#ifndef BUST_TESTS_GFX_SCENE_H
#define BUST_TESTS_GFX_SCENE_H

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/gfx/gfx.h"

#define W 128
#define H 96

static int failures;


#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

/* A 16x16 4bpp TIM with two 16-entry palette rows. Index 0 is the
 * transparent texel in both; the rows differ so a wrong row shows. (This
 * engine's TIM reading: flags 0x8 is a CLUT with 4-bit pixels.) */
static u8 tim[8 + 12 + 2 * 16 * 2 + 12 + 4 * 16 * 2];

static void put16(u8 *p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }

static void build_tim(void)
{
	memset(tim, 0, sizeof(tim));
	tim[0] = 0x10;
	tim[4] = 8;                              /* has_clut, 4bpp */
	u8 *p = tim + 8;
	p[0] = (u8)(12 + 2 * 16 * 2);            /* CLUT block size */
	put16(p + 8, 16);                        /* clut_w */
	put16(p + 10, 2);                        /* clut_h: two rows */
	p += 12;
	for (int row = 0; row < 2; row++) {
		for (int i = 0; i < 16; i++) {
			u32 c = 0;
			if (i != 0) {
				u32 r = (u32)(i * (row ? 3 : 1) * 2) & 31;
				u32 g = (u32)(i * 5 + row * 9) & 31;
				u32 b = (u32)(i * (row ? 1 : 7)) & 31;
				c = r | (g << 5) | (b << 10);
				if (c == 0) {
					c = 1;
				}
			}
			put16(p + (row * 16 + i) * 2, c);
		}
	}
	p += 2 * 16 * 2;
	p[0] = (u8)(12 + 4 * 16 * 2);            /* image block size */
	put16(p + 8, 4);                         /* image_w in words (16 texels) */
	put16(p + 10, 16);                       /* image_h */
	p += 12;
	for (int y = 0; y < 16; y++) {
		for (int w = 0; w < 4; w++) {
			u32 word = 0;
			for (int n = 0; n < 4; n++) {
				word |= (u32)(((w * 4 + n) * 3 + y * 5) % 12) << (n * 4);   /* includes index 0 */
			}
			put16(p + (y * 4 + w) * 2, word);
		}
	}
}

static bust_poly quad(int x0, int y0, int x1, int y1, u32 depth)
{
	bust_poly p;
	memset(&p, 0, sizeof(p));
	p.nverts = 4;
	s16 xs[4] = { (s16)x0, (s16)x1, (s16)x1, (s16)x0 };
	s16 ys[4] = { (s16)y0, (s16)y0, (s16)y1, (s16)y1 };
	for (int i = 0; i < 4; i++) {
		p.x[i] = xs[i]; p.y[i] = ys[i];
		p.r[i] = p.g[i] = p.b[i] = 128;
		p.depth[i] = (s32)depth;
	}
	p.double_sided = true;
	return p;
}

static void colour(bust_poly *p, int v, u8 r, u8 g, u8 b)
{
	p->r[v] = r; p->g[v] = g; p->b[v] = b;
}

static u32 scene_tex = 1;   /* the TIM's id in the renderer draw_scene draws with */

static void draw_scene(bust_renderer *r)
{
	bust_gfx_begin(r, 0x00203040u);
	bust_gfx_draw_rect(r, 0, 0, W, 8, 0x00502010u);   /* under the polygons */

	/* A Gouraud background quad. */
	bust_poly bg = quad(4, 10, 124, 90, 60000);
	colour(&bg, 0, 255, 0, 0); colour(&bg, 1, 0, 255, 0);
	colour(&bg, 2, 0, 0, 255); colour(&bg, 3, 255, 255, 0);
	bust_gfx_submit(r, &bg);

	/* Textured, two palette rows, different modulation. */
	for (int row = 0; row < 2; row++) {
		bust_poly t = quad(8 + row * 50, 14, 52 + row * 50, 50, 30000 - row * 100);
		t.texture = scene_tex;
		t.clut_row = (u32)row;
		for (int i = 0; i < 4; i++) {
			t.u[i] = (s16)((i == 1 || i == 2) ? 40 : 3);
			t.v[i] = (s16)((i >= 2) ? 36 : 5);
			t.r[i] = (u8)(100 + i * 40); t.g[i] = 128; t.b[i] = (u8)(160 - i * 20);
		}
		bust_gfx_submit(r, &t);
	}

	/* A perspective-correct polygon: the distance runs 100 to 300 down it. */
	{
		bust_poly pp = quad(104, 12, 124, 40, 25000);
		pp.texture = scene_tex;
		pp.clut_row = 1;
		f32 const z[4] = { 100, 100, 300, 300 };
		for (int i = 0; i < 4; i++) {
			pp.u[i] = (i == 1 || i == 2) ? 15.0f : 0.0f;
			pp.v[i] = (i >= 2) ? 15.0f : 0.0f;
			pp.vz[i] = z[i];
			pp.r[i] = (u8)(80 + i * 50); pp.g[i] = 140; pp.b[i] = (u8)(200 - i * 40);
		}
		bust_gfx_submit(r, &pp);
	}

	/* A row past the palette: the software path draws nothing. */
	bust_poly bad = quad(70, 56, 90, 70, 20000);
	bad.texture = scene_tex; bad.clut_row = 7;
	bust_gfx_submit(r, &bad);

	/* The five blend modes over the background. */
	for (int m = 0; m < 5; m++) {
		bust_poly b = quad(6 + m * 24, 60, 26 + m * 24, 84, 10000 + (u32)m);
		colour(&b, 0, 90, 60, 30); colour(&b, 1, 60, 90, 30);
		colour(&b, 2, 30, 60, 90); colour(&b, 3, 90, 30, 60);
		b.blend = (bust_blend)m;
		bust_gfx_submit(r, &b);
	}

	/* Two overlapping masked subtractive quads: the overlap darkens once. */
	for (int m = 0; m < 2; m++) {
		bust_poly b = quad(130 + m * 10, 60, 150 + m * 10, 84, 9000 + (u32)m);
		for (int k = 0; k < 4; k++) {
			colour(&b, k, 0x30, 0x30, 0x30);
		}
		b.blend = BUST_BLEND_SUBTRACTIVE;
		b.mask = true;
		bust_gfx_submit(r, &b);
	}

	/* Two overlapping triangles whose order decides the pixel; the nearer
	 * (smaller depth) wins whichever is submitted first. */
	bust_poly t1 = quad(0, 0, 0, 0, 0);
	t1.nverts = 3;
	t1.x[0] = 90; t1.y[0] = 12; t1.x[1] = 120; t1.y[1] = 12; t1.x[2] = 105; t1.y[2] = 40;
	for (int i = 0; i < 3; i++) {
		colour(&t1, i, 250, 30, 30); t1.depth[i] = 5000;
	}
	bust_poly t2 = t1;
	t2.x[0] = 95; t2.x[1] = 125; t2.x[2] = 110;
	for (int i = 0; i < 3; i++) {
		colour(&t2, i, 30, 30, 250); t2.depth[i] = 4000;
	}
	bust_gfx_submit(r, &t2);
	bust_gfx_submit(r, &t1);

	/* A back-facing, single-sided polygon: culled. */
	bust_poly c = quad(100, 60, 120, 80, 100);
	c.double_sided = false;
	colour(&c, 0, 255, 255, 255); colour(&c, 1, 255, 255, 255);
	colour(&c, 2, 255, 255, 255); colour(&c, 3, 255, 255, 255);
	bust_gfx_submit(r, &c);

	/* The 2D parts in a frame without a flat layer (bust_gfx_flat_begin is false there): two pieces at one depth, as the
	 * HUD's are, over a nearer 3D polygon; the later piece is on top under the sort and under the depth buffer alike. */
	bust_poly under = quad(40, 84, 60, 91, 0);
	for (int k = 0; k < 4; k++) {
		colour(&under, k, 40, 40, 200);
	}
	bust_gfx_submit(r, &under);
	bust_gfx_flat_begin(r);
	bust_poly h1 = quad(44, 85, 54, 90, 0), h2 = quad(48, 85, 58, 90, 0);
	for (int k = 0; k < 4; k++) {
		colour(&h1, k, 200, 40, 40); colour(&h2, k, 40, 200, 40);
	}
	bust_gfx_submit(r, &h1);
	bust_gfx_submit(r, &h2);
	bust_gfx_flat_end(r);

	bust_gfx_end(r);
	bust_gfx_draw_rect(r, 0, H - 4, W, 4, 0x00ffffffu);   /* over the polygons */
	bust_gfx_draw_rect(r, 2, H - 8, 6, 3, 0x0000ff00u);
}

/* A 4x4 texture whose column x holds palette index x: 0 = 0x0000, 1 = red
 * STP clear, 2 = red STP set, 3 = black STP set. */
static u32 upload_stp(bust_renderer *r)
{
	bust_texture t;
	memset(&t, 0, sizeof(t));
	t.w = 4; t.h = 4;
	t.index = calloc(16, 1);
	t.clut_count = 1;
	t.clut = calloc(256, sizeof(u16));
	for (int y = 0; y < 4; y++) {
		for (int x = 0; x < 4; x++) {
			t.index[y * 4 + x] = (u8)x;
		}
	}
	t.clut[1] = 0x001f; t.clut[2] = 0x801f; t.clut[3] = 0x8000;
	u32 id = bust_gfx_upload_texture(r, &t);
	free(t.index); free(t.clut);
	return id;
}

static void draw_stp(bust_renderer *r)
{
	bust_gfx_begin(r, 0x00808080u);
	static int const modes[4] = { 1, 2, 3, 5 };   /* back/4 is left out: its source range is 0..128 */
	for (int k = 0; k < 4; k++) {
		int m = modes[k];
		bust_poly p = quad(4 + k * 30, 10, 28 + k * 30, 34, 1000);
		p.texture = 1;
		for (int i = 0; i < 4; i++) {
			p.u[i] = (s16)((i == 1 || i == 2) ? 4 : 0);
			p.v[i] = (s16)((i >= 2) ? 4 : 0);
		}
		p.blend = (bust_blend)m;
		bust_gfx_submit(r, &p);
	}
	bust_gfx_end(r);
}

static void compare(char const *what, bust_renderer *sw, bust_renderer *gl)
{
	u32 const *a = bust_gfx_pixels(sw);
	u32 const *b = bust_gfx_pixels(gl);
	int bad = 0, worst = 0;
	for (int i = 0; i < W * H; i++) {
		int d = 0;
		for (int s = 0; s <= 16; s += 8) {
			int x = (int)((a[i] >> s) & 0xff) - (int)((b[i] >> s) & 0xff);
			if (x < 0) {
				x = -x;
			}
			if (x > d) {
				d = x;
			}
		}
		if (d > worst) {
			worst = d;
		}
		if (d > 12) {
			bad++;
		}
	}
	printf("  %s: %d of %d pixels differ by more than 12 (worst %d)\n", what, bad, W * H, worst);
	/* Edge pixels differ between the two rasterisers; the interior must not. */
	CHECK(bad * 100 <= W * H * 3, "%s: %d pixels differ (over 3%%)", what, bad);

	/* the 2D parts: the second piece over the first where they overlap, the first alone beside it, in both renderers */
	for (int k = 0; k < 2; k++) {
		u32 const *px = k ? b : a;
		u32 const over = px[87 * W + 51], first = px[87 * W + 46];
		CHECK(((over >> 8) & 0xff) > 150 && ((over >> 16) & 0xff) < 100, "%s (%s): the later 2D piece is on top (%06x)", what, k ? "GPU" : "software", over & 0xffffff);
		CHECK(((first >> 16) & 0xff) > 150 && ((first >> 8) & 0xff) < 100, "%s (%s): the first 2D piece shows beside it (%06x)", what, k ? "GPU" : "software", first & 0xffffff);
	}

	/* Sample points deep inside shapes that must match closely. */
	static int const probe[][2] = { { 30, 30 }, { 80, 30 }, { 14, 72 }, { 38, 72 },
		{ 62, 72 }, { 86, 72 }, { 110, 72 }, { 64, H - 2 }, { 4, 3 }, { 108, 30 } };
	for (size_t k = 0; k < sizeof(probe) / sizeof(probe[0]); k++) {
		u32 pa = a[probe[k][1] * W + probe[k][0]], pb = b[probe[k][1] * W + probe[k][0]];
		int d = 0;
		for (int s = 0; s <= 16; s += 8) {
			int x = (int)((pa >> s) & 0xff) - (int)((pb >> s) & 0xff);
			if (x < 0) {
				x = -x;
			}
			if (x > d) {
				d = x;
			}
		}
		CHECK(d <= 4, "%s: probe (%d,%d) sw %06x gl %06x", what, probe[k][0], probe[k][1],
			pa & 0xffffff, pb & 0xffffff);
	}
}

/* BUST_DEPTH_SCENE on a GPU back end (`hw` attached to it): zgroup polygons with a distance a corner. A plane leaning
 * away to the right (1000 at x 4 to 3000 at x 100; 1 / distance runs evenly across the screen), red; a green polygon on
 * the same plane with other corners, painted after it, shows whole (no pixel of the red one through it); a blue one
 * painted last but 400 behind the plane stays hidden; one painted first but nearest stays over a later one behind it; a
 * polygon outside the group is painted over them untested. */
static f32 scene_plane_dist(f32 x) { return 1.0f / (1.0f / 1000.0f + (x - 4.0f) / 96.0f * (1.0f / 3000.0f - 1.0f / 1000.0f)); }

static bust_poly scene_zquad(int x0, int y0, int x1, int y1, f32 behind, f32 sort, u8 r, u8 g, u8 b)
{
	bust_poly p = quad(x0, y0, x1, y1, 100);
	for (int i = 0; i < 4; i++) {
		p.r[i] = r; p.g[i] = g; p.b[i] = b;
		p.zdist[i] = scene_plane_dist(p.x[i]) + behind;
	}
	p.zgroup = true;
	p.sort_set = true;
	p.sort_depth = sort;   /* a larger one is painted earlier */
	return p;
}

static void scene_depth_check(bust_renderer *hw, char const *what)
{
	bust_gfx_set_depth_mode(hw, BUST_DEPTH_SCENE);
	bust_gfx_begin(hw, 0);
	bust_gfx_set_scene(hw, true);
	bust_poly red = scene_zquad(4, 4, 100, 40, 0.0f, 900.0f, 255, 0, 0);
	bust_poly green = scene_zquad(20, 10, 60, 30, 0.0f, 800.0f, 0, 255, 0);
	bust_poly blue = scene_zquad(70, 10, 95, 30, 400.0f, 100.0f, 0, 0, 255);
	bust_poly nearp = scene_zquad(4, 44, 60, 60, -500.0f, 950.0f, 255, 255, 0);
	bust_poly farp = scene_zquad(20, 48, 100, 56, 300.0f, 200.0f, 0, 255, 255);
	bust_poly plain = quad(84, 20, 98, 52, 100);   /* outside the group, painted last */
	plain.sort_set = true; plain.sort_depth = 50.0f;
	for (int i = 0; i < 4; i++) {
		plain.r[i] = plain.g[i] = plain.b[i] = 255;
	}
	bust_gfx_submit(hw, &red); bust_gfx_submit(hw, &green); bust_gfx_submit(hw, &blue);
	bust_gfx_submit(hw, &nearp); bust_gfx_submit(hw, &farp); bust_gfx_submit(hw, &plain);
	bust_gfx_set_scene(hw, false);
	bust_gfx_end(hw);
	u32 const *px = bust_gfx_pixels(hw);
	int holes = 0;
	for (int y = 12; y < 29; y++) {
		for (int x = 22; x < 59; x++) {
			holes += (px[y * W + x] & 0xffffff) != 0x00ff00u;
		}
	}
	CHECK(holes == 0, "%s: a later polygon on an earlier one's plane shows whole (%d pixels of the earlier one)", what, holes);
	CHECK((px[20 * W + 76] & 0xffffff) == 0xff0000u, "%s: a later polygon behind an earlier one is hidden (%06x)", what, px[20 * W + 76] & 0xffffff);
	CHECK((px[52 * W + 40] & 0xffffff) == 0xffff00u, "%s: an earlier polygon in front of a later one stays (%06x)", what, px[52 * W + 40] & 0xffffff);
	CHECK((px[52 * W + 70] & 0xffffff) == 0x00ffffu, "%s: the later one shows beside it (%06x)", what, px[52 * W + 70] & 0xffffff);
	CHECK((px[25 * W + 90] & 0xffffff) == 0xffffffu && (px[50 * W + 90] & 0xffffff) == 0xffffffu, "%s: a polygon outside the group is painted over them (%06x, %06x)", what,
		px[25 * W + 90] & 0xffffff, px[50 * W + 90] & 0xffffff);
	bust_gfx_set_depth_mode(hw, BUST_DEPTH_SORT);
}

/* A shader effect's view of the scene (gfx.h bust_gfx_part, bust_poly.light), for test_gfx_gl.c and test_gfx_vk.c with a
 * shade stage that returns (fx_part x 10, fx_light x 100 or 1 without a light, 0) and a post stage that returns
 * (fx_part / 10, 0, 0): a lit dancer's quad (part 6, light 1.0) at 4..40 x 4..40, an unlit floor quad (part 2) at
 * 60..100 x 4..40, a quad off the scene at 4..40 x 50..80, and an additive shadow (part 3) over the dancer's lower half. */
static void parts_scene(bust_renderer *hw)
{
	bust_gfx_begin(hw, 0);
	bust_poly dancer = quad(4, 4, 40, 40, 100), floor_q = quad(60, 4, 100, 40, 100), off = quad(4, 50, 40, 80, 100);
	bust_poly shadow = quad(4, 24, 40, 40, 50);
	shadow.blend = BUST_BLEND_ADDITIVE;
	for (int i = 0; i < 4; i++) {
		dancer.light[i] = 1 + 64;
	}
	bust_gfx_set_scene(hw, true);
	bust_gfx_set_group(hw, BUST_GROUP_DANCER2);
	bust_gfx_submit(hw, &dancer);
	bust_gfx_set_group(hw, BUST_GROUP_FLOOR);
	bust_gfx_submit(hw, &floor_q);
	bust_gfx_set_group(hw, BUST_GROUP_SHADOW1);
	bust_gfx_submit(hw, &shadow);
	bust_gfx_set_group(hw, BUST_GROUP_NONE);
	bust_gfx_set_scene(hw, false);
	bust_gfx_submit(hw, &off);
	bust_gfx_end(hw);
}
#define PARTS_SHADE "vec3 fx_shade(vec3 c, vec3 sh, vec3 tx) { return vec3(fx_part * 10.0, fx_light < 0.0 ? 1.0 : fx_light * 100.0, 0.0); }\n"
#define PARTS_POST "vec3 fx_post(vec2 uv) { return vec3(fx_part(uv) * 0.1, fx_depth(uv) / 4000.0, 0.0); }\n"

/* The frame parts_scene drew: each quad's shade (the read-back's alpha is 255: the parts in the alpha are the post
 * stage's to check, parts_post_at). */
static void parts_check(u32 const *px, char const *what)
{
	static struct { int x, y; u32 rgb; char const *name; } const want[4] = {
		{ 20, 10, 0x3c6400u, "the lit dancer: part 6, light 1.0" },
		{ 80, 10, 0x140100u, "the unlit floor: part 2, no light" },
		{ 20, 30, 0x5a6500u, "the shadow over the dancer: its colour added" },
		{ 20, 60, 0x808080u, "off the scene: untouched" },
	};
	for (int i = 0; i < 4; i++) {
		u32 const p = px[want[i].y * W + want[i].x] & 0xffffff;
		CHECK(p == want[i].rgb, "%s: %s (%06x, want %06x)", what, want[i].name, p, want[i].rgb);
	}
}
/* PARTS_POST read from a 64 x 64 present of the whole frame: window x, y and the red fx_part(uv) x 0.1 gives there (the
 * dancer's 6, the floor's 2, the dancer's 6 under the additive shadow, which leaves the alpha as it is, 0 off the scene) */
static struct { int x, y; u32 red; } const parts_post_at[4] = { { 10, 8, 153 }, { 40, 8, 51 }, { 10, 22, 153 }, { 10, 40, 0 } };

/* What a post stage's fx_depth reads: a dancer's quad of the scene's depth group 1000 units away and the floor beside it,
 * under the depth mode given. PARTS_POST's green, fx_depth(uv) / 4000, at parts_post_at[0] (the quad) and [1] (the
 * floor): 1000 / 4000 of 255 on the quad under the scene's depth (BUST_DEPTH_SCENE), 0 on the floor, which writes no
 * depth, and 0 everywhere under any other mode. The mode goes back to the sort after. */
/* A post stage's view of the depth (fx_view_pos, fx_normal): one quad of the scene's over most of the frame, (4, 4) to
 * (124, 92), under the scene's depth and a projection of distance 100 centred at (64, 128) of the frame (x shift -192, the
 * drawing space's y 0 at the top); 1000 away everywhere (facing the eye), or slanted, 1000 away on its left edge and 2000
 * on its right. */
static void view_scene(bust_renderer *hw, bool slant)
{
	bust_gfx_set_depth_mode(hw, BUST_DEPTH_SCENE);
	bust_gfx_begin(hw, 0);
	bust_poly q = quad(4, 4, 124, 92, 100);
	for (int i = 0; i < 4; i++) {
		q.zdist[i] = slant && q.x[i] > 4 ? 2000.0f : 1000.0f;
	}
	q.zgroup = true;
	bust_gfx_set_scene(hw, true);
	bust_gfx_set_scene_view(hw, 100, -192);
	bust_gfx_set_group(hw, BUST_GROUP_STAGE);
	bust_gfx_submit(hw, &q);
	bust_gfx_set_group(hw, BUST_GROUP_NONE);
	bust_gfx_set_scene(hw, false);
	bust_gfx_end(hw);
}

/* view_scene's slanted quad's facing in the view, from its corners (x right, y down, z ahead; towards the eye) */
static void view_slant_normal(f32 n[3])
{
	f32 const a[3] = { (4.0f - 64.0f) / 100.0f * 1000.0f, (4.0f - 128.0f) / 100.0f * 1000.0f, 1000.0f };
	f32 const b[3] = { (124.0f - 64.0f) / 100.0f * 2000.0f, (4.0f - 128.0f) / 100.0f * 2000.0f, 2000.0f };
	f32 const c[3] = { (4.0f - 64.0f) / 100.0f * 1000.0f, (92.0f - 128.0f) / 100.0f * 1000.0f, 1000.0f };
	f32 const ex[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, ey[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
	f32 const x = ey[1] * ex[2] - ey[2] * ex[1], y = ey[2] * ex[0] - ey[0] * ex[2], z = ey[0] * ex[1] - ey[1] * ex[0];
	f32 const k = sqrtf(x * x + y * y + z * z);
	n[0] = x / k; n[1] = y / k; n[2] = z / k;
}

/* A post stage showing the view of the depth: at fx_mode 0 the facing, at 1 the view position. */
#define VIEW_POST "vec3 fx_post(vec2 uv) {\n" \
	"\tif (fx_mode > 0.5) { vec3 p = fx_view_pos(uv); return vec3(p.x / 4000.0 + 0.5, p.y / 4000.0 + 0.5, p.z / 4000.0); }\n" \
	"\treturn fx_normal(uv) * 0.5 + 0.5;\n}\n"

/* What VIEW_POST gives at the window's pixel (32, 32) of a 64 x 64 present of the 128 x 96
 * frame (the frame's pixel 65, 48): at fx_mode 0 the facing (n x 0.5 + 0.5), at 1 the view position (x / 4000 + 0.5,
 * y / 4000 + 0.5, z / 4000); 0..255. */
static void view_want(bool slant, int mode, f32 out[3])
{
	if (mode == 1) {   /* the facing quad, 1000 away at the pixel's centre (65.5, 48.5) */
		out[0] = ((65.5f - 64.0f) / 100.0f * 1000.0f / 4000.0f + 0.5f) * 255.0f;
		out[1] = ((48.5f - 128.0f) / 100.0f * 1000.0f / 4000.0f + 0.5f) * 255.0f;
		out[2] = 1000.0f / 4000.0f * 255.0f;
		return;
	}
	f32 n[3] = { 0.0f, 0.0f, -1.0f };
	if (slant) {
		view_slant_normal(n);
	}
	for (int k = 0; k < 3; k++) {
		out[k] = (n[k] * 0.5f + 0.5f) * 255.0f;
	}
}

static void depth_scene(bust_renderer *hw, bust_depth_mode mode)
{
	bust_gfx_set_depth_mode(hw, mode);
	bust_gfx_begin(hw, 0);
	bust_poly dancer = quad(4, 4, 40, 40, 100), floor_q = quad(60, 4, 100, 40, 100);
	for (int i = 0; i < 4; i++) {
		dancer.zdist[i] = 1000.0f;
	}
	dancer.zgroup = true;
	bust_gfx_set_scene(hw, true);
	bust_gfx_set_group(hw, BUST_GROUP_DANCER2);
	bust_gfx_submit(hw, &dancer);
	bust_gfx_set_group(hw, BUST_GROUP_FLOOR);
	bust_gfx_submit(hw, &floor_q);
	bust_gfx_set_group(hw, BUST_GROUP_NONE);
	bust_gfx_set_scene(hw, false);
	bust_gfx_end(hw);
}

#endif
