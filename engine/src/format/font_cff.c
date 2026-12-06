/* font_cff.c — CFF outlines (the 'CFF ' table of an .otf): Adobe's Compact Font Format (Technical Note #5176) and Type 2
 * charstrings (#5177). Name-keyed and CID-keyed fonts (FDArray, FDSelect formats 0 and 3), global and local subroutines,
 * every path operator, hints read past (they are not applied), flex as two curves. Not read: CFF2, the deprecated
 * arithmetic operators and endchar's accented-character (seac) form (the base glyph alone is drawn), a FontMatrix other
 * than 1/units per em. */
#include <math.h>
#include <string.h>

#include "font_int.h"

enum {
	CS_STACK = 48,        /* the Type 2 argument stack */
	CS_DEPTH = 10,        /* subroutine nesting */
	CS_BUDGET = 200000,   /* operations a glyph may take (a malformed file cannot spin) */
};

static u32 off_at(bust_font const *const f, font_cff_index const *const ix, u32 i)
{
	u8 const *p = f->data + ix->offs + i * ix->offsize;
	u32 v = 0;
	for (u32 k = 0; k < ix->offsize; k++) {
		v = (v << 8) | p[k];
	}
	return v;
}

/* An INDEX at pos, inside pos .. limit. */
static bool index_read(bust_font const *const f, u32 const pos, u32 const limit, font_cff_index *const ix)
{
	memset(ix, 0, sizeof *ix);
	if (limit > f->size || pos > limit || limit - pos < 2) {
		return false;
	}
	ix->count = be16(f->data + pos);
	if (ix->count == 0) {
		ix->end = pos + 2; return true;
	}
	if (limit - pos < 3) {
		return false;
	}
	ix->offsize = f->data[pos + 2];
	if (ix->offsize < 1 || ix->offsize > 4) {
		return false;
	}
	ix->offs = pos + 3;
	u64 const arr = (u64)(ix->count + 1) * ix->offsize;
	if ((u64)ix->offs + arr > limit) {
		return false;
	}
	ix->data = ix->offs + (u32)arr - 1;
	u32 const last = off_at(f, ix, ix->count);
	if (last < 1 || (u64)ix->data + last > limit) {
		return false;
	}
	ix->end = ix->data + last;
	return true;
}

/* Object i of an INDEX: a .. b. */
static bool index_get(bust_font const *const f, font_cff_index const *const ix, u32 i, u32 *const a, u32 *const b)
{
	if (i >= ix->count) {
		return false;
	}
	u32 const o0 = off_at(f, ix, i), o1 = off_at(f, ix, i + 1);
	if (o0 < 1 || o1 < o0 || (u64)ix->data + o1 > ix->end) {
		return false;
	}
	*a = ix->data + o0;
	*b = ix->data + o1;
	return true;
}

/* The operands of DICT operator `op` (escaped ones as 1200 + x) in p .. end: their count (0 when absent or malformed),
 * the first `max` of them in v. Real numbers are skipped as 0 (no operator read here takes one). */
static int dict_find(bust_font const *const f, u32 p, u32 const end, int const op, f64 *const v, int const max)
{
	f64 st[CS_STACK];
	int n = 0;
	u8 const *const d = f->data;
	if (end > f->size) {
		return 0;
	}
	while (p < end) {
		u32 const b0 = d[p];
		if (b0 <= 21) {
			int o = (int)b0;
			p++;
			if (b0 == 12) {
				if (p >= end) {
					return 0;
				}
				o = 1200 + d[p++];
			}
			if (o == op) {
				for (int i = 0; i < n && i < max; i++) {
					v[i] = st[i];
				}
				return n;
			}
			n = 0;
			continue;
		}
		f64 val = 0;
		if (b0 == 28) {
			if (p + 3 > end) {
				return 0;
			}
			val = be16s(d + p + 1); p += 3;
		} else if (b0 == 29) {
			if (p + 5 > end) {
				return 0;
			}
			val = (s32)be32(d + p + 1); p += 5;
		} else if (b0 == 30) {
			for (p++;; p++) {
				if (p >= end) {
					return 0;
				}
				if ((d[p] & 0x0f) == 0x0f || (d[p] >> 4) == 0x0f) {
					p++; break;
				}
			}
		} else if (b0 >= 32 && b0 <= 246) {
			val = (f64)b0 - 139; p++;
		} else if (b0 >= 247 && b0 <= 250) {
			if (p + 2 > end) {
				return 0;
			}
			val = (f64)(b0 - 247) * 256 + d[p + 1] + 108; p += 2;
		} else if (b0 >= 251 && b0 <= 254) {
			if (p + 2 > end) {
				return 0;
			}
			val = -(f64)(b0 - 251) * 256 - d[p + 1] - 108; p += 2;
		} else {
			return 0;
		}
		if (n >= CS_STACK) {
			return 0;
		}
		st[n++] = val;
	}
	return 0;
}

