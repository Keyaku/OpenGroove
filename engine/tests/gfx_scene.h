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
#include "../src/gfx/upscale.h"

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

/* TEXTURE UPSCALING on a GPU back end (`hw` attached to it): a 16 x 12 texture of the scene (stairs, a transparent hole,
 * two palette rows) drawn 8 pixels a texel, scaled 2X and 4X, against the software rasteriser drawing upscale.h's scaled
 * plane as a texture of its own at the texture coordinates times the scale: the same picture, once the plane has come from
 * the scaling threads (the frame before shows the texels repeated). Then a block written into the texture (its cells
 * live: their texels as they are, the plane around them scaled again), and the scale changed under the texture, the same.
 * A drawing of the unscaled texture differs, so the check tells them apart. */
enum { UP_W = 16, UP_H = 12 };

static void upscale_texture(bust_texture *t, u8 const *index, bool scene)
{
	memset(t, 0, sizeof *t);
	t->w = UP_W; t->h = UP_H;
	t->index = malloc(UP_W * UP_H);
	memcpy(t->index, index, UP_W * UP_H);
	t->clut_count = 2;
	t->clut = calloc(512, sizeof(u16));
	t->clut[1] = 0x7fff; t->clut[2] = 0x001f; t->clut[3] = 0x03e0; t->clut[4] = 0x7c00;
	t->clut[256 + 1] = 0x7c00; t->clut[256 + 2] = 0x03e0; t->clut[256 + 3] = 0x001f; t->clut[256 + 4] = 0x7fff;
	t->scene = scene;
}

/* index at scale s as a plain texture of sw's; live: the texels x, y, w, h of live cells, repeated (NULL: none) */
static u32 upscale_reference(bust_renderer *sw, u8 const *index, int s, int const *live)
{
	bust_texture t;
	upscale_texture(&t, index, false);
	u8 *const big = bust_upscale_plane(&t, BUST_UPSCALE_EDGE, s);
	if (live) {
		size_t const stride = (size_t)UP_W * (size_t)s;
		bust_upscale_live(&t, s, live[0], live[1], live[2], live[3], big + (size_t)live[1] * (size_t)s * stride + (size_t)live[0] * (size_t)s, stride);
	}
	free(t.index);
	t.index = malloc((size_t)UP_W * UP_H * s * s);
	memcpy(t.index, big, (size_t)UP_W * UP_H * s * s);
	bust_free(big);
	t.w = UP_W * s; t.h = UP_H * s;
	u32 const id = bust_gfx_upload_texture(sw, &t);
	bust_texture_free(&t);
	return id;
}

static void upscale_draw(bust_renderer *r, u32 id, int s, int row)
{
	bust_gfx_begin(r, 0x00102030u);
	bust_poly q = quad(0, 0, UP_W * 8, UP_H * 8, 1000);
	q.texture = id;
	q.clut_row = (u32)row;
	for (int i = 0; i < 4; i++) {
		q.u[i] = (s16)(i == 1 || i == 2 ? UP_W * s : 0);
		q.v[i] = (s16)(i >= 2 ? UP_H * s : 0);
	}
	bust_gfx_submit(r, &q);
	bust_gfx_end(r);
}

/* the frame that wants the texture's plane, the plane made, and the frame that shows it */
static void upscale_settle(bust_renderer *r, u32 id, int row)
{
	upscale_draw(r, id, 1, row);
	bust_gfx_upscale_finish(r);
	upscale_draw(r, id, 1, row);
}

/* The lettering in the flat layer (gfx.h bust_gfx_set_upscale_text): a red wedge with a stepped slant, transparent beside
 * it, drawn over the whole of the layer's picture, the frame white. */
static u32 letter_upload(bust_renderer *hw)
{
	u8 index[UP_W * UP_H];
	for (int y = 0; y < UP_H; y++) {
		for (int x = 0; x < UP_W; x++) {
			index[y * UP_W + x] = x < 3 + y / 2 ? 2 : 0;
		}
	}
	bust_texture t;
	upscale_texture(&t, index, false);
	u32 const id = bust_gfx_upload_texture(hw, &t);
	bust_texture_free(&t);
	bust_gfx_lettering(hw, id);
	return id;
}

static void letter_draw(bust_renderer *hw, u32 id, int scale)
{
	bust_gfx_set_upscale_text(hw, scale, BUST_UPSCALE_CONTOUR);
	for (int pass = 0; pass < 2; pass++) {   /* the frame that wants the plane, and the one that shows it */
		bust_gfx_begin(hw, 0x00ffffffu);
		bust_gfx_flat_begin(hw);
		bust_poly q = quad(0, 0, W, H, 1000);
		q.texture = id;
		for (int i = 0; i < 4; i++) {
			q.u[i] = (s16)(i == 1 || i == 2 ? UP_W : 0);
			q.v[i] = (s16)(i >= 2 ? UP_H : 0);
		}
		bust_gfx_submit(hw, &q);
		bust_gfx_flat_end(hw);
		bust_gfx_end(hw);
		if (!pass) {
			bust_gfx_upscale_finish(hw);
		}
	}
}

/* The picture's w x h pixels as shown (R, G, B, A bytes or the same from a u32 plane, `at` giving the green and the red):
 * unscaled, every pixel is the wedge's or the frame's; scaled, the slant's are between the two, no row has more than
 * `most` of them, they grow lighter from the wedge outward, and the wedge keeps its area. */
