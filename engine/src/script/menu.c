/* menu.c — see menu.h. */
#include "menu.h"

#include <stdio.h>
#include <string.h>

#include "lauxlib.h"
#include "lua.h"

#include "bdat.h"
#include "content.h"
#include "mod_files.h"

/* The built-in actions; the first five are the original main menu's rows and draw their original label art. */
static struct { char const *name; u8 action; s8 art; } const ACTIONS[] = {
	{ "ladder", BUST_FE_ACT_LADDER, BUST_FE_ITEM_LADDER }, { "versus", BUST_FE_ACT_VERSUS, BUST_FE_ITEM_VERSUS },
	{ "practice", BUST_FE_ACT_PRACTICE, BUST_FE_ITEM_PRACTICE }, { "option", BUST_FE_ACT_MENU, BUST_FE_ITEM_OPTION },
	{ "dance_view", BUST_FE_ACT_DANCE_VIEW, BUST_FE_ITEM_DANCE_VIEW },
	{ "menu", BUST_FE_ACT_MENU, -1 }, { "back", BUST_FE_ACT_BACK, -1 }, { "sound", BUST_FE_ACT_SOUND, -1 },
	{ "game", BUST_FE_ACT_GAME, -1 }, { "saves", BUST_FE_ACT_SAVES, -1 }, { "manual", BUST_FE_ACT_MANUAL, -1 }, { "pc_settings", BUST_FE_ACT_PC_SETTINGS, -1 },
	{ "page", BUST_FE_ACT_PAGE, -1 }, { "controls", BUST_FE_ACT_CONTROLS, -1 }, { "network", BUST_FE_ACT_NETWORK, -1 },
};

static int find_action(char const *const name)
{
	for (size_t i = 0; name && i < sizeof ACTIONS / sizeof ACTIONS[0]; i++) {
		if (!strcmp(ACTIONS[i].name, name)) {
			return (int)i;
		}
	}
	return -1;
}

int bust_script_menu_action(char const *const name)
{
	int i = find_action(name);
	return i < 0 ? -1 : ACTIONS[i].action;
}

/* The files, read once each (a missing one remembered as missing). */
enum { FILES = 96 };
static struct { char *path; bdat *f; } g_files[FILES];
static int g_file_count;

static bdat const *file_at(char const *const path)
{
	char err[300] = "";
	for (int i = 0; i < g_file_count; i++) {
		if (g_files[i].path && !strcmp(g_files[i].path, path)) {
			return g_files[i].f;
		}
	}
	bdat *f = bdat_load(path, err, sizeof err);
	if (err[0]) {
		bust_errorf("menu: %s\n", err);
	}
	char *const name = bust_alloc(strlen(path) + 1);
	if (!name) {
		bdat_free(f);   /* kept without its name it would be read again at every look */
		return NULL;
	}
	strcpy(name, path);
	int const slot = g_file_count < FILES ? g_file_count++ : FILES - 1;
	bdat_free(g_files[slot].f);
	bust_free(g_files[slot].path);
	g_files[slot].path = name;
	g_files[slot].f = f;
	return f;
}

void bust_menu_files_reset(void)
{
	for (int i = 0; i < g_file_count; i++) {
		bdat_free(g_files[i].f);
		bust_free(g_files[i].path);
		g_files[i].f = NULL;
		g_files[i].path = NULL;
	}
	g_file_count = 0;
}

static bdat const *engine_bdat(char const *const dir, char const *const name)
{
	char rel[96], path[1200];
	snprintf(rel, sizeof rel, "%s/%s.bdat", dir, name);
	bust_engine_file(rel, path, sizeof path);   /* a mod's copy wins */
	return file_at(path);
}

bdat const *bust_data_file(char const *name) { return engine_bdat("data", name); }
bdat const *bust_asset_file(char const *name) { return engine_bdat("assets", name); }

