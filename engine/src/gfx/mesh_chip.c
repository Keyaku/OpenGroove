/* mesh_chip.c — a mesh's faces transformed by the graphics chip itself (mesh_chip.h). */
#include "mesh_chip.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "../util/gte.h"
#include "../util/sect.h"

enum {
	JOINTS = 0x8000,        /* in a node's place: the corners are of several nodes, a set of them the low bits */
	SET_NODES = BUST_FF_JOINTS,
	GROUP_CORNERS = 65532,  /* a group's most: its triangles name them in 16 bits */
	LAYER_CLASSES = 64,     /* a layer's draws of a frame at most; the faces past them are drawn one by one */
	CLASS_UNSET = 0xfe,     /* in a face's class: none found for it yet; and none at all (a face drawn by itself) */
	CLASS_NONE = 0xff
};

/* The faces of one node and one material that are drawn together. */
typedef struct {
	u16 fnode;           /* the faces' node: hidden with it */
	u16 mnode;           /* the corners' node (its matrix), or JOINTS and their set */
	u32 texture;
	s16 row;
	u8 flags;            /* BUST_FF_MESH_* */
	bool shaded;
	int first;           /* its first corner */
	int index0, count;   /* its triangles */
} chip_group;

/* A corner whose colour is a lit shade's: its colour word, and the shade's word (its lit number twice, one more for a
 * textured face's). */
typedef struct {
	u32 *to;
	u32 word;
} lit_corner;

/* A corner of the mesh's own colour (gfx.h BUST_MVTX_MESH_COLOUR). */
typedef struct {
	u32 *to;
	bool textured;
} mine_corner;

/* The nodes a group of joints' corners are under: the chip blends a corner between their matrices, whole on its own. */
typedef struct {
	u16 node[SET_NODES];
	int count;
} joint_set;

/* A face as the groups are made from it. */
typedef struct {
	u16 fnode, mnode;
	u8 nverts, flags;   /* BUST_FF_MESH_* */
	bool own, textured;
	u8 cls;             /* a face drawn at its own turn: its class among the layer's */
} chip_face;

/* A layer's faces of one material and one node: the frame's ones of them are a draw. A class has its own part of the
 * indices, with room for the triangles of all its faces, so a frame writes a face's triangles without a count first. */
typedef struct {
	u32 texture;
	s16 row;
	u16 mnode, fnode;
	u8 blend, flags;
	bool mask, textured;
	int room;        /* the corners its faces' triangles name */
	int at, count;   /* its part of `index`, and what the frame's faces fill of it */
} layer_class;

/* A face's place in the corners: by its group, the faces drawn at their own turn last, each in the records' order. */
typedef struct {
	u64 key;
	u32 face;
} face_order;

/* A corner as two of one group are told to be the same: what the chip reads of it, and where its colour comes from. */
typedef struct {
	s16 p[3], u, v;
	u16 node;
	u32 source;   /* a lit shade's word, the mesh's own colour or a colour, by SOURCE_* in the high bits */
} corner_key;

static u32 const SOURCE_LIT = 0x40000000u, SOURCE_MINE = 0x80000000u, SOURCE_MINE_TEXTURED = 0xc0000000u;

/* A corner's place among a group's, by its key's hash: `stamp` the group, so that a group starts with an empty table. */
typedef struct {
	u32 stamp, at;
} weld_slot;

/* The lit shades of one node and one count of squarings, one after the other. */
typedef struct {
	int first, count;
	u16 node;
	u8 sqr;
} shade_run;

/* The ball around a face's corners, in its node's space: its middle and the farthest corner from it. */
typedef struct {
	s16 p[3];
	u16 r;
} face_ball;

/* A few faces of one node that lie together, for the hand-back: their places in `by_node`, the ball around their
 * balls' middles and the largest of their balls. */
typedef struct {
	u16 node;
	int first, count;
	s16 p[3];
	s32 r, face_r;
} hand_node;

/* A lit shade as the runs are made from it. */
typedef struct {
	u32 key;   /* node << 8 | squarings */
	int shade;
} shade_order;

struct bust_mchip {
	bust_ff_dvtx *v;       /* the corners of one node's faces, in the chip's memory: a group's, each one once, then the
	                        * faces' drawn at their own turn, a face's one after the other */
	bust_ff_jvtx *jv;      /* the same for the faces whose corners are of several nodes */
	u16 *index;
	int corners, jcorners; /* the room in each */
	int used, jused;
	int indices, faces;
	bust_mchip_face *face;
	chip_face *cf;
	int *at;               /* a face drawn at its own turn: its first corner, in `v` or in `jv`; a grouped one: where its
	                        * triangles start in `index` (and in `whole`) */
	face_order *order;     /* the faces as they lie in the corners */
	u32 *own;              /* the faces drawn at their own turn */
	int owns;
	chip_group *group;
	int groups;
	lit_corner *lit;
	int lits;
	mine_corner *mine;
	int mines;
	u32 mine_colour;
	bool mine_set;
	joint_set *set;        /* the joints' sets of nodes, and a face's (-1: its corners are of one node) */
	int sets;
	s16 *face_set;
	corner_key *key;       /* the layout's: a group's corners as they are told apart */
	weld_slot *slot;
	u32 slots;             /* a power of two */
	int *lit_shade;        /* the lit shades by node and squarings, and each one's words of the frame */
	u32 *word;
	int lit_shades;
	bust_ff_shade *source; /* the same as a machine's own light pass reads them, and the runs under one node and squarings */
	shade_run *run;
	int runs;
	int *shade_lit;        /* a shade's lit number, or -1 */
	u16 *node;             /* the nodes the corners are under, and the corners' farthest from their node's origin */
	int nodes;
	s32 reach;
	layer_class *cls;      /* a layer's classes, their parts of `index` after the groups' triangles */
	int classes;
	bool classed;          /* every face drawn at its own turn has its class, every class its part */
	bool layered;          /* a layer's faces of the frame are told (bust_mchip_layer) */
	u32 *listed;           /* the frame's ones of no class: drawn one by one */
	int listeds;
	face_ball *ball;       /* each face's ball, where faces are handed back (bust_mchip_hand_back); else NULL */
	u32 *by_node;          /* the faces of one node, a node's after another's and neighbours together, and their lots */
	hand_node *hand_node;
	int hand_nodes;
	u32 *turn;             /* the frame's faces that take a turn: `own`, then the handed back that are not own */
	int turns;
	u16 *whole;            /* the groups' triangles as the layout wrote them: a handed face's are no triangles in `index` */
	u8 *handed;            /* by face: handed back in the frame begun */
	u32 *hand;             /* those faces, and their count */
	int hands;
	f32 reach_x, reach_y;  /* the driver's reach (ff.h bust_ff_caps), 0: none */
	bust_ff_lights *lights; /* the lights each run of shades was last made under by the machine's own pass, and whether it was */
	bool *lights_set;
	bool relit;            /* a shade's word is another than the frame before's: the lit corners are written again */
	bool dirty;            /* the groups are to be made again */
	bool less;             /* a textured face's colour goes one lower (ff.h bust_ff_direct_colour) */
	bust_msoft_frame f;
};

