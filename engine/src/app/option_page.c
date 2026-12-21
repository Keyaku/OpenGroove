/* option_page.c — see option_page.h. */
#include "option_page.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../format/lang.h"
#include "../game/repeat.h"
#include "../script/content.h"
#include "../script/layout.h"
#include "../script/menu.h"
#include "../script/mod_settings.h"
#include "../script/page.h"
#include "ascifont.h"
#include "cheevos_page.h"
#include "hud.h"
#include "packs_page.h"
#include "pad_icons.h"
#include "page_values.h"
#include "shaders.h"
#include "translate.h"
#include "ui_font.h"

/* a value on its row's grid, inside its range */
static int num_on_grid(bust_page_row const *const row, int const v)
{
	int const k = (v - row->lo + row->step / 2) / row->step;
	int const on = row->lo + (k < 0 ? 0 : k) * row->step;
	return on > row->hi ? row->hi : on;
}

bool bust_option_page_all_unlocked(bust_records const *const r)
{
	if (!r || !r->clear_a || !r->clear_b || !r->unlock5 || !r->unlock3) {
		return false;
	}
	for (int i = 0; i < bust_roster_count(); i++) {
		if (bust_roster_has(i) && !r->cleared[i]) {
			return false;
		}
	}
	return true;
}

/* ── The rows ─────────────────────────────────────────────────────────────── */

/* The settings that are actions: their value says what the confirm does. */
static struct { int row; char const *action; } const row_actions[] = {
	{ BUST_SETTING_ROW_TOUCH_LAYOUT, "touch_layout" }, { BUST_SETTING_ROW_DISC, "game_data" },
};

/* A setting's row given its place in the table: its label, why it is locked, its action; false when it is not listed. */
static bool bind_setting(bust_page_row *const r, bust_option_ctx const *const c)
{
	r->setting = (s16)bust_option_find(r->option);
	if (r->setting < 0 || !c->s) {
		return !r->listed;
	}
	if (!r->listed) {
		return true;
	}
	if (bust_option_hidden(c->s, r->setting)) {
		return false;
	}
	snprintf(r->label, sizeof r->label, "%s", bust_option_label(r->setting));
	r->lock = bust_option_lock(c, r->setting);
	r->enabled = !r->lock;
	char const *const limit = bust_option_limit(c, r->setting);
	if (limit) {
		snprintf(r->help, sizeof r->help, "%s", limit);
	}
	for (int i = 0; i < BUST_ARRAY_LEN(row_actions); i++) {
		if (row_actions[i].row == r->setting) {
			snprintf(r->action, sizeof r->action, "%s", row_actions[i].action);
		}
	}
	return true;
}

/* What the row's own script says of it; false when it is not listed. */
static bool ask_script(bust_page_row *const r)
{
	int const v = r->script[0] ? bust_page_value_get(NULL, r->option, 0) : 0;
	if (r->script[0] && !bust_page_script_listed(r->script, v)) {
		return false;
	}
	if (r->script[0] && bust_page_script_locked(r->script, v, r->why, sizeof r->why)) {
		r->lock = r->why;
		r->enabled = false;
	}
	return true;
}

int bust_option_page_rows(char const *const name, bust_option_ctx const *const c, bust_page_ctx const *const ctx, bust_page_row *const rows, char *const title,
	int const title_size)
{
	int const count = !strcmp(name, "shaders") ? bust_shaders_page_rows(rows, BUST_PAGE_ROWS, title, title_size)
		: !strcmp(name, BUST_CHEEVOS_PAGE) ? bust_cheevos_page_rows(rows, BUST_PAGE_ROWS, title, title_size)
		: !strcmp(name, BUST_PACKS_PAGE) ? bust_packs_page_rows(rows, BUST_PAGE_ROWS, title, title_size)
		: bust_script_page_rows(name, ctx, rows, title, title_size);
	bool used[BUST_SETTING_ROW_COUNT] = { false };
	int n = 0;
	bool const shaders = !strcmp(name, "shaders") || !strcmp(name, BUST_CHEEVOS_PAGE) || !strcmp(name, BUST_PACKS_PAGE);   /* the engine's own pages: their headings stay without rows */
	for (int i = 0; i < count; i++) {
		bust_page_row *const r = &rows[i];
#ifdef BUST_RELEASE
		if (!strcmp(r->option, "debug_tools") || !strcmp(r->option, "debug_touch")) {
			continue;   /* a release build has no debug tools */
		}
#endif
		if (r->kind == BUST_PAGE_OPTION) {
			int const at = bust_option_find(r->option);
			if (r->listed && (at < 0 || used[at])) {
				static bool told;
				if (!told) {
					told = true;
					bust_errorf("menus/%s.bdat: \"%s\" is no setting, or is listed twice\n", name, r->option);
				}
				continue;
			}
			if (at >= 0) {
				used[at] = true;
				r->needed = bust_shaders_needing(at) != NULL;
				if (at >= BUST_SETTING_ROW_KEY_MENU_UP && at <= BUST_SETTING_ROW_KEY_MENU_RIGHT) {   /* labelled as the steps': their own help */
					static char const *const keys[] = { "MENU UP", "MENU DOWN", "MENU LEFT", "MENU RIGHT" };
					snprintf(r->help, sizeof r->help, "%s", keys[at - BUST_SETTING_ROW_KEY_MENU_UP]);
				}
			}
			if (!bind_setting(r, c) || !ask_script(r)) {
				continue;
			}
		}
		if (r->kind == BUST_PAGE_HEADER) {
			if (!strcmp(r->label, "settings.mobile_os")) {
				snprintf(r->label, sizeof r->label, "%s", bust_text(c->s && bust_settings_mobile_os(c->s) == BUST_OS_IOS ? "settings.ios" : "settings.android"));
			}
		}
		/* a heading whose rows are all hidden goes with them: the next thing is another heading, or a [row] after a [rows] */
		if (!shaders && n > 0 && rows[n - 1].kind == BUST_PAGE_HEADER && (r->kind == BUST_PAGE_HEADER || r->kind == BUST_PAGE_TAB || (rows[n - 1].listed && !r->listed))) {
			n--;
		}
		if (n != i) {
			rows[n] = *r;
		}
		n++;
	}
	return n > 0 && rows[n - 1].kind == BUST_PAGE_HEADER && !shaders ? n - 1 : n;
}

/* What the rows read and change: the staged copy while the page has one. */
static bust_option_ctx page_ctx(bust_option_page const *const pg)
{
	bust_settings *const live = bust_page_values_settings();
	return (bust_option_ctx){ pg->staging.staged ? pg->staging.staged : live, live, pg->staging.opened, (bust_rebind *)&pg->rebind,
		(bust_input_map *)&pg->keys };
}

bool bust_option_page_selectable(bust_option_page const *const pg, int const i)
{
	return i >= 0 && i < pg->count && (pg->rows[i].enabled || pg->rows[i].lock);
}

/* Every tab's rows, as last read (read_all). */
static bust_page_row all[BUST_PAGE_ROWS];

static int read_all(bust_option_page *const pg)
{
	bust_page_ctx const ctx = { bust_option_page_all_unlocked(pg->records) };
	bust_option_ctx const c = page_ctx(pg);
	memset(all, 0, sizeof all);   /* every byte the rows' sum sees */
	int n = bust_option_page_rows(pg->name, &c, &ctx, all, pg->title, (int)sizeof pg->title);
	n = n > 0 ? n : 0;
	pg->rows_sum = bust_fnv(BUST_FNV_SEED, all, (size_t)n * sizeof all[0]);
	pg->reads++;
	return n;
}

