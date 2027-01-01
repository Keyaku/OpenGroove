/* ui_style.c — see ui_style.h. */
#include "ui_style.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lauxlib.h"
#include "lua.h"

#include "../app/look.h"
#include "../app/translate.h"
#include "../app/ui_record.h"
#include "../app/ui_tree.h"
#include "../game/matcher.h"
#include "api.h"
#include "api_list.h"
#include "host.h"

static bust_lst_row const *g_row;   /* the row being drawn: the functions below do nothing without one */
static char const *g_kind;          /* its widget's function */
static char const *kind_name(void) { return g_kind ? g_kind : "row"; }

static int arg(lua_State *const L, int const i) { return (int)luaL_checknumber(L, i); }

static int need_row(lua_State *const L) { return g_row ? 0 : luaL_error(L, "bust.ui draws in a style's functions alone"); }

/* ── A row's drawing, kept ────────────────────────────────────────────────── */

/* A style's function does not draw: what it asks of the engine and what it draws are noted, in order, and the row is drawn
 * from the notes when it returns. The notes are kept with the row it was given, and while the next draws give the same row
 * and every question noted still has the answer noted, the row is drawn from them again without the function (the row's y
 * left out: the drawing moves with it). So a function's drawing must depend only on its row and on what bust.ui answers.
 *
 * An operation is a head word (its kind, its numbers' count, its text's words), the numbers, the text. A question's numbers
 * are its arguments, then its answer. */
typedef enum {
	Q_LOOK, Q_HAS, Q_CELL, Q_WIDTH, Q_FIT, Q_ICON, Q_TICK,
	D_SPRITE, D_PIECES, D_PICTURE, D_FILL, D_PILL, D_SECTION, D_TEXT, D_ICON, D_TAP_CHOICE, D_TAP_BUTTON, D_TAP_SLIDER, D_TAP_ROW, D_TAP_SWIPE, D_ROLE, D_CLIP_X,
	OP_KINDS, DRAWS = D_SPRITE
} op_kind;
enum { ROW_WORDS = 1024, ROW_KEY = 512, ROW_SLOTS = 24, FIT_WORDS = 12, ANSWER = BUST_LOOK_VALUES };
typedef struct { s32 w[ROW_WORDS]; int n; bool whole; } op_list;   /* whole: every operation of the call is in it */

/* a question's arguments among its numbers */
static u8 const Q_ARGS[DRAWS] = { [Q_LOOK] = 1, [Q_HAS] = 2, [Q_CELL] = 1, [Q_WIDTH] = 1, [Q_FIT] = 2, [Q_ICON] = 1, [Q_TICK] = 0 };
/* a drawing's numbers that are a y (bit i: number i) */
static u16 const Y_NUMBERS[OP_KINDS] = { [D_SPRITE] = 1 << 4, [D_PIECES] = 1 << 1, [D_PICTURE] = 1 << 3, [D_FILL] = 1 << 1, [D_PILL] = 1 << 1, [D_SECTION] = 1 << 1,
	[D_TEXT] = 1 << 1, [D_ICON] = 1 << 2, [D_TAP_CHOICE] = 1 << 2 | 1 << 4, [D_TAP_BUTTON] = 1 << 2 | 1 << 4, [D_TAP_SLIDER] = 1 << 2 | 1 << 3,
	[D_TAP_ROW] = 1 << 1 | 1 << 3, [D_TAP_SWIPE] = 1 << 1 | 1 << 3 };

static int op_kind_of(s32 const head) { return head & 255; }
static int op_numbers(s32 const head) { return head >> 8 & 255; }
static int op_text_words(s32 const head) { return head >> 16; }
static char const *op_text(s32 const *const op) { return op_text_words(op[0]) ? (char const *)&op[1 + op_numbers(op[0])] : NULL; }
static int op_words(s32 const head) { return 1 + op_numbers(head) + op_text_words(head); }

static bool op_note(op_list *const o, int const kind, s32 const *const numbers, int const n, char const *const text)
{
	size_t const len = text ? strlen(text) + 1 : 0;
	int const tw = (int)((len + 3) / 4);
	if (len > 4 * ROW_WORDS || o->n + 1 + n + tw > ROW_WORDS) {
		return false;
	}
	s32 *const op = &o->w[o->n];
	op[0] = kind | n << 8 | tw << 16;
	memcpy(op + 1, numbers, (size_t)n * sizeof *numbers);
	if (tw) {
		op[n + tw] = 0;
		memcpy(op + 1 + n, text, len);
	}
	o->n += 1 + n + tw;
	return true;
}

