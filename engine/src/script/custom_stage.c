/* custom_stage.c — see custom_stage.h. */
#include "custom_stage.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lauxlib.h"
#include "lua.h"

#include "content.h"
#include "mod_files.h"
#include "script.h"

#define REGISTRY_KEY "bust.custom_stages"

static bool push_defs(lua_State *L);

/* The definitions' table in the runtime's registry (loaded once), and their directory. */
static char g_dir[1024];

void bust_custom_stage_push_defs(lua_State *const L) { push_defs(L); }

char const *bust_custom_stage_defs_dir(void) { return g_dir[0] ? g_dir : "."; }

/* The engine's own stage packages, always defined (a definitions file's entry of the same code replaces one): the debug
 * stage, the fallback a round takes when its stage is missing or does not load (.claude/docs/engine/STAGES.md). */
static struct { char const *code, *file; } const BUILTIN[] = { { BUST_DEBUG_STAGE, "stages/debug/stage.lua" } };

/* path's directory into dir */
static void dir_of(char const *const path, char *const dir, size_t n)
{
	snprintf(dir, n, "%.1023s", path);
	char *const slash = strrchr(dir, '/');
	if (slash) {
		*slash = 0;
	} else {
		snprintf(dir, n, ".");
	}
}

/* Runs a definitions file; its table (or a new empty one) left on the stack. */
static void load_defs_file(lua_State *const L, char const *const path)
{
	FILE *const f = fopen(path, "r");
	if (!f) {
		lua_newtable(L); return;
	}
	fclose(f);
	if (luaL_loadfilex(L, path, "t") != LUA_OK || lua_pcall(L, 0, 1, 0) != LUA_OK) {
		bust_errorf("custom stages: %s: %s\n", path, lua_tostring(L, -1));
		lua_pop(L, 1);
		lua_newtable(L);
	} else if (!lua_istable(L, -1)) {
		lua_pop(L, 1); lua_newtable(L);
	}
}

static bool push_defs(lua_State *const L)
{
	lua_getfield(L, LUA_REGISTRYINDEX, REGISTRY_KEY);
	if (lua_istable(L, -1)) {
		return true;
	}
	lua_pop(L, 1);
	char const *const env = getenv("BUST_CUSTOM_STAGES");
	/* the definitions files: $BUST_CUSTOM_STAGES alone, else every enabled mod's custom_stages.lua (the winning mod first)
	 * and the engine's; a code defined by several is the first one's */
	char paths[BUST_MODS_MAX + 1][1024];
	int count = 0;
	if (env && *env) {
		snprintf(paths[count++], sizeof paths[0], "%s", env);
	} else {
		for (int m = 0; m < bust_modfiles_count(); m++) {
			if (count >= BUST_MODS_MAX) {
				break;
			}
			snprintf(paths[count], sizeof paths[0], "%s/custom_stages.lua", bust_modfiles_dir(m));
			FILE *const f = fopen(paths[count], "r");
			if (f) {
				fclose(f); count++;
			}
		}
		snprintf(paths[count++], sizeof paths[0], "%s/custom_stages.lua", bust_content_engine_scripts());
	}
	dir_of(paths[0], g_dir, sizeof g_dir);
	lua_newtable(L);
	int const defs = lua_gettop(L);
	for (int k = 0; k < count; k++) {
		char dir[1024];
		dir_of(paths[k], dir, sizeof dir);
		load_defs_file(L, paths[k]);
		int const file = lua_gettop(L);
		lua_pushnil(L);
		while (lua_next(L, file)) {   /* key, value */
			lua_pushvalue(L, -2);
			if (lua_rawget(L, defs) == LUA_TNIL) {
				/* each entry keeps its directory: its paths are relative to its own file */
				if (lua_istable(L, -2) && lua_getfield(L, -2, "_dir") != LUA_TSTRING) {
					lua_pushstring(L, dir); lua_setfield(L, -4, "_dir"); lua_pop(L, 1);
				} else if (lua_istable(L, -2)) {
					lua_pop(L, 1);
				}
				lua_pushvalue(L, -3);   /* key */
				lua_pushvalue(L, -3);   /* value */
				lua_rawset(L, defs);
			}
			lua_pop(L, 2);   /* the lookup and the value; the key stays for the next */
		}
		lua_settop(L, defs);
	}
	for (size_t k = 0; k < sizeof BUILTIN / sizeof BUILTIN[0]; k++) {
		if (lua_getfield(L, defs, BUILTIN[k].code) != LUA_TNIL) {
			lua_pop(L, 1); continue;
		}
		lua_pop(L, 1);
		char bp[1024], bd[1024];
		bust_engine_file(BUILTIN[k].file, bp, sizeof bp);   /* a mod may restyle the engine's own */
		dir_of(bp, bd, sizeof bd);
		load_defs_file(L, bp);
		lua_pushnil(L);
		if (!lua_next(L, -2)) {
			lua_pop(L, 1); bust_errorf("custom stages: %s: no definition\n", bp); continue;
		}
		lua_pop(L, 2);
		lua_pushstring(L, bd);
		lua_setfield(L, -2, "_dir");
		lua_pushboolean(L, 1);
		lua_setfield(L, -2, "_builtin");
		lua_setfield(L, defs, BUILTIN[k].code);
	}
	lua_pushvalue(L, -1);
	lua_setfield(L, LUA_REGISTRYINDEX, REGISTRY_KEY);
	return true;
}

