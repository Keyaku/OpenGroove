/* test_mod_page.c — what mods add to the settings pages: two mods extend GAME (a tab of the mod's name, a tab of the page's
 * own), their own settings kept in <config>/mod_settings.txt, the rows' scripts, bust.settings, and the styles: GAME's with the
 * disc's data, a mod's that leaves widgets out, one that fails. The mods are written under build/ ($BUST_MODS). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lauxlib.h"
#include "lua.h"

#include "../src/app/hit.h"
#include "../src/app/option_page.h"
#include "../src/app/page_values.h"
#include "../src/app/paths.h"
#include "../src/script/content.h"
#include "../src/script/host.h"
#include "../src/script/menu.h"
#include "../src/script/mod_files.h"
#include "../src/script/mod_settings.h"
#include "../src/script/ui_style.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)

enum { W = 512, H = 256 };

static void put(char const *const rel, char const *const text)
{
	char path[1200], dir[1200];
	snprintf(path, sizeof path, "build/test_mod_page/%s", rel);
	snprintf(dir, sizeof dir, "%s", path);
	*strrchr(dir, '/') = 0;
	bust_make_dirs(dir);
	bust_write_file(path, text, strlen(text), true);
}

static int row_of(bust_option_page const *const pg, char const *const label)
{
	for (int i = 0; i < pg->count; i++) {
		if (!strcmp(pg->rows[i].label, label)) {
			return i;
		}
	}
	return -1;
}

static bool open_tab(bust_option_page *const pg, char const *const name)
{
	for (int i = 0; i < pg->tab_count; i++) {
		if (!strcmp(pg->tabs[i], name)) {
			bust_option_page_tab(pg, i);
			return pg->tab == i;
		}
	}
	return false;
}

/* The value of a Lua expression, -99 for nil or an error. */
static int eval(char const *const expr)
{
	lua_State *const L = bust_host_state();
	char code[160];
	snprintf(code, sizeof code, "return %s", expr);
	int v = -99;
	if (L && luaL_dostring(L, code) == LUA_OK && lua_isinteger(L, -1)) {
		v = (int)lua_tointeger(L, -1);
	}
	if (L) {
		lua_settop(L, 0);
	}
	return v;
}

static void write_mods(void)
{
	put("a/mod.bdat", "[mod]\nname = \"Ball Mod\"\nversion = 1\n");
	put("a/data/settings.bdat", "[setting]\nname = speed\nlabel = \"BALL SPEED\"\nchoices = SLOW NORMAL FAST\ndefault = 1\n\n"
		"[setting]\nname = size\nlabel = \"BALL SIZE\"\nrange = 10 50 10\ndefault = 20\n\n[setting]\nname = \"no good\"\nlabel = X\n");
	put("a/data/menus/extend/game.bdat", "[row]\noption = ball_mod.speed\nscript = ball_rows\n\n[row]\noption = ball_mod.size\n");
	put("a/ball_rows.lua", "local M = { seen = -1 }\nfunction M.locked(v) if v == 2 then return 'TOO FAST' end end\n"
		"function M.text(v) return 'V' .. v end\nfunction M.changed(v) M.seen = v end\nreturn M\n");
	put("b/mod.bdat", "[mod]\nname = Second\nversion = 1\norder = 5\n");
	put("b/data/settings.bdat", "[setting]\nname = extra\nlabel = EXTRA\nchoices = OFF ON\n");
	put("b/data/menus/extend/game.bdat", "[tab]\nlabel = STORY\n\n[row]\noption = second.extra\n");
	put("b/data/menus/extend/cheats.bdat", "[menu]\nlook = original\nstyle = broken\n");
	put("b/styles/broken.lua", "return { value = function(row) error('boom') end, choices = function(row) error('boom') end }\n");
	put("b/styles/some.lua", "return { value = function(row) return false end, button = function(row) bust.ui.fill(row.x0, row.y, 4, 4, 0xffffff) end }\n");
}

