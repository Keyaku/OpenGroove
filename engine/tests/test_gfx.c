/* test_gfx.c — self-tests for the PS1-style software renderer. */
#include <stdio.h>
#include <string.h>

#include "../src/format/formats.h"
#include "../src/gfx/gfx.h"

static int failures;

#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

/* The framebuffer is 0xAARRGGBB; the tests look at the colour part. */
static u32 px(bust_renderer *const r, int x, int y)
{
	return bust_gfx_pixels(r)[(size_t)y * BUST_GFX_WIDTH + (size_t)x] & 0x00ffffffu;
}

/* 5-bit RGB555 -> 8-bit by bit replication, as the renderer does. */
static u32 exp5(u32 v) { v &= 0x1f; return (v << 3) | (v >> 2); }

#define RED   (exp5(31) << 16)
#define GREEN (exp5(31) << 8)
#define BLUE  (exp5(31))

/* The back-face test against the shoelace summed in doubles, which is what it must come to on every polygon: corners on
 * the grid of sixteenths and off it, both windings, three and four corners, and the faces its single-precision sum cannot
 * decide (corners in a line, one of them a float's step off the line, two corners at one place). */
static u32 lcg_state = 0x2545f491u;
static u32 lcg(void)
{
	lcg_state = lcg_state * 1664525u + 1013904223u;
	return lcg_state >> 8;
}

static bool back_face_in_doubles(bust_poly const *const p)
{
	f64 area = 0;
	for (int i = 0; i < p->nverts; i++) {
		int const j = i + 1 < p->nverts ? i + 1 : 0;
		area += (f64)p->x[i] * p->y[j] - (f64)p->x[j] * p->y[i];
	}
	return p->cull_cw ? area <= 0 : area >= 0;
}

static void test_back_face(void)
{
	bust_renderer *const r = bust_gfx_create(512, 240);
	long wrong = 0, culled = 0;
	enum { POLYS = 400000 };
	for (int k = 0; k < POLYS; k++) {
		bust_poly p;
		memset(&p, 0, sizeof p);
		p.nverts = 3 + (int)(lcg() & 1);
		p.cull_cw = (lcg() & 1) != 0;
		int const kind = k % 4;
		f32 const scale = kind == 1 ? 1.0f / 16.0f : 1.0f / 4096.0f;
		for (int i = 0; i < p.nverts; i++) {
			p.x[i] = (f32)((int)(lcg() % (kind == 1 ? 32768u : 8388608u)) - (kind == 1 ? 16384 : 4194304)) * scale;
			p.y[i] = (f32)((int)(lcg() % (kind == 1 ? 32768u : 8388608u)) - (kind == 1 ? 16384 : 4194304)) * scale;
		}
		if (kind >= 2) {
			/* every corner on the line through the first two, then one of them moved by 0 to 2 steps of its float */
			for (int i = 2; i < p.nverts; i++) {
				f32 const t = (f32)(lcg() % 4096u) / 1024.0f - 1.0f;
				p.x[i] = p.x[0] + (p.x[1] - p.x[0]) * t;
				p.y[i] = p.y[0] + (p.y[1] - p.y[0]) * t;
			}
			if (kind == 3 && (lcg() & 3) == 0) {
				p.x[1] = p.x[0]; p.y[1] = p.y[0];
			}
			int const which = (int)(lcg() % (u32)p.nverts);
			int const steps = (int)(lcg() % 5u) - 2;
			u32 bits;
			memcpy(&bits, &p.y[which], sizeof bits);
			bits += (u32)steps;
			memcpy(&p.y[which], &bits, sizeof bits);
		}
		bool const got = bust_gfx_culled(r, &p), want = back_face_in_doubles(&p);
		wrong += got != want;
		culled += got;
	}
	CHECK(wrong == 0, "back-face test: %ld of %d polygons decided otherwise than the doubles' shoelace", wrong, (int)POLYS);
	CHECK(culled > POLYS / 4 && culled < POLYS * 3 / 4, "back-face test: %ld of %d culled", culled, (int)POLYS);
	bust_poly p;
	memset(&p, 0, sizeof p);
	p.nverts = 3;
	p.x[1] = 4.0f; p.y[2] = 4.0f;   /* (0,0) (4,0) (0,4): a positive area */
	CHECK(bust_gfx_culled(r, &p), "a positive area is dropped without cull_cw");
	p.double_sided = true;
	CHECK(!bust_gfx_culled(r, &p), "a double-sided polygon is never culled");
	p.double_sided = false;
	p.cull_cw = true;
	CHECK(!bust_gfx_culled(r, &p), "cull_cw keeps a positive area");
	p.x[1] = 0.0f; p.y[2] = 0.0f;   /* three corners at one place: no area, dropped under either winding */
	CHECK(bust_gfx_culled(r, &p), "no area is dropped with cull_cw");
	p.cull_cw = false;
	CHECK(bust_gfx_culled(r, &p), "no area is dropped without cull_cw");
	bust_gfx_destroy(r);
}

/* ── A synthetic 4bpp TIM ────────────────────────────────────────────────────
 *
 * 4x4 texels, one 16-colour CLUT row:
 *   index 0 = 0x0000 (the canonical transparent texel: RGB 0, STP 0)
 *   index 1 = red   (RGB555 0x001f)
 *   index 2 = green (RGB555 0x03e0)
 *   index 3 = blue  (RGB555 0x7c00)
 *
 * TIM layout (see formats.c): u32 0x10, u32 flags, [CLUT block], image block.
 * A block is {u32 size, u8 pad[4], u16 w, u16 h, payload}; the size field
 * covers the header and the payload.
 */
static u8 tim4bpp[8 + 12 + 16 * 2 + 12 + 4 * 2];

