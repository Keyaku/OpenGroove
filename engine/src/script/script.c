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
 * is used by one thread at a time, so the pool takes no lock. Freed blocks stay on their list (the heap's peak) until
 * bust_script_trim, which gives back the slabs that hold free blocks alone. */
enum {
	POOL_STEP = 16,
	POOL_MAX = 512,
	POOL_CLASSES = POOL_MAX / POOL_STEP,
	POOL_SLAB = 16 * 1024,   /* small, so a round's blocks leave few slabs held by one that stays */
};

/* A slab's head, in the POOL_STEP bytes before its blocks. */
typedef struct pool_slab {
	struct pool_slab *next;
	u32 carved;   /* the bytes of it made into blocks */
} pool_slab;

typedef struct {
	void *free[POOL_CLASSES];   /* a free block holds the next one's address */
	pool_slab *slabs;
	char *cur;                  /* the unused part of the slab last made (`slabs`) */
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
		sl->carved = 0;
		p->slabs = sl;
		p->cur = (char *)sl + POOL_STEP;   /* the link's 16 bytes, so the blocks keep their alignment */
		p->left = POOL_SLAB - POOL_STEP;
	}
	b = p->cur;
	p->cur += sz;
	p->left -= sz;
	p->slabs->carved += (u32)sz;
	return b;
}

/* The slabs by address, for the slab of a block. */
static int slab_by_address(void const *const a, void const *const b)
{
	pool_slab const *const x = *(pool_slab *const *)a, *const y = *(pool_slab *const *)b;
	return x < y ? -1 : x > y;
}

static int slab_of(pool_slab *const *const slab, int const count, void const *const block)
{
	int lo = 0, hi = count - 1;
	while (lo < hi) {
		int const mid = lo + (hi - lo + 1) / 2;
		if ((void const *)slab[mid] <= block) {
			lo = mid;
		} else {
			hi = mid - 1;
		}
	}
	return lo;
}

/* The slabs whose every block is free go back to the heap, their blocks out of the lists first. The count of them. */
static int pool_trim(lua_pool *const p)
{
	u32 const DEAD = UINT32_MAX;   /* in free_bytes: the slab goes */
	int count = 0;
	for (pool_slab const *sl = p->slabs; sl; sl = sl->next) {
		count++;
	}
	pool_slab **const slab = count ? malloc((size_t)count * sizeof *slab) : NULL;
	u32 *const free_bytes = count ? calloc((size_t)count, sizeof *free_bytes) : NULL;
	int gone = 0;
	if (slab && free_bytes) {
		int n = 0;
		for (pool_slab *sl = p->slabs; sl; sl = sl->next) {
			slab[n++] = sl;
		}
		qsort(slab, (size_t)count, sizeof *slab, slab_by_address);
		for (size_t c = 0; c < POOL_CLASSES; c++) {
			void *b = p->free[c];
			while (b) {
				free_bytes[slab_of(slab, count, b)] += (u32)((c + 1) * POOL_STEP);
				memcpy(&b, b, sizeof b);
			}
		}
		for (int i = 0; i < count; i++) {
			if (slab[i]->carved && free_bytes[i] == slab[i]->carved) {
				free_bytes[i] = DEAD;
				gone++;
			}
		}
		for (size_t c = 0; gone && c < POOL_CLASSES; c++) {
			void **link = &p->free[c];
			while (*link) {
				void *const b = *link;
				if (free_bytes[slab_of(slab, count, b)] == DEAD) {
					memcpy(link, b, sizeof b);   /* out of the list */
				} else {
					link = b;
				}
			}
		}
		pool_slab **from = &p->slabs;
		while (gone && *from) {
			pool_slab *const sl = *from;
			if (free_bytes[slab_of(slab, count, sl)] != DEAD) {
				from = &sl->next;
				continue;
			}
			if (sl == p->slabs) {   /* the one being carved: its unused part goes with it */
				p->cur = NULL;
				p->left = 0;
			}
			*from = sl->next;
			free(sl);
		}
	}
	free(slab);
	free(free_bytes);
	return gone;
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

int bust_script_trim(bust_script *const s)
{
	return s ? pool_trim(&s->pool) : 0;
}

size_t bust_script_pool_bytes(bust_script const *const s)
{
	size_t n = 0;
	for (pool_slab const *sl = s ? s->pool.slabs : NULL; sl; sl = sl->next) {
		n += POOL_SLAB;
	}
	return n;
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
