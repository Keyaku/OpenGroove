/* gpu_draw.h — what the OpenGL and Vulkan back ends (gfx_gl.c, gfx_vk.c) build a frame's draws from alike, with no
 * graphics API: the stream's vertex, a batch of indices, the atlas's shelves, and the frame being made (bust_gpu_frame),
 * which each back end embeds and draws in its own way. */
#ifndef BUST_GFX_GPU_DRAW_H
#define BUST_GFX_GPU_DRAW_H

#include "../format/texture.h"
#include "../util/bust_a_groove.h"
#include "gfx.h"
#include "mesh_face.h"
#include "texels.h"
#include "upscale.h"

/* A batch's key: BUST_GPU_ATLAS for the flat and atlas-held polygons that share the atlas's binding (the mode, the place
 * and the palette are the vertices'), else the engine texture id (a direct one, the frame, or one the atlas had no room
 * for). A semi-transparent textured polygon keeps its texture's id even in the atlas: its batch draws in two passes (the
 * STP-clear texels, then the STP-set ones), and merging two textures' passes would change which lands on top. */
#define BUST_GPU_ATLAS 0xffffffe0u
_Static_assert(BUST_GPU_ATLAS != BUST_GFX_FRAME_TEXTURE, "the frame's batch key is its own");

/* A stream vertex: 48 bytes, the attribute offsets of both back ends' pipelines depend on it. */
typedef struct {
	f32 x, y, z;
	f32 u, v;
	f32 row;
	u8 r, g, b, a;
	f32 w;
	u16 tex[4];   /* aTex: x, y in the texture bound for it, w, h */
	u16 pal[4];   /* aPal: the palette's first row, its rows, the mode, the scene's part | the corner's light << 8 (gfx.h bust_poly.light) */
} bust_gpu_vtx;
_Static_assert(sizeof(bust_gpu_vtx) == 48, "the pipelines' attribute offsets assume 48 bytes");

/* More of a batch's flags (bust_gpu_batch.blend). The last four are an ordered scene frame's (gpu_draw.c order_frame,
 * order_state 3): WHOLE, both passes of a blended textured polygon are this batch's; SOLID, no texel it spans is
 * transparent (the shader without the test); LATE, a tested polygon past the last wave, painted in its place as the
 * painter's draw paints it; and its wave in the seven bits from BUST_GPU_WAVE_SHIFT. A layer's batches carry two: FILTERED,
 * its planes are read through the scaled planes' filter, and LETTER, that filter is CONTOUR's (the lettering, blended by its
 * share of the pixel); the layer's other batches are drawn without the filter's code and without blending. */
enum { BUST_GPU_HULL = 0x1000, BUST_GPU_WHOLE = 0x2000, BUST_GPU_SOLID = 0x4000, BUST_GPU_LATE = 0x8000, BUST_GPU_WAVE_SHIFT = 16,
	BUST_GPU_FILTERED = 1 << 23, BUST_GPU_LETTER = 1 << 24,
	BUST_GPU_WAVE_LAST = 126 };
static inline int bust_gpu_wave(int blend) { return (blend >> BUST_GPU_WAVE_SHIFT) & 0x7f; }

/* A run of indices drawn with one texture binding and state. */
typedef struct {
	u32 tex;     /* the batch's key: BUST_GPU_ATLAS, BUST_GFX_FRAME_TEXTURE or a texture's id */
	int blend;   /* bust_blend, | 0x100 the mask, | 0x200 a zgroup polygon, | 0x400 painted untested, | 0x800 a blended polygon's opaque texels,
	              * | BUST_GPU_HULL mesh faces drawn as an outline's hull (the meshes' hull shaders, no texture) */
	int first, count;   /* in indices */
	int mode;    /* the polygons' mode (one texture's batch), for the two passes */
	int src;     /* 0 the frame's polygons (the stream vertices), 1 mesh faces (the meshes' own vertices) */
} bust_gpu_batch;

/* The depth state a batch is drawn with under a depth mode (bust_gpu_frame depth_buffer). */
typedef enum { BUST_GPU_LESS, BUST_GPU_LEQUAL, BUST_GPU_ALWAYS } bust_gpu_compare;
typedef struct {
	bust_gpu_compare compare;
	bool write;
	bool far_plane;   /* it writes the far plane whatever depth its vertices carry (the depth range folded onto 1) */
} bust_gpu_depth;

