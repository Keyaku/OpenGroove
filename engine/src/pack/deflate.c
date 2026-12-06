/* deflate.c — see deflate.h. */
#include "deflate.h"

#include <string.h>

#include "../util/pool.h"
#include "crc32.h"

enum {
	WINDOW = 32768,
	HASH_BITS = 15,
	HASH_SIZE = 1 << HASH_BITS,
	MIN_MATCH = 3,
	MAX_MATCH = 258,
	MAX_CHAIN = 96,
	GOOD_LEN = 32,
	BLOCK_TOKENS = 16384,
};

typedef struct { u8 *buf; size_t len, cap; u32 acc; int nacc; bool fail; } out_buf;

static void put_byte(out_buf *const o, u8 b)
{
	if (o->len == o->cap) {
		size_t const cap = o->cap ? o->cap * 2 : 4096;
		u8 *const n = bust_realloc(o->buf, cap);
		if (!n) {
			o->fail = true; return;
		}
		o->buf = n;
		o->cap = cap;
	}
	o->buf[o->len++] = b;
}

static void put_bits(out_buf *const o, u32 const value, int const n)
{
	o->acc |= value << o->nacc;
	o->nacc += n;
	while (o->nacc >= 8) {
		put_byte(o, (u8)o->acc);
		o->acc >>= 8;
		o->nacc -= 8;
	}
}

static void flush_bits(out_buf *const o)
{
	if (o->nacc > 0) {
		put_byte(o, (u8)o->acc);
	}
	o->acc = 0;
	o->nacc = 0;
}

/* ── the length and distance tables ────────────────────────────────────────── */

