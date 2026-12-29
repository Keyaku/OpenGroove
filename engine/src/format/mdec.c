/* mdec.c — see mdec.h. */
#include "mdec.h"

#include <string.h>

/* The AC codes: the bits (without the trailing sign bit), their length, and
 * the (run of zeros, level) they stand for. The table is the MPEG-1 intra
 * one, which is the standard the console's games use; the end of block is
 * `10` and the escape `000001` (a fixed 6-bit run and 10-bit level follow),
 * handled separately. */
typedef struct {
	u16 code;
	u8 len, run, level;
} vlc_entry;

static vlc_entry const vlc_codes[] = {
	{ 0x0003,  2,  0,  1 },
	{ 0x0003,  3,  1,  1 },
	{ 0x0004,  4,  0,  2 },
	{ 0x0005,  4,  2,  1 },
	{ 0x0005,  5,  0,  3 },
	{ 0x0006,  5,  4,  1 },
	{ 0x0007,  5,  3,  1 },
	{ 0x0004,  6,  7,  1 },
	{ 0x0005,  6,  6,  1 },
	{ 0x0006,  6,  1,  2 },
	{ 0x0007,  6,  5,  1 },
	{ 0x0004,  7,  2,  2 },
	{ 0x0005,  7,  9,  1 },
	{ 0x0006,  7,  0,  4 },
	{ 0x0007,  7,  8,  1 },
	{ 0x0020,  8, 13,  1 },
	{ 0x0021,  8,  0,  6 },
	{ 0x0022,  8, 12,  1 },
	{ 0x0023,  8, 11,  1 },
	{ 0x0024,  8,  3,  2 },
	{ 0x0025,  8,  1,  3 },
	{ 0x0026,  8,  0,  5 },
	{ 0x0027,  8, 10,  1 },
	{ 0x0008, 10, 16,  1 },
	{ 0x0009, 10,  5,  2 },
	{ 0x000a, 10,  0,  7 },
	{ 0x000b, 10,  2,  3 },
	{ 0x000c, 10,  1,  4 },
	{ 0x000d, 10, 15,  1 },
	{ 0x000e, 10, 14,  1 },
	{ 0x000f, 10,  4,  2 },
	{ 0x0010, 12,  0, 11 },
	{ 0x0011, 12,  8,  2 },
	{ 0x0012, 12,  4,  3 },
	{ 0x0013, 12,  0, 10 },
	{ 0x0014, 12,  2,  4 },
	{ 0x0015, 12,  7,  2 },
	{ 0x0016, 12, 21,  1 },
	{ 0x0017, 12, 20,  1 },
	{ 0x0018, 12,  0,  9 },
	{ 0x0019, 12, 19,  1 },
	{ 0x001a, 12, 18,  1 },
	{ 0x001b, 12,  1,  5 },
	{ 0x001c, 12,  3,  3 },
	{ 0x001d, 12,  0,  8 },
	{ 0x001e, 12,  6,  2 },
	{ 0x001f, 12, 17,  1 },
	{ 0x0010, 13, 10,  2 },
	{ 0x0011, 13,  9,  2 },
	{ 0x0012, 13,  5,  3 },
	{ 0x0013, 13,  3,  4 },
	{ 0x0014, 13,  2,  5 },
	{ 0x0015, 13,  1,  7 },
	{ 0x0016, 13,  1,  6 },
	{ 0x0017, 13,  0, 15 },
	{ 0x0018, 13,  0, 14 },
	{ 0x0019, 13,  0, 13 },
	{ 0x001a, 13,  0, 12 },
	{ 0x001b, 13, 26,  1 },
	{ 0x001c, 13, 25,  1 },
	{ 0x001d, 13, 24,  1 },
	{ 0x001e, 13, 23,  1 },
	{ 0x001f, 13, 22,  1 },
	{ 0x0010, 14,  0, 31 },
	{ 0x0011, 14,  0, 30 },
	{ 0x0012, 14,  0, 29 },
	{ 0x0013, 14,  0, 28 },
	{ 0x0014, 14,  0, 27 },
	{ 0x0015, 14,  0, 26 },
	{ 0x0016, 14,  0, 25 },
	{ 0x0017, 14,  0, 24 },
	{ 0x0018, 14,  0, 23 },
	{ 0x0019, 14,  0, 22 },
	{ 0x001a, 14,  0, 21 },
	{ 0x001b, 14,  0, 20 },
	{ 0x001c, 14,  0, 19 },
	{ 0x001d, 14,  0, 18 },
	{ 0x001e, 14,  0, 17 },
	{ 0x001f, 14,  0, 16 },
	{ 0x0010, 15,  0, 40 },
	{ 0x0011, 15,  0, 39 },
	{ 0x0012, 15,  0, 38 },
	{ 0x0013, 15,  0, 37 },
	{ 0x0014, 15,  0, 36 },
	{ 0x0015, 15,  0, 35 },
	{ 0x0016, 15,  0, 34 },
	{ 0x0017, 15,  0, 33 },
	{ 0x0018, 15,  0, 32 },
	{ 0x0019, 15,  1, 14 },
	{ 0x001a, 15,  1, 13 },
	{ 0x001b, 15,  1, 12 },
	{ 0x001c, 15,  1, 11 },
	{ 0x001d, 15,  1, 10 },
	{ 0x001e, 15,  1,  9 },
	{ 0x001f, 15,  1,  8 },
	{ 0x0010, 16,  1, 18 },
	{ 0x0011, 16,  1, 17 },
	{ 0x0012, 16,  1, 16 },
	{ 0x0013, 16,  1, 15 },
	{ 0x0014, 16,  6,  3 },
	{ 0x0015, 16, 16,  2 },
	{ 0x0016, 16, 15,  2 },
	{ 0x0017, 16, 14,  2 },
	{ 0x0018, 16, 13,  2 },
	{ 0x0019, 16, 12,  2 },
	{ 0x001a, 16, 11,  2 },
	{ 0x001b, 16, 31,  1 },
	{ 0x001c, 16, 30,  1 },
	{ 0x001d, 16, 29,  1 },
	{ 0x001e, 16, 28,  1 },
	{ 0x001f, 16, 27,  1 },
};

