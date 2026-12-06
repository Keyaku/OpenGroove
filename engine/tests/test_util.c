/* test_util.c — the shared primitives (util/bust_a_groove.h): the explicit LE / BE accessors at every alignment, the 5-bit
 * expansion, the clamps, the allocation wrappers, blob_read_file, the atomic file replace, the re-entrant strtok. */
#include <stdio.h>
#include <string.h>

#include <sys/stat.h>
#include <unistd.h>

#include "../src/util/bust_a_groove.h"

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

static void test_accessors(void)
{
	/* an odd address: the accessors never assume alignment */
	u8 buf[16];
	for (int off = 0; off < 4; off++) {
		memset(buf, 0xaa, sizeof buf);
		u8 *p = buf + 3 + off;
		wr32(p, 0x11223344u);
		CHECK(p[0] == 0x44 && p[1] == 0x33 && p[2] == 0x22 && p[3] == 0x11, "wr32 writes little-endian at offset %d", off);
		CHECK(rd32(p) == 0x11223344u && rds32(p) == 0x11223344, "rd32 round trip at offset %d", off);
		CHECK(buf[2 + off] == 0xaa && p[4] == 0xaa, "wr32 touches only its four bytes (offset %d)", off);
		wr16(p, 0xbeef);
		CHECK(p[0] == 0xef && p[1] == 0xbe && p[2] == 0x22, "wr16 writes little-endian, leaves the rest (offset %d)", off);
		CHECK(rd16(p) == 0xbeef, "rd16 round trip (offset %d)", off);
	}
	/* signed reads */
	u8 const m1[4] = { 0xff, 0xff, 0xff, 0xff };
	CHECK(rds16(m1) == -1 && rds32(m1) == -1 && rd16(m1) == 0xffff && rd32(m1) == 0xffffffffu, "all-ones read as -1 / max");
	u8 const lo[4] = { 0x00, 0x80, 0x00, 0x80 };
	CHECK(rds16(lo) == -32768 && rds32(lo) == (s32)0x80008000u, "the sign bit: %d", (int)rds16(lo));
	CHECK(le16(lo) == rd16(lo) && le32(lo) == rd32(lo) && le16s(lo) == rds16(lo) && le32s(lo) == rds32(lo), "the le* names alias the rd* ones");
	/* big-endian */
	u8 const be[4] = { 0x12, 0x34, 0x56, 0x78 };
	CHECK(be16(be) == 0x1234 && be32(be) == 0x12345678u, "big-endian reads");
	u8 const bn[2] = { 0xff, 0xfe };
	CHECK(be16s(bn) == -2, "be16s sign (%d)", (int)be16s(bn));
	/* swaps */
	CHECK(bswap16(0x1234) == 0x3412 && bswap32(0x12345678u) == 0x78563412u, "byte swaps");
	CHECK(bswap16(bswap16(0xabcd)) == 0xabcd && bswap32(bswap32(0xdeadbeefu)) == 0xdeadbeefu, "a swap twice is the identity");
	CHECK(be32(be) == bswap32(rd32(be)), "be32 is the swapped le32");
	/* every 16-bit and a sample of 32-bit values round trip */
	int bad = 0;
	for (u32 v = 0; v < 0x10000; v++) {
		u8 t[2]; wr16(t, (u16)v);
		if (rd16(t) != v) {
			bad++;
		}
	}
	for (u32 v = 1, k = 0; k < 4000; k++, v = v * 3u + 0x9e3779b9u) {
		u8 t[4]; wr32(t, v);
		if (rd32(t) != v) {
			bad++;
		}
	}
	CHECK(bad == 0, "%d values did not round trip", bad);
}

static void test_scalars(void)
{
	/* 5-bit channels expand by bit replication: 0 -> 0, 31 -> 255, monotonic, the high bits only */
	CHECK(bust_expand5(0) == 0 && bust_expand5(31) == 255 && bust_expand5(16) == 132 && bust_expand5(1) == 8, "the 5-bit expansion's ends");
	CHECK(bust_expand5(0x20 | 5) == bust_expand5(5), "only the low five bits count");
	int mono = 1;
	for (u32 v = 1; v < 32; v++) {
		if (bust_expand5(v) <= bust_expand5(v - 1)) {
			mono = 0;
		}
	}
	CHECK(mono, "the expansion rises with every step");
	CHECK(clampf(-1.0f, 0.0f, 1.0f) == 0.0f && clampf(2.0f, 0.0f, 1.0f) == 1.0f && clampf(0.25f, 0.0f, 1.0f) == 0.25f, "clampf");
	CHECK(clampi(-5, 0, 9) == 0 && clampi(50, 0, 9) == 9 && clampi(4, 0, 9) == 4 && clampi(0, 0, 9) == 0 && clampi(9, 0, 9) == 9, "clampi");
	CHECK(BUST_ARRAY_LEN(((int[7]){ 0 })) == 7, "BUST_ARRAY_LEN");
}

