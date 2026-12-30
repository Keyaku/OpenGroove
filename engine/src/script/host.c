/* host.c — see host.h. */
#include "host.h"

#include <string.h>

#include "lauxlib.h"
#include "lua.h"

#include "../app/battle_setup.h"
#include "../game/chart.h"
#include "../game/roster.h"
#include "../util/sect.h"
#include "content.h"
#include "script.h"
#include "script_prof.h"
#include "table_copy.h"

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

void bust_host_collect(void)
{
	lua_State *const L = bust_host_state();
	if (L) {
		lua_gc(L, LUA_GCCOLLECT, 0);
	}
}

/* The stages' and the attacks' modules out of the loaded ones, so their code goes when no instance runs it: the state
 * would hold every stage's a run has visited (72 KiB each on a 64-bit machine). One that says `kept` stays (the console's
 * choices in it). The next round's load reads its own again (bust_host_make's require). */
static void round_modules_out(lua_State *const L)
{
	if (lua_getfield(L, LUA_REGISTRYINDEX, LUA_LOADED_TABLE) == LUA_TTABLE) {
		for (lua_pushnil(L); lua_next(L, -2); lua_pop(L, 1)) {
			char const *const name = lua_type(L, -2) == LUA_TSTRING ? lua_tostring(L, -2) : "";
			if ((strncmp(name, "stages.", 7) && strncmp(name, "effects.", 8)) || !lua_istable(L, -1)) {
				continue;
			}
			bool const kept = lua_getfield(L, -1, "kept") != LUA_TNIL && lua_toboolean(L, -1);
			lua_pop(L, 1);
			if (!kept) {
				lua_pushnil(L);
				lua_setfield(L, -4, name);   /* an entry of the table walked may be cleared */
			}
		}
	}
	lua_pop(L, 1);
}