static u64 group_key(chip_face const *const cf, bust_mchip_face const *const f)
{
	return (u64)cf->mnode << 48 | (u64)cf->fnode << 32 | (u64)cf->flags << 27 | (u64)((u32)f->row & 0x7ffu) << 16 | (u64)(f->texture & 0xffffu);
}

static int by_group(void const *const a, void const *const b)
{
	face_order const *const fa = a, *const fb = b;
	if (fa->key != fb->key) {
		return fa->key < fb->key ? -1 : 1;
	}
	return fa->face < fb->face ? -1 : fa->face > fb->face ? 1 : 0;
}

static int by_run(void const *const a, void const *const b)
{
	shade_order const *const sa = a, *const sb = b;
	return sa->key != sb->key ? (sa->key < sb->key ? -1 : 1) : sa->shade - sb->shade;
}

static bool key_same(corner_key const *const a, corner_key const *const b)
{
	return a->p[0] == b->p[0] && a->p[1] == b->p[1] && a->p[2] == b->p[2] && a->u == b->u && a->v == b->v && a->node == b->node && a->source == b->source;
}

static u32 key_hash(corner_key const *const k)
{
	u32 h = (u32)(u16)k->p[0] | (u32)(u16)k->p[1] << 16;
	h = h * 0x9e3779b1u ^ ((u32)(u16)k->p[2] | (u32)(u16)k->u << 16);
	h = h * 0x9e3779b1u ^ ((u32)(u16)k->v | (u32)k->node << 16);
	h = h * 0x9e3779b1u ^ k->source;
	return h * 0x9e3779b1u;
}

/* A corner written where the chip reads it: one node's, or one a set's nodes share (its own the whole weight). */
static u32 *corner_put(bust_mchip *const c, corner_key const *const k, joint_set const *const set, int const at)
{
	if (!set) {
		bust_ff_dvtx *const d = &c->v[at];
		*d = (bust_ff_dvtx){ k->u, k->v, 0xff000000u, (f32)k->p[0], (f32)k->p[1], (f32)k->p[2] };
		return &d->colour;
	}
	bust_ff_jvtx *const d = &c->jv[at];
	*d = (bust_ff_jvtx){ { 0 }, k->u, k->v, 0xff000000u, (f32)k->p[0], (f32)k->p[1], (f32)k->p[2] };
	for (int i = 0; i < set->count; i++) {
		if (set->node[i] == k->node) {
			d->w[i] = BUST_FF_JOINT_WHOLE;
		}
	}
	return &d->colour;
}

/* Where a corner's colour comes from, kept for the frames: a lit shade's word or the mesh's own colour, written every
 * frame, or the shade's own colour, written now. */
static void corner_colour(bust_mchip *const c, bust_msoft *const soft, corner_key const *const k, int const shade, bool const textured, u32 *const to)
{
	if ((k->source & SOURCE_MINE) != 0) {
		c->mine[c->mines++] = (mine_corner){ to, textured };
	} else if ((k->source & SOURCE_LIT) != 0) {
		c->lit[c->lits++] = (lit_corner){ to, k->source & ~SOURCE_LIT };
	} else {
		*to = bust_ff_direct_colour(shade >= 0 ? bust_msoft_shade_colour(soft, shade) : 0, textured && c->less);
	}
}

/* The groups and the corners from the faces' materials: a group's faces share the corners that are the same to the
 * chip, the faces drawn at their own turn keep theirs to themselves. */
static void layout(bust_mchip *const c, bust_msoft *const soft, bust_mesh_rec const *const v)
{
	c->owns = 0;
	for (int i = 0; i < c->faces; i++) {
		bust_mesh_rec const *const r = &v[i];
		chip_face *const cf = &c->cf[i];
		bust_mchip_face const *const f = &c->face[i];
		cf->nverts = r->nverts == 3 ? 3 : 4;
		cf->fnode = (u16)r->node;
		cf->mnode = c->face_set[i] < 0 ? (u16)r->pos[0][3] : (u16)(JOINTS | c->face_set[i]);
		cf->textured = f->texture != 0;
		cf->own = f->blend != BUST_BLEND_OPAQUE || !f->tested;
		cf->cls = cf->own ? CLASS_UNSET : CLASS_NONE;
		cf->flags = (u8)((r->flags & BUST_MVTX_DOUBLE ? 0 : BUST_FF_MESH_CULL) | (r->flags & BUST_MVTX_BIAS ? BUST_FF_MESH_NEARER : 0)
			| (f->tested ? BUST_FF_MESH_WRITE : 0) | (cf->mnode & JOINTS ? BUST_FF_MESH_JOINTS : 0));
		c->order[i] = (face_order){ cf->own ? ~(u64)0 : group_key(cf, f), (u32)i };
		if (cf->own) {
			c->own[c->owns++] = (u32)i;
		}
	}
	qsort(c->order, (size_t)c->faces, sizeof *c->order, by_group);
	c->groups = c->lits = c->mines = c->indices = c->used = c->jused = 0;
	c->classes = 0;
	c->classed = false;
	memset(c->slot, 0, c->slots * sizeof *c->slot);
	c->mine_set = false;
	u64 key = 0;
	chip_group *g = NULL;
	int *n = &c->used;
	for (int o = 0; o < c->faces; o++) {
		int const i = (int)c->order[o].face;
		bust_mesh_rec const *const r = &v[i];
		chip_face const *const cf = &c->cf[i];
		bust_mchip_face const *const f = &c->face[i];
		joint_set const *const set = cf->mnode & JOINTS ? &c->set[cf->mnode & ~JOINTS] : NULL;
		n = set ? &c->jused : &c->used;
		u16 ix[4] = { 0 };
		if (!cf->own) {
			u64 const k = group_key(cf, f);
			if (!g || k != key || *n + cf->nverts - g->first > GROUP_CORNERS) {
				g = &c->group[c->groups++];
				*g = (chip_group){ cf->fnode, cf->mnode, f->texture, f->row, cf->flags, cf->textured, *n, c->indices, 0 };
				key = k;
			}
		} else {
			c->at[i] = *n;
		}
		for (int k = 0; k < cf->nverts; k++) {
			int const si = bust_msoft_face_shade(soft, i, k);
			corner_key ck = { { r->pos[k][0], r->pos[k][1], r->pos[k][2] }, r->uv[k][0], r->uv[k][1], (u16)r->pos[k][3], 0 };
			if (r->flags & BUST_MVTX_MESH_COLOUR) {
				ck.source = cf->textured ? SOURCE_MINE_TEXTURED : SOURCE_MINE;
			} else if (si >= 0 && c->shade_lit[si] >= 0) {
				ck.source = SOURCE_LIT | ((u32)c->shade_lit[si] * 2 + (cf->textured ? 1 : 0));
			} else {
				ck.source = (u32)(si + 1) << 1 | (cf->textured ? 1u : 0u);
			}
			int at = -1;
			u32 slot = 0;
			if (!cf->own) {   /* the same corner of the group, where it has it */
				slot = key_hash(&ck) & (c->slots - 1);
				while (c->slot[slot].stamp == (u32)c->groups) {
					if (key_same(&c->key[c->slot[slot].at - (u32)g->first], &ck)) {
						at = (int)c->slot[slot].at;
						break;
					}
					slot = (slot + 1) & (c->slots - 1);
				}
			}
			if (at < 0) {
				at = (*n)++;
				if (!cf->own) {
					c->slot[slot] = (weld_slot){ (u32)c->groups, (u32)at };
					c->key[at - g->first] = ck;
				}
				corner_colour(c, soft, &ck, si, cf->textured, corner_put(c, &ck, set, at));
			}
			ix[k] = (u16)(cf->own ? 0 : at - g->first);
		}
		if (!cf->own) {
			c->at[i] = c->indices;   /* where its triangles start */
			u16 *const out = &c->index[c->indices];
			out[0] = ix[0]; out[1] = ix[1]; out[2] = ix[2];
			if (cf->nverts == 4) {
				out[3] = ix[0]; out[4] = ix[2]; out[5] = ix[3];
			}
			int const added = cf->nverts == 4 ? 6 : 3;
			c->indices += added;
			g->count += added;
		}
	}
	c->dirty = false;
	bust_log("chip mesh: %d faces (%d at their own turn) in %d groups, %d corners of one node and %d of joints in %d sets; %d lit of %d shades", c->faces,
		c->owns, c->groups, c->used, c->jused, c->sets, c->lits, c->lit_shades);
}

