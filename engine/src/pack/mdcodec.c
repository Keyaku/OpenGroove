/* mdcodec.c — MDEC frames through an adaptive binary range coder (mdcodec.h). */
#include "mdcodec.h"

#include <stdlib.h>
#include <string.h>

#include "../format/mdec.h"

/* A block: its quantised coefficients in zig-zag order, and what the blocks after it are coded under. */
typedef struct {
	s16 c[64];
	s16 spatial;        /* the DC's prediction from the blocks to the left and above */
	s16 err_s, err_t;   /* how far the DC was from that prediction, and from the one through the frame before */
	u8 last;            /* the last coefficient that is not zero (0: none after the DC) */
	u8 same;            /* the block is the frame before's */
} blk;

/* The decisions' probabilities (of a 0, in 4096ths). */
typedef struct {
	u16 same[2][3][2];
	u16 dc_zero[3][3][2], dc_sign[3], dc_size[3][6][2][20], dc_more[3][12];
	u16 end[2][64][3][3];
	u16 zero[2][64][6][5][3];
	u16 sign[2][64][3][3][3];
	u16 size[2][64][6][5][14], more[2][12];
} model;

struct bust_mdc {
	model m;
	blk *cur, *prev;        /* a frame's blocks: the luminance grid (2 mw x 2 mh), then the two chrominance grids */
	int mw, mh;             /* the grids' picture in macroblocks; 0 before the first frame */
	bool have_prev;
	bool decoding, bad;
	/* the range coder */
	u32 range;
	u64 low;                /* the encoder's */
	u8 cache;
	u64 pending;
	u8 *out;
	size_t n, cap;
	u32 code;               /* the decoder's */
	u8 const *in, *end;
};

/* ── the range coder (the LZMA one: 32-bit range, bytes out, a carry through the pending bytes) ───────────────────── */

static void out_byte(bust_mdc *c, u8 b)
{
	if (c->n == c->cap) {
		size_t const cap = c->cap ? c->cap * 2 : 1 << 16;
		u8 *const o = bust_realloc(c->out, cap);
		if (!o) {
			c->bad = true; return;
		}
		c->out = o;
		c->cap = cap;
	}
	c->out[c->n++] = b;
}

static void shift_low(bust_mdc *c)
{
	if ((u32)c->low < 0xff000000u || (c->low >> 32) != 0) {
		u8 const carry = (u8)(c->low >> 32);
		u8 b = c->cache;
		do {
			out_byte(c, (u8)(b + carry));
			b = 0xff;
		} while (--c->pending);
		c->cache = (u8)(c->low >> 24);
	}
	c->pending++;
	c->low = (c->low & 0x00ffffffu) << 8;
}

static u8 in_byte(bust_mdc *c) { return c->in < c->end ? *c->in++ : 0; }

/* A decision under the probability *p: `bit` when encoding; the stream's when decoding. */
static int rc_bit(bust_mdc *c, u16 *const p, int bit)
{
	u32 const bound = (c->range >> 12) * *p;
	if (c->decoding) {
		bit = c->code >= bound;
	}
	if (!bit) {
		c->range = bound;
		*p = (u16)(*p + ((4096 - *p) >> 5));
	} else {
		if (c->decoding) {
			c->code -= bound;
		} else {
			c->low += bound;
		}
		c->range -= bound;
		*p = (u16)(*p - (*p >> 5));
	}
	while (c->range < (1u << 24)) {
		c->range <<= 8;
		if (c->decoding) {
			c->code = c->code << 8 | in_byte(c);
		} else {
			shift_low(c);
		}
	}
	return bit;
}

/* `n` bits as they are (n <= 16). */
static u32 rc_bits(bust_mdc *c, u32 const v, int n)
{
	u32 r = 0;
	for (int i = n - 1; i >= 0; i--) {
		c->range >>= 1;
		int bit;
		if (c->decoding) {
			bit = c->code >= c->range;
			if (bit) {
				c->code -= c->range;
			}
		} else {
			bit = (int)(v >> i & 1);
			if (bit) {
				c->low += c->range;
			}
		}
		r = r << 1 | (u32)bit;
		while (c->range < (1u << 24)) {
			c->range <<= 8;
			if (c->decoding) {
				c->code = c->code << 8 | in_byte(c);
			} else {
				shift_low(c);
			}
		}
	}
	return r;
}

/* A value from 0 up: `unary` decisions of "more than i", then the rest as an exponent (decisions) and its bits. -1
 * for a damaged stream's exponent. */
