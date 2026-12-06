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

enum { VLC_BITS = 16 };

typedef struct {
	u8 len;      /* 0 = not a code */
	u8 run;
	u8 level;
} vlc_slot;

static vlc_slot vlc_lookup[1 << VLC_BITS];
static u8 vlc_of[64][64];   /* a (run, level)'s entry in vlc_codes plus one; 0: the escape */
static bool vlc_ready;

/* The lookup is indexed by the next 16 bits of the stream: every 16-bit value
 * that starts with a code maps to it. */
static void vlc_init(void)
{
	if (vlc_ready) {
		return;
	}
	/* only ever the same values written: two threads' first calls at once do no harm */
	for (size_t i = 0; i < sizeof(vlc_codes) / sizeof(vlc_codes[0]); i++) {
		vlc_entry const *const e = &vlc_codes[i];
		vlc_of[e->run][e->level] = (u8)(i + 1);
		u32 const first = (u32)e->code << (VLC_BITS - e->len);
		u32 const count = 1u << (VLC_BITS - e->len);
		for (u32 k = 0; k < count; k++) {
			vlc_slot *const s = &vlc_lookup[first + k];
			s->len = e->len;
			s->run = e->run;
			s->level = e->level;
		}
	}
	vlc_ready = true;
}

int bust_mdec_ac_read(u32 const next, int *const run, int *const level)
{
	vlc_init();
	vlc_slot const *const s = &vlc_lookup[next & 0xffff];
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
static u8 const zigzag[64] = {
	 0,  1,  8, 16,  9,  2,  3, 10, 17, 24, 32, 25, 18, 11,  4,  5,
	12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13,  6,  7, 14, 21, 28,
	35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
	58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63
};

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

/* The next 16 bits, without taking them. */
static u32 peek16(bits const *const b)
{
	size_t const w = b->pos >> 4;
	u32 const window = (word_at(b, w) << 16) | word_at(b, w + 1);
	return (window << (b->pos & 15)) >> 16 & 0xffff;
}

static u32 take(bits *const b, int n)
{
	u32 const v = peek16(b) >> (16 - n);
	b->pos += (size_t)n;
	return v;
}

static bool exhausted(bits const *b) { return b->pos > b->size * 8; }

/* ── arithmetic helpers: portable shifts of negative values ────────────────── */

static s64 shr_floor(s64 const v, int n)
{
	return v >= 0 ? v >> n : ~(~v >> n);
}

/* v / 2^n rounded to nearest, halves up: the floor of v / 2^n, plus the bit
 * just below it. */
static s64 shr_round(s64 const v, int n)
{
	return shr_floor(v, n) + (shr_floor(v, n - 1) & 1);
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

/* Decodes a block's codes into `coef` (raster order, dequantised). `pred` is NULL for version 2 (a plain 10-bit DC), else
 * the block's component's running DC (version 3). */
static bust_mdec_status read_block(bits *b, int qscale, s32 coef[64], s32 *pred, bool const chroma)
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

	int k = 0;   /* the position of the last coefficient set */
	for (;;) {
		if (exhausted(b)) {
			return BUST_MDEC_TRUNCATED;
		}
		u32 const next = peek16(b);
		if ((next >> 14) == 0x2) {           /* 10: end of block */
			b->pos += 2;
			return BUST_MDEC_OK;
		}
		int run, level;
		if ((next >> 10) == 0x1) {           /* 000001: escape */
			b->pos += 6;
			run = (int)take(b, 6);
			level = (s32)take(b, 10);
			if (level >= 512) {
				level -= 1024;
			}
		} else {
			vlc_slot const *const s = &vlc_lookup[next];
			if (!s->len) {
				return BUST_MDEC_BAD_CODE;
			}
			b->pos += s->len;
			run = s->run;
			level = s->level;
			if (take(b, 1)) {
				level = -level;
			}
		}
		k += run + 1;
		if (k > 63) {
			return BUST_MDEC_BAD_RUN;
		}
		if (level != 0) {
			s32 const v = level * (s32)quant[zigzag[k]] * qscale + 4;
			coef[zigzag[k]] = (s32)shr_floor(v, 3);
		}
	}
}

/* The two-pass integer IDCT: out[x + y*8] from coef[x + i*8] (column x). */
static void idct(s32 const coef[64], s32 out[64])
{
	s64 temp[64];
	for (int x = 0; x < 8; x++) {
		for (int y = 0; y < 8; y++) {
			s64 sum = 0;
			for (int i = 0; i < 8; i++) {
				sum += (s64)coef[x + i * 8] * cosine[y + i * 8];
			}
			temp[x + y * 8] = sum;
		}
	}
	for (int x = 0; x < 8; x++) {
		for (int y = 0; y < 8; y++) {
			s64 sum = 0;
			for (int i = 0; i < 8; i++) {
				sum += (s64)cosine[x + i * 8] * temp[i + y * 8];
			}
			out[x + y * 8] = clampi((s32)shr_round(sum, 32), -128, 127);
		}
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

static u32 rgb_pixel(s32 const y, s32 const cb, s32 const cr)
{
	s32 const yy = y + 128;
	s32 const r = yy + (s32)shr_round((s64)K_1_402 * cr, 16);
	s32 const g = yy + (s32)shr_round(-(s64)K_0_3437 * cb - (s64)K_0_7143 * cr, 16);
	s32 const bl = yy + (s32)shr_round((s64)K_1_772 * cb, 16);
	return 0xff000000u | ((u32)clampi(r, 0, 255) << 16)
		| ((u32)clampi(g, 0, 255) << 8) | (u32)clampi(bl, 0, 255);
}

bust_mdec_status bust_mdec_decode(u8 const *const data, size_t const size, int const width, int const height,
	u32 *const out)
{
	if (width <= 0 || height <= 0 || !data || !out) {
		return BUST_MDEC_BAD_HEADER;
	}
	memset(out, 0, (size_t)width * (size_t)height * sizeof(u32));
	for (size_t i = 0; i < (size_t)width * (size_t)height; i++) {
		out[i] = 0xff000000u;
	}
	int version = size >= 8 ? (int)rd16(data + 6) : 0;
	if (size < 8 || rd16(data + 2) != 0x3800 || (version != 2 && version != 3)) {
		return BUST_MDEC_BAD_HEADER;
	}
	s32 pred[3] = { 0, 0, 0 };   /* version 3's running DC: Cr, Cb, Y */
	int qscale = (int)rd16(data + 4);
	vlc_init();

	bits b = { data + 8, size - 8, 0 };
	int const mbw = (width + 15) / 16, mbh = (height + 15) / 16;
	for (int mx = 0; mx < mbw; mx++) {
		for (int my = 0; my < mbh; my++) {
			s32 blk[6][64], coef[64];
			for (int n = 0; n < 6; n++) {
				int comp = n < 2 ? n : 2;   /* blocks: Cr, Cb, then the four Y */
				bust_mdec_status st = read_block(&b, qscale, coef, version == 3 ? &pred[comp] : NULL, n < 2);
				if (st != BUST_MDEC_OK) {
					return st;
				}
				idct(coef, blk[n]);
			}
			/* blk: 0 = Cr, 1 = Cb, 2..5 = the four Y blocks. */
			for (int py = 0; py < 16; py++) {
				int const dy = my * 16 + py;
				if (dy >= height) {
					break;
				}
				for (int px = 0; px < 16; px++) {
					int const dx = mx * 16 + px;
					if (dx >= width) {
						break;
					}
					int const yb = 2 + (py >> 3) * 2 + (px >> 3);
					s32 const y = blk[yb][(py & 7) * 8 + (px & 7)];
					s32 const cb = blk[1][(py >> 1) * 8 + (px >> 1)];
					s32 const cr = blk[0][(py >> 1) * 8 + (px >> 1)];
					out[(size_t)dy * (size_t)width + (size_t)dx] = rgb_pixel(y, cb, cr);
				}
			}
		}
	}
	return BUST_MDEC_OK;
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
