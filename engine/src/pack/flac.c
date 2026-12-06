/* flac.c — see flac.h. */
#include "flac.h"

#include <stdlib.h>
#include <string.h>

enum { BLOCK = 4096 };
/* The decoder's limits: the frames reserved from the header's count at most (16 M, over six minutes at 44.1 kHz), and the
 * frames a stream may decode to (1 G, hours of sound). */
enum { FLAC_RESERVE_MAX = 1 << 24, FLAC_FRAMES_MAX = 1 << 30 };

/* ── CRCs ──────────────────────────────────────────────────────────────────── */

static u8 crc8_byte(u8 crc, u8 b)
{
	crc ^= b;
	for (int i = 0; i < 8; i++) {
		crc = (crc & 0x80) ? (u8)((crc << 1) ^ 0x07) : (u8)(crc << 1);
	}
	return crc;
}

static u16 crc16_update(u16 crc, u8 const *p, size_t const n)
{
	for (size_t i = 0; i < n; i++) {
		crc ^= (u16)((u16)p[i] << 8);
		for (int k = 0; k < 8; k++) {
			crc = (crc & 0x8000) ? (u16)((crc << 1) ^ 0x8005) : (u16)(crc << 1);
		}
	}
	return crc;
}

/* ── the decoder ───────────────────────────────────────────────────────────── */

typedef struct {
	u8 const *d;
	size_t n, pos;   /* pos in bits */
	bool fail;
} br;

static u32 rbits(br *b, int const n)
{
	u32 v = 0;
	for (int i = 0; i < n; i++) {
		size_t const byte = b->pos >> 3;
		if (byte >= b->n) {
			b->fail = true; return 0;
		}
		v = (v << 1) | ((b->d[byte] >> (7 - (b->pos & 7))) & 1);
		b->pos++;
	}
	return v;
}

static s32 rsigned(br *b, int const n)
{
	u32 const v = rbits(b, n);
	if (n < 32 && (v & (1u << (n - 1)))) {
		return (s32)(v | (~0u << n));
	}
	return (s32)v;
}

static bool read_residual(br *b, int order, int blocksize, s32 *res)
{
	int const method = (int)rbits(b, 2);
	if (method > 1) {
		return false;
	}
	int const porder = (int)rbits(b, 4);
	int const parts = 1 << porder;
	int const psize = blocksize >> porder;
	if (psize < order) {
		return false;
	}
	int idx = 0;
	for (int p = 0; p < parts; p++) {
		int const count = p == 0 ? psize - order : psize;
		int const k = (int)rbits(b, method ? 5 : 4);
		int const escape = method ? 31 : 15;
		if (k == escape) {
			int bits = (int)rbits(b, 5);
			for (int i = 0; i < count; i++) {
				res[idx++] = bits ? rsigned(b, bits) : 0;
			}
		} else {
			for (int i = 0; i < count; i++) {
				u32 q = 0;
				while (rbits(b, 1) == 0) {
					if (b->fail) {
						return false;
					}
					q++;
					if (q > (1u << 24)) {
						return false;
					}
				}
				u32 const r = k ? rbits(b, k) : 0;
				u32 const u = (q << k) | r;
				res[idx++] = (s32)((u >> 1) ^ (u32)-(s32)(u & 1));
			}
		}
		if (b->fail) {
			return false;
		}
	}
	return true;
}