static void build_tim4bpp(void)
{
	u32 *const hdr = (u32 *)tim4bpp;
	hdr[0] = 0x10;
	hdr[1] = 8;                 /* has_clut, pmode = 0 (4bpp) */
	u8 *p = tim4bpp + 8;
	/* CLUT block: 16 colours, 1 row. */
	p[0] = 12 + 16 * 2;         /* block size */
	p[8] = 16; p[9] = 0;        /* clut_w = 16 */
	p[10] = 1; p[11] = 0;       /* clut_h = 1 */
	p += 12;
	p[0] = 0; p[1] = 0;         /* entry 0: transparent */
	p[2] = 0x1f; p[3] = 0;      /* entry 1: red */
	p[4] = 0xe0; p[5] = 0x03;   /* entry 2: green (0x03e0) */
	p[6] = 0x00; p[7] = 0x7c;   /* entry 3: blue  (0x7c00) */
	for (int i = 4; i < 16; i++) {
		p[i * 2] = 0x1f; p[i * 2 + 1] = 0;
	}
	p += 16 * 2;
	/* Image block: 4x4 texels, 1 word per row. */
	p[0] = 12 + 4 * 2;          /* block size */
	p[8] = 1; p[9] = 0;         /* image_w = 1 word */
	p[10] = 4; p[11] = 0;       /* image_h = 4 rows */
	p += 12;
	/* Row 0: texels 0,1,2,3 -> word 0x3210 (nibble order is low first). */
	p[0] = 0x10; p[1] = 0x32;
	/* Rows 1..3: all index 1 (red). */
	for (int y = 1; y < 4; y++) {
		p[y * 2] = 0xff; p[y * 2 + 1] = 0xff;
	}
}

/* A quad in the GTE's screen space (0-based, 512x240) spanning screen pixels
 * (256,120)..(272,136), textured with the 4x4 texture so each texel covers
 * 4x4 pixels. */
static void make_quad(bust_poly *p, u32 const tex)
{
	memset(p, 0, sizeof(*p));
	p->nverts = 4;
	p->x[0] = 256; p->y[0] = 120;
	p->x[1] = 272; p->y[1] = 120;
	p->x[2] = 272; p->y[2] = 136;
	p->x[3] = 256; p->y[3] = 136;
	for (int k = 0; k < 4; k++) {
		p->u[k] = (s16)(k == 1 || k == 2 ? 4 : 0);
		p->v[k] = (s16)(k >= 2 ? 4 : 0);
		p->r[k] = 128; p->g[k] = 128; p->b[k] = 128;   /* neutral modulation */
		p->depth[k] = 1000;   /* a fixed distance */
	}
	p->texture = tex;
	p->clut_row = 0;
	p->blend = BUST_BLEND_OPAQUE;
	p->double_sided = true;
}

/* ── 1. Textured quad ─────────────────────────────────────────────────────── */

static void test_textured_quad(void)
{
	printf("test: textured quad\n");
	build_tim4bpp();
	bust_renderer *const r = bust_gfx_create(512, 240);
	CHECK(r != NULL, "renderer create");
	if (!r) {
		return;
	}

	u32 const tex = bust_gfx_upload_tim(r, tim4bpp, sizeof(tim4bpp));
	CHECK(tex != 0, "tim upload");
	bust_texture const *const t = bust_gfx_texture(r, tex);
	CHECK(t != NULL, "texture lookup");
	if (t) {
		CHECK(t->w == 4 && t->h == 4, "texture size %ux%u", t->w, t->h);
		CHECK(!t->direct, "4bpp texture is indexed");
		CHECK(t->clut_count == 1, "clut_count %u", t->clut_count);
		CHECK(t->index != NULL, "index plane");
		CHECK(t->rgba == NULL, "indexed texture has no rgba plane");
	}

	bust_gfx_begin(r, 0xff000000u);
	bust_poly p;
	make_quad(&p, tex);
	bust_gfx_submit(r, &p);
	bust_gfx_end(r);

	/* The affine mapping puts texel (tx,ty) at screen pixels
	 * (160 + tx*4, 120 + ty*4), so the four texels of the top row are
	 * transparent, red, green and blue. */
	for (int ty = 0; ty < 4; ty++) {
		for (int tx = 0; tx < 4; tx++) {
			u32 want;
			if (ty == 0) {
				want = (tx == 0) ? 0x000000u : (tx == 1 ? RED : (tx == 2 ? GREEN : BLUE));
			} else {
				want = RED;
			}
			for (int dy = 0; dy < 4; dy++) {
				for (int dx = 0; dx < 4; dx++) {
					int const sx = 256 + tx * 4 + dx;
					int const sy = 120 + ty * 4 + dy;
					u32 got = px(r, sx, sy);
					CHECK(got == want, "texel (%d,%d) pixel (%d,%d): got %06x want %06x",
						tx, ty, sx, sy, got, want);
				}
			}
		}
	}

	/* Nothing outside the quad was touched. */
	CHECK(px(r, 255, 120) == 0x000000u, "left of quad untouched");
	CHECK(px(r, 272, 120) == 0x000000u, "right of quad untouched");
	CHECK(px(r, 256, 119) == 0x000000u, "above quad untouched");
	CHECK(px(r, 256, 136) == 0x000000u, "below quad untouched");

	bust_gfx_destroy(r);
}

/* ── 2. Painter's algorithm ───────────────────────────────────────────────── */

/* Two overlapping quads at different depths: the nearer one must win. */
static void test_depth_order(void)
{
	printf("test: depth ordering (painter's algorithm)\n");
	bust_renderer *r = bust_gfx_create(512, 240);
	if (!r) {
		return;
	}

	bust_poly a, b;
	memset(&a, 0, sizeof(a));
	memset(&b, 0, sizeof(b));
	for (int i = 0; i < 2; i++) {
		bust_poly *q = i == 0 ? &a : &b;
		q->nverts = 4;
		q->x[0] = 216; q->y[0] = 80;
		q->x[1] = 296; q->y[1] = 80;
		q->x[2] = 296; q->y[2] = 160;
		q->x[3] = 216; q->y[3] = 160;
		q->double_sided = true;
		q->blend = BUST_BLEND_OPAQUE;
	}
	for (int k = 0; k < 4; k++) {
		a.r[k] = 0; a.g[k] = 0; a.b[k] = 255;      /* blue */
		a.depth[k] = 4000;                         /* far  */
		b.r[k] = 255; b.g[k] = 0; b.b[k] = 0;      /* red  */
		b.depth[k] = 1000;                         /* near */
	}

	/* Submit the near one first to prove the sort, not the order, decides. */
	bust_gfx_begin(r, 0xff000000u);
	bust_gfx_submit(r, &b);
	bust_gfx_submit(r, &a);
	bust_gfx_end(r);
	CHECK(px(r, 256, 120) == RED, "nearer quad wins, got %06x", px(r, 256, 120));

	/* The reverse submission order gives the same result. */
	bust_gfx_begin(r, 0xff000000u);
	bust_gfx_submit(r, &a);
	bust_gfx_submit(r, &b);
	bust_gfx_end(r);
	CHECK(px(r, 256, 120) == RED, "nearer quad wins (reversed), got %06x",
		px(r, 256, 120));

	/* Swap the depths: the blue quad is now the nearer one and must win. */
	for (int k = 0; k < 4; k++) {
		a.depth[k] = 1000; b.depth[k] = 4000;
	}
	bust_gfx_begin(r, 0xff000000u);
	bust_gfx_submit(r, &a);
	bust_gfx_submit(r, &b);
	bust_gfx_end(r);
	CHECK(px(r, 256, 120) == BLUE, "swapped depths, blue wins, got %06x",
		px(r, 256, 120));

	/* Only the overlap is contested: a pixel covered by the far quad alone
	 * keeps the far quad's colour. */
	bust_gfx_begin(r, 0xff000000u);
	bust_gfx_submit(r, &a);
	bust_gfx_submit(r, &b);
	bust_gfx_end(r);
	CHECK(px(r, 256, 120) == BLUE, "overlap goes to the near quad");

	bust_gfx_destroy(r);
}

