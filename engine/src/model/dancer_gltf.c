/* dancer_gltf.c — see dancer_gltf.h. */
#include "dancer_gltf.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char const *const LABELS[BUST_DANCER_CLIP_SLOTS] = {
	"NEUTRAL", "A", "B", "C", "D", "E", "E_alt", "F", "G", "H", "H_alt", "I", "I_alt", "J", "K", "L", "L_alt", "M",
	"M_alt", "N", "N_alt", "O", "P", "Q", "Q_alt", "R", "R_alt", "S", "S_alt", "T", "T_alt", "U", "V", "W", "W_alt",
	"X", "X_alt", "Y", "Y_alt", "Z", "Z_alt", "ZZ", "ZZ_alt", "ZZZ", "FINISH1", "FINISH2", "FINISH3", "FINISH4",
	"FINISH5", "FINISH6", "FINISH7", "SOLO_4_A", "SOLO_4_B", "SOLO_4_C", "SOLO_8_A", "SOLO_8_B", "SOLO_8_C",
	"SOLO_16_A", "SOLO_16_B", "SOLO_16_C", "WAIT", "WALK", "INDIVIDUAL", "ATTACK1", "ATTACK2", "DODGE", "HIT1", "HIT2",
	"HIT3", "CAUGHT", "TIRED", "DOWN1", "DOWN1b", "DOWN2", "DOWN2b", "DOWN3", "DOWN3b", "WIN1", "WIN2", "WIN3", "LOSE1",
	"LOSE2", "FEVER1", "FEVER2",
};
enum { SLOT_WAIT = 60 };

char const *bust_dancer_clip_label(int const slot) { return slot >= 0 && slot < BUST_DANCER_CLIP_SLOTS ? LABELS[slot] : NULL; }

int bust_dancer_clip_slot(char const *const name)
{
	if (!name) {
		return -1;
	}
	if (!strncmp(name, "clip", 4) && isdigit((unsigned char)name[4])) {
		int v = 0, i = 4;
		while (isdigit((unsigned char)name[i]) && v < 1000) {
			v = v * 10 + (name[i++] - '0');
		}
		if ((name[i] == 0 || name[i] == '_') && v < BUST_DANCER_CLIP_SLOTS) {
			return v;
		}
	}
	for (int s = 0; s < BUST_DANCER_CLIP_SLOTS; s++) {
		char const *a = LABELS[s], *b = name;
		while (*a && *b && toupper((unsigned char)*a) == toupper((unsigned char)*b)) {
			a++; b++;
		}
		if (!*a && !*b) {
			return s;
		}
	}
	return -1;
}

void bust_dancer_gltf_slots(bust_gltf const *const g, int slot_anim[BUST_DANCER_CLIP_SLOTS])
{
	int named[BUST_DANCER_CLIP_SLOTS];
	for (int s = 0; s < BUST_DANCER_CLIP_SLOTS; s++) {
		named[s] = -1;
	}
	for (int i = 0; i < g->animation_count; i++) {
		int s = bust_dancer_clip_slot(g->animation[i].name);
		if (s >= 0 && named[s] < 0) {
			named[s] = i;
		}
	}
	for (int s = 0; s < BUST_DANCER_CLIP_SLOTS; s++) {
		if (slot_anim[s] < 0) {
			slot_anim[s] = named[s];
		}
	}
	/* the stand-ins: a transition (_alt) or a fall's second part (DOWNnb) is its move's, the rest the idle's, then the first */
	int const idle = slot_anim[SLOT_WAIT] >= 0 ? slot_anim[SLOT_WAIT] : g->animation_count ? 0 : -1;
	for (int s = 0; s < BUST_DANCER_CLIP_SLOTS; s++) {
		if (slot_anim[s] >= 0) {
			continue;
		}
		size_t n = strlen(LABELS[s]);
		if (n > 4 && !strcmp(LABELS[s] + n - 4, "_alt") && slot_anim[s - 1] >= 0) {
			slot_anim[s] = slot_anim[s - 1];
		} else if (!strncmp(LABELS[s], "DOWN", 4) && LABELS[s][n - 1] == 'b' && slot_anim[s - 1] >= 0) {
			slot_anim[s] = slot_anim[s - 1];
		} else {
			slot_anim[s] = idle;
		}
	}
}

