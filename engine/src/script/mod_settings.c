/* mod_settings.c — see mod_settings.h. */
#include "mod_settings.h"

#include <stdio.h>
#include <string.h>

#include "lauxlib.h"
#include "lua.h"

#include "../app/page_values.h"
#include "../app/paths.h"
#include "api.h"
#include "api_list.h"
#include "bdat.h"
#include "host.h"
#include "mod_files.h"

enum { SETTINGS_MAX = 64, KEPT_MAX = 64 };

static bust_mod_setting g_set[SETTINGS_MAX];
static int g_count;
static struct { char name[64]; int value; } g_kept[KEPT_MAX];   /* the file's lines no enabled mod declares */
static int g_kept_count;
static bool g_loaded, g_dirty;
static char g_failed[48];   /* the last module that failed: not asked again */

static int clamp_value(bust_mod_setting const *const s, int const v)
{
	int const in = v < s->lo ? s->lo : v > s->hi ? s->hi : v;
	return s->lo + (in - s->lo) / s->step * s->step;
}

/* A mod's setting section; false when it is wrong (reported). */
static bool read_setting(bdat const *const f, int const sec, char const *const mod, bust_mod_setting *const s)
{
	char name[32] = "";
	s64 v[3];
	memset(s, 0, sizeof *s);
	bdat_text(f, sec, "name", name, sizeof name);
	bdat_text(f, sec, "label", s->label, sizeof s->label);
	snprintf(s->name, sizeof s->name, "%.31s.%.31s", mod, name);
	for (char *c = s->name; *c; c++) {
		*c = *c == ' ' ? '_' : *c >= 'A' && *c <= 'Z' ? (char)(*c - 'A' + 'a') : *c;
	}
	int const n = bdat_count(f, sec, "choices");
	for (int k = 0; k < n && k < BUST_PAGE_CHOICES; k++) {
		bdat_text_at(f, sec, "choices", k, s->choices[s->choice_count++], sizeof s->choices[0]);
	}
	s->hi = s->choice_count - 1;
	s->step = 1;
	bool const range = !s->choice_count && bdat_ints(f, sec, "range", v, 3) == 3 && v[2] > 0 && v[1] > v[0] && v[0] > -1000000 && v[1] < 1000000;
	if (range) {
		s->lo = (int)v[0]; s->hi = (int)v[1]; s->step = v[2] < v[1] - v[0] ? (int)v[2] : (int)(v[1] - v[0]);
	}
	if (!name[0] || strpbrk(name, ". \t") || !s->label[0] || (!range && s->choice_count < 2)) {
		char err[300] = "";
		bdat_fail(f, bdat_item_line(f, sec, 0), err, sizeof err, "a name (no dot or space), a label, and two choices or more, or range = LO HI STEP");
		bust_errorf("mod settings: %s\n", err);
		return false;
	}
	s->def = s->value = clamp_value(s, bdat_ints(f, sec, "default", v, 1) == 1 && v[0] > -1000000 && v[0] < 1000000 ? (int)v[0] : s->lo);
	return true;
}

static bust_mod_setting *find(char const *const name)
{
	for (int i = 0; i < g_count; i++) {
		if (!strcmp(g_set[i].name, name)) {
			return &g_set[i];
		}
	}
	return NULL;
}

static void read_values(void)
{
	FILE *const f = fopen(bust_config_path("mod_settings.txt"), "r");
	char line[128], name[64];
	int v;
	while (f && fgets(line, sizeof line, f)) {
		if (line[0] == '#' || sscanf(line, "%63s %d", name, &v) != 2) {
			continue;
		}
		bust_mod_setting *const s = find(name);
		if (s) {
			s->value = clamp_value(s, v);
		} else if (g_kept_count < KEPT_MAX) {
			memcpy(g_kept[g_kept_count].name, name, sizeof name);
			g_kept[g_kept_count++].value = v;
		}
	}
	if (f) {
		fclose(f);
	}
}

static void load(void)
{
	if (g_loaded) {
		return;
	}
	g_loaded = true;
	for (int i = 0; i < bust_modfiles_count(); i++) {
		char path[1200], err[300] = "";
		snprintf(path, sizeof path, "%s/data/settings.bdat", bust_modfiles_dir(i));
		bdat *const f = bdat_load(path, err, sizeof err);
		if (err[0]) {
			bust_errorf("mod settings: %s\n", err);
		}
		for (int sec = f ? bdat_section_next(f, -1, "setting") : -1; sec >= 0 && g_count < SETTINGS_MAX; sec = bdat_section_next(f, sec, "setting")) {
			g_count += read_setting(f, sec, bust_modfiles_name(i), &g_set[g_count]) && !find(g_set[g_count].name);
		}
		bdat_free(f);
	}
	read_values();
}

bust_mod_setting const *bust_modsetting(char const *const name)
{
	if (!name || !strchr(name, '.')) {
		return NULL;
	}
	load();
	return find(name);
}