static void op_draw(int const kind, s32 const *const a, char const *const s)
{
	switch (kind) {
	case D_SPRITE: bust_lst_sprite(a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7], a[8], a[9]); break;
	case D_PIECES: bust_lst_pieces(s, a[0], a[1]); break;
	case D_PICTURE: bust_lst_picture(a[0], a[1], a[2], a[3]); break;
	case D_FILL: bust_lst_fill(a[0], a[1], a[2], a[3], (u32)a[4]); break;
	case D_PILL: bust_lst_pill(a[0], a[1], a[2], a[3], (u32)a[4]); break;
	case D_SECTION: bust_lst_section(a[0], a[1], a[2], a[3]); break;
	case D_TEXT: bust_lst_text(s, a[0], a[1], a[2], a[3]); break;
	case D_ICON: bust_lst_icon(a[0], a[1], a[2]); break;
	case D_TAP_CHOICE: bust_lst_tap_choice(a[0], a[1], a[2], a[3], a[4]); break;
	case D_TAP_BUTTON: bust_lst_tap_button((u32)a[0], a[1], a[2], a[3], a[4]); break;
	case D_TAP_SLIDER: bust_lst_tap_slider(a[0], a[1], a[2], a[3], a[4]); break;
	case D_TAP_ROW: bust_lst_tap_row(a[0], a[1], a[2], a[3]); break;
	case D_TAP_SWIPE: bust_lst_tap_swipe(a[0], a[1], a[2], a[3]); break;
	case D_ROLE: bust_ui_set_role(kind_name(), s, a[0] != 0, (unsigned)a[1]); break;
	case D_CLIP_X: bust_lst_clip_x(a[0], a[1]); break;
	default: break;
	}
}

/* Operation op's numbers, a drawing's y `dy` further down. */
static void op_moved(s32 const *const op, int const dy, s32 *const out)
{
	int const n = op_numbers(op[0]);
	unsigned const ys = Y_NUMBERS[op_kind_of(op[0])];
	for (int i = 0; i < n && i < ANSWER + 2; i++) {
		out[i] = op[1 + i] + (ys >> i & 1 ? dy : 0);
	}
}

/* Draws the list's drawings, dy further down than noted. */
static void ops_draw(op_list const *const o, int const dy)
{
	for (int at = 0; at < o->n; at += op_words(o->w[at])) {
		s32 const *const op = &o->w[at];
		if (op_kind_of(op[0]) >= DRAWS) {
			s32 a[ANSWER + 2] = { 0 };
			op_moved(op, dy, a);
			op_draw(op_kind_of(op[0]), a, op_text(op));
		}
	}
}

/* The answer to a question now, into out (ANSWER numbers at most); how many. */
static int answer(int const kind, s32 const *const a, char const *const s, s32 *const out)
{
	switch (kind) {
	case Q_LOOK: {
		s16 const *const v = bust_lst_look(s);
		for (int i = 0; i < a[0]; i++) {
			out[i] = v ? v[i] : 0;
		}
		return a[0];
	}
	case Q_HAS: out[0] = bust_lst_has(a[0], a[1]); return 1;
	case Q_CELL: out[0] = bust_lst_cell(a[0]); return 1;
	case Q_WIDTH: out[0] = bust_lst_width(s, a[0]); return 1;
	case Q_FIT: {
		char cut[4 * FIT_WORDS] = { 0 };
		bust_lst_fit(s, a[0], a[1], cut, sizeof cut);
		memcpy(out, cut, sizeof cut);
		return FIT_WORDS;
	}
	case Q_ICON: out[0] = bust_fe_icon_width(a[0]); return 1;
	case Q_TICK: out[0] = (s32)g_row->ticks; return 1;
	default: return 0;
	}
}

/* Whether every question of the list still has the answer noted. */
static bool ops_hold(op_list const *const o)
{
	for (int at = 0; at < o->n; at += op_words(o->w[at])) {
		s32 const *const op = &o->w[at];
		int const kind = op_kind_of(op[0]);
		if (kind < DRAWS) {
			s32 now[ANSWER];
			int const args = Q_ARGS[kind], n = answer(kind, op + 1, op_text(op), now);
			if (n != op_numbers(op[0]) - args || memcmp(now, op + 1 + args, (size_t)n * sizeof *now)) {
				return false;
			}
		}
	}
	return true;
}

/* Whether two lists are the same operations, a's drawings dy further down. */
static bool ops_same(op_list const *const a, op_list const *const b, int const dy)
{
	if (a->n != b->n) {
		return false;
	}
	for (int at = 0; at < a->n; at += op_words(a->w[at])) {
		s32 const *const p = &a->w[at], *const q = &b->w[at];
		s32 moved[ANSWER + 2];
		int const n = op_numbers(p[0]);
		op_moved(p, dy, moved);
		if (p[0] != q[0] || memcmp(moved, q + 1, (size_t)n * sizeof *moved) || memcmp(p + 1 + n, q + 1 + n, (size_t)op_text_words(p[0]) * sizeof *p)) {
			return false;
		}
	}
	return true;
}

static op_list *g_ops;   /* the list the function being called notes into */

/* Notes an operation. A list that is full is drawn and begun again (the row is then drawn by its function every time); one
 * operation too long for a list is drawn at once. */
static void note(int const kind, s32 const *const numbers, int const n, char const *const text)
{
	if (op_note(g_ops, kind, numbers, n, text)) {
		return;
	}
	ops_draw(g_ops, 0);
	g_ops->n = 0;
	g_ops->whole = false;
	if (!op_note(g_ops, kind, numbers, n, text) && kind >= DRAWS) {
		op_draw(kind, numbers, text);
	}
}