void bust_mchip_destroy(bust_ff *const ff, bust_mchip *const c)
{
	if (!c) {
		return;
	}
	bust_ff_chip_mem_free(ff, c->v);
	bust_ff_chip_mem_free(ff, c->jv);
	bust_ff_chip_mem_free(ff, c->index);
	bust_free(c->face); bust_free(c->cf); bust_free(c->at); bust_free(c->order); bust_free(c->group); bust_free(c->lit); bust_free(c->mine);
	bust_free(c->lit_shade); bust_free(c->word); bust_free(c->shade_lit); bust_free(c->node); bust_free(c->source); bust_free(c->run); bust_free(c->own);
	bust_free(c->set); bust_free(c->face_set); bust_free(c->key); bust_free(c->slot); bust_free(c->listed); bust_free(c->cls);
	bust_free(c->lights); bust_free(c->lights_set);
	bust_free(c->ball); bust_free(c->turn); bust_free(c->handed); bust_free(c->hand); bust_free(c->by_node); bust_free(c->hand_node);
	bust_free(c->whole);
	bust_free(c);
}

/* How many of the nodes a set lacks. */
static int set_lacks(joint_set const *const js, u16 const *const node, int const nodes)
{
	int lacks = 0;
	for (int j = 0; j < nodes; j++) {
		bool has = false;
		for (int q = 0; q < js->count; q++) {
			has = has || js->node[q] == node[j];
		}
		lacks += !has;
	}
	return lacks;
}

/* The joints' sets: a face whose corners are of several nodes takes a set that has them all, else the last one grown
 * by the nodes it lacks where they fit, else a new one. */
static void sets_make(bust_mchip *const c, bust_mesh_rec const *const v)
{
	for (int i = 0; i < c->faces; i++) {
		bust_mesh_rec const *const r = &v[i];
		int const nv = r->nverts == 3 ? 3 : 4;
		u16 node[4];
		int nodes = 0;
		for (int k = 0; k < nv; k++) {
			bool seen = false;
			for (int j = 0; j < nodes; j++) {
				seen = seen || node[j] == (u16)r->pos[k][3];
			}
			if (!seen) {
				node[nodes++] = (u16)r->pos[k][3];
			}
		}
		c->face_set[i] = -1;
		if (nodes < 2) {
			continue;
		}
		int found = -1;
		for (int s = 0; s < c->sets && found < 0; s++) {
			if (set_lacks(&c->set[s], node, nodes) == 0) {
				found = s;
			}
		}
		if (found < 0 && c->sets > 0 && c->set[c->sets - 1].count + set_lacks(&c->set[c->sets - 1], node, nodes) <= SET_NODES) {
			found = c->sets - 1;
		}
		if (found < 0) {
			found = c->sets++;
			c->set[found].count = 0;
		}
		joint_set *const js = &c->set[found];
		for (int j = 0; j < nodes; j++) {
			if (set_lacks(js, &node[j], 1)) {
				js->node[js->count++] = node[j];
			}
		}
		c->face_set[i] = (s16)found;
	}
}