static void letter_check(u8 const (*px)[2], int w, int h, bool scaled, char const *what)
{
	int between = 0, wide = 0, back = 0;
	double area = 0.0;
	for (int y = 0; y < h; y++) {
		int row = 0;
		for (int x = 0; x < w; x++) {
			u8 const *const p = px[y * w + x];
			CHECK(p[0] > 250, "%s: a pixel neither the wedge's nor the frame's (%d %d)", what, p[0], p[1]);
			row += p[1] > 4 && p[1] < 251;
			back += x > 0 && p[1] + 2 < px[y * w + x - 1][1];
			area += (255 - p[1]) / 255.0;
		}
		between += row;
		wide += row > 3;
	}
	double const want = (double)w * h * (3 * UP_H + 30) / (UP_W * UP_H);   /* y / 2 over the rows: 30 texels */
	printf("  %s: %d pixels between, %d rows over three, area %.0f (%.0f)\n", what, between, wide, area, want);
	if (!scaled) {
		CHECK(between == 0, "%s: %d blended pixels", what, between);
		return;
	}
	CHECK(between >= h / 2, "%s: the slant is not blended (%d pixels)", what, between);
	CHECK(wide == 0, "%s: %d rows blur over more than three pixels", what, wide);
	CHECK(back == 0, "%s: %d pixels darker again outside the wedge", what, back);
	CHECK(fabs(area - want) < want * 0.04, "%s: the wedge's area is %.0f, not %.0f", what, area, want);
}

/* the pixels the two pictures differ in (by more than 2 on a channel) */
static int upscale_diff(bust_renderer *sw, bust_renderer *hw)
{
	u32 const *a = bust_gfx_pixels(sw), *b = bust_gfx_pixels(hw);
	int bad = 0;
	for (int i = 0; i < W * H; i++) {
		for (int sh = 0; sh <= 16; sh += 8) {
			if (abs((int)((a[i] >> sh) & 0xff) - (int)((b[i] >> sh) & 0xff)) > 2) {
				bad++;
				break;
			}
		}
	}
	return bad;
}

static void upscale_check(bust_renderer *sw, bust_renderer *hw, char const *what)
{
	u8 index[UP_W * UP_H];
	for (int y = 0; y < UP_H; y++) {
		for (int x = 0; x < UP_W; x++) {
			index[y * UP_W + x] = (u8)(x + y < 9 ? 1 : 2 * x + y < 30 ? 2 : (x - 11) * (x - 11) + (y - 6) * (y - 6) < 6 ? 0 : x > 12 ? 4 : 3);
		}
	}
	bust_texture t;
	upscale_texture(&t, index, true);
	bust_gfx_set_upscale_method(hw, BUST_UPSCALE_EDGE);
	bust_gfx_set_upscale(hw, 2);
	u32 const id = bust_gfx_upload_texture(hw, &t);
	bust_texture_free(&t);
	CHECK(id != 0, "%s: upload", what);
	u32 ref = upscale_reference(sw, index, 2, NULL);
	for (int row = 0; row < 2; row++) {
		upscale_draw(sw, ref, 2, row);
		upscale_draw(hw, id, 1, row);
		CHECK(bust_gfx_upscale_busy(hw), "%s: 2X row %d: no plane wanted by the row's first frame", what, row);
		upscale_settle(hw, id, row);
		int const bad = upscale_diff(sw, hw);
		printf("  %s, 2X, row %d: %d pixels differ\n", what, row, bad);
		CHECK(bad == 0, "%s: 2X row %d: %d pixels differ from the scaled plane's", what, row, bad);
	}
	/* the unscaled texture's picture is another */
	bust_texture p;
	upscale_texture(&p, index, false);
	u32 const flat = bust_gfx_upload_texture(sw, &p);
	bust_texture_free(&p);
	upscale_draw(sw, flat, 1, 0);
	upscale_draw(hw, id, 1, 0);
	CHECK(upscale_diff(sw, hw) > 0, "%s: the scaled picture is the unscaled one", what);
	/* a block written: its cells (texels 4..7 by 0..7) live, the texels around them scaled again off the thread */
	int const live[4] = { 4, 0, 4, 8 };
	u8 const block[9] = { 3, 3, 3, 3, 0, 3, 3, 3, 3 };
	CHECK(bust_gfx_texture_write_block(hw, id, 4, 3, block, 3, 3, 3), "%s: block written", what);
	for (int y = 0; y < 3; y++) {
		memcpy(index + (3 + y) * UP_W + 4, block + y * 3, 3);
	}
	ref = upscale_reference(sw, index, 2, live);
	upscale_draw(sw, ref, 2, 0);
	upscale_settle(hw, id, 0);
	int bad = upscale_diff(sw, hw);
	printf("  %s, 2X, a block written: %d pixels differ\n", what, bad);
	CHECK(bad == 0, "%s: 2X after a block write: %d pixels differ", what, bad);
	/* the scale changed: the texture sent again at 4X */
	bust_gfx_set_upscale(hw, 4);
	ref = upscale_reference(sw, index, 4, live);
	upscale_draw(sw, ref, 4, 1);
	upscale_settle(hw, id, 1);
	bad = upscale_diff(sw, hw);
	printf("  %s, 4X: %d pixels differ\n", what, bad);
	CHECK(bad == 0, "%s: 4X: %d pixels differ", what, bad);
	/* and off: the texture as it is, its block in */
	bust_gfx_set_upscale(hw, 1);
	upscale_texture(&p, index, false);
	u32 const now = bust_gfx_upload_texture(sw, &p);
	bust_texture_free(&p);
	upscale_draw(sw, now, 1, 0);
	upscale_draw(hw, id, 1, 0);
	bad = upscale_diff(sw, hw);
	CHECK(bad == 0, "%s: off again: %d pixels differ from the texture's own", what, bad);
	bust_gfx_set_upscale_method(hw, BUST_UPSCALE_ADAPTIVE);
}

