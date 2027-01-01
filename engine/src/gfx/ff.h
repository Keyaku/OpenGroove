/* ff.h — the fixed-function pipeline: a frame as runs of faces, each under a state a graphics chip without shaders
 * can set (a handheld console's, an older one's). .claude/docs/engine/ARCHITECTURE.md "The fixed-function pipeline".
 *
 * The renderer's software path stays what it is up to the pixels: the polygons are projected, lit, cut to the clip
 * rectangle and sorted far to near as the console's ordering table is walked (gfx.c). Where that path rasterises them,
 * this layer hands them to a driver instead, in the same order: a polygon is a face of three or four corners (a quad is
 * the two triangles the rasteriser splits it into, 0 1 2 and 0 2 3: a fan), each a screen position, a texel coordinate
 * and a colour (the console's affine mapping: no distance is carried), under a state of the
 * console's own kinds: a palette texture and its row (or a direct-colour one, the last frame, none), one of the
 * hardware's blends, and which texels are drawn.
 *
 * A texel's three kinds. Colour 0 without the STP bit is transparent and never drawn. Of the others, one with the bit
 * set is blended with the frame when its polygon is a semi-transparent one, and one without is painted as it is. A
 * chip tests one condition a pass, so such a polygon over a row that holds both kinds is two runs, the STP-clear
 * texels painted and then the STP-set ones blended, polygon by polygon (the second pass of one may not wait for the
 * first of the next: they may overlap). A row with one kind takes one run, and a driver that tells the kinds apart
 * itself (caps.texel_kinds) is always given one.
 *
 * Consecutive polygons of one state are one run. The layer holds no frame: a run goes to the driver when the state
 * changes or its buffer is full.
 *
 * Kept corners. A mesh's corners can be given once, before the frame is sorted, and its faces then name them by their
 * place (bust_ff_keep, bust_ff_faces_kept): a driver that takes them (`keep`, `run_kept`) writes each corner once, in
 * its chip's own form, and a face in the sorted walk is a draw of corners the chip already holds. For another driver
 * the layer keeps them and gives the same faces as runs of corners.
 *
 * Textures are the renderer's own (format/texture.h: the index plane a byte a texel and the rows of RGB555 entries, or
 * the direct plane); the driver is told when one is made, written to or freed and keeps what its chip draws from.
 */
#ifndef BUST_GFX_FF_H
#define BUST_GFX_FF_H

#include "../format/texture.h"
#include "ff_place.h"
#include "gfx.h"

/* The kinds of texel a run draws (bust_ff_state.texels). */
enum { BUST_FF_CLEAR = 1, BUST_FF_SET = 2 };

/* A corner: its place in the frame's pixels, its texel (the texture's own, unnormalised) and its colour (128 leaves a
 * texel as it is, as on the console). */
typedef struct {
	f32 x, y;
	f32 u, v;
	u8 r, g, b, pad;
	f32 z;   /* its depth for a driver that tests one (bust_ff_depth); 0 the nearest */
} bust_ff_vtx;

/* A corner on a whole pixel of the drawing space, as the console's own transform leaves a mesh's (its screen
 * coordinates are integers), with its texel and colour (r | g << 8 | b << 16): no float between the transform and the
 * chip. The frame's pixels are a scale of that space, given with the face: a face of these is the face of the
 * bust_ff_vtx corners ((f32)x * sx, (f32)y * sy). */
typedef struct {
	s16 x, y;
	s16 u, v;
	u32 rgb;
} bust_ff_wvtx;

/* In a kept corner's place (bust_ff_keep): the corner is in the layer's own store, not the driver's. A place without it
 * (and not -1) is one the driver holds: faces of such corners alone may go through bust_ff_faces_held. */
#define BUST_FF_KEEP_OWN 0x40000000

/* In a kept corner's rgb (bust_ff_keep): its face is textured. A run's state says it for the other corners; a kept one
 * is written before any state, and a chip whose texel times colour is not the console's takes the colour another way
 * then. */
#define BUST_FF_KEPT_TEXTURED 0x01000000u

