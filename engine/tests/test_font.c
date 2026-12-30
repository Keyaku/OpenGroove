/* test_font.c — the OpenType reader and rasteriser (format/font.h) on a font built here, glyphs of known geometry:
 * coverage, sub-pixel placement, composites, curves and overlaps against exact areas; cmap and kerning lookups; truncated
 * and corrupted files. With a real font (BUST_TEST_FONT, else DejaVu Sans if installed) every printable ASCII glyph's
 * drawn area is checked against its outline's exact polygon area. */
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/format/font.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)

typedef struct { u8 b[8192]; size_t n; } buf;
static void p8(buf *const o, int v) { o->b[o->n++] = (u8)v; }
static void p16(buf *const o, int v) { p8(o, (v >> 8) & 0xff); p8(o, v & 0xff); }
static void p32(buf *const o, u32 v) { p16(o, (int)(v >> 16)); p16(o, (int)(v & 0xffff)); }
static void pad4(buf *const o)
{
	while (o->n & 3) {
		p8(o, 0);
	}
}

/* a simple glyph: contours of on/off points, absolute coordinates, s16 deltas */
typedef struct { int x, y, on; } pt;
static void simple(buf *const g, pt const *const p, int const *const ends, int const nc)
{
	int const np = ends[nc - 1] + 1;
	int x0 = p[0].x, y0 = p[0].y, x1 = x0, y1 = y0;
	for (int i = 0; i < np; i++) {
		if (p[i].x < x0) {
			x0 = p[i].x;
		}
		if (p[i].x > x1) {
			x1 = p[i].x;
		}
		if (p[i].y < y0) {
			y0 = p[i].y;
		}
		if (p[i].y > y1) {
			y1 = p[i].y;
		}
	}
	p16(g, nc); p16(g, x0); p16(g, y0); p16(g, x1); p16(g, y1);
	for (int c = 0; c < nc; c++) {
		p16(g, ends[c]);
	}
	p16(g, 0);   /* no instructions */
	for (int i = 0; i < np; i++) {
		p8(g, p[i].on ? 1 : 0);
	}
	for (int i = 0, v = 0; i < np; i++) {
		p16(g, p[i].x - v); v = p[i].x;
	}
	for (int i = 0, v = 0; i < np; i++) {
		p16(g, p[i].y - v); v = p[i].y;
	}
}

enum { GLYPHS = 7 };
/* 0 .notdef (empty), 1 a square 500, 2 that square at half size moved to x 600 (a composite), 3 a parabola cap
 * (on (0,0), off (250,600), on (500,0)), 4 two overlapping squares wound alike, 5 a space (empty), 6 two squares, the second
 * placed by anchor points (its point 0 on the first's point 2: corner to corner). 'A'..'E' -> 1..5. */