/* What the rows are read from (bust_option_page_follow). */
static u32 page_key(bust_option_page const *const pg)
{
	bust_option_ctx const c = page_ctx(pg);
	u32 h = bust_settings_fold(c.s, BUST_FNV_SEED);
	h = bust_settings_fold(c.live, h);
	h = bust_settings_fold(c.opened, h);
	h = bust_fnv(h, &pg->rebind, sizeof pg->rebind);
	h = bust_fnv(h, &pg->keys, sizeof pg->keys);
	h = pg->mods ? bust_fnv(h, pg->mods, sizeof *pg->mods) : h;
	h = bust_modsettings_fold(h);
	h = bust_shaders_fold(h);
	h = bust_cheevos_page_fold(h);
	h = !strcmp(pg->name, BUST_PACKS_PAGE) ? bust_packs_page_fold(h) : h;
	int const more[4] = { bust_option_page_all_unlocked(pg->records), bust_lang_text_letter(), bust_menu_bluetooth_state(),
		bust_content_get()->ui.opt_available };
	return bust_fnv(h, more, sizeof more);
}

static void widest(int w[2], char const *const t)
{
	for (int f = 0; f < 2; f++) {
		int const tw = bust_ascifont_width(t, 2 - f);
		w[f] = tw > w[f] ? tw : w[f];
	}
}

/* The widest name, choice and slider value, in fonts 2 and 1, of every tab's rows of the page's own file (a style's columns
 * and fonts are then one on every tab): each setting's label (its text on plates), each choice, each step's words. */
static void measure(bust_option_page *const pg, int const n)
{
	memset(pg->label_w, 0, sizeof pg->label_w);
	memset(pg->value_w, 0, sizeof pg->value_w);
	memset(pg->slide_w, 0, sizeof pg->slide_w);
	for (int i = 0; i < n; i++) {
		bust_page_row const *const r = &all[i];
		if (r->kind != BUST_PAGE_OPTION || r->listed || r->pick) {
			continue;
		}
		widest(pg->label_w, bust_tr(r->text[0] ? r->text : r->label));
		char t[48];
		if (r->slider) {
			for (int v = r->lo; r->step > 0 && v <= r->hi; v += r->step) {
				if (!(r->script[0] && bust_page_script_text(r->script, v, t, sizeof t))) {
					snprintf(t, sizeof t, "%d%s%s", v, r->unit[0] && r->unit[0] != '%' ? " " : "", r->unit);
				}
				widest(pg->slide_w, t);
			}
			continue;
		}
		for (int k = 0; k < r->choice_count; k++) {
			widest(pg->value_w, r->script[0] && bust_page_script_text(r->script, k, t, sizeof t) ? t : bust_tr(r->choices[k]));
		}
	}
}

/* The tab of that label, a new one when the page has none yet; -1 when there is no room. */
static int tab_of(bust_option_page *const pg, char const *const label)
{
	for (int i = 0; i < pg->tab_count; i++) {
		if (!strcmp(pg->tabs[i], label)) {
			return i;
		}
	}
	if (pg->tab_count >= BUST_PAGE_TABS) {
		return -1;
	}
	snprintf(pg->tabs[pg->tab_count], sizeof pg->tabs[0], "%s", label);
	return pg->tab_count++;
}

/* The tabs that have a row, and the open one's rows between those of every tab: the ones before the first [tab] and the ones
 * after one without a label. */
static void take_tab(bust_option_page *const pg, int const n)
{
	enum { TOP = -1, END = -2 };
	int of[BUST_PAGE_ROWS], at = TOP;
	pg->tab_count = 0;
	for (int i = 0; i < n; i++) {
		of[i] = at;
		if (all[i].kind == BUST_PAGE_TAB) {
			bool const rows = i + 1 < n && all[i + 1].kind != BUST_PAGE_TAB;
			at = all[i].label[0] && rows ? tab_of(pg, all[i].label) : END;
			at = at == -1 ? END : at;
		}
	}
	if (pg->tab >= pg->tab_count) {
		pg->tab = pg->tab_count > 0 ? pg->tab_count - 1 : 0;
	}
	pg->count = 0;
	int const order[3] = { TOP, pg->tab, END };
	for (int k = 0; k < 3; k++) {
		for (int i = 0; i < n; i++) {
			if (all[i].kind != BUST_PAGE_TAB && of[i] == order[k]) {
				pg->rows[pg->count++] = all[i];
			}
		}
	}
}

/* The page read again (what is listed and locked follows the settings and the record), the cursor on the row it was on. */
static void reload(bust_option_page *const pg)
{
	bust_page_row was = { 0 };   /* told by its label, option and action: two rows of a table may share a label */
	if (pg->cursor >= 0 && pg->cursor < pg->count) {
		was = pg->rows[pg->cursor];
	}
	int const n = read_all(pg);
	measure(pg, n);
	take_tab(pg, n);
	if (pg->cursor >= pg->count) {
		pg->cursor = 0;
	}
	for (int i = 0; i < pg->count; i++) {
		if ((was.label[0] || was.option[0]) && !strcmp(pg->rows[i].label, was.label) && !strcmp(pg->rows[i].option, was.option)
			&& !strcmp(pg->rows[i].action, was.action)) {
			pg->cursor = i;
			break;
		}
	}
	for (int k = 0; k < pg->count && !bust_option_page_selectable(pg, pg->cursor); k++) {
		pg->cursor = (pg->cursor + 1) % pg->count;
	}
	pg->key = page_key(pg);
}

bool bust_option_page_tab(bust_option_page *const pg, int const tab)
{
	if (!pg || !pg->open || pg->asking || pg->key_capture >= 0 || tab < 0 || tab >= pg->tab_count || tab == pg->tab) {
		return false;
	}
	pg->tab = tab;
	pg->cursor = pg->scroll = 0;
	pg->count = 0;   /* no row to keep the cursor on */
	reload(pg);
	return true;
}

void bust_option_page_refresh(bust_option_page *const pg)
{
	if (pg && pg->open && !pg->asking) {
		reload(pg);
	}
}

static int g_check = -1;   /* -1: as BUST_STRICT_DATA says */
void bust_option_page_set_check(bool const on) { g_check = on; }

void bust_option_page_follow(bust_option_page *const pg)
{
	if (!pg || !pg->open || pg->asking) {
		return;
	}
	if (page_key(pg) != pg->key) {
		reload(pg);
		return;
	}
	if (g_check < 0) {
		char const *const v = getenv("BUST_STRICT_DATA");
		g_check = v && v[0] && v[0] != '0';
	}
	if (!g_check) {
		return;
	}
	u32 const kept = pg->rows_sum;
	read_all(pg);
	if (pg->rows_sum != kept) {
		static bool told;
		if (!told) {
			told = true;
			bust_errorf("page: menus.%s: its rows changed with nothing in its key changed (bust_option_page_follow)\n", pg->name);
		}
		reload(pg);
	}
}