/* A kept corner in the form a chip that takes floats draws from: its texel as the mesh gives it, its colour the chip's
 * word (0xAABBGGRR), its place on the screen. A driver whose chip reads this form hands out the memory its kept corners
 * live in (`keep_direct`), and the corners' maker writes them there once: nothing is copied between the transform and
 * the chip. */
typedef struct {
	s16 u, v;
	u32 colour;
	f32 x, y, z;
} bust_ff_dvtx;

/* A corner of a mesh the chip transforms that is under one of several nodes' matrices (a joint's face: "A mesh
 * transformed by the chip" below): the direct form after each matrix's share of it, BUST_FF_JOINT_WHOLE its own node's. */
enum { BUST_FF_JOINTS = 8, BUST_FF_JOINT_WHOLE = 128 };
typedef struct {
	u8 w[BUST_FF_JOINTS];
	s16 u, v;
	u32 colour;
	f32 x, y, z;
} bust_ff_jvtx;

/* What the maker of direct corners writes them from (bust_ff_keep_direct). */
typedef struct {
	bust_ff_dvtx *v;                /* room for the corners asked for, where the chip reads them: written, never read */
	bust_ff_places const *places;   /* each whole pixel's place on the screen, for the scale given (ff_place.h) */
	bool textured_less;             /* a textured face's corner colour goes one lower in each channel that is not 0
	                                 * (bust_ff_direct_colour) */
} bust_ff_direct;

/* A direct corner's colour word from r | g << 8 | b << 16, the alpha whole. `less`: one off every channel that is not
 * 0, for a chip whose texel times colour is texel * (colour + 1) / 128 where the console's is texel * colour / 128, so
 * that 128 leaves a texel as it is. */
static inline u32 bust_ff_direct_colour(u32 rgb, bool const less)
{
	if (less) {   /* bit 7 of each byte of `some` says which channels are not 0 */
		u32 const some = (((rgb & 0x7f7f7fu) + 0x7f7f7fu) | rgb) & 0x808080u;
		rgb -= some >> 7;
	}
	return 0xff000000u | rgb;
}

/* ── A mesh transformed by the chip (gfx/mesh_chip.h) ──
 *
 * A chip that transforms corners itself is given a mesh's corners once, in the direct form with the place in the node's
 * own space (bust_ff_dvtx x, y, z), in memory it reads (`chip_mem`). A frame gives the view (`mesh_view`), a node's
 * matrix (`mesh_node`) and draws of those corners under a state (`mesh_draw`); the chip keeps a depth for each pixel,
 * which the mesh's opaque faces write and every later draw is tested against (a corner of a run carries its own,
 * bust_ff_vtx.z, a direct corner bust_ff_dvtx.z). A face whose corners are of several nodes is drawn from corners that
 * name their node among a set of matrices (bust_ff_jvtx, `mesh_joints`). */

/* The view the chip projects with: a corner at (x, y, z) from the eye lands on the frame's pixel
 * (cx + kx * x / z, cy + ky * y / z). */
typedef struct {
	f32 cx, cy, kx, ky;
} bust_ff_view;

/* The distance from the eye the depth is nearest at (nothing nearer is drawn), and the depth of a distance: 0 at
 * BUST_FF_NEAR, 65535 at the farthest, as the chip's own divide gives it. */
#define BUST_FF_NEAR 192.0f
static inline f32 bust_ff_depth(f32 const distance)
{
	return distance > BUST_FF_NEAR ? 65535.0f * (1.0f - BUST_FF_NEAR / distance) : 0.0f;
}

/* A lit shade as a machine's own light pass reads it (bust_ff_driver.mesh_shades): the normal (4096 a unit) and the base
 * colour, r | g << 8 | b << 16. */
typedef struct {
	s16 n[3], spare;
	u32 base;
} bust_ff_shade;

/* The lights a run of shades is under (model/light.h, the original's model): the node's light matrix, the colour matrix
 * and the back colour, the node's depth cue (IR0, 4096 the whole) and the shades' squarings. */
