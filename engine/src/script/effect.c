/* effect.c — see effect.h. */
#include "effect.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "lauxlib.h"
#include "lua.h"

#include "../util/math.h"
#include "api.h"
#include "api_list.h"
#include "content.h"
#include "host.h"
#include "objects.h"
#include "script.h"
#include "script_prof.h"

/* The call being made: what the bust.* functions read and write. */
static struct {
	bust_attack *a;
	bust_attack_body const *body[3];   /* the attacker, the target, the target's companion */
	bust_rng *rng;
	bust_attack_project project, project_view;
	void *user;
	bust_attack_quad *out;
	int max, n;
} C;


static lua_State *state(void)
{
	bust_script *const s = bust_content_runtime();
	return s ? bust_script_state(s) : NULL;
}

/* ---- bust.*: math ---- */

static s64 arg_i(lua_State *const L, int i) { return (s64)luaL_checkinteger(L, i); }
static int push_i(lua_State *const L, s64 const v) { lua_pushinteger(L, (lua_Integer)v); return 1; }

static int f_sin(lua_State *const L) { return push_i(L, bust_sin((s32)arg_i(L, 1))); }
static int f_cos(lua_State *const L) { return push_i(L, bust_cos((s32)arg_i(L, 1))); }
static int f_ratan2(lua_State *const L) { return push_i(L, bust_ratan2((s32)arg_i(L, 1), (s32)arg_i(L, 2))); }
static int f_sqrt0(lua_State *const L) { return push_i(L, bust_square_root0((s32)arg_i(L, 1))); }
static int f_idiv(lua_State *const L) { s64 const a = arg_i(L, 1), b = arg_i(L, 2); return push_i(L, b ? a / b : 0); }
static int f_imod(lua_State *const L) { s64 const a = arg_i(L, 1), b = arg_i(L, 2); return push_i(L, b ? a % b : 0); }
static int f_asr(lua_State *const L) { s64 const a = arg_i(L, 1); int const n = (int)arg_i(L, 2); return push_i(L, n >= 64 ? (a < 0 ? -1 : 0) : a >> n); }
static int f_s16(lua_State *const L) { return push_i(L, (s16)(u16)(u64)arg_i(L, 1)); }
static int f_s32(lua_State *const L) { return push_i(L, (s32)(u32)(u64)arg_i(L, 1)); }
static int f_u8(lua_State *const L) { return push_i(L, (u8)(u64)arg_i(L, 1)); }
static int f_u16(lua_State *const L) { return push_i(L, (u16)(u64)arg_i(L, 1)); }
/* rotate(rx, ry, rz, x, y, z, scale): the model offset (x, y, z) x scale / 4096 through RotMatrix(rx, ry, rz) (the engine's
 * float rotation), each component rounded */
static int rotate_with(lua_State *const L, mat4 const R)
{
	f32 const sc = (f32)luaL_optinteger(L, 7, 4096) / 4096.0f;
	vec3 const w = mat_transform_dir(R, v3((f32)luaL_checknumber(L, 4) * sc, (f32)luaL_checknumber(L, 5) * sc, (f32)luaL_checknumber(L, 6) * sc));
	lua_pushinteger(L, (s32)lroundf(w.x)); lua_pushinteger(L, (s32)lroundf(w.y)); lua_pushinteger(L, (s32)lroundf(w.z));
	return 3;
}

static int f_rotate(lua_State *const L) { return rotate_with(L, mat_rotate_ps1((s16)arg_i(L, 1), (s16)arg_i(L, 2), (s16)arg_i(L, 3))); }
/* rotate_xyz: the same through Rx * Ry * Rz (the EXE's 0x8004bbb0) */
static int f_rotate_xyz(lua_State *const L) { return rotate_with(L, mat_rotate_xyz((s16)arg_i(L, 1), (s16)arg_i(L, 2), (s16)arg_i(L, 3))); }

static int f_rand(lua_State *const L) { return push_i(L, C.rng ? bust_rand(C.rng) : 0); }

