#include "model.h"

#include <math.h>
#include <pthread.h>
#include <string.h>

#include "../script/content.h"

/* Slot count/stride table (fcn.800296f4). Index = (slot_offset - 0x8c) / 2. */
static u16 const slot_count_off[24] = {
	0x8c, 0x8e, 0x90, 0x92, 0x94, 0x96, 0x98, 0x9a, 0x9c, 0x9e,
	0xa0, 0xa2, 0xa4, 0xa6, 0xa8, 0xaa, 0xac, 0xae, 0xb0, 0xb2,
	0xb4, 0xb6, 0xb8, 0xba
};
static u16 const slot_stride[24] = {
	8, 8, 16, 16, 20, 24, 12, 12, 24, 32, 16, 20, 20, 24, 16, 20, 8, 8, 8, 8, 12, 16, 8, 8
};

/* The 0x28 TRS block: euler s16[3], pad, scale s32[3], trans s32[3], extra s32[2]. */
static void read_trs(u8 const *const d, u32 off, bust_trs *const t)
{
	t->euler[0] = le16s(d + off);
	t->euler[1] = le16s(d + off + 2);
	t->euler[2] = le16s(d + off + 4);
	t->scale[0] = le32s(d + off + 0x08);
	t->scale[1] = le32s(d + off + 0x0c);
	t->scale[2] = le32s(d + off + 0x10);
	t->trans[0] = le32s(d + off + 0x14);
	t->trans[1] = le32s(d + off + 0x18);
	t->trans[2] = le32s(d + off + 0x1c);
	t->extra[0] = le32s(d + off + 0x20);
	t->extra[1] = le32s(d + off + 0x24);
}

/* Layout builder: lays out one type-1 node's data block exactly as the
 * engine's fcn.800296f4 does. */
static void build_layout(bust_mesh *const m, int const node)
{
	bust_geom_layout *const L = &m->layouts[node];
	u8 const *const d = m->data;
	u32 const s = m->nodes[node].state_off;

	L->vert_count = le32(d + s + 0x74);
	u32 a1 = s + 0xf0;
	L->vert_off = a1;
	a1 += L->vert_count << 3;

	u32 const varrec = le32(d + s + 0x7c) + le32(d + s + 0x80);
	for (u32 i = 0; i < varrec; i++) {
		u32 const cnt = le32(d + a1 + 4);
		a1 += (cnt << 3) + 8;
	}

	L->export_count = le32(d + s + 0x84);
	L->import_count = le32(d + s + 0x88);
	L->exports = bust_calloc(L->export_count ? L->export_count : 1, sizeof(u32));
	L->imports = bust_calloc(L->import_count ? L->import_count : 1, sizeof(u32));
	for (u32 i = 0; i < L->export_count; i++) {
		L->exports[i] = le32(d + a1 + 4 * i);
	}
	a1 += L->export_count << 2;
	for (u32 i = 0; i < L->import_count; i++) {
		L->imports[i] = le32(d + a1 + 4 * i);
	}
	a1 += L->import_count << 2;

	for (int i = 0; i < 24; i++) {
		s16 n = le16s(d + s + slot_count_off[i]);
		L->slot_off[i] = a1;
		L->slot_count[i] = n;
		a1 += (u32)n * slot_stride[i];
	}
}

/* Global gouraud shade table: concatenating the per-node normal records in
 * walk order yields the table the per-corner `col` u16 indexes. */
static void build_shade_table(bust_mesh *const m)
{
	int cap = 4096;
	m->shade = bust_calloc((size_t)cap, sizeof(*m->shade));
	m->shade_count = 0;
	for (int n = 0; n < m->node_count; n++) {
		if (m->nodes[n].type != 1) {
			continue;
		}
		u8 const *const d = m->data;
		u32 const s = m->nodes[n].state_off;
		u32 a1 = s + 0xf0 + (le32(d + s + 0x74) << 3);
		u32 const plain = le32(d + s + 0x7c), varrec = plain + le32(d + s + 0x80);
		for (u32 i = 0; i < varrec; i++) {
			u32 colour = le32(d + a1);
			/* the light pass 0x8002e618: the first run (+0x7c records) is NCDT / NCDS; the second (+0x80) is MVMVA (the
			 * light matrix), SQR repeated by the record's top byte, then CDP with the colour's low 24 bits: a highlight
			 * that narrows with each square (KAPO's chrome, ROBO's metal) */
			u8 const sqr = i >= plain ? (u8)(colour >> 24) : 0;
			if (i >= plain) {
				colour &= 0xffffff;
			}
			u32 const cnt = le32(d + a1 + 4);
			for (u32 k = 0; k < cnt; k++) {
				if (m->shade_count >= cap) {
					cap *= 2;
					m->shade = bust_realloc(m->shade, (size_t)cap * sizeof(*m->shade));
				}
				u32 const o = a1 + 8 + 8 * k;
				m->shade[m->shade_count].nx = le16s(d + o);
				m->shade[m->shade_count].ny = le16s(d + o + 2);
				m->shade[m->shade_count].nz = le16s(d + o + 4);
				m->shade[m->shade_count].colour = colour;
				m->shade[m->shade_count].sqr = sqr;
				m->shade[m->shade_count].node = (s16)n;
				m->shade_count++;
			}
			a1 += (cnt << 3) + 8;
		}
	}
}

static mat4 build_local(bust_trs const *const t, bool const root)
{
	mat4 const R = mat_rotate_ps1(t->euler[0], t->euler[1], t->euler[2]);
	f32 const sx = (f32)t->scale[0] / 4096.0f;
	f32 const sy = (f32)t->scale[1] / 4096.0f;
	f32 const sz = (f32)t->scale[2] / 4096.0f;
	mat4 const S = mat_scale(sx, sy, sz);
	/* World translation packing: (trans[1], trans[2], extra[0]). */
	f32 tx, ty, tz;
	if (root) {
		tx = (f32)t->trans[1] * BUST_S5_SCALE;
		ty = (f32)t->trans[2] * BUST_S5_SCALE;
		tz = (f32)t->extra[0] * BUST_S5_SCALE;
	} else {
		tx = (f32)t->trans[1];
		ty = (f32)t->trans[2];
		tz = (f32)t->extra[0];
	}
	mat4 const T = mat_translate(tx, ty, tz);
	return mat_mul(T, mat_mul(R, S));
}

/* The loader's root placement: identity rotation, translation remapped and scaled by 0.375, with the root's own local
 * rotation/scale composed on top, that scale times `root_scale` (BUST_S5_SCALE: the battle RAM's root matrices have
 * R = diag(1536) for a disc root whose own scale is 4096; extract_char_mesh.root_s5 leaves the rotation unscaled). */
static mat4 build_root_s5(bust_trs const *const t, f32 const root_scale)
{
	mat4 const R = mat_rotate_ps1(t->euler[0], t->euler[1], t->euler[2]);
	f32 const sx = (f32)t->scale[0] / 4096.0f * root_scale;
	f32 const sy = (f32)t->scale[1] / 4096.0f * root_scale;
	f32 const sz = (f32)t->scale[2] / 4096.0f * root_scale;
	mat4 const s5 = mat_translate((f32)t->trans[1] * BUST_S5_SCALE,
		(f32)t->trans[2] * BUST_S5_SCALE,
		(f32)t->extra[0] * BUST_S5_SCALE);
	return mat_mul(s5, mat_mul(R, mat_scale(sx, sy, sz)));
}

/* extract_char_mesh.world_matrices: in walk order, a root takes the loader's placement and any other node its
 * parent's world times its local (its local alone when the parent has none). It runs in walk order, not node
 * index order, which would read a parent's world before it is built whenever a parent's index is the larger. */
