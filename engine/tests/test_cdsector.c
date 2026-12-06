/* test_cdsector.c — RAW Mode 2 sectors packed without their derivable bytes (pack/cdsector.h).
 *
 * Without a disc: sectors built here (both forms, their sums as the unpacking makes them, then every departure from the
 * rule: a sum off by a bit, a zero EDC, a subheader copy that differs, an address that jumps, a sector that is not
 * Mode 2) come back byte for byte, and only the departures cost bytes. With <disc>: every movie under STR and every
 * song file under XA comes back byte for byte. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <dirent.h>

#include "../src/format/str.h"
#include "../src/pack/cdsector.h"

static int failures;

#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

static u32 seed = 7;
static u8 rnd(void) { seed = seed * 1664525u + 1013904223u; return (u8)(seed >> 24); }

/* Packs, unpacks with the sums, compares; the packed length. */
static size_t round_trip(char const *const what, u8 const *raw, u32 sectors)
{
	size_t n = 0, back_n = 0;
	u8 *cds = bust_cds_pack(raw, sectors, &n);
	CHECK(cds && bust_cds_is(cds, n), "%s: packs", what);
	if (!cds) {
		return 0;
	}
	u8 *back = bust_cds_unpack(cds, n, true, &back_n);
	CHECK(back && back_n == (size_t)sectors * BUST_CD_SECTOR && !memcmp(back, raw, back_n), "%s: comes back byte for byte", what);
	bust_free(back);
	bust_free(cds);
	return n;
}

static void test_built(void)
{
	printf("test: sectors built by the rule and off it\n");
	enum { N = 12 };
	/* a packed form written by hand (all by the rule), unpacked with the sums: the sectors the rule gives */
	u8 form[8 + N + N * 4 + 4 + N * 2324], *p = form;
	memcpy(p, "CDS1", 4); wr32(p + 4, N); p += 8;
	for (int i = 0; i < N; i++) {
		*p++ = (u8)((i & 1 ? 0x08 : 0) | (i == 0 ? 0x02 : 0));
	}
	*p++ = 0x00; *p++ = 0x02; *p++ = 0x73; *p++ = 0x02;   /* minute 0, second 2, frame 73: the address carries twice */
	for (int i = 0; i < N; i++) {
		*p++ = 1; *p++ = (u8)i; *p++ = (u8)(i & 1 ? 0x64 : 0x48); *p++ = (u8)(i & 1 ? 1 : 0);
	}
	for (int i = 0; i < N; i++) {
		for (int k = 0; k < (i & 1 ? 2324 : 2048); k++) {
			*p++ = rnd();
		}
	}
	size_t raw_n = 0;
	u8 *raw = bust_cds_unpack(form, (size_t)(p - form), true, &raw_n);
	CHECK(raw && raw_n == (size_t)N * BUST_CD_SECTOR, "the hand-written form unpacks");
	if (!raw) {
		return;
	}
	CHECK(raw[2 * BUST_CD_SECTOR + 12] == 0x00 && raw[2 * BUST_CD_SECTOR + 13] == 0x03 && raw[2 * BUST_CD_SECTOR + 14] == 0x00,
		"the address after 00:02:74 is 00:03:00");
	CHECK(raw[0x818] || raw[0x819] || raw[0x81c] || raw[0x8c8], "a Form 1 sector has its sums");
	size_t const base = round_trip("by the rule", raw, N);
	CHECK(base == (size_t)(p - form), "sectors by the rule pack to the hand-written form's length (%u for %u)", (unsigned)base, (unsigned)(p - form));

	/* the sums zeroed by the unpacking without them, the data intact */
	{
		size_t n = 0;
		u8 *plain = bust_cds_unpack(form, (size_t)(p - form), false, &n);
		bool data_same = plain != NULL, zeros = plain != NULL;
		for (int i = 0; plain && i < N; i++) {
			u8 const *a = raw + (size_t)i * BUST_CD_SECTOR, *b = plain + (size_t)i * BUST_CD_SECTOR;
			int const len = i & 1 ? 0x92c : 0x818;
			if (memcmp(a, b, (size_t)len)) {
				data_same = false;
			}
			for (int k = len; k < BUST_CD_SECTOR; k++) {
				if (b[k]) {
					zeros = false;
				}
			}
		}
		CHECK(data_same && zeros, "without the sums: the same data, zeros after it");
		bust_free(plain);
	}

	static u8 m[N * BUST_CD_SECTOR];
	memcpy(m, raw, sizeof m); m[0 * BUST_CD_SECTOR + 0x900] ^= 1;   /* a Form 1 ECC byte */
	CHECK(round_trip("an ECC byte off", m, N) == base + 280, "a Form 1 sector off its sums costs its 280 bytes");
	memcpy(m, raw, sizeof m); m[1 * BUST_CD_SECTOR + 0x92d] ^= 0x40;   /* a Form 2 EDC byte */
	CHECK(round_trip("an EDC byte off", m, N) == base + 4, "a Form 2 sector off its EDC costs its 4 bytes");
	memcpy(m, raw, sizeof m); memset(m + 3 * BUST_CD_SECTOR + 0x92c, 0, 4);
	CHECK(round_trip("a zero EDC", m, N) == base, "a Form 2 sector with a zero EDC costs nothing");
	memcpy(m, raw, sizeof m); m[5 * BUST_CD_SECTOR + 21] ^= 0x10;
	round_trip("a subheader copy that differs", m, N);
	memcpy(m, raw, sizeof m); m[6 * BUST_CD_SECTOR + 13] = 0x40;
	round_trip("an address that jumps", m, N);
	memcpy(m, raw, sizeof m); m[7 * BUST_CD_SECTOR + 15] = 1;
	round_trip("a sector that is not Mode 2", m, N);
	memcpy(m, raw, sizeof m); m[8 * BUST_CD_SECTOR + 3] = 0;
	round_trip("another sync", m, N);
	for (size_t i = 0; i < sizeof m; i++) {
		m[i] = rnd();
	}
	round_trip("noise", m, N);

	/* a Form 2 sound sector (submode bit 2) whose groups' headers are written twice: each once; one copy off: whole */
	memcpy(m, raw, sizeof m);
	for (int i = 1; i < N; i += 2) {
		u8 *const sec = m + (size_t)i * BUST_CD_SECTOR;
		sec[18] |= 0x04; sec[22] |= 0x04;
		for (int g = 0; g < 18; g++) {
			memcpy(sec + 24 + g * 128 + 4, sec + 24 + g * 128, 4); memcpy(sec + 24 + g * 128 + 12, sec + 24 + g * 128 + 8, 4);
		}
		memset(sec + 0x92c, 0, 4);
	}
	size_t const sound = round_trip("sound sectors", m, N);
	CHECK(sound == base - (size_t)(N / 2) * 18 * 8, "a sound sector's group headers are stored once (%u for %u)", (unsigned)sound, (unsigned)base);
	m[1 * BUST_CD_SECTOR + 24 + 5 * 128 + 6] ^= 1;
	CHECK(round_trip("a group header copy off", m, N) == sound + 18 * 8, "a sound sector with a copy off keeps its data whole");

	/* a damaged form is refused, not read past */
	form[8] |= 0x10;
	size_t n = 0;
	u8 *bad = bust_cds_unpack(form, (size_t)(p - form), true, &n);
	CHECK(!bad, "a form whose length does not fit its flags is refused");
	bust_free(bad);
	bust_free(raw);
}

