/* gfx.h — the software renderer.
 *
 * A scanline rasteriser with no depth buffer: primitives are sorted by their
 * average depth and drawn back-to-front, so the nearest one wins. Texturing
 * is affine (screen-space linear, not perspective-corrected) and the colour
 * interpolates per-vertex across each face.
 *
 * Screen space is 16-bit, 12-bit signed: 0..511 in x and 0..255 in y on a
 * 512x256 display. The projection reproduces the original's transform
 * arithmetic exactly, including its reciprocal divide and its saturation
 * clamp; the constants and their provenance are in the parent repo's
 * .claude/docs/Rendering.md.
 *
 * Colour model:
 *   - A texture is an index plane (4/8bpp) plus a bank of palette rows, or a
 *     direct 16bpp RGB555 plane. A primitive selects (texture, palette row).
 *   - Textured fragments are texel * vertex_colour / 128.
 *   - Untextured fragments are the vertex colour (0..255).
 */
#ifndef BUST_GFX_GFX_H
#define BUST_GFX_GFX_H

#include <string.h>

#include "../format/texture.h"
#include "../util/bust_a_groove.h"
#include "../util/gte.h"
#include "../util/math.h"

enum {
	BUST_GFX_WIDTH = 512,
	BUST_GFX_HEIGHT = 256,
};

/* The projection's scale, in the units the original's transform uses (its screen origin: util/gte.h). */
enum {
	BUST_GTE_H = 256,
};

typedef struct bust_renderer bust_renderer;
typedef struct bust_gl bust_gl;

/* ── Textures ──────────────────────────────────────────────────────────────── */


/* Uploads a decoded image as a texture: its palette becomes the texture's
 * palette bank (one row per entry). Returns the texture id, or 0 on failure. */
u32 bust_gfx_upload_tim(bust_renderer *r, void const *tim, size_t tim_size);

/* Uploads an already decoded texture; the renderer takes its buffers (the
 * texture is emptied). Returns the id, or 0 on failure. */
u32 bust_gfx_upload_texture(bust_renderer *r, bust_texture *t);
void bust_gfx_free_texture(bust_renderer *r, u32 id);
bust_texture const *bust_gfx_texture(bust_renderer *r, u32 id);
/* Texture `id` for its palette alone (clut, clut_count, its size): its plane is not fetched back, so `index` and `rgba`
 * may be NULL. A palette read in play this way waits for nothing. */
bust_texture const *bust_gfx_texture_palette(bust_renderer const *r, u32 id);
/* Replaces `count` entries of palette row `row` of an indexed texture (RGB555, as the TIM stores them): the stage
 * overlays' CLUT cycling writes a source row over a row the faces use. False when the texture is not indexed or has
 * no such row. */
/* Copies a w x h block of an indexed texture's pixels to another place in the same texture (the stage overlays' texel
 * animation: MoveImage between rects of one TIM). Coordinates in pixels. False when the texture is direct or a rect is
 * outside it. */
bool bust_gfx_texture_copy_block(bust_renderer *r, u32 id, int sx, int sy, int dx, int dy, int w, int h);
/* Writes a w x h block of indices (rows `stride` apart) into an indexed texture at (dx, dy). False when the texture is
 * direct or the block is outside it. */
bool bust_gfx_texture_write_block(bust_renderer *r, u32 id, int dx, int dy, u8 const *src, int stride, int w, int h);
/* The texels x, y, w, h of indexed texture `id` as it stands, into `out` (rows of `w` bytes): read where the plane is
 * held, without bringing it back from a GPU when the renderer holds it some other way. False outside the texture. */
bool bust_gfx_texture_read_block(bust_renderer *r, u32 id, int x, int y, int w, int h, u8 *out);
/* Reads `count` colours of palette row `row` of an indexed texture as uploaded (RGB555); false for a direct one. */
bool bust_gfx_texture_clut_row(bust_renderer const *r, u32 id, u32 row, u16 *rgb555, u32 count);
bool bust_gfx_texture_set_clut_row(bust_renderer *r, u32 id, u32 row, u16 const *rgb555, u32 count);
/* Puts back the pixels and the palette a texture had when uploaded, before the copies, writes and palette rows above (the
 * renderer keeps them at the first change): a round restarted without its stage loaded again. False when it was not changed. */
bool bust_gfx_texture_revert(bust_renderer *r, u32 id);
/* Texture `id`'s plane kept in memory from now on (fetched back first where it was given up): for a texture written to
 * during play, whose write would otherwise read the whole plane back from the GPU first (a wait on the GPU's queued
 * work: a dancer's blink held a frame 310 ms under a shared GPU). False when it cannot be had. */
bool bust_gfx_texture_keep(bust_renderer *r, u32 id);

/* The previous finished frame as a texture (the stage overlays' feed of the display buffer not being drawn: HIRO's screen draws
 * a POLY_FT4 on a 15-bit page over it). A poly with this texture id samples the last frame; its u / v are in the drawing
 * space (bust_gfx_width x bust_gfx_height). The first frame that asks for it sees black. */
#define BUST_GFX_FRAME_TEXTURE 0xfffffff0u

/* The fixed-function pipeline (ff.h) attached: the frame's polygons go to its driver, in the order the software rasteriser
 * would draw them, and the textures' changes with them (the ones held are sent at once). The 2D parts are then the frame's
 * own (no flat layer). NULL detaches. A software renderer's alone (no GPU back end). */
struct bust_ff;
void bust_gfx_attach_ff(bust_renderer *r, struct bust_ff *ff);
struct bust_ff *bust_gfx_ff(bust_renderer const *r);
/* The pipeline over its reference driver, made and attached (the renderer's: freed with it or when another is attached):
 * each run is drawn by the software rasteriser into the renderer's own frame, so the picture is the software path's.
 * `texel_kinds`: the driver's cap of that name (false: a semi-transparent polygon over both kinds of texel comes as two
 * runs, as a chip takes it). NULL under a GPU back end or out of memory. */
