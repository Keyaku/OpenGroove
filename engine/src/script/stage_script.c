/* stage_script.c — see stage_script.h. */
#include "stage_script.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lauxlib.h"
#include "lua.h"
#include "lua_util.h"

#include "../game/beat.h"
#include "../game/chart.h"
#include "../game/cue.h"
#include "../game/roster.h"
#include "../util/sect.h"
#include "api.h"
#include "api_list.h"
#include "content.h"
#include "custom_stage.h"
#include "disc_params.h"
#include "host.h"
#include "objects.h"
#include "script.h"
#include "script_prof.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846   /* strict C11 <math.h> does not define it; defined here */
#endif

static void pano_lists_free(void);
static int g_pano_count, g_inst_count;   /* the panorama lists the scripts wrote (f_pano), the round's instances */
/* The instances whose module has a draw(self, ctx) or a late_draw(self, ctx) hook ([0] and [1]), and how many: a round
 * with none calls no Lua in a draw. */
static bool g_inst_draws[2][BUST_HOST_STAGE_SLOTS];
static int g_draw_hooks;
static bool g_in_draw;   static int f_pano(lua_State *L);

/* The call being made. */
static struct {
	bust_battle_setup *s;
	bust_battle_state *b;
	bust_renderer *r;
	mat4 const *view;   /* the draw's */
	int inst;           /* the instance whose init or hook runs (-1 none) */
} C;

static lua_State *state(void)
{
	bust_script *const s = bust_content_runtime();
	return s ? bust_script_state(s) : NULL;
}

static s64 arg_i(lua_State *const L, int const i) { return (s64)luaL_checkinteger(L, i); }

static int f_node_count(lua_State *const L)
{
	lua_pushinteger(L, C.s && C.s->stage_loaded ? C.s->stage.mesh.node_count : 0);
	return 1;
}

/* hinge(node, rx, ry, rz[, parent]) */
static int f_hinge(lua_State *const L)
{
	bust_scene *const sc = C.s ? C.s->scene : NULL;
	if (!sc || sc->pose_op_count >= BUST_POSE_OPS) {
		return 0;
	}
	bust_pose_op *const op = &sc->pose_ops[sc->pose_op_count++];
	memset(op, 0, sizeof *op);
	op->kind = BUST_POSE_HINGE;
	op->node = (s16)arg_i(L, 1);
	for (int k = 0; k < 3; k++) {
		op->rot[k] = (s16)arg_i(L, 2 + k);
	}
	op->parent = (s16)luaL_optinteger(L, 5, -1);
	return 0;
}

/* A stage TIM the script reads or writes: its plane kept in memory from its first use on (gfx.h bust_gfx_texture_keep),
 * so a later read or write does not wait for a read back from the GPU after the renderer gave the plane up */
static void tim_keep(u32 const id)
{
	if (id) {
		bust_gfx_texture_keep(C.r, id);
	}
}

/* A block of stage TIM `src`'s index plane as it stands written into TIM `tim`'s (texture pixels) */
static void copy_between(bust_battle_setup const *const s, int const tim, int const src, int const sx, int const sy, int const dx, int const dy, int const w, int const h)
{
	if (src < 0 || src >= s->stage.tim_count || !s->stage.tim_texture[src] || w <= 0 || h <= 0 || sx < 0 || sy < 0) {
		return;
	}
	tim_keep(s->stage.tim_texture[src]);
	tim_keep(s->stage.tim_texture[tim]);
	u8 *const blk = bust_calloc((size_t)w * (size_t)h, 1);
	if (!blk) {
		return;
	}
	if (bust_gfx_texture_read_block(C.r, s->stage.tim_texture[src], sx, sy, w, h, blk)) {
		bust_gfx_texture_write_block(C.r, s->stage.tim_texture[tim], dx, dy, blk, w, w, h);
	}
	bust_free(blk);
}

/* move_image(tim, sx, sy, w, h, dx, dy[, src_tim]): the original's MoveImage onto a stage TIM's image, from the same TIM's
 * image or src_tim's (of the same pixel depth), in VRAM halfwords from each image's origin (the overlays' rects: a TIM
 * descriptor's image x / y plus offsets), as texture pixels */
static int f_move_image(lua_State *const L)
{
	bust_battle_setup const *const s = C.s;
	int const tim = (int)arg_i(L, 1);
	if (!s || !C.r || tim < 0 || tim >= s->stage.tim_count || !s->stage.tim_texture[tim]) {
		return 0;
	}
	int const k = s->stage.tims[tim].px_per_hw;
	if (!k) {
		return 0;
	}
	int const sx = (int)arg_i(L, 2), sy = (int)arg_i(L, 3), w = (int)arg_i(L, 4), h = (int)arg_i(L, 5), dx = (int)arg_i(L, 6), dy = (int)arg_i(L, 7);
	if (lua_isnoneornil(L, 8)) {
		tim_keep(s->stage.tim_texture[tim]);
		bust_gfx_texture_copy_block(C.r, s->stage.tim_texture[tim], sx * k, sy, dx * k, dy, w * k, h);
		return 0;
	}
	int const src = (int)arg_i(L, 8);
	if (src < 0 || src >= s->stage.tim_count || s->stage.tims[src].px_per_hw != k) {
		return 0;   /* halfwords move as pixels only at one depth */
	}
	copy_between(s, tim, src, sx * k, sy, dx * k, dy, w * k, h);
	return 0;
}

/* copy_block(tim, sx, sy, dx, dy, w, h[, src_tim]): a block of the stage TIM's texture copied within it, or from another
 * indexed stage TIM's texture as it stands (pixels) */
static int f_copy_block(lua_State *const L)
{
	bust_battle_setup const *const s = C.s;
	int const tim = (int)arg_i(L, 1);
	if (!s || !C.r || tim < 0 || tim >= s->stage.tim_count || !s->stage.tim_texture[tim]) {
		return 0;
	}
	int const sx = (int)arg_i(L, 2), sy = (int)arg_i(L, 3), dx = (int)arg_i(L, 4), dy = (int)arg_i(L, 5), w = (int)arg_i(L, 6), h = (int)arg_i(L, 7);
	if (lua_isnoneornil(L, 8)) {
		tim_keep(s->stage.tim_texture[tim]);
		bust_gfx_texture_copy_block(C.r, s->stage.tim_texture[tim], sx, sy, dx, dy, w, h);
		return 0;
	}
	copy_between(s, tim, (int)arg_i(L, 8), sx, sy, dx, dy, w, h);
	return 0;
}

/* floor_grid(): the floor's tiles across (0 without a floor) */
static int f_floor_grid(lua_State *const L)
{
	lua_pushinteger(L, C.s && C.s->stage_loaded ? C.s->stage.floor_grid : 0);
	return 1;
}

/* floor_rows(rows): the floor tiles' CLUT rows, grid order (row-major), or nil for the floor's own */
static int f_floor_rows(lua_State *const L)
{
	bust_battle_setup *const s = C.s;
	if (!s) {
		return 0;
	}
	if (lua_isnoneornil(L, 1)) {
		s->stage.floor_rows = NULL; return 0;
	}
	luaL_checktype(L, 1, LUA_TTABLE);
	lua_Integer n = luaL_len(L, 1);
	for (lua_Integer k = 1; k <= n && k <= (lua_Integer)sizeof s->floor_rows; k++) {
		lua_rawgeti(L, 1, k);
		s->floor_rows[k - 1] = (u8)lua_tointeger(L, -1);
		lua_pop(L, 1);
	}
	s->stage.floor_rows = s->floor_rows;
	return 0;
}

/* light_column(light, column, r, g, b): a column (1..3) of a light's colour matrix: a dancer's (1, 2), or the stage's light 0
 * (0; kept until the light animation next publishes light 0, on a stage with an animated set) */
static int f_light_column(lua_State *const L)
{
	bust_scene *const sc = C.s ? C.s->scene : NULL;
	int i = (int)arg_i(L, 1) - 1, col = (int)arg_i(L, 2) - 1;
	if (!sc || i < -1 || i > 1 || col < 0 || col > 2) {
		return 0;
	}
	for (int k = 0; k < 3; k++) {
		s16 const v = (s16)arg_i(L, 3 + k);
		if (i >= 0) {
			sc->light[i].lcm[k][col] = v;
		} else {
			C.s->lights.l0.lcm[k][col] = v; sc->stage_light.lcm[k][col] = v;
		}
	}
	return 0;
}

/* node_vertices(node): a type-3 (data) node's vertices { { x, y, z, pad }, ... }, or nil */
static int f_node_vertices(lua_State *const L)
{
	bust_battle_setup const *const s = C.s;
	int n = (int)arg_i(L, 1);
	if (!s || !s->stage_loaded) {
		lua_pushnil(L); return 1;
	}
	bust_mesh const *const m = &s->stage.mesh;
	if (n < 0 || n >= m->node_count || m->nodes[n].type != 3) {
		lua_pushnil(L); return 1;
	}
	static s16 pts[4 * 1024];
	int count = bust_mesh_points(m, n, pts, 1024);
	if (count > 1024) {
		count = 1024;
	}
	lua_createtable(L, count, 0);
	for (int i = 0; i < count; i++) {
		lua_createtable(L, 4, 0);
		for (int k = 0; k < 4; k++) {
			lua_pushinteger(L, pts[4 * i + k]); lua_rawseti(L, -2, k + 1);
		}   /* x, y, z, pad */
		lua_rawseti(L, -2, (lua_Integer)i + 1);
	}
	return 1;
}







/* project(x, y, z): the world point through the overlay projection in this draw: sx, sy, depth, behind, flag_error, otz */
static int f_project(lua_State *const L)
{
	if (!C.s || !C.view) {
		lua_pushnil(L); return 1;
	}
	vec3 const at = v3((f32)luaL_checknumber(L, 1), (f32)luaL_checknumber(L, 2), (f32)luaL_checknumber(L, 3));
	bust_projected pr;
	bust_scene_project(C.s->scene, C.view, at, &pr);
	lua_pushnumber(L, pr.x);
	lua_pushnumber(L, pr.y);
	lua_pushinteger(L, pr.depth);
	lua_pushboolean(L, pr.behind);
	lua_pushboolean(L, pr.flag_error);
	lua_pushnumber(L, (lua_Number)bust_scene_view_otz(C.view, at));
	return 6;
}