static bool read_subframe(br *b, int blocksize, int bps, s32 *const out)
{
	if (rbits(b, 1) != 0) {
		return false;
	}
	int const type = (int)rbits(b, 6);
	int wasted = 0;
	if (rbits(b, 1)) {
		wasted = 1;
		while (rbits(b, 1) == 0) {
			if (b->fail) {
				return false;
			}
			wasted++;
		}
	}
	bps -= wasted;
	if (bps <= 0 || b->fail) {
		return false;
	}
	if (type == 0) {
		s32 const v = rsigned(b, bps);
		for (int i = 0; i < blocksize; i++) {
			out[i] = v;
		}
	} else if (type == 1) {
		for (int i = 0; i < blocksize; i++) {
			out[i] = rsigned(b, bps);
		}
	} else if (type >= 8 && type <= 12) {
		int const order = type - 8;
		if (order > blocksize) {
			return false;
		}
		for (int i = 0; i < order; i++) {
			out[i] = rsigned(b, bps);
		}
		s32 *const res = bust_alloc((size_t)blocksize * sizeof(s32));
		if (!res) {
			return false;
		}
		bool ok = read_residual(b, order, blocksize, res);
		for (int i = order; ok && i < blocksize; i++) {
			s64 p = 0;
			switch (order) {
			case 0: p = 0; break;
			case 1: p = out[i - 1]; break;
			case 2: p = 2LL * out[i - 1] - out[i - 2]; break;
			case 3: p = 3LL * out[i - 1] - 3LL * out[i - 2] + out[i - 3]; break;
			case 4: p = 4LL * out[i - 1] - 6LL * out[i - 2] + 4LL * out[i - 3] - out[i - 4]; break;
			}
			out[i] = (s32)(p + res[i - order]);
		}
		bust_free(res);
		if (!ok) {
			return false;
		}
	} else if (type >= 32) {
		int const order = type - 31;
		if (order > blocksize) {
			return false;
		}
		for (int i = 0; i < order; i++) {
			out[i] = rsigned(b, bps);
		}
		int const precision = (int)rbits(b, 4) + 1;
		int const shift = rsigned(b, 5);
		if (precision > 15 || shift < 0) {
			return false;
		}
		s32 coef[32];
		for (int i = 0; i < order; i++) {
			coef[i] = rsigned(b, precision);
		}
		s32 *const res = bust_alloc((size_t)blocksize * sizeof(s32));
		if (!res) {
			return false;
		}
		bool ok = read_residual(b, order, blocksize, res);
		for (int i = order; ok && i < blocksize; i++) {
			s64 sum = 0;
			for (int j = 0; j < order; j++) {
				sum += (s64)coef[j] * out[i - 1 - j];
			}
			out[i] = (s32)((sum >> shift) + res[i - order]);
		}
		bust_free(res);
		if (!ok) {
			return false;
		}
	} else {
		return false;
	}
	if (wasted) {
		for (int i = 0; i < blocksize; i++) {
			out[i] = (s32)((u32)out[i] << wasted);
		}
	}
	return !b->fail;
}

