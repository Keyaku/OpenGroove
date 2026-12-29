/* game_import.c — see game_import.h. */
#include "game_import.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <pthread.h>
#include <sys/stat.h>

#include "../format/discimg.h"
#include "../game/region.h"
#include "bundled_pack.h"
#include "disc_pack.h"
#include "packs.h"
#include "paths.h"
#if defined(__unix__) || defined(__APPLE__)
#include <sys/statvfs.h>
#include <unistd.h>
#endif

#define PACK_MAGIC "BUSTPAK1"   /* pack/pack.c's header */
/* the room an image's import needs beyond the image itself: the pack (about 300 MB) and a margin */
#define PACK_ROOM (400ull << 20)

static struct {
	atomic_int phase, done, total;
	char const *_Atomic reason;
	bool running;
	pthread_t thread;
	char source[1100], name[256], dest[1100], work[1100];
	int fd;
} g;

static void fail(char const *const reason)
{
	atomic_store(&g.reason, reason);
	atomic_store(&g.phase, BUST_IMPORT_PHASE_FAILED);
}

static void on_progress(void *const user, bust_disc_step const step, int const done, int const total)
{
	(void)user;
	(void)step;
	atomic_store(&g.done, done);
	atomic_store(&g.total, total);
}

static unsigned long long free_bytes(char const *const dir)
{
#if defined(__unix__) || defined(__APPLE__)
	struct statvfs v;
	if (statvfs(dir, &v) == 0) {
		return (unsigned long long)v.f_bavail * v.f_frsize;
	}
#else
	(void)dir;
#endif
	return ~0uLL;   /* unknown: the writes say so */
}

static bool ends_with_ci(char const *const s, char const *const suffix)
{
	size_t const n = strlen(s), k = strlen(suffix);
	if (n < k) {
		return false;
	}
	for (size_t i = 0; i < k; i++) {
		char a = s[n - k + i], b = suffix[i];
		if (a >= 'A' && a <= 'Z') {
			a = (char)(a - 'A' + 'a');
		}
		if (a != b) {
			return false;
		}
	}
	return true;
}

/* A pack, copied whole into tmp. */
static bool copy_pack(FILE *in, long long size, char const *const tmp)
{
	FILE *out = fopen(tmp, "wb");
	if (!out) {
		fail("import.cannot_write"); return false;
	}
	enum { BLOCK = 1 << 20 };
	char *const buf = bust_alloc(BLOCK);
	long long copied = 0;
	size_t n;
	atomic_store(&g.total, (int)(size >> 20));
	while (buf && (n = fread(buf, 1, BLOCK, in)) > 0) {
		if (fwrite(buf, 1, n, out) != n) {
			bust_free(buf); fclose(out); remove(tmp); fail("import.cannot_write"); return false;
		}
		copied += (long long)n;
		atomic_store(&g.done, (int)(copied >> 20));
	}
	bust_free(buf);
	if (fclose(out) != 0 || copied != size) {
		remove(tmp); fail("import.cannot_write"); return false;
	}
	return true;
}

static void on_copy(void *const user, int const done_mb, int const total_mb)
{
	(void)user;
	atomic_store(&g.total, total_mb);
	atomic_store(&g.done, done_mb);
}

/* The pack written at `tmp` put in its place and remembered as the disc the next start plays. A destination that is a
 * folder (it ends with '/': the packs' folder) takes the pack under its edition's name, <boot file>.bustpak, or under
 * mod.bustpak when it holds no disc's boot file. */
static bool place(char const *const tmp)
{
	char final[1300];
	size_t const n = strlen(g.dest);
	if (n && g.dest[n - 1] == '/') {
		bust_pack_info info;
		if (!bust_pack_info_read(tmp, &info)) {
			return false;
		}
		snprintf(final, sizeof final, "%s%s.bustpak", g.dest, info.region < BUST_REGION_COUNT ? bust_region_exe_name((bust_region)info.region) : "mod");
	} else {
		snprintf(final, sizeof final, "%s", g.dest);
	}
	if (!bust_replace_file(tmp, final)) {
		return false;
	}
	bust_packs_remember(final);
	return true;
}

