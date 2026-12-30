/* test_extract_floor.c — the floor computed by running each stage overlay (extract/extract_floor.c) equals what the
 * content scripts hold after the write and the load (test_floor checks the floors against the real game's packets). */
#include <stdio.h>
#include <string.h>

#include "../src/extract/extract_floor.h"
#include "../src/format/formats.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)

int main(int const argc, char **const argv)
{
	bust_assets *a = bust_assets_open(argc > 1 ? argv[1] : ".");
	if (!a) {
		printf("no disc; skipped\nOK\n"); return 0;
	}
	CHECK(bust_content_ensure_default(a), "the content scripts");
	size_t exe_size = 0;
	u8 const *exe = bust_assets_file(a, "SCES_013.13", &exe_size);
	for (int id = 0; id < BUST_CONTENT_STAGES && exe; id++) {
		bust_stage_def const *st = bust_content_stage_def(bust_content_get(), id);
		size_t sz = 0;
		u8 const *dfs = bust_assets_file(a, st->file, &sz);
		dfs_archive ar;
		u32 n = 0;
		u8 const *dbi = dfs && dfs_open(&ar, dfs, sz) ? dfs_entry_data(&ar, 0, &n) : NULL;
		static bust_floor_def f;
		char err[128] = "";
		bool ok = dbi && bust_extract_floor(exe, exe_size, dbi, n, id, &f, err, sizeof err);
		CHECK(ok, "%s: %s", st->code, err);
		if (!ok) {
			continue;
		}
		bust_floor_def const *const g = &st->floor;
		int const tiles = f.cols * f.rows;
		bool const same = g->present && f.x0 == g->x0 && f.z0 == g->z0 && f.step == g->step && f.cols == g->cols && f.rows == g->rows
			&& f.tim == g->tim && f.colour == g->colour && !memcmp(f.rgb, g->rgb, 3) && !memcmp(f.normal, g->normal, sizeof f.normal)
			&& !memcmp(f.uv, g->uv, (size_t)tiles * 8) && !memcmp(f.clut_rows, g->clut_rows, (size_t)tiles) && f.eye_above == g->eye_above;
		/* every overlay but STRI's skips its floor while the camera's eye is below it (the disasm: lw 0x80061474, bltz) */
		CHECK(f.eye_above == (strcmp(st->code, "STRI") != 0), "%s's floor eye gate (%d)", st->code, f.eye_above);
		printf("  %s: %dx%d step %d tim %d %s: %s\n", st->code, f.cols, f.rows, f.step, f.tim, f.colour ? "NCDS" : "constant",
			same ? "the scripts hold it" : "DIFFERS from the scripts");
		CHECK(same, "%s's floor round-trips", st->code);
	}
	bust_assets_close(a);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