/* Asks a question whose arguments are q's first numbers (and `text`): its answer after them, noted. */
static s32 const *ask(int const kind, s32 *const q, char const *const text)
{
	int const args = Q_ARGS[kind];
	note(kind, q, args + answer(kind, q, text, q + args), text);
	return q + args;
}

static int f_ui_look(lua_State *const L)
{
	need_row(L);
	char const *const key = luaL_checkstring(L, 1);
	s32 q[1 + ANSWER] = { (s32)luaL_optinteger(L, 2, 1) };
	luaL_argcheck(L, q[0] > 0 && q[0] <= BUST_LOOK_VALUES, 2, "too many numbers");
	luaL_checkstack(L, q[0], NULL);
	s32 const *const v = ask(Q_LOOK, q, key);
	for (int i = 0; i < q[0]; i++) {
		lua_pushinteger(L, v[i]);
	}
	return q[0];
}

static int f_ui_has(lua_State *const L)
{
	need_row(L);
	s32 q[2 + ANSWER] = { arg(L, 1), arg(L, 2) };
	lua_pushboolean(L, ask(Q_HAS, q, NULL)[0]);
	return 1;
}

static int f_ui_sprite(lua_State *const L)
{
	need_row(L);
	s32 const a[] = { arg(L, 1), arg(L, 2), arg(L, 3), arg(L, 4), arg(L, 5), arg(L, 6), arg(L, 7), arg(L, 8), arg(L, 9), (s32)luaL_optinteger(L, 10, 0x80) };
	note(D_SPRITE, a, BUST_ARRAY_LEN(a), NULL);
	return 0;
}

static int f_ui_pieces(lua_State *const L)
{
	need_row(L);
	s32 const a[] = { arg(L, 2), arg(L, 3) };
	note(D_PIECES, a, BUST_ARRAY_LEN(a), luaL_checkstring(L, 1));
	return 0;
}

static int f_ui_picture(lua_State *const L)
{
	need_row(L);
	s32 const a[] = { arg(L, 1), arg(L, 2), arg(L, 3), arg(L, 4) };
	note(D_PICTURE, a, BUST_ARRAY_LEN(a), NULL);
	return 0;
}

static int f_ui_fill(lua_State *const L)
{
	need_row(L);
	s32 const a[] = { arg(L, 1), arg(L, 2), arg(L, 3), arg(L, 4), (s32)(u32)luaL_checkinteger(L, 5) };
	note(D_FILL, a, BUST_ARRAY_LEN(a), NULL);
	return 0;
}

static int f_ui_pill(lua_State *const L)
{
	need_row(L);
	s32 const a[] = { arg(L, 1), arg(L, 2), arg(L, 3), arg(L, 4), (s32)(u32)luaL_optinteger(L, 5, 0) };
	note(D_PILL, a, BUST_ARRAY_LEN(a), NULL);
	return 0;
}

static int f_ui_section(lua_State *const L)
{
	need_row(L);
	s32 const a[] = { arg(L, 1), arg(L, 2), arg(L, 3), (s32)luaL_optinteger(L, 4, 0x80) };
	note(D_SECTION, a, BUST_ARRAY_LEN(a), NULL);
	return 0;
}

/* a font the menus have: 0..3 */
static int font_arg(lua_State *const L, int const i)
{
	int const font = arg(L, i);
	luaL_argcheck(L, font >= 0 && font <= 3, i, "a font is 0 to 3");
	return font;
}

static int f_ui_text(lua_State *const L)
{
	need_row(L);
	s32 const a[] = { arg(L, 2), arg(L, 3), font_arg(L, 4), (s32)luaL_optinteger(L, 5, 0) };
	note(D_TEXT, a, BUST_ARRAY_LEN(a), luaL_checkstring(L, 1));
	return 0;
}

static int f_ui_cell(lua_State *const L)
{
	need_row(L);
	s32 q[1 + ANSWER] = { font_arg(L, 1) };
	lua_pushinteger(L, ask(Q_CELL, q, NULL)[0]);
	return 1;
}

static int f_ui_width(lua_State *const L)
{
	need_row(L);
	char const *const s = luaL_checkstring(L, 1);
	s32 q[1 + ANSWER] = { font_arg(L, 2) };
	lua_pushinteger(L, ask(Q_WIDTH, q, s)[0]);
	return 1;
}

static int f_ui_fit(lua_State *const L)
{
	need_row(L);
	char const *const s = luaL_checkstring(L, 1);
	s32 q[2 + ANSWER] = { arg(L, 2), font_arg(L, 3) };
	lua_pushstring(L, (char const *)ask(Q_FIT, q, s));
	return 1;
}

static int f_ui_tick(lua_State *const L)
{
	need_row(L);
	s32 q[ANSWER];
	lua_pushinteger(L, (lua_Integer)(u32)ask(Q_TICK, q, NULL)[0]);
	return 1;
}