/* Thousands of quads in one frame, a few dozen over each cell of a grid: every cell shows its nearest quad, the last
 * submitted of those at one depth. The depths of each round reach the sort's key in another way: all equal (no digit
 * differs), two values, whole numbers over the 16-bit range, fractions (every digit). */
static void test_sort_many(void)
{
	printf("test: the sort over a frame's thousands of polygons\n");
	enum { CW = 32, CH = 30, COLS = 512 / CW, ROWS = 240 / CH, CELLS = COLS * ROWS, PER = 24, N = CELLS * PER };
	bust_renderer *r = bust_gfx_create(512, 240);
	if (!r) {
		return;
	}
	static u8 const chan[7][3] = { { 255, 0, 0 }, { 0, 255, 0 }, { 0, 0, 255 }, { 255, 255, 0 }, { 255, 0, 255 }, { 0, 255, 255 }, { 255, 255, 255 } };
	u32 seed = 12345;
	for (int round = 0; round < 4; round++) {
		static f32 best[CELLS];
		static int win[CELLS];
		for (int c = 0; c < CELLS; c++) {
			best[c] = 1e30f; win[c] = -1;
		}
		bust_gfx_begin(r, 0xff000000u);
		for (int i = 0; i < N; i++) {
			seed = seed * 1664525u + 1013904223u;
			int const cell = (int)((seed >> 8) % CELLS), col = (int)((seed >> 20) % 7);
			seed = seed * 1664525u + 1013904223u;
			u32 const rnd = seed >> 8;
			bust_poly q;
			memset(&q, 0, sizeof q);
			q.nverts = 4;
			f32 const x = (f32)(cell % COLS * CW), y = (f32)(cell / COLS * CH);
			q.x[0] = x; q.y[0] = y; q.x[1] = x + CW; q.y[1] = y; q.x[2] = x + CW; q.y[2] = y + CH; q.x[3] = x; q.y[3] = y + CH;
			q.double_sided = true;
			q.blend = BUST_BLEND_OPAQUE;
			f32 depth = 1000.0f;
			if (round == 1) {
				depth = 1000.0f + (f32)(rnd & 1);
			}
			if (round == 2) {
				depth = (f32)(rnd & 0xffff);
			}
			if (round == 3) {
				depth = (f32)(rnd % 9000) / 7.0f; q.sort_set = true; q.sort_depth = depth;
			}
			for (int k = 0; k < 4; k++) {
				q.r[k] = chan[col][0]; q.g[k] = chan[col][1]; q.b[k] = chan[col][2]; q.depth[k] = (s32)depth;
			}
			if (depth <= best[cell]) {
				best[cell] = depth; win[cell] = col;
			}
			bust_gfx_submit(r, &q);
		}
		bust_gfx_end(r);
		int wrong = 0;
		for (int c = 0; c < CELLS; c++) {
			if (win[c] < 0) {
				continue;
			}
			u32 const want = (u32)chan[win[c]][0] << 16 | (u32)chan[win[c]][1] << 8 | chan[win[c]][2];
			if (px(r, c % COLS * CW + CW / 2, c / COLS * CH + CH / 2) != want) {
				wrong++;
			}
		}
		CHECK(wrong == 0, "round %d: %d of %d cells do not show their nearest quad", round, wrong, (int)CELLS);
	}
	bust_gfx_destroy(r);
}

/* ── 3. Additive blending ─────────────────────────────────────────────────── */

static void test_additive(void)
{
	printf("test: additive blending\n");
	bust_renderer *r = bust_gfx_create(512, 240);
	if (!r) {
		return;
	}

	/* Background: mid grey (0x80). */
	bust_gfx_begin(r, 0xff000000u);
	bust_gfx_draw_rect(r, 0, 0, BUST_GFX_WIDTH, BUST_GFX_HEIGHT, 0xff808080u);

	build_tim4bpp();
	u32 const tex = bust_gfx_upload_tim(r, tim4bpp, sizeof(tim4bpp));

	bust_poly p;
	make_quad(&p, tex);
	p.blend = BUST_BLEND_ADDITIVE;
	bust_gfx_submit(r, &p);
	bust_gfx_end(r);

	/* This red has STP clear, so it is written opaque; test_stp covers the blend. */
	u32 got = px(r, 261, 121);
	CHECK(got == 0xff0000u, "additive red (STP clear: opaque), got %06x", got);

	/* A fully transparent texel must leave the background alone even
	 * when the blend mode is additive. */
	got = px(r, 161, 121);
	CHECK(got == 0x808080u, "additive transparent texel, got %06x", got);

	bust_gfx_destroy(r);
}

/* ── 4. Untextured Gouraud and the UI rect ────────────────────────────────── */

static void test_gouraud_and_rect(void)
{
	printf("test: untextured gouraud + draw_rect\n");
	bust_renderer *r = bust_gfx_create(512, 240);
	if (!r) {
		return;
	}
	bust_gfx_begin(r, 0xff000000u);

	bust_gfx_draw_rect(r, 10, 20, 30, 40, 0xff00ff00u);
	CHECK(px(r, 15, 25) == 0x0000ff00u, "rect colour");
	CHECK(px(r, 9, 25) == 0x000000u, "left of rect");
	CHECK(px(r, 40, 25) == 0x000000u, "right of rect");
	CHECK(px(r, 15, 19) == 0x000000u, "above rect");
	CHECK(px(r, 15, 60) == 0x000000u, "below rect");

	/* Untextured triangle: a flat vertex colour must reach the framebuffer
	 * unchanged. */
	bust_poly p;
	memset(&p, 0, sizeof(p));
	p.nverts = 3;
	p.x[0] = 236; p.y[0] = 100;
	p.x[1] = 276; p.y[1] = 100;
	p.x[2] = 256; p.y[2] = 140;
	for (int k = 0; k < 3; k++) {
		p.r[k] = 10; p.g[k] = 20; p.b[k] = 30;
		p.depth[k] = 1000;
	}
	p.double_sided = true;
	bust_gfx_submit(r, &p);
	bust_gfx_end(r);
	CHECK(px(r, 256, 120) == 0x000a141eu, "flat gouraud, got %06x", px(r, 256, 120));

	bust_gfx_destroy(r);
}