/* The kinds of texel of a scaled texture's polygons (texels.h bust_texels_cells): a 16 x 12 texture, transparent above a
 * 45-degree stair and opaque below, at 4X under EDGE, whose cuts give the stair's opaque texels transparent corners. One
 * quad a stair texel, each over opaque texels alone; the texel at 4, 4 is the corner of a cell of 4 x 4 that is opaque
 * throughout, so by the texture's own texels its quad is opaque and the shader without a discard would show the
 * transparent entry's colour in its corner. Drawn right, the picture is the software rasteriser's of the scaled plane,
 * the background through the corners. */
enum { KINDS_STAIR = 8 };   /* a texel is opaque where x + y is this or more */

static void kinds_draw(bust_renderer *r, u32 id, int s)
{
	bust_gfx_begin(r, 0x00102030u);
	for (int x = 1; x < KINDS_STAIR; x++) {
		int const y = KINDS_STAIR - x;
		bust_poly q = quad(x * 8, y * 8, x * 8 + 8, y * 8 + 8, 1000);
		q.texture = id;
		for (int i = 0; i < 4; i++) {
			q.u[i] = (s16)((x + (i == 1 || i == 2 ? 1 : 0)) * s);
			q.v[i] = (s16)((y + (i >= 2 ? 1 : 0)) * s);
		}
		bust_gfx_submit(r, &q);
	}
	bust_gfx_end(r);
}

static void kinds_scaled_check(bust_renderer *sw, bust_renderer *hw, char const *what)
{
	u8 index[UP_W * UP_H];
	for (int y = 0; y < UP_H; y++) {
		for (int x = 0; x < UP_W; x++) {
			index[y * UP_W + x] = (u8)(x + y >= KINDS_STAIR ? 1 : 0);
		}
	}
	bust_texture t;
	upscale_texture(&t, index, true);
	u8 *const plane = bust_upscale_plane(&t, BUST_UPSCALE_EDGE, 4);
	int clear = 0;   /* the transparent new texels of the texel at 4, 4 */
	for (int j = 0; plane && j < 16; j++) {
		clear += plane[((size_t)4 * 4 + (size_t)(j / 4)) * UP_W * 4 + (size_t)4 * 4 + (size_t)(j % 4)] == 0;
	}
	bust_free(plane);
	CHECK(clear > 0, "%s: the texel at 4, 4 holds no transparent new texel: the check tells nothing", what);
	bust_gfx_set_upscale_method(hw, BUST_UPSCALE_EDGE);
	bust_gfx_set_upscale(hw, 4);
	u32 const id = bust_gfx_upload_texture(hw, &t);
	bust_texture_free(&t);
	u32 const ref = upscale_reference(sw, index, 4, NULL);
	kinds_draw(sw, ref, 4);
	kinds_draw(hw, id, 1);
	bust_gfx_upscale_finish(hw);
	kinds_draw(hw, id, 1);
	int const bad = upscale_diff(sw, hw);
	printf("  %s, a scaled texture's kinds: %d transparent new texels in an opaque cell's corner texel, %d pixels differ\n", what, clear, bad);
	CHECK(bad == 0, "%s: a scaled texture's stair, a quad a texel: %d pixels differ from the scaled plane's", what, bad);
	bust_gfx_free_texture(hw, id);
	bust_gfx_set_upscale(hw, 1);
	bust_gfx_set_upscale_method(hw, BUST_UPSCALE_ADAPTIVE);
}

/* A part of a scaled plane made again (gfx.c up_part: the cells that changed and what the scaler reads around them, not the
 * plane) against the whole plane made again: a 64 x 48 texture at 4X under ADAPTIVE, as a dancer's sheet (CONTOUR's
 * plane) and as a stage's, its quarters drawn a new texel a pixel. After each change (a block written at a corner, whose
 * reach wraps past both edges; a block in the middle; a new palette row on a few cells) the pictures are kept, the
 * texture is sent again whole (the scale changed and changed back) and the pictures must be the same; each change also
 * sends fewer new texels than the plane has. The changes come with the renderer's copy of the plane held and, 70 frames
 * on, dropped (a stage's stays once a block has made cells of it live). */
enum { PART_W = 64, PART_H = 48, PART_VIEWS = 4 };

static u32 part_upload(bust_renderer *hw, u8 scene)
{
	bust_texture t;
	memset(&t, 0, sizeof t);
	t.w = PART_W; t.h = PART_H;
	t.index = malloc(PART_W * PART_H);
	for (int y = 0; y < PART_H; y++) {
		for (int x = 0; x < PART_W; x++) {
			t.index[y * PART_W + x] = (u8)((x / 5 + y / 7) % 3 == 0 ? 1 : (x * x + y * y) % 11 < 3 ? 2 : (x + 2 * y) % 23 == 0 ? 0 : x > y ? 3 : 4);
		}
	}
	t.clut_count = 2;
	t.clut = calloc(512, sizeof(u16));
	t.clut[1] = 0x7fff; t.clut[2] = 0x001f; t.clut[3] = 0x03e0; t.clut[4] = 0x7c00;
	t.clut[256 + 1] = 0x7c00; t.clut[256 + 2] = 0x03e0; t.clut[256 + 3] = 0x001f; t.clut[256 + 4] = 0x7fff;
	t.scene = scene;
	u32 const id = bust_gfx_upload_texture(hw, &t);
	bust_texture_free(&t);
	return id;
}