static void compute_world(bust_mesh *const m)
{
	bool done[BUST_MAX_NODES];
	memset(done, 0, sizeof done);
	for (int w = 0; w < m->walk_count; w++) {
		int const n = m->walk[w];
		bust_node *const nd = &m->nodes[n];
		if (nd->parent < 0 || nd->parent >= m->node_count) {
			nd->world = build_root_s5(&nd->trs, m->root_scale);
		} else if (done[nd->parent]) {
			nd->world = mat_mul(m->nodes[nd->parent].world, build_local(&nd->trs, false));
		} else {
			nd->world = build_local(&nd->trs, false);
		}
		done[n] = true;
	}
	/* fcn.8002dd20 in integers: local = RotMatrix(euler) with T = the TRS translation x the parent's accumulated scale
	 * >> 12; comp = CompMatrix(parent's comp, local), the children's parent; the drawn matrix is comp after ScaleMatrix
	 * by the accumulated scale (parent's x the node's >> 12). A root's parent is the loader's seed: identity, T = the
	 * root's translation x 1536 / 4096 (towards zero: the RAM's negative roots), scale (1536 for root_scale 0.375) on each axis. */
	bust_gte_matrix *const comp = m->gcomp;
	s32 (*const acc)[3] = m->gacc;
	memset(done, 0, sizeof done);
	s32 const seed = (s32)lrintf(m->root_scale * 4096.0f);
	for (int w = 0; w < m->walk_count; w++) {
		int n = m->walk[w];
		bust_trs const *const t = &m->nodes[n].trs;
		int const par = m->nodes[n].parent;
		bool const root = par < 0 || par >= m->node_count || !done[par];
		bust_gte_matrix parent;
		s32 ps[3];
		memset(&parent, 0, sizeof parent);
		if (root) {
			parent.r[0][0] = parent.r[1][1] = parent.r[2][2] = 4096;
			if (par < 0 || par >= m->node_count) {
				parent.t[0] = (s32)((s64)t->trans[1] * 1536 / 4096);
				parent.t[1] = (s32)((s64)t->trans[2] * 1536 / 4096);
				parent.t[2] = (s32)((s64)t->extra[0] * 1536 / 4096);
				ps[0] = ps[1] = ps[2] = seed;
			} else {
				ps[0] = ps[1] = ps[2] = 4096;
			}
		} else {
			parent = comp[par];
			for (int k = 0; k < 3; k++) {
				ps[k] = acc[par][k];
			}
		}
		bust_gte_matrix local;
		s16 const eul[3] = { t->euler[0], t->euler[1], t->euler[2] };
		bust_rot_matrix_gte(eul, local.r);
		if (par < 0 || par >= m->node_count) {
			local.t[0] = local.t[1] = local.t[2] = 0;   /* the seed took it */
		} else {
			local.t[0] = (s32)(((s64)t->trans[1] * ps[0]) >> 12);
			local.t[1] = (s32)(((s64)t->trans[2] * ps[1]) >> 12);
			local.t[2] = (s32)(((s64)t->extra[0] * ps[2]) >> 12);
		}
		bust_gte_comp(&parent, &local, &comp[n]);
		for (int k = 0; k < 3; k++) {
			acc[n][k] = (s32)(((s64)ps[k] * t->scale[k]) >> 12);
		}
		m->gworld[n] = comp[n];
		bust_gte_scale(&m->gworld[n], acc[n]);
		done[n] = true;
	}
}

void bust_mesh_gte_child(bust_mesh const *const m, int const node, bust_gte_matrix const *const pcomp, s32 const pacc[3], s16 const (*rot)[3],
	bust_gte_matrix *const comp, s32 acc[3], bust_gte_matrix *const world)
{
	bust_trs const *const t = &m->nodes[node].trs;
	bust_gte_matrix local;
	if (rot) {
		memcpy(local.r, rot, sizeof local.r);
	} else {
		s16 const eul[3] = { t->euler[0], t->euler[1], t->euler[2] };
		bust_rot_matrix_gte(eul, local.r);
	}
	local.t[0] = (s32)(((s64)t->trans[1] * pacc[0]) >> 12);
	local.t[1] = (s32)(((s64)t->trans[2] * pacc[1]) >> 12);
	local.t[2] = (s32)(((s64)t->extra[0] * pacc[2]) >> 12);
	bust_gte_comp(pcomp, &local, comp);
	for (int k = 0; k < 3; k++) {
		acc[k] = (s32)(((s64)pacc[k] * t->scale[k]) >> 12);
	}
	*world = *comp;
	bust_gte_scale(world, acc);
}

/* The seam tables in walk order (fcn.8002d66c; extract_char_mesh.main's glob_slot / seam): each drawn node first
 * EXPORTS some of its vertices into a context-global array ({dst_global:16, src_local:16}), then IMPORTS from it into
 * its own slots >= the vertex count ({dst_local:16, src_global:16}); an import takes whatever was last exported to
 * that global slot (imports are not written into the global array by their local slot: they would overwrite one
 * another and the exports). */
static void build_seam(bust_mesh *const m)
{
	/* the global slots the model names: one past the highest (16 bits each, 65,536 at the most) */
	u32 globs = 1;
	for (int n = 0; n < m->node_count; n++) {
		bust_geom_layout const *const L = &m->layouts[n];
		for (u32 i = 0; m->nodes[n].type == 1 && i < L->export_count; i++) {
			globs = (L->exports[i] >> 16) >= globs ? (L->exports[i] >> 16) + 1 : globs;
		}
		for (u32 i = 0; m->nodes[n].type == 1 && i < L->import_count; i++) {
			globs = (L->imports[i] & 0xffff) >= globs ? (L->imports[i] & 0xffff) + 1 : globs;
		}
	}
	bust_seam_ref *const glob = bust_calloc(globs, sizeof(*glob));
	m->seam = bust_calloc((size_t)m->node_count * BUST_SEAM_LOCALS, sizeof(*m->seam));
	if (!glob || !m->seam) {
		bust_free(glob); return;
	}
	for (u32 i = 0; i < globs; i++) {
		glob[i].node = -1;
	}
	for (int i = 0; i < m->node_count * BUST_SEAM_LOCALS; i++) {
		m->seam[i].node = -1;
	}
	for (int w = 0; w < m->walk_count; w++) {
		int n = m->walk[w];
		if (m->nodes[n].type != 1) {
			continue;
		}
		bust_geom_layout const *const L = &m->layouts[n];
		for (u32 i = 0; i < L->export_count; i++) {
			u32 const e = L->exports[i];
			glob[e >> 16].node = n;
			glob[e >> 16].local = (s32)(e & 0xffff);
		}
		for (u32 i = 0; i < L->import_count; i++) {
			u32 const e = L->imports[i];
			if ((e >> 16) < BUST_SEAM_LOCALS) {
				m->seam[n * BUST_SEAM_LOCALS + (int)(e >> 16)] = glob[e & 0xffff];
			}
		}
	}
	bust_free(glob);
}

bool bust_mesh_resolve(bust_mesh const *const m, int const node, int i, int *const vnode, int *const vlocal)
{
	if (node < 0 || node >= m->node_count || i < 0) {
		return false;
	}
	if ((u32)i < m->layouts[node].vert_count) {
		*vnode = node; *vlocal = i; return true;
	}
	if (!m->seam || i >= BUST_SEAM_LOCALS) {
		return false;
	}
	bust_seam_ref const *const s = &m->seam[node * BUST_SEAM_LOCALS + i];
	/* the extractor's vertex map holds own vertices only: an import of a vertex past its exporter's count names nothing */
	if (s->node < 0 || s->local < 0 || (u32)s->local >= m->layouts[s->node].vert_count) {
		return false;
	}
	*vnode = s->node;
	*vlocal = s->local;
	return true;
}

bool bust_mesh_load(bust_mesh *const m, u8 const *const data, size_t const size)
{
	return bust_mesh_load_scaled(m, data, size, BUST_S5_SCALE);
}

u32 bust_mesh_generation = 1;

bool bust_mesh_nodes_make(bust_mesh *const m, int const n)
{
	size_t const count = (size_t)n;
	size_t const size[] = { sizeof *m->nodes, sizeof *m->layouts, sizeof *m->walk, sizeof *m->gworld, sizeof *m->gcomp, sizeof *m->gacc,
		sizeof *m->native_point_first, sizeof *m->native_point_count };
	enum { ARRAYS = sizeof size / sizeof size[0], ALIGN = 16 };
	size_t at[ARRAYS], total = 0;
	for (int i = 0; i < ARRAYS; i++) {
		at[i] = total;
		total += (size[i] * count + ALIGN - 1) & ~(size_t)(ALIGN - 1);
	}
	u8 *const b = bust_calloc(1, total);
	if (!b) {
		return false;
	}
	m->nodes = (bust_node *)(void *)(b + at[0]);
	m->layouts = (bust_geom_layout *)(void *)(b + at[1]);
	m->walk = (int *)(void *)(b + at[2]);
	m->gworld = (bust_gte_matrix *)(void *)(b + at[3]);
	m->gcomp = (bust_gte_matrix *)(void *)(b + at[4]);
	m->gacc = (s32 (*)[3])(void *)(b + at[5]);
	m->native_point_first = (int *)(void *)(b + at[6]);
	m->native_point_count = (int *)(void *)(b + at[7]);
	m->node_count = n;
	return true;
}