static int rc_size(bust_mdc *c, u16 *const m, int const unary, u16 *const more, int const v)
{
	for (int i = 0; i < unary; i++) {
		if (!rc_bit(c, &m[i], v > i)) {
			return i;
		}
	}
	int const r = v - unary + 1;
	int e = 0;
	if (!c->decoding) {
		while (r >> (e + 1)) {
			e++;
		}
	}
	int i = 0;
	while (rc_bit(c, &more[i < 11 ? i : 11], i < e)) {
		if (++i > 10) {
			return -1;
		}
	}
	return unary + (1 << i) + (int)rc_bits(c, (u32)r & ((1u << i) - 1), i) - 1;
}

/* ── the model ───────────────────────────────────────────────────────────────────────────────────────────────────── */

static int bucket(int const s) { return s == 0 ? 0 : s == 1 ? 1 : s == 2 ? 2 : s <= 4 ? 3 : s <= 8 ? 4 : 5; }
static int sign_of(int v) { return v > 0 ? 1 : v < 0 ? 2 : 0; }
static int mag_of(int v) { v = abs(v); return v > 2 ? 3 : v; }

/* One block, coded from b or decoded into it. L, A, AL: the blocks to the left, above and above left in its grid (a
 * blank one past the edge, has_l and has_a telling); P: the frame before's. comp: 0 Y, 1 Cr, 2 Cb. */
static bool block(bust_mdc *c, blk *const b, blk const *const L, blk const *const A, blk const *const AL, blk const *const P, int const comp, bool const has_l,
	bool const has_a)
{
	model *const m = &c->m;
	bool const dec = c->decoding, prev = c->have_prev;
	int const cc = comp != 0;
	b->same = 0;
	if (prev) {
		int const same = rc_bit(c, &m->same[cc][L->same + A->same][P->same], dec ? 0 : !memcmp(b->c, P->c, sizeof b->c));
		if (same) {
			*b = *P;
			b->same = 1;
			b->err_t = 0;
			return true;
		}
	}
	/* the DC */
	int spatial = 0, act = 99;
	if (has_l && has_a) {
		int const l = L->c[0], a = A->c[0], al = AL->c[0];
		int const hi = l > a ? l : a, lo = l < a ? l : a;
		spatial = al >= hi ? lo : al <= lo ? hi : l + a - al;
		act = abs(l - al) + abs(a - al);
	} else if (has_l) {
		spatial = L->c[0];
	} else if (has_a) {
		spatial = A->c[0];
	}
	int const ab = act == 0 ? 0 : act <= 2 ? 1 : act <= 6 ? 2 : act <= 16 ? 3 : act <= 40 ? 4 : 5;
	int const through = prev ? P->c[0] + spatial - P->spatial : 0;
	int const t = prev && L->err_t + A->err_t < L->err_s + A->err_s;
	int const base = t ? through : spatial;
	int d = dec ? 0 : b->c[0] - base;
	if (rc_bit(c, &m->dc_zero[comp][ab > 2 ? 2 : ab][t], d != 0)) {
		int const neg = rc_bit(c, &m->dc_sign[comp], d < 0);
		int const size = rc_size(c, m->dc_size[comp][ab][t], 20, m->dc_more[comp], abs(d) - 1);
		if (size < 0) {
			return false;
		}
		d = neg ? -(size + 1) : size + 1;
	} else {
		d = 0;
	}
	if (dec) {
		if (base + d < -512 || base + d > 511) {
			return false;
		}
		memset(b->c, 0, sizeof b->c);
		b->c[0] = (s16)(base + d);
		b->last = 0;
	}
	b->spatial = (s16)spatial;
	b->err_s = (s16)abs(b->c[0] - spatial);
	b->err_t = (s16)(prev ? abs(b->c[0] - through) : 99);
	/* the AC coefficients */
	int k = 1, n = 0;
	while (k <= 63) {
		int const around = (L->last >= k) + (A->last >= k);
		if (rc_bit(c, &m->end[cc][k][around][prev ? (P->last >= k ? 2 : 1) : 0], dec ? 0 : b->last < k)) {
			break;
		}
		int const nb = n == 0 ? 0 : n < 4 ? 1 : 2;
		for (; k < 63; k++) {   /* the 63rd is not asked: the block did not end */
			if (rc_bit(c, &m->zero[cc][k][bucket(abs(L->c[k]) + abs(A->c[k]))][prev ? 1 + mag_of(P->c[k]) : 0][nb],
				dec ? 0 : b->c[k] != 0)) {
				break;
			}
		}
		int const v = dec ? 0 : b->c[k];
		int const neg = rc_bit(c, &m->sign[cc][k][sign_of(L->c[k])][sign_of(A->c[k])][prev ? sign_of(P->c[k]) : 0], v < 0);
		int const size = rc_size(c, m->size[cc][k][bucket(abs(L->c[k]) + abs(A->c[k]))][prev ? 1 + mag_of(P->c[k]) : 0], 14,
			m->more[cc], abs(v) - 1);
		if (size < 0 || size + 1 > (neg ? 512 : 511)) {
			return false;
		}
		if (dec) {
			b->c[k] = (s16)(neg ? -(size + 1) : size + 1);
			b->last = (u8)k;
		}
		k++;
		n++;
	}
	return true;
}

