/* auto.c — see auto.h. */
#include "auto.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lauxlib.h"
#include "lua.h"

#include "../app/option_page.h"
#include "../app/page_values.h"
#include "../app/shader_test.h"
#include "../game/matcher.h"
#include "../gfx/gfx.h"
#include "content.h"
#include "host.h"
#include "script.h"

/* the shoulder buttons' logical bits (platform/pad.h BUST_PHYS_*) */
#define AUTO_L1 0x2000u
#define AUTO_R1 0x4000u
#define AUTO_L2 0x8000u
#define AUTO_R2 0x80000u

static struct { char const *name; u32 bit; } const BUTTONS[] = {
	{ "up", BUST_PAD_UP }, { "down", BUST_PAD_DOWN }, { "left", BUST_PAD_LEFT }, { "right", BUST_PAD_RIGHT },
	{ "cross", BUST_PAD_CROSS }, { "circle", BUST_PAD_CIRCLE }, { "square", BUST_PAD_SQUARE },
	{ "triangle", BUST_PAD_TRIANGLE }, { "start", BUST_PAD_START }, { "select", BUST_PAD_SELECT },
	{ "l1", AUTO_L1 }, { "r1", AUTO_R1 }, { "l2", AUTO_L2 }, { "r2", AUTO_R2 },
};

static struct {
	bust_script *s;
	lua_State *co;          /* the script's coroutine */
	bool active;
	int wait;               /* loops left before the next resume */
	int failures;
	bust_auto_input in;     /* what the current resume asked for */
	u32 held;
	bust_auto_view const *view;
	bool finger, touched;   /* the touch() finger is down; touch() was used */
} A;

static u32 buttons(lua_State *const L)
{
	u32 m = 0;
	for (int i = 1; i <= lua_gettop(L); i++) {
		char const *const n = luaL_checkstring(L, i);
		bool found = false;
		for (size_t k = 0; k < sizeof BUTTONS / sizeof BUTTONS[0]; k++) {
			if (!strcmp(BUTTONS[k].name, n)) {
				m |= BUTTONS[k].bit; found = true;
			}
		}
		if (!found) {
			luaL_error(L, "unknown button \"%s\"", n);
		}
	}
	return m;
}

static int l_wait(lua_State *const L)
{
	lua_Integer const n = luaL_optinteger(L, 1, 1);
	A.wait = n < 1 ? 1 : (int)n;
	return lua_yield(L, 0);
}

static int l_press(lua_State *const L) { A.in.pressed |= buttons(L); return 0; }
static int l_hold(lua_State *const L) { A.held |= buttons(L); return 0; }
static int l_release(lua_State *const L) { A.held &= ~buttons(L); return 0; }

static int l_key(lua_State *const L)
{
	char const *const k = luaL_checkstring(L, 1);
	size_t const n = strlen(A.in.keys);
	if (k[0] && n + 1 < sizeof A.in.keys) {
		A.in.keys[n] = k[0]; A.in.keys[n + 1] = 0;
	}
	return 0;
}

static int l_type(lua_State *const L)
{
	char const *const t = luaL_checkstring(L, 1);
	size_t const n = strlen(A.in.text), k = strlen(t);
	if (n + k < sizeof A.in.text) {
		memcpy(A.in.text + n, t, k + 1);
	}
	return 0;
}

static int l_console(lua_State *const L)
{
	char const *const t = luaL_checkstring(L, 1);
	size_t const n = strlen(A.in.console), k = strlen(t);
	if (n + k + 1 < sizeof A.in.console && !strchr(t, '\n')) {
		memcpy(A.in.console + n, t, k); A.in.console[n + k] = '\n'; A.in.console[n + k + 1] = 0;
	} else {
		luaL_error(L, "console: the loop's lines are full, or the line holds a newline");
	}
	return 0;
}

static int l_env(lua_State *const L)
{
	char const *const v = getenv(luaL_checkstring(L, 1));
	if (v && *v) {
		lua_pushstring(L, v);
	} else {
		lua_pushnil(L);
	}
	return 1;
}

static int l_touch(lua_State *const L)
{
	A.in.touch = A.finger ? 3 : 1;
	A.in.touch_x = (int)luaL_checkinteger(L, 1);
	A.in.touch_y = (int)luaL_checkinteger(L, 2);
	A.finger = A.touched = true;
	return 0;
}

static int l_lift(lua_State *const L)
{
	(void)L;
	if (A.finger) {
		A.in.touch = 2;
	}
	A.finger = false;
	return 0;
}