/* "confirm" or "stop" */
static bool button_arg(lua_State *const L)
{
	static char const *const names[] = { "confirm", "stop", NULL };
	return luaL_checkoption(L, 1, NULL, names) == 1;
}

static int f_ui_icon(lua_State *const L)
{
	need_row(L);
	s32 q[1 + ANSWER] = { button_arg(L) ? BUST_FE_ICON_STOP : BUST_FE_ICON_CONFIRM };
	int const w = ask(Q_ICON, q, NULL)[0];
	if (w && (lua_isnone(L, 4) || lua_toboolean(L, 4))) {
		s32 const a[] = { q[0], arg(L, 2), arg(L, 3) };
		note(D_ICON, a, BUST_ARRAY_LEN(a), NULL);
	}
	lua_pushinteger(L, w);
	return 1;
}

static int f_ui_tap_choice(lua_State *const L)
{
	need_row(L);
	s32 const a[] = { arg(L, 1) - 1, arg(L, 2), arg(L, 3), arg(L, 4), arg(L, 5) };
	note(D_TAP_CHOICE, a, BUST_ARRAY_LEN(a), NULL);
	return 0;
}

static int f_ui_tap_button(lua_State *const L)
{
	need_row(L);
	s32 const a[] = { button_arg(L) ? BUST_PAD_TRIANGLE : BUST_PAD_CROSS, arg(L, 2), arg(L, 3), arg(L, 4), arg(L, 5) };
	note(D_TAP_BUTTON, a, BUST_ARRAY_LEN(a), NULL);
	return 0;
}

static int f_ui_tap_slider(lua_State *const L)
{
	need_row(L);
	s32 const a[] = { arg(L, 1), arg(L, 2), arg(L, 3), arg(L, 4), arg(L, 5) };
	note(D_TAP_SLIDER, a, BUST_ARRAY_LEN(a), NULL);
	return 0;
}

static int f_ui_tap_row(lua_State *const L)
{
	need_row(L);
	s32 const a[] = { arg(L, 1), arg(L, 2), arg(L, 3), arg(L, 4) };
	note(D_TAP_ROW, a, BUST_ARRAY_LEN(a), NULL);
	return 0;
}

static int f_ui_tap_swipe(lua_State *const L)
{
	need_row(L);
	s32 const a[] = { arg(L, 1), arg(L, 2), arg(L, 3), arg(L, 4) };
	note(D_TAP_SWIPE, a, BUST_ARRAY_LEN(a), NULL);
	return 0;
}

static int f_ui_clip(lua_State *const L)
{
	need_row(L);
	s32 const a[] = { (s32)luaL_optinteger(L, 1, 0), (s32)luaL_optinteger(L, 2, 0) };
	note(D_CLIP_X, a, BUST_ARRAY_LEN(a), NULL);
	return 0;
}

/* ui.role(name[, centred[, width[, height]]]): width and height "fixed", "content", "shared" or "fill" (ui_record.h
 * bust_ui_size); a width without a height is FIXED high. */
static int f_ui_role(lua_State *const L)
{
	need_row(L);
	static char const *const sizes[] = { "fixed", "content", "shared", "fill", NULL };
	unsigned const w = lua_isnoneornil(L, 3) ? BUST_UI_UNSET : bust_ui_size_of(sizes[luaL_checkoption(L, 3, NULL, sizes)]);
	unsigned const h = lua_isnoneornil(L, 4) ? (w ? BUST_UI_FIXED : BUST_UI_UNSET) : bust_ui_size_of(sizes[luaL_checkoption(L, 4, NULL, sizes)]);
	s32 const a[] = { lua_toboolean(L, 2), (s32)BUST_UI_SIZE(w, h) };
	note(D_ROLE, a, BUST_ARRAY_LEN(a), luaL_checkstring(L, 1));
	return 0;
}

/* ── The row's layout tree (app/ui_tree.h): one a style's call, begun before it ───────────────────────────── */

enum { STYLE_BOXES = 64 };
static bust_ui_box g_box[STYLE_BOXES];
static bust_ui_tree g_tree;
static bool g_laid;   /* the tree laid out: ui.box reads it; the next ui.open begins another */

/* A box table's names (its fields', then each field's words), interned in the state once and anchored in its registry, so
 * a name read from a table is one of these pointers (Lua's short strings are interned): matched by address. Made ready
 * before a style's function is called. */
static char const *const NAMES[] = {
	"dir", "width", "height", "w", "h", "pad", "gap", "align_x", "align_y", "float", "ax", "ay", "fx", "fy", "dx", "dy", "scroll", "share", "clip",
	"row", "column",                                          /* dir */
	"unset", "fixed", "content", "shared", "fill",            /* width, height (ui_record.h bust_ui_size) */
	"start", "centre", "centre_up", "middle", "end",          /* align_x, align_y */
	"flow", "parent", "root",                                 /* float */
	"left", "centre", "right",                                /* ax */
	"top", "centre", "bottom",                                /* ay */
};
enum { DIR, WIDTH, HEIGHT, W, H, PAD, GAP, ALIGN_X, ALIGN_Y, FLOAT, AX, AY, FX, FY, DX, DY, SCROLL, SHARE, CLIP, KEYS };
enum { DIRS = KEYS, SIZES = DIRS + 2, ALIGNS = SIZES + 5, FLOATS = ALIGNS + 5, XS = FLOATS + 3, YS = XS + 3, NAME_COUNT = YS + 3 };
_Static_assert(BUST_ARRAY_LEN(NAMES) == NAME_COUNT, "the names and their places");
static char const *g_name[NAME_COUNT];
static lua_State *g_names_in;
static char const g_names_key;

