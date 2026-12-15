/* upscale.c — see upscale.h. */
#include "upscale.h"

#include "../util/pool.h"

#include <math.h>
#include <string.h>

/* The rules' weights. Two colours nearer than ALIKE count as one in the tests on a line's surroundings; a corner whose
 * edge is DOMINANT times weaker one way than the other is cut along a line whatever surrounds it; a line is shallow (or
 * steep) where the colours along it are STEEP times nearer than across; the pair across a corner weighs CENTRE times a
 * pair beside it. Distances are luma and chroma of 8-bit channels (0..about 255); FAR parts two kinds of texel
 * (transparent, opaque, STP), which never stand for each other. */
#define ALIKE 30.0f
#define DOMINANT 3.6f
#define STEEP 2.2f
#define CENTRE 4.0f
#define FAR 1000.0f

/* A corner's cut: none, along an edge, along a dominant edge. Two bits a corner of a texel, at these shifts. */
enum { CUT_NONE, CUT_EDGE, CUT_DOMINANT };
enum { SHIFT_BR = 0, SHIFT_BL = 2, SHIFT_TR = 4, SHIFT_TL = 6 };

/* The shapes a corner is cut in, the corner being the bottom right one of the texel ([0, 1] x [0, 1], y down): a rounded
 * corner; a 45-degree line through the two sides' midpoints; a shallow line (to the bottom left texel's corner from the
 * right side's midpoint), a steep one (its mirror), or both. */
enum { SHAPE_CORNER, SHAPE_DIAGONAL, SHAPE_SHALLOW, SHAPE_STEEP, SHAPE_BOTH, SHAPE_COUNT };

/* Which of the s x s new texels each shape takes (row-major). */
typedef u8 upscale_masks[SHAPE_COUNT][BUST_UPSCALE_MAX * BUST_UPSCALE_MAX];

/* The side of a shape's edge a point is on: 1 inside, 0 on the edge, -1 outside. */
static int shape_side(int const shape, float const x, float const y)
{
	float d;
	switch (shape) {
	case SHAPE_CORNER:
		if (x <= 0.5f || y <= 0.5f) {
			return -1;
		}
		d = (x - 0.5f) * (x - 0.5f) + (y - 0.5f) * (y - 0.5f) - 0.25f;
		break;
	case SHAPE_DIAGONAL: d = x + y - 1.5f; break;
	case SHAPE_SHALLOW: d = y + 0.5f * x - 1.0f; break;
	case SHAPE_STEEP: d = x + 0.5f * y - 1.0f; break;
	default: {
		int const a = shape_side(SHAPE_SHALLOW, x, y), b = shape_side(SHAPE_STEEP, x, y);
		return a > b ? a : b;
	}
	}
	return d > 0.0f ? 1 : d < 0.0f ? -1 : 0;
}

/* A new texel takes the shape's colour when at least half of it lies inside (8 x 8 samples, those on the edge counted
 * half). The sample points are dyadic, so the tests are exact. */
static void masks_make(int const s, upscale_masks m)
{
	enum { SAMPLES = 8 };
	for (int shape = 0; shape < SHAPE_COUNT; shape++) {
		for (int j = 0; j < s; j++) {
			for (int i = 0; i < s; i++) {
				int score = 0;
				for (int b = 0; b < SAMPLES; b++) {
					for (int a = 0; a < SAMPLES; a++) {
						float const x = ((float)i + ((float)a + 0.5f) / SAMPLES) / (float)s;
						float const y = ((float)j + ((float)b + 0.5f) / SAMPLES) / (float)s;
						score += shape_side(shape, x, y) + 1;
					}
				}
				m[shape][j * s + i] = score >= SAMPLES * SAMPLES;
			}
		}
	}
}

/* An entry's kind: 0 transparent (colour 0), 1 opaque, 2 with the STP bit. */
static int entry_kind(u16 const c) { return c == 0 ? 0 : c & 0x8000 ? 2 : 1; }
static float chan8(int const c5) { return (float)((c5 << 3) | (c5 >> 2)); }

/* Two RGB555 entries apart: the luma and chroma (BT.2020's weights) of their difference. */
static float entry_dist(u16 const a, u16 const b)
{
	int const ka = entry_kind(a), kb = entry_kind(b);
	if (ka != kb) {
		return FAR;
	}
	if (ka == 0) {
		return 0.0f;
	}
	float const dr = chan8(a & 31) - chan8(b & 31), dg = chan8((a >> 5) & 31) - chan8((b >> 5) & 31);
	float const db = chan8((a >> 10) & 31) - chan8((b >> 10) & 31);
	float const y = 0.2627f * dr + 0.6780f * dg + 0.0593f * db;
	float const cb = (db - y) * (0.5f / (1.0f - 0.0593f)), cr = (dr - y) * (0.5f / (1.0f - 0.2627f));
	return sqrtf(y * y + cb * cb + cr * cr);
}

/* ADAPTIVE's classes of texel: flat colour and shading, whose hard edges are cut and whose like colours the filter blends;
 * a speck among specks or a dither's texel (lights, noise, small print), left as it is; a rim, the texel of an edge the
 * art drew smoothed, whose new texels take the colour of one or the other of the two flat areas it lies between. */
enum { CLASS_PLAIN = 0, CLASS_DETAIL, CLASS_LIVE, CLASS_RIM };
int bust_upscale_detail_blend = BUST_UPSCALE_BLEND_ALL;

/* The palette rows a cell of the plane is drawn with decide how far apart two indices are there: a page holds pictures
 * drawn with different rows, and two indices alike in one row are unrelated colours in another. One table of distances
 * for each set of rows the texture's cells name (bust_texture.row_cells), the first for every row (a cell not drawn yet,
 * a texture without the cells). */
enum { ROW_SETS = 64 };
typedef struct {
	u8 const *plane;
	int w, h;
	int n;            /* the indices compared: 0..n-1 */
	int s;
	upscale_masks mask;
	float *dist;      /* n x n: two indices apart, the farthest under the rows of the table in use (dist_use) */
	float *tables;    /* `sets` tables of n x n */
	u32 set_rows[ROW_SETS];
	int sets;
	bool classed;     /* ADAPTIVE: the blends written above the indices */
	u8 *klass;        /* ADAPTIVE: the class of each texel of the rectangle kx, ky, kw, kh (NULL: the other methods) */
	u8 *rim;          /* two indices for each texel of that rectangle: a rim's two flat colours */
	int kx, ky, kw, kh;
	u32 const *cells; /* the texture's row_cells, or NULL */
	bool has_live;    /* some cell is live (BUST_TEX_CELL_LIVE) */
	u8 *cell_set;     /* each cell's table */
	int cw, ch;
} upscale_ctx;

static inline int wrap(int v, int const size)
{
	if (v >= 0 && v < size) {
		return v;   /* nearly every texel: no divide */
	}
	v %= size;
	return v < 0 ? v + size : v;
}
static inline int texel(upscale_ctx const *const c, int const x, int const y) { return c->plane[(size_t)wrap(y, c->h) * (size_t)c->w + (size_t)wrap(x, c->w)]; }
static inline float dist(upscale_ctx const *const c, int const a, int const b) { return c->dist[a * c->n + b]; }
static inline bool same(upscale_ctx const *const c, int const a, int const b) { return a == b || c->dist[a * c->n + b] == 0.0f; }
static inline bool alike(upscale_ctx const *const c, int const a, int const b) { return c->dist[a * c->n + b] < ALIKE; }
/* Whether texel (x, y) lies in a live cell: one whose texels are written while the texture is drawn. ADAPTIVE leaves a
 * live texel as it is and lets it decide nothing of the texels around it, so a write costs its own texels alone. */
static inline bool live_at(upscale_ctx const *const c, int const x, int const y)
{
	return c->has_live && (c->cells[(size_t)(wrap(y, c->h) >> 2) * (size_t)c->cw + (size_t)(wrap(x, c->w) >> 2)] & BUST_TEX_CELL_LIVE) != 0;
}
/* Whether index e is like texel (x, y); a live texel passes for like any. */
static inline bool like_at(upscale_ctx const *const c, int const e, int const x, int const y) { return live_at(c, x, y) || alike(c, e, texel(c, x, y)); }

/* Table `set`: two indices apart, the farthest under the rows of `mask`. */
static void table_make(upscale_ctx const *const c, bust_texture const *const t, int const set, u32 const mask)
{
	float *const d = c->tables + (size_t)set * (size_t)c->n * (size_t)c->n;
	int const rows = t->clut ? (int)t->clut_count : 0;
	for (int a = 0; a < c->n; a++) {
		d[a * c->n + a] = 0.0f;
		for (int b = a + 1; b < c->n; b++) {
			float far = rows ? 0.0f : FAR;
			for (int r = 0; r < rows; r++) {
				if (!(mask >> (r < 31 ? r : 31) & 1)) {
					continue;
				}
				float const e = entry_dist(t->clut[(size_t)r * 256 + (size_t)a], t->clut[(size_t)r * 256 + (size_t)b]);
				if (e > far) {
					far = e;
				}
			}
			d[a * c->n + b] = d[b * c->n + a] = far;
		}
	}
}