static bool mesh_read(bust_mesh *const m, u8 const *const data, size_t const size, f32 const root_scale);

bool bust_mesh_load_scaled(bust_mesh *const m, u8 const *const data, size_t const size, f32 const root_scale)
{
	memset(m, 0, sizeof(*m));
	bust_mesh_generation++;
	if (!mesh_read(m, data, size, root_scale)) {
		bust_mesh_free(m); return false;
	}
	return true;
}

static bool mesh_read(bust_mesh *const m, u8 const *const data, size_t const size, f32 const root_scale)
{
	m->root_scale = root_scale;
	if (size < 4) {
		return false;
	}
	m->data = data;
	m->size = size;
	s32 const nodes = le32s(data);
	if (nodes <= 0 || nodes > BUST_MAX_NODES || (size_t)4 + (size_t)nodes * 16 > size || !bust_mesh_nodes_make(m, nodes)) {
		return false;
	}

	for (int i = 0; i < m->node_count; i++) {
		u8 const *const r = data + 4 + i * 16;
		m->nodes[i].index = i;
		m->nodes[i].parent = le32s(r);
		m->nodes[i].sibling = le32s(r + 4);
		m->nodes[i].child = le32s(r + 8);
		m->nodes[i].root_link = le32s(r + 12);
	}

	/* The stream starts right after the directory. */
	u32 state = 4 + (u32)m->node_count * 16;

	/* Roots chain through root_link starting at node 0. */
	int roots[BUST_MAX_NODES];
	int nroots = 0;
	int cur = 0;
	while (cur >= 0 && cur < m->node_count && nroots < BUST_MAX_NODES) {
		roots[nroots++] = cur;
		cur = m->nodes[cur].root_link;
	}

	/* Iterative DFS with an explicit stack: process node, then sibling,
	 * then child (matching the engine's recursion order). */
	typedef struct { int node; } frame;
	frame stk[BUST_MAX_NODES * 4];
	int top = 0;
	for (int i = nroots - 1; i >= 0; i--) {
		stk[top++] = (frame){ roots[i] };
	}

	int visited = 0;
	while (top > 0) {
		frame const f = stk[--top];
		int const node = f.node;
		if (node < 0 || node >= m->node_count) {
			continue;
		}
		bust_node *const nd = &m->nodes[node];
		if (nd->state_off != 0) {
			continue;   /* already walked */
		}
		if (state + 4 > size) {
			return false;
		}

		u32 const type = le32(data + state);
		u32 geom_size;
		switch (type) {
		case 0: geom_size = 4; break;
		case 1: {
			/* layout size */
			u32 s = state;
			u32 a1 = s + 0xf0;
			a1 += le32(data + s + 0x74) << 3;
			u32 const varrec = le32(data + s + 0x7c) + le32(data + s + 0x80);
			for (u32 i = 0; i < varrec; i++) {
				u32 const cnt = le32(data + a1 + 4);
				a1 += (cnt << 3) + 8;
			}
			a1 += le32(data + s + 0x84) << 2;
			a1 += le32(data + s + 0x88) << 2;
			for (int i = 0; i < 24; i++) {
				a1 += (u32)le16s(data + s + slot_count_off[i]) * slot_stride[i];
			}
			geom_size = a1 - s;
			break;
		}
		case 2: geom_size = 8; nd->instance = node + (int)le32(data + state + 4); break;
		case 3: geom_size = 0x0c + (le32(data + state + 8) << 3); break;
		case 4:
			geom_size = 0x4c + ((le32(data + state + 0x10)
				+ (u32)le16s(data + state + 0x14)
				+ (u32)le16s(data + state + 0x16)) << 3);
			break;
		default:
			return false;
		}
		if (state + geom_size + 0x28 > size) {
			return false;
		}

		nd->type = (int)type;
		if (type != 2) {
			nd->instance = -1;
		}
		nd->state_off = state;
		nd->geom_size = geom_size;
		nd->matrix_off = state + geom_size;
		read_trs(data, nd->matrix_off, &nd->trs);
		if (type == 1) {
			build_layout(m, node);
			m->type1_count++;
		}
		state = nd->matrix_off + 0x28;
		m->walk[m->walk_count++] = node;
		visited++;

		/* push children in reverse: child first, then sibling */
		if (nd->child >= 0) {
			stk[top++] = (frame){ nd->child };
		}
		if (nd->sibling >= 0) {
			stk[top++] = (frame){ nd->sibling };
		}
	}
	if (visited != m->node_count) {
		/* Some nodes may be unreachable from the root chain; walk any
		 * remaining node as its own root so nothing is dropped. */
		for (int i = 0; i < m->node_count; i++) {
			if (m->nodes[i].state_off != 0) {
				continue;
			}
			/* treat as a fresh root */
		}
	}

	build_shade_table(m);
	compute_world(m);
	build_seam(m);
	return true;
}

void bust_mesh_link_node(bust_mesh *const m, int k, int *const last_root)
{
	bust_node const *const nd = &m->nodes[k];
	if (nd->parent < 0) {
		if (last_root) {
			if (*last_root >= 0) {
				m->nodes[*last_root].root_link = k;
			}
			*last_root = k;
		}
		return;
	}
	bust_node *const p = &m->nodes[nd->parent];
	if (p->child < 0) {
		p->child = k;
	} else {
		int c = p->child;
		while (m->nodes[c].sibling >= 0) {
			c = m->nodes[c].sibling;
		}
		m->nodes[c].sibling = k;
	}
}

void bust_mesh_free(bust_mesh *const m)
{
	if (!m) {
		return;
	}
	bust_mesh_generation++;
	for (int i = 0; m->nodes && i < m->node_count; i++) {
		bust_free(m->layouts[i].exports);
		bust_free(m->layouts[i].imports);
	}
	bust_free(m->nodes);
	bust_free(m->shade);
	bust_free(m->seam);
	bust_free(m->native_faces);
	bust_free(m->native_local);
	bust_free(m->native_points);
	bust_free(m->native_blend);
	bust_free(m->native_morph);
	memset(m, 0, sizeof *m);
}

bust_svector bust_mesh_vert(bust_mesh const *const m, int const node, int i)
{
	bust_svector v = { 0, 0, 0 };
	if (node < 0 || node >= m->node_count) {
		return v;
	}
	bust_geom_layout const *const L = &m->layouts[node];
	if (i < 0 || (u32)i >= L->vert_count) {
		return v;
	}
	u8 const *const p = m->data + L->vert_off + 8 * (u32)i;
	v.x = le16s(p);
	v.y = le16s(p + 2);
	v.z = le16s(p + 4);
	return v;
}

u32 bust_mesh_shade_colour(bust_mesh const *const m, int k)
{
	if (k < 0 || k >= m->shade_count) {
		return 0x7f7f7f;
	}
	return m->shade[k].colour;
}

void bust_mesh_shade_raw(bust_mesh const *const m, int k, s32 out[3])
{
	if (k < 0 || k >= m->shade_count) {
		out[0] = out[1] = 0; out[2] = 4096; return;
	}
	out[0] = m->shade[k].nx;
	out[1] = m->shade[k].ny;
	out[2] = m->shade[k].nz;
}

int bust_mesh_shade_node(bust_mesh const *const m, int k) { return k >= 0 && k < m->shade_count ? m->shade[k].node : -1; }

int bust_mesh_shade_sqr(bust_mesh const *const m, int k) { return k >= 0 && k < m->shade_count ? m->shade[k].sqr : 0; }

void bust_mesh_shade_normal(bust_mesh const *const m, int k, vec3 *const out)
{
	if (k < 0 || k >= m->shade_count) {
		*out = v3(0, 0, 1); return;
	}
	*out = v3_norm(v3((f32)m->shade[k].nx, (f32)m->shade[k].ny, (f32)m->shade[k].nz));
}

