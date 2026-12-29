/* test_table_copy.c — a table copied over its copy before (src/script/table_copy.c), on graphs of tables made and
 * changed at random: after every copy each source table has one image and each image one source, an image holds its
 * source's fields and no other (a table by its image, as a key too; the rest by identity, the sign of a zero and a
 * NaN with it), a source that lasts keeps its image, the sources are as they were, and a table the copy's user put in
 * the copy is never written. Run under the collector's modes, with collections between and inside the rounds. */
#include <stdio.h>
#include <string.h>

#include "lauxlib.h"
#include "lua.h"
#include "lualib.h"

#include "../src/script/table_copy.h"

static int l_copy(lua_State *const L)
{
	luaL_checktype(L, 1, LUA_TTABLE);
	luaL_checktype(L, 2, LUA_TTABLE);
	luaL_checktype(L, 3, LUA_TTABLE);
	int tables = 0;
	bool const ok = bust_table_copy(L, 1, 2, 3, &tables);
	if (!ok && !lua_isnil(L, -1)) {
		return luaL_error(L, "a failed copy pushed a value");
	}
	lua_pushinteger(L, tables);
	return 2;
}

static int l_wipe(lua_State *const L)
{
	luaL_checktype(L, 1, LUA_TTABLE);
	bust_table_wipe(L, 1);
	return 0;
}

