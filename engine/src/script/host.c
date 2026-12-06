/* host.c — see host.h. */
#include "host.h"

#include <string.h>

#include "lauxlib.h"
#include "lua.h"

#include "../app/battle_setup.h"
#include "../game/chart.h"
#include "../game/roster.h"
#include "content.h"
#include "script.h"
#include "script_prof.h"

static char const INSTANCES[] = "bust_host_instances";   /* registry: lightuserdata(key) -> { module, self, name } */
static char const *const CTX[BUST_HOST_KINDS] = { "bust_host_ctx_stage", "bust_host_ctx_effect" };   /* registry: each kind's ctx */

static char g_stage_slot[BUST_HOST_STAGE_SLOTS];   /* a stage instance's key is its slot's address */
static bust_battle_setup *g_s;
static bust_battle_state *g_b;

void const *bust_host_stage_key(int const slot) { return slot >= 0 && slot < BUST_HOST_STAGE_SLOTS ? &g_stage_slot[slot] : NULL; }

void bust_host_round(bust_battle_setup *const s, bust_battle_state *const b)
{
	g_s = s;
	g_b = b;
}

void bust_host_round_end(bust_battle_setup const *const s)
{
	if (g_s != s) {
		return;
	}
	g_s = NULL;
	g_b = NULL;
}

lua_State *bust_host_state(void)
{
	bust_script *const s = bust_content_runtime();
	return s ? bust_script_state(s) : NULL;
}

/* The registry's instance table on the stack's top, made when missing. */
static void push_instances(lua_State *const L)
{
	if (lua_getfield(L, LUA_REGISTRYINDEX, INSTANCES) == LUA_TTABLE) {
		return;
	}
	lua_pop(L, 1);
	lua_newtable(L);
	lua_pushvalue(L, -1);
	lua_setfield(L, LUA_REGISTRYINDEX, INSTANCES);
}

bool bust_host_push_entry(lua_State *const L, void const *const key)
{
	if (!key) {
		return false;
	}
	push_instances(L);
	lua_rawgetp(L, -1, key);
	lua_remove(L, -2);
	if (lua_istable(L, -1)) {
		return true;
	}
	lua_pop(L, 1);
	return false;
}

bool bust_host_has(void const *const key, char const *const fn)
{
	lua_State *const L = bust_host_state();
	if (!L || !bust_host_push_entry(L, key)) {
		return false;
	}
	lua_rawgeti(L, -1, 1);
	lua_getfield(L, -1, fn);
	bool const has = lua_isfunction(L, -1);
	lua_pop(L, 3);
	return has;
}

void bust_host_set_i(lua_State *const L, char const *k, s64 const v) { lua_pushinteger(L, (lua_Integer)v); lua_setfield(L, -2, k); }

void bust_host_sub(lua_State *const L, char const *k, int const n)
{
	if (lua_getfield(L, -1, k) == LUA_TTABLE) {
		return;
	}
	lua_pop(L, 1);
	lua_createtable(L, n, 0);
	lua_pushvalue(L, -1);
	lua_setfield(L, -3, k);
}

