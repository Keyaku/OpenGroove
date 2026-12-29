/* test_str.c — the MDEC decoder and the STR container.
 *
 * The first half needs no disc: bitstreams built by hand, with the pixels
 * worked out from the arithmetic in mdec.h. The second half decodes every
 * frame of every movie under <disc>/STR (raw sectors) when they are there. */
#include <stdio.h>
#include <string.h>

#include <dirent.h>

#include "../src/app/fmv.h"
#include "../src/format/assets.h"
#include "../src/format/mdec.h"
#include "../src/format/str.h"

static int failures;

#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

/* A bit writer for the stream's layout: 16-bit little-endian words, bits from
 * the top of each word. */
typedef struct {
	u8 buf[512];
	size_t bits;
} bw;

static void put(bw *const w, u32 const value, int const n)
{
	for (int i = n - 1; i >= 0; i--) {
		size_t const pos = w->bits++;
		size_t const word = pos / 16;
		int const bit = 15 - (int)(pos % 16);
		if ((value >> i) & 1) {
			u16 v = (u16)(w->buf[word * 2] | (w->buf[word * 2 + 1] << 8));
			v = (u16)(v | (1u << bit));
			w->buf[word * 2] = (u8)v;
			w->buf[word * 2 + 1] = (u8)(v >> 8);
		}
	}
}

/* The 8-byte header, then the blocks. */
static size_t frame_bytes(bw const *const w, u8 *const out, int const qscale)
{
	size_t const body = (w->bits + 15) / 16 * 2;
	out[0] = 0; out[1] = 0;
	out[2] = 0x00; out[3] = 0x38;
	out[4] = (u8)qscale; out[5] = 0;
	out[6] = 2; out[7] = 0;
	memcpy(out + 8, w->buf, body);
	return 8 + body;
}

static void put_block(bw *const w, int const dc)
{
	put(w, (u32)dc & 0x3ff, 10);
	put(w, 0x2, 2);   /* end of block */
}

/* ── the definition ───────────────────────────────────────────────────────────────────────────────────────────────
 * The decode as mdec.h states it, written out in full: every block's whole matrix summed twice in 64 bits, every
 * pixel's colour from 64-bit products. The decoder makes the same sums from fewer terms; its pixels are these. Version
 * 2 streams only. */

static u8 const ref_zigzag[64] = {
	 0,  1,  8, 16,  9,  2,  3, 10, 17, 24, 32, 25, 18, 11,  4,  5,
	12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13,  6,  7, 14, 21, 28,
	35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
	58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63
};
static u8 const ref_quant[64] = {
	 2, 16, 19, 22, 26, 27, 29, 34,
	16, 16, 22, 24, 27, 29, 34, 37,
	19, 22, 26, 27, 29, 34, 34, 38,
	22, 22, 26, 27, 29, 34, 37, 40,
	22, 26, 27, 29, 32, 35, 40, 48,
	26, 27, 29, 32, 35, 40, 48, 58,
	26, 27, 29, 34, 38, 46, 56, 69,
	27, 29, 35, 38, 46, 56, 69, 83
};
static s32 const ref_cosine[64] = {
	23170,  23170,  23170,  23170,  23170,  23170,  23170,  23170,
	32138,  27245,  18204,   6392,  -6393, -18205, -27246, -32139,
	30273,  12539, -12540, -30274, -30274, -12540,  12539,  30273,
	27245,  -6393, -32139, -18205,  18204,  32138,   6392, -27246,
	23170, -23171, -23171,  23170,  23170, -23171, -23171,  23170,
	18204, -32139,   6392,  27245, -27246,  -6393,  32138, -18205,
	12539, -30274,  30273, -12540, -12540,  30273, -30274,  12539,
	 6392, -18205,  27245, -32139,  32138, -27246,  18204,  -6393
};

typedef struct { u8 const *d; size_t size, pos; } ref_bits;

static u32 ref_word(ref_bits const *const b, size_t const i)
{
	return i * 2 + 1 < b->size ? (u32)(b->d[i * 2] | (b->d[i * 2 + 1] << 8)) : 0;
}

static u32 ref_peek16(ref_bits const *const b)
{
	u32 const hi = ref_word(b, b->pos / 16), lo = ref_word(b, b->pos / 16 + 1);
	return (((hi << 16) | lo) >> (16 - b->pos % 16)) & 0xffff;
}

static u32 ref_take(ref_bits *const b, int const n)
{
	u32 const v = ref_peek16(b) >> (16 - n);
	b->pos += (size_t)n;
	return v;
}