typedef struct {
	s16 llm[3][3], lcm[3][3];
	u8 bk[3];
	s32 fade;
	int sqr;
	bool less;   /* a shade's second word goes one lower (bust_ff_direct_colour) */
} bust_ff_lights;

/* How a mesh's draw is made (bust_ff_driver.mesh_draw). */
enum {
	BUST_FF_MESH_CULL = 1,     /* a face turned away from the eye is not drawn */
	BUST_FF_MESH_WRITE = 2,    /* its pixels' depths are written */
	BUST_FF_MESH_NEARER = 4,   /* a few steps of depth nearer: a decal over its underlay */
	BUST_FF_MESH_JOINTS = 8    /* its corners are bust_ff_jvtx, under the matrices mesh_joints gave */
};

typedef struct {
	u32 texture;   /* 0 none, BUST_GFX_FRAME_TEXTURE the last frame, else a texture's id */
	u32 row;       /* an indexed texture's palette row */
	u8 blend;      /* bust_blend: how the run meets the frame. An untextured run: every pixel. A textured one: its STP-set
	                * texels (the STP-clear ones are painted whatever the blend). BUST_BLEND_OPAQUE: nothing is blended */
	u8 texels;     /* a textured run: BUST_FF_CLEAR, BUST_FF_SET or both, the kinds drawn; 0 on an untextured one */
	bool shaded;   /* the console dithers it when dithering is on (gfx.h bust_poly_shaded); false in a frame without it */
	bool mask;     /* the console's mask bit, set and checked: a pixel a masked run drew this frame is skipped */
} bust_ff_state;

typedef struct {
	bool texel_kinds;   /* a run of both kinds is drawn in one go, each texel by its own bit */
	bool nibble_planes; /* it draws an indexed texture from a plane of four bits a texel (texture.h bust_texture.nib), read
	                     * where it lies: the renderer holds a plane of 16 colours that way and no other */
	u16 texture_max;    /* a texture's most texels a side (0: any size): a larger one is not given, its polygons are dropped */
	u16 screen_w, screen_h;   /* the screen the driver shows its frames on (0: none, its frames are only read back) */
	u16 screen_hz;      /* that screen's blanks a second, when its rate is fixed and the driver counts them (`blank`); else 0 */
	/* A chip that transforms meshes and drops a face whole when a corner lands outside its drawing space: how far from
	 * the frame's middle a corner may land, in the frame's widths and in its heights (0: any distance, the chip cuts a
	 * face at its drawing space's sides or has none). */
	f32 mesh_reach_x, mesh_reach_y;
} bust_ff_caps;

/* A frame as a driver begins it. */
typedef struct {
	int w, h;       /* its pixels: the runs' corners are in them */
	u32 clear;      /* the colour it starts as, 0xRRGGBB */
	bool console;   /* the console's colour: a channel is cut to its five high bits */
	bool dither;    /* with `console` only: the console's 4 x 4 dither is on its shaded runs (bust_ff_state.shaded) */
	/* Where it goes on the driver's screen, the corners scaled into the rectangle (bust_ff_set_picture; the layer's, not
	 * read from what bust_ff_begin is given). pw 0: none was set, the driver's choice (centred, a pixel a pixel). */
	int px, py, pw, ph;
	/* A 2D screen's (bust_ff_set_flat): no mesh is drawn in it, and it may be wider than where it goes. A driver may
	 * then draw it at its own size and shrink the finished picture, so no column of its lettering is skipped. */
	bool flat;
} bust_ff_frame;