static size_t build_font(u8 *const out)
{
	static buf g;
	g.n = 0;
	u32 loca[GLYPHS + 1];
	loca[0] = 0; loca[1] = 0;
	{ pt const p[] = { {0,0,1}, {0,500,1}, {500,500,1}, {500,0,1} }; int const e[] = { 3 }; simple(&g, p, e, 1); }
	pad4(&g); loca[2] = (u32)g.n;
	p16(&g, -1); p16(&g, 0); p16(&g, 0); p16(&g, 0); p16(&g, 0);
	p16(&g, 0x0001 | 0x0002 | 0x0008); p16(&g, 1); p16(&g, 600); p16(&g, 0); p16(&g, 0x2000);   /* words, xy, scale 0.5 */
	pad4(&g); loca[3] = (u32)g.n;
	{ pt const p[] = { {0,0,1}, {250,600,0}, {500,0,1} }; int const e[] = { 2 }; simple(&g, p, e, 1); }
	pad4(&g); loca[4] = (u32)g.n;
	{
		pt const p[] = { {0,0,1}, {0,400,1}, {400,400,1}, {400,0,1}, {200,200,1}, {200,600,1}, {600,600,1}, {600,200,1} };
	  int const e[] = { 3, 7 }; simple(&g, p, e, 2);
	}
	pad4(&g); loca[5] = (u32)g.n;
	loca[6] = (u32)g.n;
	p16(&g, -1); p16(&g, 0); p16(&g, 0); p16(&g, 1000); p16(&g, 1000);
	p16(&g, 0x0002 | 0x0020); p16(&g, 1); p8(&g, 0); p8(&g, 0);           /* the square at (0, 0), more to come */
	p16(&g, 0x0000); p16(&g, 1); p8(&g, 2); p8(&g, 0);                   /* point numbers: parent 2 (500, 500), child 0 */
	pad4(&g); loca[7] = (u32)g.n;

	static buf t[8];
	for (int i = 0; i < 8; i++) {
		t[i].n = 0;
	}
	/* cmap: one format 4 subtable (3, 1): 'A'..'E' -> 1..5 by delta, then the 0xffff end segment */
	buf *const c = &t[0];
	p16(c, 0); p16(c, 1); p16(c, 3); p16(c, 1); p32(c, 12);
	p16(c, 4); p16(c, 16 + 4 * 4); p16(c, 0); p16(c, 4); p16(c, 2); p16(c, 0); p16(c, 0);
	p16(c, 'E'); p16(c, 0xffff); p16(c, 0); p16(c, 'A'); p16(c, 0xffff); p16(c, 1 - 'A'); p16(c, 1); p16(c, 0); p16(c, 0);
	buf *const h = &t[1];   /* head */
	p32(h, 0x00010000); p32(h, 0); p32(h, 0); p32(h, 0x5f0f3cf5); p16(h, 0); p16(h, 1000);
	for (int i = 0; i < 16; i++) {
		p8(h, 0);
	}
	p16(h, 0); p16(h, 0); p16(h, 600); p16(h, 600); p16(h, 0); p16(h, 8); p16(h, 2); p16(h, 1); p16(h, 0);
	buf *const hh = &t[2];   /* hhea */
	p32(hh, 0x00010000); p16(hh, 800); p16(hh, -200); p16(hh, 100);
	for (int i = 0; i < 24; i++) {
		p8(hh, 0);
	}
	p16(hh, GLYPHS);
	buf *const hm = &t[3];   /* hmtx */
	for (int i = 0; i < GLYPHS; i++) {
		p16(hm, 500 + 10 * i); p16(hm, 0);
	}
	buf *k = &t[4];    /* kern: format 0, one pair (1, 2) -50 */
	p16(k, 0); p16(k, 1); p16(k, 0); p16(k, 14 + 6); p16(k, 0x0001); p16(k, 1); p16(k, 6); p16(k, 0); p16(k, 0);
	p16(k, 1); p16(k, 2); p16(k, -50);
	buf *const lo = &t[5];
	for (int i = 0; i <= GLYPHS; i++) {
		p32(lo, loca[i]);
	}
	buf *const mx = &t[6];
	p32(mx, 0x00005000); p16(mx, GLYPHS);
	static char const *const tag[8] = { "cmap", "glyf", "head", "hhea", "hmtx", "kern", "loca", "maxp" };
	buf const *const src[8] = { c, &g, h, hh, hm, k, lo, mx };
	buf o;
	o.n = 0;
	p32(&o, 0x00010000); p16(&o, 8); p16(&o, 128); p16(&o, 3); p16(&o, 0);
	u32 at = 12 + 16 * 8;
	for (int i = 0; i < 8; i++) {
		for (int j = 0; j < 4; j++) {
			p8(&o, tag[i][j]);
		}
		p32(&o, 0); p32(&o, at); p32(&o, (u32)src[i]->n);
		at += ((u32)src[i]->n + 3) & ~3u;
	}
	for (int i = 0; i < 8; i++) {
		memcpy(o.b + o.n, src[i]->b, src[i]->n); o.n += src[i]->n; pad4(&o);
	}
	memcpy(out, o.b, o.n);
	return o.n;
}

/* truncated files fail or draw without a fault; corrupted bytes too (run under ASan to see a stray read) */
static void abuse(char const *const what, u8 const *const data, size_t const size, int const glyphs)
{
	char err[128];
	bust_font_bitmap b;
	int opened = 0;
	for (size_t n = 0; n < size; n++) {
		bust_font *const t = bust_font_open(data, n, err, sizeof err);
		if (!t) {
			continue;
		}
		opened++;
		for (int gi = 0; gi < glyphs; gi++) {
			if (bust_font_render(t, gi, 40, 0, &b)) {
				bust_font_bitmap_free(&b);
			}
		}
		bust_font_close(t);
	}
	u32 seed = 12345;
	int drawn = 0;
	static u8 bad[16384];
	for (int trial = 0; trial < 4000 && size <= sizeof bad; trial++) {
		memcpy(bad, data, size);
		for (int k = 0; k < 4; k++) {
			seed = seed * 1103515245u + 12345u; size_t const at = (seed >> 8) % size; seed = seed * 1103515245u + 12345u; bad[at] = (u8)(seed >> 16);
		}
		bust_font *const t = bust_font_open(bad, size, err, sizeof err);
		if (!t) {
			continue;
		}
		for (int gi = 0; gi < glyphs; gi++) {
			if (bust_font_render(t, gi, 40, 0, &b)) {
				drawn++; bust_font_bitmap_free(&b);
			}
		}
		for (u32 ch = 0x40; ch < 0x48; ch++) {
			bust_font_glyph(t, ch);
		}
		for (int l = 0; l < glyphs; l++) {
			for (int r = 0; r < glyphs; r++) {
				bust_font_kerning(t, l, r);
			}
		}
		bust_font_close(t);
	}
	printf("%s: %d of %zu truncated prefixes opened; corrupted: %d glyphs drawn\n", what, opened, size, drawn);
}

