/* objects.c — see objects.h. */
#include "objects.h"

/* The steps here are rounded one by one (the comment before plus_whole): no multiply and add fused into one rounding. */
#if defined(__clang__)
#pragma STDC FP_CONTRACT OFF
#elif defined(__GNUC__)
#pragma GCC optimize("fp-contract=off")
#endif

#include <math.h>
#include <stdatomic.h>
#include <stddef.h>
#include <string.h>

#include "lauxlib.h"
#include "lua.h"

#include "api.h"
#include "api_list.h"
#include "tick_blend.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846   /* strict C11 <math.h> does not define it; defined here */
#endif

static bust_obj_ctx X = { .inst = -1 };

void bust_objects_bind(bust_obj_ctx const *c) { X = *c; }

int bust_blend_named(char const *const b)
{
	return !b || !strcmp(b, "opaque") ? BUST_BLEND_OPAQUE : !strcmp(b, "additive") ? BUST_BLEND_ADDITIVE
		: !strcmp(b, "subtractive") ? BUST_BLEND_SUBTRACTIVE : !strcmp(b, "quarter") ? BUST_BLEND_QUARTER : BUST_BLEND_AVG;
}

mat4 bust_yaw_scale(vec3 const rest, s16 yaw, s64 const scale, s64 const dx, s64 const dz)
{
	f32 const k = (f32)scale / 4096.0f, a = (f32)yaw * (f32)(2.0 * M_PI / 4096.0);
	mat4 m = mat_identity();
	m.m[0][0] = cosf(a) * k; m.m[0][2] = sinf(a) * k;
	m.m[1][1] = k;
	m.m[2][0] = -sinf(a) * k; m.m[2][2] = cosf(a) * k;
	vec3 const t = v3(rest.x + (f32)dx, rest.y, rest.z + (f32)dz), rr = mat_transform_dir(m, rest);
	m.m[0][3] = t.x - rr.x; m.m[1][3] = t.y - rr.y; m.m[2][3] = t.z - rr.z;
	return m;
}

/* ---- the smoothing between ticks (STAGES.md "Smooth stage motion") --------------------------------------------------------
 * A record that moves keeps its state at the update before and the ticks of both updates; a draw between two ticks shows
 * it at w = (tick - pt + sub) / (pt - ppt) of the way from the one before to now, for a gap of one or two ticks and
 * 0 <= w < 1, else at its state now. A record placed anew (spawned) is not blended until it moves. */
#define NO_TICK 0xffffffffu

static u32 now_tick(void) { return X.b ? X.b->clock.tick : 0; }

/* The last weight worked out: a set's records mostly moved on the same two ticks (the draws are one thread's). With it,
 * the weight as a fraction num / 2^bits where it is one the whole numbers' sums hold (tick_blend.h). */
static struct { u32 pt, ppt, now; f32 sub; bool ok; f64 w; bool frac; u32 num; int bits; } g_blend = { NO_TICK, NO_TICK, 0, 0.0f, false, 0.0, false, 0, 0 };

static bool blend_w(u32 const pt, u32 const ppt, f64 *const w)
{
	if (!(X.sub > 0.0f) || pt == NO_TICK || ppt == NO_TICK) {
		return false;
	}
	u32 const now = now_tick();
	if (g_blend.pt != pt || g_blend.ppt != ppt || g_blend.now != now || g_blend.sub != X.sub) {
		s64 const gap = (s64)pt - (s64)ppt;
		f64 const v = gap < 1 || gap > 2 ? -1.0 : ((f64)((s64)now - (s64)pt) + (f64)X.sub) / (f64)gap;
		g_blend.pt = pt; g_blend.ppt = ppt; g_blend.now = now; g_blend.sub = X.sub;
		g_blend.ok = !(v >= 1.0 || v < 0.0);
		g_blend.w = v;
		g_blend.frac = g_blend.ok && bust_blend_frac((s64)now - (s64)pt, X.sub, gap, &g_blend.num, &g_blend.bits);
	}
	if (g_blend.ok) {
		*w = g_blend.w;
	}
	return g_blend.ok;
}

/* a + (b - a) * w as its numerator over 2^g_blend.bits, for the weight blend_w gave last: false where the doubles are
 * the way (the weight is no such fraction, or a or b is past the sums' range). */
static bool blend_mix(s64 const a, s64 const b, s64 *const n)
{
	if (!g_blend.frac || !bust_blend_within(a) || !bust_blend_within(b)) {
		return false;
	}
	*n = bust_blend_mix((s32)a, (s32)b, g_blend.num, g_blend.bits);
	return true;
}

/* The arithmetic below was written in doubles, many of its steps rounded to f32 on the way (the scripts' own steps).
 * Where a step's two operands are f32 values, the f32 operation gives the same bits as the double one rounded to f32: a
 * sum, difference, product, quotient or square root rounded twice is rounded once when the wider format has 2p + 2 bits
 * or more (53 >= 2 x 24 + 2). Such steps are worked in f32, one a statement (no multiply-add fused across them), and
 * whole numbers in integers: a machine whose floating-point hardware is single precision runs a routine for every double
 * operation. What is a double of its own (a point from a script, a blend between two ticks) stays one. */

/* (f32)((f64)a + (f64)n) for a whole n: the f32 sum when n is an f32 value. */
static f32 plus_whole(f32 const a, s64 const n)
{
	if (n > -0x1000000 && n < 0x1000000) {
		f32 const m = (f32)(s32)n;
		return a + m;
	}
	return (f32)((f64)a + (f64)n);
}

/* v * mul / div / t, each step truncated as in 64 bits: in 32 where v * mul fits. */
static s64 scaled_over(s64 const v, s32 const mul, s32 const div, s64 const t)
{
	if (v > -0x2000000 && v < 0x2000000 && t > 0 && t < 0x10000 && mul > 0 && mul <= 32) {
		return (s32)v * mul / div / (s32)t;
	}
	return v * mul / div / t;
}

/* last: the tick of its last move (billboard_spawn). icur, iprev: the two places as whole numbers, where all three of a
 * place's coordinates are (wcur, wprev; tick_blend.h): a script's are, mostly. */
typedef struct { f64 cur[3], prev[3]; u32 pt, ppt, last; s32 icur[3], iprev[3]; bool wcur, wprev; } obj_pos;

static void pos_now(obj_pos *const p, f64 const x, f64 const y, f64 const z)
{
	p->cur[0] = x; p->cur[1] = y; p->cur[2] = z;
	bool const wx = bust_blend_whole(x, &p->icur[0]), wy = bust_blend_whole(y, &p->icur[1]), wz = bust_blend_whole(z, &p->icur[2]);
	p->wcur = wx && wy && wz;
}

static void pos_place(obj_pos *const p, f64 const x, f64 const y, f64 const z) { pos_now(p, x, y, z); p->pt = now_tick(); p->ppt = NO_TICK; }

static void pos_move(obj_pos *const p, f64 x, f64 const y, f64 z)
{
	memcpy(p->prev, p->cur, sizeof p->cur);
	memcpy(p->iprev, p->icur, sizeof p->icur);
	p->wprev = p->wcur;
	p->ppt = p->pt;
	p->pt = p->last = now_tick();
	pos_now(p, x, y, z);
}

static void pos_drawn(obj_pos const *const p, f64 out[3])
{
	f64 w;
	if (!blend_w(p->pt, p->ppt, &w)) {
		memcpy(out, p->cur, sizeof p->cur); return;
	}
	for (int k = 0; k < 3; k++) {
		out[k] = p->prev[k] + (p->cur[k] - p->prev[k]) * w;
	}
}

enum { OBJ_RIGS = 8 };
/* ---- rigs ------------------------------------------------------------------------------------------------------------
 * A stage node's rest world W under yaw_scale(rest, yaw, scale, dx, dz) about its rest point (W's translation), the four
 * parameters smoothed between ticks (the turn the short way round, 4096 a turn; each drawn value truncated). A set in
 * the rig's frame takes its points through M x W with M's rotation and scale in place of W's; a set following the rig
 * is moved, between ticks, by how far the rig's origin (M's rest point, each coordinate truncated) moved from its state
 * on the tick. */
typedef struct { mat4 world; vec3 rest; s64 cur[4], prev[4]; u32 pt, ppt; mat4 frame; f64 shift[3]; } obj_rig;
static obj_rig g_rig[OBJ_RIGS];
static int g_rig_count;

static mat4 rig_matrix(obj_rig const *const g, bool const drawn)
{
	f64 w;
	if (!drawn || !blend_w(g->pt, g->ppt, &w)) {
		return bust_yaw_scale(g->rest, (s16)g->cur[0], g->cur[1], g->cur[2], g->cur[3]);
	}
	s64 d = (g->cur[0] - g->prev[0]) % 0x1000;
	if (d < 0) {
		d += 0x1000;
	}
	if (d > 0x800) {
		d -= 0x1000;
	}
	f64 yaw = fmod((f64)g->prev[0] + (f64)d * w, 4096.0);
	if (yaw < 0) {
		yaw += 4096.0;
	}
	f64 v[3];
	for (int k = 1; k < 4; k++) {
		v[k - 1] = trunc((f64)g->prev[k] + (f64)(g->cur[k] - g->prev[k]) * w);
	}
	return bust_yaw_scale(g->rest, (s16)(s64)trunc(yaw), (s64)v[0], (s64)v[1], (s64)v[2]);
}

/* the rig's frame and its origin's move as drawn in this draw */
static void rig_prepare(obj_rig *const g)
{
	mat4 const m = rig_matrix(g, true);
	g->frame = mat_mul(m, g->world);
	for (int r = 0; r < 3; r++) {
		for (int c = 0; c < 3; c++) {
			g->frame.m[r][c] = m.m[r][c];
		}
	}
	vec3 const a = mat_transform_point(m, g->rest), b = mat_transform_point(rig_matrix(g, false), g->rest);
	g->shift[0] = (f64)truncf(a.x) - (f64)truncf(b.x);
	g->shift[1] = (f64)truncf(a.y) - (f64)truncf(b.y);
	g->shift[2] = (f64)truncf(a.z) - (f64)truncf(b.z);
}

/* ---- the sets ---------------------------------------------------------------------------------------------------------- */
typedef struct {
	obj_pos p;
	s64 ang, ang_prev;           /* a turned set's: the turn, moved with the point */
	s64 ext[2], ext_prev[2];     /* a set with an extent rule's: the two extents, moved with the point (a swing set's angles) */
	s32 swing[4];                /* a swing set's: cx, cz, rx, rz */
	s32 kx, ky;                  /* the half sizes' numerators over the otz */
	s16 u, v, w, h, scale, tim, bias;
	u32 tex;
	u8 row, rgb[3], blend, on;
} bb_rec;
typedef struct {
	f32 p[4][3];                 /* the corners: the top edge's two, then the bottom edge's */
	f32 face[3];                 /* quad_face: drawn while the view's forward axis . face >= 0 */
	s16 u0, u1, v0, v1, bu0, bu1, tim;   /* bu0 / bu1: the u range when the quad turns away on screen (both -1: none) */
	u32 tex;
	u8 row, shade, blend, on, tinted, faced;
	u8 rgb[2][3];                /* quad_colours: the top edge's colour, the bottom edge's */
	/* quad_at: the corners, the colours and the face point at the move before, and the ticks of both moves */
	f32 prev_p[4][3], prev_face[3];
	u8 prev_rgb[2][3];
	u32 pt, ppt;
} quad_rec;
typedef struct {
	obj_pos a, b;
	u8 ca[3], cb[3], blend, on;
} line_rec;

typedef struct {
	f32 p[3][3];
	u8 rgb[3][3], edge[3], blend, on, has_edge;
} tri_rec;
typedef struct { f32 p[3]; u8 on; } flare_rec;
typedef struct { u8 on; } cone_rec;
enum { OBJ_BILLBOARDS, OBJ_QUADS, OBJ_LINES, OBJ_TRIS, OBJ_FLARES, OBJ_CONES };
enum { RIG_NONE, RIG_FRAME, RIG_FOLLOW };
enum { LINE_THIN, LINE_TAPER, QUAD_WORLD, QUAD_COLOUR };
enum { DEPTH_BINS, DEPTH_OT };
typedef struct {
	int kind, owner, n, bins, rig, rig_mode, style, depth;
	s32 width, turn, ext_mx, ext_div, ext_my, near, less;
	bool cull, tri, swing, camera, ext_scale, late;
	s32 light[3], threshold, radius, tilt, spin, base, wobble, wobble_div, step, fade, top, tier;
	f32 aspect;
	u8 colour[3], spot[3];
	s16 flip_du, flip_dv, flip_tim;   /* quads_flip: every quad's texels moved, and its TIM (-1 its own) */
	bool int_otz, floor_otz, error_test, bottom, whole, ray, f32_chain, min_otz, after;
	void *r;
} obj_set;
enum { OBJ_SETS = 32 };
static obj_set g_obj[OBJ_SETS];
static int g_obj_count;

void bust_objects_reset(void)
{
	for (int i = 0; i < g_obj_count; i++) {
		bust_free(g_obj[i].r);
	}
	memset(g_obj, 0, sizeof g_obj);
	g_obj_count = 0;
	memset(g_rig, 0, sizeof g_rig);
	g_rig_count = 0;
}

static size_t const REC_SIZE[] = { sizeof(bb_rec), sizeof(quad_rec), sizeof(line_rec), sizeof(tri_rec), sizeof(flare_rec), sizeof(cone_rec) };

/* the options: a number (the bins) or a table { bins, otz = "int", error = false, whole = true, depth = "ot", turn, extent,
 * anchor = "bottom", after = true, rig = h, follow = h, style = "taper", width, ray = true, visible = "nearer", f32 = true } */
