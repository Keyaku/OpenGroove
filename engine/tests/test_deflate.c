/* test_deflate.c — CRC-32 / Adler-32 against known values, and the packer's DEFLATE / zlib coder against the engine's own
 * inflater: round trips over many shapes and sizes, a hand-made stream, determinism, and corrupt or short input. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/pack/crc32.h"
#include "../src/pack/deflate.h"
#include "../src/pack/inflate.h"

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

static u32 rng = 0x12345u;
static u32 next_rand(void) { rng = rng * 1664525u + 1013904223u; return rng >> 8; }

static void test_checksums(void)
{
	CHECK(bust_crc32(0, "123456789", 9) == 0xcbf43926u, "the CRC-32 check value %08x", bust_crc32(0, "123456789", 9));
	CHECK(bust_crc32(0, "", 0) == 0, "the CRC of nothing");
	/* continuing from a partial CRC gives the CRC of the whole */
	u32 const part = bust_crc32(0, "1234", 4);
	CHECK(bust_crc32(part, "56789", 5) == 0xcbf43926u, "the CRC continues from a partial one");
	/* the bit-at-a-time definition, at every length up to a few steps and from every place in a word */
	u8 noise[64];
	for (size_t i = 0; i < sizeof noise; i++) {
		noise[i] = (u8)next_rand();
	}
	for (size_t from = 0; from < 8; from++) {
		for (size_t n = 0; from + n <= sizeof noise; n++) {
			u32 c = ~0x1234u;
			for (size_t i = 0; i < n; i++) {
				c ^= noise[from + i];
				for (int k = 0; k < 8; k++) {
					c = (c & 1) ? 0xedb88320u ^ (c >> 1) : c >> 1;
				}
			}
			CHECK(bust_crc32(0x1234u, noise + from, n) == ~c, "the CRC of %zu bytes from %zu", n, from);
		}
	}
	CHECK(bust_adler32(1, "Wikipedia", 9) == 0x11e60398u, "the Adler-32 of Wikipedia %08x", bust_adler32(1, "Wikipedia", 9));
	CHECK(bust_adler32(1, "", 0) == 1, "the Adler of nothing is 1");
	CHECK(bust_adler32(bust_adler32(1, "Wiki", 4), "pedia", 5) == 0x11e60398u, "the Adler continues");
	/* a long run of 0xff keeps the sums inside their moduli (no overflow of the deferred reduction) */
	static u8 ff[200000];
	memset(ff, 0xff, sizeof ff);
	u32 const ad = bust_adler32(1, ff, sizeof ff);
	/* b = sum of prefix sums mod 65521, a = 1 + n * 255 mod 65521 */
	u64 a = 1, b = 0;
	for (size_t i = 0; i < sizeof ff; i++) {
		a = (a + 255) % 65521; b = (b + a) % 65521;
	}
	CHECK(ad == (u32)((b << 16) | a), "a long Adler: %08x want %08x", ad, (u32)((b << 16) | a));
}

static void check_round(u8 const *src, size_t n, char const *what)
{
	size_t clen = 0;
	u8 *c = bust_deflate(src, n, &clen);
	CHECK(c != NULL, "%s (%zu): deflate", what, n);
	if (!c) {
		return;
	}
	u8 *out = bust_alloc(n + 1);
	size_t olen = 0, used = 0;
	bool ok = bust_inflate(c, clen, out, n, &olen, &used);
	CHECK(ok && olen == n && used == clen && (n == 0 || !memcmp(out, src, n)), "%s (%zu): inflate gives %zu bytes, used %zu of %zu, ok %d", what, n, olen, used, clen, ok);
	/* deterministic: the same input, the same bytes */
	size_t c2len = 0;
	u8 *c2 = bust_deflate(src, n, &c2len);
	CHECK(c2 && c2len == clen && !memcmp(c, c2, clen), "%s (%zu): the same input gives the same stream", what, n);
	bust_free(c2);
	/* the output buffer one byte short does not fit */
	if (n > 0) {
		size_t ol2 = 0;
		CHECK(!bust_inflate(c, clen, out, n - 1, &ol2, NULL), "%s (%zu): a short buffer fails", what, n);
	}
	/* zlib wrapper, with its Adler check */
	size_t zlen = 0;
	u8 *z = bust_zlib_compress(src, n, &zlen);
	CHECK(z && zlen >= 6 && (z[0] & 0x0f) == 8 && ((z[0] << 8) | z[1]) % 31 == 0, "%s (%zu): a zlib header", what, n);
	if (z) {
		memset(out, 0, n + 1);
		size_t zol = 0;
		bool zok = bust_zlib_decompress(z, zlen, out, n, &zol);
		CHECK(zok && zol == n && (n == 0 || !memcmp(out, src, n)), "%s (%zu): zlib round trip", what, n);
		/* a flipped Adler byte is refused */
		z[zlen - 1] ^= 0x5a;
		CHECK(!bust_zlib_decompress(z, zlen, out, n, &zol), "%s (%zu): a bad Adler-32 is refused", what, n);
		bust_free(z);
	}
	bust_free(out);
	bust_free(c);
}

