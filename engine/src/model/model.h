/* model.h — character/stage geometry and animation, ported from the
 * disc formats reverse-engineered in the OpenGroove repo.
 *
 * Character mesh (DFS entry0 of P_<code>A2.DFS):
 *   u32 node_count
 *   node_count × 16-byte directory records: {i32 parent, i32 sibling,
 *       i32 child, i32 root_link}
 *   walker command stream (one node per stream entry)
 *
 * Per-node stream state, by type:
 *   0  pure transform            4 + 0x28 bytes
 *   1  geometry (layout below)   layout_size + 0x28
 *   2  cel reference             8 + 0x28
 *   3  indexed block             0x0c + *(state+8)<<3 + 0x28
 *   4  proxy figure              0x4c + (nv + ntri + nquad)<<3 + 0x28
 * Every node ends with a 0x28-byte TRS block:
 *   +0x00 s16 euler[3]   (4096 == 360 deg)
 *   +0x08 s32 scale[3]   (4096 == 1.0)
 *   +0x14 s32 trans[3]
 *   +0x20 s32 extra[2]   (extra[0] is the X translation)
 *
 * Type-1 geometry layout (offsets relative to the node's stream start):
 *   +0x74 u32 vertex count        +0x7c/+0x80 u32 var-record counts
 *   +0x84 u32 export count        +0x88 u32 import count
 *   +0x8c..0xba s16 slot counts (24 slots, strides below)
 *   +0xf0 data block, laid out as: verts, var records, exports, imports, slots
 *
 * Animation (DFS entry1 of P_<code>A2.DFS): a sequence of clip blocks.
 *   clip header: u32 blockSize, u32 hdrlen, u16 keyframes, u8 rate, u8 ngroups,
 *                u8 node_ids[ngroups]
 *   records at +4+hdrlen+4: {u16 len}{s16 seed}{escape-coded deltas}
 *     first 3 records = root translation channels, then ngroups×3 euler channels
 */
#ifndef BUST_MODEL_MODEL_H
#define BUST_MODEL_MODEL_H

#include "../util/bust_a_groove.h"
#include "../util/math.h"

enum {
	BUST_MAX_NODES = 128,
	BUST_MAX_CLIPS = 128,
};
/* A clip's node groups: the disc's clips carry 19; a glTF dancer's one per joint (model/dancer_gltf.h). Channels: 3 root
 * translation channels, then 3 euler channels per group. */
#define BUST_MAX_GROUPS BUST_MAX_NODES
#define BUST_MAX_CHANNELS (3 + 3 * BUST_MAX_GROUPS)
enum {
	BUST_MAX_CLIP_EVENTS = 32,
	BUST_MAX_SYNC = 16,
};

/* ── Mesh ──────────────────────────────────────────────────────────────────── */

typedef struct {
	s16 x, y, z;
} bust_svector;

typedef struct {
	s16 euler[3];
	s32 scale[3];
	s32 trans[3];
	s32 extra[2];
} bust_trs;

typedef struct {
	u8  idx[4];
	u8  uv[8];
	u16 col[4];
	u16 col2[4];
	bool has_uv;
	bool has_col2;
	bool literal_rgb;
	u8  rgb[3];
	u16 flag;
	u8  mode;        /* the semi-transparent flat slots' (0xb8 / 0xba) blend byte: 0 opaque, m >= 1 ABR m - 1 */
} bust_face;

typedef struct {
	u32 vert_off;        /* byte offset of the vertex array in the source blob */
	u32 vert_count;
	u32 export_count;
	u32 import_count;
	u32 *exports;        /* dst_global<<16 | src_local */
	u32 *imports;        /* dst_local<<16 | src_global */
	u32 slot_off[24];    /* per slot: its records' byte offset in the source */
	s16 slot_count[24];  /* and their count */
} bust_geom_layout;

typedef struct {
	s16 nx, ny, nz;
	u32 colour;
	u8 sqr;            /* a shiny record (the second run, node +0x80): the light term is squared this many times (SQR) */
	s16 node;          /* the node whose records hold it: the light pass lights it with that node's light matrix */
} bust_shade_entry;