bdat const *bust_menu_file(char const *name)
{
	char rel[64];
	snprintf(rel, sizeof rel, "menus/%s", name);
	return bust_data_file(rel);
}

int bust_menu_files(char const *const name, bust_menu_source out[BUST_MENU_FILES])
{
	char rel[96], path[1200];
	int n = 0;
	out[n].mod = NULL;
	out[n].f = bust_menu_file(name);
	n += out[n].f != NULL;
	snprintf(rel, sizeof rel, "data/menus/extend/%s.bdat", name);
	for (int i = bust_modfiles_count(); i >= 0 && n > 0 && n < BUST_MENU_FILES; i--) {   /* the engine's, then the mods', the first wins */
		bool const own = i == bust_modfiles_count();
		snprintf(path, sizeof path, "%s/%s", own ? bust_content_engine_scripts() : bust_modfiles_dir(i), rel);
		out[n].mod = own ? NULL : bust_modfiles_name(i);
		out[n].f = file_at(path);
		n += out[n].f != NULL;
	}
	return n;
}

static bool g_bt_told, g_bt_now;   /* the platform's: bust_menu_set_bluetooth */

void bust_menu_set_bluetooth(bool const told, bool const now)
{
	g_bt_told = told;
	g_bt_now = now;
}

int bust_menu_bluetooth_state(void) { return g_bt_told | g_bt_now << 1; }

static bool g_shaders = true;   /* bust_menu_set_shaders */

void bust_menu_set_shaders(bool const can) { g_shaders = can; }

static int depth;   /* has_rows nesting, against a list that names itself */

bool bust_menu_condition(bdat const *f, int sec, char const *key, bust_fe_menu_ctx const *menu, bool all_unlocked, bool *ok)
{
	int n = bdat_count(f, sec, key);
	if (n < 0) {
		return true;
	}
	char t[3][BUST_FE_NAME_MAX] = { "", "", "" };
	for (int i = 0; i < n && i < 3; i++) {
		bdat_text_at(f, sec, key, i, t[i], sizeof t[i]);
	}
	bool const neg = !strcmp(t[0], "not");
	char const *const cond = t[neg], *arg = t[neg + 1];
	if (n > neg + 2) {
		arg = "?";
	}
	bool v;
	if (!strcmp(cond, "two_pads") && !arg[0]) {
		v = menu && menu->two_pads;
	} else if (!strcmp(cond, "any_cleared") && !arg[0]) {
		v = menu && menu->any_cleared;
	} else if (!strcmp(cond, "all_unlocked") && !arg[0]) {
		v = all_unlocked;
	} else if (!strcmp(cond, "disc_options") && !arg[0]) {
		v = bust_content_get() && bust_content_get()->ui.opt_available;
	} else if (!strcmp(cond, "tells_bluetooth") && !arg[0]) {
		v = g_bt_told;
	} else if (!strcmp(cond, "bluetooth") && !arg[0]) {
		v = g_bt_now;
	} else if (!strcmp(cond, "retroachievements") && !arg[0]) {
#ifdef BUST_CHEEVOS   /* built in (every system that builds it has a client for its requests: cheevos/cheevos_http.h) */
		v = true;
#else
		v = false;
#endif
	} else if (!strcmp(cond, "network") && !arg[0]) {
		v = !BUST_NET_NONE || BUST_NET_ADHOC;
	} else if (!strcmp(cond, "shaders") && !arg[0]) {
		v = g_shaders;
	} else if (!strcmp(cond, "has_rows") && arg[0] && strcmp(arg, "?")) {
		v = false;
		if (menu && depth < 4) {
			bust_fe_row rows[BUST_FE_MENU_MAX];
			char title[BUST_FE_LABEL_MAX];
			depth++;
			int const m = bust_script_menu_rows(NULL, arg, menu, rows, BUST_FE_MENU_MAX, title);
			depth--;
			for (int i = 0; i < m; i++) {
				v |= rows[i].enabled && rows[i].action != BUST_FE_ACT_BACK;   /* the BACK row is not an offer */
			}
		}
	} else {
		char err[300] = "";
		bdat_fail(f, bdat_key_line(f, sec, key), err, sizeof err, "a condition: [not] two_pads, any_cleared, all_unlocked, disc_options, retroachievements, tells_bluetooth, bluetooth, network, shaders or has_rows <list>");
		bust_errorf("menu: %s\n", err);
		*ok = false;
		return false;
	}
	return neg ? !v : v;
}