struct bust_ff *bust_gfx_ff_reference(bust_renderer *r, bool texel_kinds);
/* The same, as a chip that holds the corners it is given: it takes kept corners in the direct form and ready states,
 * so the renderer walks a frame as it does over such a chip (held faces, a state's number a run). */
struct bust_ff *bust_gfx_ff_reference_held(bust_renderer *r, bool texel_kinds);

/* ── Primitives ────────────────────────────────────────────────────────────── */

typedef enum {
	BUST_BLEND_OPAQUE = 0,
	BUST_BLEND_ADDITIVE = 1,   /* the hardware's additive rate */
	BUST_BLEND_SUBTRACTIVE = 2,
	BUST_BLEND_QUARTER = 3,    /* B + F / 4: the GPU's fourth mode (ABR 3); the PS1 has no multiply mode */
	BUST_BLEND_AVG = 5         /* the hardware's 0.5 * back + 0.5 * front (the tpage's ABR 0) */
} bust_blend;

typedef struct {
	int nverts;              /* 3 or 4 */
	/* Screen coordinates in the drawing space (0..511 / 0..239 at the
	 * console's size). The original's projection makes them integers; a
	 * float projection keeps the sub-pixel part, which the rasteriser uses
	 * (to 1/16 pixel in the software path, in full on the GPU). */
	f32 x[4], y[4];
	f32 u[4], v[4];          /* texture coords, in texels */
	/* The view-space distance of each vertex, or 0 for the console's affine
	 * mapping. With `vz` set (all vertices positive) the texture coordinates
	 * and the colour are interpolated perspective-correct: u / vz and 1 / vz
	 * are what vary linearly across the screen, and each pixel divides them.
	 * The console's GPU had no such divide, so its textures warp on large
	 * near polygons; the float projection can remove that. */
	f32 vz[4];
	u8  r[4], g[4], b[4];    /* per-vertex colour */
	/* Each corner's light alone, for a shader effect's shade stage (fx_light): 0 none (an unlit corner), else 1 + the
	 * light's strength x 64, the strength the brightest channel a grey base of 128 takes from the scene's lights over 128
	 * (1 a light that leaves the base colour as it is; the original's lighting saturates at 2). */
	u8  light[4];
	s32  depth[4];           /* the per-vertex depth, for the sort key */
	/* The view-space distance of each vertex for the depth test under BUST_DEPTH_SCENE, or 0 (the depth above is tested:
	 * a unit of it is 12 of distance). The float projection gives it. */
	f32 zdist[4];
	u32 texture;             /* texture id, 0 = untextured */
	u32 clut_row;            /* CLUT row within the texture */
	bust_blend blend;
	bool double_sided;
	/* With double_sided false: keep the clockwise polygons instead of the
	 * counter-clockwise ones (the stage meshes wind the other way). */
	bool cull_cw;
	/* the GPU mask bit, set and checked (SetDrawMask(1, 1)): a pixel already drawn by a masked polygon this frame is skipped */
	bool mask;
	bool zgroup;      /* a dancer's face: depth-tested among the others under BUST_DEPTH_DANCERS */
	/* set by the renderer, not the caller: a polygon of the picture's 2D parts (between bust_gfx_flat_begin and _end) in a
	 * frame without a flat layer, under BUST_DEPTH_BUFFER: painted over what is there, untested, after the 3D polygons and
	 * in the sort's order (the HUD's pieces share one depth: tested, the first of two would hide the second) */
	bool no_depth;
	/* the sort depth when set (a mesh face: the mean of its packer's two bucket corners, as the original's OT bin); otherwise
	 * the mean of every vertex's depth */
	bool sort_set;
	f32 sort_depth;   /* in depth units; a mesh face's the OT bucket's ((SZa + SZc) >> 3) x 4 x 0x155 / 4096 */
} bust_poly;

/* A primitive the GPU shades per pixel: textured, or with vertex colours that
 * differ. Only these are dithered; a flat untextured one is not. */
/* True when the polygon carries a perspective weight for every vertex. */
static inline bool bust_poly_perspective(bust_poly const *p)
{
	for (int i = 0; i < p->nverts; i++) {
		if (!(p->vz[i] > 0.0f)) {
			return false;
		}
	}
	return true;
}

/* A screen quad over (x0, y0)..(x1, y1), the corners in the order every 2D sprite uses (top left, top right, bottom right,
 * bottom left): opaque, untextured, the neutral colour 0x80 (a texture as it is), depth 0. */
static inline void bust_poly_quad(bust_poly *p, f32 x0, f32 y0, f32 x1, f32 y1)
{
	memset(p, 0, sizeof *p);
	p->nverts = 4;
	p->double_sided = true;
	p->blend = BUST_BLEND_OPAQUE;
	p->x[0] = p->x[3] = x0; p->x[1] = p->x[2] = x1;
	p->y[0] = p->y[1] = y0; p->y[2] = p->y[3] = y1;
	for (int k = 0; k < 4; k++) {
		p->r[k] = p->g[k] = p->b[k] = 0x80;
	}
}

/* The quad's texture: the window (u0, v0)..(u1, v1) of `tex`, palette row `row` (u0 > u1 mirrors it). */
static inline void bust_poly_window(bust_poly *p, u32 tex, u32 row, f32 u0, f32 v0, f32 u1, f32 v1)
{
	p->texture = tex;
	p->clut_row = row;
	p->u[0] = p->u[3] = u0; p->u[1] = p->u[2] = u1;
	p->v[0] = p->v[1] = v0; p->v[2] = p->v[3] = v1;
}

/* One colour and one depth on every corner. */
static inline void bust_poly_flat(bust_poly *p, u8 cr, u8 cg, u8 cb, s32 depth)
{
	for (int k = 0; k < 4; k++) {
		p->r[k] = cr; p->g[k] = cg; p->b[k] = cb; p->depth[k] = depth;
	}
}

static inline bool bust_poly_shaded(bust_poly const *p)
{
	if (p->texture) {
		return true;
	}
	for (int i = 1; i < p->nverts; i++) {
		if (p->r[i] != p->r[0] || p->g[i] != p->g[0] || p->b[i] != p->b[0]) {
			return true;
		}
	}
	return false;
}