bust_mchip *bust_mchip_create(bust_ff *const ff, bust_msoft const *const soft, bust_mesh_rec const *const v, bust_mchip_face const *const face,
	int const nfaces)
{
	if (!bust_ff_mesh_capable(ff) || !soft || !v || !face || nfaces <= 0 || nfaces >= JOINTS) {
		return NULL;
	}
	bust_mchip *const c = bust_calloc(1, sizeof *c);
	if (!c) {
		return NULL;
	}
	size_t const nf = (size_t)nfaces, shades = (size_t)bust_msoft_shades(soft);
	c->faces = nfaces;
	c->less = true;
	c->set = bust_calloc(nf, sizeof *c->set);
	c->face_set = bust_calloc(nf, sizeof *c->face_set);
	c->node = bust_calloc(BUST_MESH_NODES_MAX, sizeof *c->node);
	if (!c->set || !c->face_set || !c->node) {
		bust_mchip_destroy(ff, c);
		return NULL;
	}
	sets_make(c, v);
	u8 seen[BUST_MESH_NODES_MAX] = { 0 };
	for (int i = 0; i < nfaces; i++) {
		int const nv = v[i].nverts == 3 ? 3 : 4;
		*(c->face_set[i] < 0 ? &c->corners : &c->jcorners) += nv;
		for (int k = 0; k < nv; k++) {
			s32 const far = abs(v[i].pos[k][0]) + abs(v[i].pos[k][1]) + abs(v[i].pos[k][2]);
			c->reach = far > c->reach ? far : c->reach;
			u32 const under = (u32)v[i].pos[k][3];
			if (under < BUST_MESH_NODES_MAX && !seen[under]) {
				seen[under] = 1;
				c->node[c->nodes++] = (u16)under;
			}
		}
	}
	int most = c->corners > c->jcorners ? c->corners : c->jcorners;   /* of a group's corners */
	most = most < 4 ? 4 : most < GROUP_CORNERS ? most : GROUP_CORNERS;
	c->slots = 64;
	while (c->slots < (u32)most * 2) {
		c->slots *= 2;
	}
	size_t const corners = (size_t)(c->corners + c->jcorners);
	c->v = bust_ff_chip_mem(ff, (size_t)(c->corners > 0 ? c->corners : 1) * sizeof *c->v);
	c->jv = bust_ff_chip_mem(ff, (size_t)(c->jcorners > 0 ? c->jcorners : 1) * sizeof *c->jv);
	c->index = bust_ff_chip_mem(ff, nf * 6 * sizeof *c->index);
	c->face = bust_alloc(nf * sizeof *c->face);
	c->cf = bust_calloc(nf, sizeof *c->cf);
	c->at = bust_calloc(nf, sizeof *c->at);
	c->order = bust_calloc(nf, sizeof *c->order);
	c->own = bust_calloc(nf, sizeof *c->own);
	c->listed = bust_calloc(nf, sizeof *c->listed);
	c->cls = bust_calloc(LAYER_CLASSES, sizeof *c->cls);
	c->group = bust_calloc(nf, sizeof *c->group);
	c->lit = bust_calloc(corners, sizeof *c->lit);
	c->mine = bust_calloc(corners, sizeof *c->mine);
	c->key = bust_calloc((size_t)most, sizeof *c->key);
	c->slot = bust_calloc(c->slots, sizeof *c->slot);
	c->lit_shade = bust_calloc(shades ? shades : 1, sizeof *c->lit_shade);
	c->word = bust_calloc(shades ? shades * 2 : 2, sizeof *c->word);
	c->shade_lit = bust_calloc(shades ? shades : 1, sizeof *c->shade_lit);
	c->source = bust_calloc(shades ? shades : 1, sizeof *c->source);
	c->run = bust_calloc(shades ? shades : 1, sizeof *c->run);
	shade_order *const so = bust_calloc(shades ? shades : 1, sizeof *so);
	if (!c->v || !c->jv || !c->index || !c->face || !c->cf || !c->at || !c->order || !c->own || !c->group || !c->lit || !c->mine || !c->key || !c->slot
		|| !c->listed || !c->cls || !c->lit_shade || !c->word || !c->shade_lit || !c->source || !c->run || !so) {
		bust_free(so);
		bust_mchip_destroy(ff, c);
		return NULL;
	}
	memcpy(c->face, face, nf * sizeof *c->face);
	int lit = 0;
	for (int s = 0; s < (int)shades; s++) {
		c->shade_lit[s] = -1;
		if (bust_msoft_shade_lit(soft, s)) {
			s16 n[3];
			int node;
			u32 const base = bust_msoft_shade_source(soft, s, n, &node);
			so[lit++] = (shade_order){ (u32)node << 8 | base >> 24, s };
		}
	}
	qsort(so, (size_t)lit, sizeof *so, by_run);
	for (int i = 0; i < lit; i++) {
		int const s = so[i].shade;
		int node;
		bust_ff_shade *const src = &c->source[i];
		src->base = bust_msoft_shade_source(soft, s, src->n, &node) & 0xffffffu;
		if (!c->runs || so[i].key != so[i - 1].key) {
			c->run[c->runs++] = (shade_run){ i, 0, (u16)node, (u8)(so[i].key & 0xff) };
		}
		c->run[c->runs - 1].count++;
		c->shade_lit[s] = i;
		c->lit_shade[i] = s;
	}
	c->lit_shades = lit;
	bust_free(so);
	c->dirty = true;
	return c;
}

void bust_mchip_face_set(bust_mchip *const c, int const face, bust_mchip_face const *const f)
{
	if (face < 0 || face >= c->faces) {
		return;
	}
	bust_mchip_face *const o = &c->face[face];
	if (o->texture == f->texture && o->row == f->row && o->blend == f->blend && o->tested == f->tested && o->mask == f->mask) {
		return;
	}
	/* a face drawn at its own turn before and after, textured or not as it was: its corners stay, its draw reads the rest */
	bool const own = o->blend != BUST_BLEND_OPAQUE || !o->tested, will = f->blend != BUST_BLEND_OPAQUE || !f->tested;
	bool const kept = !c->dirty && own && will && o->tested == f->tested && (o->texture != 0) == (f->texture != 0);
	*o = *f;
	c->dirty = c->dirty || !kept;
	if (kept) {   /* its class is found again */
		chip_face *const cf = &c->cf[face];
		if (cf->cls < CLASS_UNSET) {
			c->cls[cf->cls].room -= cf->nverts == 4 ? 6 : 3;
		}
		cf->cls = CLASS_UNSET;
		c->classed = false;
	}
}

/* Whether two runs' lights make the same words. */
static bool lights_same(bust_ff_lights const *const a, bust_ff_lights const *const b)
{
	return !memcmp(a->llm, b->llm, sizeof a->llm) && !memcmp(a->lcm, b->lcm, sizeof a->lcm) && !memcmp(a->bk, b->bk, sizeof a->bk)
		&& a->fade == b->fade && a->sqr == b->sqr && a->less == b->less;
}

/* The lit shades' words of the frame. Under the machine's own pass a run of shades whose lights are the frame before's
 * keeps its words (a stage's nodes stand still under lights that seldom change); c->relit says whether any word was
 * made again. */
static void frame_light(bust_mchip *const c, bust_ff *const ff, bust_msoft *const soft, bust_msoft_frame const *const f)
{
	c->relit = true;
	if (f->lit && f->light_model == 0) {   /* the machine's own pass, where it has one: a run a node */
		if (!c->lights && c->runs > 0) {
			c->lights = bust_calloc((size_t)c->runs, sizeof *c->lights);
			c->lights_set = bust_calloc((size_t)c->runs, sizeof *c->lights_set);
			if (!c->lights || !c->lights_set) {
				bust_free(c->lights); bust_free(c->lights_set);
				c->lights = NULL; c->lights_set = NULL;
			}
		}
		bool const kept = c->lights && c->lights_set;
		bool own = true, any = false;
		for (int k = 0; k < c->runs && own; k++) {
			shade_run const *const r = &c->run[k];
			s32 const (*const l)[4] = f->node_l[r->node];
			bust_ff_lights lights = { .fade = l[0][3], .sqr = r->sqr, .less = c->less };
			for (int i = 0; i < 3; i++) {
				for (int j = 0; j < 3; j++) {
					lights.llm[i][j] = (s16)l[i][j];
					lights.lcm[i][j] = f->lcm[i][j];
				}
				lights.bk[i] = f->bk[i];
			}
			if (kept && c->lights_set[k] && lights_same(&c->lights[k], &lights)) {
				continue;
			}
			own = bust_ff_mesh_shades(ff, &lights, &c->source[r->first], r->count, &c->word[2 * r->first]);
			any = true;
			if (kept) {
				c->lights[k] = lights;
				c->lights_set[k] = own;
			}
		}
		if (own) {
			c->relit = any;
			return;
		}
	}
	if (c->lights_set) {
		memset(c->lights_set, 0, (size_t)c->runs * sizeof *c->lights_set);   /* the words below are not the pass's */
	}
	for (int i = 0; i < c->lit_shades; i++) {
		u32 const col = bust_msoft_shade_colour(soft, c->lit_shade[i]);
		c->word[2 * i] = bust_ff_direct_colour(col, false);
		c->word[2 * i + 1] = bust_ff_direct_colour(col, c->less);
	}
}