/* `blend` is the batch's, its flags with it.
 *   1, the whole buffer: a tie goes to the later draw, as the sorted order paints it (a face drawn twice, a plain one and its
 *      textured copy, shows the copy). A 2D part's batch is painted over what is there. A semi-transparent batch (painted
 *      after the opaque ones, far to near: gfx.c twod_last) leaves the depth as it was, so the next one behind it still
 *      blends over it.
 *   2, the dancers' depth: a zgroup batch tests; the others pass and write the far plane (a mesh face's own depth is for
 *      the near plane's cut).
 *   3, the scene's depth: a zgroup batch is drawn where it is not behind what the zgroup faces left (each a step nearer than
 *      the one before: a tie is the later one's), an opaque one writing its depth, and a blended one's opaque texels too
 *      (their pass is an opaque one); the others are painted untested and leave the depth. */
static inline bust_gpu_depth bust_gpu_batch_depth(int mode, int blend)
{
	bool const opaque = (blend & 0xff) == BUST_BLEND_OPAQUE, zgroup = (blend & 0x200) != 0;
	if (mode == 1) {
		return (bust_gpu_depth){ blend & 0x400 ? BUST_GPU_ALWAYS : BUST_GPU_LEQUAL, opaque, false };
	}
	if (mode == 2) {
		return (bust_gpu_depth){ zgroup ? BUST_GPU_LESS : BUST_GPU_ALWAYS, true, !zgroup };
	}
	if (mode == 3) {
		return (bust_gpu_depth){ zgroup ? BUST_GPU_LEQUAL : BUST_GPU_ALWAYS, zgroup && opaque, false };
	}
	return (bust_gpu_depth){ BUST_GPU_LESS, true, false };
}

/* The shader's passes for a batch of an ordered frame's list (0 solid, 1 cut, 2 blended), from first to last: 0 every texel
 * but the transparent, 1 the STP-clear ones, 2 the STP-set ones. A blended textured polygon's opaque texels are in `cut`
 * (0x800); a masked one (0x100) has both its passes among the blended, and so has one marked BUST_GPU_WHOLE. */
static inline void bust_gpu_order_passes(bust_gpu_batch const *b, int list, int *first, int *last)
{
	bool const two = list == 2 && b->mode && (b->blend & 0xff) != BUST_BLEND_OPAQUE;
	*first = list == 1 ? (b->blend & 0x800 ? 1 : 0) : two ? (b->blend & (0x100 | BUST_GPU_WHOLE) ? 1 : 2) : 0;
	*last = two ? 2 : *first;
}

/* An ordered frame's second and third lists; the first is the frame's own indices and batches. */
typedef struct { u32 *idx; int idx_count, idx_cap; bust_gpu_batch *batches; int batch_count, batch_cap; } bust_gpu_list;

/* An atlas shelf: a row of index-plane rectangles of about one height. */
typedef struct { int y, h, x; } bust_gpu_shelf;

/* A layer's stream: its vertices, their triangles' indices and the batches over them. The frame, the screen layer and the
 * flat layer each have one; a layer is drawn into by swapping its stream with the frame's (bust_gpu_stream_swap). */
typedef struct {
	bust_gpu_vtx *vtx;
	int vtx_count, vtx_cap;
	u32 *idx;                   /* the triangles' corners, indices into vtx: a quad is 4 vertices and 6 indices */
	int idx_count, idx_cap;
	bust_gpu_batch *batches;
	int batch_count, batch_cap;
} bust_gpu_stream;

/* Room for nv more vertices and ni more indices; false when out of memory. */
bool bust_gpu_stream_reserve(bust_gpu_stream *s, int nv, int ni);
/* A vertex, its texture place and palette `tex` / `pal` (aTex / aPal). */
void bust_gpu_stream_vtx(bust_gpu_stream *s, u16 const tex[4], u16 const pal[4], f32 x, f32 y, f32 z, f32 u, f32 v, f32 row,
	u8 r, u8 g, u8 b, u8 shaded, f32 w);
