/* test_discimg.c — the disc image reader (src/format/discimg.h) against the extracted disc tree.
 *
 *   test_discimg DISC_TREE      with $BUST_DISC_IMAGE naming a .cue, .bin or .iso of the same disc
 *
 * Extracts the image into a scratch directory and compares every file it writes with the tree's copy, byte for byte.
 * A cooked .iso must leave out exactly the XA and STR files. Skipped (passes) without both inputs. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/app/disc_pack.h"
#include "../src/format/discimg.h"

static int failures, compared;
static char const *g_tree, *g_out;

static void check_file(void *const user, char const *const rel)
{
	(void)user;
	char a[1200], b[1200];
	snprintf(a, sizeof a, "%s/%s", g_out, rel);
	snprintf(b, sizeof b, "%s/%s", g_tree, rel);
	blob x, y;
	bool const ox = blob_read_file(&x, a), oy = blob_read_file(&y, b);
	if (!ox || !oy || x.size != y.size || memcmp(x.data, y.data, x.size)) {
		printf("FAIL: %s differs from the tree's\n", rel);
		failures++;
	}
	if (ox) {
		blob_free(&x);
	}
	if (oy) {
		blob_free(&y);
	}
	remove(a);
	compared++;
}

int main(int const argc, char **const argv)
{
	char const *const image = getenv("BUST_DISC_IMAGE");
	if (argc < 2 || !argv[1][0] || !image || !image[0]) {
		printf("test_discimg: skipped (give the disc tree and $BUST_DISC_IMAGE)\n");
		return 0;
	}
	g_tree = argv[1];
	char out[1024];
	snprintf(out, sizeof out, "%s/bust_test_discimg", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp");
	g_out = out;
	char err[512];
	bust_discimg *const d = bust_discimg_open(image, err, sizeof err);
	if (!d) {
		printf("FAIL: %s\n", err); return 1;
	}
	/* the serial: SYSTEM.CNF boots one edition's executable, which the root holds (app/disc_pack.h bust_disc_identify) */
	int const edition = bust_disc_identify(d);
	if (edition < 0) {
		printf("FAIL: the image is not identified by its SYSTEM.CNF\n"); failures++;
	}
	if (bust_discimg_read_root_file(d, "SYSTEM.CNF", (u8 *)err, 4) != 4 || bust_discimg_read_root_file(d, "NO_SUCH.FIL", (u8 *)err, 4) != 0) {
		printf("FAIL: a root file's bytes: SYSTEM.CNF read, a missing name not\n"); failures++;
	}
	bust_discimg_stats st;
	FILE *const quiet = fopen("/dev/null", "w");
	bool const ok = bust_discimg_extract(d, out, quiet ? quiet : stderr, check_file, NULL, &st);
	if (quiet) {
		fclose(quiet);
	}
	bool const raw = bust_discimg_is_raw(d);
	bust_discimg_close(d);
	if (!ok) {
		printf("FAIL: the extraction stopped\n"); failures++;
	}
	if (st.skipped_locale != 1) {
		printf("FAIL: %d entries left out (DUMMY.BIN), expected 1\n", st.skipped_locale); failures++;
	}
	if (raw && st.skipped_xa) {
		printf("FAIL: a raw image left out %d Form 2 files\n", st.skipped_xa); failures++;
	}
	if (!raw && st.skipped_xa != 17) {
		printf("FAIL: a cooked image left out %d Form 2 files, expected 17\n", st.skipped_xa); failures++;
	}
	printf("test_discimg: %s image, %d files compared, %d left out (locale), %d left out (Form 2)\n",
		raw ? "raw" : "cooked", compared, st.skipped_locale, st.skipped_xa);
	if (failures) {
		return 1;
	}
	printf("OK\n");
	return 0;
}