/* A chip's driver. `texture`: id's texture made or sent whole again (t NULL: freed). `texels`: a block of one
 * rewritten. `palette`: a row's entries changed. `texture_read`: id's index plane, where the driver holds a copy of its
 * own of it (one it could not read where the renderer holds it), as the renderer's bytes into out, w x h of them; out
 * NULL: whether it holds one. The renderer then need not hold the plane (gfx.c tex_give_up). `begin`: a frame, cleared. `run`: `faces` faces under s, face i's
 * nverts[i] corners (3, or a quad's 4: the triangles 0 1 2 and 0 2 3) one after the other in v, `count` in all.
 * `run_whole`: the same of corners on whole pixels of a space the frame's pixels are sx, sy times (NULL: the layer gives
 * such a run to `run`, its corners turned). `keep`: `count` such corners of the frame begun, written once for the faces
 * that will name them: the first one's place (corner i at place + i), or -1 (no room: the layer keeps them). `run_kept`:
 * `faces` faces under s, face i's nverts[i] corners kept from place at[i] on (both or neither; never of the last frame's
 * texture). `keep_direct`: room for `count` kept corners in the direct form (bust_ff_dvtx), for the caller to write, with
 * what it writes them from: the first one's place as `keep` gives it, or -1; `keep_trim`: of the corners last asked for
 * that way the first `used` alone were written (both or neither, with `run_kept`). `material`: the state s (one of a
 * run, never of the last frame's texture) made ready under the number `slot` (below BUST_FF_MATERIALS; a number given
 * again replaces what it stood for), false when its runs cannot be drawn; `run_material`: a `run_kept` under the state
 * of that number (both or neither, with `run_kept`). `end`: the
 * frame's polygons are done (runs of the 2D parts painted over them may follow until the next begin). `picture`: a
 * picture made elsewhere (a still, a movie's), w x h of 0xffRRGGBB placed as a frame of its size, which the next show puts
 * on the screen in the frame's place; the frame itself (what `read` gives, the last frame's texels) is not touched.
 * `read`: the frame as drawn so far into out, w x h of the last begin, 0xffRRGGBB (a shot, a test). `show`: the frame on
 * the screen, or the picture given since the last show: at once (`blanks` 0), or at a blank of the screen, the next one
 * and the `blanks`-th after the last show's at the soonest (a driver that does not count them: the next one). `queue`:
 * the same at a blank (`blanks` 1 or more) without the wait for it, by a driver that puts a finished frame up by itself
 * while the next is drawn elsewhere (its `begin` waits where it has nowhere to draw); false, and nothing done, where it
 * cannot. `blank`: the count of the screen's blanks, after the next one's start when `wait` (caps.screen_hz): the
 * first to begin since the driver last looked at the count, so at once when one has. `shows`: the blanks at which the
 * frames and pictures that went up since the last call did, the oldest first, `max` at most; their count. `close`: the driver's end (self is freed). Any may be NULL. */
typedef struct {
	void *self;
	bust_ff_caps caps;
	void (*texture)(void *self, u32 id, bust_texture const *t);
	void (*texels)(void *self, u32 id, bust_texture const *t, int x, int y, int w, int h);
	void (*palette)(void *self, u32 id, bust_texture const *t, u32 row);
	bool (*texture_read)(void *self, u32 id, u8 *out);
	void (*begin)(void *self, bust_ff_frame const *frame);
	void (*run)(void *self, bust_ff_state const *s, bust_ff_vtx const *v, int count, u8 const *nverts, int faces);
	void (*run_whole)(void *self, bust_ff_state const *s, bust_ff_wvtx const *v, int count, u8 const *nverts, int faces, f32 sx, f32 sy);
	int (*keep)(void *self, bust_ff_wvtx const *v, int count, f32 sx, f32 sy);
	int (*keep_direct)(void *self, int count, f32 sx, f32 sy, bust_ff_direct *out);
	void (*keep_trim)(void *self, int used);
	void (*run_kept)(void *self, bust_ff_state const *s, int const *at, u8 const *nverts, int faces);
	bool (*material)(void *self, int slot, bust_ff_state const *s);
	void (*run_material)(void *self, int slot, int const *at, u8 const *nverts, int faces);
	void (*end)(void *self);
	/* the chip's own transform (above): memory the chip reads, `bytes` from a 16-byte boundary, written through the
	 * pointer given (NULL: none); the view of the next mesh draws; a node's matrix in the coprocessor's integers
	 * (util/gte.h) for the next draws; `count` corners from `first` under s as triangles, through `index` (16-bit, from
	 * `first`) or, where it is NULL, the 3 or 4 corners themselves (a quad a fan) */
	void *(*chip_mem)(void *self, size_t bytes);
	void (*chip_mem_free)(void *self, void *mem);
	void (*mesh_view)(void *self, bust_ff_view const *view);
	void (*mesh_node)(void *self, s32 const m[3][4]);
	void (*mesh_draw)(void *self, bust_ff_state const *s, void const *first, u16 const *index, int count, u32 flags);
	/* the matrices of the next draws of joints' corners: `count` (BUST_FF_JOINTS at most) of the table's, by number */
	void (*mesh_joints)(void *self, s32 const (*node_m)[3][4], u16 const *node, int count);
	/* NULL, or the machine's own light pass: `count` shades' colours under l, two words each (bust_ff_direct_colour
	 * without and with l->less), a channel within one level of model/light.h's */
	void (*mesh_shades)(void *self, bust_ff_lights const *l, bust_ff_shade const *shade, int count, u32 *words);
	void (*picture)(void *self, bust_ff_frame const *frame, u32 const *pixels);
	void (*read)(void *self, u32 *out);
	void (*show)(void *self, int blanks);
	bool (*queue)(void *self, int blanks);
	u32 (*blank)(void *self, bool wait);
	int (*shows)(void *self, u32 *blank, int max);
	void (*close)(void *self);
} bust_ff_driver;