static void *run(void *const arg)
{
	(void)arg;
	char tmp[1200];
	size_t const dn = strlen(g.dest);
	snprintf(tmp, sizeof tmp, "%s%s.part", g.dest, dn && g.dest[dn - 1] == '/' ? "import" : "");
	if (!strncmp(g.source, BUST_IMPORT_BUNDLED, strlen(BUST_IMPORT_BUNDLED))) {
		/* a prepared package's own pack (app/bundled_pack.h): copied as it is */
		atomic_store(&g.phase, BUST_IMPORT_PHASE_COPYING);
		char src[1100];
		u64 size = 0;
		if (!bust_bundled_pack_find(src, sizeof src, &size)) {
			fail("import.cannot_read");
		} else if (free_bytes(g.work) < size + (64uLL << 20)) {
			fail("import.no_space");
		} else if (!bust_bundled_pack_copy(src, tmp, on_copy, NULL) || !place(tmp)) {
			remove(tmp); fail("import.cannot_write");
		} else {
			atomic_store(&g.phase, BUST_IMPORT_PHASE_DONE);
		}
		return NULL;
	}
	FILE *in = bust_discimg_fopen(g.source);
	long long size = 0;
	char head[8] = { 0 };
	if (in) {
		fseek(in, 0, SEEK_END);
		size = (long long)ftell(in);
		fseek(in, 0, SEEK_SET);
		if (fread(head, 1, sizeof head, in) != sizeof head) {
			memset(head, 0, sizeof head);
		}
		fseek(in, 0, SEEK_SET);
	}
	if (!in) {
		fail("import.cannot_read");
	} else if (!memcmp(head, PACK_MAGIC, 8)) {
		/* a pack built on a computer: copied as it is */
		atomic_store(&g.phase, BUST_IMPORT_PHASE_COPYING);
		if (free_bytes(g.work) < (unsigned long long)size + (64uLL << 20)) {
			fail("import.no_space");
		} else if (copy_pack(in, size, tmp)) {
			if (place(tmp)) {
				atomic_store(&g.phase, BUST_IMPORT_PHASE_DONE);
			} else {
				remove(tmp); fail("import.cannot_write");
			}
		}
	} else if (ends_with_ci(g.name, ".cue")) {
		fail("import.pick_bin");   /* a cue sheet names its .bin, which the picker does not hand over */
	} else if (free_bytes(g.work) < (unsigned long long)size + PACK_ROOM) {
		fail("import.no_space");
	} else {
		/* a disc image: its files into the work directory, then packed */
		atomic_store(&g.phase, BUST_IMPORT_PHASE_EXTRACTING);
		char out[1200];
		snprintf(out, sizeof out, "%s/import", g.work);
		bust_make_dirs(g.work);
		bust_disc_tree *t = NULL;
		char const *tree = bust_disc_resolve(g.source, out, &t);
		if (!tree) {
			fail("import.not_a_disc");
		} else {
			atomic_store(&g.phase, BUST_IMPORT_PHASE_PACKING);
			int const r = bust_disc_pack(tree, tmp, 0, on_progress, NULL);
			bust_disc_tree_remove(t);
			if (r != 0) {
				remove(tmp); fail("import.not_a_disc");
			} else if (!place(tmp)) {
				remove(tmp); fail("import.cannot_write");
			} else {
				atomic_store(&g.phase, BUST_IMPORT_PHASE_DONE);
			}
		}
	}
	if (in) {
		fclose(in);
	}
	remove(g.work);   /* the work directory, once empty (an image's tree is removed with its files) */
#if defined(__unix__) || defined(__APPLE__)
	if (g.fd >= 0) {
		close(g.fd);
	}
#endif
	g.fd = -1;
	return NULL;
}

bool bust_import_start(char const *const source, int const fd, char const *const name, char const *const dest, char const *const work)
{
	int const ph = atomic_load(&g.phase);
	if (g.running && ph != BUST_IMPORT_PHASE_DONE && ph != BUST_IMPORT_PHASE_FAILED) {
		return false;
	}
	if (g.running) {
		pthread_join(g.thread, NULL); g.running = false;
	}
	snprintf(g.source, sizeof g.source, "%s", source);
	snprintf(g.name, sizeof g.name, "%s", name ? name : "");
	snprintf(g.dest, sizeof g.dest, "%s", dest);
	snprintf(g.work, sizeof g.work, "%s", work);
	g.fd = fd;
	atomic_store(&g.done, 0);
	atomic_store(&g.total, 0);
	atomic_store(&g.reason, (char const *)NULL);
	atomic_store(&g.phase, BUST_IMPORT_PHASE_CHECKING);
	if (pthread_create(&g.thread, NULL, run, NULL) != 0) {
		fail("import.cannot_read"); return false;
	}
	g.running = true;
	return true;
}

bust_import_phase bust_import_status(int *const done, int *const total, char const **const reason)
{
	if (done) {
		*done = atomic_load(&g.done);
	}
	if (total) {
		*total = atomic_load(&g.total);
	}
	if (reason) {
		*reason = atomic_load(&g.reason);
	}
	return (bust_import_phase)atomic_load(&g.phase);
}

void bust_import_close_fd(int const fd)
{
#if defined(__unix__) || defined(__APPLE__)
	if (fd >= 0) {
		close(fd);
	}
#else
	(void)fd;
#endif
}

void bust_import_reset(void)
{
	if (g.running) {
		pthread_join(g.thread, NULL); g.running = false;
	}
	atomic_store(&g.phase, BUST_IMPORT_PHASE_IDLE);
}