static void ctx_free(upscale_ctx *const c)
{
	bust_free(c->tables);
	bust_free(c->cell_set);
}

static bool ctx_make(upscale_ctx *const c, bust_texture const *const t)
{
	c->plane = t->index;
	c->w = (int)t->w;
	c->h = (int)t->h;
	int top = 0;
	size_t const count = (size_t)t->w * t->h;
	for (size_t i = 0; i < count && top < 255; i++) {
		if (t->index[i] > top) {
			top = t->index[i];
		}
	}
	c->n = top + 1;
	c->classed = t->classed && c->n <= BUST_UPSCALE_INDEX_MASK + 1;
	c->cells = t->row_cells;
	c->cw = (c->w + 3) / 4;
	c->ch = (c->h + 3) / 4;
	c->cell_set = NULL;
	c->has_live = false;
	c->sets = 1;
	c->set_rows[0] = 0xffffffffu;
	size_t const ncells = (size_t)c->cw * (size_t)c->ch;
	u32 const all = t->clut_count >= 31 ? ~BUST_TEX_CELL_LIVE : (1u << t->clut_count) - 1u;
	for (size_t i = 0; c->cells && i < ncells && !c->has_live; i++) {
		c->has_live = (c->cells[i] & BUST_TEX_CELL_LIVE) != 0;
	}
	if (c->cells && c->n <= 16) {   /* 8-bit art has a row or two: every row */
		c->cell_set = bust_calloc(ncells, 1);
		if (!c->cell_set) {
			return false;
		}
		for (size_t i = 0; i < ncells; i++) {
			u32 const m = c->cells[i] & all;
			if (!m || m == all) {
				continue;
			}
			int k = 1;
			while (k < c->sets && c->set_rows[k] != m) {
				k++;
			}
			if (k == c->sets) {
				if (c->sets == ROW_SETS) {
					continue;
				}
				c->set_rows[c->sets++] = m;
			}
			c->cell_set[i] = (u8)k;
		}
	}
	c->tables = bust_alloc((size_t)c->sets * (size_t)c->n * (size_t)c->n * sizeof(float));
	if (!c->tables) {
		bust_free(c->cell_set);
		return false;
	}
	for (int k = 0; k < c->sets; k++) {
		table_make(c, t, k, c->set_rows[k]);
	}
	c->dist = c->tables;
	return true;
}

/* The table of texel (x, y)'s cell in use. */
static inline void dist_use(upscale_ctx *const c, int const x, int const y)
{
	if (c->cell_set) {
		c->dist = c->tables + (size_t)c->cell_set[(size_t)(wrap(y, c->h) >> 2) * (size_t)c->cw + (size_t)(wrap(x, c->w) >> 2)] * (size_t)c->n * (size_t)c->n;
	}
}

/* The cuts of the four texels around the point between (gx, gy) and (gx + 1, gy + 1), into `cut` (a texel's byte at
 * cut[(y - oy) * cw + (x - ox)]). The point's diagonal whose two texels' surroundings differ less is an edge's way; the
 * two texels on the other diagonal get their corner there cut, unless the texel is like a neighbour beside it. */
static void corner_cuts(upscale_ctx const *const c, int const gx, int const gy, u8 *const cut, int const ox, int const oy, int const cw)
{
	/*   . b q .
	 *   e f g h
	 *   i j k l
	 *   . n o .   f at (gx, gy) */
	int const b = texel(c, gx, gy - 1), q = texel(c, gx + 1, gy - 1);
	int const e = texel(c, gx - 1, gy), f = texel(c, gx, gy), g = texel(c, gx + 1, gy), h = texel(c, gx + 2, gy);
	int const i = texel(c, gx - 1, gy + 1), j = texel(c, gx, gy + 1), k = texel(c, gx + 1, gy + 1), l = texel(c, gx + 2, gy + 1);
	int const n = texel(c, gx, gy + 2), o = texel(c, gx + 1, gy + 2);
	if ((same(c, f, g) && same(c, j, k)) || (same(c, f, j) && same(c, g, k))) {
		return;
	}
	/* along j-g: the steps beside that diagonal, and across it f-k; and the other way round */
	float const jg = dist(c, i, f) + dist(c, f, q) + dist(c, n, k) + dist(c, k, h) + CENTRE * dist(c, j, g);
	float const fk = dist(c, e, j) + dist(c, j, o) + dist(c, b, g) + dist(c, g, l) + CENTRE * dist(c, f, k);
	u8 *const row0 = cut + (size_t)(gy - oy) * (size_t)cw + (size_t)(gx - ox), *const row1 = row0 + cw;
	if (jg < fk) {
		u8 const v = DOMINANT * jg < fk ? CUT_DOMINANT : CUT_EDGE;
		if (!same(c, f, g) && !same(c, f, j)) {
			row0[0] |= (u8)(v << SHIFT_BR);
		}
		if (!same(c, k, j) && !same(c, k, g)) {
			row1[1] |= (u8)(v << SHIFT_TL);
		}
	} else if (fk < jg) {
		u8 const v = DOMINANT * fk < jg ? CUT_DOMINANT : CUT_EDGE;
		if (!same(c, j, f) && !same(c, j, k)) {
			row1[0] |= (u8)(v << SHIFT_TR);
		}
		if (!same(c, g, f) && !same(c, g, k)) {
			row0[1] |= (u8)(v << SHIFT_BL);
		}
	}
}

/* ADAPTIVE's class of texel (x, y), inside the rectangle the classes were made for. */
static inline int class_at(upscale_ctx const *const c, int const x, int const y) { return c->klass[(size_t)(y - c->ky) * (size_t)c->kw + (size_t)(x - c->kx)]; }

/* A corner's shift by its direction (dx, dy each -1 or 1). */
static inline int corner_shift(int const dx, int const dy) { return dy > 0 ? (dx > 0 ? SHIFT_BR : SHIFT_BL) : (dx > 0 ? SHIFT_TR : SHIFT_TL); }

/* (dx, dy) turned r quarter turns clockwise (y down). */
static inline void turn(int r, int *const dx, int *const dy)
{
	while (r-- > 0) {
		int const t = *dx;
		*dx = -*dy;
		*dy = t;
	}
}

/* Texel (x, y)'s s x s new texels into out (rows `stride` apart): its own index, with each cut corner in the shape the
 * neighbourhood gives it, coloured by the nearer of the two texels beside that corner. */
static void texel_out(upscale_ctx const *const c, int const x, int const y, u8 const cuts, u8 *const out, size_t const stride)
{
	int const s = c->s;
	int const own = texel(c, x, y);
	for (int j = 0; j < s; j++) {
		memset(out + (size_t)j * stride, own, (size_t)s);
	}
	if (!cuts || (c->klass && class_at(c, x, y) != CLASS_PLAIN)) {
		return;
	}
	int ring[3][3];   /* the 3 x 3 around the texel, as it lies */
	for (int dy = -1; dy <= 1; dy++) {
		for (int dx = -1; dx <= 1; dx++) {
			ring[dy + 1][dx + 1] = texel(c, x + dx, y + dy);
		}
	}
	for (int r = 0; r < 4; r++) {
		/* the corner turned to the bottom right: a b q / d e f / g h i as the rules name them */
		int cx = 1, cy = 1;
		turn(r, &cx, &cy);
		int const cut = (cuts >> corner_shift(cx, cy)) & 3;
		if (!cut) {
			continue;
		}
		int k[3][3];
		for (int dy = -1; dy <= 1; dy++) {
			for (int dx = -1; dx <= 1; dx++) {
				int ax = dx, ay = dy;
				turn(r, &ax, &ay);
				k[dy + 1][dx + 1] = ring[ay + 1][ax + 1];
			}
		}
		int const b = k[0][1], q = k[0][2], d = k[1][0], e = k[1][1], f = k[1][2], g = k[2][0], h = k[2][1], i = k[2][2];
		int tx = 1, ty = -1, lx = -1, ly = 1;   /* the corners on either side of this one: top right, bottom left */
		turn(r, &tx, &ty);
		turn(r, &lx, &ly);
		int const cut_tr = (cuts >> corner_shift(tx, ty)) & 3, cut_bl = (cuts >> corner_shift(lx, ly)) & 3;
		bool line = true;
		if (cut < CUT_DOMINANT) {
			if (cut_tr && !alike(c, e, g)) {
				line = false;   /* a texel cut at two neighbouring corners: a lone texel, rounded, not cut through */
			} else if (cut_bl && !alike(c, e, q)) {
				line = false;
			} else if (!alike(c, e, i) && alike(c, g, h) && alike(c, h, i) && alike(c, i, f) && alike(c, f, q)) {
				line = false;   /* the inside of an L of one colour: its corner rounded only */
			}
		}
		bool const beside = dist(c, e, f) <= dist(c, e, h);
		int const take = beside ? f : h;
		if (c->klass) {
			/* ADAPTIVE: like colours are blended by the filter, not cut; a texel of detail gives no colour to a cut */
			int ax = beside ? 1 : 0, ay = beside ? 0 : 1;
			turn(r, &ax, &ay);
			if (alike(c, e, take) || class_at(c, x + ax, y + ay) != CLASS_PLAIN) {
				continue;
			}
		}
		int shape = SHAPE_CORNER;
		if (line) {
			float const fg = dist(c, f, g), hq = dist(c, h, q);
			bool const shallow = STEEP * fg <= hq && !same(c, e, g) && !same(c, d, g);
			bool const steep = STEEP * hq <= fg && !same(c, e, q) && !same(c, b, q);
			shape = shallow ? (steep ? SHAPE_BOTH : SHAPE_SHALLOW) : steep ? SHAPE_STEEP : SHAPE_DIAGONAL;
		}
		u8 const *const m = c->mask[shape];
		for (int j = 0; j < s; j++) {
			for (int i2 = 0; i2 < s; i2++) {
				if (!m[j * s + i2]) {
					continue;
				}
				/* the new texel's place turned as the corner is: doubled coordinates about the texel's centre */
				int u = 2 * i2 - (s - 1), v = 2 * j - (s - 1);
				turn(r, &u, &v);
				out[(size_t)((v + s - 1) / 2) * stride + (size_t)((u + s - 1) / 2)] = (u8)take;
			}
		}
	}
}