static s64 ref_floor(s64 const v, int const n) { return v >= 0 ? v >> n : ~(~v >> n); }
static s64 ref_round(s64 const v, int const n) { return ref_floor(v, n) + (ref_floor(v, n - 1) & 1); }
static s32 ref_clamp(s64 const v, s32 const lo, s32 const hi) { return v < lo ? lo : v > hi ? hi : (s32)v; }

static bust_mdec_status ref_block(ref_bits *const b, int const qscale, s32 out[64])
{
	s32 coef[64] = { 0 };
	s32 dc = (s32)ref_take(b, 10);
	if (dc >= 512) {
		dc -= 1024;
	}
	coef[0] = dc * ref_quant[0];
	for (int k = 0; ; ) {
		if (b->pos > b->size * 8) {
			return BUST_MDEC_TRUNCATED;
		}
		u32 const next = ref_peek16(b);
		if ((next >> 14) == 0x2) {
			b->pos += 2;
			break;
		}
		int run = 0, level = 0;
		if ((next >> 10) == 0x1) {
			b->pos += 6;
			run = (int)ref_take(b, 6);
			level = (int)ref_take(b, 10);
			if (level >= 512) {
				level -= 1024;
			}
		} else {
			int const len = bust_mdec_ac_read(next, &run, &level);
			if (!len) {
				return BUST_MDEC_BAD_CODE;
			}
			b->pos += (size_t)len;
			if (ref_take(b, 1)) {
				level = -level;
			}
		}
		k += run + 1;
		if (k > 63) {
			return BUST_MDEC_BAD_RUN;
		}
		if (level) {
			coef[ref_zigzag[k]] = (s32)ref_floor((s64)level * ref_quant[ref_zigzag[k]] * qscale + 4, 3);
		}
	}
	s64 temp[64];
	for (int x = 0; x < 8; x++) {
		for (int y = 0; y < 8; y++) {
			s64 sum = 0;
			for (int i = 0; i < 8; i++) {
				sum += (s64)coef[x + i * 8] * ref_cosine[y + i * 8];
			}
			temp[x + y * 8] = sum;
		}
	}
	for (int x = 0; x < 8; x++) {
		for (int y = 0; y < 8; y++) {
			s64 sum = 0;
			for (int i = 0; i < 8; i++) {
				sum += (s64)ref_cosine[x + i * 8] * temp[i + y * 8];
			}
			out[x + y * 8] = ref_clamp(ref_round(sum, 32), -128, 127);
		}
	}
	return BUST_MDEC_OK;
}

static bust_mdec_status ref_decode(u8 const *const data, size_t const size, int const width, int const height, u32 *const out)
{
	for (size_t i = 0; i < (size_t)width * (size_t)height; i++) {
		out[i] = 0xff000000u;
	}
	if (size < 8 || data[2] != 0x00 || data[3] != 0x38 || data[6] != 2 || data[7] != 0) {
		return BUST_MDEC_BAD_HEADER;
	}
	int const qscale = data[4] | (data[5] << 8);
	ref_bits b = { data + 8, size - 8, 0 };
	for (int mx = 0; mx < (width + 15) / 16; mx++) {
		for (int my = 0; my < (height + 15) / 16; my++) {
			s32 blk[6][64];
			for (int n = 0; n < 6; n++) {
				bust_mdec_status const st = ref_block(&b, qscale, blk[n]);
				if (st != BUST_MDEC_OK) {
					return st;
				}
			}
			for (int py = 0; py < 16 && my * 16 + py < height; py++) {
				for (int px = 0; px < 16 && mx * 16 + px < width; px++) {
					s64 const y = blk[2 + (py >> 3) * 2 + (px >> 3)][(py & 7) * 8 + (px & 7)] + 128;
					s64 const cb = blk[1][(py >> 1) * 8 + (px >> 1)], cr = blk[0][(py >> 1) * 8 + (px >> 1)];
					s32 const r = ref_clamp(y + ref_round(91893 * cr, 16), 0, 255);
					s32 const g = ref_clamp(y + ref_round(-22525 * cb - 46812 * cr, 16), 0, 255);
					s32 const bl = ref_clamp(y + ref_round(116224 * cb, 16), 0, 255);
					out[(size_t)(my * 16 + py) * (size_t)width + (size_t)(mx * 16 + px)] = 0xff000000u | ((u32)r << 16) | ((u32)g << 8) | (u32)bl;
				}
			}
		}
	}
	return BUST_MDEC_OK;
}