typedef struct {
	u8 len;      /* 0 = not a code */
	u8 run;
	u8 level;
} vlc_slot;

/* The lookup by the stream's next 16 bits. A code of 8 bits or fewer is told by the first 8 (`vlc_short`); the longer
 * ones (10 to 16 bits) all begin with six zeros, and are told by the 10 bits after them (`vlc_long`). Every value that
 * starts with a code maps to it. */
enum { VLC_SHORT_BITS = 8, VLC_LONG_BITS = 10 };
static vlc_slot vlc_short[1 << VLC_SHORT_BITS], vlc_long[1 << VLC_LONG_BITS];
static u8 vlc_of[64][64];   /* a (run, level)'s entry in vlc_codes plus one; 0: the escape */
static bool vlc_ready;

static void vlc_init(void)
{
	if (vlc_ready) {
		return;
	}
	/* only ever the same values written: two threads' first calls at once do no harm */
	for (size_t i = 0; i < sizeof(vlc_codes) / sizeof(vlc_codes[0]); i++) {
		vlc_entry const *const e = &vlc_codes[i];
		vlc_of[e->run][e->level] = (u8)(i + 1);
		bool const is_short = e->len <= VLC_SHORT_BITS;
		int const spare = (is_short ? VLC_SHORT_BITS : 16) - e->len;   /* the bits after the code in the table's index */
		vlc_slot *const table = is_short ? vlc_short : vlc_long;
		u32 const first = (u32)e->code << spare;
		for (u32 k = 0; k < 1u << spare; k++) {
			vlc_slot *const slot = &table[first + k];
			slot->len = e->len;
			slot->run = e->run;
			slot->level = e->level;
		}
	}
	vlc_ready = true;
}

/* The slot of the code the 16 bits `next` start with. */
static inline vlc_slot const *vlc_at(u32 const next)
{
	return next >> VLC_LONG_BITS ? &vlc_short[next >> (16 - VLC_SHORT_BITS)] : &vlc_long[next];
}

int bust_mdec_ac_read(u32 const next, int *const run, int *const level)
{
	vlc_init();
	vlc_slot const *const s = vlc_at(next & 0xffff);
	*run = s->run;
	*level = s->level;
	return s->len;
}

int bust_mdec_ac_code(int const run, int const level, u32 *const code)
{
	vlc_init();
	if (run < 0 || run > 63 || level < 1 || level > 63 || !vlc_of[run][level]) {
		return 0;
	}
	vlc_entry const *const e = &vlc_codes[vlc_of[run][level] - 1];
	*code = e->code;
	return e->len;
}

