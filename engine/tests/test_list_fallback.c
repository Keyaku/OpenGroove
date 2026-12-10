/* test_list_fallback.c — the menus' lists without the disc's font (a content-less build): the open font stands in, so a list
 * draws with its rows' targets, its bar and its values (app/ascifont.h bust_ascifont_ready). */
#include <stdio.h>
#include <string.h>

#include "../src/app/ascifont.h"
#include "../src/app/font_text.h"
#include "../src/app/frontend_draw.h"
#include "../src/app/hit.h"
#include "../src/format/assets.h"
#include "../src/script/content.h"

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

int main(void)
{
	printf("test: a list without the disc's font\n");
	bust_font_text_set_dir("build/fonts");
	if (!bust_font_text_available(BUST_TF_SMALL)) {
		printf("no open fonts (make fetches them); skipped\nOK\n"); return 0;
	}
	bust_assets *const a = bust_assets_open("/nonexistent-disc");
	if (a) {
		bust_content_ensure_default(a);
	}
	bust_renderer *const r = bust_gfx_create(512, 256);
	bust_fe_art art;
	memset(&art, 0, sizeof art);
	CHECK(bust_ascifont_ready(&art.font), "the open font stands in");
	bust_fe_list_row const rows[3] = { { "MUSIC VOLUME", "10", true, false, false, NULL, false }, { "LANGUAGE", "ENGLISH", true, false, false, NULL, false },
		{ "SAVES", NULL, true, false, false, NULL, false } };
	bust_hit_begin();
	bust_hit_begin();
	bust_gfx_begin(r, 0);
	bool const drawn = bust_fe_draw_list_flags(&art, r, 0, "OPTIONS", rows, 3, 0, BUST_FE_LIST_APPLY);
	bust_gfx_end(r);
	bust_hit_begin();
	CHECK(drawn, "the list draws");
	bool seen[3] = { false };
	for (int y = 0; y < 256; y++) {
		for (int x = 0; x < 512; x++) {
			int i;
			bust_hit_kind k;
			if (bust_hit_find(x, y, &k, &i) && k == BUST_HIT_LIST && i >= 0 && i < 3) {
				seen[i] = true;
			}
		}
	}
	CHECK(seen[0] && seen[1] && seen[2], "every row a target (%d %d %d)", seen[0], seen[1], seen[2]);
	CHECK(bust_ascifont_width("LANGUAGE", 2) > bust_ascifont_width("LANG", 2), "widths measure the open font");
	int lit = 0;
	u32 const *const px = bust_gfx_pixels(r);
	for (int i = 0; i < 512 * 256; i++) {
		lit += (px[i] & 0xffffff) == 0xffffff;
	}
	CHECK(lit > 50, "white text drawn (%d px)", lit);
	bust_font_text_release(r);
	bust_gfx_destroy(r);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