/* rng(seed): a stream of the engine's rand() (game/scoring.h bust_rng) of its own; shared_rng(): the game's one rand()
 * stream (bust_effect_set_shared_rng), nil without a battle; r:next() the next value, r:set(state) / r:state() the state
 * word (a replay's) */
typedef struct { bust_rng own; bust_rng *p; } rng_ud;
static bust_rng *shared_rng;

void bust_effect_set_shared_rng(bust_rng *const rng) { shared_rng = rng; }

static bust_rng *rng_arg(lua_State *const L) { return ((rng_ud *)luaL_checkudata(L, 1, "bust.math.rng"))->p; }
static int f_rng_next(lua_State *const L) { return push_i(L, bust_rand(rng_arg(L))); }
static int f_rng_set(lua_State *const L) { rng_arg(L)->state = (u32)arg_i(L, 2); return 0; }
static int f_rng_state(lua_State *const L) { return push_i(L, rng_arg(L)->state); }

static rng_ud *push_rng(lua_State *const L)
{
	rng_ud *const r = (rng_ud *)lua_newuserdatauv(L, sizeof *r, 0);
	r->p = &r->own;
	if (luaL_newmetatable(L, "bust.math.rng")) {
		lua_newtable(L);
		lua_pushcfunction(L, f_rng_next);
		lua_setfield(L, -2, "next");
		lua_pushcfunction(L, f_rng_set);
		lua_setfield(L, -2, "set");
		lua_pushcfunction(L, f_rng_state);
		lua_setfield(L, -2, "state");
		lua_setfield(L, -2, "__index");
	}
	lua_setmetatable(L, -2);
	return r;
}

static int f_rng(lua_State *const L)
{
	rng_ud *const r = push_rng(L);
	bust_rng_seed(&r->own, (u32)arg_i(L, 1));
	return 1;
}

static int f_shared_rng(lua_State *const L)
{
	if (!shared_rng) {
		lua_pushnil(L); return 1;
	}
	push_rng(L)->p = shared_rng;
	return 1;
}

/* ---- bust.*: the bodies ---- */

static bust_attack_body const *body_arg(lua_State *const L, int i)
{
	int w = (int)luaL_checkinteger(L, i);
	return w >= 0 && w < 3 ? C.body[w] : NULL;
}

static int push3(lua_State *const L, s32 const v[3])
{
	for (int k = 0; k < 3; k++) {
		lua_pushinteger(L, v[k]);
	}
	return 3;
}

/* point(which, node, x, y, z) -> x, y, z (nil when it cannot) */
static int f_point(lua_State *const L)
{
	bust_attack_body const *const b = body_arg(L, 1);
	s16 const v[3] = { (s16)arg_i(L, 3), (s16)arg_i(L, 4), (s16)arg_i(L, 5) };
	s32 o[3];
	if (!b || !b->point || !b->point(b->user, (int)arg_i(L, 2), v, o)) {
		lua_pushnil(L); return 1;
	}
	return push3(L, o);
}

static int f_hand(lua_State *const L)
{
	bust_attack_body const *const b = body_arg(L, 1);
	return push_i(L, b && b->hand ? b->hand(b->user, (int)arg_i(L, 2)) : 0);
}

static int f_to_view(lua_State *const L)
{
	bust_attack_body const *const b = body_arg(L, 1);
	s32 w[3] = { (s32)arg_i(L, 2), (s32)arg_i(L, 3), (s32)arg_i(L, 4) }, o[3];
	if (!b || !b->to_view || !b->to_view(b->user, w, o)) {
		lua_pushnil(L); return 1;
	}
	return push3(L, o);
}

/* ---- bust.*: the outputs ---- */

static int f_cue(lua_State *const L)
{
	bust_attack *const a = C.a;
	if (a && a->cue_count < 4) {
		a->cues[a->cue_count] = (int)arg_i(L, 1); a->cue_slots[a->cue_count++] = (int)luaL_optinteger(L, 2, -1);
	}
	return 0;
}

