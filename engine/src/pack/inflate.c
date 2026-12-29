/* inflate.c — see inflate.h. */
#include "inflate.h"

#include <string.h>

#include "crc32.h"

enum {
	MAXBITS = 15,
	MAXLCODES = 286,
	MAXDCODES = 30,
	FIXLCODES = 288,
	FASTBITS = 10,   /* the codes up to this length are read by one table lookup */
};

/* The bit buffer is a word of the machine's: on a 32-bit processor a 64-bit shift by a count is a dozen instructions,
 * and the buffer is shifted for every code. BUST_INFLATE_BITS (32 or 64) says it for a test of the other width. No read
 * asks for more than MAXBITS bits, and a refill leaves at least 25. */
#ifndef BUST_INFLATE_BITS
#if UINTPTR_MAX > 0xffffffffu
#define BUST_INFLATE_BITS 64
#else
#define BUST_INFLATE_BITS 32
#endif
#endif
#if BUST_INFLATE_BITS == 64
typedef u64 bit_word;
#else
typedef u32 bit_word;
#endif
enum { BITBUF_ROOM = BUST_INFLATE_BITS - 8 };   /* a byte goes in while the buffer holds this many bits or fewer */

typedef struct {
	u8 const *in;
	size_t n, pos;
	bit_word bitbuf;   /* the input's next bits, the first in bit 0; whole bytes are read ahead into it */
	int bitcnt;
	u8 *out;
	size_t cap, len;
	bool fail;
} state;

/* A canonical code: the symbols by length (count, symbol), and for the codes of FASTBITS bits or fewer a table by the
 * next FASTBITS bits of input: symbol << 4 | length (0: a longer code, or none). */
typedef struct {
	u16 count[MAXBITS + 1];
	u16 symbol[FIXLCODES];
	u16 fast[1 << FASTBITS];
} huffman;

/* As many whole bytes as fit into the bit buffer. */
static inline void refill(state *const s)
{
	while (s->bitcnt <= BITBUF_ROOM && s->pos < s->n) {
		s->bitbuf |= (bit_word)s->in[s->pos++] << s->bitcnt;
		s->bitcnt += 8;
	}
}

static inline u32 get_bits(state *const s, int const need)
{
	if (s->bitcnt < need) {
		refill(s);
		if (s->bitcnt < need) {
			s->fail = true; return 0;
		}
	}
	u32 const val = (u32)s->bitbuf & ((1u << need) - 1);
	s->bitbuf >>= need;
	s->bitcnt -= need;
	return val;
}

/* Builds the canonical code from the code lengths; returns the code space left
 * (0 complete, > 0 incomplete, < 0 over-subscribed). */
static int construct(huffman *h, u16 const *const length, int n)
{
	for (int len = 0; len <= MAXBITS; len++) {
		h->count[len] = 0;
	}
	memset(h->fast, 0, sizeof h->fast);   /* a code that is not built to its end has no table */
	for (int sym = 0; sym < n; sym++) {
		h->count[length[sym]]++;
	}
	if (h->count[0] == n) {
		return 0;
	}
	int left = 1;
	for (int len = 1; len <= MAXBITS; len++) {
		left <<= 1;
		left -= h->count[len];
		if (left < 0) {
			return left;
		}
	}
	u16 offs[MAXBITS + 1];
	offs[1] = 0;
	for (int len = 1; len < MAXBITS; len++) {
		offs[len + 1] = (u16)(offs[len] + h->count[len]);
	}
	for (int sym = 0; sym < n; sym++) {
		if (length[sym] != 0) {
			h->symbol[offs[length[sym]]++] = (u16)sym;
		}
	}
	/* the table: each short code, its bits in the order the input has them (the code's first bit lowest), at every
	 * index that starts with it */
	u32 code = 0;
	int index = 0;
	for (int len = 1; len <= FASTBITS; len++) {
		for (int k = 0; k < h->count[len]; k++, code++) {
			u32 rev = 0;
			for (int b = 0; b < len; b++) {
				rev |= ((code >> b) & 1) << (len - 1 - b);
			}
			u16 const e = (u16)(h->symbol[index + k] << 4 | len);
			for (u32 j = rev; j < (1u << FASTBITS); j += 1u << len) {
				h->fast[j] = e;
			}
		}
		index += h->count[len];
		code <<= 1;
	}
	return left;
}