static char const SCRIPT[] =
"local copy, wipe, MODE, ROUNDS, SEED = ...\n"
"local seed = SEED\n"
"local function rnd(n) seed = (seed * 1103515245 + 12345) % 2147483648; return (seed >> 8) % n + 1 end\n"
"if MODE == 2 then collectgarbage('generational') elseif MODE == 3 then collectgarbage('incremental', 100, 400) end\n"
"local META = { __index = function() return nil end }\n"
"local NAMES = { 'a', 'b', 'c', 'd', 'e', 'f', 'g', 'h', 'pos', 'vel', 'on', 'age', string.rep('long', 20) }\n"
"local function key()\n"
"	local r = rnd(10)\n"
"	if r <= 5 then return NAMES[rnd(#NAMES)] end\n"
"	if r <= 8 then return rnd(12) end\n"
"	if r == 9 then return rnd(4) + 0.5 end\n"
"	return rnd(2) == 1\n"
"end\n"
"local function scalar()\n"
"	local r = rnd(9)\n"
"	if r == 1 then return rnd(1000) - 500 end\n"
"	if r == 2 then return (rnd(1000) - 500) / 8 end\n"
"	if r == 3 then return rnd(2) == 1 end\n"
"	if r == 4 then return NAMES[rnd(#NAMES)] end\n"
"	if r == 5 then return -0.0 end\n"
"	if r == 6 then return 0.0 end\n"
"	if r == 7 then return 0/0 end\n"
"	if r == 8 then return print end\n"
"	return 'v' .. rnd(50)\n"
"end\n"
"local function fresh(depth)\n"
"	local t = {}\n"
"	for i = 1, rnd(5) - 1 do t[i] = scalar() end\n"
"	for _ = 1, rnd(5) - 1 do t[key()] = scalar() end\n"
"	if depth > 0 then for _ = 1, rnd(3) - 1 do t[key()] = fresh(depth - 1) end end\n"
"	return t\n"
"end\n"
/* every table reached from t, through values and keys, in the order met */
"local function reach(t)\n"
"	local list, set = { t }, { [t] = true }\n"
"	local i = 1\n"
"	while i <= #list do\n"
"		for k, v in next, list[i] do\n"
"			if type(k) == 'table' and not set[k] then set[k] = true; list[#list + 1] = k end\n"
"			if type(v) == 'table' and not set[v] then set[v] = true; list[#list + 1] = v end\n"
"		end\n"
"		i = i + 1\n"
"	end\n"
"	return list, set\n"
"end\n"
"local function change(root, own)\n"
"	local list = reach(root)\n"
"	for _ = 1, rnd(12) do\n"
"		local t = list[rnd(#list)]\n"
"		local r = rnd(20)\n"
"		if own and rawget(t, 'mark') then r = 0\n"   /* a table of the user's own: left as it is */
"		elseif r <= 6 then t[key()] = scalar()\n"
"		elseif r <= 9 then t[key()] = nil\n"
"		elseif r <= 11 then t[key()] = fresh(rnd(3) - 1)\n"
"		elseif r <= 13 then t[key()] = list[rnd(#list)]\n"
"		elseif r <= 15 then t[#t + 1] = rnd(3) == 1 and fresh(1) or scalar()\n"
"		elseif r == 16 then table.remove(t)\n"
"		elseif r == 17 then if rnd(3) == 1 then t[list[rnd(#list)]] = scalar() end\n"
"		elseif r == 18 then if rnd(2) == 1 then setmetatable(t, rnd(2) == 1 and META or nil) end\n"
"		elseif r == 19 then for k in next, t do if rnd(2) == 1 then t[k] = nil end end\n"
"		else local a, b = key(), key(); t[a], t[b] = t[b], t[a] end\n"
"		if own and r > 0 and rnd(6) == 1 then\n"
"			local mark = { mark = #own + 1 }\n"
"			own[#own + 1] = mark\n"
"			t[key()] = mark\n"
"		end\n"
"	end\n"
"end\n"
"local function same_scalar(a, b)\n"
"	if a ~= a then return b ~= b end\n"
"	if not rawequal(a, b) or math.type(a) ~= math.type(b) then return false end\n"
"	return a ~= 0 or math.type(a) ~= 'float' or 1 / a == 1 / b\n"
"end\n"
/* a description of the graph under t: its tables numbered in the order met, every field's key and value */
"local function describe(t)\n"
"	local list = reach(t)\n"
"	local id, out = {}, {}\n"
"	for i, x in ipairs(list) do id[x] = i end\n"
"	local function word(v)\n"
"		if type(v) == 'table' then return 'T' .. id[v] end\n"
"		if v ~= v then return 'nan' end\n"
"		if math.type(v) == 'float' and v == 0 then return 1 / v < 0 and '-0.0' or '0.0' end\n"
"		return math.type(v) == 'float' and string.format('%a', v) or tostring(v)\n"
"	end\n"
"	for i, x in ipairs(list) do\n"
"		local f = {}\n"
"		for k, v in next, x do f[#f + 1] = word(k) .. '=' .. word(v) end\n"
"		table.sort(f)\n"
"		out[#out + 1] = i .. (getmetatable(x) and 'm{' or '{') .. table.concat(f, ',') .. '}'\n"
"	end\n"
"	return table.concat(out)\n"
"end\n"
"local function check(root, d, map, before, own, round)\n"
"	local list, set = reach(root)\n"
"	assert(map[root] == d, 'the copy is the root\\'s image')\n"
"	local back, n = {}, 0\n"
"	for s, img in next, map do\n"
"		n = n + 1\n"
"		assert(set[s], 'the map holds a table the source does not reach')\n"
"		assert(type(img) == 'table' and not set[img], 'an image is a source table')\n"
"		assert(back[img] == nil, 'one image for two sources')\n"
"		back[img] = s\n"
"		assert(before[s] == nil or before[s] == img, 'a source that lasted changed its image')\n"
"	end\n"
"	assert(n == #list, 'the map misses a source table')\n"
"	for _, s in ipairs(list) do\n"
"		local img = map[s]\n"
"		assert(getmetatable(s) == getmetatable(img), 'metatable')\n"
"		local fields = 0\n"
"		for k, v in next, s do\n"
"			fields = fields + 1\n"
"			local dk = type(k) == 'table' and map[k] or k\n"
"			local dv = rawget(img, dk)\n"
"			if type(v) == 'table' then assert(dv == map[v], 'a table\\'s image') else assert(same_scalar(v, dv), 'a value') end\n"
"		end\n"
"		for _ in next, img do fields = fields - 1 end\n"
"		assert(fields == 0, 'an image has a field its source lacks')\n"
"	end\n"
"	for i, mark in ipairs(own) do\n"
"		assert(mark.mark == i and next(mark, 'mark') == nil and getmetatable(mark) == nil, 'a table of the copy\\'s user was written')\n"
"		assert(back[mark] == nil, 'a table of the copy\\'s user is an image')\n"
"	end\n"
"end\n"
"local root = fresh(3)\n"
"local prev, nxt, before = {}, {}, {}\n"
"local own = {}\n"
"local made = 0\n"
"for round = 1, ROUNDS do\n"
"	change(root)\n"
"	if rnd(40) == 1 or #reach(root) > 250 then root = fresh(3) end\n"
"	if rnd(25) == 1 then collectgarbage() elseif rnd(3) == 1 then collectgarbage('step', rnd(3) - 1) end\n"
"	local was = describe(root)\n"
"	local d, tables = copy(root, prev, nxt)\n"
"	assert(d, 'the copy failed')\n"
"	assert(describe(root) == was, 'the copy changed its source')\n"
"	if rnd(20) == 1 then collectgarbage() end\n"
"	check(root, d, nxt, before, own, round)\n"
"	local n = 0\n"
"	for _ in next, nxt do n = n + 1 end\n"
"	assert(n == tables, 'the count of tables')\n"
"	before = {}\n"
"	for s, img in next, nxt do before[s] = img end\n"
"	wipe(prev)\n"
"	assert(next(prev) == nil, 'a wiped map holds a field')\n"
"	prev, nxt = nxt, prev\n"
"	if #own > 200 then own = {} end\n"
"	change(d, own)\n"   /* the copy's user steps it: any of its fields may change, and tables of its own come in */
"	made = made + tables\n"
"end\n"
"return made\n";

