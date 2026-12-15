/* test_upscale.c — TEXTURE UPSCALING's scaler (src/gfx/upscale.h): a flat plane stays flat, every new texel is its
 * texel's index or one of its four neighbours' (so a polygon's kinds of texel grow by one texel at most), a 45-degree
 * stair is cut along its diagonal at 2X, 3X and 4X, two indices alike under one palette row but not another are an edge,
 * a rectangle scaled alone matches the same part of the whole plane, and wrong arguments are refused (EDGE). Every
 * method at every scale: a flat plane stays flat, every new texel is its texel's index or a 4-neighbour's
 * (CONTOUR's: one of the eight around it), a block changed reaches no texel past bust_upscale_reach, a stair is not left as
 * blocks, and a rectangle matches the whole plane. ADAPTIVE: like colours are left uncut and hard ones cut by the palette
 * rows a cell is drawn with, specks are detail, the blends ride above the indices of a classed plane alone; live cells are
 * left as they are and decide nothing around them. A letter sheet: an edge drawn softened is cut where the softening puts
 * it, and a gradient keeps its colours. No disc needed.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/gfx/upscale.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

enum { W = 16, H = 16 };

static u8 g_index[W * H];
static u16 g_clut[2 * 256];

static void make(bust_texture *const t, int const rows)
{
	memset(t, 0, sizeof *t);
	t->w = W; t->h = H; t->index = g_index; t->clut = g_clut; t->clut_count = (u32)rows;
}

static int wrapi(int v, int n) { v %= n; return v < 0 ? v + n : v; }

static void check_flat(void)
{
	bust_texture t;
	memset(g_index, 3, sizeof g_index);
	memset(g_clut, 0, sizeof g_clut);
	g_clut[3] = 0x1234;
	make(&t, 1);
	for (int s = 2; s <= BUST_UPSCALE_MAX; s++) {
		u8 *const p = bust_upscale_plane(&t, BUST_UPSCALE_EDGE, s);
		CHECK(p != NULL, "flat %dX: no plane", s);
		if (!p) {
			continue;
		}
		int other = 0;
		for (int i = 0; i < W * H * s * s; i++) {
			other += p[i] != 3;
		}
		CHECK(other == 0, "flat %dX: %d texels changed", s, other);
		bust_free(p);
	}
}

/* A plane of four colours in blobs, lines and stairs (a fixed pattern), with entry 0 transparent. */
static void make_pattern(void)
{
	u32 seed = 12345;
	for (int y = 0; y < H; y++) {
		for (int x = 0; x < W; x++) {
			seed = seed * 1103515245u + 12345u;
			int v = (x + y) / 5 % 3 + 1;
			if (((seed >> 16) & 7) == 0) {
				v = (int)((seed >> 20) & 3);
			}
			if (x > 9 && y > 2 && y < 7) {
				v = 0;
			}
			g_index[y * W + x] = (u8)v;
		}
	}
	memset(g_clut, 0, sizeof g_clut);
	g_clut[1] = 0x7fff; g_clut[2] = 0x001f; g_clut[3] = 0x03e0;
}