/* A level quad cut to a column band exactly (a style's sliding strip), the band gone at the next frame. */
static void test_clip_x(void)
{
	printf("test: the columns' clip\n");
	bust_renderer *r = bust_gfx_create(512, 240);
	if (!r) {
		return;
	}
	bust_gfx_begin(r, 0xff000000u);
	bust_gfx_set_clip_x(r, 100, 150);
	bust_poly q;
	bust_poly_quad(&q, 80.0f, 20.0f, 200.0f, 60.0f);
	bust_poly_flat(&q, 0xff, 0x00, 0x00, 0);
	bust_gfx_submit(r, &q);
	bust_gfx_end(r);
	CHECK(px(r, 99, 40) == 0 && px(r, 100, 40) == 0xff0000u && px(r, 149, 40) == 0xff0000u && px(r, 150, 40) == 0,
		"cut to x 100..150 (%06x %06x %06x %06x)", px(r, 99, 40), px(r, 100, 40), px(r, 149, 40), px(r, 150, 40));
	bust_gfx_begin(r, 0xff000000u);
	bust_gfx_submit(r, &q);
	bust_gfx_end(r);
	CHECK(px(r, 90, 40) == 0xff0000u && px(r, 190, 40) == 0xff0000u, "the next frame has no clip");
	bust_gfx_destroy(r);
}

/* ── 5. The Z-buffer mode ─────────────────────────────────────────────────── */

/* The Z buffer resolves the depth per pixel, so the primitive order does not
 * matter. The painter's algorithm needs the order; the Z buffer does not. */
static void test_zbuffer(void)
{
	printf("test: the Z buffer resolves the depth per pixel\n");
	bust_renderer *r = bust_gfx_create(512, 240);
	if (!r) {
		return;
	}
	bust_gfx_set_depth_mode(r, BUST_DEPTH_BUFFER);

	bust_poly a, b;
	memset(&a, 0, sizeof(a));
	memset(&b, 0, sizeof(b));
	for (int i = 0; i < 2; i++) {
		bust_poly *q = i == 0 ? &a : &b;
		q->nverts = 4;
		q->x[0] = 216; q->y[0] = 80;
		q->x[1] = 296; q->y[1] = 80;
		q->x[2] = 296; q->y[2] = 160;
		q->x[3] = 216; q->y[3] = 160;
		q->double_sided = true;
		q->blend = BUST_BLEND_OPAQUE;
	}
	for (int k = 0; k < 4; k++) {
		a.r[k] = 0; a.g[k] = 0; a.b[k] = 255;      /* blue */
		a.depth[k] = 4000;                          /* far  */
		b.r[k] = 255; b.g[k] = 0; b.b[k] = 0;      /* red  */
		b.depth[k] = 1000;                          /* near */
	}

	/* The far one is submitted first; the Z buffer must still let the near
	 * one win. */
	bust_gfx_begin(r, 0xff000000u);
	bust_gfx_submit(r, &a);
	bust_gfx_submit(r, &b);
	bust_gfx_end(r);
	CHECK(px(r, 256, 120) == RED, "the Z buffer keeps the near fragment, got %06x",
		px(r, 256, 120));

	/* And the other way round. */
	bust_gfx_begin(r, 0xff000000u);
	bust_gfx_submit(r, &b);
	bust_gfx_submit(r, &a);
	bust_gfx_end(r);
	CHECK(px(r, 256, 120) == RED, "the Z buffer is order-independent, got %06x",
		px(r, 256, 120));

	bust_gfx_destroy(r);
}

/* ── 6. The console's colour ──────────────────────────────────────────────── */