static void set_options(lua_State *const L, int i, obj_set *const o)
{
	o->error_test = true;
	o->bins = -1;
	o->flip_tim = -1;
	o->near = 0x60;
	o->threshold = 0xf00; o->radius = 0x4000; o->tilt = 0x100; o->spin = 4; o->base = 0x200; o->wobble = 0x13; o->wobble_div = 32;
	o->step = 512; o->fade = 8; o->top = 4096 - 128; o->aspect = 1.6f;
	o->colour[0] = o->colour[1] = 0x60; o->colour[2] = 0; o->spot[0] = o->spot[1] = 0xc0; o->spot[2] = 0;
	if (lua_isinteger(L, i)) {
		o->bins = (int)lua_tointeger(L, i); return;
	}
	if (!lua_istable(L, i)) {
		return;
	}
	lua_getfield(L, i, "bins"); o->bins = (int)luaL_optinteger(L, -1, -1); lua_pop(L, 1);
	lua_getfield(L, i, "otz");
	o->int_otz = lua_isstring(L, -1) && !strcmp(lua_tostring(L, -1), "int");
	o->floor_otz = lua_isstring(L, -1) && !strcmp(lua_tostring(L, -1), "floor");
	lua_pop(L, 1);
	lua_getfield(L, i, "error");
	if (lua_isboolean(L, -1)) {
		o->error_test = lua_toboolean(L, -1);
	}
	lua_pop(L, 1);
	lua_getfield(L, i, "style");
	if (lua_isstring(L, -1)) {
		char const *const st = lua_tostring(L, -1);
		o->style = !strcmp(st, "taper") ? LINE_TAPER : !strcmp(st, "world") ? QUAD_WORLD : !strcmp(st, "colour") ? QUAD_COLOUR : LINE_THIN;
	}
	lua_pop(L, 1);
	lua_getfield(L, i, "width"); o->width = (s32)luaL_optinteger(L, -1, 0); lua_pop(L, 1);
	lua_getfield(L, i, "depth"); o->depth = lua_isstring(L, -1) && !strcmp(lua_tostring(L, -1), "ot") ? DEPTH_OT : DEPTH_BINS; lua_pop(L, 1);
	lua_getfield(L, i, "turn"); o->turn = (s32)luaL_optinteger(L, -1, 0); lua_pop(L, 1);
	lua_getfield(L, i, "camera"); o->camera = lua_toboolean(L, -1); lua_pop(L, 1);
	/* flares and cones */
	static struct { char const *k; size_t off; s32 def; } const NUM[] = {
		{ "threshold", offsetof(obj_set, threshold), 0xf00 }, { "radius", offsetof(obj_set, radius), 0x4000 },
		{ "tilt", offsetof(obj_set, tilt), 0x100 }, { "spin", offsetof(obj_set, spin), 4 }, { "base", offsetof(obj_set, base), 0x200 },
		{ "wobble", offsetof(obj_set, wobble), 0x13 }, { "wobble_div", offsetof(obj_set, wobble_div), 32 }, { "step", offsetof(obj_set, step), 512 },
		{ "fade", offsetof(obj_set, fade), 8 }, { "top", offsetof(obj_set, top), 4096 - 128 }, { "tier", offsetof(obj_set, tier), 0 } };
	for (size_t k = 0; k < sizeof NUM / sizeof NUM[0]; k++) {
		lua_getfield(L, i, NUM[k].k);
		if (lua_isinteger(L, -1)) {
			*(s32 *)((u8 *)o + NUM[k].off) = (s32)lua_tointeger(L, -1);
		}
		lua_pop(L, 1);
	}
	lua_getfield(L, i, "aspect");
	if (lua_isnumber(L, -1)) {
		o->aspect = (f32)lua_tonumber(L, -1);
	}
	lua_pop(L, 1);
	static struct { char const *k; size_t off; u8 d0, d1, d2; } const RGB[] = {
		{ "colour", offsetof(obj_set, colour), 0x60, 0x60, 0 }, { "spot", offsetof(obj_set, spot), 0xc0, 0xc0, 0 } };
	for (size_t k = 0; k < 2; k++) {
		u8 *c = (u8 *)o + RGB[k].off;
		if (lua_getfield(L, i, RGB[k].k) == LUA_TTABLE) {
			for (int j = 0; j < 3; j++) {
				lua_rawgeti(L, -1, j + 1); c[j] = (u8)lua_tointeger(L, -1); lua_pop(L, 1);
			}
		}
		lua_pop(L, 1);
	}
	if (lua_getfield(L, i, "light") == LUA_TTABLE) {
		for (int j = 0; j < 3; j++) {
			lua_rawgeti(L, -1, j + 1); o->light[j] = (s32)lua_tointeger(L, -1); lua_pop(L, 1);
		}
	}
	lua_pop(L, 1);
	lua_getfield(L, i, "late"); o->late = lua_toboolean(L, -1); lua_pop(L, 1);
	if (lua_getfield(L, i, "extent") == LUA_TSTRING) {
		o->ext_scale = !strcmp(lua_tostring(L, -1), "scale");
	} else if (lua_type(L, -1) == LUA_TTABLE) {
		lua_rawgeti(L, -1, 1); o->ext_mx = (s32)lua_tointeger(L, -1); lua_pop(L, 1);
		lua_rawgeti(L, -1, 2); o->ext_div = (s32)lua_tointeger(L, -1); lua_pop(L, 1);
		lua_rawgeti(L, -1, 3); o->ext_my = (s32)lua_tointeger(L, -1); lua_pop(L, 1);
		if (o->ext_div == 0) {
			o->ext_div = 1;
		}
	}
	lua_pop(L, 1);
	lua_getfield(L, i, "after"); o->after = lua_toboolean(L, -1); lua_pop(L, 1);
	lua_getfield(L, i, "near"); o->near = (s32)luaL_optinteger(L, -1, 0x60); lua_pop(L, 1);
	lua_getfield(L, i, "less"); o->less = (s32)luaL_optinteger(L, -1, 0); lua_pop(L, 1);
	lua_getfield(L, i, "cull"); o->cull = lua_toboolean(L, -1); lua_pop(L, 1);
	lua_getfield(L, i, "tri"); o->tri = lua_toboolean(L, -1); lua_pop(L, 1);
	lua_getfield(L, i, "swing"); o->swing = lua_toboolean(L, -1); lua_pop(L, 1);
	lua_getfield(L, i, "whole"); o->whole = lua_toboolean(L, -1); lua_pop(L, 1);
	lua_getfield(L, i, "ray"); o->ray = lua_toboolean(L, -1); lua_pop(L, 1);
	lua_getfield(L, i, "f32"); o->f32_chain = lua_toboolean(L, -1); lua_pop(L, 1);
	lua_getfield(L, i, "visible"); o->min_otz = lua_isstring(L, -1) && !strcmp(lua_tostring(L, -1), "nearer"); lua_pop(L, 1);
	lua_getfield(L, i, "anchor"); o->bottom = lua_isstring(L, -1) && !strcmp(lua_tostring(L, -1), "bottom"); lua_pop(L, 1);
	static char const *const rk[] = { "rig", "follow" };
	for (int k = 0; k < 2; k++) {
		lua_getfield(L, i, rk[k]);
		lua_Integer const h = lua_isinteger(L, -1) ? lua_tointeger(L, -1) : 0;
		lua_pop(L, 1);
		if (h >= 1 && h <= g_rig_count) {
			o->rig = (int)h - 1; o->rig_mode = k ? RIG_FOLLOW : RIG_FRAME;
		}
	}
}

/* a new set of n records, owned by the running instance: its handle, or nil */
static int obj_new(lua_State *const L, int const kind)
{
	lua_Integer const n = luaL_checkinteger(L, 1);
	if (X.inst < 0 || g_obj_count == OBJ_SETS || n < 1 || n > 4096) {
		lua_pushnil(L); return 1;
	}
	obj_set *const o = &g_obj[g_obj_count];
	memset(o, 0, sizeof *o);
	o->r = bust_calloc((size_t)n, REC_SIZE[kind]);
	if (!o->r) {
		lua_pushnil(L); return 1;
	}
	o->kind = kind;
	o->owner = X.inst;
	o->n = (int)n;
	for (lua_Integer k = 0; k < n; k++) {   /* never moved */
		if (kind == OBJ_BILLBOARDS) {
			bb_rec *b = (bb_rec *)o->r + k; b->p.pt = b->p.ppt = b->p.last = NO_TICK;
		} else if (kind == OBJ_LINES) {
			line_rec *const l = (line_rec *)o->r + k; l->a.pt = l->a.ppt = l->a.last = l->b.pt = l->b.ppt = l->b.last = NO_TICK;
		} else if (kind == OBJ_QUADS) {
			quad_rec *q = (quad_rec *)o->r + k; q->pt = q->ppt = NO_TICK;
		}
	}
	set_options(L, 2, o);
	lua_pushinteger(L, ++g_obj_count);
	return 1;
}

/* record i of set h (arguments 1 and 2), or NULL: a nil set (none made: no instance, a full table) changes nothing */
static void *obj_at(lua_State *const L, int const kind)
{
	lua_Integer const h = lua_tointegerx(L, 1, NULL), i = luaL_checkinteger(L, 2);
	if (h < 1 || h > g_obj_count || g_obj[h - 1].kind != kind || i < 1 || i > g_obj[h - 1].n) {
		return NULL;
	}
	return (u8 *)g_obj[h - 1].r + (size_t)(i - 1) * REC_SIZE[kind];
}

static f64 num(lua_State *const L, int i) { return (f64)luaL_checknumber(L, i); }

/* A draw's points go through one view: its matrix in the projection's integers is taken once a draw (bust_objects_draw)
 * where the projection keeps one, and a set whose records share points (a grid of quads: a tile's corners are its
 * neighbours') has each projected once, found again by its bits. */
enum { SEEN_POINTS = 64 };
typedef struct { u32 key[3], draw; bust_projected pr; } seen_point;
static struct { s32 im[3][4]; bool on; u32 draw; seen_point seen[SEEN_POINTS]; } g_view;

static void view_begin(void)
{
	g_view.on = bust_scene_view_im(X.s->scene, X.view, g_view.im);
	if (!++g_view.draw) {   /* the count came round: no point of an old draw is taken for this one's */
		memset(g_view.seen, 0, sizeof g_view.seen);
		g_view.draw = 1;
	}
}

/* bust_scene_project under the draw's view */
static void view_project(vec3 const at, bust_projected *const out)
{
	if (g_view.on) {
		bust_scene_project_im(X.s->scene, g_view.im, at, out);
	} else {
		bust_scene_project(X.s->scene, X.view, at, out);
	}
}

/* the same, of a point other records of the set may share */
static void view_project_shared(vec3 const at, bust_projected *const out)
{
	if (!g_view.on) {
		bust_scene_project(X.s->scene, X.view, at, out); return;
	}
	u32 key[3];
	memcpy(key, &at, sizeof key);
	seen_point *const sp = &g_view.seen[(key[0] * 0x9e3779b1u ^ key[1] * 0x85ebca6bu ^ key[2] * 0xc2b2ae35u) >> 26];
	if (sp->draw != g_view.draw || sp->key[0] != key[0] || sp->key[1] != key[1] || sp->key[2] != key[2]) {
		bust_scene_project_im(X.s->scene, g_view.im, at, &sp->pr);
		memcpy(sp->key, key, sizeof key);
		sp->draw = g_view.draw;
	}
	*out = sp->pr;
}

/* a set's point in the world as drawn (the record's own smoothing, then the rig's) */
static vec3 set_point(obj_set const *const o, f64 const p[3])
{
	if (o->rig_mode == RIG_FRAME) {
		return mat_transform_point(g_rig[o->rig].frame, v3((f32)p[0], (f32)p[1], (f32)p[2]));
	}
	if (o->rig_mode == RIG_FOLLOW) {
		f64 const *d = g_rig[o->rig].shift;
		return v3((f32)(p[0] + d[0]), (f32)(p[1] + d[1]), (f32)(p[2] + d[2]));
	}
	return v3((f32)p[0], (f32)p[1], (f32)p[2]);
}

/* set_point of a point kept in f32: a double made of an f32 and cut back to one is that f32 */
static vec3 set_point_f32(obj_set const *const o, f32 const p[3])
{
	if (o->rig_mode == RIG_FOLLOW) {   /* the rig's shift is a double's */
		f64 const c[3] = { p[0], p[1], p[2] };
		return set_point(o, c);
	}
	vec3 const at = v3(p[0], p[1], p[2]);
	return o->rig_mode == RIG_FRAME ? mat_transform_point(g_rig[o->rig].frame, at) : at;
}

/* a record's point as drawn: its own smoothing, in whole units (truncated) for a set that says so */
static void set_drawn(obj_set const *const o, obj_pos const *const p, f64 out[3])
{
	pos_drawn(p, out);
	if (o->whole) {
		for (int k = 0; k < 3; k++) {
			out[k] = trunc(out[k]);
		}
	}
}

/* A record's point as drawn in whole numbers, coordinate k being n[k] / 2^*bits: the value set_drawn's doubles hold,
 * exactly (tick_blend.h). False where the doubles are the way: a place that is not whole numbers, a set following a rig
 * (its shift is a double's), a truncated coordinate that is minus zero. */
static bool drawn_whole(obj_set const *const o, obj_pos const *const p, s64 n[3], int *const bits)
{
	if (o->rig_mode == RIG_FOLLOW || !p->wcur) {
		return false;
	}
	f64 w;
	if (!blend_w(p->pt, p->ppt, &w)) {
		n[0] = p->icur[0]; n[1] = p->icur[1]; n[2] = p->icur[2];
		*bits = 0;
		return true;
	}
	if (!p->wprev || !blend_mix(p->iprev[0], p->icur[0], &n[0]) || !blend_mix(p->iprev[1], p->icur[1], &n[1]) || !blend_mix(p->iprev[2], p->icur[2], &n[2])) {
		return false;
	}
	*bits = g_blend.bits;
	if (!o->whole) {
		return true;
	}
	for (int k = 0; k < 3; k++) {   /* towards zero */
		s64 const t = n[k] < 0 ? -bust_blend_floor(-n[k], g_blend.bits) : bust_blend_floor(n[k], g_blend.bits);
		if (!t && n[k] < 0) {
			return false;
		}
		n[k] = t;
	}
	*bits = 0;
	return true;
}

/* set_point of such a point: each coordinate the f32 the double's conversion gives. */
static vec3 whole_point(obj_set const *const o, s64 const n[3], int const bits)
{
	vec3 const at = bits ? v3(bust_blend_f32(n[0], bits), bust_blend_f32(n[1], bits), bust_blend_f32(n[2], bits))
		: v3((f32)(s32)n[0], (f32)(s32)n[1], (f32)(s32)n[2]);
	return o->rig_mode == RIG_FRAME ? mat_transform_point(g_rig[o->rig].frame, at) : at;
}

/* The original links a mesh's faces from the ordering table 0x60 slots back (draw_frame's `ot - 0x180`) and the engine sorts a
 * face on its bucket without that base, so a slot of the table itself lies 0x60 slots farther among the engine's faces
 * (.claude/docs/Rendering.md "The OT bucket and its ties"). */
enum { OT_FACE_BASE = 0x60 };

/* A set linked at its otz less `bins` slots of the ordering table: `bins - 0x60` slots nearer than a face of that depth
 * (three slots a depth unit; not past depth 0). A set without bins keeps the depth. */
static s32 nearer_bins(s32 const depth, int const bins)
{
	if (bins < 0) {
		return depth;
	}
	s32 const d = depth - (bins - OT_FACE_BASE) / 3;
	return d > 0 ? d : 0;
}
static bool otz_visible(f64 const otz) { return otz >= 0x60 && otz < 0x1060; }
static bool otz_shown(f32 const otz) { return otz >= 96.0f && otz < 4192.0f; }   /* the same of an otz still an f32 */

/* ---- rigs: the API ---- */

/* rig(node): a rig on the stage node's rest world, at yaw 0 and scale 0x1000; a handle, or nil */
static int f_rig(lua_State *const L)
{
	int const n = (int)luaL_checkinteger(L, 1);
	if (!X.s || !X.s->stage_loaded || n < 0 || n >= X.s->stage.mesh.node_count || g_rig_count == OBJ_RIGS) {
		lua_pushnil(L); return 1;
	}
	obj_rig *const g = &g_rig[g_rig_count];
	memset(g, 0, sizeof *g);
	g->world = X.s->stage.mesh.nodes[n].world;
	g->rest = mat_transform_point(g->world, v3(0, 0, 0));
	g->cur[1] = 0x1000;
	g->pt = g->ppt = NO_TICK;
	lua_pushinteger(L, ++g_rig_count);
	return 1;
}

/* rig_yaw_scale(rig, yaw, scale, dx, dz): the rig's parameters on this tick (the ones before kept for the draws between) */
static int f_rig_yaw_scale(lua_State *const L)
{
	lua_Integer const h = lua_tointegerx(L, 1, NULL);
	if (h < 1 || h > g_rig_count) {
		return 0;
	}
	obj_rig *const g = &g_rig[h - 1];
	memcpy(g->prev, g->cur, sizeof g->cur);
	g->ppt = g->pt;
	g->pt = now_tick();
	for (int k = 0; k < 4; k++) {
		g->cur[k] = (s64)luaL_checkinteger(L, 2 + k);
	}
	return 0;
}

/* ---- billboards ---- */

/* billboards(n[, opts]): a set of n billboards (all off) */
static int f_billboards(lua_State *const L) { return obj_new(L, OBJ_BILLBOARDS); }

/* billboard(set, i, x, y, z, u, v, w, h, scale, row, tim, texture, blend[, shade]): billboard i placed anew: at the point, the
 * texels (u, v) .. (u + w - 1, v + h - 1) of the stage TIM `tim` (-1: none) or `texture` (0: none: a flat colour) with CLUT
 * row `row`, half sizes w * scale * 0x20 / 5 by h * scale * 4 over the otz, shade 0x80 by default */
static int f_billboard(lua_State *const L)
{
	bb_rec *const r = (bb_rec *)obj_at(L, OBJ_BILLBOARDS);
	if (!r) {
		return 0;
	}
	pos_place(&r->p, num(L, 3), num(L, 4), num(L, 5));
	r->u = (s16)luaL_checkinteger(L, 6); r->v = (s16)luaL_checkinteger(L, 7);
	r->w = (s16)luaL_checkinteger(L, 8); r->h = (s16)luaL_checkinteger(L, 9);
	r->scale = (s16)luaL_checkinteger(L, 10);
	r->kx = (s32)((s64)r->w * r->scale * 0x20 / 5);
	r->ky = (s32)((s64)r->h * r->scale * 4);
	r->ang = r->ang_prev = 0;
	memset(r->ext, 0, sizeof r->ext);
	memset(r->ext_prev, 0, sizeof r->ext_prev);
	r->bias = 0;
	r->row = (u8)luaL_checkinteger(L, 11);
	r->tim = (s16)luaL_checkinteger(L, 12);
	r->tex = (u32)luaL_checkinteger(L, 13);
	r->blend = (u8)bust_blend_named(lua_tostring(L, 14));
	memset(r->rgb, (u8)luaL_optinteger(L, 15, 0x80), 3);
	r->on = 1;
	return 0;
}

/* billboard_at(set, i, x, y, z[, turn[, a, b]]): billboard i moved on this tick (drawn between its place before and this
 * one), and a turned set's turn and an extent set's two extents with it */
static int f_billboard_at(lua_State *const L)
{
	bb_rec *const r = (bb_rec *)obj_at(L, OBJ_BILLBOARDS);
	if (!r) {
		return 0;
	}
	pos_move(&r->p, num(L, 3), num(L, 4), num(L, 5));
	r->ang_prev = r->ang;
	if (!lua_isnoneornil(L, 6)) {
		r->ang = (s64)luaL_checkinteger(L, 6);
	}
	memcpy(r->ext_prev, r->ext, sizeof r->ext);
	if (!lua_isnoneornil(L, 7)) {
		r->ext[0] = (s64)luaL_checkinteger(L, 7); r->ext[1] = (s64)luaL_checkinteger(L, 8);
	}
	return 0;
}

