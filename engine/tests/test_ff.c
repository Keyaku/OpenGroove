/* test_ff.c — the fixed-function pipeline (gfx/ff.h): the runs it makes of a frame, and its picture over the reference
 * driver against the software rasteriser's. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/gfx/ff.h"
#include "../src/gfx/gfx.h"

static int failures;

#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

enum { W = 512, H = 240, TEX = 16 };
enum { ROW_BOTH = 0, ROW_CLEAR, ROW_SET, ROW_NONE, ROWS };

/* An indexed texture of eight indices in bands. Row 0 has both kinds of texel (1 to 3 without the STP bit, 4 to 7 with
 * it), row 1 the first kind alone, row 2 the second, row 3 none; index 0 is transparent in each. */
static u32 indexed_texture(bust_renderer *const r)
{
	bust_texture t;
	memset(&t, 0, sizeof t);
	t.w = t.h = TEX;
	t.index = malloc(TEX * TEX);
	for (int i = 0; i < TEX * TEX; i++) {
		t.index[i] = (u8)((i % TEX / 2 + i / TEX / 3) % 8);
	}
	t.clut_count = ROWS;
	t.clut = calloc((size_t)ROWS * 256, sizeof(u16));
	for (int i = 1; i < 8; i++) {
		u16 const c = (u16)((i * 4) | ((31 - i * 3) << 5) | ((i * 2 + 9) << 10));
		t.clut[ROW_BOTH * 256 + i] = (u16)(c | (i >= 4 ? 0x8000 : 0));
		t.clut[ROW_CLEAR * 256 + i] = c;
		t.clut[ROW_SET * 256 + i] = (u16)(c | 0x8000);
	}
	return bust_gfx_upload_texture(r, &t);
}

/* A direct texture: texels without the bit, with it and transparent ones (`mixed`), or the first kind alone. */
static u32 direct_texture(bust_renderer *const r, bool const mixed)
{
	bust_texture t;
	memset(&t, 0, sizeof t);
	t.w = t.h = TEX;
	t.direct = true;
	t.rgba = malloc(TEX * TEX * 4);
	for (int i = 0; i < TEX * TEX; i++) {
		int const k = (i % TEX / 3 + i / TEX / 2) % 3;
		u8 *const o = t.rgba + i * 4;
		o[0] = (u8)(i * 5); o[1] = (u8)(255 - i); o[2] = (u8)(i * 3 + 40);
		o[3] = !mixed ? 255 : k == 0 ? 0 : k == 1 ? 254 : 255;
	}
	return bust_gfx_upload_texture(r, &t);
}

static void quad(bust_poly *const p, f32 const x, f32 const y, f32 const w, f32 const h, u32 const tex, u32 const row, bust_blend const blend)
{
	memset(p, 0, sizeof *p);
	p->nverts = 4;
	p->x[0] = x; p->y[0] = y; p->x[1] = x + w; p->y[1] = y + h * 0.1f; p->x[2] = x + w * 0.9f; p->y[2] = y + h; p->x[3] = x - w * 0.1f; p->y[3] = y + h * 0.8f;
	for (int k = 0; k < 4; k++) {
		p->u[k] = k == 1 || k == 2 ? TEX : 0;
		p->v[k] = k >= 2 ? TEX : 0;
		p->r[k] = 128; p->g[k] = 128; p->b[k] = 128;
		p->depth[k] = 1000;
	}
	p->texture = tex;
	p->clut_row = row;
	p->blend = blend;
	p->double_sided = true;
}

typedef struct {
	u32 indexed, mixed, plain;
} scene_tex;

static bust_blend const blends[5] = { BUST_BLEND_OPAQUE, BUST_BLEND_ADDITIVE, BUST_BLEND_SUBTRACTIVE, BUST_BLEND_QUARTER, BUST_BLEND_AVG };

/* A frame of every state the layer tells apart: each blend over each row and over the direct textures, flat and shaded
 * untextured polygons, masked ones, triangles, the last frame shown, rectangles under and over the polygons. */
static void scene(bust_renderer *const r, scene_tex const *const t, int const frame)
{
	bust_poly p;
	bust_gfx_begin(r, 0xff203040u);
	bust_gfx_draw_rect(r, 10, 200, 400, 30, 0x00406080u);
	int depth = 5000;
	for (int b = 0; b < 5; b++) {
		for (int row = 0; row < ROWS + 4; row++) {
			u32 const tex = row < ROWS ? t->indexed : row == ROWS ? t->mixed : row == ROWS + 1 ? t->plain : 0;
			quad(&p, 12.0f + (f32)row * 60.0f + (f32)frame, 8.0f + (f32)b * 42.0f, 70.0f, 50.0f, tex, row < ROWS ? (u32)row : 0, blends[b]);
			if (row == ROWS + 3) {   /* untextured and shaded */
				p.r[1] = 250; p.g[2] = 20; p.b[3] = 200;
			} else if (row == ROWS + 2 && b % 2) {   /* shaded by one corner: its other triangle has one colour, and is dithered as the polygon is */
				p.r[3] = 37; p.g[3] = 211; p.b[3] = 90;
				p.r[0] = p.r[1] = p.r[2] = 131; p.g[0] = p.g[1] = p.g[2] = 77; p.b[0] = p.b[1] = p.b[2] = 203;
			} else if (tex && (b + row) % 2) {   /* a texture's colours modulated, not all by the same */
				p.r[0] = 90; p.g[1] = 200; p.b[2] = 60;
			}
			p.mask = (b + row) % 3 == 0;
			if ((b * 3 + row) % 5 == 0) {
				p.nverts = 3;
			}
			for (int k = 0; k < 4; k++) {
				p.depth[k] = (u16)depth;
			}
			depth -= 10;
			bust_gfx_submit(r, &p);
		}
	}
	/* the frame before, shown blended and painted */
	quad(&p, 300.0f, 60.0f, 180.0f, 120.0f, BUST_GFX_FRAME_TEXTURE, 0, BUST_BLEND_AVG);
	p.u[1] = p.u[2] = W; p.v[2] = p.v[3] = H;
	for (int k = 0; k < 4; k++) {
		p.depth[k] = 100;
	}
	bust_gfx_submit(r, &p);
	bust_gfx_end(r);
	bust_gfx_draw_rect(r, 200 + frame, 4, 60, 12, 0x00f0e010u);
}

static int differing(bust_renderer *const a, bust_renderer *const b)
{
	u32 const *const pa = bust_gfx_pixels(a), *const pb = bust_gfx_pixels(b);
	int n = 0;
	for (int i = 0; i < W * H; i++) {
		n += (pa[i] & 0x00ffffffu) != (pb[i] & 0x00ffffffu);
	}
	return n;
}

static int colours_changed(bust_renderer *const r, u32 const clear)
{
	u32 const *const px = bust_gfx_pixels(r);
	int n = 0;
	for (int i = 0; i < W * H; i++) {
		n += (px[i] & 0x00ffffffu) != (clear & 0x00ffffffu);
	}
	return n;
}

/* ── the picture over the reference driver ───────────────────────────────── */

static void test_picture(bool const dither, bool const ps1)
{
	printf("test: the reference driver's picture (dither %d, console colour %d)\n", dither, ps1);
	bust_renderer *r[3];
	scene_tex t[3];
	for (int i = 0; i < 3; i++) {
		r[i] = bust_gfx_create(W, H);
		bust_gfx_set_dither(r[i], dither);
		bust_gfx_set_ps1_colour(r[i], ps1);
		if (i == 2) {   /* attached with textures already up: they are sent then */
			t[i].indexed = indexed_texture(r[i]);
		}
		if (i) {
			CHECK(bust_gfx_ff_reference(r[i], i == 2) != NULL, "the reference driver attaches");
		}
		if (i != 2) {
			t[i].indexed = indexed_texture(r[i]);
		}
		t[i].mixed = direct_texture(r[i], true);
		t[i].plain = direct_texture(r[i], false);
	}
	for (int frame = 0; frame < 4; frame++) {
		for (int i = 0; i < 3; i++) {
			scene(r[i], &t[i], frame);
		}
		CHECK(colours_changed(r[0], 0xff203040u) > W * H / 4, "frame %d: the scene covers the frame (%d pixels)", frame, colours_changed(r[0], 0xff203040u));
		int const d1 = differing(r[0], r[1]), d2 = differing(r[0], r[2]);
		CHECK(d1 == 0, "frame %d: %d pixels differ from the rasteriser's (two runs for a blend over both kinds)", frame, d1);
		CHECK(d2 == 0, "frame %d: %d pixels differ from the rasteriser's (the driver tells the kinds apart)", frame, d2);
	}
	bust_ff_counts const two = bust_ff_stats(bust_gfx_ff(r[1])), one = bust_ff_stats(bust_gfx_ff(r[2]));
	/* a blend over row 0 and over the mixed direct texture: four blends, two textures */
	CHECK(two.split == 8, "a blend over both kinds is split: %u polygons", two.split);
	CHECK(one.split == 0, "none is split for a driver that tells the kinds apart (%u)", one.split);
	CHECK(two.polys == one.polys && two.polys == 5 * (ROWS + 4) + 1, "the polygons drawn: %u, %u", two.polys, one.polys);
	CHECK(two.runs > one.runs, "the split costs runs: %u against %u", two.runs, one.runs);
	/* the depth buffers are not the layer's: the sort's order stands */
	bust_gfx_set_depth_mode(r[1], BUST_DEPTH_BUFFER);
	CHECK(bust_gfx_depth_mode(r[1]) == BUST_DEPTH_SORT, "the layer paints in the sort's order");
	for (int i = 0; i < 3; i++) {
		bust_gfx_destroy(r[i]);
	}
}