/* quarter `view` of the texture over the frame; with `rows`, the texels 20..27 by 12..19 again in the second palette row */
static void part_draw(bust_renderer *hw, u32 id, int view, bool rows)
{
	int const u0 = (view & 1) * (PART_W / 2), v0 = (view >> 1) * (PART_H / 2);
	bust_gfx_begin(hw, 0x00102030u);
	bust_poly q = quad(0, 0, W, H, 1000);
	q.texture = id;
	for (int i = 0; i < 4; i++) {
		q.u[i] = (s16)(u0 + (i == 1 || i == 2 ? PART_W / 2 : 0));
		q.v[i] = (s16)(v0 + (i >= 2 ? PART_H / 2 : 0));
	}
	bust_gfx_submit(hw, &q);
	if (rows) {
		bust_poly o = quad(0, 0, 32, 32, 500);
		o.texture = id;
		o.clut_row = 1;
		for (int i = 0; i < 4; i++) {
			o.u[i] = (s16)(20 + (i == 1 || i == 2 ? 8 : 0));
			o.v[i] = (s16)(12 + (i >= 2 ? 8 : 0));
		}
		bust_gfx_submit(hw, &o);
	}
	bust_gfx_end(hw);
}

/* the texture's planes made, then its quarters' pictures into px */
static void part_pictures(bust_renderer *hw, u32 id, bool rows, u32 *px)
{
	for (int v = 0; v < PART_VIEWS; v++) {
		part_draw(hw, id, v, rows);
	}
	bust_gfx_upscale_finish(hw);
	for (int v = 0; v < PART_VIEWS; v++) {
		part_draw(hw, id, v, rows);
		memcpy(px + (size_t)v * W * H, bust_gfx_pixels(hw), sizeof(u32) * W * H);
	}
}

static u64 part_sent(bust_renderer *hw)
{
	u64 ns = 0, texels = 0;
	bust_gfx_upscale_cost(hw, &ns, &texels);
	return texels;
}

/* after a change: the pictures now and after the whole plane is made again, and the new texels the change sent */
static void part_compare(bust_renderer *hw, u32 id, bool rows, u64 before, char const *what, char const *change)
{
	static u32 a[PART_VIEWS * W * H], b[PART_VIEWS * W * H];
	part_pictures(hw, id, rows, a);
	u64 const sent = part_sent(hw) - before;
	bust_gfx_set_upscale(hw, 1);
	bust_gfx_set_upscale(hw, 4);
	part_pictures(hw, id, rows, b);
	int bad = 0;
	for (int i = 0; i < PART_VIEWS * W * H; i++) {
		bad += a[i] != b[i];
	}
	printf("  %s, %s: %llu new texels sent, %d pixels differ from the whole plane's\n", what, change, (unsigned long long)sent, bad);
	CHECK(bad == 0, "%s, %s: %d pixels differ from the whole plane made again", what, change, bad);
	CHECK(sent > 0 && sent < (u64)PART_W * PART_H * 16, "%s, %s: %llu new texels sent, the plane has %d", what, change, (unsigned long long)sent, PART_W * PART_H * 16);
}

static void part_check(bust_renderer *hw, char const *what)
{
	static u32 px[PART_VIEWS * W * H];
	char name[96];
	u8 block[36];
	for (int i = 0; i < 36; i++) {
		block[i] = (u8)(1 + (i * 7 + i / 6) % 4);
	}
	bust_gfx_set_upscale_method(hw, BUST_UPSCALE_ADAPTIVE);
	bust_gfx_set_upscale(hw, 4);
	for (int stage = 0; stage < 2; stage++) {
		u32 const id = part_upload(hw, stage ? 1 : BUST_SCENE_DANCER);
		snprintf(name, sizeof name, "%s, a part of a %s plane", what, stage ? "stage's" : "dancer's");
		CHECK(id != 0, "%s: upload", name);
		part_pictures(hw, id, false, px);
		u64 before = part_sent(hw);
		if (stage) {   /* a few cells drawn in another row, the plane dropped: the classes there change */
			for (int f = 0; f < 70; f++) {
				part_draw(hw, id, f & 3, false);
			}
			before = part_sent(hw);
			part_compare(hw, id, true, before, name, "a new palette row, the plane dropped");
		}
		before = part_sent(hw);
		CHECK(bust_gfx_texture_write_block(hw, id, 0, 0, block, 6, 5, 5), "%s: block written", name);
		part_compare(hw, id, stage, before, name, "a block at the corner");
		for (int f = 0; f < 70; f++) {
			part_draw(hw, id, f & 3, stage);
		}
		before = part_sent(hw);
		CHECK(bust_gfx_texture_write_block(hw, id, 30, 20, block, 6, 6, 6), "%s: block written", name);
		part_compare(hw, id, stage, before, name, "a block in the middle, 70 frames on");
		before = part_sent(hw);
		CHECK(bust_gfx_texture_write_block(hw, id, 57, 41, block, 6, 6, 6), "%s: block written", name);
		part_compare(hw, id, stage, before, name, "a block at the far corner");
		bust_gfx_free_texture(hw, id);
	}
	bust_gfx_set_upscale(hw, 1);
}

