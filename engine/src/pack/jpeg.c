/* jpeg.c — see jpeg.h. ITU T.81: Huffman decoding (F.2.2), progressive scans (G.1.2), the IDCT (A.3.3). */
#include "jpeg.h"

#include <math.h>
#include <string.h>

/* the zigzag index k's coefficient in natural (row-major) order */
static u8 const ZIG[64 + 16] = {
	0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5, 12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21, 28,
	35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63,
	/* a corrupt run past 63 lands here, harmlessly */
	63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63,
};

typedef struct {
	bool present;
	u8 bits[17];            /* codes of each length 1..16 */
	u8 val[256];
	s32 mincode[17], maxcode[18], valptr[17];
} huff;

typedef struct {
	int id, h, v, tq;
	int bw, bh;             /* blocks per row / column, padded to whole MCUs */
	int cw, ch;             /* the component's own blocks per row / column (a non-interleaved scan's) */
	s16 *coef;              /* bw x bh blocks of 64, natural order, quantised */
	int dc_pred;
	int td, ta;             /* the scan's tables */
} comp;

typedef struct {
	u8 const *p, *end;
	u32 buf;
	int nbits;
	bool marker;            /* a marker was met: zeros are fed from here */
	u16 qt[4][64];          /* zigzag order */
	huff dc[4], ac[4];
	comp c[4];
	int nc, width, height, hmax, vmax, mcux, mcuy;
	bool progressive;
	int restart;
	int eobrun;
} jdec;

static void build_huff(huff *const h)
{
	s32 code = 0, k = 0;
	for (int l = 1; l <= 16; l++) {
		h->valptr[l] = k;
		h->mincode[l] = code;
		code += h->bits[l];
		k += h->bits[l];
		h->maxcode[l] = h->bits[l] ? code - 1 : -1;
		code <<= 1;
	}
	h->maxcode[17] = 0x7fffffff;
}

static void fill(jdec *const j)
{
	while (j->nbits <= 24) {
		u32 b = 0;
		if (!j->marker && j->p < j->end) {
			b = *j->p;
			if (b == 0xff) {
				u8 const nx = j->p + 1 < j->end ? j->p[1] : 0;
				if (nx == 0) {
					j->p += 2;
				} else {
					j->marker = true; b = 0;
				}
			} else {
				j->p++;
			}
		}
		j->buf |= b << (24 - j->nbits);
		j->nbits += 8;
	}
}

static int bit1(jdec *const j)
{
	if (j->nbits < 1) {
		fill(j);
	}
	int const b = (int)(j->buf >> 31);
	j->buf <<= 1;
	j->nbits--;
	return b;
}

static int bits(jdec *const j, int const n)
{
	if (!n) {
		return 0;
	}
	if (j->nbits < n) {
		fill(j);
	}
	int v = (int)(j->buf >> (32 - n));
	j->buf <<= n;
	j->nbits -= n;
	return v;
}

static int extend(int v, int s) { return s && v < (1 << (s - 1)) ? v - (1 << s) + 1 : v; }

static int decode(jdec *const j, huff const *const h)
{
	s32 code = bit1(j);
	int l = 1;
	while (l <= 16 && code > h->maxcode[l]) {
		code = (code << 1) | bit1(j); l++;
	}
	if (l > 16) {
		return -1;
	}
	return h->val[(h->valptr[l] + code - h->mincode[l]) & 0xff];
}