/* The round's fields of a ctx (on the stack's top), from the bound round (zero or nil outside one). */
static void round_fields(lua_State *const L, int tier)
{
	bust_battle_setup const *const s = g_s;
	bust_battle_state const *const b = g_b;
	if (tier < 0) {
		tier = s && s->scene ? s->scene->tier : 0;   /* a caller without its own: the scene's */
	}
	bust_host_set_i(L, "tier", tier);
	bust_host_set_i(L, "tick", b ? b->clock.tick : 0);
	bust_host_set_i(L, "gate", b ? b->ctx.gate : 0);
	bust_host_set_i(L, "beat", b ? b->ctx.beat_counter : 0);   /* the song's beat count (0x80068498) */
	bust_host_set_i(L, "dt", 2);   /* a game frame's ticks */
	bust_host_set_i(L, "turn", b ? (int)((b->ctx.gate >> 2) & 3) : 0);   /* the chart's turn (the gate's bits 2-3): 0 free, 1 / 2 a player's */
	{   /* the chart's section (.claude/docs/engine/CHARTS.md): its place in bust.stage.chart().sections, its name, the beat within it */
		int const sec = b ? bust_chart_stream_section(&b->stream, b->chart) : 0;
		bust_host_set_i(L, "section", sec + 1);
		lua_pushstring(L, b ? bust_chart_section_name(b->chart, sec) : ""); lua_setfield(L, -2, "section_name");
		bust_host_set_i(L, "section_beat", b ? bust_chart_stream_section_beat(&b->stream, b->chart) : 0);
	}
	if (b) {   /* the scores (0x80068798) */
		bust_host_sub(L, "scores", 2);
		for (int i = 0; i < 2; i++) {
			lua_pushinteger(L, b->ctx.score[i]); lua_rawseti(L, -2, i + 1);
		}
		lua_pop(L, 1);
		lua_pushinteger(L, b->human); lua_setfield(L, -2, "human");
	}
	if (s) {   /* the camera as the director or the stage's path placed it (before a script's) */
		bust_host_sub(L, "camera", 7);
		bust_camera_placement const *const pc = &s->placement;
		f32 const cv[7] = { pc->eye.x, pc->eye.y, pc->eye.z, pc->target.x, pc->target.y, pc->target.z, pc->roll };
		for (int i = 0; i < 7; i++) {
			lua_pushnumber(L, cv[i]); lua_rawseti(L, -2, i + 1);
		}
		lua_pop(L, 1);
	}
	lua_pushboolean(L, b && b->practice); lua_setfield(L, -2, "practice");
	lua_pushboolean(L, b && bust_stage_world_div(b->stage) > 1); lua_setfield(L, -2, "small");
	if (s) {   /* the dancers' positions as the scene placed them */
		bust_host_sub(L, "dancers", 2);
		for (int i = 0; i < 2; i++) {
			if (lua_rawgeti(L, -1, i + 1) != LUA_TTABLE) {
				lua_pop(L, 1);
				lua_createtable(L, 3, 0);
				lua_pushvalue(L, -1);
				lua_rawseti(L, -3, i + 1);
			}
			vec3 const *const v = &s->scene->dancer_pos[i];
			lua_pushinteger(L, (s32)v->x); lua_rawseti(L, -2, 1);
			lua_pushinteger(L, (s32)v->y); lua_rawseti(L, -2, 2);
			lua_pushinteger(L, (s32)v->z); lua_rawseti(L, -2, 3);
			lua_pop(L, 1);
		}
		lua_pop(L, 1);
		bust_host_sub(L, "codes", 2);   /* the dancers' codes and costumes ("A", "B") */
		for (int i = 0; i < 2; i++) {
			int const id = s->dancer_id[i];
			lua_pushstring(L, id >= 0 && id < BUST_ROSTER_MAX ? bust_roster_codes[id] : "");
			lua_rawseti(L, -2, i + 1);
		}
		lua_pop(L, 1);
		bust_host_sub(L, "costumes", 2);
		for (int i = 0; i < 2; i++) {
			lua_pushstring(L, s->costume[i] ? "B" : "A"); lua_rawseti(L, -2, i + 1);
		}
		lua_pop(L, 1);
	} else {
		lua_pushnil(L); lua_setfield(L, -2, "dancers");
		lua_pushnil(L); lua_setfield(L, -2, "codes");
		lua_pushnil(L); lua_setfield(L, -2, "costumes");
	}
	if (b) {   /* the dancers' ids, the absent one -1 (practice: 0x80097a84/85 = 0xff) */
		bust_host_sub(L, "ids", 2);
		for (int i = 0; i < 2; i++) {
			lua_pushinteger(L, b->practice && i == 1 - b->human ? -1 : b->ctx.moveset[i]); lua_rawseti(L, -2, i + 1);
		}
		lua_pop(L, 1);
	} else {
		lua_pushnil(L); lua_setfield(L, -2, "ids");
	}
}

void bust_host_push_ctx(lua_State *const L, bust_host_how const *const how)
{
	int const kind = how && how->kind >= 0 && how->kind < BUST_HOST_KINDS ? how->kind : BUST_HOST_STAGE;
	if (lua_getfield(L, LUA_REGISTRYINDEX, CTX[kind]) != LUA_TTABLE) {
		lua_pop(L, 1);
		lua_createtable(L, 0, 24);
		lua_pushvalue(L, -1);
		lua_setfield(L, LUA_REGISTRYINDEX, CTX[kind]);
	}
	round_fields(L, how ? how->tier : 0);
	if (how && how->fields) {
		how->fields(L, how->user);
	}
}