/* TEXTURE UPSCALING's filters (src/gfx/vk/scene.frag FILTER) worked out here for one pixel of upscale_draw's quad, in the
 * first palette row: the same steps in C. Returns the colour, or -1 where the texel is transparent. */
typedef struct { f32 c[3]; int kind; } up_texel;
static u8 const *up_plane;
static int up_s;
static u16 const up_clut[6] = { 0, 0x7fff, 0x001f, 0x03e0, 0x5ef7, 0x6f7b };
static int up_at(int x, int y)
{
	int const w = UP_W * up_s, h = UP_H * up_s;
	return up_plane[((y % h + h) % h) * w + (x % w + w) % w];
}
static up_texel up_of(int i)
{
	u16 const c = up_clut[i];
	up_texel t = { { 0 }, c == 0 ? 0 : 1 };
	for (int k = 0; k < 3; k++) {
		int const v = (c >> (5 * k)) & 31; t.c[k] = (f32)(v << 3 | v >> 2);
	}
	return t;
}
static f32 up_like(up_texel a, up_texel b)
{
	if (a.kind != b.kind) {
		return 0.0f;
	}
	f32 const r = a.c[0] - b.c[0], g = a.c[1] - b.c[1], bl = a.c[2] - b.c[2], y = 0.2627f * r + 0.678f * g + 0.0593f * bl;
	f32 const cb = (bl - y) * 0.5315f, cr = (r - y) * 0.6782f;
	f32 t = (sqrtf(y * y + cb * cb + cr * cr) - 14.0f) / 30.0f;
	t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
	return 1.0f - t * t * (3.0f - 2.0f * t);
}
/* the texels q around (bx, by), by the weights of (fx, fy), into out: those of c's kind, or by their likeness to it */
static void up_mix(up_texel c, up_texel const q[4], f32 fx, f32 fy, bool like, f32 out[3])
{
	f32 sum[4] = { like ? c.c[0] * 0.05f : 0, like ? c.c[1] * 0.05f : 0, like ? c.c[2] * 0.05f : 0, like ? 0.05f : 0 };
	for (int k = 0; k < 4; k++) {
		f32 const w = (k & 1 ? fx : 1 - fx) * (k >> 1 ? fy : 1 - fy) * (like ? up_like(c, q[k]) : c.kind == q[k].kind ? 1.0f : 0.0f);
		for (int j = 0; j < 3; j++) {
			sum[j] += q[k].c[j] * w;
		}
		sum[3] += w;
	}
	for (int j = 0; j < 3; j++) {
		out[j] = sum[j] / sum[3];
	}
}
/* ADAPTIVE's likeness: 1 up to the scaler's own (30), 0 from twice that */
static f32 up_like_adaptive(up_texel a, up_texel b)
{
	if (a.kind != b.kind) {
		return 0.0f;
	}
	f32 const r = a.c[0] - b.c[0], g = a.c[1] - b.c[1], bl = a.c[2] - b.c[2], y = 0.2627f * r + 0.678f * g + 0.0593f * bl;
	f32 const cb = (bl - y) * 0.5315f, cr = (r - y) * 0.6782f;
	f32 t = (sqrtf(y * y + cb * cb + cr * cr) - 30.0f) / 30.0f;
	t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
	return 1.0f - t * t * (3.0f - 2.0f * t);
}
static int up_pixel(int filter, int px, int py)
{
	f32 const u = ((f32)px + 0.5f) / 8.0f * (f32)up_s, v = ((f32)py + 0.5f) / 8.0f * (f32)up_s, step = (f32)up_s / 8.0f;
	int const cx = (int)floorf(u), cy = (int)floorf(v);
	f32 rgb[3];
	up_texel q[4], own;
	if (filter == BUST_UPSCALE_FILTER_ADAPTIVE) {
		/* the new texel's colour, run into the three other original texels around the pixel by its blend */
		int const at = up_at(cx, cy), idx = at & BUST_UPSCALE_INDEX_MASK, blend = at >> BUST_UPSCALE_BLEND_SHIFT;
		own = up_of(idx);
		memcpy(rgb, own.c, sizeof rgb);
		f32 const pu = u / (f32)up_s - 0.5f, pv = v / (f32)up_s - 0.5f, bx = floorf(pu), by = floorf(pv), fx = pu - bx, fy = pv - by;
		int const nx = fx >= 0.5f, ny = fy >= 0.5f;
		for (int k = 0; k < 4 && blend != BUST_UPSCALE_BLEND_NONE; k++) {
			if ((k & 1) == nx && (k >> 1) == ny) {
				continue;
			}
			int const tap = up_at(((int)bx + (k & 1)) * up_s + up_s / 2, ((int)by + (k >> 1)) * up_s + up_s / 2);
			int const i = tap & BUST_UPSCALE_INDEX_MASK;
			if (i == idx) {
				continue;
			}
			up_texel const c = up_of(i);
			/* blended whole where either texel is detail, by their likeness elsewhere */
			bool const all = blend == BUST_UPSCALE_BLEND_ALL || tap >> BUST_UPSCALE_BLEND_SHIFT == BUST_UPSCALE_BLEND_ALL;
			f32 const w = (k & 1 ? fx : 1 - fx) * (k >> 1 ? fy : 1 - fy) * (all ? (c.kind == own.kind ? 1.0f : 0.0f) : up_like_adaptive(own, c));
			for (int j = 0; j < 3; j++) {
				rgb[j] += (c.c[j] - own.c[j]) * w;
			}
		}
	} else if (filter == BUST_UPSCALE_FILTER_SMOOTH) {
		f32 const bx = floorf(u - 0.5f), by = floorf(v - 0.5f);
		own = up_of(up_at(cx, cy));
		for (int k = 0; k < 4; k++) {
			q[k] = up_of(up_at((int)bx + (k & 1), (int)by + (k >> 1)));
		}
		up_mix(own, q, u - 0.5f - bx, v - 0.5f - by, false, rgb);
	} else {
		f32 const fx = u - (f32)cx - 0.5f, fy = v - (f32)cy - 0.5f;
		f32 const wx[3] = { 0.5f * (0.5f - fx) * (0.5f - fx), 0.75f - fx * fx, 0.5f * (0.5f + fx) * (0.5f + fx) };
		f32 const wy[3] = { 0.5f * (0.5f - fy) * (0.5f - fy), 0.75f - fy * fy, 0.5f * (0.5f + fy) * (0.5f + fy) };
		f32 const dx[3] = { fx - 0.5f, -2 * fx, fx + 0.5f }, dy[3] = { fy - 0.5f, -2 * fy, fy + 0.5f };
		int const sx = fx < 0 ? -1 : 1, sy = fy < 0 ? -1 : 1;
		int first = up_at(cx, cy), second = -1;
		f32 top[3] = { -1, 0, 0 }, next[3] = { -1, 0, 0 };
		for (int a = 0; a < 4; a++) {
			int const i = up_at(cx + (a & 1) * sx, cy + (a >> 1) * sy);
			if ((a > 0 && i == first) || i == second) {
				continue;
			}
			f32 g[3] = { 0, 0, 0 };
			for (int k = 0; k < 9; k++) {
				if (up_at(cx + k % 3 - 1, cy + k / 3 - 1) == i) {
					g[0] += wx[k % 3] * wy[k / 3]; g[1] += dx[k % 3] * wy[k / 3]; g[2] += wx[k % 3] * dy[k / 3];
				}
			}
			if (g[0] > top[0]) {
				memcpy(next, top, sizeof top); second = a ? first : -1; memcpy(top, g, sizeof top); first = i;
			} else if (g[0] > next[0]) {
				memcpy(next, g, sizeof next); second = i;
			}
		}
		f32 const gx = (top[1] - next[1]) * step, gy = (top[2] - next[2]) * step, len = sqrtf(gx * gx + gy * gy);
		f32 cover = next[0] < 0 ? 1.0f : 0.5f + (top[0] - next[0]) / (len > 1e-5f ? len : 1e-5f);
		cover = cover > 1.0f ? 1.0f : cover;
		own = up_of(first);
		f32 const pu = u / (f32)up_s - 0.5f, pv = v / (f32)up_s - 0.5f, bx = floorf(pu), by = floorf(pv);
		for (int k = 0; k < 4; k++) {
			q[k] = up_of(up_at(((int)bx + (k & 1)) * up_s + up_s / 2, ((int)by + (k >> 1)) * up_s + up_s / 2));
		}
		up_mix(own, q, pu - bx, pv - by, true, rgb);
		if (cover < 1.0f && up_of(second).kind == own.kind) {
			f32 o[3];
			up_mix(up_of(second), q, pu - bx, pv - by, true, o);
			for (int j = 0; j < 3; j++) {
				rgb[j] = o[j] + (rgb[j] - o[j]) * cover;
			}
		}
	}
	if (!own.kind) {
		return -1;
	}
	return (int)(rgb[0] + 0.5f) << 16 | (int)(rgb[1] + 0.5f) << 8 | (int)(rgb[2] + 0.5f);
}