typedef struct {
	int  index;          /* node index */
	int  parent, sibling, child, root_link;
	int  type;
	int  instance;       /* a type-2 node: the type-1 node whose geometry it draws under its own matrix (its state's
	                      * second word is the offset to it: STRI's walls, nodes 4k..4k+2 draw node 4k+3), else -1 */
	u32  state_off;      /* offset of the node's stream state */
	u32  geom_size;
	u32  matrix_off;     /* state_off + geom_size: the 0x28 TRS block */
	bust_trs trs;
	mat4 world;
} bust_node;

/* A seam-resolved vertex: the node whose vertex array holds it and its index there; node -1 = unresolved. */
typedef struct {
	s32 node;
	s32 local;
} bust_seam_ref;

enum { BUST_SEAM_LOCALS = 256 };   /* face indices are u8 */

/* A face of a native mesh (one built from custom content, model/mesh_gltf.h, model/dancer_gltf.h): a triangle, each corner
 * in its own node's model space (a stage's corners all on the face's node; a dancer's on each vertex's joint). */
typedef struct {
	int node;
	int vnode[3];        /* the node placing each corner */
	vec3 local[3];
	s32 shade[3];        /* the corners' shade records (bust_mesh.shade; lit like a disc body's), or -1: the literal rgb */
	f32 u[3], v[3];      /* texels of the stage TIM `tim` */
	int tim;             /* -1 untextured */
	u8 rgb[3];           /* the face colour (0x80 neutral under a texture) */
	s8 abr;              /* -1 opaque, else the GPU blend */
	bool double_sided;
	bool shadow;         /* a shadow piece (a glTF dancer's mesh on a node named "shadow..."): cast, not drawn */
	bool backmost;       /* drawn at the floor's depth, behind everything but the sky (a stage's floor, script/stage_geometry.h) */
} bust_native_face;

/* A native body's blended vertex (model/dancer_gltf.h, smooth skinning): up to 4 joints with their weights (summing to 1)
 * and bind matrices (the bind pose's space to the joint's, in engine units). A corner on blend k names node node_count + k;
 * its matrix is the weighted sum of the joints' poses after their bind matrices (bust_mesh_blend_poses). */
typedef struct {
	int count;
	int joint[4];
	f32 weight[4];
	mat4 bind[4];
} bust_blend_node;

/* A glTF body's morph target delta (model/dancer_gltf.h): body vertex `vert` (its shade record's index) moves by `d`, in its
 * corner's space, x the weight of target `target`. */
enum { BUST_MAX_MORPHS = 128 };
typedef struct {
	u32 vert;
	u16 target;
	vec3 d;
} bust_morph_delta;

typedef struct {
	u8 const *data;
	size_t size;
	int   node_count;
	/* The arrays an entry of which is a node's (node_count entries each, this one to gacc and the native points' two) are
	 * one block, `nodes` its start: bust_mesh_nodes_make. None while the mesh holds no model (node_count 0). */
	bust_node *nodes;
	bust_geom_layout *layouts;
	int   type1_count;
	/* The walker's visiting order (fcn.80029a74: node, its sibling chain, then its child), each root of the root_link
	 * chain from node 0 in turn. World matrices and the seam tables resolve in this order. */
	int   *walk;
	/* The original's integer chain (fcn.8002dd20): per node the drawn accumulant, node+0x2c after its ScaleMatrix (the
	 * view-less GTE matrix; rest pose). */
	bust_gte_matrix *gworld;
	/* the same before its ScaleMatrix (the children's parent) and the accumulated scale */
	bust_gte_matrix *gcomp;
	s32   (*gacc)[3];
	int   walk_count;
	/* The loader's root placement scale on the root's rotation (the translation always takes BUST_S5_SCALE). */
	f32   root_scale;
	/* Per type-1 node, BUST_SEAM_LOCALS entries: what local slot k (>= the vertex count) imports, resolved through the
	 * export / import tables in walk order (fcn.8002d66c). */
	bust_seam_ref *seam;
	/* global gouraud shade table, concatenated in walk order */
	bust_shade_entry *shade;
	int   shade_count;
	/* A native mesh (custom content): no source blob; the faces are listed, each node's local matrix is kept (TRS is
	 * zero), and a data node (type 3) holds its points. */
	bool  native;
	bust_native_face *native_faces;
	int   native_face_count;
	mat4  *native_local;          /* node_count */
	bust_svector *native_points;  /* all data nodes' points */
	bust_blend_node *native_blend;  /* a smooth-skinned body's blended vertices, named node_count + k */
	int   native_blend_count;
	int   native_shadow_count;    /* the faces that are shadow pieces */
	int   native_vert_count;      /* a glTF body's vertices (its shade records) */
	int   native_morph_count;     /* its morph targets (up to BUST_MAX_MORPHS) */
	f32   native_morph_rest[BUST_MAX_MORPHS];   /* their weights without an animation's (the mesh's or node's) */
	bust_morph_delta *native_morph;
	int   native_morph_delta_count;
	int   *native_point_first, *native_point_count;
} bust_mesh;