/* one block of a scan into its coefficients */
static bool block(jdec *const j, comp *const c, s16 *const b, int ss, int const se, int const ah, int al)
{
	if (ss == 0) {   /* DC */
		if (!j->progressive || ah == 0) {
			int s = decode(j, &j->dc[c->td]);
			if (s < 0 || s > 16) {
				return false;
			}
			c->dc_pred += extend(bits(j, s), s);
			b[0] = (s16)(c->dc_pred * (1 << al));
		} else if (bit1(j)) {
			b[0] = (s16)(b[0] | (1 << al));
		}
		if (j->progressive) {
			return true;
		}
		ss = 1;   /* a baseline block goes on with its AC */
	}
	huff const *const ac = &j->ac[c->ta];
	if (!j->progressive) {
		for (int k = 1; k < 64;) {
			int const rs = decode(j, ac);
			if (rs < 0) {
				return false;
			}
			int r = rs >> 4, s = rs & 15;
			if (!s) {
				if (r != 15) {
					break;
				}
				k += 16; continue;
			}
			k += r;
			if (k > 63) {
				return false;
			}
			b[ZIG[k++]] = (s16)extend(bits(j, s), s);
		}
		return true;
	}
	if (ah == 0) {   /* AC first */
		if (j->eobrun) {
			j->eobrun--; return true;
		}
		for (int k = ss; k <= se;) {
			int const rs = decode(j, ac);
			if (rs < 0) {
				return false;
			}
			int r = rs >> 4, s = rs & 15;
			if (!s) {
				if (r < 15) {
					j->eobrun = (1 << r) - 1 + bits(j, r); break;
				}
				k += 16;
				continue;
			}
			k += r;
			if (k > 63) {
				return false;
			}
			b[ZIG[k++]] = (s16)(extend(bits(j, s), s) * (1 << al));
		}
		return true;
	}
	/* AC refinement */
	int const p1 = 1 << al;
	if (j->eobrun) {
		j->eobrun--;
		for (int k = ss; k <= se; k++) {
			s16 *const q = &b[ZIG[k]];
			if (*q && bit1(j) && !(*q & p1)) {
				*q = (s16)(*q > 0 ? *q + p1 : *q - p1);
			}
		}
		return true;
	}
	int k = ss;
	while (k <= se) {
		int const rs = decode(j, ac);
		if (rs < 0) {
			return false;
		}
		int r = rs >> 4, s = rs & 15, v = 0;
		if (!s) {
			if (r < 15) {
				j->eobrun = (1 << r) - 1 + bits(j, r); r = 64;
			}
		} else {
			v = bit1(j) ? p1 : -p1;
		}
		while (k <= se) {
			s16 *const q = &b[ZIG[k++]];
			if (*q) {
				if (bit1(j) && !(*q & p1)) {
					*q = (s16)(*q > 0 ? *q + p1 : *q - p1);
				}
			} else {
				if (r == 0) {
					*q = (s16)v; break;
				}
				r--;
			}
		}
	}
	return true;
}

/* the restart marker after an interval: the bits dropped, RSTn consumed, the predictions reset */
static void restart(jdec *const j)
{
	j->buf = 0;
	j->nbits = 0;
	j->marker = false;
	while (j->p + 1 < j->end && !(j->p[0] == 0xff && j->p[1] >= 0xd0 && j->p[1] <= 0xd7)) {
		j->p++;
	}
	if (j->p + 1 < j->end) {
		j->p += 2;
	}
	for (int i = 0; i < j->nc; i++) {
		j->c[i].dc_pred = 0;
	}
	j->eobrun = 0;
}

static bool scan(jdec *const j, comp **const sc, int const ns, int ss, int const se, int const ah, int al)
{
	j->buf = 0;
	j->nbits = 0;
	j->marker = false;
	j->eobrun = 0;
	for (int i = 0; i < j->nc; i++) {
		j->c[i].dc_pred = 0;
	}
	int count = 0;
	if (ns == 1) {   /* non-interleaved: the component's own blocks */
		comp *const c = sc[0];
		for (int by = 0; by < c->ch; by++) {
			for (int bx = 0; bx < c->cw; bx++) {
				if (j->restart && count && count % j->restart == 0) {
					restart(j);
				}
				if (!block(j, c, c->coef + 64 * ((size_t)by * c->bw + bx), ss, se, ah, al)) {
					return false;
				}
				count++;
			}
		}
		return true;
	}
	for (int my = 0; my < j->mcuy; my++) {
		for (int mx = 0; mx < j->mcux; mx++) {
			if (j->restart && count && count % j->restart == 0) {
				restart(j);
			}
			for (int i = 0; i < ns; i++) {
				comp *const c = sc[i];
				for (int y = 0; y < c->v; y++) {
					for (int x = 0; x < c->h; x++) {
						size_t const bi = (size_t)(my * c->v + y) * c->bw + (size_t)(mx * c->h + x);
						if (!block(j, c, c->coef + 64 * bi, ss, se, ah, al)) {
							return false;
						}
					}
				}
			}
			count++;
		}
	}
	return true;
}