/* ── GPU meshes ────────────────────────────────────────────────────────────── */

/* A mesh whose faces the GPU transforms, lights and projects itself (the GL 3.3 / ES 3.0 and Vulkan back ends): its
 * corners are uploaded once, and a frame gives each node's matrix and light, the faces to draw and each one's place in
 * the painter's order. The picture is the one bust_gfx_submit makes of the same faces projected on the CPU: the face
 * goes through the frame's sort beside the polygons, the vertex shader does the projection's arithmetic (the original's
 * integers or the float one's, bust_mesh_frame.kind), the light pass (model/light.h), the back-face test on the whole
 * face and the GPU's size limit, and the fragment shader is the polygons' own. Without such a back end
 * (bust_gfx_mesh_capable false) the caller projects its faces and submits polygons. */

/* The projections a mesh's vertex shader does: the original's integer transform (its matrices in the GTE's integers, its
 * divide and clamps), or the float one (a near plane, the screen scale h). */
enum { BUST_MESH_PROJ_NONE = 0, BUST_MESH_PROJ_INT, BUST_MESH_PROJ_FLOAT };

/* The depth buffer's value for a depth in the projection's units (SZ x ZSF >> 12; a unit is 4096 / 341 of distance) in a
 * frame that draws mesh faces, for the polygons beside them. A mesh's vertex shader writes half of 1 - near / distance
 * (the near plane, 192; mesh.vert), which this follows from 17 units on; below, the units stay apart down to 0 (the
 * layers drawn at depths 0, 1, 2); past the farthest distance a mesh has (SZ 0xffff: 5456 units) come the layers given a
 * depth of their own (the floor 0xfff0, the shadows 0xffe0), linearly in the buffer's other half. */
static inline f32 bust_gfx_mesh_depth(s32 d)
{
	f32 const unit = 4096.0f / 341.0f, at17 = 0.5f * (1.0f - 192.0f / (17.0f * unit));
	if (d < 17) {
		return at17 * (f32)(d < 0 ? 0 : d) / 17.0f;
	}
	if (d <= 5461) {
		return 0.5f * (1.0f - 192.0f / ((f32)d * unit));
	}
	return 0.5f + 0.5f * (f32)((d > 0xffff ? 0xffff : d) - 5461) / (f32)(0xffff - 5461);
}

/* BUST_DEPTH_SCENE: the depth buffer's value of a zgroup polygon's corner (its distance when it has one, else its depth;
 * the mesh vertex shader's value either way), and what the polygon at place `rank` among the frame's zgroup polygons is
 * moved nearer by: 2^-22 a place, four steps of a 24-bit buffer, so that a polygon on the plane of one painted before it
 * passes over it; 16383 places and more share the last. */
static inline f32 bust_gfx_scene_depth(bust_poly const *p, int i)
{
	if (p->zdist[i] > 0.0f) {
		return p->zdist[i] > 192.0f ? 0.5f * (1.0f - 192.0f / p->zdist[i]) : 0.0f;
	}
	return bust_gfx_mesh_depth(p->depth[i]);
}
static inline f32 bust_gfx_rank_bias(u32 rank) { return (f32)(rank > 16383u ? 16383u : rank) / 4194304.0f; }

/* The most nodes the meshes of a frame have together, and the most meshes (the back ends' uniform blocks: 16 KB each). */
enum {
	BUST_MESH_NODES_MAX = 336,
	BUST_MESH_MAX = 16,
};

/* One face, as the vertex shader reads it for each of its corners (mesh.vert FACE: eight groups of four 32-bit words, a
 * 16-bit pair to a word, the first of the pair in the low half). The tests on the face (its winding, its size on the
 * screen, whether its corners light to one colour) need every corner, so a corner is drawn from its whole face. */
typedef struct {
	s16 pos[4][4];      /* each corner: x, y, z in its node's model space, and the node (its matrix) */
	s16 nrm[4][4];      /* each corner's normal record (4096 = 1.0), and the node whose light matrix lights it */
	u32 base[4];        /* each corner's base colour (the record's, or the face's literal one) r | g << 8 | b << 16, and the record's squarings << 24 */
	s16 uv[4][2];       /* each corner's texels */
	u16 tex[4], pal[4]; /* the texture's place and palette as the back end addresses them (filled by the renderer) */
	s16 node;           /* the face's own node (a hidden node's faces are not drawn) */
	s16 row;            /* the palette row */
	u8 nverts;          /* 3 or 4 */
	u8 flags;           /* BUST_MVTX_* */
	u8 pad[2];
	/* each corner's outline normal in its node's model space, octahedral (x, y of the unit vector folded onto a square,
	 * 0..255 for -1..1): the mean of the faces that meet at the corner's point under its node, which an outline's hull is
	 * pushed out along (bust_gfx_set_outline); with BUST_MVTX_HULL */
	u8 onrm[4][2];
} bust_mesh_rec;        /* 128 bytes: the shader's layout */

/* A unit vector as bust_mesh_rec.onrm keeps it (mesh.vert oct_decode reads it back). */
static inline void bust_gfx_oct_encode(f32 const n[3], u8 out[2])
{
	f32 const l = (n[0] < 0 ? -n[0] : n[0]) + (n[1] < 0 ? -n[1] : n[1]) + (n[2] < 0 ? -n[2] : n[2]);
	f32 x = l > 0 ? n[0] / l : 0, y = l > 0 ? n[1] / l : 0;
	if (n[2] < 0) {
		f32 const ax = x < 0 ? -x : x, ay = y < 0 ? -y : y;
		x = (1.0f - ay) * (n[0] < 0 ? -1.0f : 1.0f);
		y = (1.0f - ax) * (n[1] < 0 ? -1.0f : 1.0f);
	}
	out[0] = (u8)(s32)((x * 0.5f + 0.5f) * 255.0f + 0.5f);
	out[1] = (u8)(s32)((y * 0.5f + 0.5f) * 255.0f + 0.5f);
}