static void names_ready(lua_State *const L)
{
	bool const anchored = lua_rawgetp(L, LUA_REGISTRYINDEX, &g_names_key) == LUA_TTABLE;
	lua_pop(L, 1);
	if (anchored && g_names_in == L) {
		return;
	}
	lua_createtable(L, NAME_COUNT, 0);
	for (int i = 0; i < NAME_COUNT; i++) {
		g_name[i] = lua_pushstring(L, NAMES[i]);
		lua_rawseti(L, -2, i + 1);
	}
	lua_rawsetp(L, LUA_REGISTRYINDEX, &g_names_key);
	g_names_in = L;
}

/* The value on the stack's top, field `k` of a box: one of the n names from `from` (its place among them). */
static int name_of(lua_State *const L, char const *const k, int const from, int const n)
{
	char const *const s = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : NULL;
	for (int i = 0; s && i < n; i++) {
		if (s == g_name[from + i]) {
			return i;
		}
	}
	return luaL_error(L, "ui box: %s = %s is not one of its names", k, s ? s : luaL_typename(L, -1));
}

static int whole(lua_State *const L, char const *const k)
{
	int ok = 0;
	lua_Integer const v = lua_tointegerx(L, -1, &ok);
	return ok ? (int)v : luaL_error(L, "ui box: %s is not a whole number", k);
}

/* A box's table: dir ("row", "column"); width, height (a size's name; neither: the content, at least w and h); w, h; pad
 * (a number, or {left, right, top, bottom}); gap; align_x, align_y; float ("parent", "root") with ax, ay ("left" "centre"
 * "right", "top" "centre" "bottom") and fx, fy; dx, dy; scroll; share; clip. Only the fields it has are read (a walk of
 * the table); another field is an error. */
static bust_ui_box box_of(lua_State *const L)
{
	luaL_checktype(L, 1, LUA_TTABLE);
	bust_ui_box b = { 0 };
	int rw = BUST_UI_UNSET, rh = BUST_UI_UNSET, ax = 0, ay = 0;
	lua_pushnil(L);
	while (lua_next(L, 1)) {
		char const *const k = lua_type(L, -2) == LUA_TSTRING ? lua_tostring(L, -2) : NULL;
		int key = -1;
		for (int i = 0; k && i < KEYS && key < 0; i++) {
			key = k == g_name[i] ? i : -1;
		}
		switch (key) {
		case DIR: b.dir = (u8)name_of(L, k, DIRS, 2); break;
		case WIDTH: rw = name_of(L, k, SIZES, 5); break;
		case HEIGHT: rh = name_of(L, k, SIZES, 5); break;
		case W: b.min_w = (s16)whole(L, k); break;
		case H: b.min_h = (s16)whole(L, k); break;
		case PAD:
			if (lua_istable(L, -1)) {
				for (int i = 0; i < 4; i++) {
					lua_rawgeti(L, -1, i + 1);
					b.pad[i] = (s16)(lua_isnil(L, -1) ? 0 : whole(L, k));
					lua_pop(L, 1);
				}
			} else {
				b.pad[0] = b.pad[1] = b.pad[2] = b.pad[3] = (s16)whole(L, k);
			}
			break;
		case GAP: b.gap = (s16)whole(L, k); break;
		case ALIGN_X: b.align_x = (u8)name_of(L, k, ALIGNS, 5); break;
		case ALIGN_Y: b.align_y = (u8)name_of(L, k, ALIGNS, 5); break;
		case FLOAT: b.floating = (u8)name_of(L, k, FLOATS, 3); break;
		case AX: ax = name_of(L, k, XS, 3); break;
		case AY: ay = name_of(L, k, YS, 3); break;
		case FX: b.fx = (s16)whole(L, k); break;
		case FY: b.fy = (s16)whole(L, k); break;
		case DX: b.dx = (s16)whole(L, k); break;
		case DY: b.dy = (s16)whole(L, k); break;
		case SCROLL: b.scroll = (s16)whole(L, k); break;
		case SHARE: b.share = (u8)whole(L, k); break;
		case CLIP: b.flags = lua_toboolean(L, -1) ? BUST_UI_CLIP : 0; break;
		default: luaL_error(L, "ui box: no field %s", k ? k : "that is not a name"); break;
		}
		lua_pop(L, 1);
	}
	b.size = (u8)BUST_UI_SIZE(rw, rh);
	b.anchor = (u8)BUST_UI_ANCHOR(ax, ay);
	return b;
}