static void row_fail(bdat const *f, int sec, char const *msg, bool *ok)
{
	char err[300] = "";
	bdat_fail(f, bdat_item_line(f, sec, 0), err, sizeof err, msg);
	bust_errorf("menu: %s\n", err);
	*ok = false;
}

int bust_script_menu_rows(void *const user, char const *name, bust_fe_menu_ctx const *ctx, bust_fe_row *const rows, int const max, char *const title)
{
	(void)user;
	if (!ctx || !name) {
		return -1;
	}
	bdat const *f = bust_menu_file(name);
	if (!f) {
		return -1;
	}
	int const head = bdat_section(f, "menu");
	if (title && !bdat_text(f, head, "title", title, BUST_FE_LABEL_MAX)) {
		title[0] = 0;
	}
	int n = 0;
	bool ok = true;
	for (int sec = bdat_section_next(f, -1, "row"); sec >= 0; sec = bdat_section_next(f, sec, "row")) {
		if (!ok) {
			break;
		}
		bust_fe_row r;
		memset(&r, 0, sizeof r);
		r.art = -1;
		r.script = -1;
		char act[BUST_FE_NAME_MAX] = "";
		bdat_text(f, sec, "action", act, sizeof act);
		if (!strcmp(act, "script")) {
			/* the Lua module `script` returns the function the row calls with ctx when chosen */
			r.action = BUST_FE_ACT_SCRIPT;
			r.script = sec;
			snprintf(r.target, sizeof r.target, "%s", name);
			if (!bdat_has(f, sec, "script")) {
				row_fail(f, sec, "a script row needs script = <module>", &ok);
			}
		} else {
			int a = find_action(act);
			if (a < 0) {
				row_fail(f, sec, "an unknown action", &ok);
			} else {
				r.action = ACTIONS[a].action;
				r.art = ACTIONS[a].art;
				if (!strcmp(ACTIONS[a].name, "option")) {
					snprintf(r.target, sizeof r.target, "options");
				}
			}
		}
		bdat_text(f, sec, "menu", r.target, sizeof r.target);
		bdat_text(f, sec, "page", r.target, sizeof r.target);
		if (bdat_text(f, sec, "label", r.label, sizeof r.label)) {
			r.art = -1;
		}
		if (ok && r.action == BUST_FE_ACT_MENU && !r.target[0]) {
			row_fail(f, sec, "a menu row needs menu = <name>", &ok);
		}
		if (ok && r.action == BUST_FE_ACT_PAGE && !r.target[0]) {
			row_fail(f, sec, "a page row needs page = <name>", &ok);
		}
		if (ok && r.art < 0 && !r.label[0]) {
			row_fail(f, sec, "a label is required", &ok);
		}
		if (ok && !bust_menu_condition(f, sec, "visible", ctx, false, &ok)) {
			continue;   /* not shown at all */
		}
		if (ok) {
			r.enabled = bust_menu_condition(f, sec, "available", ctx, false, &ok);
			if (ok) {
				if (n < max) {
					rows[n++] = r;
				} else {
					bust_warnf("menu: %s: more than %d rows\n", name, max); ok = false;
				}
			}
		}
	}
	/* a BACK row, last, only where the list asks for one (`back = TEXT`: its label): every submenu's BACK is its bottom bar's
	 * button */
	bool has_back = false;
	for (int i = 0; i < n; i++) {
		has_back |= rows[i].action == BUST_FE_ACT_BACK;
	}
	char back[BUST_FE_LABEL_MAX] = "";
	bdat_text(f, head, "back", back, sizeof back);
	if (ok && !has_back && back[0] && strcmp(name, "main") && strcmp(back, "false")) {
		if (n < max) {
			bust_fe_row *const r = &rows[n++];
			memset(r, 0, sizeof *r);
			r->art = -1;
			r->script = -1;
			r->action = BUST_FE_ACT_BACK;
			r->enabled = true;
			snprintf(r->label, sizeof r->label, "%s", back);
		} else {
			bust_warnf("menu: %s: more than %d rows\n", name, max); ok = false;
		}
	}
	return ok ? n : 0;
}