mat4 bust_mesh_world(bust_mesh const *const m, int const node)
{
	if (node < 0 || node >= m->node_count) {
		return mat_identity();
	}
	return m->nodes[node].world;
}

int bust_mesh_root_node(bust_mesh const *const m, int const slot)
{
	if (!m || m->node_count <= 0 || slot < 0) {
		return -1;
	}
	int n = 0;
	for (int k = 0; k < slot && n >= 0 && k <= m->node_count; k++) {
		n = m->nodes[n].root_link;
	}
	return n >= 0 && n < m->node_count ? n : -1;
}

int bust_mesh_points(bust_mesh const *const m, int const node, s16 *const out, int const max)
{
	if (node < 0 || node >= m->node_count || m->nodes[node].type != 3) {
		return 0;
	}
	if (m->native) {
		int n = m->native_point_count[node];
		for (int i = 0; i < n && i < max && out; i++) {
			bust_svector const *const p = &m->native_points[m->native_point_first[node] + i];
			out[4 * i] = p->x; out[4 * i + 1] = p->y; out[4 * i + 2] = p->z; out[4 * i + 3] = 0;
		}
		return n;
	}
	if (!m->data) {
		return 0;
	}
	u8 const *const d = m->data + m->nodes[node].state_off;
	int n = (int)rd32(d + 8);
	for (int i = 0; i < n && i < max && out; i++) {
		for (int k = 0; k < 4; k++) {
			out[4 * i + k] = (s16)rd16(d + 0x0c + 8 * i + 2 * k);
		}
	}
	return n;
}

mat4 bust_mesh_local(bust_mesh const *const m, int const node)
{
	if (node < 0 || node >= m->node_count) {
		return mat_identity();
	}
	if (m->native) {
		return m->native_local ? m->native_local[node] : mat_identity();
	}
	bust_node const *const nd = &m->nodes[node];
	if (nd->parent < 0 || nd->parent >= m->node_count) {
		return build_root_s5(&nd->trs, m->root_scale);
	}
	return build_local(&nd->trs, false);
}

/* Slot descriptors: (record stride, corners, index offset, uv offset, flag
 * offset, col2 offset, has_uv). Index = (off - 0x8c)/2. */
typedef struct {
	u32 stride;
	int corners;
	int idx_off;
	int uv_off;   /* -1 = none */
	int flag_off; /* -1 = none */
	int col2_off; /* -1 = none */
	bool literal_rgb;
	bool flat;    /* one u16 shade index at +4 for every corner (the flat F3 / F4 slots) */
	int mode_off; /* byte offset of a blend-mode byte (0 opaque, m >= 1 ABR m - 1), -1 = none */
} slot_desc;

static slot_desc const slot_desc_tbl[24] = {
	/* 0x8c */ { 8,  3, 1, -1, -1, -1, false, true, -1 },   /* flat lit F3: {pad, idx[3], u16 shade, pad} */
	/* 0x8e */ { 8,  4, 0, -1, -1, -1, false, true, -1 },   /* flat lit F4: {idx[4], u16 shade, pad} */
	/* 0x90 */ { 16, 3, 1, 0x08, 0x0e, -1, false, true, -1 },   /* flat lit FT3: {pad, idx[3], u16 shade, pad, uv[6], flag} */
	/* 0x92 */ { 16, 4, 0, 0x06, 0x0e, -1, false, true, -1 },   /* flat lit FT4: {idx[4], u16 shade, uv[8], flag} (uv reversal inferred) */
	/* 0x94 */ { 20, 3, 1, 0x0c, 0x12, -1, false, false, -1 },
	/* 0x96 */ { 24, 4, 0, 0x0c, 0x14, -1, false, false, -1 },
	/* 0x98 */ { 12, 3, 1, -1,  -1,  -1, false, false, -1 },
	/* 0x9a */ { 12, 4, 0, -1,  -1,  -1, false, false, -1 },
	/* 0x9c */ { 24, 3, 1, 0x10, 0x16, 0x0a, false, false, -1 },
	/* 0x9e */ { 32, 4, 0, 0x14, 0x1c, 0x0c, false, false, -1 },
	/* 0xa0 */ { 16, 3, 1, 0x08, 0x0e, -1, true,  false, -1 },
	/* 0xa2 */ { 20, 4, 0, 0x08, 0x10, -1, true,  false, -1 },
	/* 0xa4 */ { 20, 3, 1, 0x0c, 0x12, -1, false, false, -1 },
	/* 0xa6 */ { 24, 4, 0, 0x0c, 0x14, -1, false, false, -1 },
	/* 0xa8 */ { 16, 0, 0, -1, -1, -1, false, false, -1 },
	/* 0xaa */ { 20, 0, 0, -1, -1, -1, false, false, -1 },
	/* 0xac */ { 8,  3, 1, -1, -1, -1, true,  false, -1 },   /* flat F3, literal rgb: {pad, idx[3], r, g, b, pad} */
	/* 0xae */ { 8,  4, 0, -1, -1, -1, true,  false, -1 },   /* flat F4, literal rgb: {idx[4], r, g, b, pad} */
	/* 0xb0 */ { 8,  0, 0, -1, -1, -1, false, false, -1 },
	/* 0xb2 */ { 8,  0, 0, -1, -1, -1, false, false, -1 },
	/* 0xb4 */ { 12, 0, 0, -1, -1, -1, false, false, -1 },
	/* 0xb6 */ { 16, 4, 0, -1, -1, -1, false, false, 0xc },   /* gouraud G4, blend byte: {idx[4], col u16[4], mode, pad[3]} (GAS's pod glass; mode 1 = ABR 0) */
	/* 0xb8 */ { 8,  3, 1, -1, -1, -1, true,  false, 7 },   /* flat F3, literal rgb, blend byte: {pad, idx[3], r, g, b, mode} */
	/* 0xba */ { 8,  4, 0, -1, -1, -1, true,  false, 7 },   /* flat F4, literal rgb, blend byte: {idx[4], r, g, b, mode} */
};

/* Reads the record at `r` of slot descriptor `sd`, the quad attributes put onto the idx corners. */
static void read_face(bust_mesh const *const m, slot_desc const *const sd, u32 r, bust_quad_mode const mode, bust_face *const f)
{
	u8 const *const d = m->data;
	(void)mode;
	memset(f, 0, sizeof(*f));
	for (int k = 0; k < 4; k++) {
		f->idx[k] = (k < sd->corners) ? d[r + sd->idx_off + k] : 0;
	}
	for (int k = 0; k < sd->corners; k++) {
		f->col[k] = le16(d + r + 4 + (sd->flat ? 0 : 2 * k));
	}
	if (sd->uv_off >= 0) {
		f->has_uv = true;
		for (int k = 0; k < 4; k++) {
			f->uv[k * 2 + 0] = (k < sd->corners) ? d[r + sd->uv_off + 2 * k] : 0;
		}
		for (int k = 0; k < 4; k++) {
			f->uv[k * 2 + 1] = (k < sd->corners) ? d[r + sd->uv_off + 2 * k + 1] : 0;
		}
	}
	if (sd->col2_off >= 0) {
		f->has_col2 = true;
		for (int k = 0; k < 4; k++) {
			f->col2[k] = (k < sd->corners) ? le16(d + r + sd->col2_off + 2 * k) : 0;
		}
	}
	if (sd->literal_rgb) {
		f->literal_rgb = true;
		f->rgb[0] = d[r + 4];
		f->rgb[1] = d[r + 5];
		f->rgb[2] = d[r + 6];
	}
	if (sd->flag_off >= 0) {
		f->flag = le16(d + r + sd->flag_off);
	}
	if (sd->mode_off >= 0) {
		f->mode = d[r + sd->mode_off];
	}
	/* Quad slots store their per-corner attribute arrays in the reverse corner order of idx. */
	if (sd->corners == 4) {
		u16 c[4], c2[4];
		u8 uv[8];
		memcpy(c, f->col, sizeof(c));
		memcpy(c2, f->col2, sizeof(c2));
		memcpy(uv, f->uv, sizeof(uv));
		for (int k = 0; k < 4; k++) {
			int const src = 3 - k;
			f->col[k] = c[src];
			f->col2[k] = c2[src];
			if (f->has_uv) {
				f->uv[k * 2 + 0] = uv[src * 2 + 0];
				f->uv[k * 2 + 1] = uv[src * 2 + 1];
			}
		}
	}
}