bool bust_option_page_open(bust_option_page *const pg, char const *const name, bust_mods *const mods, bust_records *const records)
{
	bust_staging_release(&pg->staging);
	memset(pg, 0, sizeof *pg);
	snprintf(pg->name, sizeof pg->name, "%s", name ? name : "");
	pg->mods = mods;
	pg->records = records;
	pg->key_capture = -1;
	bust_rebind_default(&pg->rebind);
	if (bust_page_values_rebind()) {
		pg->rebind = *bust_page_values_rebind();
	}
	if (bust_page_values_input()) {
		pg->keys = *bust_page_values_input();
	} else {
		bust_input_map_default(&pg->keys);
	}
	pg->keys_opened = pg->keys;
	bust_look_of_menu(&pg->look, pg->name);
	reload(pg);
	bool stages = false;
	for (int i = 0, n = read_all(pg); i < n; i++) {
		pg->lists = pg->lists || all[i].listed;
		stages = stages || (all[i].setting >= 0 && bust_option_stages(all[i].setting));
	}
	if (stages && bust_page_values_settings()) {
		bust_staging_open(&pg->staging, bust_page_values_settings());
	}
	pg->open = pg->count > 0;
	return pg->open;
}

static void close_page(bust_option_page *const pg)
{
	bust_staging_release(&pg->staging);
	bust_modsettings_save();
	if (bust_page_values_rebind() && bust_rebind_valid(&pg->rebind)) {
		*bust_page_values_rebind() = pg->rebind;
	}
	pg->asking = false;
	pg->key_capture = -1;
	pg->open = false;
}

void bust_option_page_abandon(bust_option_page *const pg)
{
	if (pg && pg->open) {
		bust_staging_discard(&pg->staging);
		close_page(pg);
	}
}

static bool keys_pending(bust_option_page const *const pg) { return memcmp(&pg->keys, &pg->keys_opened, sizeof pg->keys) != 0; }

bool bust_option_page_pending(bust_option_page const *const pg)
{
	return pg && pg->open && !pg->asking && (bust_staging_pending(&pg->staging) || keys_pending(pg));
}

/* APPLY's part for the keys: the staged map in force, saved once (`changed`). */
static void keys_apply(bust_option_page *const pg)
{
	if (keys_pending(pg)) {
		bust_page_values_put_input(&pg->keys);
		pg->keys_opened = pg->keys;
		pg->changed = true;
	}
}

/* ── The values ───────────────────────────────────────────────────────────── */

static int value_get(bust_option_page const *const pg, bust_page_row const *const row, int const none)
{
	bust_option_ctx const c = page_ctx(pg);
	return row->setting >= 0 && c.s ? bust_option_get(&c, row->setting) : bust_page_value_get(pg->mods, row->option, none);
}

int bust_option_page_value(bust_option_page const *const pg, int const row)
{
	return pg && pg->open && row >= 0 && row < pg->count && pg->rows[row].kind == BUST_PAGE_OPTION ? value_get(pg, &pg->rows[row], -1) : -1;
}

/* A setting in force as it changes is the same in every copy, so that APPLY and DISCARD leave it alone. */
static void spread(bust_option_page *const pg, int const setting)
{
	if (!pg->staging.staged || bust_option_stages(setting)) {
		return;
	}
	bust_option_ctx c = page_ctx(pg);
	int const v = bust_option_get(&c, setting);
	bust_settings *const to[2] = { pg->staging.live, pg->staging.opened };
	for (int i = 0; i < 2; i++) {
		c.s = to[i];
		bust_option_set(&c, setting, v);
	}
}

static void value_set(bust_option_page *const pg, bust_page_row const *const row, int const v)
{
	bust_option_ctx const c = page_ctx(pg);
	int const was = row->script[0] ? value_get(pg, row, 0) : 0;
	if (row->setting < 0 || !c.s) {
		bust_page_value_set(pg->mods, row->option, v);
	} else {
		bust_option_set(&c, row->setting, v);
		spread(pg, row->setting);
	}
	if (row->script[0] && value_get(pg, row, 0) != was) {
		bust_page_script_changed(row->script, value_get(pg, row, 0));
	}
}

/* The values a row steps through. */
static int row_values(bust_page_row const *const row)
{
	int const n = bust_page_value_count(row->option);
	return !row->pick && n > row->choice_count ? row->choice_count : n;
}

/* One step; true when the value moved. */
static bool step(bust_option_page *const pg, bust_page_row const *const row, int const dir, bool const wrap)
{
	if (row->listed) {
		bust_option_ctx const c = page_ctx(pg);
		bool const moved = bust_option_step(&c, row->setting, dir);
		spread(pg, row->setting);
		return moved;
	}
	int const v = value_get(pg, row, row->slider ? row->lo : 0);
	if (row->slider) {   /* it stops at its ends */
		value_set(pg, row, num_on_grid(row, v + dir * row->step));
		return true;
	}
	int const n = row_values(row);
	if (n <= 0) {
		return false;
	}
	int const to = (v < 0 ? 0 : v) + dir;
	value_set(pg, row, wrap ? (to + n) % n : to < 0 ? 0 : to >= n ? n - 1 : to);
	pg->changed = !row->pick;   /* a pick is not kept */
	return true;
}

/* The page's settings (every tab's) as a fresh start has them; `reset = false` rows keep theirs. GRAPHICS TYPE goes last: a row changed
 * alone makes it CUSTOM. */
static void reset(bust_option_page *const pg)
{
	bust_option_ctx c = page_ctx(pg), d = c;
	d.s = c.s ? bust_settings_defaults(c.s) : NULL;
	bust_rebind rebind;
	bust_rebind_default(&rebind);
	d.rebind = &rebind;
	bust_mods mods;
	bust_mods_default(&mods);
	int const n = read_all(pg);
	for (int pass = 0; pass < 2; pass++) {
		for (int i = 0; i < n; i++) {
			bust_page_row const *const row = &all[i];
			if (row->kind != BUST_PAGE_OPTION || row->keep || row->pick || (row->setting == BUST_SETTING_ROW_PRESET) != (pass == 1)) {
				continue;
			}
			if (row->resets) {
				value_set(pg, row, row->reset);
			} else if (bust_modsetting(row->option)) {
				value_set(pg, row, bust_modsetting(row->option)->def);
			} else if (row->setting < 0) {
				int const v = bust_mods_get(&mods, row->option);
				if (v >= 0 && pg->mods) {
					bust_mods_set(pg->mods, row->option, v);
				}
			} else if (d.s && bust_option_action(row->setting) < 0 && bust_option_get(&c, row->setting) != bust_option_get(&d, row->setting)) {
				value_set(pg, row, bust_option_get(&d, row->setting));
			}
		}
	}
	for (int i = 0; i < n; i++) {   /* the keys and the face buttons as whole sets: one alone could take another's */
		if (c.live && all[i].setting >= 0 && bust_option_action(all[i].setting) >= 0) {
			bust_input_map map;
			bust_input_map_default(&map);
			pg->keys = map;
		} else if (all[i].setting == BUST_SETTING_ROW_FACE_SQUARE) {
			pg->rebind = rebind;
		}
	}
	bust_settings_destroy(d.s);
	pg->changed = true;
}

static void unlock_all(bust_option_page *const pg)
{
	if (!pg->records) {
		return;
	}
	pg->records->clear_a = pg->records->clear_b = 1;   /* the two secret dancers' slots 10 / 11 and the last two stages */
	pg->records->unlock5 = pg->records->unlock3 = 1;   /* PET and SHOP */
	for (int i = 0; i < bust_roster_count(); i++) {
		pg->records->cleared[i] = 1;   /* every dancer's run: the Dance View's choices */
	}
	pg->changed = true;
}

/* ── The sound tests ──────────────────────────────────────────────────────── */

static bool on_test(bust_option_page const *const pg)
{
	return pg->cursor >= 0 && pg->cursor < pg->count && pg->rows[pg->cursor].pick && !pg->rows[pg->cursor].listed;
}

bool bust_option_page_playing(bust_option_page const *const pg) { return pg->testing || pg->sfx_ms > 0; }