static void check_neighbours(void)
{
	bust_texture t;
	make_pattern();
	make(&t, 1);
	for (int s = 2; s <= BUST_UPSCALE_MAX; s++) {
		u8 *const p = bust_upscale_plane(&t, BUST_UPSCALE_EDGE, s);
		CHECK(p != NULL, "pattern %dX: no plane", s);
		if (!p) {
			continue;
		}
		int bad = 0, changed = 0;
		for (int y = 0; y < H * s; y++) {
			for (int x = 0; x < W * s; x++) {
				int const tx = x / s, ty = y / s, v = p[y * W * s + x];
				int const own = g_index[ty * W + tx];
				changed += v != own;
				bool ok = v == own;
				int const n[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
				for (int k = 0; k < 4 && !ok; k++) {
					ok = v == g_index[wrapi(ty + n[k][1], H) * W + wrapi(tx + n[k][0], W)];
				}
				bad += !ok;
			}
		}
		CHECK(bad == 0, "pattern %dX: %d new texels from outside the four neighbours", s, bad);
		CHECK(changed > 0, "pattern %dX: nothing cut", s);
		/* a rectangle alone, at the edge and inside: the same as the whole plane's part */
		int const rects[3][4] = { { 0, 0, 5, 4 }, { 6, 7, 3, 5 }, { 11, 12, 5, 4 } };
		for (int r = 0; r < 3; r++) {
			int const rx = rects[r][0], ry = rects[r][1], rw = rects[r][2], rh = rects[r][3];
			u8 part[W * H * BUST_UPSCALE_MAX * BUST_UPSCALE_MAX];
			bool const ok = bust_upscale_rect(&t, BUST_UPSCALE_EDGE, s, rx, ry, rw, rh, part, (size_t)rw * s);
			CHECK(ok, "rect %d at %dX refused", r, s);
			int diff = 0;
			for (int y = 0; ok && y < rh * s; y++) {
				diff += memcmp(part + y * rw * s, p + (ry * s + y) * W * s + rx * s, (size_t)rw * s) != 0;
			}
			CHECK(diff == 0, "rect %d at %dX: %d rows differ from the whole plane's", r, s, diff);
		}
		bust_free(p);
	}
}

/* Colour 1 where x + y < 8 (and its wrapped copies), 2 elsewhere: a stair down to the right. */
static void make_stair(void)
{
	for (int y = 0; y < H; y++) {
		for (int x = 0; x < W; x++) {
			g_index[y * W + x] = (u8)(x + y < 8 || x + y >= 24 ? 1 : 2);
		}
	}
}

static void check_stair(void)
{
	bust_texture t;
	make_stair();
	memset(g_clut, 0, sizeof g_clut);
	g_clut[1] = 0x7fff; g_clut[2] = 0x001f;
	make(&t, 1);
	/* the new texels of the stair's texel (3, 4) (colour 1, its right and lower neighbours 2) taken by colour 2: those
	 * past the line through the midpoints of its right and lower sides, half on the line counted in */
	int const want[BUST_UPSCALE_MAX + 1] = { 0, 0, 1, 1, 3 };
	for (int s = 2; s <= BUST_UPSCALE_MAX; s++) {
		u8 *const p = bust_upscale_plane(&t, BUST_UPSCALE_EDGE, s);
		if (!p) {
			CHECK(false, "stair %dX: no plane", s);
			continue;
		}
		int taken = 0, beyond = 0;
		for (int j = 0; j < s; j++) {
			for (int i = 0; i < s; i++) {
				int const v = p[(4 * s + j) * W * s + 3 * s + i];
				taken += v == 2;
				/* past the line x + y = 1.5 (in texels) by the new texel's centre */
				beyond += v == 2 && (2 * i + 1) + (2 * j + 1) < 3 * s - 0;
			}
		}
		CHECK(taken == want[s], "stair %dX: %d new texels cut, want %d", s, taken, want[s]);
		CHECK(beyond == 0, "stair %dX: %d cut texels before the diagonal", s, beyond);
		/* and the texel after it on the stair, (4, 4), colour 2: its upper left corner takes colour 1 */
		CHECK(p[(4 * s) * W * s + 4 * s] == 1, "stair %dX: the next texel's corner not cut", s);
		bust_free(p);
	}
}

/* Indices 1 and 2 the same colour in row 0 but not in row 1: still an edge. The same in both: none. */
static void check_rows(void)
{
	bust_texture t;
	make_stair();
	memset(g_clut, 0, sizeof g_clut);
	g_clut[1] = 0x7fff; g_clut[2] = 0x7fff;
	g_clut[256 + 1] = 0x001f; g_clut[256 + 2] = 0x7c00;
	make(&t, 2);
	u8 *p = bust_upscale_plane(&t, BUST_UPSCALE_EDGE, 2);
	CHECK(p && p[(4 * 2 + 1) * W * 2 + 3 * 2 + 1] == 2, "rows: an edge under row 1 alone not cut");
	bust_free(p);
	make(&t, 1);
	p = bust_upscale_plane(&t, BUST_UPSCALE_EDGE, 2);
	CHECK(p && p[(4 * 2 + 1) * W * 2 + 3 * 2 + 1] == 1, "rows: two indices of one colour cut");
	bust_free(p);
}

static void check_refusals(void)
{
	bust_texture t;
	make_pattern();
	make(&t, 1);
	u8 out[16];
	CHECK(!bust_upscale_plane(&t, BUST_UPSCALE_EDGE, 1), "scale 1 taken");
	CHECK(!bust_upscale_plane(&t, BUST_UPSCALE_EDGE, BUST_UPSCALE_MAX + 1), "scale past the top taken");
	CHECK(!bust_upscale_rect(&t, BUST_UPSCALE_EDGE, 2, W - 1, 0, 2, 1, out, 4), "a rectangle past the edge taken");
	t.direct = true;
	CHECK(!bust_upscale_plane(&t, BUST_UPSCALE_EDGE, 2), "a direct texture taken");
}

static void check_methods(void)
{
	static char const *const names[BUST_UPSCALE_METHODS] = { "ADAPTIVE", "EDGE", "SCALE", "MMPX", "SMOOTH", "CONTOUR" };
	bust_texture t;
	for (int m = 0; m < BUST_UPSCALE_METHODS; m++) {
		printf("test: %s\n", names[m]);
		for (int s = 2; s <= BUST_UPSCALE_MAX; s++) {
			size_t const n = (size_t)W * s * H * s;
			/* flat */
			memset(g_index, 3, sizeof g_index);
			memset(g_clut, 0, sizeof g_clut);
			g_clut[3] = 0x1234;
			make(&t, 1);
			u8 *p = bust_upscale_plane(&t, m, s);
			CHECK(p != NULL, "%s %dX: no plane", names[m], s);
			for (size_t i = 0; p && i < n; i++) {
				if (p[i] != 3) {
					CHECK(false, "%s %dX: a flat plane not flat at %zu", names[m], s, i); break;
				}
			}
			bust_free(p);
			/* the pattern: only the texture's own indices, each its texel's or a 4-neighbour's */
			make_pattern();
			g_clut[0] = 0; g_clut[1] = 0x7fff; g_clut[2] = 0x001f; g_clut[3] = 0x83e0;
			make(&t, 1);
			p = bust_upscale_plane(&t, m, s);
			int bad = 0;
			for (int y = 0; p && y < H * s; y++) {
				for (int x = 0; x < W * s; x++) {
					int const v = p[(size_t)y * W * s + (size_t)x], tx = x / s, ty = y / s;
					bool near = false;
					for (int k = 0; k < 9; k++) {
						int const dx = k % 3 - 1, dy = k / 3 - 1;
						if (dx && dy && m != BUST_UPSCALE_CONTOUR) {
							continue;   /* CONTOUR's may come from a diagonal neighbour */
						}
						near = near || g_index[wrapi(ty + dy, H) * W + wrapi(tx + dx, W)] == v;
					}
					bad += !near;
				}
			}
			CHECK(p && !bad, "%s %dX: %d new texels neither their texel's index nor a neighbour's", names[m], s, bad);
			/* a rectangle alone, the same as the whole plane's part */
			int const rx = 5, ry = 3, rw = 6, rh = 7;
			u8 part[6 * 4 * 7 * 4];
			bool const ok = bust_upscale_rect(&t, m, s, rx, ry, rw, rh, part, (size_t)rw * s);
			bool same = ok && p;
			for (int y = 0; same && y < rh * s; y++) {
				same = !memcmp(part + (size_t)y * rw * s, p + (size_t)(ry * s + y) * W * s + (size_t)rx * s, (size_t)rw * s);
			}
			CHECK(same, "%s %dX: a rectangle differs from the whole plane's", names[m], s);
			/* a texel changed: only the new texels within the method's reach of it change (what a block written in a round
			 * scales again) */
			if (m == BUST_UPSCALE_ADAPTIVE || m == BUST_UPSCALE_EDGE || m == BUST_UPSCALE_SMOOTH || m == BUST_UPSCALE_CONTOUR) {
				int const cx = 8, cy = 8, reach = bust_upscale_reach(m);
				u8 const was = g_index[cy * W + cx];
				int far = 0;
				for (int v = 0; v < 4; v++) {
					g_index[cy * W + cx] = (u8)v;
					u8 *const now = bust_upscale_plane(&t, m, s);
					for (int y = 0; p && now && y < H * s; y++) {
						for (int x = 0; x < W * s; x++) {
							far += now[(size_t)y * W * s + (size_t)x] != p[(size_t)y * W * s + (size_t)x]
								&& (x / s < cx - reach || x / s > cx + reach || y / s < cy - reach || y / s > cy + reach);
						}
					}
					bust_free(now);
				}
				g_index[cy * W + cx] = was;
				CHECK(far == 0, "%s %dX: %d new texels past the reach changed", names[m], s, far);
			}
			bust_free(p);
			/* the stair: some new texel takes the other side's index */
			make_stair();
			memset(g_clut, 0, sizeof g_clut);
			g_clut[1] = 0x7fff; g_clut[2] = 0x001f;
			make(&t, 1);
			p = bust_upscale_plane(&t, m, s);
			int smoothed = 0;
			for (int y = 0; p && y < H * s; y++) {
				for (int x = 0; x < W * s; x++) {
					smoothed += p[(size_t)y * W * s + (size_t)x] != g_index[(y / s) * W + x / s];
				}
			}
			CHECK(smoothed > 0, "%s %dX: the stair left as blocks", names[m], s);
			bust_free(p);
		}
	}
}

/* How many new texels of the plane differ from their texel's index (the low four bits where `classed`). */
static int cut_texels(u8 const *const p, int const s, bool const classed)
{
	int n = 0;
	for (int y = 0; p && y < H * s; y++) {
		for (int x = 0; x < W * s; x++) {
			n += (p[(size_t)y * W * s + (size_t)x] & (classed ? BUST_UPSCALE_INDEX_MASK : 255)) != g_index[(y / s) * W + x / s];
		}
	}
	return n;
}

/* ADAPTIVE: a stair between two like colours is left to the filter, a hard one is cut; the palette rows a cell is drawn
 * with decide which it is; a patch of specks is detail, uncut, its blend above its indices in a classed plane, and no
 * blend is written over 8-bit art or an unclassed plane. */
static void check_adaptive(void)
{
	printf("test: ADAPTIVE's classes and rows\n");
	bust_texture t;
	u32 cells[(W / 4) * (H / 4)];
	for (int s = 2; s <= BUST_UPSCALE_MAX; s++) {
		/* the stair, its two colours alike under row 0 and far apart under row 1 */
		make_stair();
		memset(g_clut, 0, sizeof g_clut);
		g_clut[1] = 0x4210; g_clut[2] = 0x4631;
		g_clut[256 + 1] = 0x7fff; g_clut[256 + 2] = 0x001f;
		make(&t, 2);
		u8 *p = bust_upscale_plane(&t, BUST_UPSCALE_ADAPTIVE, s);
		CHECK(cut_texels(p, s, false) > 0, "ADAPTIVE %dX: a stair hard under one of its rows not cut without the cells", s);
		bust_free(p);
		for (size_t i = 0; i < sizeof cells / sizeof cells[0]; i++) {
			cells[i] = 1u << 0;
		}
		t.row_cells = cells;
		p = bust_upscale_plane(&t, BUST_UPSCALE_ADAPTIVE, s);
		CHECK(p && cut_texels(p, s, false) == 0, "ADAPTIVE %dX: a stair of two like colours cut (%d new texels) under the row it is drawn with", s, cut_texels(p, s, false));
		bust_free(p);
		for (size_t i = 0; i < sizeof cells / sizeof cells[0]; i++) {
			cells[i] = 1u << 1;
		}
		p = bust_upscale_plane(&t, BUST_UPSCALE_ADAPTIVE, s);
		CHECK(cut_texels(p, s, false) > 0, "ADAPTIVE %dX: a hard stair not cut under the row it is drawn with", s);
		bust_free(p);
		/* specks of four unlike colours, every other texel of the four columns on the left, on the colour of the rest,
		 * which is flat with one stair across it; a lone texel far from any other on the right of the stair (no detail:
		 * no speck is near it) */
		memset(g_clut, 0, sizeof g_clut);
		g_clut[1] = 0x7fff; g_clut[2] = 0x001f; g_clut[3] = 0x03e0; g_clut[4] = 0x7c00; g_clut[5] = 0x0001; g_clut[6] = 0x7c1f;
		for (int y = 0; y < H; y++) {
			for (int x = 0; x < W; x++) {
				bool const speck = x < 4 && !(x & 1) && !(y & 1);
				int const k = (x / 2 + y / 2 * 3) & 3;
				g_index[y * W + x] = speck ? (u8)(k ? 1 + k : 6) : (u8)(x - 4 > y / 2 ? 1 : 5);
			}
		}
		g_index[2 * W + 13] = 3;
		make(&t, 1);
		t.classed = true;
		p = bust_upscale_plane(&t, BUST_UPSCALE_ADAPTIVE, s);
		int cut_specks = 0, plain_specks = 0, blended_flat = 0, bad_blend = 0, cut_flat = 0;
		for (int y = 0; p && y < H * s; y++) {
			for (int x = 0; x < W * s; x++) {
				int const v = p[(size_t)y * W * s + (size_t)x], tx = x / s, ty = y / s;
				int const blend = v >> BUST_UPSCALE_BLEND_SHIFT;
				bool const speck = tx < 4 && !(tx & 1) && !(ty & 1);
				bad_blend += blend != BUST_UPSCALE_BLEND_ALIKE && blend != bust_upscale_detail_blend;
				if (tx < 4) {
					cut_specks += (v & BUST_UPSCALE_INDEX_MASK) != g_index[ty * W + tx];
					plain_specks += speck && blend != bust_upscale_detail_blend;
					blended_flat += !speck && blend != BUST_UPSCALE_BLEND_ALIKE;
				} else {
					blended_flat += blend != BUST_UPSCALE_BLEND_ALIKE;
					cut_flat += tx < 12 && (v & BUST_UPSCALE_INDEX_MASK) != g_index[ty * W + tx];
				}
			}
		}
		CHECK(p && !cut_specks, "ADAPTIVE %dX: %d new texels of the specks and between them cut", s, cut_specks);
		CHECK(p && !plain_specks, "ADAPTIVE %dX: %d new texels of the specks not marked detail", s, plain_specks);
		CHECK(p && !blended_flat, "ADAPTIVE %dX: %d new texels that are no speck among specks marked detail", s, blended_flat);
		CHECK(p && !bad_blend, "ADAPTIVE %dX: %d new texels with a blend of no kind", s, bad_blend);
		CHECK(p && cut_flat > 0, "ADAPTIVE %dX: the stair beside the specks left as blocks", s);
		CHECK(p && p[(size_t)(2 * s) * W * s + (size_t)(13 * s)] >> BUST_UPSCALE_BLEND_SHIFT == BUST_UPSCALE_BLEND_ALIKE, "ADAPTIVE %dX: a texel alone with no speck near it marked detail", s);
		bust_free(p);
		/* a piece of four texels among the specks is one of them; a piece of five is a shape */
		g_index[4 * W + 1] = 5; g_index[5 * W + 0] = 3; g_index[5 * W + 1] = 3; g_index[6 * W + 0] = 3; g_index[6 * W + 1] = 3; g_index[6 * W + 2] = 5;
		g_index[4 * W + 2] = 5; g_index[4 * W + 0] = 5;
		make(&t, 1);
		t.classed = true;
		p = bust_upscale_plane(&t, BUST_UPSCALE_ADAPTIVE, s);
		int const four = p ? p[(size_t)(5 * s) * W * s + (size_t)(1 * s)] >> BUST_UPSCALE_BLEND_SHIFT : -1;
		bust_free(p);
		g_index[7 * W + 1] = 3;
		make(&t, 1);
		t.classed = true;
		p = bust_upscale_plane(&t, BUST_UPSCALE_ADAPTIVE, s);
		int const five = p ? p[(size_t)(5 * s) * W * s + (size_t)(1 * s)] >> BUST_UPSCALE_BLEND_SHIFT : -1;
		CHECK(four == bust_upscale_detail_blend && five == BUST_UPSCALE_BLEND_ALIKE, "ADAPTIVE %dX: a piece of four among specks is detail (%d), one of five is not (%d)", s, four, five);
		bust_free(p);
		/* a checkerboard of two near colours is a dither, detail; of two far ones a picture's texture, cut as shapes are */
		u8 keep[W * H];
		memcpy(keep, g_index, sizeof keep);
		int board[2];
		for (int far = 0; far < 2; far++) {
			g_clut[7] = far ? 0x0001 : 0x5ef7;
			for (int i = 0; i < W * H; i++) {
				g_index[i] = (i % W + i / W) & 1 ? 7 : 1;
			}
			make(&t, 1);
			t.classed = true;
			p = bust_upscale_plane(&t, BUST_UPSCALE_ADAPTIVE, s);
			board[far] = p ? p[(size_t)(8 * s) * W * s + (size_t)(8 * s)] >> BUST_UPSCALE_BLEND_SHIFT : -1;
			bust_free(p);
		}
		CHECK(board[0] == bust_upscale_detail_blend && board[1] == BUST_UPSCALE_BLEND_ALIKE, "ADAPTIVE %dX: a dither of two near colours is detail (%d), one of two far colours is not (%d)", s, board[0], board[1]);
		memcpy(g_index, keep, sizeof keep);
		g_clut[7] = 0;
		make(&t, 1);
		t.classed = false;
		p = bust_upscale_plane(&t, BUST_UPSCALE_ADAPTIVE, s);
		int over = 0;
		for (size_t i = 0; p && i < (size_t)W * s * H * s; i++) {
			over += p[i] > 6;
		}
		CHECK(p && !over, "ADAPTIVE %dX: %d new texels of an unclassed plane hold more than an index", s, over);
		bust_free(p);
		g_index[0] = 200;   /* 8-bit art: no room above its indices */
		g_clut[200] = 0x7fff;
		t.classed = true;
		p = bust_upscale_plane(&t, BUST_UPSCALE_ADAPTIVE, s);
		over = 0;
		for (size_t i = 0; p && i < (size_t)W * s * H * s; i++) {
			over += p[i] > 6 && p[i] != 200;
		}
		CHECK(p && !over, "ADAPTIVE %dX: %d new texels of 8-bit art hold more than an index", s, over);
		bust_free(p);
	}
}

/* Columns of the plane: `from` up to `to` hold index v. */
static void columns(int const from, int const to, u8 const v)
{
	for (int y = 0; y < H; y++) {
		memset(g_index + y * W + from, v, (size_t)(to - from));
	}
}

/* ADAPTIVE's rims: a smoothed edge one or two texels wide between two flat colours is drawn hard through the rim, its
 * new texels one colour or the other; a ramp three texels wide is shading and is left. */
static void check_rims(void)
{
	printf("test: ADAPTIVE's rims\n");
	bust_texture t;
	memset(g_clut, 0, sizeof g_clut);
	g_clut[1] = 0x7fff; g_clut[3] = 0x0421;                       /* the two flat colours */
	g_clut[2] = 0x318c; g_clut[4] = 0x6318; g_clut[5] = 0x2108;   /* greys between them: 2 nearer the dark one */
	for (int s = 2; s <= BUST_UPSCALE_MAX; s++) {
		for (int wide = 1; wide <= 3; wide++) {
			columns(0, 6, 1);
			columns(6, W, 3);
			columns(6, 7, wide == 1 ? 2 : 4);
			if (wide >= 2) {
				columns(7, 8, wide == 2 ? 5 : 2);
			}
			if (wide == 3) {
				columns(8, 9, 5);
			}
			make(&t, 1);
			t.classed = true;
			u8 *const p = bust_upscale_plane(&t, BUST_UPSCALE_ADAPTIVE, s);
			CHECK(p != NULL, "rim %dX: no plane", s);
			if (!p) {
				continue;
			}
			int mixes = 0, back = 0, marked = 0;
			for (int y = 0; y < H * s; y++) {
				u8 const *const row = p + (size_t)y * W * s;
				for (int x = 6 * s; x < 10 * s; x++) {
					int const v = row[x] & BUST_UPSCALE_INDEX_MASK;
					mixes += v != 1 && v != 3;
					back += v == 1 && (row[x - 1] & BUST_UPSCALE_INDEX_MASK) == 3;
					marked += row[x] >> BUST_UPSCALE_BLEND_SHIFT != BUST_UPSCALE_BLEND_ALIKE;
				}
			}
			int const cut = cut_texels(p, s, true);
			if (wide < 3) {
				CHECK(!mixes, "rim %dX, %d wide: %d new texels kept a mix's index", s, wide, mixes);
				CHECK(cut == wide * H * s * s, "rim %dX, %d wide: %d new texels changed, not the rim's %d", s, wide, cut, wide * H * s * s);
				CHECK(!back, "rim %dX, %d wide: the edge crosses a row %d times more than once", s, wide, back);
				CHECK((p[6 * s] & BUST_UPSCALE_INDEX_MASK) == 1 && (p[(6 + wide) * s - 1] & BUST_UPSCALE_INDEX_MASK) == 3, "rim %dX, %d wide: the edge does not run inside the rim", s, wide);
			} else {
				CHECK(!cut, "rim %dX: %d new texels of a ramp three texels wide changed", s, cut);
			}
			CHECK(!marked, "rim %dX, %d wide: %d new texels with a blend", s, wide, marked);
			bust_free(p);
		}
		/* where a rim one texel wide runs into a ramp three wide, the ramp's first row would be a rim's by its own
		 * surroundings; it lies beside the ramp's soft texels and is left, the rim two rows away drawn hard */
		columns(0, 6, 1);
		columns(6, 7, 2);
		columns(7, W, 3);
		for (int y = 8; y < H; y++) {
			g_index[y * W + 6] = 4;
			g_index[y * W + 7] = 2;
			g_index[y * W + 8] = 5;
		}
		make(&t, 1);
		t.classed = true;
		u8 *const p = bust_upscale_plane(&t, BUST_UPSCALE_ADAPTIVE, s);
		int kept = 0, lost = 0;
		for (int x = 6 * s; p && x < 7 * s; x++) {
			kept += (p[(size_t)(8 * s) * W * s + (size_t)x] & BUST_UPSCALE_INDEX_MASK) == 4;
			lost += (p[(size_t)(4 * s) * W * s + (size_t)x] & BUST_UPSCALE_INDEX_MASK) == 2;
		}
		CHECK(p && kept == s, "rim %dX: %d of %d new texels of a ramp's end kept", s, kept, s);
		CHECK(p && !lost, "rim %dX: %d new texels of the rim kept away from the ramp", s, lost);
		bust_free(p);
	}
}

/* ADAPTIVE's live cells (written into while the texture is drawn): their new texels are the texels repeated, as
 * bust_upscale_live gives them, and nothing they hold changes a new texel outside them. */
static void check_live(void)
{
	printf("test: ADAPTIVE's live cells\n");
	bust_texture t;
	u32 cells[(W / 4) * (H / 4)];
	for (int s = 2; s <= BUST_UPSCALE_MAX; s++) {
		size_t const stride = (size_t)W * s;
		make_pattern();
		memset(g_clut, 0, sizeof g_clut);
		g_clut[1] = 0x7fff; g_clut[2] = 0x001f; g_clut[3] = 0x83e0; g_clut[4] = 0x7c00;
		make(&t, 1);
		t.classed = true;
		memset(cells, 0, sizeof cells);
		cells[1 * (W / 4) + 1] = cells[1 * (W / 4) + 2] = BUST_TEX_CELL_LIVE | 1u;   /* texels 4..11, 4..7 */
		cells[3 * (W / 4) + 0] = BUST_TEX_CELL_LIVE;                               /* texels 0..3, 12..15: at the plane's edge */
		t.row_cells = cells;
		u8 *const was = bust_upscale_plane(&t, BUST_UPSCALE_ADAPTIVE, s);
		CHECK(was != NULL, "ADAPTIVE %dX: a plane with live cells", s);
		int cut = 0, differ = 0;
		u8 part[8 * 4 * 4 * 4];
		bust_upscale_live(&t, s, 4, 4, 8, 4, part, (size_t)8 * s);
		for (int y = 0; was && y < H * s; y++) {
			for (int x = 0; x < W * s; x++) {
				int const tx = x / s, ty = y / s;
				bool const live = (cells[(ty / 4) * (W / 4) + tx / 4] & BUST_TEX_CELL_LIVE) != 0;
				cut += live && was[(size_t)y * stride + (size_t)x] != g_index[ty * W + tx];
				differ += tx >= 4 && tx < 12 && ty >= 4 && ty < 8 && was[(size_t)y * stride + (size_t)x] != part[(size_t)(y - 4 * s) * 8 * (size_t)s + (size_t)(x - 4 * s)];
			}
		}
		CHECK(was && !cut, "ADAPTIVE %dX: %d new texels of live cells are not their texel's index, unblended", s, cut);
		CHECK(was && !differ, "ADAPTIVE %dX: %d new texels of live cells differ from bust_upscale_live's", s, differ);
		/* the live texels written over with every index in turn: the rest of the plane as it was */
		int moved = 0;
		for (int v = 0; was && v < 5; v++) {
			for (int ty = 0; ty < H; ty++) {
				for (int tx = 0; tx < W; tx++) {
					if (cells[(ty / 4) * (W / 4) + tx / 4] & BUST_TEX_CELL_LIVE) {
						g_index[ty * W + tx] = (u8)((v + tx * 3 + ty) % 5);
					}
				}
			}
			u8 *const now = bust_upscale_plane(&t, BUST_UPSCALE_ADAPTIVE, s);
			for (int y = 0; now && y < H * s; y++) {
				for (int x = 0; x < W * s; x++) {
					moved += !(cells[(y / s / 4) * (W / 4) + x / s / 4] & BUST_TEX_CELL_LIVE) && now[(size_t)y * stride + (size_t)x] != was[(size_t)y * stride + (size_t)x];
				}
			}
			CHECK(now != NULL, "ADAPTIVE %dX: the plane again", s);
			bust_free(now);
		}
		CHECK(!moved, "ADAPTIVE %dX: %d new texels outside the live cells changed with what the cells hold", s, moved);
		/* and the cells' being live does change the texels beside them: no cut reads a live texel */
		make_pattern();
		t.row_cells = NULL;
		u8 *const plain = bust_upscale_plane(&t, BUST_UPSCALE_ADAPTIVE, s);
		int cuts_in = 0;
		for (int y = 4 * s; plain && y < 8 * s; y++) {
			for (int x = 4 * s; x < 12 * s; x++) {
				cuts_in += (plain[(size_t)y * stride + (size_t)x] & BUST_UPSCALE_INDEX_MASK) != g_index[(y / s) * W + x / s];
			}
		}
		CHECK(plain && cuts_in > 0, "ADAPTIVE %dX: the pattern has no cut where the live cells were (the check checks nothing)", s);
		bust_free(plain);
		bust_free(was);
	}
}

/* AUTO's scale by the 3D frame's shorter side, under the GPU's cap */
static void check_auto(void)
{
	printf("test: AUTO\n");
	struct { int w, h, cap, want; } const c[] = {
		{ 512, 256, 4, 1 }, { 1280, 719, 4, 1 }, { 1280, 720, 4, 2 }, { 1920, 1079, 4, 2 }, { 2424, 1080, 4, 3 },
		{ 1080, 2424, 4, 3 }, { 2560, 1439, 4, 3 }, { 2560, 1440, 4, 4 }, { 3840, 2160, 4, 4 }, { 3840, 2160, 2, 2 },
		{ 2424, 1080, 2, 2 }, { 1280, 720, 2, 2 }, { 640, 480, 2, 1 },
	};
	for (size_t i = 0; i < sizeof c / sizeof c[0]; i++) {
		int const got = bust_upscale_auto(c[i].w, c[i].h, c[i].cap);
		CHECK(got == c[i].want, "AUTO %d x %d under %dX: %d, want %d", c[i].w, c[i].h, c[i].cap, got, c[i].want);
	}
}

/* A letter sheet: a disc drawn with a texel of the colour half way along its edge. The plane holds none of that colour, its
 * disc has the drawn one's area, and its edge stays near the circle; a rectangle alone is the whole plane's part, and a
 * texel changed reaches no further than bust_upscale_reach_of. Where the colours step by little (a fill's gradient) every
 * one stays. */
static void check_letters(void)
{
	printf("test: a letter sheet\n");
	float const cx = W / 2.0f, cy = H / 2.0f, r = 4.6f;
	float area = 0.0f;
	int soft = 0;
	for (int y = 0; y < H; y++) {
		for (int x = 0; x < W; x++) {
			int in = 0;
			for (int k = 0; k < 64; k++) {
				float const dx = (float)x + ((float)(k % 8) + 0.5f) / 8.0f - cx, dy = (float)y + ((float)(k / 8) + 0.5f) / 8.0f - cy;
				in += dx * dx + dy * dy < r * r;
			}
			int const v = in < 20 ? 1 : in > 44 ? 3 : 2;
			g_index[y * W + x] = (u8)v;
			area += v == 3 ? 1.0f : v == 2 ? 0.5f : 0.0f;
			soft += v == 2;
		}
	}
	memset(g_clut, 0, sizeof g_clut);
	g_clut[1] = 0x0842; g_clut[2] = 0x4210; g_clut[3] = 0x7fff;   /* dark, half way, white */
	bust_texture t;
	make(&t, 1);
	t.scene = BUST_SCENE_TEXT;
	t.method = BUST_UPSCALE_CONTOUR;
	for (int s = 2; s <= BUST_UPSCALE_MAX; s++) {
		u8 *const p = bust_upscale_plane(&t, BUST_UPSCALE_CONTOUR, s);
		CHECK(p != NULL, "%dX: no plane", s);
		if (!p) {
			continue;
		}
		int half = 0, in = 0, off = 0;
		for (int y = 0; y < H * s; y++) {
			for (int x = 0; x < W * s; x++) {
				int const v = p[(size_t)y * W * s + (size_t)x];
				float const dx = ((float)x + 0.5f) / (float)s - cx, dy = ((float)y + 0.5f) / (float)s - cy, d = sqrtf(dx * dx + dy * dy);
				half += v == 2;
				in += v == 3;
				off += v == 3 ? d > r + 0.6f : d < r - 0.6f;
			}
		}
		float const got = (float)in / (float)(s * s);
		CHECK(soft > 0 && !half, "%dX: %d new texels of the softening's colour", s, half);
		CHECK(fabsf(got - area) < 0.1f * area, "%dX: the disc's area %.1f, drawn %.1f", s, got, area);
		CHECK(!off, "%dX: %d new texels on the wrong side of the circle", s, off);
		int const rx = 5, ry = 3, rw = 6, rh = 7;
		u8 part[6 * 4 * 7 * 4];
		bool same = bust_upscale_rect(&t, BUST_UPSCALE_CONTOUR, s, rx, ry, rw, rh, part, (size_t)rw * s);
		for (int y = 0; same && y < rh * s; y++) {
			same = !memcmp(part + (size_t)y * rw * s, p + (size_t)(ry * s + y) * W * s + (size_t)rx * s, (size_t)rw * s);
		}
		CHECK(same, "%dX: a rectangle differs from the whole plane's", s);
		int const reach = bust_upscale_reach_of(&t), mx = W / 2, my = H / 2;
		u8 const was = g_index[my * W + mx];
		int far = 0;
		g_index[my * W + mx] = 1;
		u8 *const now = bust_upscale_plane(&t, BUST_UPSCALE_CONTOUR, s);
		for (int i = 0; now && i < W * s * H * s; i++) {
			int const x = i % (W * s) / s, y = i / (W * s) / s;
			far += now[i] != p[i] && (abs(x - mx) > reach || abs(y - my) > reach);
		}
		CHECK(now && !far, "%dX: %d new texels past the reach changed", s, far);
		g_index[my * W + mx] = was;
		bust_free(now);
		bust_free(p);
	}
	/* a gradient down the sheet, a row a colour */
	for (int i = 0; i < W * H; i++) {
		g_index[i] = (u8)(1 + i / W);
	}
	for (int k = 0; k < H; k++) {
		int const v = 8 + k;
		g_clut[1 + k] = (u16)(v | v << 5 | v << 10);
	}
	u8 *const p = bust_upscale_plane(&t, BUST_UPSCALE_CONTOUR, 4);
	bool seen[H + 1] = { false };
	for (int i = 0; p && i < W * 4 * H * 4; i++) {
		seen[p[i]] = true;
	}
	int kept = 0;
	for (int k = 1; k <= H; k++) {
		kept += seen[k];
	}
	CHECK(kept == H, "the gradient keeps %d of its %d colours", kept, H);
	bust_free(p);
}

int main(void)
{
	check_flat();
	check_neighbours();
	check_stair();
	check_rows();
	check_refusals();
	check_methods();
	check_adaptive();
	check_rims();
	check_live();
	check_auto();
	check_letters();
	if (failures) {
		printf("test_upscale: %d failure(s)\n", failures);
		return 1;
	}
	printf("test_upscale: ok\n");
	return 0;
}
