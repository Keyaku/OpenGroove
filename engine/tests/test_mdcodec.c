/* test_mdcodec.c — a movie's MDEC frames through their coder (pack/mdcodec.h) and a movie's entry (pack/movie.h).
 *
 * Without a disc: frames built here (table codes, escapes, the end code, a repeated frame, another picture size) come
 * back byte for byte and a repeated frame costs next to nothing; the frames the coder refuses are refused and leave the
 * stream whole; what follows the last block comes back when it is not the end code; a damaged stream ends in a refusal
 * or in bytes, never outside its buffers; a movie file built here (frames over several sectors, a sound sector between
 * them, a refused frame, a sector off the rule) comes back byte for byte. With <disc>: every movie under STR comes
 * back byte for byte, a quarter smaller at least than its packed form deflated would be, and its unpacking's time is
 * printed; and a player's reader over the entry (the frames decoded ahead by a thread) gives the frames and the sound
 * of the file's own sectors. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <dirent.h>

#include "../src/format/mdec.h"
#include "../src/format/str.h"
#include "../src/pack/cdsector.h"
#include "../src/pack/deflate.h"
#include "../src/pack/mdcodec.h"
#include "../src/pack/movie.h"

static int failures;

#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

static u32 seed = 11;
static u32 rnd(void) { seed = seed * 1664525u + 1013904223u; return seed >> 8; }

/* ── frames built here ───────────────────────────────────────────────────────────────────────────────────────────── */

typedef struct { u8 *d; size_t pos; } bitw;

static void put(bitw *w, u32 v, int n)
{
	for (int i = n - 1; i >= 0; i--, w->pos++) {
		if (v >> i & 1) {
			size_t const word = w->pos >> 4, bit = w->pos & 15;
			w->d[word * 2 + (bit < 8 ? 1 : 0)] |= (u8)(0x80 >> (bit & 7));
		}
	}
}

static void put_ac(bitw *w, int run, int level)
{
	u32 code;
	int const len = bust_mdec_ac_code(run, abs(level), &code);
	if (len) {
		put(w, code, len); put(w, level < 0, 1);
	} else {
		put(w, 1, 6); put(w, (u32)run, 6); put(w, (u32)level & 1023, 10);
	}
}

/* A frame of width x height in `out` (cleared, `cap` bytes): every block a DC near `dc` and coefficients by `busy`
 * (0: none); the end code; its length (even). `vary` moves the values from one call to the next. */
static size_t build(u8 *const out, size_t const cap, int const width, int const height, int const dc, int const busy, bool const vary)
{
	memset(out, 0, cap);
	wr16(out, 0x1234); wr16(out + 2, 0x3800); wr16(out + 4, 3); wr16(out + 6, 2);
	bitw w = { out + 8, 0 };
	int const blocks = ((width + 15) / 16) * ((height + 15) / 16) * 6;
	for (int b = 0; b < blocks; b++) {
		int v = dc + (vary ? (int)(rnd() % 9) - 4 : b % 5);
		put(&w, (u32)v & 1023, 10);
		int k = 0;
		for (int i = 0; i < busy; i++) {
			int const run = vary ? (int)(rnd() % 4) : i % 3;
			if (k + run + 1 > 63) {
				break;
			}
			k += run + 1;
			int level = vary ? (int)(rnd() % 7) - 3 : (i & 1 ? -2 : 1);
			if (i == 2) {
				level = b & 1 ? 300 : -512;   /* escapes */
			}
			if (i == 3) {
				level = 45;                    /* past the table's levels for a run */
			}
			if (!level) {
				level = 1;
			}
			put_ac(&w, run, level);
		}
		put(&w, 2, 2);
	}
	put(&w, 0x1ff, 10);
	size_t const n = 8 + ((w.pos + 15) / 16) * 2 + 6;   /* some zeros after it */
	if (n > cap) {
		printf("FAIL: the built frame does not fit\n"); failures++; return 8;
	}
	return n;
}

enum { CAP = 1 << 16 };