static void test_ps1_colour(void)
{
	printf("test: 15-bit colour and the dither\n");
	bust_renderer *r = bust_gfx_create(512, 240);
	CHECK(r != NULL, "renderer create");
	if (!r) {
		return;
	}
	CHECK(!bust_gfx_ps1_colour(r), "the colour mode is off by default");
	bust_gfx_set_ps1_colour(r, true);
	CHECK(bust_gfx_ps1_colour(r), "the colour mode switches on");

	/* A flat untextured quad (200, 100, 50): not dithered, so every pixel is
	 * the 5-bit level of each channel, expanded: 200>>3 = 25, 100>>3 = 12,
	 * 50>>3 = 6. */
	bust_poly flat;
	memset(&flat, 0, sizeof(flat));
	flat.nverts = 4;
	s16 const xs[4] = { 16, 48, 48, 16 }, ys[4] = { 16, 16, 48, 48 };
	for (int k = 0; k < 4; k++) {
		flat.x[k] = xs[k]; flat.y[k] = ys[k];
		flat.r[k] = 200; flat.g[k] = 100; flat.b[k] = 50;
		flat.depth[k] = 100;
	}
	flat.double_sided = true;
	/* A shaded one: the red channel ramps, so the dither shows. */
	bust_poly ramp = flat;
	for (int k = 0; k < 4; k++) {
		ramp.x[k] = (s16)(xs[k] + 64); ramp.r[k] = (u8)(k == 1 || k == 2 ? 200 : 100);
	}

	bust_gfx_begin(r, 0xff000000u);
	bust_gfx_submit(r, &flat);
	bust_gfx_submit(r, &ramp);
	bust_gfx_end(r);

	u32 const want_flat = (exp5(25) << 16) | (exp5(12) << 8) | exp5(6);
	int flat_bad = 0;
	for (int y = 20; y < 44; y++) {
		for (int x = 20; x < 44; x++) {
			if (px(r, x, y) != want_flat) {
				flat_bad++;
			}
		}
	}
	CHECK(flat_bad == 0, "a flat fill is the 5-bit level, undithered (%d pixels differ)", flat_bad);

	/* The ramp: every channel is on a 5-bit level, and over a flat 4x4 block
	 * of one source value the dither gives more than one level. */
	int off_level = 0;
	for (int y = 20; y < 44; y++) {
		for (int x = 84; x < 108; x++) {
			u32 c = px(r, x, y);
			for (int sh = 0; sh <= 16; sh += 8) {
				u32 const v = (c >> sh) & 0xff;
				if (v != exp5(v >> 3)) {
					off_level++;
				}
			}
		}
	}
	CHECK(off_level == 0, "a shaded fill is on 5-bit levels (%d channels are not)", off_level);

	/* A uniform shaded value 126: the 5-bit cut between levels 15 (123) and 16
	 * (132) is at 128, and the dither offsets -4..+3 put 126 on both sides of
	 * it, so both levels appear within a 4x4 block. */
	bust_poly mid = ramp;
	for (int k = 0; k < 4; k++) {
		mid.x[k] = (s16)(xs[k] + 160);
		mid.r[k] = 126; mid.g[k] = 126; mid.b[k] = 126;
	}
	mid.texture = 0;
	mid.g[1] = 127;   /* not flat, so it is shaded and dithered */
	bust_gfx_begin(r, 0xff000000u);
	bust_gfx_submit(r, &mid);
	bust_gfx_end(r);
	int lo = 0, hi = 0;
	for (int y = 24; y < 28; y++) {
		for (int x = 180; x < 184; x++) {
			u32 const red = (px(r, x, y) >> 16) & 0xff;
			if (red == exp5(15)) {
				lo++;
			} else if (red == exp5(16)) {
				hi++;
			}
		}
	}
	CHECK(lo > 0 && hi > 0, "the dither splits a 4x4 block across two levels (%d low, %d high)", lo, hi);

	/* The dither off (a setting of its own): the same fill is cut to one level, still on 5-bit levels. */
	bust_gfx_set_dither(r, false);
	bust_gfx_begin(r, 0xff000000u);
	bust_gfx_submit(r, &mid);
	bust_gfx_end(r);
	lo = hi = 0;
	int other = 0;
	for (int y = 24; y < 28; y++) {
		for (int x = 180; x < 184; x++) {
			u32 const red = (px(r, x, y) >> 16) & 0xff;
			if (red == exp5(15)) {
				lo++;
			} else if (red == exp5(16)) {
				hi++;
			} else {
				other++;
			}
		}
	}
	CHECK(other == 0 && (lo == 0 || hi == 0), "no dither: one level over the block (%d low, %d high, %d other)", lo, hi, other);
	bust_gfx_set_dither(r, true);

	/* The fill rectangle is quantised too. */
	bust_gfx_begin(r, 0xff000000u);
	bust_gfx_end(r);
	bust_gfx_draw_rect(r, 0, 0, 4, 4, 0x00c86432u);
	CHECK(px(r, 1, 1) == want_flat, "draw_rect is the 5-bit level, got %06x", px(r, 1, 1));

	/* Off again: the colours are left alone. */
	bust_gfx_set_ps1_colour(r, false);
	bust_gfx_begin(r, 0xff000000u);
	bust_gfx_submit(r, &flat);
	bust_gfx_end(r);
	CHECK(px(r, 30, 30) == 0xc86432u, "off: the flat fill is untouched, got %06x", px(r, 30, 30));

	bust_gfx_destroy(r);
}

/* ── 7. Perspective-correct texturing ──────────────────────────────────────── */

/* A 4x64 4bpp texture whose index is 1 + row / 16: four bands of 16 rows, in
 * four different palette colours. (This engine's TIM reading: flags 0x8 is a
 * CLUT with 4-bit pixels, four per 16-bit word.) */
static u8 tim_bands[8 + 12 + 16 * 2 + 12 + 1 * 64 * 2];

static void build_tim_bands(void)
{
	memset(tim_bands, 0, sizeof(tim_bands));
	tim_bands[0] = 0x10;
	tim_bands[4] = 8;       /* has_clut, 4bpp */
	u8 *p = tim_bands + 8;
	p[0] = (u8)(12 + 16 * 2);
	p[8] = 16; p[9] = 0;    /* clut_w = 16 */
	p[10] = 1; p[11] = 0;   /* clut_h = 1 */
	p += 12;
	static u16 const colours[5] = { 0, 0x001f, 0x03e0, 0x7c00, 0x7fe0 };
	for (int i = 0; i < 5; i++) {
		p[i * 2] = (u8)(colours[i] & 0xff); p[i * 2 + 1] = (u8)(colours[i] >> 8);
	}
	p += 16 * 2;
	p[0] = (u8)(12 + 64 * 2);
	p[8] = 1; p[9] = 0;     /* image_w = 1 word = 4 texels */
	p[10] = 64; p[11] = 0;  /* image_h = 64 rows */
	p += 12;
	for (int y = 0; y < 64; y++) {
		u16 k = (u16)(1 + y / 16);
		u16 const word = (u16)(k | (k << 4) | (k << 8) | (k << 12));
		p[y * 2] = (u8)(word & 0xff);
		p[y * 2 + 1] = (u8)(word >> 8);
	}
}

static void test_perspective(void)
{
	printf("test: perspective-correct texturing\n");
	build_tim_bands();
	bust_renderer *r = bust_gfx_create(512, 240);
	u32 const tex = bust_gfx_upload_tim(r, tim_bands, sizeof(tim_bands));
	CHECK(tex != 0, "the bands texture uploads");

	/* A vertical strip from y 20 to y 120. The top is at distance 100 and the
	 * bottom at 300, with v running 0 to 64 in the texture. At the screen's
	 * midpoint (y 70) the mapping is affine v = 32 (band 3, the blue one),
	 * but perspective-correct it is
	 *   (0/100 + 64/300) / 2  /  (1/100 + 1/300) / 2  =  16
	 * which is the start of band 2 (green). */
	bust_poly p;
	memset(&p, 0, sizeof(p));
	p.nverts = 4;
	f32 const xs[4] = { 100, 140, 140, 100 }, ys[4] = { 20, 20, 120, 120 };
	f32 const vs[4] = { 0, 0, 64, 64 }, zs[4] = { 100, 100, 300, 300 };
	for (int k = 0; k < 4; k++) {
		p.x[k] = xs[k]; p.y[k] = ys[k];
		p.u[k] = (k == 1 || k == 2) ? 3.9f : 0.0f;
		p.v[k] = vs[k];
		p.vz[k] = 0;
		p.r[k] = p.g[k] = p.b[k] = 128;
		p.depth[k] = 100;
	}
	p.texture = tex;
	p.double_sided = true;

	bust_gfx_begin(r, 0xff000000u);
	bust_gfx_submit(r, &p);
	bust_gfx_end(r);
	u32 const affine = px(r, 120, 70);
	CHECK(affine == BLUE, "affine: the midpoint is band 3 (blue), got %06x", affine);

	for (int k = 0; k < 4; k++) {
		p.vz[k] = zs[k];
	}
	bust_gfx_begin(r, 0xff000000u);
	bust_gfx_submit(r, &p);
	bust_gfx_end(r);
	u32 const persp = px(r, 120, 70);
	CHECK(persp == GREEN, "perspective: the midpoint is band 2 (green), got %06x", persp);
	/* The nearer end covers less of the texture: a quarter of the way down
	 * the top is still band 1 (red) where affine would already be band 2. */
	CHECK(px(r, 120, 40) == RED, "perspective: near the top it is still band 1, got %06x", px(r, 120, 40));

	/* With every distance equal the perspective mapping is the affine one. */
	for (int k = 0; k < 4; k++) {
		p.vz[k] = 250;
	}
	bust_gfx_begin(r, 0xff000000u);
	bust_gfx_submit(r, &p);
	bust_gfx_end(r);
	CHECK(px(r, 120, 70) == affine, "equal distances give the affine mapping");
	bust_gfx_destroy(r);
}