static char const EDGES[] =
"local copy, wipe = ...\n"
/* deeper than the copy follows: it fails, and a copy of something else then works on the same maps once wiped */
"local deep = {}\n"
"local t = deep\n"
"for _ = 1, 150 do t.next = {}; t = t.next end\n"
"local prev, nxt = {}, {}\n"
"assert(copy(deep, prev, nxt) == nil, 'a copy 150 tables deep was made')\n"
"wipe(prev); wipe(nxt)\n"
"local flat = { 1, 2, { 3 }, x = { y = {} } }\n"
"local d = copy(flat, prev, nxt)\n"
"assert(d and d[3][1] == 3 and d.x.y and d.x ~= flat.x, 'a copy after a failed one')\n"
/* a source that holds one of its copy's tables: the copy fails or is whole, and the program lives */
"flat.leak = d.x\n"
"wipe(prev); prev, nxt = nxt, prev\n"
"local e = copy(flat, prev, nxt)\n"
"assert(e == nil or e.leak, 'a source holding its copy')\n"
/* not tables */
"assert(pcall(copy, 1, {}, {}) == false)\n"
"return true\n";

static int failures;

static void run(char const *const what, char const *const script, int const mode, int const rounds, int const seed)
{
	lua_State *const L = luaL_newstate();
	luaL_requiref(L, "_G", luaopen_base, 1);
	luaL_requiref(L, "table", luaopen_table, 1);
	luaL_requiref(L, "string", luaopen_string, 1);
	luaL_requiref(L, "math", luaopen_math, 1);
	lua_settop(L, 0);
	if (luaL_loadbuffer(L, script, strlen(script), what) != LUA_OK) {
		printf("FAIL: %s: %s\n", what, lua_tostring(L, -1));
		failures++;
		lua_close(L);
		return;
	}
	lua_pushcfunction(L, l_copy);
	lua_pushcfunction(L, l_wipe);
	lua_pushinteger(L, mode);
	lua_pushinteger(L, rounds);
	lua_pushinteger(L, seed);
	if (lua_pcall(L, 5, 1, 0) != LUA_OK) {
		printf("FAIL: %s, mode %d, seed %d: %s\n", what, mode, seed, lua_tostring(L, -1));
		failures++;
	}
	lua_close(L);
}

int main(int const argc, char **const argv)
{
	(void)argc;
	(void)argv;
	for (int mode = 1; mode <= 3; mode++) {
		/* the third mode collects without a pause: a round costs it thirty times the others' */
		for (int seed = 1; seed <= (mode == 3 ? 2 : 8); seed++) {
			run("graphs", SCRIPT, mode, mode == 3 ? 150 : 300, seed * 7919 + mode);
		}
	}
	run("edges", EDGES, 1, 0, 0);
	if (failures) {
		printf("%d FAILURES\n", failures);
		return 1;
	}
	printf("OK\n");
	return 0;
}