/* ---- a CFF font with GPOS kerning ---- */

enum { CFF_GLYPHS = 8 };

static void cnum(buf *const o, int v)   /* a Type 2 charstring number */
{
	if (v >= -107 && v <= 107) {
		p8(o, v + 139);
	} else if (v >= 108 && v <= 1131) {
		v -= 108; p8(o, 247 + v / 256); p8(o, v % 256);
	} else if (v >= -1131 && v <= -108) {
		v = -v - 108; p8(o, 251 + v / 256); p8(o, v % 256);
	} else {
		p8(o, 28); p16(o, v);
	}
}
static void cs(buf *const o, int const *const ops, int n)   /* numbers, then operators as -op - 1 (escaped: -(1200 + x) - 1) */
{
	for (int i = 0; i < n; i++) {
		if (ops[i] >= 0) {
			cnum(o, ops[i] - 5000);
		} else if (-ops[i] - 1 >= 1200) {
			p8(o, 12); p8(o, -ops[i] - 1 - 1200);
		} else {
			p8(o, -ops[i] - 1);
		}
	}
}
#define N(v) ((v) + 5000)
#define OP(o) (-(o) - 1)
static void index1(buf *const o, buf *const *items, int n)   /* a CFF INDEX, 2-byte offsets */
{
	p16(o, n);
	if (!n) {
		return;
	}
	p8(o, 2);
	int off = 1;
	p16(o, off);
	for (int i = 0; i < n; i++) {
		off += (int)items[i]->n; p16(o, off);
	}
	for (int i = 0; i < n; i++) {
		memcpy(o->b + o->n, items[i]->b, items[i]->n); o->n += items[i]->n;
	}
}
static void d32(buf *const o, int const v) { p8(o, 29); p32(o, (u32)v); }   /* a DICT integer, always 5 bytes */

/* 0 .notdef; 1 a square 500; 2 a cubic cap (0,0) (0,500) (500,500) (500,0), area 0.6 x 500 x 500; 3 the square through a
 * hint mask, a global and a local subroutine; 4 an hflex bump over a 600 x 200 box and 5 the same as rrcurvetos; 6 a
 * vhcurveto arch and 7 the same as rrcurvetos. 'A'.. -> 1.. */