bool bust_flac_decode(u8 const *const data, size_t const n, bust_flac_audio *const out)
{
	memset(out, 0, sizeof(*out));
	if (n < 42 || memcmp(data, "fLaC", 4) != 0) {
		return false;
	}
	size_t pos = 4;
	u32 rate = 0, total = 0;
	int channels = 0, bps = 0;
	bool last = false, have_info = false;
	while (!last) {
		if (pos + 4 > n) {
			return false;
		}
		last = (data[pos] & 0x80) != 0;
		int const type = data[pos] & 0x7f;
		u32 const len = ((u32)data[pos + 1] << 16) | ((u32)data[pos + 2] << 8) | data[pos + 3];
		pos += 4;
		if (pos + len > n) {
			return false;
		}
		if (type == 0) {
			if (len != 34) {
				return false;
			}
			u8 const *s = data + pos;
			rate = ((u32)s[10] << 12) | ((u32)s[11] << 4) | (s[12] >> 4);
			channels = ((s[12] >> 1) & 7) + 1;
			bps = (((s[12] & 1) << 4) | (s[13] >> 4)) + 1;
			total = ((u32)s[14] << 24) | ((u32)s[15] << 16) | ((u32)s[16] << 8) | s[17];   /* the low 32 of 36 bits */
			have_info = true;
		}
		pos += len;
	}
	if (!have_info || bps != 16 || channels < 1 || channels > 2) {
		return false;
	}

	/* the declared length sizes the buffer only up to a long song's; past that it grows with what decodes (a header's
	 * 36-bit count alone could ask for gigabytes) */
	u32 cap = total && total <= FLAC_RESERVE_MAX ? total : 1u << 20;
	s16 *pcm = bust_alloc((size_t)cap * (size_t)channels * sizeof(s16));
	s32 *ch[2] = { bust_alloc(65536 * sizeof(s32)), bust_alloc(65536 * sizeof(s32)) };
	if (!pcm || !ch[0] || !ch[1]) {
		bust_free(pcm); bust_free(ch[0]); bust_free(ch[1]); return false;
	}
	u32 frames = 0;
	bool ok = true;
	while (pos + 6 < n) {
		size_t const start = pos;
		if (data[pos] != 0xff || (data[pos + 1] & 0xfe) != 0xf8) {
			ok = false; break;
		}
		br b = { data, n, (pos + 2) * 8, false };
		int bs_code = (int)rbits(&b, 4), sr_code = (int)rbits(&b, 4);
		int assign = (int)rbits(&b, 4);
		int ss_code = (int)rbits(&b, 3);
		rbits(&b, 1);
		/* The frame or sample number, UTF-8 coded. */
		u32 lead = rbits(&b, 8);
		int const extra = lead < 0x80 ? 0 : lead < 0xe0 ? 1 : lead < 0xf0 ? 2 : lead < 0xf8 ? 3 : lead < 0xfc ? 4 : lead < 0xfe ? 5 : 6;
		for (int i = 0; i < extra; i++) {
			rbits(&b, 8);
		}
		int blocksize = bs_code == 1 ? 192 : (bs_code >= 2 && bs_code <= 5) ? 576 << (bs_code - 2)
			: bs_code == 6 ? (int)rbits(&b, 8) + 1 : bs_code == 7 ? (int)rbits(&b, 16) + 1
			: bs_code >= 8 ? 256 << (bs_code - 8) : 0;
		if (sr_code == 12) {
			rbits(&b, 8);
		} else if (sr_code == 13 || sr_code == 14) {
			rbits(&b, 16);
		}
		/* The header CRC-8. */
		size_t const hbytes = (b.pos + 7) / 8 - start;
		u8 c8 = 0;
		for (size_t i = 0; i < hbytes; i++) {
			c8 = crc8_byte(c8, data[start + i]);
		}
		if (b.fail || rbits(&b, 8) != c8 || blocksize <= 0 || blocksize > 65535) {
			ok = false; break;
		}
		int const fbps = ss_code == 0 ? bps : ss_code == 4 ? 16 : 0;
		if (fbps != 16) {
			ok = false; break;
		}
		int const nch = assign < 8 ? assign + 1 : 2;
		if (nch != channels) {
			ok = false; break;
		}
		for (int c = 0; c < nch; c++) {
			if (!ok) {
				break;
			}
			int sbps = fbps + ((assign == 8 && c == 1) || (assign == 9 && c == 0) || (assign == 10 && c == 1) ? 1 : 0);
			ok = read_subframe(&b, blocksize, sbps, ch[c]);
		}
		if (!ok) {
			break;
		}
		b.pos = (b.pos + 7) & ~(size_t)7;
		size_t const end = b.pos / 8;
		if (end + 2 > n) {
			ok = false; break;
		}
		if (crc16_update(0, data + start, end - start) != (u16)((data[end] << 8) | data[end + 1])) {
			ok = false; break;
		}
		pos = end + 2;
		if (frames + (u32)blocksize > cap) {
			u64 ncap = (u64)cap * 2;
			while (ncap < (u64)frames + (u64)blocksize) {
				ncap *= 2;
			}
			s16 *const np = ncap <= FLAC_FRAMES_MAX ? bust_realloc(pcm, (size_t)ncap * (size_t)channels * sizeof(s16)) : NULL;
			if (!np) {
				ok = false; break;
			}
			pcm = np; cap = (u32)ncap;
		}
		for (int i = 0; i < blocksize; i++) {
			s32 l, r;
			if (assign == 8) {
				l = ch[0][i]; r = l - ch[1][i];
			} else if (assign == 9) {
				r = ch[1][i]; l = ch[0][i] + r;
			} else if (assign == 10) {
				s32 const side = ch[1][i], mid = (s32)((u32)ch[0][i] << 1) | (side & 1);
				l = (mid + side) >> 1; r = (mid - side) >> 1;
			} else {
				l = ch[0][i]; r = nch == 2 ? ch[1][i] : 0;
			}
			pcm[(size_t)(frames + (u32)i) * (size_t)channels] = (s16)l;
			if (channels == 2) {
				pcm[(size_t)(frames + (u32)i) * 2 + 1] = (s16)r;
			}
		}
		frames += (u32)blocksize;
	}
	bust_free(ch[0]); bust_free(ch[1]);
	if (!ok || (total && frames != total)) {
		bust_free(pcm); return false;
	}
	out->pcm = pcm; out->frames = frames; out->channels = channels; out->rate = rate;
	return true;
}

/* ── the encoder ───────────────────────────────────────────────────────────── */

typedef struct { u8 *buf; size_t len, cap; u32 acc; int nacc; bool fail; } bw;