/* ── the runs a driver gets ──────────────────────────────────────────────── */

enum { LOG = 64 };

typedef struct {
	bust_ff_state s[LOG];
	int count[LOG];
	bust_ff_vtx first[LOG];
	int runs;
	int textures, palettes, texels, begins, ends, reads;
	int runs_at_read;
	u32 clear;
	bust_ff_frame frame;      /* the last begun, or the last picture's */
	int freed;                /* textures given as freed */
	int pictures, shows, closes;
	int runs_at_show;
	u32 picture_first;
	int blanks, waits;
	int queues, runs_at_queue;
} recorder;

static void rec_texture(void *const self, u32 const id, bust_texture const *const t)
{
	recorder *const c = self;
	c->textures += t ? 1 : -1;
	c->freed += !t;
}
static void rec_texels(void *const self, u32 const id, bust_texture const *const t, int const x, int const y, int const w, int const h) { ((recorder *)self)->texels++; }
static void rec_palette(void *const self, u32 const id, bust_texture const *const t, u32 const row) { ((recorder *)self)->palettes++; }
static void rec_begin(void *const self, bust_ff_frame const *const frame)
{
	recorder *const c = self;
	c->begins++;
	c->runs = 0;
	c->clear = frame->clear;
	c->frame = *frame;
}
static void rec_picture(void *const self, bust_ff_frame const *const frame, u32 const *const pixels)
{
	recorder *const c = self;
	c->pictures++;
	c->frame = *frame;
	c->picture_first = pixels[0];
}
static u32 rec_blank(void *const self, bool const wait)
{
	recorder *const c = self;
	c->waits += wait;
	return 100 + (u32)c->waits;
}

static void rec_show(void *const self, int const blanks)
{
	recorder *const c = self;
	c->shows++;
	c->runs_at_show = c->runs;
	c->blanks = blanks;
}
static bool rec_queue(void *const self, int const blanks)
{
	recorder *const c = self;
	c->queues++;
	c->runs_at_queue = c->runs;
	c->blanks = blanks;
	return true;
}
static int rec_shows(void *const self, u32 *const blank, int const max)
{
	(void)self;
	for (int i = 0; i < max && i < 2; i++) {
		blank[i] = 7 + 2 * (u32)i;
	}
	return max < 2 ? max : 2;
}
static void rec_close(void *const self) { ((recorder *)self)->closes++; }
static void rec_end(void *const self) { ((recorder *)self)->ends++; }
static void rec_read(void *const self, u32 *const out)
{
	recorder *const c = self;
	c->reads++;
	c->runs_at_read = c->runs;
	for (int i = 0; i < W * H; i++) {
		out[i] = 0xff0a0b0cu;
	}
}
static void rec_run(void *const self, bust_ff_state const *const s, bust_ff_vtx const *const v, int const count, u8 const *const nverts, int const faces)
{
	recorder *const c = self;
	int corners = 0;
	for (int i = 0; i < faces; i++) {
		corners += nverts[i];
	}
	CHECK(corners == count && faces > 0, "a run's corners are its faces': %d in %d faces, %d given", corners, faces, count);
	if (c->runs < LOG) {
		c->s[c->runs] = *s;
		c->count[c->runs] = count;
		c->first[c->runs] = v[0];
	}
	c->runs++;
}