static void set_int(lua_State *const L, char const *const k, lua_Integer const v) { lua_pushinteger(L, v); lua_setfield(L, -2, k); }

static int l_page_open(lua_State *const L)
{
	snprintf(A.in.page_open, sizeof A.in.page_open, "%s", luaL_checkstring(L, 1));
	return 0;
}
static int l_page_tab(lua_State *const L) { A.in.page_tab = (int)luaL_checkinteger(L, 1); return 0; }
static int l_page_point(lua_State *const L) { A.in.page_point = (int)luaL_checkinteger(L, 1); return 0; }
static int l_page_choose(lua_State *const L)
{
	A.in.page_choose = (int)luaL_checkinteger(L, 1);
	A.in.page_value = (int)luaL_checkinteger(L, 2) - 1;
	return 0;
}
static int l_page_close(lua_State *const L) { (void)L; A.in.page_close = true; return 0; }
static int l_page_slide(lua_State *const L)
{
	A.in.page_slide = (int)luaL_checkinteger(L, 1);
	A.in.page_permille = (int)luaL_checkinteger(L, 2);
	return 0;
}

/* state().page: the options page open, its rows with their values */
static void push_page(lua_State *const L, bust_option_page const *const pg)
{
	static char const *const kinds[] = { "header", "option", "action", "legend", "tab" };
	lua_createtable(L, 0, 9);
	lua_pushstring(L, pg->name); lua_setfield(L, -2, "name");
	set_int(L, "tab", pg->tab + 1);
	set_int(L, "tabs", pg->tab_count);
	set_int(L, "cursor", pg->cursor + 1);
	lua_pushboolean(L, pg->asking); lua_setfield(L, -2, "asking");
	set_int(L, "ask", pg->ask_kind);
	set_int(L, "sub", pg->sub + 1);
	lua_pushboolean(L, bust_option_page_pending(pg)); lua_setfield(L, -2, "pending");
	lua_pushboolean(L, pg->key_capture >= 0); lua_setfield(L, -2, "capture");
	lua_createtable(L, pg->count, 0);
	for (int i = 0; i < pg->count; i++) {
		bust_page_row const *const r = &pg->rows[i];
		lua_createtable(L, 0, 10);
		lua_pushstring(L, r->label); lua_setfield(L, -2, "label");
		lua_pushstring(L, r->kind < 5 ? kinds[r->kind] : ""); lua_setfield(L, -2, "kind");
		lua_pushboolean(L, r->enabled); lua_setfield(L, -2, "enabled");
		lua_pushboolean(L, r->marked); lua_setfield(L, -2, "marked");
		lua_pushstring(L, r->value); lua_setfield(L, -2, "text");
		set_int(L, "field", r->field);   /* a typed field: 1, 2 while typed into */
		lua_pushstring(L, r->option); lua_setfield(L, -2, "option");
		lua_pushstring(L, r->action); lua_setfield(L, -2, "action");
		set_int(L, "value", bust_option_page_value(pg, i));
		lua_pushboolean(L, r->slider); lua_setfield(L, -2, "slider");
		lua_pushboolean(L, r->listed); lua_setfield(L, -2, "listed");   /* the engine's setting: stepped left / right round its values */
		set_int(L, "count", r->listed ? bust_page_value_count(r->option) : r->choice_count);
		lua_createtable(L, r->choice_count, 0);
		for (int c = 0; c < r->choice_count; c++) {
			lua_pushstring(L, r->choices[c]); lua_rawseti(L, -2, c + 1);
		}
		lua_setfield(L, -2, "choices");
		lua_rawseti(L, -2, i + 1);
	}
	lua_setfield(L, -2, "rows");
	lua_setfield(L, -2, "page");
}
static void set_num(lua_State *const L, char const *const k, lua_Number const v) { lua_pushnumber(L, v); lua_setfield(L, -2, k); }

static void push_vec(lua_State *const L, char const *const k, f32 const x, f32 const y, f32 const z)
{
	lua_createtable(L, 3, 0);
	lua_pushnumber(L, x); lua_rawseti(L, -2, 1);
	lua_pushnumber(L, y); lua_rawseti(L, -2, 2);
	lua_pushnumber(L, z); lua_rawseti(L, -2, 3);
	lua_setfield(L, -2, k);
}

