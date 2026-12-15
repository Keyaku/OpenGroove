/* art_font.c — see art_font.h. */
#include "art_font.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../pack/png.h"
#include "../script/bdat.h"
#include "../script/menu.h"
#include "paths.h"

/* The words the label sheets hold (scripts/assets/art/intl.bdat [font_header] / [font_row]): archive, entry, window and
 * spelling. A letter is taken from the first word that has it. */
typedef struct { char archive[48]; u32 entry; u16 u, v, w, h; char word[32]; } art_word;

/* The table's words into out (at most max); their count. */
static int load_words(char const *const table, art_word *const out, int const max)
{
	bdat const *const f = bust_asset_file("art/intl");
	int const sec = f ? bdat_section(f, table) : -1;
	int n = 0;
	if (sec < 0) {
		return n;
	}
	for (int i = 0; i < bdat_rows(f, sec); i++) {
		if (n >= max) {
			break;
		}
		art_word *w = &out[n];
		if (!bdat_row_text(f, sec, i, 0, w->archive, sizeof w->archive) || !bdat_row_text(f, sec, i, 6, w->word, sizeof w->word)) {
			continue;
		}
		char t[16];
		bdat_row_text(f, sec, i, 1, t, sizeof t); w->entry = (u32)strtoul(t, NULL, 0);
		bdat_row_text(f, sec, i, 2, t, sizeof t); w->u = (u16)atoi(t);
		bdat_row_text(f, sec, i, 3, t, sizeof t); w->v = (u16)atoi(t);
		bdat_row_text(f, sec, i, 4, t, sizeof t); w->w = (u16)atoi(t);
		bdat_row_text(f, sec, i, 5, t, sizeof t); w->h = (u16)atoi(t);
		n++;
	}
	return n;
}

enum {
	MAX_W = 256,
	MAX_H = 20,
	MAX_LETTERS = 12,
	ATLAS_W = 1024,
	REACH = 4,   /* how far an outline pixel looks for its letter's fill */
};

/* One word cut into letters: per letter its pixel mask's columns (x0..x1) and the window's indices. */
typedef struct {
	int n, w, h;
	u8 idx[MAX_H][MAX_W];
	u16 owner[MAX_H][MAX_W];       /* bit k: letter k has the pixel (MAX_LETTERS <= 16) */
	s8 fill[MAX_H][MAX_W];         /* the letter whose fill the pixel is, or -1 (another letter has it as outline: index 4) */
	int x0[MAX_LETTERS], x1[MAX_LETTERS];
} cut_word;

static bool is_fill(bust_art_font_style const st, u8 i) { return st == BUST_ART_FONT_HEADER ? i == 4 : i >= 1 && i <= 3; }