/* An 'OTTO' font around a CFF table and a GPOS table: cmap 'A'.. -> 1.., head, hhea, hmtx, maxp 0.5 (CFF_GLYPHS glyphs). */
static size_t assemble_otf(u8 *const out, buf const *const cff, buf const *const gpos)
{
	static buf c, h, hh, hm, mx;
	c.n = h.n = hh.n = hm.n = mx.n = 0;
	int const last = 'A' + CFF_GLYPHS - 2;
	p16(&c, 0); p16(&c, 1); p16(&c, 3); p16(&c, 1); p32(&c, 12);
	p16(&c, 4); p16(&c, 16 + 4 * 4); p16(&c, 0); p16(&c, 4); p16(&c, 2); p16(&c, 0); p16(&c, 0);
	p16(&c, last); p16(&c, 0xffff); p16(&c, 0); p16(&c, 'A'); p16(&c, 0xffff); p16(&c, 1 - 'A'); p16(&c, 1); p16(&c, 0); p16(&c, 0);
	p32(&h, 0x00010000); p32(&h, 0); p32(&h, 0); p32(&h, 0x5f0f3cf5); p16(&h, 0); p16(&h, 1000);
	for (int i = 0; i < 16; i++) {
		p8(&h, 0);
	}
	p16(&h, 0); p16(&h, 0); p16(&h, 600); p16(&h, 600); p16(&h, 0); p16(&h, 8); p16(&h, 2); p16(&h, 0); p16(&h, 0);
	p32(&hh, 0x00010000); p16(&hh, 800); p16(&hh, -200); p16(&hh, 0);
	for (int i = 0; i < 24; i++) {
		p8(&hh, 0);
	}
	p16(&hh, CFF_GLYPHS);
	for (int i = 0; i < CFF_GLYPHS; i++) {
		p16(&hm, 600); p16(&hm, 0);
	}
	p32(&mx, 0x00005000); p16(&mx, CFF_GLYPHS);
	static char const *const tag[7] = { "CFF ", "GPOS", "cmap", "head", "hhea", "hmtx", "maxp" };
	buf const *const src[7] = { cff, gpos, &c, &h, &hh, &hm, &mx };
	static buf o;
	o.n = 0;
	p32(&o, 0x4f54544f); p16(&o, 7); p16(&o, 64); p16(&o, 2); p16(&o, 48);
	u32 at = 12 + 16 * 7;
	for (int i = 0; i < 7; i++) {
		for (int j = 0; j < 4; j++) {
			p8(&o, tag[i][j]);
		}
		p32(&o, 0); p32(&o, at); p32(&o, (u32)src[i]->n);
		at += ((u32)src[i]->n + 3) & ~3u;
	}
	for (int i = 0; i < 7; i++) {
		memcpy(o.b + o.n, src[i]->b, src[i]->n); o.n += src[i]->n; pad4(&o);
	}
	memcpy(out, o.b, o.n);
	return o.n;
}