static int l_state(lua_State *const L)
{
	bust_auto_view const *const v = A.view;
	lua_createtable(L, 0, 4);
	if (!v) {
		return 1;
	}
	set_int(L, "loop", v->loop);
	lua_pushstring(L, v->screen ? v->screen : "");
	lua_setfield(L, -2, "screen");
	if (v->menu) {
		lua_createtable(L, 0, 2);
		lua_pushstring(L, v->menu);
		lua_setfield(L, -2, "name");
		set_int(L, "cursor", v->menu_cursor + 1);
		set_int(L, "bottom", v->menu_bottom);
		set_int(L, "last_y", v->menu_last_y);
		lua_setfield(L, -2, "menu");
	}
	if (v->select) {
		lua_createtable(L, 0, 3);
		set_int(L, "slot", v->select_slot);
		set_int(L, "opponent", v->select_opponent);
		set_int(L, "top", v->select_top);
		lua_pushboolean(L, v->select_tutorial); lua_setfield(L, -2, "tutorial");
		lua_pushboolean(L, v->select_roulette); lua_setfield(L, -2, "roulette");
		lua_setfield(L, -2, "select");
	}
	if (v->tutorial) {
		lua_createtable(L, 0, 6);
		set_int(L, "page", v->tutorial->page);
		set_int(L, "need", v->tutorial->need);
		set_int(L, "fade", v->tutorial->fade);
		set_int(L, "part", v->tutorial->part);
		set_int(L, "hud", v->tutorial->hud);
		lua_pushboolean(L, v->tutorial->frozen); lua_setfield(L, -2, "frozen");
		lua_setfield(L, -2, "tutorial");
	}
	if (v->versus) {
		lua_createtable(L, 0, 4);
		set_int(L, "phase", v->versus_phase);
		set_int(L, "stage", v->versus_stage);
		set_int(L, "hold", v->versus_hold);
		lua_pushboolean(L, v->versus_tag);
		lua_setfield(L, -2, "tag");
		lua_setfield(L, -2, "versus");
	}
	if (v->battle) {
		bust_battle_state const *const b = v->battle;
		lua_createtable(L, 0, 8);
		set_int(L, "tick", b->clock.tick);
		lua_pushnumber(L, (lua_Number)b->render_sub); lua_setfield(L, -2, "sub");   /* the part of a tick past it the scene was drawn at */
		set_int(L, "pad", (lua_Integer)b->pad_held);   /* the human's held pad bits the battle samples (game/matcher.h BUST_PAD_*) */
		set_int(L, "phase", b->phase);
		set_int(L, "stage", b->stage);
		lua_pushboolean(L, b->free_play);
		lua_setfield(L, -2, "free_play");
		set_int(L, "beat", b->ctx.beat_counter);
		set_int(L, "gate", b->ctx.gate);
		set_int(L, "fin_state", b->fin_state);
		lua_pushboolean(L, b->fin_due); lua_setfield(L, -2, "fin_due");
		lua_pushboolean(L, bust_battle_hud_on(b)); lua_setfield(L, -2, "hud");   /* the HUD's gate (the settings may hide it still) */
		set_int(L, "cd_state", b->cd_state);   /* the continue countdown: 1 counting, 2 GAME OVER, 3 done, 4 the loss prompt asks */
		set_int(L, "cd_step", b->cd_step);     /* its steps left (a digit is 50) */
		set_int(L, "phase", (lua_Integer)b->phase);
		set_int(L, "result", b->result);
		lua_createtable(L, 2, 0);
		for (int p = 0; p < 2; p++) {
			lua_createtable(L, 0, 8);
			set_int(L, "dancer", b->ctx.moveset[p]);
			set_int(L, "score", b->ctx.score[p]);
			set_int(L, "gauge", b->ctx.gauge[p]);
			set_int(L, "level", b->ctx.ps[p].level);
			set_int(L, "attacks", b->ctx.ps[p].energy);
			set_int(L, "combo", b->ctx.ps[p].combo);
			set_int(L, "clip", b->dancer[p].clip);
			set_int(L, "fx", b->fx[p].rec[9].fading);   /* the effect on the dancer (0 none, 1 the hit's orbit; game/fx.h) */
			push_vec(L, "pos", (f32)b->dancer[p].pos[0], (f32)b->dancer[p].pos[1], (f32)b->dancer[p].pos[2]);
			lua_createtable(L, b->hud_count[p], 0);   /* the prompt rows: each a list of step bytes (game/matcher.h) */
			for (int row = 0; row < b->hud_count[p]; row++) {
				bust_steps const *const st = &b->hud[p][row].steps;
				lua_createtable(L, st->len, 0);
				for (int i = 0; i < st->len; i++) {
					lua_pushinteger(L, st->step[i]);
					lua_rawseti(L, -2, i + 1);
				}
				lua_rawseti(L, -2, row + 1);
			}
			lua_setfield(L, -2, "rows");
			lua_rawseti(L, -2, p + 1);
		}
		lua_setfield(L, -2, "players");
		lua_setfield(L, -2, "battle");
	}
	if (v->setup && v->r) {
		/* what is held: state().held.round, .textures (the renderer's slots), .instances (the scripts' instances alive),
		 * .scripts and .script_pool (the content's Lua state: its heap as the collector counts it, and the slabs its
		 * small blocks come from, in KiB) */
		lua_createtable(L, 0, 5);
		set_int(L, "instances", bust_host_instances());
		lua_pushboolean(L, bust_setup_round_held(v->setup));
		lua_setfield(L, -2, "round");
		set_int(L, "textures", bust_gfx_texture_slots((bust_renderer const *)v->r));
		lua_State *const content = bust_host_state();
		set_int(L, "scripts", content ? lua_gc(content, LUA_GCCOUNT, 0) : 0);
		set_int(L, "script_pool", (lua_Integer)(bust_script_pool_bytes(bust_content_runtime()) >> 10));
		lua_setfield(L, -2, "held");
	}
	if (v->setup) {
		lua_createtable(L, 0, 3);
		push_vec(L, "eye", v->setup->placement.eye.x, v->setup->placement.eye.y, v->setup->placement.eye.z);
		push_vec(L, "target", v->setup->placement.target.x, v->setup->placement.target.y, v->setup->placement.target.z);
		set_num(L, "roll", v->setup->placement.roll);
		lua_setfield(L, -2, "camera");
	}
	lua_pushboolean(L, v->help);
	lua_setfield(L, -2, "help");
	set_int(L, "cheevos", v->cheevos);
	set_int(L, "pass_us", v->pass_us);
	set_int(L, "micros", (lua_Integer)v->micros);
	if (v->page) {
		push_page(L, (bust_option_page const *)v->page);
	}
	if (v->shader_test) {
		static char const *const stages[] = { "loading", "without", "compiling", "with", "done", "failed" };
		bust_shader_test const *const t = v->shader_test;
		lua_createtable(L, 0, 5);
		lua_pushstring(L, t->stage >= 0 && t->stage < BUST_ARRAY_LEN(stages) ? stages[t->stage] : ""); lua_setfield(L, -2, "stage");
		set_int(L, "permille", t->permille);
		set_int(L, "fps_with", t->fps_with);
		set_int(L, "fps_without", t->fps_without);
		lua_pushboolean(L, t->slow); lua_setfield(L, -2, "slow");
		lua_setfield(L, -2, "shader_test");
	}
	lua_createtable(L, v->touch_count, 1);
	lua_pushboolean(L, v->touch_shown);
	lua_setfield(L, -2, "shown");
	for (int i = 0; i < v->touch_count; i++) {
		lua_createtable(L, 0, 5);
		lua_pushstring(L, v->touch[i].name);
		lua_setfield(L, -2, "name");
		set_int(L, "x", v->touch[i].x); set_int(L, "y", v->touch[i].y); set_int(L, "w", v->touch[i].w); set_int(L, "h", v->touch[i].h);
		lua_rawseti(L, -2, i + 1);
	}
	if (v->touch_screen) {   /* the touch buttons' space: the output's whole extent, in the drawing space */
		lua_createtable(L, 0, 4);
		set_int(L, "x", v->screen_x0); set_int(L, "y", v->screen_y0); set_int(L, "w", v->screen_x1 - v->screen_x0); set_int(L, "h", v->screen_y1 - v->screen_y0);
		lua_setfield(L, -2, "screen");
	}
	lua_setfield(L, -2, "touch");
	lua_createtable(L, 0, BUST_GROUP_COUNT);
	for (int g = 0; v->r && g < BUST_GROUP_COUNT; g++) {
		bust_gfx_measure m;
		if (!bust_gfx_measured((bust_renderer const *)v->r, g, &m)) {
			continue;
		}
		lua_createtable(L, 0, 7);
		lua_pushnumber(L, m.x0); lua_setfield(L, -2, "x0");
		lua_pushnumber(L, m.y0); lua_setfield(L, -2, "y0");
		lua_pushnumber(L, m.x1); lua_setfield(L, -2, "x1");
		lua_pushnumber(L, m.y1); lua_setfield(L, -2, "y1");
		lua_pushnumber(L, m.sx / m.count); lua_setfield(L, -2, "cx");
		lua_pushnumber(L, m.sy / m.count); lua_setfield(L, -2, "cy");
		set_int(L, "n", m.count);
		lua_setfield(L, -2, bust_gfx_group_names[g]);
	}
	lua_setfield(L, -2, "draw");
	return 1;
}