static u16 const len_base[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
	35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
static u8 const len_extra[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
	3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
static u16 const dist_base[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
	257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
static u8 const dist_extra[30] = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
	7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };

static int len_symbol(int len)
{
	int s = 28;
	while (len_base[s] > len) {
		s--;
	}
	return s;
}

static int dist_symbol(int dist)
{
	int s = 29;
	while (dist_base[s] > dist) {
		s--;
	}
	return s;
}

/* ── Huffman code construction, lengths limited to `limit` bits ────────────── */

typedef struct { u32 freq; int sym; } hnode;

static void build_lengths(u32 const *const freq, int n, int const limit, u8 *len)
{
	/* The classic construction by repeatedly joining the two lightest nodes,
	 * on arrays (n is at most 288): O(n^2), which is plenty. */
	hnode pool[2 * 288];
	int parent[2 * 288];
	int live[288], nlive = 0, total = 0;
	for (int i = 0; i < n; i++) {
		len[i] = 0;
		if (freq[i]) {
			pool[total].freq = freq[i]; pool[total].sym = i;
			parent[total] = -1;
			live[nlive++] = total++;
		}
	}
	if (nlive == 0) {
		return;
	}
	if (nlive == 1) {
		len[pool[live[0]].sym] = 1; return;
	}
	while (nlive > 1) {
		int a = 0, b = 1;
		if (pool[live[b]].freq < pool[live[a]].freq || (pool[live[b]].freq == pool[live[a]].freq && live[b] < live[a])) {
			int const t = a; a = b; b = t;
		}
		for (int i = 2; i < nlive; i++) {
			u32 const f = pool[live[i]].freq;
			if (f < pool[live[a]].freq || (f == pool[live[a]].freq && live[i] < live[a])) {
				b = a; a = i;
			} else if (f < pool[live[b]].freq || (f == pool[live[b]].freq && live[i] < live[b])) {
				b = i;
			}
		}
		int const na = live[a], nb = live[b];
		pool[total].freq = pool[na].freq + pool[nb].freq;
		pool[total].sym = -1;
		parent[total] = -1;
		parent[na] = total;
		parent[nb] = total;
		/* Replace the pair by the new node. */
		int const lo = a < b ? a : b, hi = a < b ? b : a;
		live[lo] = total;
		live[hi] = live[nlive - 1];
		nlive--;
		total++;
	}
	int depth_count[64] = { 0 };
	for (int i = 0; i < total; i++) {
		if (pool[i].sym < 0) {
			continue;
		}
		int d = 0;
		for (int p = parent[i]; p >= 0; p = parent[p]) {
			d++;
		}
		if (d > 62) {
			d = 62;
		}
		len[pool[i].sym] = (u8)d;
		depth_count[d]++;
	}
	/* Too long: clamp and repair the Kraft sum by lengthening the shortest
	 * clamped-below codes (the symbols of lowest frequency go deepest). */
	int over = 0;
	for (int i = 0; i < n; i++) {
		if (len[i] > limit) {
			len[i] = (u8)limit; over = 1;
		}
	}
	if (over) {
		for (;;) {
			u64 kraft = 0;
			for (int i = 0; i < n; i++) {
				if (len[i]) {
					kraft += 1uLL << (limit - len[i]);
				}
			}
			if (kraft <= (1uLL << limit)) {
				break;
			}
			/* Lengthen the symbol with the longest code below the limit and
			 * the lowest frequency. */
			int best = -1;
			for (int i = 0; i < n; i++) {
				if (!len[i] || len[i] >= limit) {
					continue;
				}
				if (best < 0 || len[i] > len[best] || (len[i] == len[best] && freq[i] < freq[best])) {
					best = i;
				}
			}
			if (best < 0) {
				break;
			}
			len[best]++;
		}
		/* Lengthening can overshoot and leave the code incomplete, which
		 * decoders refuse: shorten the most frequent symbols that still fit
		 * until the code is exactly complete. */
		for (;;) {
			u64 kraft = 0;
			for (int i = 0; i < n; i++) {
				if (len[i]) {
					kraft += 1uLL << (limit - len[i]);
				}
			}
			u64 const full = 1uLL << limit;
			if (kraft >= full) {
				break;
			}
			int best = -1;
			for (int i = 0; i < n; i++) {
				if (len[i] <= 1) {
					continue;
				}
				if (kraft + (1uLL << (limit - len[i])) > full) {
					continue;
				}
				if (best < 0 || freq[i] > freq[best] || (freq[i] == freq[best] && len[i] > len[best])) {
					best = i;
				}
			}
			if (best < 0) {
				break;
			}
			len[best]--;
		}
	}
}

static void canonical_codes(u8 const *len, int n, u16 *const code)
{
	u16 bl_count[16] = { 0 }, next[16];
	for (int i = 0; i < n; i++) {
		if (len[i]) {
			bl_count[len[i]]++;
		}
	}
	u32 c = 0;
	for (int b = 1; b < 16; b++) {
		c = (c + bl_count[b - 1]) << 1; next[b] = (u16)c;
	}
	for (int i = 0; i < n; i++) {
		if (!len[i]) {
			code[i] = 0; continue;
		}
		u32 v = next[len[i]]++;
		/* Deflate sends Huffman codes most-significant bit first: reverse. */
		u32 r = 0;
		for (int k = 0; k < len[i]; k++) {
			r = (r << 1) | (v & 1); v >>= 1;
		}
		code[i] = (u16)r;
	}
}

/* ── tokens ────────────────────────────────────────────────────────────────── */

typedef struct { u16 lit_or_len; u16 dist; } token;   /* dist 0: a literal */

static void write_block(out_buf *const o, token const *const tok, int ntok, u8 const *const raw, size_t const raw_len, bool const last)
{
	u32 lfreq[288] = { 0 }, dfreq[30] = { 0 };
	for (int i = 0; i < ntok; i++) {
		if (tok[i].dist == 0) {
			lfreq[tok[i].lit_or_len]++;
		} else {
			lfreq[257 + len_symbol(tok[i].lit_or_len)]++; dfreq[dist_symbol(tok[i].dist)]++;
		}
	}
	lfreq[256] = 1;

	/* All 288 literal/length symbols take part in the canonical code assignment
	 * below, but only 286 are ever used: the last two must read as unused, not as
	 * whatever the stack held. */
	u8 llen[288], dlen[30];
	memset(llen, 0, sizeof(llen));
	memset(dlen, 0, sizeof(dlen));
	build_lengths(lfreq, 286, 15, llen);
	build_lengths(dfreq, 30, 15, dlen);
	/* A block with no distance codes still needs one, as the decoders require. */
	int dcount = 0;
	for (int i = 0; i < 30; i++) {
		if (dlen[i]) {
			dcount++;
		}
	}
	if (dcount == 0) {
		dlen[0] = 1;
	}
	if (dcount == 1) {
		/* One code of length 1 is complete only with a second. */
		int only = 0;
		for (int i = 0; i < 30; i++) {
			if (dlen[i]) {
				only = i;
			}
		}
		dlen[only == 0 ? 1 : 0] = 1;
	}

	int nlit = 286;
	while (nlit > 257 && !llen[nlit - 1]) {
		nlit--;
	}
	int ndist = 30;
	while (ndist > 1 && !dlen[ndist - 1]) {
		ndist--;
	}

	/* The code lengths, run-length coded with the code-length alphabet. */
	u8 all[288 + 30];
	memcpy(all, llen, nlit); memcpy(all + nlit, dlen, ndist);
	int const nall = nlit + ndist;
	u8 rle_sym[288 + 30], rle_ext[288 + 30]; int nrle = 0;
	for (int i = 0; i < nall;) {
		int run = 1;
		while (i + run < nall && all[i + run] == all[i]) {
			run++;
		}
		if (all[i] == 0 && run >= 3) {
			int const r = run > 138 ? 138 : run;
			if (r >= 11) {
				rle_sym[nrle] = 18; rle_ext[nrle++] = (u8)(r - 11);
			} else {
				rle_sym[nrle] = 17; rle_ext[nrle++] = (u8)(r - 3);
			}
			i += r;
		} else if (all[i] != 0 && run >= 4) {
			rle_sym[nrle] = all[i]; rle_ext[nrle++] = 0; i++;
			int const r = run - 1 > 6 ? 6 : run - 1;
			rle_sym[nrle] = 16; rle_ext[nrle++] = (u8)(r - 3);
			i += r;
		} else {
			rle_sym[nrle] = all[i]; rle_ext[nrle++] = 0; i++;
		}
	}
	u32 cfreq[19] = { 0 };
	for (int i = 0; i < nrle; i++) {
		cfreq[rle_sym[i]]++;
	}
	u8 clen[19]; build_lengths(cfreq, 19, 7, clen);
	static u8 const order[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
	int ncl = 19;
	while (ncl > 4 && !clen[order[ncl - 1]]) {
		ncl--;
	}

	/* The three costs, in bits. */
	u64 dyn = 3 + 5 + 5 + 4 + 3uLL * ncl;
	for (int i = 0; i < nrle; i++) {
		dyn += clen[rle_sym[i]];
		if (rle_sym[i] == 16) {
			dyn += 2;
		} else if (rle_sym[i] == 17) {
			dyn += 3;
		} else if (rle_sym[i] == 18) {
			dyn += 7;
		}
	}
	u64 fix = 3;
	u8 flen[288], fdlen[30];
	for (int i = 0; i < 288; i++) {
		flen[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
	}
	for (int i = 0; i < 30; i++) {
		fdlen[i] = 5;
	}
	for (int i = 0; i < 286; i++) {
		if (lfreq[i]) {
			dyn += (u64)lfreq[i] * llen[i];
			fix += (u64)lfreq[i] * flen[i];
			if (i >= 257) {
				u64 const e = len_extra[i - 257]; dyn += (u64)lfreq[i] * e; fix += (u64)lfreq[i] * e;
			}
		}
	}
	for (int i = 0; i < 30; i++) {
		if (dfreq[i]) {
			u64 const e = dist_extra[i];
			dyn += (u64)dfreq[i] * (dlen[i] + e);
			fix += (u64)dfreq[i] * (5 + e);
		}
	}
	u64 const sto = 3 + 7 + 32 + (u64)raw_len * 8;   /* about: the header, byte alignment, LEN/NLEN, the bytes */

	if (sto <= dyn && sto <= fix && raw_len <= 65535) {
		put_bits(o, last ? 1 : 0, 1);
		put_bits(o, 0, 2);
		flush_bits(o);
		put_byte(o, (u8)raw_len); put_byte(o, (u8)(raw_len >> 8));
		put_byte(o, (u8)~raw_len); put_byte(o, (u8)(~raw_len >> 8));
		for (size_t i = 0; i < raw_len; i++) {
			put_byte(o, raw[i]);
		}
		return;
	}

	u8 const *ll, *dl;
	u16 lcode[288], dcode[30];
	put_bits(o, last ? 1 : 0, 1);
	if (fix <= dyn) {
		put_bits(o, 1, 2);
		ll = flen; dl = fdlen;
		canonical_codes(flen, 288, lcode);
		canonical_codes(fdlen, 30, dcode);
	} else {
		put_bits(o, 2, 2);
		put_bits(o, (u32)(nlit - 257), 5);
		put_bits(o, (u32)(ndist - 1), 5);
		put_bits(o, (u32)(ncl - 4), 4);
		for (int i = 0; i < ncl; i++) {
			put_bits(o, clen[order[i]], 3);
		}
		u16 ccode[19];
		canonical_codes(clen, 19, ccode);
		for (int i = 0; i < nrle; i++) {
			put_bits(o, ccode[rle_sym[i]], clen[rle_sym[i]]);
			if (rle_sym[i] == 16) {
				put_bits(o, rle_ext[i], 2);
			} else if (rle_sym[i] == 17) {
				put_bits(o, rle_ext[i], 3);
			} else if (rle_sym[i] == 18) {
				put_bits(o, rle_ext[i], 7);
			}
		}
		ll = llen; dl = dlen;
		canonical_codes(llen, 288, lcode);
		canonical_codes(dlen, 30, dcode);
	}
	for (int i = 0; i < ntok; i++) {
		if (tok[i].dist == 0) {
			put_bits(o, lcode[tok[i].lit_or_len], ll[tok[i].lit_or_len]);
		} else {
			int const ls = len_symbol(tok[i].lit_or_len);
			put_bits(o, lcode[257 + ls], ll[257 + ls]);
			put_bits(o, (u32)(tok[i].lit_or_len - len_base[ls]), len_extra[ls]);
			int const ds = dist_symbol(tok[i].dist);
			put_bits(o, dcode[ds], dl[ds]);
			put_bits(o, (u32)(tok[i].dist - dist_base[ds]), dist_extra[ds]);
		}
	}
	put_bits(o, lcode[256], ll[256]);
}

/* ── LZ77 ──────────────────────────────────────────────────────────────────── */

static u32 hash3(u8 const *const p)
{
	return (((u32)p[0] << 10) ^ ((u32)p[1] << 5) ^ p[2]) & (HASH_SIZE - 1);
}

static int longest_match(u8 const *src, size_t n, size_t pos, int const *head, int const *prev, int *const dist_out, int const prev_len)
{
	if (pos + MIN_MATCH > n) {
		return 0;
	}
	int best = prev_len < MIN_MATCH - 1 ? MIN_MATCH - 1 : prev_len, bestd = 0;
	int cand = head[hash3(src + pos)];
	size_t const maxlen = n - pos < MAX_MATCH ? n - pos : MAX_MATCH;
	for (int chain = MAX_CHAIN; chain > 0; chain--) {
		if (cand < 0 || (int)pos - cand > WINDOW) {
			break;
		}
		if (pos + (size_t)best < n && (src[cand + best] == src[pos + best] || best == 0)) {
			size_t l = 0;
			while (l < maxlen && src[cand + l] == src[pos + l]) {
				l++;
			}
			if ((int)l > best) {
				best = (int)l; bestd = (int)pos - cand;
				if (best >= GOOD_LEN * 8 || (size_t)best == maxlen) {
					break;
				}
			}
		}
		cand = prev[cand & (WINDOW - 1)];
	}
	*dist_out = bestd;
	return bestd ? best : 0;
}

/* One stream's worth of blocks for `n` bytes. `last`: its last block ends the stream; otherwise an empty stored block
 * follows, which ends on a byte: the next part's blocks go straight after it. */
static u8 *deflate_part(u8 const *src, size_t n, bool const last, size_t *const out_len)
{
	out_buf o;
	memset(&o, 0, sizeof(o));
	int *head = bust_alloc(HASH_SIZE * sizeof(int));
	int *prev = bust_alloc(WINDOW * sizeof(int));
	token *const tok = bust_alloc(BLOCK_TOKENS * sizeof(token));
	if (!head || !prev || !tok) {
		bust_free(head); bust_free(prev); bust_free(tok); return NULL;
	}
	for (int i = 0; i < HASH_SIZE; i++) {
		head[i] = -1;
	}

	size_t pos = 0, block_start = 0;
	int ntok = 0;
	if (n == 0) {
		/* An empty input is one empty final block. */
		put_bits(&o, 1, 1); put_bits(&o, 1, 2); put_bits(&o, 0, 7);
		flush_bits(&o);
		bust_free(head); bust_free(prev); bust_free(tok);
		*out_len = o.len;
		return o.fail ? NULL : o.buf;
	}
	while (pos < n) {
		int dist = 0, len = longest_match(src, n, pos, head, prev, &dist, 0);
		if (len < MIN_MATCH) {
			tok[ntok].lit_or_len = src[pos]; tok[ntok].dist = 0; ntok++;
			if (pos + MIN_MATCH <= n) {
				u32 const h = hash3(src + pos); prev[pos & (WINDOW - 1)] = head[h]; head[h] = (int)pos;
			}
			pos++;
		} else {
			/* Lazy matching: a longer match one byte on wins over this one. */
			if (len < GOOD_LEN && pos + 1 < n) {
				/* Insert this position first so the next search sees it. */
				if (pos + MIN_MATCH <= n) {
					u32 const h = hash3(src + pos); prev[pos & (WINDOW - 1)] = head[h]; head[h] = (int)pos;
				}
				int d2 = 0;
				int const l2 = longest_match(src, n, pos + 1, head, prev, &d2, len);
				if (l2 > len) {
					tok[ntok].lit_or_len = src[pos]; tok[ntok].dist = 0; ntok++;
					pos++;
					len = l2; dist = d2;
					if (ntok == BLOCK_TOKENS) {
						write_block(&o, tok, ntok, src + block_start, pos - block_start, false);
						ntok = 0; block_start = pos;
					}
					/* The position just advanced to is not yet in the table. */
					if (pos + MIN_MATCH <= n) {
						u32 const h = hash3(src + pos); prev[pos & (WINDOW - 1)] = head[h]; head[h] = (int)pos;
					}
				}
			} else if (pos + MIN_MATCH <= n) {
				u32 const h = hash3(src + pos); prev[pos & (WINDOW - 1)] = head[h]; head[h] = (int)pos;
			}
			tok[ntok].lit_or_len = (u16)len; tok[ntok].dist = (u16)dist; ntok++;
			for (int k = 1; k < len; k++) {
				size_t const q = pos + (size_t)k;
				if (q + MIN_MATCH <= n) {
					u32 const h = hash3(src + q); prev[q & (WINDOW - 1)] = head[h]; head[h] = (int)q;
				}
			}
			pos += (size_t)len;
		}
		if (ntok == BLOCK_TOKENS) {
			write_block(&o, tok, ntok, src + block_start, pos - block_start, last && pos >= n);
			ntok = 0; block_start = pos;
			if (pos >= n) {   /* ended exactly on a block */
				ntok = -1; break;
			}
		}
	}
	if (ntok >= 0) {
		write_block(&o, tok, ntok, src + block_start, n - block_start, last);
	} else {
		/* The last block was written as final already. */
	}
	if (!last) {   /* not final, stored, to the byte's end; its length 0 and that length's complement */
		put_bits(&o, 0, 1); put_bits(&o, 0, 2);
		flush_bits(&o);
		put_byte(&o, 0); put_byte(&o, 0); put_byte(&o, 0xff); put_byte(&o, 0xff);
	}
	flush_bits(&o);
	bust_free(head); bust_free(prev); bust_free(tok);
	if (o.fail) {
		bust_free(o.buf); return NULL;
	}
	*out_len = o.len;
	return o.buf;
}

/* A large input is compressed in parts of PART bytes side by side on the machine's processors, each a run of blocks
 * of its own (no match reaches back into the part before: a few thousandths of the size) joined into one stream. The
 * parts are the same on any machine, so the bytes are. */
#define PART ((size_t)1 << 20)

typedef struct { u8 const *src; size_t n, parts; u8 **out; size_t *len; } part_job;

static void part_run(void *const ctx, int i)
{
	part_job *j = (part_job *)ctx;
	size_t const at = (size_t)i * PART, n = j->n - at < PART ? j->n - at : PART;
	j->out[i] = deflate_part(j->src + at, n, (size_t)i + 1 == j->parts, &j->len[i]);
}

u8 *bust_deflate(u8 const *src, size_t n, size_t *const out_len)
{
	if (n < 2 * PART) {
		return deflate_part(src, n, true, out_len);
	}
	part_job j = { src, n, (n + PART - 1) / PART, NULL, NULL };
	j.out = bust_calloc(j.parts, sizeof *j.out);
	j.len = bust_calloc(j.parts, sizeof *j.len);
	bust_pool *pool = bust_pool_create(0);
	u8 *all = NULL;
	if (j.out && j.len && pool) {
		bust_pool_run(pool, part_run, &j, (int)j.parts);
		size_t total = 0;
		bool ok = true;
		for (size_t i = 0; i < j.parts; i++) {
			ok = ok && j.out[i]; total += j.len[i];
		}
		if (ok) {
			all = bust_alloc(total ? total : 1);
			if (all) {
				size_t at = 0;
				for (size_t i = 0; i < j.parts; i++) {
					memcpy(all + at, j.out[i], j.len[i]); at += j.len[i];
				}
				*out_len = total;
			}
		}
	}
	for (size_t i = 0; j.out && i < j.parts; i++) {
		bust_free(j.out[i]);
	}
	bust_free(j.out);
	bust_free(j.len);
	if (pool) {
		bust_pool_destroy(pool);
	}
	return all;
}

u8 *bust_zlib_compress(u8 const *src, size_t n, size_t *const out_len)
{
	size_t dlen = 0;
	u8 *d = bust_deflate(src, n, &dlen);
	if (!d) {
		return NULL;
	}
	u8 *const z = bust_alloc(dlen + 6);
	if (!z) {
		bust_free(d); return NULL;
	}
	z[0] = 0x78; z[1] = 0xda;
	memcpy(z + 2, d, dlen);
	u32 const a = bust_adler32(1, src, n);
	z[2 + dlen] = (u8)(a >> 24); z[3 + dlen] = (u8)(a >> 16); z[4 + dlen] = (u8)(a >> 8); z[5 + dlen] = (u8)a;
	bust_free(d);
	*out_len = dlen + 6;
	return z;
}