/* ── a frame's bits ──────────────────────────────────────────────────────────────────────────────────────────────── */

/* 16-bit little-endian words, bits from the top of each. */
typedef struct { u8 const *d; size_t bits, pos; } reader;

static u32 peek16(reader const *r)
{
	size_t const w = (r->pos >> 4) * 2, total = r->bits / 8;
	u32 win = 0;
	for (int i = 0; i < 2; i++) {
		size_t const o = w + (size_t)i * 2;
		win = win << 16 | (o + 2 <= total ? (u32)rd16(r->d + o) : 0);
	}
	return (win << (r->pos & 15)) >> 16 & 0xffff;
}

static u32 take(reader *r, int const n)
{
	u32 const v = peek16(r) >> (16 - n);
	r->pos += (size_t)n;
	return v;
}

typedef struct { u8 *d; size_t bits, pos; u64 acc; bool over; } writer;

/* n <= 16 bits. `acc` holds the bits since the last whole word in its low end. */
static void put(writer *w, u32 const v, int const n)
{
	if (w->pos + (size_t)n > w->bits) {
		w->over = true; return;
	}
	int have = (int)(w->pos & 15) + n;
	w->acc = w->acc << n | (v & ((1u << n) - 1));
	w->pos += (size_t)n;
	if (have >= 16) {
		have -= 16;
		wr16(w->d + (w->pos >> 4) * 2 - 2, (u16)(w->acc >> have));
	}
}

/* The last word, when the bits ended inside it. */
static void put_end(writer *w)
{
	int const part = (int)(w->pos & 15);
	if (part && !w->over) {
		wr16(w->d + (w->pos >> 4) * 2, (u16)(w->acc << (16 - part)));
	}
}

/* The frame's blocks in the stream's order: macroblocks down each column, then the next column; in each Cr, Cb and
 * the four Y. `i` counts them; the block and its neighbours in grid g. */
typedef struct { blk *b; blk const *l, *a, *al, *p; int comp; bool has_l, has_a; } place;

static blk const blank;

static place place_of(bust_mdc const *c, int i)
{
	int const mb = i / 6, sub = i % 6, mx = mb / c->mh, my = mb % c->mh;
	int const yw = c->mw * 2, ys = yw * c->mh * 2;
	int w, x, y, base;
	place p;
	if (sub < 2) {
		w = c->mw; x = mx; y = my; base = ys + sub * c->mw * c->mh; p.comp = 1 + sub;
	} else {
		w = yw; x = mx * 2 + ((sub - 2) & 1); y = my * 2 + ((sub - 2) >> 1); base = 0; p.comp = 0;
	}
	int const o = base + y * w + x;
	p.b = &c->cur[o];
	p.p = &c->prev[o];
	p.has_l = x > 0;
	p.has_a = y > 0;
	p.l = p.has_l ? &c->cur[o - 1] : &blank;
	p.a = p.has_a ? &c->cur[o - w] : &blank;
	p.al = p.has_l && p.has_a ? &c->cur[o - w - 1] : &blank;
	return p;
}

/* The grids for a picture: new ones, and no frame before, when its size is another. `old` takes the coder's grids as
 * they were, for grids_back when the frame is then refused, or grids_keep. */
typedef struct { blk *cur, *prev; int mw, mh; bool have_prev, changed; } grid_state;

static bool grids(bust_mdc *c, int const width, int const height, grid_state *const old)
{
	old->changed = false;
	if (width < 1 || height < 1 || width > 4096 || height > 4096) {
		return false;
	}
	int const mw = (width + 15) / 16, mh = (height + 15) / 16;
	if (mw == c->mw && mh == c->mh) {
		return true;
	}
	blk *const cur = bust_calloc((size_t)mw * mh * 6, sizeof(blk));
	blk *const prev = bust_calloc((size_t)mw * mh * 6, sizeof(blk));
	if (!cur || !prev) {
		bust_free(cur); bust_free(prev); return false;
	}
	*old = (grid_state){ c->cur, c->prev, c->mw, c->mh, c->have_prev, true };
	c->cur = cur;
	c->prev = prev;
	c->mw = mw;
	c->mh = mh;
	c->have_prev = false;
	return true;
}