/* A frame's counts (bust_ff_stats: the last finished frame's). */
typedef struct {
	int polys;       /* polygons given */
	int runs;        /* runs handed to the driver */
	int vertices;    /* their corners: three a triangle, four a quad */
	int split;       /* polygons given as two runs */
	int too_large;   /* polygons dropped: their texture is past the driver's size */
} bust_ff_counts;

typedef struct bust_ff bust_ff;

/* The layer over a driver (copied); NULL out of memory (the driver is not closed). */
bust_ff *bust_ff_create(bust_ff_driver const *driver);
/* The layer's end, and the driver's (its `close`). */
void bust_ff_destroy(bust_ff *f);
bust_ff_caps bust_ff_capabilities(bust_ff const *f);

/* A frame begun: its size, clear colour and colour options from `frame`, its place on the screen from bust_ff_set_picture. */
void bust_ff_begin(bust_ff *f, bust_ff_frame const *frame);
/* A polygon, in the painter's order; t its texture (NULL: untextured, or the last frame for BUST_GFX_FRAME_TEXTURE). */
void bust_ff_poly(bust_ff *f, bust_poly const *p, bust_texture const *t);
/* The same for a face whose corners are already the frame's (a mesh's, transformed by the renderer: mesh_soft.h): nverts
 * (3 or 4) corners in v under `state`, of which the texture, the palette row asked for, the blend, `shaded` and `mask`
 * are read (the kinds of texel are the layer's to work out). */
void bust_ff_face(bust_ff *f, bust_ff_state const *state, bust_ff_vtx const *v, int nverts, bust_texture const *t);
/* The same face with its corners on whole pixels of a space the frame's pixels are sx, sy times. Faces of the two kinds
 * do not share a run, nor faces of two scales. */
void bust_ff_face_whole(bust_ff *f, bust_ff_state const *state, bust_ff_wvtx const *v, int nverts, bust_texture const *t, f32 sx, f32 sy);
/* Corners kept for the frame begun, on whole pixels of a space the frame's pixels are sx, sy times, for faces given later
 * by bust_ff_faces_kept (a mesh's drawn faces, before the frame is sorted). bust_ff_keep_room: memory for up to `count`
 * of them to write (NULL: none), good until the next call of the layer. bust_ff_keep: the first `count` written there
 * are kept; the place of the first (corner i's is place + i) until the frame's end, or -1 (none kept). A corner of a
 * textured face carries BUST_FF_KEPT_TEXTURED. */
