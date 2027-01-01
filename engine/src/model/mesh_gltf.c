/* mesh_gltf.c — see mesh_gltf.h. */
#include "mesh_gltf.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static bool fail(char *const err, size_t const n, char const *const msg)
{
	if (err && n) {
		snprintf(err, n, "%s", msg);
	}
	return false;
}

/* depth-first from node i: its children follow it (glTF lists children on the parent; here they are found by parent) */
static void order(bust_gltf const *const g, int i, int *const out, int *const n)
{
	if (*n >= BUST_MAX_NODES) {
		*n = BUST_MAX_NODES + 1; return;
	}
	out[(*n)++] = i;
	for (int c = 0; c < g->node_count; c++) {
		if (g->node[c].parent == i) {
			order(g, c, out, n);
		}
	}
}

int bust_mesh_gltf_order(bust_gltf const *const g, int *const ord, int const max)
{
	int buf[BUST_MAX_NODES + 1], n = 0;
	for (int r = 0; r < g->scene_root_count; r++) {
		if (g->scene_root[r] >= 0 && g->scene_root[r] < g->node_count) {
			order(g, g->scene_root[r], buf, &n);
		}
	}
	if (n > BUST_MAX_NODES) {
		n = BUST_MAX_NODES;
	}
	for (int k = 0; k < n && k < max; k++) {
		ord[k] = buf[k];
	}
	return n < max ? n : max;
}

static mat4 to_mat4(f32 const m[16], f32 const unit)
{
	mat4 o = mat_identity();
	for (int r = 0; r < 4; r++) {
		for (int c = 0; c < 4; c++) {
			o.m[r][c] = m[c * 4 + r];
		}
	}
	for (int r = 0; r < 3; r++) {
		o.m[r][3] *= unit;
	}
	return o;
}

bool bust_mesh_from_gltf(bust_mesh *m, bust_gltf const *const g, f32 const unit, int const *const image_tim, int const *const image_w, int const *const image_h,
	char *const err, size_t const err_size)
{
	memset(m, 0, sizeof *m);
	int ord[BUST_MAX_NODES + 1], n = 0, map[1024];
	if (g->node_count > 1024) {
		return fail(err, err_size, "more than 1024 glTF nodes");
	}
	for (int i = 0; i < g->node_count; i++) {
		map[i] = -1;
	}
	for (int r = 0; r < g->scene_root_count; r++) {
		if (g->scene_root[r] >= 0 && g->scene_root[r] < g->node_count) {
			order(g, g->scene_root[r], ord, &n);
		}
	}
	if (n > BUST_MAX_NODES) {
		return fail(err, err_size, "more than 128 nodes in the scene");
	}
	if (n <= 0) {
		return fail(err, err_size, "no nodes in the scene");
	}
	for (int k = 0; k < n; k++) {
		map[ord[k]] = k;
	}
	m->native = true;
	bust_mesh_generation++;
	m->root_scale = 1.0f;
	m->native_local = bust_calloc((size_t)n, sizeof *m->native_local);
	if (!m->native_local || !bust_mesh_nodes_make(m, n)) {
		return fail(err, err_size, "out of memory");
	}
	int last_root = -1, faces = 0, points = 0;
	for (int k = 0; k < n; k++) {
		bust_gltf_node const *const gn = &g->node[ord[k]];
		bust_node *const nd = &m->nodes[k];
		nd->index = k;
		nd->parent = gn->parent >= 0 ? map[gn->parent] : -1;
		nd->sibling = nd->child = nd->root_link = -1;
		bool const data = !strncmp(gn->name, "points", 6);
		nd->type = gn->mesh >= 0 && gn->mesh < g->mesh_count ? (data ? 3 : 1) : 0;
		m->native_local[k] = to_mat4(gn->matrix, unit);
		nd->world = nd->parent >= 0 ? mat_mul(m->nodes[nd->parent].world, m->native_local[k]) : m->native_local[k];
		bust_mesh_link_node(m, k, &last_root);
		m->walk[m->walk_count++] = k;
		if (nd->type) {
			bust_gltf_mesh const *const gm = &g->mesh[gn->mesh];
			for (int p = 0; p < gm->primitive_count; p++) {
				if (data) {
					points += gm->primitive[p].vertex_count;
				} else {
					faces += gm->primitive[p].index_count / 3;
				}
			}
		}
	}
	m->native_faces = bust_calloc((size_t)(faces ? faces : 1), sizeof *m->native_faces);
	m->native_points = bust_calloc((size_t)(points ? points : 1), sizeof *m->native_points);
	if (!m->native_faces || !m->native_points) {
		return fail(err, err_size, "out of memory");
	}
	int pi = 0;
	for (int k = 0; k < n; k++) {
		bust_gltf_node const *const gn = &g->node[ord[k]];
		if (!m->nodes[k].type) {
			continue;
		}
		bust_gltf_mesh const *gm = &g->mesh[gn->mesh];
		if (m->nodes[k].type == 3) {
			m->native_point_first[k] = pi;
			for (int p = 0; p < gm->primitive_count; p++) {
				for (int v = 0; v < gm->primitive[p].vertex_count; v++, pi++) {
					f32 const *q = &gm->primitive[p].pos[3 * v];
					m->native_points[pi] = (bust_svector){ (s16)lroundf(q[0] * unit), (s16)lroundf(q[1] * unit), (s16)lroundf(q[2] * unit) };
				}
			}
			m->native_point_count[k] = pi - m->native_point_first[k];
			continue;
		}
		for (int p = 0; p < gm->primitive_count; p++) {
			bust_gltf_primitive const *const pr = &gm->primitive[p];
			bust_gltf_material const *const mat = pr->material >= 0 && pr->material < g->material_count ? &g->material[pr->material] : NULL;
			int const img = mat ? mat->image : -1, tim = img >= 0 && image_tim ? image_tim[img] : -1;
			f32 const tw = img >= 0 && image_w ? (f32)image_w[img] : 1, th = img >= 0 && image_h ? (f32)image_h[img] : 1;
			for (int t = 0; t + 2 < pr->index_count; t += 3) {
				bust_native_face *const f = &m->native_faces[m->native_face_count++];
				f->node = k;
				f->vnode[0] = f->vnode[1] = f->vnode[2] = k;
				f->shade[0] = f->shade[1] = f->shade[2] = -1;
				f->tim = tim;
				f32 col[3] = { 0, 0, 0 };
				for (int c = 0; c < 3; c++) {
					/* glTF's front is counter-clockwise; the engine's (the disc's record order) the other way round */
					u32 const vi = pr->index[t + (c == 0 ? 0 : 3 - c)];
					f->local[c] = v3(pr->pos[3 * vi] * unit, pr->pos[3 * vi + 1] * unit, pr->pos[3 * vi + 2] * unit);
					if (pr->uv && tim >= 0) {
						f->u[c] = pr->uv[2 * vi] * tw; f->v[c] = pr->uv[2 * vi + 1] * th;
					}
					for (int q = 0; q < 3; q++) {
						col[q] += pr->colour ? pr->colour[4 * vi + q] / 3.0f : 1.0f / 3.0f;
					}
				}
				for (int q = 0; q < 3; q++) {
					f32 const v = col[q] * (mat ? mat->colour[q] : 1.0f) * 128.0f;
					f->rgb[q] = (u8)(v < 0 ? 0 : v > 255 ? 255 : lroundf(v));
				}
				f->abr = mat && mat->alpha == 2 ? 0 : -1;
				f->double_sided = mat && mat->double_sided;
			}
		}
	}
	return true;
}
