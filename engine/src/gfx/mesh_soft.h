/* mesh_soft.h — a mesh's faces transformed, tested and lit on the processor, for a renderer whose back end takes screen
 * corners (the fixed-function pipeline, ff.h): the work a GPU back end's vertex shader does on the same records
 * (gfx.h "GPU meshes"), in the same integers. .claude/docs/engine/ARCHITECTURE.md "The fixed-function pipeline".
 *
 * A mesh's records (gfx.h bust_mesh_rec, a face each with its corners written out) are turned once into tables of the
 * distinct points and the distinct shades its corners use. A frame then transforms each point once (the console's
 * RTPS, util/gte.h), tests a face on its corners' whole pixels (the winding, the console's size limit) before it takes
 * a place in the frame's order, and lights a shade the first time a drawn face asks for it (model/light.h). The picture
 * is the one the scene's own pass makes of the same faces (app/scene.c emit_face) through bust_gfx_submit.
 *
 * The original's projection alone (BUST_MESH_PROJ_INT): the float one's faces are cut at a near plane, which is the
 * scene's pass's work.
 */
#ifndef BUST_GFX_MESH_SOFT_H
#define BUST_GFX_MESH_SOFT_H

#include "ff.h"
#include "gfx.h"

typedef struct bust_msoft bust_msoft;

/* The tables of `nfaces` records whose nodes are numbered node0 .. node0 + nodes - 1, `faces` their textures (0: the
 * face has none); NULL without memory or past 65,536 distinct points or shades. */
bust_msoft *bust_msoft_create(bust_mesh_rec const *v, bust_mesh_gface const *faces, int nfaces, int node0, int nodes);
void bust_msoft_destroy(bust_msoft *m);

/* A frame's state of the mesh. */
typedef struct {
	s32 const (*node_m)[3][4];   /* every node's matrix in the coprocessor's integers, by the records' node numbers */
	s32 const (*node_l)[3][4];   /* and its light matrix; [0][3] the depth cue's IR0 */
	s16 lcm[3][3];               /* the light's colour matrix and back colour */
	u8 bk[3];
	bool lit;                    /* the light pass runs (BUST_MVTX_LIT corners) */
	int light_model;             /* 0 the original's, 1 SOFT */
	int h, x_shift;              /* the projection distance; what the screen x is moved by */
	u32 colour;                  /* the BUST_MVTX_MESH_COLOUR faces' colour, r | g << 8 | b << 16 */
	f32 sx, sy, y0;              /* the drawing space to the frame's pixels: (x * sx, (y - y0) * sy) */
	bool depths;                 /* a direct corner carries the depth a chip tests it at (ff.h bust_ff_depth), */
	int deeper;                  /* its point's distance and this */
	s32 right, top, bottom;      /* the screen a face is drawn inside (bust_msoft_drawn): x 0 .. right, y top .. bottom */
	bool skip;                   /* a node whose points all lie off one side of it is not projected (bust_msoft_begin) */
} bust_msoft_frame;

/* The frame begins for the mesh: every point transformed. `f`'s tables are read until the frame's faces are drawn. With
 * f->skip, a node whose points' box lies wholly off one side of the frame's screen has its points' distances alone made:
 * every face of it is one bust_msoft_drawn leaves out, and its points' screen places are that side's far end. */
void bust_msoft_begin(bust_msoft *m, bust_msoft_frame const *f);
/* The points the frame's begin did not project. */
int bust_msoft_skipped(bust_msoft const *m);
/* A lit shade's sources: its normal (4096 a unit), the node whose light matrix it is under, and the base colour returned,
 * r | g << 8 | b << 16 with the record's squarings << 24. */
u32 bust_msoft_shade_source(bust_msoft const *m, int shade, s16 n[3], int *node);

/* The frame begins for the mesh's lights alone (a chip transforms its points itself: mesh_chip.h): `f` as
 * bust_msoft_begin's. Then a shade's colour of the frame, r | g << 8 | b << 16 (bust_msoft_shade_colour), the shades'
 * count, whether a shade is a lit one (its colour changes with the frame), and the shade and the point of a face's
 * corner. */