/* The zig-zag scan: the k-th coefficient of a block's code stream goes to
 * this raster position (row * 8 + column). */
/* The quantisation matrix the console's games load (the MPEG-1 default intra
 * matrix), in raster order. */
static u8 const quant[64] = {
	 2, 16, 19, 22, 26, 27, 29, 34,
	16, 16, 22, 24, 27, 29, 34, 37,
	19, 22, 26, 27, 29, 34, 34, 38,
	22, 22, 26, 27, 29, 34, 37, 40,
	22, 26, 27, 29, 32, 35, 40, 48,
	26, 27, 29, 32, 35, 40, 48, 58,
	26, 27, 29, 34, 38, 46, 56, 69,
	27, 29, 35, 38, 46, 56, 69, 83
};

/* The IDCT's cosine matrix, 16.15-ish fixed point as the hardware's table:
 * row k is the k-th basis function sampled at the eight positions. */
static s32 const cosine[64] = {
	23170,  23170,  23170,  23170,  23170,  23170,  23170,  23170,
	32138,  27245,  18204,   6392,  -6393, -18205, -27246, -32139,
	30273,  12539, -12540, -30274, -30274, -12540,  12539,  30273,
	27245,  -6393, -32139, -18205,  18204,  32138,   6392, -27246,
	23170, -23171, -23171,  23170,  23170, -23171, -23171,  23170,
	18204, -32139,   6392,  27245, -27246,  -6393,  32138, -18205,
	12539, -30274,  30273, -12540, -12540,  30273, -30274,  12539,
	 6392, -18205,  27245, -32139,  32138, -27246,  18204,  -6393
};

/* ── the bit reader ────────────────────────────────────────────────────────── */

typedef struct {
	u8 const *d;
	size_t size;     /* bytes */
	size_t pos;      /* in bits */
} bits;

static u32 word_at(bits const *const b, size_t const index)
{
	size_t const o = index * 2;
	if (o + 2 > b->size) {
		return 0;
	}
	return (u32)b->d[o] | ((u32)b->d[o + 1] << 8);
}

/* The next 32 bits, without taking them (zeros past the stream's end). */
static inline u32 peek32(bits const *const b)
{
	size_t const w = b->pos >> 4;
	unsigned const shift = b->pos & 15;
	u32 w0, w1, w2;
	if (w * 2 + 6 <= b->size) {
		u8 const *const p = b->d + w * 2;
		w0 = rd16(p); w1 = rd16(p + 2); w2 = rd16(p + 4);
	} else {
		w0 = word_at(b, w); w1 = word_at(b, w + 1); w2 = word_at(b, w + 2);
	}
	return (w0 << 16 | w1) << shift | w2 >> (16 - shift);
}

static u32 peek16(bits const *const b) { return peek32(b) >> 16; }

static u32 take(bits *const b, int n)
{
	u32 const v = peek16(b) >> (16 - n);
	b->pos += (size_t)n;
	return v;
}

/* ── arithmetic helpers: portable shifts of negative values ────────────────── */

static s64 shr_floor(s64 const v, int n)
{
	return v >= 0 ? v >> n : ~(~v >> n);
}

static s32 shr_floor32(s32 const v, int n)
{
	return v >= 0 ? v >> n : ~(~v >> n);
}

/* ── one block ─────────────────────────────────────────────────────────────── */

/* Version 3's DC (NTSC-U's 989STUDI.STR): MPEG-1's DC size code, the luminance table for Y and the chrominance one for Cr
 * and Cb, then `size` bits of difference (a clear top bit: negative, value - 2^size + 1). Each component keeps its running
 * sum from 0 at the frame's start; the 10-bit DC is 4 times it (FFmpeg's mdec.c, jpsxdec). Returns -1 on a bad code. */
static int dc_size(bits *b, bool const chroma)
{
	/* the codes as (bits, length, size) */
	static u8 const lum[9][3] = { { 0x4, 3, 0 }, { 0x0, 2, 1 }, { 0x1, 2, 2 }, { 0x5, 3, 3 }, { 0x6, 3, 4 }, { 0xe, 4, 5 },
		{ 0x1e, 5, 6 }, { 0x3e, 6, 7 }, { 0x7e, 7, 8 } };
	static u8 const chr[9][3] = { { 0x0, 2, 0 }, { 0x1, 2, 1 }, { 0x2, 2, 2 }, { 0x6, 3, 3 }, { 0xe, 4, 4 }, { 0x1e, 5, 5 },
		{ 0x3e, 6, 6 }, { 0x7e, 7, 7 }, { 0xfe, 8, 8 } };
	u8 const (*t)[3] = chroma ? chr : lum;
	u32 const next = peek16(b);
	for (int i = 0; i < 9; i++) {
		if ((next >> (16 - t[i][1])) == t[i][0]) {
			b->pos += t[i][1]; return t[i][2];
		}
	}
	return -1;
}