/* An offset or size operand inside the table */
static bool table_off(f64 const v, u32 const len) { return v >= 0 && v <= (f64)len && v == floor(v); }

/* A font DICT's Private DICT and its local subroutines (none when absent or malformed: the glyphs that call one fail). */
static void load_private(bust_font const *const f, u32 const off, u32 const len, u32 const a, u32 const b, font_cff_index *const subrs)
{
	memset(subrs, 0, sizeof *subrs);
	f64 v[2];
	if (dict_find(f, a, b, 18, v, 2) < 2 || !table_off(v[0], len) || !table_off(v[1], len) || v[0] + v[1] > len) {
		return;
	}
	u32 const pa = off + (u32)v[1], pb = pa + (u32)v[0];
	if (dict_find(f, pa, pb, 19, v, 1) < 1 || !table_off(v[0], len) || v[0] > (f64)(off + len - pa)) {
		return;   /* Subrs: from the Private DICT's start */
	}
	if (!index_read(f, pa + (u32)v[0], off + len, subrs)) {
		memset(subrs, 0, sizeof *subrs);
	}
}

bool font_cff_open(bust_font *const f, u32 const off, u32 const len, char const **const why)
{
	u32 const end = off + len;
	if (len < 4 || !font_in(f, off, len)) {
		return false;
	}
	if (f->data[off] != 1) {
		*why = "CFF: not version 1"; return false;
	}
	u32 const hdr = f->data[off + 2];
	font_cff_index name, top, strings;
	if (!index_read(f, off + hdr, end, &name) || !index_read(f, name.end, end, &top) || !index_read(f, top.end, end, &strings) ||
		!index_read(f, strings.end, end, &f->gsubrs)) {
		return false;
	}
	u32 ta, tb;
	if (top.count < 1 || !index_get(f, &top, 0, &ta, &tb)) {
		return false;
	}
	f64 v[3];
	if (dict_find(f, ta, tb, 1206, v, 1) >= 1 && v[0] != 2) {
		*why = "CFF: not Type 2 charstrings"; return false;
	}
	if (dict_find(f, ta, tb, 17, v, 1) < 1 || !table_off(v[0], len) || !index_read(f, off + (u32)v[0], end, &f->charstrings)) {
		return false;
	}
	if (dict_find(f, ta, tb, 1230, v, 3) >= 3) {   /* ROS: a CID-keyed font */
		font_cff_index fda;
		if (dict_find(f, ta, tb, 1236, v, 1) < 1 || !table_off(v[0], len) || !index_read(f, off + (u32)v[0], end, &fda) ||
			fda.count == 0 || fda.count > 256) {
			return false;
		}
		if (dict_find(f, ta, tb, 1237, v, 1) < 1 || !table_off(v[0], len) || (u32)v[0] >= len) {
			return false;
		}
		f->fdselect = off + (u32)v[0];
		f->fdselect_format = f->data[f->fdselect];
		if (f->fdselect_format != 0 && f->fdselect_format != 3) {
			*why = "CFF: FDSelect format not 0 or 3"; return false;
		}
		f->fd_subrs = bust_calloc(fda.count, sizeof *f->fd_subrs);
		if (!f->fd_subrs) {
			return false;
		}
		f->fd_count = (int)fda.count;
		for (u32 i = 0; i < fda.count; i++) {
			u32 a, b;
			if (index_get(f, &fda, i, &a, &b)) {
				load_private(f, off, len, a, b, &f->fd_subrs[i]);
			}
		}
	} else {
		f->fd_subrs = bust_calloc(1, sizeof *f->fd_subrs);
		if (!f->fd_subrs) {
			return false;
		}
		f->fd_count = 1;
		load_private(f, off, len, ta, tb, &f->fd_subrs[0]);
	}
	f->cff_end = end;
	f->cff = true;
	return true;
}