static size_t build_cff(u8 *const out)
{
	static buf g[CFF_GLYPHS], gsub, lsub;
	for (int i = 0; i < CFF_GLYPHS; i++) {
		g[i].n = 0;
	}
	gsub.n = lsub.n = 0;
	{ int const o[] = { OP(14) }; cs(&g[0], o, 1); }
	{ int const o[] = { N(0), N(0), OP(21), N(500), OP(6), N(500), OP(7), N(-500), OP(6), OP(14) }; cs(&g[1], o, 10); }
	{ int const o[] = { N(0), N(0), OP(21), N(0), N(500), N(500), N(0), N(0), N(-500), OP(8), OP(14) }; cs(&g[2], o, 11); }
	{ int const o[] = { N(500), N(0), OP(5), OP(11) }; cs(&gsub, o, 4); }
	{ int const o[] = { N(0), N(500), OP(5), OP(11) }; cs(&lsub, o, 4); }
	{
		int const o[] = { N(10), N(20), OP(18), OP(19) }; cs(&g[3], o, 4); p8(&g[3], 0x80);   /* one stem: one mask byte */
	  int const o2[] = { N(0), N(0), OP(21), N(-107), OP(29), N(-107), OP(10), N(-500), OP(6), OP(14) }; cs(&g[3], o2, 10);
	}
	{
		int const o[] = { N(0), N(0), OP(21), N(100), N(100), N(50), N(100), N(100), N(100), N(100), OP(1234), N(-200), OP(7), N(-600), OP(6), OP(14) };
	  cs(&g[4], o, 16);
	}
	{
		int const o[] = { N(0), N(0), OP(21), N(100), N(0), N(100), N(50), N(100), N(0), N(100), N(0), N(100), N(-50), N(100), N(0), OP(8),
		                    N(-200), OP(7), N(-600), OP(6), OP(14) }; cs(&g[5], o, 21);
	}
	{ int const o[] = { N(0), N(0), OP(21), N(300), N(0), N(200), N(250), N(250), N(0), N(-200), N(-300), OP(30), OP(14) }; cs(&g[6], o, 13); }
	{
		int const o[] = { N(0), N(0), OP(21), N(0), N(300), N(0), N(200), N(250), N(0), N(250), N(0), N(0), N(-200), N(0), N(-300), OP(8), OP(14) };
	  cs(&g[7], o, 17);
	}
	static buf c, name, top, strings, gs, chars, priv, ls;
	c.n = name.n = top.n = strings.n = gs.n = chars.n = priv.n = ls.n = 0;
	buf nm; nm.n = 0; p8(&nm, 'T');
	buf *items[CFF_GLYPHS];
	buf *one[1];
	one[0] = &nm; index1(&name, one, 1);
	index1(&strings, NULL, 0);
	one[0] = &gsub; index1(&gs, one, 1);
	for (int i = 0; i < CFF_GLYPHS; i++) {
		items[i] = &g[i];
	}
	index1(&chars, items, CFF_GLYPHS);
	one[0] = &lsub; index1(&ls, one, 1);
	d32(&priv, 6); p8(&priv, 19);            /* Subrs: right after this 6-byte Private DICT */
	/* the Top DICT: CharStrings (17), Private (18): 5 + 1 + 5 + 5 + 1 = 17 bytes, an INDEX of 2 + 1 + 4 + 17 */
	int const header = 4, top_len = 2 + 1 + 4 + 17;
	int const cs_at = header + (int)name.n + top_len + (int)strings.n + (int)gs.n, priv_at = cs_at + (int)chars.n;
	buf td; td.n = 0;
	d32(&td, cs_at); p8(&td, 17);
	d32(&td, (int)priv.n); d32(&td, priv_at); p8(&td, 18);
	one[0] = &td; index1(&top, one, 1);
	p8(&c, 1); p8(&c, 0); p8(&c, 4); p8(&c, 2);
	buf const *const parts[] = { &name, &top, &strings, &gs, &chars, &priv, &ls };
	for (int i = 0; i < 7; i++) {
		memcpy(c.b + c.n, parts[i]->b, parts[i]->n); c.n += parts[i]->n;
	}

	/* GPOS: one 'kern' feature with lookups 0 (PairPos format 1: (1, 2) -40) and 1 (an extension to PairPos format 2: class 1
	 * of glyphs 1 and 3 against class 1 of glyph 2, -25). Offsets: header 0, scripts 10, features 12 (the feature at 20),
	 * lookups 28 (lookup 0 at 34, its subtable at 42; lookup 1 at 66, its extension at 74, the format 2 subtable at 82). */
	static buf gp;
	gp.n = 0;
	p32(&gp, 0x00010000); p16(&gp, 10); p16(&gp, 12); p16(&gp, 28);
	p16(&gp, 0);
	p16(&gp, 1); p8(&gp, 'k'); p8(&gp, 'e'); p8(&gp, 'r'); p8(&gp, 'n'); p16(&gp, 8);
	p16(&gp, 0); p16(&gp, 2); p16(&gp, 0); p16(&gp, 1);
	p16(&gp, 2); p16(&gp, 6); p16(&gp, 38);
	p16(&gp, 2); p16(&gp, 0); p16(&gp, 1); p16(&gp, 8);
	p16(&gp, 1); p16(&gp, 12); p16(&gp, 0x0004); p16(&gp, 0); p16(&gp, 1); p16(&gp, 18);
	p16(&gp, 1); p16(&gp, 1); p16(&gp, 1);
	p16(&gp, 1); p16(&gp, 2); p16(&gp, -40);
	p16(&gp, 9); p16(&gp, 0); p16(&gp, 1); p16(&gp, 8);
	p16(&gp, 1); p16(&gp, 2); p32(&gp, 8);
	p16(&gp, 2); p16(&gp, 24); p16(&gp, 0x0004); p16(&gp, 0); p16(&gp, 34); p16(&gp, 46); p16(&gp, 2); p16(&gp, 2);
	p16(&gp, 0); p16(&gp, 0); p16(&gp, 0); p16(&gp, -25);
	p16(&gp, 2); p16(&gp, 1); p16(&gp, 1); p16(&gp, 3); p16(&gp, 0);             /* coverage: glyphs 1..3 */
	p16(&gp, 1); p16(&gp, 1); p16(&gp, 3); p16(&gp, 1); p16(&gp, 0); p16(&gp, 1); /* class 1: glyphs 1 and 3 */
	p16(&gp, 2); p16(&gp, 1); p16(&gp, 2); p16(&gp, 2); p16(&gp, 1);             /* class 1: glyph 2 */
	if (gp.n != 82 + 56) {
		printf("GPOS layout: %zu bytes, 138 expected\n", gp.n);
	}
	return assemble_otf(out, &c, &gp);
}

static f64 coverage(bust_font_bitmap const *const b)
{
	f64 s = 0;
	for (int i = 0; i < b->w * b->h; i++) {
		s += b->pixels[i];
	}
	return s / 255.0;
}

/* the exact area of a glyph's edges (closed contours; the edge list leaves the horizontal ones out) */
static f64 edge_area(bust_font const *f, int glyph, f32 px)
{
	f32 *e = NULL;
	int n = 0;
	if (!bust_font_edges(f, glyph, px, &e, &n)) {
		return -1;
	}
	f64 a = 0;
	for (int i = 0; i < n; i++) {
		a += 0.5 * ((f64)e[4 * i] + e[4 * i + 2]) * ((f64)e[4 * i + 3] - e[4 * i + 1]);   /* trapezoids: horizontal edges add nothing */
	}
	bust_free(e);
	return fabs(a);
}

