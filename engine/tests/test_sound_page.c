/* test_sound_page.c — the SOUND page (scripts/data/menus/sound.bdat): its rows' behaviour, and its look against the original
 * page's own packets (extracted from ADVER.DBI's page handler for every cursor, song and output). Needs a disc. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/app/hit.h"
#include "../src/app/option_page.h"
#include "../src/app/option_tables.h"
#include "../src/app/page_values.h"
#include "../src/app/ui_probe.h"
#include "../src/game/matcher.h"
#include "../src/script/menu.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)

enum { W = 512, H = 256, ROWS_Y = 50, ROWS_END = 207 };

static int row_of(bust_option_page const *const pg, char const *const label)
{
	for (int i = 0; i < pg->count; i++) {
		if (!strcmp(pg->rows[i].label, label)) {
			return i;
		}
	}
	return -1;
}

static void press(bust_option_page *const pg, u32 const b)
{
	pg->event = BUST_PAGE_EV_NONE;
	bust_option_page_input(pg, b, NULL, 0);
}

static void check_input(bust_settings *const s, bust_mods *const m, bust_records *const rec)
{
	static bust_option_page pg;
	CHECK(bust_option_page_open(&pg, "sound", m, rec), "the page opens");
	CHECK(pg.cursor == row_of(&pg, "SONG"), "the cursor is on SONG (%d)", pg.cursor);
	press(&pg, BUST_PAD_RIGHT);
	press(&pg, BUST_PAD_RIGHT);
	CHECK(bust_settings_alt_song(s) == 1, "right picks INSTRUMENTAL and stops there");
	press(&pg, BUST_PAD_CROSS);
	CHECK(bust_settings_alt_song(s) == 0, "Cross steps round");
	bust_option_page_choose(&pg, row_of(&pg, "OUTPUT"), 1);
	CHECK(bust_settings_mono(s) == 1 && pg.cursor == row_of(&pg, "OUTPUT"), "a click on MONO's plate picks it");
	press(&pg, BUST_PAD_DOWN);
	bust_settings_set_music_volume(s, 100);
	press(&pg, BUST_PAD_LEFT);
	CHECK(bust_settings_music_volume(s) == 95, "the music volume steps down (%d)", bust_settings_music_volume(s));
	pg.cursor = row_of(&pg, "MUSIC TEST");
	bust_page_value_set(m, "test_song", 0);
	press(&pg, BUST_PAD_LEFT);
	CHECK(bust_page_value_get(m, "test_song", -1) == 11, "the songs loop past the first");
	press(&pg, BUST_PAD_CROSS);
	CHECK(pg.event == BUST_PAGE_EV_PLAY_SONG && pg.testing, "Cross plays it");
	press(&pg, BUST_PAD_TRIANGLE);
	CHECK(pg.event == BUST_PAGE_EV_STOP_SONG && pg.open, "Triangle stops it and the page stays");
	press(&pg, BUST_PAD_BACK);
	CHECK(pg.open, "BACK just after STOP does nothing");
	for (int k = 0; k < 5; k++) {
		bust_option_page_tick(&pg, 100);
	}
	press(&pg, BUST_PAD_TRIANGLE);
	CHECK(pg.open && pg.event == BUST_PAGE_EV_NONE, "Triangle on a test with nothing playing stays");
	{   /* a tap or a click on the selected test steps its list round, and plays nothing */
		int const was = bust_page_value_get(m, "test_song", -1);
		pg.event = BUST_PAGE_EV_NONE;
		CHECK(!bust_option_page_tap(&pg, pg.cursor, true), "a tap on the test is no confirm");
		CHECK(bust_page_value_get(m, "test_song", -1) == (was + 1) % 12 && pg.event == BUST_PAGE_EV_NONE && pg.cue, "a tap on the selected test steps to the next song (%d)",
			bust_page_value_get(m, "test_song", -1));
		CHECK(!bust_option_page_tap(&pg, pg.cursor, false) && bust_page_value_get(m, "test_song", -1) == (was + 2) % 12, "a click steps it too");
		pg.cursor = row_of(&pg, "SE VOLUME");
		bust_option_page_tap(&pg, row_of(&pg, "MUSIC TEST"), true);
		CHECK(pg.cursor == row_of(&pg, "MUSIC TEST") && bust_page_value_get(m, "test_song", -1) == (was + 2) % 12, "the first tap only selects it");
	}
	press(&pg, BUST_PAD_CROSS);
	press(&pg, BUST_PAD_BACK);
	CHECK(pg.event == BUST_PAGE_EV_STOP_SONG && !pg.open, "leaving stops it");
	bust_option_page_open(&pg, "sound", m, rec);
	pg.cursor = row_of(&pg, "SE TEST");
	bust_page_value_set(m, "test_sfx", 0);
	press(&pg, BUST_PAD_LEFT);
	CHECK(bust_page_value_get(m, "test_sfx", -1) == BUST_OPT_SFX - 1, "the effects loop");
	press(&pg, BUST_PAD_CROSS);
	CHECK(pg.event == BUST_PAGE_EV_PLAY_SFX && !pg.testing, "Cross plays the effect");
	pg.sfx_ms = 400;
	CHECK(bust_option_page_playing(&pg), "it plays for its length");
	press(&pg, BUST_PAD_TRIANGLE);
	CHECK(pg.event == BUST_PAGE_EV_STOP_SFX && !bust_option_page_playing(&pg) && pg.open, "Triangle stops it");
	for (int k = 0; k < 5; k++) {
		bust_option_page_tick(&pg, 100);
	}
	bust_settings_set_bt_delay(s, 120);
	pg.cursor = row_of(&pg, "RESET SOUND");
	press(&pg, BUST_PAD_CROSS);
	CHECK(pg.asking && pg.sub == 0, "RESET SOUND asks, NO first");
	press(&pg, BUST_PAD_DOWN);
	press(&pg, BUST_PAD_CROSS);
	CHECK(bust_settings_mono(s) == 0 && bust_settings_music_volume(s) == 100 && bust_settings_bt_delay(s) == 120,
		"RESET SOUND restores the original's values and leaves the Bluetooth delay");
	press(&pg, BUST_PAD_TRIANGLE);
	CHECK(!pg.open, "with nothing playing Triangle leaves");
}