/* The corners whose colour is the frame's: the lit ones, and those of the mesh's own colour when it changed. */
static void frame_colours(bust_mchip *const c, bust_msoft_frame const *const f)
{
	u32 const *const word = c->word;
	lit_corner const *const lit = c->lit;
	for (int i = 0; c->relit && i < c->lits; i++) {
		*lit[i].to = word[lit[i].word];
	}
	if (c->mines && (!c->mine_set || c->mine_colour != f->colour)) {
		u32 const plain = bust_ff_direct_colour(f->colour, false), under = bust_ff_direct_colour(f->colour, c->less);
		for (int i = 0; i < c->mines; i++) {
			*c->mine[i].to = c->mine[i].textured ? under : plain;
		}
		c->mine_colour = f->colour;
		c->mine_set = true;
	}
}

/* A face's number under its node's (the records' first corner's; SEVERAL for a face of several nodes): in order, a
 * node's faces follow each other and the faces of several nodes come last. */
enum { SEVERAL = 0xffff, CURVE_BITS = 5, HAND_LOT = 16 };

static int by_word(void const *const a, void const *const b)
{
	u32 const x = *(u32 const *)a, y = *(u32 const *)b;
	return (x > y) - (x < y);
}

bool bust_mchip_hand_back(bust_mchip *const c, bust_ff const *const ff, bust_mesh_rec const *const v)
{
	size_t const nf = (size_t)c->faces;
	c->ball = bust_calloc(nf, sizeof *c->ball);
	c->turn = bust_calloc(nf, sizeof *c->turn);
	c->handed = bust_calloc(nf, 1);
	c->hand = bust_calloc(nf, sizeof *c->hand);
	c->by_node = bust_calloc(nf, sizeof *c->by_node);
	c->hand_node = bust_calloc(nf, sizeof *c->hand_node);
	c->whole = bust_calloc(nf * 6, sizeof *c->whole);
	if (!c->ball || !c->turn || !c->handed || !c->hand || !c->by_node || !c->hand_node || !c->whole) {
		bust_free(c->ball); bust_free(c->turn); bust_free(c->handed); bust_free(c->hand); bust_free(c->by_node); bust_free(c->hand_node);
		bust_free(c->whole);
		c->ball = NULL; c->turn = NULL; c->handed = NULL; c->hand = NULL; c->by_node = NULL; c->hand_node = NULL; c->whole = NULL;
		return false;
	}
	if (!c->dirty) {
		memcpy(c->whole, c->index, (size_t)c->indices * sizeof *c->whole);
	}
	bust_ff_caps const caps = bust_ff_capabilities(ff);
	c->reach_x = caps.mesh_reach_x;
	c->reach_y = caps.mesh_reach_y;
	for (int i = 0; i < c->faces; i++) {
		bust_mesh_rec const *const r = &v[i];
		int const n = r->nverts == 3 ? 3 : 4;
		for (int a = 0; a < 3; a++) {
			s32 low = r->pos[0][a], high = r->pos[0][a];
			for (int k = 1; k < n; k++) {
				low = r->pos[k][a] < low ? r->pos[k][a] : low;
				high = r->pos[k][a] > high ? r->pos[k][a] : high;
			}
			c->ball[i].p[a] = (s16)((low + high) / 2);
		}
		f32 far = 0.0f;
		for (int k = 0; k < n; k++) {
			f32 d = 0.0f;
			for (int a = 0; a < 3; a++) {
				f32 const e = (f32)(r->pos[k][a] - c->ball[i].p[a]);
				d += e * e;
			}
			far = d > far ? d : far;
		}
		f32 const reach = sqrtf(far) + 2.0f;   /* the middle's rounding and the root's */
		c->ball[i].r = (u16)(reach > 65535.0f ? 65535.0f : reach);
		c->by_node[i] = (c->face_set[i] < 0 ? (u32)r->pos[0][3] & 0xffffu : (u32)SEVERAL) << 16 | (u32)i;
	}
	qsort(c->by_node, nf, sizeof *c->by_node, by_word);
	/* a node's faces in the order of a curve through their middles (the bits of the three coordinates in turn), so that
	 * the ones that follow each other lie together; then lots of HAND_LOT */
	int single = 0;
	while (single < c->faces && c->by_node[single] >> 16 != SEVERAL) {
		single++;
	}
	for (int first = 0; first < single;) {
		u32 const node = c->by_node[first] >> 16;
		int end = first;
		s32 low[3] = { 32767, 32767, 32767 }, high[3] = { -32768, -32768, -32768 };
		for (; end < single && c->by_node[end] >> 16 == node; end++) {
			face_ball const *const b = &c->ball[c->by_node[end] & 0xffffu];
			for (int a = 0; a < 3; a++) {
				low[a] = b->p[a] < low[a] ? b->p[a] : low[a];
				high[a] = b->p[a] > high[a] ? b->p[a] : high[a];
			}
		}
		for (int i = first; i < end; i++) {
			u32 const face = c->by_node[i] & 0xffffu;
			u32 curve = 0;
			for (int bit = CURVE_BITS - 1; bit >= 0; bit--) {
				for (int a = 0; a < 3; a++) {
					u32 const span = (u32)(high[a] - low[a]) + 1, at = (u32)(c->ball[face].p[a] - low[a]);
					curve = curve << 1 | ((at << CURVE_BITS) / span >> bit & 1);
				}
			}
			c->by_node[i] = curve << 16 | face;
		}
		qsort(&c->by_node[first], (size_t)(end - first), sizeof *c->by_node, by_word);
		for (int i = first; i < end; i++) {
			c->by_node[i] &= 0xffffu;
			if ((i - first) % HAND_LOT == 0) {
				c->hand_node[c->hand_nodes++] = (hand_node){ .node = (u16)node, .first = i };
			}
			c->hand_node[c->hand_nodes - 1].count++;
		}
		first = end;
	}
	for (int i = single; i < c->faces; i++) {
		c->by_node[i] &= 0xffffu;
	}
	for (int k = 0; k < c->hand_nodes; k++) {
		hand_node *const hn = &c->hand_node[k];
		for (int a = 0; a < 3; a++) {
			s32 low = 32767, high = -32768;
			for (int i = 0; i < hn->count; i++) {
				s32 const e = c->ball[c->by_node[hn->first + i]].p[a];
				low = e < low ? e : low;
				high = e > high ? e : high;
			}
			hn->p[a] = (s16)((low + high) / 2);
		}
		f32 far = 0.0f;
		for (int i = 0; i < hn->count; i++) {
			face_ball const *const b = &c->ball[c->by_node[hn->first + i]];
			f32 d = 0.0f;
			for (int a = 0; a < 3; a++) {
				f32 const e = (f32)(b->p[a] - hn->p[a]);
				d += e * e;
			}
			far = d > far ? d : far;
			hn->face_r = b->r > hn->face_r ? b->r : hn->face_r;
		}
		hn->r = (s32)sqrtf(far) + 2;
	}
	return true;
}

static bool hidden(bust_msoft_frame const *f, u32 node);

/* How much longer than in its own space a length is under a node's matrix, at most. The square of that is the largest
 * eigenvalue of the matrix times its transpose, which is at most the largest of that product's rows' sums of sizes: the
 * longest row's square where the rows are at right angles (a turn under the view's stretch of one axis), a little more where
 * they are not. A column's length is no bound: the view stretches a row. */
