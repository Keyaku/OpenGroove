/* bdat_lua.c — see bdat_lua.h. */
#include "bdat_lua.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <lauxlib.h>
#include <lua.h>

typedef struct {
	bdat const *f;
	int line;
	char *err;
	size_t err_size;
} ctx;

static bool fail(ctx *c, char const *const msg, char const *const what)
{
	char m[200];
	snprintf(m, sizeof m, "%s: %.120s", msg, what);
	bdat_fail(c->f, c->line, c->err, c->err_size, m);
	return false;
}

static bool parse_int(char const *const s, size_t const n, s64 *const out)
{
	char tmp[32];
	if (!n || n >= sizeof tmp) {
		return false;
	}
	memcpy(tmp, s, n);
	tmp[n] = 0;
	bool const neg = tmp[0] == '-';
	char *end = NULL;
	unsigned long long v = strtoull(neg ? tmp + 1 : tmp, &end, 0);
	if (!end || *end || end == (neg ? tmp + 1 : tmp)) {
		return false;
	}
	*out = neg ? -(s64)v : (s64)v;
	return true;
}

static bool push_descriptor(lua_State *L, ctx *c, char const *s, size_t n);

/* One argument of a descriptor: a number, `-` (nil) or a descriptor. */
static bool push_arg(lua_State *L, ctx *c, char const *const s, size_t const n)
{
	s64 v;
	if (n == 1 && s[0] == '-') {
		lua_pushnil(L); return true;
	}
	if (n && s[0] == '@') {
		return push_descriptor(L, c, s, n);
	}
	if (parse_int(s, n, &v)) {
		lua_pushinteger(L, (lua_Integer)v); return true;
	}
	return fail(c, "a number, a descriptor or - is required", s);
}

/* @kind(args): the table disc_params.c resolves. */
static bool push_descriptor(lua_State *L, ctx *c, char const *const s, size_t const n)
{
	static char const *const DATA[] = { "u8", "s8", "u16", "s16", "u32", "s32" };
	static char const *const POS_DATA[] = { "at", "n", "group", "keep" };
	static char const *const POS_SEQ[] = { "first", "step", "n", "to" };
	static char const *const POS_AT[] = { "at" };
	size_t open = 1;
	while (open < n && s[open] != '(') {
		open++;
	}
	if (open >= n || s[n - 1] != ')') {
		return fail(c, "a descriptor is @kind(...)", s);
	}
	char kind[16];
	if (open - 1 >= sizeof kind) {
		return fail(c, "an unknown descriptor", s);
	}
	memcpy(kind, s + 1, open - 1);
	kind[open - 1] = 0;
	char const *const *pos = POS_AT;
	int npos = 1;
	char const *disc = kind;
	bool node = false;
	if (!strcmp(kind, "node")) {
		disc = "imm"; node = true;
	} else if (!strcmp(kind, "seq")) {
		pos = POS_SEQ; npos = 4;
	} else if (strcmp(kind, "imm") && strcmp(kind, "shamt")) {
		bool data = false;
		for (size_t k = 0; k < sizeof DATA / sizeof DATA[0]; k++) {
			data |= !strcmp(kind, DATA[k]);
		}
		if (!data) {
			return fail(c, "an unknown descriptor", s);
		}
		pos = POS_DATA;
		npos = 4;
	}
	lua_newtable(L);
	lua_pushstring(L, disc);
	lua_setfield(L, -2, "disc");
	if (node) {
		lua_pushinteger(L, 8); lua_setfield(L, -2, "shr");
	}
	/* the arguments, split at the commas outside nested parentheses */
	int argi = 0;
	size_t a = open + 1;
	size_t const end = n - 1;
	while (a < end) {
		size_t b = a;
		int depth = 0;
		while (b < end && (depth || s[b] != ',')) {
			depth += s[b] == '(' ? 1 : s[b] == ')' ? -1 : 0; b++;
		}
		char const *const arg = s + a;
		size_t an = b - a;
		char const *const eq = memchr(arg, '=', an);
		if (eq && arg[0] != '@') {
			char key[16];
			size_t const kn = (size_t)(eq - arg);
			if (!kn || kn >= sizeof key) {
				lua_pop(L, 1); return fail(c, "a bad named argument", s);
			}
			memcpy(key, arg, kn);
			key[kn] = 0;
			if (!push_arg(L, c, eq + 1, an - kn - 1)) {
				lua_pop(L, 1); return false;
			}
			lua_setfield(L, -2, key);
		} else if (an && ((arg[0] >= 'a' && arg[0] <= 'z') || (arg[0] >= 'A' && arg[0] <= 'Z'))) {
			char key[16];   /* a flag: neg, wide */
			if (an >= sizeof key) {
				lua_pop(L, 1); return fail(c, "a bad flag", s);
			}
			memcpy(key, arg, an);
			key[an] = 0;
			lua_pushboolean(L, 1);
			lua_setfield(L, -2, key);
		} else {
			if (argi >= npos) {
				lua_pop(L, 1); return fail(c, "too many arguments", s);
			}
			if (!push_arg(L, c, arg, an)) {
				lua_pop(L, 1); return false;
			}
			lua_setfield(L, -2, pos[argi++]);
		}
		a = b + 1;
	}
	if (argi < 1) {
		lua_pop(L, 1); return fail(c, "an address is required", s);
	}
	return true;
}