static void idct(s16 const *const in, u16 const *const q, u8 *const out, int const stride)
{
	static f32 C[8][8];
	static bool made;
	if (!made) {
		for (int u = 0; u < 8; u++) {
			for (int x = 0; x < 8; x++) {
				C[u][x] = (u ? 0.5f : 0.35355339f) * cosf((2.0f * (f32)x + 1.0f) * (f32)u * 3.14159265f / 16.0f);
			}
		}
		made = true;
	}
	f32 F[64], t[64];
	for (int k = 0; k < 64; k++) {
		F[ZIG[k]] = (f32)in[ZIG[k]] * q[k];
	}
	for (int v = 0; v < 8; v++) {   /* rows: along u */
		for (int x = 0; x < 8; x++) {
			f32 s = 0;
			for (int u = 0; u < 8; u++) {
				s += C[u][x] * F[v * 8 + u];
			}
			t[v * 8 + x] = s;
		}
	}
	for (int x = 0; x < 8; x++) {
		for (int y = 0; y < 8; y++) {
			f32 s = 0;
			for (int v = 0; v < 8; v++) {
				s += C[v][y] * t[v * 8 + x];
			}
			s = s + 128.5f;
			out[y * stride + x] = (u8)(s < 0 ? 0 : s > 255 ? 255 : (int)s);
		}
	}
}