static int f_ui_open(lua_State *const L)
{
	need_row(L);
	if (g_laid) {
		bust_ui_tree_begin(&g_tree, g_box, STYLE_BOXES);
		g_laid = false;
	}
	bust_ui_box b = box_of(L);
	if (!lua_isnoneornil(L, 2)) {   /* w and h given: in place of the table's (one table for boxes of a shape) */
		b.min_w = (s16)luaL_checkinteger(L, 2);
	}
	if (!lua_isnoneornil(L, 3)) {
		b.min_h = (s16)luaL_checkinteger(L, 3);
	}
	int const i = bust_ui_open(&g_tree, b);
	if (i < 0) {
		return luaL_error(L, "ui.open: more than %d boxes", STYLE_BOXES);
	}
	lua_pushinteger(L, i);
	return 1;
}

static int f_ui_close(lua_State *const L)
{
	need_row(L);
	luaL_argcheck(L, !g_laid && g_tree.open >= 0, 1, "no box open");
	bust_ui_close(&g_tree);
	return 0;
}

static int f_ui_leaf(lua_State *const L)
{
	int const n = f_ui_open(L);
	bust_ui_close(&g_tree);
	return n;
}

static int f_ui_layout(lua_State *const L)
{
	need_row(L);
	luaL_argcheck(L, g_tree.open < 0, 1, "a box is still open");
	lua_pushboolean(L, bust_ui_tree_run(&g_tree, arg(L, 1), arg(L, 2), arg(L, 3), arg(L, 4)));
	g_laid = true;
	return 1;
}

static int f_ui_box(lua_State *const L)
{
	need_row(L);
	lua_Integer const i = luaL_checkinteger(L, 1);
	luaL_argcheck(L, g_laid && i >= 0 && i < g_tree.count, 1, "no such box laid out");
	bust_ui_box const *const b = &g_box[i];
	lua_pushinteger(L, b->x);
	lua_pushinteger(L, b->y);
	lua_pushinteger(L, b->w);
	lua_pushinteger(L, b->h);
	return 4;
}

void bust_ui_api_install(lua_State *const L)
{
	static bust_api_reg const REGS[] = {
#define BUST_API(o, t, n, f, a, d) BUST_API_REG_IF_UI_##o(t, n, f)
		BUST_API_LIST   /* script/api_list.h */
#undef BUST_API
	};
	bust_api_register(L, REGS, BUST_ARRAY_LEN(REGS));
}

/* ── The modules ──────────────────────────────────────────────────────────── */

static char g_failed[24];         /* the style that failed, plain until another content is loaded */
static lua_State *g_failed_in;

static void fail(lua_State *const L, char const *const name)
{
	bust_errorf("styles/%s.lua: %s\n", name, lua_tostring(L, -1) ? lua_tostring(L, -1) : "an error");
	snprintf(g_failed, sizeof g_failed, "%s", name);
	g_failed_in = L;
}

/* The module's table on the stack's top; false (nothing pushed) when there is none. */
static bool push_module(lua_State *const L, char const *const name)
{
	if (!L || !name || !name[0] || (g_failed_in == L && !strcmp(g_failed, name))) {
		return false;
	}
	int const top = lua_gettop(L);
	char path[40];
	snprintf(path, sizeof path, "styles.%s", name);
	luaL_getsubtable(L, LUA_REGISTRYINDEX, LUA_LOADED_TABLE);
	if (lua_getfield(L, -1, path) == LUA_TTABLE) {   /* loaded already */
		lua_remove(L, -2);
		return true;
	}
	lua_settop(L, top);
	lua_getglobal(L, "require");
	lua_pushstring(L, path);
	if (lua_pcall(L, 1, 1, 0) == LUA_OK && lua_istable(L, -1)) {
		return true;
	}
	if (lua_type(L, -1) != LUA_TSTRING) {
		lua_pushstring(L, "the module must return a table");
	}
	fail(L, name);
	lua_settop(L, top);
	return false;
}

bool bust_style_gap(char const *const name, int *const gap)
{
	lua_State *const L = bust_host_state();
	int const top = L ? lua_gettop(L) : 0;
	if (!push_module(L, name)) {
		return false;
	}
	bool const has = lua_getfield(L, -1, "gap") == LUA_TNUMBER;
	*gap = has ? (int)lua_tointeger(L, -1) : 0;
	lua_settop(L, top);
	return has;
}

int bust_style_units(char const *const name, int const span, int const dx, int const label_w, int const label_w1, int const value_w,
	int const slide_w)
{
	lua_State *const L = bust_host_state();
	int const top = L ? lua_gettop(L) : 0;
	if (!push_module(L, name)) {
		return 1;
	}
	int units = 1;
	if (lua_getfield(L, -1, "units") == LUA_TFUNCTION) {
		static char const key;   /* the page's table, kept from call to call */
		if (lua_rawgetp(L, LUA_REGISTRYINDEX, &key) != LUA_TTABLE) {
			lua_pop(L, 1);
			lua_newtable(L);
			lua_pushvalue(L, -1);
			lua_rawsetp(L, LUA_REGISTRYINDEX, &key);
		}
		bust_host_set_i(L, "span", span);
		bust_host_set_i(L, "dx", dx);
		bust_host_set_i(L, "label_w", label_w);
		bust_host_set_i(L, "label_w1", label_w1);
		bust_host_set_i(L, "value_w", value_w);
		bust_host_set_i(L, "slide_w", slide_w);
		if (lua_pcall(L, 1, 1, 0) != LUA_OK) {
			fail(L, name);
		} else {
			units = lua_tointeger(L, -1) == 2 ? 2 : 1;
		}
	}
	lua_settop(L, top);
	return units;
}