static void test_runs(void)
{
	printf("test: the runs a driver gets\n");
	recorder c;
	memset(&c, 0, sizeof c);
	bust_ff_driver const d = { .self = &c, .texture = rec_texture, .texels = rec_texels, .palette = rec_palette, .begin = rec_begin,
		.run = rec_run, .end = rec_end, .read = rec_read };
	bust_ff *const ff = bust_ff_create(&d);
	bust_renderer *const r = bust_gfx_create(W, H);
	u32 const before = indexed_texture(r);
	bust_gfx_attach_ff(r, ff);
	CHECK(bust_gfx_ff(r) == ff, "the layer is attached");
	CHECK(c.textures == 1, "a texture held is sent at the attach (%d)", c.textures);
	u32 const tex = indexed_texture(r), plain = direct_texture(r, false);
	CHECK(c.textures == 3, "a texture is sent at its upload (%d)", c.textures);
	bust_gfx_free_texture(r, before);
	CHECK(c.textures == 2, "and its end told (%d)", c.textures);

	bust_poly p;
	bust_gfx_begin(r, 0xff102030u);
	CHECK(c.begins == 1 && c.clear == 0xff102030u, "the frame's begin and its clear colour");
	bust_gfx_draw_rect(r, 4, 6, 20, 10, 0x00112233u);   /* under the polygons */
	/* far to near: two opaque quads of one state, a blend over both kinds, one over the painted kind alone, one over the
	 * blended kind alone, a row with no texel, a direct texture, an untextured flat triangle */
	quad(&p, 20, 20, 40, 40, tex, ROW_BOTH, BUST_BLEND_OPAQUE);
	for (int k = 0; k < 4; k++) {
		p.depth[k] = 900;
	}
	bust_gfx_submit(r, &p);
	quad(&p, 80, 20, 40, 40, tex, ROW_BOTH, BUST_BLEND_OPAQUE);
	for (int k = 0; k < 4; k++) {
		p.depth[k] = 800;
	}
	bust_gfx_submit(r, &p);
	static u32 const row_of[4] = { ROW_BOTH, ROW_CLEAR, ROW_SET, ROW_NONE };
	for (int i = 0; i < 4; i++) {
		quad(&p, 20.0f + (f32)i * 60.0f, 80, 40, 40, tex, row_of[i], BUST_BLEND_ADDITIVE);
		for (int k = 0; k < 4; k++) {
			p.depth[k] = (u16)(700 - i * 10);
		}
		bust_gfx_submit(r, &p);
	}
	quad(&p, 20, 140, 40, 40, plain, 0, BUST_BLEND_SUBTRACTIVE);
	for (int k = 0; k < 4; k++) {
		p.depth[k] = 600;
	}
	bust_gfx_submit(r, &p);
	quad(&p, 80, 140, 40, 40, 0, 0, BUST_BLEND_AVG);
	p.nverts = 3;
	p.mask = true;
	for (int k = 0; k < 4; k++) {
		p.depth[k] = 500;
	}
	bust_gfx_submit(r, &p);
	bust_gfx_end(r);
	CHECK(c.ends == 1, "the frame's end");
	bust_ff_counts const n = bust_ff_stats(ff);
	CHECK(n.polys == 9 && n.split == 1, "nine polygons given (the rectangle among them), one split: %u, %u", n.polys, n.split);
	CHECK(c.runs == 8, "eight runs (a row with no texel makes none): %d", c.runs);
	if (c.runs == 8) {
		bust_ff_state const *const s = c.s;
		CHECK(!s[0].texture && s[0].blend == BUST_BLEND_OPAQUE && !s[0].shaded && c.count[0] == 4, "the rectangle first, flat and untextured");
		CHECK(c.first[0].x == 4.0f && c.first[0].y == 6.0f && c.first[0].r == 0x11 && c.first[0].g == 0x22 && c.first[0].b == 0x33, "at its place, in its colour");
		CHECK(s[1].texture == tex && s[1].row == ROW_BOTH && s[1].texels == (BUST_FF_CLEAR | BUST_FF_SET) && s[1].blend == BUST_BLEND_OPAQUE
			&& !s[1].shaded && c.count[1] == 8, "two opaque quads of one state are one run of both kinds, flat where nothing dithers (%d corners)",
			c.count[1]);
		CHECK(s[2].texture == tex && s[2].texels == BUST_FF_CLEAR && s[2].blend == BUST_BLEND_OPAQUE && c.count[2] == 4,
			"a blend over both kinds: the painted texels first, opaque");
		CHECK(s[3].texture == tex && s[3].texels == BUST_FF_SET && s[3].blend == BUST_BLEND_ADDITIVE && c.count[3] == 4, "then the blended ones");
		CHECK(s[4].row == ROW_CLEAR && s[4].texels == BUST_FF_CLEAR && s[4].blend == BUST_BLEND_OPAQUE, "a blend over painted texels alone is an opaque run");
		CHECK(s[5].row == ROW_SET && s[5].texels == BUST_FF_SET && s[5].blend == BUST_BLEND_ADDITIVE, "a blend over blended texels alone is one run");
		CHECK(s[6].texture == plain && s[6].row == 0 && s[6].texels == BUST_FF_CLEAR && s[6].blend == BUST_BLEND_OPAQUE, "a direct texture's kinds are its texels'");
		CHECK(!s[7].texture && s[7].blend == BUST_BLEND_AVG && s[7].mask && !s[7].shaded && c.count[7] == 3, "an untextured blended triangle, masked");
	}
	/* over the polygons: after the frame's end, sent by the flush */
	bust_gfx_draw_rect(r, 100, 100, 8, 8, 0x00ffffffu);
	CHECK(c.runs == 8, "a rectangle after the end is held");
	bust_ff_flush(ff);
	CHECK(c.runs == 9 && c.count[8] == 4 && c.first[8].x == 100.0f, "and sent by the flush (%d runs)", c.runs);
	/* the frame read back is the driver's, with what was held sent first */
	bust_gfx_draw_rect(r, 120, 100, 8, 8, 0x00ffffffu);
	u32 const *const px = bust_gfx_pixels(r);
	CHECK(c.reads == 1 && c.runs_at_read == 10, "a read of the frame sends the held run first (%d reads, %d runs)", c.reads, c.runs_at_read);
	CHECK(px && px[0] == 0xff0a0b0cu && px[W * H - 1] == 0xff0a0b0cu, "and gives the driver's pixels");
	{
		bust_ff_driver const blind = { .self = &c };
		bust_ff *const none = bust_ff_create(&blind);
		u32 one = 7;
		CHECK(none && !bust_ff_read(none, &one) && one == 7, "a driver without a read gives nothing");
		bust_ff_destroy(none);
	}

	/* a palette row written: its kinds are read again */
	u16 row[256];
	memset(row, 0, sizeof row);
	for (int i = 1; i < 8; i++) {
		row[i] = (u16)(0x8000 | i);
	}
	bust_gfx_texture_set_clut_row(r, tex, ROW_BOTH, row, 256);
	CHECK(c.palettes == 1, "a palette row written is told (%d)", c.palettes);
	bust_gfx_begin(r, 0);
	quad(&p, 20, 20, 40, 40, tex, ROW_BOTH, BUST_BLEND_ADDITIVE);
	bust_gfx_submit(r, &p);
	/* the last frame: all of the blended kind, with no texture of the renderer's */
	quad(&p, 100, 20, 40, 40, BUST_GFX_FRAME_TEXTURE, 0, BUST_BLEND_AVG);
	for (int k = 0; k < 4; k++) {
		p.depth[k] = 10;
	}
	bust_gfx_submit(r, &p);
	bust_gfx_end(r);
	CHECK(c.runs == 2 && c.s[0].texels == BUST_FF_SET && c.s[0].blend == BUST_BLEND_ADDITIVE, "the row is all of the blended kind now: one run (%d)", c.runs);
	CHECK(c.runs == 2 && c.s[1].texture == BUST_GFX_FRAME_TEXTURE && c.s[1].texels == BUST_FF_SET && c.s[1].blend == BUST_BLEND_AVG,
		"the last frame is a run of blended texels");

	/* a run holds 256 faces */
	bust_gfx_begin(r, 0);
	for (int i = 0; i < 300; i++) {
		quad(&p, 20.0f + (f32)(i % 40) * 10.0f, 20.0f + (f32)(i / 40) * 20.0f, 8, 8, 0, 0, BUST_BLEND_OPAQUE);
		bust_gfx_submit(r, &p);
	}
	bust_gfx_end(r);
	CHECK(c.runs == 2 && c.count[0] == 1024 && c.count[1] == 176, "300 quads of one state: runs of 256 and 44 of them (%d runs)", c.runs);
	bust_ff_counts const m = bust_ff_stats(ff);
	CHECK(m.polys == 300 && m.runs == 2 && m.vertices == 1200, "counted: %u polygons, %u runs, %u vertices", m.polys, m.runs, m.vertices);

	bust_gfx_attach_ff(r, NULL);
	CHECK(bust_gfx_ff(r) == NULL, "detached");
	bust_gfx_destroy(r);
	bust_ff_destroy(ff);
}

/* ── a frame's options, its place, a picture, the show, the driver's limits and its end ───── */