/* What plays stops, and BACK waits a moment; false when nothing does. */
static bool stop_test(bust_option_page *const pg)
{
	if (!bust_option_page_playing(pg)) {
		return false;
	}
	pg->event = pg->testing ? BUST_PAGE_EV_STOP_SONG : BUST_PAGE_EV_STOP_SFX;
	pg->testing = false;
	pg->sfx_ms = 0;
	pg->guard_ms = BUST_PAGE_GUARD_MS;
	return true;
}

/* ── The questions ────────────────────────────────────────────────────────── */

/* The SHADERS page: its title band holds BENCHMARK (Start) where a staging page has APPLY. */
static bool shaders_page(bust_option_page const *const pg) { return !strcmp(pg->name, "shaders"); }

static void ask(bust_option_page *const pg, int const kind)
{
	pg->asking = true;
	pg->ask_kind = kind;
	pg->counting = false;
	pg->ask_ms = BUST_PAGE_KEEP_MS;
	pg->sub = 0;   /* NO; REVERT (a picture that cannot be seen is not kept by a blind press); APPLY */
}

static void run(bust_option_page *const pg, bust_page_row const *const row)
{
	if (!strcmp(row->action, "back")) {
		close_page(pg);
		return;
	}
	if (!strcmp(row->action, "unlock_all")) {
		unlock_all(pg);
	} else if (!strcmp(row->action, "reset")) {
		reset(pg);
	} else if (!strcmp(row->action, "play_song")) {
		pg->event = BUST_PAGE_EV_PLAY_SONG; pg->testing = true;
	} else if (!strcmp(row->action, "play_sfx")) {
		pg->event = BUST_PAGE_EV_PLAY_SFX;
	} else if (!strcmp(row->action, "calibrate")) {
		pg->event = BUST_PAGE_EV_CALIBRATE;
	} else if (!strcmp(row->action, "touch_layout")) {
		pg->event = BUST_PAGE_EV_TOUCH_LAYOUT;
	} else if (!strcmp(row->action, "game_data")) {
		pg->event = BUST_PAGE_EV_DISC;
	} else if (!strcmp(row->action, "shader_off")) {
		bust_shaders_choose_off(BUST_SHADER_SCENE);
	} else if (!strcmp(row->action, "shader_soff")) {
		bust_shaders_choose_off(BUST_SHADER_SCREEN);
	} else if (!strncmp(row->action, "shader_", 7)) {
		bust_shaders_pick(bust_page_values_settings(), atoi(row->action + 7));   /* with the settings it needs */
	} else if (bust_cheevos_page_run(row->action)) {
		/* RETROACHIEVEMENTS' own (cheevos_page.h) */
	} else if (bust_packs_page_run(row->action)) {
		pg->event = BUST_PAGE_EV_PACKS;   /* GAME DATA's own (packs_page.h): what it asked is the main loop's to do */
	} else {
		bust_errorf("page: menus.%s: unknown action \"%s\"\n", pg->name, row->action);
	}
	reload(pg);
}

static int answers(bust_option_page const *const pg) { return pg->ask_kind == BUST_PAGE_ASK_LEAVE ? 3 : 2; }

/* KEEP's answer (0 REVERT, 1 KEEP), then out when the question came on leaving. */
static void answer_keep(bust_option_page *const pg, bool const yes)
{
	bool const leave = pg->leave_after && yes;
	pg->asking = pg->leave_after = false;
	if (yes) {
		bust_staging_keep(&pg->staging);
	} else {
		bust_staging_revert(&pg->staging);
	}
	if (leave) {
		close_page(pg);
	}
}

static void answer(bust_option_page *const pg, int const choice)
{
	pg->asking = false;
	if (pg->ask_kind == BUST_PAGE_ASK_KEEP) {
		answer_keep(pg, choice == 1);
	} else if (pg->ask_kind == BUST_PAGE_ASK_ROW) {
		if (choice == 1) {
			run(pg, &pg->rows[pg->cursor]);
		}
	} else if (pg->ask_kind == BUST_PAGE_ASK_KEY) {
		if (choice == 1) {
			bust_input_map_put(&pg->keys, pg->ask_key[0], pg->ask_key[1], pg->ask_key[2]);
		}
	} else if (pg->ask_kind == BUST_PAGE_ASK_BENCHMARK) {
		if (choice == 1) {
			pg->event = BUST_PAGE_EV_BENCHMARK;
		}
	} else if (choice == BUST_PAGE_LEAVE_APPLY) {
		keys_apply(pg);
		if (bust_staging_apply(&pg->staging)) {
			ask(pg, BUST_PAGE_ASK_KEEP);
			pg->leave_after = true;
		} else {
			close_page(pg);
		}
	} else if (choice == BUST_PAGE_LEAVE_DISCARD) {
		pg->keys = pg->keys_opened;
		bust_staging_discard(&pg->staging);
		close_page(pg);
	}
}

void bust_option_page_tick(bust_option_page *const pg, int ms)
{
	if (!pg || !pg->open) {
		return;
	}
	ms = ms < 0 ? 0 : ms > 100 ? 100 : ms;
	pg->sfx_ms = pg->sfx_ms > ms ? pg->sfx_ms - ms : 0;
	pg->guard_ms = pg->guard_ms > ms ? pg->guard_ms - ms : 0;
	if (!pg->asking || pg->ask_kind != BUST_PAGE_ASK_KEEP) {
		return;
	}
	int const want = bust_settings_renderer(pg->staging.live), have = bust_settings_active_renderer(pg->staging.live);
	if (!pg->counting) {
		pg->counting = have < 0 || have == want;   /* from the frame after the switch */
		return;
	}
	pg->ask_ms -= ms;
	if (pg->ask_ms <= 0) {
		pg->ask_ms = 0;
		answer_keep(pg, false);
		reload(pg);
	}
}

/* ── The input ────────────────────────────────────────────────────────────── */

/* choices side by side on plates: left and right go to the plate there, and stop at the last */
static bool choice_plates(bust_option_page const *const pg, bust_page_row const *const row)
{
	return bust_look_opt(&pg->look, "plates", NULL) && !row->pick && row->choice_count <= bust_look_v(&pg->look, "plate_gap")[3];
}

static int confirm_cue(bust_option_page const *const pg) { return pg->lists ? BUST_FE_CUE_CONFIRM : BUST_FE_SEL_CUE_CONFIRM; }

static void input_asking(bust_option_page *const pg, u32 const buttons, int const dir, bool const ok)
{
	int const n = answers(pg);
	int const move = dir ? dir : (buttons & BUST_PAD_RIGHT) ? 1 : (buttons & BUST_PAD_LEFT) ? -1 : 0;
	if (move) {
		pg->sub = (pg->sub + move + n) % n;
		pg->cue = BUST_FE_SEL_CUE_MOVE;
	} else if (ok) {
		bool const keep = pg->ask_kind == BUST_PAGE_ASK_KEEP;
		answer(pg, pg->sub);
		pg->cue = keep ? BUST_FE_CUE_SETTINGS_KEPT : pg->open ? BUST_FE_SEL_CUE_CONFIRM : bust_fe_leave_cue();
	} else if (buttons & (BUST_PAD_BACK | BUST_PAD_TRIANGLE)) {   /* NO, REVERT, or CANCEL */
		answer(pg, pg->ask_kind == BUST_PAGE_ASK_LEAVE ? BUST_PAGE_LEAVE_CANCEL : 0);
		pg->cue = bust_fe_leave_cue();
	}
}