void font_cff_free(bust_font *const f)
{
	bust_free(f->fd_subrs);
	f->fd_subrs = NULL;
	f->fd_count = 0;
}

/* The font DICT of a glyph (a CID font's FDSelect), -1 when out of range. */
static int fd_of(bust_font const *const f, int const glyph)
{
	if (!f->fdselect) {
		return 0;
	}
	int fd = -1;
	if (f->fdselect_format == 0) {
		if (!font_in(f, f->fdselect + 1 + (u32)glyph, 1)) {
			return -1;
		}
		fd = f->data[f->fdselect + 1 + (u32)glyph];
	} else {
		if (!font_in(f, f->fdselect + 1, 2)) {
			return -1;
		}
		u32 const nr = be16(f->data + f->fdselect + 1), r0 = f->fdselect + 3;
		if (!font_in(f, r0, nr * 3 + 2)) {
			return -1;
		}
		for (u32 i = 0; i < nr; i++) {
			u32 const first = be16(f->data + r0 + 3 * i), next = be16(f->data + r0 + 3 * i + 3);
			if ((u32)glyph >= first && (u32)glyph < next) {
				fd = f->data[r0 + 3 * i + 2]; break;
			}
		}
	}
	return fd >= 0 && fd < f->fd_count ? fd : -1;
}

typedef struct {
	bust_font const *f;
	font_edges *E;
	font_xform m;
	font_cff_index const *local;
	f32 st[CS_STACK];
	int sp, stems, ops;
	f32 x, y, sx, sy;           /* the pen and the open contour's start, font units */
	bool open, width, done, bad;
} cs;

static f32 X(cs const *const c, f32 const x, f32 const y) { return c->m.a * x + c->m.c * y + c->m.e; }
static f32 Y(cs const *const c, f32 const x, f32 const y) { return c->m.b * x + c->m.d * y + c->m.f; }

static void close_path(cs *const c)
{
	if (c->open && (c->x != c->sx || c->y != c->sy)) {
		font_edge(c->E, X(c, c->x, c->y), Y(c, c->x, c->y), X(c, c->sx, c->sy), Y(c, c->sx, c->sy));
	}
	c->open = false;
}

static void begin(cs *const c)
{
	if (!c->open) {
		c->sx = c->x; c->sy = c->y; c->open = true;
	}   /* drawing before a moveto starts at the pen */
}

static void move(cs *const c, f32 const dx, f32 const dy)
{
	close_path(c);
	c->x += dx;
	c->y += dy;
	c->sx = c->x;
	c->sy = c->y;
	c->open = true;
}

static void line(cs *const c, f32 const dx, f32 const dy)
{
	begin(c);
	f32 const x0 = c->x, y0 = c->y;
	c->x += dx;
	c->y += dy;
	font_edge(c->E, X(c, x0, y0), Y(c, x0, y0), X(c, c->x, c->y), Y(c, c->x, c->y));
}

static void curve(cs *const c, f32 dx1, f32 dy1, f32 const dx2, f32 const dy2, f32 const dx3, f32 const dy3)
{
	begin(c);
	f32 const x0 = c->x, y0 = c->y, x1 = x0 + dx1, y1 = y0 + dy1, x2 = x1 + dx2, y2 = y1 + dy2, x3 = x2 + dx3, y3 = y2 + dy3;
	font_cubic(c->E, X(c, x0, y0), Y(c, x0, y0), X(c, x1, y1), Y(c, x1, y1), X(c, x2, y2), Y(c, x2, y2), X(c, x3, y3), Y(c, x3, y3));
	c->x = x3;
	c->y = y3;
}

static int bias(u32 const count) { return count < 1240 ? 107 : count < 33900 ? 1131 : 32768; }