static void test_frames(void)
{
	printf("test: a frame's options, pictures, the show and a driver's limits\n");
	recorder c;
	memset(&c, 0, sizeof c);
	bust_ff_driver const d = { .self = &c, .caps = { .texture_max = TEX, .screen_w = 480, .screen_h = 272 }, .texture = rec_texture,
		.texels = rec_texels, .palette = rec_palette, .begin = rec_begin, .run = rec_run, .end = rec_end, .picture = rec_picture,
		.read = rec_read, .show = rec_show, .close = rec_close };
	bust_ff *const ff = bust_ff_create(&d);
	bust_ff_caps const caps = bust_ff_capabilities(ff);
	CHECK(caps.texture_max == TEX && caps.screen_w == 480 && caps.screen_h == 272 && !caps.texel_kinds, "the driver's capabilities are given");
	bust_renderer *const r = bust_gfx_create(W, H);
	bust_gfx_attach_ff(r, ff);
	u32 const tex = indexed_texture(r);

	/* the colour options are the renderer's, the place the layer's from the next begin */
	bust_gfx_begin(r, 0);
	CHECK(c.frame.w == W && c.frame.h == H && !c.frame.console && !c.frame.dither && c.frame.pw == 0 && c.frame.ph == 0,
		"a frame: its size, the colour as it comes, no place set");
	bust_gfx_end(r);
	bust_gfx_set_ps1_colour(r, true);
	bust_gfx_set_dither(r, true);
	bust_ff_set_picture(ff, 14, 8, 452, 256);
	CHECK(c.frame.pw == 0, "a place set waits for the next frame");
	bust_gfx_begin(r, 0);
	CHECK(c.frame.console && c.frame.dither, "the console's colour and its dither");
	CHECK(c.frame.px == 14 && c.frame.py == 8 && c.frame.pw == 452 && c.frame.ph == 256, "the place set (%d, %d, %d x %d)", c.frame.px, c.frame.py,
		c.frame.pw, c.frame.ph);
	bust_poly p;
	quad(&p, 20, 20, 40, 40, tex, ROW_BOTH, BUST_BLEND_OPAQUE);
	bust_gfx_submit(r, &p);
	c.runs = 0;
	bust_gfx_end(r);
	CHECK(c.runs == 1 && c.s[0].shaded, "a shaded run under the dither");
	bust_gfx_set_dither(r, false);
	bust_ff_set_flat(ff, true);
	CHECK(!c.frame.flat, "a 2D screen waits for the next frame");
	bust_gfx_begin(r, 0);
	CHECK(c.frame.flat, "a 2D screen's frame says so");
	bust_ff_set_flat(ff, false);
	bust_ff_set_flat(NULL, true);
	CHECK(c.frame.console && !c.frame.dither, "the dither off under the console's colour");
	bust_gfx_submit(r, &p);
	c.runs = 0;
	bust_gfx_end(r);
	CHECK(c.runs == 1 && !c.s[0].shaded, "and no run is a shaded one without it");
	bust_gfx_set_ps1_colour(r, false);
	bust_gfx_set_dither(r, true);
	bust_gfx_begin(r, 0);
	CHECK(!c.frame.console && !c.frame.dither, "no dither without the console's colour");

	/* the show sends what is held first */
	bust_gfx_end(r);
	bust_gfx_draw_rect(r, 100, 100, 8, 8, 0x00ffffffu);
	CHECK(c.runs == 0, "a rectangle over the frame is held");
	bust_ff_show(ff, 2);
	CHECK(c.shows == 1 && c.runs_at_show == 1 && c.blanks == 2, "the show sends it first (%d shows, %d runs)", c.shows, c.runs_at_show);

	/* a picture is for the next show alone: the frame, with what is held for it, stays as it is */
	bust_gfx_set_ps1_colour(r, true);
	bust_gfx_begin(r, 0);
	bust_gfx_end(r);
	bust_gfx_draw_rect(r, 100, 100, 8, 8, 0x00ffffffu);
	static u32 const still[6] = { 0xff112233u, 0, 0, 0, 0, 0 };
	bust_ff_set_picture(ff, 0, 16, 480, 240);
	CHECK(bust_ff_picture(ff, still, 3, 2), "a picture is taken");
	CHECK(c.pictures == 1 && c.frame.w == 3 && c.frame.h == 2 && c.picture_first == 0xff112233u, "the driver gets it and its size");
	CHECK(c.frame.console && c.frame.px == 0 && c.frame.py == 16 && c.frame.pw == 480 && c.frame.ph == 240, "in the last frame's colour, at the place set");
	CHECK(c.runs == 0, "the frame's held rectangle is neither sent nor dropped by it");
	bust_gfx_draw_rect(r, 120, 100, 8, 8, 0x00ffffffu);
	bust_ff_show(ff, 0);
	CHECK(c.shows == 2 && c.runs_at_show == 1 && c.count[0] == 8 && c.blanks == 0, "the frame still takes its rectangles (%d runs)", c.runs_at_show);
	CHECK(!bust_ff_picture(ff, NULL, 3, 2) && !bust_ff_picture(ff, still, 0, 2) && c.pictures == 1, "no pixels, no size: none");
	bust_ff_set_picture(ff, 5, 5, 0, 100);
	bust_gfx_begin(r, 0);
	CHECK(c.frame.px == 0 && c.frame.py == 0 && c.frame.pw == 0 && c.frame.ph == 0, "a place of no size is none");
	bust_gfx_end(r);
	{
		recorder b;
		memset(&b, 0, sizeof b);
		bust_ff_driver const bare = { .self = &b, .run = rec_run };
		bust_ff *const none = bust_ff_create(&bare);
		CHECK(none && !bust_ff_picture(none, still, 3, 2), "a driver without a picture takes none");
		bust_ff_show(none, 0);
		u32 n = 7;
		CHECK(!bust_ff_blank(none, false, &n) && !bust_ff_blank(ff, true, &n) && n == 7, "a driver that counts no blanks gives no count");
		bust_ff_destroy(none);
		CHECK(b.shows == 0 && b.closes == 0, "and one without a show or a close is asked for neither");
	}
	{   /* a screen of a fixed rate: the driver's count, after its wait when asked */
		recorder b;
		memset(&b, 0, sizeof b);
		bust_ff_driver const fixed = { .self = &b, .caps = { .screen_w = 480, .screen_h = 272, .screen_hz = 60 }, .run = rec_run, .blank = rec_blank,
			.show = rec_show, .queue = rec_queue, .shows = rec_shows };
		bust_ff *const paced = bust_ff_create(&fixed);
		u32 n = 0, m = 0;
		CHECK(paced && bust_ff_capabilities(paced).screen_hz == 60 && bust_ff_blank(paced, false, &n) && n == 100, "a driver's blank count is given (%u)", (unsigned)n);
		CHECK(bust_ff_blank(paced, true, &m) && m == 101 && bust_ff_blank(paced, false, &n) && n == 101, "the next one's after a wait (%u)", (unsigned)m);
		/* a frame handed over for a blank without the wait: by a driver that can, for a blank or more; the blanks its
		 * frames went up at */
		u32 up[4] = { 0 };
		CHECK(!bust_ff_queue(ff, 1) && c.shows == 2, "a driver without a queue is not asked, and shows nothing for it");
		CHECK(!bust_ff_queue(paced, 0) && b.queues == 0 && b.shows == 0, "nothing is queued for no blank");
		CHECK(bust_ff_queue(paced, 2) && b.queues == 1 && b.blanks == 2 && b.shows == 0, "a driver with a queue takes the frame and its blanks");
		CHECK(bust_ff_shows(paced, up, 4) == 2 && up[0] == 7 && up[1] == 9, "the blanks its frames went up at are given");
		CHECK(bust_ff_shows(paced, up, 1) == 1 && bust_ff_shows(paced, up, 0) == 0 && bust_ff_shows(ff, up, 4) == 0, "as many as asked for, and none of a driver that keeps none");
		bust_ff_destroy(paced);
	}

	/* a texture past the driver's size: told as freed, its polygons dropped and counted, its changes kept back */
	bust_texture t;
	memset(&t, 0, sizeof t);
	t.w = TEX * 2;
	t.h = TEX;
	t.index = calloc(TEX * 2 * TEX, 1);
	t.clut_count = 1;
	t.clut = calloc(256, sizeof(u16));
	for (int i = 0; i < 256; i++) {
		t.clut[i] = 0x7fff;
	}
	int const sent = c.textures, freed = c.freed;
	u32 const wide = bust_gfx_upload_texture(r, &t);
	CHECK(c.textures == sent - 1 && c.freed == freed + 1, "a texture past the size is told as freed (%d, %d)", c.textures - sent, c.freed - freed);
	u16 row[256];
	memset(row, 0x11, sizeof row);
	bust_gfx_texture_set_clut_row(r, wide, 0, row, 256);
	CHECK(c.palettes == 0, "its palette row is not told (%d)", c.palettes);
	bust_gfx_begin(r, 0);
	quad(&p, 20, 20, 40, 40, wide, 0, BUST_BLEND_OPAQUE);
	bust_gfx_submit(r, &p);
	quad(&p, 80, 20, 40, 40, tex, ROW_CLEAR, BUST_BLEND_OPAQUE);
	bust_gfx_submit(r, &p);
	bust_gfx_end(r);
	bust_ff_counts const n = bust_ff_stats(ff);
	CHECK(c.runs == 1 && c.s[0].texture == tex && n.too_large == 1 && n.polys == 2, "its polygon is dropped and counted (%d runs, %d too large)",
		c.runs, n.too_large);

	bust_gfx_attach_ff(r, NULL);
	bust_gfx_destroy(r);
	CHECK(c.closes == 0, "the driver stays open while the layer lives");
	bust_ff_destroy(ff);
	CHECK(c.closes == 1, "the layer's end closes it (%d)", c.closes);
}

/* Every face a driver was given, in order: its state and its corners as bust_ff_vtx, and the kind of run it came in. */
enum { TAPE = 256 };
enum { TAPE_KEPT = 512 };
typedef struct {
	bust_ff_state s[TAPE];
	bust_ff_vtx v[TAPE][4];
	u8 nverts[TAPE];
	bool whole[TAPE];
	int faces, runs, whole_runs;
	/* the corners it keeps (tape_keep), each with its scale; kept_room: how many it takes before it has no room */
	bust_ff_wvtx kept[TAPE_KEPT];
	f32 kept_sx[TAPE_KEPT], kept_sy[TAPE_KEPT];
	int kept_count, kept_room, kept_runs, kept_faces, refused, marks_wrong;
	/* the states it has ready (tape_material) and the runs it drew under one; mat_refuse: it readies none */
	bust_ff_state mat[BUST_FF_MATERIALS];
	int mat_made, mat_runs;
	bool mat_refuse;
} tape;

static void tape_run(void *const self, bust_ff_state const *const s, bust_ff_vtx const *v, int const count, u8 const *const nverts, int const faces)
{
	(void)count;
	tape *const t = self;
	t->runs++;
	for (int i = 0; i < faces && t->faces < TAPE; i++) {
		t->s[t->faces] = *s;
		t->nverts[t->faces] = nverts[i];
		t->whole[t->faces] = false;
		memset(t->v[t->faces], 0, sizeof t->v[0]);
		memcpy(t->v[t->faces++], v, nverts[i] * sizeof *v);
		v += nverts[i];
	}
}