static int l_expect(lua_State *const L)
{
	if (!lua_toboolean(L, 1)) {
		A.failures++;
		bust_errorf("auto: FAIL: %s\n", luaL_optstring(L, 2, "expectation"));
	}
	return 0;
}

static int l_log(lua_State *const L)
{
	int const n = lua_gettop(L);   /* before the buffer, which may use a stack slot */
	luaL_Buffer b;
	luaL_buffinit(L, &b);
	for (int i = 1; i <= n; i++) {
		if (i > 1) {
			luaL_addchar(&b, ' ');
		}
		luaL_tolstring(L, i, NULL);
		luaL_addvalue(&b);
	}
	luaL_pushresult(&b);
	bust_errorf("auto: %s\n", lua_tostring(L, -1));
	return 0;
}

/* shot(path): this loop's picture, once drawn, as a PNG */
static int l_shot(lua_State *const L)
{
	snprintf(A.in.shot, sizeof A.in.shot, "%s", luaL_checkstring(L, 1));
	return 0;
}

static int l_quit(lua_State *const L)
{
	A.in.quit = true;
	A.wait = 1;
	return lua_yield(L, 0);
}

/* wait_until in Lua: it yields between the checks */
static char const WAIT_UNTIL[] =
	"function wait_until(f, n) n = n or 3000; for _ = 1, n do if f(state()) then return true end; wait(1) end;"
	" return f(state()) end";