enum {
	BUST_MVTX_DOUBLE = 1,    /* drawn from both sides */
	BUST_MVTX_LIT = 2,       /* its colour is a shade record's, lit when the mesh is */
	BUST_MVTX_BIAS = 4,      /* a pair's decal: one depth unit nearer than its underlay */
	BUST_MVTX_SHADED = 8,    /* textured: dithered under the console's colour */
	BUST_MVTX_REC_VARY = 16, /* untextured, its corners' shade records differ: dithered when the mesh is lit and they light to different colours */
	BUST_MVTX_BASE_VARY = 32,/* untextured, its corners' base colours differ: dithered when it is not lit */
	BUST_MVTX_MESH_COLOUR = 64, /* unlit, every corner the frame's colour of its mesh (bust_mesh_frame.colour) */
	BUST_MVTX_HULL = 128     /* every corner has an outline normal (onrm): the face can be part of an outline's hull */
};

/* A face of a mesh: its texture (0 none), blend, and whether it is a dancer's (bust_poly.zgroup). */
typedef struct {
	u32 texture;
	u8 blend;      /* bust_blend */
	u8 nverts;
	bool zgroup;
	/* The three below are read where bust_gfx_mesh_layers is true, and nowhere else. */
	bool layer;    /* a layer's face: the mesh's faces of a frame share one place in its order (the depth of the first
	                * one submitted) and none of them hides another, so they may be drawn together in any order: a
	                * floor's tiles, a shadow's pieces. All of a mesh's faces, or none */
	bool mask;     /* drawn under the console's mask bit (bust_poly.mask): a pixel a masked face drew is skipped */
	bool chip;     /* a face of a mesh the chip transforms whatever its faces' zgroup (a stage's, gfx/mesh_chip.h): a
	                * zgroup one is drawn with the mesh's others, tested and writing its depth, another at its own turn
	                * in the frame's order, tested. All of a mesh's faces, or none */
} bust_mesh_gface;

/* A frame's state of one mesh. */
typedef struct {
	int kind;             /* BUST_MESH_PROJ_INT or _FLOAT */
	int h;                /* the projection distance */
	int x_shift;
	f32 near;             /* the float projection's near plane */
	bool lit;             /* the light pass runs (BUST_MVTX_LIT corners) */
	int light_model;      /* 0 the original's NCDS, 1 SOFT */
	s16 lcm[3][3];        /* the light's colour matrix and back colour */
	u8 bk[3];
	u8 colour[3];         /* the BUST_MVTX_MESH_COLOUR faces' colour */
	int deeper;           /* where a chip tests the mesh's corners (ff.h bust_ff_depth): this much past their distance, as
	                       * the sort has them (a stage's faces: its shift of the ordering table) */
} bust_mesh_frame;

/* A node's state in a frame: its matrix (the projection's integers for BUST_MESH_PROJ_INT, bust_projection.matrix; the
 * floats' bits for _FLOAT), its light matrix, the depth cue's IR0 (0 none) and whether its faces are hidden. */
typedef struct {
	s32 m[3][4];
	s16 llm[3][3];
	s32 ir0;
	bool hide;
} bust_mesh_node;

/* Whether the attached back end draws meshes itself. */
bool bust_gfx_mesh_capable(bust_renderer const *r);
/* Whether a mesh of layer faces (bust_mesh_gface.layer) is drawn as one, its faces' mask bits kept: a chip that
 * transforms meshes itself (mesh_chip.h). Elsewhere what would be a layer stays the caller's polygons. */
bool bust_gfx_mesh_layers(bust_renderer const *r);
/* Whether `mesh` was made as such a layer. */
bool bust_gfx_mesh_layer(bust_renderer const *r, int mesh);
/* Whether they are the renderer's own work on the processor (the fixed-function pipeline's: mesh_soft.h): the original's
 * projection alone (BUST_MESH_PROJ_INT), the picture the caller's own pass's to the pixel, and the draw groups' boxes
 * measured from them as from polygons. */
bool bust_gfx_mesh_soft(bust_renderer const *r);
/* The largest side of a frame the GPU back end's device can hold (its largest texture or image); 0 without one. */
int bust_gfx_max_frame(bust_renderer const *r);
/* Uploads a mesh: `nfaces` faces (a triangle's fourth corner unused) in `v`, whose node numbers are below
 * `nodes`. Returns its handle, or 0 (no room for its nodes, no memory, no capable back end). The handle lives until
 * bust_gfx_mesh_reset. */
int bust_gfx_mesh_create(bust_renderer *r, bust_mesh_rec const *v, bust_mesh_gface const *faces, int nfaces, int nodes);
/* Forgets every mesh (their handles are void). */
void bust_gfx_mesh_reset(bust_renderer *r);
/* An empty pool's arrays given back (after a reset, when no round follows at once: the menus, a movie). */
void bust_gfx_mesh_trim(bust_renderer *r);
/* The mesh faces the last ended frame drew through the GPU (0: every mesh was projected by its caller). */
int bust_gfx_mesh_drawn(bust_renderer const *r);
/* A mesh transformed by the processor (bust_gfx_mesh_soft) leaves a node's points unprojected where they all lie off
 * one side of the screen (mesh_soft.h bust_msoft_frame.skip): the same faces are drawn. On by default; and how many
 * points the frame since its begin left so. */
void bust_gfx_set_mesh_skip(bust_renderer *r, bool on);
int bust_gfx_mesh_skipped(bust_renderer const *r);
/* The texture slots made so far, freed ones included (a freed slot is taken again: the count stays at the textures a
 * run holds at once). */
int bust_gfx_texture_slots(bust_renderer const *r);
/* Raised by every bust_gfx_mesh_reset, and when the back end changes: a handle made under another value is void. */
u32 bust_gfx_mesh_epoch(bust_renderer const *r);
/* This frame's state of mesh `mesh` (between bust_gfx_begin and bust_gfx_end, before its faces): `node` holds its
 * `nodes` entries. The drawing space's scale is the one in force now. */