static int f_voice(lua_State *const L)
{
	bust_attack *const a = C.a;
	if (a && a->voice_op_count < 4) {
		a->voice_ops[a->voice_op_count].slot = (int)arg_i(L, 1);
		a->voice_ops[a->voice_op_count].vol_l = (int)arg_i(L, 2);
		a->voice_ops[a->voice_op_count++].vol_r = (int)luaL_optinteger(L, 3, 0);
	}
	return 0;
}

/* prop(on, px, py, pz, sx, sy, sz, rx, ry, rz) / prop2(on, px, py, pz, sx, sy, sz): the dancer's prop and its copy */
static int f_prop(lua_State *const L)
{
	bust_attack *const a = C.a;
	if (!a) {
		return 0;
	}
	a->prop_on = lua_toboolean(L, 1);
	for (int k = 0; k < 3; k++) {
		a->prop_pos[k] = (s32)luaL_optinteger(L, 2 + k, a->prop_pos[k]);
		a->prop_scale[k] = (s32)luaL_optinteger(L, 5 + k, a->prop_scale[k]);
		a->prop_rot[k] = (s16)luaL_optinteger(L, 8 + k, a->prop_rot[k]);
	}
	return 0;
}

static int f_prop2(lua_State *const L)
{
	bust_attack *const a = C.a;
	if (!a) {
		return 0;
	}
	a->prop2_on = lua_toboolean(L, 1);
	for (int k = 0; k < 3; k++) {
		a->prop2_pos[k] = (s32)luaL_optinteger(L, 2 + k, a->prop2_pos[k]);
		a->prop2_scale[k] = (s32)luaL_optinteger(L, 5 + k, a->prop2_scale[k]);
	}
	return 0;
}

/* deform(k, on, z, squash): the target (1) or its companion (2): its z scale and y squash (4096 = 1) */
static int f_deform(lua_State *const L)
{
	bust_attack *const a = C.a;
	if (!a) {
		return 0;
	}
	int k = (int)arg_i(L, 1);
	bool const on = lua_toboolean(L, 2);
	if (k == 1) {
		a->other_deformed = on; a->other_z = (s32)luaL_optinteger(L, 3, a->other_z); a->other_squash = (s32)luaL_optinteger(L, 4, a->other_squash);
	}
	if (k == 2) {
		a->other2_deformed = on; a->other2_z = (s32)luaL_optinteger(L, 3, a->other2_z); a->other2_squash = (s32)luaL_optinteger(L, 4, a->other2_squash);
	}
	return 0;
}

/* pin(k, v): the steering pin of the target (0) or its companion (1): 1 pinned, 2 restored */
static int f_pin(lua_State *const L)
{
	int k = (int)arg_i(L, 1);
	if (C.a && k >= 0 && k < 2) {
		C.a->pin[k] = (u8)arg_i(L, 2);
	}
	return 0;
}

static void install(lua_State *const L)
{
	if (bust_api_installed(L, "dancer", "point")) {
		return;   /* a function of this host's still in place */
	}
	static bust_api_reg const REGS[] = {
#define BUST_API(o, t, n, f, a, d) BUST_API_REG_IF_FX_##o(t, n, f)
		BUST_API_LIST   /* script/api_list.h */
#undef BUST_API
	};
	bust_api_register(L, REGS, (int)(sizeof REGS / sizeof REGS[0]));
	bust_objects_register_draw(L);   /* bust.draw: the effects' retained sets (script/objects.h) */
	lua_getglobal(L, "bust");
	lua_createtable(L, 0, 6);   /* the beat / confirm gate word's bits (game/scoring.h) */
	static struct { char const *k; int v; } const gate[] = { { "beat", BUST_BG_BEAT }, { "confirm", BUST_BG_CONFIRM }, { "turn_mask", BUST_BG_TURN_MASK },
		{ "bar", BUST_BG_BAR }, { "code_edge", BUST_BG_CODE_EDGE }, { "stream_end", BUST_BG_STREAM_END } };
	for (size_t i = 0; i < sizeof gate / sizeof gate[0]; i++) {
		lua_pushinteger(L, gate[i].v); lua_setfield(L, -2, gate[i].k);
	}
	lua_setfield(L, -2, "gate");
	lua_pop(L, 1);
}