bool bust_auto_start(char const *const path)
{
	memset(&A, 0, sizeof A);
	blob file;
	if (!path || !blob_read_file(&file, path)) {
		bust_errorf("auto: cannot open %s\n", path ? path : "(null)"); return false;
	}
	A.s = bust_script_create(NULL, 0);
	if (!A.s) {
		blob_free(&file); return false;
	}
	lua_State *const L = bust_script_state(A.s);
	static luaL_Reg const fns[] = {
		{ "wait", l_wait }, { "press", l_press }, { "hold", l_hold }, { "release", l_release }, { "key", l_key }, { "type", l_type }, { "console", l_console }, { "env", l_env }, { "touch", l_touch }, { "lift", l_lift },
		{ "state", l_state }, { "expect", l_expect }, { "log", l_log }, { "quit", l_quit }, { "shot", l_shot },
		{ "page_open", l_page_open }, { "page_tab", l_page_tab }, { "page_point", l_page_point }, { "page_choose", l_page_choose },
		{ "page_close", l_page_close }, { "page_slide", l_page_slide }, { NULL, NULL },
	};
	for (luaL_Reg const *r = fns; r->name; r++) {
		lua_pushcfunction(L, r->func); lua_setglobal(L, r->name);
	}
	if (!bust_script_run_string(A.s, WAIT_UNTIL, "=wait_until")) {
		blob_free(&file); return false;
	}
	A.co = lua_newthread(L);
	lua_setglobal(L, "__auto_thread");   /* anchored against the collector */
	char name[600];
	snprintf(name, sizeof name, "@%s", path);
	int const loaded = luaL_loadbuffer(A.co, (char const *)file.data, file.size, name);
	blob_free(&file);   /* the chunk holds its own copy */
	if (loaded != LUA_OK) {
		bust_errorf("auto: %s\n", lua_tostring(A.co, -1));
		return false;
	}
	A.active = true;
	A.wait = 0;
	return true;
}

bool bust_auto_active(void) { return A.active; }
bool bust_auto_touches(void) { return A.active && A.touched; }
int bust_auto_failures(void) { return A.failures; }

void bust_auto_step(bust_auto_view const *const view, bust_auto_input *const out)
{
	memset(out, 0, sizeof *out);
	if (!A.active) {
		return;
	}
	A.view = view;
	if (A.wait > 0) {
		A.wait--;
		if (A.wait > 0) {
			out->held = A.held; return;
		}
	}
	memset(&A.in, 0, sizeof A.in);
	int nres = 0;
	int rc = lua_resume(A.co, NULL, 0, &nres);
	if (rc == LUA_OK || rc == LUA_YIELD) {
		lua_pop(A.co, nres);   /* after an error the count takes in the message, read below */
	}
	if (rc == LUA_OK) {
		A.in.quit = true;   /* the script ended: so does the run */
	} else if (rc != LUA_YIELD) {
		bust_errorf("auto: %s\n", lua_tostring(A.co, -1));
		A.failures++;
		A.active = false;
		A.in.quit = true;
	}
	*out = A.in;
	out->held |= A.held | A.in.pressed;
	if (A.in.quit) {
		A.active = false;
	}
}
