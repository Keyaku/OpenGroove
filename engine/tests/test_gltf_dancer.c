/* test_gltf_dancer.c — glTF dancers (model/dancer_gltf.h, .claude/docs/engine/CONTENT.md "glTF dancers").
 *
 * 1. A rig written here (no disc): three joints under a scaled, turned, moved armature node, a skinned mesh, and four
 *    animations (LINEAR, STEP, CUBICSPLINE samplers; slots by "clipNN", by label, and stand-ins). The posed engine body
 *    against the glTF skinning computed here from the file's own nodes (joint world x inverse bind x vertex x unit), at
 *    every stored keyframe.
 * 3. A round (with the disc): a textured .glb as a mod's dancer of its own (base "-") loaded by the round loader, its
 *    image kept through the round's reset, posed and drawn.
 * 2. The oracle: FRIE exported by tools/mesh/extract_char_anim.py --root-motion ($BUST_GLTF_DANCER, else
 *    <repo>/proprietary/re/gltf/FRIE.glb; skipped when absent) against the disc's FRIE (PLAYER2/P_FRIEA2.DFS, posed by the same
 *    path, bust_actor_apply_clip): every clip's header, and at four keyframes of every clip each joint's posed matrix and
 *    every body vertex.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/app/battle.h"
#include "../src/app/battle_setup.h"
#include "../src/app/paths.h"
#include "../src/app/scene.h"
#include "../src/format/assets.h"
#include "../src/format/formats.h"
#include "../src/game/roster.h"
#include "../src/model/dancer_gltf.h"
#include "../src/pack/png.h"
#include "../src/script/content.h"
#include "../src/script/mod_files.h"
#include "testutil.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)

static s8 identity_map[BUST_MAX_NODES];
static f32 sample_check(bust_gltf const *g, bust_actor *act, f32 unit, bool smooth, int anim, int clip, int *keys_out);

/* ── a small .glb writer ──────────────────────────────────────────────────── */

typedef struct {
	u8 bin[16384];
	size_t bin_n;
	char views[4096], accs[8192];
	int nviews, naccs;
} glb_build;

static void w32(u8 *const p, u32 const v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24); }

/* an accessor of `count` x `comps` values of component type `ct` (5126 floats from f, 5123 u16 / 5121 u8 from u) */
static int acc(glb_build *const b, int const ct, int const count, char const *const type, int const comps, f32 const *f, u32 const *const u)
{
	int const cs = ct == 5126 ? 4 : ct == 5123 ? 2 : 1;
	size_t off = b->bin_n, n = (size_t)count * (size_t)comps * (size_t)cs;
	for (int i = 0; i < count * comps; i++) {
		u8 *p = b->bin + b->bin_n + (size_t)i * (size_t)cs;
		if (ct == 5126) {
			memcpy(p, &f[i], 4);
		} else if (ct == 5123) {
			p[0] = (u8)u[i]; p[1] = (u8)(u[i] >> 8);
		} else {
			p[0] = (u8)u[i];
		}
	}
	b->bin_n = (b->bin_n + n + 3) & ~(size_t)3;
	size_t const vl = strlen(b->views), al = strlen(b->accs);
	snprintf(b->views + vl, sizeof b->views - vl, "%s{\"buffer\":0,\"byteOffset\":%zu,\"byteLength\":%zu}", b->nviews ? "," : "", off, n);
	snprintf(b->accs + al, sizeof b->accs - al, "%s{\"bufferView\":%d,\"componentType\":%d,\"count\":%d,\"type\":\"%s\"}", b->naccs ? "," : "",
		b->nviews, ct, count, type);
	b->nviews++;
	return b->naccs++;
}

static size_t finish(glb_build *const b, char const *const body, u8 *const out)
{
	static char json[32768];
	snprintf(json, sizeof json, "{\"asset\":{\"version\":\"2.0\"},%s,\"bufferViews\":[%s],\"accessors\":[%s],\"buffers\":[{\"byteLength\":%zu}]}",
		body, b->views, b->accs, b->bin_n);
	size_t jl = (strlen(json) + 3) & ~(size_t)3, n = 12;
	w32(out + n, (u32)jl); w32(out + n + 4, 0x4e4f534au); memset(out + n + 8, ' ', jl); memcpy(out + n + 8, json, strlen(json)); n += 8 + jl;
	w32(out + n, (u32)b->bin_n); w32(out + n + 4, 0x004e4942u); memcpy(out + n + 8, b->bin, b->bin_n); n += 8 + b->bin_n;
	w32(out, 0x46546c67u); w32(out + 4, 2); w32(out + 8, (u32)n);
	return n;
}

static mat4 col_major(f32 const m[16])
{
	mat4 o = mat_identity();
	for (int r = 0; r < 4; r++) {
		for (int c = 0; c < 4; c++) {
			o.m[r][c] = m[c * 4 + r];
		}
	}
	return o;
}

/* the reference: glTF node n's world at time t of animation an (its channels sampled; NULL the rest) */
static mat4 ref_world(bust_gltf const *g, bust_gltf_animation const *an, int n, f32 const t)
{
	if (n < 0) {
		return mat_identity();
	}
	bust_gltf_node const *const d = &g->node[n];
	f32 T[3] = { d->t[0], d->t[1], d->t[2] }, Q[4] = { d->r[0], d->r[1], d->r[2], d->r[3] }, S[3] = { d->s[0], d->s[1], d->s[2] }, m[16];
	bool animated = false;
	for (int c = 0; an && c < an->channel_count; c++) {
		if (an->channel[c].node != n || an->channel[c].path == BUST_GLTF_WEIGHTS) {
			continue;
		}
		bust_gltf_sample(&an->channel[c], t, an->channel[c].path == BUST_GLTF_TRANSLATION ? T : an->channel[c].path == BUST_GLTF_ROTATION ? Q : S);
		animated = true;
	}
	if (animated) {
		bust_gltf_trs_matrix(m, T, Q, S);
	} else {
		memcpy(m, d->matrix, sizeof m);   /* a node given by its matrix */
	}
	return mat_mul(ref_world(g, an, d->parent, t), col_major(m));
}

static void quat_axis(f32 q[4], int const axis, f32 const deg)
{
	f32 const h = deg * 3.14159265f / 360.0f;
	q[0] = q[1] = q[2] = 0; q[axis] = sinf(h); q[3] = cosf(h);
}