static void wbyte(bw *const w, u8 const v)
{
	if (w->len == w->cap) {
		size_t const c = w->cap ? w->cap * 2 : 1u << 16;
		u8 *const nb = bust_realloc(w->buf, c);
		if (!nb) {
			w->fail = true; return;
		}
		w->buf = nb; w->cap = c;
	}
	w->buf[w->len++] = v;
}

static void wbits(bw *const w, u32 const v, int const n)
{
	for (int i = n - 1; i >= 0; i--) {
		w->acc = (w->acc << 1) | ((v >> i) & 1);
		if (++w->nacc == 8) {
			wbyte(w, (u8)w->acc); w->acc = 0; w->nacc = 0;
		}
	}
}

static void wsigned(bw *const w, s32 const v, int const n) { wbits(w, (u32)v & (n >= 32 ? 0xffffffffu : ((1u << n) - 1)), n); }

static void walign(bw *const w)
{
	while (w->nacc) {
		wbits(w, 0, 1);
	}
}

static void wrice(bw *const w, u32 const u, int k)
{
	u32 const q = u >> k;
	for (u32 i = 0; i < q; i++) {
		wbits(w, 0, 1);
	}
	wbits(w, 1, 1);
	if (k) {
		wbits(w, u & ((1u << k) - 1), k);
	}
}

static u32 zigzag(s32 const v) { return ((u32)v << 1) ^ (u32)(v >> 31); }

/* Residuals of a fixed predictor of `order` over x[0..n). */
static void fixed_residual(s32 const *const x, int n, int order, s32 *const res)
{
	for (int i = order; i < n; i++) {
		s64 p = 0;
		switch (order) {
		case 1: p = x[i - 1]; break;
		case 2: p = 2LL * x[i - 1] - x[i - 2]; break;
		case 3: p = 3LL * x[i - 1] - 3LL * x[i - 2] + x[i - 3]; break;
		case 4: p = 4LL * x[i - 1] - 6LL * x[i - 2] + 4LL * x[i - 3] - x[i - 4]; break;
		}
		res[i - order] = (s32)(x[i] - p);
	}
}

/* The Rice parameter for a partition of `count` values summing to `sum`. */
static int rice_k(u64 sum, int const count)
{
	if (count <= 0) {
		return 0;
	}
	u64 const mean = sum / (u64)count;
	int k = 0;
	while (k < 14 && (1uLL << (k + 1)) <= mean + 1) {
		k++;
	}
	return k;
}

static u64 rice_bits(u32 const *const u, int const count, int const k)
{
	u64 bits = (u64)count * (u64)(k + 1);
	for (int i = 0; i < count; i++) {
		bits += u[i] >> k;
	}
	return bits;
}

/* The best partition order for the residual; returns its cost in bits and the order. */
static u64 best_partition(s32 const *res, int const count_total, int const blocksize, int order, int *const porder_out, u32 *scratch)
{
	for (int i = 0; i < count_total; i++) {
		scratch[i] = zigzag(res[i]);
	}
	u64 best = ~0uLL; int bp = 0;
	for (int po = 0; po <= 8; po++) {
		int const parts = 1 << po;
		if (blocksize % parts || (blocksize >> po) <= order) {
			break;
		}
		int const psize = blocksize >> po;
		u64 cost = 4 + 2;
		int idx = 0;
		for (int p = 0; p < parts; p++) {
			int const cnt = p == 0 ? psize - order : psize;
			u64 sum = 0;
			for (int i = 0; i < cnt; i++) {
				sum += scratch[idx + i];
			}
			int const k = rice_k(sum, cnt);
			/* Try the neighbours: the estimate is not always the minimum. */
			u64 c0 = rice_bits(scratch + idx, cnt, k), cbest = c0; int kbest = k;
			if (k > 0) {
				u64 const c = rice_bits(scratch + idx, cnt, k - 1);
				if (c < cbest) {
					cbest = c; kbest = k - 1;
				}
			}
			if (k < 14) {
				u64 const c = rice_bits(scratch + idx, cnt, k + 1);
				if (c < cbest) {
					cbest = c; kbest = k + 1;
				}
			}
			(void)kbest;
			cost += 4 + cbest;
			idx += cnt;
		}
		if (cost < best) {
			best = cost; bp = po;
		}
	}
	*porder_out = bp;
	return best;
}