static void tape_run_whole(void *const self, bust_ff_state const *const s, bust_ff_wvtx const *v, int const count, u8 const *const nverts, int const faces,
	f32 const sx, f32 const sy)
{
	(void)count;
	tape *const t = self;
	t->runs++;
	t->whole_runs++;
	for (int i = 0; i < faces && t->faces < TAPE; i++) {
		t->s[t->faces] = *s;
		t->nverts[t->faces] = nverts[i];
		t->whole[t->faces] = true;
		memset(t->v[t->faces], 0, sizeof t->v[0]);
		for (int k = 0; k < nverts[i]; k++, v++) {
			t->v[t->faces][k] = (bust_ff_vtx){ (f32)v->x * sx, (f32)v->y * sy, (f32)v->u, (f32)v->v, (u8)v->rgb, (u8)(v->rgb >> 8), (u8)(v->rgb >> 16), 0, 0.0f };
		}
		t->faces++;
	}
}

static int tape_keep(void *const self, bust_ff_wvtx const *const v, int const count, f32 const sx, f32 const sy)
{
	tape *const t = self;
	if (t->kept_count + count > t->kept_room || t->kept_count + count > TAPE_KEPT) {
		t->refused++;
		return -1;
	}
	int const at = t->kept_count;
	for (int i = 0; i < count; i++) {
		t->kept[at + i] = v[i];
		t->kept_sx[at + i] = sx;
		t->kept_sy[at + i] = sy;
	}
	t->kept_count += count;
	return at;
}

static void tape_run_kept(void *const self, bust_ff_state const *const s, int const *const at, u8 const *const nverts, int const faces)
{
	tape *const t = self;
	t->runs++;
	t->kept_runs++;
	for (int i = 0; i < faces && t->faces < TAPE; i++) {
		t->s[t->faces] = *s;
		t->nverts[t->faces] = nverts[i];
		t->whole[t->faces] = true;
		memset(t->v[t->faces], 0, sizeof t->v[0]);
		for (int k = 0; k < nverts[i]; k++) {
			bust_ff_wvtx const *const v = &t->kept[at[i] + k];
			if (((v->rgb & BUST_FF_KEPT_TEXTURED) != 0) != (s->texture != 0) || (v->rgb & ~(0xffffffu | BUST_FF_KEPT_TEXTURED))) {
				t->marks_wrong++;
			}
			t->v[t->faces][k] = (bust_ff_vtx){ (f32)v->x * t->kept_sx[at[i] + k], (f32)v->y * t->kept_sy[at[i] + k], (f32)v->u, (f32)v->v, (u8)v->rgb,
				(u8)(v->rgb >> 8), (u8)(v->rgb >> 16), 0, 0.0f };
		}
		t->faces++;
		t->kept_faces++;
	}
}

static bool tape_material(void *const self, int const slot, bust_ff_state const *const s)
{
	tape *const t = self;
	if (t->mat_refuse || slot < 0 || slot >= BUST_FF_MATERIALS) {
		return false;
	}
	t->mat[slot] = *s;
	t->mat_made++;
	return true;
}

static void tape_run_material(void *const self, int const slot, int const *const at, u8 const *const nverts, int const faces)
{
	tape *const t = self;
	t->mat_runs++;
	tape_run_kept(self, &t->mat[slot], at, nverts, faces);
}

enum { FACES_PLAIN, FACES_WHOLE, FACES_KEPT, FACES_READY };

/* What whole_faces saw of the ready states (FACES_READY). */
static struct { int ready, not_ready, stale_drawn; bool epoch_moved; } ready_seen;
static tape const *ready_tape;   /* the driver's tape under FACES_READY */

/* Face i of test_whole's: its state, its corners both ways, the space's scale; the corners' count. */
static int whole_face(int const i, bust_texture const *const tex, bust_ff_state *const st, bust_ff_wvtx w[4], bust_ff_vtx v[4], f32 *const sx, f32 *const sy)
{
	static u8 const blend_of[4] = { BUST_BLEND_OPAQUE, BUST_BLEND_AVG, BUST_BLEND_ADDITIVE, BUST_BLEND_OPAQUE };
	int const group = i / 5;   /* five faces of a state, then another */
	bool const textured = group % 4 != 3;
	*st = (bust_ff_state){ textured ? tex->id : 0, textured ? (u32)(group % ROWS) : 0u, blend_of[(group / 2) % 4], 0, group % 3 == 0, group % 7 == 5 };
	int const n = i % 3 == 0 ? 3 : 4;
	/* the drawing space's scale: another for a stretch in the middle, and within a state's five */
	*sx = i >= 42 && i < 63 ? 1.0f : 1.4125f;
	*sy = i >= 42 && i < 63 ? 1.0f : 1.0666667f;
	for (int k = 0; k < n; k++) {
		w[k] = (bust_ff_wvtx){ (s16)(i * 3 - 40 + k * 7), (s16)(200 - i * 2 + (k & 2) * 9), (s16)(k * 5), (s16)(i % 16),
			(u32)(i * 2) | (u32)(255 - i) << 8 | (u32)(k * 60) << 16 };
		v[k] = (bust_ff_vtx){ (f32)w[k].x * *sx, (f32)w[k].y * *sy, (f32)w[k].u, (f32)w[k].v, (u8)w[k].rgb, (u8)(w[k].rgb >> 8), (u8)(w[k].rgb >> 16), 0, 0.0f };
	}
	return n;
}

/* test_whole's faces, as bust_ff_vtx corners, or two in three on whole pixels: given with the face (FACES_WHOLE), or kept
 * ahead in five lots, each of one scale, and named by the faces (FACES_KEPT). */
static void whole_faces(bust_ff *const ff, bust_texture *const tex, int const how)
{
	static int const lot[6] = { 0, 30, 42, 63, 90, 120 };
	int place[120];
	bool const keeps = how == FACES_KEPT || how == FACES_READY;
	bust_ff_begin(ff, &(bust_ff_frame){ .w = W, .h = H });
	for (int b = 0; b < 5 && keeps; b++) {
		bust_ff_wvtx *const room = bust_ff_keep_room(ff, (lot[b + 1] - lot[b]) * 4);
		f32 sx = 1.0f, sy = 1.0f;
		int count = 0;
		for (int i = lot[b]; i < lot[b + 1] && room; i++) {
			bust_ff_state st;
			bust_ff_wvtx w[4];
			bust_ff_vtx v[4];
			int const n = whole_face(i, tex, &st, w, v, &sx, &sy);
			place[i] = count;
			if ((i / 4) % 3 == 2) {
				continue;
			}
			for (int k = 0; k < n; k++) {
				room[count] = w[k];
				room[count++].rgb |= st.texture ? BUST_FF_KEPT_TEXTURED : 0;
			}
		}
		int const base = room ? bust_ff_keep(ff, count, sx, sy) : -1;
		for (int i = lot[b]; i < lot[b + 1]; i++) {
			place[i] = base < 0 ? -1 : base + place[i];
		}
	}
	/* the kept faces of one state and one scale that follow each other, given together as the renderer gives a mesh's */
	bust_ff_state held = { 0 };
	f32 held_sx = 0.0f, held_sy = 0.0f;
	int held_at[120], held_n = 0;
	u8 held_nverts[120];
#define HELD_GIVE() do { \
		if (held_n && how == FACES_READY) {   /* as the renderer's walk gives a material's faces the driver holds */ \
			int corners = 0; \
			for (int q = 0; q < held_n; q++) { \
				corners += held_nverts[q]; \
			} \
			int const slot = bust_ff_material(ff, &held, held.texture ? tex : NULL); \
			if (slot >= 0) { \
				ready_seen.ready++; \
				bust_ff_faces_material(ff, slot, held_at, held_nverts, held_n, corners); \
			} else { \
				ready_seen.not_ready++; \
				bust_ff_faces_held(ff, &held, held_at, held_nverts, held_n, corners, held.texture ? tex : NULL); \
			} \
		} else if (held_n) { \
			bust_ff_faces_kept(ff, &held, held_at, held_nverts, held_n, held.texture ? tex : NULL, held_sx, held_sy); \
		} \
		held_n = 0; \
	} while (0)
	for (int i = 0; i < 120; i++) {
		if (i == 80) {   /* the row that held both kinds holds one: the faces after it are one run each again */
			HELD_GIVE();
			for (int e = 4; e < 8; e++) {
				tex->clut[ROW_BOTH * 256 + e] &= 0x7fff;
			}
			/* a state made ready before the row changed is none after it: its number draws nothing */
			bust_ff_state const plain_state = { 0 };
			int const before = how == FACES_READY ? bust_ff_material(ff, &plain_state, NULL) : -1;
			u32 const epoch = bust_ff_materials(ff);
			bust_ff_palette(ff, tex->id, tex, ROW_BOTH);
			if (how == FACES_READY) {
				tape const *const seen = ready_tape;
				int const faces = seen->faces;
				static int const at0[1] = { 0 };
				static u8 const three[1] = { 3 };
				ready_seen.epoch_moved = before >= 0 && bust_ff_materials(ff) != epoch;
				bust_ff_faces_material(ff, before, at0, three, 1, 3);
				ready_seen.stale_drawn += seen->faces - faces;
			}
		}
		bust_ff_state st;
		bust_ff_wvtx w[4];
		bust_ff_vtx v[4];
		f32 sx, sy;
		int const n = whole_face(i, tex, &st, w, v, &sx, &sy);
		bust_texture const *const t = st.texture ? tex : NULL;
		bool const kept = keeps && (i / 4) % 3 != 2 && place[i] >= 0;
		if (held_n && (!kept || memcmp(&st, &held, sizeof st) != 0 || sx != held_sx || sy != held_sy)) {
			HELD_GIVE();
		}
		if (kept) {
			held = st; held_sx = sx; held_sy = sy;
			held_at[held_n] = place[i];
			held_nverts[held_n++] = (u8)n;
		} else if (how == FACES_PLAIN || (i / 4) % 3 == 2) {   /* eight whole faces, then four of the other kind: inside a state's five too */
			bust_ff_face(ff, &st, v, n, t);
		} else {
			bust_ff_face_whole(ff, &st, w, n, t, sx, sy);
		}
	}
	HELD_GIVE();