/* A frame's own tables: by a coefficient's place k in the stream's order, its scale (the matrix's entry times the frame's
 * quantiser scale). */
typedef struct {
	s32 scale[64];
} frame_scale;

/* By k: the coefficient's place in the block, and the bits it sets in a block's mask (below). */
static u8 const zigzag_place[64] = {
	 0,  1,  8, 16,  9,  2,  3, 10, 17, 24, 32, 25, 18, 11,  4,  5,
	12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13,  6,  7, 14, 21, 28,
	35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
	58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63
};
enum { MASK_AC = 0x100, MASK_COLUMNS = 16 };
static u32 place_mask[64];

/* Decodes a block's codes into `coef` (raster order, dequantised). `pred` is NULL for version 2 (a plain 10-bit DC), else
 * the block's component's running DC (version 3). `mask`: a bit for each row of `coef` that holds a coefficient, MASK_AC
 * when any but the DC is set, and from bit MASK_COLUMNS a bit for each column that holds one; `magnitude`: the
 * coefficients' magnitudes summed.
 *
 * The codes are read through a window of the stream's next bits, the first in its top bit: `have` of them, zeros under
 * them, the stream's next unread word at `next`. Words go in under the window's bits until it holds more than 16, so a
 * code and its sign (17 bits at most) are whole in it; the place in the stream is next * 16 - have. */
static bust_mdec_status read_block(bits *b, frame_scale const *const fs, s32 coef[64], s32 *pred, bool const chroma, u32 *const mask, u32 *const magnitude)
{
	memset(coef, 0, 64 * sizeof(s32));
	s32 dc;
	if (!pred) {
		dc = (s32)take(b, 10);
		if (dc >= 512) {
			dc -= 1024;
		}
	} else {
		int const size = dc_size(b, chroma);
		if (size < 0) {
			return BUST_MDEC_BAD_CODE;
		}
		s32 diff = 0;
		if (size) {
			diff = (s32)take(b, size);
			if (!(diff >> (size - 1))) {
				diff -= (1 << size) - 1;
			}
		}
		*pred += diff;
		dc = *pred * 4;
	}
	coef[0] = dc * (s32)quant[0];
	u32 sum = (u32)(coef[0] < 0 ? -coef[0] : coef[0]), set = place_mask[0] & ~(u32)MASK_AC;

	u8 const *const d = b->d;
	size_t const words = b->size / 2, end = b->size * 8;
	size_t next = (b->pos >> 4) + 2;
	u32 win = (word_at(b, next - 2) << 16 | word_at(b, next - 1)) << (b->pos & 15);
	int have = 32 - (int)(b->pos & 15);
	int k = 0;   /* the position of the last coefficient set */
	for (;;) {
		if (next * 16 - (size_t)have > end) {
			return BUST_MDEC_TRUNCATED;
		}
		while (have <= 16) {   /* twice when the window is empty */
			win |= (next < words ? (u32)rd16(d + next * 2) : 0) << (16 - have);
			have += 16;
			next++;
		}
		if ((win >> 30) == 0x2) {           /* 10: end of block */
			b->pos = next * 16 - (size_t)(have - 2);
			*mask = set;
			*magnitude = sum;
			return BUST_MDEC_OK;
		}
		int run, level;
		if ((win >> 26) == 0x1) {           /* 000001: escape, a 6-bit run and a 10-bit level after it */
			win <<= 6;
			have -= 6;
			if (have <= 16) {
				win |= (next < words ? (u32)rd16(d + next * 2) : 0) << (16 - have);
				have += 16;
				next++;
			}
			run = (int)(win >> 26);
			level = (int)(win >> 16 & 1023);
			if (level >= 512) {
				level -= 1024;
			}
			win <<= 16;
			have -= 16;
		} else {
			vlc_slot const *const slot = vlc_at(win >> 16);
			int const len = slot->len;
			if (!len) {
				return BUST_MDEC_BAD_CODE;
			}
			run = slot->run;
			level = win >> (31 - len) & 1 ? -(int)slot->level : (int)slot->level;   /* the sign's bit follows the code */
			win <<= len + 1;
			have -= len + 1;
		}
		k += run + 1;
		if (k > 63) {
			return BUST_MDEC_BAD_RUN;
		}
		if (level != 0) {
			s32 const v = shr_floor32(level * fs->scale[k] + 4, 3);
			coef[zigzag_place[k]] = v;
			set |= place_mask[k];
			sum += (u32)(v < 0 ? -v : v);
		}
	}
}