static void write_subframe(bw *const w, s32 const *const x, int n, int bps, s32 *res, u32 *scratch)
{
	/* The cheapest of constant, fixed 0..4 and verbatim. */
	bool constant = true;
	for (int i = 1; i < n; i++) {
		if (x[i] != x[0]) {
			constant = false; break;
		}
	}
	if (constant) {
		wbits(w, 0, 1); wbits(w, 0, 6); wbits(w, 0, 1);
		wsigned(w, x[0], bps);
		return;
	}
	u64 best = (u64)n * (u64)bps; int best_order = -1, best_po = 0;
	for (int order = 0; order <= 4 && order < n; order++) {
		fixed_residual(x, n, order, res);
		int po = 0;
		u64 cost = (u64)order * (u64)bps + best_partition(res, n - order, n, order, &po, scratch);
		if (cost < best) {
			best = cost; best_order = order; best_po = po;
		}
	}
	if (best_order < 0) {
		wbits(w, 0, 1); wbits(w, 1, 6); wbits(w, 0, 1);
		for (int i = 0; i < n; i++) {
			wsigned(w, x[i], bps);
		}
		return;
	}
	int const order = best_order;
	fixed_residual(x, n, order, res);
	for (int i = 0; i < n - order; i++) {
		scratch[i] = zigzag(res[i]);
	}
	wbits(w, 0, 1); wbits(w, (u32)(8 + order), 6); wbits(w, 0, 1);
	for (int i = 0; i < order; i++) {
		wsigned(w, x[i], bps);
	}
	wbits(w, 0, 2);   /* the 4-bit parameter method */
	wbits(w, (u32)best_po, 4);
	int parts = 1 << best_po, psize = n >> best_po, idx = 0;
	for (int p = 0; p < parts; p++) {
		int const cnt = p == 0 ? psize - order : psize;
		u64 sum = 0;
		for (int i = 0; i < cnt; i++) {
			sum += zigzag(res[idx + i]);
		}
		int const k = rice_k(sum, cnt);
		u64 cbest = rice_bits(scratch + idx, cnt, k); int kbest = k;
		if (k > 0) {
			u64 const c = rice_bits(scratch + idx, cnt, k - 1);
			if (c < cbest) {
				cbest = c; kbest = k - 1;
			}
		}
		if (k < 14) {
			u64 const c = rice_bits(scratch + idx, cnt, k + 1);
			if (c < cbest) {
				kbest = k + 1;
			}
		}
		wbits(w, (u32)kbest, 4);
		for (int i = 0; i < cnt; i++) {
			wrice(w, scratch[idx + i], kbest);
		}
		idx += cnt;
	}
}

/* A rough cost of coding x: the sum of |second difference|. */
static u64 estimate(s32 const *const x, int const n)
{
	u64 s = 0;
	for (int i = 2; i < n; i++) {
		s64 const d = (s64)x[i] - 2LL * x[i - 1] + x[i - 2]; s += (u64)(d < 0 ? -d : d);
	}
	return s;
}