/* ── SCALE and MMPX: index planes scaled 2X (or 3X) by rules of equal neighbours ── */

/* An index of a w x h plane, wrapped. */
static inline int at_plane(u8 const *const p, int const w, int const h, int const x, int const y) { return p[(size_t)wrap(y, h) * (size_t)w + (size_t)wrap(x, w)]; }

/* The EPX rules (Scale2x, Scale3x) on a w x h index plane: a new (w * s) x (h * s) plane (s 2 or 3), NULL out of memory. */
static u8 *epx_plane(upscale_ctx const *const c, u8 const *const p, int const w, int const h, int const s)
{
	u8 *const out = bust_alloc((size_t)w * s * (size_t)h * s);
	if (!out) {
		return NULL;
	}
	size_t const ow = (size_t)w * s;
	for (int y = 0; y < h; y++) {
		for (int x = 0; x < w; x++) {
			int const a = at_plane(p, w, h, x - 1, y - 1), b = at_plane(p, w, h, x, y - 1), cc = at_plane(p, w, h, x + 1, y - 1);
			int const d = at_plane(p, w, h, x - 1, y), e = at_plane(p, w, h, x, y), f = at_plane(p, w, h, x + 1, y);
			int const g = at_plane(p, w, h, x - 1, y + 1), hh = at_plane(p, w, h, x, y + 1), i = at_plane(p, w, h, x + 1, y + 1);
			u8 *const o = out + (size_t)y * s * ow + (size_t)x * s;
			int v[9];
			for (int k = 0; k < 9; k++) {
				v[k] = e;
			}
			bool const open = !same(c, b, hh) && !same(c, d, f);
			if (s == 2 && open) {
				v[0] = same(c, d, b) ? d : e;
				v[1] = same(c, b, f) ? f : e;
				v[2] = same(c, d, hh) ? d : e;
				v[3] = same(c, hh, f) ? f : e;
			} else if (s == 3 && open) {
				v[0] = same(c, d, b) ? d : e;
				v[1] = (same(c, d, b) && !same(c, e, cc)) || (same(c, b, f) && !same(c, e, a)) ? b : e;
				v[2] = same(c, b, f) ? f : e;
				v[3] = (same(c, d, b) && !same(c, e, g)) || (same(c, d, hh) && !same(c, e, a)) ? d : e;
				v[5] = (same(c, b, f) && !same(c, e, i)) || (same(c, hh, f) && !same(c, e, cc)) ? f : e;
				v[6] = same(c, d, hh) ? d : e;
				v[7] = (same(c, d, hh) && !same(c, e, i)) || (same(c, hh, f) && !same(c, e, g)) ? hh : e;
				v[8] = same(c, hh, f) ? f : e;
			}
			for (int j = 0; j < s; j++) {
				for (int k = 0; k < s; k++) {
					o[(size_t)j * ow + (size_t)k] = (u8)v[j * s + k];
				}
			}
		}
	}
	return out;
}

/* MMPX's rules as the engine has them, on a w x h index plane: a new 2w x 2h plane, NULL out of memory. Each corner of a
 * texel, turned to the bottom right (b above, d left, f right, h below, a c g i the diagonals, r two right, s two
 * below): it takes f where f and h are one and differ from e, b and d (EPX's corner), unless e has nothing like it on
 * the far sides (a lone texel, kept) or runs on as a thin diagonal through i; and on a 2:1 step (h's colour along g and
 * h below, f and r beside) the half of the texel next to the step takes it too. */
static u8 *mmpx_plane(upscale_ctx const *const c, u8 const *const p, int const w, int const h)
{
	u8 *const out = bust_alloc((size_t)w * 2 * (size_t)h * 2);
	if (!out) {
		return NULL;
	}
	size_t const ow = (size_t)w * 2;
	u8 turned[4][25];   /* for each turn, the place in the 5 x 5 (as it lies) of each place of the turned one */
	for (int r = 0; r < 4; r++) {
		for (int dy = -2; dy <= 2; dy++) {
			for (int dx = -2; dx <= 2; dx++) {
				int ax = dx, ay = dy;
				turn(r, &ax, &ay);
				turned[r][(dy + 2) * 5 + dx + 2] = (u8)((ay + 2) * 5 + ax + 2);
			}
		}
	}
	for (int y = 0; y < h; y++) {
		for (int x = 0; x < w; x++) {
			int const e = at_plane(p, w, h, x, y);
			int v[4] = { e, e, e, e };   /* top left, top right, bottom left, bottom right */
			int around[25];   /* the 5 x 5 around the texel, as it lies */
			for (int dy = -2; dy <= 2; dy++) {
				for (int dx = -2; dx <= 2; dx++) {
					around[(dy + 2) * 5 + dx + 2] = at_plane(p, w, h, x + dx, y + dy);
				}
			}
			for (int r = 0; r < 4; r++) {
				/* the neighbours the rules read, turned so that this corner is the bottom right one */
				u8 const *const tr = turned[r];
				int const a = around[tr[6]], b = around[tr[7]], cc = around[tr[8]], d = around[tr[11]], f = around[tr[13]];
				int const g = around[tr[16]], hh = around[tr[17]], i = around[tr[18]], rr = around[tr[14]], ss = around[tr[22]];
				if (!same(c, f, hh) || same(c, f, e) || same(c, f, b) || same(c, hh, d)) {
					continue;
				}
				bool const lone = !same(c, e, b) && !same(c, e, d) && !same(c, e, a);
				bool const diagonal = same(c, e, i) && !same(c, e, cc) && !same(c, e, g);
				if (lone || diagonal) {
					continue;
				}
				/* the corner and, on a 2:1 step, the half beside it, in the texel's own places */
				int put[3][2] = { { 1, 1 }, { 0, 0 }, { 0, 0 } };
				int count = 1;
				if (same(c, hh, g) && same(c, hh, rr) && !same(c, hh, cc)) {
					put[count][0] = -1; put[count][1] = 1; count++;   /* shallow: the bottom left too */
				}
				if (same(c, f, cc) && same(c, f, ss) && !same(c, f, g)) {
					put[count][0] = 1; put[count][1] = -1; count++;   /* steep: the top right too */
				}
				for (int k = 0; k < count; k++) {
					int u = put[k][0], vv = put[k][1];
					turn(r, &u, &vv);
					v[(vv > 0 ? 2 : 0) + (u > 0 ? 1 : 0)] = f;
				}
			}
			u8 *const o = out + (size_t)y * 2 * ow + (size_t)x * 2;
			o[0] = (u8)v[0]; o[1] = (u8)v[1]; o[ow] = (u8)v[2]; o[ow + 1] = (u8)v[3];
		}
	}
	return out;
}