static void check_rows(bust_mods *const m, bust_records *const rec)
{
	static bust_option_page pg;
	CHECK(bust_option_page_open(&pg, "game", m, rec) && pg.tab_count == 5, "GAME opens with the first mod's tab (%d tabs)", pg.tab_count);
	CHECK(row_of(&pg, "EXTRA") >= 0 && row_of(&pg, "DIFFICULTY") >= 0 && row_of(&pg, "RESET TO DEFAULTS") == pg.count - 1,
		"the second mod's row is in STORY, before the reset");
	CHECK(open_tab(&pg, "Ball Mod"), "the first mod's own tab");
	int const speed = row_of(&pg, "BALL SPEED"), size = row_of(&pg, "BALL SIZE");
	CHECK(speed == 0 && size == 1 && pg.count == 3, "its two rows and the reset (%d)", pg.count);
	pg.cursor = speed;
	CHECK(eval("bust.settings.get('ball_mod.speed')") == 1 && eval("bust.settings.get('ball_mod.size')") == 20, "the defaults, read by Lua");
	bust_option_page_input(&pg, BUST_PAD_LEFT, NULL, 0);
	CHECK(eval("bust.settings.get('ball_mod.speed')") == 0 && eval("require('ball_rows').seen") == 0, "a step is read by Lua, and the row's script is told");
	bust_option_page_input(&pg, BUST_PAD_RIGHT, NULL, 0);
	bust_option_page_input(&pg, BUST_PAD_RIGHT, NULL, 0);
	CHECK(eval("bust.settings.get('ball_mod.speed')") == 2 && pg.rows[speed].lock && !strcmp(pg.rows[speed].lock, "TOO FAST"), "FAST is locked by the script, with its reason");
	bust_option_page_input(&pg, BUST_PAD_LEFT, NULL, 0);
	CHECK(eval("bust.settings.get('ball_mod.speed')") == 2, "and a press changes nothing");
	pg.cursor = size;
	for (int k = 0; k < 6; k++) {
		bust_option_page_input(&pg, BUST_PAD_RIGHT, NULL, 0);
	}
	CHECK(eval("bust.settings.get('ball_mod.size')") == 50, "the number stops at its end");
	bust_option_page_input(&pg, BUST_PAD_BACK, NULL, 0);
	CHECK(!pg.open, "the page closes");
	bust_modsettings_reset();
	CHECK(bust_modsetting("ball_mod.speed") && bust_modsetting("ball_mod.speed")->value == 2 && bust_modsetting("ball_mod.size")->value == 50, "the values are in the file");
	CHECK(!bust_modsetting("ball_mod.no_good") && !bust_modsetting("ball_mod.no good"), "a wrong declaration is left out");
	bust_option_page_open(&pg, "game", m, rec);
	pg.cursor = pg.count - 1;
	bust_option_page_input(&pg, BUST_PAD_CROSS, NULL, 0);
	bust_option_page_input(&pg, BUST_PAD_DOWN, NULL, 0);
	bust_option_page_input(&pg, BUST_PAD_CROSS, NULL, 0);
	CHECK(bust_modsetting("ball_mod.speed")->value == 1 && bust_modsetting("ball_mod.size")->value == 20, "the page's reset has the mods' settings too");
	bust_option_page_abandon(&pg);
	CHECK(eval("bust.settings.get('difficulty')") >= 0 && eval("bust.settings.get('confirm_button')") == -99 && eval("bust.settings.set") == -99,
		"the engine's settings a script may read, and only read");
}

static int rows_hit_seen(bust_option_page *const pg, bust_renderer *const r, bust_fe_art const *const art, int *const bottom, bool *const seen)
{
	int n = 0;
	*bottom = 0;
	bust_hit_begin();
	bust_gfx_begin(r, 0);
	bust_option_page_draw_art(pg, r, art, 0);
	bust_gfx_end(r);
	bust_hit_begin();
	for (int y = 0; y < H - BUST_FE_BAR_H; y++) {
		for (int x = 20; x < W; x += 60) {
			bust_hit_kind kind;
			int index;
			if (!bust_hit_find(x, y, &kind, &index) || (kind != BUST_HIT_LIST && kind != BUST_HIT_OPTION)) {
				continue;
			}
			index &= 0xff;
			n += index < BUST_PAGE_ROWS && !seen[index];
			seen[index < BUST_PAGE_ROWS ? index : 0] = true;
			*bottom = y;
		}
	}
	return n;
}

static int rows_hit(bust_option_page *const pg, bust_renderer *const r, bust_fe_art const *const art, int *const bottom)
{
	bool seen[BUST_PAGE_ROWS] = { false };
	return rows_hit_seen(pg, r, art, bottom, seen);
}

/* The slots a tab's view shows: the run from its first row in view to its last, headings counted (no target of their own);
 * -1 when a row inside the run is missing (a hole in the view). */
static int view_slots(bust_option_page const *const pg, bool const *const seen)
{
	int lo = -1, hi = -1;
	for (int i = 0; i < pg->count && i < BUST_PAGE_ROWS; i++) {
		if (seen[i]) {
			lo = lo < 0 ? i : lo;
			hi = i;
		}
	}
	for (int i = lo; lo >= 0 && i <= hi; i++) {
		if (!seen[i] && pg->rows[i].kind != BUST_PAGE_HEADER) {
			return -1;
		}
	}
	return lo < 0 ? 0 : hi - lo + 1;
}