int bust_mesh_slot_faces_mode(bust_mesh const *m, int const node, u32 const slot, bust_quad_mode const mode,
	bust_face *out, int max)
{
	if (node < 0 || node >= m->node_count) {
		return 0;
	}
	if (slot < 0x8c || slot > 0xba) {
		return 0;
	}
	int const si = (int)((slot - 0x8c) / 2);
	slot_desc const *const sd = &slot_desc_tbl[si];
	if (sd->corners == 0) {
		return 0;
	}
	bust_geom_layout const *const L = &m->layouts[node];
	int n = 0;
	for (s32 i = 0; i < L->slot_count[si] && n < max; i++) {
		read_face(m, sd, L->slot_off[si] + (u32)i * sd->stride, mode, &out[n++]);
	}
	return n;
}

/* The slots each extractor draws, in its order: extract_char_mesh.SLOTS (the textured GT3 / GT4, the composite pairs,
 * the gouraud G3 / G4) and extract_stage_mesh.STAGE_SLOTS (those plus the FT3 / FT4 and the 0xa4 / 0xa6 GT
 * variants), then the flat slots: F3 / F4 lit by one shade record (0x8c / 0x8e), with a literal rgb (0xac / 0xae),
 * textured (0x90 / 0x92), and literal rgb with a blend byte (0xb8 / 0xba). */
/* 0xa4 / 0xa6 (gouraud textured, no second colour table) carry KAPO's eyes and chest and ROBO's eyes */
/* 0xa0 / 0xa2 (flat textured, a literal colour): 51 of ROBO's head faces (the real pool: 42 FT3 and 9 FT4 beyond the other
 * slots') */
static u16 const char_slots[] = { 0x94, 0x96, 0x9c, 0x9e, 0x98, 0x9a, 0xa4, 0xa6, 0xa0, 0xa2, 0x8c, 0x8e, 0xac, 0xae, 0x90, 0x92, 0xb6, 0xb8, 0xba };
static u16 const stage_slots[] = { 0x94, 0x96, 0x98, 0x9a, 0x9c, 0x9e, 0xa0, 0xa2, 0xa4, 0xa6, 0x8c, 0x8e, 0xac, 0xae, 0x90, 0x92, 0xb8, 0xba };

static void material_max(bust_mesh_face const *const f, void *const user)
{
	int *top = user;
	if (f->textured && f->tim > *top) {
		*top = f->tim;
	}
}

int bust_mesh_char_materials(bust_mesh const *m)
{
	int top = 0;
	if (m && !m->native) {
		bust_mesh_faces(m, NULL, NULL, NULL, material_max, &top);
	}
	return top;
}

int bust_mesh_pose_count(bust_mesh const *const m) { return m->node_count + (m->native ? m->native_blend_count : 0); }

static mat4 blend_matrix(bust_mesh const *const m, mat4 const *const pose, int k)
{
	bust_blend_node const *const b = &m->native_blend[k];
	mat4 o;
	memset(&o, 0, sizeof o);
	for (int i = 0; i < b->count; i++) {
		mat4 const t = mat_mul(pose[b->joint[i]], b->bind[i]);
		for (int r = 0; r < 4; r++) {
			for (int c = 0; c < 4; c++) {
				o.m[r][c] += b->weight[i] * t.m[r][c];
			}
		}
	}
	return o;
}

void bust_mesh_blend_poses(bust_mesh const *const m, mat4 *const pose)
{
	for (int k = 0; m->native && k < m->native_blend_count; k++) {
		pose[m->node_count + k] = blend_matrix(m, pose, k);
	}
}

vec3 bust_mesh_corner_point(bust_mesh const *const m, mat4 const *const pose, int const vnode, vec3 const local)
{
	if (vnode < m->node_count) {
		return mat_transform_point(pose[vnode], local);
	}
	int k = vnode - m->node_count;
	if (!m->native || k >= m->native_blend_count) {
		return local;
	}
	return mat_transform_point(blend_matrix(m, pose, k), local);
}

/* The gouraud underlay of a paired slot: the face untextured, as part 1, handed to fn. */
static void emit_underlay(bust_mesh_face const *const f, bust_mesh_face_fn const fn, void *const user)
{
	bust_mesh_face u = *f;
	u.part = 1;
	u.textured = false;
	u.tim = -1;
	u.texture = 0;
	u.clut_row = 0;
	memset(u.u, 0, sizeof u.u);
	memset(u.v, 0, sizeof u.v);
	if (fn) {
		fn(&u, user);
	}
}

/* A native mesh's faces (bust_mesh_faces). */
static int native_faces(bust_mesh const *const m, mat4 const *const pose, bust_face_texmap const *const tm, bool const *const hide, bust_mesh_face_fn const fn,
	void *const user)
{
	int count = 0;
	for (int i = 0; i < m->native_face_count; i++) {
		bust_native_face const *const nf = &m->native_faces[i];
		if (nf->node < 0 || nf->node >= m->node_count || (hide && hide[nf->node]) || nf->shadow) {
			continue;
		}
		u32 const np = (u32)bust_mesh_pose_count(m);
		if ((u32)nf->vnode[0] >= np || (u32)nf->vnode[1] >= np || (u32)nf->vnode[2] >= np) {
			continue;
		}
		bust_mesh_face f;
		memset(&f, 0, sizeof f);
		f.node = nf->node;
		f.prim = i;
		f.nverts = 3;
		f.sort_k[0] = f.sort_k[1] = -1;   /* no packer: sorted on every corner */
		for (int k = 0; k < 4; k++) {
			f.vrec[k] = -1;
		}
		for (int k = 0; k < 3; k++) {
			f.vnode[k] = nf->vnode[k];
			f.vert[k] = nf->shade[k];
			f.local[k] = nf->local[k];
			f.pos[k] = pose ? bust_mesh_corner_point(m, pose, nf->vnode[k], nf->local[k]) : nf->local[k];
			f.u[k] = nf->u[k];
			f.v[k] = nf->v[k];
		}
		f.tim = -1;
		if (nf->tim >= 0 && tm && nf->tim < tm->tim_count && tm->tim_texture) {
			f.textured = true;
			f.tim = nf->tim;
			f.texture = tm->tim_texture[nf->tim];
		}
		f.abr = nf->abr;
		if (nf->shade[0] >= 0 && nf->shade[0] < m->shade_count) {
			f.colour = BUST_FACE_SHADE;
			for (int k = 0; k < 3; k++) {
				f.col[k] = (u16)nf->shade[k];
			}
		} else {
			f.colour = BUST_FACE_RGB;
		}
		memcpy(f.rgb, nf->rgb, 3);
		f.double_sided = nf->double_sided;
		f.backmost = nf->backmost;
		fn(&f, user);
		count++;
	}
	return count;
}