/* Whether `key` is set in a key set (a bit per key code). */
static bool key_on(u8 const *const keys, int const key) { return (keys[key / 8] >> (key % 8)) & 1; }

/* The awaited key fills the place in focus: Esc cancels, Delete empties the place, a key the action does not take
 * (bust_action_takes: the left or right click on a menu action) is passed over; every press is swallowed meanwhile. */
static void input_capture(bust_option_page *const pg, u8 const *const keys, int const key_count)
{
	if (pg->key_fresh) {
		pg->key_fresh = false;
		return;
	}
	if (!keys) {
		return;
	}
	bool const esc = BUST_KEY_ESCAPE < key_count && key_on(keys, BUST_KEY_ESCAPE);
	bool const del = BUST_KEY_DELETE < key_count && key_on(keys, BUST_KEY_DELETE);
	if (esc || del) {
		if (del) {
			bust_input_map map = pg->keys;
			bust_input_map_put(&map, pg->key_capture, pg->key_place, BUST_INPUT_NONE);
			pg->keys = map;
		}
		pg->key_capture = -1;
		pg->pointer_shut = true;
		pg->cue = esc ? bust_fe_leave_cue() : BUST_FE_SEL_CUE_MOVE;
		return;
	}
	for (int key = 0; key < key_count && key < BUST_KEY_COUNT; key++) {
		if (!key_on(keys, key) || !bust_action_takes(pg->key_capture, key)) {
			continue;
		}
		int const action = pg->key_capture;
		pg->key_capture = -1;
		pg->pointer_shut = true;   /* a button taken as the key: its release is no click */
		pg->cue = BUST_FE_SEL_CUE_CONFIRM;
		if (bust_input_map_has(&pg->keys, action, key)) {
			return;   /* the action's own key already: nothing changes */
		}
		if (bust_input_map_holder(&pg->keys, action, key) >= 0) {   /* another action's: asked first */
			pg->ask_key[0] = action;
			pg->ask_key[1] = pg->key_place;
			pg->ask_key[2] = key;
			ask(pg, BUST_PAGE_ASK_KEY);
			return;
		}
		bust_input_map_put(&pg->keys, action, pg->key_place, key);
		return;
	}
}

/* BACK and Triangle: what plays stops first (on a test row Triangle does nothing more); else the page is left, asking about
 * the changes not applied. */
static void input_back(bust_option_page *const pg, bool const back)
{
	if (pg->guard_ms > 0) {
		return;
	}
	if (!back && (stop_test(pg) || on_test(pg))) {
		pg->cue = pg->event ? BUST_FE_SEL_CUE_MOVE : 0;   /* STOP: the step's sound, softer than the confirm's */
		return;
	}
	stop_test(pg);
	if (bust_option_page_pending(pg)) {
		ask(pg, BUST_PAGE_ASK_LEAVE);
		pg->cue = BUST_FE_SEL_CUE_CONFIRM;
		return;
	}
	close_page(pg);
	pg->cue = bust_fe_leave_cue();
}

static void input_side(bust_option_page *const pg, bust_page_row const *const row, int const side)
{
	if (row->setting >= 0 && bust_option_action(row->setting) >= 0) {   /* a key row: the other place (from none: the side's) */
		int const place = pg->key_place < 0 ? (side < 0 ? 0 : 1) : pg->key_place + side;
		if (place >= 0 && place < BUST_ACTION_KEYS) {
			pg->key_place = place;
			pg->cue = BUST_FE_SEL_CUE_MOVE;
		}
		return;
	}
	if (row->kind == BUST_PAGE_OPTION && row->enabled && step(pg, row, side, !choice_plates(pg, row))) {
		pg->cue = BUST_FE_SEL_CUE_MOVE;
	}
}

static void input_ok(bust_option_page *const pg, bust_page_row const *const row)
{
	if (!row->enabled) {
		return;
	}
	if (row->setting >= 0 && bust_option_action(row->setting) >= 0) {
		pg->key_place = pg->key_place < 0 ? 0 : pg->key_place;   /* the mouse left it on none: the first */
		pg->key_capture = bust_option_action(row->setting);
		pg->cue = BUST_FE_SEL_CUE_MOVE;   /* a capture begun: the step's sound; the key taken confirms */
	} else if (row->action[0]) {
		pg->cue = on_test(pg) || row->choice ? BUST_FE_SEL_CUE_MOVE : confirm_cue(pg);   /* a sound test's PLAY, a set's choice: a step */
		if (row->confirm[0][0]) {
			ask(pg, BUST_PAGE_ASK_ROW);
		} else {
			run(pg, row);
		}
	} else if (row->kind == BUST_PAGE_OPTION && !row->slider && step(pg, row, 1, true)) {
		pg->cue = BUST_FE_SEL_CUE_MOVE;   /* a value stepped by Confirm or a tap sounds as one stepped by Left / Right */
	}
}

bool bust_option_page_input(bust_option_page *const pg, u32 const buttons, u8 const *const keys, int const key_count)
{
	if (!pg || !pg->open) {
		return false;
	}
	pg->cue = 0;
	if (pg->key_capture >= 0) {
		input_capture(pg, keys, key_count);
		return true;
	}
	if (!pg->asking && keys && BUST_KEY_DELETE < key_count && key_on(keys, BUST_KEY_DELETE) && bust_option_page_selectable(pg, pg->cursor)
		&& pg->key_place >= 0 && pg->rows[pg->cursor].setting >= 0 && bust_option_action(pg->rows[pg->cursor].setting) >= 0) {   /* Delete: the place emptied */
		bust_input_map map = pg->keys;
		bust_input_map_put(&map, bust_option_action(pg->rows[pg->cursor].setting), pg->key_place, BUST_INPUT_NONE);
		pg->keys = map;
		pg->cue = BUST_FE_SEL_CUE_MOVE;
		reload(pg);
		return true;
	}
	bool const start = (buttons & BUST_PAD_START) != 0;
	bool const ok = (buttons & (BUST_PAD_CROSS | (pg->lists ? BUST_PAD_SQUARE : 0u))) || (start && (pg->asking || !pg->lists));
	int const dir = (buttons & BUST_PAD_DOWN) ? 1 : (buttons & BUST_PAD_UP) ? -1 : 0;
	int const side = (buttons & BUST_PAD_RIGHT) ? 1 : (buttons & BUST_PAD_LEFT) ? -1 : 0;
	if (pg->asking) {
		input_asking(pg, buttons, dir, ok);
	} else if (start && shaders_page(pg)) {   /* BENCHMARK: asked first, nothing measured without the player's YES */
		if (bust_shaders_testable()) {
			pg->cue = BUST_FE_SEL_CUE_CONFIRM;
			ask(pg, BUST_PAGE_ASK_BENCHMARK);
		}
	} else if (start && pg->lists) {   /* APPLY */
		if (bust_option_page_pending(pg)) {
			pg->cue = BUST_FE_SEL_CUE_CONFIRM;
			keys_apply(pg);
			if (bust_staging_apply(&pg->staging)) {
				ask(pg, BUST_PAGE_ASK_KEEP);
			}
		}
	} else if (pg->tab_count > 1 && (buttons & (BUST_PAD_L1 | BUST_PAD_R1))) {
		bust_option_page_tab(pg, (pg->tab + (buttons & BUST_PAD_R1 ? 1 : pg->tab_count - 1)) % pg->tab_count);
		pg->cue = BUST_FE_SEL_CUE_MOVE;
	} else if (dir) {
		int const before = pg->cursor;
		for (int k = 1; k <= pg->count; k++) {
			int const i = (before + dir * k + pg->count * k) % pg->count;
			if (bust_option_page_selectable(pg, i)) {
				pg->cursor = i;
				break;
			}
		}
		pg->cue = pg->cursor != before ? BUST_FE_SEL_CUE_MOVE : 0;
		pg->key_place = pg->key_place < 0 ? 0 : pg->key_place;   /* the keys' cursor always on a place */
	} else if (buttons & (BUST_PAD_BACK | BUST_PAD_TRIANGLE)) {
		input_back(pg, (buttons & BUST_PAD_BACK) != 0);
	} else if (bust_option_page_selectable(pg, pg->cursor) && (side || ok)) {
		bust_page_row const row = pg->rows[pg->cursor];   /* a copy: an action reads the rows again */
		if (side) {
			input_side(pg, &row, side);
		} else {
			input_ok(pg, &row);
		}
	} else {
		return false;
	}
	if (pg->open && !pg->asking) {
		reload(pg);
	}
	return true;
}