/* The pixels of upscale_draw's picture on hw that differ from up_pixel's (the plane as it is where `filter` is none) by
 * more than 2 on a channel; *worst the largest difference. */
static int up_compare(bust_renderer *hw, int filter, int *worst)
{
	u32 const *const px = bust_gfx_pixels(hw);
	int bad = 0;
	*worst = 0;
	for (int y = 0; y < UP_H * 8 && y < H; y++) {
		for (int x = 0; x < UP_W * 8 && x < W; x++) {
			int want;
			if (filter) {
				want = up_pixel(filter, x, y);
			} else {
				up_texel const o = up_of(up_at((2 * x + 1) * up_s / 16, (2 * y + 1) * up_s / 16) & BUST_UPSCALE_INDEX_MASK);
				want = o.kind ? (int)o.c[0] << 16 | (int)o.c[1] << 8 | (int)o.c[2] : -1;
			}
			want = want < 0 ? 0x102030 : want;
			int d = 0;
			for (int sh = 0; sh <= 16; sh += 8) {
				int const e = abs((int)((px[y * W + x] >> sh) & 0xff) - ((want >> sh) & 0xff)); d = e > d ? e : d;
			}
			bad += d > 2; *worst = d > *worst ? d : *worst;
		}
	}
	return bad;
}

/* SMOOTH and CONTOUR on a GPU back end at 2X to 4X against up_pixel; a back end without the filters (`filters` false: OpenGL
 * ES) against the plane drawn as it is. Then EDGE again, whose picture has no blended colour, and ADAPTIVE. Each method's
 * plane comes from the scaling threads after the first frame drawn with it; ADAPTIVE's first frame is the texture as it
 * is, and blocks are written into it (live cells). */