static void test_built(void)
{
	printf("test: frames built here\n");
	enum { N = 9 };
	static u8 fr[N][CAP], back[CAP];
	size_t len[N];
	int w[N], h[N];
	for (int i = 0; i < N; i++) {
		w[i] = 48; h[i] = 32;
	}
	len[0] = build(fr[0], CAP, 48, 32, 20, 6, false);
	len[1] = build(fr[1], CAP, 48, 32, 20, 6, false);    /* the same again */
	len[2] = build(fr[2], CAP, 48, 32, -200, 9, true);
	len[3] = build(fr[3], CAP, 48, 32, 500, 0, false);   /* DCs alone, at the top of the range */
	len[4] = build(fr[4], CAP, 48, 32, -510, 30, true);
	w[5] = 40; h[5] = 24;                                 /* another picture: 3 x 2 macroblocks */
	len[5] = build(fr[5], CAP, 40, 24, 0, 5, true);
	w[6] = 40; h[6] = 24;
	len[6] = build(fr[6], CAP, 40, 24, 3, 5, true);
	len[7] = build(fr[7], CAP, 48, 32, 20, 6, false);
	memcpy(fr[8], fr[7], CAP); len[8] = len[7];

	bust_mdc *c = bust_mdc_new();
	size_t at[N + 1] = { 0 };
	for (int i = 0; i < N; i++) {
		CHECK(bust_mdc_encode_frame(c, fr[i], len[i], w[i], h[i]), "frame %d is taken", i);
	}
	size_t n = 0;
	u8 *s = bust_mdc_encode_end(c, &n);
	bust_mdc_free(c);
	CHECK(s && n, "the stream ends");
	if (!s) {
		return;
	}
	size_t total = 0;
	for (int i = 0; i < N; i++) {
		total += len[i];
	}
	CHECK(n < total, "the stream is shorter than its frames (%u of %u)", (unsigned)n, (unsigned)total);
	(void)at;
	c = bust_mdc_new();
	bust_mdc_decode_begin(c, s, n);
	for (int i = 0; i < N; i++) {
		memset(back, 0xaa, CAP);
		bool const ok = bust_mdc_decode_frame(c, w[i], h[i], back, len[i]);
		CHECK(ok && !memcmp(back, fr[i], len[i]), "frame %d comes back byte for byte", i);
		CHECK(back[len[i]] == 0xaa, "frame %d: nothing written past its length", i);
	}
	bust_mdc_free(c);
	bust_free(s);

	/* a frame repeated costs next to nothing */
	c = bust_mdc_new();
	bust_mdc_encode_frame(c, fr[2], len[2], 48, 32);
	u8 *one = bust_mdc_encode_end(c, &n);
	bust_mdc_free(c);
	c = bust_mdc_new();
	for (int i = 0; i < 20; i++) {
		bust_mdc_encode_frame(c, fr[2], len[2], 48, 32);
	}
	size_t n20 = 0;
	u8 *twenty = bust_mdc_encode_end(c, &n20);
	bust_mdc_free(c);
	CHECK(one && twenty && n20 < n + 200, "nineteen repeats of a frame cost %d bytes", (int)(n20 - n));
	bust_free(one);
	bust_free(twenty);
}

