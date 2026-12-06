/* script.c — see script.h. */
#include "script.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lauxlib.h"
#include "lua.h"
#include "lualib.h"

/* The Lua state's allocator: blocks up to POOL_MAX bytes from per-size free lists carved out of slabs, larger ones from
 * malloc. The scripts' per-frame tables (hundreds of small blocks a game frame) through the C library's malloc
 * cost locking and checks of about 8 % of a slow device's main thread (.claude/docs/engine/RESOURCES.md). A state
 * is used by one thread at a time, so the pool takes no lock. Freed blocks stay on their list (the heap's peak). */
enum {
	POOL_STEP = 16,
	POOL_MAX = 512,
	POOL_CLASSES = POOL_MAX / POOL_STEP,
	POOL_SLAB = 64 * 1024,
};

typedef struct pool_slab { struct pool_slab *next; } pool_slab;

typedef struct {
	void *free[POOL_CLASSES];   /* a free block holds the next one's address */
	pool_slab *slabs;
	char *cur;                  /* the current slab's unused part */
	size_t left;
} lua_pool;

static void *pool_take(lua_pool *const p, size_t const cls)
{
	void *b = p->free[cls];
	if (b) {
		memcpy(&p->free[cls], b, sizeof(void *)); return b;
	}
	size_t const sz = (cls + 1) * POOL_STEP;
	if (p->left < sz) {
		pool_slab *sl = malloc(POOL_SLAB);
		if (!sl) {
			return NULL;
		}
		sl->next = p->slabs;
		p->slabs = sl;
		p->cur = (char *)sl + POOL_STEP;   /* the link's 16 bytes, so the blocks keep their alignment */
		p->left = POOL_SLAB - POOL_STEP;
	}
	b = p->cur;
	p->cur += sz;
	p->left -= sz;
	return b;
}

static void pool_give(lua_pool *const p, void *const b, size_t const cls)
{
	memcpy(b, &p->free[cls], sizeof(void *));
	p->free[cls] = b;
}

static u64 g_alloc_bytes;   /* the bytes asked for, growth only (script_prof.h) */
u64 bust_script_alloc_bytes(void) { return g_alloc_bytes; }

static void *pool_alloc(void *const ud, void *const ptr, size_t osize, size_t const nsize)
{
	lua_pool *const p = (lua_pool *)ud;
	if (!ptr) {
		osize = 0;   /* osize is then the object's kind, not a size */
	}
	if (nsize > osize) {
		g_alloc_bytes += nsize - osize;
	}
	bool const small_old = ptr && osize <= POOL_MAX, small_new = nsize && nsize <= POOL_MAX;
	if (nsize == 0) {
		if (small_old) {
			pool_give(p, ptr, (osize - 1) / POOL_STEP);
		} else {
			free(ptr);
		}
		return NULL;
	}
	if (ptr && small_old && small_new && (osize - 1) / POOL_STEP == (nsize - 1) / POOL_STEP) {
		return ptr;
	}
	if (ptr && !small_old && !small_new) {
		return realloc(ptr, nsize);
	}
	void *const n = small_new ? pool_take(p, (nsize - 1) / POOL_STEP) : malloc(nsize);
	if (!n) {
		return NULL;
	}
	if (ptr) {
		memcpy(n, ptr, osize < nsize ? osize : nsize);
		if (small_old) {
			pool_give(p, ptr, (osize - 1) / POOL_STEP);
		} else {
			free(ptr);
		}
	}
	return n;
}

static int panic(lua_State *const L)
{
	char const *msg = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : "error object is not a string";
	bust_errorf("PANIC: unprotected error in call to Lua API (%s)\n", msg);
	return 0;
}

struct bust_script {
	lua_State *L;
	lua_pool pool;
	char error[1024];
};

static int traceback(lua_State *const L)
{
	char const *msg = lua_tostring(L, 1);
	if (!msg) {
		msg = luaL_tolstring(L, 1, NULL);
	}
	luaL_traceback(L, L, msg, 1);
	return 1;
}

static bool call(bust_script *const s, int const nargs, int const nresults)
{
	lua_State *const L = s->L;
	int const base = lua_gettop(L) - nargs;
	lua_pushcfunction(L, traceback);
	lua_insert(L, base);
	int const rc = lua_pcall(L, nargs, nresults, base);
	lua_remove(L, base);
	if (rc != LUA_OK) {
		snprintf(s->error, sizeof s->error, "%s", lua_tostring(L, -1) ? lua_tostring(L, -1) : "(error object)");
		bust_errorf("script: %s\n", s->error);
		lua_pop(L, 1);
		return false;
	}
	s->error[0] = 0;
	return true;
}