/* The last nv (3 or 4) vertices' triangles; the indices added. */
int bust_gpu_stream_tris(bust_gpu_stream *s, int nv);
/* The last `count` indices into a batch: the last one when the key, blend and source match, else a new one. */
void bust_gpu_stream_batch(bust_gpu_stream *s, u32 tex, int blend, int count, int mode, int src);
/* Two streams exchanged (a layer drawn into through the frame's helpers). */
static inline void bust_gpu_stream_swap(bust_gpu_stream *a, bust_gpu_stream *b) { bust_gpu_stream const t = *a; *a = *b; *b = t; }
/* The stream's memory freed, its counts zeroed. */
void bust_gpu_stream_free(bust_gpu_stream *s);

/* The atlas's shelf packer: the rows of index-plane rectangles, and the first free row below them. */
typedef struct {
	bust_gpu_shelf *shelf;
	int count, cap, top;
} bust_gpu_shelves;

/* Room for a w x h rectangle in an atlas of atlas_w x atlas_h: the tightest shelf that fits (one at most a quarter and
 * 8 rows taller), else a new shelf of the height rounded up to 8. Its corner in *ox, *oy; false when the atlas is full. */
bool bust_gpu_shelves_place(bust_gpu_shelves *p, int atlas_w, int atlas_h, int w, int h, int *ox, int *oy);

/* The depth of the polygon at place n of the order (0 the first painted, the farthest): a step of 2^-16 nearer a place,
 * which a 24-bit buffer and a float hold exactly; past the last step the places share it. */
static inline f32 bust_gpu_order_depth(u32 n) { return (f32)(65534u - (n > 65533u ? 65533u : n)) / 65536.0f; }
/* The rectangles' under the polygons of an ordered frame: one step behind place 0. */
#define BUST_GPU_ORDER_FAR (65535.0f / 65536.0f)

/* A polygon's indices from its first corner: the triangle 0 1 2, and 0 2 3 for a quad (n 3 or 6). Written in place: a
 * small array of them copied on would stall on the copy's wider loads. */
static inline void bust_gpu_poly_indices(u32 *o, u32 first, int n)
{
	o[0] = first; o[1] = first + 1; o[2] = first + 2;
	if (n == 6) {
		o[3] = first; o[4] = first + 2; o[5] = first + 3;
	}
}

/* A polygon's n indices from `first` appended to the list, into its last batch when the key, blend, mode and source match. */
void bust_gpu_list_add(bust_gpu_list *l, u32 first, int n, u32 tex, int blend, int mode, int src);

/* A list's triangles in the other order (three indices a triangle). */
void bust_gpu_triangles_reverse(u32 *ix, int n);

/* The palette rows in the shaders' encoding: RGB by bit replication, alpha 0 for the canonical fully transparent texel,
 * else the STP bit (128 clear, 255 set). Freed by the caller; NULL when out of memory. */
u8 *bust_gpu_palette_rgba(bust_texture const *t);

/* ── the textures ── */

/* A texture as a back end holds it: its size and mode, and its place in the atlas. */
typedef struct {
	int w, h, rows;
	int mode;    /* 0 unused, 1 indexed, 2 direct */
	bool atlas;  /* indexed, held in the atlas at ax, ay, its palette rows from pbase (pcap of them reserved) */
	int ax, ay, pbase, pcap;
	int scale;   /* TEXTURE UPSCALING: an indexed plane held at this many times its size (upscale.h), w x h as it is */
	int filter;  /* the filter the shaders run on it (upscale.h BUST_UPSCALE_FILTER_*; 0: none) */
	bust_texels tk;   /* what kinds of texel it holds where (its ver from the atlas's texels_count) */
} bust_gpu_tex;

/* A scaled texture's scale - 1 goes to the shaders in two high bits of its width (aTex.z, the face record's tex[2]), and the
 * top bit is set where they filter it; its height's top bit (aTex.w, tex[3]) where that filter is CONTOUR's (the dancers'
 * sheets under ADAPTIVE, whose shaders run both). */
#define BUST_GPU_SCALE_SHIFT 13
#define BUST_GPU_FILTER_BIT 0x8000
#define BUST_GPU_CONTOUR_BIT 0x8000

/* The scale a back end holds t's plane at: t->scale for an indexed texture, else 1. */
static inline int bust_gpu_scale_of(bust_texture const *const t) { return !t->direct && t->scale > 1 ? t->scale : 1; }

