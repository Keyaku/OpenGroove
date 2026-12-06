/* test_loading_page.c — the loading page against a real one: HEAT (player 1) vs HIRO (player 2), ladder round 1, compared
 * pixel by pixel with the displayed frame of a mode-14 VRAM dump (BUST_LOADING_VRAM: 1024 x 512 x 16-bit, the page at
 * (0, 0)). Without the dump only the page's loading is checked. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/app/loading_page.h"
#include "../src/format/assets.h"
#include "../src/game/region.h"
#include "../src/script/content.h"

static int failures;
static int exp5(unsigned v) { v &= 31; return (int)((v << 3) | (v >> 2)); }
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)

int main(int const argc, char **const argv)
{
	bust_assets *const a = bust_assets_open(argc > 1 ? argv[1] : ".");
	if (!a) {
		printf("no disc; skipped\nOK\n"); return 0;
	}
	if (!bust_content_ensure_default(a)) {
		printf("no content; skipped\nOK\n"); return 0;
	}   /* the fonts are content */
	bust_renderer *const r = bust_gfx_create(512, 256);
	bust_ascifont font;
	bool const have_font = bust_ascifont_load(&font, a, r);
	static bust_loading_page lp;
	CHECK(bust_loading_page_open(&lp, a, r, "PLAYER1E/P_HEATA1.DFS", "PLAYER1E/P_HIROB1.DFS", 0, 8, 0), "the page loads");
	CHECK(lp.art_w[0] == 200 && lp.art_h[0] == 80 && lp.art_w[1] == 160 && lp.name_w[1] == 88, "art %dx%d, %d, name %d",
		lp.art_w[0], lp.art_h[0], lp.art_w[1], lp.name_w[1]);
	/* the EXE's word and columns (English: STAGE at column 38, the round's " 1" at 44): the digit at x 456 as in the dump */
	CHECK(!strcmp(lp.word, "STAGE") && lp.word_col == 38 && lp.num_col == 44, "the word %s at %d, %d", lp.word, lp.word_col, lp.num_col);
	if (have_font) {
		int const nx = 9 * lp.word_col + bust_ascifont_width(lp.word, 2) + 9 * (lp.num_col - lp.word_col - 5);
		CHECK(nx + 9 == 456, "the digit at %d", nx + 9);
	}
	bust_gfx_begin(r, 0xff000000u);
	bust_loading_page_draw(&lp, r, have_font ? &font : NULL);
	bust_gfx_end(r);

	char const *const vp = getenv("BUST_LOADING_VRAM");
	FILE *const f = vp ? fopen(vp, "rb") : NULL;
	if (f) {
		static u8 vram[1024 * 512 * 2];
		size_t const got = fread(vram, 1, sizeof vram, f);
		fclose(f);
		u32 const *const px = bust_gfx_pixels(r);
		int same = 0, total = 0;
		int bad_rows[256] = { 0 };
		for (int y = 0; y < 256; y++) {
			for (int x = 0; x < 512; x++) {
				if (got < sizeof vram) {
					break;
				}
				u16 const c = (u16)(vram[(y * 1024 + x) * 2] | (vram[(y * 1024 + x) * 2 + 1] << 8));
				int const rr = exp5(c), gg = exp5(c >> 5), bb = exp5(c >> 10);   /* the renderer's 5-bit expansion */
				u32 const e = px[y * 512 + x];
				int const er = (e >> 16) & 0xff, eg = (e >> 8) & 0xff, eb = e & 0xff;
				total++;
				if (abs(er - rr) <= 12 && abs(eg - gg) <= 12 && abs(eb - bb) <= 12) {
					same++;
				} else {
					bad_rows[y]++;
				}
			}
		}
		printf("  %d of %d pixels within 12 of the real page\n", same, total);
		if (getenv("BUST_TEST_VERBOSE")) {
			for (int y = 0; y < 256; y++) {
				if (bad_rows[y] > 4) {
					printf("    row %d: %d differ\n", y, bad_rows[y]);
				}
			}
		}
		CHECK(same >= total - total / 1000, "the page matches the real one: %d of %d", same, total);
	} else {
		printf("  (no BUST_LOADING_VRAM: the pixel comparison is skipped)\n");
	}
	/* the announcer (0x80097a6c): HEAT's first name cue, the versus line, HIRO's second; each after the previous ends */
	{
		int const c0 = bust_loading_page_announce(&lp, false);
		int const wait = bust_loading_page_announce(&lp, true);
		int const c1 = bust_loading_page_announce(&lp, false);
		int const c2 = bust_loading_page_announce(&lp, false);
		int const end = bust_loading_page_announce(&lp, false);
		CHECK(c0 == 0x2000 && wait == -1 && c1 == 0x20f0 && c2 == 0x2081 && end == -1 && lp.announce == 4,
			"the announcer's cues %#x %d %#x %#x %d", c0, wait, c1, c2, end);
		lp.frames = 100;
		CHECK(bust_loading_page_done(&lp), "the page closes with the announcer, its frames left or not (the port's)");
		lp.frames = 0;
		lp.announce = 2;
		CHECK(!bust_loading_page_done(&lp), "the page waits for the announcer");
		lp.announce = 4;
		CHECK(bust_loading_page_done(&lp), "then closes");
		/* player 2 as dancer 11 against another dancer takes its first cue */
		lp.dancer[1] = 11;
		lp.announce = 2;
		CHECK(bust_loading_page_announce(&lp, false) == 0x20b0, "dancer 11 as player 2");
		lp.dancer[0] = 11;
		lp.announce = 2;
		CHECK(bust_loading_page_announce(&lp, false) == 0x20b1, "the same dancer twice takes the second");
	}
	bust_loading_page_close(&lp, r);
	{   /* the template page (no page art): 2 s with ANNOUNCE BATTLERS on, none off */
		CHECK(!bust_loading_page_open(&lp, a, r, "NONE/NO_FILE.DFS", "", 0, 1, -1), "no page art: the open says so");
		bust_loading_page_template(&lp, true);
		CHECK(lp.tpl && lp.frames == 2 * bust_region_hz() && !bust_loading_page_done(&lp), "on: it holds 2 s (%d frames)", lp.frames);
		bust_gfx_begin(r, 0);
		bust_loading_page_draw(&lp, r, NULL);
		bust_gfx_end(r);
		bust_loading_page_draw_text(&lp, r);
		lp.frames = 0;
		CHECK(bust_loading_page_done(&lp), "then closes (as long as the round loads: the caller's)");
		bust_loading_page_template(&lp, false);
		CHECK(bust_loading_page_done(&lp), "off: no hold, only the load");
		bust_loading_page_close(&lp, r);
	}
	if (have_font) {
		bust_ascifont_free(&font, r);
	}
	bust_gfx_destroy(r);
	bust_assets_close(a);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