/* A row of the first pass: out[x * 8] = the sum over the row's eight coefficients v[k] of v[k] times the matrix's row k
 * at x, for a block whose first sums fit 32 bits. The matrix's rows mirror about their middle: an even row's entry at
 * 7 - x is its entry at x, an odd row's is minus its entry at x, less one (its negative entries are one further from
 * zero). So the even rows' sum and the odd rows' give the first four x, and their difference less the odd values' own
 * sum the other four: half the products, and every sum exact. */
static void row_sums(s32 const *const cosine, s32 const v[8], s32 *const out)
{
	s32 const v0 = v[0], v1 = v[1], v2 = v[2], v3 = v[3], v4 = v[4], v5 = v[5], v6 = v[6], v7 = v[7];
	s64 const ones = (s64)v1 + v3 + v5 + v7;
	for (int x = 0; x < 4; x++) {
		s32 const *const c = cosine + x;   /* the matrix's column at x: c[k * 8] is row k's entry */
		s64 const even = (s64)c[0] * v0 + (s64)c[16] * v2 + (s64)c[32] * v4 + (s64)c[48] * v6;
		s64 const odd = (s64)c[8] * v1 + (s64)c[24] * v3 + (s64)c[40] * v5 + (s64)c[56] * v7;
		out[x * 8] = (s32)(even + odd);
		out[(7 - x) * 8] = (s32)(even - odd - ones);
	}
}

/* The same for a row whose coefficients are its first four alone, and its first two. */
static void row_sums4(s32 const *const cosine, s32 const v[8], s32 *const out)
{
	s32 const v0 = v[0], v1 = v[1], v2 = v[2], v3 = v[3];
	s64 const ones = (s64)v1 + v3;
	for (int x = 0; x < 4; x++) {
		s32 const *const c = cosine + x;
		s64 const even = (s64)c[0] * v0 + (s64)c[16] * v2;
		s64 const odd = (s64)c[8] * v1 + (s64)c[24] * v3;
		out[x * 8] = (s32)(even + odd);
		out[(7 - x) * 8] = (s32)(even - odd - ones);
	}
}

static void row_sums2(s32 const *const cosine, s32 const v[8], s32 *const out)
{
	s32 const v0 = v[0], v1 = v[1];
	for (int x = 0; x < 4; x++) {
		s32 const *const c = cosine + x;
		s64 const even = (s64)c[0] * v0, odd = (s64)c[8] * v1;
		out[x * 8] = (s32)(even + odd);
		out[(7 - x) * 8] = (s32)(even - odd - v1);
	}
}

/* The rounding of a sum to its 32 bits above the binary point, halves up: 2^31 added, then the floor. */
#define ROUND_BIAS ((s64)1 << 31)

/* A column of the second pass: out[y * 8] = the sum over the column's eight first sums v[i] of v[i] times the matrix's
 * row i at y, rounded and cut to a sample's range. Each sum is written out, a product after the other, the rounding's
 * half in it: a processor with a multiply-and-add instruction keeps the whole sum in its accumulator, which takes
 * fewer instructions than half the products with their sums put together afterwards. */
static void column_samples(s32 const *const cosine, s32 const v[8], s32 *const out)
{
	s32 const v0 = v[0], v1 = v[1], v2 = v[2], v3 = v[3], v4 = v[4], v5 = v[5], v6 = v[6], v7 = v[7];
	for (int y = 0; y < 8; y++) {
		s32 const *const c = cosine + y;
		s64 const sum = (s64)c[0] * v0 + (s64)c[8] * v1 + (s64)c[16] * v2 + (s64)c[24] * v3 + (s64)c[32] * v4 + (s64)c[40] * v5
			+ (s64)c[48] * v6 + (s64)c[56] * v7 + ROUND_BIAS;
		out[y * 8] = clampi((s32)shr_floor(sum, 32), -128, 127);
	}
}