bool bust_style_ready(char const *const name)
{
	lua_State *const L = bust_host_state();
	if (!push_module(L, name)) {
		return false;
	}
	lua_pop(L, 1);
	return true;
}

static char const *kind_of(bust_fe_list_row const *const row)
{
	static bust_fe_widget const plain;
	bust_fe_widget const *const w = row->widget ? row->widget : &plain;
	switch (w->kind) {
	case BUST_FE_WIDGET_LEGEND: return "legend";
	case BUST_FE_WIDGET_SLIDER: return "slider";
	case BUST_FE_WIDGET_PICK: return "pick";
	case BUST_FE_WIDGET_CHOICES: return w->choice_count > 0 ? "choices" : "value";
	default: return row->heading ? "heading" : row->value ? "value" : "button";
	}
}

/* The row as a style's function is given it: its fields' names and values, the texts translated (NULL or empty: nil). */
static char const *const TEXTS[] = { "kind", "label", "value", "badge", "text", "play", "stop" };
static char const *const FLAGS[] = { "selected", "enabled", "marked", "playing" };
static char const *const NUMBERS[] = { "y", "x0", "x1", "pitch", "units", "label_w", "label_w1", "value_w", "value_w1", "slide_w", "slide_w1", "permille", "colour", "count", "choice",
	"pictures", "badge_u", "badge_v", "badge_w", "badge_h" };
typedef struct {
	char const *text[BUST_ARRAY_LEN(TEXTS)];
	bool flag[BUST_ARRAY_LEN(FLAGS)];
	s32 number[BUST_ARRAY_LEN(NUMBERS)];   /* y first: the one a kept drawing does not depend on */
	bust_fe_widget const *widget;          /* its choices */
} row_fields;

static void fields_of(bust_lst_row const *const d, char const *const kind, row_fields *const f)
{
	static bust_fe_widget const plain;
	bust_fe_list_row const *const row = d->row;
	bust_fe_widget const *const w = row->widget ? row->widget : &plain;
	s16 const *const art = w->badge_art;
	*f = (row_fields){
		.text = { kind, row->label, row->value, w->badge ? bust_tr(w->badge) : NULL, w->text && w->text[0] ? bust_tr(w->text) : NULL, w->play ? bust_tr(w->play) : NULL,
			w->stop ? bust_tr(w->stop) : NULL },
		.flag = { d->selected, row->enabled, row->marked, w->playing },
		.number = { d->y, d->x0, d->x1, d->pitch, d->units, d->label_w, d->label_w1, d->value_w, d->value_w1, d->slide_w, d->slide_w1, w->permille, (s32)w->colour, w->choice_count,
			w->choice + 1, w->art_count, art ? art[0] : 0, art ? art[1] : 0, art ? art[2] : 0, art ? art[3] : 0 },
		.widget = w,
	};
}

/* The row's table, one kept from call to call and filled again (no garbage a call), left on the stack. */
static void push_row(lua_State *const L, row_fields const *const f)
{
	static char const key;
	if (lua_rawgetp(L, LUA_REGISTRYINDEX, &key) != LUA_TTABLE) {
		lua_pop(L, 1);
		lua_newtable(L);
		lua_newtable(L);
		lua_setfield(L, -2, "choices");
		lua_pushvalue(L, -1);
		lua_rawsetp(L, LUA_REGISTRYINDEX, &key);
	}
	for (int i = 0; i < BUST_ARRAY_LEN(TEXTS); i++) {
		if (f->text[i] && f->text[i][0]) {
			lua_pushstring(L, f->text[i]);
		} else {
			lua_pushnil(L);
		}
		lua_setfield(L, -2, TEXTS[i]);
	}
	for (int i = 0; i < BUST_ARRAY_LEN(FLAGS); i++) {
		lua_pushboolean(L, f->flag[i]);
		lua_setfield(L, -2, FLAGS[i]);
	}
	for (int i = 0; i < BUST_ARRAY_LEN(NUMBERS); i++) {
		bust_host_set_i(L, NUMBERS[i], f->number[i]);
	}
	lua_getfield(L, -1, "choices");
	for (int i = 0; i < f->widget->choice_count; i++) {
		lua_pushstring(L, bust_tr(f->widget->choices[i]));
		lua_rawseti(L, -2, i + 1);
	}
	lua_pop(L, 1);
}

/* What a row's kept drawing is for: the content and the function it was drawn by and every field of the row but its y. */
typedef struct { u8 b[ROW_KEY]; int n; bool whole; } row_key;