static void synthetic(void)
{
	printf("test: a rig written here\n");
	static glb_build b;
	memset(&b, 0, sizeof b);
	/* the rest: armature (s 0.01, turned 30 deg about y, at (0, 0, 0.5)); hips (0, 100, 0), spine (0, 50, 0) turned 10
	 * deg about x, head (0, 40, 0): worlds computed below as the inverse bind matrices */
	/* vertices: a triangle at each joint, in the scene's (bind) space, two joints each with weights picking the heavier */
	f32 pos[9 * 3];
	u32 joints[9 * 4];
	f32 weights[9 * 4];
	u32 idx[9];
	f32 const local_tri[3][3] = { { -20, 0, 0 }, { 20, 0, 0 }, { 0, 30, 5 } };
	/* the joints' bind worlds (as the file's rest) */
	char const *const body_nodes =
		"\"nodes\":[{\"name\":\"Armature\",\"children\":[1,4],\"translation\":[0,0,0.5],\"rotation\":[0,0.258819,0,0.9659258],\"scale\":[0.01,0.01,0.01]},"
		"{\"name\":\"hips\",\"children\":[2],\"translation\":[0,100,0]},"
		"{\"name\":\"spine\",\"children\":[3],\"translation\":[0,50,0],\"rotation\":[0.0871557,0,0,0.9961947]},"
		"{\"name\":\"head\",\"translation\":[0,40,0]},"
		"{\"name\":\"body\",\"mesh\":0,\"skin\":0}]";
	/* read the nodes alone first for the bind worlds */
	static u8 file[65536];
	bust_gltf g0;
	char err[160] = "";
	{
		static glb_build e;
		memset(&e, 0, sizeof e);
		f32 const z[3] = { 0, 0, 0 };
		acc(&e, 5126, 1, "VEC3", 3, z, NULL);
		char body[2048];
		snprintf(body, sizeof body, "\"scene\":0,\"scenes\":[{\"nodes\":[0]}],%s", body_nodes);
		/* no meshes / skins in this one: drop the mesh node's references */
		char *p = strstr(body, ",{\"name\":\"body\"");
		*p = 0;
		strcat(body, "]");
		char *q = strstr(body, "\"children\":[1,4]");
		memcpy(q, "\"children\":[1]  ", 16);
		size_t n = finish(&e, body, file);
		CHECK(bust_gltf_read(&g0, file, n, err, sizeof err), "the bare rig reads (%s)", err);
	}
	mat4 bind[3];
	for (int j = 0; j < 3; j++) {
		bind[j] = ref_world(&g0, NULL, j + 1, 0);
	}
	bust_gltf_free(&g0);
	f32 ibm[3][16];
	for (int j = 0; j < 3; j++) {
		mat4 const inv = mat_inverse_affine(bind[j]);
		for (int r = 0; r < 4; r++) {
			for (int c = 0; c < 4; c++) {
				ibm[j][c * 4 + r] = inv.m[r][c];
			}
		}
	}
	for (int j = 0; j < 3; j++) {
		for (int k = 0; k < 3; k++) {
			int v = 3 * j + k;
			vec3 w = mat_transform_point(bind[j], v3(local_tri[k][0], local_tri[k][1], local_tri[k][2]));
			pos[3 * v] = w.x; pos[3 * v + 1] = w.y; pos[3 * v + 2] = w.z;
			int const other = j == 2 ? 1 : j + 1;
			/* corner 2 of each triangle leans to the other joint (0.6), the rest to its own (0.7) */
			joints[4 * v] = k == 2 ? (u32)other : (u32)j; joints[4 * v + 1] = k == 2 ? (u32)j : (u32)other; joints[4 * v + 2] = joints[4 * v + 3] = 0;
			weights[4 * v] = k == 2 ? 0.6f : 0.7f; weights[4 * v + 1] = k == 2 ? 0.4f : 0.3f; weights[4 * v + 2] = weights[4 * v + 3] = 0;
			idx[v] = (u32)v;
		}
	}
	int const a_pos = acc(&b, 5126, 9, "VEC3", 3, pos, NULL);
	int const a_j = acc(&b, 5121, 9, "VEC4", 4, NULL, joints);
	int const a_w = acc(&b, 5126, 9, "VEC4", 4, weights, NULL);
	int const a_i = acc(&b, 5123, 9, "SCALAR", 1, NULL, idx);
	int const a_ibm = acc(&b, 5126, 3, "MAT4", 16, &ibm[0][0], NULL);
	/* a morph target: each triangle's third corner moved up and out (default weight 0.25, WAIT takes it 0 -> 1) */
	f32 tgt[9 * 3];
	memset(tgt, 0, sizeof tgt);
	for (int v = 2; v < 9; v += 3) {
		tgt[3 * v + 1] = 0.1f; tgt[3 * v + 2] = 0.02f;
	}
	int const a_tgt = acc(&b, 5126, 9, "VEC3", 3, tgt, NULL);
	/* animations: WAIT (LINEAR spine about z over 1 s, hips moved), clip63_hit (STEP head about y), E (CUBICSPLINE spine) */
	f32 t3[3] = { 0, 0.5f, 1.0f }, t2[2] = { 0, 1.0f }, q3[12], tr2[6] = { 0, 100, 0, 30, 110, -20 };
	quat_axis(q3, 2, 0); quat_axis(q3 + 4, 2, 60); quat_axis(q3 + 8, 2, -45);
	int const a_t3 = acc(&b, 5126, 3, "SCALAR", 1, t3, NULL), a_q3 = acc(&b, 5126, 3, "VEC4", 4, q3, NULL);
	int const a_t2 = acc(&b, 5126, 2, "SCALAR", 1, t2, NULL), a_tr2 = acc(&b, 5126, 2, "VEC3", 3, tr2, NULL);
	f32 qs[8];
	quat_axis(qs, 1, 20); quat_axis(qs + 4, 1, 120);
	int const a_qs = acc(&b, 5126, 2, "VEC4", 4, qs, NULL);
	f32 const trh[6] = { 0, 40, 0, 10, 60, 5 };   /* the head moved and stretched (a joint below the root) */
	int const a_trh = acc(&b, 5126, 2, "VEC3", 3, trh, NULL);
	f32 const sch[6] = { 1, 1, 1, 1.5f, 0.8f, 1 };
	int const a_sch = acc(&b, 5126, 2, "VEC3", 3, sch, NULL);
	f32 qc[2 * 3 * 4];   /* cubic: in-tangent, value, out-tangent per key (tangents zero) */
	memset(qc, 0, sizeof qc);
	quat_axis(qc + 4, 0, -30); quat_axis(qc + 16, 0, 50);
	int const a_qc = acc(&b, 5126, 6, "VEC4", 4, qc, NULL);
	f32 const mw2[2] = { 0, 1 };
	int const a_mw = acc(&b, 5126, 2, "SCALAR", 1, mw2, NULL);
	char body[8192];
	snprintf(body, sizeof body,
		"\"scene\":0,\"scenes\":[{\"nodes\":[0]}],%s,"
		"\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":%d,\"JOINTS_0\":%d,\"WEIGHTS_0\":%d},\"indices\":%d,\"material\":0,"
		"\"targets\":[{\"POSITION\":%d}]}],\"weights\":[0.25]}],"
		"\"materials\":[{\"pbrMetallicRoughness\":{\"baseColorFactor\":[1,0.5,0.25,1]}}],"
		"\"skins\":[{\"joints\":[1,2,3],\"inverseBindMatrices\":%d}],"
		"\"animations\":["
		"{\"name\":\"WAIT\",\"samplers\":[{\"input\":%d,\"output\":%d},{\"input\":%d,\"output\":%d},{\"input\":%d,\"output\":%d}],"
		"\"channels\":[{\"sampler\":0,\"target\":{\"node\":2,\"path\":\"rotation\"}},{\"sampler\":1,\"target\":{\"node\":1,\"path\":\"translation\"}},"
		"{\"sampler\":2,\"target\":{\"node\":4,\"path\":\"weights\"}}]},"
		"{\"name\":\"clip63_hit\",\"samplers\":[{\"input\":%d,\"output\":%d,\"interpolation\":\"STEP\"},{\"input\":%d,\"output\":%d},"
		"{\"input\":%d,\"output\":%d}],"
		"\"channels\":[{\"sampler\":0,\"target\":{\"node\":3,\"path\":\"rotation\"}},{\"sampler\":1,\"target\":{\"node\":3,\"path\":\"translation\"}},"
		"{\"sampler\":2,\"target\":{\"node\":3,\"path\":\"scale\"}}],"
		"\"extras\":{\"frames\":25,\"rate\":2,\"hold\":true,\"sync\":[12],\"events\":[[1,4,7]]}},"
		"{\"name\":\"e\",\"samplers\":[{\"input\":%d,\"output\":%d,\"interpolation\":\"CUBICSPLINE\"}],"
		"\"channels\":[{\"sampler\":0,\"target\":{\"node\":2,\"path\":\"rotation\"}}]},"
		"{\"name\":\"unused\",\"samplers\":[{\"input\":%d,\"output\":%d}],\"channels\":[{\"sampler\":0,\"target\":{\"node\":3,\"path\":\"rotation\"}}]}]",
		body_nodes, a_pos, a_j, a_w, a_i, a_tgt, a_ibm, a_t3, a_q3, a_t2, a_tr2, a_t2, a_mw, a_t2, a_qs, a_t2, a_trh, a_t2, a_sch, a_t2, a_qc, a_t2, a_qs);
	size_t n = finish(&b, body, file);
	bust_gltf g;
	CHECK(bust_gltf_read(&g, file, n, err, sizeof err), "the file reads (%s)", err);
	if (failures) {
		return;
	}
	CHECK(g.skin_count == 1 && g.skin[0].joint_count == 3 && g.animation_count == 4, "a skin of 3 joints, 4 animations");
	CHECK(g.animation[1].frames == 25 && g.animation[1].rate == 2 && g.animation[1].hold == 1 && g.animation[1].sync_count == 1
		&& g.animation[1].event_count == 1 && g.animation[1].event[0][2] == 7 && g.animation[0].frames == -1, "the extras");
	bust_dancer_gltf_opts o;
	memset(&o, 0, sizeof o);
	o.unit = 10000.0f;
	for (int s = 0; s < BUST_DANCER_CLIP_SLOTS; s++) {
		o.slot_anim[s] = -1;
	}
	int slots[BUST_DANCER_CLIP_SLOTS];
	memcpy(slots, o.slot_anim, sizeof slots);
	bust_dancer_gltf_slots(&g, slots);
	CHECK(slots[60] == 0 && slots[63] == 1 && slots[5] == 2 && slots[6] == 2 && slots[0] == 0 && slots[83] == 0,
		"the slots: WAIT 60, clip63 63, E 5, E_alt its move's, the rest the idle (%d %d %d %d %d %d)", slots[60], slots[63], slots[5], slots[6], slots[0], slots[83]);
	bust_scene s;
	bust_scene_init(&s);
	bust_actor *act = &s.actors[0];
	CHECK(bust_dancer_from_gltf(&act->mesh, &act->anim, &g, &o, err, sizeof err), "the dancer builds (%s)", err);
	if (failures) {
		bust_gltf_free(&g); return;
	}
	act->node_map = identity_map;
	act->node_map_count = act->mesh.node_count;
	bust_mesh const *const m = &act->mesh;
	CHECK(m->node_count == 3 && m->nodes[0].parent == -1 && m->nodes[1].parent == 0 && m->nodes[2].parent == 1, "three nodes in a chain");
	CHECK(m->native_face_count == 3 && m->shade_count == 9, "3 faces, 9 shade records (%d, %d)", m->native_face_count, m->shade_count);
	/* the heavier joint: triangle 0's corner 2 leans to joint 1 */
	/* glTF's counter-clockwise front read into the engine's order: corners 0, 2, 1 */
	CHECK(m->native_faces[0].vnode[0] == 0 && m->native_faces[0].vnode[1] == 1 && m->native_faces[0].vnode[2] == 0 && m->native_faces[2].vnode[1] == 1,
		"each corner on its heaviest joint, the winding turned");
	CHECK(m->shade[0].colour == (0x80u | 0x40u << 8 | 0x20u << 16), "the base colour x 0x80 (%06x)", m->shade[0].colour);
	CHECK(m->nodes[1].trs.trans[2] == 5000 && m->nodes[2].trs.trans[2] == 4000, "the lengths x unit x the armature's scale (%d, %d)",
		m->nodes[1].trs.trans[2], m->nodes[2].trs.trans[2]);
	bust_clip const *const c60 = &act->anim.clips[60], *const c63 = &act->anim.clips[63];
	CHECK(act->anim.clip_count == BUST_DANCER_CLIP_SLOTS, "84 clips");
	CHECK(c60->keyframes == 30 && c60->rate == 1 && c60->channels[0].count == 31 && c60->ngroups == 3, "WAIT: 30 frames, rate 1, 31 keys");
	CHECK(c63->keyframes == 25 && c63->rate == 2 && c63->hold && c63->nsync == 2 && c63->sync[0] == 12 && c63->nevents == 1
		&& c63->events[0].frame == 4 && c63->channels[0].count == 16, "clip 63's header from its extras");
	CHECK(c63->trs_channels && !c60->trs_channels, "the moving head's clip carries the joints' translation and scale, the others none");
	/* posed against the glTF skinning */
	static int const clips[3] = { 60, 63, 5 };
	static int const anims[3] = { 0, 1, 2 };
	f32 worst = 0;
	for (int ci = 0; ci < 3; ci++) {
		bust_clip const *c = &act->anim.clips[clips[ci]];
		for (int k = 0; k < c->channels[0].count; k++) {
			bust_actor_apply_clip(act, clips[ci], k);
			f32 const t = (f32)k * c->rate / 30.0f;
			for (int f = 0; f < m->native_face_count; f++) {
				for (int q = 0; q < 3; q++) {
					int const v = 3 * f + (q == 0 ? 0 : 3 - q), jn = m->native_faces[f].vnode[q];
					vec3 const e = mat_transform_point(act->pose[jn], m->native_faces[f].local[q]);
					mat4 const J = ref_world(&g, &g.animation[anims[ci]], jn + 1, t);
					vec3 r = v3_scale(mat_transform_point(mat_mul(J, col_major(ibm[jn])), v3(pos[3 * v], pos[3 * v + 1], pos[3 * v + 2])), o.unit);
					f32 const d = v3_len(v3_sub(e, r));
					if (d > worst) {
						worst = d;
					}
				}
			}
		}
	}
	printf("  worst vertex %.2f units of a body ~20000 tall\n", worst);
	/* the euler's 4096 steps (0.088 deg) and the root's 16-unit steps */
	CHECK(worst < 24.0f, "the posed body is the glTF skinning's (worst %.2f)", worst);
	bust_anim_free(&act->anim);
	bust_mesh_free(&act->mesh);

	/* smooth: each vertex the weighted sum of its joints (six distinct weight sets) */
	o.smooth = true;
	CHECK(bust_dancer_from_gltf(&act->mesh, &act->anim, &g, &o, err, sizeof err), "the smooth dancer builds (%s)", err);
	CHECK(m->native_blend_count == 6, "six blended vertices (%d)", m->native_blend_count);
	CHECK(bust_mesh_pose_count(m) == 9, "the pose entries: 3 nodes and 6 blends");
	static mat4 pose[16];
	worst = 0;
	for (int ci = 0; ci < 3 && m->native_blend_count == 6; ci++) {
		bust_clip const *c = &act->anim.clips[clips[ci]];
		for (int k = 0; k < c->channels[0].count; k++) {
			bust_actor_apply_clip(act, clips[ci], k);
			f32 t = (f32)k * c->rate / 30.0f;
			for (int node = 0; node < m->node_count; node++) {
				pose[node] = act->pose[node];
			}
			bust_mesh_blend_poses(m, pose);
			for (int f = 0; f < m->native_face_count; f++) {
				for (int q = 0; q < 3; q++) {
					int const v = 3 * f + (q == 0 ? 0 : 3 - q);
					vec3 e = mat_transform_point(pose[m->native_faces[f].vnode[q]], m->native_faces[f].local[q]);
					vec3 const e2 = bust_mesh_corner_point(m, act->pose, m->native_faces[f].vnode[q], m->native_faces[f].local[q]);
					vec3 bp = v3(pos[3 * v], pos[3 * v + 1], pos[3 * v + 2]), r = v3(0, 0, 0);
					for (int w = 0; w < 2; w++) {
						int const jn = (int)joints[4 * v + w];
						mat4 const J = ref_world(&g, &g.animation[anims[ci]], jn + 1, t);
						r = v3_add(r, v3_scale(mat_transform_point(mat_mul(J, col_major(ibm[jn])), bp), weights[4 * v + w] * o.unit));
					}
					f32 const d = fmaxf(v3_len(v3_sub(e, r)), v3_len(v3_sub(e2, r)));
					if (d > worst) {
						worst = d;
					}
				}
			}
		}
	}
	printf("  smooth: worst vertex %.2f units\n", worst);
	CHECK(worst < 24.0f, "the smooth body is the glTF skinning's (worst %.2f)", worst);
	/* with the morph target (the checks above leave it out on both sides): every animation, by the generic check below */
	CHECK(m->native_morph_count == 1 && m->native_morph_delta_count == 3 && act->anim.clips[60].morph_channels && !act->anim.clips[63].morph_channels,
		"one morph target on three vertices, WAIT's weights a channel");
	for (int sm = 0; sm < 2; sm++) {
		bust_anim_free(&act->anim);
		bust_mesh_free(&act->mesh);
		o.smooth = sm;
		bust_dancer_from_gltf(&act->mesh, &act->anim, &g, &o, err, sizeof err);
		for (int k = 0; k < BUST_DANCER_CLIP_SLOTS; k++) {
			o.slot_anim[k] = -1;
		}
		f32 wm = 0;
		static int const slot_of[3] = { 60, 63, 5 };
		for (int an = 0; an < 3; an++) {
			int kk;
			f32 w = sample_check(&g, act, o.unit, sm, an, slot_of[an], &kk);
			if (w > wm) {
				wm = w;
			}
		}
		printf("  %s with the morph target: worst vertex %.2f units\n", sm ? "smooth" : "rigid", wm);
		CHECK(wm < 24.0f, "the morphed body is the glTF's (worst %.2f)", wm);
	}
	bust_anim_free(&act->anim);
	bust_mesh_free(&act->mesh);
	bust_gltf_free(&g);
}