char const *bust_custom_stage_dir(char const *const code)
{
	bust_script *const sc = bust_content_runtime();
	return bust_custom_stage_dir_in(sc ? bust_script_state(sc) : NULL, code);
}

char const *bust_custom_stage_dir_in(lua_State *const L, char const *const code)
{
	static char dir[1024];
	snprintf(dir, sizeof dir, "%s", bust_custom_stage_defs_dir());
	if (!L || !code) {
		return dir;
	}
	int const top = lua_gettop(L);
	push_defs(L);
	if (lua_getfield(L, -1, code) == LUA_TTABLE && lua_getfield(L, -1, "_dir") == LUA_TSTRING) {
		snprintf(dir, sizeof dir, "%s", lua_tostring(L, -1));
	}
	lua_settop(L, top);
	return dir;
}

bool bust_custom_stage_get(char const *const code, bust_custom_stage *out)
{
	bust_script *const sc = bust_content_runtime();
	lua_State *const L = sc ? bust_script_state(sc) : NULL;
	if (!L || !code) {
		return false;
	}
	int const top = lua_gettop(L);
	push_defs(L);
	lua_getfield(L, -1, code);
	bool ok = false;
	if (lua_istable(L, -1)) {
		memset(out, 0, sizeof *out);
		char edir[1024];
		snprintf(edir, sizeof edir, "%s", g_dir);
		if (lua_getfield(L, -1, "_dir") == LUA_TSTRING) {
			snprintf(edir, sizeof edir, "%s", lua_tostring(L, -1));
		}
		lua_pop(L, 1);
		snprintf(out->dir, sizeof out->dir, "%s", edir);
		lua_getfield(L, -1, "base");
		out->own = !lua_isstring(L, -1);   /* no disc base: a stage of its own */
		lua_pop(L, 1);
		lua_getfield(L, -1, "geometry");
		out->geometry = lua_isfunction(L, -1);
		lua_pop(L, 1);
		lua_getfield(L, -1, "_builtin");
		out->builtin = lua_toboolean(L, -1);
		lua_pop(L, 1);
		lua_getfield(L, -1, "animation");
		if (lua_isstring(L, -1)) {
			snprintf(out->animation, sizeof out->animation, "%s", lua_tostring(L, -1));
		}
		lua_pop(L, 1);
		lua_getfield(L, -1, "mesh");
		char const *const mesh = lua_tostring(L, -1);
		if (mesh && *mesh) {
			if (mesh[0] == '/') {
				snprintf(out->mesh, sizeof out->mesh, "%s", mesh);
			} else {
				snprintf(out->mesh, sizeof out->mesh, "%.500s/%.500s", edir, mesh);
			}
			snprintf(out->dir, sizeof out->dir, "%s", out->mesh);
			char *const slash = strrchr(out->dir, '/');
			if (slash) {
				*slash = 0;
			}
		}
		lua_pop(L, 1);
		lua_getfield(L, -1, "music");
		char const *const music = lua_tostring(L, -1);
		if (music && *music) {
			if (music[0] == '/' || music[0] == '@') {
				snprintf(out->music, sizeof out->music, "%s", music);   /* "@chart": app/chart_song.h */
			} else {
				snprintf(out->music, sizeof out->music, "%.500s/%.500s", edir, music);
			}
		}
		lua_pop(L, 1);
		lua_getfield(L, -1, "select_image");
		char const *const sel = lua_tostring(L, -1);
		if (sel && *sel) {
			if (sel[0] == '/') {
				snprintf(out->select_image, sizeof out->select_image, "%s", sel);
			} else {
				snprintf(out->select_image, sizeof out->select_image, "%.500s/%.500s", edir, sel);
			}
		}
		lua_pop(L, 1);
		ok = true;
		lua_getfield(L, -1, "unit");
		out->unit = lua_isnumber(L, -1) ? (f32)lua_tonumber(L, -1) : 1000.0f;
		lua_pop(L, 1);
		lua_getfield(L, -1, "behaviours");
		out->behaviours = lua_istable(L, -1);
		lua_pop(L, 1);
	}
	lua_settop(L, top);
	return ok;
}