static void test_round_trips(void)
{
	static u8 buf[70000];
	static size_t const sizes[] = { 0, 1, 2, 3, 4, 5, 15, 16, 17, 255, 256, 257, 1000, 4096, 32767, 32768, 32769, 65535, 65536, 69999 };
	for (int k = 0; k < BUST_ARRAY_LEN(sizes); k++) {
		size_t const n = sizes[k];
		memset(buf, 0, sizeof buf);
		check_round(buf, n, "zeros");
		for (size_t i = 0; i < n; i++) {
			buf[i] = (u8)next_rand();
		}
		check_round(buf, n, "noise");
		for (size_t i = 0; i < n; i++) {
			buf[i] = (u8)("abcdefgh"[i % 8]);
		}
		check_round(buf, n, "period 8");
		for (size_t i = 0; i < n; i++) {
			buf[i] = (u8)(i / 300);
		}
		check_round(buf, n, "long runs");
		for (size_t i = 0; i < n; i++) {
			buf[i] = (u8)((i * i) >> 7);
		}
		check_round(buf, n, "ramp");
		/* text-like: a few symbols with skewed odds, which picks the dynamic Huffman block */
		for (size_t i = 0; i < n; i++) {
			u32 const r = next_rand() & 63; buf[i] = (u8)(r < 32 ? 'e' : r < 48 ? 't' : r < 56 ? 'a' : 'a' + (r & 15));
		}
		check_round(buf, n, "skewed");
	}
	/* a match at the window's far edge: the same 300 bytes 32 K apart */
	memset(buf, 0, sizeof buf);
	for (int i = 0; i < 300; i++) {
		buf[i] = (u8)next_rand();
	}
	memcpy(buf + 32768, buf, 300);
	check_round(buf, 33200, "far match");
	/* compressible input shrinks; incompressible stays within the stored bound */
	size_t clen;
	memset(buf, 7, 20000);
	u8 *c = bust_deflate(buf, 20000, &clen);
	CHECK(c && clen < 200, "20000 equal bytes shrink to %zu", clen);
	bust_free(c);
	for (int i = 0; i < 20000; i++) {
		buf[i] = (u8)next_rand();
	}
	c = bust_deflate(buf, 20000, &clen);
	CHECK(c && clen <= 20000 + 20000 / 65535 * 5 + 16, "noise is stored, not expanded (%zu)", clen);
	bust_free(c);
}

/* An input of several megabytes: compressed in parts joined into one stream (deflate.c PART). */
static void test_parts(void)
{
	printf("test: an input compressed in parts\n");
	size_t const sizes[3] = { 2u << 20, (3u << 20) + 12345, (4u << 20) + 1 };
	for (int k = 0; k < 3; k++) {
		size_t const n = sizes[k];
		u8 *const buf = malloc(n);
		if (!buf) {
			continue;
		}
		for (size_t i = 0; i < n; i++) {
			buf[i] = (u8)(i % 7 == 0 ? next_rand() : (i >> 9) + (i >> 3));
		}
		check_round(buf, n, "parts");
		memset(buf + (1u << 20) - 300, 0x5a, 700);   /* a run across a part's end */
		check_round(buf, n, "parts, a run across their join");
		free(buf);
	}
}

