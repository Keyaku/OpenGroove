/* dancer_gltf.h — a dancer's body and clips from a .glb (.claude/docs/engine/CONTENT.md "glTF dancers").
 *
 * The rig is the skin's joints (the first skinned mesh's skin; a file without a skin: every node of the scene, its meshes
 * rigid on their nodes), one engine node per joint in depth-first order from the single root joint. Each node keeps its
 * rest local as the disc's TRS (rest euler, scale x 4096, translation in the trans[1] / trans[2] / extra[0] packing), so
 * the dancer pose path (scene.c bust_actor_apply_pose) poses it as it poses a disc body: node 0's local is the clip's root
 * translation and rotation, every other node its rest translation and scale around the clip's rotation.
 *
 * Units. `unit` is engine model units per glTF unit. The root's ancestors and the root's own rest scale (taken as uniform:
 * the cube root of its determinant) fold into the rig: the root's translation and rotation carry the ancestors', and
 * every length below the root is x unit x that scale (sigma), so the posed body is the glTF scene's x unit.
 *
 * Faces. Every triangle of the skin's meshes, each corner on its heaviest joint (the original's bodies are rigid: a
 * vertex follows one node), placed in that joint's space through its inverse bind matrix; a mesh without a skin is rigid
 * on its nearest joint (itself or an ancestor). A mesh on a node named "shadow..." is a shadow piece: cast on the floor
 * (scene.c), not drawn. With `smooth`, a vertex of several weights (up to 4, the ones over 1/256,
 * renormalised) is a blended vertex instead (model.h bust_blend_node: one per distinct joint and weight set, up to
 * BUST_DANCER_MAX_BLENDS; past that the rest are rigid), its corner in the bind pose's space. The corners' colours are shade records like the disc's (a normal in the
 * joint's space, the material's base colour x the vertex colour, 0x80 = 1.0), lit by the dancer lights; a base-colour
 * texture is the actor's texture `image_tim[image]`, the coordinates in its texels.
 *
 * Clips. An animation becomes a clip with one group per node (node_ids the identity): the root's translation as the 3 root
 * channels (/ 16, scene.c BUST_ROOT_TO_MODEL) and every node's rotation as its euler triple (RotMatrix order, 4096 = 360
 * degrees), sampled at the stored keyframes t = k x rate / 30 s. A joint without a rotation channel keeps its rest
 * rotation. An animation that moves or scales a joint below the root (the hips under an armature's root joint, a stretched
 * bone) also gives the clip every joint's translation and scale (bust_clip.trs_channels), which the pose takes in place of
 * the rest TRS; the disc's clips rotate only. The animation's
 * `extras` give the header: frames (else the duration x 30, rounded), rate (else 1), phase, no_wrap, hold, sync, events.
 */
#ifndef BUST_MODEL_DANCER_GLTF_H
#define BUST_MODEL_DANCER_GLTF_H

#include "../format/gltf.h"
#include "model.h"

/* The clip slots a dancer has (the move tables' clip numbers 0 .. 83; extract_char_anim.CLIP_NAMES). */
enum { BUST_DANCER_CLIP_SLOTS = 84 };
/* The blended vertices a smooth body may have (the distinct joint and weight sets). */
enum { BUST_DANCER_MAX_BLENDS = 8192 };
/* The clip frames per second a glTF animation's times are read at (the original's clip speed). */
#define BUST_DANCER_CLIP_FPS 30.0f

typedef struct {
	f32 unit;                 /* engine model units per glTF unit (0: 1) */
	bool smooth;              /* smooth skinning: a vertex weighted to several joints follows their weighted sum */
	int const *image_tim;     /* per glTF image: the actor's texture slot (-1 none), or NULL */
	int const *image_w, *image_h;
	/* per clip slot: the glTF animation it plays (-1: the slot's default, bust_dancer_gltf_slots) */
	int slot_anim[BUST_DANCER_CLIP_SLOTS];
} bust_dancer_gltf_opts;

/* The slot's label (NEUTRAL, A .. Z, ZZ, ZZZ, the _alt transitions, FINISH1..7, SOLO_<bars>_<class>, WAIT, WALK, ...: the
 * Dance View's move names, .claude/docs/formats/Animations.md "Clip names"), NULL out of range. */
char const *bust_dancer_clip_label(int slot);
/* The slot of an animation's name: "clipNN" or "clipNN_<anything>" is slot NN; else a slot whose label equals the name
 * (case-insensitively); -1 none. */
int bust_dancer_clip_slot(char const *name);
/* Fills slot_anim[] where it is -1: the animation the names give the slot (bust_dancer_clip_slot), else the slot's stand-in
 * (the idle WAIT's, else the first animation's); -1 when the file has no animations. */
void bust_dancer_gltf_slots(bust_gltf const *g, int slot_anim[BUST_DANCER_CLIP_SLOTS]);

/* Builds the dancer: a native mesh with the rig and the faces, and BUST_DANCER_CLIP_SLOTS clips. False (and a message) on a
 * file the rig cannot be made of: no nodes, joints with more than one root, more than BUST_MAX_NODES joints. */
bool bust_dancer_from_gltf(bust_mesh *m, bust_anim *a, bust_gltf const *g, bust_dancer_gltf_opts const *o, char *err, size_t err_size);

/* The euler triple (RotMatrix order: M = Rz Ry Rx, 4096 = 360 degrees) of a rotation matrix's upper 3x3 (columns taken as
 * unit length). */
void bust_euler_from_matrix(mat4 const *r, f32 out[3]);

#endif