/* The palette-row and texel-block updates the stage animation uses. */
static void test_texture_updates(void)
{
	printf("test: palette rows and texel blocks\n");
	bust_renderer *r = bust_gfx_create(64, 64);
	bust_texture t;
	memset(&t, 0, sizeof(t));
	t.w = 8; t.h = 4;
	t.index = bust_calloc(32, 1);
	t.clut_count = 2;
	t.clut = bust_calloc(512, sizeof(u16));
	for (int y = 0; y < 4; y++) {
		for (int x = 0; x < 8; x++) {
			t.index[y * 8 + x] = (u8)(y * 8 + x);
		}
	}
	u32 const id = bust_gfx_upload_texture(r, &t);
	CHECK(id != 0, "uploaded");
	u16 const row[4] = { 0x1111, 0x2222, 0x3333, 0x4444 };
	CHECK(bust_gfx_texture_set_clut_row(r, id, 1, row, 4), "a palette row is set");
	bust_texture const *u = bust_gfx_texture(r, id);
	CHECK(u->clut[256] == 0x1111 && u->clut[259] == 0x4444 && u->clut[0] == 0, "row 1 changed, row 0 not");
	CHECK(!bust_gfx_texture_set_clut_row(r, id, 2, row, 4), "a row past the end is refused");
	CHECK(bust_gfx_texture_copy_block(r, id, 0, 0, 4, 2, 4, 2), "a block is copied");
	u = bust_gfx_texture(r, id);
	CHECK(u->index[2 * 8 + 4] == 0 && u->index[2 * 8 + 7] == 3 && u->index[3 * 8 + 4] == 8 && u->index[3 * 8 + 7] == 11, "the block lands at (4, 2)");
	CHECK(!bust_gfx_texture_copy_block(r, id, 6, 0, 0, 0, 4, 2), "a block past the edge is refused");
	/* overlapping rects behave as memmove */
	CHECK(bust_gfx_texture_copy_block(r, id, 0, 0, 1, 0, 4, 1), "an overlapping copy");
	u = bust_gfx_texture(r, id);
	CHECK(u->index[1] == 0 && u->index[2] == 1 && u->index[4] == 3, "overlap copied through a buffer");
	bust_gfx_destroy(r);
}

/* ── 5. Per-texel semi-transparency (the STP bit) ─────────────────────────── */

/* A 4x4 texture whose column x holds palette index x: 0 = 0x0000 (transparent),
 * 1 = red STP clear, 2 = red STP set, 3 = 0x8000 (black, STP set: drawn). */
static u32 upload_stp_texture(bust_renderer *r)
{
	bust_texture t;
	memset(&t, 0, sizeof(t));
	t.w = 4; t.h = 4;
	t.index = bust_calloc(16, 1);
	t.clut_count = 1;
	t.clut = bust_calloc(256, sizeof(u16));
	for (int y = 0; y < 4; y++) {
		for (int x = 0; x < 4; x++) {
			t.index[y * 4 + x] = (u8)x;
		}
	}
	t.clut[1] = 0x001f;
	t.clut[2] = 0x801f;
	t.clut[3] = 0x8000;
	u32 const id = bust_gfx_upload_texture(r, &t);
	bust_free(t.index);
	bust_free(t.clut);
	return id;
}

static u32 slot_texture(bust_renderer *const r, u8 const texel)
{
	bust_texture t;
	memset(&t, 0, sizeof(t));
	t.w = 4; t.h = 4;
	t.index = bust_alloc(16);
	memset(t.index, texel, 16);
	t.clut_count = 1;
	t.clut = bust_calloc(256, sizeof(u16));
	return bust_gfx_upload_texture(r, &t);
}

/* A freed texture's slot is taken again, two frames after the free and not before; the textures made and freed in a
 * long run do not grow the renderer's tables. */
static void test_texture_slots(void)
{
	printf("test: a freed texture's slot is taken again\n");
	bust_renderer *r = bust_gfx_create(16, 16);
	u32 const keep = slot_texture(r, 1);
	u32 const gone = slot_texture(r, 2);
	bust_gfx_free_texture(r, gone);
	CHECK(bust_gfx_texture(r, gone) == NULL, "a freed texture reads as none");
	u32 const soon = slot_texture(r, 3);
	CHECK(soon != gone && soon != keep, "the slot is not taken in the frame of its free");
	for (int f = 0; f < 2; f++) {
		bust_gfx_begin(r, 0xff000000u);
		bust_gfx_end(r);
	}
	u32 const later = slot_texture(r, 4);
	CHECK(later == gone, "two frames later it is");
	bust_texture const *t = bust_gfx_texture(r, later);
	CHECK(t && t->index && t->index[0] == 4, "with the new texture's texels");
	t = bust_gfx_texture(r, keep);
	CHECK(t && t->index[0] == 1, "the kept texture is untouched");
	t = bust_gfx_texture(r, soon);
	CHECK(t && t->index[0] == 3, "and the one made meanwhile");
	u32 high = later > soon ? later : soon;
	for (int n = 0; n < 2000; n++) {   /* a movie's pictures: made, drawn, freed, a frame each */
		u32 const pic = slot_texture(r, 5);
		high = pic > high ? pic : high;
		bust_gfx_begin(r, 0xff000000u);
		bust_gfx_end(r);
		bust_gfx_free_texture(r, pic);
	}
	CHECK(high <= 8, "2000 textures made and freed stay within a few slots");
	bust_gfx_destroy(r);
}