/* The same for a column whose first sums are zero from the fifth row on, and from the third. */
static void column_samples4(s32 const *const cosine, s32 const v[8], s32 *const out)
{
	s32 const v0 = v[0], v1 = v[1], v2 = v[2], v3 = v[3];
	for (int y = 0; y < 8; y++) {
		s32 const *const c = cosine + y;
		s64 const sum = (s64)c[0] * v0 + (s64)c[8] * v1 + (s64)c[16] * v2 + (s64)c[24] * v3 + ROUND_BIAS;
		out[y * 8] = clampi((s32)shr_floor(sum, 32), -128, 127);
	}
}

static void column_samples2(s32 const *const cosine, s32 const v[8], s32 *const out)
{
	s32 const v0 = v[0], v1 = v[1];
	for (int y = 0; y < 8; y++) {
		s32 const *const c = cosine + y;
		s64 const sum = (s64)c[0] * v0 + (s64)c[8] * v1 + ROUND_BIAS;
		out[y * 8] = clampi((s32)shr_floor(sum, 32), -128, 127);
	}
}

/* The matrix as the two passes read it: through a pointer the compiler cannot follow. Where it knows the entries, a
 * compiler for a 32-bit processor writes the passes' 64-bit products and sums as runs of shifts and adds of two words
 * (psp-gcc at -O3: 8,800 instructions run a block, 2,700 through the pointer), where the processor's multiply and its
 * multiply-and-add make each product in one. */
static s32 const *volatile matrix_at = cosine;

/* A block whose coefficients' magnitudes sum to this or less has first sums of 32 bits: the matrix's largest entry is
 * 32139. */
enum { NARROW_MAX = 0x7fffffff / 32139 };

/* A block with first sums past 32 bits (levels near the largest at a high quantiser scale): the definition's two
 * passes as they stand, in 64 bits. */
static void idct_wide(s32 const coef[64], s32 out[64])
{
	s64 temp[64];   /* [x * 8 + i]: row i's sum at x */
	for (int i = 0; i < 8; i++) {
		for (int x = 0; x < 8; x++) {
			s64 sum = 0;
			for (int k = 0; k < 8; k++) {
				sum += (s64)coef[k + i * 8] * cosine[x + k * 8];
			}
			temp[x * 8 + i] = sum;
		}
	}
	for (int x = 0; x < 8; x++) {
		for (int y = 0; y < 8; y++) {
			s64 sum = ROUND_BIAS;
			for (int i = 0; i < 8; i++) {
				sum += temp[x * 8 + i] * cosine[y + i * 8];
			}
			out[x + y * 8] = clampi((s32)shr_floor(sum, 32), -128, 127);
		}
	}
}

/* The two-pass integer IDCT: out[x + y*8] from coef[k + i*8] (row i, column k). The definition sums the whole matrix
 * twice, 1024 products of 64 bits a block. The same sums are made here a row of coefficients at a time (`row_sums`),
 * leaving out the rows that hold no coefficient and the columns past the last that holds one (`mask`, read_block's: a
 * block's coefficients gather in its first rows and columns), and then a column of those sums at a time
 * (`column_samples`, over the rows down to the last that holds one), with products of 32 bits by 32: the first pass's sums
 * fit 32 bits unless the block's coefficients are large (`magnitude`, their magnitudes summed). Every sum is exact, in
 * any order, so the results are the definition's. */
static void idct(s32 const coef[64], u32 const mask, u32 const magnitude, s32 out[64])
{
	if (!(mask & MASK_AC)) {
		/* the DC alone: the first basis function is one value, so the block is */
		s32 const v = clampi((s32)shr_floor((s64)coef[0] * cosine[0] * cosine[0] + ROUND_BIAS, 32), -128, 127);
		for (int i = 0; i < 64; i++) {
			out[i] = v;
		}
		return;
	}
	if (magnitude > NARROW_MAX) {
		idct_wide(coef, out);
		return;
	}
	s32 const *const matrix = matrix_at;
	int const n = mask & 0xf0u ? 8 : mask & 0x0cu ? 4 : 2;   /* the rows from n on hold no coefficient */
	u32 const columns = mask >> MASK_COLUMNS;
	int const wide = columns & 0xf0u ? 8 : columns & 0x0cu ? 4 : 2;   /* and the columns from `wide` on */
	s32 narrow[64];   /* [x * 8 + i]: row i's sum at x */
	for (int i = 0; i < n; i++) {
		if (!(mask >> i & 1)) {
			for (int x = 0; x < 8; x++) {
				narrow[x * 8 + i] = 0;
			}
		} else if (wide == 2) {
			row_sums2(matrix, coef + i * 8, narrow + i);
		} else if (wide == 4) {
			row_sums4(matrix, coef + i * 8, narrow + i);
		} else {
			row_sums(matrix, coef + i * 8, narrow + i);
		}
	}
	if (n == 2) {
		for (int x = 0; x < 8; x++) {
			column_samples2(matrix, narrow + x * 8, out + x);
		}
		return;
	}
	if (n == 4) {
		for (int x = 0; x < 8; x++) {
			column_samples4(matrix, narrow + x * 8, out + x);
		}
		return;
	}
	for (int x = 0; x < 8; x++) {
		column_samples(matrix, narrow + x * 8, out + x);
	}
}