/* The loader's default scale @0x800594ec (1536 = 0.375): the root placement's factor on the root's translation and on
 * its rotation. The battle RAM's FRIE stage roots are VIEW x 0.375 (node+0x6c = 2306 / -1536 for VIEW 6150 / -4096),
 * their children's world translations the root's plus 0.375 x their local offsets; the dancers' roots likewise.
 * (tools/mesh/extract_char_mesh.py root_s5 scales the translation only: tools/ref/mesh_ref.py compares in the RAM's
 * frame.) */
#define BUST_S5_SCALE (1536.0f / 4096.0f)

/* Loads a mesh with the roots' rotation scaled by BUST_S5_SCALE. */
bool bust_mesh_load(bust_mesh *m, u8 const *data, size_t size);
/* The same with another root rotation scale. */
bool bust_mesh_load_scaled(bust_mesh *m, u8 const *data, size_t size, f32 root_scale);
/* Empties the mesh: what it holds goes and node_count is 0. */
void bust_mesh_free(bust_mesh *m);
/* A builder's start: the node arrays made for `n` nodes, zeroed, and node_count set. False without memory. */
bool bust_mesh_nodes_make(bust_mesh *m, int n);
/* Node k linked into the tree as a model's loader builds it: its parent's first child, else the last child's sibling; a
 * root (no parent) chained after the root before it through root_link when `last_root` is given (it holds the last
 * root, -1 before the first). */
void bust_mesh_link_node(bust_mesh *m, int k, int *last_root);
/* Resolves face index `i` of type-1 node `node` to the vertex it names: an own vertex below the vertex count, else
 * the seam import. False when it names nothing (the face is dropped, like the extractor's). */
bool bust_mesh_resolve(bust_mesh const *m, int node, int i, int *vnode, int *vlocal);

/* Vertex access for a type-1 node. `i` indexes the node's own vertices. */
bust_svector bust_mesh_vert(bust_mesh const *m, int node, int i);
/* Base colour of shade-table entry `k` (libgpu packed RGB: byte0=R). */
u32 bust_mesh_shade_colour(bust_mesh const *m, int k);
/* Normal of shade-table entry `k`. */
void bust_mesh_shade_normal(bust_mesh const *m, int k, vec3 *out);
/* The record's normal as the disc stores it (4096 = 1.0), for the light pass. */
void bust_mesh_shade_raw(bust_mesh const *m, int k, s32 out[3]);
/* The record's SQR count (0: NCDS; else MVMVA, that many SQR, then CDP). */
/* The node owning shade record k (its light matrix lights it), -1 none. */
int bust_mesh_shade_node(bust_mesh const *m, int k);
int bust_mesh_shade_sqr(bust_mesh const *m, int k);

/* Quad corner attribute ordering: the per-corner attribute arrays (col/col2/uv) are stored in REVERSED order relative to
 * idx (new[k] = old[3-k]). Both modes read the same way. */
typedef enum { BUST_QUAD_CHAR = 0, BUST_QUAD_STAGE = 1 } bust_quad_mode;

/* Iterates the faces of one slot of a type-1 node. Returns face count. */
int bust_mesh_slot_faces_mode(bust_mesh const *m, int node, u32 slot, bust_quad_mode mode,
	bust_face *out, int max);
int bust_mesh_slot_faces(bust_mesh const *m, int node, u32 slot, bust_face *out, int max);

/* ── The face list ─────────────────────────────────────────────────────────── */
/* What the renderer draws of a mesh, before projection: ported from tools/mesh/extract_char_mesh.py (characters) and
 * tools/stage/extract_stage_mesh.py (stages), checked face by face against them by tests/test_ref_mesh.c. */