static void real_font(void)
{
	char const *path = getenv("BUST_TEST_FONT");
	if (!path || !*path) {
		path = "/usr/share/fonts/TTF/DejaVuSans.ttf";
	}
	char err[128];
	bust_font *const f = bust_font_load(path, err, sizeof err);
	if (!f) {
		printf("real font: %s (%s): skipped\n", path, err); return;
	}
	int bad = 0, drawn = 0;
	f64 worst = 0;
	for (int ch = 0x21; ch < 0x7f; ch++) {
		int const g = bust_font_glyph(f, (u32)ch);
		bust_font_bitmap b;
		if (!g || !bust_font_render(f, g, 48, 0.25f, &b)) {
			bad++; continue;
		}
		/* the overlap-free glyphs of a static font: the drawn coverage is the outline's area */
		f64 const want = edge_area(f, g, 48), got = coverage(&b), rel = want > 0 ? fabs(got - want) / want : 0;
		if (want > 20 && rel > worst) {
			worst = rel;
		}
		if (want > 20 && rel > 0.02) {
			bad++; printf("  '%c': area %.1f, drawn %.1f\n", ch, want, got);
		}
		drawn++;
		bust_font_bitmap_free(&b);
	}
	printf("real font %s: %d glyphs drawn, worst area error %.3f%%\n", path, drawn, worst * 100);
	CHECK(bad == 0, "the real font's glyphs: %d without a glyph or off their outline's area", bad);
	/* the font from its file (a large glyf table stays there, a glyph read at its first use) against the font from
	 * the file's bytes whole: every glyph's picture, advance and metrics the same */
	{
		FILE *const fp = fopen(path, "rb");
		u8 *whole = NULL;
		long size = 0;
		if (fp && !fseek(fp, 0, SEEK_END) && (size = ftell(fp)) > 0 && !fseek(fp, 0, SEEK_SET) && (whole = malloc((size_t)size)) != NULL
			&& fread(whole, 1, (size_t)size, fp) != (size_t)size) {
			free(whole);
			whole = NULL;
		}
		if (fp) {
			fclose(fp);
		}
		bust_font *const w = whole ? bust_font_open(whole, (size_t)size, err, sizeof err) : NULL;
		free(whole);
		CHECK(w != NULL, "the real font opens from its bytes (%s)", err);
		if (w) {
			bust_font_metrics const mf = bust_font_get_metrics(f), mw = bust_font_get_metrics(w);
			CHECK(!memcmp(&mf, &mw, sizeof mf), "from the file and from its bytes: the metrics");
			int differ = 0;
			for (int g = 0; g < mw.glyph_count; g++) {
				bust_font_bitmap a = { 0 }, b = { 0 };
				bool const ra = bust_font_render(f, g, 24, 0.5f, &a), rb = bust_font_render(w, g, 24, 0.5f, &b);
				if (ra != rb || bust_font_advance(f, g) != bust_font_advance(w, g) || (ra && (a.w != b.w || a.h != b.h || a.left != b.left
						|| a.top != b.top || (a.w > 0 && a.h > 0 && memcmp(a.pixels, b.pixels, (size_t)a.w * (size_t)a.h))))) {
					differ++;
				}
				if (ra) {
					bust_font_bitmap_free(&a);
				}
				if (rb) {
					bust_font_bitmap_free(&b);
				}
			}
			CHECK(differ == 0, "from the file and from its bytes: %d of %d glyphs differ", differ, mw.glyph_count);
			CHECK(bust_font_glyph(f, 'A') == bust_font_glyph(w, 'A') && bust_font_kerning(f, bust_font_glyph(f, 'A'), bust_font_glyph(f, 'V'))
				== bust_font_kerning(w, bust_font_glyph(w, 'A'), bust_font_glyph(w, 'V')), "from the file and from its bytes: the cmap and a kerning pair");
			bust_font_close(w);
		}
	}
	bust_font_close(f);
	/* the real file corrupted: 8 bytes changed a copy, 150 copies (BUST_FONT_FUZZ more), every printable ASCII glyph drawn and
	 * the capitals' kerning read */
	char const *const fz = getenv("BUST_FONT_FUZZ");
	int const copies = fz && atoi(fz) > 0 ? atoi(fz) : 150;
	blob fb;
	if (!blob_read_file(&fb, path)) {
		return;
	}
	u8 *const copy = bust_alloc(fb.size);
	u32 seed = 777;
	int opened = 0;
	for (int trial = 0; copy && trial < copies; trial++) {
		memcpy(copy, fb.data, fb.size);
		for (int k = 0; k < 8; k++) {
			seed = seed * 1103515245u + 12345u; size_t const at = ((size_t)seed << 4 ^ (seed >> 12)) % fb.size; seed = seed * 1103515245u + 12345u; copy[at] = (u8)(seed >> 16);
		}
		bust_font *const t = bust_font_open(copy, fb.size, err, sizeof err);
		if (!t) {
			continue;
		}
		opened++;
		for (int ch = 0x21; ch < 0x7f; ch++) {
			bust_font_bitmap cb;
			if (bust_font_render(t, bust_font_glyph(t, (u32)ch), 32, 0, &cb)) {
				bust_font_bitmap_free(&cb);
			}
		}
		for (int l = 0x41; l < 0x5b; l++) {   /* the capitals' kerning (GPOS / kern lookups through the damage) */
			for (int r = 0x41; r < 0x7b; r++) {
				bust_font_kerning(t, bust_font_glyph(t, (u32)l), bust_font_glyph(t, (u32)r));
			}
		}
		bust_font_close(t);
	}
	printf("real font corrupted: %d of %d copies opened and drawn\n", opened, copies);
	bust_free(copy);
	blob_free(&fb);
}

