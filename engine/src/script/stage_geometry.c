/* stage_geometry.c — see stage_geometry.h. */
#include "stage_geometry.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "lauxlib.h"
#include "lua.h"

#include "content.h"
#include "custom_stage.h"
#include "script.h"

static bool fail(char *const err, size_t const n, char const *const msg)
{
	if (err && n) {
		snprintf(err, n, "%s", msg);
	}
	return false;
}

/* t[i] (1-based) of the table at idx as a number, def when absent */
static f32 num_at(lua_State *L, int const idx, int i, f32 const def)
{
	lua_rawgeti(L, idx, i);
	f32 const v = lua_isnumber(L, -1) ? (f32)lua_tonumber(L, -1) : def;
	lua_pop(L, 1);
	return v;
}

/* field k of the table at idx as a vec3 (a table of 3 numbers); false when absent */
static bool vec_field(lua_State *L, int const idx, char const *k, vec3 *const out)
{
	bool ok = lua_getfield(L, idx, k) == LUA_TTABLE;
	if (ok) {
		int t = lua_gettop(L); *out = v3(num_at(L, t, 1, 0), num_at(L, t, 2, 0), num_at(L, t, 3, 0));
	}
	lua_pop(L, 1);
	return ok;
}

static vec3 vec_of(lua_State *L, int const idx) { return v3(num_at(L, idx, 1, 0), num_at(L, idx, 2, 0), num_at(L, idx, 3, 0)); }

static u8 c255(f32 const v) { return (u8)(v < 0 ? 0 : v > 255 ? 255 : lroundf(v)); }

static int blend_of(char const *const b)
{
	if (!b) {
		return -1;
	}
	return !strcmp(b, "average") ? 0 : !strcmp(b, "add") ? 1 : !strcmp(b, "sub") ? 2 : !strcmp(b, "quarter") ? 3 : -1;
}