/* x_shift(): what the projection adds to x on a frame wider than the console's 512 (half the extra width), so the drawn
 * frame spans x 0 .. 512 + 2 * x_shift in project()'s units */
static int f_x_shift(lua_State *const L)
{
	lua_pushinteger(L, C.s && C.s->scene ? C.s->scene->overlay_projection.x_shift : 0);
	return 1;
}


/* screen_size(): the drawing space's width and height */
static int f_screen_size(lua_State *const L)
{
	lua_pushinteger(L, C.r ? bust_gfx_width(C.r) : 512);
	lua_pushinteger(L, C.r ? bust_gfx_height(C.r) : 256);
	return 2;
}

/* screen_lines(): the original's display lines, 256 on PAL, 240 on NTSC-U (game/region.h): a y in the original's screen
 * is y * 256 / screen_lines() in the engine's 256-line frame. */
static int f_screen_lines(lua_State *const L)
{
	lua_pushinteger(L, bust_region_is_ntsc() ? 240 : 256);
	return 1;
}


/* rotate_f(rx, ry, rz, x, y, z): (x, y, z) through RotMatrix (the engine's float rotation), not rounded */
static int f_rotate_f(lua_State *const L)
{
	mat4 R = mat_rotate_ps1((s16)arg_i(L, 1), (s16)arg_i(L, 2), (s16)arg_i(L, 3));
	vec3 const w = mat_transform_dir(R, v3((f32)luaL_checknumber(L, 4), (f32)luaL_checknumber(L, 5), (f32)luaL_checknumber(L, 6)));
	lua_pushnumber(L, w.x); lua_pushnumber(L, w.y); lua_pushnumber(L, w.z);
	return 3;
}

/* The 3 x 4 matrices of the scripts: { m00, m01, m02, m03, m10, ..., m23 } (the engine's f32 values). */
static void push_mat(lua_State *const L, mat4 const *const m)
{
	lua_createtable(L, 12, 0);
	for (int r = 0; r < 3; r++) {
		for (int c = 0; c < 4; c++) {
			lua_pushnumber(L, m->m[r][c]); lua_rawseti(L, -2, r * 4 + c + 1);
		}
	}
}

/* the matrix into the table at `out` when there is one (no table made), else a new one; left on the stack */
static void push_mat_into(lua_State *const L, mat4 const *m, int const out)
{
	if (!lua_istable(L, out)) {
		push_mat(L, m); return;
	}
	for (int r = 0; r < 3; r++) {
		for (int c = 0; c < 4; c++) {
			lua_pushnumber(L, m->m[r][c]); lua_rawseti(L, out, r * 4 + c + 1);
		}
	}
	lua_pushvalue(L, out);
}

static mat4 mat_arg(lua_State *const L, int i)
{
	luaL_checktype(L, i, LUA_TTABLE);
	mat4 m = mat_identity();
	for (int r = 0; r < 3; r++) {
		for (int c = 0; c < 4; c++) {
			lua_rawgeti(L, i, r * 4 + c + 1); m.m[r][c] = (f32)lua_tonumber(L, -1); lua_pop(L, 1);
		}
	}
	return m;
}

/* node_world(node): its rest world matrix */
static int f_node_world(lua_State *const L)
{
	int n = (int)arg_i(L, 1);
	if (!C.s || !C.s->stage_loaded || n < 0 || n >= C.s->stage.mesh.node_count) {
		lua_pushnil(L); return 1;
	}
	push_mat(L, &C.s->stage.mesh.nodes[n].world);
	return 1;
}

/* yaw_scale(rx, ry, rz, yaw, scale, dx, dz[, out]): RotMatrixY(yaw) then ScaleMatrix(scale / 4096) about the point r, moved
 * by (dx, 0, dz) (the overlays' cosf / sinf over 4096 a turn), written into `out` when given */
static int f_yaw_scale(lua_State *const L)
{
	vec3 const rest = v3((f32)luaL_checknumber(L, 1), (f32)luaL_checknumber(L, 2), (f32)luaL_checknumber(L, 3));
	mat4 const m = bust_yaw_scale(rest, (s16)arg_i(L, 4), arg_i(L, 5), arg_i(L, 6), arg_i(L, 7));
	push_mat_into(L, &m, 8);
	return 1;
}

/* mat_mul(a, b[, out]): a x b, written into `out` when given (it may be a or b) */
static int f_mat_mul(lua_State *const L)
{
	mat4 const a = mat_arg(L, 1), b = mat_arg(L, 2), m = mat_mul(a, b);
	push_mat_into(L, &m, 3);
	return 1;
}

/* mat_inv(m): the inverse of an affine matrix */
static int f_mat_inv(lua_State *const L)
{
	mat4 a = mat_arg(L, 1), m = mat_invert(a);
	push_mat(L, &m);
	return 1;
}

/* transform(m, x, y, z): the point through the matrix (f32) */
static int f_transform(lua_State *const L)
{
	mat4 const m = mat_arg(L, 1);
	vec3 v = mat_transform_point(m, v3((f32)luaL_checknumber(L, 2), (f32)luaL_checknumber(L, 3), (f32)luaL_checknumber(L, 4)));
	lua_pushnumber(L, v.x); lua_pushnumber(L, v.y); lua_pushnumber(L, v.z);
	return 3;
}

/* subtree(node, m): the node and its subtree take m x their rest (BUST_POSE_SUBTREE) */
static int f_subtree(lua_State *const L)
{
	bust_scene *const sc = C.s ? C.s->scene : NULL;
	if (!sc || sc->pose_op_count >= BUST_POSE_OPS || sc->pose_mat_count >= BUST_POSE_MATS) {
		return 0;
	}
	mat4 const m = mat_arg(L, 2);
	sc->pose_mats[sc->pose_mat_count] = m;
	bust_pose_op *const op = &sc->pose_ops[sc->pose_op_count++];
	memset(op, 0, sizeof *op);
	op->kind = BUST_POSE_SUBTREE;
	op->node = (s16)arg_i(L, 1);
	op->scale_div = sc->pose_mat_count++;
	return 0;
}

/* under(node, parent[, rx, ry, rz]): the node's local (its rotation replaced when given) under the parent's (-1 its own)
 * world as posed this frame, else its rest (BUST_POSE_UNDER) */
static int f_under(lua_State *L)
{
	bust_scene *const sc = C.s ? C.s->scene : NULL;
	if (!sc || sc->pose_op_count >= BUST_POSE_OPS) {
		return 0;
	}
	bust_pose_op *const op = &sc->pose_ops[sc->pose_op_count++];
	memset(op, 0, sizeof *op);
	op->kind = BUST_POSE_UNDER;
	op->node = (s16)arg_i(L, 1);
	op->parent = (s16)arg_i(L, 2);
	if (!lua_isnoneornil(L, 3)) {
		for (int k = 0; k < 3; k++) {
			op->rot[k] = (s16)arg_i(L, 3 + k);
		}
		op->scale_div = 1;
	}
	return 0;
}

static char g_bound_code[8];   /* tests: the stage whose tables table() reads with no round running */

void bust_stage_script_bind_code(char const *code) { snprintf(g_bound_code, sizeof g_bound_code, "%s", code ? code : ""); }

/* table(name): the stage's table of that name read from its overlay (extract/extract_tables.c), { v1, ... } (u16), or nil */
static int f_table(lua_State *L)
{
	int n = 0;
	char const *code = C.b ? bust_stage_code(bust_stage_base(C.b->stage)) : g_bound_code[0] ? g_bound_code : NULL;
	u16 const *t = code ? bust_content_table16(code, luaL_checkstring(L, 1), &n) : NULL;
	if (!t) {
		lua_pushnil(L); return 1;
	}
	lua_createtable(L, n, 0);
	for (int i = 0; i < n; i++) {
		lua_pushinteger(L, t[i]); lua_rawseti(L, -2, i + 1);
	}
	return 1;
}

/* special(): x, z and placement height (A_XFORM_T.y) of the giant (the special dancer), or nil */
static int f_special(lua_State *const L)
{
	int found = -1;
	for (int p = 0; C.s && C.b && p < BUST_BATTLE_PLAYERS; p++) {
		if (C.b->dancer[p].giant) {
			found = p;
		}
	}
	if (found < 0) {
		lua_pushnil(L); return 1;
	}
	bust_battle_dancer const *d = &C.b->dancer[found];
	lua_pushinteger(L, d->pos[0]); lua_pushinteger(L, d->pos[2]); lua_pushinteger(L, d->xform_t[1]);
	return 3;
}

/* flag5(player): the dancer's flag 5 (the CPU's slot), or the giant's side where the port picks the giant */
static int f_flag5(lua_State *const L)
{
	int const p = (int)arg_i(L, 1) - 1;
	lua_pushboolean(L, C.b && p >= 0 && p < BUST_BATTLE_PLAYERS && C.b->dancer[p].giant_slot);
	return 1;
}

/* project_camera(x, y, z): the world point through the mesh projection under the stage camera: sx, sy (512-wide screen),
 * depth, behind, otz */
static int f_project_camera(lua_State *const L)
{
	bust_scene *const sc = C.s ? C.s->scene : NULL;
	if (!sc) {
		lua_pushnil(L); return 1;
	}
	vec3 const w = v3((f32)luaL_checknumber(L, 1), (f32)luaL_checknumber(L, 2), (f32)luaL_checknumber(L, 3));
	bust_projected pr;
	sc->projection.project(&sc->projection, &sc->cam.view, w, &pr, sc->projection.user);
	lua_pushnumber(L, pr.x);
	lua_pushnumber(L, pr.y);
	lua_pushinteger(L, pr.depth);
	lua_pushboolean(L, pr.behind);
	lua_pushnumber(L, (lua_Number)(mat_transform_point(sc->cam.view, w).z / 4.0f));
	return 5;
}

