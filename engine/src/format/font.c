/* font.c — see font.h. Table layouts: the OpenType specification (sfnt, head, maxp, hhea, hmtx, cmap, loca, glyf, kern).
 * CFF outlines are font_cff.c, GPOS kerning font_gpos.c. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "font_int.h"

#define MAX_PX_PER_EM 2048.0f
enum {
	MAX_BITMAP_SIDE = 4096,
	MAX_POINTS = 65536,
	MAX_DEPTH = 8,          /* composite glyph nesting */
};
#define FLATNESS 0.03125f    /* a flattened curve stays within this many pixels of the curve */

#define in font_in

static bool fail(char *const err, size_t const es, char const *why)
{
	if (err && es) {
		snprintf(err, es, "%s", why);
	}
	return false;
}

static bool table(bust_font const *const f, char const *const tag, u32 *const off, u32 *const len)
{
	u32 const n = be16(f->data + 4);
	for (u32 i = 0; i < n; i++) {
		u8 const *const r = f->data + 12 + 16 * i;
		if (memcmp(r, tag, 4)) {
			continue;
		}
		u32 const o = be32(r + 8), l = be32(r + 12);
		if (!in(f, o, l)) {
			return false;
		}
		*off = o;
		*len = l;
		return true;
	}
	return false;
}

/* The best Unicode subtable: full repertoire (format 12) first, then the BMP (format 4), then a trimmed table (6). */
static void pick_cmap(bust_font *f, u32 const cmap, u32 const len)
{
	if (len < 4) {
		return;
	}
	u32 const n = be16(f->data + cmap + 2);
	int best = 0;
	for (u32 i = 0; i < n && 4 + 8 * (i + 1) <= len; i++) {
		u8 const *const r = f->data + cmap + 4 + 8 * i;
		u32 const platform = be16(r), encoding = be16(r + 2), sub = cmap + be32(r + 4);
		bool const unicode = platform == 0 || (platform == 3 && (encoding == 1 || encoding == 10));
		if (!unicode || !in(f, sub, 8)) {
			continue;
		}
		int const format = be16(f->data + sub);
		u32 sl = 0;
		if (format == 4 || format == 6) {
			sl = be16(f->data + sub + 2);
		} else if (format == 12) {
			sl = be32(f->data + sub + 4);
		} else {
			continue;
		}
		if (!in(f, sub, sl)) {
			continue;
		}
		int const score = format == 12 ? 3 : format == 4 ? 2 : 1;
		if (score > best) {
			best = score; f->cmap = sub; f->cmap_len = sl; f->cmap_format = format;
		}
	}
}

/* The font of `data` (its to free from here on); with `glyf_file`, of a file's image without its glyf table (image_without_glyf),
 * which is `glyf_len` bytes at `glyf_at` of that file (its to close). */
static bust_font *open_owned(u8 *const data, size_t const size, FILE *const glyf_file, u32 const glyf_at, u32 const glyf_len,
	char *const err, size_t const es)
{
	bust_font *f = bust_calloc(1, sizeof *f);
	if (!f) {
		bust_free(data);
		if (glyf_file) {
			fclose(glyf_file);
		}
		fail(err, es, "out of memory"); return NULL;
	}
	f->data = data;
	f->glyf_file = glyf_file;
	f->glyf_at = glyf_at;
	f->glyf_len = glyf_len;
	if (glyf_file) {
		pthread_mutex_init(&f->glyf_mu, NULL);
	}
	f->size = (u32)size;
	u32 const version = be32(f->data);
	char const *why = NULL;
	u32 o, l;
	if (version == 0x74746366u) {
		why = "a font collection (.ttc) is not read";
	} else if (version != 0x00010000u && version != 0x74727565u && version != 0x4f54544fu) {
		why = "not an OpenType font";
	} else if (!in(f, 12, 16u * be16(f->data + 4))) {
		why = "the table directory runs past the file";
	} else if (!table(f, "head", &o, &l) || l < 54) {
		why = "no head table";
	} else {
		f->units_per_em = be16(f->data + o + 18);
		f->loca_long = be16s(f->data + o + 50) != 0;
		if (f->units_per_em < 16 || f->units_per_em > 16384) {
			why = "head: units per em out of range";
		}
	}
	if (!why) {
		if (!table(f, "maxp", &o, &l) || l < 6) {
			why = "no maxp table";
		} else {
			f->glyph_count = be16(f->data + o + 4);
		}
	}
	if (!why) {
		if (!table(f, "hhea", &o, &l) || l < 36) {
			why = "no hhea table";
		} else {
			f->ascender = be16s(f->data + o + 4);
			f->descender = be16s(f->data + o + 6);
			f->line_gap = be16s(f->data + o + 8);
			f->n_hmetrics = be16(f->data + o + 34);
		}
	}
	if (!why && (!table(f, "hmtx", &f->hmtx, &f->hmtx_len) || f->hmtx_len < 4u * (u32)f->n_hmetrics)) {
		why = "no hmtx table";
	}
	if (!why && table(f, "cmap", &o, &l)) {
		pick_cmap(f, o, l);
	}
	if (!why && !f->cmap) {
		why = "no Unicode cmap";
	}
	if (!why) {
		f->truetype = (f->glyf_file || table(f, "glyf", &f->glyf, &f->glyf_len)) && table(f, "loca", &f->loca, &f->loca_len) &&
			f->loca_len >= (f->loca_long ? 4u : 2u) * ((u32)f->glyph_count + 1);
		if (!f->truetype) {
			if (table(f, "CFF ", &o, &l)) {
				if (!font_cff_open(f, o, l, &why) && !why) {
					why = "malformed CFF table";
				}
			} else if (table(f, "CFF2", &o, &l)) {
				why = "CFF2 outlines (variable .otf) are not read";
			} else {
				why = "no outlines (glyf / loca or CFF)";
			}
		}
	}
	if (!why && !table(f, "kern", &f->kern, &f->kern_len)) {
		f->kern = f->kern_len = 0;
	}
	if (!why && table(f, "GPOS", &o, &l)) {
		font_gpos_open(f, o, l);
	}
	if (!why && f->glyf_file) {
		f->glyf_held = bust_calloc((size_t)f->glyph_count + 1, sizeof *f->glyf_held);
		if (!f->truetype || !f->glyf_held) {
			why = f->truetype ? "out of memory" : "no outlines (glyf / loca or CFF)";
		}
	}
	if (why) {
		fail(err, es, why);
		bust_font_close(f);
		return NULL;
	}
	return f;
}