bool bust_stage_geometry_build(char const *const code, bust_mesh *m, int const *const image_tim, int const *const image_w, int const *const image_h,
	int const image_count, char *const err, size_t const err_size)
{
	memset(m, 0, sizeof *m);
	bust_script *const sc = bust_content_runtime();
	lua_State *L = sc ? bust_script_state(sc) : NULL;
	if (!L) {
		return fail(err, err_size, "no Lua runtime");
	}
	int const top = lua_gettop(L);
	bust_custom_stage_push_defs(L);
	lua_getfield(L, -1, code);
	if (!lua_istable(L, -1) || lua_getfield(L, -1, "geometry") != LUA_TFUNCTION) {
		lua_settop(L, top); return fail(err, err_size, "no geometry function");
	}
	lua_getglobal(L, "bust");
	if (lua_pcall(L, 1, 1, 0) != LUA_OK) {
		snprintf(err, err_size, "geometry: %s", lua_tostring(L, -1));
		lua_settop(L, top);
		return false;
	}
	int const g = lua_gettop(L);
	bool ok = true;
	if (!lua_istable(L, g)) {
		lua_settop(L, top); return fail(err, err_size, "geometry returned no table");
	}
	lua_getfield(L, g, "nodes");
	int const nodes = lua_gettop(L);
	int nn = lua_istable(L, nodes) ? (int)luaL_len(L, nodes) : 0;
	if (nn < 1) {
		nn = 1;   /* no nodes: one root holds every face */
	}
	if (nn > BUST_MAX_NODES) {
		lua_settop(L, top); return fail(err, err_size, "more than 128 nodes");
	}
	lua_getfield(L, g, "faces");
	int const faces = lua_gettop(L);
	int const nf = lua_istable(L, faces) ? (int)luaL_len(L, faces) : 0;
	m->native = true;
	bust_mesh_generation++;
	m->root_scale = 1.0f;
	m->native_local = bust_calloc((size_t)nn, sizeof *m->native_local);
	m->native_faces = bust_calloc((size_t)(2 * nf + 1), sizeof *m->native_faces);
	m->shade = bust_calloc((size_t)(6 * nf + 1), sizeof *m->shade);
	if (!m->native_local || !m->native_faces || !m->shade || !bust_mesh_nodes_make(m, nn)) {
		bust_mesh_free(m); lua_settop(L, top); return fail(err, err_size, "out of memory");
	}
	/* the nodes */
	int npoints = 0, last_root = -1;
	for (int k = 0; k < nn; k++) {
		bust_node *const nd = &m->nodes[k];
		nd->index = k;
		nd->parent = nd->sibling = nd->child = nd->root_link = nd->instance = -1;
		vec3 t = v3(0, 0, 0), r = v3(0, 0, 0);
		if (lua_istable(L, nodes) && lua_rawgeti(L, nodes, k + 1) == LUA_TTABLE) {
			int e = lua_gettop(L);
			lua_getfield(L, e, "parent");
			int const p = lua_isinteger(L, -1) ? (int)lua_tointeger(L, -1) - 1 : -1;
			lua_pop(L, 1);
			if (p >= k) {
				snprintf(err, err_size, "node %d: its parent must come before it", k + 1); ok = false;
			}
			nd->parent = p >= 0 && p < k ? p : -1;
			vec_field(L, e, "t", &t);
			vec_field(L, e, "r", &r);
			if (lua_getfield(L, e, "points") == LUA_TTABLE) {
				npoints += (int)luaL_len(L, -1);
			}
			lua_pop(L, 1);
		}
		lua_settop(L, faces);
		m->native_local[k] = mat_mul(mat_translate(t.x, t.y, t.z), mat_rotate_ps1((s16)lroundf(r.x), (s16)lroundf(r.y), (s16)lroundf(r.z)));
		nd->trs.euler[0] = (s16)lroundf(r.x); nd->trs.euler[1] = (s16)lroundf(r.y); nd->trs.euler[2] = (s16)lroundf(r.z);
		for (int c = 0; c < 3; c++) {
			nd->trs.scale[c] = 4096;
		}
		nd->trs.trans[1] = (s32)lroundf(t.x); nd->trs.trans[2] = (s32)lroundf(t.y); nd->trs.extra[0] = (s32)lroundf(t.z);
		nd->world = nd->parent >= 0 ? mat_mul(m->nodes[nd->parent].world, m->native_local[k]) : m->native_local[k];
		bust_mesh_link_node(m, k, &last_root);
		m->walk[m->walk_count++] = k;
	}
	/* the data nodes' points */
	m->native_points = bust_calloc((size_t)(npoints + 1), sizeof *m->native_points);
	if (!m->native_points) {
		ok = fail(err, err_size, "out of memory");
	}
	for (int k = 0, pi = 0; ok && k < nn && lua_istable(L, nodes); k++) {
		if (lua_rawgeti(L, nodes, k + 1) == LUA_TTABLE && lua_getfield(L, -1, "points") == LUA_TTABLE) {
			int const pts = lua_gettop(L);
			m->native_point_first[k] = pi;
			for (lua_Integer i = 1; i <= luaL_len(L, pts); i++) {
				lua_rawgeti(L, pts, i);
				vec3 const q = vec_of(L, lua_gettop(L));
				m->native_points[pi++] = (bust_svector){ (s16)lroundf(q.x), (s16)lroundf(q.y), (s16)lroundf(q.z) };
				lua_pop(L, 1);
			}
			m->native_point_count[k] = pi - m->native_point_first[k];
			if (m->native_point_count[k]) {
				m->nodes[k].type = 3;
			}
		}
		lua_settop(L, faces);
	}
	/* the faces */
	for (int i = 1; i <= nf; i++) {
		if (!ok) {
			break;
		}
		if (lua_rawgeti(L, faces, i) != LUA_TTABLE) {
			snprintf(err, err_size, "face %d is not a table", i); ok = false; break;
		}
		int const f = lua_gettop(L);
		int const corners = (int)luaL_len(L, f);
		if (corners != 3 && corners != 4) {
			snprintf(err, err_size, "face %d: 3 or 4 corners", i); ok = false; break;
		}
		lua_getfield(L, f, "node");
		int const node = lua_isinteger(L, -1) ? (int)lua_tointeger(L, -1) - 1 : 0;
		lua_pop(L, 1);
		if (node < 0 || node >= nn) {
			snprintf(err, err_size, "face %d: no node %d", i, node + 1); ok = false; break;
		}
		vec3 p[4], col[4], nrm[4] = { { 0, 0, 0 } };   /* a corner without a normal: the zero vector, shaded as facing up */
		f32 uv[4][2] = { { 0, 0 } };
		for (int c = 0; c < corners; c++) {
			lua_rawgeti(L, f, c + 1); p[c] = vec_of(L, lua_gettop(L)); lua_pop(L, 1);
		}
		vec3 rgb = v3(128, 128, 128);
		vec_field(L, f, "rgb", &rgb);
		for (int c = 0; c < 4; c++) {
			col[c] = rgb;
		}
		if (lua_getfield(L, f, "colours") == LUA_TTABLE) {
			int const ct = lua_gettop(L);
			for (int c = 0; c < corners; c++) {
				if (lua_rawgeti(L, ct, c + 1) == LUA_TTABLE) {
					col[c] = vec_of(L, lua_gettop(L));
				}
				lua_pop(L, 1);
			}
		}
		lua_pop(L, 1);
		bool has_n = false;
		vec3 n1;
		if (vec_field(L, f, "normal", &n1)) {
			has_n = true;
			for (int c = 0; c < 4; c++) {
				nrm[c] = n1;
			}
		}
		if (lua_getfield(L, f, "normals") == LUA_TTABLE) {
			int const nt = lua_gettop(L);
			has_n = true;
			for (int c = 0; c < corners; c++) {
				if (lua_rawgeti(L, nt, c + 1) == LUA_TTABLE) {
					nrm[c] = vec_of(L, lua_gettop(L));
				}
				lua_pop(L, 1);
			}
		}
		lua_pop(L, 1);
		lua_getfield(L, f, "lit");
		bool const lit = has_n && !(lua_isboolean(L, -1) && !lua_toboolean(L, -1));
		lua_pop(L, 1);
		lua_getfield(L, f, "image");
		int const img = lua_isinteger(L, -1) ? (int)lua_tointeger(L, -1) - 1 : -1;
		lua_pop(L, 1);
		int const tim = img >= 0 && img < image_count && image_tim ? image_tim[img] : -1;
		if (lua_getfield(L, f, "uv") == LUA_TTABLE) {
			int const ut = lua_gettop(L);
			for (int c = 0; c < corners; c++) {
				if (lua_rawgeti(L, ut, c + 1) == LUA_TTABLE) {
					int const e = lua_gettop(L); uv[c][0] = num_at(L, e, 1, 0); uv[c][1] = num_at(L, e, 2, 0); lua_pop(L, 1);
				} else {
					lua_pop(L, 1);
				}
			}
		}
		lua_pop(L, 1);
		lua_getfield(L, f, "blend");
		int const abr = blend_of(lua_tostring(L, -1));
		lua_pop(L, 1);
		lua_getfield(L, f, "double");
		bool const dbl = lua_toboolean(L, -1);
		lua_pop(L, 1);
		lua_getfield(L, f, "floor");
		bool const far = lua_toboolean(L, -1);
		lua_pop(L, 1);
		/* the shade records of a lit face, one per corner */
		int sh[4] = { -1, -1, -1, -1 };
		for (int c = 0; lit && c < corners; c++) {
			bust_shade_entry *const se = &m->shade[m->shade_count];
			vec3 const nn3 = v3_len(nrm[c]) > 0 ? v3_norm(nrm[c]) : v3(0, 1, 0);
			se->nx = (s16)lroundf(nn3.x * 4096.0f); se->ny = (s16)lroundf(nn3.y * 4096.0f); se->nz = (s16)lroundf(nn3.z * 4096.0f);
			se->colour = (u32)c255(col[c].x) | (u32)c255(col[c].y) << 8 | (u32)c255(col[c].z) << 16;
			se->node = (s16)node;
			sh[c] = m->shade_count++;
		}
		/* counter-clockwise from the front into the engine's order: corners 0, 2, 1 (and 0, 3, 2) */
		static int const TRI[2][3] = { { 0, 2, 1 }, { 0, 3, 2 } };
		for (int t = 0; t < (corners == 4 ? 2 : 1); t++) {
			bust_native_face *const nf2 = &m->native_faces[m->native_face_count++];
			nf2->node = node;
			nf2->tim = tim;
			f32 const tw = tim >= 0 && image_w ? (f32)image_w[img] : 1, th = tim >= 0 && image_h ? (f32)image_h[img] : 1;
			vec3 mean = v3(0, 0, 0);
			for (int c = 0; c < 3; c++) {
				int const k = TRI[t][c];
				nf2->vnode[c] = node;
				nf2->local[c] = p[k];
				nf2->shade[c] = lit ? sh[k] : -1;
				nf2->u[c] = uv[k][0] * tw;
				nf2->v[c] = uv[k][1] * th;
				mean = v3_add(mean, v3_scale(col[k], 1.0f / 3.0f));
			}
			nf2->rgb[0] = c255(mean.x); nf2->rgb[1] = c255(mean.y); nf2->rgb[2] = c255(mean.z);
			nf2->abr = (s8)abr;
			nf2->double_sided = dbl;
			nf2->backmost = far;
		}
		m->nodes[node].type = m->nodes[node].type == 3 ? 3 : 1;
		lua_settop(L, faces);
	}
	m->native_vert_count = m->shade_count;
	lua_settop(L, top);
	if (!ok) {
		bust_mesh_free(m); return false;
	}
	return true;
}