/* SCALE or MMPX at s: 2X once, 4X as 2X twice, 3X (MMPX) the 4X plane sampled at the 3X texels' centres. */
static u8 *rules_plane(upscale_ctx const *const c, int const method, int const s)
{
	int const w = c->w, h = c->h;
	if (method == BUST_UPSCALE_SCALE && s == 3) {
		return epx_plane(c, c->plane, w, h, 3);
	}
	u8 *const two = method == BUST_UPSCALE_SCALE ? epx_plane(c, c->plane, w, h, 2) : mmpx_plane(c, c->plane, w, h);
	if (!two || s == 2) {
		return two;
	}
	u8 *const four = method == BUST_UPSCALE_SCALE ? epx_plane(c, two, w * 2, h * 2, 2) : mmpx_plane(c, two, w * 2, h * 2);
	bust_free(two);
	if (!four || s == 4) {
		return four;
	}
	u8 *const three = bust_alloc((size_t)w * 3 * (size_t)h * 3);
	if (three) {
		for (int y = 0; y < h * 3; y++) {
			for (int x = 0; x < w * 3; x++) {
				three[(size_t)y * w * 3 + (size_t)x] = four[(size_t)((4 * y + 2) / 3) * w * 4 + (size_t)((4 * x + 2) / 3)];
			}
		}
	}
	bust_free(four);
	return three;
}

/* ── CONTOUR: each new texel the class of colours that weighs most around it, along the edge's own direction ── */

/* The weight of a texel at (across, along) an edge is a Gaussian's, NARROW texels wide across it and, where the
 * surroundings have one direction, up to LONG along it: a stepped line is averaged along itself, and a lone texel or a thin
 * line, which has no texel of its own beside it, still outweighs what lies around it. */
#define NARROW 0.35f
#define LONG 1.4f
/* Two colours nearer than CLASS_NEAR are one class, farther than CLASS_FAR two, partly between. */
#define CLASS_NEAR 14.0f
#define CLASS_FAR 44.0f
enum {
	TURNS = 32,      /* the directions of the weights' table, over half a turn */
	STRETCHES = 8,   /* its lengths along the edge */
	TAPS = 5,        /* the texels read around one, a side */
	BAND = 8         /* the rows of texels a thread takes at a time */
};

/* How much one direction rules about a texel: the structure tensor of the colours (xx, xy, yy). */
typedef struct { float xx, xy, yy; } tensor;

/* The weights of the TAPS x TAPS texels around each of the s x s new texels, by direction and length. */
static float *contour_weights(int const s)
{
	float *const t = bust_alloc(sizeof(float) * TURNS * STRETCHES * (size_t)(s * s) * TAPS * TAPS);
	if (!t) {
		return NULL;
	}
	float *o = t;
	for (int a = 0; a < TURNS; a++) {
		float const th = (float)a * (3.14159265f / TURNS), cx = cosf(th), sx = sinf(th);
		for (int l = 0; l < STRETCHES; l++) {
			float const along = NARROW + (LONG - NARROW) * (float)l / (STRETCHES - 1);
			for (int k = 0; k < s * s; k++) {
				float const px = ((float)(k % s) + 0.5f) / (float)s, py = ((float)(k / s) + 0.5f) / (float)s;
				for (int j = -2; j <= 2; j++) {
					for (int i = -2; i <= 2; i++) {
						float const dx = (float)i + 0.5f - px, dy = (float)j + 0.5f - py;
						float const v = (dx * cx + dy * sx) / NARROW, u = (dy * cx - dx * sx) / along;
						*o++ = expf(-0.5f * (u * u + v * v));
					}
				}
			}
		}
	}
	return t;
}

/* The tensors of the texels x - 1 .. x + w, y - 1 .. y + h: the colours' slopes (Scharr's) multiplied out over every palette
 * row, the kind of texel a channel of its own, averaged over 5 x 5. NULL out of memory. */
static tensor *contour_tensors(upscale_ctx const *const c, bust_texture const *const t, int const x, int const y, int const w, int const h)
{
	int const gw = w + 6, gh = h + 6, tw = w + 2, th = h + 2, pw = gw + 2, ph = gh + 2;
	int const rows = t->clut && t->clut_count ? (int)t->clut_count : 0;
	tensor *const g = bust_calloc((size_t)gw * (size_t)gh, sizeof *g), *const mid = bust_calloc((size_t)tw * (size_t)gh, sizeof *mid);
	tensor *const out = bust_calloc((size_t)tw * (size_t)th, sizeof *out);
	float (*const px)[4] = bust_alloc((size_t)pw * (size_t)ph * sizeof *px);
	bool const ok = g && mid && out && px;
	for (int r = 0; ok && r < (rows ? rows : 1); r++) {
		float entry[256][4];
		for (int i = 0; i < c->n; i++) {
			u16 const e = rows ? t->clut[(size_t)r * 256 + (size_t)i] : (u16)i;
			entry[i][0] = chan8(e & 31) * 0.51f;   /* the channels by what they add to the luma (the square roots) */
			entry[i][1] = chan8((e >> 5) & 31) * 0.82f;
			entry[i][2] = chan8((e >> 10) & 31) * 0.24f;
			entry[i][3] = (float)entry_kind(e) * 255.0f;
		}
		for (int j = 0; j < ph; j++) {
			for (int i = 0; i < pw; i++) {
				memcpy(px[j * pw + i], entry[texel(c, x - 4 + i, y - 4 + j)], sizeof *px);
			}
		}
		for (int j = 0; j < gh; j++) {
			for (int i = 0; i < gw; i++) {
				float const (*const p)[4] = (float const (*)[4])&px[(j + 1) * pw + i + 1];
				tensor *const o = &g[j * gw + i];
				for (int k = 0; k < 4; k++) {
					float const a = p[-pw - 1][k], b = p[-pw + 1][k], d = p[pw - 1][k], e = p[pw + 1][k];
					float const gx = 3.0f * (b - a + e - d) + 10.0f * (p[1][k] - p[-1][k]);
					float const gy = 3.0f * (d - a + e - b) + 10.0f * (p[pw][k] - p[-pw][k]);
					o->xx += gx * gx; o->xy += gx * gy; o->yy += gy * gy;
				}
			}
		}
	}
	static float const K[5] = { 1.0f, 4.0f, 6.0f, 4.0f, 1.0f };
	for (int j = 0; ok && j < gh; j++) {
		for (int i = 0; i < tw; i++) {
			tensor *const o = &mid[j * tw + i];
			for (int k = 0; k < 5; k++) {
				tensor const *const a = &g[j * gw + i + k];
				o->xx += K[k] * a->xx; o->xy += K[k] * a->xy; o->yy += K[k] * a->yy;
			}
		}
	}
	for (int j = 0; ok && j < th; j++) {
		for (int i = 0; i < tw; i++) {
			tensor *const o = &out[j * tw + i];
			for (int k = 0; k < 5; k++) {
				tensor const *const a = &mid[(j + k) * tw + i];
				o->xx += K[k] * a->xx; o->xy += K[k] * a->xy; o->yy += K[k] * a->yy;
			}
		}
	}
	bust_free(g);
	bust_free(mid);
	bust_free(px);
	if (!ok) {
		bust_free(out);
		return NULL;
	}
	return out;
}

/* atan2(y, x) as a share of a full turn, 0..1, within a thousandth (a direction of the table is a 32nd). */
static inline float full_turn(float const y, float const x)
{
	float const ax = fabsf(x), ay = fabsf(y), hi = ax > ay ? ax : ay, lo = ax > ay ? ay : ax;
	if (hi <= 0.0f) {
		return 0.0f;
	}
	float const q = lo / hi;
	float a = q * (0.125f + 0.0434f * (1.0f - q));   /* atan q / 2 pi */
	a = ay > ax ? 0.25f - a : a;
	a = x < 0.0f ? 0.5f - a : a;
	return y < 0.0f ? 1.0f - a : a;
}

/* The place in the weights' table (direction, length) of the new texel at (fx, fy) of the one whose tensor is q[0], between
 * the tensors around it (rows tw apart). */
static int contour_place(tensor const *q, int const tw, float fx, float fy)
{
	fx -= 0.5f;
	fy -= 0.5f;
	if (fx < 0.0f) {
		q--; fx += 1.0f;
	}
	if (fy < 0.0f) {
		q -= tw; fy += 1.0f;
	}
	float const a = (1.0f - fx) * (1.0f - fy), b = fx * (1.0f - fy), c = (1.0f - fx) * fy, d = fx * fy;
	float const xx = a * q[0].xx + b * q[1].xx + c * q[tw].xx + d * q[tw + 1].xx;
	float const xy = a * q[0].xy + b * q[1].xy + c * q[tw].xy + d * q[tw + 1].xy;
	float const yy = a * q[0].yy + b * q[1].yy + c * q[tw].yy + d * q[tw + 1].yy;
	float const sum = xx + yy;
	if (sum <= 0.0f) {
		return 0;
	}
	float const one = sqrtf((xx - yy) * (xx - yy) + 4.0f * xy * xy) / sum;   /* 1 where one direction alone rules */
	float const th = full_turn(2.0f * xy, xx - yy) * (float)TURNS;   /* the direction is half the angle: half a turn's share */
	return ((int)(th + 0.5f) % TURNS) * STRETCHES + (int)(one * (STRETCHES - 1) + 0.5f);
}