/* ── The drawing ──────────────────────────────────────────────────────────── */

/* Row `i`'s value as text and what the row draws besides it. */
static char const *fill_widget(bust_option_page const *const pg, int const i, bust_fe_widget *const w)
{
	static char text[BUST_PAGE_ROWS][48];
	bust_page_row const *const row = &pg->rows[i];
	*w = (bust_fe_widget){ .gap = row->gap, .badge = row->badge, .text = row->text, .badge_art = row->badge_art, .colour = row->colour };
	if (row->kind == BUST_PAGE_LEGEND) {
		w->kind = BUST_FE_WIDGET_LEGEND;
		w->play = row->play;
		w->stop = row->stop;
		w->playing = bust_option_page_playing(pg);
		return NULL;
	}
	if (row->kind == BUST_PAGE_ACTION && row->field) {
		w->kind = BUST_FE_WIDGET_FIELD;
		w->choice = row->field == 2;
		return row->value;
	}
	if (row->kind != BUST_PAGE_OPTION) {
		return row->kind == BUST_PAGE_ACTION && row->value[0] ? row->value : NULL;
	}
	int const action = row->setting >= 0 ? bust_option_action(row->setting) : -1;
	if (row->listed && action >= 0) {   /* a key row: its two places, the one in focus lit on the cursor's row */
		static char keys[BUST_PAGE_ROWS][BUST_ACTION_KEYS][16];
		bust_input_map const *const map = &pg->keys;
		for (int k = 0; k < BUST_ACTION_KEYS; k++) {
			int const key = bust_input_map_key(map, action, k);
			bool const waiting = pg->key_capture == action && pg->key_place == k;
			snprintf(keys[i][k], sizeof keys[i][k], "%s", waiting ? "..." : key == BUST_INPUT_NONE ? "--" : bust_key_name(key));
		}
		w->kind = BUST_FE_WIDGET_KEYS;
		w->choices = (char const (*)[16])keys[i];
		w->choice_count = BUST_ACTION_KEYS;
		w->choice = i == pg->cursor ? pg->key_place : -1;
		snprintf(text[i], sizeof text[i], "%.15s | %.15s", keys[i][0], keys[i][1]);   /* the plain text of it (the record, a style) */
		return text[i];
	}
	if (row->listed) {
		bust_option_ctx const c = page_ctx(pg);
		if (pg->key_capture >= 0 && pg->key_capture == bust_option_action(row->setting)) {
			snprintf(text[i], sizeof text[i], "%s", bust_text("settings.press_a_key"));
		} else if (c.s) {
			bust_option_text(&c, row->setting, -1, text[i], sizeof text[i]);
		}
		return text[i];
	}
	int const v = value_get(pg, row, row->slider ? row->lo : -1);
	char said[sizeof text[i]];
	bool const own = row->script[0] && bust_page_script_text(row->script, v, said, sizeof said);
	if (row->slider) {
		w->kind = BUST_FE_WIDGET_SLIDER;
		w->permille = v < row->lo ? 0 : v > row->hi ? 1000 : (v - row->lo) * 1000 / (row->hi - row->lo);
		if (own) {
			memcpy(text[i], said, sizeof said);
			return text[i];
		}
		if (!row->unit[0] && bust_look_opt(&pg->look, "plates", NULL)) {
			return NULL;   /* on plates the bar alone tells it, as the original's volumes */
		}
		snprintf(text[i], sizeof text[i], "%d%s%s", v, row->unit[0] && row->unit[0] != '%' ? " " : "", row->unit);
		return text[i];
	}
	if (row->pick) {
		w->kind = BUST_FE_WIDGET_PICK;
		w->art_count = bust_page_value_art(row->option, v, &w->art);
		char const *const t = bust_page_value_text(row->option, v);
		return t ? t : "?";
	}
	w->kind = BUST_FE_WIDGET_CHOICES;
	w->choices = row->choices;
	w->choice_count = row->choice_count;
	w->choice = v;
	if (own) {
		memcpy(text[i], said, sizeof said);
		return text[i];
	}
	return v >= 0 && v < row->choice_count ? row->choices[v] : "?";
}

/* A listed setting changed and not applied yet: its row has the list's mark. */
static bool unapplied(bust_option_page const *const pg, bust_page_row const *const row)
{
	if (!row->listed || !pg->staging.staged || !bust_option_stages(row->setting)) {
		return false;
	}
	bust_option_ctx c = page_ctx(pg);
	char now[64], was[64];
	bust_option_text(&c, row->setting, -1, now, sizeof now);
	c.s = pg->staging.opened;
	bust_option_text(&c, row->setting, -1, was, sizeof was);
	return strcmp(now, was) != 0;
}

/* The question's rows: its lines (not selectable), then the answers; the first answer's index. */
static int asking_rows(bust_option_page const *const pg, bust_fe_list_row *const out, char const **const title, int *const first)
{
	static char count[48], bound[2][64];
	static char const *const ids[5][3] = { { "list.no", "list.yes" }, { "settings.revert", "settings.keep" }, { "bar.apply", "settings.discard", "settings.cancel" },
		{ "list.no", "list.yes" }, { "list.no", "list.yes" } };
	int n = 0;
	if (pg->ask_kind == BUST_PAGE_ASK_ROW) {
		bust_page_row const *const row = &pg->rows[pg->cursor];
		*title = row->confirm[0];
		for (int k = 1; k < 3; k++) {
			if (row->confirm[k][0]) {
				out[n++] = (bust_fe_list_row){ row->confirm[k], NULL, false, false, false, NULL, false };
			}
		}
	} else if (pg->ask_kind == BUST_PAGE_ASK_KEEP) {
		*title = bust_text("settings.keep_settings");
		snprintf(count, sizeof count, "%s %d", bust_text("settings.reverting_in"), (pg->ask_ms + 999) / 1000);
		out[n++] = (bust_fe_list_row){ count, NULL, false, false, false, NULL, false };
	} else if (pg->ask_kind == BUST_PAGE_ASK_KEY) {   /* translated here: the lines are made of the key's and the action's names */
		int const holder = bust_input_map_holder(&pg->keys, pg->ask_key[0], pg->ask_key[2]);
		*title = bust_text("settings.are_you_sure");
		snprintf(bound[0], sizeof bound[0], bust_tr_text("settings.key_bound"), bust_key_name(pg->ask_key[2]));
		snprintf(bound[1], sizeof bound[1], bust_tr_text("settings.key_bound_to"), bust_tr(bust_action_name(holder)));
		out[n++] = (bust_fe_list_row){ bound[0], NULL, false, false, false, NULL, false };
		out[n++] = (bust_fe_list_row){ bound[1], NULL, false, false, false, NULL, false };
		out[n++] = (bust_fe_list_row){ bust_text("settings.key_replace"), NULL, false, false, false, NULL, false };
	} else if (pg->ask_kind == BUST_PAGE_ASK_BENCHMARK) {
		static bust_fe_widget const line = { .kind = BUST_FE_WIDGET_LINE };   /* the list's colour, a paragraph */
		*title = bust_text("shader_test.title");
		out[n++] = (bust_fe_list_row){ bust_text("shader_test.ask_text"), NULL, false, false, false, &line, false };
		out[n++] = (bust_fe_list_row){ bust_text("shader_test.ask_continue"), NULL, false, false, false, &line, false };
	} else {
		*title = bust_text("settings.apply_changes");
	}
	*first = n;
	int const kind = pg->ask_kind >= 0 && pg->ask_kind < BUST_ARRAY_LEN(ids) ? pg->ask_kind : BUST_PAGE_ASK_ROW;
	for (int k = 0; k < answers(pg); k++) {
		out[n++] = (bust_fe_list_row){ bust_text(ids[kind][k]), NULL, true, false, false, NULL, false };
	}
	return n;
}