/* billboard_extent(set, i, a, b): an extent set's billboard i's extents, not blended (its place anew) */
static int f_billboard_extent(lua_State *const L)
{
	bb_rec *const r = (bb_rec *)obj_at(L, OBJ_BILLBOARDS);
	if (!r) {
		return 0;
	}
	r->ext[0] = r->ext_prev[0] = (s64)luaL_checkinteger(L, 3);
	r->ext[1] = r->ext_prev[1] = (s64)luaL_checkinteger(L, 4);
	return 0;
}

/* billboard_turn(set, i, turn): a turned set's billboard i's turn, not blended from the one before (its place anew) */
static int f_billboard_turn(lua_State *const L)
{
	bb_rec *const r = (bb_rec *)obj_at(L, OBJ_BILLBOARDS);
	if (r) {
		r->ang = r->ang_prev = (s64)luaL_checkinteger(L, 3);
	}
	return 0;
}

/* billboard_spawn(set, i, x, y, z[, turn[, a, b]]): billboard i placed anew (a spawn): not
 * blended to this place, but its next move (billboard_at) blended from it when that move comes 1 or 2 ticks after its
 * last one (a reused record's) */
static int f_billboard_spawn(lua_State *const L)
{
	bb_rec *const r = (bb_rec *)obj_at(L, OBJ_BILLBOARDS);
	if (!r) {
		return 0;
	}
	pos_now(&r->p, num(L, 3), num(L, 4), num(L, 5));
	r->p.ppt = NO_TICK;
	r->p.pt = r->p.last;
	if (!lua_isnoneornil(L, 6)) {
		r->ang = r->ang_prev = (s64)luaL_checkinteger(L, 6);
	}
	if (!lua_isnoneornil(L, 7)) {
		r->ext[0] = r->ext_prev[0] = (s64)luaL_checkinteger(L, 7); r->ext[1] = r->ext_prev[1] = (s64)luaL_checkinteger(L, 8);
	}
	return 0;
}

/* billboard_swing(set, i, cx, cz, rx, rz): a swing set's billboard i drawn at x = cx + rx sin(a) / 4096, z = cz + rz sin(b) /
 * 4096 (s16), a and b its extents as angles (blended between ticks the short way round, `turn` units a turn), y its own */
static int f_billboard_swing(lua_State *const L)
{
	bb_rec *const r = (bb_rec *)obj_at(L, OBJ_BILLBOARDS);
	if (r) {
		for (int k = 0; k < 4; k++) {
			r->swing[k] = (s32)luaL_checkinteger(L, 3 + k);
		}
	}
	return 0;
}

/* billboard_scale(set, i, scale): billboard i's scale (its half sizes from its texels' w and h, as billboard's) */
static int f_billboard_scale(lua_State *const L)
{
	bb_rec *const r = (bb_rec *)obj_at(L, OBJ_BILLBOARDS);
	if (!r) {
		return 0;
	}
	r->scale = (s16)luaL_checkinteger(L, 3);
	r->kx = (s32)((s64)r->w * r->scale * 0x20 / 5);
	r->ky = (s32)((s64)r->h * r->scale * 4);
	return 0;
}

/* billboard_cell(set, i, u, v, w, h): billboard i's texels (its half sizes again from its scale) */
static int f_billboard_cell(lua_State *const L)
{
	bb_rec *const r = (bb_rec *)obj_at(L, OBJ_BILLBOARDS);
	if (!r) {
		return 0;
	}
	r->u = (s16)luaL_checkinteger(L, 3); r->v = (s16)luaL_checkinteger(L, 4);
	r->w = (s16)luaL_checkinteger(L, 5); r->h = (s16)luaL_checkinteger(L, 6);
	r->kx = (s32)((s64)r->w * r->scale * 0x20 / 5);
	r->ky = (s32)((s64)r->h * r->scale * 4);
	return 0;
}

/* billboard_depth(set, i, less): a set with depth = "ot": billboard i drawn `less` bins nearer (at least bin 1) */
static int f_billboard_depth(lua_State *const L)
{
	bb_rec *const r = (bb_rec *)obj_at(L, OBJ_BILLBOARDS);
	if (r) {
		r->bias = (s16)luaL_checkinteger(L, 3);
	}
	return 0;
}

/* billboard_size(set, i, kx, ky): billboard i's half sizes kx / otz by ky / otz */
static int f_billboard_size(lua_State *const L)
{
	bb_rec *const r = (bb_rec *)obj_at(L, OBJ_BILLBOARDS);
	if (r) {
		r->kx = (s32)luaL_checkinteger(L, 3); r->ky = (s32)luaL_checkinteger(L, 4);
	}
	return 0;
}

/* billboard_colour(set, i, r, g, b): billboard i's colour (its four corners) */
static int f_billboard_colour(lua_State *const L)
{
	bb_rec *const r = (bb_rec *)obj_at(L, OBJ_BILLBOARDS);
	if (r) {
		for (int k = 0; k < 3; k++) {
			r->rgb[k] = (u8)luaL_checkinteger(L, 3 + k);
		}
	}
	return 0;
}

/* billboard_row(set, i, row): billboard i's CLUT row */
static int f_billboard_row(lua_State *const L)
{
	bb_rec *const r = (bb_rec *)obj_at(L, OBJ_BILLBOARDS);
	if (r) {
		r->row = (u8)luaL_checkinteger(L, 3);
	}
	return 0;
}

/* billboard_texture(set, i, tim, texture, blend): billboard i's stage TIM (-1: none) or texture, and its blend */
static int f_billboard_texture(lua_State *const L)
{
	bb_rec *const r = (bb_rec *)obj_at(L, OBJ_BILLBOARDS);
	if (!r) {
		return 0;
	}
	r->tim = (s16)luaL_checkinteger(L, 3);
	r->tex = (u32)luaL_checkinteger(L, 4);
	r->blend = (u8)bust_blend_named(lua_tostring(L, 5));
	return 0;
}

/* billboard_show(set, i, on): billboard i drawn or not, as it is */
static int f_billboard_show(lua_State *const L)
{
	bb_rec *const r = (bb_rec *)obj_at(L, OBJ_BILLBOARDS);
	if (r) {
		r->on = lua_toboolean(L, 3) ? 1 : 0;
	}
	return 0;
}

/* billboard_off(set, i): billboard i is not drawn */
static int f_billboard_off(lua_State *const L)
{
	bb_rec *const r = (bb_rec *)obj_at(L, OBJ_BILLBOARDS);
	if (r) {
		r->on = 0;
	}
	return 0;
}

static s64 lround_d(f64 x) { return x >= 0 ? (s64)floor(x + 0.5) : -(s64)floor(-x + 0.5); }

/* The sine of a 4096th of a turn times 4096, rounded: each angle's worked out once (a machine without double-precision
 * hardware spends thousands of instructions on one). An entry is the value + 0x2000, 0 not worked out yet; one store, so a
 * second thread's first use writes the same word. */
static s64 rsin(s64 a)
{
	static _Atomic u16 known[4096];
	u32 const i = (u32)(a & 0xfff);
	u16 const k = atomic_load_explicit(&known[i], memory_order_relaxed);
	if (k) {
		return (s64)k - 0x2000;
	}
	s64 const v = lround_d(sin((f64)i * M_PI / 2048.0) * 4096.0);
	atomic_store_explicit(&known[i], (u16)(v + 0x2000), memory_order_relaxed);
	return v;
}

/* the turn as drawn: between the one before and now the short way round (`turn` units a turn), floored */
static s64 drawn_turn(obj_set const *const o, bb_rec const *const r)
{
	f64 w;
	if (!blend_w(r->p.pt, r->p.ppt, &w)) {
		return r->ang;
	}
	s64 const n = o->turn;
	s64 d = (r->ang - r->ang_prev) % n;
	if (d < 0) {
		d += n;
	}
	if (2 * d > n) {
		d -= n;
	}
	s64 mixed;
	if (blend_mix(r->ang_prev, r->ang_prev + d, &mixed)) {
		return bust_blend_turn(mixed, g_blend.bits, n);
	}
	f64 v = fmod((f64)r->ang_prev + (f64)d * w, (f64)n);
	if (v < 0) {
		v += (f64)n;
	}
	return (s64)floor(v);
}

/* a swing set's angle k (its extent k) as drawn: the short way round, `turn` units a turn, truncated */
static s64 drawn_angle(obj_set const *const o, bb_rec const *const r, int k)
{
	f64 w;
	if (!blend_w(r->p.pt, r->p.ppt, &w)) {
		return r->ext[k];
	}
	s64 const n = o->turn ? o->turn : 0x1000;
	s64 d = (r->ext[k] - r->ext_prev[k]) % n;
	if (d < 0) {
		d += n;
	}
	if (2 * d > n) {
		d -= n;
	}
	s64 mixed;
	if (blend_mix(r->ext_prev[k], r->ext_prev[k] + d, &mixed)) {
		return bust_blend_turn(mixed, g_blend.bits, n);
	}
	f64 v = fmod((f64)r->ext_prev[k] + (f64)d * w, (f64)n);
	if (v < 0) {
		v += (f64)n;
	}
	return (s64)trunc(v);
}

/* an extent set's smoothed extent k as drawn, floored */
static s64 drawn_extent(bb_rec const *const r, int k)
{
	f64 w;
	if (!blend_w(r->p.pt, r->p.ppt, &w)) {
		return r->ext[k];
	}
	s64 mixed;
	if (blend_mix(r->ext_prev[k], r->ext[k], &mixed)) {
		return bust_blend_floor(mixed, g_blend.bits);
	}
	return (s64)floor((f64)r->ext_prev[k] + (f64)(r->ext[k] - r->ext_prev[k]) * w);
}

static s32 depth_ot(s64 otz);

/* camera = true: through the mesh projection under the stage camera (project_camera), kept when not behind and 0 < otz <
 * 0x1060 (the otz truncated), half sizes in integers over it (a scale extent: the smoothed scale, floored, times the
 * texels), x moved by half the frame's extra width through f32 (sx -+ hw, then + it), at 0x80035b50's bin */
static void draw_camera_billboard(obj_set const *const o, bb_rec const *const r, vec3 const at)
{
	bust_scene const *const sc = X.s->scene;
	bust_projected pr;
	sc->projection.project(&sc->projection, &sc->cam.view, at, &pr, sc->projection.user);
	f32 const tz = mat_transform_point(sc->cam.view, at).z / 4.0f;
	if (pr.behind || !(tz >= 1.0f) || !(tz < 4192.0f)) {   /* the otz truncated: 0 < t and t - 0x60 < 0x1000 */
		return;
	}
	s64 const t = (s32)tz;
	s64 const k = o->ext_scale ? drawn_extent(r, 0) : r->scale;
	s64 const hw = scaled_over((s64)r->w * k, 0x20, 5, t), hh = scaled_over((s64)r->h * k, 4, 1, t);
	s64 const ox_i = ((X.r ? bust_gfx_width(X.r) : 512) - 512) / 2;   /* half the extra width, truncated */
	f32 const x0 = plus_whole(plus_whole(pr.x, -hw), ox_i), x1 = plus_whole(plus_whole(pr.x, hw), ox_i);
	f32 const y0 = plus_whole(pr.y, -hh), y1 = plus_whole(pr.y, hh);
	f32 const x[4] = { x0, x1, x1, x0 }, y[4] = { y0, y0, y1, y1 };
	f32 const u[4] = { r->u, (f32)(r->u + r->w - 1), (f32)(r->u + r->w - 1), r->u }, v[4] = { r->v, r->v, (f32)(r->v + r->h - 1), (f32)(r->v + r->h - 1) };
	u8 rgb[4][3];
	for (int j = 0; j < 4; j++) {
		memcpy(rgb[j], r->rgb, 3);
	}
	s32 const d = depth_ot(t), depth[4] = { d, d, d, d };
	bust_scene_screen_poly(X.s->scene, X.r, 4, x, y, u, v, rgb, depth, r->tim, r->tex, r->row, r->blend);
}

/* the depth of 0x80035b50's slot (otz - 0x60, at least slot 1) among the engine's faces */
static s32 depth_ot(s64 const otz)
{
	s64 const slot = otz - 0x60 > 1 ? otz - 0x60 : 1;
	return (s32)(((slot + OT_FACE_BASE) * 4 * 0x155) >> 12);
}

/* billboard_draw (0x80036030), 0x80035b50 and the turned 0x80036c08: kept for 0x60 <= otz < 0x1060 (the view z / 4 as the
 * engine's f32) and, unless the set says otherwise, a centre without the GTE's error flag. Half sizes kx / otz by ky / otz,
 * each through f32 and truncated (otz = "floor": over the otz truncated first), or (otz = "int") over the otz truncated, in
 * integers; a turned set's corners
 * ((c w - s h) scale >> 12 << 5) / 5 / otz by ((s w + c h) scale >> 12 << 2) / otz and the same of -w, in integers; a
 * set anchored at the bottom spans 2 ky / otz up from the point. At the centre's depth moved by the set's `bins` (nearer_bins), or (depth =
 * "ot") 0x80035b50's bin of the otz less the billboard's own. */
static void draw_billboards(obj_set const *const o)
{
	for (int i = 0; i < o->n; i++) {
		bb_rec const *const r = &((bb_rec const *)o->r)[i];
		if (!r->on) {
			continue;
		}
		vec3 at;
		s64 pn[3];
		int pbits;
		if (!o->swing && drawn_whole(o, &r->p, pn, &pbits)) {
			at = whole_point(o, pn, pbits);
		} else {
			f64 p[3];
			set_drawn(o, &r->p, p);
			if (o->swing) {   /* x and z on the sines of the two angles as drawn */
				s64 const ax = drawn_angle(o, r, 0), az = drawn_angle(o, r, 1);
				p[0] = (f64)(s16)(r->swing[0] + (s64)r->swing[2] * rsin(ax) / 4096);
				p[2] = (f64)(s16)(r->swing[1] + (s64)r->swing[3] * rsin(az) / 4096);
			}
			at = set_point(o, p);
		}
		if (o->camera) {
			draw_camera_billboard(o, r, at); continue;
		}
		f32 const otz = bust_scene_view_otz(X.view, at);
		if (!otz_shown(otz)) {
			continue;
		}
		bust_projected pr;
		view_project(at, &pr);
		if (o->error_test && pr.flag_error) {
			continue;
		}
		s64 const t = (s32)otz;
		f32 x[4], y[4];
		if (o->turn) {
			s64 const a = drawn_turn(o, r), k = r->scale;
			s32 const c = (s32)rsin(a + 0x400), sn = (s32)rsin(a), w = r->w, h = r->h;
			s64 const x1 = scaled_over(((s64)(c * w - sn * h) * k) >> 12, 32, 5, t), y1 = scaled_over(((s64)(sn * w + c * h) * k) >> 12, 4, 1, t);
			s64 const x2 = scaled_over(((s64)(-c * w - sn * h) * k) >> 12, 32, 5, t), y2 = scaled_over(((s64)(-sn * w + c * h) * k) >> 12, 4, 1, t);
			x[0] = plus_whole(pr.x, -x1); x[1] = plus_whole(pr.x, -x2); x[2] = plus_whole(pr.x, x1); x[3] = plus_whole(pr.x, x2);
			y[0] = plus_whole(pr.y, -y1); y[1] = plus_whole(pr.y, -y2); y[2] = plus_whole(pr.y, y1); y[3] = plus_whole(pr.y, y2);
		} else {
			s64 kx = r->kx, ky = r->ky;
			if (o->ext_mx) {   /* the extents as drawn, floored, by the rule */
				kx = drawn_extent(r, 0) * o->ext_mx / o->ext_div;
				ky = drawn_extent(r, 1) * o->ext_my;
			}
			if (o->int_otz) {
				s64 const dx = kx / t, dy = ky / t;
				x[0] = x[3] = plus_whole(pr.x, -dx); x[1] = x[2] = plus_whole(pr.x, dx);
				if (o->bottom) {
					y[0] = y[1] = plus_whole(pr.y, -2 * dy); y[2] = y[3] = plus_whole(pr.y, 0);
				} else {
					y[0] = y[1] = plus_whole(pr.y, -dy); y[2] = y[3] = plus_whole(pr.y, dy);
				}
			} else {
				/* each half size through f32 and truncated: a whole number in an f32 */
				f32 const by = o->floor_otz ? (f32)(s32)t : otz;
				f32 dx, dy;
				if (kx > -0x1000000 && kx < 0x1000000 && ky > -0x1000000 && ky < 0x1000000) {
					f32 const qx = (f32)(s32)kx / by, qy = (f32)(s32)ky / by;
					dx = truncf(qx); dy = truncf(qy);
				} else {
					dx = truncf((f32)((f64)kx / (f64)by)); dy = truncf((f32)((f64)ky / (f64)by));
				}
				x[0] = x[3] = pr.x - dx; x[1] = x[2] = pr.x + dx;
				if (o->bottom) {
					f32 const up = 2.0f * dy;
					y[0] = y[1] = pr.y - up; y[2] = y[3] = pr.y + 0.0f;
				} else {
					y[0] = y[1] = pr.y - dy; y[2] = y[3] = pr.y + dy;
				}
			}
		}
		f32 const u[4] = { r->u, (f32)(r->u + r->w - 1), (f32)(r->u + r->w - 1), r->u }, v[4] = { r->v, r->v, (f32)(r->v + r->h - 1), (f32)(r->v + r->h - 1) };
		u8 rgb[4][3];
		for (int j = 0; j < 4; j++) {
			memcpy(rgb[j], r->rgb, 3);
		}
		s32 d;
		if (o->depth == DEPTH_OT) {
			d = depth_ot(t) - r->bias;
			if (d < 1) {
				d = 1;
			}
		} else {
			d = nearer_bins(pr.depth, o->bins);
		}
		s32 const depth[4] = { d, d, d, d };
		bust_scene_screen_poly(X.s->scene, X.r, 4, x, y, u, v, rgb, depth, r->tim, r->tex, r->row, r->blend);
	}
}