/* A letter's softened texel: where the art drew a glyph's edge with a colour between two others beside it, the texel
 * stands for a part of each, not for a shape of its own colour, which would cut the round of an O into facets. It is a
 * straight mix of two indices of its 3 x 3 at least SOFT_APART apart; `part`: the second's share, 0 for any other texel. */
#define SOFT_APART 90.0f
#define SOFT_STRAIGHT 1.15f
typedef struct { u8 a, b; float part; } soft_mix;

/* The mixes of the texels x - 2 .. x + w + 1, y - 2 .. y + h + 1; NULL out of memory. */
static soft_mix *soft_mixes(upscale_ctx *const c, int const x, int const y, int const w, int const h)
{
	soft_mix *const out = bust_alloc((size_t)(w + 4) * (size_t)(h + 4) * sizeof *out);
	for (int at = 0; out && at < (w + 4) * (h + 4); at++) {
		int const tx = x - 2 + at % (w + 4), ty = y - 2 + at / (w + 4), e = texel(c, tx, ty);
		dist_use(c, tx, ty);
		int seen[8], n = 0;
		for (int k = 0; k < 9; k++) {
			int const v = texel(c, tx + k % 3 - 1, ty + k / 3 - 1);
			int m = 0;
			while (m < n && seen[m] != v) {
				m++;
			}
			if (v != e && m == n) {
				seen[n++] = v;
			}
		}
		float best = FAR;
		out[at] = (soft_mix){ (u8)e, (u8)e, 0.0f };
		for (int i = 0; i < n; i++) {
			for (int j = i + 1; j < n; j++) {
				float const ae = dist(c, seen[i], e), eb = dist(c, e, seen[j]), ab = dist(c, seen[i], seen[j]);
				if (ae < CLASS_NEAR || eb < CLASS_NEAR || ae >= FAR || eb >= FAR || ab >= FAR || ab < SOFT_APART || ae + eb >= SOFT_STRAIGHT * ab || ae + eb - ab >= best) {
					continue;
				}
				best = ae + eb - ab;
				out[at] = (soft_mix){ (u8)seen[i], (u8)seen[j], ae / (ae + eb) };
			}
		}
	}
	c->dist = c->tables;
	return out;
}

/* A rectangle's scaling, its rows of texels shared out. */
typedef struct {
	upscale_ctx const *c;
	float const *table, *like;   /* like: how far two indices are one class */
	tensor const *ten;
	soft_mix const *soft;        /* a letter sheet's (soft_mixes), NULL for any other */
	int x, y, w, h;
	u8 *out;
	size_t stride;
} contour_job;

static void contour_band(void *const ctx, int const band)
{
	contour_job const *const job = ctx;
	upscale_ctx const *const c = job->c;
	float const *const table = job->table, *const like = job->like;
	tensor const *const ten = job->ten;
	int const x = job->x, y = job->y, w = job->w, h = job->h, s = c->s, tw = w + 2;
	u8 *const out = job->out;
	size_t const stride = job->stride;
	for (int ty = band * BAND; ty < h && ty < (band + 1) * BAND; ty++) {
		for (int tx = 0; tx < w; tx++) {
			u8 *const o = out + (size_t)ty * (size_t)s * stride + (size_t)tx * (size_t)s;
			/* the indices around the texel, each once; only its own and its eight neighbours' may take a new texel */
			int seen[2 * TAPS * TAPS], count = 0, near = 0;
			u8 of[TAPS * TAPS], of2[TAPS * TAPS];   /* a tap's index, and the second of a softened one */
			float part[TAPS * TAPS];
			for (int pass = 0; pass < 2; pass++) {
				for (int k = 0; k < TAPS * TAPS; k++) {
					int const i = k % TAPS - 2, j = k / TAPS - 2;
					if ((i >= -1 && i <= 1 && j >= -1 && j <= 1) != (pass == 0)) {
						continue;
					}
					soft_mix const *const mix = job->soft ? &job->soft[(ty + j + 2) * (w + 4) + tx + i + 2] : NULL;
					part[k] = mix ? mix->part : 0.0f;
					for (int two = 0; two < (part[k] > 0.0f ? 2 : 1); two++) {
						int const v = !mix ? texel(c, x + tx + i, y + ty + j) : two ? mix->b : mix->a;
						int m = 0;
						while (m < count && seen[m] != v) {
							m++;
						}
						if (m == count) {
							seen[count++] = v;
						}
						*(two ? &of2[k] : &of[k]) = (u8)m;
					}
				}
				near = pass == 0 ? count : near;
			}
			if (near == 1) {
				for (int j = 0; j < s; j++) {
					memset(o + (size_t)j * stride, seen[0], (size_t)s);
				}
				continue;
			}
			float share[18][2 * TAPS * TAPS];   /* each index's likeness to each candidate */
			bool classes = false;   /* two candidates of one class */
			for (int a = 0; a < near; a++) {
				for (int i = 0; i < count; i++) {
					share[a][i] = like[seen[a] * c->n + seen[i]];
					classes |= i < a && share[a][i] > 0.5f;
				}
			}
			tensor const *const q = &ten[(ty + 1) * tw + tx + 1];
			for (int k = 0; k < s * s; k++) {
				int const place = contour_place(q, tw, ((float)(k % s) + 0.5f) / (float)s, ((float)(k / s) + 0.5f) / (float)s);
				float const *const wt = table + (size_t)(place * s * s + k) * TAPS * TAPS;
				float sum[2 * TAPS * TAPS] = { 0 };
				for (int m = 0; m < TAPS * TAPS; m++) {
					sum[of[m]] += wt[m] * (1.0f - part[m]);
					if (part[m] > 0.0f) {
						sum[of2[m]] += wt[m] * part[m];
					}
				}
				int best = 0;
				float top = -1.0f;
				for (int a = 0; a < near; a++) {
					float v = 0.0f;
					for (int i = 0; i < count; i++) {
						v += sum[i] * share[a][i];
					}
					if (v > top) {
						top = v; best = a;
					}
				}
				int pick = best;
				for (int a = 0; classes && a < near; a++) {   /* the class found, its heaviest index */
					if (share[best][a] > 0.5f && sum[a] > sum[pick]) {
						pick = a;
					}
				}
				o[(size_t)(k / s) * stride + (size_t)(k % s)] = (u8)seen[pick];
			}
		}
	}
}

/* A letter sheet's plane rounded: each new texel takes the class of colours that weighs most in a Gaussian ROUND texels
 * wide around it. The wobble a short stair leaves along an edge goes, and the facets of a small O meet in a curve; a line
 * or a dot one texel wide still outweighs what lies around it. */
#define ROUND 0.375f
typedef struct {
	float const *like;
	int n, s, w, h;      /* the indices compared; the scale; the rectangle in new texels */
	u8 const *in;        /* the plane from a texel above and to the left of the rectangle */
	size_t in_stride;
	u8 *out;
	size_t stride;
} round_job;

static void round_band(void *const ctx, int const band)
{
	round_job const *const j = ctx;
	int const s = j->s, side = 2 * s + 1;
	float g[2 * BUST_UPSCALE_MAX + 1];
	for (int k = 0; k < side; k++) {
		float const d = (float)(k - s) / ((float)s * ROUND);
		g[k] = expf(-0.5f * d * d);
	}
	float sum[256] = { 0 };
	for (int y = band * BAND * s; y < j->h && y < (band + 1) * BAND * s; y++) {
		for (int x = 0; x < j->w; x++) {
			u8 const *const in = j->in + (size_t)y * j->in_stride + (size_t)x;   /* the window's corner */
			u8 const own = in[(size_t)s * j->in_stride + (size_t)s];
			bool one = true;   /* a single index: most of a sheet */
			for (int v = 0; one && v < side; v++) {
				for (int u = 0; u < side; u++) {
					one &= in[(size_t)v * j->in_stride + (size_t)u] == own;
				}
			}
			if (one) {
				j->out[(size_t)y * j->stride + (size_t)x] = own;
				continue;
			}
			u8 seen[(2 * BUST_UPSCALE_MAX + 1) * (2 * BUST_UPSCALE_MAX + 1)];
			int count = 0;
			for (int v = 0; v < side; v++) {
				u8 const *const row = in + (size_t)v * j->in_stride;
				for (int u = 0; u < side; u++) {
					if (sum[row[u]] == 0.0f) {
						seen[count++] = row[u];
					}
					sum[row[u]] += g[v] * g[u];
				}
			}
			int best = own, pick;
			float top = -1.0f;
			for (int a = 0; a < count; a++) {
				float v = 0.0f;
				for (int b = 0; b < count; b++) {
					v += sum[seen[b]] * j->like[seen[a] * j->n + seen[b]];
				}
				if (v > top) {
					top = v; best = seen[a];
				}
			}
			pick = j->like[best * j->n + own] > 0.5f ? own : best;   /* of the class found: its own index where it is one */
			for (int a = 0; pick != own && a < count; a++) {
				if (j->like[best * j->n + seen[a]] > 0.5f && sum[seen[a]] > sum[pick]) {
					pick = seen[a];
				}
			}
			j->out[(size_t)y * j->stride + (size_t)x] = (u8)pick;
			for (int a = 0; a < count; a++) {
				sum[seen[a]] = 0.0f;
			}
		}
	}
}