static void sprite(bust_renderer *const r, bust_fe_art const *const art, bust_opt_prim const *const p)
{
	int const t = p->tmat - 8, c = p->mat - 8;
	if (t < 0 || t > 4 || c < 0 || c > 4) {
		return;
	}
	CHECK(art->opt_pair[t][c], "the look's art has the pair %d %d", t, c);
	bust_poly q;
	bust_poly_quad(&q, p->x, p->y, p->x + p->w, p->y + p->h);
	bust_poly_window(&q, art->opt_pair[t][c], p->row, p->u0, p->v0, p->u1, p->v1);
	bust_poly_flat(&q, 0x80, 0x80, 0x80, 0xffee);
	bust_gfx_submit(r, &q);
}

/* The original page for its row `cur` (0 SONG .. 6 DEFAULT, the port's RESET SOUND), its volumes full; the words of the port's own icons aside. */
static void draw_original(bust_renderer *const r, bust_fe_art const *const art, int const cur, int const alt, int const mono)
{
	bust_opt_state const *const st = &bust_opt_page1[cur + 8 * alt + 16 * mono];
	for (int i = st->pn - 1; i >= 0; i--) {
		bust_opt_prim const *const p = &bust_opt_prims[st->pfirst + i];
		if (p->y >= ROWS_Y && p->y < ROWS_END) {
			sprite(r, art, p);
		}
	}
	bust_gfx_tile(r, 319, 103, 127, 2, 0xffff00u, 0xffd0, BUST_BLEND_OPAQUE);
	bust_gfx_tile(r, 319, 139, 127, 2, 0xff0000u, 0xffd0, BUST_BLEND_OPAQUE);
	for (int k = 0; k < 2; k++) {
		bust_opt_prim const thumb = { (s16)(319 + 127), (s16)(100 + 36 * k), 4, 8, 44, 217, 48, 225, 8, 5, 8 };
		bust_poly q;
		bust_poly_quad(&q, thumb.x, thumb.y, thumb.x + 4, thumb.y + 8);
		bust_poly_window(&q, art->opt_pair[0][0], 5, 44, 217, 48, 225);
		bust_poly_flat(&q, 0x80, 0x80, 0x80, 0xffc0);
		bust_gfx_submit(r, &q);
	}
	for (int k = 0; k < bust_opt_test_count[3]; k++) {
		sprite(r, art, &bust_opt_tests[3][k]);
	}
	bust_opt_text const *const n = &bust_content_get()->ui.opt_sfx[8];
	bust_ascifont_draw(&art->font, r, 0, 0, n->x - (bust_ascifont_width(n->s, n->font) + 1) / 2, n->y, n->s, n->font, n->pal);
	for (int i = 0; i < st->tn; i++) {
		bust_opt_text const *t = &bust_opt_texts[st->tfirst + i];
		if (t->y >= ROWS_Y && t->y < ROWS_END) {
			/* the words in the plates' middles: the original places each by hand, up to 3 px off */
			int const plate = t->y < 90 ? (t->x < 257 ? 15 : 257) : t->y > 190 ? 136 : -1;
			char const *const word = t->y > 190 ? "RESET SOUND" : t->s;   /* the port's word for DEFAULT */
			int const x = plate < 0 ? t->x : plate + (240 - bust_ascifont_width(word, t->font) + 1) / 2;
			CHECK(word != t->s || abs(x - t->x) <= 3, "%s is %d px off", t->s, x - t->x);
			bust_ascifont_draw(&art->font, r, 0, 0, x, t->y, word, t->font, t->pal);
		}
	}
}

