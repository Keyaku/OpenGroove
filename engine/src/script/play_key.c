/* play_key.c — see play_key.h. */
#include "play_key.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <dirent.h>

#include "bdat.h"
#include "content.h"
#include "mod_files.h"

enum { FILE_MAX = 4 << 20 };   /* a play file larger than this is hashed by its first 4 MiB */

static u64 fnv(u64 h, void const *const p, size_t const n)
{
	u8 const *const b = p;
	for (size_t i = 0; i < n; i++) {
		h = (h ^ b[i]) * 0x100000001b3ull;
	}
	return h;
}
static u64 fnv_s(u64 const h, char const *const s) { return fnv(h, s, strlen(s) + 1); }

/* A value as written: its kind, then its number or its text. */
static u64 value_hash(u64 h, int const kind, s64 const num, char const *const text)
{
	h = fnv(h, &kind, sizeof kind);
	return kind == BDAT_INT ? fnv(h, &num, sizeof num) : fnv_s(h, text);
}

/* Section `sec`'s items: each key line (its name, then its values) when `keys` is NULL, else only those keys; or its rows. */
static u64 section_hash(bdat const *const f, int const sec, char const *const *const keys, int const nkeys)
{
	u64 h = 0xcbf29ce484222325ull;
	char name[64], text[256];
	s64 num = 0;
	int const cols = bdat_columns(f, sec);
	if (cols > 0) {
		for (int r = 0; r < bdat_rows(f, sec); r++) {
			for (int c = 0; c < cols; c++) {
				int const kind = bdat_row_value(f, sec, r, c, &num, text, sizeof text);
				h = value_hash(h, kind, num, text);
			}
		}
		return h;
	}
	for (int i = 0; i < bdat_keys(f, sec); i++) {
		if (!bdat_key_name(f, sec, i, name, sizeof name)) {
			continue;
		}
		bool wanted = !keys;
		for (int k = 0; k < nkeys && !wanted; k++) {
			wanted = !strcmp(name, keys[k]);
		}
		if (!wanted) {
			continue;
		}
		h = fnv_s(h, name);
		for (int j = 0; j < bdat_key_count(f, sec, i); j++) {
			int const kind = bdat_key_value(f, sec, i, j, &num, text, sizeof text);
			h = value_hash(h, kind, num, text);
		}
	}
	return h;
}

/* The named section's hash mixed into h, when the file has it (and, with `keys`, any of them). */
static u64 mix_section(u64 h, bdat const *const f, char const *const sec_name, char const *const *const keys, int const nkeys, bool *const any)
{
	for (int sec = bdat_section_next(f, -1, sec_name); sec >= 0; sec = bdat_section_next(f, sec, sec_name)) {
		bool has = !keys;
		for (int k = 0; k < nkeys && !has; k++) {
			has = bdat_has(f, sec, keys[k]);
		}
		if (has) {
			h = fnv_s(h, sec_name);
			h = fnv(h, &(u64){ section_hash(f, sec, keys, nkeys) }, sizeof(u64));
			*any = true;
		}
	}
	return h;
}

u64 bust_play_key_bdat(char const *const rel, char const *const text, size_t const n)
{
	bool const dancer = !strncmp(rel, "data/dancers/", 13), stage = !strncmp(rel, "data/stages/", 12);
	if (!dancer && !stage) {
		return n ? fnv(0xcbf29ce484222325ull, text, n) : 0;
	}
	char err[160];
	bdat *const f = bdat_parse(text, n, rel, err, sizeof err);
	if (!f) {
		return 0;
	}
	u64 h = 0xcbf29ce484222325ull;
	bool any = false;
	if (dancer) {
		static char const *const keys[] = { "needs_unlock", "needs_clear", "sets_unlock", "stage", "rules" };
		h = mix_section(h, f, "dancer", keys, (int)BUST_ARRAY_LEN(keys), &any);
		h = mix_section(h, f, "moveset", NULL, 0, &any);
		h = mix_section(h, f, "rules", NULL, 0, &any);
	} else {
		static char const *const keys[] = { "needs_clear", "versus" };
		h = mix_section(h, f, "stage", keys, (int)BUST_ARRAY_LEN(keys), &any);
		h = mix_section(h, f, "chart", NULL, 0, &any);
	}
	bdat_free(f);
	return any ? h : 0;
}