static void test_stp(void)
{
	printf("test: per-texel semi-transparency\n");
	bust_renderer *r = bust_gfx_create(512, 240);
	if (!r) {
		return;
	}
	u32 const tex = upload_stp_texture(r);
	CHECK(tex != 0, "the STP texture uploads");

	static struct { bust_blend mode; u32 clear, set, black_set; } const cases[] = {
		{ BUST_BLEND_SUBTRACTIVE, 0xff0000u, 0x008080u, 0x808080u },
		{ BUST_BLEND_ADDITIVE,    0xff0000u, 0xff8080u, 0x808080u },
		{ BUST_BLEND_QUARTER,     0xff0000u, 0xbf8080u, 0x808080u },   /* B + F / 4: 0x80 + 0xff / 4 */
	};
	for (int c = 0; c < 3; c++) {
		bust_gfx_begin(r, 0xff000000u);
		bust_gfx_draw_rect(r, 0, 0, BUST_GFX_WIDTH, BUST_GFX_HEIGHT, 0xff808080u);
		bust_poly p;
		make_quad(&p, tex);
		p.blend = cases[c].mode;
		bust_gfx_submit(r, &p);
		bust_gfx_end(r);
		/* Texel columns cover 4 pixels each from x = 256. */
		u32 const g0 = px(r, 258, 121), g1 = px(r, 262, 121), g2 = px(r, 266, 121), g3 = px(r, 270, 121);
		CHECK(g0 == 0x808080u, "mode %d: the 0x0000 texel stays transparent, got %06x", (int)cases[c].mode, g0);
		CHECK(g1 == cases[c].clear, "mode %d: an STP-clear texel is opaque, got %06x", (int)cases[c].mode, g1);
		CHECK(g2 == cases[c].set, "mode %d: an STP-set texel blends, got %06x", (int)cases[c].mode, g2);
		CHECK(g3 == cases[c].black_set, "mode %d: black with STP set blends, got %06x", (int)cases[c].mode, g3);
	}

	/* An untextured semi-transparent quad blends everywhere. */
	bust_gfx_begin(r, 0xff000000u);
	bust_gfx_draw_rect(r, 0, 0, BUST_GFX_WIDTH, BUST_GFX_HEIGHT, 0xff808080u);
	bust_poly p;
	make_quad(&p, 0);
	for (int k = 0; k < 4; k++) {
		p.r[k] = 0x40; p.g[k] = 0x40; p.b[k] = 0x40;
	}
	p.blend = BUST_BLEND_SUBTRACTIVE;
	bust_gfx_submit(r, &p);
	bust_gfx_end(r);
	CHECK(px(r, 258, 121) == 0x404040u && px(r, 270, 130) == 0x404040u, "an untextured quad blends everywhere, got %06x", px(r, 258, 121));

	/* An opaque primitive draws the STP-set texel opaque. */
	bust_gfx_begin(r, 0xff000000u);
	bust_gfx_draw_rect(r, 0, 0, BUST_GFX_WIDTH, BUST_GFX_HEIGHT, 0xff808080u);
	make_quad(&p, tex);
	bust_gfx_submit(r, &p);
	bust_gfx_end(r);
	CHECK(px(r, 266, 121) == 0xff0000u, "an opaque quad draws STP-set opaque, got %06x", px(r, 266, 121));
	bust_gfx_destroy(r);
}

/* The mask bit: overlapping masked subtractive quads darken the overlap once. */
static void test_mask(void)
{
	printf("test: the mask bit\n");
	bust_renderer *r = bust_gfx_create(512, 240);
	if (!r) {
		return;
	}
	bust_gfx_begin(r, 0xff000000u);
	bust_gfx_draw_rect(r, 0, 0, BUST_GFX_WIDTH, BUST_GFX_HEIGHT, 0xff808080u);
	for (int q = 0; q < 2; q++) {
		bust_poly p;
		make_quad(&p, 0);
		for (int k = 0; k < 4; k++) {
			p.x[k] += (f32)(q * 8); p.r[k] = p.g[k] = p.b[k] = 0x30; p.depth[k] = 100;
		}
		p.blend = BUST_BLEND_SUBTRACTIVE;
		p.mask = true;
		bust_gfx_submit(r, &p);
	}
	bust_gfx_end(r);
	CHECK(px(r, 260, 128) == 0x505050u, "the first quad alone darkens once, got %06x", px(r, 260, 128));
	CHECK(px(r, 268, 128) == 0x505050u, "the overlap darkens once, got %06x", px(r, 268, 128));
	CHECK(px(r, 276, 128) == 0x505050u, "the second quad alone darkens once, got %06x", px(r, 276, 128));
	bust_gfx_destroy(r);
}

/* A view with a y origin: NTSC-U's HUD band (engine y 8..248) over the whole 256-line frame (app/hud.c) */
static void test_view_y0(void)
{
	bust_renderer *r = bust_gfx_create(512, 256);
	bust_gfx_set_view(r, 512, 240);
	bust_gfx_set_view_y0(r, 8);
	bust_gfx_begin(r, 0);
	bust_gfx_draw_rect(r, 100, 8, 10, 240, 0xffffffu);
	bust_gfx_draw_rect(r, 200, 30, 10, 1, 0xff0000u);   /* NTSC-U's stock row (22 + 8) */
	bust_gfx_end(r);
	CHECK(px(r, 105, 0) == 0xffffffu && px(r, 105, 255) == 0xffffffu, "y 8..248 covers rows 0..255");
	CHECK(px(r, 205, 23) == 0xff0000u && px(r, 205, 22) == 0, "y 30 -> row 22 x 16/15 = 23");
	bust_gfx_set_view(r, 512, 256);   /* resets the origin */
	bust_gfx_begin(r, 0);
	bust_gfx_draw_rect(r, 200, 30, 10, 1, 0xff0000u);
	bust_gfx_end(r);
	CHECK(px(r, 205, 30) == 0xff0000u, "set_view resets the origin");
	bust_gfx_destroy(r);
}