/* The rows shown now: the page's, or the question's. */
static int shown(bust_option_page const *const pg, bust_fe_list_row *const out, char const **const title, int *const cursor)
{
	static bust_fe_widget widgets[BUST_PAGE_ROWS];
	if (pg->asking) {
		int first;
		int const n = asking_rows(pg, out, title, &first);
		*cursor = first + pg->sub;
		return n;
	}
	*title = pg->title;
	for (int i = 0; i < pg->count; i++) {
		bust_page_row const *const row = &pg->rows[i];
		char const *const value = fill_widget(pg, i, &widgets[i]);
		out[i] = (bust_fe_list_row){ row->label, value, row->enabled, row->kind == BUST_PAGE_HEADER, row->marked || unapplied(pg, row), &widgets[i], row->needed };
	}
	*cursor = pg->cursor;
	return pg->count;
}

bool bust_option_page_point(bust_option_page *const pg, int const row)
{
	if (!pg || !pg->open || pg->key_capture >= 0) {
		return false;
	}
	if (pg->asking) {
		bust_fe_list_row rows[BUST_PAGE_ROWS];
		char const *title;
		int first;
		int const n = asking_rows(pg, rows, &title, &first);
		if (row >= first && row < n) {
			pg->sub = row - first;
			return true;
		}
	} else if (bust_option_page_selectable(pg, row)) {
		pg->cursor = row;
		return true;
	}
	return false;
}

void bust_option_page_cancel_capture(bust_option_page *const pg)
{
	if (pg && pg->key_capture >= 0) {
		pg->key_capture = -1;
		pg->pointer_shut = true;
		pg->cue = bust_fe_leave_cue();
	}
}

bool bust_option_page_key_row(bust_option_page const *const pg, int const row)
{
	return pg && pg->open && !pg->asking && row >= 0 && row < pg->count && pg->rows[row].setting >= 0 && bust_option_action(pg->rows[row].setting) >= 0;
}

bool bust_option_page_point_place(bust_option_page *const pg, int const row, int const place)
{
	if (!bust_option_page_point(pg, row)) {
		return false;
	}
	if (bust_option_page_key_row(pg, row)) {
		pg->key_place = place >= 0 && place < BUST_ACTION_KEYS ? place : -1;
	}
	return true;
}

bool bust_option_page_pointer_shut(bust_option_page *const pg, bool const buttons)
{
	if (!pg || !pg->open) {
		return false;
	}
	if (pg->key_capture >= 0) {
		return true;
	}
	if (pg->pointer_shut && !buttons) {
		pg->pointer_shut = false;
	}
	return pg->pointer_shut;
}

bool bust_option_page_tap(bust_option_page *const pg, int const row, bool const touch)
{
	bool const was = pg && pg->cursor == row;
	if (!bust_option_page_point(pg, row)) {
		return false;
	}
	if (pg->asking) {
		return true;
	}
	bust_page_row const *const r = &pg->rows[row];
	if (on_test(pg)) {   /* a sound test: the next of its list, once it has the cursor */
		if (was && r->enabled && step(pg, r, 1, true)) {
			pg->cue = BUST_FE_SEL_CUE_MOVE;
		}
		return false;
	}
	return !(touch && (!was || (r->action[0] && !r->choice)));   /* a choice of a set runs as a value steps */
}

void bust_option_page_slide(bust_option_page *const pg, int const row, int const permille)
{
	if (!pg || !pg->open || pg->asking || permille < 0 || row < 0 || row >= pg->count || !pg->rows[row].enabled || !pg->rows[row].slider) {
		return;
	}
	bust_page_row const *const rw = &pg->rows[row];
	pg->cursor = row;
	value_set(pg, rw, num_on_grid(rw, rw->lo + (rw->hi - rw->lo) * permille / 1000));
}

void bust_option_page_slide_sound(bust_option_page *const pg, u64 const now_us)
{
	if (pg && pg->open && (pg->slide_sound_us == 0 || now_us - pg->slide_sound_us >= (u64)BUST_REPEAT_NEXT * 20000u)) {
		pg->cue = BUST_FE_SEL_CUE_MOVE;
		pg->slide_sound_us = now_us;
	}
}

void bust_option_page_choose(bust_option_page *const pg, int const row, int const choice)
{
	if (pg && pg->open && !pg->asking && pg->key_capture < 0 && row >= 0 && row < pg->count && pg->rows[row].enabled && pg->rows[row].setting >= 0
		&& bust_option_action(pg->rows[row].setting) >= 0 && choice >= 0 && choice < BUST_ACTION_KEYS) {   /* a key's place: awaits its key */
		pg->cursor = row;
		pg->key_place = choice;
		pg->key_capture = bust_option_action(pg->rows[row].setting);
		pg->key_fresh = true;
		pg->cue = BUST_FE_SEL_CUE_MOVE;
		return;
	}
	if (!pg || !pg->open || pg->asking || row < 0 || row >= pg->count || !pg->rows[row].enabled || choice < 0 || choice >= row_values(&pg->rows[row])) {
		return;
	}
	pg->cursor = row;
	int const was = value_get(pg, &pg->rows[row], -1);
	value_set(pg, &pg->rows[row], choice);
	pg->changed = true;
	if (value_get(pg, &pg->rows[row], -1) != was) {
		pg->cue = BUST_FE_SEL_CUE_MOVE;   /* as a step */
	}
}

void bust_option_page_draw_art(bust_option_page *const pg, bust_renderer *const r, bust_fe_art const *const art, u32 const ticks)
{
	if (!pg) {
		return;
	}
	pg->drawn_art = false;
	if (!pg->open) {
		return;
	}
	bust_option_page_follow(pg);   /* what is listed follows the pads, the displays and the settings */
	bust_fe_list_row rows[BUST_PAGE_ROWS];
	char const *title;
	int cursor;
	int const n = shown(pg, rows, &title, &cursor);
	bool const test = !pg->asking && on_test(pg);
	/* a page's rows never take the main menu's lettering (a page of actions alone would, and change with its rows) */
	unsigned const flags = bust_option_page_pending(pg) ? BUST_FE_LIST_APPLY
		: shaders_page(pg) && !pg->asking ? BUST_FE_LIST_BENCHMARK | (bust_shaders_testable() ? 0u : BUST_FE_LIST_BAND_OFF) : 0u;
	if (test) {
		bust_fe_set_bar_confirm(BUST_PAD_RIGHT);   /* the bar's CONFIRM steps the track; PLAY and STOP are the legend's */
	}
	char const *tabs[BUST_PAGE_TABS];
	for (int i = 0; i < pg->tab_count; i++) {
		tabs[i] = pg->tabs[i];
	}
	bust_fe_set_list_tabs(tabs, pg->asking ? 0 : pg->tab_count, pg->tab);
	if (!pg->asking) {
		bust_fe_set_list_widths(pg->label_w, pg->value_w, pg->slide_w);
	}
	pg->drawn_art = bust_fe_draw_list_look(art, r, ticks, title, pg->asking ? NULL : &pg->look, rows, n, cursor, flags);
	bust_fe_set_list_tabs(NULL, 0, 0);
	bust_fe_set_list_widths(NULL, NULL, NULL);
}