/* clut_copy(src_tim, row, dst_tim[, dst_row]): CLUT row `row` of a stage TIM as the TIM file holds it over row `dst_row`
 * (default: the same row) of another's texture (or its own) */
static int f_clut_copy(lua_State *const L)
{
	bust_battle_setup *const s = C.s;
	int const src = (int)arg_i(L, 1), row = (int)arg_i(L, 2), dst = (int)arg_i(L, 3);
	int const dst_row = lua_isnoneornil(L, 4) ? row : (int)arg_i(L, 4);
	u16 rgb[16];
	if (s && dst >= 0 && dst < s->stage.tim_count && s->stage.tim_texture[dst] && dst_row >= 0 && bust_setup_stage_clut_row(s, src, row, rgb)) {
		BUST_SECT("palette row", bust_gfx_texture_set_clut_row(s->r, s->stage.tim_texture[dst], (u32)dst_row, rgb, 16));
	}
	return 0;
}

/* clut_cyclers(on): the stage's extracted CLUT cyclers run (true, the default) or stop, a script copying the rows itself */
static int f_clut_cyclers(lua_State *const L)
{
	if (C.s) {
		C.s->anim.clut_held = !lua_toboolean(L, 1);
	}
	return 0;
}

/* light(dancer[, bk, lcm]): its light's back colour { r, g, b } and colour matrix (9, row-major), written into `bk` and
 * `lcm` when given, or nil while the lights are off; set_light(dancer, bk, lcm) */
static int f_light(lua_State *const L)
{
	bust_scene const *const sc = C.s ? C.s->scene : NULL;
	int i = (int)arg_i(L, 1) - 1;
	if (!sc || !sc->light_on || i < 0 || i > 1) {
		lua_pushnil(L); return 1;
	}
	lua_settop(L, 3);
	if (!lua_istable(L, 2)) {
		lua_createtable(L, 3, 0);
		lua_replace(L, 2);
	}
	if (!lua_istable(L, 3)) {
		lua_createtable(L, 9, 0);
		lua_replace(L, 3);
	}
	for (int k = 0; k < 3; k++) {
		lua_pushinteger(L, sc->light[i].bk[k]); lua_rawseti(L, 2, k + 1);
	}
	for (int r = 0; r < 3; r++) {
		for (int c = 0; c < 3; c++) {
			lua_pushinteger(L, sc->light[i].lcm[r][c]); lua_rawseti(L, 3, r * 3 + c + 1);
		}
	}
	return 2;
}

static int f_set_light(lua_State *const L)
{
	bust_scene *const sc = C.s ? C.s->scene : NULL;
	int i = (int)arg_i(L, 1) - 1;
	if (!sc || i < 0 || i > 1) {
		return 0;
	}
	luaL_checktype(L, 2, LUA_TTABLE);
	luaL_checktype(L, 3, LUA_TTABLE);
	for (int k = 0; k < 3; k++) {
		lua_rawgeti(L, 2, k + 1); s64 v = lua_tointeger(L, -1); sc->light[i].bk[k] = (u8)(v < 0 ? 0 : v > 255 ? 255 : v); lua_pop(L, 1);
	}
	for (int r = 0; r < 3; r++) {
		for (int c = 0; c < 3; c++) {
			lua_rawgeti(L, 3, r * 3 + c + 1); sc->light[i].lcm[r][c] = (s16)lua_tointeger(L, -1); lua_pop(L, 1);
		}
	}
	return 0;
}

/* texture(archive, entry): a texture handle for screen_poly's `texture` (the entry with its own palette), or the shared
 * effects sheet for texture("common"); 0 when missing */
static int f_texture(lua_State *const L)
{
	char const *const path = luaL_checkstring(L, 1);
	if (!C.s) {
		lua_pushinteger(L, 0); return 1;
	}
	lua_pushinteger(L, !strcmp(path, "common") ? bust_setup_common_texture(C.s) : bust_setup_archive_texture(C.s, path, (int)arg_i(L, 2)));
	return 1;
}

/* composed_texture(image_tim, clut_tim): a texture handle of a stage TIM's pixels with another's palette (freed with the
 * stage), 0 on a failure */
static int f_composed_texture(lua_State *const L)
{
	lua_pushinteger(L, C.s ? bust_setup_composed_texture(C.s, (int)arg_i(L, 1), (int)arg_i(L, 2)) : 0);
	return 1;
}

/* rot_xyz(rx, ry, rz, scale[, out]): RotMatrix in x, y, z order x scale / 4096, no translation, written into `out` when given */
static int f_rot_xyz(lua_State *const L)
{
	f32 k = (f32)arg_i(L, 4) / 4096.0f;
	mat4 const m = mat_mul(mat_rotate_xyz((s16)arg_i(L, 1), (s16)arg_i(L, 2), (s16)arg_i(L, 3)), mat_scale(k, k, k));
	push_mat_into(L, &m, 5);
	return 1;
}

/* world(node, m): the node's world is m (BUST_POSE_WORLD) */
static int f_world(lua_State *const L)
{
	bust_scene *const sc = C.s ? C.s->scene : NULL;
	if (!sc || sc->pose_op_count >= BUST_POSE_OPS || sc->pose_mat_count >= BUST_POSE_MATS) {
		return 0;
	}
	sc->pose_mats[sc->pose_mat_count] = mat_arg(L, 2);
	bust_pose_op *const op = &sc->pose_ops[sc->pose_op_count++];
	memset(op, 0, sizeof *op);
	op->kind = BUST_POSE_WORLD;
	op->node = (s16)arg_i(L, 1);
	op->scale_div = sc->pose_mat_count++;
	return 0;
}

/* node_parent(node): its parent node, -1 for a root */
static int f_node_parent(lua_State *const L)
{
	int n = (int)arg_i(L, 1);
	lua_pushinteger(L, C.s && C.s->stage_loaded && n >= 0 && n < C.s->stage.mesh.node_count ? C.s->stage.mesh.nodes[n].parent : -1);
	return 1;
}

/* light_prop(on): the light set's prop retarget word (bust_light_anim_prop), while the lights run */
static int f_light_prop(lua_State *const L)
{
	if (C.s && C.s->scene->light_on) {
		bust_light_anim_prop(&C.s->lights, lua_toboolean(L, 1));
	}
	return 0;
}

/* wind(on): the dancers' dangling pieces blow in the stage's wind (bust_actor dangle_wind) */
/* bust.stage.camera() -> ex, ey, ez, tx, ty, tz, roll: the camera's placement as last stepped (the director's, the stage
 * path's, or the script's own while it holds one). */
static int f_camera(lua_State *const L)
{
	if (!C.s) {
		return 0;
	}
	bust_camera_placement const *const p = &C.s->placement;
	lua_pushnumber(L, p->eye.x); lua_pushnumber(L, p->eye.y); lua_pushnumber(L, p->eye.z);
	lua_pushnumber(L, p->target.x); lua_pushnumber(L, p->target.y); lua_pushnumber(L, p->target.z);
	lua_pushnumber(L, p->roll);
	return 7;
}

/* bust.stage.set_camera(ex, ey, ez, tx, ty, tz[, roll]): the script holds the camera at this placement, in place of the
 * director's cuts and the stage's path, until bust.stage.set_camera() with no argument gives it back. */
static int f_set_camera(lua_State *const L)
{
	if (!C.s) {
		return 0;
	}
	if (lua_gettop(L) < 6) {
		C.s->script_cam_on = false; return 0;
	}
	C.s->script_cam.eye = v3((f32)luaL_checknumber(L, 1), (f32)luaL_checknumber(L, 2), (f32)luaL_checknumber(L, 3));
	C.s->script_cam.target = v3((f32)luaL_checknumber(L, 4), (f32)luaL_checknumber(L, 5), (f32)luaL_checknumber(L, 6));
	C.s->script_cam.roll = (f32)luaL_optnumber(L, 7, 0.0);
	C.s->script_cam_on = true;
	return 0;
}

static int f_wind(lua_State *const L)
{
	if (C.s) {
		C.s->stage_wind = lua_toboolean(L, 1);
	}
	return 0;
}

/* dancer_offset(player, x, y, z): moves dancer `player` (1 or 2) by (x, y, z) from where the battle places it, until set
 * again: the body, its shadow's source and ctx.dancers; the battle's own position (the camera director's, the attacks')
 * stays. No argument past the player: the offset in force. */
static int f_dancer_offset(lua_State *const L)
{
	int const p = (int)arg_i(L, 1) - 1;
	if (!C.s || p < 0 || p > 1) {
		return 0;
	}
	if (lua_gettop(L) < 4) {
		lua_pushnumber(L, C.s->dancer_offset[p].x); lua_pushnumber(L, C.s->dancer_offset[p].y); lua_pushnumber(L, C.s->dancer_offset[p].z);
		return 3;
	}
	u32 const tick = C.b ? C.b->clock.tick : 0;
	if (tick != C.s->dancer_offset_tick[p]) {
		C.s->dancer_offset_prev[p] = C.s->dancer_offset[p]; C.s->dancer_offset_tick[p] = tick;
	}
	C.s->dancer_offset[p] = v3((f32)luaL_checknumber(L, 2), (f32)luaL_checknumber(L, 3), (f32)luaL_checknumber(L, 4));
	return 0;
}

/* chart(): the round's chart (.claude/docs/engine/CHARTS.md): beats, start_tick, total_ticks, ticks_per_beat, bpm and sections, a
 * list of { name, turn, start, beats } (the first the free lead-in; start a 0-based beat) */