bool bust_modsetting_set(char const *const name, int const value)
{
	bust_mod_setting *const s = (bust_mod_setting *)bust_modsetting(name);
	int const v = s ? clamp_value(s, value) : 0;
	if (!s || v == s->value) {
		return false;
	}
	s->value = v;
	g_dirty = true;
	return true;
}

void bust_modsettings_save(void)
{
	if (!g_dirty || !bust_make_dirs(bust_config_dir())) {
		return;
	}
	FILE *const f = fopen(bust_config_path("mod_settings.txt"), "w");
	if (!f) {
		return;
	}
	g_dirty = false;
	fprintf(f, "# the mods' own settings (a mod's data/settings.bdat)\n");
	for (int i = 0; i < g_count; i++) {
		fprintf(f, "%s %d\n", g_set[i].name, g_set[i].value);
	}
	for (int i = 0; i < g_kept_count; i++) {
		fprintf(f, "%s %d\n", g_kept[i].name, g_kept[i].value);
	}
	fclose(f);
}

u32 bust_modsettings_fold(u32 const h)
{
	return bust_fnv(bust_fnv(h, &g_count, sizeof g_count), g_set, (size_t)g_count * sizeof g_set[0]);
}

void bust_modsettings_reset(void)
{
	g_count = g_kept_count = 0;
	g_loaded = g_dirty = false;
	g_failed[0] = 0;
}

/* ── bust.settings ────────────────────────────────────────────────────────── */

/* The engine's settings a script may read. */
static char const *const readable[] = { "language", "graphics_type", "render_aspect", "lighting", "depth_fog", "show_hud", "show_score", "show_fps", "difficulty",
	"prompts", "intro_poses", "press_early", "dancer_roam", "fever_skip", "loss_countdown", "entered_steps", "attack_button", "announce", "mono", "alt_song", "music_volume", "sfx_volume" };

static int f_settings_get(lua_State *const L)
{
	char const *const name = luaL_checkstring(L, 1);
	bust_mod_setting const *const s = bust_modsetting(name);
	if (s) {
		lua_pushinteger(L, s->value);
		return 1;
	}
	for (int i = 0; i < BUST_ARRAY_LEN(readable); i++) {
		if (!strcmp(readable[i], name) && bust_page_values_settings()) {
			lua_pushinteger(L, bust_page_value_get(NULL, name, 0));
			return 1;
		}
	}
	lua_pushnil(L);
	return 1;
}

void bust_settings_api_install(lua_State *const L)
{
	static bust_api_reg const REGS[] = {
#define BUST_API(o, t, n, f, a, d) BUST_API_REG_IF_SET_##o(t, n, f)
		BUST_API_LIST   /* script/api_list.h */
#undef BUST_API
	};
	bust_api_register(L, REGS, BUST_ARRAY_LEN(REGS));
}

/* ── The rows' scripts ────────────────────────────────────────────────────── */

/* module.fn(v): its one result on the stack's top; false, nothing pushed, without the function or after an error. */
static bool ask(lua_State *const L, char const *const module, char const *const fn, int const v)
{
	if (!L || !module[0] || !strcmp(g_failed, module)) {
		return false;
	}
	int const top = lua_gettop(L);
	lua_getglobal(L, "require");
	lua_pushstring(L, module);
	bool ok = lua_pcall(L, 1, 1, 0) == LUA_OK;
	if (ok && lua_istable(L, -1)) {
		if (lua_getfield(L, -1, fn) != LUA_TFUNCTION) {
			lua_settop(L, top);
			return false;
		}
		lua_pushinteger(L, v);
		ok = lua_pcall(L, 1, 1, 0) == LUA_OK;
		if (ok) {
			lua_replace(L, top + 1);
			lua_settop(L, top + 1);
			return true;
		}
	} else if (ok) {
		lua_pushstring(L, "the module must return a table");
	}
	bust_errorf("page: %s.%s: %s\n", module, fn, lua_tostring(L, -1) ? lua_tostring(L, -1) : "an error");
	snprintf(g_failed, sizeof g_failed, "%s", module);
	lua_settop(L, top);
	return false;
}

bool bust_page_script_listed(char const *const module, int const v)
{
	lua_State *const L = bust_host_state();
	if (!ask(L, module, "listed", v)) {
		return true;
	}
	bool const on = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return on;
}

static bool ask_text(char const *const module, char const *const fn, int const v, char *const out, size_t const size)
{
	lua_State *const L = bust_host_state();
	if (!ask(L, module, fn, v)) {
		return false;
	}
	bool const is = lua_type(L, -1) == LUA_TSTRING;
	if (is) {
		snprintf(out, size, "%s", lua_tostring(L, -1));
	}
	lua_pop(L, 1);
	return is;
}

bool bust_page_script_locked(char const *const module, int const v, char *const why, size_t const size) { return ask_text(module, "locked", v, why, size); }
bool bust_page_script_text(char const *const module, int const v, char *const out, size_t const size) { return ask_text(module, "text", v, out, size); }

void bust_page_script_changed(char const *const module, int const v)
{
	lua_State *const L = bust_host_state();
	if (ask(L, module, "changed", v)) {
		lua_pop(L, 1);
	}
}