static f32 node_stretch(s32 const m[3][4])
{
	f32 most = 0.0f;
	for (int i = 0; i < 3; i++) {
		f32 sum = 0.0f;
		for (int j = 0; j < 3; j++) {
			sum += fabsf((f32)m[i][0] * (f32)m[j][0] + (f32)m[i][1] * (f32)m[j][1] + (f32)m[i][2] * (f32)m[j][2]);
		}
		most = sum > most ? sum : most;
	}
	return sqrtf(most) * (1.0f / 4096.0f);
}

/* What a ball before the eye says of the corners inside it, its middle at (x, y, z) and its reach r. */
typedef enum {
	BALL_UNSEEN,   /* the console draws nothing of such a face: every corner lands past one side of the frame */
	BALL_CHIPS,    /* every corner is at the nearest distance or farther and within the reach, and the face is no larger
	                * than the console draws */
	BALL_HANDED    /* a corner may be nearer than the nearest distance or past the reach, or the face may be too large */
} ball_kind;

/* The largest face the console draws, on the screen (mesh_soft.h bust_msoft_drawn), less a margin for the whole pixels
 * its corners are put on: a face that may be larger is the processor's to drop or draw. */
#define LARGE_X (1023.0f - 4.0f)
#define LARGE_Y (511.0f - 4.0f)

/* A margin of pixels past the frame's side, for the console's divide (gte.h bust_gte_div: not an exact quotient). */
#define SIDE_MARGIN 2.0f

/* The frame's measures the balls are held against, from the place the projection puts the eye's axis at (it is not
 * always the frame's middle): the projection distance; how far the frame's farther side is each way, which with the
 * eye makes a plane (x h = side z), and the length of that plane's normal; the same for the reach each way (across: the
 * driver's, from the frame's middle, less what the axis is off it, and never past where the console holds a corner at
 * its coordinates' end, gte.h BUST_GTE_XY_MAX: the chip would put it farther; up and down: the driver's, 0 none: a
 * corner held there is of a face too tall or off the frame); and the nearest distance the chip and the
 * console put a corner at the same place: the chip's nearest depth, or half the projection distance where that is
 * farther. Nearer than half of it the console's divide stays at 2 (gte.h bust_gte_div), behind the eye too: a corner
 * at x lands 2 x from the axis, so a face behind the eye is drawn where the chip draws none, and a corner lands past
 * a side only when it is past the side's plane and 2 x is past the side as well. */
typedef struct {
	f32 h, side_x, side_y, side_x_len, side_y_len, reach_x, reach_y, reach_x_len, reach_y_len, near;
} ball_frame;

/* A point's place along one axis before the eye under a node's matrix (gte.h bust_gte_mac_row), in 32-bit sums where the
 * matrix holds them (`narrow`, bust_gte_narrow's word for the mesh's reach). */
static inline f32 row_at(s32 const row[4], s16 const p[3], bool const narrow)
{
	return (f32)(narrow ? (row[3] + row[0] * p[0] + row[1] * p[1] + row[2] * p[2]) >> 12 : bust_gte_mac_row(row, p[0], p[1], p[2]));
}

/* `r`: the ball's reach; `face_r`: the reach of the largest face inside it (the ball's own, of one face's). A face of
 * reach f whose middle is at (x, z) and whose corners are no nearer than n is no wider on the screen than
 * 2 f (h + x h / z) / n: the bound below takes the worst middle the ball holds. */
static ball_kind ball_of(ball_frame const *const bf, s32 const m[3][4], bool const narrow, s16 const p[3], f32 const r, f32 const face_r)
{
	f32 const z = row_at(m[2], p, narrow);
	f32 const x = fabsf(row_at(m[0], p, narrow)) * bf->h, y = fabsf(row_at(m[1], p, narrow)) * bf->h, rh = r * bf->h;
	if ((x - bf->side_x * z > r * bf->side_x_len && 2.0f * (x - rh) > bf->side_x * bf->h)
		|| (y - bf->side_y * z > r * bf->side_y_len && 2.0f * (y - rh) > bf->side_y * bf->h)) {
		return BALL_UNSEEN;
	}
	f32 const nearest = z - r;
	if (nearest < bf->near || x - bf->reach_x * z > -r * bf->reach_x_len || (bf->reach_y > 0.0f && y - bf->reach_y * z > -r * bf->reach_y_len)) {
		return BALL_HANDED;
	}
	f32 const spread = 2.0f * face_r, slack = (r - face_r) * bf->h + bf->h * nearest, room = nearest * nearest;
	return spread * (slack + x) > LARGE_X * room || spread * (slack + y) > LARGE_Y * room ? BALL_HANDED : BALL_CHIPS;
}

/* The same of a face by its corners themselves (the record's, in its node's space): what its ball could only bound. */
static ball_kind corners_of(ball_frame const *const bf, s32 const m[3][4], bool const narrow, bust_mesh_rec const *const r)
{
	int const n = r->nverts == 3 ? 3 : 4;
	bool near = false, left = true, right = true, above = true, below = true, past = false;
	f32 const half_x = 0.5f * bf->side_x * bf->h, half_y = 0.5f * bf->side_y * bf->h;
	f32 cx[4], cy[4], cz[4];
	for (int k = 0; k < n; k++) {
		f32 const z = row_at(m[2], r->pos[k], narrow), x = row_at(m[0], r->pos[k], narrow) * bf->h, y = row_at(m[1], r->pos[k], narrow) * bf->h;
		cx[k] = x; cy[k] = y; cz[k] = z;
		near = near || z < bf->near;
		left = left && -x > bf->side_x * z && -x > half_x;
		right = right && x > bf->side_x * z && x > half_x;
		above = above && -y > bf->side_y * z && -y > half_y;
		below = below && y > bf->side_y * z && y > half_y;
		past = past || fabsf(x) > bf->reach_x * z || (bf->reach_y > 0.0f && fabsf(y) > bf->reach_y * z);
	}
	if (left || right || above || below) {
		return BALL_UNSEEN;
	}
	if (near || past) {
		return BALL_HANDED;
	}
	/* how wide and tall it lands: every corner is before the eye, where the console's divide is the chip's */
	f32 x0 = cx[0] / cz[0], x1 = x0, y0 = cy[0] / cz[0], y1 = y0;
	for (int k = 1; k < n; k++) {
		f32 const x = cx[k] / cz[k], y = cy[k] / cz[k];
		x0 = x < x0 ? x : x0; x1 = x > x1 ? x : x1;
		y0 = y < y0 ? y : y0; y1 = y > y1 ? y : y1;
	}
	return x1 - x0 > LARGE_X || y1 - y0 > LARGE_Y ? BALL_HANDED : BALL_CHIPS;
}

/* The frame's faces handed back (bust_mchip_hand_back): those whose ball says so (ball_of) and whose corners then say
 * the same (corners_of). A lot of neighbouring faces is asked first, by the ball around all of them: most lots are the
 * chip's whole, or unseen whole. `v`: the records. */