static void run_bands(bust_pool *const pool, bust_pool_fn const fn, void *const job, int const bands)
{
	if (pool) {
		bust_pool_run(pool, fn, job, bands);
		return;
	}
	for (int k = 0; k < bands; k++) {
		fn(job, k);
	}
}

static bool contour_rect(upscale_ctx *const c, bust_texture const *const t, int x, int y, int w, int h, u8 *out, size_t stride)
{
	bool const letters = t->scene == BUST_SCENE_TEXT;
	/* a letter sheet's plane is made with a texel more on every side, then rounded into its place */
	int const s = c->s;
	u8 *const wide = letters ? bust_alloc((size_t)(w + 2) * (size_t)(h + 2) * (size_t)(s * s)) : NULL;
	round_job round = { NULL, c->n, s, w * s, h * s, wide, (size_t)(w + 2) * (size_t)s, out, stride };
	if (letters) {
		x--; y--; w += 2; h += 2;
		out = wide;
		stride = round.in_stride;
	}
	float *const table = contour_weights(c->s);
	tensor *const ten = contour_tensors(c, t, x, y, w, h);
	float *const like = bust_alloc((size_t)c->n * (size_t)c->n * sizeof(float));
	soft_mix *const soft = letters ? soft_mixes(c, x, y, w, h) : NULL;
	bool const ok = table && ten && like && ((soft && wide) || !letters);
	for (int i = 0; ok && i < c->n * c->n; i++) {
		float const d = (c->dist[i] - CLASS_NEAR) * (1.0f / (CLASS_FAR - CLASS_NEAR));
		like[i] = d <= 0.0f ? 1.0f : d >= 1.0f ? 0.0f : 1.0f - d * d * (3.0f - 2.0f * d);
	}
	if (ok) {
		contour_job job = { c, table, like, ten, soft, x, y, w, h, out, stride };
		int const bands = (h + BAND - 1) / BAND;
		/* a part made again in a round (a dancer's face cell and its reach): the caller alone, no burst of threads beside the
		 * game's */
		bust_pool *const pool = w * h >= 128 * 128 ? bust_pool_create(0) : NULL;
		run_bands(pool, contour_band, &job, bands);
		if (letters) {
			round.like = like;
			run_bands(pool, round_band, &round, (round.h + BAND * s - 1) / (BAND * s));
		}
		if (pool) {
			bust_pool_destroy(pool);
		}
	}
	bust_free(table);
	bust_free(ten);
	bust_free(like);
	bust_free(soft);
	bust_free(wide);
	return ok;
}

/* ── the entry points ── */

/* ADAPTIVE's classes. A texel's piece is the texel and those like it joined to it by sides or corners. A speck is a texel
 * whose piece is SMALL texels at most, and not a step between two larger shapes (an outline's softened texel: its colour
 * between those of two texels on opposite sides of it, neither a speck itself): a light of a night skyline, noise, the
 * dots of small print. Where SPECKS specks lie in the 5 x 5 texels around one, it is detail the size of a texel, which
 * no edge rule reads: DETAIL. So is a texel of a dither: a link is two like texels that touch by a corner alone, each
 * thin (at most one of the four texels beside it alike), across two texels less than DITHER from them (two near colours
 * dithered stand for the colour between them; two far ones are a painting's texture, cut as shapes are); a line's links
 * all lean one way, a dither's both ways, and a link's texel with LINKS links around it, one at least leaning each way,
 * is the dither's. The class is the texel's alone: the shapes around it are cut as anywhere else, and the filter runs
 * a texel of detail into them (BUST_UPSCALE_BLEND_ALL on either side of a blend). */
enum { SMALL = 4, SPECKS = 4, LINKS = 3 };
enum { LINK_DOWN = 1, LINK_UP = 2 };
#define BETWEEN 1.3f
#define DITHER 90.0f

/* Whether at most one of the four texels beside (x, y) is like it. */
static bool thin_texel(upscale_ctx *const c, int const x, int const y)
{
	if (live_at(c, x, y)) {
		return false;
	}
	dist_use(c, x, y);
	int const e = texel(c, x, y);
	return like_at(c, e, x - 1, y) + like_at(c, e, x + 1, y) + like_at(c, e, x, y - 1) + like_at(c, e, x, y + 1) <= 1;
}

/* Whether texel (x, y)'s piece is SMALL texels at most. A live texel has none, and one beside the piece makes it large:
 * what the live texels hold decides nothing. */
static bool small_texel(upscale_ctx *const c, int const x, int const y)
{
	if (live_at(c, x, y)) {
		return false;
	}
	dist_use(c, x, y);
	int const e = texel(c, x, y);
	int px[SMALL], py[SMALL], n = 1;
	px[0] = x; py[0] = y;
	for (int at = 0; at < n; at++) {
		for (int k = 0; k < 9; k++) {
			int const nx = px[at] + k % 3 - 1, ny = py[at] + k / 3 - 1;
			if (k == 4) {
				continue;
			}
			if (live_at(c, nx, ny)) {
				return false;
			}
			if (!alike(c, e, texel(c, nx, ny))) {
				continue;
			}
			bool seen = false;
			for (int j = 0; j < n && !seen; j++) {
				seen = px[j] == nx && py[j] == ny;
			}
			if (seen) {
				continue;
			}
			if (n >= SMALL) {
				return false;
			}
			px[n] = nx; py[n] = ny; n++;
		}
	}
	return true;
}

/* A rim is the texel of an edge the art drew smoothed between two flat colours RIM_APART apart or more (the filter
 * blends nothing that far apart): a mix of the two, in a place that holds flat colours and little else. Of the
 * (2 * RIM_REACH + 1)^2 texels around it RIM_TOLD or more are a flat colour found among them or a mix of two of those,
 * and RIM_PURE or more one of the colours themselves; fewer of those is shading (a glow, a soft shadow, a ramp), which
 * stays the filter's. A texel is soft where any two flat colours at most RIM_REACH texels from it have it between them,
 * and a rim only where every soft texel beside it is a rim's too, so that an edge is not sharpened in pieces. */
enum { RIM_REACH = 2 };
enum { SOFT_NONE, SOFT_WIDE, SOFT_RIM };
enum { RIM_TOLD = 23, RIM_PURE = 13 };
#define RIM_APART (2.0f * ALIKE)

/* Whether texel (x, y) is flat: one of a 2 x 2 block of a single colour, none of it live. */
static bool flat_texel(upscale_ctx const *const c, int const x, int const y)
{
	if (live_at(c, x, y)) {
		return false;
	}
	int const e = texel(c, x, y);
	for (int dy = -1; dy <= 1; dy += 2) {
		for (int dx = -1; dx <= 1; dx += 2) {
			if (live_at(c, x + dx, y) || live_at(c, x, y + dy) || live_at(c, x + dx, y + dy)) {
				continue;
			}
			if (same(c, e, texel(c, x + dx, y)) && same(c, e, texel(c, x, y + dy)) && same(c, e, texel(c, x + dx, y + dy))) {
				return true;
			}
		}
	}
	return false;
}

/* How far index e lies off a straight mix of a and b (0: on it), or FAR where it is not between them or they are less
 * than RIM_APART apart. */
static float rim_off(upscale_ctx const *const c, int const e, int const a, int const b)
{
	float const ae = dist(c, a, e), eb = dist(c, e, b), ab = dist(c, a, b);
	if (ae == 0.0f || eb == 0.0f || ae >= FAR || eb >= FAR || ab >= FAR || ab < RIM_APART || ae + eb >= BETWEEN * ab) {
		return FAR;
	}
	return ae + eb - ab;
}

/* The kind of texel (x, y), not flat: soft where it lies between two of the flat colours around it, a rim's where the
 * texels around are flat colours and their mixes; the pair it lies nearest to a straight mix of into pair[2]. `flat`
 * holds flat_texel of the texels around, the texel's own byte at flat[0], rows `fw` apart. */