/* A movie read from its sectors as the engine unpacks them (no sums): the same frames' bitstreams and the same sound
 * as from the disc's own sectors. Takes neither buffer. */
static void same_movie(char const *const what, u8 const *raw, size_t n)
{
	size_t cn = 0, pn = 0;
	u8 *cds = bust_cds_pack(raw, (u32)(n / BUST_CD_SECTOR), &cn);
	u8 *plain = cds ? bust_cds_unpack(cds, cn, false, &pn) : NULL;
	u8 *const copy = bust_alloc(n);
	bust_free(cds);
	if (!plain || !copy || pn != n) {
		CHECK(false, "%s: unpacks without its sums", what); bust_free(plain); bust_free(copy); return;
	}
	memcpy(copy, raw, n);
	bust_str *a = bust_str_open_owned(copy, n), *b = bust_str_open_owned(plain, pn);
	CHECK(a && b, "%s: opens as a movie", what);
	if (a && b) {
		bust_str_frame fa, fb;
		u32 frames = 0;
		bool same = true;
		for (;;) {
			bool const ga = bust_str_next_frame(a, &fa), gb = bust_str_next_frame(b, &fb);
			if (ga != gb) {
				same = false; break;
			}
			if (!ga) {
				break;
			}
			frames++;
			if (fa.number != fb.number || fa.width != fb.width || fa.height != fb.height || fa.first_sector != fb.first_sector
				|| fa.size != fb.size || memcmp(fa.bits, fb.bits, fa.size)) {
				same = false; break;
			}
		}
		CHECK(same && frames > 0, "%s: the same %u frames", what, frames);
		u32 na = 0, nb = 0, ra = 0, rb = 0;
		s16 *pa = bust_str_decode_audio(a, &na, &ra), *pb = bust_str_decode_audio(b, &nb, &rb);
		CHECK(na == nb && ra == rb && (!na || (pa && pb && !memcmp(pa, pb, (size_t)na * 2 * sizeof(s16)))), "%s: the same sound", what);
		bust_free(pa);
		bust_free(pb);
	}
	if (a) {
		bust_str_close(a);
	}
	if (b) {
		bust_str_close(b);
	}
}

static void test_disc(char const *const disc)
{
	static char const *const dirs[] = { "STR", "XA" };
	for (int d = 0; d < 2; d++) {
		char path[1024];
		snprintf(path, sizeof path, "%s/%s", disc, dirs[d]);
		DIR *const dir = opendir(path);
		if (!dir) {
			printf("skip: no %s\n", path); continue;
		}
		unsigned long long raw_total = 0, packed_total = 0;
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
			u8 *const raw = n > 0 && n % BUST_CD_SECTOR == 0 ? bust_alloc((size_t)n) : NULL;
			if (raw && fread(raw, 1, (size_t)n, f) == (size_t)n) {
				packed_total += round_trip(e->d_name, raw, (u32)(n / BUST_CD_SECTOR));
				if (d == 0) {
					same_movie(e->d_name, raw, (size_t)n);
				}
				raw_total += (unsigned long long)n;
				files++;
			}
			bust_free(raw);
			fclose(f);
		}
		closedir(dir);
		printf("  %s: %d files, %.1f MB of sectors, %.1f MB packed (before any compression)\n", dirs[d], files, (double)raw_total / 1e6, (double)packed_total / 1e6);
	}
}

int main(int const argc, char **const argv)
{
	test_built();
	if (argc > 1 && argv[1][0]) {
		test_disc(argv[1]);
	}
	if (failures) {
		printf("\n%d check(s) FAILED\n", failures); return 1;
	}
	printf("\nall tests PASSED\n");
	return 0;
}