void bust_effect_api_install(lua_State *const L)
{
	if (L) {
		install(L);
	}
}

/* ---- the instances ---- */






static void set_i(lua_State *const L, char const *k, s64 const v) { lua_pushinteger(L, (lua_Integer)v); lua_setfield(L, -2, k); }

static void push_vec(lua_State *const L, s32 const *const v, int const n)
{
	lua_createtable(L, n, 0);
	for (int k = 0; k < n; k++) {
		lua_pushinteger(L, v[k]); lua_rawseti(L, -2, k + 1);
	}
}

/* t[k] = v (n integers), into the table already at t[k] when there is one (the ctx is kept: push_ctx). */
static void set_vec(lua_State *const L, char const *k, s32 const *const v, int const n)
{
	if (lua_getfield(L, -1, k) != LUA_TTABLE) {
		lua_pop(L, 1);
		lua_createtable(L, n, 0);
		lua_pushvalue(L, -1);
		lua_setfield(L, -3, k);
	}
	for (int i = 0; i < n; i++) {
		lua_pushinteger(L, v[i]); lua_rawseti(L, -2, i + 1);
	}
	lua_pop(L, 1);
}

/* The body's fields into the table on the stack's top (kept from call to call). */
static void set_body(lua_State *const L, bust_attack_body const *const b, int const which)
{
	set_i(L, "which", which);
	set_vec(L, "pos", b->pos, 3);
	set_vec(L, "home", b->home, 3);
	set_i(L, "flags", b->flags);
	set_i(L, "countdown", b->countdown);
	set_i(L, "scale", b->scale);
	set_i(L, "head", b->head);
	set_i(L, "chest", b->chest);
	set_i(L, "dancer", b->dancer);
	set_i(L, "pair_shift", b->pair_shift);
	lua_pushboolean(L, b->beam_ground); lua_setfield(L, -2, "beam_ground");
	set_vec(L, "head_offset", b->head_offset, 3);
	set_i(L, "prop_scale_add", b->prop_scale_add);
	lua_pushboolean(L, b->squash_companion); lua_setfield(L, -2, "squash_companion");
	set_i(L, "companion_z", b->companion_z);
	set_i(L, "squash_floor", b->squash_floor);
}

static void push_art(lua_State *const L, bust_attack_art const *const art)
{
	if (!art) {
		lua_pushnil(L); return;
	}
	lua_createtable(L, 0, 10);
	lua_createtable(L, 14, 0);
	for (int k = 0; k < 14; k++) {
		s32 v[2] = { art->uv[k][0], art->uv[k][1] }; push_vec(L, v, 2); lua_rawseti(L, -2, k + 1);
	}
	lua_setfield(L, -2, "uv");
	set_i(L, "tex_u", art->tex_u);
	set_i(L, "tex_v", art->tex_v);
	lua_createtable(L, 2, 0);
	for (int k = 0; k < 2; k++) {
		s32 v[3] = { art->vec[k][0], art->vec[k][1], art->vec[k][2] }; push_vec(L, v, 3); lua_rawseti(L, -2, k + 1);
	}
	lua_setfield(L, -2, "vec");
	lua_pushboolean(L, art->common); lua_setfield(L, -2, "common");
	{ s32 v[4] = { art->rows[0], art->rows[1], art->rows[2], art->rows[3] }; push_vec(L, v, 4); lua_setfield(L, -2, "rows"); }
	{
		s32 v[14];
		for (int k = 0; k < 14; k++) {
			v[k] = art->tab[k];
		}
		push_vec(L, v, 14); lua_setfield(L, -2, "tab");
	}
	lua_createtable(L, 16, 0);
	for (int k = 0; k < 16; k++) {
		s32 v[4] = { art->cells[k][0], art->cells[k][1], art->cells[k][2], art->cells[k][3] }; push_vec(L, v, 4); lua_rawseti(L, -2, k + 1);
	}
	lua_setfield(L, -2, "cells");
	lua_createtable(L, 4, 0);
	for (int k = 0; k < 4; k++) {
		s32 v[3] = { art->points[k][0], art->points[k][1], art->points[k][2] }; push_vec(L, v, 3); lua_rawseti(L, -2, k + 1);
	}
	lua_setfield(L, -2, "points");
}

