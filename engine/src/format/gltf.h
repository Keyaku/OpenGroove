/* gltf.h — a glTF 2.0 binary (.glb) reader for custom content (.claude/docs/engine/CONTENT.md "Custom stages", "glTF dancers").
 *
 * The engine's own reader (no third-party code, libm only): the GLB container (a JSON chunk and one BIN chunk), a small
 * JSON parser, and the parts a stage needs: the node hierarchy (TRS or matrix), triangle meshes (and point primitives,
 * read without faces) with positions, texture
 * coordinates, vertex colours and indices (any accessor component type, normalized or not, strided), materials with a base
 * colour (factor and texture) and alpha mode, and images held in the BIN chunk (a PNG or JPEG's bytes) or named by a
 * relative uri (the caller loads the file); for dancers also normals, skins (joints, inverse bind matrices, each vertex's
 * JOINTS_0 / WEIGHTS_0), morph targets (POSITION deltas, default weights) and animations (translation, rotation, scale
 * and morph weight channels; LINEAR, STEP and CUBICSPLINE samplers; an animation's `extras` clip header). Everything is copied out, so the file can be freed after the load.
 */
#ifndef BUST_FORMAT_GLTF_H
#define BUST_FORMAT_GLTF_H

#include <stdbool.h>
#include <stddef.h>

#include "../util/bust_a_groove.h"

typedef struct {
	char name[64];
	int parent;            /* -1 for a root */
	int mesh;              /* -1 without one */
	int skin;              /* -1 without one */
	int weight_count;      /* the node's own morph weights (over its mesh's), 0 none */
	f32 *weights;
	f32 matrix[16];        /* the local transform, column-major (glTF's order), from the TRS or the matrix */
	f32 t[3], r[4], s[3];  /* the TRS (the matrix's when only a matrix is given: t from it, r identity, s 1) */
} bust_gltf_node;

typedef struct {
	int vertex_count;
	f32 *pos;              /* 3 per vertex */
	f32 *uv;               /* 2 per vertex, or NULL */
	f32 *colour;           /* 4 per vertex (0..1), or NULL */
	f32 *normal;           /* 3 per vertex, or NULL */
	u16 *joints;           /* 4 per vertex (indices into the skin's joints), or NULL */
	f32 *weights;          /* 4 per vertex, or NULL */
	int target_count;      /* morph targets */
	f32 **target_pos;      /* per target: 3 per vertex (POSITION deltas; NULL: none) */
	int index_count;       /* a multiple of 3 (0 for a point primitive) */
	u32 *index;
	int material;          /* -1 for the default */
} bust_gltf_primitive;

typedef struct {
	char name[64];
	int primitive_count;
	bust_gltf_primitive *primitive;
	int weight_count;      /* the morph targets' default weights */
	f32 *weights;
} bust_gltf_mesh;

typedef struct {
	char name[64];
	f32 colour[4];         /* baseColorFactor */
	int image;             /* the base colour texture's image, or -1 */
	int alpha;             /* 0 OPAQUE, 1 MASK, 2 BLEND */
	bool double_sided;
} bust_gltf_material;

typedef struct {
	char uri[256];         /* a relative file name, or "" when the bytes are embedded */
	char mime[32];
	u8 *data;              /* the embedded bytes, or NULL */
	size_t size;
} bust_gltf_image;

typedef struct {
	char name[64];
	int joint_count;
	int *joint;            /* node indices */
	f32 *ibm;              /* 16 per joint, column-major: the inverse bind matrices (identity when the file gives none) */
	int skeleton;          /* -1 when not given */
} bust_gltf_skin;

enum { BUST_GLTF_TRANSLATION, BUST_GLTF_ROTATION, BUST_GLTF_SCALE, BUST_GLTF_WEIGHTS };
enum { BUST_GLTF_LINEAR, BUST_GLTF_STEP, BUST_GLTF_CUBIC };

typedef struct {
	int node, path, interp;
	int key_count, comps;  /* comps: 3, 4 for a rotation (x, y, z, w), the target count for morph weights */
	f32 *time;             /* key_count seconds, ascending */
	f32 *value;            /* key_count x comps; x 3 for CUBICSPLINE (in-tangent, value, out-tangent per key) */
} bust_gltf_channel;

enum {
	BUST_GLTF_MAX_SYNC = 16,
	BUST_GLTF_MAX_EVENTS = 32,
};

typedef struct {
	char name[64];
	int channel_count;
	bust_gltf_channel *channel;   /* the translation, rotation, scale and morph weight channels */
	f32 duration;          /* the last key's time */
	/* `extras` (all optional, -1 when absent): frames (the clip's frame count), rate (frames per stored keyframe), phase,
	 * no_wrap, hold, sync (up to 16 frames), events ([type, frame, arg] records, up to 32) */
	int frames, rate, phase, no_wrap, hold;
	int sync_count;
	u16 sync[BUST_GLTF_MAX_SYNC];
	int event_count;
	u16 event[BUST_GLTF_MAX_EVENTS][3];
} bust_gltf_animation;

typedef struct {
	int node_count, mesh_count, material_count, image_count, skin_count, animation_count;
	bust_gltf_node *node;
	bust_gltf_mesh *mesh;
	bust_gltf_material *material;
	bust_gltf_image *image;
	bust_gltf_skin *skin;
	bust_gltf_animation *animation;
	int scene_root_count;
	int *scene_root;       /* the default scene's root nodes */
} bust_gltf;

/* Reads a .glb; false (and a message in `err`) on a malformed file or an unsupported feature (a primitive other than
 * triangles, an external buffer). */
bool bust_gltf_read(bust_gltf *g, u8 const *data, size_t size, char *err, size_t err_size);
void bust_gltf_free(bust_gltf *g);
/* Channel c at time t (seconds; clamped to its keys) into out (comps values): LINEAR lerps (a rotation by slerp on the
 * shorter arc), STEP holds, CUBICSPLINE is the Hermite spline of the spec; a rotation comes out normalised. */
void bust_gltf_sample(bust_gltf_channel const *c, f32 t, f32 *out);
/* The local matrix (column-major, glTF's order) of a TRS. */
void bust_gltf_trs_matrix(f32 m[16], f32 const t[3], f32 const q[4], f32 const s[3]);

#endif