/* The atlas's bookkeeping. Every indexed texture's index plane lies on shelves of one 8-bit integer texture, its palette
 * rows in one RGBA8 texture 256 wide, so a frame's opaque polygons draw in a few batches, not one a texture (about 450 a
 * battle frame: the draws' cost in the driver). A texture changed at its size is rewritten in place; a freed or moved
 * one's room is only taken back by a repack.
 *
 * The atlas starts small and grows with what is held: a placement that fails for want of rows asks for more (grow,
 * pal_grow), and the next repack (gfx.c bust_gfx_end) makes the larger image before the textures go up again. 4096 x 1024
 * index texels and 512 palette rows at first, doubled to 2048 rows, then by halves to 8192 (TEXTURE UPSCALING's scaled
 * planes; 3072 without), and 2048 palette rows: 4.7 MB for the menus' art. */
typedef struct {
	int w, h, pal_h, max_h, pal_max_h;
	bool grow, pal_grow;
	bool repacking;             /* between a back end's atlas_clear and atlas_repacked: the textures come again unchanged */
	bust_gpu_shelves packer;    /* the index planes' shelves */
	int pal_next;
	long lost;                  /* texels of regions no texture uses any more */
	bool no_room;               /* a texture found none */
	long want;                  /* texels the textures that found none would take (their scaled size), since the last repack */
	u32 layout;                 /* changes whenever a texture's place, palette or kind does (mesh_layout) */
	u32 texels_count;           /* counts the changes of the kinds of texel the textures hold (bust_gpu_tex tk.ver) */
} bust_gpu_atlas;

/* A place for e's plane (e->w x e->h times e->scale) and its e->rows palette rows, into e; false without room: the texture is then one of
 * its own until a repack. */
bool bust_gpu_atlas_put(bust_gpu_atlas *a, bust_gpu_tex *e);
/* Whether a repack would make room for a texture that found none. */
static inline bool bust_gpu_atlas_repack_wanted(bust_gpu_atlas const *a) { return a->no_room && (a->lost > 0 || a->grow || a->pal_grow); }
/* The rows an atlas grown past 2048 keeps free after a repack, for the textures a round's first frames bring (about 180
 * rows of the HUD's and the results'): a repack that leaves fewer asks for another at once (bust_gpu_atlas_spare), during
 * the load, not in the round's first frame. */
enum { BUST_GPU_ATLAS_SPARE = 512 };
static inline void bust_gpu_atlas_spare(bust_gpu_atlas *a)
{
	if (a->h > 2048 && a->h < a->max_h && a->h - a->packer.top < BUST_GPU_ATLAS_SPARE) {
		a->no_room = true;
		a->grow = true;
	}
}
/* The sizes the next repack grows to. */
static inline int bust_gpu_atlas_next_h(bust_gpu_atlas const *a)
{
	if (!a->grow) {
		return a->h;
	}
	/* doubled to 2048 rows, then by 512 (TEXTURE UPSCALING), as many steps at once as the rows packed and those wanted take
	 * (an eighth more for the shelves' gaps: the repack packs the tallest first, gfx.c repack_send) and, past 2048,
	 * BUST_GPU_ATLAS_SPARE */
	long need = a->packer.top - a->lost / a->w + (a->want + a->want / 8) / a->w;
	need += need > 2048 ? BUST_GPU_ATLAS_SPARE : 0;
	int n = a->h;
	do {
		n = n < 2048 ? n * 2 : n + 512;
	} while (n < need && n < a->max_h);
	return n < a->max_h ? n : a->max_h;
}
static inline int bust_gpu_atlas_next_pal_h(bust_gpu_atlas const *a) { return !a->pal_grow ? a->pal_h : a->pal_h * 2 < a->pal_max_h ? a->pal_h * 2 : a->pal_max_h; }
/* Emptied for a repack (the textures' `atlas` is the caller's to clear). */
void bust_gpu_atlas_empty(bust_gpu_atlas *a);

/* Whether t is the texture e holds, as it stands: its size, and whether it can be rewritten in its place in the atlas
 * (bust_gpu_tex_in_place), or is an indexed one with the same palette rows (bust_gpu_tex_same_rows). */