static void filter_check(bust_renderer *hw, bool filters, char const *what)
{
	u8 index[UP_W * UP_H];
	for (int y = 0; y < UP_H; y++) {
		for (int x = 0; x < UP_W; x++) {
			index[y * UP_W + x] = (u8)(x + y < 9 ? 1 : 2 * x + y < 30 ? 2 : (x - 11) * (x - 11) + (y - 6) * (y - 6) < 6 ? 0 : x > 12 ? 4 : 3);
		}
	}
	index[2 * UP_W + 2] = index[2 * UP_W + 3] = 4;   /* two greys alike (up_clut 1 and 4 apart by a third), for CONTOUR's runs */
	/* for ADAPTIVE: a step of two like colours inside the white (left to the filter), and specks of two colours, each a
	 * texel alone on the red, near enough to one another to be detail */
	index[1 * UP_W + 1] = index[1 * UP_W + 2] = index[2 * UP_W + 1] = 5;
	index[9 * UP_W + 2] = index[9 * UP_W + 4] = index[9 * UP_W + 6] = 3;
	index[10 * UP_W + 1] = index[10 * UP_W + 3] = index[10 * UP_W + 5] = 1;
	bust_texture t;
	upscale_texture(&t, index, true);
	t.clut_count = 1;
	memcpy(t.clut, up_clut, sizeof up_clut);
	u32 const id = bust_gfx_upload_texture(hw, &t);
	upscale_texture(&t, index, true);
	t.clut_count = 1;
	memcpy(t.clut, up_clut, sizeof up_clut);
	int const methods[4] = { BUST_UPSCALE_SMOOTH, BUST_UPSCALE_CONTOUR, BUST_UPSCALE_EDGE, BUST_UPSCALE_ADAPTIVE };
	u32 live[(UP_W / 4) * (UP_H / 4)] = { 0 };   /* the model's cells: those the blocks below are written into */
	for (int m = 0; m < 4; m++) {
		for (int s = 2; s <= 4; s++) {
			bust_gfx_set_upscale_method(hw, methods[m]);
			bust_gfx_set_upscale(hw, s);
			t.classed = filters && methods[m] == BUST_UPSCALE_ADAPTIVE;
			u8 *const plane = bust_upscale_plane(&t, methods[m], s);
			up_plane = plane; up_s = s;
			upscale_draw(hw, id, 1, 0);
			if (methods[m] == BUST_UPSCALE_ADAPTIVE) {
				/* the first frame shows the texture as it is */
				u32 const *const first = bust_gfx_pixels(hw);
				int plain = 0;
				for (int y = 0; y < UP_H * 8 && y < H; y++) {
					for (int x = 0; x < UP_W * 8 && x < W; x++) {
						up_texel const o = up_of(t.index[(y / 8) * UP_W + x / 8]);
						u32 const want = o.kind ? (u32)o.c[0] << 16 | (u32)o.c[1] << 8 | (u32)o.c[2] : 0x102030u;
						plain += (first[y * W + x] & 0xffffffu) != want;
					}
				}
				CHECK(plain == 0 || s != 2, "%s: ADAPTIVE's first frame at %dX: %d pixels are not the texture's own", what, s, plain);
			}
			/* the plane is scaled off the thread, by what the frame drew */
			CHECK(bust_gfx_upscale_busy(hw), "%s: method %d at %dX: no plane wanted after the first frame", what, methods[m], s);
			bust_gfx_upscale_finish(hw);
			CHECK(!bust_gfx_upscale_busy(hw), "%s: method %d at %dX: still busy after the finish", what, methods[m], s);
			upscale_draw(hw, id, 1, 0);
			int const filter = filters ? bust_upscale_filter(methods[m]) : BUST_UPSCALE_FILTER_NONE;
			int worst = 0;
			int bad = up_compare(hw, filter, &worst);
			printf("  %s, method %d at %dX, filter %d: %d pixels differ (by up to %d)\n", what, methods[m], s, filter, bad, worst);
			CHECK(bad == 0, "%s: method %d at %dX: %d pixels differ, by up to %d", what, methods[m], s, bad, worst);
			if (methods[m] == BUST_UPSCALE_ADAPTIVE) {
				/* a block written: its cells live from here on (the texels as they are, nothing cut by them), the texels
				 * around them scaled again off the thread; a second block into the same cells is drawn at once */
				for (int pass = 0; pass < 2; pass++) {
					u8 block[9];
					for (int k = 0; k < 9; k++) {
						block[k] = (u8)(1 + (k + pass + s) % 4);
					}
					CHECK(bust_gfx_texture_write_block(hw, id, 6, 2, block, 3, 3, 3), "%s: ADAPTIVE at %dX: a block written", what, s);
					for (int y = 0; y < 3; y++) {
						memcpy(t.index + (2 + y) * UP_W + 6, block + y * 3, 3);
					}
					live[0 * (UP_W / 4) + 1] = live[0 * (UP_W / 4) + 2] = live[1 * (UP_W / 4) + 1] = live[1 * (UP_W / 4) + 2] = BUST_TEX_CELL_LIVE;
					t.row_cells = live;
					u8 *const now = bust_upscale_plane(&t, methods[m], s);
					up_plane = now;
					if (pass == 0) {
						CHECK(bust_gfx_upscale_busy(hw) || s != 2, "%s: ADAPTIVE at %dX: the first block into a cell wants no plane", what, s);
						bust_gfx_upscale_finish(hw);
					} else {
						CHECK(!bust_gfx_upscale_busy(hw), "%s: ADAPTIVE at %dX: a block into live cells wants a plane", what, s);
					}
					upscale_draw(hw, id, 1, 0);
					bad = up_compare(hw, filter, &worst);
					printf("  %s, ADAPTIVE at %dX, block %d written: %d pixels differ (by up to %d)\n", what, s, pass + 1, bad, worst);
					CHECK(bad == 0, "%s: ADAPTIVE at %dX after block %d: %d pixels differ, by up to %d", what, s, pass + 1, bad, worst);
					bust_free(now);
				}
			}
			bust_free(plane);
		}
	}
	/* ADAPTIVE's detail drawn whole: the planes made again, the specks' texels unblended */
	bust_gfx_set_upscale(hw, 3);
	bust_gfx_set_upscale_detail(hw, true);
	bust_gfx_upscale_finish(hw);
	t.classed = filters;
	u8 *const whole = bust_upscale_plane(&t, BUST_UPSCALE_ADAPTIVE, 3);
	int detail = 0;
	for (size_t i = 0; whole && i < (size_t)UP_W * 3 * UP_H * 3; i++) {
		detail += whole[i] >> BUST_UPSCALE_BLEND_SHIFT == BUST_UPSCALE_BLEND_NONE;
	}
	CHECK(!filters || detail > 0, "%s: the texture has no detail (the check checks nothing)", what);
	up_plane = whole; up_s = 3;
	upscale_draw(hw, id, 1, 0);
	int worst = 0;
	int const bad = up_compare(hw, filters ? BUST_UPSCALE_FILTER_ADAPTIVE : BUST_UPSCALE_FILTER_NONE, &worst);
	printf("  %s, ADAPTIVE at 3X, the detail whole: %d pixels differ (by up to %d)\n", what, bad, worst);
	CHECK(bad == 0, "%s: ADAPTIVE's detail whole: %d pixels differ, by up to %d", what, bad, worst);
	bust_free(whole);
	bust_gfx_set_upscale_detail(hw, false);
	/* a dancer's texture under ADAPTIVE at 4X: CONTOUR's plane and filter, at the setting's scale, and at 2X when told so */
	bust_gfx_set_upscale(hw, 4);
	bust_texture d, dm;   /* the one sent (the renderer takes its buffers) and the model's */
	upscale_texture(&d, t.index, true);
	upscale_texture(&dm, t.index, true);
	d.clut_count = dm.clut_count = 1;
	memcpy(d.clut, up_clut, sizeof up_clut);
	memcpy(dm.clut, up_clut, sizeof up_clut);
	d.scene = BUST_SCENE_DANCER;
	u32 const dancer = bust_gfx_upload_texture(hw, &d);
	int const most[2] = { BUST_UPSCALE_DANCERS, 2 };
	for (int k = 0; k < 2; k++) {
		bust_gfx_set_upscale_dancers(hw, most[k]);
		upscale_draw(hw, dancer, 1, 0);
		bust_gfx_upscale_finish(hw);
		u8 *const plane = bust_upscale_plane(&dm, BUST_UPSCALE_CONTOUR, most[k]);
		up_plane = plane; up_s = most[k];
		upscale_draw(hw, dancer, 1, 0);
		int far = 0;
		int const off = up_compare(hw, filters ? BUST_UPSCALE_FILTER_CONTOUR : BUST_UPSCALE_FILTER_NONE, &far);
		printf("  %s, a dancer's texture at 4X, %dX at most: %d pixels differ (by up to %d)\n", what, most[k], off, far);
		CHECK(off == 0, "%s: a dancer's texture at 4X, %dX at most: %d pixels differ from CONTOUR's plane at %dX, by up to %d", what, most[k], off, most[k], far);
		bust_free(plane);
		/* a block written into it (a face swapped in): the plane is scaled again off the thread, from the sheet as it is now */
		u8 block[9];
		for (int i = 0; i < 9; i++) {
			block[i] = (u8)(1 + (i + k) % 4);
		}
		CHECK(bust_gfx_texture_write_block(hw, dancer, 6, 2, block, 3, 3, 3), "%s: a block written into a dancer's texture", what);
		for (int y = 0; y < 3; y++) {
			memcpy(dm.index + (2 + y) * UP_W + 6, block + y * 3, 3);
		}
		CHECK(bust_gfx_upscale_busy(hw), "%s: a block written into a dancer's texture wants no plane", what);
		upscale_draw(hw, dancer, 1, 0);
		bust_gfx_upscale_finish(hw);
		CHECK(!bust_gfx_upscale_busy(hw), "%s: a dancer's texture is still busy after the finish", what);
		u8 *const now = bust_upscale_plane(&dm, BUST_UPSCALE_CONTOUR, most[k]);
		up_plane = now;
		upscale_draw(hw, dancer, 1, 0);
		int const off2 = up_compare(hw, filters ? BUST_UPSCALE_FILTER_CONTOUR : BUST_UPSCALE_FILTER_NONE, &far);
		printf("  %s, a dancer's texture at 4X, %dX at most, a block written: %d pixels differ (by up to %d)\n", what, most[k], off2, far);
		CHECK(off2 == 0, "%s: a dancer's texture after a block: %d pixels differ from CONTOUR's plane of it, by up to %d", what, off2, far);
		bust_free(now);
	}
	bust_gfx_set_upscale_dancers(hw, BUST_UPSCALE_DANCERS);
	bust_texture_free(&dm);
	bust_texture_free(&t);
	bust_gfx_set_upscale(hw, 1);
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