static bool fail(char *const err, size_t n, char const *const msg)
{
	if (err && n) {
		snprintf(err, n, "%s", msg);
	}
	return false;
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

void bust_euler_from_matrix(mat4 const *const r, f32 out[3])
{
	f32 R[3][3];
	for (int c = 0; c < 3; c++) {
		f32 const l = sqrtf(r->m[0][c] * r->m[0][c] + r->m[1][c] * r->m[1][c] + r->m[2][c] * r->m[2][c]);
		for (int k = 0; k < 3; k++) {
			R[k][c] = l > 0 ? r->m[k][c] / l : (k == c);
		}
	}
	/* mat_rotate_ps1: R[2][0] = -sin y, R[2][1] = cos y sin x, R[2][2] = cos y cos x, R[1][0] = sin z cos y, R[0][0] = cos z cos y */
	f32 sy = -R[2][0];
	if (sy > 1) {
		sy = 1;
	}
	if (sy < -1) {
		sy = -1;
	}
	f32 y = asinf(sy), x, z;
	if (fabsf(sy) < 0.99999f) {
		x = atan2f(R[2][1], R[2][2]);
		z = atan2f(R[1][0], R[0][0]);
	} else {   /* gimbal: x folded into z (R[0][1] = -sin z, R[1][1] = cos z with x = 0) */
		x = 0;
		z = atan2f(-R[0][1], R[1][1]);
	}
	f32 const k = 4096.0f / (2.0f * 3.14159265358979f);
	out[0] = x * k; out[1] = y * k; out[2] = z * k;
}

/* The rig being built. */
typedef struct {
	bust_gltf const *g;
	int skin;                   /* the skin index, -1 none */
	bool *joint;                /* per glTF node */
	int *jparent;               /* per glTF node: the nearest joint ancestor, -1 none */
	int *eng;                   /* per glTF node: its engine node (joints), -1 */
	int gnode[BUST_MAX_NODES];  /* per engine node: its glTF node */
	int count;
	f32 unit, sigma;
	/* the animation being read: per glTF node and path, its channel or -1 */
	bust_gltf_animation const *an;
	int *chan;
	int *wchan;                 /* per glTF node: the animation's morph weight channel, or -1 */
	int *morph_base;            /* per glTF node: its mesh's first morph target in the body's, or -1 */
	f32 t;
} rig;

/* glTF node n's local matrix: its rest, or the animation's at time r->t */
static mat4 gl_local(rig const *const r, int n)
{
	bust_gltf_node const *const d = &r->g->node[n];
	int ct = -1, cr = -1, cs = -1;
	if (r->an) {
		ct = r->chan[n * 3]; cr = r->chan[n * 3 + 1]; cs = r->chan[n * 3 + 2];
	}
	if (ct < 0 && cr < 0 && cs < 0) {
		return col_major(d->matrix);
	}
	f32 t[3] = { d->t[0], d->t[1], d->t[2] }, q[4] = { d->r[0], d->r[1], d->r[2], d->r[3] }, s[3] = { d->s[0], d->s[1], d->s[2] }, m[16];
	if (ct >= 0) {
		bust_gltf_sample(&r->an->channel[ct], r->t, t);
	}
	if (cr >= 0) {
		bust_gltf_sample(&r->an->channel[cr], r->t, q);
	}
	if (cs >= 0) {
		bust_gltf_sample(&r->an->channel[cs], r->t, s);
	}
	bust_gltf_trs_matrix(m, t, q, s);
	return col_major(m);
}

/* The local of joint (glTF node) j under its nearest joint ancestor: the locals from below that ancestor down to j; for the
 * root joint, from the scene's top (its ancestors' matrices folded in). */
static mat4 joint_rel(rig const *const r, int const j)
{
	int path[64], n = 0;
	for (int k = j; k >= 0 && k != r->jparent[j] && n < 64; k = r->g->node[k].parent) {
		path[n++] = k;
	}
	mat4 m = mat_identity();
	while (n > 0) {
		m = mat_mul(m, gl_local(r, path[--n]));
	}
	return m;
}

/* The glTF scene's rest world of node n. */
static mat4 gl_world(rig const *const r, int n)
{
	mat4 m = mat_identity();
	int path[256], k = 0;
	for (int p = n; p >= 0 && k < 256; p = r->g->node[p].parent) {
		path[k++] = p;
	}
	bust_gltf_animation const *const an = r->an;
	((rig *)r)->an = NULL;
	while (k > 0) {
		m = mat_mul(m, gl_local(r, path[--k]));
	}
	((rig *)r)->an = an;
	return m;
}

/* Splits an affine local into translation, per-axis scale and a unit rotation (a mirrored matrix: x negated). */
static void split(mat4 const *const L, f32 t[3], f32 s[3], mat4 *const R)
{
	*R = mat_identity();
	for (int c = 0; c < 3; c++) {
		s[c] = sqrtf(L->m[0][c] * L->m[0][c] + L->m[1][c] * L->m[1][c] + L->m[2][c] * L->m[2][c]);
		for (int k = 0; k < 3; k++) {
			R->m[k][c] = s[c] > 0 ? L->m[k][c] / s[c] : (k == c);
		}
		t[c] = L->m[c][3];
	}
	f32 const det = R->m[0][0] * (R->m[1][1] * R->m[2][2] - R->m[1][2] * R->m[2][1]) - R->m[0][1] * (R->m[1][0] * R->m[2][2] - R->m[1][2] * R->m[2][0])
		+ R->m[0][2] * (R->m[1][0] * R->m[2][1] - R->m[1][1] * R->m[2][0]);
	if (det < 0) {
		s[0] = -s[0];
		for (int k = 0; k < 3; k++) {
			R->m[k][0] = -R->m[k][0];
		}
	}
}

static s16 wrap_angle(f32 const e)
{
	s32 v = (s32)lroundf(e) & 0xfff;
	return (s16)(v >= 0x800 ? v - 0x1000 : v);
}

static void order(rig *const r, int const j)
{
	if (r->count >= BUST_MAX_NODES) {
		r->count = BUST_MAX_NODES + 1; return;
	}
	r->eng[j] = r->count;
	r->gnode[r->count++] = j;
	for (int c = 0; c < r->g->node_count; c++) {
		if (r->joint[c] && r->jparent[c] == j) {
			order(r, c);
		}
	}
}

/* The engine node's rest TRS (node 0: its translation in engine units, no scale) and rest world. */
static void rest_nodes(rig const *const r, bust_mesh *const m)
{
	for (int n = 0; n < r->count; n++) {
		bust_node *const nd = &m->nodes[n];
		mat4 L = joint_rel(r, r->gnode[n]), R;
		f32 t[3], s[3], e[3];
		split(&L, t, s, &R);
		bust_euler_from_matrix(&R, e);
		for (int k = 0; k < 3; k++) {
			nd->trs.euler[k] = wrap_angle(e[k]);
		}
		f32 k = n == 0 ? r->unit : r->sigma;
		nd->trs.trans[1] = (s32)lroundf(t[0] * k);
		nd->trs.trans[2] = (s32)lroundf(t[1] * k);
		nd->trs.extra[0] = (s32)lroundf(t[2] * k);
		for (int c = 0; c < 3; c++) {
			nd->trs.scale[c] = n == 0 ? 4096 : (s32)lroundf(s[c] * 4096.0f);
		}
		mat4 const l = mat_mul(mat_translate(t[0] * k, t[1] * k, t[2] * k), n == 0 ? R : mat_mul(R, mat_scale(s[0], s[1], s[2])));
		m->native_local[n] = l;
		nd->world = nd->parent >= 0 ? mat_mul(m->nodes[nd->parent].world, l) : l;
	}
}

/* ── faces ────────────────────────────────────────────────────────────────── */

static u8 c255(f32 v) { return (u8)(v < 0 ? 0 : v > 255 ? 255 : lroundf(v)); }

static bool build_faces(rig *const r, bust_mesh *const m, bust_dancer_gltf_opts const *const o, char *const err, size_t const es)
{
	bust_gltf const *g = r->g;
	int faces = 0, verts = 0;
	for (int n = 0; n < g->node_count; n++) {
		if (g->node[n].mesh < 0 || g->node[n].mesh >= g->mesh_count) {
			continue;
		}
		bust_gltf_mesh const *const gm = &g->mesh[g->node[n].mesh];
		for (int p = 0; p < gm->primitive_count; p++) {
			faces += gm->primitive[p].index_count / 3; verts += gm->primitive[p].vertex_count;
		}
	}
	m->native_faces = bust_calloc((size_t)(faces ? faces : 1), sizeof *m->native_faces);
	m->shade = bust_calloc((size_t)(verts ? verts : 1), sizeof *m->shade);
	int *const vj = bust_calloc((size_t)(verts ? verts : 1), sizeof *vj);
	int *const vh = bust_calloc((size_t)(verts ? verts : 1), sizeof *vh);
	vec3 *const vp = bust_calloc((size_t)(verts ? verts : 1), sizeof *vp);
	/* smooth: the blended vertices, found again by their quantised joint and weight set (open addressing) */
	bool const smooth = o && o->smooth;
	int hcap = 1;
	while (smooth && hcap < 2 * BUST_DANCER_MAX_BLENDS) {
		hcap <<= 1;
	}
	int *const htab = smooth ? bust_calloc((size_t)hcap, sizeof *htab) : NULL;
	u32 *const hkey = smooth ? bust_calloc((size_t)BUST_DANCER_MAX_BLENDS * 8, sizeof *hkey) : NULL;
	if (smooth) {
		m->native_blend = bust_calloc(BUST_DANCER_MAX_BLENDS, sizeof *m->native_blend);
	}
	if (!m->native_faces || !m->shade || !vj || !vh || !vp || (smooth && (!htab || !hkey || !m->native_blend))) {
		bust_free(vj); bust_free(vh); bust_free(vp); bust_free(htab); bust_free(hkey);
		return fail(err, es, "out of memory");
	}
	int mcap = 0;
	for (int n = 0; n < g->node_count; n++) {
		bust_gltf_node const *const gn = &g->node[n];
		if (gn->mesh < 0 || gn->mesh >= g->mesh_count) {
			continue;
		}
		bust_gltf_skin const *const sk = gn->skin >= 0 && gn->skin < g->skin_count ? &g->skin[gn->skin] : NULL;
		if (sk) {   /* a skin whose joints are not all the rig's is left out */
			bool fits = true;
			for (int k = 0; k < sk->joint_count && fits; k++) {
				fits = r->eng[sk->joint[k]] >= 0;
			}
			if (!fits) {
				bust_warnf("glTF dancer: mesh %d's skin is not the rig's; left out\n", gn->mesh); continue;
			}
		}
		/* a rigid mesh: on its nearest joint (itself or an ancestor), else the root */
		int owner = n;
		while (owner >= 0 && !r->joint[owner]) {
			owner = g->node[owner].parent;
		}
		int const own_eng = owner >= 0 ? r->eng[owner] : 0;
		mat4 const rigid = mat_mul(mat_inverse_affine(gl_world(r, r->gnode[own_eng])), gl_world(r, n));
		bust_gltf_mesh const *const gm = &g->mesh[gn->mesh];
		bool const shadow = !strncmp(gn->name, "shadow", 6);   /* a shadow piece: cast, not drawn */
		int mt = 0;   /* the mesh's morph targets: the body's from morph_base on */
		for (int p = 0; p < gm->primitive_count; p++) {
			if (gm->primitive[p].target_count > mt) {
				mt = gm->primitive[p].target_count;
			}
		}
		int mb = -1;
		if (mt && m->native_morph_count + mt <= BUST_MAX_MORPHS) {
			mb = m->native_morph_count;
			for (int q = 0; q < mt; q++) {
				m->native_morph_rest[mb + q] = q < gn->weight_count ? gn->weights[q] : q < gm->weight_count ? gm->weights[q] : 0.0f;
			}
			m->native_morph_count += mt;
		} else if (mt) {
			bust_warnf("glTF dancer: mesh %d's morph targets past %d left out\n", gn->mesh, BUST_MAX_MORPHS);
		}
		r->morph_base[n] = mb;
		for (int p = 0; p < gm->primitive_count; p++) {
			bust_gltf_primitive const *const pr = &gm->primitive[p];
			bust_gltf_material const *const mat = pr->material >= 0 && pr->material < g->material_count ? &g->material[pr->material] : NULL;
			int const img = mat ? mat->image : -1, tim = img >= 0 && o->image_tim ? o->image_tim[img] : -1;
			f32 const tw = img >= 0 && o->image_w ? (f32)o->image_w[img] : 1, th = img >= 0 && o->image_h ? (f32)o->image_h[img] : 1;
			int const base = m->shade_count;
			/* each vertex: its joint, its point in that joint's space, its shade record */
			vec3 *const nrm = bust_calloc((size_t)pr->vertex_count, sizeof *nrm);
			if (!nrm) {
				bust_free(vj); bust_free(vh); bust_free(vp); bust_free(htab); bust_free(hkey); return fail(err, es, "out of memory");
			}
			if (pr->normal) {
				for (int v = 0; v < pr->vertex_count; v++) {
					nrm[v] = v3(pr->normal[3 * v], pr->normal[3 * v + 1], pr->normal[3 * v + 2]);
				}
			} else {   /* the faces' normals summed at their corners */
				for (int t = 0; t + 2 < pr->index_count; t += 3) {
					f32 const *a = &pr->pos[3 * pr->index[t]], *const b = &pr->pos[3 * pr->index[t + 1]], *c = &pr->pos[3 * pr->index[t + 2]];
					vec3 const fn = v3_cross(v3(b[0] - a[0], b[1] - a[1], b[2] - a[2]), v3(c[0] - a[0], c[1] - a[1], c[2] - a[2]));
					for (int q = 0; q < 3; q++) {
						nrm[pr->index[t + q]] = v3_add(nrm[pr->index[t + q]], fn);
					}
				}
			}
			for (int v = 0; v < pr->vertex_count; v++) {
				int jn = own_eng;
				mat4 B = rigid;
				if (sk && pr->joints && pr->weights) {
					int best = 0;
					for (int q = 1; q < 4; q++) {
						if (pr->weights[4 * v + q] > pr->weights[4 * v + best]) {
							best = q;
						}
					}
					int k = pr->joints[4 * v + best];
					if (k < sk->joint_count) {
						jn = r->eng[sk->joint[k]]; B = col_major(&sk->ibm[16 * k]);
					}
				}
				vec3 const bp = v3(pr->pos[3 * v], pr->pos[3 * v + 1], pr->pos[3 * v + 2]);
				vec3 const lp = mat_transform_point(B, bp);
				vj[base + v] = vh[base + v] = jn;
				vp[base + v] = v3_scale(lp, r->sigma);
				if (smooth && sk && pr->joints && pr->weights) {
					/* the weights over 1/256, by joint, renormalised */
					int bj[4], bk[4], bn = 0;
					f32 bw[4], sum = 0;
					for (int q = 0; q < 4; q++) {
						f32 const wq = pr->weights[4 * v + q];
						int k = pr->joints[4 * v + q];
						if (!(wq > 1.0f / 256.0f) || k >= sk->joint_count) {
							continue;
						}
						int dup = -1;
						for (int z = 0; z < bn; z++) {
							if (bk[z] == k) {
								dup = z;
							}
						}
						if (dup >= 0) {
							bw[dup] += wq; sum += wq; continue;
						}
						bk[bn] = k; bj[bn] = r->eng[sk->joint[k]]; bw[bn] = wq; bn++; sum += wq;
					}
					if (bn >= 2 && sum > 0) {
						for (int a2 = 1; a2 < bn; a2++) {   /* by joint, so the key is one per set */
							for (int b2 = a2; b2 > 0; b2--) {
								if (bk[b2] >= bk[b2 - 1]) {
									break;
								}
								int t1 = bk[b2]; bk[b2] = bk[b2 - 1]; bk[b2 - 1] = t1;
								t1 = bj[b2]; bj[b2] = bj[b2 - 1]; bj[b2 - 1] = t1;
								f32 const t2 = bw[b2]; bw[b2] = bw[b2 - 1]; bw[b2 - 1] = t2;
							}
						}
						u32 key[8] = { 0 };
						u32 hsh = 2166136261u;
						for (int q = 0; q < bn; q++) {
							bw[q] /= sum;
							key[q] = (u32)bk[q] + 1;
							key[4 + q] = (u32)lroundf(bw[q] * 1024.0f);
						}
						for (int q = 0; q < 8; q++) {
							hsh = (hsh ^ key[q]) * 16777619u;
						}
						int at = (int)(hsh & (u32)(hcap - 1)), found = -1;
						while (htab[at]) {
							int const b = htab[at] - 1;
							if (!memcmp(&hkey[8 * b], key, sizeof key)) {
								found = b; break;
							}
							at = (at + 1) & (hcap - 1);
						}
						if (found < 0 && m->native_blend_count < BUST_DANCER_MAX_BLENDS) {
							found = m->native_blend_count++;
							memcpy(&hkey[8 * found], key, sizeof key);
							htab[at] = found + 1;
							bust_blend_node *const bl = &m->native_blend[found];
							bl->count = bn;
							for (int q = 0; q < bn; q++) {
								bl->joint[q] = bj[q];
								bl->weight[q] = bw[q];
								bl->bind[q] = mat_mul(mat_scale(r->sigma, r->sigma, r->sigma), col_major(&sk->ibm[16 * bk[q]]));
							}
						}
						if (found >= 0) {
							vj[base + v] = r->count + found; vp[base + v] = bp;
						}
					}
				}
				/* the normal through the inverse transpose of B's 3x3 */
				mat4 const Bi = mat_inverse_affine(B);
				vec3 nn = v3(Bi.m[0][0] * nrm[v].x + Bi.m[1][0] * nrm[v].y + Bi.m[2][0] * nrm[v].z,
					Bi.m[0][1] * nrm[v].x + Bi.m[1][1] * nrm[v].y + Bi.m[2][1] * nrm[v].z,
					Bi.m[0][2] * nrm[v].x + Bi.m[1][2] * nrm[v].y + Bi.m[2][2] * nrm[v].z);
				nn = v3_len(nn) > 0 ? v3_norm(nn) : v3(0, 1, 0);
				bust_shade_entry *const se = &m->shade[m->shade_count++];
				se->nx = (s16)lroundf(nn.x * 4096.0f); se->ny = (s16)lroundf(nn.y * 4096.0f); se->nz = (s16)lroundf(nn.z * 4096.0f);
				f32 col[3];
				for (int q = 0; q < 3; q++) {
					col[q] = (mat ? mat->colour[q] : 1.0f) * (pr->colour ? pr->colour[4 * v + q] : 1.0f) * 128.0f;
				}
				se->colour = (u32)c255(col[0]) | (u32)c255(col[1]) << 8 | (u32)c255(col[2]) << 16;
				se->node = (s16)jn;   /* a blended vertex is lit by its heaviest joint's light */
				se->sqr = 0;
				/* its morph deltas, in its corner's space: a blended vertex's corner is in the bind pose's (glTF units), a
				 * rigid one's in its joint's x sigma */
				for (int q = 0; mb >= 0 && q < pr->target_count; q++) {
					f32 const *const tp = pr->target_pos[q];
					if (!tp || (tp[3 * v] == 0 && tp[3 * v + 1] == 0 && tp[3 * v + 2] == 0)) {
						continue;
					}
					vec3 dd = v3(tp[3 * v], tp[3 * v + 1], tp[3 * v + 2]);
					if (vj[base + v] < r->count) {
						dd = v3_scale(mat_transform_dir(B, dd), r->sigma);
					}
					if (m->native_morph_delta_count == mcap) {
						int const nc = mcap ? mcap * 2 : 1024;
						bust_morph_delta *const nm = bust_realloc(m->native_morph, (size_t)nc * sizeof *nm);
						if (!nm) {
							bust_free(nrm); bust_free(vj); bust_free(vh); bust_free(vp); bust_free(htab); bust_free(hkey); return fail(err, es, "out of memory");
						}
						m->native_morph = nm;
						mcap = nc;
					}
					bust_morph_delta *const md = &m->native_morph[m->native_morph_delta_count++];
					md->vert = (u32)(base + v);
					md->target = (u16)(mb + q);
					md->d = dd;
				}
			}
			bust_free(nrm);
			for (int t = 0; t + 2 < pr->index_count; t += 3) {
				bust_native_face *const f = &m->native_faces[m->native_face_count++];
				f->tim = tim;
				f32 rgb[3] = { 0, 0, 0 };
				for (int c = 0; c < 3; c++) {
					/* glTF's front is counter-clockwise; the engine's (the disc's record order) the other way round */
					int const tc = t + (c == 0 ? 0 : 3 - c);
					int const vi = base + (int)pr->index[tc];
					f->vnode[c] = vj[vi];
					f->local[c] = vp[vi];
					f->shade[c] = vi;
					if (pr->uv && tim >= 0) {
						f->u[c] = pr->uv[2 * pr->index[tc]] * tw; f->v[c] = pr->uv[2 * pr->index[tc] + 1] * th;
					}
					u32 const sc = m->shade[vi].colour;
					rgb[0] += (f32)(sc & 0xff) / 3; rgb[1] += (f32)((sc >> 8) & 0xff) / 3; rgb[2] += (f32)((sc >> 16) & 0xff) / 3;
				}
				f->node = vh[base + (int)pr->index[t]];
				for (int q = 0; q < 3; q++) {
					f->rgb[q] = c255(rgb[q]);
				}
				f->abr = mat && mat->alpha == 2 ? 0 : -1;
				f->double_sided = mat && mat->double_sided;
				f->shadow = shadow;
				if (shadow) {
					m->native_shadow_count++;
				} else {
					m->nodes[f->node].type = 1;
				}
			}
		}
	}
	bust_free(vj);
	bust_free(vh);
	bust_free(vp);
	bust_free(htab);
	bust_free(hkey);
	m->native_vert_count = m->shade_count;
	if (m->shade_count > 0x10000) {
		return fail(err, es, "more than 65536 vertices");   /* a face's shade indices are u16 */
	}
	return true;
}

/* ── clips ────────────────────────────────────────────────────────────────── */

/* A clip's events as it keeps them. */
static int clip_events(bust_gltf_animation const *const an)
{
	return an->event_count < BUST_MAX_CLIP_EVENTS ? an->event_count : BUST_MAX_CLIP_EVENTS;
}

/* Every clip moves every joint: group g is node g. */
#define IDS_8(n) (n), (n) + 1, (n) + 2, (n) + 3, (n) + 4, (n) + 5, (n) + 6, (n) + 7
#define IDS_32(n) IDS_8(n), IDS_8((n) + 8), IDS_8((n) + 16), IDS_8((n) + 24)
static u8 const group_ids[] = { IDS_32(0), IDS_32(32), IDS_32(64), IDS_32(96) };
_Static_assert(sizeof group_ids == BUST_MAX_GROUPS, "a group id for every joint");

/* `c->events` is set by the caller, room for clip_events(an). */
static bool build_clip(rig *const r, bust_mesh const *const m, bust_clip *c, bust_gltf_animation const *an)
{
	int const nn = r->count, nch = 3 + 3 * nn;
	int const rate = an->rate > 0 && an->rate < 256 ? an->rate : 1;
	f32 const span = an->duration * BUST_DANCER_CLIP_FPS / (f32)rate;
	int keys = (int)floorf(span + 1e-3f) + 1;
	if (keys < 1) {
		keys = 1;
	}
	int const frames = an->frames > 0 ? an->frames : (int)lroundf(an->duration * BUST_DANCER_CLIP_FPS);
	c->keyframes = (u16)(frames < 1 ? 1 : frames > 0xffff ? 0xffff : frames);
	c->rate = (u8)rate;
	c->ngroups = (u8)nn;
	c->node_ids = group_ids;
	c->phase = an->phase > 0 ? (u16)an->phase : 0;
	c->no_wrap = an->no_wrap > 0;
	c->hold = an->hold > 0;
	c->nsync = (u16)(an->sync_count + 1 > BUST_MAX_SYNC ? BUST_MAX_SYNC : an->sync_count + 1);
	for (int k = 0; k + 1 < c->nsync; k++) {
		c->sync[k] = an->sync[k];
	}
	for (int k = 0; k < clip_events(an); k++, c->nevents++) {
		c->events[k].type = an->event[k][0]; c->events[k].frame = an->event[k][1]; c->events[k].arg = an->event[k][2];
	}
	c->channels = bust_calloc((size_t)nch, sizeof *c->channels);
	if (!c->channels) {
		return false;
	}
	c->nchannels = nch;
	for (int i = 0; i < nch; i++) {
		c->channels[i].count = keys;
		c->channels[i].values = bust_calloc((size_t)keys, sizeof(s32));
		if (!c->channels[i].values) {
			return false;
		}
	}
	r->an = an;
	for (int i = 0; i < r->g->node_count * 3; i++) {
		r->chan[i] = -1;
	}
	for (int i = 0; i < r->g->node_count; i++) {
		r->wchan[i] = -1;
	}
	for (int i = 0; i < an->channel_count; i++) {
		if (an->channel[i].path == BUST_GLTF_WEIGHTS) {
			r->wchan[an->channel[i].node] = i;
		} else {
			r->chan[an->channel[i].node * 3 + an->channel[i].path] = i;
		}
	}
	/* a translation or scale channel below the root joint (on a joint, or a node between two joints): the clip carries
	 * every joint's translation and scale */
	bool moving = false;
	for (int i = 0; i < an->channel_count && !moving; i++) {
		if (an->channel[i].path == BUST_GLTF_ROTATION || an->channel[i].path == BUST_GLTF_WEIGHTS) {
			continue;
		}
		int const nd = an->channel[i].node;
		for (int k = nd; k >= 0 && !moving; k = r->g->node[k].parent) {
			if (r->joint[k] && r->eng[k] > 0) {
				moving = true;   /* nd is a joint below the root, or between two */
			}
		}
	}
	if (moving) {
		c->trs_channels = bust_calloc((size_t)(6 * nn), sizeof *c->trs_channels);
		if (!c->trs_channels) {
			return false;
		}
		for (int i = 0; i < 6 * nn; i++) {
			c->trs_channels[i].count = keys;
			c->trs_channels[i].values = bust_calloc((size_t)keys, sizeof(s32));
			if (!c->trs_channels[i].values) {
				return false;
			}
		}
	}
	/* the morph weights: an animation with a weights channel gives the clip every target's (4096 = 1.0) */
	bool morphs = false;
	for (int i = 0; i < r->g->node_count && m->native_morph_count; i++) {
		morphs |= r->wchan[i] >= 0 && r->morph_base[i] >= 0;
	}
	if (morphs) {
		c->morph_channels = bust_calloc((size_t)m->native_morph_count, sizeof *c->morph_channels);
		if (!c->morph_channels) {
			return false;
		}
		c->nmorph = m->native_morph_count;
		for (int i = 0; i < c->nmorph; i++) {
			c->morph_channels[i].count = keys;
			c->morph_channels[i].values = bust_calloc((size_t)keys, sizeof(s32));
			if (!c->morph_channels[i].values) {
				return false;
			}
		}
	}
	for (int k = 0; k < keys; k++) {
		r->t = (f32)k * (f32)rate / BUST_DANCER_CLIP_FPS;
		for (int q = 0; morphs && q < c->nmorph; q++) {
			c->morph_channels[q].values[k] = (s32)lroundf(m->native_morph_rest[q] * 4096.0f);
		}
		for (int i = 0; morphs && i < r->g->node_count; i++) {
			int const mb = r->morph_base[i], wc = r->wchan[i];
			if (mb < 0 || wc < 0) {
				continue;
			}
			bust_gltf_channel const *const ch = &an->channel[wc];
			f32 w[BUST_MAX_MORPHS];
			if (ch->comps > BUST_MAX_MORPHS) {
				continue;
			}
			bust_gltf_sample(ch, r->t, w);
			for (int q = 0; q < ch->comps && mb + q < c->nmorph; q++) {
				c->morph_channels[mb + q].values[k] = (s32)lroundf(w[q] * 4096.0f);
			}
		}
		for (int n = 0; n < nn; n++) {
			mat4 L = joint_rel(r, r->gnode[n]), R;
			f32 t[3], s[3], e[3];
			split(&L, t, s, &R);
			if (n == 0) {
				for (int a = 0; a < 3; a++) {
					c->channels[a].values[k] = (s32)lroundf(t[a] * r->unit / 16.0f);
				}
			} else if (c->trs_channels) {
				for (int a = 0; a < 3; a++) {
					c->trs_channels[6 * n + a].values[k] = (s32)lroundf(t[a] * r->sigma);
					c->trs_channels[6 * n + 3 + a].values[k] = (s32)lroundf(s[a] * 4096.0f);
				}
			}
			bust_euler_from_matrix(&R, e);
			for (int a = 0; a < 3; a++) {
				s32 *const v = c->channels[3 + 3 * n + a].values;
				f32 x = e[a];
				if (k > 0) {
					x += 4096.0f * roundf(((f32)v[k - 1] - x) / 4096.0f);   /* the turn nearest the last key's */
				}
				v[k] = (s32)lroundf(x);
			}
		}
	}
	for (int i = 0; i < nch; i++) {
		c->channels[i].seed = (s16)c->channels[i].values[0];
	}
	r->an = NULL;
	return true;
}

bool bust_dancer_from_gltf(bust_mesh *const m, bust_anim *const a, bust_gltf const *const g, bust_dancer_gltf_opts const *const o, char *const err, size_t const err_size)
{
	memset(m, 0, sizeof *m);
	memset(a, 0, sizeof *a);
	if (g->node_count <= 0) {
		return fail(err, err_size, "no nodes");   /* the count sizes the rig's arrays */
	}
	rig r;
	memset(&r, 0, sizeof r);
	r.g = g;
	r.unit = o && o->unit > 0 ? o->unit : 1.0f;
	r.skin = -1;
	for (int n = 0; n < g->node_count && r.skin < 0; n++) {
		if (g->node[n].mesh >= 0 && g->node[n].skin >= 0 && g->node[n].skin < g->skin_count) {
			r.skin = g->node[n].skin;
		}
	}
	r.joint = bust_calloc((size_t)g->node_count, sizeof *r.joint);
	r.jparent = bust_calloc((size_t)g->node_count, sizeof *r.jparent);
	r.eng = bust_calloc((size_t)g->node_count, sizeof *r.eng);
	r.chan = bust_calloc((size_t)g->node_count * 3, sizeof *r.chan);
	r.wchan = bust_calloc((size_t)g->node_count, sizeof *r.wchan);
	r.morph_base = bust_calloc((size_t)g->node_count, sizeof *r.morph_base);
	for (int i = 0; r.morph_base && i < g->node_count; i++) {
		r.morph_base[i] = -1;
	}
	bool ok = r.joint && r.jparent && r.eng && r.chan && r.wchan && r.morph_base;
	if (!ok) {
		fail(err, err_size, "out of memory");
	}
	if (ok) {
		if (r.skin >= 0) {
			for (int k = 0; k < g->skin[r.skin].joint_count; k++) {
				r.joint[g->skin[r.skin].joint[k]] = true;
			}
		} else {
			for (int n = 0; n < g->node_count; n++) {
				r.joint[n] = true;
			}
		}
		int root = -1, roots = 0;
		for (int n = 0; n < g->node_count; n++) {
			r.eng[n] = -1;
			int p = g->node[n].parent;
			while (p >= 0 && !r.joint[p]) {
				p = g->node[p].parent;
			}
			r.jparent[n] = p;
			if (r.joint[n] && p < 0) {
				root = n; roots++;
			}
		}
		if (roots != 1) {
			ok = fail(err, err_size, roots ? "the joints have more than one root" : "no root joint");
		}
		if (ok) {
			order(&r, root);
			if (r.count > BUST_MAX_NODES) {
				ok = fail(err, err_size, "more than 128 joints");
			}
		}
	}
	if (ok) {
		m->native = true;
		bust_mesh_generation++;
		m->root_scale = 1.0f;
		m->native_local = bust_calloc((size_t)r.count, sizeof *m->native_local);
		if (!m->native_local || !bust_mesh_nodes_make(m, r.count)) {
			ok = fail(err, err_size, "out of memory");
		}
	}
	if (ok) {
		/* sigma: the root's rest scale (and its ancestors') as one uniform factor, x unit */
		mat4 const M = joint_rel(&r, r.gnode[0]);
		f32 const det = M.m[0][0] * (M.m[1][1] * M.m[2][2] - M.m[1][2] * M.m[2][1]) - M.m[0][1] * (M.m[1][0] * M.m[2][2] - M.m[1][2] * M.m[2][0])
			+ M.m[0][2] * (M.m[1][0] * M.m[2][1] - M.m[1][1] * M.m[2][0]);
		r.sigma = r.unit * cbrtf(fabsf(det) > 1e-12f ? fabsf(det) : 1.0f);
		for (int n = 0; n < r.count; n++) {
			bust_node *const nd = &m->nodes[n];
			nd->index = n;
			int const gp = r.jparent[r.gnode[n]];
			nd->parent = gp >= 0 ? r.eng[gp] : -1;
			nd->sibling = nd->child = nd->root_link = -1;
			nd->instance = -1;
			bust_mesh_link_node(m, n, NULL);   /* the roots are not chained */
			m->walk[m->walk_count++] = n;
		}
		rest_nodes(&r, m);
		ok = build_faces(&r, m, o, err, err_size);
	}
	if (ok) {
		int slot_anim[BUST_DANCER_CLIP_SLOTS];
		for (int s = 0; s < BUST_DANCER_CLIP_SLOTS; s++) {
			slot_anim[s] = o ? o->slot_anim[s] : -1;
		}
		bust_dancer_gltf_slots(g, slot_anim);
		static bust_gltf_animation const rest = { .frames = 1, .rate = 1 };   /* no animations at all: the rest pose */
		bust_gltf_animation const *from[BUST_DANCER_CLIP_SLOTS];
		int events = 0;
		for (int s = 0; s < BUST_DANCER_CLIP_SLOTS; s++) {
			from[s] = slot_anim[s] >= 0 && slot_anim[s] < g->animation_count ? &g->animation[slot_anim[s]] : &rest;
			events += clip_events(from[s]);
		}
		a->clips = bust_calloc(BUST_DANCER_CLIP_SLOTS, sizeof *a->clips);
		a->events = bust_calloc((size_t)events + 1, sizeof *a->events);
		if (!a->clips || !a->events) {
			ok = fail(err, err_size, "out of memory");
		}
		bust_clip_event *ev = a->events;
		for (int s = 0; s < BUST_DANCER_CLIP_SLOTS; s++) {
			if (!ok) {
				break;
			}
			bust_clip *const c = &a->clips[a->clip_count++];
			c->events = ev;
			ev += clip_events(from[s]);
			ok = build_clip(&r, m, c, from[s]);
			if (!ok) {
				fail(err, err_size, "out of memory");
			}
		}
	}
	bust_free(r.joint);
	bust_free(r.jparent);
	bust_free(r.eng);
	bust_free(r.chan);
	bust_free(r.wchan);
	bust_free(r.morph_base);
	if (!ok) {
		bust_mesh_free(m); bust_anim_free(a);
	}
	return ok;
}