static void test_refused(void)
{
	printf("test: the frames the coder refuses, and what follows the last block\n");
	static u8 good[CAP], bad[CAP], back[CAP];
	size_t const n = build(good, CAP, 32, 16, 10, 4, false);
	bust_mdc *c = bust_mdc_new();
	CHECK(bust_mdc_encode_frame(c, good, n, 32, 16), "a frame is taken");

	memcpy(bad, good, CAP); wr16(bad + 6, 3);
	CHECK(!bust_mdc_encode_frame(c, bad, n, 32, 16), "version 3 is refused");
	memcpy(bad, good, CAP); wr16(bad + 2, 0x3801);
	CHECK(!bust_mdc_encode_frame(c, bad, n, 32, 16), "another header word is refused");
	CHECK(!bust_mdc_encode_frame(c, good, n - 1, 32, 16), "an odd length is refused");
	CHECK(!bust_mdc_encode_frame(c, good, 40, 32, 16), "a frame cut short is refused");
	CHECK(!bust_mdc_encode_frame(c, good, n, 64, 64), "a frame without its picture's blocks is refused");
	/* twelve blocks whose first holds an escape where the table has a code, then a level of zero */
	for (int kind = 0; kind < 2; kind++) {
		memset(bad, 0, CAP);
		wr16(bad + 2, 0x3800); wr16(bad + 6, 2);
		bitw w = { bad + 8, 0 };
		for (int b = 0; b < 12; b++) {
			put(&w, 5, 10);
			if (b == 0) {
				put(&w, 1, 6); put(&w, 0, 6); put(&w, kind ? 0 : 1, 10);
			}
			put(&w, 2, 2);
		}
		put(&w, 0x1ff, 10);
		CHECK(!bust_mdc_encode_frame(c, bad, 8 + ((w.pos + 15) / 16) * 2, 32, 16), kind ? "a level of zero is refused" : "an escape where the table has a code is refused");
	}

	/* what follows the last block, when it is not the end code and zeros: other bits; nothing at all */
	static u8 odd[CAP], bare[CAP];
	memset(odd, 0, CAP);
	wr16(odd + 2, 0x3800); wr16(odd + 4, 7); wr16(odd + 6, 2);
	bitw w = { odd + 8, 0 };
	for (int b = 0; b < 12; b++) {
		put(&w, (u32)(b - 6) & 1023, 10); put_ac(&w, 2, -3); put(&w, 2, 2);
	}
	memcpy(bare, odd, CAP);
	size_t const bare_n = 8 + ((w.pos + 15) / 16) * 2;
	for (int i = 0; i < 70; i++) {
		put(&w, rnd() & 1, 1);
	}
	size_t const odd_n = 8 + ((w.pos + 15) / 16) * 2;
	CHECK(bust_mdc_encode_frame(c, odd, odd_n, 32, 16), "a frame with other bits after its blocks is taken");
	CHECK(bust_mdc_encode_frame(c, bare, bare_n, 32, 16), "a frame that ends with its last block is taken");
	CHECK(bust_mdc_encode_frame(c, good, n, 32, 16), "and a frame after them");
	size_t sn = 0;
	u8 *s = bust_mdc_encode_end(c, &sn);
	bust_mdc_free(c);
	c = bust_mdc_new();
	bust_mdc_decode_begin(c, s, sn);
	CHECK(bust_mdc_decode_frame(c, 32, 16, back, n) && !memcmp(back, good, n), "the frame before the refusals comes back");
	CHECK(bust_mdc_decode_frame(c, 32, 16, back, odd_n) && !memcmp(back, odd, odd_n), "the other bits come back");
	CHECK(bust_mdc_decode_frame(c, 32, 16, back, bare_n) && !memcmp(back, bare, bare_n), "the bare frame comes back");
	CHECK(bust_mdc_decode_frame(c, 32, 16, back, n) && !memcmp(back, good, n), "the frame after them comes back");
	bust_mdc_free(c);

	/* the same stream into a length too short for the frame: a refusal, and the coder stays refused */
	c = bust_mdc_new();
	bust_mdc_decode_begin(c, s, sn);
	memset(back, 0xaa, CAP);
	CHECK(!bust_mdc_decode_frame(c, 32, 16, back, 16) && back[16] == 0xaa, "a frame that does not fit its length is refused");
	CHECK(!bust_mdc_decode_frame(c, 32, 16, back, n), "and the stream after it");
	bust_mdc_free(c);
	bust_free(s);
}

static void test_damaged(void)
{
	printf("test: damaged streams\n");
	static u8 junk[4096], out[CAP + 16];
	int decoded = 0;
	for (int round = 0; round < 200; round++) {
		size_t const n = 1 + rnd() % sizeof junk;
		for (size_t i = 0; i < n; i++) {
			junk[i] = (u8)(round & 1 ? rnd() : rnd() % 3 ? 0 : 0xff);
		}
		bust_mdc *const c = bust_mdc_new();
		bust_mdc_decode_begin(c, junk, n);
		size_t const len = 8 + 2 * (rnd() % 2000);
		memset(out, 0x55, sizeof out);
		for (int f = 0; f < 4; f++) {
			if (bust_mdc_decode_frame(c, 16 + (int)(rnd() % 64), 16 + (int)(rnd() % 64), out, len)) {
				decoded++;
			}
		}
		CHECK(out[len] == 0x55 && out[CAP + 15] == 0x55, "round %d: nothing written past the frame's length", round);
		bust_mdc_free(c);
	}
	printf("  %d frames came out of the noise\n", decoded);
}

/* ── a movie's file ──────────────────────────────────────────────────────────────────────────────────────────────── */