static void test_alloc(void)
{
	u8 *p = bust_calloc(7, 13);
	CHECK(p != NULL, "calloc");
	int zero = 1;
	for (int i = 0; p && i < 91; i++) {
		if (p[i]) {
			zero = 0;
		}
	}
	CHECK(zero, "calloc zeroes");
	if (p) {
		for (int i = 0; i < 91; i++) {
			p[i] = (u8)i;
		}
	}
	p = bust_realloc(p, 4000);
	int keep = 1;
	for (int i = 0; p && i < 91; i++) {
		if (p[i] != (u8)i) {
			keep = 0;
		}
	}
	CHECK(p && keep, "realloc keeps the old bytes");
	bust_free(p);
	bust_free(NULL);
	void *const q = bust_alloc(1);
	CHECK(q != NULL, "alloc");
	bust_free(q);
}

static void test_files(void)
{
	char dir[96], a[128], b[128];
	snprintf(dir, sizeof dir, "/tmp/bust_util_test_%d", (int)getpid());
	CHECK(mkdir(dir, 0700) == 0, "a scratch directory");
	snprintf(a, sizeof a, "%s/a.bin", dir);
	snprintf(b, sizeof b, "%s/b.bin", dir);

	blob bl = { 0 };
	CHECK(!blob_read_file(&bl, b), "a missing file is false");

	FILE *f = fopen(a, "wb");
	u8 data[5000];
	for (int i = 0; i < (int)sizeof data; i++) {
		data[i] = (u8)(i * 7 + (i >> 8));
	}
	CHECK(f && fwrite(data, 1, sizeof data, f) == sizeof data && bust_flush_sync(f), "write and sync");
	if (f) {
		fclose(f);
	}
	CHECK(blob_read_file(&bl, a) && bl.size == sizeof data && bl.data && !memcmp(bl.data, data, sizeof data), "blob_read_file reads the whole file");
	blob_free(&bl);
	CHECK(bl.data == NULL && bl.size == 0, "blob_free clears the blob");
	blob_free(&bl);

	/* an empty file */
	f = fopen(b, "wb");
	if (f) {
		fclose(f);
	}
	bool ok = blob_read_file(&bl, b);
	CHECK(!ok || bl.size == 0, "an empty file reads as empty (size %zu)", bl.size);
	blob_free(&bl);

	/* replace: b takes a's bytes, a is gone */
	CHECK(bust_replace_file(a, b), "replace over an existing file");
	CHECK(access(a, F_OK) != 0, "the temporary is gone");
	CHECK(blob_read_file(&bl, b) && bl.size == sizeof data && !memcmp(bl.data, data, sizeof data), "the target holds the new bytes");
	blob_free(&bl);
	/* replace onto a path with no file yet */
	f = fopen(a, "wb");
	if (f) {
		fputs("x", f); fclose(f);
	}
	CHECK(remove(b) == 0 && bust_replace_file(a, b) && access(b, F_OK) == 0, "replace onto no file");
	CHECK(!bust_replace_file(a, b), "replace of a missing source fails");
	remove(b);
	rmdir(dir);
}

/* bust_strtok against the C library's strtok on the same inputs: tokens, delimiter runs, edges */
static void test_strtok(void)
{
	static char const *const in[] = { "", " ", "a", "  a  b\tc ", "/a/./b/../c//", "abc", "x  ", "   " };
	static char const *const delims[] = { " \t", "/", " " };
	for (size_t i = 0; i < BUST_ARRAY_LEN(in); i++) {
		for (size_t d = 0; d < BUST_ARRAY_LEN(delims); d++) {
			char a[32], b[32];
			snprintf(a, sizeof a, "%s", in[i]);
			snprintf(b, sizeof b, "%s", in[i]);
			char *save = NULL;
			char const *ta = strtok(a, delims[d]), *tb = bust_strtok(b, delims[d], &save);
			int n = 0;
			for (;;) {
				CHECK((ta == NULL) == (tb == NULL) && (!ta || (!strcmp(ta, tb) && ta - a == tb - b)), "strtok match on input %zu, delimiters %zu, token %d", i, d, n);
				if (!ta || !tb) {
					break;
				}
				ta = strtok(NULL, delims[d]);
				tb = bust_strtok(NULL, delims[d], &save);
				n++;
			}
			CHECK(!bust_strtok(NULL, delims[d], &save), "an exhausted scan stays exhausted (input %zu)", i);
		}
	}
	/* two scans interleaved, each with its own position */
	char s1[] = "a b c", s2[] = "x y z";
	char *p1 = NULL, *p2 = NULL;
	char const *t1 = bust_strtok(s1, " ", &p1), *t2 = bust_strtok(s2, " ", &p2);
	CHECK(!strcmp(t1, "a") && !strcmp(t2, "x"), "interleaved scans: first tokens");
	t1 = bust_strtok(NULL, " ", &p1);
	t2 = bust_strtok(NULL, " ", &p2);
	CHECK(!strcmp(t1, "b") && !strcmp(t2, "y"), "interleaved scans: second tokens");
	/* the delimiters may change between calls */
	char s3[] = "k=v;w";
	char *p3 = NULL;
	CHECK(!strcmp(bust_strtok(s3, "=", &p3), "k") && !strcmp(bust_strtok(NULL, ";", &p3), "v") && !strcmp(bust_strtok(NULL, ";", &p3), "w"), "a delimiter set changed between calls");
}

int main(void)
{
	printf("test: the shared primitives\n");
	test_accessors();
	test_scalars();
	test_alloc();
	test_files();
	test_strtok();
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