/* ── the oracle: FRIE ─────────────────────────────────────────────────────── */

static int node_of_name(char const *const name) { return !strncmp(name, "node", 4) ? atoi(name + 4) : -1; }

typedef struct { vec3 *p; int n, cap; bool const *keep; } corners;

static void collect(bust_mesh_face const *const f, void *const user)
{
	corners *c = (corners *)user;
	for (int k = 0; k < f->nverts; k++) {
		if (c->keep && !c->keep[f->vnode[k]]) {
			return;
		}
	}
	for (int k = 0; k < f->nverts; k++) {
		if (c->n == c->cap) {
			c->cap = c->cap ? c->cap * 2 : 4096; c->p = realloc(c->p, (size_t)c->cap * sizeof *c->p);
		}
		c->p[c->n++] = f->pos[k];
	}
}

static int cmp_x(void const *const a, void const *const b) { f32 const d = ((vec3 const *)a)->x - ((vec3 const *)b)->x; return d < 0 ? -1 : d > 0; }

/* the farthest a point of `a` is from its nearest in `b` (b sorted by x) */
static f32 hausdorff(corners const *const a, corners const *const b)
{
	f32 worst = 0;
	for (int i = 0; i < a->n; i++) {
		vec3 p = a->p[i];
		int lo = 0, hi = b->n;
		while (lo < hi) {
			int const mid = (lo + hi) / 2;
			if (b->p[mid].x < p.x) {
				lo = mid + 1;
			} else {
				hi = mid;
			}
		}
		f32 best = 1e30f;
		for (int dir = -1; dir <= 1; dir += 2) {
			for (int j = dir < 0 ? lo - 1 : lo; j >= 0 && j < b->n; j += dir) {
				if (fabsf(b->p[j].x - p.x) > best) {
					break;
				}
				f32 const d = v3_len(v3_sub(b->p[j], p));
				if (d < best) {
					best = d;
				}
			}
		}
		if (best > worst) {
			worst = best;
		}
	}
	return worst;
}