static bool push_value(lua_State *L, ctx *c, int kind, s64 num, char const *text)
{
	if (kind == BDAT_WORD && text[0] == '@') {
		return push_descriptor(L, c, text, strlen(text));
	}
	if (kind == BDAT_INT) {
		lua_pushinteger(L, (lua_Integer)num);
	} else if (kind == BDAT_WORD && !strcmp(text, "true")) {
		lua_pushboolean(L, 1);
	} else if (kind == BDAT_WORD && !strcmp(text, "false")) {
		lua_pushboolean(L, 0);
	} else {
		lua_pushstring(L, text);
	}
	return true;
}

/* Key line i's values: one as itself, several as a list. */
static bool push_line(lua_State *L, ctx *c, int sec, int i)
{
	int const n = bdat_key_count(c->f, sec, i);
	char text[256];
	s64 num;
	if (n < 1) {
		return fail(c, "a value is required", "");
	}
	if (n == 1) {
		int const kind = bdat_key_value(c->f, sec, i, 0, &num, text, sizeof text);
		return push_value(L, c, kind, num, text);
	}
	lua_createtable(L, n, 0);
	for (int j = 0; j < n; j++) {
		int const kind = bdat_key_value(c->f, sec, i, j, &num, text, sizeof text);
		if (!push_value(L, c, kind, num, text)) {
			lua_pop(L, 1); return false;
		}
		lua_rawseti(L, -2, j + 1);
	}
	return true;
}

bool bdat_set_section(lua_State *L, int idx, bdat const *const f, int sec, char *const err, size_t const err_size)
{
	ctx c = { f, 0, err, err_size };
	idx = lua_absindex(L, idx);
	int const top = lua_gettop(L);
	for (int i = 0; i < bdat_keys(f, sec); i++) {
		char key[96];
		bdat_key_name(f, sec, i, key, sizeof key);
		c.line = bdat_item_line(f, sec, i);
		size_t const kn = strlen(key);
		bool const append = kn > 2 && !strcmp(key + kn - 2, "[]");
		if (append) {
			key[kn - 2] = 0;
		}
		/* a.b.c: the tables a and a.b, made when absent */
		lua_pushvalue(L, idx);
		char const *part = key;
		char *dot;
		while ((dot = strchr(part, '.'))) {
			*dot = 0;
			if (!*part) {
				lua_settop(L, top); return fail(&c, "an empty key part", key);
			}
			if (lua_getfield(L, -1, part) != LUA_TTABLE) {
				lua_pop(L, 1);
				lua_newtable(L);
				lua_pushvalue(L, -1);
				lua_setfield(L, -3, part);
			}
			lua_remove(L, -2);
			part = dot + 1;
		}
		if (!*part) {
			lua_settop(L, top); return fail(&c, "an empty key part", key);
		}
		if (append) {
			if (lua_getfield(L, -1, part) != LUA_TTABLE) {
				lua_pop(L, 1);
				lua_newtable(L);
				lua_pushvalue(L, -1);
				lua_setfield(L, -3, part);
			}
			if (!push_line(L, &c, sec, i)) {
				lua_settop(L, top); return false;
			}
			lua_rawseti(L, -2, luaL_len(L, -2) + 1);
		} else {
			if (!push_line(L, &c, sec, i)) {
				lua_settop(L, top); return false;
			}
			lua_setfield(L, -2, part);
		}
		lua_settop(L, top);
	}
	return true;
}

bool bdat_push_section(lua_State *L, bdat const *const f, int const sec, char *const err, size_t const err_size)
{
	int const cols = bdat_columns(f, sec);
	if (!cols) {
		lua_newtable(L);
		if (!bdat_set_section(L, -1, f, sec, err, err_size)) {
			lua_pop(L, 1); return false;
		}
		return true;
	}
	ctx c = { f, 0, err, err_size };
	int const rows = bdat_rows(f, sec);
	lua_createtable(L, rows, 0);
	for (int r = 0; r < rows; r++) {
		c.line = bdat_row_line(f, sec, r);
		lua_createtable(L, 0, cols);
		for (int k = 0; k < cols; k++) {
			char name[64], text[256];
			s64 num;
			int kind = bdat_row_value(f, sec, r, k, &num, text, sizeof text);
			if (!push_value(L, &c, kind, num, text)) {
				lua_pop(L, 2); return false;
			}
			bdat_column_name(f, sec, k, name, sizeof name);
			lua_setfield(L, -2, name);
		}
		lua_rawseti(L, -2, r + 1);
	}
	return true;
}