static void cff_font(void)
{
	static u8 data[16384];
	size_t const size = build_cff(data);
	char err[128];
	bust_font *const f = bust_font_open(data, size, err, sizeof err);
	CHECK(f != NULL, "the built CFF font opens (%s)", err);
	if (!f) {
		return;
	}
	bust_font_bitmap b;
	int full = 0;
	CHECK(bust_font_render(f, 1, 40, 0, &b) && b.w == 20 && b.h == 20 && b.left == 0 && b.top == -20, "CFF: the square's box (%d x %d at %d, %d)", b.w, b.h, b.left, b.top);
	for (int i = 0; i < b.w * b.h; i++) {
		full += b.pixels[i] == 255;
	}
	CHECK(full == 400, "CFF: the square fully covered (%d of 400)", full);
	bust_font_bitmap_free(&b);
	/* the cubic cap: 0.6 x 500 x 500 = 150000 units, 240 square pixels at 0.04 */
	CHECK(bust_font_render(f, 2, 40, 0.3f, &b) && fabs(coverage(&b) - 240) < 1.2, "CFF: the cubic's area (%.2f of 240)", coverage(&b));
	bust_font_bitmap_free(&b);
	CHECK(bust_font_render(f, 3, 40, 0, &b) && b.w == 20 && b.h == 20 && fabs(coverage(&b) - 400) < 0.5, "CFF: the square through subroutines and a hint mask (%.2f)", coverage(&b));
	bust_font_bitmap_free(&b);
	CHECK(fabs(edge_area(f, 4, 40) - edge_area(f, 5, 40)) < 0.01 && edge_area(f, 4, 40) > 192, "CFF: hflex as its two curves (%.2f, %.2f)", edge_area(f, 4, 40), edge_area(f, 5, 40));
	CHECK(fabs(edge_area(f, 6, 40) - edge_area(f, 7, 40)) < 0.01 && edge_area(f, 6, 40) > 100, "CFF: vhcurveto as its curves (%.2f, %.2f)", edge_area(f, 6, 40), edge_area(f, 7, 40));
	CHECK(bust_font_glyph(f, 'A') == 1 && bust_font_glyph(f, 'G') == 7, "CFF: the cmap");
	CHECK(bust_font_kerning(f, 1, 2) == -65 && bust_font_kerning(f, 3, 2) == -25 && bust_font_kerning(f, 2, 2) == 0 && bust_font_kerning(f, 1, 3) == 0,
		"GPOS: format 1 and format 2 (an extension) summed (%d, %d, %d, %d)", bust_font_kerning(f, 1, 2), bust_font_kerning(f, 3, 2),
		bust_font_kerning(f, 2, 2), bust_font_kerning(f, 1, 3));
	bust_font_close(f);
	abuse("the CFF font", data, size, CFF_GLYPHS);
}