static void open_libs(lua_State *const L)
{
	static luaL_Reg const libs[] = {
		{ LUA_GNAME, luaopen_base }, { LUA_LOADLIBNAME, luaopen_package }, { LUA_COLIBNAME, luaopen_coroutine },
		{ LUA_TABLIBNAME, luaopen_table }, { LUA_STRLIBNAME, luaopen_string }, { LUA_MATHLIBNAME, luaopen_math },
		{ LUA_UTF8LIBNAME, luaopen_utf8 },
	};
	for (size_t i = 0; i < sizeof libs / sizeof libs[0]; i++) {
		luaL_requiref(L, libs[i].name, libs[i].func, 1);
		lua_pop(L, 1);
	}
	/* no file access from the base library */
	lua_pushnil(L); lua_setglobal(L, "dofile");
	lua_pushnil(L); lua_setglobal(L, "loadfile");
}

/* `require` finds Lua files under the roots only: no C searchers, no loadlib. */
static void restrict_package(lua_State *const L, char const *const *roots, int const root_count)
{
	luaL_Buffer b;
	lua_getglobal(L, LUA_LOADLIBNAME);
	luaL_buffinit(L, &b);
	bool first = true;
	for (int i = 0; i < root_count; i++) {
		if (!roots[i] || !roots[i][0]) {
			continue;
		}
		if (!first) {
			luaL_addchar(&b, ';');
		}
		first = false;
		luaL_addstring(&b, roots[i]); luaL_addstring(&b, "/?.lua;");
		luaL_addstring(&b, roots[i]); luaL_addstring(&b, "/?/init.lua");
	}
	luaL_pushresult(&b);
	lua_setfield(L, -2, "path");
	lua_pushstring(L, "");
	lua_setfield(L, -2, "cpath");
	lua_pushnil(L);
	lua_setfield(L, -2, "loadlib");
	lua_getfield(L, -1, "searchers");
	lua_pushnil(L); lua_rawseti(L, -2, 4);
	lua_pushnil(L); lua_rawseti(L, -2, 3);
	lua_pop(L, 2);
}

bust_script *bust_script_create(char const *const *roots, int const root_count)
{
	bust_script *const s = calloc(1, sizeof *s);
	if (!s) {
		return NULL;
	}
	s->L = lua_newstate(pool_alloc, &s->pool);
	if (!s->L) {
		free(s); return NULL;
	}
	lua_atpanic(s->L, panic);
	/* the generational collector: the scripts' garbage is a game frame's tables, which it frees young, without
	 * re-marking the long-lived state (the content, the instances) each cycle as the incremental one does */
	lua_gc(s->L, LUA_GCGEN, 0, 0);
	open_libs(s->L);
	restrict_package(s->L, roots, root_count > BUST_SCRIPT_MAX_ROOTS ? BUST_SCRIPT_MAX_ROOTS : root_count);
	return s;
}

void bust_script_destroy(bust_script *const s)
{
	if (!s) {
		return;
	}
	if (s->L) {
		lua_close(s->L);
	}
	pool_slab *sl = s->pool.slabs;
	while (sl) {
		pool_slab *const nx = sl->next;
		free(sl);
		sl = nx;
	}
	free(s);
}

bool bust_script_has_module(bust_script *const s, char const *const module)
{
	if (!s || !module) {
		return false;
	}
	lua_State *const L = s->L;
	int const top = lua_gettop(L);
	bool has = false;
	lua_getglobal(L, "package");
	if (lua_istable(L, -1)) {
		lua_getfield(L, -1, "loaded");
		if (lua_istable(L, -1)) {
			lua_getfield(L, -1, module); has = !lua_isnil(L, -1); lua_pop(L, 1);
		}
		lua_pop(L, 1);
		lua_getfield(L, -1, "searchpath");
		lua_getfield(L, -2, "path");
		if (!has && lua_isfunction(L, -2) && lua_isstring(L, -1)) {
			lua_pushstring(L, module);
			lua_insert(L, -2);
			if (lua_pcall(L, 2, 2, 0) == LUA_OK) {
				has = lua_isstring(L, -2);
			}
		}
	}
	lua_settop(L, top);
	return has;
}

bool bust_script_require(bust_script *const s, char const *const module)
{
	if (!s || !module) {
		return false;
	}
	lua_getglobal(s->L, "require");
	lua_pushstring(s->L, module);
	return call(s, 1, 1);
}

bool bust_script_run_string(bust_script *const s, char const *const source, char const *const name)
{
	if (!s || !source) {
		return false;
	}
	if (luaL_loadbuffer(s->L, source, strlen(source), name ? name : "=string") != LUA_OK) {
		snprintf(s->error, sizeof s->error, "%s", lua_tostring(s->L, -1));
		bust_errorf("script: %s\n", s->error);
		lua_pop(s->L, 1);
		return false;
	}
	return call(s, 0, 0);
}

char const *bust_script_error(bust_script const *const s) { return s ? s->error : ""; }
lua_State *bust_script_state(bust_script *const s) { return s ? s->L : NULL; }
