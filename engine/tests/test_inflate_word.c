/* test_inflate_word.c — the inflater with the bit buffer of the other machine word (pack/inflate.c BUST_INFLATE_BITS: 32
 * on a 64-bit host, 64 on a 32-bit one) against the build's own: the same bytes, the same count read and the same
 * refusals, over data of several kinds (stored, fixed and dynamic blocks; long codes; distant and overlapping copies),
 * whole and cut at every length of a stream's first bytes, and with bytes changed. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/pack/deflate.h"
#include "../src/pack/inflate.h"

/* the other width's copy of the inflater, under names of its own */
#if UINTPTR_MAX > 0xffffffffu
#define BUST_INFLATE_BITS 32
#else
#define BUST_INFLATE_BITS 64
#endif
#define bust_inflate other_inflate
#define bust_zlib_decompress other_zlib_decompress
#include "../src/pack/inflate.c"
#undef bust_inflate
#undef bust_zlib_decompress

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

static u32 rng = 0x2468aceu;
static u32 next_rand(void) { rng = rng * 1664525u + 1013904223u; return rng >> 8; }

enum { MOST = 300000, CUTS = 600, CHANGES = 400 };
static u8 src[MOST], a[MOST], b[MOST];

/* Both inflaters on one stream: the same answer, bytes and count read. */
static bool same(u8 const *const z, size_t const zn, size_t const cap, char const *const what, size_t const at)
{
	size_t an = 0, bn = 0, au = 0, bu = 0;
	bool const ok_a = bust_inflate(z, zn, a, cap, &an, &au), ok_b = other_inflate(z, zn, b, cap, &bn, &bu);
	bool const alike = ok_a == ok_b && (!ok_a || (an == bn && au == bu && !memcmp(a, b, an)));
	CHECK(alike, "%s at %zu: %d and %d, %zu and %zu bytes, %zu and %zu read", what, at, (int)ok_a, (int)ok_b, an, bn, au, bu);
	return ok_a;
}

static void kind(char const *const what, size_t const n)
{
	size_t zn = 0;
	u8 *const z = bust_deflate(src, n, &zn);
	CHECK(z != NULL, "%s: deflate", what);
	if (!z) {
		return;
	}
	CHECK(same(z, zn, n, what, zn) && !memcmp(a, src, n), "%s: the round trip", what);
	same(z, zn, n ? n - 1 : 0, what, 0);   /* a short buffer */
	for (size_t cut = 0; cut < zn && cut < CUTS; cut++) {
		same(z, cut, n, what, cut);
	}
	for (int k = 0; k < CHANGES && zn; k++) {
		size_t const at = next_rand() % zn;
		u8 const was = z[at];
		z[at] ^= (u8)(1u << (next_rand() & 7));
		same(z, zn, n, what, at);
		z[at] = was;
	}
	bust_free(z);
}

int main(void)
{
	kind("nothing", 0);
	src[0] = 'x';
	kind("one byte", 1);
	for (size_t i = 0; i < MOST; i++) {
		src[i] = (u8)next_rand();
	}
	kind("noise", MOST);
	kind("a little noise", 700);
	for (size_t i = 0; i < MOST; i++) {
		src[i] = (u8)(next_rand() % 23 ? next_rand() & 15 : next_rand());   /* a skewed alphabet: long and short codes */
	}
	kind("skewed", MOST);
	memset(src, 0, MOST);
	kind("zeros", MOST);
	for (size_t i = 0; i < MOST; i++) {
		src[i] = (u8)(i < 40000 ? next_rand() : src[i - 32000 - (i & 255)]);   /* distant copies */
	}
	kind("distant copies", MOST);
	for (size_t i = 0; i < MOST; i++) {
		src[i] = (u8)(i % 7 < 3 ? i >> 3 : next_rand() & 3);   /* short repeats, copies over themselves */
	}
	kind("short repeats", 90000);
	for (size_t i = 0; i < MOST; i++) {
		src[i] = (u8)("the quick brown fox jumps over the lazy dog "[i % 44] ^ (next_rand() % 97 ? 0 : 1));
	}
	kind("text", 120000);

	/* a hand-made stream: a stored block, then a fixed block */
	static u8 const hand[] = { 0x00, 0x05, 0x00, 0xfa, 0xff, 'h', 'e', 'l', 'l', 'o', 0x4b, 0x04, 0x00 };
	CHECK(same(hand, sizeof hand, 16, "stored then fixed", 0), "the hand-made stream inflates");

	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