void bust_gfx_mesh_frame(bust_renderer *r, int mesh, bust_mesh_frame const *f, bust_mesh_node const *node);
/* Where the mesh is transformed by a chip that orders its opaque faces itself, the count
 * of the faces that take a place of their own in the frame's order (the semi-transparent ones) and their numbers, after
 * bust_gfx_mesh_frame: a depth is wanted for those alone. -1 for any other mesh. */
int bust_gfx_mesh_chip(bust_renderer const *r, int mesh, u32 const **own);
/* Where the renderer transforms the mesh itself (bust_gfx_mesh_soft): each of its points' SZ3 of the frame begun
 * (bust_gfx_mesh_frame; 0..0xffff, what a face is bucketed on), by the point's number, and the number of the point at
 * a face's corner. NULL and -1 for any other mesh, and -1 for a face or a corner it has none of. */
u16 const *bust_gfx_mesh_points_sz(bust_renderer const *r, int mesh);
int bust_gfx_mesh_face_point(bust_renderer const *r, int mesh, int face, int corner);
/* The faces a frame draws, of the n numbered in `face`, for a caller that works a face's depth out: where the renderer
 * tests the faces itself (bust_gfx_mesh_soft) they are moved to the front of `face` in their order, counted in the draw
 * group's box, and their count returned; given as they are to bust_gfx_mesh_faces next, they are not tested again.
 * Another back end tests a face as it draws it: n, the list untouched. */
int bust_gfx_mesh_visible(bust_renderer *r, int mesh, u32 *face, int n);
/* Submits `n` faces of the mesh, in this order: face[i] is a face's number, depth[i] its sort depth (as
 * bust_poly.sort_depth). */
void bust_gfx_mesh_faces(bust_renderer *r, int mesh, u32 const *face, f32 const *depth, u8 const *zgroup, int n);
/* The palette row of every face of the mesh, `row` holding one a face: the faces whose row changed are handed to the
 * back end again at the frame's end. */
void bust_gfx_mesh_rows(bust_renderer *r, int mesh, s16 const *row);

/* ── Renderer ──────────────────────────────────────────────────────────────── */

/* How the depth resolves.
 *
 * The original has no Z buffer: it sorts the primitives and paints them far
 * to near, so the nearest wins and the order of the primitives is visible
 * wherever they overlap. A modern target usually has a Z buffer, where the
 * depth is resolved per pixel and the primitive order does not matter.
 *
 * Both are supported, and they differ in more than speed: the painter's
 * algorithm cannot draw a translucent primitive in front of an opaque one
 * correctly, which a Z buffer can.
 */
typedef enum {
	BUST_DEPTH_SORT = 0,   /* the original's method: sort, then paint far to near */
	BUST_DEPTH_BUFFER,     /* a per-pixel Z buffer: the nearest fragment wins */
	/* the sort, and a Z buffer among the dancers' own faces (bust_poly.zgroup): a zgroup fragment
	 * is drawn when nearer than the zgroup fragment under it, any other polygon resets the pixels it draws to the far plane,
	 * so against the stage and the effects the painter's order stands */
	BUST_DEPTH_DANCERS,
	/* the sort, and a Z buffer among the whole scene's mesh faces (bust_poly.zgroup: the dancers' and the stage's): a
	 * zgroup fragment is drawn when it is not behind the zgroup fragment under it, each face a step nearer than the face
	 * painted before it (bust_gfx_rank_bias), so that faces on one plane are painted in the sort's order; the opaque ones
	 * write the depth; every other polygon is painted in its place untested and leaves the depth as it is. The GPU back
	 * ends' alone: the software rasteriser draws it as BUST_DEPTH_DANCERS. */
	BUST_DEPTH_SCENE
} bust_depth_mode;

bust_renderer *bust_gfx_create(int width, int height);
void bust_gfx_destroy(bust_renderer *r);

/* The framebuffer's size, and the depth mode. The size can change between
 * frames; the depth mode is fixed at creation. */
void bust_gfx_resize(bust_renderer *r, int width, int height);
/* The size of the drawing space: what the scene, the HUD and the screens lay
 * themselves out in. It is the framebuffer's size until a view is set (see
 * `bust_gfx_set_view`), and the view's size after it. */
int bust_gfx_width(bust_renderer const *r);
int bust_gfx_height(bust_renderer const *r);
/* Where the console's 512 x 240 frame sits in the drawing space: centred, so a wider or taller space has margins (a view
 * whose y origin already centres it, app/view.h's fit, has none in y). */
int bust_gfx_origin_x(bust_renderer const *r);
int bust_gfx_origin_y(bust_renderer const *r);
/* The drawing space's y at the framebuffer's top and bottom edge (0 and the height, or the view's y origin and past it). */
int bust_gfx_view_top(bust_renderer const *r);
int bust_gfx_view_bottom(bust_renderer const *r);
/* The framebuffer's own size, in real pixels. */
int bust_gfx_pixel_width(bust_renderer const *r);
int bust_gfx_pixel_height(bust_renderer const *r);

/* Sets the drawing space to view_w x view_h console units, scaled onto the
 * framebuffer: x by pixel_width / view_w, y by pixel_height / view_h. The
 * console's screen is 256 units tall, and a wider framebuffer shows more of
 * the width (see app/view.h for the numbers). Primitives and rectangles are
 * submitted in these units and mapped here, so the scene need not know the
 * framebuffer's size. A resize clears the view. Pass 0 to clear it. */
void bust_gfx_set_view(bust_renderer *r, int view_w, int view_h);
/* The drawing space's y shown at the framebuffer's top (0 by default; bust_gfx_set_view resets it): with view_h this maps
 * a band of the drawing space onto the whole height (NTSC-U's HUD, app/hud.c). */