static int f_chart(lua_State *const L)
{
	if (!C.b) {
		lua_pushnil(L); return 1;
	}
	int const ch = C.b->chart;
	bust_chart_header h;
	if (!bust_chart_header_get(ch, &h) || !h.beats) {
		lua_pushnil(L); return 1;
	}
	lua_createtable(L, 0, 6);
	lua_pushinteger(L, h.beats); lua_setfield(L, -2, "beats");
	lua_pushinteger(L, h.start_tick); lua_setfield(L, -2, "start_tick");
	lua_pushinteger(L, h.total_ticks); lua_setfield(L, -2, "total_ticks");
	lua_pushnumber(L, (lua_Number)h.total_ticks / h.beats); lua_setfield(L, -2, "ticks_per_beat");
	lua_pushnumber(L, 60.0 * BUST_TICK_HZ * h.beats / (h.total_ticks ? h.total_ticks : 1)); lua_setfield(L, -2, "bpm");
	int const n = bust_chart_section_count(ch);
	lua_createtable(L, n, 0);
	for (int k = 0; k < n; k++) {
		lua_createtable(L, 0, 4);
		lua_pushstring(L, bust_chart_section_name(ch, k)); lua_setfield(L, -2, "name");
		lua_pushinteger(L, bust_chart_section_turn(ch, k)); lua_setfield(L, -2, "turn");
		lua_pushinteger(L, bust_chart_section_start(ch, k)); lua_setfield(L, -2, "start");
		lua_pushinteger(L, bust_chart_section_beats(ch, k)); lua_setfield(L, -2, "beats");
		lua_rawseti(L, -2, k + 1);
	}
	lua_setfield(L, -2, "sections");
	return 1;
}

/* floor_row(row): the CLUT row offset of every floor tile */
static int f_floor_row(lua_State *const L)
{
	if (C.s) {
		C.s->stage.floor_row = (int)arg_i(L, 1);
	}
	return 0;
}

/* spin(node, rx, ry, rz): RotMatrix over the rest linear part at the rest translation (BUST_POSE_SPIN) */
static int f_spin(lua_State *const L)
{
	bust_scene *const sc = C.s ? C.s->scene : NULL;
	if (!sc || sc->pose_op_count >= BUST_POSE_OPS) {
		return 0;
	}
	bust_pose_op *const op = &sc->pose_ops[sc->pose_op_count++];
	memset(op, 0, sizeof *op);
	op->kind = BUST_POSE_SPIN;
	op->node = (s16)arg_i(L, 1);
	for (int k = 0; k < 3; k++) {
		op->rot[k] = (s16)arg_i(L, 2 + k);
	}
	return 0;
}


/* hold_panorama(): the panorama is not drawn until release_panorama() */
static int f_hold_panorama(lua_State *const L)
{
	(void)L;
	if (C.s) {
		C.s->scene->pano_hold = true;
	}
	return 0;
}

/* pano_form(tall, scroll_div, scroll_mask): every band of the panorama in that form (model/panorama.h bust_pano_form);
 * pano_form() the stage's own */
static int f_pano_form(lua_State *const L)
{
	if (!C.s) {
		return 0;
	}
	C.s->scene->pano_form_set = lua_gettop(L) > 0;
	if (lua_gettop(L) > 0) {
		C.s->scene->pano_form = (bust_pano_form){ (s32)arg_i(L, 1), (int)luaL_optinteger(L, 2, 2), (s32)luaL_optinteger(L, 3, 0x1ff) };
	}
	return 0;
}

/* hold_clear(): the stage's clear_tier colour is not applied from now on (the clear stays black) */
static int f_hold_clear(lua_State *const L)
{
	(void)L;
	if (C.s) {
		C.s->scene->clear_held = true;
	}
	return 0;
}

/* release_clear(): the stage's own clear colour again after hold_clear (KAPO's sky switched by the debug console) */
static int f_release_clear(lua_State *const L)
{
	(void)L;
	if (C.s) {
		C.s->scene->clear_held = false;
	}
	return 0;
}

/* release_panorama(): a held panorama (its after_wall) draws from now on */
static int f_release_panorama(lua_State *const L)
{
	(void)L;
	if (C.s) {
		C.s->scene->pano_hold = false;
	}
	return 0;
}

/* turn_y(node, angle): the node's rest turned about the world's y axis (scene.h BUST_POSE_TURN_Y) */
static int f_turn_y(lua_State *const L)
{
	bust_scene *const sc = C.s ? C.s->scene : NULL;
	if (!sc || sc->pose_op_count >= BUST_POSE_OPS) {
		return 0;
	}
	bust_pose_op *const op = &sc->pose_ops[sc->pose_op_count++];
	memset(op, 0, sizeof *op);
	op->kind = BUST_POSE_TURN_Y;
	op->node = (s16)arg_i(L, 1);
	op->rot[1] = (s16)(u16)arg_i(L, 2);
	return 0;
}

/* set(node, { t = { x, y, z }, rot = { x, y, z }, scale = { x, y, z }, scale_div }) or set(node, tx, ty, tz, rx, ry, rz[, sx, sy,
 * sz[, scale_div]]) (the scale 0x1000 each by default): the node's world (BUST_POSE_SET) */
static int f_set(lua_State *const L)
{
	bust_scene *const sc = C.s ? C.s->scene : NULL;
	if (!sc || sc->pose_op_count >= BUST_POSE_OPS) {
		return 0;
	}
	bust_pose_op *const op = &sc->pose_ops[sc->pose_op_count++];
	memset(op, 0, sizeof *op);
	op->kind = BUST_POSE_SET;
	op->node = (s16)arg_i(L, 1);
	if (!lua_istable(L, 2)) {   /* the numbers: no table made a call */
		for (int k = 0; k < 3; k++) {
			op->t[k] = (s32)luaL_checkinteger(L, 2 + k);
			op->rot[k] = (s16)luaL_checkinteger(L, 5 + k);
			op->scale[k] = (s32)luaL_optinteger(L, 8 + k, 0x1000);
		}
		op->scale_div = (s32)luaL_optinteger(L, 11, 4096);
		return 0;
	}
	static char const *const keys[3] = { "t", "rot", "scale" };
	for (int f = 0; f < 3; f++) {
		lua_getfield(L, 2, keys[f]);
		for (int k = 0; k < 3; k++) {
			lua_rawgeti(L, -1, k + 1);
			s32 v = (s32)lua_tointeger(L, -1);
			if (f == 0) {
				op->t[k] = v;
			} else if (f == 1) {
				op->rot[k] = (s16)v;
			} else {
				op->scale[k] = v;
			}
			lua_pop(L, 1);
		}
		lua_pop(L, 1);
	}
	op->scale_div = (s32)(s64)bust_lua_int_field(L, 2, "scale_div", 4096);
	return 0;
}

/* node_translation(node): the node's rest world translation, rounded { x, y, z } */
static int f_node_translation(lua_State *const L)
{
	bust_battle_setup const *s = C.s;
	int n = (int)arg_i(L, 1);
	if (!s || !s->stage_loaded || n < 0 || n >= s->stage.mesh.node_count) {
		lua_pushnil(L); return 1;
	}
	mat4 const *const w = &s->stage.mesh.nodes[n].world;
	lua_createtable(L, 3, 0);
	for (int a = 0; a < 3; a++) {
		lua_pushinteger(L, (s32)lroundf(w->m[a][3])); lua_rawseti(L, -2, a + 1);
	}
	return 1;
}

/* clips_load(entry): the clips of the stage archive's entry (negative: from the end, -1 the last); a handle, or nil */
static int f_clips_load(lua_State *const L)
{
	bust_battle_setup *s = C.s;
	if (!s || !s->stage_loaded || !s->stage.archive || s->stage_anim_count >= 2) {
		lua_pushnil(L); return 1;
	}
	s32 e = (s32)arg_i(L, 1);
	u32 count = bust_archive_count(s->stage.archive);
	u32 entry = e < 0 ? count + (u32)e : (u32)e;
	size_t size = 0;
	u8 const *d = entry < count ? bust_archive_raw(s->stage.archive, entry, &size) : NULL;
	bust_anim *const a = &s->stage_anims[s->stage_anim_count];
	if (!d || !bust_anim_load(a, d, size)) {
		lua_pushnil(L); return 1;
	}
	lua_pushinteger(L, s->stage_anim_count++);
	return 1;
}

static bust_anim const *anim_arg(lua_State *const L, int i)
{
	int const h = (int)arg_i(L, i);
	return C.s && h >= 0 && h < C.s->stage_anim_count ? &C.s->stage_anims[h] : NULL;
}

/* clip_count(handle) */
static int f_clip_count(lua_State *const L)
{
	bust_anim const *const a = anim_arg(L, 1);
	lua_pushinteger(L, a ? a->clip_count : 0);
	return 1;
}

/* clip_length(handle, clip): its keyframes and its length in ticks (keyframes x rate) */
static int f_clip_length(lua_State *const L)
{
	bust_anim const *const a = anim_arg(L, 1);
	int c = (int)arg_i(L, 2);
	if (!a || c < 0 || c >= a->clip_count) {
		lua_pushinteger(L, 0); lua_pushinteger(L, 0); return 2;
	}
	bust_clip const *const cl = &a->clips[c];
	lua_pushinteger(L, cl->keyframes);
	lua_pushinteger(L, (s64)cl->keyframes * (cl->rate ? cl->rate : 1));
	return 2;
}

/* The port's sub-key blend of two key rotations as rotations (a quaternion slerp): the angles blended one by one put a
 * key pair whose euler triples flip between equivalent forms through a wildly different pose half-way (HAM's figure
 * twitches under the smooth presets). */
