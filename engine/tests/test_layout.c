/* test_layout.c — the screens' coordinates and the engine's own words as data (script/layout.h, script/page.h,
 * .claude/docs/engine/LAYOUT.md): the values, an edition's variant, the Japanese file over the international one, the anchors
 * against frames of other shapes, the text by id. */
#include <stdio.h>
#include <string.h>

#include "../src/app/view.h"
#include "../src/game/region.h"
#include "../src/gfx/gfx.h"
#include "../src/script/layout.h"
#include "../src/script/page.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)

int main(void)
{
	bust_region_set(BUST_REGION_PAL);
	int n;
	s16 const *const v = bust_lay("menu.row0_y", &n);
	CHECK(v && n == 1 && v[0] == 64, "menu.row0_y: 64 (%d, %d)", v ? v[0] : -1, n);
	CHECK(bust_lay_i("select.origin", 2) == 326 && bust_lay_i("select.origin", 99) == 0, "a value's numbers, 0 past them");
	CHECK(!bust_lay_quiet("title_word.NOSUCH", NULL) && bust_lay_quiet("title_word.MODE", NULL), "the quiet lookup");
	CHECK(bust_layv("no.such")[0] == 0 && bust_layv("no.such")[5] == 0, "a missing value reads as zeros");
	/* an edition's variant: PUSH START at 160 on PAL, 171 on the 60 Hz editions */
	CHECK(bust_lay_i("title.push", 1) == 160, "PAL's push (%d)", bust_lay_i("title.push", 1));
	bust_region_set(BUST_REGION_NTSC_U);
	CHECK(bust_lay_i("title.push", 1) == 171, "NTSC-U's push@NTSC-U (%d)", bust_lay_i("title.push", 1));
	CHECK(bust_lay_i("select.row_pitch", 0) == 21, "NTSC-U lays out as PAL (pitch %d)", bust_lay_i("select.row_pitch", 0));
	/* the Japanese file over the international one */
	bust_region_set(BUST_REGION_JA);
	CHECK(bust_lay_i("title.push", 1) == 171 && bust_lay_i("select.row_pitch", 0) == 18, "JA's own values");
	CHECK(bust_lay_i("menu.row0_y", 0) == 64, "JA reads intl's for a key it lacks");
	CHECK(bust_lay_i("help.button", 0) == 450, "JA's help button (%d)", bust_lay_i("help.button", 0));
	bust_region_set(BUST_REGION_PAL);
	CHECK(bust_lay_i("help.button", 0) == 6, "the cache follows the edition (%d)", bust_lay_i("help.button", 0));

	/* the cache's slots come as names are read: more names than it holds read as missing, the ones it holds stay, and
	 * a new edition starts it again */
	{
		int missing = 0;
		CHECK(bust_lay_i("menu.row0_y", 0) == 64 && bust_lay_i("help.button", 0) == 6, "two values held");
		for (int i = 0; i < 1100; i++) {
			char name[48];
			snprintf(name, sizeof name, "no.such%d", i);
			missing += !bust_lay_quiet(name, NULL);
		}
		CHECK(missing == 1100 && bust_lay_i("menu.row0_y", 0) == 64 && bust_lay_i("help.button", 0) == 6, "a full cache keeps its values");
		CHECK(!bust_lay_quiet("title_word.NOSUCH2", NULL) && bust_layv("title_word.NOSUCH2")[3] == 0, "a name past a full cache reads as missing");
		bust_region_set(BUST_REGION_NTSC_U);
		CHECK(bust_lay_i("title.push", 1) == 171 && bust_lay_quiet("title_word.MODE", NULL), "the cache starts again with the edition");
		bust_region_set(BUST_REGION_PAL);
		CHECK(bust_lay_i("title.push", 1) == 160, "and reads PAL's again");
	}

	/* the anchors: the same numbers at 4:3, the edges on a wide frame, the visible bottom on a tall one */
	CHECK(bust_lay_anchor("hud.score_p2") == BUST_LAY_X_R && bust_lay_anchor("hud.gauge") == BUST_LAY_Y_B && bust_lay_anchor("menu.row0_y") == 0,
		"the anchors read");
	bust_lay_frame const f43 = bust_lay_frame_make(512, 0, 256), wide = bust_lay_frame_make(683, 0, 256), tall = bust_lay_frame_make(512, -8, 265);
	CHECK(bust_lay_ax(0, 100, &f43) == 100 && bust_lay_ax(BUST_LAY_X_L, 100, &f43) == 100 && bust_lay_ax(BUST_LAY_X_R, 100, &f43) == 100, "4:3: every anchor alike");
	CHECK(bust_lay_ax(0, 100, &wide) == 185 && bust_lay_ax(BUST_LAY_X_L, 100, &wide) == 100 && bust_lay_ax(BUST_LAY_X_R, 508, &wide) == 679,
		"16:9: centred, left, right (%d %d %d)", bust_lay_ax(0, 100, &wide), bust_lay_ax(BUST_LAY_X_L, 100, &wide), bust_lay_ax(BUST_LAY_X_R, 508, &wide));
	CHECK(bust_lay_ay(0, 246, &tall) == 246 && bust_lay_ay(BUST_LAY_Y_B, 246, &tall) == 255 && bust_lay_ay(BUST_LAY_Y_T, 4, &tall) == -4,
		"5:4: the composition, the visible bottom, the visible top");
	/* the anchored compositions laid out on the tree give the plain arithmetic for every frame, a narrow one too (C's
	 * halving toward zero) */
	int wrong = 0;
	for (int w = 256; w <= 1400; w++) {
		for (int top = -24; top <= 0; top += 4) {
			for (int bottom = 256; bottom <= 284; bottom += 4) {
				bust_lay_frame const g = bust_lay_frame_make(w, top, bottom);
				wrong += g.x[0] != (w - 512) / 2 || g.x[1] != 0 || g.x[2] != w - 512 || g.y[0] != 0 || g.y[1] != top || g.y[2] != bottom - BUST_GFX_HEIGHT;
			}
		}
	}
	CHECK(wrong == 0, "the anchors' compositions match (w - 512) / 2, 0, w - 512 and 0, top, bottom - 256 (%d frames off)", wrong);
	/* a renderer's frame under the fit */
	bust_renderer *const r = bust_gfx_create(1280, 1024);
	bust_view vw;
	bust_view_for(1280, 1024, &vw);
	bust_gfx_set_view(r, vw.view_w, vw.view_h);
	bust_gfx_set_view_y0(r, -vw.y_shift);
	bust_lay_frame const fr = bust_lay_frame_of(r);
	CHECK(fr.w == 512 && fr.top == -8 && fr.bottom == 265, "the fit's frame %d, %d..%d", fr.w, fr.top, fr.bottom);
	CHECK(bust_lay_y("hud.gauge", 0, &fr) == 255, "the gauge on the visible bottom (%d)", bust_lay_y("hud.gauge", 0, &fr));
	bust_gfx_destroy(r);

	/* the engine's own words (scripts/data/text.bdat) */
	CHECK(!strcmp(bust_text("settings.graphics_type"), "GRAPHICS TYPE") && !strcmp(bust_text("pause.really_quit"), "REALLY QUIT?"),
		"text by id (%s)", bust_text("settings.graphics_type"));
	CHECK(!strcmp(bust_text("notice.auto"), "AUTO  "), "a quoted text keeps its spaces");
	CHECK(!strcmp(bust_text("no.such.text"), "no.such.text"), "a missing id draws as itself");

	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