int bust_mesh_faces(bust_mesh const *const m, mat4 const *const pose, bust_face_texmap const *const tm, bool const *const hide,
	bust_mesh_face_fn const fn, void *const user)
{
	if (m->native) {
		return native_faces(m, pose, tm, hide, fn, user);
	}
	bool const stage = tm && tm->is_stage;
	u16 const *const slots = stage ? stage_slots : char_slots;
	int const nslots = stage ? (int)(sizeof stage_slots / sizeof stage_slots[0]) : (int)(sizeof char_slots / sizeof char_slots[0]);
	bust_quad_mode const mode = stage ? BUST_QUAD_STAGE : BUST_QUAD_CHAR;
	int count = 0;
	for (int w = 0; w < m->walk_count; w++) {
		int n = m->walk[w];
		/* a type-2 node draws its type-1 source's faces; the source's own vertices take the instance's matrix */
		int g = m->nodes[n].type == 2 ? m->nodes[n].instance : n;
		if (g < 0 || g >= m->node_count || m->nodes[g].type != 1 || (hide && hide[n])) {
			continue;
		}
		bust_geom_layout const *const L = &m->layouts[g];
		for (int s = 0; s < nslots; s++) {
			int const si = (slots[s] - 0x8c) / 2;
			slot_desc const *const sd = &slot_desc_tbl[si];
			for (s32 i = 0; i < L->slot_count[si]; i++) {
				bust_face rec;
				read_face(m, sd, L->slot_off[si] + (u32)i * sd->stride, mode, &rec);
				bust_mesh_face f;
				memset(&f, 0, sizeof f);
				f.node = n;
				f.slot = slots[s];
				f.prim = (int)i;
				f.nverts = sd->corners;
				{   /* the packer's bucket corners: index bytes 1 and 2 (a triangle) or 1 and 3 (a quad) of the record */
					int const a = 1 - sd->idx_off, b = (sd->corners == 4 ? 3 : 2) - sd->idx_off;
					bool const ok = a >= 0 && b >= 0 && a < sd->corners && b < sd->corners;
					f.sort_k[0] = (s8)(ok ? a : -1);
					f.sort_k[1] = (s8)(ok ? b : -1);
				}
				bool bad = false;
				for (int k = 0; k < sd->corners && !bad; k++) {
					int vn, vl;
					if (!bust_mesh_resolve(m, g, rec.idx[k], &vn, &vl)) {
						bad = true; break;
					}
					bust_svector const sv = bust_mesh_vert(m, vn, vl);
					f.vrec[k] = (s32)((m->layouts[vn].vert_off + 8u * (u32)vl) / 8u);
					if (vn == g) {
						vn = n;
					}
					f.vnode[k] = vn;
					f.local[k] = v3((f32)sv.x, (f32)sv.y, (f32)sv.z);
					f.pos[k] = pose ? mat_transform_point(pose[vn], f.local[k]) : f.local[k];
				}
				if (bad) {
					continue;
				}
				f.tim = -1;
				f.abr = -1;
				if (rec.mode) {
					f.abr = rec.mode - 1;
				}
				if (rec.literal_rgb) {
					f.colour = BUST_FACE_RGB;
					memcpy(f.rgb, rec.rgb, 3);
				} else {
					f.colour = BUST_FACE_SHADE;
					memcpy(f.col, rec.col, sizeof f.col);
				}
				if (rec.has_uv) {
					f.textured = true;
					for (int k = 0; k < sd->corners; k++) {
						f.u[k] = rec.uv[2 * k]; f.v[k] = rec.uv[2 * k + 1];
					}
					if (stage) {
						/* extract_stage_mesh: b0 & 0x1f = the TIM, b1 = its CLUT row, b0 >> 5 = the blend mode
						 * (0 opaque, m >= 1 ABR m - 1); a TIM past the list falls back to TIM 0 row 0. The UVs are
						 * the TIM's own: the original adds the TIM's place in its page (prim_template_build). */
						int tim = rec.flag & 0x1f;
						u32 row = (rec.flag >> 8) & 0xff;
						int const mb = (rec.flag >> 5) & 7;
						if (!tm || tim >= tm->tim_count) {
							tim = 0; row = 0;
						}
						f.tim = tim;
						f.clut_row = row;
						f.abr = mb ? mb - 1 : -1;
						f.texture = tm && tim < tm->tim_count && tm->tim_texture ? tm->tim_texture[tim] : 0;
						/* a composite slot (0x9c / 0x9e) is the same pair on a stage: the gouraud underlay (col), then the
						 * textured decal modulated by col2, whose transparent texels show the underlay (KERY's, HAM's and
						 * SYOW's backdrops drew the decal alone, the clear colour through its holes) */
						if (rec.has_col2) {
							bust_mesh_face u = f;
							u.part = 1;
							u.textured = false;
							u.tim = -1;
							u.texture = 0;
							u.clut_row = 0;
							u.abr = -1;
							if (fn) {
								fn(&u, user);
							}
							count++;
							memcpy(f.col, rec.col2, sizeof f.col);
						}
						/* 0xa4 / 0xa6 are the same pair on a stage as on a dancer: a G3 / G4 underlay lit from col, then the
						 * decal flat at 0x808080 (SYOW's dog's eyes: the real frame draws each eye triangle straight after
						 * a G3 on its corners, 17 pairs; the decals alone would let the
						 * sky show through their clear texels) */
						if (!rec.has_col2 && (slots[s] == 0xa4 || slots[s] == 0xa6)) {
							bust_mesh_face u = f;
							u.part = 1;
							u.textured = false;
							u.tim = -1;
							u.texture = 0;
							u.clut_row = 0;
							u.abr = -1;
							memset(u.u, 0, sizeof u.u);
							memset(u.v, 0, sizeof u.v);
							if (fn) {
								fn(&u, user);
							}
							count++;
							f.colour = BUST_FACE_RGB;
							f.rgb[0] = f.rgb[1] = f.rgb[2] = 0x80;
						}
					} else {
						/* the material = the flag's b0 & 0x1f, one of the dancer's own TIMs; the row = the flag's b1 & 0x1f */
						f.tim = rec.flag & 0x1f;
						f.clut_row = (u32)((rec.flag >> 8) & 0x1f);
						f.texture = !tm ? 0 : f.tim == 1 && tm->char_texture2 ? tm->char_texture2
							: f.tim == 2 && tm->char_texture3 ? tm->char_texture3 : tm->char_texture;
						if (!rec.has_col2 && (slots[s] == 0xa4 || slots[s] == 0xa6)) {
							/* 0xa4 / 0xa6 are a pair too (KAPO's eyes and chest, ROBO's eyes; the real pools: a G3 / G4
							 * packet, then an FT3 / FT4 at 0x808080): the gouraud underlay lit from col, then the
							 * decal flat at the texture's own brightness, its transparent texels showing the underlay
							 * (the engine drew the decal alone, lit: holes around the eyes and chest) */
							emit_underlay(&f, fn, user);
							count++;
							f.colour = BUST_FACE_RGB;
							f.rgb[0] = f.rgb[1] = f.rgb[2] = 0x80;
						}
						if (rec.has_col2) {
							/* a composite slot is a PAIR of polys: the gouraud skin underlay (col), then the
							 * textured decal over it, modulated by col2 (bake_atlas) */
							emit_underlay(&f, fn, user);
							count++;
							memcpy(f.col, rec.col2, sizeof f.col);
						}
					}
				}
				if (fn) {
					fn(&f, user);
				}
				count++;
			}
		}
	}
	return count;
}

int bust_mesh_slot_faces(bust_mesh const *const m, int const node, u32 const slot, bust_face *const out, int const max)
{
	return bust_mesh_slot_faces_mode(m, node, slot, BUST_QUAD_CHAR, out, max);
}

/* ── Animation ─────────────────────────────────────────────────────────────── */

/* Delta decode (fcn.80015d2c). */
static int decode_deltas(u8 const *src, int n, bool is_root, s16 *out)
{
	int i = 0, k = 0;
	while (i < n) {
		u8 const b = src[i++];
		s32 d;
		if (is_root) {
			if (b == 0x80) {
				if (i + 2 > n) {
					break;
				}
				d = (s32)((src[i] << 8) | src[i + 1]);
				i += 2;
				if (d >= 0x8000) {
					d -= 0x10000;
				}
			} else {
				d = (s8)b;
			}
		} else {
			if ((b & 0xf0) == 0xf0) {
				if (i + 1 > n) {
					break;
				}
				d = (s32)(((b << 8) | src[i]) & 0xfff);
				i += 1;
				if (d >= 0x800) {
					d -= 0x1000;
				}
			} else {
				d = (s32)b - 0x78;
			}
		}
		out[k++] = (s16)d;
	}
	return k;
}

/* Counts the deltas without materialising them. */
static int count_deltas(u8 const *src, int n, bool is_root)
{
	int i = 0, k = 0;
	while (i < n) {
		u8 const b = src[i++];
		if (is_root) {
			if (b == 0x80) {
				if (i + 2 > n) {
					break;
				}
				i += 2;
			}
		} else {
			if ((b & 0xf0) == 0xf0) {
				if (i + 1 > n) {
					break;
				}
				i += 1;
			}
		}
		k++;
	}
	return k;
}

/* A disc clip's curves from its records ({u16 len}{s16 seed}{deltas}, a channel each): the channels, and the block their values
 * point into. The records are sized first, so the curves are one block and the deltas go through one scratch. A record that
 * does not read ends the list: the channels past it stay empty. */