static void key_bytes(row_key *const k, void const *const p, size_t const n)
{
	if (k->n + n > sizeof k->b) {
		k->whole = false;
		return;
	}
	memcpy(k->b + k->n, p, n);
	k->n += (int)n;
}

static void key_text(row_key *const k, char const *const s) { key_bytes(k, s ? s : "", s ? strlen(s) + 1 : 1); }

/* The key of the row for the function on the stack's top, its module under it. */
static void key_of(lua_State *const L, row_fields const *const f, row_key *const k)
{
	void const *const by[] = { L, lua_topointer(L, -2), lua_topointer(L, -1) };
	int const generation = bust_content_generation();
	k->n = 0;
	k->whole = true;
	key_bytes(k, by, sizeof by);
	key_bytes(k, &generation, sizeof generation);
	key_bytes(k, f->flag, sizeof f->flag);
	key_bytes(k, f->number + 1, sizeof f->number - sizeof f->number[0]);
	for (int i = 0; i < BUST_ARRAY_LEN(TEXTS); i++) {
		key_text(k, f->text[i]);
	}
	for (int i = 0; i < f->widget->choice_count; i++) {
		key_text(k, bust_tr(f->widget->choices[i]));
	}
}

typedef struct { op_list ops; u8 key[ROW_KEY]; int key_n, y; bool kept, drawn; } kept_row;
static kept_row *g_kept[ROW_SLOTS];   /* by the row's index, each made when a row first takes it */

void bust_style_reset(void)
{
	g_failed[0] = 0;
	for (int i = 0; i < ROW_SLOTS; i++) {
		bust_free(g_kept[i]);
		g_kept[i] = NULL;
	}
}

/* Calls the function on the stack's top with the row, noting into k->ops; false when it failed (reported). */
static bool call_row(lua_State *const L, char const *const name, row_fields const *const f, kept_row *const k)
{
	k->ops.n = 0;
	k->ops.whole = true;
	k->y = f->number[0];
	k->kept = false;
	g_ops = &k->ops;
	names_ready(L);
	push_row(L, f);
	bust_ui_tree_begin(&g_tree, g_box, STYLE_BOXES);
	g_laid = false;
	bool const ok = lua_pcall(L, 1, 1, 0) == LUA_OK;
	g_ops = NULL;
	if (ok) {
		k->drawn = !(lua_isboolean(L, -1) && !lua_toboolean(L, -1));
	} else {
		fail(L, name);
	}
	return ok;
}

/* Whether a row drawn from its kept drawing is checked against its function's: as told, else as BUST_STRICT_DATA says. */
static int g_check = -1;
void bust_style_set_check(bool const on) { g_check = on; }
static bool checked(void)
{
	if (g_check < 0) {
		char const *const v = getenv("BUST_STRICT_DATA");
		g_check = v && v[0] && v[0] != '0';
	}
	return g_check > 0;
}

bool bust_style_row(char const *const name, bust_lst_row const *const row)
{
	lua_State *const L = bust_host_state();
	int const top = L ? lua_gettop(L) : 0;
	if (!push_module(L, name)) {
		return false;
	}
	char const *const kind = kind_of(row->row);
	bool drawn = false;
	if (lua_getfield(L, -1, kind) == LUA_TFUNCTION) {
		row_fields f;
		row_key key;
		fields_of(row, kind, &f);
		key_of(L, &f, &key);
		static kept_row again;
		kept_row **const slot = &g_kept[(unsigned)row->index % ROW_SLOTS];
		if (!*slot) {
			*slot = bust_calloc(1, sizeof **slot);
		}
		kept_row *const k = *slot ? *slot : &again;
		k->kept = k->kept && *slot;
		g_row = row;
		g_kind = kind;
		bust_ui_set_role(kind, NULL, false, 0);
		bool ok = true;
		if (k->kept && k->key_n == key.n && !memcmp(k->key, key.b, (size_t)key.n) && ops_hold(&k->ops)) {
			if (checked()) {   /* the function's drawing now against the one kept */
				lua_pushvalue(L, -1);
				ok = call_row(L, name, &f, &again);
				if (ok && !(again.ops.whole && again.drawn == k->drawn && ops_same(&k->ops, &again.ops, again.y - k->y))) {
					lua_pushfstring(L, "%s drew a row differently for the same row and the same answers", kind);
					fail(L, name);
					ok = false;
				}
			}
		} else {   /* another row, or an answer changed: drawn by its function, and kept */
			ok = call_row(L, name, &f, k);
			k->kept = ok && k->ops.whole && key.whole;
			k->key_n = key.n;
			memcpy(k->key, key.b, (size_t)key.n);
		}
		if (ok && k->drawn) {
			ops_draw(&k->ops, row->y - k->y);
			bust_lst_clip_x(0, 0);   /* a row's clip ends with it */
			drawn = true;
		}
		bust_ui_set_role(NULL, NULL, false, 0);
		g_row = NULL;
	}
	lua_settop(L, top);
	return drawn;
}
