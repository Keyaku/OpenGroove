/* test_list_fit.c — every settings page's text fits where it is drawn: each page and tab, every row under the cursor, in the
 * five European languages, at a 4:3, a wide and a narrow drawing space (the styled pages' plates, the plain list below their
 * width). Nothing may be cut (ui_font.h bust_text_cuts), stand off the frame, run into another text of its row, or start on a
 * plate and end past it (app/ui_record.h, app/ui_probe.h). The frames are tall so that every row is drawn at once. */
#include <stdio.h>
#include <string.h>

#include "../src/app/hit.h"
#include "../src/app/option_page.h"
#include "../src/app/page_values.h"
#include "../src/app/translate.h"
#include "../src/app/ui_font.h"
#include "../src/app/ui_probe.h"
#include "../src/format/lang.h"
#include "../src/script/content.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { if (failures < 4000) { printf("FAIL: " __VA_ARGS__); printf("\n"); } failures++; } } while (0)

enum { PROBE_MAX = 512 };
static bust_ui_node g_rect[PROBE_MAX];

static bool overlap(bust_ui_node const *const a, bust_ui_node const *const b)
{
	return a->x0 < b->x1 && b->x0 < a->x1 && a->y0 < b->y1 && b->y0 < a->y1;
}

/* The right end of the plates under text t's line from where it starts on, its pieces (the ends, the repeated middle, a badge
 * 2 before its row's plate) taken as one; -1 when it does not start on a plate. */
static int plate_end(bust_ui_node const *const t, int const n)
{
	int const mid = (t->y0 + t->y1) / 2;
	int end = -1, at = t->x0;
	for (bool grew = true; grew;) {
		grew = false;
		for (int k = 0; k < n; k++) {
			bust_ui_node const *const o = &g_rect[k];
			if (o->kind == BUST_UI_PLATE && o->row == t->row && mid >= o->y0 && mid < o->y1 && o->x0 <= (end < 0 ? at : end + 2) && o->x1 > (end < 0 ? at : end)) {
				end = o->x1;
				grew = true;
			}
		}
	}
	return end;
}

/* What one drawing of the page broke, told with where. */
static void check_drawn(char const *const where, int const w, int const n)
{
	char last[96];
	CHECK(bust_text_cuts(last, sizeof last) == 0, "%s: \"%s\" cut", where, last);
	for (int i = 0; i < n; i++) {
		bust_ui_node const *const t = &g_rect[i];
		if (t->kind != BUST_UI_TEXT) {
			continue;
		}
		CHECK(t->x0 >= 0 && t->x1 <= w, "%s: \"%s\" off the frame (%d..%d of %d)", where, t->text, t->x0, t->x1, w);
		for (int k = 0; k < n; k++) {
			bust_ui_node const *const o = &g_rect[k];
			if (k == i || o->row != t->row) {
				continue;
			}
			if (o->kind == BUST_UI_TEXT && k > i) {
				CHECK(!overlap(t, o), "%s: \"%s\" runs into \"%s\"", where, t->text, o->text);
			}
		}
		int const end = plate_end(t, n);
		CHECK(end < 0 || t->x1 <= end + 1, "%s: \"%s\" past its plate (%d > %d)", where, t->text, t->x1, end);
	}
}

int main(int const argc, char **const argv)
{
	bust_assets *const a = bust_assets_open(argc > 1 ? argv[1] : ".");
	if (!a || !bust_content_ensure_default(a)) {
		printf("no disc or content; skipped\nOK\n");
		return 0;
	}
	static char const *const pages[] = { "sound", "game", "system", "controls", "cheats" };
	static int const size[][2] = { { 512, 1024 }, { 600, 1024 }, { 400, 1024 } };
	static char const *const lang = "EFGIS";
	bust_settings *const s = bust_settings_create();
	bust_mods m;
	bust_records rec;
	bust_mods_default(&m);
	memset(&rec, 0, sizeof rec);
	bust_page_values_set_settings(s);
	static bust_option_page pg;
	static bust_fe_art art;
	int drawn = 0;
	for (int z = 0; z < BUST_ARRAY_LEN(size); z++) {
		bust_renderer *const r = bust_gfx_create(size[z][0], size[z][1]);
		bust_fe_art_load(&art, a, r, true);
		for (int l = 0; l < 5; l++) {
			bust_lang_set(l);
			bust_tr_reload(bust_content_engine_scripts());
			for (int p = 0; p < BUST_ARRAY_LEN(pages); p++) {
				if (!bust_option_page_open(&pg, pages[p], &m, &rec)) {
					CHECK(false, "%s opens", pages[p]);
					continue;
				}
				for (int tab = 0; tab < (pg.tab_count ? pg.tab_count : 1); tab++) {
					if (pg.tab_count) {
						bust_option_page_tab(&pg, tab);
					}
					for (int c = 0; c < pg.count; c++) {
						pg.cursor = c;
						bust_text_cuts_reset();
						int const n = bust_ui_probe_page(&pg, r, &art, g_rect, PROBE_MAX, NULL, NULL);
						char where[96];
						snprintf(where, sizeof where, "%dx%d %c %s %s row %d", size[z][0], size[z][1], lang[l], pages[p], pg.tab_count ? pg.tabs[tab] : "-", c);
						check_drawn(where, size[z][0], n);
						drawn++;
					}
				}
				bust_option_page_abandon(&pg);
			}
		}
		bust_fe_art_free(&art, r);
		bust_gfx_destroy(r);
	}
	bust_lang_set(0);
	bust_tr_reload(bust_content_engine_scripts());
	bust_page_values_set_settings(NULL);
	bust_settings_destroy(s);
	printf("%d drawings; %d failures\n%s\n", drawn, failures, failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