/* The flat layer (gfx.h): 2D polygons and rectangles at the output's resolution over the stretched frame. */
static void test_flat_layer(void)
{
	printf("test: the flat layer\n");
	bust_renderer *r = bust_gfx_create(64, 32);
	if (!r) {
		return;
	}
	bust_poly p;
	/* no layer: begin is false and the polygon is the frame's */
	bust_gfx_begin(r, 0);
	CHECK(!bust_gfx_flat_begin(r), "no layer without a size");
	bust_poly_quad(&p, 8, 8, 16, 16); bust_poly_flat(&p, 0, 0, 0xff, 0);
	bust_gfx_submit(r, &p);
	bust_gfx_end(r);
	int w = 0, h = 0;
	u32 const *out = bust_gfx_present_pixels(r, &w, &h);
	CHECK(w == 64 && h == 32 && (out[12 * 64 + 12] & 0xffffffu) == 0x0000ffu, "without a layer the frame is shown (%d x %d)", w, h);

	bust_gfx_set_flat_layer(r, 256, 128);   /* four pixels a unit */
	bust_gfx_begin(r, 0);
	CHECK(bust_gfx_flat_begin(r), "the layer begins");
	bust_gfx_draw_rect(r, 40, 4, 8, 8, 0x00ff00u);                                /* under the layer's polygons */
	bust_poly_quad(&p, 44, 8, 52, 16); bust_poly_flat(&p, 0, 0, 0xff, 0);       /* over half the rectangle */
	bust_gfx_submit(r, &p);
	bust_poly_quad(&p, 20.0f, 20, 20.5f, 24); bust_poly_flat(&p, 0xff, 0xff, 0, 0);   /* half a unit wide: two layer pixels */
	bust_gfx_submit(r, &p);
	bust_gfx_flat_end(r);
	/* the frame's, submitted after and nearer: still under the layer */
	bust_poly_quad(&p, 0, 0, 48, 32); bust_poly_flat(&p, 0xff, 0, 0, 0);
	for (int k = 0; k < 4; k++) {
		p.depth[k] = -100;
	}
	bust_gfx_submit(r, &p);
	bust_gfx_end(r);
	bust_gfx_draw_rect(r, 60, 0, 2, 2, 0xffffffu);   /* after the end: over everything */
	out = bust_gfx_present_pixels(r, &w, &h);
	CHECK(w == 256 && h == 128, "the layer's buffer is shown (%d x %d)", w, h);
#define LP(x, y) (out[(size_t)(y) * 256 + (size_t)(x)] & 0xffffffu)
	if (w == 256 && h == 128) {
		CHECK(LP(8, 8) == 0xff0000u && LP(190, 126) == 0xff0000u && LP(194, 126) == 0, "the frame is stretched under the layer (%06x %06x %06x)",
			LP(8, 8), LP(190, 126), LP(194, 126));
		CHECK(LP(162, 18) == 0x00ff00u && LP(159, 18) == 0xff0000u, "the rectangle at four pixels a unit (%06x %06x)", LP(162, 18), LP(159, 18));
		CHECK(LP(180, 40) == 0x0000ffu && LP(170, 40) == 0x00ff00u && LP(200, 60) == 0x0000ffu, "the polygon over the rectangle and the frame (%06x %06x %06x)",
			LP(180, 40), LP(170, 40), LP(200, 60));
		int lit = 0;
		for (int x = 70; x < 90; x++) {
			lit += LP(x, 88) == 0xffff00u;
		}
		CHECK(lit == 2, "half a unit is two of the layer's pixels (%d)", lit);
		CHECK(LP(244, 4) == 0xffffffu && LP(250, 4) == 0, "a rectangle after the end is over the layer (%06x)", LP(244, 4));
	}
	/* a read-back of the frame holds the layer, at the frame's resolution; the layer's buffer is still what is shown */
	u32 const *fb = bust_gfx_pixels(r);
#define FP(x, y) (fb[(size_t)(y) * 64 + (size_t)(x)] & 0xffffffu)
	CHECK(FP(41, 5) == 0x00ff00u && FP(48, 12) == 0x0000ffu && FP(60, 0) == 0xffffffu && FP(2, 2) == 0xff0000u,
		"the frame read back holds the layer (%06x %06x %06x %06x)", FP(41, 5), FP(48, 12), FP(60, 0), FP(2, 2));
	out = bust_gfx_present_pixels(r, &w, &h);
	CHECK(w == 256 && h == 128 && out != fb, "after a read-back the layer's buffer is still shown");
	bust_gfx_draw_rect(r, 0, 30, 2, 2, 0xff00ffu);   /* a rectangle after the read-back: in both */
	fb = bust_gfx_pixels(r);
	CHECK(FP(1, 31) == 0xff00ffu && LP(4, 124) == 0xff00ffu, "a rectangle after the read-back is in the frame and the layer");
	/* the next frame without a layer of its own leaves none over */
	bust_gfx_begin(r, 0);
	bust_gfx_end(r);
	out = bust_gfx_present_pixels(r, &w, &h);
	CHECK(w == 64 && h == 32 && (out[5 * 64 + 41] & 0xffffffu) == 0, "a frame with nothing in the layer shows the frame alone");
	bust_gfx_destroy(r);
}

/* The software renderer scales no texture: with TEXTURE UPSCALING on, a scene texture drawn leaves nothing to wait for (a
 * round's loading page waits while the renderer is busy). */
static void test_upscale_idle(void)
{
	printf("test: no upscaling to wait for\n");
	bust_renderer *const r = bust_gfx_create(64, 32);
	if (!r) {
		return;
	}
	bust_gfx_set_upscale(r, 4);
	bust_texture t;
	memset(&t, 0, sizeof t);
	t.w = t.h = 16;
	t.clut_count = 1;
	t.scene = BUST_SCENE_DANCER;
	t.index = bust_calloc(16 * 16, 1);
	t.clut = bust_calloc(256 * 4, 1);
	CHECK(t.index && t.clut, "the texture's memory");
	u32 const id = bust_gfx_upload_texture(r, &t);
	bust_texture_free(&t);
	CHECK(id != 0, "the texture");
	for (int k = 0; k < 2; k++) {
		bust_poly p;
		bust_gfx_begin(r, 0);
		bust_poly_quad(&p, 0, 0, 16, 16);
		bust_poly_window(&p, id, 0, 0, 0, 16, 16);
		bust_gfx_submit(r, &p);
		bust_gfx_end(r);
		CHECK(!bust_gfx_upscale_busy(r), "frame %d: the renderer waits for a plane nobody scales", k);
	}
	bust_gfx_destroy(r);
}

int main(void)
{
	test_back_face();
	test_upscale_idle();
	test_flat_layer();
	test_view_y0();
	test_texture_updates();
	test_texture_slots();
	test_perspective();
	test_ps1_colour();
	test_textured_quad();
	test_depth_order();
	test_sort_many();
	test_zbuffer();
	test_additive();
	test_gouraud_and_rect();
	test_clip_x();
	test_stp();
	test_mask();

	if (failures) {
		printf("\n%d check(s) FAILED\n", failures);
		return 1;
	}
	printf("\nall tests PASSED\n");
	return 0;
}
