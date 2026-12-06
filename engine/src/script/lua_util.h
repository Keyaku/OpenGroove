/* lua_util.h — small readers of Lua values shared by the script modules. */
#ifndef BUST_SCRIPT_LUA_UTIL_H
#define BUST_SCRIPT_LUA_UTIL_H

#include "lua.h"

/* Field `k` of the table at index `t` when it is an integer, else `def`. */
static inline lua_Integer bust_lua_int_field(lua_State *L, int t, char const *k, lua_Integer def)
{
	lua_getfield(L, t, k);
	lua_Integer const v = lua_isinteger(L, -1) ? lua_tointeger(L, -1) : def;
	lua_pop(L, 1);
	return v;
}

#endif
