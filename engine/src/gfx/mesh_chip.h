/* mesh_chip.h — a mesh's faces transformed by the graphics chip itself, under the fixed-function pipeline where its
 * driver can (ff.h, a mesh transformed by the chip); elsewhere mesh_soft.h transforms them on the processor.
 *
 * A mesh's corners are written once into memory the chip reads, each in its node's own space, and its opaque faces are
 * grouped into draws of one node and one material, the corners that are the same to the chip shared: a frame gives the
 * nodes' matrices and draws each group, the chip projecting, testing the faces' winding and keeping a depth a pixel. A
 * face whose corners are of more than one node (a joint's) is drawn with a set of matrices, each corner under its own.
 * What changes with the frame is a lit corner's colour, written again before the draws: the lights stay the
 * processor's (mesh_soft.h bust_msoft_light), or the machine's own pass where its driver has one (ff.h mesh_shades).
 *
 * The picture is not the processor's transform's: a corner is not on a whole pixel, a texture is mapped with the
 * distance, and the faces are ordered by the depth of each pixel instead of the sort. A mesh's opaque faces are drawn
 * together, at the turn of the farthest of them in the frame's order; a semi-transparent face at its own turn, tested and
 * writing no depth.
 *
 * A layer (gfx.h bust_mesh_gface.layer: a floor's tiles, a shadow's pieces) is a mesh whose faces share one place in the
 * frame's order and none of which hides another: the frame's ones are drawn together at that place, a draw a material
 * and a node, tested and writing no depth.
 */
#ifndef BUST_GFX_MESH_CHIP_H
#define BUST_GFX_MESH_CHIP_H

#include "ff.h"
#include "gfx.h"
#include "mesh_soft.h"

typedef struct bust_mchip bust_mchip;

/* A face's material, whether the depth is tested for it (gfx.h bust_mesh_gface.zgroup) and whether it is drawn under
 * the console's mask bit (ff.h bust_ff_state.mask). */
typedef struct {
	u32 texture;
	s16 row;
	u8 blend;
	bool tested;
	bool mask;
} bust_mchip_face;

/* A texture by its id (the renderer's). */
typedef bust_texture const *bust_mchip_texture(void *ctx, u32 id);

/* The mesh of `nfaces` records (gfx.h: the nodes numbered as the frame's tables are) for the chip of `ff`; `soft` the
 * same records' tables (its shades are the lights'). NULL: no memory, or a driver without the chip's transform. */
bust_mchip *bust_mchip_create(bust_ff *ff, bust_msoft const *soft, bust_mesh_rec const *v, bust_mchip_face const *face, int nfaces);
void bust_mchip_destroy(bust_ff *ff, bust_mchip *c);
/* A face's material or test is another from the next frame on. */
void bust_mchip_face_set(bust_mchip *c, int face, bust_mchip_face const *f);
/* The frame begins for the mesh: `f` as bust_msoft_begin's (its tables are read until the frame's draws are made), `v`
 * the records again. The corners that change with the frame are written. */
void bust_mchip_frame(bust_mchip *c, bust_ff *ff, bust_msoft *soft, bust_mesh_rec const *v, bust_msoft_frame const *f);
/* Whether a face is drawn at its own turn (bust_mchip_draw_face: a semi-transparent one) and not with the mesh's opaque
 * faces (bust_mchip_draw). */
bool bust_mchip_face_own(bust_mchip const *c, int face);
/* The faces of the frame begun that take a turn in its order, and their count: those drawn at their own turn, then the
 * frame's handed back that are not among them. */
int bust_mchip_own(bust_mchip const *c, u32 const **faces);
/* From now on the faces a chip cannot draw as the console does are handed back, frame by frame: a face of one node
 * with a corner nearer the eye than the chip's nearest depth (ff.h BUST_FF_NEAR: the chip cuts it there, the console's
 * transform does not) or than half the projection distance (the console's divide stays at 2 from there, behind the eye
 * too: gte.h bust_gte_div); with a corner past the driver's reach from the frame's middle (ff.h bust_ff_caps.mesh_reach:
 * a chip that cuts no face at its drawing space's sides drops it whole) or past the end of the console's coordinates
 * across (the console holds it there); or one that may land larger than the console draws (mesh_soft.h
 * bust_msoft_drawn: the console drops it). Not one the console draws nothing of (all its corners land past one side of
 * the frame). A face handed back is the processor's alone for that frame (mesh_soft.h bust_msoft_some), which draws or
 * drops it as the console does: the chip draws none of it. A face of several nodes is never handed back. `v`: the
 * records. False: no memory, nothing is handed back. */
bool bust_mchip_hand_back(bust_mchip *c, bust_ff const *ff, bust_mesh_rec const *v);
/* Whether a face is handed back in the frame begun. */
bool bust_mchip_face_handed(bust_mchip const *c, int face);
/* Whether the mesh has faces drawn together (bust_mchip_draw), and a distance from the eye none of the frame's corners
 * is past: the farthest node's origin and the corners' farthest from their own. */
bool bust_mchip_grouped(bust_mchip const *c);
f32 bust_mchip_far(bust_mchip const *c);
/* A layer's faces of the frame begun: the `n` numbered in `face` (each one drawn at its own turn by itself,
 * bust_mchip_face_own), drawn by bust_mchip_draw in the mesh's one place. */
void bust_mchip_layer(bust_mchip *c, u32 const *face, int n);
/* The mesh's opaque faces and its layer's, the hidden nodes' left out; and one face at its turn. */
void bust_mchip_draw(bust_mchip *c, bust_ff *ff, bust_mchip_texture *texture, void *ctx);
void bust_mchip_draw_face(bust_mchip *c, bust_ff *ff, int face, bust_mchip_texture *texture, void *ctx);

#endif