typedef enum { BUST_FACE_SHADE = 1, BUST_FACE_RGB = 2 } bust_face_colour;

/* Where a face's texture comes from. Characters: the flag's b0 & 0x1f is the material, an index into the dancer's own TIMs
 * (prim_template_build 0x80028148): 0 the atlas, 1 the second TIM (PINK's eyes: their packets sample the page left of
 * the atlas, with that TIM's palette), 2 the third (HIRO's costume B); the CLUT row = the flag's b1 & 0x1f. Stages: the TIM
 * list index = the flag's b0 & 0x1f (out of range: TIM 0, row 0), the row = b1. The UVs are the TIM's own, of either: the
 * same routine adds the TIM's place in its texture page to them for the packets. */
typedef struct {
	bool is_stage;
	u32 char_texture;
	int tim_count;
	u32 const *tim_texture;
	u32 char_texture2;   /* characters: the second TIM (the entry after the atlas), the faces of material 1 */
	u32 char_texture3;   /* characters: the third TIM, the faces of material 2 */
} bust_face_texmap;

typedef struct {
	int node, slot, prim;
	/* 0 = the face; 1 = the gouraud underlay of a character composite slot (0x9c / 0x9e), drawn before its textured
	 * decal (part 0). */
	int part;
	int nverts;
	int vnode[4];      /* the node whose matrix places the corner (seam-resolved) */
	vec3 local[4];     /* the corner in that node's model space */
	vec3 pos[4];       /* pose[vnode] x local (local when bust_mesh_faces has no pose) */
	s32 vrec[4];       /* the corner's vertex record (its byte offset in the mesh's data / 8), -1 none: the same record
	                    * under the same vnode is the same point (scene.c caches its projection) */
	bool textured;
	f32 u[4], v[4];    /* texels, TIM-local */
	int tim;           /* stages: the TIM list index; characters: the material (0 = the atlas); -1 untextured */
	u32 texture;       /* the renderer's texture id */
	u32 clut_row;
	int abr;           /* -1 opaque, else the GPU ABR (the flag's bits 5..7 minus 1; stages only) */
	bust_face_colour colour;
	u16 col[4];        /* BUST_FACE_SHADE: shade-table indices per corner */
	u8 rgb[3];         /* BUST_FACE_RGB: the FT slots' literal colour */
	bool double_sided; /* drawn from both sides (a native mesh's double-sided material) */
	s32 vert[4];       /* a glTF body's vertex per corner (its morph offsets); meaningful only for a body with morph targets */
	bool backmost;     /* drawn at the floor's depth (bust_native_face.backmost) */
	/* the two corners the original's packer buckets the face on (draw_frame's packers, .claude/docs/decomp/d_80029fb0.md: a
	 * triangle on its record's index bytes 1 and 2, a quad on bytes 1 and 3: `(z[a] + z[b]) >> 3`); -1 none (all corners) */
	s8 sort_k[2];
} bust_mesh_face;

typedef void (*bust_mesh_face_fn)(bust_mesh_face const *f, void *user);

/* Calls `fn` for every face of the mesh's type-1 nodes in walk order (nodes with hide[node] set skipped; `hide` may
 * be NULL), with the corners placed by `pose` (one matrix per node). Returns the face count. */
int bust_mesh_faces(bust_mesh const *m, mat4 const *pose, bust_face_texmap const *tm, bool const *hide,
	bust_mesh_face_fn fn, void *user);

/* The highest material (own TIM index) a dancer mesh's textured faces name: 0 when they all draw from the atlas. */
int bust_mesh_char_materials(bust_mesh const *m);

/* The pose entries a mesh's corners name: its nodes, then a native body's blended vertices. */
int bust_mesh_pose_count(bust_mesh const *m);
/* Fills pose[node_count ..] (the blended vertices' matrices) from the nodes' pose[0 .. node_count). */
void bust_mesh_blend_poses(bust_mesh const *m, mat4 *pose);
/* A corner's point under the nodes' pose (pose[0 .. node_count)): pose[vnode] x local, or a blended vertex's weighted sum. */
vec3 bust_mesh_corner_point(bust_mesh const *m, mat4 const *pose, int vnode, vec3 local);