bust_font *bust_font_open(u8 const *const data, size_t const size, char *const err, size_t const es)
{
	if (err && es) {
		err[0] = 0;
	}
	if (!data || size < 12 || size > 0x7fffffffu) {
		fail(err, es, "not a font (too small)"); return NULL;
	}
	u8 *const own = bust_alloc(size);
	if (!own) {
		fail(err, es, "out of memory"); return NULL;
	}
	memcpy(own, data, size);
	return open_owned(own, size, NULL, 0, 0, err, es);
}

/* A glyf table of this size or more stays in the file: it is most of a font with thousands of glyphs, of which a game
 * draws a few hundred. */
enum { GLYF_IN_FILE = 256 * 1024, TABLES_MAX = 64 };

static bool read_at(FILE *const fp, u32 const at, u8 *const out, u32 const n)
{
	return !fseek(fp, (long)at, SEEK_SET) && fread(out, 1, n, fp) == n;
}

/* A TrueType file's image without its outlines: the header, a directory of the tables the reader reads but glyf, and
 * those tables, each where that directory says. NULL (nothing to free) for any other file, a small glyf table, or a
 * file that does not read: the caller reads it whole. */
static u8 *image_without_glyf(FILE *const fp, u32 *const size, u32 *const glyf_at, u32 *const glyf_len)
{
	static char const keep[][5] = { "head", "hhea", "maxp", "hmtx", "cmap", "loca", "kern", "GPOS" };
	u8 head[12], dir[16 * TABLES_MAX];
	if (!read_at(fp, 0, head, sizeof head)) {
		return NULL;
	}
	u32 const version = be32(head), n = be16(head + 4);
	if ((version != 0x00010000u && version != 0x74727565u) || n > TABLES_MAX || !read_at(fp, 12, dir, 16 * n)) {
		return NULL;
	}
	u32 from[sizeof keep / sizeof keep[0]], len[sizeof keep / sizeof keep[0]];
	u32 kept = 0, total = 0;
	bool glyf = false;
	for (u32 i = 0; i < n; i++) {
		u8 const *const r = dir + 16 * i;
		u32 const o = be32(r + 8), l = be32(r + 12);
		if (!memcmp(r, "glyf", 4)) {
			glyf = l >= GLYF_IN_FILE;
			*glyf_at = o; *glyf_len = l;
		}
		for (u32 k = 0; k < sizeof keep / sizeof keep[0]; k++) {
			if (!memcmp(r, keep[k], 4) && kept < sizeof keep / sizeof keep[0] && l <= 0x1000000u) {
				memmove(dir + 16 * kept, r, 16);   /* kept <= i: the entries read stay ahead */
				from[kept] = o; len[kept] = l;
				kept++;
				total += (l + 3u) & ~3u;
				break;
			}
		}
	}
	if (!glyf) {
		return NULL;
	}
	u32 const tables = 12 + 16 * kept;
	u8 *const image = bust_calloc(1, tables + total);
	if (!image) {
		return NULL;
	}
	memcpy(image, head, sizeof head);
	image[4] = (u8)(kept >> 8); image[5] = (u8)kept;
	u32 at = tables;
	for (u32 k = 0; k < kept; k++) {
		u8 *const r = dir + 16 * k;
		r[8] = (u8)(at >> 24); r[9] = (u8)(at >> 16); r[10] = (u8)(at >> 8); r[11] = (u8)at;
		if (!read_at(fp, from[k], image + at, len[k])) {
			bust_free(image);
			return NULL;
		}
		at += (len[k] + 3u) & ~3u;
	}
	memcpy(image + 12, dir, 16 * kept);
	*size = tables + total;
	return image;
}