static int ctx_has_rows(lua_State *const L)
{
	bust_fe_menu_ctx const *const ctx = lua_touserdata(L, lua_upvalueindex(1));
	char const *const name = luaL_checkstring(L, 1);
	bool any = false;
	if (ctx && depth < 4) {
		bust_fe_row rows[BUST_FE_MENU_MAX];
		char title[BUST_FE_LABEL_MAX];
		depth++;
		int const n = bust_script_menu_rows(NULL, name, ctx, rows, BUST_FE_MENU_MAX, title);
		depth--;
		for (int i = 0; i < n; i++) {
			any |= rows[i].enabled && rows[i].action != BUST_FE_ACT_BACK;
		}
	}
	lua_pushboolean(L, any);
	return 1;
}

int bust_script_menu_run(bust_fe_row const *const row, bust_fe_menu_ctx const *const ctx, char *const target)
{
	target[0] = 0;
	bust_script *const s = bust_content_runtime();
	if (!s || !row || row->action != BUST_FE_ACT_SCRIPT) {
		return -1;
	}
	bdat const *const f = bust_menu_file(row->target);
	char mod[64];
	if (!f || !bdat_text(f, row->script, "script", mod, sizeof mod)) {
		return -1;
	}
	lua_State *const L = bust_script_state(s);
	int const top = lua_gettop(L);
	if (!bust_script_require(s, mod) || !lua_isfunction(L, -1)) {
		bust_errorf("menu: %s: the module must return a function(ctx)\n", mod);
		lua_settop(L, top);
		return -1;
	}
	lua_createtable(L, 0, 3);
	lua_pushboolean(L, ctx->two_pads);
	lua_setfield(L, -2, "two_pads");
	lua_pushboolean(L, ctx->any_cleared);
	lua_setfield(L, -2, "any_cleared");
	lua_pushlightuserdata(L, (void *)ctx);
	lua_pushcclosure(L, ctx_has_rows, 1);
	lua_setfield(L, -2, "has_rows");
	int const rc = lua_pcall(L, 1, 1, 0);
	int action = -1;
	if (rc != LUA_OK) {
		bust_errorf("menu: %s(): %s\n", mod, lua_tostring(L, -1));
	} else if (lua_isstring(L, -1)) {
		action = bust_script_menu_action(lua_tostring(L, -1));
	} else if (lua_istable(L, -1)) {
		/* { menu = "name" } opens a list; { action = "name" } is the same as the string */
		lua_getfield(L, -1, "menu");
		if (lua_isstring(L, -1)) {
			snprintf(target, BUST_FE_NAME_MAX, "%s", lua_tostring(L, -1)); action = BUST_FE_ACT_MENU;
		}
		lua_pop(L, 1);
		if (action < 0) {
			lua_getfield(L, -1, "action"); action = bust_script_menu_action(lua_tostring(L, -1)); lua_pop(L, 1);
		}
	}
	if (action == BUST_FE_ACT_SCRIPT) {
		action = -1;
	}
	lua_settop(L, top);
	return action;
}

void bust_script_menu_install(void) { bust_fe_set_menu_source(bust_script_menu_rows, NULL); }