void bust_host_round_out(void)
{
	lua_State *const L = bust_host_state();
	if (L) {
		round_modules_out(L);
	}
	bust_host_collect();
	bust_script_trim(bust_content_runtime());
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

int bust_host_instances(void)
{
	lua_State *const L = bust_host_state();
	int n = 0;
	if (L && lua_getfield(L, LUA_REGISTRYINDEX, INSTANCES) == LUA_TTABLE) {
		for (lua_pushnil(L); lua_next(L, -2); lua_pop(L, 1)) {
			n++;
		}
	}
	if (L) {
		lua_pop(L, 1);
	}
	return n;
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

/* What a ctx's round fields are made from, as round_fields reads them from the bound round. */
typedef struct {
	bool round, setup;
	s64 tier, tick, gate, beat, section, section_beat, score[2], human, ids[2];
	char const *section_name;
	f32 camera[7];
	bool practice, small;
	s32 dancer[2][3];
	char const *code[2];
	bool costume_b[2];
} round_values;

static void round_read(round_values *const v, int tier)
{
	bust_battle_setup const *const s = g_s;
	bust_battle_state const *const b = g_b;
	memset(v, 0, sizeof *v);   /* the padding too: two of them are compared whole */
	if (tier < 0) {
		tier = s && s->scene ? s->scene->tier : 0;   /* a caller without its own: the scene's */
	}
	v->round = b != NULL;
	v->setup = s != NULL;
	v->tier = tier;
	v->section_name = "";
	if (b) {
		/* the chart's section (.claude/docs/engine/CHARTS.md): its place in bust.stage.chart().sections, its name, the beat within it */
		int const sec = bust_chart_stream_section(&b->stream, b->chart);
		v->tick = b->clock.tick;
		v->gate = b->ctx.gate;
		v->beat = b->ctx.beat_counter;   /* the song's beat count (0x80068498) */
		v->section = sec + 1;
		v->section_name = bust_chart_section_name(b->chart, sec);
		v->section_beat = bust_chart_stream_section_beat(&b->stream, b->chart);
		v->human = b->human;
		v->practice = b->practice;
		v->small = bust_stage_world_div(b->stage) > 1;
		for (int i = 0; i < 2; i++) {
			v->score[i] = b->ctx.score[i];   /* the scores (0x80068798) */
			v->ids[i] = b->practice && i == 1 - b->human ? -1 : b->ctx.moveset[i];   /* the absent one -1 (practice: 0x80097a84/85 = 0xff) */
		}
	}
	if (s) {
		bust_camera_placement const *const pc = &s->placement;   /* as the director or the stage's path placed it (before a script's) */
		f32 const cv[7] = { pc->eye.x, pc->eye.y, pc->eye.z, pc->target.x, pc->target.y, pc->target.z, pc->roll };
		memcpy(v->camera, cv, sizeof v->camera);
		for (int i = 0; i < 2; i++) {
			vec3 const *const at = &s->scene->dancer_pos[i];   /* as the scene placed them */
			int const id = s->dancer_id[i];
			v->dancer[i][0] = (s32)at->x; v->dancer[i][1] = (s32)at->y; v->dancer[i][2] = (s32)at->z;
			v->code[i] = id >= 0 && id < BUST_ROSTER_MAX ? bust_roster_codes[id] : "";
			v->costume_b[i] = s->costume[i] != 0;
		}
	}
}

/* The values each kind's ctx holds, in the Lua state they were written in: a tick's hooks are given the same ones, and
 * each field is a store into a table, so they are written only when one differs (a hook's own `fields` are written at
 * every call). A section's name and a code are compared as the strings' places: a chart's and the roster's own. */
static struct { lua_State const *L; round_values v; } g_ctx_holds[BUST_HOST_KINDS];

/* The round's fields of a ctx (on the stack's top), from the bound round (zero or nil outside one). */
static void round_fields(lua_State *const L, int const kind, int const tier)
{
	round_values v;
	round_read(&v, tier);
	if (g_ctx_holds[kind].L == L && !memcmp(&g_ctx_holds[kind].v, &v, sizeof v)) {
		return;
	}
	g_ctx_holds[kind].L = L;
	memcpy(&g_ctx_holds[kind].v, &v, sizeof v);   /* its padding with it: the comparison is of the bytes */
	bust_host_set_i(L, "tier", v.tier);
	bust_host_set_i(L, "tick", v.tick);
	bust_host_set_i(L, "gate", v.gate);
	bust_host_set_i(L, "beat", v.beat);
	bust_host_set_i(L, "dt", 2);   /* a game frame's ticks */
	bust_host_set_i(L, "turn", (v.gate >> 2) & 3);   /* the chart's turn (the gate's bits 2-3): 0 free, 1 / 2 a player's */
	bust_host_set_i(L, "section", v.round ? v.section : 1);
	lua_pushstring(L, v.section_name); lua_setfield(L, -2, "section_name");
	bust_host_set_i(L, "section_beat", v.section_beat);
	if (v.round) {
		bust_host_sub(L, "scores", 2);
		for (int i = 0; i < 2; i++) {
			lua_pushinteger(L, (lua_Integer)v.score[i]); lua_rawseti(L, -2, i + 1);
		}
		lua_pop(L, 1);
		lua_pushinteger(L, (lua_Integer)v.human); lua_setfield(L, -2, "human");
	}
	if (v.setup) {
		bust_host_sub(L, "camera", 7);
		for (int i = 0; i < 7; i++) {
			lua_pushnumber(L, v.camera[i]); lua_rawseti(L, -2, i + 1);
		}
		lua_pop(L, 1);
	}
	lua_pushboolean(L, v.practice); lua_setfield(L, -2, "practice");
	lua_pushboolean(L, v.small); lua_setfield(L, -2, "small");
	if (v.setup) {
		bust_host_sub(L, "dancers", 2);
		for (int i = 0; i < 2; i++) {
			if (lua_rawgeti(L, -1, i + 1) != LUA_TTABLE) {
				lua_pop(L, 1);
				lua_createtable(L, 3, 0);
				lua_pushvalue(L, -1);
				lua_rawseti(L, -3, i + 1);
			}
			for (int k = 0; k < 3; k++) {
				lua_pushinteger(L, v.dancer[i][k]); lua_rawseti(L, -2, k + 1);
			}
			lua_pop(L, 1);
		}
		lua_pop(L, 1);
		bust_host_sub(L, "codes", 2);   /* the dancers' codes and costumes ("A", "B") */
		for (int i = 0; i < 2; i++) {
			lua_pushstring(L, v.code[i]); lua_rawseti(L, -2, i + 1);
		}
		lua_pop(L, 1);
		bust_host_sub(L, "costumes", 2);
		for (int i = 0; i < 2; i++) {
			lua_pushstring(L, v.costume_b[i] ? "B" : "A"); lua_rawseti(L, -2, i + 1);
		}
		lua_pop(L, 1);
	} else {
		lua_pushnil(L); lua_setfield(L, -2, "dancers");
		lua_pushnil(L); lua_setfield(L, -2, "codes");
		lua_pushnil(L); lua_setfield(L, -2, "costumes");
	}
	if (v.round) {
		bust_host_sub(L, "ids", 2);
		for (int i = 0; i < 2; i++) {
			lua_pushinteger(L, (lua_Integer)v.ids[i]); lua_rawseti(L, -2, i + 1);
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
		g_ctx_holds[kind].L = NULL;   /* a new table holds nothing */
	}
	round_fields(L, kind, how ? how->tier : 0);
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
	BUST_SECT("hook ctx", bust_host_push_ctx(L, how));
	for (int k = 0; k < nargs; k++) {
		lua_pushvalue(L, base + 1 + k);
	}
	bust_prof_mark const pm = bust_script_prof_begin();
	if (how && how->bind) {
		how->bind(how->user, true);   /* the call changes its own sets */
	}
	int st;
	BUST_SECT("hook lua", st = lua_pcall(L, 2 + nargs, nres, 0));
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

/* An instance copied over the copy it was before: the copy's entry keeps, beside its three fields, the map of its last
 * copy (each source table to its image) and a spare, which bust_table_copy fills and reads (table_copy.h): a copy made
 * again every game frame (an attack's look ahead) builds no table once it has its own. */
enum { ENTRY_MAP = 4, ENTRY_SPARE = 5 };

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
	push_instances(L);
	if (lua_rawgetp(L, -1, dst) != LUA_TTABLE) {
		lua_pop(L, 1);
		lua_createtable(L, ENTRY_SPARE, 0);
		lua_pushvalue(L, -1);
		lua_rawsetp(L, -3, dst);
	}
	int const out = lua_gettop(L);
	lua_rawgeti(L, entry, 1);
	lua_rawseti(L, out, 1);
	lua_rawgeti(L, entry, 3);
	lua_rawseti(L, out, 3);
	for (int i = ENTRY_MAP; i <= ENTRY_SPARE; i++) {
		if (lua_rawgeti(L, out, i) != LUA_TTABLE) {
			lua_pop(L, 1);
			lua_newtable(L);
			lua_pushvalue(L, -1);
			lua_rawseti(L, out, i);
		}
	}
	int const map = out + 1, spare = out + 2;
	bool ok = true;
	if (lua_rawgeti(L, entry, 2) == LUA_TTABLE) {
		ok = bust_table_copy(L, -1, map, spare, NULL);
	}
	if (!ok) {
		lua_settop(L, top);
		bust_host_free(dst);
		return false;
	}
	lua_rawseti(L, out, 2);
	bust_table_wipe(L, map);   /* the copy before's: nothing of a source it no longer has is held */
	lua_pushvalue(L, spare);
	lua_rawseti(L, out, ENTRY_MAP);
	lua_pushvalue(L, map);
	lua_rawseti(L, out, ENTRY_SPARE);
	lua_settop(L, top);
	return true;
}