/* Bumped by every mesh load and free: a cache of a mesh's faces (scene.c) made under another generation is stale (the
 * same address may hold another mesh). */
extern u32 bust_mesh_generation;

/* A data node's (type 3) points: its count, and point i's x, y, z and fourth word into out (4 per point, at most `max`
 * points); 0 for another node. Native meshes keep their points apart (the fourth word 0). */
int bust_mesh_points(bust_mesh const *m, int node, s16 *out, int max);

/* The per-node world matrix (rest pose). */
mat4 bust_mesh_world(bust_mesh const *m, int node);
/* The local TRS of a node as a 4x4 (T * R * S with the engine's packing). */
mat4 bust_mesh_local(bust_mesh const *m, int node);
/* One node of the integer chain (fcn.8002dd20) under its parent's gcomp / gacc (the parent's own, or a re-posed one):
 * local = `rot` (NULL: RotMatrix of the rest euler) with T = the TRS translation x the parent's scale >> 12; comp =
 * CompMatrix(parent, local), acc = parent's x the node's scale >> 12, world = comp after ScaleMatrix(acc). The node must
 * have a parent. */
void bust_mesh_gte_child(bust_mesh const *m, int node, bust_gte_matrix const *pcomp, s32 const pacc[3], s16 const (*rot)[3],
	bust_gte_matrix *comp, s32 acc[3], bust_gte_matrix *world);
/* The overlays' hinge (KAPO's panels f_801e2d68, HAM's arms): node `node`'s local rotation rebuilt as RotMatrix(rest
 * euler) then RotMatrixX(angle), under its parent's rest chain, its subtree following; world[q] / set[q] for each node
 * of the subtree. */
void bust_mesh_gte_hinge_x(bust_mesh const *m, int node, s32 angle, bust_gte_matrix world[], bool set[]);
/* The node of root slot `slot` (the root chain from node 0 by `root_link`, the order of the stage context's per-root arrays
 * `+0x14` / `+0x18` / `+0x1c`, .claude/docs/decomp/Functions.md "ctx struct"); -1 past the chain. */
int bust_mesh_root_node(bust_mesh const *m, int slot);

/* ── Animation ─────────────────────────────────────────────────────────────── */

typedef struct {
	s16 seed;
	s32 *values;    /* integrated curve, one per stored keyframe; not wrapped to 16 bits
	                 * (a long euler spin runs past 32767, as the extractor's ints do) */
	int  count;
} bust_channel;

typedef struct { u16 type, frame, arg; } bust_clip_event;

typedef struct {
	u16 keyframes;
	u8  rate;
	u8  ngroups;
	u8 const *node_ids;       /* ngroups: a disc clip's in the bytes bust_anim_load was given */
	int nchannels;
	/* nchannels, owned by the clip (bust_anim_free): a glTF clip's, and a disc clip's once held (bust_clip_hold). NULL for a
	 * disc clip otherwise, whose curves the samplers below make from `packed` while it is played */
	bust_channel *channels;
	u8 const *packed;         /* a disc clip's channel records, in the bytes bust_anim_load was given (they outlive the clip) */
	u32 packed_size;          /* the bytes from there to the data's end */
	u32 serial;               /* its load's number: with `packed`, what its decoded curves are known by */
	/* a glTF clip's moving joints (model/dancer_gltf.h): per group 3 translation channels (model units, the TRS packing's
	 * order x, y, z) then 3 scale channels (4096 = 1.0), 6 x ngroups; NULL for the disc's clips (they only rotate) */
	bust_channel *trs_channels;
	/* a glTF clip's morph target weights (4096 = 1.0), one channel per target of the body; NULL: the rest weights */
	bust_channel *morph_channels;
	int nmorph;
	/* a disc clip's curves in one block, which `channels`' values point into (NULL: each channel owns its values) */
	s32 *values_block;
	/* The clip header's event records (decomp/e_8002f628_dancer_anim.c "clip header"): {type, frame, arg}, type 1 = an action
	 * (the dancer overlay's char_event_a(arg): the hand swaps, hand_swaps.h), 2 = a voice cue, 0x10 = a timed action; `frame`
	 * in the clip's own frames (stored keyframe x rate). The header is found from the clip block: at base + 4 + hdrlen sits a
	 * u32 offset to it, relative to that word (the EXE's 0x80015a68). */
	u8  nevents;
	bust_clip_event *events;   /* nevents, in the anim's `events` */
	bool hold;      /* the header's hold_at_end (+5): the clip clamps at its last frame instead of wrapping (dancer_clip_status bit 1) */
	u16 phase;      /* the header's +0: the wrap test's frame offset (dancer_ctrl_tick: wrapped = (f + phase) % len < (prev + phase) % len) */
	bool no_wrap;   /* the header's +4 non-zero: no wrap test (no rebase, no crossfade restart on a wrap) */
	/* the header's sync points (+2 n, +6 u16 frame[n - 1], 0 = unused): the frames a timed clip's rate is re-fitted to
	 * (dancer_rate_fit 0x800318e4); nsync = n (1: none) */
	u16 nsync;
	u16 sync[BUST_MAX_SYNC];
} bust_clip;