static void frie(char const *const disc)
{
	printf("test: FRIE from its glTF export against the disc's\n");
	char path[1200];
	char const *const env = getenv("BUST_GLTF_DANCER");
	char root[1024];
	if (env && *env) {
		snprintf(path, sizeof path, "%s", env);
	} else if (bust_test_repo_root(".", root, sizeof root)) {
		snprintf(path, sizeof path, "%s/proprietary/re/gltf/FRIE.glb", root);
	} else {
		snprintf(path, sizeof path, "%s/../re/gltf/FRIE.glb", disc);
	}
	FILE *const f = fopen(path, "rb");
	if (!f) {
		printf("  no %s (tools/mesh/extract_char_anim.py --root-motion); skipped\n", path); return;
	}
	fseek(f, 0, SEEK_END);
	long fsz = ftell(f);
	fseek(f, 0, SEEK_SET);
	u8 *file = malloc((size_t)fsz);
	if (!file || fread(file, 1, (size_t)fsz, f) != (size_t)fsz) {
		fclose(f); free(file); CHECK(0, "reading %s", path); return;
	}
	fclose(f);
	bust_assets *ca = bust_assets_open(disc);
	if (!ca || !bust_content_ensure_default(ca)) {
		printf("  no disc or content; skipped\n"); free(file); return;
	}
	size_t sz = 0;
	u8 const *cd = bust_assets_file(ca, "PLAYER2/P_FRIEA2.DFS", &sz);
	dfs_archive ar;
	u32 e0s = 0, e1s = 0;
	u8 const *e0 = cd && dfs_open(&ar, cd, sz) ? dfs_entry_data(&ar, 0, &e0s) : NULL, *e1 = e0 ? dfs_entry_data(&ar, 1, &e1s) : NULL;
	if (!e0 || !e1) {
		CHECK(0, "the disc's FRIE"); free(file); return;
	}
	bust_gltf g;
	char err[160] = "";
	bool ok = bust_gltf_read(&g, file, (size_t)fsz, err, sizeof err);
	free(file);
	CHECK(ok, "the export reads (%s)", err);
	if (!ok) {
		return;
	}
	static bust_scene s;
	bust_scene_init(&s);
	bust_actor *da = &s.actors[0], *ga = &s.actors[1];
	bust_mesh_load(&da->mesh, e0, e0s);
	bust_anim_load(&da->anim, e1, e1s);
	for (int c = 0; c < da->anim.clip_count; c++) {   /* the disc clips' curves themselves are compared below */
		bust_clip_hold(&da->anim.clips[c]);
	}
	da->node_map = bust_char_node_map("FRIE", &da->node_map_count);
	bust_dancer_gltf_opts o;
	memset(&o, 0, sizeof o);
	o.unit = 1.0f;
	for (int k = 0; k < BUST_DANCER_CLIP_SLOTS; k++) {
		o.slot_anim[k] = -1;
	}
	ok = bust_dancer_from_gltf(&ga->mesh, &ga->anim, &g, &o, err, sizeof err);
	CHECK(ok, "the dancer builds (%s)", err);
	if (!ok) {
		bust_gltf_free(&g); return;
	}
	ga->node_map = identity_map;
	ga->node_map_count = ga->mesh.node_count;
	/* the glTF node of each engine node, by the export's names (node<N> = the disc's node N) */
	int disc_of[BUST_MAX_NODES];
	bool body[BUST_MAX_NODES];
	memset(body, 0, sizeof body);
	int named = 0;
	for (int n = 0; n < ga->mesh.node_count; n++) {
		disc_of[n] = -1;
	}
	{
		/* engine nodes are the joints in depth-first order; find each joint's glTF node by its rest local */
		int k = 0;
		/* the order the builder made: depth-first from the root joint over the skin's joints in node order */
		int stack[BUST_MAX_NODES], top = 0, skin_root = g.skin[0].joint[0];
		stack[top++] = skin_root;
		while (top > 0 && k < ga->mesh.node_count) {
			int j = stack[--top];
			disc_of[k++] = node_of_name(g.node[j].name);
			/* children in reverse node order so the lowest pops first */
			for (int c = g.node_count - 1; c >= 0; c--) {
				if (g.node[c].parent == j) {
					stack[top++] = c;
				}
			}
		}
	}
	for (int n = 0; n < ga->mesh.node_count; n++) {
		if (disc_of[n] >= 0 && disc_of[n] < da->mesh.node_count) {
			body[disc_of[n]] = true; named++;
		}
	}
	CHECK(named == 21 && ga->mesh.node_count == 21, "21 body joints named node0..node20 (%d of %d)", named, ga->mesh.node_count);
	/* the headers */
	int hdr_bad = 0;
	for (int c = 0; c < BUST_DANCER_CLIP_SLOTS && c < da->anim.clip_count; c++) {
		bust_clip const *const a = &da->anim.clips[c], *const b = &ga->anim.clips[c];
		bool same = a->keyframes == b->keyframes && a->rate == b->rate && a->hold == b->hold && a->phase == b->phase && a->no_wrap == b->no_wrap
			&& a->nsync == b->nsync && !memcmp(a->sync, b->sync, sizeof a->sync) && a->nevents == b->nevents
			&& a->channels[0].count == b->channels[0].count;
		for (int e = 0; same && e < a->nevents; e++) {
			same = a->events[e].type == b->events[e].type && a->events[e].frame == b->events[e].frame && a->events[e].arg == b->events[e].arg;
		}
		for (int r = 0; r < 3; r++) {
			if (!same) {
				break;
			}
			for (int k = 0; k < a->channels[r].count; k++) {
				if (a->channels[r].values[k] != b->channels[r].values[k]) {
					same = false; break;
				}
			}
		}
		if (!same) {
			if (hdr_bad < 4) {
				printf("  clip %d's header or root differs\n", c);
			}
			hdr_bad++;
		}
	}
	CHECK(hdr_bad == 0, "%d clips' headers, keys or root channels differ", hdr_bad);
	/* the poses: each joint's matrix, and every body vertex */
	f32 worst_m = 0, worst_v = 0;
	int worst_clip = -1;
	corners dc = { 0 }, gc = { 0 };
	dc.keep = body;
	for (int c = 0; c < BUST_DANCER_CLIP_SLOTS && c < da->anim.clip_count; c++) {
		int const nk = da->anim.clips[c].channels[0].count, ks[4] = { 0, nk / 3, 2 * nk / 3, nk - 1 };
		for (int q = 0; q < 4; q++) {
			bust_actor_apply_clip(da, c, ks[q]);
			bust_actor_apply_clip(ga, c, ks[q]);
			for (int n = 0; n < ga->mesh.node_count; n++) {
				int const d = disc_of[n];
				if (d < 0) {
					continue;
				}
				for (int i = 0; i < 3; i++) {
					for (int j = 0; j < 3; j++) {
						f32 const e = fabsf(da->pose[d].m[i][j] - ga->pose[n].m[i][j]) * 4096.0f;
						if (e > worst_m) {
							worst_m = e;
						}
					}
				}
			}
			dc.n = gc.n = 0;
			bust_face_texmap tm;
			memset(&tm, 0, sizeof tm);
			bust_mesh_faces(&da->mesh, da->pose, &tm, NULL, collect, &dc);
			bust_mesh_faces(&ga->mesh, ga->pose, &tm, NULL, collect, &gc);
			qsort(dc.p, (size_t)dc.n, sizeof *dc.p, cmp_x);
			qsort(gc.p, (size_t)gc.n, sizeof *gc.p, cmp_x);
			f32 const h = fmaxf(hausdorff(&gc, &dc), hausdorff(&dc, &gc));
			if (h > worst_v) {
				worst_v = h; worst_clip = c;
			}
		}
	}
	printf("  84 clips x 4 keys: joint rotations within %.2f / 4096, body vertices within %.2f model units (worst clip %d; %d disc, %d glTF corners)\n",
		worst_m, worst_v, worst_clip, dc.n, gc.n);
	CHECK(worst_m < 3.0f, "a joint's rotation off by %.2f / 4096", worst_m);
	CHECK(worst_v < 4.0f, "a body vertex off by %.2f units", worst_v);
	free(dc.p);
	free(gc.p);
	bust_anim_free(&ga->anim);
	bust_mesh_free(&ga->mesh);
	bust_gltf_free(&g);
}