void bust_custom_stage_push_behaviours(lua_State *const L, char const *const code)
{
	int const top = lua_gettop(L);
	push_defs(L);
	lua_getfield(L, -1, code);
	if (lua_istable(L, -1)) {
		lua_getfield(L, -1, "behaviours");
	} else {
		lua_pushnil(L);
	}
	lua_replace(L, top + 1);
	lua_settop(L, top + 1);
}

u8 *bust_custom_stage_camera(char const *const code, size_t *const size)
{
	bust_script *const sc = bust_content_runtime();
	lua_State *const L = sc ? bust_script_state(sc) : NULL;
	if (!L || !code) {
		return NULL;
	}
	int const top = lua_gettop(L);
	push_defs(L);
	lua_getfield(L, -1, code);
	u8 *out = NULL;
	size_t n = 0, cap = 0;
	if (lua_istable(L, -1)) {
		lua_getfield(L, -1, "camera");
	} else {
		lua_pushnil(L);
	}
	int const cam = lua_gettop(L);
	for (lua_Integer s = 1; lua_istable(L, cam) && s <= luaL_len(L, cam) && s <= 24; s++) {
		lua_rawgeti(L, cam, s);
		int const sec = lua_gettop(L);
		lua_getfield(L, sec, "records");
		int const recs = lua_gettop(L);
		int const count = lua_istable(L, recs) ? (int)luaL_len(L, recs) : 0;
		bool roll = false;
		for (int i = 1; i <= count; i++) {
			lua_rawgeti(L, recs, i);
			if (lua_istable(L, -1) && luaL_len(L, -1) >= 7) {
				roll = true;
			}
			lua_pop(L, 1);
		}
		int const stride = roll ? 14 : 12, padded = roll && (count & 1) ? count + 1 : count;   /* sections stay 4-aligned */
		if (count > 0 && count <= 512) {
			size_t const need = n + 8 + (size_t)padded * (size_t)stride + 4;
			if (need > cap) {
				cap = need * 2; u8 *const nb = bust_realloc(out, cap);
				if (!nb) {
					bust_free(out); out = NULL; break;
				}
				out = nb;
			}
			wr32(out + n, (u32)(4 + padded * stride));
			wr16(out + n + 4, (u16)padded);
			wr16(out + n + 6, (u16)(0x4000 | (roll ? 0x8000 : 0)));
			n += 8;
			for (int i = 1; i <= padded; i++) {
				lua_rawgeti(L, recs, i <= count ? i : count);
				for (int k = 1; k <= stride / 2; k++) {
					lua_rawgeti(L, -1, k);
					wr16(out + n, (u16)(s16)lua_tointeger(L, -1));
					lua_pop(L, 1);
					n += 2;
				}
				lua_pop(L, 1);
			}
		}
		lua_settop(L, sec - 1);
	}
	if (out && n) {
		wr32(out + n, 0); n += 4; *size = n;
	} else {
		bust_free(out); out = NULL;
	}
	lua_settop(L, top);
	return out;
}