/* The art's table: the same art (by content) gives the table made the last time (it is the overlay's constant data, and
 * about forty tables a call were rebuilt from it); a few are kept, in the registry. */
static void push_art_cached(lua_State *const L, bust_attack_art const *const art)
{
	static struct { bool used; bust_attack_art art; int ref; } cache[8];
	static int next;
	static lua_State const *owner;   /* the refs are this state's: another state (the runtime made again) starts empty */
	static unsigned owner_gen;
	if (owner != L || owner_gen != bust_content_runtime_gen()) {
		memset(cache, 0, sizeof cache); next = 0; owner = L; owner_gen = bust_content_runtime_gen();
	}
	if (!art) {
		lua_pushnil(L); return;
	}
	for (int i = 0; i < 8; i++) {
		if (cache[i].used && !memcmp(&cache[i].art, art, sizeof *art)) {
			lua_rawgeti(L, LUA_REGISTRYINDEX, cache[i].ref); return;
		}
	}
	int const i = next;
	next = (next + 1) % 8;
	if (cache[i].used) {
		luaL_unref(L, LUA_REGISTRYINDEX, cache[i].ref);
	}
	push_art(L, art);
	lua_pushvalue(L, -1);
	cache[i].ref = luaL_ref(L, LUA_REGISTRYINDEX);
	cache[i].art = *art;
	cache[i].used = true;
}




void bust_effect_warm_art(bust_attack_art const *const art)
{
	lua_State *const L = state();
	if (!L || !art) {
		return;
	}
	push_art_cached(L, art);
	lua_pop(L, 1);
}

/* An effect's call: its attack, the art its ctx shows, the small-world flag. */
typedef struct {
	bust_attack const *a;
	bust_attack_art const *art;
	bool small;
} fx_call;

/* The effect's own ctx fields, after the round's (script/host.h): side, gate (the attack's, over the battle's), small,
 * body / target / companion, art. */
static void effect_fields(lua_State *const L, void *const user)
{
	fx_call const *f = (fx_call const *)user;
	set_i(L, "side", f->a->side);
	set_i(L, "gate", f->a->gate);
	lua_pushboolean(L, f->small); lua_setfield(L, -2, "small");
	static char const *const names[3] = { "body", "target", "companion" };
	for (int w = 0; w < 3; w++) {
		if (!C.body[w]) {
			lua_pushnil(L); lua_setfield(L, -2, names[w]); continue;
		}
		if (lua_getfield(L, -1, names[w]) != LUA_TTABLE) {
			lua_pop(L, 1);
			lua_createtable(L, 0, 18);
			lua_pushvalue(L, -1);
			lua_setfield(L, -3, names[w]);
		}
		set_body(L, C.body[w], w);
		lua_pop(L, 1);
	}
	push_art_cached(L, f->art);
	lua_setfield(L, -2, "art");
}

static void effect_bind(void *const user, bool on) { bust_objects_bind_fx(on ? ((fx_call const *)user)->a : NULL); }   /* its own sets */

/* module.<fn>(self, ctx, ...) through the host, with `nargs` values on the stack; `nres` results, or none on a failure */
static bool call(lua_State const *const L, bust_attack const *const a, char const *const fn, bust_attack_art const *const art, bool const small, int const nargs, int const nres)
{
	(void)L;
	fx_call f = { a, art, small };
	bust_host_how const how = { BUST_HOST_EFFECT, -1, effect_fields, effect_bind, &f };
	return bust_host_call(a, fn, nargs, nres, &how);
}