/* ── the frame ─────────────────────────────────────────────────────────────── */

/* The colour constants, 16-bit fixed point. */
enum {
	K_1_402 = 91893,
	K_0_3437 = 22525,
	K_0_7143 = 46812,
	K_1_772 = 116224,
};

/* v / 2^16 rounded to nearest, halves up. A chroma sample is -128..127, so its products with the constants fit 32
 * bits. */
static s32 round16(s32 const v)
{
	s32 const w = v + 32768;
	return w >= 0 ? w >> 16 : ~(~w >> 16);
}

/* The frame's decoder is made once for each kind of target (the two entries below), so a pixel's kind is not asked. */
#if defined(__GNUC__)
#define MDEC_INLINE inline __attribute__((always_inline))
#else
#define MDEC_INLINE inline
#endif

/* Where a picture goes: 0xffRRGGBB words, or the bytes R, G, B, 255 (a texture's plane); one of the two. */
typedef struct {
	u32 *argb;
	u8 *rgba;
} target;

static MDEC_INLINE void put(target const *const o, size_t const at, u32 const r, u32 const g, u32 const b)
{
	if (o->argb) {
		o->argb[at] = 0xff000000u | r << 16 | g << 8 | b;
		return;
	}
	u8 *const p = o->rgba + at * 4;
	p[0] = (u8)r; p[1] = (u8)g; p[2] = (u8)b; p[3] = 255;
}

/* The macroblocks from (mx, my) on, in the stream's order (column by column), black. */
static void black_from(target const *const out, int const width, int const height, int mx, int my)
{
	int const mbw = (width + 15) / 16, mbh = (height + 15) / 16;
	for (; mx < mbw; mx++) {
		for (; my < mbh; my++) {
			for (int py = 0; py < 16 && my * 16 + py < height; py++) {
				size_t const row = (size_t)(my * 16 + py) * (size_t)width;
				for (int px = 0; px < 16 && mx * 16 + px < width; px++) {
					put(out, row + (size_t)(mx * 16 + px), 0, 0, 0);
				}
			}
		}
		my = 0;
	}
}

/* The colour step's terms by a chroma sample's value + 128: red's and blue's whole (the luma's 128 in them), green's two
 * products unrounded, the rounding's half, the 128 and a 256 that keeps the sum above zero in the red's sample's. */
enum { GREEN_LIFT = 256 };
static s16 red_of[256], blue_of[256];
static s32 green_cb[256], green_cr[256];
static bool colour_ready;

/* The colour step's tables and the block reader's masks. */
static void tables_init(void)
{
	if (colour_ready) {
		return;
	}
	/* only ever the same values written: two threads' first calls at once do no harm */
	for (int i = 0; i < 256; i++) {
		s32 const c = i - 128;
		red_of[i] = (s16)(round16(K_1_402 * c) + 128);
		blue_of[i] = (s16)(round16(K_1_772 * c) + 128);
		green_cb[i] = -K_0_3437 * c;
		green_cr[i] = -K_0_7143 * c + 32768 + ((128 + GREEN_LIFT) << 16);
	}
	for (int k = 0; k < 64; k++) {
		place_mask[k] = 1u << (zigzag_place[k] >> 3) | (u32)MASK_AC | 1u << (MASK_COLUMNS + (zigzag_place[k] & 7));
	}
	colour_ready = true;
}