int bust_custom_stage_images(char const *const code, char paths[][1024], int const max)
{
	bust_script *const sc = bust_content_runtime();
	lua_State *const L = sc ? bust_script_state(sc) : NULL;
	if (!L || !code) {
		return 0;
	}
	int top = lua_gettop(L), n = 0;
	char dir[1024];
	snprintf(dir, sizeof dir, "%s", bust_custom_stage_dir(code));
	push_defs(L);
	if (lua_getfield(L, -1, code) == LUA_TTABLE && lua_getfield(L, -1, "images") == LUA_TTABLE) {
		int const t = lua_gettop(L);
		for (lua_Integer i = 1; i <= luaL_len(L, t); i++) {
			if (n >= max) {
				break;
			}
			lua_rawgeti(L, t, i);
			char const *const f = lua_tostring(L, -1);
			if (f && *f) {
				if (f[0] == '/') {
					snprintf(paths[n], 1024, "%s", f);
				} else {
					snprintf(paths[n], 1024, "%.500s/%.500s", dir, f);
				}
				n++;
			}
			lua_pop(L, 1);
		}
	}
	lua_settop(L, top);
	return n;
}

int bust_custom_stage_sounds(char const *const code, u16 *const cues, char paths[][1024], int *const volumes, int const max)
{
	bust_script *const sc = bust_content_runtime();
	lua_State *const L = sc ? bust_script_state(sc) : NULL;
	if (!L || !code) {
		return 0;
	}
	int top = lua_gettop(L), n = 0;
	char dir[1024];
	snprintf(dir, sizeof dir, "%s", bust_custom_stage_dir(code));
	push_defs(L);
	if (lua_getfield(L, -1, code) == LUA_TTABLE && lua_getfield(L, -1, "sounds") == LUA_TTABLE) {
		int const t = lua_gettop(L);
		for (lua_Integer i = 1; i <= luaL_len(L, t); i++) {
			if (n >= max) {
				break;
			}
			if (lua_rawgeti(L, t, i) == LUA_TTABLE) {
				lua_getfield(L, -1, "cue");
				lua_getfield(L, -2, "file");
				lua_getfield(L, -3, "volume");
				lua_Integer const cue = lua_tointeger(L, -3);
				char const *const f = lua_tostring(L, -2);
				int const vol = lua_isnumber(L, -1) ? (int)lua_tointeger(L, -1) : 100;
				if (f && *f && cue > 0 && cue <= 0xffff) {
					cues[n] = (u16)cue;
					volumes[n] = vol < 0 ? 0 : vol > 127 ? 127 : vol;
					if (f[0] == '/') {
						snprintf(paths[n], 1024, "%s", f);
					} else {
						snprintf(paths[n], 1024, "%.500s/%.500s", dir, f);
					}
					n++;
				} else {
					bust_errorf("stage %s: sounds[%d] needs a cue and a file\n", code, (int)i);
				}
				lua_pop(L, 3);
			}
			lua_pop(L, 1);
		}
	}
	lua_settop(L, top);
	return n;
}