/* The leading width operand: an extra argument before the first stack-clearing operator, by its parity or count. */
static int width_base(cs *const c, bool const extra)
{
	int const base = !c->width && extra ? 1 : 0;
	c->width = true;
	return base;
}

static void run(cs *const c, u32 p, u32 const end, int const depth)
{
	u8 const *const d = c->f->data;
	if (depth > CS_DEPTH) {
		c->bad = true; return;
	}
	while (p < end && !c->done && !c->bad) {
		if (++c->ops > CS_BUDGET) {
			c->bad = true; return;
		}
		u32 const b0 = d[p];
		if (b0 == 28 || b0 >= 32) {   /* a number */
			f32 v;
			if (b0 == 28) {
				if (p + 3 > end) {
					c->bad = true; return;
				}
				v = be16s(d + p + 1); p += 3;
			} else if (b0 <= 246) {
				v = (f32)b0 - 139; p++;
			} else if (b0 <= 250) {
				if (p + 2 > end) {
					c->bad = true; return;
				}
				v = (f32)((b0 - 247) * 256 + d[p + 1] + 108); p += 2;
			} else if (b0 <= 254) {
				if (p + 2 > end) {
					c->bad = true; return;
				}
				v = -(f32)((b0 - 251) * 256 + d[p + 1] + 108); p += 2;
			} else {
				if (p + 5 > end) {
					c->bad = true; return;
				}
				v = (f32)(s32)be32(d + p + 1) / 65536.0f; p += 5;
			}
			if (c->sp >= CS_STACK) {
				c->bad = true; return;
			}
			c->st[c->sp++] = v;
			continue;
		}
		p++;
		int op = (int)b0;
		if (b0 == 12) {
			if (p >= end) {
				c->bad = true; return;
			}
			op = 1200 + d[p++];
		}
		f32 const *const s = c->st;
		int const n = c->sp;
		int i = 0;
		switch (op) {
		case 1: case 3: case 18: case 23:   /* hstem vstem hstemhm vstemhm */
			i = width_base(c, n & 1);
			c->stems += (n - i) / 2;
			break;
		case 19: case 20: {                 /* hintmask cntrmask: pending vstems, then the mask's bytes */
			i = width_base(c, n & 1);
			c->stems += (n - i) / 2;
			u32 const bytes = ((u32)c->stems + 7) / 8;
			if (p + bytes > end) {
				c->bad = true; return;
			}
			p += bytes;
			break;
		}
		case 21:
			i = width_base(c, n > 2);
			if (n - i < 2) {
				c->bad = true; return;
			}
			move(c, s[i], s[i + 1]); break;
		case 22:
			i = width_base(c, n > 1);
			if (n - i < 1) {
				c->bad = true; return;
			}
			move(c, s[i], 0); break;
		case 4:
			i = width_base(c, n > 1);
			if (n - i < 1) {
				c->bad = true; return;
			}
			move(c, 0, s[i]); break;
		case 14:                            /* endchar (with 4 more operands: seac, its accent not drawn) */
			width_base(c, n == 1 || n == 5);
			close_path(c);
			c->done = true;
			break;
		case 5:
			for (; i + 2 <= n; i += 2) {
				line(c, s[i], s[i + 1]);
			}
			break;
		case 6: case 7:                     /* hlineto vlineto: alternating */
			for (bool h = op == 6; i < n; i++, h = !h) {
				line(c, h ? s[i] : 0, h ? 0 : s[i]);
			}
			break;
		case 8:
			for (; i + 6 <= n; i += 6) {
				curve(c, s[i], s[i + 1], s[i + 2], s[i + 3], s[i + 4], s[i + 5]);
			}
			break;
		case 24:                            /* rcurveline */
			for (; n - i >= 8; i += 6) {
				curve(c, s[i], s[i + 1], s[i + 2], s[i + 3], s[i + 4], s[i + 5]);
			}
			if (n - i >= 2) {
				line(c, s[i], s[i + 1]);
			}
			break;
		case 25:                            /* rlinecurve */
			for (; n - i >= 8; i += 2) {
				line(c, s[i], s[i + 1]);
			}
			if (n - i >= 6) {
				curve(c, s[i], s[i + 1], s[i + 2], s[i + 3], s[i + 4], s[i + 5]);
			}
			break;
		case 26: {                          /* vvcurveto */
			f32 dx1 = (n & 1) ? s[i++] : 0;
			for (; n - i >= 4; i += 4, dx1 = 0) {
				curve(c, dx1, s[i], s[i + 1], s[i + 2], 0, s[i + 3]);
			}
			break;
		}
		case 27: {                          /* hhcurveto */
			f32 dy1 = (n & 1) ? s[i++] : 0;
			for (; n - i >= 4; i += 4, dy1 = 0) {
				curve(c, s[i], dy1, s[i + 1], s[i + 2], s[i + 3], 0);
			}
			break;
		}
		case 30: case 31: {                 /* vhcurveto hvcurveto: alternating, a fifth operand on the last */
			bool h = op == 31;
			while (n - i >= 4) {
				f32 const last = n - i == 5 ? s[i + 4] : 0;
				if (h) {
					curve(c, s[i], 0, s[i + 1], s[i + 2], last, s[i + 3]);
				} else {
					curve(c, 0, s[i], s[i + 1], s[i + 2], s[i + 3], last);
				}
				i += n - i == 5 ? 5 : 4;
				h = !h;
			}
			break;
		}
		case 10: case 29: {                 /* callsubr callgsubr */
			font_cff_index const *const ix = op == 10 ? c->local : &c->f->gsubrs;
			if (n < 1 || !ix || ix->count == 0) {
				c->bad = true; return;
			}
			f32 const k = s[--c->sp] + (f32)bias(ix->count);
			u32 a, b;
			if (!(k >= 0) || !index_get(c->f, ix, (u32)k, &a, &b)) {
				c->bad = true; return;
			}
			run(c, a, b, depth + 1);
			continue;                       /* the operands stay for the caller */
		}
		case 11: return;                    /* return */
		case 1235:                          /* flex */
			if (n < 13) {
				c->bad = true; return;
			}
			curve(c, s[0], s[1], s[2], s[3], s[4], s[5]);
			curve(c, s[6], s[7], s[8], s[9], s[10], s[11]);
			break;
		case 1234:                          /* hflex */
			if (n < 7) {
				c->bad = true; return;
			}
			curve(c, s[0], 0, s[1], s[2], s[3], 0);
			curve(c, s[4], 0, s[5], -s[2], s[6], 0);
			break;
		case 1236:                          /* hflex1 */
			if (n < 9) {
				c->bad = true; return;
			}
			curve(c, s[0], s[1], s[2], s[3], s[4], 0);
			curve(c, s[5], 0, s[6], s[7], s[8], -(s[1] + s[3] + s[7]));
			break;
		case 1237: {                        /* flex1: the last point's other coordinate returns to the start's */
			if (n < 11) {
				c->bad = true; return;
			}
			f32 const dx = s[0] + s[2] + s[4] + s[6] + s[8], dy = s[1] + s[3] + s[5] + s[7] + s[9];
			curve(c, s[0], s[1], s[2], s[3], s[4], s[5]);
			if (fabsf(dx) > fabsf(dy)) {
				curve(c, s[6], s[7], s[8], s[9], s[10], -dy);
			} else {
				curve(c, s[6], s[7], s[8], s[9], -dx, s[10]);
			}
			break;
		}
		default: c->bad = true; return;     /* the arithmetic and storage operators are not read */
		}
		c->sp = 0;
	}
}

bool font_cff_edges(bust_font const *const f, int const glyph, font_xform const m, font_edges *const E)
{
	u32 a, b;
	if (glyph < 0 || glyph >= f->glyph_count || !index_get(f, &f->charstrings, (u32)glyph, &a, &b)) {
		return false;
	}
	int const fd = fd_of(f, glyph);
	if (fd < 0) {
		return false;
	}
	cs c;
	memset(&c, 0, sizeof c);
	c.f = f;
	c.E = E;
	c.m = m;
	c.local = &f->fd_subrs[fd];
	run(&c, a, b, 0);
	if (!c.bad) {
		close_path(&c);
	}
	return !c.bad && !E->bad;
}