static void grids_back(bust_mdc *c, grid_state const *const old)
{
	if (!old->changed) {
		return;
	}
	bust_free(c->cur);
	bust_free(c->prev);
	c->cur = old->cur;
	c->prev = old->prev;
	c->mw = old->mw;
	c->mh = old->mh;
	c->have_prev = old->have_prev;
}

static void grids_keep(grid_state const *const old)
{
	if (!old->changed) {
		return;
	}
	bust_free(old->cur);
	bust_free(old->prev);
}

/* The blocks' codes written as the shortest stream for them. */
static void write_blocks(bust_mdc const *c, writer *w)
{
	int const blocks = c->mw * c->mh * 6;
	for (int i = 0; i < blocks; i++) {
		blk const *const b = place_of(c, i).b;
		put(w, (u32)b->c[0] & 1023, 10);
		int at = 0;
		for (int k = 1; k <= b->last; k++) {
			int const v = b->c[k];
			if (!v) {
				continue;
			}
			int const run = k - at - 1;
			u32 code;
			int const len = bust_mdec_ac_code(run, abs(v), &code);
			if (len) {
				put(w, code, len); put(w, v < 0, 1);
			} else {
				put(w, 1, 6); put(w, (u32)run, 6); put(w, (u32)v & 1023, 10);
			}
			at = k;
		}
		put(w, 2, 2);
	}
}

/* The frame's codes into the current grid. False for a stream that is not version 2's or does not hold the blocks. */
static bool read_blocks(bust_mdc const *c, reader *r)
{
	int const blocks = c->mw * c->mh * 6;
	for (int i = 0; i < blocks; i++) {
		blk *const b = place_of(c, i).b;
		memset(b, 0, sizeof *b);
		int dc = (int)take(r, 10);
		if (dc >= 512) {
			dc -= 1024;
		}
		b->c[0] = (s16)dc;
		int k = 0;
		for (;;) {
			if (r->pos > r->bits) {
				return false;
			}
			u32 const next = peek16(r);
			if (next >> 14 == 2) {
				r->pos += 2; break;
			}
			int run, level;
			if (next >> 10 == 1) {
				r->pos += 6;
				run = (int)take(r, 6);
				level = (int)take(r, 10);
				if (level >= 512) {
					level -= 1024;
				}
			} else {
				int const len = bust_mdec_ac_read(next, &run, &level);
				if (!len) {
					return false;
				}
				r->pos += (size_t)len;
				if (take(r, 1)) {
					level = -level;
				}
			}
			k += run + 1;
			if (k > 63 || level == 0) {
				return false;
			}
			b->c[k] = (s16)level;
			b->last = (u8)k;
		}
	}
	return r->pos <= r->bits;
}

/* ── the frames ──────────────────────────────────────────────────────────────────────────────────────────────────── */

bust_mdc *bust_mdc_new(void)
{
	bust_mdc *c = bust_calloc(1, sizeof *c);
	if (!c) {
		return NULL;
	}
	u16 *const p = (u16 *)&c->m;
	for (size_t i = 0; i < sizeof(model) / sizeof(u16); i++) {
		p[i] = 2048;
	}
	c->range = 0xffffffffu;
	c->pending = 1;
	return c;
}

void bust_mdc_free(bust_mdc *c)
{
	if (!c) {
		return;
	}
	bust_free(c->cur);
	bust_free(c->prev);
	bust_free(c->out);
	bust_free(c);
}

/* A frame's blocks through the coder, then what follows them: one decision (the end code and zeros), or the bits. */
static bool frame_code(bust_mdc *c, u32 *head, u32 *qscale, bool *plain_end, reader *const rest)
{
	*head = rc_bits(c, *head, 16);
	*qscale = rc_bits(c, *qscale, 16);
	int const blocks = c->mw * c->mh * 6;
	for (int i = 0; i < blocks; i++) {
		place const p = place_of(c, i);
		if (!block(c, p.b, p.l, p.a, p.al, p.p, p.comp, p.has_l, p.has_a)) {
			return false;
		}
	}
	u16 pr = 2048;
	*plain_end = rc_bit(c, &pr, !*plain_end) == 0;
	if (!*plain_end && rest) {
		while (rest->pos < rest->bits) {
			rc_bits(c, take(rest, 1), 1);
		}
	}
	return true;
}

