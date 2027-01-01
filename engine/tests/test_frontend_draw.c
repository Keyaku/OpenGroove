/* test_frontend_draw.c — the front end's screens render from the disc's art.
 *
 * Draws the title, the menu and the select headless and checks the picture
 * has content; with $BUST_TEST_SHOTS=DIR it also writes each screen as a PNG. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/app/frontend_draw.h"
#include "../src/app/hit.h"
#include "../src/app/ui_record.h"
#include "../src/pack/png.h"
#include "../src/script/content.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

/* The share of pixels that are not black, in percent. */
static int lit_percent(bust_renderer *const r)
{
	u32 const *px = bust_gfx_pixels(r);
	int n = bust_gfx_pixel_width(r) * bust_gfx_pixel_height(r), lit = 0;
	for (int i = 0; i < n; i++) {
		if (px[i] & 0x00ffffffu) {
			lit++;
		}
	}
	return lit * 100 / n;
}

static void shot(bust_renderer *const r, char const *const name)
{
	char const *const dir = getenv("BUST_TEST_SHOTS");
	if (!dir) {
		return;
	}
	int w = bust_gfx_pixel_width(r), h = bust_gfx_pixel_height(r);
	u32 const *px = bust_gfx_pixels(r);
	u8 *rgb = bust_alloc((size_t)w * h * 3);
	for (int i = 0; i < w * h; i++) {
		rgb[i * 3] = (u8)(px[i] >> 16); rgb[i * 3 + 1] = (u8)(px[i] >> 8); rgb[i * 3 + 2] = (u8)px[i];
	}
	size_t n = 0;
	u8 *png = bust_png_encode(rgb, (u32)w, (u32)h, 3, &n);
	char path[512];
	snprintf(path, sizeof(path), "%s/%s.png", dir, name);
	FILE *const f = fopen(path, "wb");
	if (f && png) {
		fwrite(png, 1, n, f);
	}
	if (f) {
		fclose(f);
	}
	bust_free(png);
	bust_free(rgb);
}

/* The lit share (%) of the framebuffer's columns left of x0 and right of x1 (a wide frame's sides). */
static int side_lit(bust_renderer *const r, int x0, int const x1)
{
	u32 const *px = bust_gfx_pixels(r);
	int pw = bust_gfx_pixel_width(r), ph = bust_gfx_pixel_height(r), lit = 0, n = 0;
	for (int y = 0; y < ph; y++) {
		for (int x = 0; x < pw; x++) {
			if (x >= x0 && x < x1) {
				continue;
			}
			n++;
			if (px[y * pw + x] & 0x00ffffffu) {
				lit++;
			}
		}
	}
	return n ? lit * 100 / n : 0;
}

/* How far the brightness of a column near x (4 either side) is from its two neighbours' mean, at the most, in tenths of a
 * level: a vertical line there shows as a peak. */
static int column_peak(bust_renderer *const r, int const x)
{
	enum { NEAR = 5, COLUMNS = 2 * NEAR + 1 };
	u32 const *const px = bust_gfx_pixels(r);
	int const pw = bust_gfx_pixel_width(r), ph = bust_gfx_pixel_height(r);
	int mean[COLUMNS] = { 0 }, peak = 0;
	for (int i = 0; i < COLUMNS; i++) {
		for (int y = 0; y < ph; y++) {
			u32 const c = px[y * pw + x - NEAR + i];
			mean[i] += (int)((c >> 16 & 0xff) + (c >> 8 & 0xff) + (c & 0xff));
		}
		mean[i] = mean[i] * 10 / (3 * ph);
	}
	for (int i = 1; i + 1 < COLUMNS; i++) {
		int const d = abs(mean[i] - (mean[i - 1] + mean[i + 1]) / 2);
		peak = d > peak ? d : peak;
	}
	return peak;
}

/* Draws f in a 768-unit view (16:9-ish at 256 high) and returns the sides' lit share. */
static int wide_sides(bust_frontend const *const f, bust_fe_art const *const art, bust_renderer *const r, char const *const name)
{
	bust_gfx_set_view(r, 768, 256);
	bust_gfx_begin(r, 0);
	bust_fe_draw(f, art, r);
	bust_gfx_end(r);
	int pw = bust_gfx_pixel_width(r), lit = side_lit(r, pw * 128 / 768 - 1, pw * 640 / 768 + 1);
	shot(r, name);
	bust_gfx_set_view(r, 0, 0);
	return lit;
}

/* The long list drawn for 30 ticks, a frame a tick: a view that moved has eased to its place. */
static void wheel_frames(bust_fe_art const *const art, bust_renderer *const r, bust_fe_list_row const *const rows, u32 *const tick)
{
	for (int k = 0; k < 30; k++) {
		bust_gfx_begin(r, 0);
		bust_fe_draw_list(art, r, ++*tick, "WHEEL", rows, 30, 0);
		bust_gfx_end(r);
		bust_hit_begin();
	}
}