static bool curves_decode(u8 const *const data, size_t const size, int const nch, bust_channel **const channels, s32 **const block)
{
	bust_channel *const chs = bust_calloc((size_t)nch, sizeof *chs);
	size_t total = 0, rec = 0;
	int most = 0;
	for (int i = 0; i < nch && chs; i++) {
		if (rec + 4 > size) {
			break;
		}
		u16 const len = le16(data + rec);
		if (len < 4 || rec + len > size) {
			break;
		}
		int const ndel = count_deltas(data + rec + 4, (len - 4), i < 3);
		total += (size_t)ndel + 1;
		if (ndel > most) {
			most = ndel;
		}
		rec += len;
	}
	s16 *const deltas = bust_calloc(most ? (size_t)most : 1, sizeof(s16));
	s32 *const values = bust_calloc(total ? total : 1, sizeof(s32));
	if (!chs || !deltas || !values) {
		bust_free(deltas); bust_free(values); bust_free(chs); return false;
	}
	s32 *next = values;
	rec = 0;
	for (int i = 0; i < nch; i++) {
		if (rec + 4 > size) {
			break;
		}
		u16 const len = le16(data + rec);
		s16 const seed = le16s(data + rec + 2);
		if (len < 4 || rec + len > size) {
			break;
		}
		int const ndel = decode_deltas(data + rec + 4, (len - 4), i < 3, deltas);
		bust_channel *const ch = &chs[i];
		ch->seed = seed;
		ch->count = ndel + 1;
		ch->values = next;
		next += ch->count;
		s32 acc = seed;
		ch->values[0] = acc;
		for (int k = 0; k < ndel; k++) {
			acc += deltas[k];
			ch->values[k + 1] = acc;
		}
		rec += len;
	}
	bust_free(deltas);
	*channels = chs;
	*block = values;
	return true;
}

/* The disc clips' curves decoded for now: the clips being played, not a dancer's 84. The original walks a clip's deltas from
 * its packed records as it plays (0x80015c64 seek, 0x80015d2c walk) and holds no curve; here a clip's curves are made at its
 * first sample and the least recently sampled clip's go when another needs the place. A clip is known by its records' address
 * and its load's number, so the curves of an animation since freed match nothing. */
enum { CLIP_CURVES = 24 };
typedef struct {
	u8 const *packed;   /* NULL: free */
	u32 serial, used;
	bust_channel *channels;
	s32 *values;
} clip_curves;
static clip_curves g_curves[CLIP_CURVES];
static u32 g_curves_clock, g_curves_serial, g_curves_made;
static pthread_mutex_t g_curves_mu = PTHREAD_MUTEX_INITIALIZER;

static void curves_drop(clip_curves *const cc)
{
	bust_free(cc->channels);
	bust_free(cc->values);
	memset(cc, 0, sizeof *cc);
}

/* The clip's channels: its own (a glTF clip's, a held one's), or a disc clip's decoded ones, then with g_curves_mu held
 * (`*held`) until the caller has read them; NULL when they could not be made. */
static bust_channel const *clip_channels(bust_clip const *const c, bool *const held)
{
	*held = false;
	if (c->channels || !c->packed) {
		return c->channels;
	}
	pthread_mutex_lock(&g_curves_mu);
	*held = true;
	clip_curves *slot = &g_curves[0];
	for (int i = 0; i < CLIP_CURVES; i++) {
		clip_curves *const cc = &g_curves[i];
		if (cc->packed == c->packed && cc->serial == c->serial) {
			cc->used = ++g_curves_clock; return cc->channels;
		}
		if (slot->packed && (!cc->packed || cc->used < slot->used)) {
			slot = cc;
		}
	}
	curves_drop(slot);
	if (!curves_decode(c->packed, c->packed_size, c->nchannels, &slot->channels, &slot->values)) {
		return NULL;
	}
	slot->packed = c->packed;
	slot->serial = c->serial;
	slot->used = ++g_curves_clock;
	g_curves_made++;
	return slot->channels;
}

static void clip_channels_done(bool const held)
{
	if (held) {
		pthread_mutex_unlock(&g_curves_mu);
	}
}

u32 bust_anim_curves_made(void)
{
	pthread_mutex_lock(&g_curves_mu);
	u32 const n = g_curves_made;
	pthread_mutex_unlock(&g_curves_mu);
	return n;
}

bool bust_clip_hold(bust_clip *const c)
{
	if (c->channels || !c->packed) {
		return c->channels != NULL;
	}
	return curves_decode(c->packed, c->packed_size, c->nchannels, &c->channels, &c->values_block);
}

/* The clip block at or after `*off`: its offset, `*off` moved past it; -1 at the list's end. */
static s64 clip_block_next(u8 const *const data, size_t const size, size_t *const off)
{
	while (*off + 8 <= size) {
		u32 const bs = le32(data + *off);
		if (bs == 0) {
			*off += 0x10;
			*off = (*off + 3) & ~(size_t)3;
			if (*off + 8 > size || le32(data + *off) == 0) {
				return -1;
			}
			continue;
		}
		if (*off + bs > size) {
			return -1;
		}
		s64 const base = (s64)*off;
		*off += (size_t)bs + 4;
		return base;
	}
	return -1;
}

/* The offset of the clip header of the block at `base` (phase, sync points, then the event records up to type 0); 0 when
 * the block has none within the data. */
static u32 clip_header(u8 const *const data, size_t const size, u32 const base)
{
	u32 const hp = base + 4 + le32(data + base + 4);
	if (hp + 4 > size) {
		return 0;
	}
	u32 const hdr = hp + le32(data + hp);
	return hdr + 4 <= size ? hdr : 0;
}

/* The event records of a clip header, at most BUST_MAX_CLIP_EVENTS, into `out` (NULL: counted alone). */
static int clip_events_read(u8 const *const data, size_t const size, u32 const hdr, bust_clip_event *const out)
{
	int n = 0;
	u32 const ev = hdr + 4 + 2 * (u32)le16(data + hdr + 2);
	while (n < BUST_MAX_CLIP_EVENTS) {
		u32 const at = ev + 6 * (u32)n;
		if (at + 6 > size || le16(data + at) == 0) {
			break;
		}
		if (out) {
			out[n] = (bust_clip_event){ le16(data + at), le16(data + at + 2), le16(data + at + 4) };
		}
		n++;
	}
	return n;
}

bool bust_anim_load(bust_anim *const a, u8 const *const data, size_t const size)
{
	memset(a, 0, sizeof(*a));
	a->data = data;
	a->size = size;
	pthread_mutex_lock(&g_curves_mu);
	u32 const serial = ++g_curves_serial;
	pthread_mutex_unlock(&g_curves_mu);
	int clips = 0, events = 0;
	size_t off = 0;
	for (s64 b = clip_block_next(data, size, &off); b >= 0 && clips < BUST_MAX_CLIPS; b = clip_block_next(data, size, &off)) {
		u32 const hdr = clip_header(data, size, (u32)b);
		events += hdr ? clip_events_read(data, size, hdr, NULL) : 0;
		clips++;
	}
	if (!clips) {
		return false;
	}
	a->clips = bust_calloc((size_t)clips, sizeof *a->clips);
	a->events = bust_calloc((size_t)events + 1, sizeof *a->events);
	if (!a->clips || !a->events) {
		bust_anim_free(a); return false;
	}
	bust_clip_event *next_event = a->events;
	off = 0;
	while (a->clip_count < clips) {
		bust_clip *const c = &a->clips[a->clip_count++];
		u32 const base = (u32)clip_block_next(data, size, &off);
		u32 const hdrlen = le32(data + base + 4);
		c->keyframes = le16(data + base + 8);
		c->rate = data[base + 0x0a];
		if (c->rate == 0) {
			c->rate = 1;
		}
		c->ngroups = data[base + 0x0b];
		if (c->ngroups > BUST_MAX_GROUPS) {
			c->ngroups = BUST_MAX_GROUPS;
		}
		c->node_ids = data + base + 0x0c;

		u32 rec = base + 4 + hdrlen + 4;
		u32 const hdr = clip_header(data, size, base);
		c->events = next_event;
		if (hdr) {
			u32 const nsync = le16(data + hdr + 2);
			c->hold = data[hdr + 5] != 0;   /* hold_at_end: the clip clamps at its last frame instead of wrapping */
			c->phase = le16(data + hdr);
			c->no_wrap = data[hdr + 4] != 0;
			c->nsync = (u16)(nsync > BUST_MAX_SYNC ? BUST_MAX_SYNC : nsync);
			for (u32 i = 0; i + 1 < c->nsync; i++) {
				c->sync[i] = le16(data + hdr + 6 + 2 * i);
			}
			c->nevents = (u8)clip_events_read(data, size, hdr, next_event);
			next_event += c->nevents;
		}
		c->nchannels = 3 + c->ngroups * 3;
		c->packed = rec <= size ? data + rec : NULL;
		c->packed_size = rec <= size ? (u32)(size - rec) : 0;
		c->serial = serial;
	}
	return a->clip_count > 0;
}