#undef HELD_GIVE
	bust_ff_end(ff);
	for (int e = 4; e < 8; e++) {
		tex->clut[ROW_BOTH * 256 + e] |= 0x8000;
	}
	bust_ff_palette(ff, tex->id, tex, ROW_BOTH);
}

/* Faces on whole pixels are the faces their corners as bust_ff_vtx are: to a driver that takes such runs, and turned for
 * one that does not; and so are faces of corners kept ahead: by a driver that keeps them, by one that has room for
 * some, and by the layer for one that keeps none. */
static void test_whole(void)
{
	printf("test: the faces on whole pixels\n");
	bust_texture tex;
	memset(&tex, 0, sizeof tex);
	tex.id = 7;
	tex.w = tex.h = TEX;
	tex.index = calloc(TEX * TEX, 1);
	tex.clut_count = ROWS;
	tex.clut = calloc((size_t)ROWS * 256, sizeof(u16));
	for (int i = 1; i < 8; i++) {
		tex.clut[ROW_BOTH * 256 + i] = (u16)(i | (i >= 4 ? 0x8000 : 0));
		tex.clut[ROW_CLEAR * 256 + i] = (u16)i;
		tex.clut[ROW_SET * 256 + i] = (u16)(i | 0x8000);
	}
	static tape plain, both, turned, keeper, part, layer, ready, unready;
	memset(&plain, 0, sizeof plain); memset(&both, 0, sizeof both); memset(&turned, 0, sizeof turned);
	memset(&keeper, 0, sizeof keeper); memset(&part, 0, sizeof part); memset(&layer, 0, sizeof layer);
	memset(&ready, 0, sizeof ready); memset(&unready, 0, sizeof unready);
	keeper.kept_room = ready.kept_room = unready.kept_room = TAPE_KEPT;
	unready.mat_refuse = true;
	part.kept_room = 150;
	bust_ff *const a = bust_ff_create(&(bust_ff_driver){ .self = &plain, .run = tape_run });
	bust_ff *const b = bust_ff_create(&(bust_ff_driver){ .self = &both, .run = tape_run, .run_whole = tape_run_whole });
	bust_ff *const c = bust_ff_create(&(bust_ff_driver){ .self = &turned, .run = tape_run });
	bust_ff *const d = bust_ff_create(&(bust_ff_driver){ .self = &keeper, .run = tape_run, .run_whole = tape_run_whole, .keep = tape_keep,
		.run_kept = tape_run_kept });
	bust_ff *const e = bust_ff_create(&(bust_ff_driver){ .self = &part, .run = tape_run, .keep = tape_keep, .run_kept = tape_run_kept });
	bust_ff *const g = bust_ff_create(&(bust_ff_driver){ .self = &layer, .run = tape_run, .run_whole = tape_run_whole });
	bust_ff *const h = bust_ff_create(&(bust_ff_driver){ .self = &ready, .run = tape_run, .keep = tape_keep, .run_kept = tape_run_kept,
		.material = tape_material, .run_material = tape_run_material });
	bust_ff *const u = bust_ff_create(&(bust_ff_driver){ .self = &unready, .run = tape_run, .keep = tape_keep, .run_kept = tape_run_kept,
		.material = tape_material, .run_material = tape_run_material });
	whole_faces(a, &tex, FACES_PLAIN);
	whole_faces(b, &tex, FACES_WHOLE);
	whole_faces(c, &tex, FACES_WHOLE);
	whole_faces(d, &tex, FACES_KEPT);
	whole_faces(e, &tex, FACES_KEPT);
	whole_faces(g, &tex, FACES_KEPT);
	memset(&ready_seen, 0, sizeof ready_seen);
	ready_tape = &ready;
	whole_faces(h, &tex, FACES_READY);
	int const made = ready_seen.ready, not_made = ready_seen.not_ready;
	bool const moved = ready_seen.epoch_moved;
	int const stale = ready_seen.stale_drawn;
	ready_tape = &unready;
	whole_faces(u, &tex, FACES_READY);
	bust_ff_counts const ca = bust_ff_stats(a), cb = bust_ff_stats(b), cc = bust_ff_stats(c);
	CHECK(plain.faces > 100 && plain.faces < TAPE, "the faces reach the driver (%d)", plain.faces);
	CHECK(ca.split > 0 && ca.polys == 120, "some are two runs (%d of %d)", ca.split, ca.polys);
	CHECK(cb.polys == ca.polys && cb.split == ca.split && cb.vertices == ca.vertices && cc.vertices == ca.vertices && cc.split == ca.split,
		"the counts are the same either way");
	CHECK(both.whole_runs > 0 && both.whole_runs < both.runs && turned.whole_runs == 0, "a driver that takes whole runs gets them (%d of %d)",
		both.whole_runs, both.runs);
	CHECK(both.runs > plain.runs, "the two kinds of face do not share a run (%d runs against %d)", both.runs, plain.runs);
	bust_ff_counts const cd = bust_ff_stats(d), ce = bust_ff_stats(e), cg = bust_ff_stats(g);
	CHECK(cd.polys == ca.polys && cd.split == ca.split && cd.vertices == ca.vertices && ce.vertices == ca.vertices && ce.split == ca.split
		&& cg.vertices == ca.vertices && cg.split == ca.split, "nor do kept corners change the counts");
	CHECK(keeper.kept_faces > 60 && keeper.refused == 0 && keeper.whole_runs == 0, "a driver that keeps corners draws the faces from them (%d faces, %d runs)",
		keeper.kept_faces, keeper.kept_runs);
	CHECK(part.kept_faces > 0 && part.kept_faces < keeper.kept_faces && part.refused > 0, "one without room for all draws the first from them (%d faces)",
		part.kept_faces);
	CHECK(layer.kept_faces == 0 && layer.whole_runs > 0, "and for one that keeps none the layer gives them as whole runs (%d)", layer.whole_runs);
	CHECK(keeper.marks_wrong == 0 && part.marks_wrong == 0, "a kept corner says whether its face is textured, and no more");
	bust_ff_counts const ch = bust_ff_stats(h), cu = bust_ff_stats(u);
	CHECK(made > 10 && not_made > 0 && ready.mat_runs == made && ready.mat_made >= made, "the states of one run are made ready and the others are not (%d and %d; %d runs under one)",
		made, not_made, ready.mat_runs);
	CHECK(moved && stale == 0, "a palette row's change leaves none ready: the number of one made before draws nothing (%d faces)", stale);
	CHECK(unready.mat_runs == 0 && unready.kept_faces == ready.kept_faces, "a driver that readies none draws the same faces under their states (%d)",
		unready.kept_faces);
	CHECK(ch.polys == cd.polys && ch.split == cd.split && ch.vertices == cd.vertices && ch.runs == cu.runs && cu.vertices == cd.vertices,
		"and the counts are those of the kept faces");
	static char const *const name[7] = { "given whole", "turned by the layer", "kept by the driver", "kept by the driver while it had room", "kept by the layer",
		"held by the driver under ready states", "held by a driver that readies none" };
	tape const *const other[7] = { &both, &turned, &keeper, &part, &layer, &ready, &unready };
	for (int k = 0; k < 7; k++) {
		tape const *const o = other[k];
		int bad = o->faces != plain.faces;
		for (int i = 0; i < plain.faces && !bad; i++) {
			bad = memcmp(&o->s[i], &plain.s[i], sizeof plain.s[i]) != 0 || o->nverts[i] != plain.nverts[i]
				|| memcmp(o->v[i], plain.v[i], sizeof plain.v[i]) != 0;
			if (bad) {
				printf("  face %d differs\n", i);
			}
		}
		CHECK(!bad, "%s: every face's state and corners are the plain faces'", name[k]);
	}
	bust_ff_destroy(a); bust_ff_destroy(b); bust_ff_destroy(c); bust_ff_destroy(d); bust_ff_destroy(e); bust_ff_destroy(g);
	bust_ff_destroy(h); bust_ff_destroy(u);
	free(tex.index); free(tex.clut);
}