/* ── a round ──────────────────────────────────────────────────────────────── */

static void put(char const *const path, void const *const data, size_t n)
{
	char dir[1024];
	snprintf(dir, sizeof dir, "%s", path);
	char *const slash = strrchr(dir, '/');
	if (slash) {
		*slash = 0; bust_make_dirs(dir);
	}
	FILE *const f = fopen(path, "wb");
	if (f) {
		fwrite(data, 1, n, f); fclose(f);
	}
}

static void round_test(char const *const disc)
{
	printf("test: a glTF dancer of its own in a round\n");
	bust_assets *const as = bust_assets_open(disc);
	if (!as) {
		printf("  no disc; skipped\n"); return;
	}
	/* one node, a textured triangle (an 8x8 PNG in the BIN chunk), no animation */
	static glb_build b;
	memset(&b, 0, sizeof b);
	u8 px[8 * 8 * 4];
	for (int i = 0; i < 64; i++) {
		px[4 * i] = (u8)(i * 4); px[4 * i + 1] = 200; px[4 * i + 2] = (u8)(255 - i * 4); px[4 * i + 3] = 255;
	}
	size_t pl = 0;
	u8 *png = bust_png_encode(px, 8, 8, 4, &pl);
	f32 const pos[9] = { -0.2f, 0, 0, 0.2f, 0, 0, 0, 1.7f, 0 }, uv[6] = { 0, 1, 1, 1, 0.5f, 0 };
	u32 const idx[3] = { 0, 1, 2 };
	int const a_p = acc(&b, 5126, 3, "VEC3", 3, pos, NULL), a_uv = acc(&b, 5126, 3, "VEC2", 2, uv, NULL), a_i = acc(&b, 5123, 3, "SCALAR", 1, NULL, idx);
	size_t const off = b.bin_n;   /* the image's view after the accessors' */
	memcpy(b.bin + off, png, pl);
	b.bin_n = (off + pl + 3) & ~(size_t)3;
	size_t const vl = strlen(b.views);
	snprintf(b.views + vl, sizeof b.views - vl, ",{\"buffer\":0,\"byteOffset\":%zu,\"byteLength\":%zu}", off, pl);
	bust_free(png);
	char body[2048];
	snprintf(body, sizeof body,
		"\"scene\":0,\"scenes\":[{\"nodes\":[0]}],\"nodes\":[{\"name\":\"body\",\"mesh\":0}],"
		"\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":%d,\"TEXCOORD_0\":%d},\"indices\":%d,\"material\":0}]}],"
		"\"materials\":[{\"pbrMetallicRoughness\":{\"baseColorTexture\":{\"index\":0}},\"doubleSided\":true}],"
		"\"textures\":[{\"source\":0}],\"images\":[{\"bufferView\":%d,\"mimeType\":\"image/png\"}]",
		a_p, a_uv, a_i, b.nviews);
	static u8 file[16384];
	size_t n = finish(&b, body, file);
	char const *const root = "build/test_gltf_dancer";
	char p[1200];
	setenv("BUST_MODS", root, 1);
	snprintf(p, sizeof p, "%s/m/mod.bdat", root);
	put(p, "[mod]\nname = \"glTF\"\nversion = 1\n", 32);
	snprintf(p, sizeof p, "%s/m/data/roster.bdat", root);
	char const *const ro = "[dancers: code base]\nGTST -\n";
	put(p, ro, strlen(ro));
	snprintf(p, sizeof p, "%s/m/data/dancers/gtst.bdat", root);
	char const *const df = "[dancer]\nstage = FRIE\nmodel = ../../tri.glb\nunit = 25000\n";
	put(p, df, strlen(df));
	snprintf(p, sizeof p, "%s/m/tri.glb", root);
	put(p, file, n);
	bust_modfiles_reset();
	CHECK(bust_content_ensure_default(as) && bust_content_reload(as), "the content loads again with the mod");
	int const me = bust_roster_id("GTST"), frie = bust_roster_id("FRIE");
	bust_char_def const *const d = bust_content_character_id(me);
	CHECK(me >= BUST_ROSTER_DISC && d && d->model[0][0] && d->scale == 131 && bust_dancer_stage(me) == bust_dancer_stage(frie),
		"a dancer of its own: its model, scale 131, its stage (id %d, model %s, scale %d, stage %d / %d)", me, d ? d->model[0] : "-", d ? d->scale : 0,
		bust_dancer_stage(me), bust_dancer_stage(frie));
	if (!d || me < 0) {
		bust_assets_close(as); return;
	}
	bust_renderer *r = bust_gfx_create(512, 256);
	static bust_scene sc;
	bust_scene_init(&sc);
	static bust_battle_state bs;
	bust_battle_start_free(&bs, as, 7, me, frie, 1);
	static bust_battle_setup st;
	bust_setup_init(&st, as, r, &sc);
	CHECK(bust_setup_load_round(&st, &bs), "the round loads (%s)", st.load_error);
	bust_actor const *const a = &sc.actors[0];
	CHECK(a->mesh.native && a->mesh.native_face_count == 1 && a->anim.clip_count == BUST_DANCER_CLIP_SLOTS, "actor 0 is the glTF body with 84 clips");
	/* the round's reset keeps the body's images (dropped, the faces would draw untextured) */
	CHECK(a->gltf_tex_count == 1 && a->gltf_tex[0], "its image is the actor's texture after the round's reset (%d)", a->gltf_tex_count);
	for (int i = 0; i < 300; i++) {
		bust_battle_tick(&bs);
	}
	bust_setup_pose_dancers(&st, &bs);
	bust_scene_render(&sc, r);
	CHECK(a->posed, "posed and drawn");
	bust_setup_free(&st);
	bust_assets_close(as);
}