/* A macroblock's pixels from its six blocks (0 = Cr, 1 = Cb, 2..5 = the four Y): the chroma terms once a chroma
 * sample, which four pixels share, the luma's 128 in them. */
static MDEC_INLINE void macroblock_pixels(s32 blk[6][64], target const *const out, int const width, int const height, int const mx, int const my)
{
	s32 red[64], green[64], blue[64];
	for (int i = 0; i < 64; i++) {
		s32 const cr = blk[0][i] + 128, cb = blk[1][i] + 128;
		red[i] = red_of[cr];
		green[i] = (s32)((u32)(green_cb[cb] + green_cr[cr]) >> 16) - GREEN_LIFT;
		blue[i] = blue_of[cb];
	}
	int const cols = width - mx * 16 < 16 ? width - mx * 16 : 16, lines = height - my * 16 < 16 ? height - my * 16 : 16;
	for (int py = 0; py < lines; py++) {
		size_t const row = (size_t)(my * 16 + py) * (size_t)width + (size_t)mx * 16;
		int const chroma = (py >> 1) * 8;
		for (int half = 0; half < 2; half++) {   /* the left Y block's row, then the right one's */
			s32 const *const yrow = blk[2 + (py >> 3) * 2 + half] + (py & 7) * 8;
			int const n = cols - half * 8 < 8 ? cols - half * 8 : 8;
			for (int k = 0; k < n; k++) {
				s32 const yy = yrow[k];
				int const c = chroma + half * 4 + (k >> 1);
				put(out, row + (size_t)(half * 8 + k), (u32)clampi(yy + red[c], 0, 255), (u32)clampi(yy + green[c], 0, 255),
					(u32)clampi(yy + blue[c], 0, 255));
			}
		}
	}
}

/* One frame into `out`. */
static MDEC_INLINE bust_mdec_status decode(u8 const *const data, size_t const size, int const width, int const height, target const *const out)
{
	if (width <= 0 || height <= 0 || !data || (!out->argb && !out->rgba)) {
		return BUST_MDEC_BAD_HEADER;
	}
	int version = size >= 8 ? (int)rd16(data + 6) : 0;
	if (size < 8 || rd16(data + 2) != 0x3800 || (version != 2 && version != 3)) {
		black_from(out, width, height, 0, 0);
		return BUST_MDEC_BAD_HEADER;
	}
	s32 pred[3] = { 0, 0, 0 };   /* version 3's running DC: Cr, Cb, Y */
	int qscale = (int)rd16(data + 4);
	vlc_init();
	tables_init();
	frame_scale fs;
	for (int k = 0; k < 64; k++) {
		fs.scale[k] = (s32)quant[zigzag_place[k]] * qscale;
	}

	bits b = { data + 8, size - 8, 0 };
	int const mbw = (width + 15) / 16, mbh = (height + 15) / 16;
	for (int mx = 0; mx < mbw; mx++) {
		for (int my = 0; my < mbh; my++) {
			s32 blk[6][64], coef[64];
			for (int n = 0; n < 6; n++) {
				int comp = n < 2 ? n : 2;   /* blocks: Cr, Cb, then the four Y */
				u32 mask = 0, magnitude = 0;
				bust_mdec_status st = read_block(&b, &fs, coef, version == 3 ? &pred[comp] : NULL, n < 2, &mask, &magnitude);
				if (st != BUST_MDEC_OK) {
					black_from(out, width, height, mx, my);
					return st;
				}
				idct(coef, mask, magnitude, blk[n]);
			}
			macroblock_pixels(blk, out, width, height, mx, my);
		}
	}
	return BUST_MDEC_OK;
}

bust_mdec_status bust_mdec_decode(u8 const *const data, size_t const size, int const width, int const height, u32 *const out)
{
	target const to = { .argb = out };
	return decode(data, size, width, height, &to);
}

bust_mdec_status bust_mdec_decode_rgba(u8 const *const data, size_t const size, int const width, int const height, u8 *const rgba)
{
	target const to = { .rgba = rgba };
	return decode(data, size, width, height, &to);
}

char const *bust_mdec_status_name(bust_mdec_status const s)
{
	switch (s) {
	case BUST_MDEC_OK: return "ok";
	case BUST_MDEC_BAD_HEADER: return "bad header";
	case BUST_MDEC_BAD_CODE: return "bad code";
	case BUST_MDEC_BAD_RUN: return "bad run";
	case BUST_MDEC_TRUNCATED: return "truncated";
	}
	return "?";
}