static void test_hand_made(void)
{
	u8 out[64];
	size_t olen = 99, used = 0;
	/* a stored block: BFINAL 1, BTYPE 00, LEN 5, NLEN ~5, "hello" */
	static u8 const stored[] = { 0x01, 0x05, 0x00, 0xfa, 0xff, 'h', 'e', 'l', 'l', 'o' };
	CHECK(bust_inflate(stored, sizeof stored, out, sizeof out, &olen, &used) && olen == 5 && used == sizeof stored && !memcmp(out, "hello", 5), "a stored block");
	/* a stored block whose NLEN does not complement LEN is corrupt */
	static u8 const badlen[] = { 0x01, 0x05, 0x00, 0xfb, 0xff, 'h', 'e', 'l', 'l', 'o' };
	CHECK(!bust_inflate(badlen, sizeof badlen, out, sizeof out, &olen, &used), "a stored block with a bad NLEN");
	/* the zlib stream of the empty input */
	static u8 const z0[] = { 0x78, 0x9c, 0x03, 0x00, 0x00, 0x00, 0x00, 0x01 };
	CHECK(bust_zlib_decompress(z0, sizeof z0, out, sizeof out, &olen) && olen == 0, "the empty zlib stream");
	/* a fixed-Huffman block of "a" (zlib's own bytes) */
	static u8 const za[] = { 0x78, 0x9c, 0x4b, 0x04, 0x00, 0x00, 0x62, 0x00, 0x62 };
	CHECK(bust_zlib_decompress(za, sizeof za, out, sizeof out, &olen) && olen == 1 && out[0] == 'a', "a fixed block of one byte");
	/* BTYPE 11 does not exist */
	static u8 const b11[] = { 0x07, 0x00, 0x00 };
	CHECK(!bust_inflate(b11, sizeof b11, out, sizeof out, &olen, NULL), "block type 3 is refused");
	/* no input */
	CHECK(!bust_inflate(stored, 0, out, sizeof out, &olen, NULL), "empty input is not a stream");
	CHECK(!bust_zlib_decompress(z0, 1, out, sizeof out, &olen), "a zlib stream cut inside its header");
}

static void test_corruption(void)
{
	static u8 src[5000], out[5000];
	for (int i = 0; i < 5000; i++) {
		src[i] = (u8)("the quick brown fox "[i % 20] + (i / 700));
	}
	size_t clen;
	u8 *const c = bust_deflate(src, sizeof src, &clen);
	CHECK(c != NULL, "a stream to damage");
	if (!c) {
		return;
	}
	size_t olen;
	/* every truncation fails or yields something that is not the input: never a crash, never a claim of the whole */
	int whole = 0;
	for (size_t cut = 0; cut < clen; cut += 1 + cut / 40) {
		if (bust_inflate(c, cut, out, sizeof out, &olen, NULL) && olen == sizeof src && !memcmp(out, src, sizeof src)) {
			whole++;
		}
	}
	CHECK(whole == 0, "%d truncated streams decoded to the whole input", whole);
	/* single-bit flips: must stay inside the buffer (run under the sanitizers) and, when they decode, not claim more than the cap */
	int overrun = 0;
	for (size_t i = 0; i < clen; i += 1 + clen / 200) {
		u8 const save = c[i];
		for (int bit = 0; bit < 8; bit += 3) {
			c[i] = (u8)(save ^ (1 << bit));
			olen = 0;
			if (bust_inflate(c, clen, out, sizeof out, &olen, NULL) && olen > sizeof out) {
				overrun++;
			}
		}
		c[i] = save;
	}
	CHECK(overrun == 0, "%d damaged streams reported more output than the buffer holds", overrun);
	/* random noise as a stream */
	for (int t = 0; t < 300; t++) {
		u8 junk[64];
		for (int i = 0; i < 64; i++) {
			junk[i] = (u8)next_rand();
		}
		olen = 0;
		if (bust_inflate(junk, sizeof junk, out, sizeof out, &olen, NULL) && olen > sizeof out) {
			overrun++;
		}
	}
	CHECK(overrun == 0, "noise decoded past the buffer");
	bust_free(c);
}

int main(void)
{
	printf("test: checksums, deflate and inflate\n");
	test_checksums();
	test_round_trips();
	test_parts();
	test_hand_made();
	test_corruption();
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