bool bust_effect_make(bust_attack *const a, char const *const script, char const *const dancer_code)
{
	lua_State *const L = state();
	bust_script *const s = bust_content_runtime();
	a->scripted = false;
	if (!L || !script || !script[0]) {
		return false;
	}
	install(L);
	int const top = lua_gettop(L);
	bust_objects_fx_free(a);   /* the side's previous effect goes */
	lua_pushnil(L);   /* the params: the dancer's attack_effect table */
	if (bust_script_require(s, "character_modules")) {
		if (lua_istable(L, -1)) {
			lua_getfield(L, -1, dancer_code ? dancer_code : "");
		} else {
			lua_pushnil(L);
		}
		if (lua_istable(L, -1)) {
			lua_getfield(L, -1, "attack_effect");
		} else {
			lua_pushnil(L);
		}
		lua_replace(L, top + 1);
	}
	lua_settop(L, top + 1);
	bool const made = bust_host_make(a, script, top + 1);
	lua_settop(L, top);
	if (!made) {
		return false;
	}
	if (bust_host_push_entry(L, a)) {   /* self.side */
		lua_rawgeti(L, -1, 2);
		lua_pushinteger(L, a->side);
		lua_setfield(L, -2, "side");
	}
	lua_settop(L, top);
	a->scripted = true;
	memset(&C, 0, sizeof C);
	call(L, a, "init", NULL, false, 0, 0);   /* its sets are made here */
	return true;
}

void bust_effect_free(bust_attack *const a)
{
	bust_objects_fx_free(a);
	if (!a->scripted) {
		return;
	}
	bust_host_free(a);
	a->scripted = false;
}

void bust_effect_copy(bust_attack *const dst, bust_attack const *const src)
{
	if (!state() || !src->scripted) {
		dst->scripted = false; bust_objects_fx_free(dst); bust_host_free(dst); return;
	}
	bust_objects_fx_copy(dst, src);   /* its sets, beside its state */
	dst->scripted = bust_host_copy(dst, src);
}

static void set_call(bust_attack *const a, bust_attack_body const *const body, bust_attack_body const *const target, bust_rng *const rng)
{
	memset(&C, 0, sizeof C);
	C.a = a;
	C.body[0] = body;
	C.body[1] = target;
	C.body[2] = a->other2_on ? &a->other2 : NULL;
	C.rng = rng;
}

int bust_effect_event(bust_attack *const a, bust_attack_art const *const art, int const arg, s32 const timer, s32 const own[3], s32 const other[3],
	s32 const other_scale, bool const small, bust_attack_body const *const body, bust_attack_body const *const target, bust_rng *const rng)
{
	lua_State *const L = state();
	if (!L || !a->scripted) {
		return -1;
	}
	set_call(a, body, target, rng);
	int const top = lua_gettop(L);
	lua_pushinteger(L, arg);
	lua_pushinteger(L, timer);
	/* the event's positions and the other's intensity ride in a table */
	lua_createtable(L, 0, 3);
	if (own) {
		push_vec(L, own, 3); lua_setfield(L, -2, "own");
	}
	if (other) {
		push_vec(L, other, 3); lua_setfield(L, -2, "other");
	}
	set_i(L, "other_scale", other_scale);
	int cue = -1;
	if (call(L, a, "event", art, small, 3, 1) && lua_isinteger(L, -1)) {
		cue = (int)lua_tointeger(L, -1);
	}
	lua_settop(L, top);
	memset(&C, 0, sizeof C);
	return cue;
}

void bust_effect_frame(bust_attack *const a, s32 const dt, bust_rng *const rng, bool const small, bust_attack_body const *const body,
	bust_attack_body const *const target)
{
	lua_State *const L = state();
	if (!L || !a->scripted) {
		return;
	}
	set_call(a, body, target, rng);
	int const top = lua_gettop(L);
	lua_pushinteger(L, dt);
	call(L, a, "frame", NULL, small, 1, 0);
	lua_settop(L, top);
	memset(&C, 0, sizeof C);
}