bust_font *bust_font_load(char const *const path, char *const err, size_t const es)
{
	if (err && es) {
		err[0] = 0;
	}
	FILE *const fp = fopen(path, "rb");
	if (fp) {
		u32 size = 0, glyf_at = 0, glyf_len = 0;
		u8 *const image = image_without_glyf(fp, &size, &glyf_at, &glyf_len);
		if (image) {
			return open_owned(image, size, fp, glyf_at, glyf_len, err, es);
		}
		fclose(fp);
	}
	blob b;
	if (!blob_read_file(&b, path)) {
		fail(err, es, "cannot read the file"); return NULL;
	}
	bust_font *const f = bust_font_open(b.data, b.size, err, es);
	blob_free(&b);
	return f;
}

void bust_font_close(bust_font *const f)
{
	if (!f) {
		return;
	}
	font_cff_free(f);
	font_gpos_free(f);
	if (f->glyf_file) {
		for (int i = 0; f->glyf_held && i < f->glyph_count; i++) {
			bust_free(f->glyf_held[i]);
		}
		bust_free(f->glyf_held);
		fclose(f->glyf_file);
		pthread_mutex_destroy(&f->glyf_mu);
	}
	bust_free(f->data);
	bust_free(f);
}

bust_font_metrics bust_font_get_metrics(bust_font const *const f)
{
	bust_font_metrics m = { 0, 0, 0, 0, 0 };
	if (f) {
		m.units_per_em = f->units_per_em; m.ascender = f->ascender; m.descender = f->descender; m.line_gap = f->line_gap; m.glyph_count = f->glyph_count;
	}
	return m;
}

int bust_font_glyph(bust_font const *const f, u32 c)
{
	if (!f || !f->cmap) {
		return 0;
	}
	u8 const *t = f->data + f->cmap;
	u32 const len = f->cmap_len;
	u32 g = 0;
	if (f->cmap_format == 4) {
		if (c > 0xffff || len < 16) {
			return 0;
		}
		u32 const seg2 = be16(t + 6), seg = seg2 / 2;
		if (16 + 4 * seg2 > len) {
			return 0;
		}
		u8 const *const end = t + 14, *const start = t + 16 + seg2, *const delta = start + seg2, *const range = delta + seg2;
		u32 lo = 0, hi = seg;   /* the first segment whose end >= c */
		while (lo < hi) {
			u32 const mid = (lo + hi) / 2;
			if (be16(end + 2 * mid) < c) {
				lo = mid + 1;
			} else {
				hi = mid;
			}
		}
		if (lo >= seg || be16(start + 2 * lo) > c) {
			return 0;
		}
		u32 const ro = be16(range + 2 * lo), d = be16(delta + 2 * lo);
		if (!ro) {
			g = (c + d) & 0xffff;
		} else {
			u32 const at = (u32)(range + 2 * lo - t) + ro + 2 * (c - be16(start + 2 * lo));
			if (at + 2 > len) {
				return 0;
			}
			g = be16(t + at);
			if (g) {
				g = (g + d) & 0xffff;
			}
		}
	} else if (f->cmap_format == 6) {
		u32 const first = be16(t + 6), count = be16(t + 8);
		if (c < first || c - first >= count || 10 + 2 * (c - first) + 2 > len) {
			return 0;
		}
		g = be16(t + 10 + 2 * (c - first));
	} else if (f->cmap_format == 12) {
		u32 const groups = be32(t + 12);
		if (len < 16 || groups > (len - 16) / 12) {
			return 0;
		}
		u32 lo = 0, hi = groups;
		while (lo < hi) {
			u32 const mid = (lo + hi) / 2;
			u8 const *r = t + 16 + 12 * mid;
			if (c < be32(r)) {
				hi = mid;
			} else if (c > be32(r + 4)) {
				lo = mid + 1;
			} else {
				g = be32(r + 8) + (c - be32(r)); break;
			}
		}
	}
	return g < (u32)f->glyph_count ? (int)g : 0;
}