static void frame_hands(bust_mchip *const c, bust_mesh_rec const *const v)
{
	for (int i = 0; i < c->hands; i++) {   /* the frame before's are the chip's again: their triangles back */
		u32 const face = c->hand[i];
		c->handed[face] = 0;
		if (!c->cf[face].own) {
			memcpy(&c->index[c->at[face]], &c->whole[c->at[face]], (size_t)(c->cf[face].nverts == 4 ? 6 : 3) * sizeof *c->index);
		}
	}
	c->hands = 0;
	c->turns = 0;
	if (c->dirty) {
		return;
	}
	bust_msoft_frame const *const f = &c->f;
	f32 const wide = (f32)f->right, tall = (f32)(f->bottom - f->top);
	f32 const axis_x = (f32)(BUST_GTE_OFX + f->x_shift), axis_y = (f32)(BUST_GTE_OFY - f->top);
	f32 const off_x = fabsf(0.5f * wide - axis_x), off_y = fabsf(0.5f * tall - axis_y);
	f32 const h = (f32)f->h, side_x = 0.5f * wide + off_x + SIDE_MARGIN, side_y = 0.5f * tall + off_y + SIDE_MARGIN;
	f32 const held = (f32)(BUST_GTE_XY_MAX - BUST_GTE_OFX) - SIDE_MARGIN, driver_x = c->reach_x * wide - off_x;
	f32 const reach_x = c->reach_x > 0.0f && driver_x < held ? driver_x : held, reach_y = c->reach_y > 0.0f ? c->reach_y * tall - off_y : 0.0f;
	ball_frame const bf = { h, side_x, side_y, sqrtf(h * h + side_x * side_x), sqrtf(h * h + side_y * side_y), reach_x, reach_y,
		sqrtf(h * h + reach_x * reach_x), sqrtf(h * h + reach_y * reach_y), 0.5f * h + 1.0f > BUST_FF_NEAR ? 0.5f * h + 1.0f : BUST_FF_NEAR };
	u32 node = ~0u;
	f32 stretch = 1.0f;
	bool narrow = false;
	for (int k = 0; k < c->hand_nodes; k++) {
		hand_node const *const hn = &c->hand_node[k];
		s32 const (*const m)[4] = f->node_m[hn->node];
		if (hn->node != node) {
			node = hn->node;
			stretch = node_stretch(m);
			narrow = bust_gte_narrow(m, c->reach);
		}
		if (ball_of(&bf, m, narrow, hn->p, (f32)(hn->r + hn->face_r) * stretch, (f32)hn->face_r * stretch) != BALL_HANDED) {
			continue;
		}
		for (int i = 0; i < hn->count; i++) {
			u32 const face = c->by_node[hn->first + i];
			f32 const face_r = (f32)c->ball[face].r * stretch;
			if (!hidden(f, c->cf[face].fnode) && ball_of(&bf, m, narrow, c->ball[face].p, face_r, face_r) == BALL_HANDED
				&& corners_of(&bf, m, narrow, &v[face]) == BALL_HANDED) {
				c->handed[face] = 1;
				c->hand[c->hands++] = face;
				if (!c->cf[face].own) {   /* out of its group's draw: three times one corner is no triangle */
					u16 *const out = &c->index[c->at[face]];
					for (int j = 1; j < (c->cf[face].nverts == 4 ? 6 : 3); j++) {
						out[j] = out[0];
					}
				}
			}
		}
	}
	memcpy(c->turn, c->own, (size_t)c->owns * sizeof *c->turn);
	c->turns = c->owns;
	for (int i = 0; i < c->hands; i++) {
		if (!c->cf[c->hand[i]].own) {
			c->turn[c->turns++] = c->hand[i];
		}
	}
}

void bust_mchip_frame(bust_mchip *const c, bust_ff *const ff, bust_msoft *const soft, bust_mesh_rec const *const v, bust_msoft_frame const *const f)
{
	c->f = *f;
	c->listeds = 0;
	c->layered = false;
	bust_msoft_light(soft, f);
	bool const laid = c->dirty;
	if (c->dirty) {
		layout(c, soft, v);
	}
	if (laid && c->whole) {
		memcpy(c->whole, c->index, (size_t)c->indices * sizeof *c->whole);
	}
	BUST_SECT("chip light", frame_light(c, ff, soft, f));
	c->relit = c->relit || laid;   /* the corners are new ones */
	BUST_SECT("chip colours", frame_colours(c, f));
	if (c->ball) {
		BUST_SECT("chip hands", frame_hands(c, v));
	}
}

int bust_mchip_own(bust_mchip const *const c, u32 const **const faces)
{
	if (c->ball && !c->dirty) {
		*faces = c->turn;
		return c->turns;
	}
	*faces = c->own;
	return c->dirty ? 0 : c->owns;
}

bool bust_mchip_face_handed(bust_mchip const *const c, int const face)
{
	return c->handed && face >= 0 && face < c->faces && c->handed[face] != 0;
}

bool bust_mchip_grouped(bust_mchip const *const c)
{
	return !c->dirty && c->groups > 0;
}

f32 bust_mchip_far(bust_mchip const *const c)
{
	s32 far = 0;
	for (int i = 0; i < c->nodes; i++) {
		s32 const z = c->f.node_m[c->node[i]][2][3] >> 12;
		far = z > far ? z : far;
	}
	return (f32)(far + c->reach);
}

bool bust_mchip_face_own(bust_mchip const *const c, int const face)
{
	return face >= 0 && face < c->faces && c->cf[face].own;
}

/* The frame's view of the mesh: a corner's pixel of the frame from its place before the eye, as the processor's
 * transform puts it there (util/gte.h, mesh_soft.c: the origin, the shift and the offset, then the frame's scale), half
 * a pixel up and left: the coprocessor's integers drop a place's fraction, which is half a pixel on average. */
static bust_ff_view view_of(bust_msoft_frame const *const f)
{
	return (bust_ff_view){ ((f32)BUST_GTE_OFX + (f32)f->x_shift - 0.5f) * f->sx, ((f32)BUST_GTE_OFY - f->y0 - 0.5f) * f->sy, (f32)f->h * f->sx, (f32)f->h * f->sy };
}

static bool hidden(bust_msoft_frame const *const f, u32 const node)
{
	return f->node_l[node][1][3] != 0;
}

/* A group's or a face's matrices given to the chip: its node's, or its set's. */
static void matrices(bust_mchip const *const c, bust_ff *const ff, u32 const mnode)
{
	if (mnode & JOINTS) {
		joint_set const *const set = &c->set[mnode & ~(u32)JOINTS];
		bust_ff_mesh_joints(ff, c->f.node_m, set->node, set->count);
	} else {
		bust_ff_mesh_node(ff, c->f.node_m[mnode]);
	}
}

/* A face's class: the one of its material and its nodes, a new one, or none (the table is full, or 16 bits do not name
 * its corners). `last`: the class found last, looked at first. */