void bust_gfx_set_view_y0(bust_renderer *r, int y0);
/* The screen layer (the GL back end only): between begin and end every bust_gfx_submit is drawn after the picture is
 * presented, straight into the window at its own pixels, in submission order, in a space w x h units over the whole
 * window. The render resolution, the render aspect, the fit, the console's colour and the filter do not touch it (the
 * touch buttons, app/touch_overlay.c). The layer has one space a frame: the first begin whose polygons go into it sets it,
 * and a later begin with another w x h has its polygons scaled into that space, so callers in different units (the touch
 * buttons' 256-high units, the console's window pixels) mix in one frame. Begin is false, and nothing changes, without
 * the GL back end. */
bool bust_gfx_screen_layer(bust_renderer const *r);
/* bust_gfx_end ran for this frame: a polygon submitted now is dropped at the next begin, a rectangle still drawn (over). */
bool bust_gfx_ended(bust_renderer const *r);
/* How many polygons were submitted after a frame's end in this renderer's life (each dropped; the first is logged): 0 when
 * every drawing came in its frame. */
u32 bust_gfx_late_polys(bust_renderer const *r);
bool bust_gfx_screen_begin(bust_renderer *r, int w, int h);
void bust_gfx_screen_end(bust_renderer *r);
/* The flat layer: the picture's 2D parts (the HUD, the menus) at the output's resolution, whatever the frame's. The app
 * gives the layer's size, the picture's rectangle on the output in pixels (0, 0: no layer, the default). Between begin
 * and end every polygon and rectangle goes to the layer instead of the frame: still in the drawing space, in the frame's
 * order among themselves (the sort's, rectangles under the polygons; a rectangle after bust_gfx_end over them), over the
 * whole frame. The GL back end draws the layer after the picture is presented, straight at the output's pixels; the
 * software renderer stretches the frame into a buffer of the layer's size and rasterises the layer over it, and that
 * buffer is what is shown (bust_gfx_present_pixels). Neither the render resolution nor, under GL, the console's colour
 * and the filter touch the layer. A read-back of the frame (bust_gfx_pixels, bust_gfx_read_rect) and a polygon that
 * shows the last frame get the layer drawn into the frame as well, at the frame's resolution. Begin is false, and the
 * polygons go to the frame, without a layer; under BUST_DEPTH_BUFFER they are then painted after the 3D polygons, in
 * the sort's order and untested (bust_poly.no_depth), as the layer's are. */
void bust_gfx_set_flat_layer(bust_renderer *r, int w, int h);
bool bust_gfx_flat_layer(bust_renderer const *r);
bool bust_gfx_flat_begin(bust_renderer *r);
void bust_gfx_flat_end(bust_renderer *r);
/* The pixels a drawing-space unit takes where the next polygon goes: the flat layer's between its begin and end, else the
 * frame's. What is rasterised for the picture (a text, an icon's level) is made at this size. */
void bust_gfx_unit_pixels(bust_renderer const *r, f32 *px_x, f32 *px_y);
/* The pixels to show and their size: the flat layer's buffer when this frame has one (software), else the frame's. */
u32 const *bust_gfx_present_pixels(bust_renderer *r, int *w, int *h);
void bust_gfx_set_depth_mode(bust_renderer *r, bust_depth_mode mode);
bust_depth_mode bust_gfx_depth_mode(bust_renderer const *r);

/* The console's colour: every fragment is reduced to 15 bits (5 per channel,
 * expanded back by bit replication), after the GPU's 4x4 ordered dither for
 * the shaded primitives. Off by default. The dither is keyed to the pixel's
 * position in the framebuffer, so it is the console's pattern only at the
 * console's own 512x256. */
void bust_gfx_set_ps1_colour(bust_renderer *r, bool on);
/* The frame in 16 bits: under the Vulkan back end the scene is drawn into an image of 5, 6 and 5 bits a colour in place of
 * 8 each (half the bytes a pixel for the GPU to write and to read at the present), each colour stored to the nearest level,
 * undithered; 24 bits again while a shader effect is on. The other back ends, and a device without such an image, keep the
 * 24-bit frame. bust_gfx_frame16: the frame is drawn so now. Off by default. */
void bust_gfx_set_frame16(bust_renderer *r, bool on);
bool bust_gfx_frame16(bust_renderer const *r);
/* Whether a polygon is a back face the frame would drop (its winding against cull_cw, in the framebuffer's pixels as the
 * frame's end tests it); a double-sided one never is. bust_gfx_submit drops these itself; a caller may test first to skip
 * work on a face that will not be drawn. */
bool bust_gfx_culled(bust_renderer const *r, bust_poly const *p);
/* Whether every corner is past one edge of the drawing space: the polygon covers no pixel and bust_gfx_submit drops it
 * (but one that shows the last frame, which keeps that frame coming). A caller may test first to skip its own work on it
 * (the lighting of a face), before the polygon's texture is set or after. */
bool bust_gfx_offscreen(bust_renderer const *r, bust_poly const *p);
/* bust_gfx_submit for a polygon the caller has found to be no back face (bust_gfx_culled false): the test is not run again. */
void bust_gfx_submit_front(bust_renderer *r, bust_poly const *p);
/* Whether the 15-bit colour dithers (on by default; off: each channel is truncated to 5 bits as it is, banded). */
void bust_gfx_set_dither(bust_renderer *r, bool on);
/* TEXTURE UPSCALING (the GPU back ends): the 3D scene's indexed textures (bust_texture.scene) held at `scale` times their
 * size (1 none, up to upscale.h BUST_UPSCALE_MAX), their planes scaled by upscale.h's rules at upload. A change sends them
 * again at once. */
void bust_gfx_set_upscale(bust_renderer *r, int scale);
int bust_gfx_upscale(bust_renderer const *r);
/* TEXTURE UPSCALING's method: upscale.h's, for those planes (BUST_UPSCALE_ADAPTIVE by default). A change sends them again at
 * once where they are scaled. */
void bust_gfx_set_upscale_method(bust_renderer *r, int method);
int bust_gfx_upscale_method(bust_renderer const *r);
/* Every method's planes are scaled off the drawing thread, once a frame has drawn their texels (ADAPTIVE's scaler compares
 * colours in the palette rows a part is drawn with), and go up at the end of a later frame: until then a texture shows as
 * it is.
 * Busy: a plane is being scaled or waits to be. Finish: waits for them all and uploads them (a test, a screenshot). */