static void rot_quat(mat4 const *const m, f32 q[4])
{
	f32 const t = m->m[0][0] + m->m[1][1] + m->m[2][2];
	if (t > 0.0f) {
		f32 r = sqrtf(1.0f + t) * 2.0f;
		q[0] = 0.25f * r; q[1] = (m->m[2][1] - m->m[1][2]) / r; q[2] = (m->m[0][2] - m->m[2][0]) / r; q[3] = (m->m[1][0] - m->m[0][1]) / r;
	} else if (m->m[0][0] > m->m[1][1] && m->m[0][0] > m->m[2][2]) {
		f32 r = sqrtf(1.0f + m->m[0][0] - m->m[1][1] - m->m[2][2]) * 2.0f;
		q[0] = (m->m[2][1] - m->m[1][2]) / r; q[1] = 0.25f * r; q[2] = (m->m[0][1] + m->m[1][0]) / r; q[3] = (m->m[0][2] + m->m[2][0]) / r;
	} else if (m->m[1][1] > m->m[2][2]) {
		f32 r = sqrtf(1.0f + m->m[1][1] - m->m[0][0] - m->m[2][2]) * 2.0f;
		q[0] = (m->m[0][2] - m->m[2][0]) / r; q[1] = (m->m[0][1] + m->m[1][0]) / r; q[2] = 0.25f * r; q[3] = (m->m[1][2] + m->m[2][1]) / r;
	} else {
		f32 r = sqrtf(1.0f + m->m[2][2] - m->m[0][0] - m->m[1][1]) * 2.0f;
		q[0] = (m->m[1][0] - m->m[0][1]) / r; q[1] = (m->m[0][2] + m->m[2][0]) / r; q[2] = (m->m[1][2] + m->m[2][1]) / r; q[3] = 0.25f * r;
	}
}

static mat4 rot_slerp(mat4 const *const a, mat4 const *const b, f32 u)
{
	f32 p[4], q[4], o[4];
	rot_quat(a, p);
	rot_quat(b, q);
	f32 d = p[0] * q[0] + p[1] * q[1] + p[2] * q[2] + p[3] * q[3];
	if (d < 0.0f) {
		d = -d;
		for (int i = 0; i < 4; i++) {
			q[i] = -q[i];
		}
	}
	f32 wa = 1.0f - u, wb = u;
	if (d < 0.9995f) {
		f32 const th = acosf(d), sn = sinf(th);
		wa = sinf((1.0f - u) * th) / sn;
		wb = sinf(u * th) / sn;
	}
	f32 n = 0.0f;
	for (int i = 0; i < 4; i++) {
		o[i] = wa * p[i] + wb * q[i]; n += o[i] * o[i];
	}
	n = n > 0.0f ? 1.0f / sqrtf(n) : 1.0f;
	f32 const w = o[0] * n, x = o[1] * n, y = o[2] * n, z = o[3] * n;
	mat4 r = *a;
	r.m[0][0] = 1 - 2 * (y * y + z * z); r.m[0][1] = 2 * (x * y - z * w);     r.m[0][2] = 2 * (x * z + y * w);
	r.m[1][0] = 2 * (x * y + z * w);     r.m[1][1] = 1 - 2 * (x * x + z * z); r.m[1][2] = 2 * (y * z - x * w);
	r.m[2][0] = 2 * (x * z - y * w);     r.m[2][1] = 2 * (y * z + x * w);     r.m[2][2] = 1 - 2 * (x * x + y * y);
	return r;
}

/* clip_pose(handle, clip, keyframe, map, root_shift [, frac]): stage nodes 0..#map-1 posed by the clip (node n takes the euler
 * of group map[n]; node 0, a root, the root translation >> root_shift and the loader's 0.375), hierarchically; frac (0..4095,
 * the port's) blends toward the next key, the rotations as rotations (rot_slerp) */
static int f_clip_pose(lua_State *const L)
{
	bust_battle_setup *const s = C.s;
	bust_anim const *a = anim_arg(L, 1);
	int c = (int)arg_i(L, 2), k = (int)arg_i(L, 3);
	luaL_checktype(L, 4, LUA_TTABLE);
	int const sh = (int)luaL_optinteger(L, 5, 0);
	f32 const fr = (f32)luaL_optinteger(L, 6, 0) / 4096.0f;
	int const nn = (int)luaL_len(L, 4);
	if (!s || !a || c < 0 || c >= a->clip_count || nn <= 0 || nn > s->stage.mesh.node_count) {
		return 0;
	}
	bust_scene *const sc = s->scene;
	if (sc->pose_mat_count + nn > BUST_POSE_MATS || sc->pose_op_count + nn > BUST_POSE_OPS) {
		return 0;
	}
	bust_clip const *const cl = &a->clips[c];
	if (k >= (int)cl->keyframes) {
		k = (int)cl->keyframes - 1;
	}
	s32 root[3];
	bust_anim_root(cl, k, root);
	int const k2 = k + 1 < (int)cl->keyframes ? k + 1 : k;
	if (fr > 0.0f && k2 != k) {
		s32 r2[3];
		bust_anim_root(cl, k2, r2);
		for (int axis = 0; axis < 3; axis++) {
			root[axis] += (s32)lroundf((f32)(r2[axis] - root[axis]) * fr);
		}
	}
	int const base = sc->pose_mat_count;
	for (int n = 0; n < nn; n++) {
		lua_rawgeti(L, 4, n + 1);
		int const g = (int)lua_tointeger(L, -1);
		lua_pop(L, 1);
		bust_node const *const nd = &s->stage.mesh.nodes[n];
		s16 e[3];
		bust_anim_group_euler(cl, g, k, e);
		mat4 R = mat_rotate_ps1(e[0], e[1], e[2]);
		if (fr > 0.0f && k2 != k) {
			s16 e2[3];
			bust_anim_group_euler(cl, g, k2, e2);
			mat4 const R2 = mat_rotate_ps1(e2[0], e2[1], e2[2]);
			R = rot_slerp(&R, &R2, fr);
		}
		f32 const k5 = n == 0 ? (1536.0f / 4096.0f) : 1.0f;   /* a root also carries the loader's 0.375 */
		mat4 const S = mat_scale((f32)nd->trs.scale[0] / 4096.0f * k5, (f32)nd->trs.scale[1] / 4096.0f * k5, (f32)nd->trs.scale[2] / 4096.0f * k5);
		/* node 0: its rest place plus the root (>> sh) at the root's 0.375 (HAM's figure against the real node matrices:
		 * t = rest + root x 0.1875 within a unit; the root alone puts the figure on the dancers' line, 2.7 x too
		 * far out) */
		mat4 const T = n == 0 ? mat_translate(nd->world.m[0][3] + (f32)(root[0] >> sh) * k5, nd->world.m[1][3] + (f32)(root[1] >> sh) * k5,
				nd->world.m[2][3] + (f32)(root[2] >> sh) * k5)
			: mat_translate((f32)nd->trs.trans[1], (f32)nd->trs.trans[2], (f32)nd->trs.extra[0]);
		mat4 const local = mat_mul(T, mat_mul(R, S));
		sc->pose_mats[base + n] = nd->parent >= 0 && nd->parent < n ? mat_mul(sc->pose_mats[base + nd->parent], local) : local;
		bust_pose_op *const op = &sc->pose_ops[sc->pose_op_count++];
		memset(op, 0, sizeof *op);
		op->kind = BUST_POSE_WORLD;
		op->node = (s16)n;
		op->scale_div = base + n;
	}
	sc->pose_mat_count = base + nn;
	return 0;
}

/* smooth(): SMOOTH STAGE MOTION is on (scene.h smooth_props): a script may sample between its keys */
static int f_smooth(lua_State *const L)
{
	lua_pushboolean(L, C.s && C.s->scene && C.s->scene->smooth_props);
	return 1;
}

/* hide(node): the node is not drawn this frame */
static int f_hide(lua_State *const L)
{
	bust_scene *const sc = C.s ? C.s->scene : NULL;
	if (!sc || sc->pose_op_count >= BUST_POSE_OPS) {
		return 0;
	}
	bust_pose_op *const op = &sc->pose_ops[sc->pose_op_count++];
	memset(op, 0, sizeof *op);
	op->kind = BUST_POSE_HIDE;
	op->node = (s16)arg_i(L, 1);
	return 0;
}

/* root_node(slot): the node of the mesh's root slot `slot`, or -1 */
static int f_root_node(lua_State *const L)
{
	lua_pushinteger(L, C.s && C.s->stage_loaded ? bust_mesh_root_node(&C.s->stage.mesh, (int)arg_i(L, 1)) : -1);
	return 1;
}

static bust_light_anim *g_bound_lights;   /* bust_stage_script_bind_lights: a test's, without a round */

/* lights_on(): whether the stage's light animation runs (the lights are on) */
static int f_lights_on(lua_State *const L)
{
	lua_pushboolean(L, C.s ? C.s->scene->light_on && C.s->lights.on : g_bound_lights && g_bound_lights->on);
	return 1;
}

void bust_stage_script_bind_lights(bust_light_anim *const a) { g_bound_lights = a; }

/* lights_turn_y(d): every light's eulers turn about y by d while light 1's euler blend is idle (call before the lights'
 * frame) */
static int f_lights_turn_y(lua_State *const L)
{
	bust_light_anim *const a = C.s ? &C.s->lights : g_bound_lights;
	s32 const d = (s32)arg_i(L, 1);
	if (!a || !a->on || a->int_eul[0] != 0) {
		return 0;
	}
	for (int side = 0; side < 3; side++) {
		a->cur[side].e0[1] = (s16)(a->cur[side].e0[1] + d);
		a->cur[side].e2[1] = (s16)(a->cur[side].e2[1] + d);
	}
	return 0;
}

/* cue(slot, cue): slot -1 the first free */
static int f_cue(lua_State *const L)
{
	bust_cue cu = { (s32)arg_i(L, 1), (s32)arg_i(L, 2), (s32)luaL_optinteger(L, 3, BUST_CUE_VOLUME_DEFAULT), 0, false, 0 };
	if (!lua_isnoneornil(L, 4)) {
		cu.stereo = true; cu.volume_r = (s32)luaL_checkinteger(L, 4);
	}   /* cue(slot, id, left, right) */
	bust_cue_play(&cu);
	return 0;
}


/* ── bust.immediate: polygons drawn where they are called, from a draw hook alone ─────────────────────────────────── */

static int blend_named(char const *const b) { return bust_blend_named(b); }

static int blend_of(lua_State *const L, int const t)
{
	lua_getfield(L, t, "blend");
	int v = blend_named(lua_tostring(L, -1));
	lua_pop(L, 1);
	return v;
}