void bust_anim_free(bust_anim *const a)
{
	if (!a) {
		return;
	}
	pthread_mutex_lock(&g_curves_mu);
	for (int i = 0; i < CLIP_CURVES && a->clip_count; i++) {
		if (g_curves[i].packed && a->clips[0].packed && g_curves[i].serial == a->clips[0].serial) {
			curves_drop(&g_curves[i]);
		}
	}
	pthread_mutex_unlock(&g_curves_mu);
	for (int c = 0; c < a->clip_count; c++) {
		for (int i = 0; a->clips[c].channels && !a->clips[c].values_block && i < a->clips[c].nchannels; i++) {
			bust_free(a->clips[c].channels[i].values);
		}
		bust_free(a->clips[c].values_block);
		bust_free(a->clips[c].channels);
		for (int i = 0; a->clips[c].trs_channels && i < 6 * a->clips[c].ngroups; i++) {
			bust_free(a->clips[c].trs_channels[i].values);
		}
		bust_free(a->clips[c].trs_channels);
		for (int i = 0; a->clips[c].morph_channels && i < a->clips[c].nmorph; i++) {
			bust_free(a->clips[c].morph_channels[i].values);
		}
		bust_free(a->clips[c].morph_channels);
	}
	bust_free(a->clips);
	bust_free(a->events);
	memset(a, 0, sizeof(*a));
}

void bust_anim_root(bust_clip const *const c, int const k, s32 out[3])
{
	bool held;
	bust_channel const *const chs = clip_channels(c, &held);
	for (int i = 0; i < 3; i++) {
		if (i >= c->nchannels || !chs) {
			out[i] = 0; continue;
		}
		bust_channel const *const ch = &chs[i];
		int const idx = k < ch->count ? k : ch->count - 1;
		out[i] = idx >= 0 ? ch->values[idx] : 0;
	}
	clip_channels_done(held);
}

/* An angle to 16 bits without the implementation-defined narrowing: the same
 * angle mod 65536 (a multiple of the 4096 turn). */
bool bust_clip_wrapped(bust_clip const *const c, u32 const prev, u32 const cur)
{
	if (!c || c->no_wrap || !c->keyframes) {
		return false;
	}
	return (cur + c->phase) % c->keyframes < (prev + c->phase) % c->keyframes;
}

static s16 wrap16(s32 v)
{
	v &= 0xffff;
	return (s16)(v >= 0x8000 ? v - 0x10000 : v);
}

/* Group `gid`'s triple of the channels at key k. */
static void group_euler(bust_clip const *const c, bust_channel const *const chs, int const gid, int const k, s16 out[3])
{
	for (int i = 0; i < 3; i++) {
		int const ch = 3 + gid * 3 + i;
		if (ch >= c->nchannels || !chs) {
			out[i] = 0; continue;
		}
		bust_channel const *const ch2 = &chs[ch];
		int const idx = k < ch2->count ? k : ch2->count - 1;
		out[i] = idx >= 0 ? wrap16(ch2->values[idx]) : 0;
	}
}

void bust_anim_group_euler(bust_clip const *const c, int const gid, int const k, s16 out[3])
{
	bool held;
	bust_channel const *const chs = clip_channels(c, &held);
	group_euler(c, chs, gid, k, out);
	clip_channels_done(held);
}

bool bust_anim_node_trs(bust_clip const *const c, int const gid, int k, s32 t[3], s32 s[3])
{
	if (!c->trs_channels) {
		return false;
	}
	for (int g = 0; g < c->ngroups; g++) {
		if (c->node_ids[g] != gid) {
			continue;
		}
		for (int i = 0; i < 6; i++) {
			bust_channel const *const ch = &c->trs_channels[6 * g + i];
			int const idx = k < ch->count ? k : ch->count - 1;
			s32 const v = idx >= 0 && ch->values ? ch->values[idx] : (i < 3 ? 0 : 4096);
			if (i < 3) {
				t[i] = v;
			} else {
				s[i - 3] = v;
			}
		}
		return true;
	}
	return false;
}

bool bust_anim_node_eulers(bust_clip const *const c, int const gid, int const k0, int const k1, s16 out0[3], s16 out1[3])
{
	for (int g = 0; g < c->ngroups; g++) {
		if (c->node_ids[g] != gid) {
			continue;
		}
		bool held;
		bust_channel const *const chs = clip_channels(c, &held);
		group_euler(c, chs, g, k0, out0);
		group_euler(c, chs, g, k1, out1);
		clip_channels_done(held);
		return true;
	}
	return false;
}

bool bust_anim_node_euler(bust_clip const *c, int const gid, int k, s16 out[3])
{
	s16 again[3];
	return bust_anim_node_eulers(c, gid, k, k, out, again);
}

/* ── Character node-group maps ─────────────────────────────────────────────── */


int bust_char_hidden_nodes(bust_mesh const *const m, char const *const code, bool *const hide)
{
	(void)code;
	if (!m || !hide) {
		return 0;
	}
	for (int n = 0; n < m->node_count; n++) {
		hide[n] = false;
	}
	int const r = bust_mesh_root_node(m, 1);
	if (r <= 0) {
		return 0;
	}
	int count = 0;
	for (int n = 0; n < m->node_count; n++) {
		int k = n, guard = 0;
		for (; k >= 0 && k < m->node_count && k != r && guard < BUST_MAX_NODES; guard++) {
			k = m->nodes[k].parent;
		}
		if (k != r) {
			continue;
		}
		hide[n] = true;
		count++;
	}
	return count;
}

/* The scale is content (0x80055950 by dancer id, through the registry); 131 without it. */
int bust_char_scale(char const *const code)
{
	bust_char_def const *const d = bust_content_character(code);
	return d ? d->scale : 131;
}

/* The maps are content: the dancer overlays' init functions write them (computed by the content extractor,
 * extract/extract_dancer.c) and the registry holds them. */
s8 const *bust_char_node_map(char const *const code, int *const count_out)
{
	bust_char_def const *const d = bust_content_character(code);
	if (count_out) {
		*count_out = d && d->has_node_map ? 30 : 0;
	}
	return d && d->has_node_map ? d->node_map : NULL;
}

void bust_mesh_gte_hinge_x(bust_mesh const *const m, int const node, s32 const angle, bust_gte_matrix world[], bool set[])
{
	static bust_gte_matrix comp[BUST_MAX_NODES];
	static s32 acc[BUST_MAX_NODES][3];
	int const par = m->nodes[node].parent;
	if (par < 0 || par >= m->node_count) {
		return;
	}
	bust_trs const *const t = &m->nodes[node].trs;
	s16 const eul[3] = { t->euler[0], t->euler[1], t->euler[2] };
	s16 rot[3][3];
	bust_rot_matrix_gte(eul, rot);
	bust_rot_matrix_x_apply(angle, rot);
	int stack[BUST_MAX_NODES], sp = 0;
	stack[sp++] = node;
	while (sp) {
		int const q = stack[--sp], qp = m->nodes[q].parent;
		if (q == node) {
			bust_mesh_gte_child(m, q, &m->gcomp[par], m->gacc[par], (s16 const (*)[3])rot, &comp[q], acc[q], &world[q]);
		} else {
			bust_mesh_gte_child(m, q, &comp[qp], acc[qp], NULL, &comp[q], acc[q], &world[q]);
		}
		set[q] = true;
		for (int c = m->nodes[q].child; c >= 0 && c < m->node_count && sp < BUST_MAX_NODES; c = m->nodes[c].sibling) {
			stack[sp++] = c;
		}
	}
}