bool bust_gfx_upscale_busy(bust_renderer const *r);
void bust_gfx_upscale_finish(bust_renderer *r);
/* The planes scaled and uploaded so far, and those dropped as stale (their texture written into meanwhile). */
void bust_gfx_upscale_counts(bust_renderer const *r, int *planes, int *stale);
/* What the scaling has cost so far: the worker threads' time making planes, and the new texels sent to the GPU out of them. */
void bust_gfx_upscale_cost(bust_renderer const *r, u64 *ns, u64 *texels);
/* The most ADAPTIVE scales the dancers' textures by (BUST_UPSCALE_DANCERS by default; 1 leaves them as they are, 4 gives
 * them the scale of the rest). A change sends the scene's textures again. */
void bust_gfx_set_upscale_dancers(bust_renderer *r, int most);
/* The 2D layer's lettering (the textures bust_gfx_lettering names) held at `scale` times its size (1: as it is) by
 * `method` (upscale.h BUST_UPSCALE_*): apart from the scene's scale, since the layer is drawn at the output's
 * resolution whatever the frame's. A change sends those textures again. */
void bust_gfx_set_upscale_text(bust_renderer *r, int scale, int method);
/* Texture `id` (indexed, of the 2D layer) is lettering: a font's glyphs or a sheet of words. */
void bust_gfx_lettering(bust_renderer *r, u32 id);
/* How ADAPTIVE draws the detail the size of a texel (noise, dither, small print): each texel whole (`whole`), or run
 * into the texels beside it as plain bilinear filtering does (the default). A change sends the scene's textures again. */
void bust_gfx_set_upscale_detail(bust_renderer *r, bool whole);
/* The largest scale AUTO picks: 4X where the GPU's atlas may grow to 8192 rows, 2X where it stops at 4096 (an OpenGL ES
 * GPU with 4096 x 4096 textures: a round's textures at 3X and 4X would not fit it and draw from images of their own);
 * BUST_UPSCALE_MAX before a back end is attached. */
int bust_gfx_upscale_cap(bust_renderer const *r);
/* Whether the GPU `name` (the driver's own name for it) is one too slow for TEXTURE UPSCALING's filters in a round: the
 * PowerVR Rogue and older, the small and the older Mali and Adreno, the VideoCore, and a driver that draws on the CPU. A
 * name it does not know is not weak. */
bool bust_gpu_name_weak(char const *name);
/* The same of the GPU r draws with, asked once (BUST_WEAK_GPU=0 or 1 answers for it), and true of one the OpenGL back
 * end draws by the lite pipeline whatever its name (no fragment highp: TEXTURE UPSCALING does not apply there); false
 * under the software renderer. The scene's scaled planes are drawn unfiltered on a weak one, as under OpenGL ES; the
 * lettering's keep their filter. */
bool bust_gfx_gpu_weak(bust_renderer *r);
bool bust_gfx_ps1_colour(bust_renderer const *r);

void bust_gfx_begin(bust_renderer *r, u32 clear_color);
/* The frames begun so far (bust_gfx_begin counts): a number to tell one frame's draws from the next's. */
u32 bust_gfx_frame(bust_renderer const *r);
void bust_gfx_submit(bust_renderer *r, bust_poly const *p);
/* What is submitted after it is cut to the lines y0..y1 of the drawing space (a list's scrolled rows); y1 <= y0: no band.
 * Every frame begins without one. */
void bust_gfx_set_clip_y(bust_renderer *r, int y0, int y1);
/* What is submitted after it is cut to the columns x0..x1 of the drawing space (a style's sliding strip); x1 <= x0: none.
 * Every frame begins without one. */
void bust_gfx_set_clip_x(bust_renderer *r, int x0, int x1);
/* An untextured screen rectangle at (x, y), w x h, of colour 0xRRGGBB at `depth`, drawn with `blend`: the menus' tiles. */
void bust_gfx_tile(bust_renderer *r, int x, int y, int w, int h, u32 rgb, s32 depth, bust_blend blend);

/* Debug: when non-NULL, every submitted polygon is written here as a text line (main.c, BUST_POLY_DUMP at the --shot frame):
 * `P texture clut_row blend nverts x0 y0 u0 v0 rgb0 ... depth0 culled tag` (culled: bust_gfx_end's back-face test drops it). */
extern void *bust_gfx_poly_dump;
/* Draw groups: what a polygon belongs to, so a frame's pieces can be measured by number (the automation's state().draw,
 * BUST_POLY_DUMP's `G` lines). The scene and the battle set the group before they submit (bust_gfx_set_group); every
 * submitted polygon's corners widen its group's box in the drawing space. bust_gfx_begin starts the frame's boxes and
 * bust_gfx_end keeps them as the last frame's (bust_gfx_measured). */
typedef enum {
	BUST_GROUP_NONE = -1,
	BUST_GROUP_STAGE, BUST_GROUP_FLOOR, BUST_GROUP_SHADOW1, BUST_GROUP_SHADOW2, BUST_GROUP_DANCER1, BUST_GROUP_DANCER2,
	BUST_GROUP_COMPANION1, BUST_GROUP_COMPANION2, BUST_GROUP_EFFECTS, BUST_GROUP_HUD,
	BUST_GROUP_COUNT
} bust_gfx_group;
typedef struct { int count; f32 x0, y0, x1, y1; f64 sx, sy; } bust_gfx_measure;   /* sx, sy: the corners' sums (their mean is the centroid) */
extern char const *const bust_gfx_group_names[BUST_GROUP_COUNT];
void bust_gfx_set_group(bust_renderer *r, int group);
/* Whether the groups' boxes are made (they are, until told otherwise): off, a frame's polygons are not measured and
 * bust_gfx_measured has none. For a game that nothing reads them from (no script, no trace): a box costs every polygon. */