/* Everything inside the drawing space at any size: the value column after the widest label, values cut to the room left,
 * the rows fitted between the title and a footer anchored at the bottom, scrolled to keep the cursor in view. The font is
 * the HUD's 6-pixel cell. */
void bust_option_page_layout(int const w, int const h, bust_option_page_layout_t *const l)
{
	/* scripts/data/layout [settings] */
	s16 const *const ln = bust_layv("settings.line"), *const mg = bust_layv("settings.margin");
	int const CELL = bust_lay_i("settings.cell", 0);
	l->line = h >= ln[2] ? ln[0] : ln[1];
	l->margin = w >= mg[2] ? mg[0] : mg[1];
	int widest = 0;
	for (int i = 0; i < BUST_SETTING_ROW_COUNT; i++) {
		int n = (int)strlen(bust_option_label(i));
		if (n > widest) {
			widest = n;
		}
	}
	l->x = l->margin + bust_lay_i("settings.mark", 0);   /* room for the cursor mark */
	l->value_x = l->x + (widest + 2) * CELL;
	l->value_chars = (w - l->margin - l->value_x) / CELL;
	if (l->value_chars < 4) {                      /* too narrow for two columns: the value under its label */
		l->value_x = l->x + 2 * CELL;
		l->value_chars = (w - l->margin - l->value_x) / CELL;
		l->stacked = true;
	} else {
		l->stacked = false;
	}
	l->title_y = l->margin;
	l->rows_y = l->title_y + 2 * l->line;
	l->footer_y = h - l->margin - bust_lay_i("settings.footer", 0);
	int const per = l->stacked ? 2 * l->line : l->line;
	l->fit = (l->footer_y - l->line - l->rows_y) / per;
	if (l->fit < 1) {
		l->fit = 1;
	}
	l->row_pitch = per;
}

/* The CANCEL button's name in the icon set in force (ORIGINAL's the PlayStation's): the menus' back button, Circle (Cross
 * under the Japanese confirm) at the slot's rebind position. */
static void footer_texts(bust_option_page const *const pg, char *const cancel, int n)
{
	bool const jp = bust_settings_menu_confirm(bust_page_values_settings()) == BUST_MENU_CONFIRM_CIRCLE;
	int const btn = bust_padicons_button_of(jp ? BUST_PAD_CROSS : BUST_PAD_CIRCLE, &pg->rebind);
	bust_icons_scheme const *const ic = bust_padicons_scheme();
	char const *const name = ic->kind == BUST_ICONS_ORIGINAL ? (btn == BUST_BTN_BOTTOM ? "CROSS" : btn == BUST_BTN_RIGHT ? "CIRCLE"
		: btn == BUST_BTN_LEFT ? "SQUARE" : "TRIANGLE") : bust_padicons_text(ic->layout, btn);
	if (ic->touch) {
		snprintf(cancel, (size_t)n, "%s", bust_text("settings.cancel"));   /* no button to name on a touch screen */
	} else {
		snprintf(cancel, (size_t)n, "%s: %s", name, bust_text("settings.cancel"));
	}
}

void bust_option_page_draw(bust_option_page *const pg, bust_renderer *const r)
{
	if (!pg || !pg->open) {
		return;
	}
	if (pg->drawn_art) {
		pg->drawn_art = false;
		return;
	}
	bust_option_page_follow(pg);
	int const w = bust_gfx_width(r), top = bust_gfx_view_top(r), h = bust_gfx_view_bottom(r) - top;   /* (a view taller than 256 starts above 0) */
	bust_gfx_draw_rect(r, 0, top, w, h, 0x00101010u);
	bust_option_page_layout_t l;
	bust_option_page_layout(w, h, &l);
	l.title_y += top; l.rows_y += top; l.footer_y += top;
	bust_fe_list_row rows[BUST_PAGE_ROWS];
	char const *title;
	int cursor;
	int const n = shown(pg, rows, &title, &cursor), mark = bust_lay_i("settings.mark", 0);
	char head[2 * BUST_PAGE_TEXT + 8];
	snprintf(head, sizeof head, !pg->asking && pg->tab_count > 1 ? "%s < %s >" : "%s", title, pg->tabs[pg->tab]);
	bust_hud_text(r, l.x, l.title_y, head, 0x00ffff00u);
	if (cursor < pg->scroll) {
		pg->scroll = cursor;
	}
	if (cursor >= pg->scroll + l.fit) {
		pg->scroll = cursor - l.fit + 1;
	}
	if (pg->scroll > n - l.fit) {
		pg->scroll = n - l.fit;
	}
	if (pg->scroll < 0) {
		pg->scroll = 0;
	}
	int const last = pg->scroll + l.fit < n ? pg->scroll + l.fit : n;
	int y = l.rows_y;
	if (pg->scroll > 0) {
		bust_hud_text(r, l.x - mark, y - l.line, "^", 0x00606060u);
	}
	for (int i = pg->scroll; i < last; i++, y += l.row_pitch) {
		bool const sel = i == cursor;
		if (rows[i].heading) {
			bust_hud_text(r, l.x + bust_lay_i("settings.heading_dx", 0), y, rows[i].label, 0x00ffff00u);
			continue;
		}
		u32 const colour = sel ? 0x00ffffffu : rows[i].enabled ? 0x00808080u : 0x00404040u;
		if (sel) {
			bust_hud_text(r, l.x - mark, y, ">", colour);
		}
		bust_hud_text(r, l.x, y, rows[i].label ? rows[i].label : "", colour);
		if (rows[i].value) {
			char full[48], value[48];
			snprintf(full, sizeof full, "%s", rows[i].value);
			bust_option_plain(full, sizeof full);
			memcpy(value, full, sizeof value);
			if (l.value_chars >= 0 && l.value_chars < (int)sizeof value && value[l.value_chars]) {
				value[l.value_chars] = 0;
				bust_text_log_cut(full, value, l.value_chars * bust_lay_i("settings.cell", 0));
			}
			bust_hud_text(r, l.value_x, l.stacked ? y + l.line : y, value, colour);
		}
	}
	if (last < n) {
		bust_hud_text(r, l.x - mark, y - l.row_pitch + l.line, "v", 0x00606060u);
	}
	char cancel[32];
	bool const pending = bust_option_page_pending(pg) && pg->key_capture < 0;
	footer_texts(pg, cancel, sizeof cancel);
	bust_hud_text(r, l.x, l.footer_y, pending ? cancel : pg->key_capture >= 0 ? bust_text("settings.press_a_key") : bust_text("settings.circle_back"),
		pending || pg->key_capture >= 0 ? 0x00ffff00u : 0x00606060u);
}