void bust_msoft_light(bust_msoft *m, bust_msoft_frame const *f);
/* After bust_msoft_light, for a mesh a chip transforms: the points of the `n` faces named in `face` transformed as
 * bust_msoft_begin transforms every point, so that those faces are drawn as its faces are (bust_msoft_drawn, the
 * corners). */
void bust_msoft_some(bust_msoft *m, u32 const *face, int n);
u32 bust_msoft_shade_colour(bust_msoft *m, int shade);
int bust_msoft_shades(bust_msoft const *m);
bool bust_msoft_shade_lit(bust_msoft const *m, int shade);
int bust_msoft_face_shade(bust_msoft const *m, int face, int corner);
/* The box of the corners drawn, in the drawing space (the x shift added), and their sums. */
typedef struct {
	s32 x0, y0, x1, y1;
	s32 sum_x, sum_y;
	int corners;   /* 0: nothing drawn, the box is not set */
} bust_msoft_box;

/* Which of the n faces named in `face` (indices under `faces`: one past is skipped) the frame draws: turned to the eye or
 * drawn from both sides, no wider than 1023 nor taller than 511 (the console's GPU drops a larger one), and not wholly
 * outside the frame's screen (bust_msoft_frame: x 0 .. right, y top .. bottom of the drawing space). kept[k] is the place
 * in `face` of the k-th one drawn (kept may be `face` itself's size; k never passes the place read). The drawn corners
 * are added to `box` (NULL: to none). Returns the count. */
int bust_msoft_drawn(bust_msoft const *m, u32 const *face, int n, u32 *kept, bust_msoft_box *box);
/* Each point's SZ3 of the frame begun (0..0xffff: the depth a face is bucketed on), by the point's number, and the
 * number of the point at a face's corner (-1: the mesh has no such face or corner). */
u16 const *bust_msoft_sz(bust_msoft const *m);
int bust_msoft_face_point(bust_msoft const *m, int face, int corner);
/* Its corners for the pipeline: the frame's pixels, the texels, the colours (lit when the frame lights it). `shaded`:
 * the console dithers it (gfx.h bust_poly_shaded). Returns the corners' count. */
int bust_msoft_face(bust_msoft *m, int face, bust_ff_vtx v[4], bool *shaded);
/* The frame's offset is a whole one: bust_msoft_face_whole gives a face's corners on the whole pixels of the drawing
 * space (x, y - y0), which the frame's pixels are sx, sy times (the same face as bust_msoft_face's). */
bool bust_msoft_whole(bust_msoft const *m, f32 *sx, f32 *sy);
int bust_msoft_face_whole(bust_msoft *m, int face, bust_ff_wvtx v[4], bool *shaded);
/* The same corners of the n faces bust_msoft_drawn kept (face[kept[k]]; kept NULL: face[k]), one face after the other in `out` (room for four
 * a face), for the pipeline to keep (ff.h bust_ff_keep: a textured face's carry BUST_FF_KEPT_TEXTURED). at[] and
 * shaded[] are by the face's number: where its corners start in `out`, and bust_msoft_face_whole's `shaded`. Returns
 * the corners written. */
int bust_msoft_corners(bust_msoft *m, u32 const *face, u32 const *kept, int n, bust_ff_wvtx *out, int *at, u8 *shaded);
/* The same corners in a driver's own memory, in the direct form (ff.h bust_ff_keep_direct): each is the corner the
 * driver's `keep` makes of bust_msoft_corners' (the place from d's table, the colour bust_ff_direct_colour's). shaded[]
 * is written in a frame that dithers alone (`dithers`): no other reads it. Returns the corners written. */
int bust_msoft_corners_direct(bust_msoft *m, u32 const *face, u32 const *kept, int n, bust_ff_direct const *d, int *at, u8 *shaded, bool dithers);

#endif