int bust_font_advance(bust_font const *f, int const glyph)
{
	if (!f || f->n_hmetrics == 0 || glyph < 0 || glyph >= f->glyph_count) {
		return 0;
	}
	int const i = glyph < f->n_hmetrics ? glyph : f->n_hmetrics - 1;
	return be16(f->data + f->hmtx + 4u * (u32)i);
}

int bust_font_kerning(bust_font const *f, int left, int right)
{
	int v = 0;
	if (f && f->kern_lookup_count > 0) {
		return font_gpos_kerning(f, left, right, &v) ? v : 0;   /* GPOS over the kern table, as shapers do */
	}
	if (!f || !f->kern || f->kern_len < 4 || be16(f->data + f->kern) != 0) {
		return 0;
	}
	u32 const key = ((u32)left << 16) | (u32)right;
	u32 at = f->kern + 4, end = f->kern + f->kern_len;
	int total = 0;
	for (u32 n = be16(f->data + f->kern + 2); n > 0; n--) {
		if (at + 6 > end) {
			break;
		}
		u32 const sl = be16(f->data + at + 2), coverage = be16(f->data + at + 4);
		if (sl < 6 || at + sl > end) {
			break;
		}
		/* format 0, horizontal, not minimum values, not cross-stream */
		if ((coverage >> 8) == 0 && (coverage & 1) && !(coverage & 6) && sl >= 14) {
			u32 const pairs = be16(f->data + at + 6), p0 = at + 14;
			u32 lo = 0, hi = pairs <= (sl - 14) / 6 ? pairs : (sl - 14) / 6;
			while (lo < hi) {
				u32 const mid = (lo + hi) / 2, k = be32(f->data + p0 + 6 * mid);
				if (k < key) {
					lo = mid + 1;
				} else if (k > key) {
					hi = mid;
				} else {
					total += be16s(f->data + p0 + 6 * mid + 4); break;
				}
			}
		}
		at += sl;
	}
	return total;
}

/* ---- outlines ---- */

typedef struct { f32 x, y; u8 on; } point;
typedef struct {
	point *p;
	int n, cap;
	int *ends;              /* each contour's last point */
	int ne, ecap;
	bool bad;
} outline;

static bool grow(void **const arr, int *const cap, int const need, size_t const item)
{
	if (need <= *cap) {
		return true;
	}
	int nc = *cap ? *cap : 64;
	while (nc < need) {
		nc *= 2;
	}
	void *a = bust_alloc((size_t)nc * item);
	if (!a) {
		return false;
	}
	if (*arr) {
		memcpy(a, *arr, (size_t)*cap * item); bust_free(*arr);
	}
	*arr = a;
	*cap = nc;
	return true;
}

typedef font_xform xform;

static bool glyph_range(bust_font const *const f, int const glyph, u32 *const off, u32 *const len)
{
	if (glyph < 0 || glyph >= f->glyph_count) {
		return false;
	}
	u8 const *const l = f->data + f->loca;
	u32 a, b;
	if (f->loca_long) {
		a = be32(l + 4u * (u32)glyph); b = be32(l + 4u * (u32)glyph + 4);
	} else {
		a = 2u * be16(l + 2u * (u32)glyph); b = 2u * be16(l + 2u * (u32)glyph + 2);
	}
	if (b < a || b > f->glyf_len) {
		return false;
	}
	*off = f->glyf + a;
	*len = b - a;
	return true;
}

/* The glyph's outline, `len` bytes at `off` (glyph_range): in the file's image, or read from the file once and kept.
 * NULL: it does not read. */
static u8 const *glyph_bytes(bust_font const *const f, int const glyph, u32 const off, u32 const len)
{
	if (!f->glyf_file) {
		return f->data + off;
	}
	pthread_mutex_t *const mu = (pthread_mutex_t *)&f->glyf_mu;
	pthread_mutex_lock(mu);
	u8 *held = f->glyf_held[glyph];
	if (!held) {
		held = bust_alloc(len);
		if (held && !read_at(f->glyf_file, f->glyf_at + off, held, len)) {
			bust_free(held);
			held = NULL;
		}
		f->glyf_held[glyph] = held;
	}
	pthread_mutex_unlock(mu);
	return held;
}

static void add_glyph(bust_font const *f, int glyph, xform m, int depth, outline *o);

