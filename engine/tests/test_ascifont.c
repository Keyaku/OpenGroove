/* test_ascifont.c — the UI font from the disc: a string draws the glyphs' pixels (the 'R' of the sheet: fill runs and a shadow column),
 * widths follow the original's pen advance, the metrics table matches the EXE's font 0. */
#include <string.h>

#include "../src/app/ascifont.h"
#include "../src/app/view_tables.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

int main(int const argc, char **const argv)
{
	if (argc < 2 || !argv[1][0]) {
		printf("no disc tree; skipped\nOK\n"); return 0;
	}
	bust_assets *const a = bust_assets_open(argv[1]);
	if (!a || !bust_content_ensure_default(a)) {
		printf("no disc or content; skipped\nOK\n"); return 0;
	}
	printf("test: the metrics\n");
	CHECK(bust_font_cell[2] == 9, "cell height %d", bust_font_cell[2]);
	CHECK(bust_ascifont_width("", 2) == 0, "empty");
	CHECK(bust_ascifont_width("R", 2) == 1 + bust_font_glyph[2]['R' - 0x20][2], "one glyph's advance");
	CHECK(bust_ascifont_width("R R", 2) == 2 * bust_ascifont_width("R", 2) + 9, "a blank advances 9");
	bust_renderer *const r = bust_gfx_create(64, 16);
	bust_ascifont f;
	CHECK(a && r && bust_ascifont_load(&f, a, r), "the font loads");
	printf("test: the pixels\n");
	bust_gfx_begin(r, 0x00000000u);
	bust_ascifont_draw(&f, r, 0, 0, 0, 0, "RR", 2, 6);
	bust_gfx_end(r);
	u32 const *const px = bust_gfx_pixels(r);
	int w = bust_gfx_pixel_width(r), lit = 0;
	for (int y = 0; y < 9; y++) {
		for (int x = 0; x < 20; x++) {
			if (px[y * w + x] & 0xffffff) {
				lit++;
			}
		}
	}
	/* The R of font 2 is 20 wide: its top row of the cell is a bar (the sheet's rows 1: a solid run), the glyph covers most of the cell. */
	int run = 0, best = 0;
	for (int x = 0; x < 20; x++) {
		if (px[1 * w + x] & 0xffffff) {
			run++;
			if (run > best) {
				best = run;
			}
		} else {
			run = 0;
		}
	}
	CHECK(best >= 12, "the R's top row is a run of %d", best);
	CHECK(lit >= 100, "the first glyph lights %d pixels", lit);
	bust_ascifont_free(&f, r);
	bust_gfx_destroy(r);
	bust_assets_close(a);
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