void bust_gfx_set_measuring(bust_renderer *r, bool on);
/* While on, bust_gfx_submit only measures: a polygon widens its group's box as ever and goes no further. For a caller
 * whose polygons the GPU makes itself (the GPU meshes) and whose boxes are wanted all the same. */
void bust_gfx_set_measure_only(bust_renderer *r, bool on);
/* The last ended frame's box of a group; false when nothing of it was drawn. */
bool bust_gfx_measured(bust_renderer const *r, int group, bust_gfx_measure *out);
extern int bust_gfx_dump_tag;   /* written as the line's last field: the mesh node being emitted, or -1 */
extern int bust_gfx_dump_face[3];   /* written after the tag: the mesh face's slot, primitive index and part, or -1 */
extern int bust_gfx_dump_col[4];    /* then the corners' shade-table indices (-1 none) */
void bust_gfx_end(bust_renderer *r);            /* sort + rasterize */
/* The GPU atlas packed again now when it asked for it (gfx.c bust_gfx_repack; the frame's end does it otherwise): true
 * when it did. A round's load runs it behind its page, the textures given up read back from the GPU there. Between a
 * frame's present and the next frame's begin only: the layers' polygons keep their textures' places from the frame's end
 * to its present, and one packed between the two shows other textures' texels in them for that frame. */
bool bust_gfx_repack(bust_renderer *r);
/* Marks the polygons submitted from now on as the 3D scene's (the stage, its floor and sky, the shadows, the dancers) or
 * not: a GL shader effect's shade stage applies to those alone (gfx_gl.h bust_gl_effect). Off at each bust_gfx_begin.
 * Each scene polygon carries its part to the effect (bust_gfx_part: its draw group's number + 1, the stage's without a
 * group); a mesh face, its mesh's at bust_gfx_mesh_frame. */
typedef enum {
	BUST_PART_NONE = 0,   /* not the scene's */
	BUST_PART_STAGE = BUST_GROUP_STAGE + 1, BUST_PART_FLOOR, BUST_PART_SHADOW1, BUST_PART_SHADOW2, BUST_PART_DANCER1,
	BUST_PART_DANCER2, BUST_PART_COMPANION1, BUST_PART_COMPANION2, BUST_PART_EFFECTS,
} bust_gfx_part;
_Static_assert(BUST_PART_EFFECTS == BUST_GROUP_EFFECTS + 1, "a part is its draw group's number + 1");
void bust_gfx_set_scene(bust_renderer *r, bool on);
/* The outlines of the scene's parts (a shader effect's `outline`, .claude/docs/engine/SHADERS.md "Outlines"): each part's
 * line width in pixels of a 720-line picture (0 none; BUST_PART_EFFECTS + 1 values, by bust_gfx_part) and the lines'
 * colour (0..1). A part with a width has its GPU meshes' single-sided opaque faces drawn a second time under the scene's
 * depth (BUST_DEPTH_SCENE): the faces turned from the eye, pushed out along their corners' outline normals by the width
 * and filled with the colour, so that they show as a line around the part and around each of its pieces in front of
 * another. `marks`: the frame's alpha carries the parts (a shade stage is on), and the lines carry theirs. NULL widths:
 * none. Kept until set again. */
void bust_gfx_set_outline(bust_renderer *r, f32 const *width, f32 const *rgb, bool marks);
/* The scene's projection this frame: its distance h and its x shift (app/projection.h), which a shader effect's post stage
 * turns the depth into positions with (fx_view_pos, fx_normal). Kept until the frame's bust_gfx_end. */
void bust_gfx_set_scene_view(bust_renderer *r, int h, int x_shift);
void bust_gfx_draw_rect(bust_renderer *r, int x, int y, int w, int h, u32 color);

/* The finished frame as 0xAARRGGBB. With a GL back end attached this reads
 * the frame back from the GPU, so it is for screenshots, not for every frame. */
u32 const *bust_gfx_pixels(bust_renderer *r);
/* Under a GPU back end: gives back what the read-backs and the uploaded stills took (the picture's written pages, the back
 * end's read-back and upload buffers); the next read-back takes them again. A pointer bust_gfx_pixels gave is void after. */
void bust_gfx_release_readback(bust_renderer *r);
/* A small rectangle (at most 64 pixels wide) of the frame just ended, in framebuffer pixels, 0xAARRGGBB, top row first: a
 * read that does not take the whole frame (the GL back end reads only these rows). False outside the framebuffer. */
bool bust_gfx_read_rect(bust_renderer *r, int x, int y, int w, int h, u32 *out);
/* Puts a whole picture back into the software framebuffer (the debug freeze's redraws); nothing under GL. */
void bust_gfx_load_pixels(bust_renderer *r, u32 const *px);

/* Routes drawing to an OpenGL back end (gfx_gl.h) instead of the software
 * rasteriser. The back end belongs to the caller, who destroys it after the
 * renderer; textures already uploaded are mirrored into it. Pass NULL to go
 * back to software. */
void bust_gfx_attach_gl(bust_renderer *r, bust_gl *gl);
bust_gl *bust_gfx_gl(bust_renderer *r);

/* What the back end makes for a round, as part of the round's load: begun with the load (off the drawing thread, so the
 * loading page goes on), done before the page closes and the round draws (polled, or waited for where there is no page).
 * The Vulkan back end's mesh pipelines (gfx_vk.h bust_vk_warm_begin); nothing under the others. */
void bust_gfx_load_begin(bust_renderer *r);
bool bust_gfx_load_done(bust_renderer *r);
void bust_gfx_load_wait(bust_renderer *r);
/* The Vulkan back end (gfx_vk.h) as bust_gfx_attach_gl attaches GL: every later draw goes to it; NULL detaches it.
 * bust_gfx_vk is there in every build: NULL in one without BUST_VULKAN. */
struct bust_vk;
struct bust_vk *bust_gfx_vk(bust_renderer *r);
#ifdef BUST_VULKAN
void bust_gfx_attach_vk(bust_renderer *r, struct bust_vk *vk);
#endif

#endif
