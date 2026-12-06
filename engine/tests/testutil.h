/* testutil.h — the shared helpers for the tests.
 *
 * The battle RAM dump is the validation oracle for the chart and the
 * branch logic, but it lives in the parent repo's git-ignored
 * `proprietary/re/`, and the tests are given the *disc tree* — which is
 * somewhere else entirely. So the dump's path has to be found another
 * way: an environment variable first, then a walk up from the current
 * directory looking for the repo's `proprietary/re`.
 *
 * A missing dump is not an error: the oracle tests skip themselves.
 */
#ifndef BUST_TESTUTIL_H
#define BUST_TESTUTIL_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <sys/stat.h>
#include <unistd.h>

#define BUST_RAM_FILE "SCES01313_battle_ram.bin"

/* The repository's root, found by walking up from `start` looking for
 * the `proprietary/re` directory. Returns 0 when it is not found. */
static int bust_test_repo_root(char const *start, char *out, size_t n)
{
	if (!start || !*start) {
		return 0;
	}
	char buf[1024];
	/* The walk needs an absolute path: a relative "." has no parent to
	 * step to. */
	if (start[0] != '/') {
		if (!getcwd(buf, sizeof(buf))) {
			return 0;
		}
		size_t l = strlen(buf);
		if (l + strlen(start) + 2 >= sizeof(buf)) {
			return 0;
		}
		snprintf(buf + l, sizeof(buf) - l, "/%s", start);
	} else {
		snprintf(buf, sizeof(buf), "%s", start);
	}
	/* Walk up, at most eight levels. */
	for (int depth = 0; depth < 8; depth++) {
		char probe[1200];
		snprintf(probe, sizeof(probe), "%s/proprietary/re", buf);
		struct stat st;
		if (stat(probe, &st) == 0 && S_ISDIR(st.st_mode)) {
			snprintf(out, n, "%s", buf);
			return 1;
		}
		/* Up one level. */
		char *slash = strrchr(buf, '/');
		if (!slash) {
			break;
		}
		if (slash == buf) {
			buf[1] = 0; continue;
		}
		*slash = 0;
		if (!buf[0]) {
			break;
		}
	}
	return 0;
}

/* The battle RAM's path, or NULL when it cannot be found. */
static char const *bust_test_ram_path(char *cache, size_t n)
{
	char const *env = getenv("BUST_BATTLE_RAM");
	if (env && *env) {
		snprintf(cache, n, "%s", env);
		return cache;
	}
	/* From the current directory: the tests run in the engine's
	 * directory, which is one level under the repo's root. */
	char root[1024];
	if (bust_test_repo_root(".", root, sizeof(root))) {
		int k = snprintf(cache, n, "%s/proprietary/re/%s", root, BUST_RAM_FILE);
		struct stat st;
		if (k > 0 && (size_t)k < n && stat(cache, &st) == 0) {
			return cache;
		}
	}
	/* And from the executable's own directory, for a build run from
	 * elsewhere. */
	return NULL;
}


/* ── The frozen battle RAM, read with the explicit accessors ─────────────── */

#include "../src/game/exe.h"
#include "../src/util/bust_a_groove.h"

#define BUST_RAM_BASE 0x80000000u

typedef struct { blob b; } bust_test_ram;

/* Loads the dump; false when it is absent (the test then skips itself). */
static inline bool bust_test_ram_load(bust_test_ram *r)
{
	char full[1200];
	char const *path = bust_test_ram_path(full, sizeof(full));
	return path && blob_read_file(&r->b, path);
}

static inline bool bust_test_ram_has(bust_test_ram const *r, u32 a, u32 n)
{
	return a >= BUST_RAM_BASE && (u64)(a - BUST_RAM_BASE) + n <= r->b.size;
}
static inline u8  bust_test_ram_u8(bust_test_ram const *r, u32 a)
{ return bust_test_ram_has(r, a, 1) ? r->b.data[a - BUST_RAM_BASE] : 0; }
static inline u16 bust_test_ram_u16(bust_test_ram const *r, u32 a)
{ return bust_test_ram_has(r, a, 2) ? rd16(r->b.data + (a - BUST_RAM_BASE)) : 0; }
static inline u32 bust_test_ram_u32(bust_test_ram const *r, u32 a)
{ return bust_test_ram_has(r, a, 4) ? rd32(r->b.data + (a - BUST_RAM_BASE)) : 0; }

/* The EXE from the disc tree given as argv[1]; false when it is absent. */
static inline bool bust_test_exe_load(bust_exe *e, blob *b, char const *disc)
{
	static char const *const names[] = { "SCES_013.13", "SCES_013.13;1" };
	if (!disc || !*disc) {
		return false;
	}
	for (int i = 0; i < 2; i++) {
		char path[1200];
		snprintf(path, sizeof(path), "%s/%s", disc, names[i]);
		if (blob_read_file(b, path) && bust_exe_from_bytes(e, b->data, b->size)) {
			return true;
		}
	}
	return false;
}

#endif