bool bust_host_call(void const *const key, char const *const fn, int const nargs, int const nres, bust_host_how const *const how)
{
	lua_State *const L = bust_host_state();
	if (!L) {
		return false;
	}
	int const base = lua_gettop(L) - nargs;
	if (!bust_host_push_entry(L, key)) {
		lua_settop(L, base); return false;
	}
	int const e = lua_gettop(L);
	lua_rawgeti(L, e, 1);
	lua_getfield(L, -1, fn);
	if (!lua_isfunction(L, -1)) {
		lua_settop(L, base); return false;
	}
	lua_rawgeti(L, e, 2);
	bust_host_push_ctx(L, how);
	for (int k = 0; k < nargs; k++) {
		lua_pushvalue(L, base + 1 + k);
	}
	bust_prof_mark const pm = bust_script_prof_begin();
	if (how && how->bind) {
		how->bind(how->user, true);   /* the call changes its own sets */
	}
	int const st = lua_pcall(L, 2 + nargs, nres, 0);
	if (how && how->bind) {
		how->bind(how->user, false);
	}
	if (st != LUA_OK) {
		lua_rawgeti(L, e, 3);
		bust_errorf("script %s: %s: %s\n", lua_isstring(L, -1) ? lua_tostring(L, -1) : "?", fn, lua_tostring(L, -2));
		lua_settop(L, base);
		return false;
	}
	if (pm.on) {
		lua_rawgeti(L, e, 3); bust_script_prof_end(&pm, lua_tostring(L, -1), fn); lua_pop(L, 1);
	}
	int const r0 = lua_gettop(L) - nres + 1;   /* the results moved down over the arguments and the entry */
	for (int k = 0; k < nres; k++) {
		lua_pushvalue(L, r0 + k); lua_replace(L, base + 1 + k);
	}
	lua_settop(L, base + nres);
	return true;
}

bool bust_host_make(void const *const key, char const *const script, int params)
{
	lua_State *const L = bust_host_state();
	bust_script *const sc = bust_content_runtime();
	if (!L || !key || !script || !script[0]) {
		return false;
	}
	if (params) {
		params = lua_absindex(L, params);
	}
	int const top = lua_gettop(L);
	bust_host_free(key);
	if (!bust_script_require(sc, script) || !lua_istable(L, -1)) {
		bust_errorf("script %s: %s\n", script, bust_script_error(sc));
		lua_settop(L, top);
		return false;
	}
	int const mod = lua_gettop(L);
	lua_createtable(L, 3, 0);
	lua_pushvalue(L, mod);
	lua_rawseti(L, -2, 1);
	lua_newtable(L);   /* self */
	if (params) {
		lua_pushvalue(L, params);
	} else {
		lua_pushnil(L);
	}
	lua_setfield(L, -2, "params");
	lua_rawseti(L, -2, 2);
	lua_pushstring(L, script);   /* the script's name, for errors and the profile */
	lua_rawseti(L, -2, 3);
	push_instances(L);
	lua_insert(L, -2);
	lua_rawsetp(L, -2, key);
	lua_settop(L, top);
	return true;
}

void bust_host_free(void const *const key)
{
	lua_State *const L = bust_host_state();
	if (!L || !key) {
		return;
	}
	push_instances(L);
	lua_pushnil(L);
	lua_rawsetp(L, -2, key);
	lua_pop(L, 1);
}

/* Pushes a deep copy of the value at `idx`: tables copied (their keys and values, a table met twice copied once: `seen` maps
 * the originals to their copies), anything else as it is (functions and userdata shared). */
static void deep_copy(lua_State *const L, int idx, int const seen)
{
	idx = lua_absindex(L, idx);
	if (!lua_istable(L, idx)) {
		lua_pushvalue(L, idx); return;
	}
	lua_pushvalue(L, idx);
	if (lua_rawget(L, seen) == LUA_TTABLE) {
		return;
	}
	lua_pop(L, 1);
	lua_newtable(L);
	int const out = lua_gettop(L);
	lua_pushvalue(L, idx);
	lua_pushvalue(L, out);
	lua_rawset(L, seen);
	if (lua_getmetatable(L, idx)) {
		lua_setmetatable(L, out);
	}
	lua_pushnil(L);
	while (lua_next(L, idx)) {
		deep_copy(L, -2, seen);   /* the key */
		deep_copy(L, -2, seen);   /* the value */
		lua_rawset(L, out);
		lua_pop(L, 1);
	}
}

bool bust_host_copy(void const *const dst, void const *const src)
{
	lua_State *const L = bust_host_state();
	if (!L || !dst) {
		return false;
	}
	int const top = lua_gettop(L);
	if (!bust_host_push_entry(L, src)) {
		bust_host_free(dst); return false;
	}
	int const entry = lua_gettop(L);
	lua_newtable(L);
	int const seen = lua_gettop(L);
	lua_createtable(L, 3, 0);
	lua_rawgeti(L, entry, 1);
	lua_rawseti(L, -2, 1);
	lua_rawgeti(L, entry, 2);
	deep_copy(L, -1, seen);
	lua_remove(L, -2);
	lua_rawseti(L, -2, 2);
	lua_rawgeti(L, entry, 3);
	lua_rawseti(L, -2, 3);
	push_instances(L);
	lua_insert(L, -2);
	lua_rawsetp(L, -2, dst);
	lua_settop(L, top);
	return true;
}