/* The fill blobs (4-connected), merged when their columns overlap, in x order: one per letter. Returns the count. */
static int letters_of(cut_word const *c, bust_art_font_style const st, s8 lab[MAX_H][MAX_W])
{
	static int sx[MAX_W * MAX_H], sy[MAX_W * MAX_H];
	int bx0[64], bx1[64], nb = 0;
	memset(lab, -1, sizeof(s8) * MAX_H * MAX_W);
	static s8 blob_of[MAX_H][MAX_W];
	memset(blob_of, -1, sizeof blob_of);
	for (int y = 0; y < c->h; y++) {
		for (int x = 0; x < c->w; x++) {
			if (!is_fill(st, c->idx[y][x]) || blob_of[y][x] >= 0 || nb >= 64) {
				continue;
			}
			int sp = 0;
			sx[sp] = x; sy[sp++] = y;
			blob_of[y][x] = (s8)nb;
			bx0[nb] = bx1[nb] = x;
			while (sp) {
				int const cx = sx[--sp], cy = sy[sp];
				if (cx < bx0[nb]) {
					bx0[nb] = cx;
				}
				if (cx > bx1[nb]) {
					bx1[nb] = cx;
				}
				static int const d[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
				for (int k = 0; k < 4; k++) {
					int const nx = cx + d[k][0], ny = cy + d[k][1];
					if (nx < 0 || ny < 0 || nx >= c->w || ny >= c->h || blob_of[ny][nx] >= 0 || !is_fill(st, c->idx[ny][nx])) {
						continue;
					}
					blob_of[ny][nx] = (s8)nb;
					sx[sp] = nx; sy[sp++] = ny;
				}
			}
			nb++;
		}
	}
	/* the blobs in x order, merged into letters where their columns overlap (by more than the 2-pixel shared stroke) */
	int order[64], group[64], ng = 0, gx1 = -100;
	for (int i = 0; i < nb; i++) {
		order[i] = i;
	}
	for (int i = 1; i < nb; i++) {
		for (int j = i; j > 0; j--) {
			if (bx0[order[j]] >= bx0[order[j - 1]]) {
				break;
			}
			int const t = order[j]; order[j] = order[j - 1]; order[j - 1] = t;
		}
	}
	for (int i = 0; i < nb; i++) {
		int b = order[i];
		if (ng && bx0[b] <= gx1 - 2) {
			group[b] = ng - 1;
			if (bx1[b] > gx1) {
				gx1 = bx1[b];
			}
		} else {
			group[b] = ng++; gx1 = bx1[b];
		}
	}
	for (int y = 0; y < c->h; y++) {
		for (int x = 0; x < c->w; x++) {
			if (blob_of[y][x] >= 0) {
				lab[y][x] = (s8)group[(int)blob_of[y][x]];
			}
		}
	}
	return ng;
}

/* Cuts a word: its letters' fills, and each outline pixel given to the nearest letter (HEADER) or to every letter within
 * 2 pixels (ROW); returns the letters (0 when the blobs do not match the word) and adds the pixels no letter took. */
static int cut(cut_word *c, bust_art_font_style const st, int const letters_wanted, int *const dropped)
{
	static s8 lab[MAX_H][MAX_W];
	int const n = letters_of(c, st, lab);
	if (n != letters_wanted || n > MAX_LETTERS) {
		return 0;
	}
	memset(c->owner, 0, sizeof c->owner);
	for (int k = 0; k < n; k++) {
		c->x0[k] = MAX_W; c->x1[k] = -1;
	}
	for (int y = 0; y < c->h; y++) {
		for (int x = 0; x < c->w; x++) {
			if (lab[y][x] >= 0) {
				c->owner[y][x] = (u16)(1u << lab[y][x]);
			}
		}
	}
	if (st == BUST_ART_FONT_ROW) {
		/* ROW: the outline (index 4) is 2 pixels at a letter's sides and 1 above and below, and neighbours share theirs; a
		 * letter takes the outline pixels with its fill within 2 in their row or within 1 in their column, then (its fill within
		 * 2) the corners in rows without its fill next to a pixel it took, and the pixels no other letter is within 4 of (a
		 * stroke's tip at a word's end). A neighbour's rounded corner stays out; the few pixels where two letters' corners meet
		 * go to neither (counted in dropped). */
		for (int k = 0; k < n; k++) {
			u16 const bit = (u16)(1u << k);
			bool rowfill[MAX_H] = { false };
			for (int y = 0; y < c->h; y++) {
				for (int x = 0; x < c->w; x++) {
					if (lab[y][x] == k) {
						rowfill[y] = true;
					}
				}
			}
			for (int y = 0; y < c->h; y++) {
				for (int x = 0; x < c->w; x++) {
					/* any pixel in its border's reach that is not its fill: where a neighbour's fill covers the shared stroke,
					 * the letter's own border is still there (drawn as the outline, index 4) */
					if (!c->idx[y][x] || lab[y][x] == k) {
						continue;
					}
					bool near = false;
					for (int dx = -2; dx <= 2; dx++) {
						if (near) {
							break;
						}
						near = x + dx >= 0 && x + dx < c->w && lab[y][x + dx] == k;
					}
					for (int dy = -1; dy <= 1; dy++) {
						if (near) {
							break;
						}
						near = y + dy >= 0 && y + dy < c->h && lab[y + dy][x] == k;
					}
					if (near) {
						c->owner[y][x] |= bit;
					}
				}
			}
			for (int pass = 0; pass < 4; pass++) {
				for (int y = 0; y < c->h; y++) {
					for (int x = 0; x < c->w; x++) {
						if (c->idx[y][x] != 4 || (c->owner[y][x] & bit)) {
							continue;
						}
						bool fill2 = false, other = false;
						for (int dy = -REACH; dy <= REACH; dy++) {
							for (int dx = -REACH; dx <= REACH; dx++) {
								int const ny = y + dy, nx = x + dx;
								if (ny < 0 || ny >= c->h || nx < 0 || nx >= c->w || lab[ny][nx] < 0) {
									continue;
								}
								if (lab[ny][nx] != k) {
									other = true;
								} else if (dy >= -2 && dy <= 2 && dx >= -2 && dx <= 2) {
									fill2 = true;
								}
							}
						}
						if (!fill2) {
							continue;
						}
						bool const next = (y > 0 && (c->owner[y - 1][x] & bit)) || (y + 1 < c->h && (c->owner[y + 1][x] & bit))
							|| (x > 0 && (c->owner[y][x - 1] & bit)) || (x + 1 < c->w && (c->owner[y][x + 1] & bit));
						/* a corner in a row without its fill next to its outline, or a pixel no other letter is near */
						if ((!rowfill[y] && next) || !other) {
							c->owner[y][x] |= bit;
						}
					}
				}
			}
		}
		for (int y = 0; y < c->h; y++) {
			for (int x = 0; x < c->w; x++) {
				if (c->idx[y][x] && !c->owner[y][x]) {
					(*dropped)++;
				}
			}
		}
	} else {
		for (int y = 0; y < c->h; y++) {
			for (int x = 0; x < c->w; x++) {
				if (!c->idx[y][x] || lab[y][x] >= 0) {
					continue;
				}
				/* HEADER: the outlines only touch; an outline pixel is its nearest letter's */
				int best[MAX_LETTERS];
				for (int k = 0; k < n; k++) {
					best[k] = REACH + 1;
				}
				for (int dy = -REACH; dy <= REACH; dy++) {
					for (int dx = -REACH; dx <= REACH; dx++) {
						int const nx = x + dx, ny = y + dy;
						if (nx < 0 || ny < 0 || nx >= c->w || ny >= c->h || lab[ny][nx] < 0) {
							continue;
						}
						int const dd = abs(dx) > abs(dy) ? abs(dx) : abs(dy);
						if (dd < best[(int)lab[ny][nx]]) {
							best[(int)lab[ny][nx]] = dd;
						}
					}
				}
				int dmin = REACH + 1, kmin = -1;
				for (int k = 0; k < n; k++) {
					if (best[k] < dmin) {
						dmin = best[k]; kmin = k;
					}
				}
				if (kmin < 0) {
					(*dropped)++; continue;
				}
				c->owner[y][x] = (u16)(1u << kmin);
			}
		}
	}
	for (int y = 0; y < c->h; y++) {
		for (int x = 0; x < c->w; x++) {
			for (int k = 0; k < n; k++) {
				if (c->owner[y][x] & (1u << k)) {
					if (x < c->x0[k]) {
						c->x0[k] = x;
					}
					if (x > c->x1[k]) {
						c->x1[k] = x;
					}
				}
			}
		}
	}
	memcpy(c->fill, lab, sizeof c->fill);
	c->n = n;
	return n;
}

static int cmp_int(void const *a, void const *b) { return *(int const *)a - *(int const *)b; }

/* ── The letters the sheets lack, built from the cut ones (the port's: not the original's art) ── */

enum { CW = 64 };
typedef struct { int w, h; u8 px[MAX_H][CW]; } canvas;

/* The style's fill and outline indices, and the outline's reach across and down (ROW: 1..3 shaded, 4 two across one
 * down; HEADER: 4 shaded 3 / 2, 1 one each way). */
typedef struct { u8 fill, outline; int ox, oy; } style_ink;
static style_ink ink_of(bust_art_font_style const st)
{
	return st == BUST_ART_FONT_ROW ? (style_ink){ 1, 4, 2, 1 } : (style_ink){ 4, 1, 1, 1 };
}
static bool is_ink_fill(style_ink const k, u8 const v) { return k.fill == 1 ? v >= 1 && v <= 3 : v >= 2 && v <= 4; }

static u8 at_px(bust_texture const *const at, bust_art_glyph const *const g, int x, int y)
{
	return x >= 0 && y >= 0 && x < g->w && y < g->h ? at->index[(size_t)y * at->w + g->u + x] : 0;
}

static void canvas_start(canvas *const cv, int h) { memset(cv, 0, sizeof *cv); cv->h = h; }

static void plot(canvas *const cv, style_ink const k, int x, int y, u8 const v)
{
	if (!v || x < 0 || y < 0 || x >= CW || y >= cv->h) {
		return;
	}
	u8 *d = &cv->px[y][x];
	if (!*d || is_ink_fill(k, v)) {
		*d = v;   /* a fill wins over an outline: two parts join where their fills meet */
	}
	if (x + 1 > cv->w) {
		cv->w = x + 1;
	}
}

/* Rows sy0..sy0 + rows - 1 and columns sx0..sx1 of glyph g at (dx, dy), flipped upside down (vflip: the rows are read
 * from sy0 down) and / or mirrored (hflip). */
static void put(canvas *const cv, style_ink const k, bust_texture const *const at, bust_art_glyph const *const g, int dx, int dy, int const sy0, int const rows,
	int const sx0, int const sx1, bool const vflip, bool const hflip)
{
	for (int r = 0; r < rows; r++) {
		for (int sx = sx0; sx <= sx1; sx++) {
			int const sy = vflip ? sy0 - r : sy0 + r;
			int x = dx + (hflip ? sx1 - sx : sx - sx0);
			plot(cv, k, x, dy + r, at_px(at, g, sx, sy));
		}
	}
}

/* The whole canvas mirrored and / or flipped into another. */
static void turn(canvas *const dst, canvas const *const src, bool const vflip, bool const hflip)
{
	canvas const t = *src;
	memset(dst->px, 0, sizeof dst->px);
	dst->w = t.w; dst->h = t.h;
	for (int y = 0; y < t.h; y++) {
		for (int x = 0; x < t.w; x++) {
			dst->px[vflip ? t.h - 1 - y : y][hflip ? t.w - 1 - x : x] = t.px[y][x];
		}
	}
}

/* Clears a rectangle, then outlines the fill it laid open (the fill next to a cleared pixel becomes outline). */
static void cut_away(canvas *const cv, style_ink const k, int const x0, int const y0, int const x1, int const y1)
{
	static bool cleared[MAX_H][CW];
	memset(cleared, 0, sizeof cleared);
	for (int y = y0; y <= y1 && y < cv->h; y++) {
		for (int x = x0; x <= x1 && x < CW; x++) {
			if (y >= 0 && x >= 0) {
				cv->px[y][x] = 0; cleared[y][x] = true;
			}
		}
	}
	for (int y = 0; y < cv->h; y++) {
		for (int x = 0; x < CW; x++) {
			if (!is_ink_fill(k, cv->px[y][x])) {
				continue;
			}
			bool const open = (y > 0 && cleared[y - 1][x]) || (y + 1 < cv->h && cleared[y + 1][x]) || (x > 0 && cleared[y][x - 1]) ||
				(x + 1 < CW && cleared[y][x + 1]);
			if (open) {
				cv->px[y][x] = k.outline;
			}
		}
	}
	int w = 0;
	for (int y = 0; y < cv->h; y++) {
		for (int x = 0; x < CW; x++) {
			if (cv->px[y][x] && x + 1 > w) {
				w = x + 1;
			}
		}
	}
	cv->w = w;
}

/* Outlines any fill pixel left touching a transparent one (where a recipe took the outline away). */
static void seal(canvas *const cv, style_ink const k)
{
	static u8 src[MAX_H][CW];
	memcpy(src, cv->px, sizeof src);
	for (int y = 0; y < cv->h; y++) {
		for (int x = 0; x < cv->w; x++) {
			if (!is_ink_fill(k, src[y][x])) {
				continue;
			}
			bool const open = y == 0 || y == cv->h - 1 || x == 0 || x == cv->w - 1 || !src[y - 1][x] || !src[y + 1][x] || !src[y][x - 1] ||
				!src[y][x + 1];
			if (open) {
				cv->px[y][x] = k.outline;
			}
		}
	}
}

/* Drawn strokes: convex quads (corners in pixel units, clockwise or not) filled with the style's fill, outlined with its
 * outline at its reach, and laid on the canvas (their fill over its outline). */
typedef struct { float x[4], y[4]; } quad;
static bool in_quad(quad const *const q, float const px, float const py)
{
	int pos = 0, neg = 0;
	for (int i = 0; i < 4; i++) {
		int const j = (i + 1) & 3;
		float c = (q->x[j] - q->x[i]) * (py - q->y[i]) - (q->y[j] - q->y[i]) * (px - q->x[i]);
		if (c > 0) {
			pos++;
		} else if (c < 0) {
			neg++;
		}
	}
	return !(pos && neg);
}
static void strokes(canvas *const cv, style_ink k, quad const *q, int const n)
{
	static bool f[MAX_H][CW];
	memset(f, 0, sizeof f);
	for (int y = 0; y < cv->h; y++) {
		for (int x = 0; x < CW; x++) {
			for (int i = 0; i < n; i++) {
				if (f[y][x]) {
					break;
				}
				f[y][x] = in_quad(&q[i], (float)x + 0.5f, (float)y + 0.5f);
			}
		}
	}
	for (int y = 0; y < cv->h; y++) {
		for (int x = 0; x < CW; x++) {
			if (f[y][x]) {
				plot(cv, k, x, y, k.fill); continue;
			}
			bool near = false;
			for (int dy = -k.oy; dy <= k.oy && !near; dy++) {
				for (int dx = -k.ox; dx <= k.ox && !near; dx++) {
					near = y + dy >= 0 && y + dy < cv->h && x + dx >= 0 && x + dx < CW && f[y + dy][x + dx];
				}
			}
			if (near) {
				plot(cv, k, x, y, k.outline);
			}
		}
	}
}
#define Q(x0, y0, x1, y1, x2, y2, x3, y3) { { (f32)(x0), (f32)(x1), (f32)(x2), (f32)(x3) }, { (f32)(y0), (f32)(y1), (f32)(y2), (f32)(y3) } }

/* The canvas into the atlas as letter ch (unless the sheets have it). */
static void add_letter(bust_art_font *const f, bust_texture *at, int *ax, char ch, canvas const *const cv)
{
	bust_art_glyph *const g = &f->glyph[(u8)ch];
	if (g->on || cv->w <= 0 || *ax + cv->w > (int)at->w) {
		return;
	}
	for (int y = 0; y < cv->h && y < (int)at->h; y++) {
		for (int x = 0; x < cv->w; x++) {
			at->index[(size_t)y * at->w + *ax + x] = cv->px[y][x];
		}
	}
	*g = (bust_art_glyph){ (u16)*ax, 0, (u16)cv->w, (u16)cv->h, true, 0xff, 0, 0 };
	*ax += cv->w + 1;
}

static void synth_letters(bust_art_font *const f, bust_texture *at, int *ax, bust_art_font_style const st)
{
	style_ink const k = ink_of(st);
	int const h = f->height, mid = h / 2;
	bust_art_glyph const *G[128];
	for (int c = 0; c < 128; c++) {
		G[c] = f->glyph[c].on ? &f->glyph[c] : NULL;
	}
#define HAS(c) (f->glyph[(u8)(c)].on)
#define GL(c) (&f->glyph[(u8)(c)])
	static canvas cv, t;
	bool const row = st == BUST_ART_FONT_ROW;
	(void)G;

	if (!HAS('V')) {   /* V (HEADER): two strokes meeting at the foot */
		canvas_start(&cv, h);
		float w = 22.0f;
		quad const q[2] = { Q(1, 1, 9, 1, w / 2 + 2, h - 2, w / 2 - 2, h - 2), Q(w - 9, 1, w - 1, 1, w / 2 + 2, h - 2, w / 2 - 2, h - 2) };
		strokes(&cv, k, q, 2);
		add_letter(f, at, ax, 'V', &cv);
	}
	if (HAS('I')) {   /* H: two I stems, a barred middle */
		bust_art_glyph const *const I = GL('I');
		canvas_start(&cv, h);
		put(&cv, k, at, I, 0, 0, 0, h, 0, I->w - 1, false, false);
		put(&cv, k, at, I, I->w + 3, 0, 0, h, 0, I->w - 1, false, false);
		quad const q[1] = { Q((float)I->w - 3, (float)mid - 1, (float)I->w + 6, (float)mid - 1, (float)I->w + 6, (float)mid + 2,
			(float)I->w - 3, (float)mid + 2) };
		strokes(&cv, k, q, 1);
		add_letter(f, at, ax, 'H', &cv);
	}
	if (HAS('I') && HAS('O')) {   /* U: two I stems on O's lower half */
		bust_art_glyph const *const I = GL('I'), *const O = GL('O');
		canvas_start(&cv, h);
		int const half = mid + 1;
		put(&cv, k, at, O, 0, half, half, h - half, 0, O->w - 2, false, false);
		put(&cv, k, at, I, 0, 0, 0, half, 0, I->w - 1, false, false);
		put(&cv, k, at, I, O->w - 1 - I->w, 0, 0, half, 0, I->w - 1, false, false);
		add_letter(f, at, ax, 'U', &cv);
	}
	if (HAS('V')) {   /* X: V's upper half over itself upside down */
		bust_art_glyph const *const V = GL('V');
		canvas_start(&cv, h);
		put(&cv, k, at, V, 0, 0, 0, mid + 1, 0, V->w - 1, false, false);
		put(&cv, k, at, V, 0, mid, h - 1 - mid, h - mid, 0, V->w - 1, true, false);   /* row h - 1 is V's row 0 */
		add_letter(f, at, ax, 'X', &cv);
	}
	if (HAS('V') && HAS('I')) {   /* Y: V's upper half on an I stem's lower half */
		bust_art_glyph const *const V = GL('V'), *const I = GL('I');
		canvas_start(&cv, h);
		put(&cv, k, at, I, V->w / 2 - I->w / 2, mid - 1, mid - 1, h - mid + 1, 0, I->w - 1, false, false);
		put(&cv, k, at, V, 0, 0, 0, mid + 1, 0, V->w - 1, false, false);
		add_letter(f, at, ax, 'Y', &cv);
	}
	if (HAS('I') && HAS('X')) {   /* K: an I stem, X's right half meeting it at the middle */
		bust_art_glyph const *const I = GL('I'), *const X = GL('X');
		canvas_start(&cv, h);
		put(&cv, k, at, I, 0, 0, 0, h, 0, I->w - 1, false, false);
		put(&cv, k, at, X, I->w - 3, 0, 0, h, X->w / 2, X->w - 1, false, false);
		add_letter(f, at, ax, 'K', &cv);
	}
	if (HAS('M')) {   /* W: M upside down */
		bust_art_glyph const *const M = GL('M');
		canvas_start(&cv, h);
		put(&cv, k, at, M, 0, 0, h - 1, h, 0, M->w - 1, true, false);
		add_letter(f, at, ax, 'W', &cv);
	}
	if (HAS('P')) {   /* B: P's bowl (shortened), its waist, and the bowl again upside down */
		bust_art_glyph const *const P = GL('P');
		canvas_start(&cv, h);
		/* the bowl: P's first 5 rows and the 3 rows above its waist; P's waist is the first row under the bowl with no fill
		 * right of the stem */
		int waist = 0;
		for (int y = h - 1; y > 0; y--) {
			if (waist) {
				break;
			}
			bool right = false;
			for (int x = P->w / 2; x < P->w; x++) {
				right |= is_ink_fill(k, at_px(at, P, x, y));
			}
			if (right) {
				waist = y + 1;
			}
		}
		int const top = mid;   /* the rows above the middle row */
		int const tail = top - 5;
		put(&cv, k, at, P, 0, 0, 0, 5, 0, P->w - 1, false, false);
		put(&cv, k, at, P, 0, 5, waist - tail, tail, 0, P->w - 1, false, false);
		put(&cv, k, at, P, 0, top, waist, 1, 0, P->w - 1, false, false);
		/* the lower half: the upper one upside down */
		for (int y = 0; y < top && h - 1 - y > top; y++) {
			for (int x = 0; x < CW; x++) {
				cv.px[h - 1 - y][x] = cv.px[y][x];
			}
		}
		if (h - 1 - top > top) {
			for (int x = 0; x < CW; x++) {
				cv.px[top + 1][x] = cv.px[top][x];
			}
		}
		/* the lower half's stem is P's (flat at the bottom left), not the mirrored rounded corner */
		int const stem = HAS('I') ? GL('I')->w - 2 : P->w / 2 - 2;
		for (int y = top + 1; y < h; y++) {
			for (int x = 0; x < stem; x++) {
				cv.px[y][x] = at_px(at, P, x, y);
			}
		}
		add_letter(f, at, ax, 'B', &cv);
	}
	if (HAS('E') && HAS('I')) {   /* F: E with its lower arm cut back to the stem */
		bust_art_glyph const *const E = GL('E'), *const I = GL('I');
		canvas_start(&cv, h);
		put(&cv, k, at, E, 0, 0, 0, h, 0, E->w - 1, false, false);
		cut_away(&cv, k, I->w - (row ? 2 : 1), (h * 2) / 3, CW - 1, h - 1);
		for (int y = (h * 2) / 3; y < h; y++) {   /* the stem's own side: the style's 2 (ROW) or 1 columns of outline */
			for (int x = I->w - (row ? 4 : 2); x < I->w - (row ? 2 : 1); x++) {
				if (cv.px[y][x] && row) {
					cv.px[y][x] = k.outline;
				}
			}
		}
		add_letter(f, at, ax, 'F', &cv);
	}
	if (HAS('U')) {   /* J: U without its left stem above the curve */
		bust_art_glyph const *const U = GL('U');
		canvas_start(&cv, h);
		put(&cv, k, at, U, 0, 0, 0, h, 0, U->w - 1, false, false);
		cut_away(&cv, k, 0, 0, U->w / 2 - 2, mid);
		add_letter(f, at, ax, 'J', &cv);
	}
	if (HAS('O')) {   /* Q: O with a tail across its lower right */
		bust_art_glyph const *const O = GL('O');
		canvas_start(&cv, h);
		put(&cv, k, at, O, 0, 0, 0, h, 0, O->w - 1, false, false);
		float w = (float)O->w;
		quad const q[1] = { Q((f32)w * 0.55f, (f32)h * 0.62f, (f32)w * 0.72f, (f32)h * 0.55f, w, (float)h - 1.5f, (f32)w * 0.8f, (float)h - 1.5f) };
		strokes(&cv, k, q, 1);
		add_letter(f, at, ax, 'Q', &cv);
	}
	{   /* Z: two bars and the diagonal between them */
		canvas_start(&cv, h);
		float w = 20.0f, b = row ? 4.5f : 4.0f;
		quad const q[3] = { Q(1, 1, w - 1, 1, w - 1, b, 1, b), Q(1, (f32)(h - 1) - b, w - 1, (f32)(h - 1) - b, w - 1, h - 1, 1, h - 1),
			Q(w - 9, b - 0.5f, w - 1, b - 0.5f, 9, (f32)h - b, 1, (f32)h - b) };
		strokes(&cv, k, q, 3);
		add_letter(f, at, ax, 'Z', &cv);
	}
	/* digits */
	if (HAS('O')) {   /* 0: O with its walls thinned (its hole kept whole) */
		bust_art_glyph const *const O = GL('O');
		canvas_start(&cv, h);
		int hl = 0, hr = O->w - 1;   /* the hole's columns on the middle row */
		while (hl < O->w / 2 && at_px(at, O, hl, mid) == 0) {
			hl++;
		}
		while (hl < O->w / 2 && at_px(at, O, hl, mid) != 0) {
			hl++;
		}
		while (hr > O->w / 2 && at_px(at, O, hr, mid) == 0) {
			hr--;
		}
		while (hr > O->w / 2 && at_px(at, O, hr, mid) != 0) {
			hr--;
		}
		int cut = (O->w - 25) / 2;   /* about a letter's width */
		if (cut < 0) {
			cut = 0;
		}
		int const l0 = hl / 2 - cut / 2, r0 = hr + 1 + (O->w - 1 - hr) / 2 - cut / 2;   /* the columns taken out of each wall */
		int x = 0;
		for (int sx = 0; sx < O->w; sx++) {
			if ((sx >= l0 && sx < l0 + cut) || (sx >= r0 && sx < r0 + cut)) {
				continue;
			}
			put(&cv, k, at, O, x++, 0, 0, h, sx, sx, false, false);
		}
		seal(&cv, k);
		add_letter(f, at, ax, '0', &cv);
	}
	if (HAS('I')) {   /* 1: I */
		canvas_start(&cv, h);
		put(&cv, k, at, GL('I'), 0, 0, 0, h, 0, GL('I')->w - 1, false, false);
		add_letter(f, at, ax, '1', &cv);
	}
	if (HAS('S') && HAS('Z')) {   /* 2: S's lower curve upside down over Z's lower half */
		bust_art_glyph const *const S = GL('S'), *const Z = GL('Z');
		canvas_start(&cv, h);
		put(&cv, k, at, Z, 0, mid, mid, h - mid, 0, Z->w - 1, false, false);
		put(&cv, k, at, S, 0, 0, h - 1, mid + 1, 0, S->w - 1, true, false);
		add_letter(f, at, ax, '2', &cv);
	}
	if (HAS('E')) {   /* 3: E mirrored */
		canvas_start(&cv, h);
		put(&cv, k, at, GL('E'), 0, 0, 0, h, 0, GL('E')->w - 1, false, true);
		add_letter(f, at, ax, '3', &cv);
	}
	{   /* 4: a stem, its diagonal and the bar */
		canvas_start(&cv, h);
		float w = 21.0f, s = 7.0f, by = (f32)h * 0.62f;
		/* the diagonal's foot and the bar start a little in: no point sticking out at the left */
		quad const q[3] = { Q(w - s - 1, 1, w - 1, 1, w - 1, h - 1, w - s - 1, h - 1), Q(w - s - 1, 1, w - s + 4, 1, 8, by, 3, by),
			Q(3, by - 3.5f, w - 1, by - 3.5f, w - 1, by, 3, by) };
		strokes(&cv, k, q, 3);
		add_letter(f, at, ax, '4', &cv);
	}
	if (HAS('I') && HAS('E') && HAS('S')) {   /* 5: a square top left (an I stem and E's flat top arm) over S's wide lower curve */
		bust_art_glyph const *const I = GL('I'), *const E = GL('E'), *const S = GL('S');
		canvas_start(&cv, h);
		put(&cv, k, at, S, 0, mid - 1, mid - 1, h - mid + 1, 0, S->w - 1, false, false);
		put(&cv, k, at, I, 0, 0, 0, mid, 0, I->w - 1, false, false);
		put(&cv, k, at, E, I->w - 3, 0, 0, 5, I->w - 3, E->w - 1, false, false);
		add_letter(f, at, ax, '5', &cv);
	}
	if (HAS('C') && HAS('0')) {   /* 6: C's upper half over 0's lower half; 9: 6 turned round (to be tuned by hand) */
		bust_art_glyph const *const C = GL('C'), *const Z0 = GL('0');
		canvas_start(&cv, h);
		put(&cv, k, at, Z0, 0, mid, mid, h - mid, 0, Z0->w - 1, false, false);
		put(&cv, k, at, C, 0, 0, 0, mid, 0, C->w - 1, false, false);
		add_letter(f, at, ax, '6', &cv);
		turn(&t, &cv, true, true);
		add_letter(f, at, ax, '9', &t);
	}
	{   /* 7: the bar and a diagonal */
		canvas_start(&cv, h);
		float w = 20.0f, b = row ? 4.5f : 4.0f;
		quad const q[2] = { Q(1, 1, w - 1, 1, w - 1, b, 1, b), Q(w - 9, b - 0.5f, w - 1, b - 0.5f, 10, h - 1, 3, h - 1) };
		strokes(&cv, k, q, 2);
		add_letter(f, at, ax, '7', &cv);
	}
	if (HAS('E')) {   /* 8: E's left half and its mirror's right half (to be tuned by hand) */
		bust_art_glyph const *const E = GL('E');
		canvas_start(&cv, h);
		int const half = E->w / 2;
		put(&cv, k, at, E, 0, 0, 0, h, 0, half, false, false);
		put(&cv, k, at, E, half - 1, 0, 0, h, 0, half, false, true);
		add_letter(f, at, ax, '8', &cv);
	}
#undef HAS
#undef GL
}

/* Cuts the style's letters into a CPU atlas (indices 0..4, the first sheet's palette rows) and the metrics. */
static bool build_atlas(bust_art_font *f, bust_assets *a, bust_art_font_style style, bust_texture *out);

/* MENU: the HEADER font, the ROW style's 1 and 2 (indices turned into the HEADER's: the outline 4 -> 1, the shading 3 -> 2
 * and 2 -> 3, the fill 1 -> 4; one row lower, the ROW letters being a row shorter) and the menu rows' palette rows. */
static bool build_menu(bust_art_font *const f, bust_assets *a, bust_texture *const out)
{
	if (!build_atlas(f, a, BUST_ART_FONT_HEADER, out)) {
		return false;
	}
	static bust_art_font rf;
	bust_texture rat;
	memset(&rat, 0, sizeof rat);
	if (build_atlas(&rf, a, BUST_ART_FONT_ROW, &rat)) {
		int ax = 0;
		for (int c = 0; c < 128; c++) {
			if (f->glyph[c].on && f->glyph[c].u + f->glyph[c].w + 1 > ax) {
				ax = f->glyph[c].u + f->glyph[c].w + 1;
			}
		}
		static u8 const to_header[5] = { 0, 4, 3, 2, 1 };
		for (char const *d = "12"; *d; d++) {
			bust_art_glyph const *const g = &rf.glyph[(u8)*d];
			if (!g->on || ax + g->w > (int)out->w) {
				continue;
			}
			int const dy = f->height - g->h;
			for (int y = 0; y < g->h && y + dy < (int)out->h; y++) {
				for (int x = 0; x < g->w; x++) {
					u8 v = rat.index[(size_t)y * rat.w + g->u + x];
					out->index[(size_t)(y + dy) * out->w + ax + x] = v <= 4 ? to_header[v] : 0;
				}
			}
			f->glyph[(u8)*d] = (bust_art_glyph){ (u16)ax, 0, g->w, (u16)f->height, true, 0xff, 0, 0 };
			ax += g->w + 1;
		}
	}
	bust_texture_free(&rat);
	/* the menu rows' colours for the HEADER indices: rows 6 and 7 read through the same turn */
	static u8 const to_row[5] = { 0, 4, 3, 2, 1 };
	u32 rows = BUST_ART_FONT_PAL_ROW + 1;
	if (out->clut_count > 7 && out->clut_count < rows) {
		u16 *c = bust_calloc((size_t)rows * 256, sizeof(u16));
		memcpy(c, out->clut, (size_t)out->clut_count * 256 * sizeof(u16));
		for (int i = 0; i < 5; i++) {
			c[BUST_ART_FONT_PAL_ROW_SEL * 256 + i] = out->clut[6 * 256 + to_row[i]];
			c[BUST_ART_FONT_PAL_ROW * 256 + i] = out->clut[7 * 256 + to_row[i]];
		}
		bust_free(out->clut);
		out->clut = c;
		out->clut_count = rows;
	}
	return true;
}

static bool build_atlas(bust_art_font *const f, bust_assets *a, bust_art_font_style const style, bust_texture *const out)
{
	if (style == BUST_ART_FONT_MENU) {
		return build_menu(f, a, out);
	}
	memset(f, 0, sizeof *f);
	static art_word words[16];
	int const nw = load_words(style == BUST_ART_FONT_HEADER ? "font_header" : "font_row", words, 16);
	bust_texture atlas;
	memset(&atlas, 0, sizeof atlas);
	int ax = 0, overlaps[64], no = 0, spaces[8], ns = 0;
	static cut_word c;
	for (int i = 0; i < nw; i++) {
		art_word const *const wd = &words[i];
		bust_archive *const ar = bust_assets_archive(a, wd->archive);
		bust_texture t;
		if (!ar || !bust_archive_texture(ar, wd->entry, &t)) {
			continue;
		}
		if (t.direct || wd->u + wd->w > t.w || wd->v + wd->h > t.h || wd->w > MAX_W || wd->h > MAX_H) {
			bust_texture_free(&t); continue;
		}
		if (!atlas.index) {   /* the atlas takes the first sheet's palette rows (the three sheets' indices 0..4 agree) */
			f->height = wd->h;
			atlas.w = ATLAS_W;
			atlas.h = (u32)wd->h;
			atlas.index = bust_calloc((size_t)atlas.w * atlas.h, 1);
			atlas.clut_count = t.clut_count;
			atlas.clut = bust_alloc((size_t)t.clut_count * 256 * sizeof(u16));
			if (!atlas.index || !atlas.clut) {
				bust_texture_free(&t); bust_texture_free(&atlas); return false;
			}
			memcpy(atlas.clut, t.clut, (size_t)t.clut_count * 256 * sizeof(u16));
		}
		c.w = wd->w;
		c.h = wd->h;
		for (int y = 0; y < c.h; y++) {
			for (int x = 0; x < c.w; x++) {
				u8 const ix = t.index[(size_t)(wd->v + y) * t.w + wd->u + x];
				c.idx[y][x] = ix <= 4 ? ix : 0;
			}
		}
		bust_texture_free(&t);
		int letters = 0;
		for (char const *p = wd->word; *p; p++) {
			letters += *p != ' ';
		}
		if (!cut(&c, style, letters, &f->dropped)) {
			continue;
		}
		f->words_cut++;
		if (i < 8) {
			int q = 0;
			for (char const *p = wd->word; *p && q < c.n; p++) {
				if (*p != ' ') {
					f->src[i].ch[q] = *p; f->src[i].x[q] = (s16)c.x0[q]; q++;
				}
			}
			f->src[i].n = q;
		}
		/* the letters in the word's order, spaces between */
		int k = 0;
		for (char const *p = wd->word; *p; p++) {
			if (*p == ' ') {
				if (k > 0 && k < c.n && ns < 8) {
					spaces[ns++] = c.x0[k] - c.x1[k - 1] - 1;
				}
				continue;
			}
			if (k > 0 && p[-1] != ' ' && no < 64) {
				overlaps[no++] = c.x1[k - 1] + 1 - c.x0[k];
			}
			bust_art_glyph *g = &f->glyph[(u8)*p & 127];
			int const gw = c.x1[k] - c.x0[k] + 1;
			/* the letter with the fewest neighbours wins (a word's end over its middle: less of it is shared) */
			int const nbrs = (p > wd->word && p[-1] != ' ') + (p[1] && p[1] != ' ');
			if (g->on && nbrs < g->nbrs && gw > 0 && ax + gw <= ATLAS_W) {
				g->on = false;
			}
			if (!g->on && gw > 0 && ax + gw <= ATLAS_W) {
				for (int y = 0; y < c.h && y < (int)atlas.h; y++) {
					for (int x = c.x0[k]; x <= c.x1[k]; x++) {
						if (c.owner[y][x] & (1u << k)) {
							atlas.index[(size_t)y * atlas.w + ax + (x - c.x0[k])] = c.fill[y][x] == k || c.fill[y][x] < 0 ? c.idx[y][x] : 4;
						}
					}
				}
				*g = (bust_art_glyph){ (u16)ax, 0, (u16)gw, (u16)c.h, true, (u8)i, (u8)k, (u8)nbrs };
				ax += gw + 1;
			}
			k++;
		}
	}
	if (!atlas.index) {
		return false;
	}
	if (style == BUST_ART_FONT_HEADER) {
		synth_letters(f, &atlas, &ax, style);
	}
	if (no) {
		qsort(overlaps, (size_t)no, sizeof(int), cmp_int); f->overlap = overlaps[no / 2];
	}
	/* a space: the row words' own (the gap between the letters' boxes); the headers' words are separate sprites 4 apart */
	int const gap = ns ? spaces[0] : 4;
	f->space = gap + f->overlap;
	f->glyph[' '] = (bust_art_glyph){ 0, 0, 0, 0, true, 0, 0, 0 };
	*out = atlas;
	return f->words_cut > 0;
}

bool bust_art_font_build(bust_art_font *const f, bust_assets *a, bust_renderer *r, bust_art_font_style const style)
{
	bust_texture atlas;
	memset(&atlas, 0, sizeof atlas);
	bool ok = build_atlas(f, a, style, &atlas);
	f->tex = ok && r ? bust_gfx_upload_texture(r, &atlas) : 0;
	bust_gfx_lettering(r, f->tex);
	bust_texture_free(&atlas);
	return ok;
}

/* ── The extracted files: <dir>/fonts/<name>.png (RGBA, the letters in the style's palette row) and <name>.txt ── */

static char const *font_name(bust_art_font_style const st) { return st == BUST_ART_FONT_MENU ? "font" : st == BUST_ART_FONT_HEADER ? "header" : "row"; }
static int font_png_row(bust_art_font_style st) { return st == BUST_ART_FONT_ROW ? 7 : 1; }   /* the colours the PNG shows */
enum { FONT_INDICES = 5 };   /* the letters use indices 0..4 */

static void rgb_of(u16 c, u8 *d) { d[0] = (u8)((c & 31) << 3); d[1] = (u8)(((c >> 5) & 31) << 3); d[2] = (u8)(((c >> 10) & 31) << 3); }

bool bust_art_font_extract(bust_assets *a, char const *const dir)
{
	char path[1024];
	snprintf(path, sizeof path, "%s/fonts", dir);
	bust_make_dirs(path);
	for (int st = BUST_ART_FONT_MENU; st <= BUST_ART_FONT_MENU; st++) {   /* the one font the menus use */
		static bust_art_font f;
		bust_texture at;
		memset(&at, 0, sizeof at);
		if (!build_atlas(&f, a, (bust_art_font_style)st, &at)) {
			bust_texture_free(&at); return false;
		}
		int const row = font_png_row((bust_art_font_style)st);
		/* the sheet: the alphabet in three lines (A..M, N..Z, 0..9), each letter in its own cell GAP apart; the glyph lines
		 * of the .txt name the cells */
		static char const *const lines[] = { "ABCDEFGHIJKLM", "NOPQRSTUVWXYZ", "0123456789" };
		enum { GAP = 4 };
		int lh = (int)at.h + GAP, w = 0, ht = 3 * lh + GAP;
		static bust_art_glyph cell[128];
		memset(cell, 0, sizeof cell);
		for (int l = 0; l < 3; l++) {
			int x = GAP;
			for (char const *p = lines[l]; *p; p++) {
				bust_art_glyph const *g = &f.glyph[(u8)*p];
				if (!g->on) {
					continue;
				}
				cell[(u8)*p] = (bust_art_glyph){ (u16)x, (u16)(GAP + l * lh), g->w, g->h, true, 0, 0, 0 };
				x += g->w + GAP;
			}
			if (x > w) {
				w = x;
			}
		}
		u8 *rgba = bust_calloc((size_t)w * ht * 4, 1);
		for (int c = 0; c < 128; c++) {
			bust_art_glyph const *const g = &f.glyph[c], *const cl = &cell[c];
			if (!cl->on) {
				continue;
			}
			for (int y = 0; y < g->h; y++) {
				for (int x = 0; x < g->w; x++) {
					u8 i = at.index[(size_t)(g->v + y) * at.w + g->u + x];
					if (!i) {
						continue;
					}
					u8 *d = &rgba[((size_t)(cl->v + y) * w + cl->u + x) * 4];
					rgb_of(at.clut[row * 256 + i], d);
					d[3] = 255;
				}
			}
		}
		size_t len = 0;
		u8 *png = bust_png_encode(rgba, (u32)w, (u32)ht, 4, &len);
		bust_free(rgba);
		snprintf(path, sizeof path, "%s/fonts/%s.png", dir, font_name((bust_art_font_style)st));
		bool const png_ok = png && bust_write_file(path, png, len, false);
		bust_free(png);
		snprintf(path, sizeof path, "%s/fonts/%s.txt", dir, font_name((bust_art_font_style)st));
		FILE *const tf = fopen(path, "w");
		if (tf) {
			fprintf(tf, "# The menus' font (engine/src/app/art_font.h), cut from the disc by the content extraction: %s.png holds the\n"
				"# alphabet (A..M, N..Z, 0..9) in palette row %d's colours; each pixel maps back to the nearest of them (transparent:\n"
				"# none). Edit, replace or add letters freely: draw them in the PNG and give each a glyph line.\n",
				font_name((bust_art_font_style)st), row);
			fprintf(tf, "height %d\noverlap %d\nspace %d\npng_row %d\n", f.height, f.overlap, f.space, row);
			for (u32 r = 0; r < at.clut_count; r++) {
				fprintf(tf, "palette %u", r);
				for (int i = 0; i < FONT_INDICES; i++) {
					fprintf(tf, " %04x", at.clut[r * 256 + i]);
				}
				fputc('\n', tf);
			}
			fprintf(tf, "# glyph <char> <x> <y> <width> <height>: the letter's cell in the PNG\n");
			for (int c = 33; c < 127; c++) {
				if (cell[c].on) {
					fprintf(tf, "glyph %c %d %d %d %d\n", c, cell[c].u, cell[c].v, cell[c].w, cell[c].h);
				}
			}
			fclose(tf);
		}
		bust_texture_free(&at);
		if (!png_ok || !tf) {
			return false;
		}
	}
	return true;
}

/* The user's own copy (fonts/<name>-custom.txt and .png, made by hand; the content extraction never writes them) over the
 * extracted one: the configuration directory's first (every build and content directory shares it), then the content
 * directory's. `out` is the path without its extension. */
static void font_base(char const *const dir, bust_art_font_style const style, char *const out, size_t const n)
{
	char const *const dirs[2] = { bust_config_dir(), dir };
	for (int i = 0; i < 2; i++) {
		if (!dirs[i] || !dirs[i][0]) {
			continue;
		}
		char path[1024];
		snprintf(path, sizeof path, "%s/fonts/%s-custom.txt", dirs[i], font_name(style));
		FILE *c = fopen(path, "r");
		if (!c) {
			continue;
		}
		fclose(c);
		snprintf(out, n, "%s/fonts/%s-custom", dirs[i], font_name(style));
		return;
	}
	snprintf(out, n, "%s/fonts/%s", dir, font_name(style));
}

bool bust_art_font_load(bust_art_font *const f, bust_renderer *const r, char const *const dir, bust_art_font_style const style)
{
	memset(f, 0, sizeof *f);
	char path[1100], base[1024];
	font_base(dir, style, base, sizeof base);
	snprintf(path, sizeof path, "%s.txt", base);
	FILE *const tf = fopen(path, "r");
	if (!tf) {
		return false;
	}
	static u16 pal[16][FONT_INDICES];
	int rows = 0, png_row = font_png_row(style);
	char line[256];
	while (fgets(line, sizeof line, tf)) {
		int a = 0, b = 0, c = 0, d = 0, ri = 0;
		char ch = 0;
		unsigned v[FONT_INDICES];
		if (sscanf(line, "height %d", &a) == 1) {
			f->height = a;
		} else if (sscanf(line, "overlap %d", &a) == 1) {
			f->overlap = a;
		} else if (sscanf(line, "space %d", &a) == 1) {
			f->space = a;
		} else if (sscanf(line, "png_row %d", &a) == 1) {
			png_row = a;
		} else if (sscanf(line, "palette %d %x %x %x %x %x", &ri, &v[0], &v[1], &v[2], &v[3], &v[4]) == 6 && ri >= 0 && ri < 16) {
			for (int i = 0; i < FONT_INDICES; i++) {
				pal[ri][i] = (u16)v[i];
			}
			if (ri + 1 > rows) {
				rows = ri + 1;
			}
		} else if (sscanf(line, "glyph %c %d %d %d %d", &ch, &a, &b, &c, &d) == 5 && ch > 32 && ch < 127) {
			f->glyph[(u8)ch] = (bust_art_glyph){ (u16)a, (u16)b, (u16)c, (u16)d, true, 0xff, 0, 0 };
		}
	}
	fclose(tf);
	if (!rows || png_row >= rows || f->height <= 0) {
		return false;
	}
	snprintf(path, sizeof path, "%s.png", base);
	blob file = { 0 };
	bust_image img;
	memset(&img, 0, sizeof img);
	bool ok = blob_read_file(&file, path) && bust_png_decode(file.data, file.size, &img) && img.channels == 4;
	blob_free(&file);
	if (!ok) {
		bust_free(img.pixels); return false;
	}
	bust_texture at;
	memset(&at, 0, sizeof at);
	at.w = img.width;
	at.h = img.height;
	at.index = bust_calloc((size_t)at.w * at.h, 1);
	at.clut_count = (u32)rows;
	at.clut = bust_calloc((size_t)rows * 256, sizeof(u16));
	for (int ri = 0; ri < rows; ri++) {
		for (int i = 0; i < FONT_INDICES; i++) {
			at.clut[ri * 256 + i] = pal[ri][i];
		}
	}
	u8 ref[FONT_INDICES][3];
	for (int i = 0; i < FONT_INDICES; i++) {
		rgb_of(pal[png_row][i], ref[i]);
	}
	for (u32 y = 0; y < at.h; y++) {
		for (u32 x = 0; x < at.w; x++) {
			u8 const *s = &img.pixels[((size_t)y * at.w + x) * 4];
			if (s[3] < 128) {
				continue;
			}
			int best = 1, bd = 1 << 30;
			for (int i = 1; i < FONT_INDICES; i++) {
				int const d0 = s[0] - ref[i][0], d1 = s[1] - ref[i][1], d2 = s[2] - ref[i][2], dd = d0 * d0 + d1 * d1 + d2 * d2;
				if (dd < bd) {
					bd = dd; best = i;
				}
			}
			at.index[(size_t)y * at.w + x] = (u8)best;
		}
	}
	bust_free(img.pixels);
	f->glyph[' '] = (bust_art_glyph){ 0, 0, 0, 0, true, 0, 0, 0 };
	f->words_cut = -1;   /* loaded, not cut */
	f->tex = r ? bust_gfx_upload_texture(r, &at) : 0;
	bust_gfx_lettering(r, f->tex);
	bust_texture_free(&at);
	return true;
}

void bust_art_font_free(bust_art_font *const f, bust_renderer *const r)
{
	if (f && f->tex && r) {
		bust_gfx_free_texture(r, f->tex);
	}
	if (f) {
		f->tex = 0;
	}
}

bool bust_art_font_covers(bust_art_font const *const f, char const *s)
{
	if (!f || !s || !*s) {
		return false;
	}
	for (; *s; s++) {
		if (!f->glyph[(u8)*s & 127].on || (u8)*s > 127) {
			return false;
		}
	}
	return true;
}

int bust_art_font_width(bust_art_font const *const f, char const *s)
{
	int w = 0;
	bool prev = false;
	for (; s && *s; s++) {
		bust_art_glyph const *const g = &f->glyph[(u8)*s & 127];
		if (*s == ' ') {
			w += f->space - (prev ? f->overlap : 0); prev = false; continue;
		}
		if (!g->on) {
			continue;
		}
		w += g->w - (prev ? f->overlap : 0);
		prev = true;
	}
	return w;
}