static void add_simple(u8 const *const g, u32 const len, int const contours, xform const m, outline *const o)
{
	if (contours == 0) {
		return;
	}
	u32 at = 10 + 2u * (u32)contours;
	if (at + 2 > len) {
		o->bad = true; return;
	}
	u32 const npts = (u32)be16(g + at - 2) + 1;
	if (npts > MAX_POINTS || o->n + (int)npts > MAX_POINTS) {
		o->bad = true; return;
	}
	at += 2u + be16(g + at);   /* the instructions */
	u8 *const flags = bust_alloc(npts);
	if (!flags) {
		o->bad = true; return;
	}
	for (u32 i = 0; i < npts;) {
		if (at >= len) {
			o->bad = true; bust_free(flags); return;
		}
		u8 const fl = g[at++];
		flags[i++] = fl;
		if (fl & 8) {
			if (at >= len) {
				o->bad = true; bust_free(flags); return;
			}
			for (u32 r = g[at++]; r > 0; r--) {
				if (i >= npts) {
					break;
				}
				flags[i++] = fl;
			}
		}
	}
	int const base = o->n;
	if (!grow((void **)&o->p, &o->cap, base + (int)npts, sizeof(point)) ||
		!grow((void **)&o->ends, &o->ecap, o->ne + contours, sizeof(int))) {
		o->bad = true; bust_free(flags); return;
	}
	s32 v = 0;
	for (u32 i = 0; i < npts; i++) {   /* x: 1-byte deltas signed by bit 4, else a repeat (bit 4) or an s16 delta */
		u8 const fl = flags[i];
		if (fl & 2) {
			if (at + 1 > len) {
				o->bad = true; break;
			}
			v += (fl & 0x10) ? g[at] : -(s32)g[at]; at += 1;
		} else if (!(fl & 0x10)) {
			if (at + 2 > len) {
				o->bad = true; break;
			}
			v += be16s(g + at); at += 2;
		}
		o->p[base + (int)i].x = (f32)v;
		o->p[base + (int)i].on = fl & 1;
	}
	v = 0;
	for (u32 i = 0; i < npts && !o->bad; i++) {   /* y: bits 2 and 5 */
		u8 const fl = flags[i];
		if (fl & 4) {
			if (at + 1 > len) {
				o->bad = true; break;
			}
			v += (fl & 0x20) ? g[at] : -(s32)g[at]; at += 1;
		} else if (!(fl & 0x20)) {
			if (at + 2 > len) {
				o->bad = true; break;
			}
			v += be16s(g + at); at += 2;
		}
		o->p[base + (int)i].y = (f32)v;
	}
	bust_free(flags);
	if (o->bad) {
		return;
	}
	for (u32 i = 0; i < npts; i++) {
		point *const p = &o->p[base + (int)i];
		f32 const x = p->x, y = p->y;
		p->x = m.a * x + m.c * y + m.e;
		p->y = m.b * x + m.d * y + m.f;
	}
	int prev = -1;
	for (int c = 0; c < contours; c++) {
		int const e = be16(g + 10 + 2 * c);
		if (e <= prev || e >= (int)npts) {
			o->bad = true; return;
		}
		o->ends[o->ne++] = base + e;
		prev = e;
	}
	o->n = base + (int)npts;
}

static f32 f2dot14(u8 const *const p) { return (f32)be16s(p) / 16384.0f; }

static void add_composite(bust_font const *f, u8 const *const g, u32 const len, xform const m, int const depth, outline *const o)
{
	int const base = o->n;   /* this glyph's first point: anchor point numbers count from it */
	u32 at = 10;
	for (;;) {
		if (at + 4 > len) {
			o->bad = true; return;
		}
		u32 const fl = be16(g + at), child = be16(g + at + 2);
		at += 4;
		f32 dx, dy;
		u32 anchor_parent = 0, anchor_child = 0;
		if (fl & 1) {
			if (at + 4 > len) {
				o->bad = true; return;
			}
			dx = be16s(g + at); dy = be16s(g + at + 2); anchor_parent = be16(g + at); anchor_child = be16(g + at + 2); at += 4;
		} else {
			if (at + 2 > len) {
				o->bad = true; return;
			}
			dx = (s8)g[at]; dy = (s8)g[at + 1]; anchor_parent = g[at]; anchor_child = g[at + 1]; at += 2;
		}
		bool const anchored = !(fl & 2);   /* the arguments are point numbers: the component is moved so they meet */
		if (anchored) {
			dx = dy = 0;
		}
		xform t = { 1, 0, 0, 1, 0, 0 };
		if (fl & 8) {
			if (at + 2 > len) {
				o->bad = true; return;
			}
			t.a = t.d = f2dot14(g + at); at += 2;
		} else if (fl & 0x40) {
			if (at + 4 > len) {
				o->bad = true; return;
			}
			t.a = f2dot14(g + at); t.d = f2dot14(g + at + 2); at += 4;
		} else if (fl & 0x80) {
			if (at + 8 > len) {
				o->bad = true; return;
			}
			t.a = f2dot14(g + at); t.b = f2dot14(g + at + 2); t.c = f2dot14(g + at + 4); t.d = f2dot14(g + at + 6);
			at += 8;
		}
		/* the offset in the parent's units, or through the component's scale (SCALED_COMPONENT_OFFSET) */
		if ((fl & 0x800) && !(fl & 0x1000)) {
			t.e = t.a * dx + t.c * dy; t.f = t.b * dx + t.d * dy;
		} else {
			t.e = dx; t.f = dy;
		}
		xform const c = { m.a * t.a + m.c * t.b, m.b * t.a + m.d * t.b, m.a * t.c + m.c * t.d, m.b * t.c + m.d * t.d,
			m.a * t.e + m.c * t.f + m.e, m.b * t.e + m.d * t.f + m.f };
		int const child_base = o->n;
		add_glyph(f, (int)child, c, depth + 1, o);
		if (o->bad) {
			return;
		}
		if (anchored) {
			int const pp = base + (int)anchor_parent, cp = child_base + (int)anchor_child;
			if (pp >= child_base || cp >= o->n) {
				o->bad = true; return;
			}
			f32 const sx = o->p[pp].x - o->p[cp].x, sy = o->p[pp].y - o->p[cp].y;
			for (int i = child_base; i < o->n; i++) {
				o->p[i].x += sx; o->p[i].y += sy;
			}
		}
		if (!(fl & 0x20)) {
			return;
		}
	}
}