static inline bool bust_gpu_tex_same_size(bust_gpu_tex const *e, bust_texture const *t)
{
	return e->w == (int)t->w && e->h == (int)t->h && (e->mode != 1 || e->scale == bust_gpu_scale_of(t));
}
static inline bool bust_gpu_tex_in_place(bust_gpu_tex const *e, bust_texture const *t)
{
	return e->atlas && !t->direct && bust_gpu_tex_same_size(e, t) && (int)t->clut_count <= e->pcap;
}
static inline bool bust_gpu_tex_same_rows(bust_gpu_tex const *e, bust_texture const *t)
{
	return e->mode == 1 && !t->direct && bust_gpu_tex_same_size(e, t) && e->rows == (int)t->clut_count;
}
/* Whether the w x h texels at x, y can be rewritten alone: an indexed texture held at t's size, the rectangle inside it. */
static inline bool bust_gpu_tex_rect_ok(bust_gpu_tex const *e, bust_texture const *t, int x, int y, int w, int h)
{
	return e->mode == 1 && !t->direct && bust_gpu_tex_same_size(e, t) && x >= 0 && y >= 0 && x + w <= e->w && y + h <= e->h;
}
/* The rectangle x, y, w, h of t's scaled plane at scale s: from the part gfx.c is sending (t->patch) where the rectangle
 * lies in it, from t->scaled where it is held (*stride its rows'), else its
 * texels repeated in a new block (*owned; rows w * s apart): no back end scales, gfx.c's threads do (gfx.c up_*) and send
 * what the scaled plane changes themselves. NULL out of memory. */
u8 const *bust_gpu_scaled_part(bust_texture const *t, int s, int x, int y, int w, int h, int *stride, bool *owned);
/* t's plane as a back end holds it: scaled by e->scale (t->scaled where gfx.c holds it, else its texels repeated in a new
 * block, the caller's to free, *owned set), else t's own; NULL out of memory. */
u8 const *bust_gpu_plane(bust_gpu_tex const *e, bust_texture const *t, bool *owned);

/* e's kinds of texel in a rectangle of it, and with `palette` its rows' entries. */
void bust_gpu_tex_keep(bust_gpu_atlas *a, bust_gpu_tex *e, bust_texture const *t, int x, int y, int w, int h, bool palette);

/* A direct texture's texels in the shaders' encoding: the plane's alpha is 0, 254 (STP set) or 255 (clear), theirs 0, 255
 * (set) or 128 (clear). Freed by the caller; NULL when out of memory. And n texels' alpha back, in place. */
u8 *bust_gpu_direct_rgba(bust_texture const *t);
void bust_gpu_direct_alpha_back(u8 *px, size_t n);

/* ── a frame ── */

typedef struct { s16 x, y, w, h; u32 color; } bust_gpu_rect;

/* A frame being made: what its polygons, rectangles, mesh faces and layers become before the graphics API sees them.
 *
 * The painter's order drawn through the depth buffer (.claude/docs/engine/VULKAN.md): a polygon's depth is its place in
 * the order, so the unblended polygons can go first in any order and the blended ones after them, in order. The frame's
 * own lists then hold the polygons whose texels are all opaque (drawn by a shader that cannot discard: a tile-based GPU
 * shades only what they leave visible, of themselves and of everything behind them), `cut` those with a transparent texel
 * and the opaque texels of the blended textured ones, `blended` the blended draws. */