/* The file's play hash (bust_play_key_bdat); 0 when it cannot be read. */
static u64 file_key(char const *const rel, char const *const path)
{
	FILE *const fp = fopen(path, "rb");
	if (!fp) {
		return 0;
	}
	char *const buf = malloc(FILE_MAX);
	u64 h = 0;
	if (buf) {
		size_t const n = fread(buf, 1, FILE_MAX, fp);
		h = bust_play_key_bdat(rel, buf, n);
		free(buf);
	}
	fclose(fp);
	return h;
}

/* Mixes in `rel` when the copy in force (a mod's) plays otherwise than the engine's own. */
static u64 mix_file(u64 key, char const *const rel)
{
	char eff[1400], own[1400];
	bust_engine_file(rel, eff, sizeof eff);
	snprintf(own, sizeof own, "%.1000s/%.300s", bust_content_engine_scripts(), rel);
	if (!strcmp(eff, own)) {
		return key;   /* the engine's */
	}
	u64 const k_eff = file_key(rel, eff), k_own = file_key(rel, own);
	if (k_eff == k_own) {
		return key;   /* its looks alone, or the same play */
	}
	key = key ? key : 0xcbf29ce484222325ull;
	key = fnv_s(key, rel);
	return fnv(key, &k_eff, sizeof k_eff);
}

/* Every .bdat a mod has under `sub` (data/dancers, data/stages), each once (a name an earlier mod had is skipped). */
static u64 mix_dir(u64 key, char const *const sub)
{
	enum { NAMES_MAX = 256 };
	static char seen[NAMES_MAX][64];
	int nseen = 0;
	for (int m = 0; m < bust_modfiles_count(); m++) {
		char dir[1400];
		snprintf(dir, sizeof dir, "%.1300s/%s", bust_modfiles_dir(m), sub);
		DIR *const d = opendir(dir);
		if (!d) {
			continue;
		}
		struct dirent *e;
		while ((e = readdir(d)) != NULL) {
			size_t const len = strlen(e->d_name);
			if (len < 6 || len >= sizeof seen[0] || strcmp(e->d_name + len - 5, ".bdat")) {
				continue;
			}
			bool dup = false;
			for (int k = 0; k < nseen && !dup; k++) {
				dup = !strcmp(seen[k], e->d_name);
			}
			if (dup || nseen >= NAMES_MAX) {
				continue;
			}
			memcpy(seen[nseen++], e->d_name, len + 1);
			char rel[128];
			snprintf(rel, sizeof rel, "%s/%s", sub, e->d_name);
			key = mix_file(key, rel);
		}
		closedir(d);
	}
	return key;
}

u64 bust_play_key(void)
{
	static char const *const whole[] = { "data/roster.bdat", "data/ladder.bdat", "data/select_order.bdat", "data/story_order.bdat", "data/rules_default.bdat" };
	u64 key = 0;
	for (size_t i = 0; i < BUST_ARRAY_LEN(whole); i++) {
		key = mix_file(key, whole[i]);
	}
	key = mix_dir(key, "data/dancers");
	key = mix_dir(key, "data/stages");
	for (int m = 0; m < bust_modfiles_count(); m++) {   /* every mod's custom stages are read: each adds to the stages */
		char path[1400];
		snprintf(path, sizeof path, "%.1300s/custom_stages.lua", bust_modfiles_dir(m));
		u64 const k = file_key("custom_stages.lua", path);
		if (k) {
			key = fnv(key ? key : 0xcbf29ce484222325ull, &k, sizeof k);
		}
	}
	return key;
}