static void add_glyph(bust_font const *const f, int const glyph, xform const m, int const depth, outline *o)
{
	u32 off, len;
	if (depth > MAX_DEPTH || !glyph_range(f, glyph, &off, &len)) {
		o->bad = true; return;
	}
	if (len == 0) {
		return;                   /* no outline (a space) */
	}
	if (len < 10) {
		o->bad = true; return;
	}
	u8 const *const g = glyph_bytes(f, glyph, off, len);
	if (!g) {
		o->bad = true; return;
	}
	int const contours = be16s(g);
	if (contours >= 0) {
		add_simple(g, len, contours, m, o);
	} else {
		add_composite(f, g, len, m, depth, o);
	}
}

/* ---- edges ---- */

typedef font_edges edges;
#define edge font_edge

void font_edge(font_edges *const E, f32 x0, f32 const y0, f32 x1, f32 const y1)
{
	if (y0 == y1) {
		return;   /* horizontal edges cover nothing */
	}
	if (!grow((void **)&E->e, &E->cap, 4 * (E->n + 1), sizeof(f32))) {
		E->bad = true; return;
	}
	f32 *const p = E->e + 4 * E->n++;
	p[0] = x0; p[1] = y0; p[2] = x1; p[3] = y1;
}

static void quad(edges *const E, point const a, point const b, point c)
{
	f32 const dx = a.x - 2 * b.x + c.x, dy = a.y - 2 * b.y + c.y;
	/* a quadratic strays from its chord by |a - 2b + c| / 4; n pieces by a quarter of that over n squared */
	int n = (int)ceilf(sqrtf(sqrtf(dx * dx + dy * dy) / (4.0f * FLATNESS)));
	if (n < 1) {
		n = 1;
	}
	if (n > 64) {
		n = 64;
	}
	f32 px = a.x, py = a.y;
	for (int i = 1; i <= n; i++) {
		f32 const t = (f32)i / (f32)n, u = 1 - t;
		f32 const x = u * u * a.x + 2 * u * t * b.x + t * t * c.x, y = u * u * a.y + 2 * u * t * b.y + t * t * c.y;
		edge(E, px, py, x, y);
		px = x; py = y;
	}
}

static point mid(point const a, point const b) { point const m = { (a.x + b.x) / 2, (a.y + b.y) / 2, 1 }; return m; }

void font_cubic(font_edges *const E, f32 x0, f32 y0, f32 x1, f32 y1, f32 const x2, f32 const y2, f32 const x3, f32 const y3)
{
	/* a cubic strays from n chords by at most 3/4 of its larger second difference over n squared */
	f32 const ax = x0 - 2 * x1 + x2, ay = y0 - 2 * y1 + y2, bx = x1 - 2 * x2 + x3, by = y1 - 2 * y2 + y3;
	f32 const da = ax * ax + ay * ay, db = bx * bx + by * by, dd = sqrtf(da > db ? da : db);
	int n = (int)ceilf(sqrtf(0.75f * dd / FLATNESS));
	if (!(n >= 1)) {
		n = 1;
	}
	if (n > 128) {
		n = 128;
	}
	f32 px = x0, py = y0;
	for (int i = 1; i <= n; i++) {
		f32 const t = (f32)i / (f32)n, u = 1 - t;
		f32 const c0 = u * u * u, c1 = 3 * u * u * t, c2 = 3 * u * t * t, c3 = t * t * t;
		f32 const x = c0 * x0 + c1 * x1 + c2 * x2 + c3 * x3, y = c0 * y0 + c1 * y1 + c2 * y2 + c3 * y3;
		font_edge(E, px, py, x, y);
		px = x; py = y;
	}
}