/* ---- world quads ---- */

/* quads(n[, opts]): a set of n world quads (all off) */
static int f_quads(lua_State *const L) { return obj_new(L, OBJ_QUADS); }

/* quad(set, i, p1, p2, p3, p4, u0, u1, v0, v1, tim, texture, row, blend[, back_u0, back_u1[, shade]]): quad i on: corners
 * { x, y, z } (the top edge's two, then the bottom edge's), the texels u0..u1 by v0..v1 (back_u0..back_u1 instead when it
 * turns away on the screen) of the stage TIM `tim` (-1: none) or `texture` (0: none, "frame": the last finished frame) with
 * CLUT row `row` */
static int f_quad(lua_State *const L)
{
	quad_rec *const r = (quad_rec *)obj_at(L, OBJ_QUADS);
	if (!r) {
		return 0;
	}
	for (int k = 0; k < 4; k++) {
		luaL_checktype(L, 3 + k, LUA_TTABLE);
		for (int j = 0; j < 3; j++) {
			lua_rawgeti(L, 3 + k, j + 1); r->p[k][j] = (f32)lua_tonumber(L, -1); lua_pop(L, 1);
		}
	}
	r->u0 = (s16)luaL_checkinteger(L, 7); r->u1 = (s16)luaL_checkinteger(L, 8);
	r->v0 = (s16)luaL_checkinteger(L, 9); r->v1 = (s16)luaL_checkinteger(L, 10);
	r->tim = (s16)luaL_checkinteger(L, 11);
	r->tex = lua_type(L, 12) == LUA_TSTRING && !strcmp(lua_tostring(L, 12), "frame") ? BUST_GFX_FRAME_TEXTURE : (u32)luaL_checkinteger(L, 12);
	r->row = (u8)luaL_checkinteger(L, 13);
	r->blend = (u8)bust_blend_named(lua_tostring(L, 14));
	r->bu0 = (s16)luaL_optinteger(L, 15, -1);
	r->bu1 = (s16)luaL_optinteger(L, 16, -1);
	r->shade = (u8)luaL_optinteger(L, 17, 0x80);
	r->tinted = r->faced = 0;
	r->on = 1;
	r->pt = now_tick();
	r->ppt = NO_TICK;
	return 0;
}

/* quad_at(set, i, p1, p2, p3, p4): quad i's corners moved on this tick: drawn between ticks from its corners, colours
 * (quad_colours) and face point (quad_face) before to the ones set from here on */
static int f_quad_at(lua_State *const L)
{
	quad_rec *const r = (quad_rec *)obj_at(L, OBJ_QUADS);
	if (!r) {
		return 0;
	}
	memcpy(r->prev_p, r->p, sizeof r->p);
	memcpy(r->prev_face, r->face, sizeof r->face);
	memcpy(r->prev_rgb, r->rgb, sizeof r->rgb);
	r->ppt = r->pt;
	r->pt = now_tick();
	for (int k = 0; k < 4; k++) {
		luaL_checktype(L, 3 + k, LUA_TTABLE);
		for (int j = 0; j < 3; j++) {
			lua_rawgeti(L, 3 + k, j + 1); r->p[k][j] = (f32)lua_tonumber(L, -1); lua_pop(L, 1);
		}
	}
	return 0;
}

/* quad_row(set, i, row): quad i's CLUT row */
static int f_quad_row(lua_State *const L)
{
	quad_rec *const r = (quad_rec *)obj_at(L, OBJ_QUADS);
	if (r) {
		r->row = (u8)luaL_checkinteger(L, 3);
	}
	return 0;
}

/* quad_cell(set, i, u0, u1, v0, v1, tim, row): quad i's texels, stage TIM and CLUT row */
static int f_quad_cell(lua_State *const L)
{
	quad_rec *const r = (quad_rec *)obj_at(L, OBJ_QUADS);
	if (!r) {
		return 0;
	}
	r->u0 = (s16)luaL_checkinteger(L, 3); r->u1 = (s16)luaL_checkinteger(L, 4);
	r->v0 = (s16)luaL_checkinteger(L, 5); r->v1 = (s16)luaL_checkinteger(L, 6);
	r->tim = (s16)luaL_checkinteger(L, 7);
	r->row = (u8)luaL_checkinteger(L, 8);
	return 0;
}

/* quads_flip(set, du, dv, tim): every quad of the set drawn with its texels moved by (du, dv) and from stage TIM `tim` (-1:
 * each its own): a flipbook's frame in one call */
static int f_quads_flip(lua_State *const L)
{
	lua_Integer const h = lua_tointegerx(L, 1, NULL);
	if (h < 1 || h > g_obj_count || g_obj[h - 1].kind != OBJ_QUADS) {
		return 0;
	}
	obj_set *const o = &g_obj[h - 1];
	o->flip_du = (s16)luaL_checkinteger(L, 2);
	o->flip_dv = (s16)luaL_checkinteger(L, 3);
	o->flip_tim = (s16)luaL_checkinteger(L, 4);
	return 0;
}

/* quad_shade(set, i, shade): quad i's grey */
static int f_quad_shade(lua_State *const L)
{
	quad_rec *const r = (quad_rec *)obj_at(L, OBJ_QUADS);
	if (r) {
		r->shade = (u8)luaL_checkinteger(L, 3);
	}
	return 0;
}

/* quad_colours(set, i, r, g, b, r2, g2, b2): quad i's top edge's colour and its bottom edge's, in place of its shade (an
 * untextured quad: tim -1, texture 0) */
static int f_quad_colours(lua_State *const L)
{
	quad_rec *const r = (quad_rec *)obj_at(L, OBJ_QUADS);
	if (!r) {
		return 0;
	}
	for (int k = 0; k < 3; k++) {
		r->rgb[0][k] = (u8)luaL_checkinteger(L, 3 + k); r->rgb[1][k] = (u8)luaL_checkinteger(L, 6 + k);
	}
	r->tinted = 1;
	return 0;
}

/* quad_face(set, i, x, y, z): quad i drawn only while the view's forward axis (its third row) . (x, y, z) >= 0 */
static int f_quad_face(lua_State *const L)
{
	quad_rec *const r = (quad_rec *)obj_at(L, OBJ_QUADS);
	if (!r) {
		return 0;
	}
	for (int k = 0; k < 3; k++) {
		r->face[k] = (f32)luaL_checknumber(L, 3 + k);
	}
	r->faced = 1;
	return 0;
}

/* quad_show(set, i, on): quad i drawn or not, as it is */
static int f_quad_show(lua_State *const L)
{
	quad_rec *const r = (quad_rec *)obj_at(L, OBJ_QUADS);
	if (r) {
		r->on = lua_toboolean(L, 3) ? 1 : 0;
	}
	return 0;
}

/* quad_off(set, i): quad i is not drawn */
static int f_quad_off(lua_State *const L)
{
	quad_rec *r = (quad_rec *)obj_at(L, OBJ_QUADS);
	if (r) {
		r->on = 0;
	}
	return 0;
}

/* style = "world": world_quad's (the corners in ring order, clipped in the view, the stage TIM only). Else RotTransPers4:
 * the four corners projected (none behind or, unless the set says otherwise, with the error flag), kept when the mean otz less 0x60 is in
 * the ordering table, at the mean depth; drawn corner 1, 2, 4, 3 (the top edge, then the bottom edge reversed) */
static void draw_quads(obj_set const *const o)
{
	for (int i = 0; i < o->n; i++) {
		quad_rec const *r = &((quad_rec const *)o->r)[i];
		if (!r->on) {
			continue;
		}
		quad_rec drawn;
		f64 w;
		if (blend_w(r->pt, r->ppt, &w)) {   /* a moved quad between ticks (quad_at) */
			drawn = *r;
			for (int k = 0; k < 4; k++) {
				for (int j = 0; j < 3; j++) {
					drawn.p[k][j] = (f32)(r->prev_p[k][j] + ((f64)r->p[k][j] - r->prev_p[k][j]) * w);
				}
			}
			for (int j = 0; j < 3; j++) {
				drawn.face[j] = (f32)(r->prev_face[j] + ((f64)r->face[j] - r->prev_face[j]) * w);
			}
			for (int k = 0; k < 2; k++) {
				for (int j = 0; j < 3; j++) {
					drawn.rgb[k][j] = (u8)floor(r->prev_rgb[k][j] + ((f64)r->rgb[k][j] - r->prev_rgb[k][j]) * w);
				}
			}
			r = &drawn;
		}
		if (o->style == QUAD_COLOUR) {   /* colour_quad's: the corners in ring order, the top edge's colour then the bottom's */
			vec3 p[4];
			for (int k = 0; k < 4; k++) {
				p[k] = set_point_f32(o, r->p[k]);
			}
			u8 rgb[4][3];
			if (r->tinted) {
				memcpy(rgb[0], r->rgb[0], 3); memcpy(rgb[1], r->rgb[0], 3); memcpy(rgb[2], r->rgb[1], 3); memcpy(rgb[3], r->rgb[1], 3);
			} else {
				memset(rgb, r->shade, sizeof rgb);
			}
			bust_scene_colour_quad(X.s->scene, X.r, X.view, p, (u8 const (*)[3])rgb, r->blend);
			continue;
		}
		if (o->style == QUAD_WORLD) {   /* world_quad's: the corners in ring order, clipped in the view */
			f32 const u0 = r->u0 + o->flip_du, u1 = r->u1 + o->flip_du, v0 = r->v0 + o->flip_dv, v1 = r->v1 + o->flip_dv;
			f32 const u[4] = { u0, u1, u1, u0 }, v[4] = { v0, v0, v1, v1 };
			int const tim = o->flip_tim >= 0 ? o->flip_tim : r->tim, bins = o->bins >= 0 ? o->bins - OT_FACE_BASE : 0;
			if (g_view.on) {   /* no clip in the view: the corners are projected here, each once for the quads that share it */
				bust_projected pr[4];
				for (int k = 0; k < 4; k++) {
					view_project_shared(set_point_f32(o, r->p[k]), &pr[k]);
				}
				bust_scene_world_quad_projected(X.s->scene, X.r, pr, u, v, tim, r->row, r->blend, r->shade, bins);
				continue;
			}
			vec3 p[4];
			for (int k = 0; k < 4; k++) {
				p[k] = set_point_f32(o, r->p[k]);
			}
			bust_scene_world_quad(X.s->scene, X.r, X.view, p, u, v, tim, r->row, r->blend, r->shade, bins);
			continue;
		}
		if (r->faced) {   /* the view's forward axis . the face point, in doubles as the scripts took them */
			f64 const dot = (f64)X.view->m[2][0] * r->face[0] + (f64)X.view->m[2][1] * r->face[1] + (f64)X.view->m[2][2] * r->face[2];
			if (!(dot >= 0)) {
				continue;
			}
		}
		int const nc = o->tri ? 3 : 4;
		f32 xs[4], ys[4];
		f64 oz = 0, oz3 = 0;
		s64 ds = 0;
		s32 d3 = 0;
		bool ok = true;
		for (int k = 0; k < nc; k++) {
			if (!ok) {
				break;
			}
			vec3 const at = set_point_f32(o, r->p[k]);
			bust_projected pr;
			view_project(at, &pr);
			if (pr.behind || (o->error_test && pr.flag_error)) {
				ok = false; break;
			}
			xs[k] = pr.x; ys[k] = pr.y;
			ds += pr.depth;
			oz3 = (f64)bust_scene_view_otz(X.view, at);
			oz += oz3;
			d3 = pr.depth;
		}
		if (!ok) {
			continue;
		}
		u8 rgb[4][3];
		f32 x[4], y[4];
		if (o->tri) {   /* RotTransPers3's: the third point's otz less `less`, its depth moved by `bins` (nearer_bins), one colour */
			f64 const t = trunc(oz3) - o->less;
			if (t - o->near < 0 || t - o->near >= 0x1000) {
				continue;
			}
			for (int k = 0; k < 3; k++) {
				x[k] = (f32)xs[k]; y[k] = (f32)ys[k]; memcpy(rgb[k], r->tinted ? r->rgb[0] : (u8 const[3]){ r->shade, r->shade, r->shade }, 3);
			}
			s32 const d = nearer_bins(d3, o->bins), depth[4] = { d, d, d, d };
			f32 const uv[4] = { 0 };
			bust_scene_screen_poly(X.s->scene, X.r, 3, x, y, uv, uv, rgb, depth, r->tim, r->tex, r->row, r->blend);
			continue;
		}
		f64 const mean = trunc(oz / 4);
		if (mean - o->near < 0 || mean - o->near >= 0x1000) {
			continue;
		}
		bool turned;   /* the first three corners' winding (NCLIP) is positive */
		{
			s32 xi[3], yi[3];
			bool whole = true;   /* the corners are whole pixels within the drawing area: the sums are exact in 32 bits */
			for (int k = 0; k < 3 && whole; k++) {
				whole = xs[k] > -4096.0f && xs[k] < 4096.0f && ys[k] > -4096.0f && ys[k] < 4096.0f;
				if (whole) {
					xi[k] = (s32)xs[k]; yi[k] = (s32)ys[k];
					whole = (f32)xi[k] == xs[k] && (f32)yi[k] == ys[k];
				}
			}
			if (whole) {
				turned = xi[0] * yi[1] + xi[1] * yi[2] + xi[2] * yi[0] - xi[0] * yi[2] - xi[1] * yi[0] - xi[2] * yi[1] > 0;
			} else {
				f64 const xd[3] = { xs[0], xs[1], xs[2] }, yd[3] = { ys[0], ys[1], ys[2] };
				turned = xd[0] * yd[1] + xd[1] * yd[2] + xd[2] * yd[0] - xd[0] * yd[2] - xd[1] * yd[0] - xd[2] * yd[1] > 0;
			}
		}
		if (o->cull && !turned) {
			continue;   /* RotAverageNclip4: the faces turned away are not drawn */
		}
		s16 u0 = r->u0 + o->flip_du, u1 = r->u1 + o->flip_du;
		if (r->bu0 >= 0 && !turned) {
			u0 = r->bu0; u1 = r->bu1;
		}
		f32 const x4[4] = { (f32)xs[0], (f32)xs[1], (f32)xs[3], (f32)xs[2] }, y4[4] = { (f32)ys[0], (f32)ys[1], (f32)ys[3], (f32)ys[2] };
		f32 const u[4] = { u0, u1, u1, u0 }, v[4] = { r->v0 + o->flip_dv, r->v0 + o->flip_dv, r->v1 + o->flip_dv, r->v1 + o->flip_dv };
		if (r->tinted) {
			memcpy(rgb[0], r->rgb[0], 3); memcpy(rgb[1], r->rgb[0], 3); memcpy(rgb[2], r->rgb[1], 3); memcpy(rgb[3], r->rgb[1], 3);
		} else {
			memset(rgb, r->shade, sizeof rgb);
		}
		s32 const d = nearer_bins((s32)(ds / 4), o->bins), depth[4] = { d, d, d, d };
		bust_scene_screen_poly(X.s->scene, X.r, 4, x4, y4, u, v, rgb, depth, o->flip_tim >= 0 && r->tim >= 0 ? o->flip_tim : r->tim, r->tex, r->row, r->blend);
	}
}

/* ---- lines ---- */

/* lines(n[, opts]): a set of n lines (all off); style "taper" for beams width / otz + 1 wide at their first end */
static int f_lines(lua_State *const L) { return obj_new(L, OBJ_LINES); }