static int soft_texel(upscale_ctx const *const c, int const x, int const y, u8 const *const flat, int const fw, u8 *const pair)
{
	enum { SIDE = 2 * RIM_REACH + 1, AROUND = SIDE * SIDE };
	int all[AROUND], near[AROUND], n = 0;
	int const e = texel(c, x, y);
	for (int dy = -RIM_REACH; dy <= RIM_REACH; dy++) {
		for (int dx = -RIM_REACH; dx <= RIM_REACH; dx++) {
			int const v = live_at(c, x + dx, y + dy) ? -1 : texel(c, x + dx, y + dy);
			all[(dy + RIM_REACH) * SIDE + dx + RIM_REACH] = v;
			if (!flat[dy * fw + dx]) {
				continue;
			}
			int k = 0;
			while (k < n && near[k] != v) {
				k++;
			}
			if (k == n) {
				near[n++] = v;
			}
		}
	}
	float best = FAR;
	for (int i = 0; i < n; i++) {
		for (int j = i + 1; j < n; j++) {
			float const off = rim_off(c, e, near[i], near[j]);
			if (off < best) {
				best = off;
				pair[0] = (u8)(near[i] < near[j] ? near[i] : near[j]);
				pair[1] = (u8)(near[i] < near[j] ? near[j] : near[i]);
			}
		}
	}
	if (best >= FAR) {
		return SOFT_NONE;
	}
	int told = 0, pure = 0;
	for (int k = 0; k < AROUND; k++) {
		if (all[k] < 0) {
			continue;
		}
		bool is = false, mix = false;
		for (int i = 0; i < n && !is; i++) {
			is = same(c, all[k], near[i]);
			for (int j = i + 1; j < n && !is && !mix; j++) {
				mix = rim_off(c, all[k], near[i], near[j]) < FAR;
			}
		}
		pure += is;
		told += is || mix;
	}
	int const kind = told >= RIM_TOLD && pure >= RIM_PURE ? SOFT_RIM : SOFT_WIDE;
	return kind;
}

/* How far index v lies from a rim's first colour towards its second: 0 the first, 1 the second. */
static inline float rim_side(upscale_ctx const *const c, int const v, u8 const *const pair)
{
	float const a = dist(c, v, pair[0]), b = dist(c, v, pair[1]);
	return a + b > 0.0f ? a / (a + b) : 0.5f;
}

/* Rim texel (x, y)'s s x s new texels into out: each the nearer of the rim's two colours where the sides of the four
 * texels around the new texel's centre are weighed as a bilinear filter weighs them, so the edge runs through the rim
 * where the smoothing put it. A live texel counts as the rim's own colour. */
static void rim_out(upscale_ctx const *const c, int const x, int const y, u8 *const out, size_t const stride)
{
	int const s = c->s;
	u8 const *const pair = c->rim + ((size_t)(y - c->ky) * (size_t)c->kw + (size_t)(x - c->kx)) * 2;
	float side[3][3];
	for (int dy = -1; dy <= 1; dy++) {
		for (int dx = -1; dx <= 1; dx++) {
			side[dy + 1][dx + 1] = rim_side(c, live_at(c, x + dx, y + dy) ? texel(c, x, y) : texel(c, x + dx, y + dy), pair);
		}
	}
	for (int j = 0; j < s; j++) {
		float fy = ((float)j + 0.5f) / (float)s - 0.5f;
		int const by = fy < 0.0f ? 0 : 1;
		fy += fy < 0.0f ? 1.0f : 0.0f;
		for (int i = 0; i < s; i++) {
			float fx = ((float)i + 0.5f) / (float)s - 0.5f;
			int const bx = fx < 0.0f ? 0 : 1;
			fx += fx < 0.0f ? 1.0f : 0.0f;
			float const top = side[by][bx] + (side[by][bx + 1] - side[by][bx]) * fx;
			float const low = side[by + 1][bx] + (side[by + 1][bx + 1] - side[by + 1][bx]) * fx;
			out[(size_t)j * stride + (size_t)i] = pair[top + (low - top) * fy >= 0.5f ? 1 : 0];
		}
	}
}

static bool classes_make(upscale_ctx *const c, int const x, int const y, int const w, int const h)
{
	/* the specks and the links two texels past the rectangle (the 5 x 5 around its texels), the small and the thin texels
	 * one more */
	int const sw = w + 4, sh = h + 4;
	int const lw = sw + 2, lh = sh + 2;
	u8 *const small = bust_alloc((size_t)lw * (size_t)lh);
	u8 *const thin = bust_alloc((size_t)lw * (size_t)lh);
	u8 *const speck = bust_alloc((size_t)sw * (size_t)sh);
	u8 *const link = bust_alloc((size_t)sw * (size_t)sh);
	/* the soft texels one past the rectangle, the flat ones RIM_REACH more */
	int const ow = w + 2, oh = h + 2;
	int const fw = ow + 2 * RIM_REACH, fh = oh + 2 * RIM_REACH;
	u8 *const flat = bust_alloc((size_t)fw * (size_t)fh);
	u8 *const soft = bust_alloc((size_t)ow * (size_t)oh * 3);
	c->klass = bust_alloc((size_t)w * (size_t)h);
	c->rim = bust_calloc((size_t)w * (size_t)h, 2);
	if (!small || !thin || !speck || !link || !flat || !soft || !c->klass || !c->rim) {
		bust_free(small);
		bust_free(thin);
		bust_free(speck);
		bust_free(link);
		bust_free(flat);
		bust_free(soft);
		bust_free(c->klass);
		bust_free(c->rim);
		c->klass = NULL;
		c->rim = NULL;
		return false;
	}
	c->kx = x; c->ky = y; c->kw = w; c->kh = h;
	for (int ty = 0; ty < lh; ty++) {
		for (int tx = 0; tx < lw; tx++) {
			small[(size_t)ty * (size_t)lw + (size_t)tx] = small_texel(c, x - 3 + tx, y - 3 + ty);
			thin[(size_t)ty * (size_t)lw + (size_t)tx] = thin_texel(c, x - 3 + tx, y - 3 + ty);
		}
	}
	/* the links of the four texels whose first is (px, py): a with d (leaning down), b with e (leaning up) */
	for (int ty = 0; ty < sh; ty++) {
		for (int tx = 0; tx < sw; tx++) {
			u8 const *const at = thin + (size_t)(ty + 1) * (size_t)lw + (size_t)(tx + 1);
			int const px = x - 2 + tx, py = y - 2 + ty;
			dist_use(c, px, py);
			int const a = texel(c, px, py), b = texel(c, px + 1, py), e = texel(c, px, py + 1), d = texel(c, px + 1, py + 1);
			int l = 0;
			if (at[0] && at[lw + 1] && alike(c, a, d) && !alike(c, a, b) && !alike(c, a, e) && dist(c, a, b) < DITHER && dist(c, a, e) < DITHER) {
				l |= LINK_DOWN;
			}
			if (at[1] && at[lw] && alike(c, b, e) && !alike(c, b, a) && !alike(c, b, d) && dist(c, b, a) < DITHER && dist(c, b, d) < DITHER) {
				l |= LINK_UP;
			}
			link[(size_t)ty * (size_t)sw + (size_t)tx] = (u8)l;
		}
	}
	static s8 const pair[4][2] = { { 1, 0 }, { 0, 1 }, { 1, 1 }, { 1, -1 } };
	for (int ty = 0; ty < sh; ty++) {
		for (int tx = 0; tx < sw; tx++) {
			u8 const *const at = small + (size_t)(ty + 1) * (size_t)lw + (size_t)(tx + 1);
			bool is = *at;
			if (is) {
				int const px = x - 2 + tx, py = y - 2 + ty;
				dist_use(c, px, py);
				int const e = texel(c, px, py);
				for (int k = 0; k < 4 && is; k++) {
					int const dx = pair[k][0], dy = pair[k][1];
					if (at[dy * lw + dx] || at[-dy * lw - dx] || live_at(c, px + dx, py + dy) || live_at(c, px - dx, py - dy)) {
						continue;
					}
					int const a = texel(c, px + dx, py + dy), b = texel(c, px - dx, py - dy);
					float const ab = dist(c, a, b), ae = dist(c, a, e), eb = dist(c, e, b);
					/* between two colours, or of the third kind between two kinds (a silhouette's STP fringe) */
					is = !(ab >= ALIKE && (ae + eb < BETWEEN * ab || (ab >= FAR && ae >= FAR && eb >= FAR)));
				}
			}
			speck[(size_t)ty * (size_t)sw + (size_t)tx] = is;
		}
	}
	for (int ty = 0; ty < h; ty++) {
		for (int tx = 0; tx < w; tx++) {
			/* (tx + 2, ty + 2) in the specks' and the links' arrays; a link's first texel one up and left of its last */
			u8 const *const sp = speck + (size_t)(ty + 2) * (size_t)sw + (size_t)(tx + 2);
			u8 const *const ln = link + (size_t)(ty + 2) * (size_t)sw + (size_t)(tx + 2);
			bool detail = false;
			if (*sp) {
				int n = 0;
				for (int j = -2; j <= 2; j++) {
					u8 const *const row = sp + j * sw;
					n += row[-2] + row[-1] + row[0] + row[1] + row[2];
				}
				detail = n >= SPECKS;
			}
			if (!detail && ((ln[0] & LINK_DOWN) || (ln[-sw - 1] & LINK_DOWN) || (ln[-1] & LINK_UP) || (ln[-sw] & LINK_UP))) {
				int down = 0, up = 0;
				for (int j = -2; j < 2; j++) {   /* the links among the same 5 x 5 texels */
					u8 const *const row = ln + j * sw;
					for (int i = -2; i < 2; i++) {
						down += row[i] & LINK_DOWN;
						up += row[i] >> 1;
					}
				}
				detail = down && up && down + up >= LINKS;
			}
			c->klass[(size_t)ty * (size_t)w + (size_t)tx] = live_at(c, x + tx, y + ty) ? CLASS_LIVE : detail ? CLASS_DETAIL : CLASS_PLAIN;
		}
	}
	/* the rims among the plain texels: each texel judged under its own cell's rows; `soft` holds a texel's kind and its
	 * two colours */
	int const reach = RIM_REACH + 1;
	for (int ty = 0; ty < fh; ty++) {
		for (int tx = 0; tx < fw; tx++) {
			dist_use(c, x - reach + tx, y - reach + ty);
			flat[(size_t)ty * (size_t)fw + (size_t)tx] = flat_texel(c, x - reach + tx, y - reach + ty);
		}
	}
	for (int ty = 0; ty < oh; ty++) {
		for (int tx = 0; tx < ow; tx++) {
			u8 const *const at = flat + (size_t)(ty + RIM_REACH) * (size_t)fw + (size_t)(tx + RIM_REACH);
			u8 *const to = soft + ((size_t)ty * (size_t)ow + (size_t)tx) * 3;
			to[0] = SOFT_NONE;
			if (*at) {
				continue;
			}
			dist_use(c, x - 1 + tx, y - 1 + ty);
			to[0] = (u8)soft_texel(c, x - 1 + tx, y - 1 + ty, at, fw, to + 1);
		}
	}
	for (int ty = 0; ty < h; ty++) {
		for (int tx = 0; tx < w; tx++) {
			u8 const *const at = soft + ((size_t)(ty + 1) * (size_t)ow + (size_t)(tx + 1)) * 3;
			size_t const k = (size_t)ty * (size_t)w + (size_t)tx;
			bool rim = c->klass[k] == CLASS_PLAIN && at[0] == SOFT_RIM;
			for (int j = -1; j <= 1 && rim; j++) {
				for (int i = -1; i <= 1 && rim; i++) {
					rim = at[(j * ow + i) * 3] != SOFT_WIDE;
				}
			}
			if (rim) {
				c->klass[k] = CLASS_RIM;
				c->rim[k * 2] = at[1];
				c->rim[k * 2 + 1] = at[2];
			}
		}
	}
	bust_free(soft);
	bust_free(small);
	bust_free(thin);
	bust_free(speck);
	bust_free(link);
	bust_free(flat);
	return true;
}