u8 *bust_flac_encode(s16 const *const pcm, u32 frames, int const channels, u32 const rate, size_t *const out_len)
{
	if (channels < 1 || channels > 2 || !frames) {
		return NULL;
	}
	bw w;
	memset(&w, 0, sizeof(w));
	wbyte(&w, 'f'); wbyte(&w, 'L'); wbyte(&w, 'a'); wbyte(&w, 'C');
	wbyte(&w, 0x80); wbyte(&w, 0); wbyte(&w, 0); wbyte(&w, 34);   /* STREAMINFO, last */
	wbits(&w, BLOCK, 16); wbits(&w, BLOCK, 16);
	wbits(&w, 0, 24); wbits(&w, 0, 24);                           /* frame sizes unknown */
	wbits(&w, rate, 20); wbits(&w, (u32)(channels - 1), 3); wbits(&w, 15, 5);
	wbits(&w, 0, 4); wbits(&w, frames, 32);
	for (int i = 0; i < 16; i++) {
		wbyte(&w, 0);                    /* no MD5 */
	}

	s32 *const l = bust_alloc(BLOCK * sizeof(s32)), *const r = bust_alloc(BLOCK * sizeof(s32));
	s32 *const m = bust_alloc(BLOCK * sizeof(s32)), *const s = bust_alloc(BLOCK * sizeof(s32));
	s32 *const res = bust_alloc(BLOCK * sizeof(s32));
	u32 *const scratch = bust_alloc(BLOCK * sizeof(u32));
	if (!l || !r || !m || !s || !res || !scratch) {
		bust_free(l); bust_free(r); bust_free(m); bust_free(s); bust_free(res); bust_free(scratch);
		bust_free(w.buf);
		return NULL;
	}
	u32 frame_no = 0;
	for (u32 pos = 0; pos < frames; pos += BLOCK, frame_no++) {
		int const n = frames - pos < BLOCK ? (int)(frames - pos) : BLOCK;
		for (int i = 0; i < n; i++) {
			l[i] = pcm[(size_t)(pos + (u32)i) * (size_t)channels];
			r[i] = channels == 2 ? pcm[(size_t)(pos + (u32)i) * 2 + 1] : 0;
			s[i] = l[i] - r[i];
			m[i] = (l[i] + r[i]) >> 1;
		}
		int assign = channels == 1 ? 0 : 1;
		s32 const *c0 = l, *c1 = r;
		int bps0 = 16, bps1 = 16;
		if (channels == 2) {
			u64 const el = estimate(l, n), er = estimate(r, n), em = estimate(m, n), es = estimate(s, n);
			u64 const cost_lr = el + er, cost_ls = el + es, cost_rs = er + es, cost_ms = em + es;
			u64 best = cost_lr; assign = 1;
			if (cost_ls < best) {
				best = cost_ls; assign = 8;
			}
			if (cost_rs < best) {
				best = cost_rs; assign = 9;
			}
			if (cost_ms < best) {
				assign = 10;
			}
			if (assign == 8) {
				c0 = l; c1 = s; bps1 = 17;
			} else if (assign == 9) {
				c0 = s; c1 = r; bps0 = 17;
			} else if (assign == 10) {
				c0 = m; c1 = s; bps1 = 17;
			}
		}
		size_t const fstart = w.len;
		wbits(&w, 0xfff8, 16);
		wbits(&w, n == BLOCK ? 12 : 7, 4);       /* 4096, or 16-bit size at the end */
		wbits(&w, 0, 4);                          /* the rate: from STREAMINFO */
		wbits(&w, channels == 1 ? 0 : (u32)(assign == 1 ? 1 : assign), 4);
		wbits(&w, 4, 3);                          /* 16 bits */
		wbits(&w, 0, 1);
		/* The frame number, UTF-8 coded. */
		u32 const fnum = frame_no;
		if (fnum < 0x80) {
			wbits(&w, fnum, 8);
		} else if (fnum < 0x800) {
			wbits(&w, 0xc0 | (fnum >> 6), 8); wbits(&w, 0x80 | (fnum & 0x3f), 8);
		} else if (fnum < 0x10000) {
			wbits(&w, 0xe0 | (fnum >> 12), 8); wbits(&w, 0x80 | ((fnum >> 6) & 0x3f), 8); wbits(&w, 0x80 | (fnum & 0x3f), 8);
		} else if (fnum < 0x200000) {
			wbits(&w, 0xf0 | (fnum >> 18), 8); wbits(&w, 0x80 | ((fnum >> 12) & 0x3f), 8); wbits(&w, 0x80 | ((fnum >> 6) & 0x3f), 8); wbits(&w, 0x80 | (fnum & 0x3f), 8);
		} else {
			wbits(&w, 0xf8 | (fnum >> 24), 8); wbits(&w, 0x80 | ((fnum >> 18) & 0x3f), 8); wbits(&w, 0x80 | ((fnum >> 12) & 0x3f), 8); wbits(&w, 0x80 | ((fnum >> 6) & 0x3f), 8); wbits(&w, 0x80 | (fnum & 0x3f), 8);
		}
		if (n != BLOCK) {
			wbits(&w, (u32)(n - 1), 16);
		}
		u8 c8 = 0;
		for (size_t i = fstart; i < w.len; i++) {
			c8 = crc8_byte(c8, w.buf[i]);
		}
		wbits(&w, c8, 8);
		write_subframe(&w, c0, n, bps0, res, scratch);
		if (channels == 2) {
			write_subframe(&w, c1, n, bps1, res, scratch);
		}
		walign(&w);
		u16 const c16 = crc16_update(0, w.buf + fstart, w.len - fstart);
		wbits(&w, c16, 16);
		if (w.fail) {
			break;
		}
	}
	bust_free(l); bust_free(r); bust_free(m); bust_free(s); bust_free(res); bust_free(scratch);
	if (w.fail) {
		bust_free(w.buf); return NULL;
	}
	*out_len = w.len;
	return w.buf;
}