static vec3 vec_at(lua_State *const L, int const t)
{
	f32 c[3];
	for (int k = 0; k < 3; k++) {
		lua_rawgeti(L, t, k + 1); c[k] = (f32)lua_tonumber(L, -1); lua_pop(L, 1);
	}
	return v3(c[0], c[1], c[2]);
}

/* An immediate function outside a draw hook is the script's mistake: nothing is being drawn, so it is an error there
 * (reported under the module's name), not a polygon lost without a word. */
static void in_draw(lua_State *const L)
{
	if (!g_in_draw || !C.s || !C.r || !C.view) {
		luaL_error(L, "bust.immediate draws from a draw or late_draw hook alone");
	}
}

/* world_quad(p1, p2, p3, p4, u0, u1, v0, v1, tim, row[, blend[, shade]]): corners { x, y, z } in ring order, u0 at corners
 * 1 and 4, v0 at corners 1 and 2 */
static int f_world_quad(lua_State *const L)
{
	in_draw(L);
	vec3 p[4];
	for (int j = 0; j < 4; j++) {
		luaL_checktype(L, j + 1, LUA_TTABLE); p[j] = vec_at(L, j + 1);
	}
	f32 const u0 = (f32)luaL_checknumber(L, 5), u1 = (f32)luaL_checknumber(L, 6);
	f32 const v0 = (f32)luaL_checknumber(L, 7), v1 = (f32)luaL_checknumber(L, 8);
	f32 const u[4] = { u0, u1, u1, u0 }, v[4] = { v0, v0, v1, v1 };
	bust_scene_world_quad(C.s->scene, C.r, C.view, p, u, v, (int)luaL_checkinteger(L, 9), (int)luaL_checkinteger(L, 10),
		blend_named(luaL_optstring(L, 11, NULL)), (u8)luaL_optinteger(L, 12, 128), 0);
	return 0;
}

/* colour_quad(p1, p2, p3, p4, r, g, b[, blend]) or colour_quad(p1, p2, p3, p4, { { r, g, b } x 4 }[, blend]): an untextured
 * quad of world points in ring order, one colour or one per corner (0..255) */
static int f_colour_quad(lua_State *const L)
{
	in_draw(L);
	vec3 p[4];
	for (int j = 0; j < 4; j++) {
		luaL_checktype(L, j + 1, LUA_TTABLE); p[j] = vec_at(L, j + 1);
	}
	u8 rgb[4][3];
	int bi;
	if (lua_istable(L, 5)) {
		for (int j = 0; j < 4; j++) {
			lua_rawgeti(L, 5, j + 1);
			for (int c = 0; c < 3; c++) {
				lua_rawgeti(L, -1, c + 1);
				lua_Integer v = lua_tointeger(L, -1);
				rgb[j][c] = (u8)(v < 0 ? 0 : v > 255 ? 255 : v);
				lua_pop(L, 1);
			}
			lua_pop(L, 1);
		}
		bi = 6;
	} else {
		for (int c = 0; c < 3; c++) {
			lua_Integer v = luaL_checkinteger(L, 5 + c);
			for (int j = 0; j < 4; j++) {
				rgb[j][c] = (u8)(v < 0 ? 0 : v > 255 ? 255 : v);
			}
		}
		bi = 8;
	}
	bust_scene_colour_quad(C.s->scene, C.r, C.view, p, (u8 const (*)[3])rgb, blend_named(luaL_optstring(L, bi, NULL)));
	return 0;
}

/* sprite(x, y, z, x1, x2, x3, x4, y1, y2, y3, y4, u0, u1, v0, v1, tim, row[, blend[, shade[, nearer]]]): corner offsets
 * from (x, y, z)'s screen point, u0 at corners 1 and 4, v0 at corners 1 and 2, nearer in OT bins */
static int f_sprite(lua_State *const L)
{
	in_draw(L);
	vec3 const at = v3((f32)luaL_checknumber(L, 1), (f32)luaL_checknumber(L, 2), (f32)luaL_checknumber(L, 3));
	s32 ox[4], oy[4];
	for (int j = 0; j < 4; j++) {
		ox[j] = (s32)luaL_checkinteger(L, 4 + j); oy[j] = (s32)luaL_checkinteger(L, 8 + j);
	}
	f32 const u0 = (f32)luaL_checknumber(L, 12), u1 = (f32)luaL_checknumber(L, 13);
	f32 const v0 = (f32)luaL_checknumber(L, 14), v1 = (f32)luaL_checknumber(L, 15);
	f32 const u[4] = { u0, u1, u1, u0 }, v[4] = { v0, v0, v1, v1 };
	bust_scene_sprite(C.s->scene, C.r, C.view, at, ox, oy, u, v, (int)luaL_checkinteger(L, 16), (int)luaL_checkinteger(L, 17),
		blend_named(luaL_optstring(L, 18, NULL)), (u8)luaL_optinteger(L, 19, 128), (int)luaL_optinteger(L, 20, 0));
	return 0;
}

/* screen_poly{ x, y (3 or 4), u, v, colour = { { r, g, b }, ... } or shade, depth (one or per corner), tim or frame = true,
 * row, blend } */
static int f_screen_poly(lua_State *const L)
{
	in_draw(L);
	luaL_checktype(L, 1, LUA_TTABLE);
	lua_getfield(L, 1, "x");
	int n = (int)luaL_len(L, -1);
	lua_pop(L, 1);
	if (n < 3 || n > 4) {
		return 0;
	}
	f32 x[4] = { 0 }, y[4] = { 0 }, u[4] = { 0 }, v[4] = { 0 };
	u8 rgb[4][3];
	s32 depth[4];
	static char const *const fk[4] = { "x", "y", "u", "v" };
	f32 *fd[4] = { x, y, u, v };
	for (int f = 0; f < 4; f++) {
		lua_getfield(L, 1, fk[f]);
		if (lua_istable(L, -1)) {
			for (int j = 0; j < n; j++) {
				lua_rawgeti(L, -1, j + 1); fd[f][j] = (f32)lua_tonumber(L, -1); lua_pop(L, 1);
			}
		}
		lua_pop(L, 1);
	}
	s32 const shade = (s32)(s64)bust_lua_int_field(L, 1, "shade", 0x80);
	for (int j = 0; j < 4; j++) {
		rgb[j][0] = rgb[j][1] = rgb[j][2] = (u8)shade;
	}
	lua_getfield(L, 1, "colour");
	if (lua_istable(L, -1)) {
		for (int j = 0; j < n; j++) {
			lua_rawgeti(L, -1, j + 1);
			for (int c = 0; c < 3; c++) {
				lua_rawgeti(L, -1, c + 1); rgb[j][c] = (u8)lua_tointeger(L, -1); lua_pop(L, 1);
			}
			lua_pop(L, 1);
		}
	}
	lua_pop(L, 1);
	lua_getfield(L, 1, "depth");
	if (lua_istable(L, -1)) {
		for (int j = 0; j < n; j++) {
			lua_rawgeti(L, -1, j + 1); depth[j] = (s32)lua_tointeger(L, -1); lua_pop(L, 1);
		}
	} else {
		for (int j = 0; j < 4; j++) {
			depth[j] = (s32)lua_tointeger(L, -1);
		}
	}
	lua_pop(L, 1);
	lua_getfield(L, 1, "frame");
	bool const frame = lua_toboolean(L, -1);
	lua_pop(L, 1);
	u32 const tex = frame ? BUST_GFX_FRAME_TEXTURE : (u32)(s64)bust_lua_int_field(L, 1, "texture", 0);
	bust_scene_screen_poly(C.s->scene, C.r, n, x, y, u, v, rgb, depth, (int)(s64)bust_lua_int_field(L, 1, "tim", -1), tex, (int)(s64)bust_lua_int_field(L, 1, "row", 0),
		blend_of(L, 1));
	return 0;
}


static void install(lua_State *const L)
{
	if (bust_api_installed(L, "mesh", "node_count")) {
		return;   /* a function of this host's still in place */
	}
	static bust_api_reg const REGS[] = {
#define BUST_API(o, t, n, f, a, d) BUST_API_REG_IF_STG_##o(t, n, f)
		BUST_API_LIST   /* script/api_list.h */
#undef BUST_API
	};
	bust_api_register(L, REGS, (int)(sizeof REGS / sizeof REGS[0]));
	bust_objects_register(L);   /* bust.scene: the stage's retained sets (script/objects.c) */
}

void bust_stage_api_install(lua_State *const L)
{
	if (L) {
		install(L);
	}
}


/* A draw hook's place between ctx.tick and the next tick (battle.h render_sub; 0 for the other hooks and on the ticks) */

/* the retained objects' view of the call being made (script/objects.h) */
static void bind_objects(bust_renderer *const r, mat4 const *const view, f32 const sub, int const inst)
{
	C.inst = inst;
	bust_obj_ctx const c = { C.s, C.b, r, view, sub, inst };
	bust_objects_bind(&c);
}




static void stage_draw(void *user, bust_renderer *r, mat4 const *view);
static int pano_content(void *user, int layer, int odd, bust_pano_quad *out, int max);

/* A stage instance's call through the host: its sets bound to it with the draw's renderer and view (none outside a
 * draw), its ctx the round's. */
typedef struct {
	bust_renderer *r;
	mat4 const *view;
	int inst;
	f32 sub;   /* a draw hook's place between ctx.tick and the next tick (battle.h render_sub); 0 for the other hooks */
} stage_user;

static void stage_bind(void *const user, bool const on)
{
	stage_user const *u = (stage_user const *)user;
	if (on) {
		bind_objects(u->r, u->view, u->sub, u->inst);
	} else {
		bind_objects(NULL, NULL, 0.0f, -1);
	}
}

/* the stage kind's ctx field: `sub`, the call's place past the tick */
static void stage_fields(lua_State *const L, void *const user)
{
	lua_pushnumber(L, (lua_Number)((stage_user const *)user)->sub);
	lua_setfield(L, -2, "sub");
}