static void line_ends(lua_State *const L, line_rec *const r, bool const move)
{
	if (move) {
		pos_move(&r->a, num(L, 3), num(L, 4), num(L, 5)); pos_move(&r->b, num(L, 6), num(L, 7), num(L, 8));
	} else {
		pos_place(&r->a, num(L, 3), num(L, 4), num(L, 5)); pos_place(&r->b, num(L, 6), num(L, 7), num(L, 8));
	}
}

/* line(set, i, ax, ay, az, bx, by, bz, blend, r, g, b[, r2, g2, b2]): line i placed anew from a to b, in the first end's
 * colour, or from it to the second's */
static int f_line(lua_State *const L)
{
	line_rec *const r = (line_rec *)obj_at(L, OBJ_LINES);
	if (!r) {
		return 0;
	}
	line_ends(L, r, false);
	r->blend = (u8)bust_blend_named(lua_tostring(L, 9));
	for (int k = 0; k < 3; k++) {
		r->ca[k] = (u8)luaL_checkinteger(L, 10 + k);
	}
	for (int k = 0; k < 3; k++) {
		r->cb[k] = (u8)luaL_optinteger(L, 13 + k, r->ca[k]);
	}
	r->on = 1;
	return 0;
}

/* line_at(set, i, ax, ay, az, bx, by, bz): line i's ends moved on this tick */
static int f_line_at(lua_State *const L)
{
	line_rec *const r = (line_rec *)obj_at(L, OBJ_LINES);
	if (r) {
		line_ends(L, r, true);
	}
	return 0;
}

/* line_off(set, i): line i is not drawn */
static int f_line_off(lua_State *const L)
{
	line_rec *const r = (line_rec *)obj_at(L, OBJ_LINES);
	if (r) {
		r->on = 0;
	}
	return 0;
}

/* A thin line: kept for its middle's otz in 0x60 .. 0x1060 (visible = "nearer": the nearer end's), a quad half a pixel to
 * each side of the projected segment (none shorter than half a pixel; f32 = true: each step of it rounded to f32), at the
 * first end's depth moved by `bins` (nearer_bins). A taper: kept for the first end's otz, a triangle from the first end widened
 * width / otz + 1 pixels to each side (the otz truncated, in integers) to the second end, at the first end's depth moved by `bins`. A ray
 * (ray = true) draws its second end at the first as drawn plus the tick's offset between them. */
static void draw_lines(obj_set const *const o)
{
	for (int i = 0; i < o->n; i++) {
		line_rec const *const r = &((line_rec const *)o->r)[i];
		if (!r->on) {
			continue;
		}
		vec3 a, b;
		s64 an[3], bn[3];
		int abits, bbits = 0;
		bool whole = drawn_whole(o, &r->a, an, &abits);
		if (whole && o->ray) {   /* the tick's offset from the end as drawn */
			whole = r->b.wcur;
			for (int k = 0; k < 3; k++) {
				bn[k] = an[k] + (s64)(r->b.icur[k] - r->a.icur[k]) * ((s64)1 << abits);
			}
			bbits = abits;
		} else if (whole) {
			whole = drawn_whole(o, &r->b, bn, &bbits);
		}
		if (whole) {
			a = whole_point(o, an, abits);
			b = whole_point(o, bn, bbits);
		} else {
			f64 pa[3], pb[3];
			set_drawn(o, &r->a, pa);
			if (o->ray) {
				for (int k = 0; k < 3; k++) {
					pb[k] = pa[k] + (r->b.cur[k] - r->a.cur[k]);
				}
			} else {
				set_drawn(o, &r->b, pb);
			}
			a = set_point(o, pa);
			b = set_point(o, pb);
		}
		u8 rgb[4][3];
		f32 x[4], y[4];
		f32 const uv[4] = { 0 };
		bust_projected ra, rb;
		if (o->style == LINE_TAPER) {
			f32 const otz = bust_scene_view_otz(X.view, a);
			if (!otz_shown(otz)) {
				continue;
			}
			view_project(a, &ra);
			view_project(b, &rb);
			s64 const w = o->width / (s64)(s32)otz + 1;
			x[0] = plus_whole(ra.x, -w); x[1] = plus_whole(ra.x, w); x[2] = rb.x;
			y[0] = ra.y; y[1] = ra.y; y[2] = rb.y;
			memcpy(rgb[0], r->ca, 3); memcpy(rgb[1], r->ca, 3); memcpy(rgb[2], r->cb, 3);
			s32 const d = nearer_bins(ra.depth, o->bins), depth[4] = { d, d, d, d };
			bust_scene_screen_poly(X.s->scene, X.r, 3, x, y, uv, uv, rgb, depth, -1, 0, 0, r->blend);
			continue;
		}
		f32 otz;
		if (o->min_otz) {
			f32 const oa = bust_scene_view_otz(X.view, a), ob = bust_scene_view_otz(X.view, b);
			otz = oa < ob ? oa : ob;
		} else {   /* the middle: each sum halved, an f32 */
			f32 const sx = a.x + b.x, sy = a.y + b.y, sz = a.z + b.z;
			otz = bust_scene_view_otz(X.view, v3(sx * 0.5f, sy * 0.5f, sz * 0.5f));
		}
		if (!otz_shown(otz)) {
			continue;
		}
		view_project(a, &ra);
		view_project(b, &rb);
		if (o->f32_chain) {   /* each step rounded to f32 */
			f32 const dx = rb.x - ra.x, dy = rb.y - ra.y;
			f32 const xx = dx * dx, yy = dy * dy;
			f32 const sum = xx + yy;
			f32 const len = sqrtf(sum);
			if (!(len >= 0.5f)) {
				continue;
			}
			f32 const qx = -dy / len, qy = dx / len;
			f32 const nx = qx * 0.5f, ny = qy * 0.5f;
			x[0] = ra.x - nx; x[1] = ra.x + nx; x[2] = rb.x + nx; x[3] = rb.x - nx;
			y[0] = ra.y - ny; y[1] = ra.y + ny; y[2] = rb.y + ny; y[3] = rb.y - ny;
		} else {
			f64 const dx = (f64)rb.x - (f64)ra.x, dy = (f64)rb.y - (f64)ra.y, len = sqrt(dx * dx + dy * dy);
			if (!(len >= 0.5)) {
				continue;
			}
			f64 const nx = -dy / len * 0.5, ny = dx / len * 0.5;
			x[0] = (f32)(ra.x - nx); x[1] = (f32)(ra.x + nx); x[2] = (f32)(rb.x + nx); x[3] = (f32)(rb.x - nx);
			y[0] = (f32)(ra.y - ny); y[1] = (f32)(ra.y + ny); y[2] = (f32)(rb.y + ny); y[3] = (f32)(rb.y - ny);
		}
		memcpy(rgb[0], r->ca, 3); memcpy(rgb[1], r->ca, 3); memcpy(rgb[2], r->cb, 3); memcpy(rgb[3], r->cb, 3);
		s32 const d = nearer_bins(ra.depth, o->bins), depth[4] = { d, d, d, d };
		bust_scene_screen_poly(X.s->scene, X.r, 4, x, y, uv, uv, rgb, depth, -1, 0, 0, r->blend);
	}
}

/* ---- triangles ---- */

/* tris(n[, opts]): a set of n gouraud triangles (all off): their corners projected (none behind or, unless the set says
 * otherwise, with the error flag), kept for the nearest corner's otz less `near` in the ordering table, at its depth moved
 * by `bins` (nearer_bins) or (depth = "ot") 0x80035b50's bin of it; with an edge colour, also a one-pixel line from the first corner to the
 * second at the same depth */
static int f_tris(lua_State *const L) { return obj_new(L, OBJ_TRIS); }

/* tri(set, i, ax, ay, az, bx, by, bz, cx, cy, cz, blend, r1, g1, b1, r2, g2, b2, r3, g3, b3[, er, eg, eb]): triangle i on */
static int f_tri(lua_State *const L)
{
	tri_rec *const r = (tri_rec *)obj_at(L, OBJ_TRIS);
	if (!r) {
		return 0;
	}
	for (int k = 0; k < 3; k++) {
		for (int j = 0; j < 3; j++) {
			r->p[k][j] = (f32)luaL_checknumber(L, 3 + k * 3 + j);
		}
	}
	r->blend = (u8)bust_blend_named(lua_tostring(L, 12));
	for (int k = 0; k < 3; k++) {
		for (int j = 0; j < 3; j++) {
			r->rgb[k][j] = (u8)luaL_checkinteger(L, 13 + k * 3 + j);
		}
	}
	r->has_edge = !lua_isnoneornil(L, 22);
	if (r->has_edge) {
		for (int j = 0; j < 3; j++) {
			r->edge[j] = (u8)luaL_checkinteger(L, 22 + j);
		}
	}
	r->on = 1;
	return 0;
}

static int f_tri_off(lua_State *const L)
{
	tri_rec *const r = (tri_rec *)obj_at(L, OBJ_TRIS);
	if (r) {
		r->on = 0;
	}
	return 0;
}

static void draw_tris(obj_set const *const o)
{
	for (int i = 0; i < o->n; i++) {
		tri_rec const *const r = &((tri_rec const *)o->r)[i];
		if (!r->on) {
			continue;
		}
		f64 xs[3], ys[3], near = 0;
		s32 dn = 0;
		bool ok = true;
		for (int k = 0; k < 3; k++) {
			if (!ok) {
				break;
			}
			vec3 const at = set_point_f32(o, r->p[k]);
			bust_projected pr;
			view_project(at, &pr);
			if (pr.behind || (o->error_test && pr.flag_error)) {
				ok = false; break;
			}
			xs[k] = pr.x; ys[k] = pr.y;
			f64 const z = (f64)bust_scene_view_otz(X.view, at);
			if (k == 0 || z < near) {
				near = z; dn = pr.depth;
			}
		}
		if (!ok || near - o->near < 0 || near - o->near >= 0x1000) {
			continue;
		}
		s32 const d = o->depth == DEPTH_OT ? depth_ot((s64)floor(near)) : nearer_bins(dn, o->bins), depth[4] = { d, d, d, d };
		f32 const x[4] = { (f32)xs[0], (f32)xs[1], (f32)xs[2], 0 }, y[4] = { (f32)ys[0], (f32)ys[1], (f32)ys[2], 0 }, uv[4] = { 0 };
		u8 rgb[4][3];
		memcpy(rgb, r->rgb, sizeof r->rgb);
		bust_scene_screen_poly(X.s->scene, X.r, 3, x, y, uv, uv, rgb, depth, -1, 0, 0, r->blend);
		if (!r->has_edge) {
			continue;
		}
		f64 const dx = xs[1] - xs[0], dy = ys[1] - ys[0], l = sqrt(dx * dx + dy * dy);
		if (!(l > 0)) {
			continue;
		}
		f64 const nx = -dy / l * 0.5, ny = dx / l * 0.5;
		f32 const ex[4] = { (f32)(xs[0] - nx), (f32)(xs[0] + nx), (f32)(xs[1] + nx), (f32)(xs[1] - nx) };
		f32 const ey[4] = { (f32)(ys[0] - ny), (f32)(ys[0] + ny), (f32)(ys[1] + ny), (f32)(ys[1] - ny) };
		for (int k = 0; k < 4; k++) {
			memcpy(rgb[k], r->edge, 3);
		}
		bust_scene_screen_poly(X.s->scene, X.r, 4, ex, ey, uv, uv, rgb, depth, -1, 0, 0, r->blend);
	}
}

/* ---- flares and cones ---- */

/* flares(n[, { light, threshold, radius, aspect }]): a lens flare and its n sparkles (all off): drawn while the view's
 * forward axis f leans to the light: v = trunc(sqrt(trunc((f . light) / |f| x 4096))) - threshold (each step through f32)
 * over 0; then a full-screen additive tile of grey v / 2 at depth 0x10, and at each sparkle's point (kept for 0x60 <= otz <
 * 0x1060) two additive quads of a hexagon radius / otz tall (aspect times as wide) in grey v / 4 at the point's depth */
static int f_flares(lua_State *const L) { return obj_new(L, OBJ_FLARES); }

/* flare_point(set, i, x, y, z): sparkle i on at the world point */
static int f_flare_point(lua_State *const L)
{
	flare_rec *const r = (flare_rec *)obj_at(L, OBJ_FLARES);
	if (!r) {
		return 0;
	}
	for (int k = 0; k < 3; k++) {
		r->p[k] = (f32)luaL_checknumber(L, 3 + k);
	}
	r->on = 1;
	return 0;
}

static void draw_flares(obj_set const *const o)
{
	f64 const f[3] = { X.view->m[2][0], X.view->m[2][1], X.view->m[2][2] };
	f32 const len = (f32)sqrt((f64)(f32)((f64)(f32)(f[0] * f[0]) + (f64)(f32)(f[1] * f[1]) + (f64)(f32)(f[2] * f[2])));
	if (len < 1e-6) {
		return;
	}
	f32 const dl = (f32)(f[0] * o->light[0] + f[1] * o->light[1] + f[2] * o->light[2]);
	s64 const dot = (s64)trunc((f64)(f32)((f64)(f32)((f64)dl / (f64)len) * 4096.0));
	if (dot <= 0) {
		return;
	}
	s64 const v = (s64)trunc((f64)(f32)sqrt((f64)dot)) - o->threshold;
	if (v <= 0) {
		return;
	}
	f32 const w = X.r ? (f32)bust_gfx_width(X.r) : 512, h = X.r ? (f32)bust_gfx_height(X.r) : 256, uv[4] = { 0 };
	u8 rgb[4][3];
	memset(rgb, (u8)(v / 2), sizeof rgb);
	{
		f32 const x[4] = { 0, w, w, 0 }, y[4] = { 0, 0, h, h };
		s32 const depth[4] = { 0x10, 0x10, 0x10, 0x10 };
		bust_scene_screen_poly(X.s->scene, X.r, 4, x, y, uv, uv, rgb, depth, -1, 0, 0, BUST_BLEND_ADDITIVE);
	}
	memset(rgb, (u8)(v / 4), sizeof rgb);
	f32 const step = (f32)(2.0 * (f64)(f32)M_PI / 4096.0);
	for (int i = 0; i < o->n; i++) {
		flare_rec const *const r = &((flare_rec const *)o->r)[i];
		if (!r->on) {
			continue;
		}
		vec3 const at = v3(r->p[0], r->p[1], r->p[2]);
		f64 const otzf = (f64)bust_scene_view_otz(X.view, at);
		if (!otz_visible(otzf)) {
			continue;
		}
		s64 const t = (s64)trunc(otzf);
		bust_projected pr;
		view_project(at, &pr);
		s64 const ry = o->radius / t;
		f32 const rx = (f32)((f64)ry * (f64)o->aspect);
		f64 hx[6], hy[6];
		for (int k = 0; k < 6; k++) {
			f32 const a = (f32)((f64)(f32)(k * 0x2aa) * (f64)step);
			hx[k] = (f64)pr.x + (f64)(f32)cos((f64)a) * rx;
			hy[k] = (f64)pr.y + (f64)(f32)sin((f64)a) * (f64)ry;
		}
		static int const Q[2][4] = { { 0, 1, 4, 5 }, { 2, 3, 5, 4 } };
		s32 const depth[4] = { pr.depth, pr.depth, pr.depth, pr.depth };
		for (int q = 0; q < 2; q++) {
			f32 const x[4] = { (f32)hx[Q[q][0]], (f32)hx[Q[q][1]], (f32)hx[Q[q][2]], (f32)hx[Q[q][3]] };
			f32 const y[4] = { (f32)hy[Q[q][0]], (f32)hy[Q[q][1]], (f32)hy[Q[q][2]], (f32)hy[Q[q][3]] };
			bust_scene_screen_poly(X.s->scene, X.r, 4, x, y, uv, uv, rgb, depth, -1, 0, 0, BUST_BLEND_ADDITIVE);
		}
	}
}

/* cones(n[, { tilt, spin, base, wobble, wobble_div, step, top, colour, fade, spot, tier }]): n searchlight cones (all off;
 * none while the scene's score tier is under `tier`), each
 * from the drawn time t = tick + sub: 16 spokes through RotMatrix(tilt, t x spin, 0) of radius base + round(sin(t x wobble)
 * x 4096) / wobble_div, scaled to reach y -4096; rings from y `top` stepped down a spoke's eighth (y - step) to the floor,
 * each ring's band of 16 additive gouraud quads (the ones facing the camera, kept for their mean otz in the window) from
 * `colour` fading `fade` a ring until black; then a flat fan in `spot` round the last ring's middle */
static int f_cones(lua_State *const L) { return obj_new(L, OBJ_CONES); }

/* cone_show(set, i, on) */
static int f_cone_show(lua_State *const L)
{
	cone_rec *const r = (cone_rec *)obj_at(L, OBJ_CONES);
	if (r) {
		r->on = lua_toboolean(L, 3) ? 1 : 0;
	}
	return 0;
}