typedef struct {
	int w, h;                    /* the target */
	int depth_buffer;            /* gfx.h BUST_DEPTH_* */
	u32 clear_color;
	bool ended;
	u8 poly_scene;               /* the next polygons' scene part (gfx.h bust_gfx_part; 0 not the scene's: a shader effect's shade stage is theirs alone) */
	bool frame_up;               /* the last frame's copy has its rows upwards (OpenGL) */
	bust_gpu_stream st;
	/* the screen layer, in a space su_w x su_h over the window, and the flat layer, in the drawing space fu_w x fu_h over
	 * the picture's rectangle: the present draws the picture, the flat layer, the screen layer */
	bust_gpu_stream screen_st, flat_st;
	int su_w, su_h, fu_w, fu_h;
	bust_gpu_rect *pre, *post;   /* the rectangles under the polygons and over them */
	int pre_count, pre_cap, post_count, post_cap;
	f32 quad_z;                  /* bust_gpu_frame_quad's depth */
	u16 cur_tex[4], cur_pal[4];  /* the next vertices' aTex / aPal */
	u16 flat_tex[4], flat_pal[4];   /* an untextured polygon's: the atlas's neutral texel */
	bool mesh_frame;             /* this frame draws mesh faces: the polygons' depth goes through the meshes' map */
	bool mesh_whole;             /* they are all on whole pixels (w 1: nothing for the GPU to cut) */
	bool order_on;               /* the painter's order through the depth buffer is allowed */
	bool order_barred;           /* a shader effect's shade stage has no solid variant (OpenGL) */
	bool order_scene_on;         /* and the scene's depth drawn the tested faces first (order_state 3) */
	int order_state;             /* this frame: 0 not decided yet, 1 ordered, 2 not, 3 the scene's depth ordered */
	int wave;                    /* order_state 3: the wave being painted (gpu_draw.c wave_writer) */
	bool wave_writer;            /* and whether a tested face was painted in it */
	bool in_layer;               /* a layer's polygon is being added: never ordered */
	u32 order_next;              /* the next polygon's place */
	u32 rank_next;               /* BUST_DEPTH_SCENE: the next zgroup polygon's place among the frame's (bust_gfx_rank_bias) */
	bust_gpu_list cut, blended;
	f32 *morder;                 /* a mesh corner's depth by its number in the meshes' buffer, this frame's faces alone */
	int morder_cap, morder_lo, morder_hi;
	bust_texels_memo tmemo;      /* the polygons' answers of an ordered frame */
} bust_gpu_frame;

void bust_gpu_frame_begin(bust_gpu_frame *f, u32 clear_color);
void bust_gpu_frame_free(bust_gpu_frame *f);
/* Between two frames: the frame's three lists given back, however large one frame made them (each grows again from nothing
 * with the next frame's polygons). */
void bust_gpu_frame_trim(bust_gpu_frame *f);
/* A rectangle clipped to the target, as the software path clips: under the polygons, or over them once the frame ended. */
void bust_gpu_frame_rect(bust_gpu_frame *f, int x, int y, int w, int h, u32 color);
/* The untextured polygons' texel is the first thing placed in an empty atlas: one index texel (0) and one palette row whose
 * entry 0 is 128 on every channel, opaque, STP clear, so the modulation (texel * colour / 128) gives the colour itself.
 * Its place is kept as flat_tex / flat_pal; `row` gets the palette row to upload. False without room. */
bool bust_gpu_frame_flat_place(bust_gpu_frame *f, bust_gpu_atlas *a, u8 row[256 * 4]);
/* A flat quad into the stream. */
void bust_gpu_frame_quad(bust_gpu_frame *f, int x, int y, int w, int h, u32 color);
/* A polygon; t its texture, NULL when it has none, shows the last frame, or the texture is gone (nothing is drawn). */
void bust_gpu_frame_poly(bust_gpu_frame *f, bust_poly const *p, bust_gpu_tex const *t);
/* A polygon and a rectangle of a layer (&f->screen_st, &f->flat_st). */
void bust_gpu_frame_layer_poly(bust_gpu_frame *f, bust_gpu_stream *layer, bust_poly const *p, bust_gpu_tex const *t);
void bust_gpu_frame_flat_rect(bust_gpu_frame *f, int x, int y, int w, int h, u32 color);
/* A mesh face's texture as the vertices address it, and its batch: pf's key, mode and atlas from its texture and blend.
 * False when the texture is gone. */
bool bust_gpu_frame_mesh_place(bust_gpu_frame const *f, bust_gpu_tex const *t, bust_mesh_pface *pf, u16 tex[4], u16 pal[4]);
/* Faces in drawing order, among the polygons: face[0..n) of the pool (of `total` faces; none dead), each with what
 * bust_gpu_frame_mesh_place gave for it and the kinds of texel it spans (bust_gpu_texels). A face's corners are the four
 * from 4 x its number in the meshes' vertices. */
void bust_gpu_frame_mesh_faces(bust_gpu_frame *f, bust_mesh_pface const *pool, int total, u32 const *face, int n);

/* ── a back end's part of it ── */