/* Sectors by the rule from a hand-written packed form (as test_cdsector.c): `kinds` says each one's form (0: Form 1). */
static u8 *sectors_make(u8 const *kinds, u32 n)
{
	u8 *form = bust_calloc(1, 8 + (size_t)n * (1 + 4 + 2324) + 4), *p = form;
	memcpy(p, "CDS1", 4); wr32(p + 4, n); p += 8;
	for (u32 i = 0; i < n; i++) {
		*p++ = (u8)((kinds[i] ? 0x08 : 0) | (i == 0 ? 0x02 : 0));
	}
	*p++ = 0x00; *p++ = 0x02; *p++ = 0x00; *p++ = 0x02;
	for (u32 i = 0; i < n; i++) {
		*p++ = 1; *p++ = 1; *p++ = (u8)(kinds[i] ? 0x64 : 0x48); *p++ = (u8)(kinds[i] ? 1 : 0);
	}
	for (u32 i = 0; i < n; i++) {
		p += kinds[i] ? 2324 : 2048;
	}
	size_t raw_n = 0;
	u8 *raw = bust_cds_unpack(form, (size_t)(p - form), true, &raw_n);
	bust_free(form);
	return raw;
}

/* The sums of a Form 1 sector whose data was written after sectors_make: through a pack and unpack of that one sector
 * with its sums dropped. */
static void sums_again(u8 *sector)
{
	memset(sector + 0x818, 0, 280);
	u8 form[8 + 1 + 8 + 2048], *p = form;
	memcpy(p, "CDS1", 4); wr32(p + 4, 1); p += 8;
	*p++ = 0x02;
	memcpy(p, sector + 12, 8); p += 8;
	memcpy(p, sector + 24, 2048); p += 2048;
	size_t n = 0;
	u8 *one = bust_cds_unpack(form, (size_t)(p - form), true, &n);
	if (one) {
		memcpy(sector, one, BUST_CD_SECTOR);
	}
	bust_free(one);
}

static void chunk_write(u8 *sector, u32 const chunk, u32 const chunks, u32 frame, u32 const size, u8 const *const bits)
{
	u8 *const d = sector + 24;
	wr16(d, 0x0160); wr16(d + 2, 0x8001); wr16(d + 4, (u16)chunk); wr16(d + 6, (u16)chunks);
	wr32(d + 8, frame); wr32(d + 12, size); wr16(d + 16, 128); wr16(d + 18, 96);
	memcpy(d + 20, bits, 8);
	size_t const from = (size_t)chunk * 2016, n = size > from ? (size - from > 2016 ? 2016 : size - from) : 0;
	memcpy(d + 32, bits + from, n);
	sums_again(sector);
}