static void cone_project(f64 const p[3], f64 *x, f64 *const y, s32 *d)
{
	bust_projected pr;
	view_project(v3((f32)p[0], (f32)p[1], (f32)p[2]), &pr);
	*x = pr.x; *y = pr.y; *d = pr.depth;
}

static void draw_cones(obj_set const *const o)
{
	for (int i = 0; i < o->n; i++) {
		cone_rec const *const r = &((cone_rec const *)o->r)[i];
		if (!r->on || X.s->scene->tier < o->tier) {
			continue;   /* from the draw's tier, as the draw read it */
		}
		f64 const t = (f64)now_tick() + (f64)X.sub;
		s16 const ry = (s16)(s64)floor(t * o->spin);
		f64 const sa = fmod(t * o->wobble, 4096.0);
		s64 const R = lround_d(sin((sa < 0 ? sa + 4096.0 : sa) * M_PI / 2048.0) * 4096.0) / o->wobble_div + o->base;
		mat4 const Rm = mat_rotate_ps1((s16)o->tilt, ry, 0);
		f32 const astep = (f32)(2.0 * (f64)(f32)M_PI / 4096.0);
		f64 step[16][3], ring[2][16][3];
		for (int k = 0; k < 16; k++) {
			f32 const a = (f32)((f64)(f32)(k * 0x100) * (f64)astep);
			vec3 const w = mat_transform_dir(Rm, v3((f32)((f64)R * (f64)(f32)cos((f64)a)), -4096.0f, (f32)((f64)R * (f64)(f32)sin((f64)a))));
			f64 vx = w.x, vy = w.y, vz = w.z;
			if (fabs(vy) < 1.0) {
				vy = -1.0;
			}
			f64 const sc = -4096.0 / vy;
			vx *= sc; vz *= sc;
			step[k][0] = vx / 8.0; step[k][1] = -(f64)o->step; step[k][2] = vz / 8.0;
			ring[0][k][0] = vx / 32.0; ring[0][k][1] = (f64)o->top; ring[0][k][2] = vz / 32.0;
		}
		s32 c1[3] = { o->colour[0], o->colour[1], o->colour[2] }, c2[3] = { 0, 0, 0 };
		int prev = 0;
		f32 const uv[4] = { 0 };
		for (int n = 0; n < 16; n++) {
			int const cur = prev ^ 1;
			for (int k = 0; k < 16; k++) {
				f64 const *const a = ring[prev][k];
				f64 q[3] = { a[0] + step[k][0], a[1] + step[k][1], a[2] + step[k][2] };
				if (q[1] < 0) {
					f64 const tt = -a[1] / (q[1] - a[1]);
					q[0] = a[0] + (q[0] - a[0]) * tt; q[1] = 0; q[2] = a[2] + (q[2] - a[2]) * tt;
				}
				memcpy(ring[cur][k], q, sizeof q);
			}
			for (int c = 0; c < 3; c++) {
				c2[c] = c1[c] > o->fade ? c1[c] - o->fade : 0;
			}
			if (c1[0] || c1[1] || c1[2]) {
				f64 px[16], py[16], cx[16], cy[16];
				s32 pd[16], cd[16];
				for (int k = 0; k < 16; k++) {
					cone_project(ring[prev][k], &px[k], &py[k], &pd[k]); cone_project(ring[cur][k], &cx[k], &cy[k], &cd[k]);
				}
				for (int k = 0; k < 16; k++) {
					int const k1 = (k + 1) & 15;
					f64 const cr = (cx[k] - px[k1]) * (cy[k1] - py[k1]) - (cy[k] - py[k1]) * (cx[k1] - px[k1]);
					if (!(cr > 0)) {
						continue;
					}
					f64 const *const b = ring[cur][k], *const a = ring[prev][k1];
					f64 const otz = ((f64)bust_scene_view_otz(X.view, v3((f32)b[0], (f32)b[1], (f32)b[2])) * 4
						+ (f64)bust_scene_view_otz(X.view, v3((f32)a[0], (f32)a[1], (f32)a[2])) * 4) / 8.0;
					if (!otz_visible(otz)) {
						continue;
					}
					f32 const x[4] = { (f32)px[k], (f32)px[k1], (f32)cx[k1], (f32)cx[k] }, y[4] = { (f32)py[k], (f32)py[k1], (f32)cy[k1], (f32)cy[k] };
					u8 rgb[4][3];
					for (int c = 0; c < 3; c++) {
						rgb[0][c] = rgb[1][c] = (u8)c1[c]; rgb[2][c] = rgb[3][c] = (u8)c2[c];
					}
					s32 const depth[4] = { cd[k], cd[k], cd[k], cd[k] };
					bust_scene_screen_poly(X.s->scene, X.r, 4, x, y, uv, uv, rgb, depth, -1, 0, 0, BUST_BLEND_ADDITIVE);
				}
			}
			memcpy(c1, c2, sizeof c1);
			prev = cur;
			if (ring[prev][0][1] <= 0) {
				break;
			}
		}
		f64 const *const r0 = ring[prev][0], *const r8 = ring[prev][8];
		f64 const m[3] = { (r0[0] + r8[0]) / 2, (r0[1] + r8[1]) / 2, (r0[2] + r8[2]) / 2 };
		f64 mx, my, sx[16], sy[16];
		s32 md, dd;
		cone_project(m, &mx, &my, &md);
		for (int k = 0; k < 16; k++) {
			cone_project(ring[prev][k], &sx[k], &sy[k], &dd);
		}
		u8 rgb[4][3];
		for (int j = 0; j < 4; j++) {
			memcpy(rgb[j], o->spot, 3);
		}
		s32 const depth[4] = { md, md, md, md };
		for (int k = 0; k < 16; k++) {
			int const k1 = (k + 1) & 15;
			f32 const x[4] = { (f32)mx, (f32)sx[k], (f32)sx[k1], 0 }, y[4] = { (f32)my, (f32)sy[k], (f32)sy[k1], 0 };
			bust_scene_screen_poly(X.s->scene, X.r, 3, x, y, uv, uv, rgb, depth, -1, 0, 0, BUST_BLEND_ADDITIVE);
		}
	}
}

void bust_objects_draw(int const owner, int const phase)
{
	if (!X.s || !X.r || !X.view) {
		return;
	}
	bool prepared[OBJ_RIGS] = { 0 };
	view_begin();
	for (int k = 0; k < g_obj_count; k++) {
		obj_set const *const o = &g_obj[k];
		if (o->owner != owner || (o->late ? 2 : o->after ? 1 : 0) != phase) {
			continue;
		}
		if (o->rig_mode != RIG_NONE && !prepared[o->rig]) {
			rig_prepare(&g_rig[o->rig]); prepared[o->rig] = true;
		}
		if (o->kind == OBJ_BILLBOARDS) {
			draw_billboards(o);
		} else if (o->kind == OBJ_QUADS) {
			draw_quads(o);
		} else if (o->kind == OBJ_TRIS) {
			draw_tris(o);
		} else if (o->kind == OBJ_FLARES) {
			draw_flares(o);
		} else if (o->kind == OBJ_CONES) {
			draw_cones(o);
		} else {
			draw_lines(o);
		}
	}
}

void bust_objects_register(lua_State *const L)
{
	static bust_api_reg const REGS[] = {
#define BUST_API(o, t, n, f, a, d) BUST_API_REG_IF_OBJ_##o(t, n, f)
		BUST_API_LIST   /* script/api_list.h */
#undef BUST_API
	};
	bust_api_register(L, REGS, (int)(sizeof REGS / sizeof REGS[0]));
}

/* ---- the effects' sets (bust.draw; objects.h "the effects' sets") -------------------------------------------------------
 * Owned by an effect (its attack record, the key of its Lua instance); a handle is the set's place among its owner's, so a
 * copied effect's handles name the copy's own sets. Drawn into the attack's quad list through the effect's projection,
 * before its draw hook's own quads; the attack draw slides those lists between ticks (the look-ahead), so the records
 * are not smoothed here. */
typedef struct {
	s32 p[3];
	s32 u, v, w, h, scale, angle;   /* as bust.billboard takes them (32-bit: a hand's scale passes 0x7fff) */
	u8 bright, row, on, common, atlas;
	s8 abr;
} fxb_rec;
typedef struct {
	s32 p[3];
	s32 phase, amp;
	u8 on;
} fxr_rec;
typedef struct {
	s32 p[3], kx, ky, bias;
	s16 mx, dx, ya, yb;          /* the x half size times mx / dx after the division; y from sy + ya dy to sy + yb dy */
	u8 u0, u1, v0, v1, shade[4], row, on, common, atlas, mirror;
	s8 abr;
} fxs_rec;
typedef struct {
	s32 c[4][3];                 /* the corners (0 1 / 2 3), or a screen quad's x, y in c[k][0], c[k][1] */
	s32 sotz;                    /* a screen quad's OT */
	u8 u[4], v[4], bu[4], bv[4], shade[4], row, on, common, atlas, flat, back, screen;
	s8 abr;
} fxq_rec;
typedef struct {
	s32 a[3], b[3];
	u8 u[4], v[4], shade, row, on;
	s8 abr;
} fxn_rec;
typedef struct {
	s32 p[3];
	u8 centre[3], rim[3], on;
	s8 abr;
} fxd_rec;
enum { FX_BILLBOARDS, FX_RIPPLES, FX_SPRITES, FX_QUADS, FX_BANDS, FX_DISCS };
typedef struct {
	s32 near, first, last, step, base, mid, shift_div, shift_step, line_amp, line_step, line_mul, line_abr, right;
	bool lines;
} fx_ripple_opts;
typedef struct {
	void const *owner;
	int idx;   /* its place among its owner's sets (1 the first): its handle */
	int kind, n;
	bool turned;
	bool screen, view, upto, floor1;   /* quads: screen corners; projected in view space; kept up to 0x1000 too; the otz at least 1 */
	s32 width, radius, aspect_mul, aspect_div, otz_bias;   /* bands: the half width over the otz; discs: the radius over it, the x aspect */
	fx_ripple_opts ro;
	void *r;
} fx_set;
static fx_set *g_fx;   /* grown as effects make sets (each effect and its look-ahead copies hold their own) */
static int FX_SETS;
static void const *g_fx_owner;

static size_t const FX_REC_SIZE[] = { sizeof(fxb_rec), sizeof(fxr_rec), sizeof(fxs_rec), sizeof(fxq_rec), sizeof(fxn_rec), sizeof(fxd_rec) };

void bust_objects_bind_fx(void const *const owner) { g_fx_owner = owner; }

/* the k-th set (1 the first) of `owner`, or NULL */
static fx_set *fx_nth(void const *const owner, lua_Integer k)
{
	if (!owner || k < 1) {
		return NULL;
	}
	for (int i = 0; i < FX_SETS; i++) {
		if (g_fx[i].r && g_fx[i].owner == owner && g_fx[i].idx == k) {
			return &g_fx[i];
		}
	}
	return NULL;
}

static int fx_count(void const *const owner)
{
	int n = 0;
	for (int i = 0; i < FX_SETS; i++) {
		n += g_fx[i].r && g_fx[i].owner == owner;
	}
	return n;
}

static fx_set *fx_alloc(void const *const owner, int const kind, int n)
{
	int free_at = -1;
	for (int i = 0; i < FX_SETS; i++) {
		if (free_at >= 0) {
			break;
		}
		if (!g_fx[i].r) {
			free_at = i;
		}
	}
	if (free_at < 0) {
		int const cap = FX_SETS ? FX_SETS * 2 : 32;
		fx_set *const ng = bust_realloc(g_fx, (size_t)cap * sizeof *ng);
		if (!ng) {
			return NULL;
		}
		memset(ng + FX_SETS, 0, (size_t)(cap - FX_SETS) * sizeof *ng);
		g_fx = ng;
		FX_SETS = cap;
	}
	for (int i = free_at < 0 ? 0 : free_at; i < FX_SETS; i++) {
		if (!g_fx[i].r) {
			void *const r = bust_calloc((size_t)n, FX_REC_SIZE[kind]);
			if (!r) {
				return NULL;
			}
			int const idx = fx_count(owner) + 1;
			memset(&g_fx[i], 0, sizeof g_fx[i]);
			g_fx[i].owner = owner; g_fx[i].idx = idx; g_fx[i].kind = kind; g_fx[i].n = n; g_fx[i].r = r;
			return &g_fx[i];
		}
	}
	return NULL;
}

void bust_objects_fx_free(void const *const owner)
{
	for (int i = 0; i < FX_SETS; i++) {
		if (g_fx[i].r && g_fx[i].owner == owner) {
			bust_free(g_fx[i].r); memset(&g_fx[i], 0, sizeof g_fx[i]);
		}
	}
}

/* dst's sets made the same as src's, their records copied (the look-ahead's copies keep their buffers from frame to frame) */
void bust_objects_fx_copy(void const *const dst, void const *const src)
{
	if (dst == src) {
		return;
	}
	int const ns = fx_count(src);
	if (fx_count(dst) != ns) {
		bust_objects_fx_free(dst);
	}
	int k = 1;
	while (k <= ns) {
		fx_set const *const s = fx_nth(src, k);
		fx_set *d = fx_nth(dst, k);
		if (d && (d->kind != s->kind || d->n != s->n)) {
			bust_objects_fx_free(dst); d = NULL; k = 1; continue;
		}   /* made again from the first */
		if (!d) {
			d = fx_alloc(dst, s->kind, s->n);
			if (!d) {
				return;
			}
		}
		void *const r = d->r;
		*d = *s;
		d->owner = dst;
		d->idx = k;
		d->r = r;
		memcpy(d->r, s->r, (size_t)s->n * FX_REC_SIZE[s->kind]);
		k++;
	}
}

static void *fx_at(lua_State *const L, int const kind)
{
	lua_Integer const h = lua_tointegerx(L, 1, NULL), i = luaL_checkinteger(L, 2);
	fx_set *const o = fx_nth(g_fx_owner, h);
	if (!o || o->kind != kind || i < 1 || i > o->n) {
		return NULL;
	}
	return (u8 *)o->r + (size_t)(i - 1) * FX_REC_SIZE[kind];
}

static s32 opt_field(lua_State *const L, int const t, char const *k, s32 const def)
{
	lua_getfield(L, t, k);
	s32 const v = lua_isinteger(L, -1) ? (s32)lua_tointeger(L, -1) : lua_isboolean(L, -1) ? lua_toboolean(L, -1) : def;   /* as effect.c fieldi */
	lua_pop(L, 1);
	return v;
}

/* billboards(n[, { turned = true }]): an effect's set of n billboards (all off), the EXE's 0x80035b50 or (turned) 0x80036c08 */
static int f_draw_billboards(lua_State *const L)
{
	lua_Integer const n = luaL_checkinteger(L, 1);
	fx_set *const o = g_fx_owner && n >= 1 && n <= 4096 ? fx_alloc(g_fx_owner, FX_BILLBOARDS, (int)n) : NULL;
	if (!o) {
		lua_pushnil(L); return 1;
	}
	if (lua_istable(L, 2)) {
		lua_getfield(L, 2, "turned"); o->turned = lua_toboolean(L, -1); lua_pop(L, 1);
	}
	lua_pushinteger(L, o->idx);
	return 1;
}

/* billboard(set, i, x, y, z, u, v, w, h, scale, bright, row[, opts]): billboard i on, as bust.billboard takes them (opts true:
 * the shared sheet; a table { common, atlas, abr (-1 opaque, else the ABR; 1 by default) }) */
static int f_draw_billboard(lua_State *const L)
{
	fxb_rec *const r = (fxb_rec *)fx_at(L, FX_BILLBOARDS);
	if (!r) {
		return 0;
	}
	for (int k = 0; k < 3; k++) {
		r->p[k] = (s32)luaL_checkinteger(L, 3 + k);
	}
	r->u = (s32)luaL_checkinteger(L, 6); r->v = (s32)luaL_checkinteger(L, 7);
	r->w = (s32)luaL_checkinteger(L, 8); r->h = (s32)luaL_checkinteger(L, 9);
	r->scale = (s32)luaL_checkinteger(L, 10);
	r->bright = (u8)luaL_checkinteger(L, 11);
	r->row = (u8)luaL_checkinteger(L, 12);
	r->abr = 1; r->common = r->atlas = 0;
	if (lua_istable(L, 13)) {
		r->common = opt_field(L, 13, "common", 0) != 0; r->atlas = opt_field(L, 13, "atlas", 0) != 0; r->abr = (s8)opt_field(L, 13, "abr", 1);
	} else {
		r->common = (u8)lua_toboolean(L, 13);
	}
	r->on = 1;
	return 0;
}