bust_ff_wvtx *bust_ff_keep_room(bust_ff *f, int count);
int bust_ff_keep(bust_ff *f, int count, f32 sx, f32 sy);
/* The same kept corners written by the caller in the driver's own memory, in the direct form, where the driver has it
 * (its `keep_direct`): room for up to `count` and what to write them from in *out; the place of the first, or -1 (the
 * driver takes none this way, or has no room: bust_ff_keep_room). bust_ff_keep_direct_end: the first `used` of them were
 * written and are kept; nothing else of the layer is called between the two. */
int bust_ff_keep_direct(bust_ff *f, int count, f32 sx, f32 sy, bust_ff_direct *out);
void bust_ff_keep_direct_end(bust_ff *f, int used);
/* Faces of kept corners that share a state and follow each other in the frame's order: face i's nverts[i] (3 or 4)
 * corners from place at[i] on, under `state` as bust_ff_face_whole's (not the last frame's texture); sx, sy as they were
 * kept. The faces the driver holds are given to it as one run. */
void bust_ff_faces_kept(bust_ff *f, bust_ff_state const *state, int const *at, u8 const *nverts, int faces, bust_texture const *t, f32 sx, f32 sy);
/* The same for faces whose corners the driver holds, every one (no place of at[] is -1 or carries BUST_FF_KEEP_OWN;
 * nverts[] 3 or 4), `corners` their corners' count: nothing of a face is looked at here, and they are the driver's one
 * run where their state is one. */
void bust_ff_faces_held(bust_ff *f, bust_ff_state const *state, int const *at, u8 const *nverts, int faces, int corners, bust_texture const *t);
/* A state made ready once for the runs of held faces under it: a frame's faces are of a few materials that take turns
 * in its order, and a run under a ready one costs neither the state's resolution nor the driver's comparison of each
 * part of it. bust_ff_material: the number of `state` over t made ready (the driver's `material`), or -1: its faces go
 * through bust_ff_faces_held (a driver without `material` and `run_material`, the last frame's texture, a state that is
 * not one run, or the most there are). A number stands until bust_ff_materials gives another value (a frame begun, a
 * texture or a palette changed): the caller then asks again. bust_ff_faces_material: faces as bust_ff_faces_held's
 * under the ready state `slot`. */
enum { BUST_FF_MATERIALS = 256 };
u32 bust_ff_materials(bust_ff const *f);
int bust_ff_material(bust_ff *f, bust_ff_state const *state, bust_texture const *t);
void bust_ff_faces_material(bust_ff *f, int slot, int const *at, u8 const *nverts, int faces, int corners);
/* The chip's own transform (above), where the driver has all of it: its memory, the view, a node's matrix, and `count`
 * corners drawn under `state` over t (the runs the state comes to, one draw each; what is held goes first). */
bool bust_ff_mesh_capable(bust_ff const *f);
void *bust_ff_chip_mem(bust_ff *f, size_t bytes);
void bust_ff_chip_mem_free(bust_ff *f, void *mem);
void bust_ff_mesh_view(bust_ff *f, bust_ff_view const *view);
void bust_ff_mesh_node(bust_ff *f, s32 const m[3][4]);
void bust_ff_mesh_joints(bust_ff *f, s32 const (*node_m)[3][4], u16 const *node, int count);
void bust_ff_mesh_draw(bust_ff *f, bust_ff_state const *state, bust_texture const *t, void const *first, u16 const *index, int count, u32 flags);
/* The driver's own light pass on a run of shades (bust_ff_driver.mesh_shades); false: it has none, nothing written. */
bool bust_ff_mesh_shades(bust_ff *f, bust_ff_lights const *l, bust_ff_shade const *shade, int count, u32 *words);
/* The depth of the polygons given from now on (bust_ff_poly: each corner's bust_ff_vtx.z). */
void bust_ff_set_depth(bust_ff *f, f32 z);
/* The frame's polygons are done (the driver's `end`). The 2D parts painted over them (the rectangles of the HUD) still
 * come as polygons until the next begin: bust_ff_flush sends what is held before the frame is read. */
void bust_ff_end(bust_ff *f);
void bust_ff_flush(bust_ff *f);
/* The frame's pixels from the driver (its `read`), what is held sent first; false without one (out untouched). */
bool bust_ff_read(bust_ff *f, u32 *out);

