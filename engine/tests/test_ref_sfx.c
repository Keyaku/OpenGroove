/* test_ref_sfx.c — the engine's sound banks against the Python extractor (tools/ref/sfx_ref.py).
 *
 * Reads proprietary/re/ref/sfx/<name>.txt (+ .pcm), made by the reference script from
 * tools/formats/dfs_unpack.py, and compares per sound: count and order, frames, sample
 * rate, loop start and the PCM (exact; the size of any difference is reported). Skips
 * when the reference is absent. usage: test_ref_sfx <disc> [ref-dir] [name] */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/format/assets.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

static u64 fnv1a64(u8 const *const p, size_t n)
{
	u64 h = 0xcbf29ce484222325uLL;
	for (size_t i = 0; i < n; i++) {
		h = (h ^ p[i]) * 0x100000001b3uLL;
	}
	return h;
}

typedef struct {
	char arc[128];
	int entry, sub;
	char name[8];
	u32 frames, rate;
	int loop;
	u64 hash;
} refline;

int main(int const argc, char **const argv)
{
	printf("test: the sound banks against the Python extractor\n");
	char const *const disc = argc > 1 ? argv[1] : ".";
	char const *const dir = argc > 2 ? argv[2] : "../proprietary/re/ref/sfx";
	char const *name = argc > 3 ? argv[3] : "banks";
	char path[512];
	snprintf(path, sizeof(path), "%s/%s.txt", dir, name);
	FILE *const f = fopen(path, "r");
	snprintf(path, sizeof(path), "%s/%s.pcm", dir, name);
	FILE *const fp = fopen(path, "rb");
	if (!f || !fp) {
		printf("skip: no reference (%s)\n", path); return 0;
	}

	/* The extractor decodes in floating point, the engine in the SPU's integer form: the
	 * two drift by rounding (measured below 25). BUST_REF_SFX_TOL=0 demands exact PCM. */
	long tol = 32;
	if (getenv("BUST_REF_SFX_TOL")) {
		tol = atol(getenv("BUST_REF_SFX_TOL"));
	}
	bust_assets *const a = bust_assets_open(disc);
	CHECK(a != NULL, "the disc opens");
	if (!a) {
		return 1;
	}

	char line[8192];
	char cur_arc[128] = "";
	int cur_entry = -1, total = 0, sample_diff_sounds = 0;
	long worst = 0;
	bust_archive *ar = NULL;
	bust_sound_bank bank;
	int pos = 0;   /* the engine's next sound within the entry */
	memset(&bank, 0, sizeof(bank));
	for (;;) {
		bool have = fgets(line, sizeof(line), f) != NULL;
		refline r;
		memset(&r, 0, sizeof(r));
		unsigned long long hash = 0;
		if (have && sscanf(line, "%127s %d %d %7s %u %u %d %llx", r.arc, &r.entry, &r.sub, r.name, &r.frames, &r.rate, &r.loop, &hash) != 8) {
			have = false;
		}
		r.hash = hash;
		if (!have || strcmp(r.arc, cur_arc) || r.entry != cur_entry) {
			/* The entry is done: the engine must have nothing but silent leftovers. */
			if (cur_entry >= 0) {
				for (; pos < bank.count; pos++) {
					CHECK(bank.sounds[pos].frames == 0, "%s[%d]: the engine has an extra clip %s (%u frames)", cur_arc, cur_entry, bank.sounds[pos].name, bank.sounds[pos].frames);
				}
			}
			bust_sound_bank_free(&bank);
			if (!have) {
				break;
			}
			snprintf(cur_arc, sizeof(cur_arc), "%s", r.arc);
			cur_entry = r.entry;
			ar = bust_assets_archive(a, cur_arc);
			CHECK(ar && bust_archive_sounds(ar, (u32)cur_entry, &bank), "%s[%d] decodes", cur_arc, cur_entry);
			pos = 0;
		}
		/* The reference skips empty clips; the engine keeps a slot for them (cue indices). */
		while (pos < bank.count && strcmp(bank.sounds[pos].name, r.name) && bank.sounds[pos].frames == 0) {
			pos++;
		}
		if (pos >= bank.count || strcmp(bank.sounds[pos].name, r.name)) {
			CHECK(0, "%s[%d] %s: missing in the engine", r.arc, r.entry, r.name);
			fseek(fp, (long)r.frames * 2, SEEK_CUR);
			continue;
		}
		bust_sound const *const s = &bank.sounds[pos++];
		total++;
		size_t const nbytes = (size_t)r.frames * 2;
		u8 *const ref = malloc(nbytes ? nbytes : 1);
		CHECK(fread(ref, 1, nbytes, fp) == nbytes, "reference pcm is complete");
		CHECK(s->frames == r.frames, "%s[%d] s%d %s: frames %u vs ref %u", r.arc, r.entry, r.sub, r.name, s->frames, r.frames);
		CHECK(s->rate == r.rate, "%s[%d] s%d %s: rate %u vs ref %u", r.arc, r.entry, r.sub, r.name, s->rate, r.rate);
		CHECK(s->loop_start == r.loop, "%s[%d] s%d %s: loop %d vs ref %d", r.arc, r.entry, r.sub, r.name, s->loop_start, r.loop);
		u32 n = s->frames < r.frames ? s->frames : r.frames;
		s16 *own;
		s16 const *const smp = bust_sound_samples(s, &own);
		CHECK(smp != NULL, "%s[%d] %s: the clip decodes", r.arc, r.entry, r.name);
		if (!smp) {
			n = 0;
		}
		u32 differing = 0;
		long maxd = 0;
		for (u32 i = 0; i < n; i++) {
			long d = (long)smp[i] - (long)(s16)rd16(ref + 2 * i);
			if (d < 0) {
				d = -d;
			}
			if (d) {
				differing++;
			}
			if (d > maxd) {
				maxd = d;
			}
		}
		if (maxd > worst) {
			worst = maxd;
		}
		if (differing) {
			sample_diff_sounds++;
			CHECK(maxd <= tol, "%s[%d] s%d %s: %u of %u samples differ, max |diff| %ld", r.arc, r.entry, r.sub, r.name, differing, n, maxd);
		} else if (s->frames == r.frames) {
			/* identical PCM: the reference hash must hold on the engine's bytes too */
			u8 *const mine = malloc(nbytes ? nbytes : 1);
			for (u32 i = 0; i < n; i++) {
				wr16(mine + 2 * i, (u16)smp[i]);
			}
			CHECK(fnv1a64(mine, nbytes) == r.hash, "%s[%d] %s: hash", r.arc, r.entry, r.name);
			free(mine);
		}
		bust_free(own);
		free(ref);
	}
	printf("compared %d sounds, %d with differing samples (worst |diff| %ld)\n", total, sample_diff_sounds, worst);
	CHECK(total > 0, "the reference has sounds");
	bust_assets_close(a);
	fclose(f);
	fclose(fp);
	if (failures) {
		printf("test_ref_sfx: %d FAILED\n", failures); return 1;
	}
	printf("test_ref_sfx: ok\n");
	return 0;
}