static void frame_done(bust_mdc *c)
{
	blk *t = c->cur;
	c->cur = c->prev;
	c->prev = t;
	c->have_prev = true;
}

bool bust_mdc_encode_frame(bust_mdc *c, u8 const *const frame, size_t const size, int const width, int const height)
{
	if (!c || c->decoding || c->bad || size < 8 || (size & 1) || size > (1u << 24)) {
		return false;
	}
	if (rd16(frame + 2) != 0x3800 || rd16(frame + 6) != 2) {
		return false;
	}
	grid_state old;
	if (!grids(c, width, height, &old)) {
		return false;
	}
	reader r = { frame + 8, (size - 8) * 8, 0 };
	if (!read_blocks(c, &r)) {
		grids_back(c, &old); return false;
	}
	/* what follows the blocks: the end code, then zeros? */
	reader t = r;
	bool plain_end = t.bits - t.pos >= 10 && take(&t, 10) == 0x1ff;
	while (plain_end && t.pos < t.bits) {
		if (take(&t, 1)) {
			plain_end = false;
		}
	}
	/* the shortest stream for these blocks must be the frame's own */
	u8 *const again = bust_calloc(1, size);
	if (!again) {
		grids_back(c, &old); return false;
	}
	writer w = { again, (size - 8) * 8, 0, 0, false };
	write_blocks(c, &w);
	put_end(&w);
	size_t const whole = (r.pos >> 4) * 2, part = r.pos & 15;
	bool ok = !w.over && w.pos == r.pos && !memcmp(again, frame + 8, whole);
	if (ok && part) {
		u32 const mask = 0xffff0000u >> part & 0xffff;
		ok = !((rd16(again + whole) ^ rd16(frame + 8 + whole)) & mask);
	}
	bust_free(again);
	if (!ok) {
		grids_back(c, &old); return false;
	}
	grids_keep(&old);
	u32 head = rd16(frame), qscale = rd16(frame + 4);
	frame_code(c, &head, &qscale, &plain_end, &r);
	frame_done(c);
	return !c->bad;
}

u8 *bust_mdc_encode_part(bust_mdc *c, size_t *const size)
{
	if (!c || c->decoding) {
		return NULL;
	}
	for (int i = 0; i < 5; i++) {
		shift_low(c);
	}
	if (c->bad) {
		return NULL;
	}
	u8 *const o = c->out;
	*size = c->n;
	c->out = NULL;
	c->n = c->cap = 0;
	/* the range coder starts over; the model and the frame before stay */
	c->range = 0xffffffffu;
	c->low = 0;
	c->cache = 0;
	c->pending = 1;
	return o ? o : bust_alloc(1);
}

u8 *bust_mdc_encode_end(bust_mdc *c, size_t *const size)
{
	u8 *const o = bust_mdc_encode_part(c, size);
	if (o) {
		c->bad = true;
	}
	return o;
}

void bust_mdc_decode_begin(bust_mdc *c, u8 const *const data, size_t const size)
{
	c->decoding = true;
	c->in = data;
	c->end = data + size;
	c->range = 0xffffffffu;
	c->code = 0;
	in_byte(c);   /* the encoder's first byte is its empty cache */
	for (int i = 0; i < 4; i++) {
		c->code = c->code << 8 | in_byte(c);
	}
}

bool bust_mdc_decode_frame(bust_mdc *c, int const width, int const height, u8 *const out, size_t const size)
{
	if (!c || !c->decoding || c->bad || size < 8 || (size & 1) || size > (1u << 24)) {
		return false;
	}
	grid_state old;
	if (!grids(c, width, height, &old)) {
		return false;
	}
	grids_keep(&old);
	u32 head = 0, qscale = 0;
	bool plain_end = false;
	c->bad = true;   /* until the frame is whole */
	if (!frame_code(c, &head, &qscale, &plain_end, NULL)) {
		return false;
	}
	memset(out, 0, size);
	wr16(out, (u16)head);
	wr16(out + 2, 0x3800);
	wr16(out + 4, (u16)qscale);
	wr16(out + 6, 2);
	writer w = { out + 8, (size - 8) * 8, 0, 0, false };
	write_blocks(c, &w);
	if (plain_end) {
		put(&w, 0x1ff, 10);
	} else {
		while (w.pos < w.bits) {
			put(&w, rc_bits(c, 0, 1), 1);
		}
	}
	put_end(&w);
	if (w.over) {
		return false;
	}
	frame_done(c);
	c->bad = false;
	return true;
}