/* What gfx.c fills and reads without asking which back end it is (bust_gl_base, bust_vk_base). */
typedef struct {
	bust_gpu_frame f;
	bust_gpu_atlas atlas;
	void const *tex;         /* the back end's texture records by id - 1, each beginning with its bust_gpu_tex */
	size_t tex_size;         /* a record's */
	u32 tex_cap;
	int filter;              /* the scaled planes' filter the shaders run (upscale.h BUST_UPSCALE_FILTER_*); 0 where they have none */
	bool letters;            /* that filter is the lettering's alone: the scene's planes are drawn without (a weak GPU) */
} bust_gpu;

/* The filter a back end's shaders run on t's plane (BUST_UPSCALE_FILTER_*; 0: none): its method's, for a scaled one where
 * the back end has that filter on; ADAPTIVE's only on a plane that holds its texels' blends (bust_texture.classed); and
 * CONTOUR's under ADAPTIVE's shaders too. None on the scene's where the filter is the lettering's alone. */
static inline int bust_gpu_filtered(bust_gpu const *g, bust_texture const *t)
{
	if (!g->filter || bust_gpu_scale_of(t) <= 1 || (g->letters && t->scene != BUST_SCENE_TEXT)) {
		return BUST_UPSCALE_FILTER_NONE;
	}
	int const f = bust_upscale_filter(t->method);
	if (f == g->filter) {
		return f == BUST_UPSCALE_FILTER_ADAPTIVE && !t->classed ? BUST_UPSCALE_FILTER_NONE : f;
	}
	return g->filter == BUST_UPSCALE_FILTER_ADAPTIVE && f == BUST_UPSCALE_FILTER_CONTOUR ? f : BUST_UPSCALE_FILTER_NONE;
}

/* The texture `id`; NULL when there is none (0, the last frame). */
static inline bust_gpu_tex const *bust_gpu_tex_of(bust_gpu const *g, u32 id)
{
	return id && id <= g->tex_cap ? (bust_gpu_tex const *)((u8 const *)g->tex + (id - 1) * g->tex_size) : NULL;
}
static inline void bust_gpu_poly(bust_gpu *g, bust_poly const *p) { bust_gpu_frame_poly(&g->f, p, bust_gpu_tex_of(g, p->texture)); }
static inline void bust_gpu_layer_poly(bust_gpu *g, bust_gpu_stream *layer, bust_poly const *p)
{
	bust_gpu_frame_layer_poly(&g->f, layer, p, bust_gpu_tex_of(g, p->texture));
}
/* How many texels past a polygon's box its fragments' kinds may come from: one under CONTOUR's filter (the fragment is
 * the heaviest index of the new texels around it, so a new texel's beside its own), else none. A scaled texture's cells
 * hold the kinds of their new texels (texels.h bust_texels_cells), a neighbour's index among them; SMOOTH's and
 * ADAPTIVE's filters blend colours into the fragment's own new texel and keep its kind (vk/scene.frag FILTER). A margin on
 * every scaled texture put the polygons a texel from a transparent one on the lists that test for it, in twice the
 * batches. */
static inline int bust_gpu_texel_margin(bust_gpu_tex const *e) { return e->scale > 1 && e->filter == BUST_UPSCALE_FILTER_CONTOUR ? 1 : 0; }

/* The kinds of texel a texture holds in u0..u1, v0..v1 under a palette row (texels.h BUST_TEXELS_*), the margin around it
 * in: every kind when it cannot tell. A polygon is drawn by the kinds it spans (gpu_draw.c order_indices). The version
 * changes when a texture's answers may have (an upload, a palette whose entries change kind), the atlas's texels_count when
 * any texture's did. */
static inline int bust_gpu_texels(bust_gpu const *g, u32 id, int row, int u0, int v0, int u1, int v1)
{
	bust_gpu_tex const *e = bust_gpu_tex_of(g, id);
	int const m = e ? bust_gpu_texel_margin(e) : 0;
	return e ? bust_texels_of(&e->tk, e->mode, e->w, e->h, e->rows, row, u0 - m, v0 - m, u1 + m, v1 + m) : BUST_TEXELS_ALL;
}
static inline u32 bust_gpu_texels_version(bust_gpu const *g, u32 id) { bust_gpu_tex const *e = bust_gpu_tex_of(g, id); return e ? e->tk.ver : 0; }

#endif