/* A plane of 16 colours under a driver that reads four bits a texel: held that way alone, and every write, copy, read and
 * revert gives the texels a renderer holding bytes gives. */
static u32 small_texture(bust_renderer *const r, int const w, int const h)
{
	bust_texture t;
	memset(&t, 0, sizeof t);
	t.w = (u32)w; t.h = (u32)h;
	t.index = malloc((size_t)w * h);
	for (int i = 0; i < w * h; i++) {
		t.index[i] = (u8)((i * 7 + i / w * 3) % 16);
	}
	t.clut_count = 2;
	t.clut = calloc(2 * 256, sizeof(u16));
	for (int i = 1; i < 16; i++) {
		t.clut[i] = (u16)(i * 0x421); t.clut[256 + i] = (u16)(0x8000 | i);
	}
	return bust_gfx_upload_texture(r, &t);
}

static bool same_texels(bust_renderer *const a, u32 const ta, bust_renderer *const b, u32 const tb, int const w, int const h)
{
	u8 *const x = calloc((size_t)w * h, 1), *const y = calloc((size_t)w * h, 1);
	bool const ok = bust_gfx_texture_read_block(a, ta, 0, 0, w, h, x) && bust_gfx_texture_read_block(b, tb, 0, 0, w, h, y)
		&& !memcmp(x, y, (size_t)w * h);
	free(x); free(y);
	return ok;
}

static void test_nibble_planes(void)
{
	printf("test: a plane of four bits a texel\n");
	enum { TW = 37, TH = 21 };
	recorder c;
	memset(&c, 0, sizeof c);
	bust_ff_driver const d = { .self = &c, .caps = { .nibble_planes = true }, .texture = rec_texture, .texels = rec_texels, .palette = rec_palette,
		.begin = rec_begin, .run = rec_run, .end = rec_end, .read = rec_read };
	bust_ff *const ff = bust_ff_create(&d);
	bust_renderer *const plain = bust_gfx_create(W, H), *const chip = bust_gfx_create(W, H);
	u32 const before = small_texture(chip, TW, TH);
	bust_gfx_texture_keep(chip, before);   /* as a back end before this one had it kept */
	bust_gfx_attach_ff(chip, ff);
	u32 const pt[2] = { small_texture(plain, TW, TH), small_texture(plain, TW, TH) };
	u32 const ct[2] = { before, small_texture(chip, TW, TH) };
	u8 block[9 * 5], wide[9 * 5];
	for (int i = 0; i < 9 * 5; i++) {
		block[i] = (u8)(15 - i % 16); wide[i] = (u8)(i * 5);
	}
	for (int k = 0; k < 2; k++) {
		bust_texture const *t = bust_gfx_texture_palette(chip, ct[k]);
		CHECK(t && t->nib && !t->index, "texture %d is held as four bits a texel, its bytes gone", k);
		CHECK(same_texels(plain, pt[k], chip, ct[k], TW, TH), "texture %d: the texels read back are the upload's", k);
		CHECK(bust_gfx_texture_write_block(plain, pt[k], 28, 3, block, 9, 9, 5) && bust_gfx_texture_write_block(chip, ct[k], 28, 3, block, 9, 9, 5)
			&& same_texels(plain, pt[k], chip, ct[k], TW, TH), "texture %d: a block written at an odd column, to the last one", k);
		CHECK(bust_gfx_texture_copy_block(plain, pt[k], 1, 2, 4, 3, 30, 15) && bust_gfx_texture_copy_block(chip, ct[k], 1, 2, 4, 3, 30, 15)
			&& same_texels(plain, pt[k], chip, ct[k], TW, TH), "texture %d: a block copied over itself, downwards", k);
		CHECK(bust_gfx_texture_copy_block(plain, pt[k], 5, 6, 2, 1, 30, 14) && bust_gfx_texture_copy_block(chip, ct[k], 5, 6, 2, 1, 30, 14)
			&& same_texels(plain, pt[k], chip, ct[k], TW, TH), "texture %d: and upwards", k);
		t = bust_gfx_texture_palette(chip, ct[k]);
		CHECK(t && t->nib && !t->index, "texture %d: written and copied as it is held", k);
		CHECK(bust_gfx_texture_revert(plain, pt[k]) && bust_gfx_texture_revert(chip, ct[k]) && same_texels(plain, pt[k], chip, ct[k], TW, TH),
			"texture %d: reverted to the upload", k);
		CHECK(bust_gfx_texture_write_block(plain, pt[k], 2, 2, wide, 9, 9, 5) && bust_gfx_texture_write_block(chip, ct[k], 2, 2, wide, 9, 9, 5)
			&& same_texels(plain, pt[k], chip, ct[k], TW, TH), "texture %d: a block of indices past 15 makes it bytes", k);
		t = bust_gfx_texture_palette(chip, ct[k]);
		CHECK(t && t->index && !t->nib, "texture %d: and it is held as bytes", k);
		CHECK(bust_gfx_texture_revert(plain, pt[k]) && bust_gfx_texture_revert(chip, ct[k]) && same_texels(plain, pt[k], chip, ct[k], TW, TH),
			"texture %d: reverted to the upload from there", k);
	}
	/* two frames unread: the bytes go again */
	for (int f = 0; f < 3; f++) {
		bust_gfx_begin(chip, 0);
		bust_gfx_end(chip);
	}
	bust_texture const *const t = bust_gfx_texture_palette(chip, ct[1]);
	CHECK(t && t->nib && !t->index, "a plane brought back once is four bits a texel again two frames on");
	CHECK(same_texels(plain, pt[1], chip, ct[1], TW, TH), "with the same texels");
	bust_gfx_attach_ff(chip, NULL);
	bust_texture const *const u = bust_gfx_texture_palette(chip, ct[1]);
	CHECK(u && u->index && !u->nib, "without the driver the planes are bytes");
	CHECK(same_texels(plain, pt[1], chip, ct[1], TW, TH), "the same ones");
	bust_ff_destroy(ff);
	bust_gfx_destroy(plain);
	bust_gfx_destroy(chip);
}

/* A plane of bytes under a driver that cannot read it where the renderer holds it and keeps a copy of its own (rows of
 * another length), which it can give back: the renderer's plane goes two frames after the upload; a read brings it back
 * from the driver's copy, the same texels, and it stays from then on; a plane asked to be kept stays from the start. */
enum { COPIES = 8, COPY_PAD = 11 };
typedef struct {
	u8 *copy[COPIES];
	u32 w[COPIES], h[COPIES];
	int reads, lost;
} copier;

static void cop_texture(void *const self, u32 const id, bust_texture const *const t)
{
	copier *const c = self;
	if (id >= COPIES) {
		return;
	}
	if (t && !t->index && !t->nib && c->copy[id] && c->w[id] == t->w && c->h[id] == t->h) {
		return;   /* the renderer's plane was given up to this copy */
	}
	free(c->copy[id]);
	c->copy[id] = NULL;
	if (!t || t->nib) {
		return;
	}
	if (!t->index) {
		c->lost++;
		return;
	}
	c->w[id] = t->w; c->h[id] = t->h;
	c->copy[id] = calloc((size_t)(t->w + COPY_PAD) * t->h, 1);
	for (u32 y = 0; y < t->h; y++) {
		memcpy(c->copy[id] + (size_t)y * (t->w + COPY_PAD), t->index + (size_t)y * t->w, t->w);
	}
}