static u8 class_of(bust_mchip *const c, int const face, int *const last)
{
	chip_face const *const cf = &c->cf[face];
	bust_mchip_face const *const f = &c->face[face];
	if (c->at[face] + 3 > 0xffff) {
		return CLASS_NONE;
	}
	for (int k = -1; k < c->classes; k++) {
		int const at = k < 0 ? *last : k;
		layer_class const *const q = &c->cls[at];
		if (at < c->classes && q->texture == f->texture && q->row == f->row && q->mnode == cf->mnode && q->fnode == cf->fnode && q->blend == f->blend
			&& q->flags == cf->flags && q->mask == f->mask) {
			*last = at;
			return (u8)at;
		}
	}
	if (c->classes == LAYER_CLASSES) {
		return CLASS_NONE;
	}
	c->cls[c->classes] = (layer_class){ f->texture, f->row, cf->mnode, cf->fnode, f->blend, cf->flags, f->mask, cf->textured, 0, 0, 0 };
	*last = c->classes;
	return (u8)c->classes++;
}

/* The classes of the faces that have none yet (after a layout: every face drawn at its own turn; after
 * bust_mchip_face_set: the faces changed), and the classes' parts of the indices. A full table is made again once from
 * all the faces, where a class no face is of any more holds a place. */
static void classes_find(bust_mchip *const c)
{
	for (int pass = 0; pass < 2; pass++) {
		int last = 0;
		bool lost = false;
		for (int i = 0; i < c->owns; i++) {
			chip_face *const cf = &c->cf[c->own[i]];
			if (cf->cls != CLASS_UNSET) {
				continue;
			}
			cf->cls = class_of(c, (int)c->own[i], &last);
			if (cf->cls == CLASS_NONE) {
				lost = lost || c->classes == LAYER_CLASSES;
			} else {
				c->cls[cf->cls].room += cf->nverts == 4 ? 6 : 3;
			}
		}
		bool unused = false;
		for (int k = 0; k < c->classes; k++) {
			unused = unused || !c->cls[k].room;
		}
		if (pass || !lost || !unused) {
			break;
		}
		c->classes = 0;
		for (int i = 0; i < c->owns; i++) {
			c->cf[c->own[i]].cls = CLASS_UNSET;
		}
	}
	int at = c->indices;
	for (int k = 0; k < c->classes; k++) {
		c->cls[k].at = at;
		at += c->cls[k].room;
	}
	c->classed = true;
}

void bust_mchip_layer(bust_mchip *const c, u32 const *const face, int const n)
{
	c->listeds = 0;
	c->layered = false;
	if (c->dirty) {
		return;
	}
	if (!c->classed) {
		classes_find(c);
	}
	for (int k = 0; k < c->classes; k++) {
		c->cls[k].count = 0;
	}
	/* a face's corners lie one after the other (bust_mchip.at): its triangles go to its class's part */
	for (int i = 0; i < n; i++) {
		if (face[i] >= (u32)c->faces) {
			continue;
		}
		chip_face const *const cf = &c->cf[face[i]];
		int const corners = cf->nverts == 4 ? 6 : 3;
		layer_class *const q = cf->cls < CLASS_UNSET ? &c->cls[cf->cls] : NULL;
		if (!q || q->count + corners > q->room) {   /* of no class, or told twice */
			if (cf->own) {
				c->listed[c->listeds++] = face[i];
			}
			continue;
		}
		u16 *const out = &c->index[q->at + q->count];
		u16 const a = (u16)c->at[face[i]];
		out[0] = a; out[1] = (u16)(a + 1); out[2] = (u16)(a + 2);
		if (corners == 6) {
			out[3] = a; out[4] = (u16)(a + 2); out[5] = (u16)(a + 3);
		}
		q->count += corners;
	}
	c->layered = true;
}

/* The layer's faces of the frame: a draw a class, then the faces of none. */
static void layer_draw(bust_mchip *const c, bust_ff *const ff, bust_mchip_texture *const texture, void *const ctx)
{
	bust_ff_view const view = view_of(&c->f);
	bust_ff_mesh_view(ff, &view);
	u32 node = ~0u;
	for (int k = 0; k < c->classes; k++) {
		layer_class const *const q = &c->cls[k];
		if (!q->count || hidden(&c->f, q->fnode)) {
			continue;
		}
		bust_texture const *const t = q->texture ? texture(ctx, q->texture) : NULL;
		if (q->texture && !t) {
			continue;
		}
		if (q->mnode != node) {
			node = q->mnode;
			matrices(c, ff, node);
		}
		bust_ff_state const s = { q->texture, q->row < 0 ? 0u : (u32)q->row, q->blend, 0, q->textured, q->mask };
		void const *const first = q->mnode & JOINTS ? (void const *)c->jv : (void const *)c->v;
		bust_ff_mesh_draw(ff, &s, t, first, &c->index[q->at], q->count, q->flags);
	}
	for (int i = 0; i < c->listeds; i++) {
		bust_mchip_draw_face(c, ff, (int)c->listed[i], texture, ctx);
	}
}

void bust_mchip_draw(bust_mchip *const c, bust_ff *const ff, bust_mchip_texture *const texture, void *const ctx)
{
	if (c->dirty) {
		return;
	}
	if (c->layered) {
		layer_draw(c, ff, texture, ctx);
	}
	if (!c->groups) {
		return;
	}
	bust_ff_view const view = view_of(&c->f);
	bust_ff_mesh_view(ff, &view);
	u32 node = ~0u;
	for (int i = 0; i < c->groups; i++) {
		chip_group const *const g = &c->group[i];
		if (hidden(&c->f, g->fnode)) {
			continue;
		}
		bust_texture const *const t = g->texture ? texture(ctx, g->texture) : NULL;
		if (g->texture && !t) {
			continue;
		}
		if (g->mnode != node) {
			node = g->mnode;
			matrices(c, ff, node);
		}
		bust_ff_state const s = { g->texture, g->row < 0 ? 0u : (u32)g->row, BUST_BLEND_OPAQUE, 0, g->shaded, false };
		void const *const first = g->mnode & JOINTS ? (void const *)&c->jv[g->first] : (void const *)&c->v[g->first];
		bust_ff_mesh_draw(ff, &s, t, first, &c->index[g->index0], g->count, g->flags);
	}
}

void bust_mchip_draw_face(bust_mchip *const c, bust_ff *const ff, int const face, bust_mchip_texture *const texture, void *const ctx)
{
	if (c->dirty || face < 0 || face >= c->faces || !c->cf[face].own) {
		return;
	}
	chip_face const *const cf = &c->cf[face];
	bust_mchip_face const *const f = &c->face[face];
	if (hidden(&c->f, cf->fnode)) {
		return;
	}
	bust_texture const *const t = f->texture ? texture(ctx, f->texture) : NULL;
	if (f->texture && !t) {
		return;
	}
	bust_ff_view const view = view_of(&c->f);
	bust_ff_mesh_view(ff, &view);
	matrices(c, ff, cf->mnode);
	bust_ff_state const s = { f->texture, f->row < 0 ? 0u : (u32)f->row, f->blend, 0, cf->textured, f->mask };
	void const *const first = cf->mnode & JOINTS ? (void const *)&c->jv[c->at[face]] : (void const *)&c->v[c->at[face]];
	bust_ff_mesh_draw(ff, &s, t, first, NULL, cf->nverts, cf->flags);
}