static void test_movie(void)
{
	printf("test: a movie's file built here\n");
	/* five frames of 128 x 96 over three sectors each, a sound sector after every second video sector; the fourth
	 * frame is one the coder refuses */
	enum { FRAMES = 5, CH = 3 };
	u8 kinds[64];
	u32 n = 0, where[FRAMES][CH];
	for (int f = 0; f < FRAMES; f++) {
		for (int k = 0; k < CH; k++) {
			where[f][k] = n; kinds[n++] = 0;
			if ((f * CH + k) & 1) {
				kinds[n++] = 1;
			}
		}
	}
	kinds[n++] = 0;   /* a last Form 1 sector that is no chunk */
	u8 *raw = sectors_make(kinds, n);
	CHECK(raw != NULL, "the sectors are made");
	if (!raw) {
		return;
	}
	static u8 fr[CAP];
	for (u32 f = 0; f < FRAMES; f++) {
		size_t len = build(fr, CAP, 128, 96, (int)f * 30 - 60, 14, f != 1);
		CHECK(len > 2 * 2016 && len <= 3 * 2016, "a built frame spans three sectors (%u bytes)", (unsigned)len);
		if (f == 3) {
			wr16(fr + 6, 3);
		}
		for (u32 k = 0; k < CH; k++) {
			chunk_write(raw + (size_t)where[f][k] * BUST_CD_SECTOR, k, CH, f + 1, (u32)len, fr);
		}
	}
	for (u32 i = 0; i < n; i++) {
		if (kinds[i]) {
			for (int k = 0; k < 2324; k++) {
				raw[(size_t)i * BUST_CD_SECTOR + 24 + k] = (u8)rnd();
			}
		}
	}
	raw[(size_t)where[4][1] * BUST_CD_SECTOR + 0x818] ^= 1;   /* a sum off by a bit, in a coded frame's sector */

	size_t mn = 0, cn = 0, bn = 0;
	u8 *mov = bust_movie_pack(raw, n, &mn);
	u8 *cds = bust_cds_pack(raw, n, &cn);
	CHECK(mov && bust_movie_is(mov, mn) && !bust_cds_is(mov, mn), "the file packs as a movie");
	CHECK(mov && cds && mn + 4 * 2016 < cn, "four frames' bitstreams are coded (%u bytes, the packed form %u)", (unsigned)mn, (unsigned)cn);
	u8 *back = mov ? bust_movie_unpack(mov, mn, true, &bn) : NULL;
	CHECK(back && bn == (size_t)n * BUST_CD_SECTOR && !memcmp(back, raw, bn), "the file comes back byte for byte");
	bust_free(back);
	back = mov ? bust_movie_unpack(mov, mn, false, &bn) : NULL;
	bool data_same = back != NULL;
	for (u32 i = 0; back && i < n; i++) {
		data_same = data_same && !memcmp(back + (size_t)i * BUST_CD_SECTOR + 12, raw + (size_t)i * BUST_CD_SECTOR + 12, 12 + 2048);
	}
	CHECK(data_same, "without the sums the data is the same");
	bust_free(back);
	back = cds ? bust_movie_unpack(cds, cn, true, &bn) : NULL;
	CHECK(back && bn == (size_t)n * BUST_CD_SECTOR && !memcmp(back, raw, bn), "a packed form alone unpacks as a movie's entry");
	bust_free(back);
	/* cut short, and a length that lies */
	if (mov) {
		CHECK(!bust_movie_unpack(mov, mn - 1, true, &bn), "an entry cut short is refused");
		CHECK(!bust_movie_unpack(mov, 11, true, &bn), "an entry of 11 bytes is refused");
		wr32(mov + 8, rd32(mov + 8) + 1);
		CHECK(!bust_movie_unpack(mov, mn, true, &bn), "a stream length that lies is refused");
		wr32(mov + 8, rd32(mov + 8) - 1);
		/* the stream damaged: a refusal or other bytes, no more */
		for (int round = 0; round < 50; round++) {
			u8 *copy = bust_alloc(mn);
			memcpy(copy, mov, mn);
			size_t const stream = 12 + rd32(mov + 4);
			for (int k = 0; k < 8; k++) {
				copy[stream + rnd() % (mn - stream)] ^= (u8)(1 << (rnd() & 7));
			}
			back = bust_movie_unpack(copy, mn, false, &bn);
			bust_free(back);
			bust_free(copy);
		}
	}
	/* a file with no frame the coder takes is the packed form */
	for (u32 k = 0; k < n; k++) {
		if (!kinds[k]) {
			raw[(size_t)k * BUST_CD_SECTOR + 24] ^= 0xff; sums_again(raw + (size_t)k * BUST_CD_SECTOR);
		}
	}
	size_t pn = 0;
	u8 *plain = bust_movie_pack(raw, n, &pn);
	CHECK(plain && bust_cds_is(plain, pn), "a file without frames packs as the packed form alone");
	back = plain ? bust_movie_unpack(plain, pn, true, &bn) : NULL;
	CHECK(back && !memcmp(back, raw, bn), "and comes back");
	bust_free(back);
	bust_free(plain);
	bust_free(mov);
	bust_free(cds);
	bust_free(raw);
}

static double now_ms(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (double)ts.tv_sec * 1e3 + (double)ts.tv_nsec / 1e6;
}

/* A player's reader over the entry beside one over the sectors: the same frames in the same places, the same sound.
 * Takes both buffers. The time to the first frame, in ms; -1 when they differ. */
static double same_frames(u8 *const entry, size_t const entry_n, u8 *raw, size_t const raw_n)
{
	double const t = now_ms();
	bust_str *a = bust_str_open_entry(entry, entry_n), *b = bust_str_open_owned(raw, raw_n);
	bool same = a && b && bust_str_sector_count(a) == bust_str_sector_count(b);
	double first = -1;
	bust_str_frame fa, fb;
	u32 frames = 0;
	while (same && bust_str_next_frame(b, &fb)) {
		same = bust_str_next_frame(a, &fa) && fa.number == fb.number && fa.first_sector == fb.first_sector && fa.width == fb.width
			&& fa.height == fb.height && fa.size == fb.size && !memcmp(fa.bits, fb.bits, fa.size);
		if (!frames++) {
			first = now_ms() - t;
		}
	}
	if (same) {
		same = !bust_str_next_frame(a, &fa) && frames > 0;
	}
	u32 na = 0, nb = 0, ra = 0, rb = 0;
	s16 *pa = a ? bust_str_decode_audio(a, &na, &ra) : NULL, *pb = b ? bust_str_decode_audio(b, &nb, &rb) : NULL;
	same = same && pa && pb && na == nb && ra == rb && !memcmp(pa, pb, (size_t)na * 2 * sizeof(s16));
	bust_free(pa);
	bust_free(pb);
	/* closed while the thread is still at work: a second reader, shut at once */
	bust_str_close(a);
	bust_str_close(b);
	return same ? first : -1;
}