/* dancer_ctrl_tick 0x800320a8..0x800320e8: did the clip wrap between frames `prev` and `cur` (its own frames)? */
bool bust_clip_wrapped(bust_clip const *c, u32 prev, u32 cur);

typedef struct {
	u8 const *data;
	size_t size;
	int  clip_count;
	bust_clip *clips;          /* clip_count */
	bust_clip_event *events;   /* the clips' events, one after the other */
} bust_anim;

/* A disc entry's clips. `data` stays the caller's and is read for as long as the clips are sampled: a clip's curves are
 * decoded from it when the clip is played, a few clips' at a time (model.c "curves"). */
bool bust_anim_load(bust_anim *a, u8 const *data, size_t size);
void bust_anim_free(bust_anim *a);
/* Decodes a disc clip's curves into the clip itself (`channels`), kept until bust_anim_free: for a reader of the curves
 * themselves (a test, a tool). False without memory. */
bool bust_clip_hold(bust_clip *c);
/* The clips' curves decoded so far, counted: a run's measure of how often a clip took another's place. */
u32 bust_anim_curves_made(void);

/* Samples a clip's root translation (model units, absolute) and the euler
 * triple of clip group `gid` at stored keyframe `k` (clamped to the channel's
 * last value). bust_anim_group_euler reads the gid-th channel triple as
 * stored; bust_anim_node_euler resolves `gid` through the clip's node_ids
 * (the channel triple g with node_ids[g] == gid, extract_char_anim.clip_pose)
 * and returns false when the clip does not carry that group. The s16 euler is
 * the s32 channel value mod 65536, the same angle (4096 == 360 deg). */
void bust_anim_root(bust_clip const *c, int k, s32 out[3]);
void bust_anim_group_euler(bust_clip const *c, int gid, int k, s16 out[3]);
bool bust_anim_node_euler(bust_clip const *c, int gid, int k, s16 out[3]);
/* The same at two keyframes, the group looked for once (a pose blends two keys of every node). */
bool bust_anim_node_eulers(bust_clip const *c, int gid, int k0, int k1, s16 out0[3], s16 out1[3]);
/* A glTF clip's translation (model units) and scale (4096 = 1.0) of group `gid` at stored keyframe k; false when the clip
 * carries none (the disc's: the node's rest TRS holds). */
bool bust_anim_node_trs(bust_clip const *c, int gid, int k, s32 t[3], s32 s[3]);

/* ── Character node-group maps ─────────────────────────────────────────────── */
/* Per-character mapping from WorkCel node index to clip group id
 * (0..18), or -1 when the node is not clip-animated. */
s8 const *bust_char_node_map(char const *code, int *count_out);

/* The dancer's model scale (4096 = 1.0): the per-character byte table 0x80055950 (placement init 0x800308a4 -> 0x800321e0,
 * CharStruct + 0x43a8); 131 for an unknown code. */
int bust_char_scale(char const *code);

/* The dancer nodes a battle does not draw by default: the second root's chain (root slot 1), detached by the dancer build
 * (0x80039524) and swapped in only by the clip events (hand_swaps.h). Fills `hide` (node_count entries), returns the count. */
int bust_char_hidden_nodes(bust_mesh const *m, char const *code, bool *hide);

#endif