static void check_look(bust_assets *const a, bust_settings *const s, bust_mods *const m, bust_records *const rec)
{
	static char const *const label[7] = { "SONG", "OUTPUT", "MUSIC VOLUME", "MUSIC TEST", "SE VOLUME", "SE TEST", "RESET SOUND" };
	static u32 want[W * H];
	static bust_option_page pg;
	static bust_fe_art art;
	bust_renderer *const r = bust_gfx_create(W, H);
	bust_fe_art_load(&art, a, r, true);
	art.menu_noise = 0;
	bust_option_page_open(&pg, "sound", m, rec);
	bust_page_value_set(m, "test_song", 3);
	bust_page_value_set(m, "test_sfx", 8);
	for (int state = 0; state < 28; state++) {
		int const cur = state % 7, alt = state / 7 & 1, mono = state / 14;
		bust_settings_set_alt_song(s, alt);
		bust_settings_set_mono(s, mono);
		bust_gfx_begin(r, 0);
		draw_original(r, &art, cur, alt, mono);
		bust_gfx_end(r);
		memcpy(want, bust_gfx_pixels(r), sizeof want);
		pg.cursor = row_of(&pg, label[cur]);
		bust_gfx_begin(r, 0);
		bust_option_page_draw_art(&pg, r, &art, 0);
		bust_gfx_end(r);
		u32 const *const px = bust_gfx_pixels(r);
		int off = 0, x0 = W, x1 = -1, y0 = H, y1 = -1;
		for (int y = ROWS_Y; y < ROWS_END; y++) {
			for (int x = 0; x < W; x++) {
				/* the legend is the port's: PLAY and STOP are buttons on plates, the one that tells the state lit, their icons the
				 * pad's in use and their words in their middles (test_ui_layout.c checks them) */
				bool const icon = y >= 168 && y < 186;
				if (!icon && ((px[y * W + x] ^ want[y * W + x]) & 0xffffff)) {
					off++;
					x0 = x < x0 ? x : x0; x1 = x > x1 ? x : x1;
					y0 = y < y0 ? y : y0; y1 = y > y1 ? y : y1;
				}
			}
		}
		CHECK(!off, "%s, song %d, output %d: %d pixels are not the original's (%d..%d, %d..%d)", label[cur], alt, mono, off, x0, x1, y0, y1);
	}
	bust_fe_art_free(&art, r);
	bust_gfx_destroy(r);
}

/* Where the system tells of a Bluetooth output the page has two tabs: the strip's names are targets, and every row of both is
 * whole between the strip and the bar, under the pointer's own target. */
static void check_bluetooth(bust_assets *const a, bust_mods *const m, bust_records *const rec)
{
	static bust_option_page pg;
	static bust_fe_art art;
	bust_renderer *const r = bust_gfx_create(W, H);
	bust_fe_art_load(&art, a, r, true);
	bust_menu_set_bluetooth(true, true);
	bust_option_page_open(&pg, "sound", m, rec);
	CHECK(pg.tab_count == 2 && row_of(&pg, "RESET SOUND") >= 0 && row_of(&pg, "SOUND DELAY") < 0, "two tabs, the original's rows in the first (%d)", pg.tab_count);
	for (int tab = 0; tab < 2; tab++) {
		bust_option_page_tab(&pg, tab);
		pg.cursor = pg.count - 1;
		bust_hit_begin();
		bust_gfx_begin(r, 0);
		bust_option_page_draw_art(&pg, r, &art, 0);
		bust_gfx_end(r);
		bust_hit_begin();   /* the frame's targets are the ones asked from now on */
		int top = H, bottom = -1, names = 0, seen = -1;
		for (int py = 0; py < H - BUST_FE_BAR_H; py++) {
			bust_hit_kind kind;
			int index;
			if (bust_hit_find(W / 2, py, &kind, &index) && kind == BUST_HIT_LIST) {
				top = py < top ? py : top;
				bottom = py;
			}
		}
		for (int px = 0; px < W; px++) {
			bust_hit_kind kind;
			int index;
			if (bust_hit_find(px, 44, &kind, &index) && kind == BUST_HIT_TAB && index != seen) {
				names++;
				seen = index;
			}
		}
		CHECK(names == 2 && top >= 54 && bottom > top && bottom < H - BUST_FE_BAR_H, "tab %d: %d names, rows %d..%d", tab, names, top, bottom);
	}
	CHECK(row_of(&pg, "SOUND DELAY") >= 0 && row_of(&pg, "CALIBRATE") == pg.count - 1, "BLUETOOTH's rows in the second");
	bust_menu_set_bluetooth(false, false);
	bust_fe_art_free(&art, r);
	bust_gfx_destroy(r);
}