static bool stage_call_sub(int const inst, char const *const fn, int const nargs, int const nres, bust_renderer *const r, mat4 const *const view, int tier, f32 const sub)
{
	stage_user u = { r, view, inst, sub };
	bust_host_how const how = { BUST_HOST_STAGE, tier, stage_fields, stage_bind, &u };
	return bust_host_call(bust_host_stage_key(inst), fn, nargs, nres, &how);
}

static bool stage_call(int const inst, char const *const fn, int const nargs, int const nres, bust_renderer *const r, mat4 const *const view, int const tier)
{
	return stage_call_sub(inst, fn, nargs, nres, r, view, tier, 0.0f);
}

bool bust_stage_scripts_out(bust_battle_setup *const s)
{
	if (!state()) {
		return false;
	}
	bool const any = g_inst_count > 0;
	for (int k = 0; k < g_inst_count; k++) {
		bust_host_free(bust_host_stage_key(k));
	}
	bust_objects_reset();
	pano_lists_free();
	g_inst_count = 0;
	g_draw_hooks = 0;
	memset(g_inst_draws, 0, sizeof g_inst_draws);
	s->scene->stage_draw = NULL;
	s->scene->pano_content = NULL;
	return any;
}

void bust_stage_scripts_init(bust_battle_setup *const s, bust_battle_state *const b)
{
	lua_State *const L = state();
	bust_script *const sc = bust_content_runtime();
	if (!L) {
		return;
	}
	install(L);
	int const top = lua_gettop(L);
	bust_stage_scripts_out(s);   /* the previous round's go, where its way out did not take them */
	bust_host_round(s, b);   /* the round every call's ctx reads (script/host.h) */
	bust_stage_def const *const sd = bust_content_stage(b->stage);
	if (!sd) {
		return;
	}
	/* the entries to make: a custom stage's own behaviours (script/custom_stage.h), else the stage's script entries in
	 * data/stages; a list of entry tables (each with its `script`) */
	lua_newtable(L);
	int entries = lua_gettop(L), count = 0;
	bust_custom_stage custom;
	if (bust_custom_stage_get(sd->code, &custom) && custom.behaviours) {
		bust_custom_stage_push_behaviours(L, sd->code);
		for (lua_Integer k = 1; lua_istable(L, -1) && k <= luaL_len(L, -1); k++) {
			lua_rawgeti(L, -1, k);
			bust_disc_params_push(L, -1, s->assets, sd->code, sd->base, bust_content_stage(sd->base) ? &bust_content_stage(sd->base)->disc : NULL);
			lua_rawseti(L, entries, ++count);
			lua_pop(L, 1);
		}
		lua_pop(L, 1);
	} else if (sd->script_count && bust_script_require(sc, "stage_modules") && lua_istable(L, -1)) {
		lua_getfield(L, -1, sd->code);
		for (int k = 0; k < sd->script_count && lua_istable(L, -1); k++) {
			lua_rawgeti(L, -1, sd->script_entry[k]);
			bust_disc_params_push(L, -1, s->assets, sd->code, sd->base, bust_content_stage(sd->base) ? &bust_content_stage(sd->base)->disc : NULL);   /* the entry's disc descriptors from the content's bytes */
			lua_rawseti(L, entries, ++count);
			lua_pop(L, 1);
		}
		lua_pop(L, 2);
	} else {
		lua_settop(L, entries);
	}
	if (!count) {
		lua_settop(L, top); return;
	}
	s->scene->stage_draw = stage_draw;
	s->scene->pano_content = pano_content;
	s->scene->stage_draw_user = s;
	memset(&C, 0, sizeof C);
	C.s = s;
	C.b = b;
	int made = 0;
	for (int k = 1; k <= count; k++) {
		if (made >= BUST_HOST_STAGE_SLOTS) {
			break;
		}
		lua_rawgeti(L, entries, k);
		int const entry = lua_gettop(L);
		lua_getfield(L, entry, "script");
		char name[64];
		snprintf(name, sizeof name, "%s", lua_isstring(L, -1) ? lua_tostring(L, -1) : "");
		lua_pop(L, 1);
		if (!name[0]) {
			bust_errorf("stage script: an entry without a script\n");
		} else if (bust_host_make(bust_host_stage_key(made), name, entry)) {
			stage_call(made, "init", 0, 0, NULL, NULL, 0);
			g_inst_draws[0][made] = bust_host_has(bust_host_stage_key(made), "draw");
			g_inst_draws[1][made] = bust_host_has(bust_host_stage_key(made), "late_draw");
			g_draw_hooks += g_inst_draws[0][made] + g_inst_draws[1][made];
			made++;
		}
		lua_settop(L, entries);
	}
	g_inst_count = made;
	lua_settop(L, top);
	memset(&C, 0, sizeof C);
}

/* Calls `name`(self, ctx) on every stage script instance that has it; `frame` adds the frame hook's step argument (2) and
 * starts the frame's poses. */
static void call_hook(bust_battle_setup *const s, bust_battle_state *const b, bust_renderer *const r, mat4 const *const view, int const tier, char const *const name, bool const frame)
{
	lua_State *const L = state();
	if (!L || !g_inst_count) {
		return;
	}
	bust_host_round(s, b);
	C.s = s;
	C.b = b;
	C.r = r;
	C.view = view;
	if (frame) {
		s->scene->pose_op_count = s->scene->pose_mat_count = 0;   /* the poses are the frame's */
	}
	for (int k = 0; k < g_inst_count; k++) {
		if (frame) {
			lua_pushinteger(L, 2);   /* the frame hook's step */
		}
		stage_call(k, name, frame ? 1 : 0, 0, r, view, tier);
	}
	memset(&C, 0, sizeof C);
}

void bust_stage_scripts_run(bust_battle_setup *const s, bust_battle_state *const b, bust_renderer *const r, int const tier, int const hook)
{
	static char const *const names[] = { "tick", "frame", "before_lights", "after_lights" };
	/* the frame hook projects with the camera's last view (the original's per-frame code tests the stage's view of that
	 * frame: HEAT's sparks spawn only on screen), the other hooks with none */
	call_hook(s, b, r, hook == BUST_STAGE_HOOK_FRAME && s->scene ? &s->scene->cam.view : NULL, tier, names[hook], hook == BUST_STAGE_HOOK_FRAME);
}

/* An instance's draw or late_draw hook, in a draw of the scene: bust.immediate draws while it runs. */
static void draw_hook(bust_battle_setup const *const s, bust_renderer *const r, mat4 const *const view, int const inst, char const *const name, f32 const sub)
{
	C.r = r;
	C.view = view;
	g_in_draw = true;
	stage_call_sub(inst, name, 0, 0, r, view, s->scene->tier, sub);
	g_in_draw = false;
	C.r = NULL;
	C.view = NULL;
	bind_objects(r, view, sub, inst);   /* the call's end unbound the instance's sets */
}

/* The scene's stage draws: each instance's retained objects (script/objects.h) with the frame's view and the draw's
 * place past the tick, in its phases' order. An instance whose module has a draw(self, ctx) hook is called between its
 * sets drawn before and those drawn after, one with a late_draw(self, ctx) after its late sets, to draw with
 * bust.immediate; the game's own behaviours have neither, so their draws run no script. */
static void draw_objects(bust_battle_setup *const s, bust_renderer *const r, mat4 const *const view, bool const late)
{
	if (!g_inst_count) {
		return;
	}
	f32 const sub = s->battle && s->scene->smooth_props && s->battle->render_sub > 0.0f && s->battle->render_sub < 1.0f ? s->battle->render_sub : 0.0f;
	if (g_draw_hooks) {
		bust_host_round(s, s->battle);
	}
	C.s = s;
	C.b = s->battle;
	for (int k = 0; k < g_inst_count; k++) {
		bind_objects(r, view, sub, k);
		if (late) {
			bust_objects_draw(k, BUST_OBJ_LATE);
			if (g_inst_draws[1][k]) {
				draw_hook(s, r, view, k, "late_draw", sub);
			}
		} else {
			bust_objects_draw(k, BUST_OBJ_BEFORE);
			if (g_inst_draws[0][k]) {
				draw_hook(s, r, view, k, "draw", sub);
			}
			bust_objects_draw(k, BUST_OBJ_AFTER);
		}
		bind_objects(NULL, NULL, 0.0f, -1);
	}
	memset(&C, 0, sizeof C);
}

static void stage_draw(void *const user, bust_renderer *const r, mat4 const *const view) { draw_objects((bust_battle_setup *)user, r, view, false); }

void bust_stage_scripts_draw_late(bust_battle_setup *const s, bust_renderer *const r)
{
	if (s->scene->stage_draw) {
		draw_objects(s, r, &s->scene->cam.view, true);
	}
}