/* ── the disc's movies ───────────────────────────────────────────────────────────────────────────────────────────── */

static void test_disc(char const *const disc)
{
	printf("test: the disc's movies\n");
	char path[1024];
	snprintf(path, sizeof path, "%s/STR", disc);
	DIR *const dir = opendir(path);
	if (!dir) {
		printf("skip: no %s\n", path); return;
	}
	unsigned long long raw_total = 0, old_total = 0, new_total = 0;
	double pack_ms = 0, unpack_ms = 0, worst_ms = 0, first_ms = 0;
	int files = 0;
	for (struct dirent *e; (e = readdir(dir)) != NULL; ) {
		if (e->d_name[0] == '.') {
			continue;
		}
		char full[1300];
		snprintf(full, sizeof full, "%s/%s", path, e->d_name);
		FILE *const f = fopen(full, "rb");
		if (!f) {
			continue;
		}
		fseek(f, 0, SEEK_END);
		long const n = ftell(f);
		fseek(f, 0, SEEK_SET);
		u8 *raw = n > 0 && n % BUST_CD_SECTOR == 0 ? bust_alloc((size_t)n) : NULL;
		if (raw && fread(raw, 1, (size_t)n, f) == (size_t)n) {
			u32 const sectors = (u32)(n / BUST_CD_SECTOR);
			size_t mn = 0, cn = 0, bn = 0, dn = 0;
			double t = now_ms();
			u8 *mov = bust_movie_pack(raw, sectors, &mn);
			pack_ms += now_ms() - t;
			u8 *cds = bust_cds_pack(raw, sectors, &cn);
			CHECK(mov && !bust_cds_is(mov, mn), "movie %d packs with its frames coded", files);
			/* the entry as the pack stores it, beside the packed form as it was stored */
			u8 *z = cds ? bust_deflate(cds, cn, &dn) : NULL;
			old_total += dn;
			bust_free(z);
			z = mov ? bust_deflate(mov, mn, &dn) : NULL;
			new_total += dn;
			bust_free(z);
			u8 *back = mov ? bust_movie_unpack(mov, mn, true, &bn) : NULL;
			CHECK(back && bn == (size_t)n && !memcmp(back, raw, bn), "movie %d comes back byte for byte", files);
			bust_free(back);
			t = now_ms();
			back = mov ? bust_movie_unpack(mov, mn, false, &bn) : NULL;
			double const ms = now_ms() - t;
			unpack_ms += ms;
			if (ms > worst_ms) {
				worst_ms = ms;
			}
			bust_free(back);
			if (mov) {
				/* a reader opened and shut at once, its thread still at work; then one read to the end */
				u8 *const copy = bust_alloc(mn);
				memcpy(copy, mov, mn);
				bust_str_close(bust_str_open_entry(copy, mn));
				double const first = same_frames(mov, mn, raw, (size_t)n);
				mov = NULL;
				raw = NULL;
				CHECK(first >= 0, "movie %d: a player's reader over the entry gives the file's frames and sound", files);
				if (first > first_ms) {
					first_ms = first;
				}
			}
			bust_free(mov);
			bust_free(cds);
			raw_total += (unsigned long long)n;
			files++;
		}
		bust_free(raw);
		fclose(f);
	}
	closedir(dir);
	printf("  %d movies, %.1f MB of sectors: %.2f MB deflated as packed forms, %.2f MB with the frames coded\n", files,
		(double)raw_total / 1e6, (double)old_total / 1e6, (double)new_total / 1e6);
	printf("  packing %.0f ms, unpacking %.0f ms (the longest movie %.0f ms); a player's first frame after %.1f ms at most\n", pack_ms, unpack_ms, worst_ms, first_ms);
	CHECK(files == 0 || new_total * 4 < old_total * 3, "the movies are a quarter smaller at least");
}

int main(int const argc, char **const argv)
{
	test_built();
	test_refused();
	test_damaged();
	test_movie();
	if (argc > 1 && argv[1][0]) {
		test_disc(argv[1]);
	}
	if (failures) {
		printf("\n%d check(s) FAILED\n", failures); return 1;
	}
	printf("\nall tests PASSED\n");
	return 0;
}