static u32 rnd_state = 0x13579bdfu;
static u32 rnd(void)
{
	rnd_state = rnd_state * 1664525u + 1013904223u;
	return rnd_state >> 8;
}

/* Whether the frame decoded as a texture's plane (bust_mdec_decode_rgba) differs from its pixels `argb` and their
 * status. */
static bool plane_differs(u8 const *const data, size_t const n, int const w, int const h, bust_mdec_status const status, u32 const *const argb)
{
	static u8 plane[48 * 48 * 4];
	memset(plane, 0x55, sizeof plane);
	if (bust_mdec_decode_rgba(data, n, w, h, plane) != status) {
		return true;
	}
	for (int i = 0; i < w * h; i++) {
		u8 const *const p = plane + (size_t)i * 4;
		if (((u32)p[3] << 24 | (u32)p[0] << 16 | (u32)p[1] << 8 | p[2]) != argb[i]) {
			return true;
		}
	}
	return false;
}

/* Frames of random blocks against the definition: every picture size around a macroblock's edge, every quantiser
 * scale, blocks from the DC alone to all 63 coefficients at the largest levels, table codes and escapes; then the same
 * frames cut short and with bits changed, where the status and the pixels decoded before the fault must be the same
 * too. */
static void test_definition(void)
{
	static int const sizes[][2] = { { 16, 16 }, { 32, 16 }, { 16, 48 }, { 40, 24 }, { 17, 1 }, { 1, 33 }, { 48, 48 } };
	static u32 got[48 * 48], want[48 * 48];
	static u8 data[8 + 9 * 6 * 64 * 4 + 64];
	int differ = 0, frames = 0, faults = 0, planes = 0;
	for (int round = 0; round < 3000; round++) {
		int const w = sizes[round % 7][0], h = sizes[round % 7][1], mbs = ((w + 15) / 16) * ((h + 15) / 16);
		int const qscale = round < 63 ? round + 1 : 1 + (int)(rnd() % 63);
		int const fill = (int)(rnd() % 5);   /* how full the blocks are */
		size_t bits = 0;
		memset(data, 0, sizeof data);
		u8 *const body = data + 8;
		for (int blk = 0; blk < mbs * 6; blk++) {
#define PUT(v, n) do { for (int q_ = (n) - 1; q_ >= 0; q_--, bits++) { if (((u32)(v) >> q_) & 1) { size_t const wd_ = bits / 16; int const bt_ = 15 - (int)(bits % 16); body[wd_ * 2 + (bt_ >> 3)] |= (u8)(1u << (bt_ & 7)); } } } while (0)
			PUT(rnd() & 0x3ff, 10);
			int k = 0;
			while (fill) {
				int const run = fill == 4 ? 0 : (int)(rnd() % (fill == 1 ? 40 : 6));
				if (k + run + 1 > 63) {
					break;
				}
				k += run + 1;
				int level = fill == 4 ? (rnd() & 1 ? 511 : -512) : (int)(rnd() % (fill == 3 ? 1024 : 16)) - (fill == 3 ? 512 : 8);
				u32 code = 0;
				int const len = level > 0 && level < 64 && (rnd() & 1) ? bust_mdec_ac_code(run, level, &code) : 0;
				if (len) {
					PUT(code, len);
					PUT(rnd() & 1, 1);
				} else {
					PUT(1, 6);
					PUT(run, 6);
					PUT((u32)level & 0x3ff, 10);
				}
			}
			PUT(2, 2);
#undef PUT
		}
		size_t const n = 8 + (bits + 15) / 16 * 2;
		data[3] = 0x38; data[4] = (u8)qscale; data[6] = 2;
		bust_mdec_status const a = bust_mdec_decode(data, n, w, h, got), b = ref_decode(data, n, w, h, want);
		differ += a != b || a != BUST_MDEC_OK || memcmp(got, want, (size_t)w * (size_t)h * sizeof(u32)) != 0;
		planes += plane_differs(data, n, w, h, a, got);
		frames++;
		/* cut short, then with a few bits changed */
		for (int fault = 0; fault < 4; fault++) {
			size_t m = n;
			if (fault == 0) {
				m = 8 + (rnd() % (n - 7)) / 2 * 2;
			} else {
				for (int k = 0; k < fault; k++) {
					data[8 + rnd() % (n - 8)] ^= (u8)(1u << (rnd() & 7));
				}
			}
			memset(got, 0x55, sizeof got);
			bust_mdec_status const fa = bust_mdec_decode(data, m, w, h, got), fb = ref_decode(data, m, w, h, want);
			differ += fa != fb || memcmp(got, want, (size_t)w * (size_t)h * sizeof(u32)) != 0;
			planes += plane_differs(data, m, w, h, fa, got);
			faults += fa != BUST_MDEC_OK;
		}
	}
	CHECK(differ == 0, "the decoder's pixels and status are the definition's (%d of %d frames and their faults differ)", differ, frames);
	CHECK(planes == 0, "a texture's plane of the same frame holds the same pixels and status (%d differ)", planes);
	CHECK(faults > 1000, "the faults were faults (%d)", faults);
}