/* billboard_at(set, i, x, y, z): billboard i's point */
static int f_draw_billboard_at(lua_State *const L)
{
	fxb_rec *const r = (fxb_rec *)fx_at(L, FX_BILLBOARDS);
	if (r) {
		for (int k = 0; k < 3; k++) {
			r->p[k] = (s32)luaL_checkinteger(L, 3 + k);
		}
	}
	return 0;
}

/* billboard_look(set, i, u, v, w, h, scale, bright, row[, angle]): billboard i's texels, scale, brightness, row (and turn) */
static int f_draw_billboard_look(lua_State *const L)
{
	fxb_rec *const r = (fxb_rec *)fx_at(L, FX_BILLBOARDS);
	if (!r) {
		return 0;
	}
	r->u = (s32)luaL_checkinteger(L, 3); r->v = (s32)luaL_checkinteger(L, 4);
	r->w = (s32)luaL_checkinteger(L, 5); r->h = (s32)luaL_checkinteger(L, 6);
	r->scale = (s32)luaL_checkinteger(L, 7);
	r->bright = (u8)luaL_checkinteger(L, 8);
	r->row = (u8)luaL_checkinteger(L, 9);
	if (!lua_isnoneornil(L, 10)) {
		r->angle = (s32)luaL_checkinteger(L, 10);
	}
	return 0;
}

/* billboard_turn(set, i, angle): a turned set's billboard i's angle (4096 a turn) */
static int f_draw_billboard_turn(lua_State *const L)
{
	fxb_rec *const r = (fxb_rec *)fx_at(L, FX_BILLBOARDS);
	if (r) {
		r->angle = (s32)luaL_checkinteger(L, 3);
	}
	return 0;
}

/* billboard_off(set, i) */
static int f_draw_billboard_off(lua_State *const L)
{
	fxb_rec *const r = (fxb_rec *)fx_at(L, FX_BILLBOARDS);
	if (r) {
		r->on = 0;
	}
	return 0;
}

/* ripples(n, opts): an effect's set of n ripples (all off): each a band of the finished frame round a world point's screen
 * x, rows `first` to `last` by `step`, the strip at row r `base` + 2 ((tri(r) amp) / 0x1000) wide, tri(r) = r below `mid`
 * else 2 mid - r, moved sideways by sin(phase + k step_k) / div (k the strip's index), both clamped to 0 .. `right` - its
 * width, the source the unmoved place; with `lines`, over each strip a one-row flat line its width plus
 * sin(mul phase + k line_step) line_amp / 0x1000 long, centred on the point, grey ~r, ABR line_abr; all at OT otz - near,
 * drawn while 0 <= otz - near < 0x1000.
 * opts: { near, rows = { first, last, step }, width = { base, mid }, shift = { div, step }, lines = { amp, step, mul, abr },
 * right } */
static int f_draw_ripples(lua_State *const L)
{
	lua_Integer const n = luaL_checkinteger(L, 1);
	luaL_checktype(L, 2, LUA_TTABLE);
	fx_set *o = g_fx_owner && n >= 1 && n <= 64 ? fx_alloc(g_fx_owner, FX_RIPPLES, (int)n) : NULL;
	if (!o) {
		lua_pushnil(L); return 1;
	}
	fx_ripple_opts *const ro = &o->ro;
	ro->near = opt_field(L, 2, "near", 0);
	ro->right = opt_field(L, 2, "right", 0x1ff);
	if (lua_getfield(L, 2, "rows") == LUA_TTABLE) {
		lua_rawgeti(L, -1, 1); ro->first = (s32)lua_tointeger(L, -1); lua_pop(L, 1);
		lua_rawgeti(L, -1, 2); ro->last = (s32)lua_tointeger(L, -1); lua_pop(L, 1);
		lua_rawgeti(L, -1, 3); ro->step = (s32)lua_tointeger(L, -1); lua_pop(L, 1);
	}
	lua_pop(L, 1);
	if (lua_getfield(L, 2, "width") == LUA_TTABLE) {
		lua_rawgeti(L, -1, 1); ro->base = (s32)lua_tointeger(L, -1); lua_pop(L, 1);
		lua_rawgeti(L, -1, 2); ro->mid = (s32)lua_tointeger(L, -1); lua_pop(L, 1);
	}
	lua_pop(L, 1);
	if (lua_getfield(L, 2, "shift") == LUA_TTABLE) {
		lua_rawgeti(L, -1, 1); ro->shift_div = (s32)lua_tointeger(L, -1); lua_pop(L, 1);
		lua_rawgeti(L, -1, 2); ro->shift_step = (s32)lua_tointeger(L, -1); lua_pop(L, 1);
	}
	lua_pop(L, 1);
	if (lua_getfield(L, 2, "lines") == LUA_TTABLE) {
		ro->lines = true;
		lua_rawgeti(L, -1, 1); ro->line_amp = (s32)lua_tointeger(L, -1); lua_pop(L, 1);
		lua_rawgeti(L, -1, 2); ro->line_step = (s32)lua_tointeger(L, -1); lua_pop(L, 1);
		lua_rawgeti(L, -1, 3); ro->line_mul = (s32)lua_tointeger(L, -1); lua_pop(L, 1);
		lua_rawgeti(L, -1, 4); ro->line_abr = (s32)lua_tointeger(L, -1); lua_pop(L, 1);
	}
	lua_pop(L, 1);
	if (ro->step < 1) {
		ro->step = 1;
	}
	if (!ro->shift_div) {
		ro->shift_div = 1;
	}
	lua_pushinteger(L, o->idx);
	return 1;
}

/* ripple(set, i, x, y, z, phase, amp): ripple i on at the world point, with its phase (4096 a turn) and amplitude (0x1000
 * = 1) */
static int f_draw_ripple(lua_State *const L)
{
	fxr_rec *const r = (fxr_rec *)fx_at(L, FX_RIPPLES);
	if (!r) {
		return 0;
	}
	for (int k = 0; k < 3; k++) {
		r->p[k] = (s32)luaL_checkinteger(L, 3 + k);
	}
	r->phase = (s32)luaL_checkinteger(L, 6);
	r->amp = (s32)luaL_checkinteger(L, 7);
	r->on = 1;
	return 0;
}

/* ripple_off(set, i) */
static int f_draw_ripple_off(lua_State *const L)
{
	fxr_rec *const r = (fxr_rec *)fx_at(L, FX_RIPPLES);
	if (r) {
		r->on = 0;
	}
	return 0;
}

/* sprites(n[, { mx, dx, bias, common, atlas }]): an effect's set of n sprites (all off): rectangles at a world point's screen
 * point, half wide (kx / otz) (times mx / dx), from sy + ya (ky / otz) to sy + yb (ky / otz), in integers; kept for
 * (otz - 0x60) & 0xffffffff < 0x1000, at OT otz + bias */
static int f_draw_sprites(lua_State *const L)
{
	lua_Integer const n = luaL_checkinteger(L, 1);
	fx_set *o = g_fx_owner && n >= 1 && n <= 4096 ? fx_alloc(g_fx_owner, FX_SPRITES, (int)n) : NULL;
	if (!o) {
		lua_pushnil(L); return 1;
	}
	o->aspect_mul = o->aspect_div = 1;
	if (lua_istable(L, 2)) {
		o->aspect_mul = opt_field(L, 2, "mx", 1); o->aspect_div = opt_field(L, 2, "dx", 1);
		o->otz_bias = opt_field(L, 2, "bias", 0);
		o->screen = opt_field(L, 2, "common", 0) != 0;   /* the shared sheet */
		o->view = opt_field(L, 2, "atlas", 0) != 0;     /* the body atlas */
		if (!o->aspect_div) {
			o->aspect_div = 1;
		}
	}
	lua_pushinteger(L, o->idx);
	return 1;
}

/* sprite(set, i, x, y, z, kx, ky, u0, u1, v0, v1, shade, row, abr[, ya, yb[, mirror]]): sprite i on: u0 at corners 0 and 2,
 * v0 at 0 and 1 (ya -1, yb 1 by default: centred); mirror: x the other way round */
static int f_draw_sprite(lua_State *const L)
{
	fxs_rec *const r = (fxs_rec *)fx_at(L, FX_SPRITES);
	if (!r) {
		return 0;
	}
	for (int k = 0; k < 3; k++) {
		r->p[k] = (s32)luaL_checkinteger(L, 3 + k);
	}
	r->kx = (s32)luaL_checkinteger(L, 6); r->ky = (s32)luaL_checkinteger(L, 7);
	r->u0 = (u8)luaL_checkinteger(L, 8); r->u1 = (u8)luaL_checkinteger(L, 9);
	r->v0 = (u8)luaL_checkinteger(L, 10); r->v1 = (u8)luaL_checkinteger(L, 11);
	memset(r->shade, (u8)luaL_checkinteger(L, 12), 4);
	r->row = (u8)luaL_checkinteger(L, 13);
	r->abr = (s8)luaL_checkinteger(L, 14);
	r->ya = (s16)luaL_optinteger(L, 15, -1); r->yb = (s16)luaL_optinteger(L, 16, 1);
	r->mirror = (u8)lua_toboolean(L, 17);
	r->on = 1;
	return 0;
}

/* sprite_shades(set, i, s0, s1, s2, s3): sprite i's corners' brightness */
static int f_draw_sprite_shades(lua_State *const L)
{
	fxs_rec *const r = (fxs_rec *)fx_at(L, FX_SPRITES);
	if (r) {
		for (int k = 0; k < 4; k++) {
			r->shade[k] = (u8)luaL_checkinteger(L, 3 + k);
		}
	}
	return 0;
}

static int f_draw_sprite_off(lua_State *const L)
{
	fxs_rec *const r = (fxs_rec *)fx_at(L, FX_SPRITES);
	if (r) {
		r->on = 0;
	}
	return 0;
}

/* quads(n[, { upto, bias, floor1, common, atlas }]): an effect's set of n quads (all off): four world corners (0 1 / 2 3)
 * projected, at their otz's mean (in integers), kept for (mean - 0x60) & 0xffffffff < 0x1000 (upto: <= 0x1000), at OT mean
 * + bias (floor1: at least 1); or (quad_screen) screen quads as given */
static int f_draw_quads(lua_State *const L)
{
	lua_Integer const n = luaL_checkinteger(L, 1);
	fx_set *o = g_fx_owner && n >= 1 && n <= 4096 ? fx_alloc(g_fx_owner, FX_QUADS, (int)n) : NULL;
	if (!o) {
		lua_pushnil(L); return 1;
	}
	if (lua_istable(L, 2)) {
		o->upto = opt_field(L, 2, "upto", 0) != 0;
		o->floor1 = opt_field(L, 2, "floor1", 0) != 0;
		o->otz_bias = opt_field(L, 2, "bias", 0);
		o->turned = opt_field(L, 2, "common", 0) != 0;   /* the shared sheet */
		o->view = opt_field(L, 2, "atlas", 0) != 0;      /* the body atlas */
	}
	lua_pushinteger(L, o->idx);
	return 1;
}

/* quad(set, i, x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3, u0, u1, v0, v1, shade, row, abr[, flat[, view]]): quad i on:
 * u0 at corners 0 and 2, v0 at 0 and 1; flat: untextured; view: the corners in view space (the effect's project_view) */
static int f_draw_quad(lua_State *const L)
{
	fxq_rec *const r = (fxq_rec *)fx_at(L, FX_QUADS);
	if (!r) {
		return 0;
	}
	for (int k = 0; k < 4; k++) {
		for (int j = 0; j < 3; j++) {
			r->c[k][j] = (s32)luaL_checkinteger(L, 3 + k * 3 + j);
		}
	}
	u8 const u0 = (u8)luaL_checkinteger(L, 15), u1 = (u8)luaL_checkinteger(L, 16), v0 = (u8)luaL_checkinteger(L, 17), v1 = (u8)luaL_checkinteger(L, 18);
	r->u[0] = r->u[2] = u0; r->u[1] = r->u[3] = u1; r->v[0] = r->v[1] = v0; r->v[2] = r->v[3] = v1;
	memset(r->shade, (u8)luaL_checkinteger(L, 19), 4);
	r->row = (u8)luaL_checkinteger(L, 20);
	r->abr = (s8)luaL_checkinteger(L, 21);
	r->flat = (u8)lua_toboolean(L, 22);
	r->atlas = (u8)lua_toboolean(L, 23);   /* here: the view space */
	r->back = r->screen = 0;
	r->on = 1;
	return 0;
}

/* quad_screen(set, i, x0, y0, x1, y1, x2, y2, x3, y3, u0, u1, v0, v1, shade, row, abr, otz): quad i on as a screen quad: its
 * corners in screen pixels (0 1 / 2 3), its OT `otz` */
static int f_draw_quad_screen(lua_State *const L)
{
	fxq_rec *const r = (fxq_rec *)fx_at(L, FX_QUADS);
	if (!r) {
		return 0;
	}
	for (int k = 0; k < 4; k++) {
		r->c[k][0] = (s32)luaL_checkinteger(L, 3 + 2 * k); r->c[k][1] = (s32)luaL_checkinteger(L, 4 + 2 * k); r->c[k][2] = 0;
	}
	u8 const u0 = (u8)luaL_checkinteger(L, 11), u1 = (u8)luaL_checkinteger(L, 12), v0 = (u8)luaL_checkinteger(L, 13), v1 = (u8)luaL_checkinteger(L, 14);
	r->u[0] = r->u[2] = u0; r->u[1] = r->u[3] = u1; r->v[0] = r->v[1] = v0; r->v[2] = r->v[3] = v1;
	memset(r->shade, (u8)luaL_checkinteger(L, 15), 4);
	r->row = (u8)luaL_checkinteger(L, 16);
	r->abr = (s8)luaL_checkinteger(L, 17);
	r->sotz = (s32)luaL_checkinteger(L, 18);
	r->flat = r->atlas = r->back = 0;
	r->screen = 1;
	r->on = 1;
	return 0;
}

/* quad_back(set, i, u0, u1, v0, v1): quad i's texels when it turns away on the screen ((x1 - x0)(y2 - y0) - (y1 - y0)(x2 -
 * x0) below 0) */
static int f_draw_quad_back(lua_State *const L)
{
	fxq_rec *const r = (fxq_rec *)fx_at(L, FX_QUADS);
	if (!r) {
		return 0;
	}
	u8 const u0 = (u8)luaL_checkinteger(L, 3), u1 = (u8)luaL_checkinteger(L, 4), v0 = (u8)luaL_checkinteger(L, 5), v1 = (u8)luaL_checkinteger(L, 6);
	r->bu[0] = r->bu[2] = u0; r->bu[1] = r->bu[3] = u1; r->bv[0] = r->bv[1] = v0; r->bv[2] = r->bv[3] = v1;
	r->back = 1;
	return 0;
}

static int f_draw_quad_off(lua_State *const L)
{
	fxq_rec *const r = (fxq_rec *)fx_at(L, FX_QUADS);
	if (r) {
		r->on = 0;
	}
	return 0;
}

/* bands(n, { width }): an effect's set of n bands (all off): from one world point's screen point to another's, width / otz at
 * each end across the line between them (the far end's second corner offset by the near end's: the overlay's), at OT the
 * ends' otz mean, kept for (mean - 0x60) & 0xffffffff < 0x1000 with neither otz 0 (both 0 taken as 1) */
static int f_draw_bands(lua_State *const L)
{
	lua_Integer const n = luaL_checkinteger(L, 1);
	fx_set *o = g_fx_owner && n >= 1 && n <= 4096 ? fx_alloc(g_fx_owner, FX_BANDS, (int)n) : NULL;
	if (!o) {
		lua_pushnil(L); return 1;
	}
	o->width = lua_istable(L, 2) ? opt_field(L, 2, "width", 0x1200) : 0x1200;
	lua_pushinteger(L, o->idx);
	return 1;
}

/* band(set, i, ax, ay, az, bx, by, bz, ua, ub, v0, v1, row, abr): band i on: u ua at the first end, ub at the second, v0 / v1
 * across */
static int f_draw_band(lua_State *const L)
{
	fxn_rec *const r = (fxn_rec *)fx_at(L, FX_BANDS);
	if (!r) {
		return 0;
	}
	for (int k = 0; k < 3; k++) {
		r->a[k] = (s32)luaL_checkinteger(L, 3 + k); r->b[k] = (s32)luaL_checkinteger(L, 6 + k);
	}
	u8 const ua = (u8)luaL_checkinteger(L, 9), ub = (u8)luaL_checkinteger(L, 10), v0 = (u8)luaL_checkinteger(L, 11), v1 = (u8)luaL_checkinteger(L, 12);
	r->u[0] = r->u[1] = ua; r->u[2] = r->u[3] = ub; r->v[0] = r->v[2] = v0; r->v[1] = r->v[3] = v1;
	r->row = (u8)luaL_checkinteger(L, 13);
	r->abr = (s8)luaL_checkinteger(L, 14);
	r->shade = 0x80;
	r->on = 1;
	return 0;
}