/* Where the frames go on the driver's screen (caps.screen_w x screen_h), from the next begin or picture: a rectangle the
 * frame is scaled into. w or h 0: none, the driver's choice. */
void bust_ff_set_picture(bust_ff *f, int x, int y, int w, int h);
/* The frames from the next begin on are 2D screens' (bust_ff_frame.flat), or a picture with the stage in it. */
void bust_ff_set_flat(bust_ff *f, bool flat);
/* A picture made outside the renderer (w x h of 0xffRRGGBB) for the next show, which puts it on the screen in the frame's
 * place, in the colour of the last frame begun. The frame is left as it is: what is read back and what the next frame's
 * polygons of the last frame draw from. False when the driver takes none. */
bool bust_ff_picture(bust_ff *f, u32 const *pixels, int w, int h);
/* The frame, or the picture given since the last one, on the driver's screen (its `show`), what is held sent first. */
void bust_ff_show(bust_ff *f, int blanks);
/* The same at a blank of the screen (`blanks` 1 or more), without the wait for it, where the driver puts a finished
 * frame up by itself (its `queue`); false: it does not, and nothing was done. */
bool bust_ff_queue(bust_ff *f, int blanks);
/* The driver's count of its screen's blanks into *count (its `blank`); false when it counts none. */
bool bust_ff_blank(bust_ff *f, bool wait, u32 *count);
/* The blanks at which what went up since the last call did (the driver's `shows`), `max` at most; their count. */
int bust_ff_shows(bust_ff *f, u32 *blank, int max);

/* The textures' changes, passed on to the driver (the layer forgets what it knew of the texture's kinds of texel). A
 * texture past the driver's size is given as freed. */
void bust_ff_texture(bust_ff *f, u32 id, bust_texture const *t);
void bust_ff_texels(bust_ff *f, u32 id, bust_texture const *t, int x, int y, int w, int h);
void bust_ff_palette(bust_ff *f, u32 id, bust_texture const *t, u32 row);
/* The driver's own copy of id's index plane as the renderer's bytes (the driver's `texture_read`); false: it holds none. */
bool bust_ff_texture_read(bust_ff *f, u32 id, u8 *out);

bust_ff_counts bust_ff_stats(bust_ff const *f);

/* The kinds of texel (BUST_FF_CLEAR | BUST_FF_SET) among a palette row's 256 entries, and in a direct plane (the plane's
 * alpha: 0 transparent, 254 the bit set, 255 clear). */
int bust_ff_row_kinds(u16 const *row);
int bust_ff_direct_kinds(u8 const *rgba, size_t texels);

/* For a chip that tests a texel's alpha: a palette row's 256 entries, and `texels` of a direct plane, as words of 8888
 * (0xAABBGGRR) whose alpha says the texel's kind: 0 transparent, BUST_FF_ALPHA_SET the STP bit set, BUST_FF_ALPHA_CLEAR
 * clear. A run of one kind is then an alpha test for equality, a run of both one for more than 0. */
enum { BUST_FF_ALPHA_SET = 128, BUST_FF_ALPHA_CLEAR = 255 };
void bust_ff_row_8888(u16 const *row, u32 *out);
void bust_ff_direct_8888(u8 const *rgba, u32 *out, size_t texels);

/* The machine's own graphics chip, for a build that has one: its port defines this beside the driver (util/machine.h
 * BUST_MACHINE_CHIP), and ff_machine.c where there is none. `open`
 * starts the chip and gives its driver (false: it does not start); a window without video of its own must be open
 * (platform/sdl.h bust_platform_open_bare). `one_set`: the machine draws one picture only, so its settings are the one
 * graphics set (app/settings.h bust_settings_set_fixed_set), whichever renderer draws. NULL: the build has none. */
typedef struct {
	char const *name;
	bool (*open)(bust_ff_driver *out);
	bool one_set;
} bust_ff_machine;

bust_ff_machine const *bust_ff_machine_chip(void);

#endif