static inline int decode(state *const s, huffman const *const h)
{
	if (s->bitcnt < MAXBITS) {
		refill(s);
	}
	u32 const e = h->fast[s->bitbuf & ((1u << FASTBITS) - 1)];
	if (e) {
		int const len = (int)(e & 15);
		if (len > s->bitcnt) {
			s->fail = true; return -1;
		}
		s->bitbuf >>= len;
		s->bitcnt -= len;
		return (int)(e >> 4);
	}
	/* a longer code (or none): bit by bit through the lengths */
	bit_word bits = s->bitbuf;
	int code = 0, first = 0, index = 0;
	for (int len = 1; len <= MAXBITS; len++) {
		if (len > s->bitcnt) {
			s->fail = true; return -1;
		}
		code |= (int)(bits & 1);
		bits >>= 1;
		int const count = h->count[len];
		if (code - count < first) {
			s->bitbuf = bits;
			s->bitcnt -= len;
			return h->symbol[index + (code - first)];
		}
		index += count;
		first += count;
		first <<= 1;
		code <<= 1;
	}
	return -1;
}

static u16 const lbase[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
	35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
static u16 const lext[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
	3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
static u16 const dbase[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
	257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
static u16 const dext[30] = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
	7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };

static inline bool codes_of(state *const s, huffman const *const lencode, huffman const *const distcode)
{
	for (;;) {
		int sym = decode(s, lencode);
		if (sym < 0) {
			return false;
		}
		if (sym < 256) {
			if (s->len >= s->cap) {
				return false;
			}
			s->out[s->len++] = (u8)sym;
			continue;
		}
		if (sym == 256) {
			return true;
		}
		sym -= 257;
		if (sym >= 29) {
			return false;
		}
		u32 len = lbase[sym] + get_bits(s, lext[sym]);
		int const dsym = decode(s, distcode);
		if (dsym < 0 || dsym >= 30) {
			return false;
		}
		u32 const dist = dbase[dsym] + get_bits(s, dext[dsym]);
		if (s->fail || dist > s->len || s->len + len > s->cap) {
			return false;
		}
		u8 *const o = s->out + s->len;
		u8 const *const from = o - dist;
		if (dist >= len) {
			memcpy(o, from, len);   /* apart: one copy */
		} else {
			for (u32 i = 0; i < len; i++) {
				o[i] = from[i];   /* over itself: the bytes repeat */
			}
		}
		s->len += len;
	}
}

/* A block's codes, read on a copy of the state: the output's bytes are written through a pointer that may point at
 * anything, the state's fields too, so a compiler reads them again after every byte written; a copy whose address goes
 * nowhere stays in the registers. */
static bool codes(state *const s, huffman const *const lencode, huffman const *const distcode)
{
	state now = *s;
	bool const ok = codes_of(&now, lencode, distcode);
	*s = now;
	return ok;
}

static bool stored(state *const s)
{
	/* from the next whole byte: the rest of this one is dropped, the bytes read ahead are given back */
	s->pos -= (size_t)(s->bitcnt / 8);
	s->bitbuf = 0;
	s->bitcnt = 0;
	if (s->pos + 4 > s->n) {
		return false;
	}
	u32 len = s->in[s->pos] | ((u32)s->in[s->pos + 1] << 8);
	u32 const nlen = s->in[s->pos + 2] | ((u32)s->in[s->pos + 3] << 8);
	s->pos += 4;
	if (len != (~nlen & 0xffff)) {
		return false;
	}
	if (s->pos + len > s->n || s->len + len > s->cap) {
		return false;
	}
	memcpy(s->out + s->len, s->in + s->pos, len);
	s->len += len;
	s->pos += len;
	return true;
}

static bool fixed(state *const s)
{
	static bool built;
	static huffman lencode, distcode;
	if (!built) {
		u16 lengths[FIXLCODES];
		int sym;
		for (sym = 0; sym < 144; sym++) {
			lengths[sym] = 8;
		}
		for (; sym < 256; sym++) {
			lengths[sym] = 9;
		}
		for (; sym < 280; sym++) {
			lengths[sym] = 7;
		}
		for (; sym < FIXLCODES; sym++) {
			lengths[sym] = 8;
		}
		construct(&lencode, lengths, FIXLCODES);
		for (sym = 0; sym < MAXDCODES; sym++) {
			lengths[sym] = 5;
		}
		construct(&distcode, lengths, MAXDCODES);
		built = true;
	}
	return codes(s, &lencode, &distcode);
}

static bool dynamic(state *const s)
{
	static u8 const order[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
	u16 lengths[MAXLCODES + MAXDCODES];
	huffman lencode, distcode;
	int const nlen = (int)get_bits(s, 5) + 257;
	int const ndist = (int)get_bits(s, 5) + 1;
	int const ncode = (int)get_bits(s, 4) + 4;
	if (s->fail || nlen > MAXLCODES || ndist > MAXDCODES) {
		return false;
	}
	int index;
	for (index = 0; index < ncode; index++) {
		lengths[order[index]] = (u16)get_bits(s, 3);
	}
	for (; index < 19; index++) {
		lengths[order[index]] = 0;
	}
	if (construct(&lencode, lengths, 19) != 0) {
		return false;
	}
	index = 0;
	while (index < nlen + ndist) {
		int const sym = decode(s, &lencode);
		if (sym < 0) {
			return false;
		}
		if (sym < 16) {
			lengths[index++] = (u16)sym;
		} else {
			int len = 0, rep;
			if (sym == 16) {
				if (index == 0) {
					return false;
				}
				len = lengths[index - 1];
				rep = 3 + (int)get_bits(s, 2);
			} else if (sym == 17) {
				rep = 3 + (int)get_bits(s, 3);
			} else {
				rep = 11 + (int)get_bits(s, 7);
			}
			if (index + rep > nlen + ndist) {
				return false;
			}
			while (rep--) {
				lengths[index++] = (u16)len;
			}
		}
	}
	if (s->fail) {
		return false;
	}
	if (lengths[256] == 0) {
		return false;
	}
	int err = construct(&lencode, lengths, nlen);
	if (err < 0 || (err > 0 && nlen - lencode.count[0] != 1)) {
		return false;
	}
	err = construct(&distcode, lengths + nlen, ndist);
	if (err < 0 || (err > 0 && ndist - distcode.count[0] != 1)) {
		return false;
	}
	return codes(s, &lencode, &distcode);
}

bool bust_inflate(u8 const *src, size_t n, u8 *dst, size_t cap, size_t *const out_len, size_t *used)
{
	state s;
	memset(&s, 0, sizeof(s));
	s.in = src; s.n = n; s.out = dst; s.cap = cap;
	int last;
	do {
		last = (int)get_bits(&s, 1);
		u32 const type = get_bits(&s, 2);
		if (s.fail) {
			return false;
		}
		bool ok;
		switch (type) {
		case 0: ok = stored(&s); break;
		case 1: ok = fixed(&s); break;
		case 2: ok = dynamic(&s); break;
		default: ok = false;
		}
		if (!ok || s.fail) {
			return false;
		}
	} while (!last);
	if (out_len) {
		*out_len = s.len;
	}
	if (used) {
		*used = s.pos - (size_t)(s.bitcnt / 8);   /* without the bytes read ahead */
	}
	return true;
}

bool bust_zlib_decompress(u8 const *src, size_t n, u8 *dst, size_t cap, size_t *const out_len)
{
	if (n < 6) {
		return false;
	}
	/* CM = 8 (deflate), no preset dictionary, header check divisible by 31. */
	if ((src[0] & 0x0f) != 8 || (src[1] & 0x20) || ((src[0] << 8) | src[1]) % 31 != 0) {
		return false;
	}
	size_t used = 0, len = 0;
	if (!bust_inflate(src + 2, n - 2, dst, cap, &len, &used)) {
		return false;
	}
	if (2 + used + 4 > n) {
		return false;
	}
	u8 const *const a = src + 2 + used;
	u32 const want = ((u32)a[0] << 24) | ((u32)a[1] << 16) | ((u32)a[2] << 8) | a[3];
	if (bust_adler32(1, dst, len) != want) {
		return false;
	}
	if (out_len) {
		*out_len = len;
	}
	return true;
}