/* ── files from modelling tools ($BUST_GLTF_SAMPLES: a directory of .glb, e.g. the Khronos sample models) ───── */

/* every corner of the built body against the file's own skinning (the heaviest joint's, or all of a vertex's weights for
 * smooth; an unskinned mesh on its node) and morph targets, the faces walked in the builder's order; animation `anim`
 * (-1: none, the rest pose) as clip slot `clip`; the worst distance */
static f32 sample_check(bust_gltf const *g, bust_actor *act, f32 const unit, bool smooth, int anim, int const clip, int *const keys_out)
{
	bust_mesh const *const m = &act->mesh;
	bust_gltf_animation const *an = anim < 0 ? NULL : &g->animation[anim];
	bust_clip const *const c = &act->anim.clips[clip];
	f32 worst = 0;
	int keys = c->channels[0].count;
	*keys_out = keys;
	for (int k = 0; k < keys; k++) {
		bust_actor_apply_clip(act, clip, k);
		f32 t = (f32)k * c->rate / 30.0f;
		int fi = 0;
		for (int n = 0; n < g->node_count; n++) {
			bust_gltf_node const *const gn = &g->node[n];
			if (gn->mesh < 0) {
				continue;
			}
			bust_gltf_skin const *const sk = gn->skin >= 0 ? &g->skin[gn->skin] : NULL;
			bust_gltf_mesh const *const gm = &g->mesh[gn->mesh];
			/* the morph weights at t: the node's channel, else its own, else its mesh's */
			f32 mw[BUST_MAX_MORPHS] = { 0 };
			int nt = 0;
			for (int p = 0; p < gm->primitive_count; p++) {
				if (gm->primitive[p].target_count > nt) {
					nt = gm->primitive[p].target_count;
				}
			}
			for (int q = 0; q < nt && q < BUST_MAX_MORPHS; q++) {
				mw[q] = q < gn->weight_count ? gn->weights[q] : q < gm->weight_count ? gm->weights[q] : 0;
			}
			for (int ch = 0; an && ch < an->channel_count; ch++) {
				if (an->channel[ch].node == n && an->channel[ch].path == BUST_GLTF_WEIGHTS) {
					bust_gltf_sample(&an->channel[ch], t, mw);
				}
			}
			mat4 const node_world = ref_world(g, an, n, t);
			for (int p = 0; p < gm->primitive_count; p++) {
				bust_gltf_primitive const *pr = &gm->primitive[p];
				for (int tr = 0; tr + 2 < pr->index_count; tr += 3, fi++) {
					if (fi >= m->native_face_count) {
						return 1e30f;
					}
					for (int q = 0; q < 3; q++) {
						int v = (int)pr->index[tr + (q == 0 ? 0 : 3 - q)];
						vec3 const e = bust_actor_native_corner(act, fi, q);
						vec3 bp = v3(pr->pos[3 * v], pr->pos[3 * v + 1], pr->pos[3 * v + 2]), r = v3(0, 0, 0);
						for (int tq = 0; tq < pr->target_count; tq++) {
							if (pr->target_pos[tq]) {
								bp = v3_add(bp, v3_scale(v3(pr->target_pos[tq][3 * v], pr->target_pos[tq][3 * v + 1], pr->target_pos[tq][3 * v + 2]), mw[tq]));
							}
						}
						if (!sk || !pr->joints) {
							r = v3_scale(mat_transform_point(node_world, bp), unit);
						} else {
							f32 sum = 0;
							int best = 0;
							for (int w = 1; w < 4; w++) {
								if (pr->weights[4 * v + w] > pr->weights[4 * v + best]) {
									best = w;
								}
							}
							for (int w = 0; w < 4; w++) {
								f32 const wt = pr->weights[4 * v + w];
								if (smooth ? !(wt > 1.0f / 256.0f) : w != best) {
									continue;
								}
								int const jk = pr->joints[4 * v + w];
								mat4 const J = ref_world(g, an, sk->joint[jk], t);
								r = v3_add(r, v3_scale(mat_transform_point(mat_mul(J, col_major(&sk->ibm[16 * jk])), bp), smooth ? wt : 1.0f));
								sum += smooth ? wt : 1.0f;
							}
							r = v3_scale(r, unit / (sum > 0 ? sum : 1));
						}
						f32 const d = v3_len(v3_sub(e, r));
						if (d > worst) {
							worst = d;
						}
					}
				}
			}
		}
	}
	return worst;
}