/* An outline in pixels, y down: x * s + sx, -y * s. */
static bool build_edges(bust_font const *const f, int const glyph, f32 const s, f32 const sx, edges *const E)
{
	memset(E, 0, sizeof *E);
	if (!f || (!f->truetype && !f->cff) || !(s > 0) || s * (f32)f->units_per_em > MAX_PX_PER_EM) {
		return false;
	}
	if (!f->truetype) {
		xform const cm = { s, 0, 0, -s, sx, 0 };
		bool ok = font_cff_edges(f, glyph, cm, E) && !E->bad;
		for (int i = 0; ok && i < 4 * E->n; i++) {
			if (!isfinite(E->e[i])) {
				ok = false;
			}
		}
		if (!ok) {
			bust_free(E->e); memset(E, 0, sizeof *E);
		}
		return ok;
	}
	outline o;
	memset(&o, 0, sizeof o);
	xform const m = { s, 0, 0, -s, sx, 0 };
	add_glyph(f, glyph, m, 0, &o);
	bool ok = !o.bad;
	for (int c = 0, first = 0; ok && c < o.ne; first = o.ends[c] + 1, c++) {
		int const last = o.ends[c];
		if (last < first) {
			continue;
		}
		point const *const P = o.p;
		point start, cur, ctrl = { 0, 0, 0 };
		int i0, i1;   /* the points after the start, in order */
		if (P[first].on) {
			start = P[first]; i0 = first + 1; i1 = last;
		} else if (P[last].on) {
			start = P[last]; i0 = first; i1 = last - 1;
		} else {
			start = mid(P[last], P[first]); i0 = first; i1 = last;
		}
		cur = start;
		bool have = false;
		for (int i = i0; i <= i1; i++) {
			point const p = P[i];
			if (p.on) {
				if (have) {
					quad(E, cur, ctrl, p);
				} else {
					edge(E, cur.x, cur.y, p.x, p.y);
				}
				cur = p;
				have = false;
			} else {
				if (have) {
					point const mm = mid(ctrl, p); quad(E, cur, ctrl, mm); cur = mm;
				}
				ctrl = p;
				have = true;
			}
		}
		if (have) {
			quad(E, cur, ctrl, start);
		} else {
			edge(E, cur.x, cur.y, start.x, start.y);
		}
		ok = !E->bad;
	}
	bust_free(o.p);
	bust_free(o.ends);
	for (int i = 0; ok && i < 4 * E->n; i++) {
		if (!isfinite(E->e[i])) {
			ok = false;
		}
	}
	if (!ok) {
		bust_free(E->e); memset(E, 0, sizeof *E);
	}
	return ok;
}

bool bust_font_edges(bust_font const *const f, int const glyph, f32 const px_per_em, f32 **const out, int *const count)
{
	edges E;
	*out = NULL;
	*count = 0;
	if (!f || !build_edges(f, glyph, px_per_em / (f32)f->units_per_em, 0, &E)) {
		return false;
	}
	*out = E.e;
	*count = E.n;
	return true;
}

/* ---- the rasteriser ---- */

/* Adds one edge's signed area to the accumulation rows (stride `w`): each pixel gets the area the edge covers to its
 * right within the pixel, so a row's running sum is the coverage (its sign the winding direction). The edge lies within
 * x 0 .. w - 2 and y 0 .. h (x clamped there against rounding). */