bool bust_jpeg_decode(u8 const *const data, size_t const n, bust_image *const out)
{
	memset(out, 0, sizeof *out);
	if (n < 4 || data[0] != 0xff || data[1] != 0xd8) {
		return false;
	}
	jdec jj;
	jdec *const j = &jj;
	memset(j, 0, sizeof *j);
	u8 const *p = data + 2, *const end = data + n;
	bool ok = true, frame = false, done = false;
	while (ok && !done && p + 4 <= end) {
		if (p[0] != 0xff) {
			p++; continue;
		}   /* past an entropy-coded segment's end */
		u8 const m = p[1];
		if (m == 0xff) {
			p++; continue;
		}
		if (m == 0xd9) {
			break;
		}
		if (m == 0x00 || (m >= 0xd0 && m <= 0xd7)) {
			p += 2; continue;
		}
		size_t const len = be16(p + 2);
		u8 const *s = p + 4, *const se = p + 2 + len;
		if (len < 2 || se > end) {
			ok = false; break;
		}
		switch (m) {
		case 0xdb:   /* DQT */
			while (s < se) {
				int const pq = s[0] >> 4, tq = s[0] & 15;
				if (tq > 3 || s + 1 + 64 * (pq + 1) > se) {
					ok = false; break;
				}
				for (int k = 0; k < 64; k++) {
					j->qt[tq][k] = pq ? be16(s + 1 + 2 * k) : s[1 + k];
				}
				s += 1 + 64 * (pq + 1);
			}
			break;
		case 0xc4:   /* DHT */
			while (s + 17 <= se) {
				int tc = s[0] >> 4, th = s[0] & 15, total = 0;
				if (tc > 1 || th > 3) {
					ok = false; break;
				}
				huff *const h = tc ? &j->ac[th] : &j->dc[th];
				for (int l = 1; l <= 16; l++) {
					total += (h->bits[l] = s[l]);
				}
				if (total > 256 || s + 17 + total > se) {
					ok = false; break;
				}
				memcpy(h->val, s + 17, (size_t)total);
				h->present = true;
				build_huff(h);
				s += 17 + total;
			}
			break;
		case 0xdd:   /* DRI */
			j->restart = be16(s);
			break;
		case 0xc0: case 0xc1: case 0xc2: {   /* SOF */
			if (frame || s[0] != 8) {
				ok = false; break;
			}
			frame = true;
			j->progressive = m == 0xc2;
			j->height = be16(s + 1);
			j->width = be16(s + 3);
			j->nc = s[5];
			if (!j->width || !j->height || (j->nc != 1 && j->nc != 3) || s + 6 + 3 * j->nc > se) {
				ok = false; break;
			}
			j->hmax = j->vmax = 1;
			for (int i = 0; i < j->nc; i++) {
				comp *const c = &j->c[i];
				c->id = s[6 + 3 * i];
				c->h = s[7 + 3 * i] >> 4;
				c->v = s[7 + 3 * i] & 15;
				c->tq = s[8 + 3 * i] & 3;
				if (c->h < 1 || c->h > 4 || c->v < 1 || c->v > 4) {
					ok = false; break;
				}
				if (c->h > j->hmax) {
					j->hmax = c->h;
				}
				if (c->v > j->vmax) {
					j->vmax = c->v;
				}
			}
			if (!ok) {
				break;
			}
			if (j->nc == 1) {
				j->c[0].h = j->c[0].v = j->hmax = j->vmax = 1;   /* one component is never interleaved */
			}
			j->mcux = (j->width + 8 * j->hmax - 1) / (8 * j->hmax);
			j->mcuy = (j->height + 8 * j->vmax - 1) / (8 * j->vmax);
			for (int i = 0; i < j->nc; i++) {
				comp *const c = &j->c[i];
				c->bw = j->mcux * c->h;
				c->bh = j->mcuy * c->v;
				c->cw = ((j->width * c->h + j->hmax - 1) / j->hmax + 7) / 8;
				c->ch = ((j->height * c->v + j->vmax - 1) / j->vmax + 7) / 8;
				c->coef = bust_calloc((size_t)c->bw * c->bh * 64, sizeof *c->coef);
				if (!c->coef) {
					ok = false; break;
				}
			}
			break;
		}
		case 0xc3: case 0xc5: case 0xc6: case 0xc7: case 0xc9: case 0xca: case 0xcb: case 0xcd: case 0xce: case 0xcf:
			ok = false;   /* lossless, hierarchical, arithmetic */
			break;
		case 0xda: {   /* SOS, then its entropy-coded data */
			if (!frame) {
				ok = false; break;
			}
			int const ns = s[0];
			comp *sc[4];
			if (ns < 1 || ns > 4 || s + 1 + 2 * ns + 3 > se) {
				ok = false; break;
			}
			for (int i = 0; i < ns; i++) {
				if (!ok) {
					break;
				}
				sc[i] = NULL;
				for (int k = 0; k < j->nc; k++) {
					if (j->c[k].id == s[1 + 2 * i]) {
						sc[i] = &j->c[k];
					}
				}
				if (!sc[i]) {
					ok = false; break;
				}
				sc[i]->td = s[2 + 2 * i] >> 4 & 3;
				sc[i]->ta = s[2 + 2 * i] & 3;
			}
			if (!ok) {
				break;
			}
			u8 const *const q = s + 1 + 2 * ns;
			int ss = q[0], sse = q[1], ah = q[2] >> 4, al = q[2] & 15;
			if (!j->progressive) {
				ss = 0; sse = 63; ah = al = 0;
			}
			if (ss > 63 || sse > 63 || ss > sse || (ss > 0 && ns != 1)) {
				ok = false; break;
			}
			j->p = se;
			j->end = end;
			ok = scan(j, sc, ns, ss, sse, ah, al);
			/* on to the next marker (past the bytes the bit reader had in hand) */
			p = j->p;
			while (p + 1 < end && !(p[0] == 0xff && p[1] != 0 && !(p[1] >= 0xd0 && p[1] <= 0xd7))) {
				p++;
			}
			continue;
		}
		default:
			break;   /* APPn, COM, ... */
		}
		p = se;
	}
	if (ok && frame) {
		/* the components' planes, then each pixel from its blocks (nearest sample of a subsampled component) */
		u8 *plane[4] = { NULL, NULL, NULL, NULL };
		for (int i = 0; i < j->nc && ok; i++) {
			comp const *const c = &j->c[i];
			int const pw = c->bw * 8;
			plane[i] = bust_alloc((size_t)pw * c->bh * 8);
			if (!plane[i]) {
				ok = false; break;
			}
			for (int by = 0; by < c->bh; by++) {
				for (int bx = 0; bx < c->bw; bx++) {
					idct(c->coef + 64 * ((size_t)by * c->bw + bx), j->qt[c->tq], plane[i] + (size_t)by * 8 * pw + bx * 8, pw);
				}
			}
		}
		if (ok) {
			out->width = (u32)j->width;
			out->height = (u32)j->height;
			out->channels = j->nc == 1 ? 1 : 3;
			out->pixels = bust_alloc((size_t)j->width * j->height * out->channels);
			ok = out->pixels != NULL;
		}
		/* a component at half the width (and height) is smoothed up as libjpeg's "fancy" upsampling does (jdsample.c
		 * h2v1 / h2v2: each output sample 3/4 its own input sample, 1/4 the nearer neighbour's, the edges repeated);
		 * other factors nearest */
		int pstride[4];
		for (int i = 0; i < j->nc; i++) {
			pstride[i] = j->c[i].bw * 8;
		}
		for (int i = 0; i < j->nc && ok; i++) {
			comp *const c = &j->c[i];
			int const fx = j->hmax / c->h, fy = j->vmax / c->v;
			if (fx != 2 || (fy != 1 && fy != 2) || j->hmax % c->h || j->vmax % c->v) {
				continue;
			}
			int const iw = (j->width * c->h + j->hmax - 1) / j->hmax, ih = (j->height * c->v + j->vmax - 1) / j->vmax;
			int const ow = 2 * iw, oh = fy * ih, ps = pstride[i];
			u8 *const up = bust_alloc((size_t)ow * oh);
			if (!up) {
				ok = false; break;
			}
			for (int r = 0; r < oh; r++) {
				u8 const *const in0 = plane[i] + (size_t)(r / fy) * ps;
				u8 const *in1 = in0;   /* the nearer neighbouring row (h2v2), clamped */
				if (fy == 2) {
					int nr = (r & 1) ? r / 2 + 1 : r / 2 - 1;
					if (nr < 0) {
						nr = 0;
					}
					if (nr > ih - 1) {
						nr = ih - 1;
					}
					in1 = plane[i] + (size_t)nr * ps;
				}
				u8 *const o = up + (size_t)r * ow;
				if (fy == 1) {
					if (iw == 1) {
						o[0] = o[1] = in0[0]; continue;
					}
					o[0] = in0[0];
					o[1] = (u8)((in0[0] * 3 + in0[1] + 2) >> 2);
					for (int x = 1; x < iw - 1; x++) {
						int const v3 = in0[x] * 3;
						o[2 * x] = (u8)((v3 + in0[x - 1] + 1) >> 2);
						o[2 * x + 1] = (u8)((v3 + in0[x + 1] + 2) >> 2);
					}
					o[2 * iw - 2] = (u8)((in0[iw - 1] * 3 + in0[iw - 2] + 1) >> 2);
					o[2 * iw - 1] = in0[iw - 1];
				} else {
					int this_ = in0[0] * 3 + in1[0];
					if (iw == 1) {
						o[0] = (u8)((this_ * 4 + 8) >> 4); o[1] = (u8)((this_ * 4 + 7) >> 4); continue;
					}
					int next = in0[1] * 3 + in1[1], last;
					o[0] = (u8)((this_ * 4 + 8) >> 4);
					o[1] = (u8)((this_ * 3 + next + 7) >> 4);
					last = this_; this_ = next;
					for (int x = 1; x < iw - 1; x++) {
						next = in0[x + 1] * 3 + in1[x + 1];
						o[2 * x] = (u8)((this_ * 3 + last + 8) >> 4);
						o[2 * x + 1] = (u8)((this_ * 3 + next + 7) >> 4);
						last = this_; this_ = next;
					}
					o[2 * iw - 2] = (u8)((this_ * 3 + last + 8) >> 4);
					o[2 * iw - 1] = (u8)((this_ * 4 + 7) >> 4);
				}
			}
			bust_free(plane[i]);
			plane[i] = up;
			pstride[i] = ow;
			c->h = j->hmax;   /* now full size */
			c->v = j->vmax;
		}
		for (int y = 0; ok && y < j->height; y++) {
			for (int x = 0; x < j->width; x++) {
				u8 v[3];
				for (int i = 0; i < j->nc; i++) {
					comp const *const c = &j->c[i];
					int const sx = x * c->h / j->hmax, sy = y * c->v / j->vmax;
					v[i] = plane[i][(size_t)sy * pstride[i] + sx];
				}
				u8 *const o = out->pixels + ((size_t)y * j->width + x) * out->channels;
				if (j->nc == 1) {
					o[0] = v[0]; continue;
				}
				f32 const Y = v[0], cb = (f32)v[1] - 128.0f, cr = (f32)v[2] - 128.0f;
				f32 const rgb[3] = { Y + 1.402f * cr, Y - 0.344136f * cb - 0.714136f * cr, Y + 1.772f * cb };
				for (int k = 0; k < 3; k++) {
					o[k] = (u8)(rgb[k] < 0 ? 0 : rgb[k] > 255 ? 255 : (int)(rgb[k] + 0.5f));
				}
			}
		}
		for (int i = 0; i < 4; i++) {
			bust_free(plane[i]);
		}
	}
	for (int i = 0; i < 4; i++) {
		bust_free(j->c[i].coef);
	}
	if ((!ok || !frame) && out->pixels) {
		bust_free(out->pixels); out->pixels = NULL;
	}
	return ok && frame;
}

bool bust_image_decode(u8 const *const data, size_t const n, bust_image *const out)
{
	if (n >= 2 && data[0] == 0xff && data[1] == 0xd8) {
		return bust_jpeg_decode(data, n, out);
	}
	return bust_png_decode(data, n, out);
}