static void samples(char const *const dir)
{
	printf("test: modelling tools' files in %s\n", dir);
	char cmd[1200];
	snprintf(cmd, sizeof cmd, "ls %s/*.glb 2>/dev/null", dir);
	FILE *const ls = popen(cmd, "r");
	char path[1024];
	while (ls && fgets(path, sizeof path, ls)) {
		path[strcspn(path, "\n")] = 0;
		FILE *const f = fopen(path, "rb");
		if (!f) {
			continue;
		}
		fseek(f, 0, SEEK_END);
		long n = ftell(f);
		fseek(f, 0, SEEK_SET);
		u8 *buf = malloc((size_t)n);
		size_t got = buf ? fread(buf, 1, (size_t)n, f) : 0;
		fclose(f);
		bust_gltf g;
		char err[160] = "";
		bool ok = got == (size_t)n && bust_gltf_read(&g, buf, (size_t)n, err, sizeof err);
		free(buf);
		char const *const bn = strrchr(path, '/') ? strrchr(path, '/') + 1 : path;
		if (!ok) {
			printf("  %s: not read (%s)\n", bn, err); continue;
		}
		/* the rest height in the scene to 40000 model units (FRIE's ~42600): a skinned mesh's bind positions, an unskinned
		 * one's through its node */
		f32 lo = 1e30f, hi = -1e30f;
		for (int i = 0; i < g.node_count; i++) {
			if (g.node[i].mesh < 0) {
				continue;
			}
			bust_gltf_mesh const *const gm = &g.mesh[g.node[i].mesh];
			mat4 const W = g.node[i].skin >= 0 ? mat_identity() : ref_world(&g, NULL, i, 0);
			for (int p = 0; p < gm->primitive_count; p++) {
				for (int v = 0; v < gm->primitive[p].vertex_count; v++) {
					f32 const *const q = &gm->primitive[p].pos[3 * v];
					f32 const y = mat_transform_point(W, v3(q[0], q[1], q[2])).y;
					if (y < lo) {
						lo = y;
					}
					if (y > hi) {
						hi = y;
					}
				}
			}
		}
		f32 const height = hi > lo ? hi - lo : 1;
		for (int smooth = 0; smooth < 2; smooth++) {
			static bust_scene sc;
			bust_scene_init(&sc);
			bust_actor *act = &sc.actors[0];
			bust_dancer_gltf_opts o;
			memset(&o, 0, sizeof o);
			o.unit = 40000.0f / height;
			o.smooth = smooth;
			for (int k = 0; k < BUST_DANCER_CLIP_SLOTS; k++) {
				o.slot_anim[k] = k < g.animation_count ? k : -1;
			}
			if (!bust_dancer_from_gltf(&act->mesh, &act->anim, &g, &o, err, sizeof err)) {
				printf("  %s: not a dancer (%s)\n", bn, err); break;
			}
			act->node_map = identity_map;
			act->node_map_count = act->mesh.node_count;
			f32 worst = 0;
			int keys = 0, wa = -1;
			for (int an = g.animation_count ? 0 : -1; an < g.animation_count && an < 4; an++) {
				int kk;
				f32 const w = sample_check(&g, act, o.unit, smooth, an, an < 0 ? 0 : an, &kk);
				keys += kk;
				if (w > worst) {
					worst = w; wa = an;
				}
			}
			printf("  %s %s: %d joints, %d faces, %d blends, %d morph targets, %d animations (%d keys checked): worst %.3f%% of its height (animation %d)\n",
				bn, smooth ? "smooth" : "rigid", act->mesh.node_count, act->mesh.native_face_count, act->mesh.native_blend_count,
				act->mesh.native_morph_count, g.animation_count, keys, worst / 400.0f, wa);
			/* the euler's 4096ths compound down a chain: 0.7% of the height on the deepest sample (BrainStem) */
			CHECK(worst < 400.0f, "%s %s: a vertex %.1f units (of 40000) from the file's skinning", bn, smooth ? "smooth" : "rigid", worst);
			bust_anim_free(&act->anim);
			bust_mesh_free(&act->mesh);
		}
		bust_gltf_free(&g);
	}
	if (ls) {
		pclose(ls);
	}
}

int main(int const argc, char **const argv)
{
	for (int i = 0; i < BUST_MAX_NODES; i++) {
		identity_map[i] = (s8)i;
	}
	synthetic();
	if (argc > 1 && argv[1][0]) {
		frie(argv[1]); round_test(argv[1]);
	}
	char const *const sd = getenv("BUST_GLTF_SAMPLES");
	if (sd && *sd) {
		samples(sd);
	}
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