static void accumulate(f32 *const acc, int const w, int const h, f32 x0, f32 y0, f32 x1, f32 y1)
{
	f32 const xmax = (f32)(w - 2);
	x0 = x0 < 0 ? 0 : x0 > xmax ? xmax : x0;
	x1 = x1 < 0 ? 0 : x1 > xmax ? xmax : x1;
	f32 dir = 1;
	if (y0 > y1) {
		f32 t = x0; x0 = x1; x1 = t; t = y0; y0 = y1; y1 = t; dir = -1;
	}
	if (!(y1 - y0 > 1e-6f)) {
		return;   /* no height: no area (and no slope) */
	}
	f32 const dxdy = (x1 - x0) / (y1 - y0);
	int y = (int)floorf(y0);
	if (y < 0) {
		y = 0;
	}
	int yend = (int)ceilf(y1);
	if (yend > h) {
		yend = h;
	}
	for (; y < yend; y++) {
		f32 *const row = acc + (size_t)y * (size_t)w;
		f32 const top = (f32)y > y0 ? (f32)y : y0, bot = (f32)(y + 1) < y1 ? (f32)(y + 1) : y1;
		/* the row's x from the edge's start (no stepping drift), kept inside the bitmap */
		f32 x = x0 + (top - y0) * dxdy, xn = x0 + (bot - y0) * dxdy;
		x = x < 0 ? 0 : x > xmax ? xmax : x;
		xn = xn < 0 ? 0 : xn > xmax ? xmax : xn;
		f32 const dy = bot - top, d = dy * dir;
		f32 const xa = x < xn ? x : xn, xb = x < xn ? xn : x;
		int const ia = (int)floorf(xa);
		int const ib = (int)ceilf(xb);
		if (ib <= ia + 1) {
			/* within one pixel column: the part right of the edge's mean x in this column, the rest in the next */
			f32 const xm = 0.5f * (x + xn) - (f32)ia;
			row[ia] += d - d * xm;
			row[ia + 1] += d * xm;
		} else {
			f32 const s = 1.0f / (xb - xa);
			f32 const fa = xa - (f32)ia, a0 = 0.5f * s * (1 - fa) * (1 - fa);
			f32 const fb = xb - (f32)(ib - 1), am = 0.5f * s * fb * fb;
			row[ia] += d * a0;
			if (ib == ia + 2) {
				row[ia + 1] += d * (1 - a0 - am);
			} else {
				f32 const a1 = s * (1.5f - fa);
				row[ia + 1] += d * (a1 - a0);
				for (int i = ia + 2; i < ib - 1; i++) {
					row[i] += d * s;
				}
				f32 const a2 = a1 + (f32)(ib - ia - 3) * s;
				row[ib - 1] += d * (1 - a2 - am);
			}
			row[ib] += d * am;
		}
	}
}

bool bust_font_render(bust_font const *const f, int const glyph, f32 const px_per_em, f32 const shift_x, bust_font_bitmap *const out)
{
	memset(out, 0, sizeof *out);
	if (!f || !(shift_x >= 0 && shift_x <= 1)) {
		return false;
	}
	edges E;
	if (!build_edges(f, glyph, px_per_em / (f32)f->units_per_em, shift_x, &E)) {
		return false;
	}
	if (E.n == 0) {
		return true;   /* nothing to draw */
	}
	f32 minx = E.e[0], maxx = E.e[0], miny = E.e[1], maxy = E.e[1];
	for (int i = 0; i < E.n; i++) {
		for (int k = 0; k < 2; k++) {
			f32 const x = E.e[4 * i + 2 * k], y = E.e[4 * i + 2 * k + 1];
			if (x < minx) {
				minx = x;
			}
			if (x > maxx) {
				maxx = x;
			}
			if (y < miny) {
				miny = y;
			}
			if (y > maxy) {
				maxy = y;
			}
		}
	}
	int const left = (int)floorf(minx), top = (int)floorf(miny);
	int const w = (int)ceilf(maxx) - left, h = (int)ceilf(maxy) - top;
	if (w <= 0 || h <= 0 || w > MAX_BITMAP_SIDE || h > MAX_BITMAP_SIDE) {
		bust_free(E.e); return w <= 0 || h <= 0;
	}
	int const stride = w + 2;   /* an edge at the right border writes one column past it */
	f32 *const acc = bust_calloc((size_t)stride * (size_t)h, sizeof(f32));
	u8 *const px = bust_alloc((size_t)w * (size_t)h);
	if (!acc || !px) {
		bust_free(acc); bust_free(px); bust_free(E.e); return false;
	}
	for (int i = 0; i < E.n; i++) {
		f32 const *const e = E.e + 4 * i;
		accumulate(acc, stride, h, e[0] - (f32)left, e[1] - (f32)top, e[2] - (f32)left, e[3] - (f32)top);
	}
	for (int y = 0; y < h; y++) {
		f32 sum = 0;
		f32 const *const row = acc + (size_t)y * (size_t)stride;
		for (int x = 0; x < w; x++) {
			sum += row[x];
			f32 c = fabsf(sum);
			if (c > 1) {
				c = 1;
			}
			px[(size_t)y * (size_t)w + (size_t)x] = (u8)(c * 255.0f + 0.5f);
		}
	}
	bust_free(acc);
	bust_free(E.e);
	out->w = w;
	out->h = h;
	out->left = left;
	out->top = top;
	out->pixels = px;
	return true;
}

void bust_font_bitmap_free(bust_font_bitmap *const b)
{
	if (!b) {
		return;
	}
	bust_free(b->pixels);
	memset(b, 0, sizeof *b);
}
