/* test_practice_screen.c — practice's level select and result screen (practice_level_select 0x80033bb0, result_screen
 * 0x800340f8): the EXE's strings and x tables, the arrows by level, the choice's tile. */
#include <stdio.h>
#include <string.h>

#include "../src/app/practice_screen.h"
#include "../src/script/content.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

static int lit(bust_renderer *const r, int const x0, int const y0, int const w, int const h)
{
	u32 const *px = bust_gfx_pixels(r);
	int pw = bust_gfx_pixel_width(r), n = 0;
	for (int y = y0; y < y0 + h; y++) {
		for (int x = x0; x < x0 + w; x++) {
			n += (px[y * pw + x] & 0xffffff) != 0;
		}
	}
	return n;
}

int main(int const argc, char **const argv)
{
	printf("test: the practice screens\n");
	if (argc < 2 || !argv[1][0]) {
		printf("no disc tree; skipped\nOK\n"); return 0;
	}
	bust_assets *const as = bust_assets_open(argv[1]);
	bust_exe exe;
	if (!as || !bust_exe_open(&exe, as)) {
		printf("no SCES_013.13; skipped\nOK\n"); return 0;
	}
	if (!bust_content_ensure_default(as)) {
		printf("no content; skipped\nOK\n"); return 0;
	}   /* the fonts are content */
	bust_practice_screen s;
	bust_practice_screen_init(&s, &exe);
	CHECK(s.practice_x == 176 && s.select_x == 88 && s.result_x == 196 && s.retry_x == 78 && s.quit_x == 88 && s.sel_w == 94,
		"the x tables (%d %d %d %d %d %d)", s.practice_x, s.select_x, s.result_x, s.retry_x, s.quit_x, s.sel_w);
	CHECK(!strcmp(s.select, "SELECT START LEVEL") && !strcmp(s.finish, "FINISH COMBO"), "the strings (%s, %s)", s.select, s.finish);
	bust_renderer *const r = bust_gfx_create(512, 256);
	bust_ascifont font;
	bust_hud_art hud;
	CHECK(bust_ascifont_load(&font, as, r), "the font loads");
	bust_hud_art_load(&hud, as, r);
	/* level 1: no left arrow (x 0xd6), the right one (x 0x114); level 4: both */
	bust_gfx_begin(r, 0);
	bust_practice_screen_draw_level(&s, r, &font, &hud, 0);
	bust_gfx_end(r);
	int const left0 = lit(r, 0xd6, 0x6a, 0x16, 0xd), right0 = lit(r, 0x114, 0x6a, 0x16, 0xd), title = lit(r, 176, 0x3a, 80, 12);
	bust_gfx_begin(r, 0);
	bust_practice_screen_draw_level(&s, r, &font, &hud, 3);
	bust_gfx_end(r);
	int const left3 = lit(r, 0xd6, 0x6a, 0x16, 0xd);
	CHECK(title > 40 && left0 == 0 && right0 > 20 && left3 > 20, "level select: title %d, arrows %d / %d, %d", title, left0, right0, left3);
	/* the result: the blue tile under RETRY (x 77..) or QUIT (x ((0xf0 - 94) >> 1) + 0x100 = 329..) */
	bust_gfx_begin(r, 0);
	bust_practice_screen_draw_result(&s, r, &font, 1234, 72, 3, 210, 1);
	bust_gfx_end(r);
	u32 const *px = bust_gfx_pixels(r);
	int const pw = bust_gfx_pixel_width(r);
	/* the tile is half blue over the black (ABR 0) */
	u32 const q = px[201 * pw + 330] & 0xffffff, rt = px[201 * pw + 80] & 0xffffff;
	CHECK(q >= 0x70 && q <= 0x80 && rt == 0, "the tile on QUIT (%06x, %06x)", q, rt);
	CHECK(lit(r, 0x180, 0x53, 40, 12) > 20 && lit(r, 0x32, 0xa3, 80, 12) > 40, "the values and the rows");
	/* the play: a practice battle 40 ticks past its first beat, the bar's yellow frame at (0x32, 0x80) and the texts on
	 * player 1's side */
	{
		static bust_battle_state b;
		bust_battle_start_practice(&b, as, 3, 2, 0);
		u32 const first = bust_beat_time(&b.clock, 0);
		while (b.clock.tick < first + 40 && b.phase == BUST_PHASE_PLAY) {
			bust_battle_set_pad(&b, 0); bust_battle_tick(&b);
		}
		CHECK(b.practice_cursor >= 4 && bust_practice_playhead(&b) >= 0 && bust_practice_playhead(&b) <= 0xaa,
			"the window (cursor %d, playhead %d)", b.practice_cursor, bust_practice_playhead(&b));
		bust_gfx_begin(r, 0);
		bust_practice_screen_draw_play(&s, r, &font, &b);
		bust_gfx_end(r);
		px = bust_gfx_pixels(r);
		CHECK((px[0x80 * pw + 0x40] & 0xffffff) == 0xffff00u && (px[0x88 * pw + 0x32] & 0xffffff) == 0xffff00u, "the bar's frame");
		CHECK(lit(r, 0xfa + 0x14, 0x3a, 40, 12) > 20 && lit(r, 0xfa + 0x14, 0x8a, 60, 12) > 20, "LEVEL and REST BEATS on the other side");
		bust_battle_free(&b);
	}
	bust_ascifont_free(&font, r);
	bust_gfx_destroy(r);
	bust_assets_close(as);
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
