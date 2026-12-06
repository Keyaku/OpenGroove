/* test_bundled_pack.c — a prepared package's pack copied into place (app/bundled_pack.h) on synthetic files: no game data.
 * The copy is whole and reports its progress, a destination of the same size is left alone, one of another size is
 * replaced through its .part file, and a missing source changes nothing. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <unistd.h>

#include "../src/app/bundled_pack.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

static void write_bytes(char const *const path, size_t const n, unsigned char const fill)
{
	FILE *const f = fopen(path, "wb");
	for (size_t i = 0; f && i < n; i++) {
		fputc((int)((fill + i * 7) & 0xff), f);
	}
	if (f) {
		fclose(f);
	}
}

static long size_of(char const *const path)
{
	FILE *const f = fopen(path, "rb");
	if (!f) {
		return -1;
	}
	fseek(f, 0, SEEK_END);
	long const n = ftell(f);
	fclose(f);
	return n;
}

static bool same(char const *const a, char const *const b)
{
	FILE *const fa = fopen(a, "rb"), *const fb = fopen(b, "rb");
	bool eq = fa && fb;
	while (eq) {
		int const x = fgetc(fa), y = fgetc(fb);
		if (x != y) {
			eq = false;
		}
		if (x == EOF) {
			break;
		}
	}
	if (fa) {
		fclose(fa);
	}
	if (fb) {
		fclose(fb);
	}
	return eq;
}

static int last_done, last_total, calls;
static void on_progress(void *const user, int const done, int const total)
{
	(void)user;
	last_done = done;
	last_total = total;
	calls++;
}

int main(void)
{
	printf("test: the bundled pack's copy\n");
	char dir[128], src[256], dest[256], part[300];
	snprintf(dir, sizeof dir, "/tmp/bust_test_bundled_%d", (int)getpid());
	char cmd[300];
	snprintf(cmd, sizeof cmd, "mkdir -p %s", dir);
	if (system(cmd) != 0) {
		printf("FAIL: cannot make %s\n", dir); return 1;
	}
	snprintf(src, sizeof src, "%s/game.bustpak", dir);
	snprintf(dest, sizeof dest, "%s/packs.bustpak", dir);
	snprintf(part, sizeof part, "%s.part", dest);

	size_t const n = (3u << 20) + 12345;   /* over three of the copy's 1 MiB blocks */
	write_bytes(src, n, 1);
	CHECK(bust_bundled_pack_copy(src, dest, on_progress, NULL), "the copy succeeds");
	CHECK(same(src, dest), "the copy is the source byte for byte");
	CHECK(size_of(part) < 0, "no .part file is left");
	CHECK(calls >= 4 && last_done == 3 && last_total == 3, "progress in MB reaches the total (%d calls, %d of %d)", calls, last_done, last_total);

	write_bytes(dest, n, 9);   /* the same size, other bytes: taken as installed */
	calls = 0;
	CHECK(bust_bundled_pack_copy(src, dest, on_progress, NULL) && calls == 0, "a destination of the source's size is left alone");
	CHECK(!same(src, dest), "and keeps its own bytes");

	write_bytes(dest, 100, 9);   /* another size: replaced */
	CHECK(bust_bundled_pack_copy(src, dest, NULL, NULL) && same(src, dest), "a destination of another size is replaced");

	char missing[300];
	snprintf(missing, sizeof missing, "%s/none.bustpak", dir);
	CHECK(!bust_bundled_pack_copy(missing, dest, NULL, NULL), "a missing source fails");
	CHECK(same(src, dest), "and leaves the destination as it was");

	snprintf(cmd, sizeof cmd, "rm -rf %s", dir);
	if (system(cmd) != 0) {
		printf("  (the scratch directory %s stays)\n", dir);
	}
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