int main(int const argc, char **const argv)
{
	{
		/* the menu's rows are a data file (engine/scripts/data/menus/main.bdat) */
		bust_assets *const ca = bust_assets_open(argc > 1 ? argv[1] : ".");
		if (!ca || !bust_content_ensure_default(ca)) {
			printf("no disc or content; skipped\nOK\n"); return 0;
		}
	}
	printf("test: the front end's screens draw\n");
	bust_assets *const a = bust_assets_open(argc > 1 ? argv[1] : ".");
	if (!a) {
		printf("no assets\n"); return 1;
	}
	bust_renderer *const r = bust_gfx_create(512, 256);
	bust_fe_art art;
	bust_fe_art_load(&art, a, r, true);
	CHECK(art.title[0] && art.title[1] && art.panel, "the art loads (%u %u %u)", art.title[0], art.title[1], art.panel);

	bust_records rec;
	bust_records_init(&rec);
	rec.clear_a = 1;
	rec.cleared[2] = 1;
	bust_frontend f;
	bust_fe_init(&f, &rec, true);
	for (int i = 0; i < 64; i++) {
		bust_fe_tick(&f, 0);
	}
	bust_gfx_begin(r, 0);
	bust_fe_draw(&f, &art, r);
	bust_fe_draw_text(&f, r, false);
	bust_gfx_end(r);
	CHECK(lit_percent(r) > 80, "the title fills the screen (%d%%)", lit_percent(r));
	{
		/* PUSH START BUTTON in the EXE's font at y 0xa0 (the blink on against off), the copyright strip lit at y 233 */
		static u32 on_px[512 * 240];
		bust_frontend on = f;
		on.blink_on = true;
		bust_gfx_begin(r, 0);
		bust_fe_draw(&on, &art, r);
		bust_gfx_end(r);
		u32 const *px = bust_gfx_pixels(r);
		int const pw = bust_gfx_pixel_width(r), ox = (bust_gfx_width(r) - 512) / 2;
		for (int y = 0; y < 240; y++) {
			for (int x = 0; x < 512; x++) {
				on_px[y * 512 + x] = px[y * pw + ox + x] & 0xffffff;
			}
		}
		bust_frontend off = f;
		off.blink_on = false;
		bust_gfx_begin(r, 0);
		bust_fe_draw(&off, &art, r);
		bust_gfx_end(r);
		px = bust_gfx_pixels(r);
		int diff = 0, strip = 0;
		for (int y = 158; y < 172; y++) {
			for (int x = 150; x < 362; x++) {
				diff += (px[y * pw + ox + x] & 0xffffff) != on_px[y * 512 + x];
			}
		}
		for (int x = 114; x < 397; x++) {
			strip += (on_px[236 * 512 + x] & 0xffffff) != 0;
		}
		CHECK(diff > 100 && strip > 50, "PUSH START BUTTON drawn (%d pixels), the strip lit (%d)", diff, strip);
	}
	shot(r, "title");
	{
		int lit = wide_sides(&f, &art, r, "title_wide");
		CHECK(lit > 80, "a wide frame's sides are filled on the title (%d%%)", lit);
		/* drawn a pixel a unit, no line stands where the picture ends and its mirrored sides begin */
		bust_renderer *const wide = bust_gfx_create(768, 256);
		bust_fe_art wide_art;
		bust_fe_art_load(&wide_art, a, wide, true);
		wide_sides(&f, &wide_art, wide, "title_wide_1x");
		int const left = column_peak(wide, 128), right = column_peak(wide, 640);
		CHECK(left < 30 && right < 30, "no line at the title picture's edges on a wide frame (left %d, right %d tenths of a level)", left, right);
		bust_fe_art_free(&wide_art, wide);
		bust_gfx_destroy(wide);
	}

	bust_fe_tick(&f, 0x08);   /* Start */
	while (!bust_menu_intro_done(&f.menu_intro)) {
		bust_fe_tick(&f, 0);
	}
	bust_gfx_begin(r, 0);
	bust_fe_draw(&f, &art, r);
	bust_fe_draw_text(&f, r, bust_fe_menu_art(&art));
	bust_gfx_end(r);
	CHECK(f.screen == BUST_FE_MENU && lit_percent(r) > 50, "the menu draws on the panel (%d%%)", lit_percent(r));
	{
		/* the real game's idle menu (one pad, nothing cleared: versus and the Dance View unavailable): the gold frame's left bar
		 * at x 136 (row 0, y 59..86); the unavailable row 1 at brightness 48 against row 2's 128 (the brightest pixel of each
		 * row's label; the noise left out, it shows through the labels' transparent texels) */
		bust_records none;
		bust_records_init(&none);
		bust_frontend m;
		bust_fe_init(&m, &none, false);
		bust_fe_tick(&m, 0x08);
		while (!bust_menu_intro_done(&m.menu_intro)) {
			bust_fe_tick(&m, 0);
		}
		bust_gfx_begin(r, 0);
		bust_fe_draw(&m, &art, r);
		bust_gfx_end(r);
		u32 const *px = bust_gfx_pixels(r);
		int const pw = bust_gfx_pixel_width(r), ox = (bust_gfx_width(r) - 512) / 2;
		CHECK((px[70 * pw + ox + 136] & 0xffffff) == 0xffd600u, "the menu's gold frame at x 136 (%06x)", px[70 * pw + ox + 136] & 0xffffff);
		/* its boxes (the real menu's LineF3 pairs): top lines y 59 / 60, bottom 85 / 86, across x 138..374 */
		CHECK((px[59 * pw + ox + 250] & 0xffffff) == 0xffd600u && (px[60 * pw + ox + 250] & 0xffffff) == 0xffd600u &&
			(px[85 * pw + ox + 250] & 0xffffff) == 0xffd600u && (px[86 * pw + ox + 250] & 0xffffff) == 0xffd600u, "the menu frame's top and bottom lines");
		u32 const mnoise = art.menu_noise;
		art.menu_noise = 0;
		bust_gfx_begin(r, 0);
		bust_fe_draw(&m, &art, r);
		bust_gfx_end(r);
		art.menu_noise = mnoise;
		px = bust_gfx_pixels(r);
		int max1 = 0, max2 = 0;
		for (int y = 100; y < 117; y++) {
			for (int x = 140; x < 380; x++) {
				int const g1 = (int)((px[y * pw + ox + x] >> 8) & 0xff), g2 = (int)((px[(y + 36) * pw + ox + x] >> 8) & 0xff);
				if (g1 > max1) {
					max1 = g1;
				}
				if (g2 > max2) {
					max2 = g2;
				}
			}
		}
		CHECK(m.menu_count == 6 && !m.menu_row[1].enabled && max1 * 2 < max2, "the unavailable row is dimmed (%d against %d)", max1, max2);
		{
			/* MENU LETTERING CUSTOM: the rows and the header in the cut letters; the unavailable row still dimmed, the
			 * header's pixels not the label sheet's */
			u32 *const orig = malloc((size_t)pw * 40 * sizeof *orig);
			bust_gfx_begin(r, 0);
			bust_fe_draw(&m, &art, r);
			bust_gfx_end(r);
			memcpy(orig, bust_gfx_pixels(r), (size_t)pw * 40 * sizeof *orig);
			art.custom_lettering = true;
			art.menu_noise = 0;
			bust_gfx_begin(r, 0);
			bust_fe_draw(&m, &art, r);
			bust_gfx_end(r);
			art.menu_noise = mnoise;
			art.custom_lettering = false;
			px = bust_gfx_pixels(r);
			int c1 = 0, c2 = 0, diff = 0;
			for (int y = 100; y < 117; y++) {
				for (int x = 140; x < 380; x++) {
					int const g1 = (int)((px[y * pw + ox + x] >> 8) & 0xff), g2 = (int)((px[(y + 36) * pw + ox + x] >> 8) & 0xff);
					if (g1 > c1) {
						c1 = g1;
					}
					if (g2 > c2) {
						c2 = g2;
					}
				}
			}
			for (int i = 0; i < pw * 30; i++) {
				if ((orig[i] ^ px[i]) & 0xffffff) {
					diff++;
				}
			}
			free(orig);
			CHECK(c2 > 0 && c1 * 2 < c2, "custom lettering: the rows drawn, the unavailable one dimmed (%d against %d)", c1, c2);
			CHECK(diff > 0, "custom lettering: the header differs from the label sheet's (%d px)", diff);
		}
		{
			/* the options list in place: text rows in the menus' font, no gold frame (a text row's cursor is its brighter
			 * palette); the noise and header stay */
			bust_frontend o = m;
			o.menu_cursor = 3;
			bust_fe_tick(&o, 0x08);
			CHECK(!strcmp(o.menu_name, "options") && o.menu_count == 5, "the options list (%s, %d)", o.menu_name, o.menu_count);
			art.menu_noise = 0;
			bust_gfx_begin(r, 0);
			bust_fe_draw(&o, &art, r);
			bust_gfx_end(r);
			art.menu_noise = mnoise;
			px = bust_gfx_pixels(r);
			int first, shown, pitch = bust_fe_menu_layout(&o, &first, &shown);
			int text = 0, gold = 0, y0 = bust_fe_menu_row0(&o);
			for (int y = y0; y < y0 + 17; y++) {
				for (int x = 140; x < 380; x++) {
					text += (px[y * pw + ox + x] & 0xffffff) != 0 && (px[y * pw + ox + x] & 0xffffff) != 0xffd600u;
				}
			}
			for (int y = y0 - 5; y < y0 + 23; y++) {
				for (int x = 100; x < 412; x++) {
					gold += (px[y * pw + ox + x] & 0xffffff) == 0xffd600u;
				}
			}
			CHECK(shown == 5 && pitch >= 30 && text > 100 && gold == 0, "SOUND's text (%d pixels), five rows (%d, pitch %d) and no gold frame (%d)", text, shown, pitch, gold);
			/* the help in the bar's middle: its reserve moves nothing on a submenu, the last row's frame ends
			 * above the bar */
			bust_fe_set_help_reserve(bust_fe_help_box_height() + 3);
			int hf, hs, hp = bust_fe_menu_layout(&o, &hf, &hs);
			int const hy0 = bust_fe_menu_row0(&o);
			CHECK(hy0 + hp * (hs - 1) + 23 <= 256 - BUST_FE_BAR_H - 3 && hp >= 20 && hp == pitch && hs == shown && hy0 == y0,
				"OPTIONS clears the bar, the help's reserve moves nothing (pitch %d, last row ends %d)", hp, hy0 + hp * (hs - 1) + 23);
			bust_fe_set_help_reserve(0);
			{   /* a list longer than the room under the bar keeps the least pitch, shows fewer rows and scrolls to its cursor */
				bust_frontend lg = o;
				lg.menu_count = 12;
				for (int i = 1; i < lg.menu_count; i++) {
					lg.menu_row[i] = lg.menu_row[0];
				}
				lg.menu_cursor = 11;
				int lf, ls, lp = bust_fe_menu_layout(&lg, &lf, &ls);
				int const ly0 = bust_fe_menu_row0(&lg);
				/* text rows: the last one reaches its letters' cell and 2 under its y */
				CHECK(lp >= bust_lay_i("menu.pitch_min", 0) && ls < 12 && lf + ls == 12 && ly0 + lp * (ls - 1) + 2 + bust_ascifont_cell(2) <= 256 - BUST_FE_BAR_H,
					"a long list in place scrolls at the least pitch (pitch %d, rows %d from %d)", lp, ls, lf);
			}
			/* a list in place is a submenu: the bottom bar (its blue top line) with BACK */
			CHECK((px[(bust_gfx_height(r) - BUST_FE_BAR_H) * pw + ox + 10] & 0xffff00) == 0 && (px[(bust_gfx_height(r) - BUST_FE_BAR_H) * pw + ox + 10] & 0xff) >= 0x40,
				"the bottom bar under the list, its blue line half see-through (%06x)",
				px[(bust_gfx_height(r) - BUST_FE_BAR_H) * pw + ox + 10] & 0xffffff);
			/* its title is the option pages' OPTION word (OPTION.DFS entry 4, 144 x 18 at x 184, y 6), not the text font: the
			 * band's centre row lit across the word's width */
			int band = 0;
			for (int x = 184; x < 184 + 144; x++) {
				band += (px[15 * pw + ox + x] & 0xffffff) != (px[15 * pw + ox + 150] & 0xffffff);
			}
			CHECK(art.opt_sheet && band > 20, "OPTIONS in the headers' lettering (%d pixels differ from the band)", band);
			/* the main menu over the touch screen's bar, measured without the static: from the band to the first row's gold frame
			 * as far as from the last row's lowest pixel (EXTRA, letters without a frame) to the bar */
			bust_frontend c = m;
			c.menu_cursor = 0;
			bust_fe_set_bar_room(true);
			art.menu_noise = 0;
			bust_gfx_begin(r, 0);
			bust_fe_draw(&c, &art, r);
			bust_gfx_end(r);
			art.menu_noise = mnoise;
			px = bust_gfx_pixels(r);
			int lit0 = -1, lit1 = -1;
			for (int y = 34; y < 256 - BUST_FE_BAR_H; y++) {
				for (int x = 100; x < 412; x++) {
					if (px[y * pw + ox + x] & 0xffffff) {
						lit0 = lit0 < 0 ? y : lit0;
						lit1 = y;
					}
				}
			}
			int const over = lit0 - 33, under = 256 - BUST_FE_BAR_H - (lit1 + 1);
			CHECK(lit0 > 34 && over - under <= 1 && under - over <= 1, "the main menu's rows centred between the band and the bar (%d over, %d under, rows %d..%d, last %s)",
				over, under, lit0, lit1, c.menu_row[c.menu_count - 1].label);
			bust_fe_set_bar_room(false);
		}
		/* the leave's tube: in its last phase only row 127 is lit, then the frame is black */
		bust_fe_tick(&m, BUST_PAD_START);
		while (m.menu_intro.draw_sub != BUST_MENU_LEAVE_TUBE_H && m.screen == BUST_FE_MENU) {
			bust_fe_tick(&m, 0);
		}
		bust_gfx_begin(r, 0);
		bust_fe_draw(&m, &art, r);
		bust_gfx_end(r);
		px = bust_gfx_pixels(r);
		int on_row = 0, off_row = 0;
		for (int y = 0; y < 240; y++) {
			for (int x = 0; x < 512; x++) {
				if (px[y * pw + ox + x] & 0xffffff) {
					if (y == 127) {
						on_row++;
					} else {
						off_row++;
					}
				}
			}
		}
		CHECK(on_row > 100 && off_row == 0, "the menu's tube is row 127 alone (%d, %d)", on_row, off_row);
		while (m.menu_intro.draw_sub != BUST_MENU_LEAVE_WAIT && m.screen == BUST_FE_MENU) {
			bust_fe_tick(&m, 0);
		}
		bust_gfx_begin(r, 0);
		bust_fe_draw(&m, &art, r);
		bust_gfx_end(r);
		CHECK(lit_percent(r) == 0, "black after the menu's tube (%d%%)", lit_percent(r));
	}
	shot(r, "menu");

	bust_fe_tick(&f, 0x08);
	while (f.screen == BUST_FE_MENU) {
		bust_fe_tick(&f, 0);   /* the menu's leave */
	}
	/* The select's intro: ten ticks in, the screen is the fading noise only (no header, no list). */
	for (int i = 0; i < 10; i++) {
		bust_fe_tick(&f, 0);
	}
	bust_gfx_begin(r, 0);
	bust_fe_draw(&f, &art, r);
	bust_gfx_end(r);
	{
		u32 const *px = bust_gfx_pixels(r);
		int pw = bust_gfx_pixel_width(r), ox = (bust_gfx_width(r) - 512) / 2;
		CHECK(f.screen == BUST_FE_SELECT && lit_percent(r) > 50, "the intro's noise fills the screen (%d%%)", lit_percent(r));
		CHECK((px[49 * pw + ox + 216] & 0xffffff) != 0xffff00u, "no cursor bracket during the intro");
	}
	while (!bust_sel_intro_done(&f.sel_intro)) {
		bust_fe_tick(&f, 0);
	}
	bust_gfx_begin(r, 0);
	bust_fe_draw(&f, &art, r);
	bust_fe_draw_text(&f, r, bust_fe_screen_art(&f, &art));
	bust_gfx_end(r);
	CHECK(f.screen == BUST_FE_SELECT && lit_percent(r) > 50, "the select draws (%d%%)", lit_percent(r));
	CHECK(bust_fe_screen_art(&f, &art), "the select's own art loaded (kind %d)", (int)f.kind);
	if (bust_fe_screen_art(&f, &art)) {
		/* the black line between the list and the right column (x 324..325: the list ends at 323, the column starts at 326)
		 * is there on the 512 frame and on a wide one (768 units on these 512 pixels: x 452..453, pixels 301 and 302) */
		u32 const *px = bust_gfx_pixels(r);
		int const pw = bust_gfx_pixel_width(r);
		int black = 0, wide_black = 0;
		for (int y = 60; y < 240; y++) {
			black += (px[y * pw + 324] & 0xffffff) == 0 && (px[y * pw + 325] & 0xffffff) == 0;
		}
		bust_gfx_set_view(r, 768, 256);
		bust_gfx_begin(r, 0);
		bust_fe_draw(&f, &art, r);
		bust_gfx_end(r);
		px = bust_gfx_pixels(r);
		for (int y = 60; y < 240; y++) {
			wide_black += (px[y * pw + 301] & 0xffffff) == 0 && (px[y * pw + 302] & 0xffffff) == 0;
		}
		bust_gfx_set_view(r, 0, 0);
		CHECK(black == 180, "the line between the list and the right column is black (%d of 180 rows)", black);
		CHECK(wide_black == 180, "and on a wide frame (%d of 180 rows)", wide_black);
	}
	{
		int lit = wide_sides(&f, &art, r, "select_wide");
		CHECK(lit > 80, "a wide frame's sides are filled on the select (%d%%)", lit);
		bust_gfx_begin(r, 0);
		bust_fe_draw(&f, &art, r);
		bust_fe_draw_text(&f, r, bust_fe_screen_art(&f, &art));
		bust_gfx_end(r);
	}
	if (bust_fe_screen_art(&f, &art)) {
		/* the real game's layout (.claude/docs/decomp/overlay_select.md "The layout"): slot 0's bracket at x 216..217, y 41..55, in the
		 * centre column; the yellow frame of the left column at x 30; the portrait centred on (96, 142) in the left column */
		u32 const *px = bust_gfx_pixels(r);
		int pw = bust_gfx_pixel_width(r), ox = (bust_gfx_width(r) - 512) / 2;
		CHECK((px[49 * pw + ox + 216] & 0x00ffffffu) == 0x00ffff00u, "the cursor bracket is yellow (%06x)", px[49 * pw + ox + 216] & 0xffffff);
		CHECK((px[150 * pw + ox + 30] & 0x00ffffffu) == 0x00ffff00u, "the left frame is yellow (%06x)", px[150 * pw + ox + 30] & 0xffffff);
		/* and their boxes (the real select's LineF3 pairs, a RAM dump of the idle select): the cursor's top and bottom lines at
		 * y 41 / 42 and 54 / 55 across x 218..291, the portrait frame's at y 59 / 60 and 223 / 224 */
#define YEL(x, y) ((px[(y) * pw + ox + (x)] & 0x00ffffffu) == 0x00ffff00u)
		CHECK(YEL(250, 41) && YEL(250, 42) && YEL(250, 54) && YEL(250, 55), "the cursor's box: top and bottom lines");
		CHECK(YEL(40, 59) && YEL(40, 60) && YEL(40, 223) && YEL(40, 224) && YEL(31, 150) && YEL(161, 150), "the portrait frame's box (beside the portrait, which is drawn over it)");
#undef YEL
#undef RED
		static u32 with[512 * 240];
		int n = 0;
		for (int y = 60; y < 220; y += 4) {
			for (int x = ox + 60; x < ox + 130; x += 4) {
				with[n++] = px[y * pw + x] & 0xffffff;
			}
		}
		u32 const keep = art.sel_portrait[0];
		art.sel_portrait[0] = 0;
		bust_gfx_begin(r, 0);
		bust_fe_draw(&f, &art, r);
		bust_gfx_end(r);
		art.sel_portrait[0] = keep;
		px = bust_gfx_pixels(r);
		int differs = 0;
		n = 0;
		for (int y = 60; y < 220; y += 4) {
			for (int x = ox + 60; x < ox + 130; x += 4) {
				differs += (px[y * pw + x] & 0xffffff) != with[n++];
			}
		}
		CHECK(differs > 100, "the portrait is drawn in the left column (%d sample points differ without it)", differs);
		/* The confirm's curtain half shut (0x801ca84c = 120, the real game's frame 135): above y 153 the left column changes
		 * (curtain and emblem over the portrait), below it the portrait is unchanged. The noise is left out of both: it moves
		 * down with the curtain and shows through the portrait's transparent texels. */
		u32 const noise = art.sel_noise;
		art.sel_noise = 0;
		bust_gfx_begin(r, 0);
		bust_fe_draw(&f, &art, r);
		bust_gfx_end(r);
		px = bust_gfx_pixels(r);
		static u32 open_px[512 * 240];
		for (int y = 0; y < 240; y++) {
			for (int x = 0; x < 512; x++) {
				open_px[y * 512 + x] = px[y * pw + ox + x] & 0xffffff;
			}
		}
		bust_frontend half = f;
		half.sel_intro.curtain[0] = 120;
		bust_gfx_begin(r, 0);
		bust_fe_draw(&half, &art, r);
		bust_gfx_end(r);
		px = bust_gfx_pixels(r);
		int above = 0, below = 0;
		for (int y = 60; y < 150; y += 3) {
			for (int x = 60; x < 130; x += 3) {
				above += (px[y * pw + ox + x] & 0xffffff) != open_px[y * 512 + x];
			}
		}
		for (int y = 156; y < 230; y += 3) {
			for (int x = 60; x < 130; x += 3) {
				below += (px[y * pw + ox + x] & 0xffffff) != open_px[y * 512 + x];
			}
		}
		CHECK(above > 300 && below == 0, "the curtain covers the portrait above its edge only (%d above, %d below)", above, below);
		art.sel_noise = noise;
		/* The port's Free Play: R1 opens the second side's curtain; after the first confirm the cursor's connector runs to the
		 * right column (its rail at x 335..338, the stub at y 129) and the opponent's portrait is drawn there. */
		{
			bust_frontend fp = f;
			bust_fe_tick(&fp, BUST_PAD_R1);
			for (int i = 0; i < 40; i++) {
				bust_fe_tick(&fp, 0);
			}
			CHECK(fp.free_play && fp.sel_intro.curtain[1] == 0, "Free Play opens the second side (%d)", fp.sel_intro.curtain[1]);
			bust_fe_tick(&fp, BUST_PAD_START);
			bust_fe_tick(&fp, 0);
			bust_fe_tick(&fp, BUST_PAD_DOWN);
			bust_fe_tick(&fp, 0);
			CHECK(fp.fp_phase == 1 && fp.fp_slot == 1, "the opponent's pick (%d, %d)", fp.fp_phase, fp.fp_slot);
			bust_gfx_begin(r, 0);
			bust_fe_draw(&fp, &art, r);
			bust_gfx_end(r);
			px = bust_gfx_pixels(r);
#define YEL(x, y) ((px[(y) * pw + ox + (x)] & 0x00ffffffu) == 0x00ffff00u)
#define RED(x, y) ((px[(y) * pw + ox + (x)] & 0x00ffffffu) == 0x00ff0000u)
			CHECK(RED(336, 100) && RED(345, 129) && !YEL(174, 100) && !RED(174, 100), "the connector runs to the right column, in its red");
#undef YEL
#undef RED
			int lit = 0;
			for (int y = 80; y < 210; y += 4) {
				for (int x = 380; x < 450; x += 4) {
					lit += (px[y * pw + ox + x] & 0xffffff) != 0;
				}
			}
			CHECK(lit > 200, "the opponent's portrait is drawn (%d)", lit);
			shot(r, "select_free_play");
			bust_fe_tick(&fp, BUST_PAD_CIRCLE);
			bust_fe_tick(&fp, BUST_PAD_L1);
			for (int i = 0; i < 40; i++) {
				bust_fe_tick(&fp, 0);
			}
			CHECK(!fp.free_play && fp.sel_intro.curtain[1] == 0xdf, "Story Mode shuts it again (%d)", fp.sel_intro.curtain[1]);
		}
		/* The port's mouse: the drawn rows are the targets (app/hit.h); row 3's middle is slot 3, and pointing there moves the
		 * cursor without a sound (the pointer's moves are silent). */
		{
			bust_frontend mp = f;
			bust_hit_begin();
			bust_gfx_begin(r, 0);
			bust_fe_draw(&mp, &art, r);
			bust_gfx_end(r);
			bust_hit_begin();
			bust_hit_kind hk;
			int hi = -1;
			bool found = bust_hit_find(ox + 250, 44 + 21 * 3 + 4, &hk, &hi);
			CHECK(found && hk == BUST_HIT_SELECT && hi == 3, "the mouse finds slot 3 (%d, %d)", (int)hk, hi);
			mp.point = hi;
			bust_fe_tick(&mp, 0);
			/* the pointer's move sounds on its own voice (cue_hover) */
			CHECK(mp.slot == 3 && mp.cue == BUST_FE_SEL_CUE_MOVE && mp.cue_hover, "pointing moves the cursor with the hover cue (%d, cue %x)", mp.slot, mp.cue);
			bust_fe_tick(&mp, 0);
			CHECK(mp.cue == 0 && !mp.cue_hover, "and only once (cue %x)", mp.cue);
		}
		/* The port's list scroll: with the four unlockable dancers open the list has 14 rows; on the last the list has
		 * scrolled four rows (84 px) and its bracket and name are drawn. */
		{
			bust_frontend sc = f;
			bust_records all = *f.records;
			all.clear_a = all.clear_b = all.unlock5 = all.unlock3 = 1;
			sc.records = &all;
			int rows[BUST_ROSTER_MAX];
			CHECK(bust_fe_sel_rows(&sc, rows) == 14, "14 rows with every dancer open");
			bust_fe_tick(&sc, BUST_PAD_UP);
			for (int i = 0; i < 20; i++) {
				bust_fe_tick(&sc, 0);
			}
			CHECK(sc.slot == 13 && sc.sel_scroll == 84, "the list scrolls to the last row (slot %d, scroll %d)", sc.slot, sc.sel_scroll);
			bust_gfx_begin(r, 0);
			bust_fe_draw(&sc, &art, r);
			bust_gfx_end(r);
			px = bust_gfx_pixels(r);
			int yb = 44 + 21 * 13 - 84 + 3, yel = 0;
			for (int x = 190; x < 320; x++) {
				yel += (px[yb * pw + ox + x] & 0xffffff) == 0xffff00u;
			}
			CHECK(yel > 8 && (px[(yb - 4) * pw + ox + 184] & 0xffffff) != 0xffff00u, "the connector reaches the last row (%d)", yel);
			shot(r, "select_scrolled");
			bust_fe_tick(&sc, BUST_PAD_DOWN);
			for (int i = 0; i < 20; i++) {
				bust_fe_tick(&sc, 0);
			}
			CHECK(sc.slot == 0 && sc.sel_scroll == 0, "and back to the top (slot %d, scroll %d)", sc.slot, sc.sel_scroll);
			/* the touch screen's bar: the rows shown and the portrait's frame end above it, the last row reached by scrolling */
			int const bar = bust_gfx_view_bottom(r) - BUST_FE_BAR_H;
			CHECK(bust_fe_sel_rows_above_bar(r) == 0 && bust_fe_sel_end_gap(r) == 0, "no bar, no limit");
			bust_fe_set_bar_room(true);
			int const rows_shown = bust_fe_sel_rows_above_bar(r);
			bust_fe_set_sel_shown(&sc, rows_shown);
			sc.sel_end_gap = bust_fe_sel_end_gap(r);
			CHECK(rows_shown > 0 && 44 + 21 * (rows_shown - 1) + 16 <= bar && 44 + 21 * rows_shown + 16 > bar, "the rows that fit above the bar (%d)", rows_shown);
			bust_fe_tick(&sc, BUST_PAD_UP);
			for (int i = 0; i < 40; i++) {
				bust_fe_tick(&sc, 0);
			}
			int const last_y = 44 + 21 * 13 - sc.sel_scroll;
			CHECK(sc.slot == 13 && last_y + 16 <= bar, "the last row is whole above the bar (slot %d, y %d)", sc.slot, last_y);
			for (int on = 0; on < 2; on++) {   /* the yellow frame's left outer line (x 30 of the composition): its last line */
				bust_fe_set_bar_room(on);
				bust_gfx_begin(r, 0);
				bust_fe_draw(&sc, &art, r);
				bust_gfx_end(r);
				px = bust_gfx_pixels(r);
				int low = -1;
				for (int y = 0; y < bust_gfx_height(r); y++) {
					if ((px[y * pw + ox + 30] & 0xffffff) == 0xffff00u) {
						low = y;
					}
				}
				CHECK(on ? low > 0 && low < bar : low >= bar, "the portrait's frame ends at %d, the bar %s at %d", low, on ? "on" : "off", bar);
				/* the list's end on the bar's top: its left edge (x 184, dark) to the last line above it, black under it */
				if (on) {
					CHECK(last_y + 25 == bar, "the list ends at %d, the bar's top %d", last_y + 25, bar);
					CHECK((px[(bar - 1) * pw + ox + 250] & 0xffffff) != 0, "lit to the bar");
				}
				/* the list's column (x 184..323) is black from the list's end (the last row's plate and the bottom piece, 25 lines
				 * below its name) to the frame's bottom under the bar; without the bar it is not */
				int lit = 0;
				for (int y = last_y + 25; y < 256; y++) {
					for (int x = 184; x < 324; x++) {
						lit += (px[y * pw + ox + x] & 0xffffff) != 0;
					}
				}
				CHECK(on ? lit == 0 : lit > 1000, "the list's column under the bar, the bar %s (%d lit)", on ? "on" : "off", lit);
			}
			bust_fe_set_bar_room(true);
			CHECK(bust_fe_sel_zone_at(r, ox + 90, 120) == BUST_FE_ZONE_LEFT && bust_fe_sel_zone_at(r, ox + 250, 120) == BUST_FE_ZONE_LIST
				&& bust_fe_sel_zone_at(r, ox + 420, 120) == BUST_FE_ZONE_RIGHT, "the sides and the list");
			CHECK(bust_fe_sel_zone_at(r, ox + 250, 10) == BUST_FE_ZONE_NONE && bust_fe_sel_zone_at(r, ox + 250, bar + 4) == BUST_FE_ZONE_NONE,
				"none on the title band and the bar");
			bust_fe_set_bar_room(false);
			bust_fe_set_sel_shown(&sc, 0);
		}
		/* The exit: in the picture tube's last phase only row 119 is lit (a line shrinking to a dot), then the frame is black. */
		{
			bust_frontend x = f;
			bust_fe_tick(&x, BUST_PAD_START);
			while (x.sel_intro.draw_confirm != BUST_SEL_CF_TUBE_H && !bust_sel_confirm_done(&x.sel_intro)) {
				bust_fe_tick(&x, 0);
			}
			bust_gfx_begin(r, 0);
			bust_fe_draw(&x, &art, r);
			bust_gfx_end(r);
			px = bust_gfx_pixels(r);
			int on_row = 0, off_row = 0;
			for (int y = 0; y < 240; y++) {
				for (int xx = 0; xx < 512; xx++) {
					if (px[y * pw + ox + xx] & 0xffffff) {
						if (y == 119) {
							on_row++;
						} else {
							off_row++;
						}
					}
				}
			}
			CHECK(x.sel_intro.draw_confirm == BUST_SEL_CF_TUBE_H && on_row > 100 && off_row == 0,
				"the tube's line is row 119 alone (%d on it, %d elsewhere)", on_row, off_row);
			while (x.sel_intro.draw_confirm != BUST_SEL_CF_WAIT) {
				bust_fe_tick(&x, 0);
			}
			bust_gfx_begin(r, 0);
			bust_fe_draw(&x, &art, r);
			bust_gfx_end(r);
			CHECK(lit_percent(r) == 0, "black after the tube (%d%%)", lit_percent(r));
		}
		bust_gfx_begin(r, 0);
		bust_fe_draw(&f, &art, r);
		bust_fe_draw_text(&f, r, true);
		bust_gfx_end(r);
		/* the star of a dancer who has cleared a run (select.star): gold pixels at the list's right end, none before */
		if (f.records) {
			bust_records cl = *f.records;
			bust_records const *const keep_records = f.records;
			int gold[2];
			memset(cl.cleared, 0, sizeof cl.cleared);
			f.records = &cl;
			for (int k = 0; k < 2; k++) {
				if (k) {
					cl.cleared[bust_fe_slot_dancer(f.slot)] = 1;
				}
				bust_gfx_begin(r, 0);
				bust_fe_draw(&f, &art, r);
				bust_gfx_end(r);
				u32 const *pix = bust_gfx_pixels(r);
				int const pix_w = bust_gfx_pixel_width(r), pix_x = (bust_gfx_width(r) - 512) / 2, sx = pix_w / bust_gfx_width(r);
				gold[k] = 0;
				for (int y = 33 * sx; y < 260 * sx && y < bust_gfx_pixel_height(r); y++) {
					for (int x = (pix_x + 309) * sx; x < (pix_x + 326) * sx; x++) {
						u32 const c = pix[(size_t)y * pix_w + x];
						if (((c >> 16) & 0xff) > 0xb0 && ((c >> 8) & 0xff) > 0x80 && (c & 0xff) >= 0x20 && (c & 0xff) < 0x70) {
							gold[k]++;   /* the star's blue, not the yellow brackets */
						}
					}
				}
			}
			f.records = keep_records;
			CHECK(gold[0] == 0 && gold[1] > 10, "the cleared dancer's star (gold pixels %d, then %d)", gold[0], gold[1]);
		}
	}
	shot(r, "select");

	/* The versus select's own art (ST_SEL.BPE, layout from the real game's RAM): player 1's cursor frame is yellow, player 2's red, a locked
	 * dancer's cell is black and an open dancer's cell shows its portrait. */
	{
		bust_frontend v;
		bust_fe_init(&v, &rec, true);
		bust_fe_open_versus(&v);
		while (!bust_vs_intro_done(&v.vs_intro)) {
			bust_fe_tick2(&v, 0, 0);
		}
		v.v_pulse_a[0] = v.v_pulse_a[1] = 0;   /* the frames at full brightness */
		v.v_cursor[0] = 1;
		v.v_cursor[1] = 2;
		bust_gfx_begin(r, 0);
		bust_fe_draw(&v, &art, r);
		bust_fe_draw_text(&v, r, bust_fe_screen_art(&v, &art));
		bust_gfx_end(r);
		CHECK(bust_fe_screen_art(&v, &art), "the versus select's own art loaded");
		u32 const *px = bust_gfx_pixels(r);
		int const pw = bust_gfx_pixel_width(r), ox = (bust_gfx_width(r) - 512) / 2;
		/* the frames tight round the cells (the port's): cell 1 at x 94, cell 2 at 162, 2-px sides just outside */
		CHECK((px[60 * pw + ox + 93] & 0xffffff) == 0xffff00u, "player 1's frame is yellow (%06x)", px[60 * pw + ox + 93] & 0xffffff);
		CHECK((px[60 * pw + ox + 161] & 0xffffff) == 0xff0000u, "player 2's frame is red (%06x)", px[60 * pw + ox + 161] & 0xffffff);
		CHECK((px[60 * pw + ox + 91] & 0xffffff) != 0xffff00u, "no frame 2 px further out (%06x)", px[60 * pw + ox + 91] & 0xffffff);
		CHECK(!bust_fe_vs_cell_open(&v, 13) && (px[100 * pw + ox + 450] & 0xffffff) == 0u, "the locked cell 13 is black (%06x)", px[100 * pw + ox + 450] & 0xffffff);
		int lit = 0;
		for (int y = 52; y < 78; y += 3) {
			for (int x = ox + 98; x < ox + 142; x += 3) {
				if (px[y * pw + x] & 0xffffff) {
					lit++;
				}
			}
		}
		CHECK(lit > 40, "an open dancer's portrait is drawn in cell 1 (%d lit samples)", lit);
		/* the real game's idle packets: blue frames round the stage picture (x 175) and both name panels (x 10, x 343), noise
		 * under everything (lit at the bottom-left corner, where nothing else is drawn) */
		CHECK((px[150 * pw + ox + 178] & 0xffffff) == 0x0000ffu && (px[150 * pw + ox + 12] & 0xffffff) == 0x0000ffu
			&& (px[150 * pw + ox + 345] & 0xffffff) == 0x0000ffu, "the blue frames (%06x %06x %06x)", px[150 * pw + ox + 178] & 0xffffff,
			px[150 * pw + ox + 12] & 0xffffff, px[150 * pw + ox + 345] & 0xffffff);
		int noise_lit = 0;
		for (int y = 226; y < 240; y++) {
			for (int x = 0; x < 8; x++) {
				noise_lit += (px[y * pw + ox + x] & 0xffffff) != 0;
			}
		}
		CHECK(noise_lit > 20, "the noise background (%d of 112 lit)", noise_lit);
		/* the port's frames are rectangles (player 1's top bar over cell 1); BACK puts player 2's tag up, its
		 * frame goes and a red P2 shows after the bar's EXIT button */
		CHECK((px[47 * pw + ox + 120] & 0xffffff) == 0xffff00u, "player 1's frame has a top bar (%06x)", px[47 * pw + ox + 120] & 0xffffff);
		bust_fe_tick2(&v, 0, BUST_PAD_BACK);
		v.v_pulse_a[0] = v.v_pulse_a[1] = 0;
		bust_gfx_begin(r, 0);
		bust_fe_draw(&v, &art, r);
		bust_gfx_end(r);
		px = bust_gfx_pixels(r);
		int red = 0, bh = bust_gfx_height(r);
		for (int y = bh - BUST_FE_BAR_H; y < bh; y++) {
			for (int x = 256 + 8 + 120; x < 256 + 8 + 120 + 50; x++) {
				red += (px[y * pw + ox + x] & 0xffffff) == 0xff0000u;
			}
		}
		CHECK(v.v_leave[1] && (px[60 * pw + ox + 161] & 0xffffff) != 0xff0000u, "P2's tag up: its frame is gone (%06x)", px[60 * pw + ox + 161] & 0xffffff);
		for (int clear = 0; clear < 2; clear++) {
			/* player 1 picking the stage: the names take the pointer; the sixth row is KAPO's, offered after the first clear */
			bust_records k = { 0 };
			k.clear_a = (u8)clear;
			bust_frontend p = v;
			p.records = &k;
			p.v_phase[0] = 1;
			p.v_picker = 0;
			p.v_stage = clear ? 10 : 1;
			p.v_stage_pulse_t = p.v_stage_pulse_a = 0;
			p.v_leave[0] = p.v_leave[1] = false;
			bust_hit_begin();
			bust_gfx_begin(r, 0);
			bust_fe_draw(&p, &art, r);
			bust_gfx_end(r);
			bust_hit_begin();
			u32 const *q = bust_gfx_pixels(r);
			int ink = 0;
			for (int y = 139 + 65; y < 139 + 74; y++) {
				for (int x = 20; x < 160; x++) {
					ink += (q[y * pw + ox + x] & 0xffffff) != 0;
				}
			}
			/* the name of the stage shown is framed in the picker's colour, no other name is; none without a picker */
			for (int who = -1; who < 2; who++) {
				p.v_picker = who;
				p.v_phase[0] = who == 0;
				p.v_phase[1] = who == 1;
				bust_gfx_begin(r, 0);
				bust_fe_draw(&p, &art, r);
				bust_gfx_end(r);
				q = bust_gfx_pixels(r);
				u32 const rgb = who == 1 ? 0xff0000u : 0xffff00u;
				int on = 0, off = 0;
				for (int y = 137; y < 139 + 76; y++) {
					bool const row = (y - 137) / 13 == (clear ? 5 : 1);
					for (int x = 15; x < 500; x++) {
						if (x >= 163 && x < 348) {
							continue;   /* between the panels: the picture and its own frame */
						}
						bool const hit = (q[y * pw + ox + x] & 0xffffff) == rgb;
						on += hit && row && x < 163;
						off += hit && !(row && x < 163);
					}
				}
				CHECK(off == 0 && (who < 0 ? on == 0 : on > 200), "picker %d, stage %d: its name framed (%d lit, %d elsewhere)", who, p.v_stage, on, off);
			}
			bust_hit_kind hk = BUST_HIT_NONE;
			int hi = -1;
			CHECK(bust_hit_find(ox + 89, 143 + 13, &hk, &hi) && hk == BUST_HIT_STAGE && hi == 1, "the second name is the second stage (%d %d)", hk, hi);
			bool const sixth = bust_hit_find(ox + 89, 143 + 65, &hk, &hi) && hk == BUST_HIT_STAGE;
			CHECK(clear ? sixth && hi == 10 && ink > 100 : !sixth && ink == 0, "KAPO's row, %s: %d lit, stage %d", clear ? "after a clear" : "before it", ink, hi);
			CHECK(!(bust_hit_find(ox + 422, 143 + 65, &hk, &hi) && hk == BUST_HIT_STAGE), "no row for ROBO's stage while its dancer is locked");
			if (clear) {
				/* ROBO open: its stage is the right panel's sixth row */
				bust_records all = { 0 };
				all.clear_a = all.clear_b = all.unlock5 = all.unlock3 = 1;
				bust_frontend o = p;
				o.records = &all;
				o.v_phase[0] = 1; o.v_phase[1] = 0; o.v_picker = 0;
				o.v_stage = 11;
				bust_hit_begin();
				bust_gfx_begin(r, 0);
				bust_fe_draw(&o, &art, r);
				bust_gfx_end(r);
				bust_hit_begin();
				q = bust_gfx_pixels(r);
				int ink11 = 0;
				for (int y = 139 + 65; y < 139 + 74; y++) {
					for (int x = 350; x < 500; x++) {
						ink11 += (q[y * pw + ox + x] & 0xffffff) != 0;
					}
				}
				bool const row11 = bust_hit_find(ox + 422, 143 + 65, &hk, &hi) && hk == BUST_HIT_STAGE;
				CHECK(row11 && hi == 11 && ink11 > 100, "ROBO's row on the right panel, its dancer open (%d lit, kind %d stage %d)", ink11, (int)hk, hi);
			}
		}
		CHECK(red > 10, "the red P2 after the bar's EXIT (%d red)", red);
		bust_fe_tick2(&v, 0, BUST_PAD_BACK);   /* the tag down again, for the exit below */
		/* the exit: both ready, then the picture tube's last phase lights row 127 alone, then the frame is black */
		bust_fe_tick2(&v, BUST_PAD_START, BUST_PAD_START);
		bust_fe_tick2(&v, BUST_PAD_START, 0);
		while (v.vs_intro.draw_sub != BUST_VS_EXIT_TUBE_H && !bust_vs_exit_done(&v.vs_intro)) {
			bust_fe_tick2(&v, 0, 0);
		}
		bust_gfx_begin(r, 0);
		bust_fe_draw(&v, &art, r);
		bust_gfx_end(r);
		px = bust_gfx_pixels(r);
		int on_row = 0, off_row = 0;
		for (int y = 0; y < 240; y++) {
			for (int x = 0; x < 512; x++) {
				if (px[y * pw + ox + x] & 0xffffff) {
					if (y == 127) {
						on_row++;
					} else {
						off_row++;
					}
				}
			}
		}
		CHECK(v.vs_intro.draw_sub == BUST_VS_EXIT_TUBE_H && on_row > 100 && off_row == 0, "the versus tube's line is row 127 alone (%d, %d)", on_row, off_row);
		while (v.vs_intro.draw_sub != BUST_VS_EXIT_WAIT) {
			bust_fe_tick2(&v, 0, 0);
		}
		bust_gfx_begin(r, 0);
		bust_fe_draw(&v, &art, r);
		bust_gfx_end(r);
		CHECK(lit_percent(r) == 0, "black after the versus tube (%d%%)", lit_percent(r));
	}

	/* The pause menu: the window and the blue bar land on the picture. */
	bust_pause pause;
	bust_pause_init(&pause, NULL);
	bust_pause_open(&pause);
	bust_ascifont pfont;
	bust_ascifont_load(&pfont, a, r);
	bust_gfx_begin(r, 0);
	bust_fe_draw(&f, &art, r);
	bust_pause_draw(&pause, r, &pfont);
	bust_gfx_end(r);
	u32 const *const px = bust_gfx_pixels(r);
	{   /* pause_menu's bar is ABR 0 (tile_draw 0x800377f8, mode 0): half the scene, half the blue */
		u32 const c = px[0x56 * bust_gfx_pixel_width(r) + 0xd0] & 0x00ffffffu;
		CHECK((c & 0xff) >= 0x80 && ((c >> 8) & 0xff) < 0x80 && ((c >> 16) & 0xff) < 0x80 && c != 0x0000ffu,
			"the highlight bar on RETRY is blue half over the scene (got %06x)", c);
	}
	shot(r, "pause");
	{   /* an ask prompt over black: the lines of words drawn (bands of lit rows), and none at the screen's edges. The
	     * failed import's TRY AGAIN? has five lines over its title (pause.h info), the longest the path to the import */
		bust_pause ask;
		int bands[2] = { 0, 0 }, edge = 0;
		for (int k = 0; k < 2; k++) {
			bust_pause_init_ask(&ask, NULL);
			if (k) {
				snprintf(ask.title, sizeof ask.title, "TRY AGAIN?");
				snprintf(ask.info[0], sizeof ask.info[0], "NOT IMPORTED");
				snprintf(ask.info[1], sizeof ask.info[1], "NOT THE GAME'S DISC");
				snprintf(ask.info[2], sizeof ask.info[2], "YOU CAN ALWAYS TRY AGAIN IN");
				snprintf(ask.info[3], sizeof ask.info[3], "OPTIONS > SYSTEM > GAME DATA >");
				snprintf(ask.info[4], sizeof ask.info[4], "IMPORT GAME DATA");
				ask.info_count = 5;
			}
			bust_pause_open(&ask);
			bust_gfx_begin(r, 0);
			bust_pause_draw(&ask, r, &pfont);
			bust_gfx_end(r);
			u32 const *const ap = bust_gfx_pixels(r);
			int const pw = bust_gfx_pixel_width(r), ph = bust_gfx_pixel_height(r);
			bool was = false;
			for (int y = 0; y < ph; y++) {
				bool lit = false;
				for (int x = 0; x < pw; x++) {
					u32 const c = ap[y * pw + x];
					bool const word = (c & 0xff) > 0x60 || ((c >> 8) & 0xff) > 0x60 || ((c >> 16) & 0xff) > 0x60;
					lit |= word;
					edge += word && (x < 4 || x >= pw - 4);
				}
				bands[k] += lit && !was;
				was = lit;
			}
		}
		CHECK(bands[0] == 3 && bands[1] == 8, "the ask prompt's lines: 3 plain, 8 with the five info lines (%d %d)", bands[0], bands[1]);
		CHECK(edge == 0, "no word at the screen's edges (%d pixels)", edge);
	}
	bust_ascifont_free(&pfont, r);

	/* A row a shader in force needs (bust_fe_list_row.needed): a star just after its label, on its own row alone. */
	{
		bust_fe_list_row const rows[3] = { { "DEPTH", "REFINED", true, false, false, NULL, true }, { "LIGHTING", "SOFT", true, false, false, NULL, false },
			{ "FOG", "OFF", true, false, false, NULL, true } };
		static bust_ui_node nodes[512];
		int count = 0;
		bust_hit_begin();
		bust_ui_record(nodes, 512, &count);
		bust_gfx_begin(r, 0);
		bust_fe_draw_list(&art, r, 0, "STARS", rows, 3, 1);
		bust_gfx_end(r);
		bust_ui_record(NULL, 0, NULL);
		int stars = 0, wrong = 0;
		for (int i = 0; i < count; i++) {
			if (nodes[i].kind != BUST_UI_MARK || strcmp(nodes[i].role, "needed")) {
				continue;
			}
			stars++;
			int label = -1;
			for (int k = 0; k < count; k++) {
				label = nodes[k].kind == BUST_UI_TEXT && nodes[k].row == nodes[i].row && !strcmp(nodes[k].role, "label") ? k : label;
			}
			bool const after = label >= 0 && nodes[i].x0 >= nodes[label].x1 && nodes[i].x0 <= nodes[label].x1 + 4
				&& nodes[i].y0 >= nodes[label].y0 && nodes[i].y1 <= nodes[label].y1 + 1;
			wrong += nodes[i].row == 1 || !after || nodes[i].x1 - nodes[i].x0 != 5 || nodes[i].y1 - nodes[i].y0 != 5;
		}
		CHECK(stars == 2 && wrong == 0, "the needed rows' stars: 2, each 5 x 5 just after its label (%d, %d misplaced)", stars, wrong);
	}

	/* The wheel: two notches down move a long list's view two rows, the cursor unchanged (row 0 is
	 * still the cursor: it is off the view); the targets follow the view once it has eased there. */
	{
		static char lab[30][8];
		bust_fe_list_row rows[30];
		for (int i = 0; i < 30; i++) {
			snprintf(lab[i], sizeof lab[i], "ROW %d", i); rows[i] = (bust_fe_list_row){ lab[i], NULL, true, false, false, NULL, false };
		}
		int top_hit = -1, after = -1;
		u32 tick = 0;
		bust_hit_kind hk;
		bust_hit_begin();
		bust_hit_begin();   /* both sets empty (the draws above filled one) */
		bust_gfx_begin(r, 0);
		bool const drawn = bust_fe_draw_list(&art, r, 0, "WHEEL", rows, 30, 0);
		bust_gfx_end(r);
		bust_hit_begin();
		CHECK(drawn, "the long list drawn");
		int y0 = 0, x0 = 0;
		for (int y = 0; y < bust_gfx_height(r); y++) {
			if (top_hit >= 0) {
				break;
			}
			for (int x = 0; x < bust_gfx_width(r); x += 2) {
				if (top_hit >= 0) {
					break;
				}
				int i;
				if (bust_hit_find(x, y, &hk, &i) && hk == BUST_HIT_LIST) {
					x0 = x + 4; y0 = y + 4; top_hit = i;
				}
			}
		}
		bust_hit_add_wheel(2);
		wheel_frames(&art, r, rows, &tick);
		CHECK(bust_hit_find(x0, y0, &hk, &after) && hk == BUST_HIT_LIST && after == top_hit + 2, "two notches: the view two rows down (%d -> %d)", top_hit, after);
		/* rows above and below the view: a chevron at each edge; at the list's end the lower one is gone, and its end is
		 * reached by the chevron's own moves */
		int moves[2] = { 0, 0 };
		bool ended = false;
		for (int turn = 0; turn < 12 && !ended; turn++) {
			moves[0] = moves[1] = 0;
			for (int y = 0; y < bust_gfx_height(r); y++) {
				int i;
				if (bust_hit_find(bust_gfx_width(r) / 2, y, &hk, &i) && hk == BUST_HIT_SCROLL) {
					moves[i > 0] = i;
				}
			}
			CHECK(moves[0] < 0 || turn == 0, "a view moved down has a chevron up (%d)", moves[0]);
			ended = moves[1] == 0;
			bust_hit_add_wheel(moves[1]);
			wheel_frames(&art, r, rows, &tick);
		}
		bool last_shown = false;
		for (int y = 0; y < bust_gfx_height(r); y++) {
			int i;
			last_shown = last_shown || (bust_hit_find(x0, y, &hk, &i) && hk == BUST_HIT_LIST && i == 29);
		}
		CHECK(ended && last_shown, "the chevron down leads to the last row, and is gone there");
	}

	/* RENAME's name entry (app/slot_screen.h): drawn, every cell and button a target, all inside the frame above the bar */
	{
		static char const *const grid[4] = { "ABCDEFGHIJ", "KLMNOPQRST", "UVWXYZ0123", "456789-.!?" };
		static char const *const buttons[3] = { "SPACE", "EXIT", "FINISH" };
		bust_hit_begin();
		bust_hit_begin();
		bust_gfx_begin(r, 0);
		bool const drawn = bust_fe_draw_name_entry(&art, r, 30, "RENAME", "AB", 10, 2, grid, 4, 10, buttons, 3, 1);
		bust_gfx_end(r);
		bust_hit_begin();
		CHECK(drawn, "the name entry drawn");
		bool seen[44] = { false };
		int lowest = 0;
		for (int y = 0; y < bust_gfx_height(r); y++) {
			for (int x = 0; x < bust_gfx_width(r); x++) {
				int i;
				bust_hit_kind hk;
				if (bust_hit_find(x, y, &hk, &i) && hk == BUST_HIT_LIST && i >= 0 && i < 44) {
					seen[i] = true;
					if (y > lowest) {
						lowest = y;
					}
				}
			}
		}
		int n = 0;
		for (int i = 0; i < 44; i++) {
			n += seen[i];
		}
		CHECK(n == 44 && lowest < bust_gfx_height(r) - BUST_FE_BAR_H, "every cell, button and the name a target above the bar (%d, lowest %d)", n, lowest);
		shot(r, "name_entry");
	}

	/* The saves' bar: each dancer on its versus grid cell's own place, so another dancer opening leaves the others where they were. */
	{
		bust_records fresh;
		bust_records_init(&fresh);
		int lock = -1;
		for (int gc = 0; gc < bust_fe_vs_cell_count() && lock < 0; gc++) {
			if (!bust_records_dancer_open(&fresh, bust_fe_vs_cell_dancer(gc))) {
				lock = gc;
			}
		}
		CHECK(lock >= 0, "a fresh record has a locked cell");
		int const pw = bust_gfx_pixel_width(r), ph = bust_gfx_pixel_height(r);
		u32 *const before = bust_alloc((size_t)pw * ph * 4);
		bust_records more = fresh;
		if (lock >= 0) {
			more.cleared[bust_fe_vs_cell_dancer(lock)] = 1;
		}
		for (int pass = 0; pass < 2; pass++) {
			bust_gfx_begin(r, 0);
			bust_gfx_flat_begin(r);
			bust_fe_draw_bar(&art, r, NULL);
			bust_fe_draw_dancer_icons(&art, r, pass ? &more : &fresh);
			bust_gfx_end(r);
			if (!pass) {
				memcpy(before, bust_gfx_pixels(r), (size_t)pw * ph * 4);
			}
		}
		int x0 = pw, x1 = -1;
		u32 const *const after = bust_gfx_pixels(r);
		for (int i = 0; i < pw * ph; i++) {
			if (before[i] != after[i]) {
				x0 = i % pw < x0 ? i % pw : x0;
				x1 = i % pw > x1 ? i % pw : x1;
			}
		}
		int const per = (bust_fe_vs_cell_count() + 1) / 2;
		CHECK(x1 >= x0 && x1 - x0 < pw / per / 2, "the opened dancer's place alone changes (columns %d..%d)", x0, x1);
		shot(r, "dancer_icons");
		bust_free(before);
	}
	bust_fe_art_free(&art, r);
	bust_gfx_destroy(r);
	bust_assets_close(a);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