char const *bust_upscale_name(int const method)
{
	static char const *const names[BUST_UPSCALE_METHODS] = { "ADAPTIVE", "EDGE", "SCALE", "MMPX", "SMOOTH", "CONTOUR" };
	return method >= 0 && method < BUST_UPSCALE_METHODS ? names[method] : NULL;
}

/* EDGE: the cuts of the texels of the rectangle and the ring around it, then each texel's new ones. ADAPTIVE: the same
 * by the texels' classes, the class written above each new texel's index. */
static bool edge_rect(upscale_ctx *const c, bool const adaptive, int const x, int const y, int const w, int const h, u8 *const out, size_t const stride)
{
	int const s = c->s;
	masks_make(s, c->mask);
	int const cw = w + 2, ch = h + 2;
	u8 *const cut = bust_calloc((size_t)cw * (size_t)ch, 1);
	if (!cut) {
		return false;
	}
	c->klass = NULL;
	c->rim = NULL;
	if (adaptive && !classes_make(c, x - 1, y - 1, cw, ch)) {
		bust_free(cut);
		return false;
	}
	for (int gy = y - 1; gy < y + h; gy++) {
		for (int gx = x - 1; gx < x + w; gx++) {
			/* ADAPTIVE: no cut where a live texel is among the sixteen the rule reads (they lie in four cells at most) */
			if (adaptive && c->has_live && (live_at(c, gx - 1, gy - 1) || live_at(c, gx + 2, gy - 1) || live_at(c, gx - 1, gy + 2) || live_at(c, gx + 2, gy + 2))) {
				continue;
			}
			dist_use(c, gx, gy);
			corner_cuts(c, gx, gy, cut, x - 1, y - 1, cw);
		}
	}
	for (int ty = 0; ty < h; ty++) {
		for (int tx = 0; tx < w; tx++) {
			dist_use(c, x + tx, y + ty);
			u8 *const at = out + (size_t)ty * (size_t)s * stride + (size_t)tx * (size_t)s;
			texel_out(c, x + tx, y + ty, cut[(size_t)(ty + 1) * (size_t)cw + (size_t)(tx + 1)], at, stride);
			if (c->klass && class_at(c, x + tx, y + ty) == CLASS_RIM) {
				rim_out(c, x + tx, y + ty, at, stride);
			}
			int const k = c->klass && c->classed && class_at(c, x + tx, y + ty) == CLASS_DETAIL ? bust_upscale_detail_blend << BUST_UPSCALE_BLEND_SHIFT : 0;
			for (int j = 0; k && j < s; j++) {
				for (int i = 0; i < s; i++) {
					at[(size_t)j * stride + (size_t)i] |= (u8)k;
				}
			}
		}
	}
	bust_free(cut);
	bust_free(c->klass);
	bust_free(c->rim);
	c->klass = NULL;
	c->rim = NULL;
	return true;
}

bool bust_upscale_rect(bust_texture const *const t, int const method, int const s, int const x, int const y, int const w, int const h,
	u8 *const out, size_t const stride)
{
	if (!t || t->direct || !t->index || s < 2 || s > BUST_UPSCALE_MAX || method < 0 || method >= BUST_UPSCALE_METHODS || w <= 0 || h <= 0
		|| x < 0 || y < 0 || x + w > (int)t->w || y + h > (int)t->h || !out) {
		return false;
	}
	upscale_ctx c;
	if (!ctx_make(&c, t)) {
		return false;
	}
	c.s = s;
	bool ok = true;
	if (method == BUST_UPSCALE_EDGE || method == BUST_UPSCALE_SMOOTH || method == BUST_UPSCALE_ADAPTIVE) {
		ok = edge_rect(&c, method == BUST_UPSCALE_ADAPTIVE, x, y, w, h, out, stride);
	} else if (method == BUST_UPSCALE_CONTOUR) {
		ok = contour_rect(&c, t, x, y, w, h, out, stride);
	} else {   /* SCALE and MMPX: the whole plane, the rectangle copied out of it */
		u8 *const all = rules_plane(&c, method, s);
		size_t const full = (size_t)t->w * (size_t)s;
		ok = all != NULL;
		for (int row = 0; ok && row < h * s; row++) {
			memcpy(out + (size_t)row * stride, all + (size_t)(y * s + row) * full + (size_t)x * (size_t)s, (size_t)w * (size_t)s);
		}
		bust_free(all);
	}
	ctx_free(&c);
	return ok;
}

void bust_upscale_live(bust_texture const *const t, int const s, int const x, int const y, int const w, int const h, u8 *const out, size_t const stride)
{
	for (int ty = 0; ty < h; ty++) {
		u8 *const row = out + (size_t)ty * (size_t)s * stride;
		for (int tx = 0; tx < w; tx++) {
			memset(row + (size_t)tx * (size_t)s, t->index[(size_t)(y + ty) * t->w + (size_t)(x + tx)], (size_t)s);
		}
		for (int j = 1; j < s; j++) {
			memcpy(row + (size_t)j * stride, row, (size_t)w * (size_t)s);
		}
	}
}

u8 *bust_upscale_plane(bust_texture const *const t, int const method, int const s)
{
	if (!t || s < 2 || s > BUST_UPSCALE_MAX || method < 0 || method >= BUST_UPSCALE_METHODS) {
		return NULL;
	}
	size_t const stride = (size_t)t->w * (size_t)s;
	u8 *const out = bust_alloc(stride * (size_t)t->h * (size_t)s);
	if (out && !bust_upscale_rect(t, method, s, 0, 0, (int)t->w, (int)t->h, out, stride)) {
		bust_free(out);
		return NULL;
	}
	return out;
}