static void check_styles(bust_assets *const a, bust_mods *const m, bust_records *const rec)
{
	static bust_option_page pg;
	static bust_fe_art art;
	bust_renderer *const r = bust_gfx_create(W, H);
	bust_fe_art_load(&art, a, r, true);
	bust_option_page_open(&pg, "game", m, rec);
	CHECK(!strcmp(pg.look.style, "game") == bust_content_get()->ui.opt_available, "GAME has its own style with the disc's data (\"%s\")", pg.look.style);
	for (int tab = 0; tab < pg.tab_count; tab++) {
		bust_option_page_tab(&pg, tab);
		int want = 0, bottom;
		for (int i = 0; i < pg.count; i++) {
			want += pg.rows[i].kind != BUST_PAGE_HEADER;
		}
		bool seen[BUST_PAGE_ROWS] = { false };
		int const n = rows_hit_seen(&pg, r, &art, &bottom, seen), slots = view_slots(&pg, seen);
		/* a tab's rows close up to fit; one with more than fit at the closest scrolls with the cursor, its view still full
		 * (three slots or more, a heading one of them, no row missing among them) */
		CHECK((n == want || (want > 4 && slots >= 3)) && bottom < H - BUST_FE_BAR_H, "%s: %d of %d rows in view (%d slots)", pg.tabs[tab], n, want, slots);
	}
	if (!strcmp(pg.look.style, "game")) {   /* a setting's name is no target, its value is; a value tapped sounds as a step */
		bust_option_page_tab(&pg, 0);
		int bottom, value_y = -1;
		rows_hit(&pg, r, &art, &bottom);
		bust_gfx_begin(r, 0);
		bust_option_page_draw_art(&pg, r, &art, 0);
		bust_gfx_end(r);
		bust_hit_begin();
		for (int y = 0; y < H - BUST_FE_BAR_H && value_y < 0; y++) {
			bust_hit_kind kind;
			int index;
			if (bust_hit_find(W - 60, y, &kind, &index) && (kind == BUST_HIT_OPTION || kind == BUST_HIT_LIST)) {
				value_y = y;
			}
		}
		bust_hit_kind kind = BUST_HIT_NONE;
		int index = -1;
		/* at 512 wide the page's settings take two lines (styles/game.lua M.units): the name's plate on the line above its value's */
		int const name_y = value_y - 8;
		CHECK(value_y >= 8 && (!bust_hit_find(40, name_y, &kind, &index) || (kind != BUST_HIT_LIST && kind != BUST_HIT_OPTION)), "GAME: a setting's name is no target (%d at y %d)", (int)kind, name_y);
		int c = 0;
		while (c < pg.count && pg.rows[c].choice_count < 2) {
			c++;
		}
		pg.cue = 0;
		bust_option_page_choose(&pg, c, pg.rows[c].choice_count - 1);
		bust_option_page_choose(&pg, c, 0);
		CHECK(c < pg.count && pg.cue == BUST_FE_SEL_CUE_MOVE, "a choice tapped sounds as a step");
		u64 const t = 5000000u;
		pg.cue = 0;
		bust_option_page_slide_sound(&pg, t);
		int const press = pg.cue;
		pg.cue = 0;
		bust_option_page_slide_sound(&pg, t + 100000u);
		int const quick = pg.cue;
		bust_option_page_slide_sound(&pg, t + 200000u);
		CHECK(press == BUST_FE_SEL_CUE_MOVE && quick == 0 && pg.cue == BUST_FE_SEL_CUE_MOVE, "a slider sounds on its press and its lift, not twice within the repeat's step");
	}
	bust_option_page_open(&pg, "cheats", m, rec);
	CHECK(!strcmp(pg.look.style, "broken"), "an extension names CHEATS' style");
	int bottom;
	CHECK(bust_style_ready("broken"), "the module loads");
	CHECK(rows_hit(&pg, r, &art, &bottom) > 0 && !bust_style_ready("broken"), "its error leaves the plain list, reported once");
	CHECK(rows_hit(&pg, r, &art, &bottom) > 0, "and the page goes on");
	put("b/styles/broken.lua", "return {}\n");
	put("b/data/menus/extend/cheats.bdat", "[menu]\nlook = original\nstyle = some\n");
	bust_style_reset();
	bust_menu_files_reset();
	bust_content_reload(a);
	CHECK(bust_style_ready("broken"), "the mods read again: a mended style is asked again");
	bust_option_page_open(&pg, "cheats", m, rec);
	CHECK(!strcmp(pg.look.style, "some"), "and a page's changed extension is read (\"%s\")", pg.look.style);
	CHECK(bust_style_ready("some") && !bust_style_ready("none_such"), "a module that is there, one that is not");
	bust_fe_art_free(&art, r);
	bust_gfx_destroy(r);
}

int main(int const argc, char **const argv)
{
	bust_assets *const a = bust_assets_open(argc > 1 ? argv[1] : ".");
	setenv("BUST_MODS", "build/test_mod_page", 1);
	write_mods();
	bust_modfiles_reset();
	if (!a || !bust_content_ensure_default(a)) {
		printf("no disc or content; skipped\nOK\n");
		return 0;
	}
	remove(bust_config_path("mod_settings.txt"));
	bust_settings *const s = bust_settings_create();
	bust_mods m;
	bust_records rec;
	bust_mods_default(&m);
	memset(&rec, 0, sizeof rec);
	bust_page_values_set_settings(s);
	check_rows(&m, &rec);
	check_styles(a, &m, &rec);
	bust_page_values_set_settings(NULL);
	bust_settings_destroy(s);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