int bust_effect_draw(bust_attack const *const a, bust_attack_project const project,
	bust_attack_project const project_view, void *const user, bust_attack_quad *const out, int const max)
{
	lua_State const *const L = state();
	if (!L || !a->scripted) {
		return 0;
	}
	memset(&C, 0, sizeof C);
	C.project = project;
	C.project_view = project_view;
	C.user = user;
	C.out = out;
	C.max = max;
	C.n = bust_objects_fx_draw(a, project, project_view, user, out, 0, max);   /* its sets: no script runs in a draw */
	int const n = C.n;
	memset(&C, 0, sizeof C);
	return n;
}

void bust_effect_hand(bust_attack *const a, bust_attack_art const *const art, int const cmd, bust_attack_body const *const body, bust_rng *const rng)
{
	lua_State *const L = state();
	if (!L || !a->scripted) {
		return;
	}
	set_call(a, body, NULL, rng);
	int const top = lua_gettop(L);
	lua_pushinteger(L, cmd);
	call(L, a, "hand", art, false, 1, 0);
	lua_settop(L, top);
	memset(&C, 0, sizeof C);
}

bool bust_effect_active(bust_attack const *const a)
{
	lua_State *const L = state();
	if (!L || !a->scripted) {
		return false;
	}
	int const top = lua_gettop(L);
	bool on = false;
	if (bust_host_push_entry(L, a)) {
		lua_rawgeti(L, -1, 1);
		lua_getfield(L, -1, "active");
		if (lua_isfunction(L, -1)) {
			lua_rawgeti(L, -3, 2);
			if (lua_pcall(L, 1, 1, 0) == LUA_OK) {
				on = lua_toboolean(L, -1);
			}
		}
	}
	lua_settop(L, top);
	return on;
}

s64 bust_effect_eval(bust_attack const *const a, char const *const expr, s64 const def)
{
	lua_State *const L = state();
	if (!L || !a->scripted) {
		return def;
	}
	int const top = lua_gettop(L);
	char src[512];
	snprintf(src, sizeof src, "local self = ...; return %s", expr);
	s64 v = def;
	if (luaL_loadstring(L, src) == LUA_OK && bust_host_push_entry(L, a)) {
		lua_rawgeti(L, -1, 2);
		lua_remove(L, -2);
		if (lua_pcall(L, 1, 1, 0) == LUA_OK) {
			if (lua_isinteger(L, -1)) {
				v = (s64)lua_tointeger(L, -1);
			} else if (lua_isboolean(L, -1)) {
				v = lua_toboolean(L, -1);
			}
		}
	}
	lua_settop(L, top);
	return v;
}

bool bust_effect_run(bust_attack const *const a, char const *const chunk, char const *const name, void const *const data, size_t const len, char *const out,
	size_t const out_len)
{
	lua_State *const L = state();
	if (out_len) {
		out[0] = 0;
	}
	if (!L || !a->scripted) {
		return false;
	}
	int const top = lua_gettop(L);
	bool ok = false;
	if (luaL_loadbuffer(L, chunk, strlen(chunk), name) == LUA_OK && bust_host_push_entry(L, a)) {
		lua_rawgeti(L, -1, 2);
		lua_remove(L, -2);
		lua_pushlstring(L, (char const *)data, len);
		if (lua_pcall(L, 2, 1, 0) == LUA_OK) {
			ok = lua_isnil(L, -1) || (lua_isboolean(L, -1) && lua_toboolean(L, -1));
			if (lua_isstring(L, -1) && out_len) {
				snprintf(out, out_len, "%s", lua_tostring(L, -1));
			}
		} else if (out_len) {
			snprintf(out, out_len, "error: %s", lua_tostring(L, -1));
		}
	} else if (out_len) {
		snprintf(out, out_len, "error: %s", lua_tostring(L, -1));
	}
	lua_settop(L, top);
	return ok;
}