/* The pad bits a click on the plate of `role` presses (its middle's target), -1 none. */
static int pressed_by(bust_ui_node const *const nodes, int const n, char const *const role, int const kind)
{
	for (int i = 0; i < n; i++) {
		if (nodes[i].kind != BUST_UI_PLATE || strcmp(nodes[i].role, role)) {
			continue;
		}
		int const x = (nodes[i].x0 + nodes[i].x1) / 2, y = (nodes[i].y0 + nodes[i].y1) / 2;
		for (int k = n - 1; k >= 0; k--) {   /* the last target added is the one found (hit.h) */
			bust_ui_node const *const t = &nodes[k];
			if (t->kind == BUST_UI_TARGET && x >= t->x0 && x < t->x1 && y >= t->y0 && y < t->y1) {
				return t->font == kind ? t->pal : -1;
			}
		}
	}
	return -1;
}

/* On a sound test the bar keeps CONFIRM (it steps the list: Right) and BACK; the legend's PLAY is Cross and STOP Triangle; the
 * test's name has a swipe of its row. Elsewhere CONFIRM is Cross. */
static void check_buttons(bust_assets *const a, bust_mods *const m, bust_records *const rec)
{
	static bust_option_page pg;
	static bust_fe_art art;
	static bust_ui_node nodes[1024];
	bust_renderer *const r = bust_gfx_create(512, 256);
	bust_fe_art_load(&art, a, r, true);
	bust_option_page_open(&pg, "sound", m, rec);
	pg.cursor = row_of(&pg, "MUSIC TEST");
	int n = bust_ui_probe_page(&pg, r, &art, nodes, 1024, NULL, NULL);
	CHECK(pressed_by(nodes, n, "bar.confirm", BUST_HIT_PAD) == BUST_PAD_RIGHT, "on a test the bar's CONFIRM steps the list");
	CHECK(pressed_by(nodes, n, "bar.back", BUST_HIT_PAD) == BUST_PAD_BACK, "on a test the bar keeps BACK");
	CHECK(pressed_by(nodes, n, "legend.play", BUST_HIT_PAD) == BUST_PAD_CROSS, "the legend's PLAY is Cross");
	CHECK(pressed_by(nodes, n, "legend.stop", BUST_HIT_PAD) == BUST_PAD_TRIANGLE, "the legend's STOP is Triangle");
	bool swipe = false;
	for (int i = 0; i < n; i++) {
		swipe = swipe || (nodes[i].kind == BUST_UI_TARGET && nodes[i].font == BUST_HIT_SWIPE && nodes[i].pal == pg.cursor + 1);
	}
	CHECK(swipe, "the test's name can be swiped");
	pg.cursor = row_of(&pg, "SONG");
	n = bust_ui_probe_page(&pg, r, &art, nodes, 1024, NULL, NULL);
	CHECK(pressed_by(nodes, n, "bar.confirm", BUST_HIT_PAD) == BUST_PAD_CROSS, "elsewhere CONFIRM is Cross");
	bust_option_page_abandon(&pg);
	bust_fe_art_free(&art, r);
	bust_gfx_destroy(r);
}

int main(int const argc, char **const argv)
{
	bust_assets *const a = bust_assets_open(argc > 1 ? argv[1] : ".");
	if (!a || !bust_content_ensure_default(a) || !bust_content_get()->ui.opt_available) {
		printf("no disc or content; skipped\nOK\n");
		return 0;
	}
	for (int t = 0; t < 12; t++) {
		CHECK(bust_opt_test_count[t] >= 1 && bust_opt_tests[t][0].w > 0, "test track %d has a label", t);
	}
	/* the labels' XA channels (adver_test_music_xa, 0x800aec64): not in label order */
	static u8 const xa[12] = { 0, 2, 1, 3, 4, 5, 8, 6, 9, 7, 10, 11 };
	CHECK(!memcmp(bust_content_get()->ui.opt_test_xa, xa, 12), "the test tracks' XA channels");
	bust_settings *const s = bust_settings_create();
	bust_mods m;
	bust_records rec;
	bust_mods_default(&m);
	memset(&rec, 0, sizeof rec);
	bust_page_values_set_settings(s);
	check_input(s, &m, &rec);
	check_look(a, s, &m, &rec);
	check_bluetooth(a, &m, &rec);
	check_buttons(a, &m, &rec);
	bust_page_values_set_settings(NULL);
	bust_settings_destroy(s);
	bust_assets_close(a);
	printf(failures ? "%d failures\n" : "OK\n", failures);
	return failures != 0;
}