int main(void)
{
	printf("test: the OpenType reader and rasteriser\n");
	static u8 data[16384];
	size_t const size = build_font(data);
	char err[128];
	bust_font *const f = bust_font_open(data, size, err, sizeof err);
	CHECK(f != NULL, "the built font opens (%s)", err);
	if (!f) {
		printf("FAILURES\n"); return 1;
	}
	bust_font_metrics const m = bust_font_get_metrics(f);
	CHECK(m.units_per_em == 1000 && m.ascender == 800 && m.descender == -200 && m.line_gap == 100 && m.glyph_count == GLYPHS, "the metrics");
	CHECK(bust_font_glyph(f, 'A') == 1 && bust_font_glyph(f, 'E') == 5 && bust_font_glyph(f, 'F') == 0 && bust_font_glyph(f, '@') == 0 &&
		bust_font_glyph(f, 0x1f600) == 0, "the cmap");
	CHECK(bust_font_advance(f, 1) == 510 && bust_font_advance(f, 99) == 0, "the advances");
	CHECK(bust_font_kerning(f, 1, 2) == -50 && bust_font_kerning(f, 2, 1) == 0, "the kerning pair");

	bust_font_bitmap b;
	/* the square: 500 units at 40 px to the em = 20 x 20 pixels, all covered, its top 20 above the baseline */
	CHECK(bust_font_render(f, 1, 40, 0, &b) && b.w == 20 && b.h == 20 && b.left == 0 && b.top == -20, "the square's box (%d x %d at %d, %d)", b.w, b.h, b.left, b.top);
	int full = 0;
	for (int i = 0; i < b.w * b.h; i++) {
		full += b.pixels[i] == 255;
	}
	CHECK(full == 400, "the square fully covered (%d of 400)", full);
	bust_font_bitmap_free(&b);
	/* half a pixel right: 21 columns, the first and last half covered */
	CHECK(bust_font_render(f, 1, 40, 0.5f, &b) && b.w == 21 && abs(b.pixels[0] - 128) <= 1 && abs(b.pixels[20] - 128) <= 1 &&
		b.pixels[10] == 255 && fabs(coverage(&b) - 400) < 0.5, "the square half a pixel right (%d x %d)", b.w, b.h);
	bust_font_bitmap_free(&b);
	/* the composite: half size (10 x 10) at x 600 units = 24 pixels */
	CHECK(bust_font_render(f, 2, 40, 0, &b) && b.w == 10 && b.h == 10 && b.left == 24 && b.top == -10 && fabs(coverage(&b) - 100) < 0.5,
		"the composite (%d x %d at %d, %d)", b.w, b.h, b.left, b.top);
	bust_font_bitmap_free(&b);
	/* the parabola cap: 2/3 x base 500 x height 300 = 100000 units, 160 square pixels at 0.04 */
	CHECK(bust_font_render(f, 3, 40, 0.3f, &b) && fabs(coverage(&b) - 160) < 0.8, "the curve's area (%.2f of 160)", coverage(&b));
	bust_font_bitmap_free(&b);
	/* two squares overlapping by 200 x 200, wound alike: the union, 280000 units = 448 pixels */
	CHECK(bust_font_render(f, 4, 40, 0, &b) && fabs(coverage(&b) - 448) < 0.5, "the overlap's union (%.2f of 448)", coverage(&b));
	bust_font_bitmap_free(&b);
	CHECK(bust_font_render(f, 5, 40, 0, &b) && b.w == 0 && b.pixels == NULL, "an empty glyph");
	/* anchored: the second square from (500, 500) to (1000, 1000): a 40 x 40 box, two 20 x 20 squares */
	CHECK(bust_font_render(f, 6, 40, 0, &b) && b.w == 40 && b.h == 40 && b.top == -40 && fabs(coverage(&b) - 800) < 0.5,
		"a component placed by anchor points (%d x %d at %d, %.2f)", b.w, b.h, b.top, coverage(&b));
	bust_font_bitmap_free(&b);
	CHECK(!bust_font_render(f, 99, 40, 0, &b) && !bust_font_render(f, 1, 1e9f, 0, &b) && !bust_font_render(f, 1, 40, 2, &b), "refused glyphs and sizes");
	bust_font_close(f);

	abuse("the TrueType font", data, size, GLYPHS);
	cff_font();
	char const *const junk = "OTTO and nothing else";
	CHECK(!bust_font_open((u8 const *)junk, strlen(junk), err, sizeof err), "junk refused");

	real_font();
	printf(failures ? "FAILURES\n" : "OK\n");
	return failures ? 1 : 0;
}