static int f_draw_band_off(lua_State *const L)
{
	fxn_rec *const r = (fxn_rec *)fx_at(L, FX_BANDS);
	if (r) {
		r->on = 0;
	}
	return 0;
}

/* discs(n, { radius, aspect = { mul, div }, bias }): an effect's set of n discs (all off): 16 flat triangles round a world
 * point's screen point, radius / otz across ((sin r >> 12) mul / div in x), the centre's colour to the rim's, at OT otz +
 * bias, kept for (otz - 0x60) & 0xffffffff < 0x1000 */
static int f_draw_discs(lua_State *const L)
{
	lua_Integer const n = luaL_checkinteger(L, 1);
	fx_set *o = g_fx_owner && n >= 1 && n <= 64 ? fx_alloc(g_fx_owner, FX_DISCS, (int)n) : NULL;
	if (!o) {
		lua_pushnil(L); return 1;
	}
	o->radius = 30000; o->aspect_mul = o->aspect_div = 1;
	if (lua_istable(L, 2)) {
		o->radius = opt_field(L, 2, "radius", 30000);
		o->otz_bias = opt_field(L, 2, "bias", 0);
		if (lua_getfield(L, 2, "aspect") == LUA_TTABLE) {
			lua_rawgeti(L, -1, 1); o->aspect_mul = (s32)lua_tointeger(L, -1); lua_pop(L, 1);
			lua_rawgeti(L, -1, 2); o->aspect_div = (s32)lua_tointeger(L, -1); lua_pop(L, 1);
		}
		lua_pop(L, 1);
		if (!o->aspect_div) {
			o->aspect_div = 1;
		}
	}
	lua_pushinteger(L, o->idx);
	return 1;
}

/* disc(set, i, x, y, z, r, g, b, r2, g2, b2, abr): disc i on at the point, the centre's colour then the rim's */
static int f_draw_disc(lua_State *const L)
{
	fxd_rec *const r = (fxd_rec *)fx_at(L, FX_DISCS);
	if (!r) {
		return 0;
	}
	for (int k = 0; k < 3; k++) {
		r->p[k] = (s32)luaL_checkinteger(L, 3 + k);
	}
	for (int k = 0; k < 3; k++) {
		r->centre[k] = (u8)luaL_checkinteger(L, 6 + k); r->rim[k] = (u8)luaL_checkinteger(L, 9 + k);
	}
	r->abr = (s8)luaL_checkinteger(L, 12);
	r->on = 1;
	return 0;
}

static int f_draw_disc_off(lua_State *const L)
{
	fxd_rec *const r = (fxd_rec *)fx_at(L, FX_DISCS);
	if (r) {
		r->on = 0;
	}
	return 0;
}

static bool fx_visible(s32 const otz) { return (u32)(otz - 0x60) < 0x1000u; }

static bust_attack_quad *fx_quad(bust_attack_quad *out, int *n, int max)
{
	if (*n >= max) {
		return NULL;
	}
	bust_attack_quad *const q = &out[(*n)++];
	memset(q, 0, sizeof *q);
	return q;
}

/* bust.billboard's and bust.rot_billboard's quads (effect.c f_billboard, f_rot_billboard) */
static bool fx_draw_billboards(fx_set const *o, bust_attack_project project, void *user, bust_attack_quad *out, int *n, int max)
{
	for (int i = 0; i < o->n; i++) {
		fxb_rec const *const r = &((fxb_rec const *)o->r)[i];
		if (!r->on) {
			continue;
		}
		s32 sx, sy, otz;
		if (!project || !project(user, r->p, &sx, &sy, &otz) || !fx_visible(otz)) {
			continue;
		}
		bust_attack_quad *q = fx_quad(out, n, max);
		if (!q) {
			return false;
		}
		s32 const w = r->w, h = r->h, scale = r->scale;
		if (o->turned) {
			s32 const c = bust_sin((r->angle & 0xfff) + 0x400), sn = bust_sin(r->angle & 0xfff);
			s32 const x3 = ((((c * w - sn * h) * scale) >> 12) * 32) / 5 / otz, y4 = ((((sn * w + c * h) * scale) >> 12) * 4) / otz;
			s32 const x5 = ((((c * -w - sn * h) * scale) >> 12) * 32) / 5 / otz, y6 = ((((sn * -w + c * h) * scale) >> 12) * 4) / otz;
			q->x[0] = (s16)(sx - x3); q->y[0] = (s16)(sy - y4);
			q->x[1] = (s16)(sx - x5); q->y[1] = (s16)(sy - y6);
			q->x[2] = (s16)(sx + x5); q->y[2] = (s16)(sy + y6);
			q->x[3] = (s16)(sx + x3); q->y[3] = (s16)(sy + y4);
		} else {
			s32 const hw = ((w * scale * 0x20) / 5) / otz, hh = (h * scale * 4) / otz;
			q->x[0] = q->x[2] = (s16)(sx - hw); q->x[1] = q->x[3] = (s16)(sx + hw);
			q->y[0] = q->y[1] = (s16)(sy - hh); q->y[2] = q->y[3] = (s16)(sy + hh);
		}
		q->u[0] = q->u[2] = (u8)r->u; q->u[1] = q->u[3] = (u8)(r->u + w - 1);
		q->v[0] = q->v[1] = (u8)r->v; q->v[2] = q->v[3] = (u8)(r->v + h - 1);
		for (int k = 0; k < 4; k++) {
			q->shade[k] = r->bright;
		}
		q->abr = r->abr;
		q->row = r->row;
		q->otz = otz;
		q->common = r->common;
		q->atlas = r->atlas;
	}
	return true;
}

static s32 fx_clamp(s32 x, s32 const wd, s32 const right)
{
	if (x < 0) {
		x = 0;
	}
	if (x > right - wd) {
		x = right - wd;
	}
	return x;
}

static bool fx_draw_ripples(fx_set const *o, bust_attack_project project, void *user, bust_attack_quad *out, int *n, int max)
{
	fx_ripple_opts const *const ro = &o->ro;
	for (int i = 0; i < o->n; i++) {
		fxr_rec const *const r = &((fxr_rec const *)o->r)[i];
		if (!r->on) {
			continue;
		}
		s32 sx, sy, otz;
		if (!project || !project(user, r->p, &sx, &sy, &otz) || (u32)(otz - ro->near) >= 0x1000u) {
			continue;
		}
		s32 const z = otz - ro->near > 1 ? otz - ro->near : 1;
		s32 k14 = 0, k15 = 0;
		for (s32 row = ro->first; row <= ro->last; row += ro->step) {
			s32 const tri = row > ro->mid - 1 ? 2 * ro->mid - row : row;
			s32 const wd = (s32)((s64)tri * r->amp / 0x1000) * 2 + ro->base;
			s32 const x = fx_clamp(sx - (wd >> 1), wd, ro->right);
			s32 const dx = fx_clamp(x + bust_sin((r->phase + k14) & 0xfff) / ro->shift_div, wd, ro->right);
			bust_attack_quad *q = fx_quad(out, n, max);
			if (!q) {
				return false;
			}
			q->x[0] = q->x[2] = (s16)dx; q->x[1] = q->x[3] = (s16)(dx + wd);
			q->y[0] = q->y[1] = (s16)row; q->y[2] = q->y[3] = (s16)(row + ro->step);
			q->fu[0] = q->fu[2] = (s16)x; q->fu[1] = q->fu[3] = (s16)(x + wd);
			q->fv[0] = q->fv[1] = (s16)row; q->fv[2] = q->fv[3] = (s16)(row + ro->step);
			for (int k = 0; k < 4; k++) {
				q->shade[k] = 0x80;
			}
			q->frame = true;
			q->abr = -1;
			q->otz = z;
			if (ro->lines) {
				s32 const len = wd + bust_sin((r->phase * ro->line_mul + k15) & 0xfff) * ro->line_amp / 0x1000;
				s32 const x0 = sx - len / 2;
				if (!(q = fx_quad(out, n, max))) {
					return false;
				}
				q->x[0] = q->x[2] = (s16)x0; q->x[1] = q->x[3] = (s16)(x0 + len);
				q->y[0] = q->y[1] = (s16)row; q->y[2] = q->y[3] = (s16)(row + 1);
				for (int k = 0; k < 4; k++) {
					q->shade[k] = (u8)~row;
				}
				q->flat = true;
				q->abr = (s8)ro->line_abr;
				q->otz = z;
			}
			k14 += ro->shift_step; k15 += ro->line_step;
		}
	}
	return true;
}

static bool fx_draw_sprites(fx_set const *o, bust_attack_project project, void *user, bust_attack_quad *out, int *n, int max)
{
	for (int i = 0; i < o->n; i++) {
		fxs_rec const *r = &((fxs_rec const *)o->r)[i];
		if (!r->on) {
			continue;
		}
		s32 sx, sy, otz;
		if (!project || !project(user, r->p, &sx, &sy, &otz) || !fx_visible(otz)) {
			continue;
		}
		bust_attack_quad *const q = fx_quad(out, n, max);
		if (!q) {
			return false;
		}
		s32 hw = r->kx / otz;
		if (o->aspect_mul != 1 || o->aspect_div != 1) {
			hw = hw * o->aspect_mul / o->aspect_div;
		}
		if (r->mirror) {
			hw = -hw;
		}
		s32 const dy = r->ky / otz;
		q->x[0] = q->x[2] = (s16)(sx - hw); q->x[1] = q->x[3] = (s16)(sx + hw);
		q->y[0] = q->y[1] = (s16)(sy + r->ya * dy); q->y[2] = q->y[3] = (s16)(sy + r->yb * dy);
		q->u[0] = q->u[2] = r->u0; q->u[1] = q->u[3] = r->u1;
		q->v[0] = q->v[1] = r->v0; q->v[2] = q->v[3] = r->v1;
		memcpy(q->shade, r->shade, 4);
		q->row = r->row; q->abr = r->abr; q->otz = otz + o->otz_bias;
		q->common = o->screen; q->atlas = o->view;
	}
	return true;
}

static bool fx_draw_quads(fx_set const *o, bust_attack_project project, bust_attack_project project_view, void *user, bust_attack_quad *out,
	int *n, int max)
{
	for (int i = 0; i < o->n; i++) {
		fxq_rec const *r = &((fxq_rec const *)o->r)[i];
		if (!r->on) {
			continue;
		}
		s32 xs[4], ys[4], oz = 0;
		if (r->screen) {
			for (int k = 0; k < 4; k++) {
				xs[k] = r->c[k][0]; ys[k] = r->c[k][1];
			}
			oz = r->sotz;
		} else {
			bool ok = true;
			bust_attack_project const pj = r->atlas ? project_view : project;
			for (int k = 0; k < 4; k++) {
				if (!ok) {
					break;
				}
				s32 z = 0;
				ok = pj && pj(user, r->c[k], &xs[k], &ys[k], &z);
				oz += z;
			}
			if (!ok) {
				continue;
			}
			oz /= 4;
			if (o->upto ? (u32)(oz - 0x60) > 0x1000u : (u32)(oz - 0x60) >= 0x1000u) {
				continue;
			}
			oz += o->otz_bias;
			if (o->floor1 && oz < 1) {
				oz = 1;
			}
		}
		bust_attack_quad *const q = fx_quad(out, n, max);
		if (!q) {
			return false;
		}
		bool const back = r->back && (s64)(xs[1] - xs[0]) * (ys[2] - ys[0]) - (s64)(ys[1] - ys[0]) * (xs[2] - xs[0]) < 0;
		for (int k = 0; k < 4; k++) {
			q->x[k] = (s16)xs[k]; q->y[k] = (s16)ys[k];
			q->u[k] = back ? r->bu[k] : r->u[k]; q->v[k] = back ? r->bv[k] : r->v[k];
		}
		memcpy(q->shade, r->shade, 4);
		q->row = r->row; q->abr = r->abr; q->otz = oz; q->flat = r->flat;
		q->common = o->turned; q->atlas = o->view;
	}
	return true;
}

static bool fx_draw_bands(fx_set const *o, bust_attack_project project, void *user, bust_attack_quad *out, int *n, int max)
{
	for (int i = 0; i < o->n; i++) {
		fxn_rec const *const r = &((fxn_rec const *)o->r)[i];
		if (!r->on) {
			continue;
		}
		s32 ax, ay, za, bx, by, zb;
		if (!project || !project(user, r->a, &ax, &ay, &za) || !project(user, r->b, &bx, &by, &zb)) {
			continue;
		}
		if (za == 0 && zb == 0) {
			za = zb = 1;
		}
		s32 const avg = (za + zb) / 2;
		if ((u32)(avg - 0x60) >= 0x1000u || za == 0 || zb == 0) {
			continue;
		}
		f64 const dx = (f64)(bx - ax), dy = (f64)(by - ay), len = sqrt(dx * dx + dy * dy);
		s64 const nx = len > 0 ? (s64)trunc(dx * 4096.0 / len) : 0, ny = len > 0 ? (s64)trunc(dy * 4096.0 / len) : 0;
		s64 const ka = o->width / za, kb = o->width / zb;
		s64 const xa = ny * ka / 2048, ya = nx * ka / 4096, xb = ny * kb / 2048, yb = nx * kb / 4096;
		bust_attack_quad *const q = fx_quad(out, n, max);
		if (!q) {
			return false;
		}
		q->x[0] = (s16)(ax + xa); q->x[1] = (s16)(ax - xa); q->x[2] = (s16)(bx + xb); q->x[3] = (s16)(bx - xb);
		q->y[0] = (s16)(ay - ya); q->y[1] = (s16)(ay + ya); q->y[2] = (s16)(by - yb); q->y[3] = (s16)(by + ya);   /* the near end's for the last */
		memcpy(q->u, r->u, 4); memcpy(q->v, r->v, 4);
		memset(q->shade, r->shade, 4);
		q->row = r->row; q->abr = r->abr; q->otz = avg;
	}
	return true;
}

static bool fx_draw_discs(fx_set const *o, bust_attack_project project, void *user, bust_attack_quad *out, int *n, int max)
{
	for (int i = 0; i < o->n; i++) {
		fxd_rec const *const r = &((fxd_rec const *)o->r)[i];
		if (!r->on) {
			continue;
		}
		s32 sx, sy, otz;
		if (!project || !project(user, r->p, &sx, &sy, &otz) || !fx_visible(otz)) {
			continue;
		}
		s32 const rad = o->radius / otz;
		s32 px[17], py[17];
		for (int k = 0; k < 16; k++) {
			px[k] = ((bust_sin((k << 8) + 0x400) * rad) >> 12) * o->aspect_mul / o->aspect_div + sx;
			py[k] = ((bust_sin(k << 8) * rad) >> 12) + sy;
		}
		px[16] = px[0]; py[16] = py[0];
		for (int k = 0; k < 16; k++) {
			bust_attack_quad *const q = fx_quad(out, n, max);
			if (!q) {
				return false;
			}
			s32 const x[4] = { sx, px[k], px[k + 1], px[k + 1] }, y[4] = { sy, py[k], py[k + 1], py[k + 1] };
			for (int j = 0; j < 4; j++) {
				q->x[j] = (s16)x[j]; q->y[j] = (s16)y[j]; memcpy(q->col[j], j ? r->rim : r->centre, 3);
			}
			q->flat = q->rgb = true;
			q->abr = r->abr; q->otz = otz + o->otz_bias;
		}
	}
	return true;
}

int bust_objects_fx_draw(void const *const owner, bust_attack_project project, bust_attack_project project_view, void *user, bust_attack_quad *out, int n,
	int max)
{
	int const count = fx_count(owner);
	for (int k = 1; k <= count; k++) {   /* in the order they were made */
		fx_set const *o = fx_nth(owner, k);
		if (!o) {
			continue;
		}
		bool more = true;
		switch (o->kind) {
		case FX_BILLBOARDS: more = fx_draw_billboards(o, project, user, out, &n, max); break;
		case FX_RIPPLES: more = fx_draw_ripples(o, project, user, out, &n, max); break;
		case FX_SPRITES: more = fx_draw_sprites(o, project, user, out, &n, max); break;
		case FX_QUADS: more = fx_draw_quads(o, project, project_view, user, out, &n, max); break;
		case FX_BANDS: more = fx_draw_bands(o, project, user, out, &n, max); break;
		case FX_DISCS: more = fx_draw_discs(o, project, user, out, &n, max); break;
		}
		if (!more) {
			break;
		}
	}
	return n;
}

void bust_objects_register_draw(lua_State *const L)
{
	static bust_api_reg const REGS[] = {
#define BUST_API(o, t, n, f, a, d) BUST_API_REG_IF_DRAW_##o(t, n, f)
		BUST_API_LIST   /* script/api_list.h */
#undef BUST_API
	};
	bust_api_register(L, REGS, (int)(sizeof REGS / sizeof REGS[0]));
}
