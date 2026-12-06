/* api.c — see api.h. */
#include "api.h"

#include <string.h>

#include "lua.h"

#include "api_list.h"

static bust_api_fn const FNS[] = {
#define BUST_API(owner, t, name, fn, args, doc) { "bust." #t, #name, args, doc },
	BUST_API_LIST
#undef BUST_API
};

int bust_api_count(void) { return (int)(sizeof FNS / sizeof FNS[0]); }
bust_api_fn const *bust_api_at(int i) { return i >= 0 && i < bust_api_count() ? &FNS[i] : NULL; }

bool bust_api_has(char const *const table, char const *const name)
{
	for (int i = 0; i < bust_api_count(); i++) {
		if (!strcmp(FNS[i].table, table) && !strcmp(FNS[i].name, name)) {
			return true;
		}
	}
	return false;
}

bool bust_api_table(char const *const table)
{
	for (int i = 0; i < bust_api_count(); i++) {
		if (!strcmp(FNS[i].table, table)) {
			return true;
		}
	}
	return false;
}

void bust_api_dump(FILE *const f)
{
	for (int i = 0; i < bust_api_count(); i++) {
		fprintf(f, "%s.%s%s\t%s\n", FNS[i].table, FNS[i].name, FNS[i].args, FNS[i].doc);
	}
}

bool bust_api_installed(lua_State *const L, char const *const table, char const *const name)
{
	int const top = lua_gettop(L);
	bool const on = lua_getglobal(L, "bust") == LUA_TTABLE && lua_getfield(L, -1, table) == LUA_TTABLE
		&& lua_getfield(L, -1, name) == LUA_TFUNCTION;
	lua_settop(L, top);
	return on;
}

void bust_api_register(lua_State *const L, bust_api_reg const *const regs, int const n)
{
	if (lua_getglobal(L, "bust") != LUA_TTABLE) {
		lua_pop(L, 1);
		lua_newtable(L);
		lua_pushvalue(L, -1);
		lua_setglobal(L, "bust");
	}
	for (int i = 0; i < n; i++) {
		if (lua_getfield(L, -1, regs[i].table) != LUA_TTABLE) {
			lua_pop(L, 1);
			lua_newtable(L);
			lua_pushvalue(L, -1);
			lua_setfield(L, -3, regs[i].table);
		}
		lua_pushcfunction(L, regs[i].fn);
		lua_setfield(L, -2, regs[i].name);
		lua_pop(L, 1);
	}
	lua_pop(L, 1);
}