int main(int const argc, char **const argv)
{
	test_definition();
	printf("test: the MDEC on hand-built streams\n");
	u32 px[16 * 16];
	u8 data[600];

	/* A macroblock of six empty blocks: every pixel is grey (Y = 0 + 128). */
	{
		bw w; memset(&w, 0, sizeof(w));
		for (int i = 0; i < 6; i++) {
			put_block(&w, 0);
		}
		size_t const n = frame_bytes(&w, data, 1);
		bust_mdec_status const st = bust_mdec_decode(data, n, 16, 16, px);
		CHECK(st == BUST_MDEC_OK, "an empty macroblock decodes (%s)", bust_mdec_status_name(st));
		int bad = 0;
		for (int i = 0; i < 256; i++) {
			if (px[i] != 0xff808080u) {
				bad++;
			}
		}
		CHECK(bad == 0, "every pixel is mid grey (%d are not, first %08x)", bad, px[0]);
	}

	/* The first Y block with a DC of +100: dequantised to 100 * 2 = 200, and
	 * the IDCT of a lone DC is 200 * 23170 * 23170 / 2^32 = 24.9995, rounded to
	 * 25, in the top-left 8x8 only: Y = 153. Chroma blocks are empty. */
	{
		bw w; memset(&w, 0, sizeof(w));
		put_block(&w, 0); put_block(&w, 0);          /* Cr, Cb */
		put_block(&w, 100);                          /* Y top-left */
		put_block(&w, 0); put_block(&w, 0); put_block(&w, 0);
		size_t const n = frame_bytes(&w, data, 1);
		bust_mdec_status st = bust_mdec_decode(data, n, 16, 16, px);
		CHECK(st == BUST_MDEC_OK, "a DC block decodes (%s)", bust_mdec_status_name(st));
		CHECK(px[0] == 0xff999999u, "top-left pixel %08x (want ff999999)", px[0]);
		CHECK(px[7 * 16 + 7] == 0xff999999u, "the block's far corner %08x", px[7 * 16 + 7]);
		CHECK(px[8] == 0xff808080u && px[8 * 16] == 0xff808080u, "the other three blocks stay grey");
	}

	/* A negative DC and the chroma: Cr DC = +64 gives Cr = 128 * 0.125 = 16, and
	 * red rises by 1.402 * 16 = 22.4 -> 22, green falls by 0.7143 * 16 = 11.4
	 * -> 11: (150, 117, 128). */
	{
		bw w; memset(&w, 0, sizeof(w));
		put_block(&w, 64); put_block(&w, 0);         /* Cr = +64, Cb = 0 */
		for (int i = 0; i < 4; i++) {
			put_block(&w, 0);
		}
		size_t n = frame_bytes(&w, data, 1);
		bust_mdec_decode(data, n, 16, 16, px);
		CHECK(px[0] == 0xff967580u, "chroma: pixel %08x (want ff967580: R 150, G 117, B 128)", px[0]);
		CHECK(px[255] == 0xff967580u, "chroma covers the whole macroblock (%08x)", px[255]);
	}

	/* An AC coefficient through the escape code: run 0, level 8 puts
	 * (8 * quant[1] = 16) * qscale 1 + 4 >> 3 = 16 at the second position;
	 * the picture is antisymmetric left to right. */
	{
		bw w; memset(&w, 0, sizeof(w));
		put_block(&w, 0); put_block(&w, 0);
		put(&w, 0, 10);                  /* Y: DC 0 */
		put(&w, 0x1, 6);                 /* escape */
		put(&w, 0, 6);                   /* run 0 */
		put(&w, 8, 10);                  /* level 8 */
		put(&w, 0x2, 2);
		put_block(&w, 0); put_block(&w, 0); put_block(&w, 0);
		size_t n = frame_bytes(&w, data, 1);
		bust_mdec_status st = bust_mdec_decode(data, n, 16, 16, px);
		CHECK(st == BUST_MDEC_OK, "an escaped AC decodes (%s)", bust_mdec_status_name(st));
		u8 const left = (u8)(px[3] >> 8), right = (u8)(px[4] >> 8);
		CHECK(left != 128 && (int)left + (int)right == 256, "antisymmetric about grey (%u, %u)", left, right);
		/* The same position by its table code: (run 0, level 7) is
		 * `0000001010` then the sign. It dequantises to (7 * 16 + 4) >> 3 = 14, and
		 * the IDCT puts 14 * 23170 * 32138 / 2^32 = 2.43, rounded to 2, at the
		 * left edge and -2 at the right: grey 130 and 126. */
		bw v; memset(&v, 0, sizeof(v));
		put_block(&v, 0); put_block(&v, 0);
		put(&v, 0, 10); put(&v, 0x00a, 10); put(&v, 0, 1); put(&v, 0x2, 2);   /* DC 0, (0,7), +, end */
		put_block(&v, 0); put_block(&v, 0); put_block(&v, 0);
		n = frame_bytes(&v, data, 1);
		st = bust_mdec_decode(data, n, 16, 16, px);
		CHECK(st == BUST_MDEC_OK, "a table-coded AC decodes (%s)", bust_mdec_status_name(st));
		CHECK(px[0] == 0xff828282u, "left edge %08x (want grey 130)", px[0]);
		CHECK(px[7] == 0xff7e7e7eu, "right edge %08x (want grey 126)", px[7]);
	}

	/* The failure modes. */
	{
		bw w; memset(&w, 0, sizeof(w));
		for (int i = 0; i < 6; i++) {
			put_block(&w, 0);
		}
		size_t const n = frame_bytes(&w, data, 1);
		CHECK(bust_mdec_decode(data, 4, 16, 16, px) == BUST_MDEC_BAD_HEADER, "a short stream has no header");
		data[3] = 0x37;
		CHECK(bust_mdec_decode(data, n, 16, 16, px) == BUST_MDEC_BAD_HEADER, "the magic is checked");
		data[3] = 0x38; data[6] = 4;
		CHECK(bust_mdec_decode(data, n, 16, 16, px) == BUST_MDEC_BAD_HEADER, "versions 2 and 3 only");
	}

	/* Version 3 (NTSC-U's 989STUDI.STR): the DCs are size codes and differences on running sums, 4 times the 10-bit DC.
	 * Cr and Cb size 0 (chroma "00"), Y1 size 3 "101" with +5 "101", Y2..Y4 size 0 (luma "100"): Y's DC 20 in all four,
	 * as a version 2 macroblock writes it. */
	{
		bw w; memset(&w, 0, sizeof(w));
		put(&w, 0x0, 2); put(&w, 0x2, 2);   /* Cr */
		put(&w, 0x0, 2); put(&w, 0x2, 2);   /* Cb */
		put(&w, 0x5, 3); put(&w, 0x5, 3); put(&w, 0x2, 2);
		for (int i = 0; i < 3; i++) {
			put(&w, 0x4, 3); put(&w, 0x2, 2);
		}
		u8 v3[600];
		size_t const n3 = frame_bytes(&w, v3, 1);
		v3[6] = 3;
		u32 p3[16 * 16];
		CHECK(bust_mdec_decode(v3, n3, 16, 16, p3) == BUST_MDEC_OK, "a version 3 macroblock decodes");
		bw w2; memset(&w2, 0, sizeof(w2));
		put_block(&w2, 0); put_block(&w2, 0);
		for (int i = 0; i < 4; i++) {
			put_block(&w2, 20);
		}
		size_t const n2 = frame_bytes(&w2, data, 1);
		CHECK(bust_mdec_decode(data, n2, 16, 16, px) == BUST_MDEC_OK && !memcmp(px, p3, sizeof px), "version 3's DC sums as version 2's DC");
		data[6] = 2;
		CHECK(bust_mdec_decode(data, 8 + 4, 16, 16, px) == BUST_MDEC_TRUNCATED, "a cut stream is truncated");
		/* A code that is not in the table: 0000 0000 0000 0000 after a DC. */
		bw z; memset(&z, 0, sizeof(z));
		put_block(&z, 0); put_block(&z, 0); put(&z, 0, 10); put(&z, 0, 16);
		size_t n = frame_bytes(&z, data, 1);
		CHECK(bust_mdec_decode(data, n, 16, 16, px) == BUST_MDEC_BAD_CODE, "an unknown code is reported");
	}

	/* The movies, when the disc has them. */
	char const *const disc = argc > 1 ? argv[1] : "";
	char dir[1024];
	snprintf(dir, sizeof(dir), "%s/STR", disc);
	DIR *const d = disc[0] ? opendir(dir) : NULL;
	if (!d) {
		printf("test: the movies SKIP (no %s)\n", dir);
	} else {
		printf("test: the movies in %s\n", dir);
		struct dirent *e;
		int movies = 0;
		while ((e = readdir(d))) {
			size_t const len = strlen(e->d_name);
			if (len < 5 || strcmp(e->d_name + len - 4, ".STR")) {
				continue;
			}
			char path[1100];
			snprintf(path, sizeof(path), "%s/%s", dir, e->d_name);
			bust_str *s = bust_str_open(path);
			CHECK(s != NULL, "%s opens", e->d_name);
			if (!s) {
				continue;
			}
			movies++;
			bust_str_frame f;
			u32 expect = 1, frames = 0;
			u32 *const pix = bust_alloc(320 * 240 * sizeof(u32)), *const ref_pix = bust_alloc(320 * 240 * sizeof(u32));
			int errors = 0, bad_order = 0, off_definition = 0;
			while (bust_str_next_frame(s, &f)) {
				if (f.number != expect) {
					bad_order++;
				}
				expect = f.number + 1;
				frames++;
				if (bust_mdec_decode(f.bits, f.size, f.width, f.height, pix) != BUST_MDEC_OK) {
					errors++;
				}
				if (f.width == 320 && f.height == 240 && f.size >= 8 && f.bits[6] == 2) {
					off_definition += ref_decode(f.bits, f.size, f.width, f.height, ref_pix) != BUST_MDEC_OK
						|| memcmp(pix, ref_pix, 320 * 240 * sizeof(u32)) != 0;
				}
				CHECK(f.width == 320 && f.height == 240, "%s frame %u is %dx%d", e->d_name, f.number, f.width, f.height);
			}
			CHECK(frames > (strcmp(e->d_name, "989STUDI.STR") ? 300u : 30u), "%s has %u frames", e->d_name, frames);   /* NTSC-U's logo: 80, version 3 */
			CHECK(errors == 0, "%s: %d frames do not decode", e->d_name, errors);
			CHECK(off_definition == 0, "%s: %d frames are not the definition's pixels", e->d_name, off_definition);
			bust_free(ref_pix);
			CHECK(bad_order == 0, "%s: %d frames out of order or missing", e->d_name, bad_order);
			u32 af = 0, rate = 0;
			s16 *pcm = bust_str_decode_audio(s, &af, &rate);
			CHECK(pcm && rate == 37800, "%s has 37.8 kHz audio", e->d_name);
			/* Audio and video run the same length: within a second. */
			double const secs = (double)bust_str_sector_count(s) / BUST_STR_SECTORS_PER_SECOND;
			CHECK(pcm && (double)af / rate > secs - 2.0 && (double)af / rate < secs + 1.0,
				"%s audio %.1f s against %.1f s of sectors", e->d_name, pcm ? (double)af / rate : 0.0, secs);
			printf("  %s: %u frames, %.1f s, no errors\n", e->d_name, frames, secs);
			bust_free(pcm);
			bust_free(pix);
			bust_str_close(s);
		}
		closedir(d);
		CHECK(movies > 0, "no movies found in %s", dir);
		/* From memory, as the pack hands it over (bust_assets_read + bust_str_open_owned): the same frames and audio. */
		bust_assets *as = bust_assets_open(disc);
		size_t n = 0;
		u8 *movie = bust_assets_read(as, "STR/FRIE_END.STR", &n);
		bust_str *const m = bust_str_open_owned(movie, n);
		char fpath[1100];
		snprintf(fpath, sizeof(fpath), "%s/FRIE_END.STR", dir);
		bust_fmv_stats sa, sb;
		bool const oa = bust_fmv_play(fpath, NULL, NULL, &sa), ob = m && bust_fmv_play_str(m, NULL, NULL, NULL, &sb);
		CHECK(oa && ob && sa.frames == sb.frames && sa.audio_frames == sb.audio_frames && sb.errors == 0,
			"FRIE_END from memory: %u / %u frames, %u / %u audio", sa.frames, ob ? sb.frames : 0, sa.audio_frames, ob ? sb.audio_frames : 0);
		bust_str_close(m);
		bust_assets_close(as);
	}

	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