static void cop_texels(void *const self, u32 const id, bust_texture const *const t, int const x, int const y, int const w, int const h)
{
	copier *const c = self;
	if (id >= COPIES || !c->copy[id] || !t->index) {
		c->lost++;
		return;
	}
	for (int j = y; j < y + h; j++) {
		memcpy(c->copy[id] + (size_t)j * (t->w + COPY_PAD) + (size_t)x, t->index + (size_t)j * t->w + (size_t)x, (size_t)w);
	}
}

static bool cop_read(void *const self, u32 const id, u8 *const out)
{
	copier *const c = self;
	if (id >= COPIES || !c->copy[id]) {
		return false;
	}
	if (out) {
		c->reads++;
		for (u32 y = 0; y < c->h[id]; y++) {
			memcpy(out + (size_t)y * c->w[id], c->copy[id] + (size_t)y * (c->w[id] + COPY_PAD), c->w[id]);
		}
	}
	return true;
}

static u32 wide_texture(bust_renderer *const r, int const w, int const h)
{
	bust_texture t;
	memset(&t, 0, sizeof t);
	t.w = (u32)w; t.h = (u32)h;
	t.index = malloc((size_t)w * h);
	for (int i = 0; i < w * h; i++) {
		t.index[i] = (u8)((i * 7 + i / w * 3) % 200);
	}
	t.clut_count = 1;
	t.clut = calloc(256, sizeof(u16));
	for (int i = 1; i < 256; i++) {
		t.clut[i] = (u16)(i * 0x21);
	}
	return bust_gfx_upload_texture(r, &t);
}

static bool copy_is(copier const *const c, bust_renderer *const r, u32 const id, int const w, int const h)
{
	u8 *const x = calloc((size_t)w * h, 1);
	bool ok = bust_gfx_texture_read_block(r, id, 0, 0, w, h, x) && id < COPIES && c->copy[id];
	for (int y = 0; ok && y < h; y++) {
		ok = !memcmp(x + (size_t)y * w, c->copy[id] + (size_t)y * (w + COPY_PAD), (size_t)w);
	}
	free(x);
	return ok;
}

static void frames(bust_renderer *const r, int const n)
{
	for (int f = 0; f < n; f++) {
		bust_gfx_begin(r, 0);
		bust_gfx_end(r);
	}
}

static void test_copied_planes(void)
{
	printf("test: a plane of bytes the driver holds a copy of\n");
	enum { TW = 37, TH = 21 };
	copier c;
	memset(&c, 0, sizeof c);
	bust_ff_driver const d = { .self = &c, .caps = { .nibble_planes = true }, .texture = cop_texture, .texels = cop_texels, .texture_read = cop_read };
	bust_ff *const ff = bust_ff_create(&d);
	bust_renderer *const plain = bust_gfx_create(W, H), *const chip = bust_gfx_create(W, H);
	bust_gfx_attach_ff(chip, ff);
	u32 const pt = wide_texture(plain, TW, TH), gone = wide_texture(chip, TW, TH), kept = wide_texture(chip, TW, TH), few = small_texture(chip, TW, TH);
	bust_gfx_texture_keep(chip, kept);
	bust_texture const *t = bust_gfx_texture_palette(chip, gone);
	CHECK(t && t->index && !t->nib, "a plane of indices past 15 is held as bytes");
	frames(chip, 3);
	t = bust_gfx_texture_palette(chip, gone);
	CHECK(t && !t->index && !t->nib && t->clut, "two frames unread, the renderer's plane is gone: the driver's copy is the one");
	t = bust_gfx_texture_palette(chip, kept);
	CHECK(t && t->index, "a plane asked to be kept stays");
	t = bust_gfx_texture_palette(chip, few);
	CHECK(t && t->nib && !t->index, "a plane of 16 colours is four bits a texel, as without the copies");
	CHECK(c.reads == 0, "nothing was read back yet (%d)", c.reads);
	CHECK(same_texels(plain, pt, chip, gone, TW, TH) && c.reads == 1, "a read brings it back from the driver's copy, the upload's texels (%d reads)", c.reads);
	frames(chip, 3);
	t = bust_gfx_texture_palette(chip, gone);
	CHECK(t && t->index, "a plane read back once stays");
	u8 block[9 * 5];
	for (int i = 0; i < 9 * 5; i++) {
		block[i] = (u8)(250 - i);
	}
	CHECK(bust_gfx_texture_write_block(plain, pt, 28, 3, block, 9, 9, 5) && bust_gfx_texture_write_block(chip, gone, 28, 3, block, 9, 9, 5)
		&& same_texels(plain, pt, chip, gone, TW, TH) && copy_is(&c, chip, gone, TW, TH), "a block written into it reaches the driver's copy");
	CHECK(bust_gfx_texture_revert(plain, pt) && bust_gfx_texture_revert(chip, gone) && same_texels(plain, pt, chip, gone, TW, TH)
		&& copy_is(&c, chip, gone, TW, TH), "and a revert gives the upload back, in both");
	/* a plane given up, then written without a read first */
	u32 const late = wide_texture(chip, TW, TH), plate = wide_texture(plain, TW, TH);
	frames(chip, 3);
	t = bust_gfx_texture_palette(chip, late);
	CHECK(t && !t->index, "another plane given up");
	CHECK(bust_gfx_texture_write_block(plain, plate, 0, 0, block, 9, 9, 5) && bust_gfx_texture_write_block(chip, late, 0, 0, block, 9, 9, 5)
		&& same_texels(plain, plate, chip, late, TW, TH) && copy_is(&c, chip, late, TW, TH), "a block written into a plane given up: the rest is the upload's");
	CHECK(bust_gfx_texture_revert(plain, plate) && bust_gfx_texture_revert(chip, late) && same_texels(plain, plate, chip, late, TW, TH)
		&& copy_is(&c, chip, late, TW, TH), "and its revert too");
	/* the driver goes: every plane is the renderer's again */
	u32 const last = wide_texture(chip, TW, TH);
	frames(chip, 3);
	bust_gfx_attach_ff(chip, NULL);
	t = bust_gfx_texture_palette(chip, last);
	CHECK(t && t->index, "without the driver a plane given up is bytes here again");
	CHECK(same_texels(plain, pt, chip, last, TW, TH), "the upload's");
	CHECK(c.lost == 0, "the driver was never given a texture without texels it had no copy of (%d)", c.lost);
	bust_ff_destroy(ff);
	bust_gfx_destroy(plain);
	bust_gfx_destroy(chip);
	for (int i = 0; i < COPIES; i++) {
		free(c.copy[i]);
	}
}

int main(void)
{
	static u16 const both[256] = { 0, 0x0001, 0x8001 }, clear[256] = { 0, 0x0001 }, set[256] = { 0x8000 }, none[256] = { 0 };
	CHECK(bust_ff_row_kinds(both) == (BUST_FF_CLEAR | BUST_FF_SET) && bust_ff_row_kinds(clear) == BUST_FF_CLEAR
		&& bust_ff_row_kinds(set) == BUST_FF_SET && bust_ff_row_kinds(none) == 0, "a palette row's kinds");
	static u8 const texels[12] = { 1, 2, 3, 0, 1, 2, 3, 254, 1, 2, 3, 255 };
	CHECK(bust_ff_direct_kinds(texels, 1) == 0 && bust_ff_direct_kinds(texels, 2) == BUST_FF_SET
		&& bust_ff_direct_kinds(texels, 3) == (BUST_FF_CLEAR | BUST_FF_SET) && bust_ff_direct_kinds(texels + 8, 1) == BUST_FF_CLEAR, "a direct plane's kinds");
	static u16 const row[256] = { 0, 0x0001, 0x8000, 0xffff, 0x7c00, 0x83e0 };
	u32 words[256];
	bust_ff_row_8888(row, words);
	CHECK(words[0] == 0 && words[1] == 0xff000008u && words[2] == 0x80000000u && words[3] == 0x80ffffffu && words[4] == 0xffff0000u
		&& words[5] == 0x8000ff00u && words[6] == 0, "a palette row as 8888, the kind in the alpha");
	bust_ff_direct_8888(texels, words, 3);
	CHECK(words[0] == 0 && words[1] == 0x80030201u && words[2] == 0xff030201u, "a direct plane as 8888, the kind in the alpha");
	test_runs();
	test_nibble_planes();
	test_copied_planes();
	test_frames();
	test_whole();
	for (int k = 0; k < 4; k++) {
		test_picture(k & 1, k >> 1);
	}
	printf(failures ? "%d FAILED\n" : "all ok\n", failures);
	return failures != 0;
}