s64 bust_stage_script_eval(int const index, char const *const expr, s64 const def)
{
	lua_State *const L = state();
	if (!L) {
		return def;
	}
	int const top = lua_gettop(L);
	char src[4096];
	snprintf(src, sizeof src, "local self = ...; return %s", expr);
	s64 v = def;
	if (luaL_loadstring(L, src) == LUA_OK) {
		if (bust_host_push_entry(L, bust_host_stage_key(index))) {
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
	}
	lua_settop(L, top);
	return v;
}

/* A quad's four values of field `k` (a table of four), 0 where there is none. */
static void quad_fields(lua_State *const L, int const t, char const *const k, int out[4])
{
	lua_getfield(L, t, k);
	bool const tab = lua_istable(L, -1);
	for (int j = 0; j < 4; j++) {
		out[j] = 0;
		if (tab) {
			lua_rawgeti(L, -1, j + 1); out[j] = (int)lua_tointeger(L, -1); lua_pop(L, 1);
		}
	}
	lua_pop(L, 1);
}

int bust_stage_pano_quads(lua_State *const L, int idx, bust_pano_quad *const out, int const max)
{
	idx = lua_absindex(L, idx);
	if (!lua_istable(L, idx)) {
		return 0;
	}
	int n = (int)luaL_len(L, idx);
	if (n > max) {
		n = max;
	}
	for (int k = 0; k < n; k++) {
		lua_rawgeti(L, idx, k + 1);
		int const t = lua_gettop(L);
		bust_pano_quad *const q = &out[k];
		memset(q, 0, sizeof *q);
		if (lua_istable(L, t)) {
			/* a scroll drawn between ticks may be fractional (the same fraction at every corner); a whole corner (an
			 * integer: its floor is itself, its fraction 0) goes through no double */
			lua_getfield(L, t, "bx");
			bool const bx_tab = lua_istable(L, -1);
			for (int j = 0; j < 4; j++) {
				if (!bx_tab) {
					continue;
				}
				lua_rawgeti(L, -1, j + 1);
				if (lua_isinteger(L, -1)) {
					q->bx[j] = (s16)lua_tointeger(L, -1);
				} else {
					f64 const bxf = lua_tonumber(L, -1);
					q->bx[j] = (s16)floor(bxf);
					if (j == 0) {
						q->bx_frac = (f32)(bxf - floor(bxf));
					}
				}
				lua_pop(L, 1);
			}
			lua_pop(L, 1);
			int by[4], u[4], v[4];
			quad_fields(L, t, "by", by);
			quad_fields(L, t, "u", u);
			quad_fields(L, t, "v", v);
			for (int j = 0; j < 4; j++) {
				q->by[j] = (s16)by[j]; q->u[j] = (u8)u[j]; q->v[j] = (u8)v[j];
			}
			q->tex = (int)(s64)bust_lua_int_field(L, t, "tex", 0);
			q->clut_row = (int)(s64)bust_lua_int_field(L, t, "row", 0);
			q->screen_dy = (s16)(s64)bust_lua_int_field(L, t, "dy", 0);
			q->blend = (u8)(s64)bust_lua_int_field(L, t, "blend", 0);
			lua_getfield(L, t, "rgb");
			if (lua_istable(L, -1)) {
				for (int j = 0; j < 4; j++) {
					lua_rawgeti(L, -1, j + 1);
					for (int c = 0; c < 3 && lua_istable(L, -1); c++) {
						lua_rawgeti(L, -1, c + 1); q->rgb[j][c] = (u8)lua_tointeger(L, -1); lua_pop(L, 1);
					}
					lua_pop(L, 1);
				}
			}
			lua_pop(L, 1);
		}
		lua_settop(L, t - 1);
	}
	return n;
}

/* The first script with a panorama hook gives the content. */
/* The panorama's content the scripts wrote (bust.stage.pano): per instance, band layer and half key (its parity, or its
 * index & 3), the quads and each one's scroll (0 none); the list it replaced (prev, pn quads) and the ticks of the last
 * two writes (pt, ppt), so a list is drawn between ticks as the retained sets are (pano_content). */
enum { PANO_LISTS = 16 };
typedef struct {
	int owner, layer, key, n, pn;
	u32 pt, ppt;
	bust_pano_quad q[BUST_PANO_MAX_QUADS], prev[BUST_PANO_MAX_QUADS];
	s16 scroll[BUST_PANO_MAX_QUADS];
} pano_list;
static pano_list *g_pano[PANO_LISTS];   /* g_pano_count of them, each made at its first write, gone with the round */

static void pano_lists_free(void)
{
	for (int e = 0; e < g_pano_count; e++) {
		bust_free(g_pano[e]);
		g_pano[e] = NULL;
	}
	g_pano_count = 0;
}

/* pano(layer, key, list): this instance's quads for band layer `layer` and half key `key` (scripts/stages/horizon/quads.lua
 * has the format), kept until written again; a quad with `scroll = d` is moved along the band by the drawn time's
 * (tick + sub) / d mod 0x100 (on the ticks, the whole quotient & 0xff). Without a list (nil) the one written before is
 * written again: the same quads at this tick, none of its tables read. */
static int f_pano(lua_State *const L)
{
	int const layer = (int)arg_i(L, 1), key = (int)arg_i(L, 2);
	bool const again = lua_isnoneornil(L, 3);
	if (!again) {
		luaL_checktype(L, 3, LUA_TTABLE);
	}
	if (C.inst < 0) {
		return 0;
	}
	int e = 0;
	while (e < g_pano_count && !(g_pano[e]->owner == C.inst && g_pano[e]->layer == layer && g_pano[e]->key == key)) {
		e++;
	}
	u32 const tick = C.s && C.s->battle ? C.s->battle->clock.tick : 0;
	if (e == g_pano_count) {
		if (again || g_pano_count == PANO_LISTS || (g_pano[e] = bust_calloc(1, sizeof *g_pano[e])) == NULL) {
			return 0;
		}
		g_pano_count++;
		g_pano[e]->owner = C.inst; g_pano[e]->layer = layer; g_pano[e]->key = key;
		g_pano[e]->n = 0;
		g_pano[e]->pt = tick;
	}
	g_pano[e]->pn = g_pano[e]->n;
	memcpy(g_pano[e]->prev, g_pano[e]->q, (size_t)g_pano[e]->n * sizeof g_pano[e]->q[0]);
	g_pano[e]->ppt = g_pano[e]->pt;
	g_pano[e]->pt = tick;
	if (again) {
		return 0;
	}
	g_pano[e]->n = bust_stage_pano_quads(L, 3, g_pano[e]->q, BUST_PANO_MAX_QUADS);
	for (int k = 0; k < g_pano[e]->n; k++) {
		lua_rawgeti(L, 3, k + 1);
		g_pano[e]->scroll[k] = (s16)(s64)bust_lua_int_field(L, -1, "scroll", 0);
		lua_pop(L, 1);
	}
	return 0;
}


/* Quad q drawn w of the way from p (the list before's) to itself: each corner's band x and y, whole and fraction (cx, cy);
 * not when the two are not the same quad (texture, palette row, blend) or a corner jumps over PANO_JUMP band units. */
enum { PANO_JUMP = 0x40 };
static void pano_between(bust_pano_quad *const q, bust_pano_quad const *const p, f64 w)
{
	if (q->tex != p->tex || q->clut_row != p->clut_row || q->blend != p->blend) {
		return;
	}
	for (int j = 0; j < 4; j++) {
		if (abs(q->bx[j] - p->bx[j]) > PANO_JUMP || abs(q->by[j] - p->by[j]) > PANO_JUMP) {
			return;
		}
	}
	for (int j = 0; j < 4; j++) {
		f64 const x = p->bx[j] + (q->bx[j] - p->bx[j]) * w, y = p->by[j] + (q->by[j] - p->by[j]) * w;
		q->bx[j] = (s16)floor(x);
		q->by[j] = (s16)floor(y);
		q->cx[j] = (f32)(x - floor(x));
		q->cy[j] = (f32)(y - floor(y));
	}
}

static int pano_content(void *const user, int const layer, int const odd, bust_pano_quad *const out, int const max)
{
	bust_battle_setup const *const s = (bust_battle_setup *)user;
	if (!g_pano_count) {
		return 0;
	}
	int owner = -1;   /* the first instance that wrote any */
	for (int e = 0; e < g_pano_count; e++) {
		if (owner < 0 || g_pano[e]->owner < owner) {
			owner = g_pano[e]->owner;
		}
	}
	for (int e = 0; e < g_pano_count; e++) {
		if (g_pano[e]->owner != owner || g_pano[e]->layer != layer || g_pano[e]->key != odd) {
			continue;
		}
		int const n = g_pano[e]->n < max ? g_pano[e]->n : max;
		f64 const sub = s->battle && s->scene->smooth_props && s->battle->render_sub > 0.0f && s->battle->render_sub < 1.0f ? s->battle->render_sub : 0.0;
		u32 const tick = s->battle ? s->battle->clock.tick : 0;
		/* drawn between its last two lists (the retained sets' rule, STAGES.md "Smooth stage motion"): w of the way from the
		 * list before to this one, for a gap of one or two ticks, when the two match quad for quad */
		f64 w = 1.0;
		u32 const gap = g_pano[e]->pt - g_pano[e]->ppt;
		if (s->battle && s->scene->smooth_props && g_pano[e]->pn == g_pano[e]->n && gap >= 1 && gap <= 2) {
			w = ((f64)(tick - g_pano[e]->pt) + sub) / (f64)gap;
		}
		for (int k = 0; k < n; k++) {
			out[k] = g_pano[e]->q[k];
			if (w >= 0.0 && w < 1.0) {
				pano_between(&out[k], &g_pano[e]->prev[k], w);
			}
			int const d = g_pano[e]->scroll[k];
			if (d <= 0) {
				continue;
			}
			f64 x;
			if (sub > 0) {
				x = fmod(((f64)tick + sub) / d, 256.0);
				if (x < 0) {
					x += 256.0;
				}
			}   /* drawn between ticks: the scroll at the drawn time */
			else {
				x = (f64)((tick / (u32)d) & 0xff);
			}
			f64 const fx = floor(x);
			for (int j = 0; j < 4; j++) {
				out[k].bx[j] = (s16)(out[k].bx[j] + (s32)fx);
			}
			out[k].bx_frac = (f32)(x - fx);
		}
		return n;
	}
	return 0;
}

bool bust_stage_scripts_camera(bust_battle_setup *const s, bust_battle_state *const b, int const tier, bust_camera_placement *const out)
{
	lua_State *const L = state();
	if (!L) {
		return false;
	}
	bool got = false;
	bust_host_round(s, b);
	C.s = s;
	C.b = b;
	for (int k = 0; k < g_inst_count; k++) {
		if (got) {
			break;
		}
		int const top = lua_gettop(L);
		if (stage_call(k, "camera", 0, 7, NULL, NULL, tier) && lua_isnumber(L, -7) && lua_isnumber(L, -2)) {   /* six numbers (and a roll): the camera's this tick */
			f32 v[7];
			for (int i = 0; i < 7; i++) {
				v[i] = lua_isnumber(L, -7 + i) ? (f32)lua_tonumber(L, -7 + i) : 0.0f;
			}
			out->eye = v3(v[0], v[1], v[2]);
			out->target = v3(v[3], v[4], v[5]);
			out->roll = v[6];
			got = true;
		}
		lua_settop(L, top);
	}
	memset(&C, 0, sizeof C);
	return got;
}
