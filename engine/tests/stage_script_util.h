/* stage_script_util.h — runs a stage script's module in a test: the module with a stage's entry as its params, kept in
 * the global `T` (T.M the module, T.self the instance), its hooks called from Lua source. */
#ifndef BUST_TEST_STAGE_SCRIPT_UTIL_H
#define BUST_TEST_STAGE_SCRIPT_UTIL_H

#include <stdio.h>

#include "lauxlib.h"
#include "lua.h"

#include "../src/format/assets.h"
#include "../src/game/chart.h"
#include "../src/script/content.h"
#include "../src/script/disc_params.h"
#include "../src/script/script.h"

/* Loads the content and the module `module` with the first entry of stage `code` that names it; false (a message) on an
 * error. */
static bool stage_script_load(char const *disc, char const *code, char const *module)
{
	bust_assets *as = disc ? bust_assets_open(disc) : NULL;
	if (!as || !bust_content_ensure_default(as)) {
		return false;
	}
	char src[600];
	snprintf(src, sizeof src, "local M = require('%s'); local P\n"
		"for _, e in ipairs(require('stage_modules').%s) do if type(e) == 'table' and e.script == '%s' then P = e end end\n"
		"T = { M = M, self = { params = P } }\n", module, code, module);
	bust_script *sc = bust_content_runtime();
	if (!bust_script_run_string(sc, src, "=T")) {
		printf("the module %s: %s\n", module, bust_script_error(sc)); return false;
	}
	lua_State *L = bust_script_state(sc);   /* the entry's disc descriptors, from the content's disc bytes as a round reads them */
	lua_getglobal(L, "T");
	lua_getfield(L, -1, "self");
	lua_getfield(L, -1, "params");
	int const base = bust_stage_base(bust_chart_stage_of(code));
	bust_disc_params_push(L, -1, as, code, base, bust_content_stage(base) ? &bust_content_stage(base)->disc : NULL);
	lua_setfield(L, -3, "params");
	lua_pop(L, 3);
	return true;
}

/* Runs Lua source (over T) and returns its first result as an integer (booleans as 0 / 1); `def` on an error. */
static s64 stage_script_do(char const *src, s64 def)
{
	lua_State *L = bust_script_state(bust_content_runtime());
	int top = lua_gettop(L);
	s64 v = def;
	if (luaL_loadstring(L, src) == LUA_OK && lua_pcall(L, 0, 1, 0) == LUA_OK) {
		if (lua_isinteger(L, -1)) {
			v = (s64)lua_tointeger(L, -1);
		} else if (lua_isboolean(L, -1)) {
			v = lua_toboolean(L, -1);
		}
	} else {
		printf("  lua: %s\n", lua_tostring(L, -1));
	}
	lua_settop(L, top);
	return v;
}

#endif
