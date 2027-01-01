/* gfx.c — PS1 software renderer (512x240).
 *
 * Framebuffer format: 0xAARRGGBB (alpha in the top byte, colour as
 * 0x00RRGGBB). Rasterised pixels are written with alpha = 0xFF;
 * `bust_gfx_begin` stores the clear colour verbatim.
 *
 * Depth: the ordering table sorts polygons by their average vertex Z and
 * draws them FAR TO NEAR. The sort key here is the average of the vertices'
 * 1/z: the smallest average (the furthest polygon) is drawn first, the
 * largest (the nearest) last, so the nearest polygon is painted last and
 * wins.
 *
 * Texturing is affine; Gouraud colours interpolate linearly in screen space.
 *
 * Winding: screen space has +Y down, so a polygon that appears
 * counter-clockwise to the viewer has a negative shoelace area. The disc data
 * emits CCW-front, so with `double_sided == false` the polygons kept are the
 * negative-area ones.
 */

#include "gfx.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../format/formats.h"
#include "../util/jobs.h"
#include "../util/pool.h"
#include "../util/sect.h"
#include "ff.h"
#include "gfx_gl.h"
#include "mesh_chip.h"
#include "mesh_soft.h"
#include "upscale.h"
#ifdef BUST_VULKAN
#include "gfx_vk.h"
#define VK_CALL(stmt) do { if (r->vk) { stmt; } } while (0)
#else
#define VK_CALL(stmt) do { } while (0)
#endif

enum {
	GFX_SUB_BITS = 4,
	GFX_SUB = 1 << GFX_SUB_BITS,
	GFX_SUB_HALF = GFX_SUB / 2,
};

typedef struct {
	bust_poly p;
	u32 seq;   /* submission order, used as a stable tie-break */
	bool flat;                 /* submitted to the flat layer (bust_gfx_flat_begin) */
	bool twod;                 /* a 2D part's, in a frame without a layer (bust_poly.no_depth under the depth buffer) */
	/* set by bust_gfx_end's pass before the bands (software): */
	bool draw;                 /* not culled, its texture found */
	bust_texture const *tex;
	u32 const *lut;            /* tex_lut's, built before the threads read it */
	int y0, y1;                /* the rows it can cover (a bound): a band outside skips it */
	u8 scene;                  /* submitted under bust_gfx_set_scene: the 3D scene's part (gfx.h bust_gfx_part), else 0 */
} gfx_entry;

enum { FF_MATS_BITS = 9, FF_MATS = 1 << FF_MATS_BITS };   /* the places of the pipeline's ready materials (ff_material) */

/* What the reference driver holds as a chip that keeps a frame's corners (a driver with `keep_direct`, `run_kept` and
 * `material`): the corners in the direct form, on the rasteriser's steps of the frame, and the states made ready. */
struct ff_ref_held {
	bust_ff_dvtx *v;
	int count, cap, asked;
	bust_ff_places places;
	bust_ff_state mat[BUST_FF_MATERIALS];
};

struct bust_renderer {
	u32 *fb;            /* the colour buffer, 0xAARRGGBB */
	int width, height;
	/* The depth buffer, when the Z-buffer mode is on. It holds the same
	 * 16-bit depth the projection produces, so the two agree on what
	 * "nearer" means. */
	s32 *zbuf;
	u8 *mask;            /* the GPU mask bit per pixel, cleared each frame */
	size_t mask_size;
	bust_depth_mode depth_mode;
	bust_texture *tex;
	bust_texture *orig;  /* per texture: its uploaded pixels and palette, kept at its first change (bust_gfx_texture_revert) */
	u32 **lut;           /* per indexed texture: its palette expanded (tex_lut), built at its first draw, dropped on a change */
	u32 tex_count, tex_cap;
	/* Under a GPU back end a texture's plane (its index bytes, or a direct one's pixels) is the GPU's alone once it has
	 * gone two frames unread: `tex_out` marks a plane given up (bit 0), fetched back by tex_need for whoever reads or
	 * writes it, `tex_used` the frame of its last use. The fetch waits for the GPU, so a plane fetched back twice (the
	 * count is tex_out's other bits) stays from then on: a texture a stage writes into every few frames would otherwise
	 * cost the frame its overlap with the GPU each time. The palettes stay. BUST_TEX_KEEP=1 keeps every plane
	 * (tex_keep). */
	u8 *tex_out;
	u32 *tex_used;
	u32 frame_no;
	bool tex_keep;
	/* Under a chip that reads four bits a texel (ff.h caps.nibble_planes) a plane of 16 colours is held that way alone
	 * (bust_texture.nib), marked given up as a GPU's: the chip draws from it where it lies, a block is written into it as
	 * it is, and tex_need makes the bytes again for whoever reads them. */
	bool nib_chip;
	size_t tex_freed;    /* the planes' bytes given up since the heap's last trim */
	gfx_entry *ents;
	u32 ent_count, ent_cap;
	bool screen;              /* bust_gfx_screen_begin: the polygons go to the GL back end's screen layer */
	f32 screen_sx, screen_sy; /* the caller's space onto the layer's (bust_gfx_screen_begin; 1 when they are one) */
	/* The GL back end's block copies waiting for the frame's end: a texture's rectangles merged into one upload (each
	 * glTexSubImage2D into the atlas costs about 25 us on radeonsi; HAM's counter copies up to eight a frame). */
	struct { u32 id; int x0, y0, x1, y1; } gl_rects[16];
	int gl_rect_n;
	int group;                /* bust_gfx_set_group */
	bust_gfx_measure meas[BUST_GROUP_COUNT], meas_last[BUST_GROUP_COUNT];
	/* the part of a group's sums (bust_gfx_measure.sx, .sy) made of whole coordinates, added as integers: the original's
	 * projection gives nothing else, and a processor without double-precision arithmetic adds them at no cost. The frame's
	 * end adds them to the doubles' (both sums are exact, so the total is the one the doubles alone gave) */
	s64 meas_whole[BUST_GROUP_COUNT][2];
	gfx_entry *ents_sorted;   /* the gather's target, swapped with ents (gather_entries: the software path's alone) */
	u32 sorted_cap;           /* ents_sorted's entries (0 until a gather; grown to ent_cap there) */
	u32 *sort_keys;           /* sort_entries' work: two key/index arrays of ent_cap pairs each */
	/* The frame's items in submission order: a polygon (its entry) or a mesh face (MESH_REF | its number in the pool).
	 * Each has its sort key as an ordered integer, apart from the entries: the sort reads the keys alone. */
	u32 *key_bits, *item_ref;
	u32 item_count, item_cap;
	struct mesh_pool *mp;     /* the GPU meshes (bust_gfx_mesh_create), made at the first one */
	u32 mesh_epoch;
	u32 frame_serial;         /* bust_gfx_frame */
	int mesh_drawn;           /* bust_gfx_mesh_drawn */
	int mesh_skipped;         /* bust_gfx_mesh_skipped */
	bool mesh_skip_off;       /* bust_gfx_set_mesh_skip */
	bool chip_drawn;          /* the frame has faces of a mesh the chip transforms (mesh_chip.h) */
	bool measure_only;        /* bust_gfx_set_measure_only */
	bool unmeasured;          /* bust_gfx_set_measuring: off */
	bust_gl *gl;        /* the GL back end, or NULL for software */
	bust_gpu *gpu;      /* the GPU back end's frame and textures, whichever is attached (gpu_set), or NULL */
	bust_ff *ff;        /* the fixed-function pipeline (ff.h), which then takes the polygons the rasteriser would draw; or NULL */
	u32 ff_mat_key[FF_MATS];    /* the mesh faces' materials the layer has ready (ff_material): each one's word, */
	s16 ff_mat_slot[FF_MATS];   /* its number there, */
	u32 ff_mat_epoch;           /* and the layer's count they stand under */
	int ff_mat_count;
	bool ff_reference;  /* its driver is the reference one below: the runs are rasterised into the frame here */
	struct ff_ref_held *ff_held;   /* what the reference driver holds as a chip that keeps a frame's corners; or NULL */
	int ff_shaded;      /* while the reference driver draws a run: 1 its triangles are not shaded ones, 2 they are (0: by the polygon) */
#ifdef BUST_VULKAN
	bust_vk *vk;        /* the Vulkan back end, or NULL */
#endif
	bust_pool *pool;    /* the software draw's threads, made at its first frame */
	bool ps1_colour;    /* 15-bit colour and the dither */
	bool frame16;       /* the frame asked for in 16 bits (bust_gfx_set_frame16) */
	bool no_dither;     /* the dither switched off (a zeroed renderer dithers) */
	int upscale;        /* TEXTURE UPSCALING: the scene's textures' scale under a GPU back end (bust_gfx_set_upscale; 0 or 1 none) */
	int upscale_method; /* TEXTURE UPSCALING's method: upscale.h's (bust_gfx_set_upscale_method) */
	int weak;           /* bust_gfx_gpu_weak's answer + 1; 0 until asked */
	int upscale_dancers;  /* the most ADAPTIVE scales the dancers' textures by (bust_gfx_set_upscale_dancers) */
	int upscale_text;     /* the lettering's scale (bust_gfx_set_upscale_text; 0 or 1: as it is) */
	int upscale_text_method;
	u32 up_serial;      /* the last identity given a scaled plane (bust_texture.serial) */
	bust_jobs *jobs;    /* ADAPTIVE's planes scaled off the drawing thread (up_frame), made at the first one */
	int up_jobs;        /* the works queued and not yet taken back */
	int up_planes, up_stale;   /* the planes installed and the stale ones dropped so far (bust_gfx_upscale_counts) */
	u64 up_ns, up_texels;      /* the workers' time scaling and the new texels sent to the GPU so far (bust_gfx_upscale_cost) */
	bool up_sync;       /* BUST_UPSCALE_SYNC: no thread, each plane scaled at the frame's end it is wanted in */
	bool rows_new;      /* some texture has cells whose rows it is not scaled for (bust_texture.dirty) */
	u64 use_memo[1024]; /* row_use's last boxes, by their hash */
	bool scaled_held;   /* some texture holds its scaled plane for a repack (tex_scaled) */
	u32 scaled_frame;   /* the frame the last one was made in */
	int view_w, view_h; /* the drawing space; 0 = the framebuffer's own */
	/* the drawing space's scale onto the frame, kept from the sizes (view_scale_update): `viewed` when a view or an origin
	 * is set, then the pixels a unit takes across and down (1 without a view of that axis) */
	bool viewed;
	f32 vsx, vsy;
	int view_y0;        /* the drawing space's y at the framebuffer's top (bust_gfx_set_view_y0) */
	/* the flat layer (gfx.h bust_gfx_flat_begin) */
	int flat_w, flat_h;       /* its size in pixels, the picture's on the output (0: no layer) */
	bool flat_on;             /* between flat_begin and flat_end: what is submitted goes to the layer */
	f32 clip_y0, clip_y1;     /* bust_gfx_set_clip_y: the band drawn in; equal: none */
	f32 clip_x0, clip_x1;     /* bust_gfx_set_clip_x: the columns drawn in; equal: none */
	bool twod_on;             /* between them without a layer: the 2D parts' polygons, in the frame */
	bool flat_frame;          /* this frame has a layer */
	bool flat_baked;          /* and it is in the frame as well (a read-back, flat_bake) */
	bool ended;               /* bust_gfx_end ran: a rectangle now goes over the layer's polygons */
	u32 late_polys;           /* polygons submitted after bust_gfx_end (dropped: bust_gfx_late_polys) */
	bust_poly *flat_polys;    /* the layer's polygons in draw order, in the drawing space, kept until the next begin */
	u32 flat_count, flat_cap;
	struct flat_rect { int x, y, w, h; u32 color; } *flat_rects;   /* its rectangles: flat_pre of them under the polygons */
	u32 flat_rect_count, flat_rect_cap, flat_pre;
	u32 *flat_fb;             /* software: the layer's pixels, the frame stretched under them */
	u8 *flat_mask;
	size_t flat_fb_size;
	bust_texture frame;  /* BUST_GFX_FRAME_TEXTURE: the last frame, at the framebuffer's size (software) */
	bool frame_used;     /* a poly of this frame sampled it: keep a copy at the next begin */
	/* the framebuffer's pixels this frame's polys sample from it (x0, y0, x1, y1; empty: x1 <= x0), and the frame
	 * before's: the next begin bakes the layer there alone */
	int frame_box[4], frame_box_last[4];
	bool scene_on;       /* bust_gfx_set_scene */
	f32 outline_w[BUST_PART_EFFECTS + 1], outline_rgb[3];   /* bust_gfx_set_outline: each part's line width (0 none), the colour */
	bool outline_on, outline_marks;
	int scene_h, scene_x_shift;   /* the scene's projection (bust_gfx_set_scene_view); h 0 none */
};

#define MESH_REF 0x80000000u
/* With MESH_REF: the opaque faces of a mesh the chip transforms, as one item (the mesh's number in the pool). */
#define MESH_CHIP 0x40000000u

/* The GPU meshes: every mesh's faces in one array of records, mirrored by the back end for its vertex shader, and the
 * frame's nodes and meshes as the back ends' uniform blocks take them. */
typedef bust_mesh_pface pool_face;

typedef struct {
	int face0, faces, node0, nodes;
	bool hull;          /* this frame its faces are also an outline's hull */
	bust_msoft *soft;   /* under the fixed-function pipeline: its faces transformed here (mesh_soft.h) */
	bust_mchip *chip;   /* its faces transformed by the chip (mesh_chip.h); `soft` lights it */
	bool layer;         /* with `chip`: a layer (gfx.h bust_mesh_gface.layer), one item of the frame */
} pool_mesh;

typedef struct mesh_pool {
	bust_mesh_rec *v;
	pool_face *f;
	/* under the fixed-function pipeline, a face the frame draws: where its corners are kept (ff.h bust_ff_keep; -1: they
	 * are not), and whether the console dithers it */
	int *kept_at;
	u8 *kept_shaded;
	/* and each face's material in one word, for the sorted walk (ff_key; FF_KEY_NONE: it has none that fits a word) */
	u32 *ff_key;
	int visible_mesh, visible_n;   /* the mesh whose list bust_gfx_mesh_visible left tested, and its length (0: none) */
	int faces, face_cap;
	pool_mesh m[BUST_MESH_MAX];
	int meshes, nodes;
	int dirty0, dirty1;   /* the faces [dirty0, dirty1) are not in the back end's buffer yet */
	u32 layout;           /* the back end's texture layout the corners' places were made under */
	u32 texels_seen;      /* the back end's count of texel-kind changes + 1 the faces' kinds were worked out under (0: not) */
	bool used;            /* this frame draws mesh faces */
	bool floats;          /* and some by the float transform (a distance a corner, cut at the near plane by the GPU) */
	/* the frame's uniform blocks (gfx_gl.c mesh_vs): a node's matrix rows; its light rows (w: IR0, the hidden flag, its
	 * mesh); a mesh's colour matrix rows (w: the back colour) and kind, h, lit, light model; its view scale, its near plane,
	 * its own colour (r | g << 8 | b << 16), its part and its outline's mark (the frame's alpha on the line), then its
	 * outline's colour and width (bust_gfx_set_outline; 0: none) */
	s32 node_m[BUST_MESH_NODES_MAX][3][4];
	s32 node_l[BUST_MESH_NODES_MAX][3][4];
	s32 mesh_i[BUST_MESH_MAX][4][4];
	f32 mesh_f[BUST_MESH_MAX][3][4];
	u32 *hand_face;     /* a chip's mesh: the frame's faces handed back to the processor (mesh_chip.h), and their depths */
	f32 *hand_depth;
	int hand_cap;
} mesh_pool;

/* A GPU back end draws the frame (GL or Vulkan): no software rasterisation, the entries sorted without the gather. */
static bool gpu(bust_renderer const *const r) { return r->gpu != NULL; }
/* The fixed-function pipeline over a chip: the frame is the driver's, none is drawn here. */
static bool ff_chip(bust_renderer const *const r) { return r->ff && !r->ff_reference; }

/* ── small helpers ─────────────────────────────────────────────────────────── */

/* floorf for a texel coordinate (|f| < 2^31), inline: floorf is a libm call per pixel on a baseline x86-64 build (no
 * SSE4.1 rounding), and two of them were the rasterizer's hottest line after the wrap's divisions. */
static inline s32 floor_s32(f32 f)
{
	s32 i = (s32)f;
	return f < (f32)i ? i - 1 : i;
}

static u32 ps1_channel(u32 v, int d)
{
	s32 x = (s32)v + d;
	if (x < 0) {
		x = 0;
	}
	if (x > 255) {
		x = 255;
	}
	return bust_expand5((u32)x >> 3);
}

/* ps1_channel as a table for the row walk: [d + 4][v], v up to 511 (a modulated channel before its clamp to 255, which
 * the table folds in): the quantiser's clamp, cut and bit replication were a quarter of a 2D screen's raster time. */
static u8 ps1_tab[9][512];

static void ps1_tab_init(void)
{
	static bool done;
	if (done) {
		return;
	}
	for (int d = -4; d <= 4; d++) {
		for (u32 v = 0; v < 512; v++) {
			ps1_tab[d + 4][v] = (u8)ps1_channel(v > 255 ? 255 : v, d);
		}
	}
	done = true;
}

/* ── textures ──────────────────────────────────────────────────────────────── */

/* A freed slot is taken again once two frames have ended since its free (bust_gfx_free_texture): nothing queued with
 * the old texture is still to be drawn. Without it the five tables grew with every texture made and freed, and a movie
 * makes one a picture (604 the opening): a title left to its demo and movie reached 65,536 slots, 6 MB. */
static u32 tex_reuse_slot(bust_renderer *const r)
{
	for (u32 i = 0; i < r->tex_count; i++) {
		bust_texture const *const t = &r->tex[i];
		if (t->w == 0 && t->id == i + 1 && r->frame_no - r->tex_used[i] >= 2) {
			memset(&r->tex[i], 0, sizeof(bust_texture));
			memset(&r->orig[i], 0, sizeof(bust_texture));
			r->lut[i] = NULL;
			r->tex_out[i] = 0;
			r->tex_used[i] = r->frame_no;
			return i + 1;
		}
	}
	return 0;
}

static u32 tex_alloc_slot(bust_renderer *const r)
{
	u32 const again = tex_reuse_slot(r);
	if (again) {
		return again;
	}
	if (r->tex_count == r->tex_cap) {
		u32 const cap = r->tex_cap ? r->tex_cap * 2 : 8;
		bust_texture *const n = bust_realloc(r->tex, cap * sizeof(bust_texture));
		if (!n) {
			return 0;
		}
		r->tex = n;
		bust_texture *const o = bust_realloc(r->orig, cap * sizeof(bust_texture));
		if (!o) {
			return 0;
		}
		r->orig = o;
		u32 **const l = bust_realloc(r->lut, cap * sizeof(u32 *));
		if (!l) {
			return 0;
		}
		r->lut = l;
		u8 *const to = bust_realloc(r->tex_out, cap);
		if (!to) {
			return 0;
		}
		r->tex_out = to;
		u32 *const tu = bust_realloc(r->tex_used, cap * sizeof(u32));
		if (!tu) {
			return 0;
		}
		r->tex_used = tu;
		r->tex_cap = cap;
	}
	memset(&r->tex[r->tex_count], 0, sizeof(bust_texture));
	memset(&r->orig[r->tex_count], 0, sizeof(bust_texture));
	r->lut[r->tex_count] = NULL;
	r->tex_out[r->tex_count] = 0;
	r->tex_used[r->tex_count] = r->frame_no;
	r->tex_count++;
	return r->tex_count;   /* texture id == slot index + 1 */
}

/* A four-bit plane's texels x0 to x0 + w of the row at `row`, as bytes, and bytes into them. */
static void nib_get(u8 const *const row, int const x0, int const w, u8 *const out)
{
	for (int i = 0; i < w; i++) {
		int const x = x0 + i;
		out[i] = (u8)(row[x >> 1] >> ((x & 1) * 4) & 0xf);
	}
}

static void nib_put(u8 *const row, int const x0, int const w, u8 const *const in)
{
	for (int i = 0; i < w; i++) {
		int const x = x0 + i, shift = (x & 1) * 4;
		row[x >> 1] = (u8)((row[x >> 1] & ~(0xf << shift)) | (in[i] & 0xf) << shift);
	}
}

/* A plane of bytes as one of four bits a texel (free), or NULL: without memory, or with an index past 15. */
static u8 *nib_from(u8 const *const index, u32 const w, u32 const h)
{
	size_t const n = (size_t)w * h, row = bust_texture_nib_row(w);
	u8 any = 0;
	for (size_t i = 0; i < n; i++) {
		any |= index[i];
	}
	u8 *const nib = any > 0xf ? NULL : bust_calloc(row, h);
	for (u32 y = 0; nib && y < h; y++) {
		u8 const *const in = index + (size_t)y * w;
		u8 *const out = nib + (size_t)y * row;
		for (u32 x = 0; x + 1 < w; x += 2) {
			out[x >> 1] = (u8)(in[x] | in[x + 1] << 4);
		}
		if (w & 1) {
			out[w >> 1] = in[w - 1];
		}
	}
	return nib;
}

static void nib_to(u8 const *const nib, u32 const w, u32 const h, u8 *const index)
{
	size_t const row = bust_texture_nib_row(w);
	for (u32 y = 0; y < h; y++) {
		nib_get(nib + (size_t)y * row, 0, (int)w, index + (size_t)y * w);
	}
}

/* Texture `id`'s plane as four bits a texel, for the chip that reads it so, when its indices fit: the bytes go. One
 * that does not fit is marked as a plane that stays, and not looked at again. */
static void tex_pack(bust_renderer *const r, u32 const id)
{
	bust_texture *const t = &r->tex[id - 1];
	if (!r->nib_chip || r->tex_keep || t->direct || !t->index || t->nib || t->scale > 1 || r->tex_out[id - 1] >= 4) {
		return;
	}
	t->nib = nib_from(t->index, t->w, t->h);
	if (!t->nib) {
		r->tex_out[id - 1] |= 4;
		return;
	}
	bust_free(t->index);
	t->index = NULL;
	r->tex_out[id - 1] |= 1;
}

/* The texture's plane is in memory: fetched back from the GPU where it was given up (`count`: as one of the fetches that
 * make it stay). False when it cannot be had. */
static bool tex_fetch(bust_renderer *r, u32 id, bool count)
{
	bust_texture *t = &r->tex[id - 1];
	r->tex_used[id - 1] = r->frame_no;
	if (!(r->tex_out[id - 1] & 1)) {
		return true;
	}
	size_t const n = (size_t)t->w * t->h * (t->direct ? 4 : 1);
	u8 *p = bust_alloc(n);
	bool ok = false;
	if (p && t->nib) {
		nib_to(t->nib, t->w, t->h, p);
		bust_free(t->nib);
		t->nib = NULL;
		t->index = p;
		r->tex_out[id - 1] = (u8)((r->tex_out[id - 1] & ~1) + (count && r->tex_out[id - 1] < 4 ? 2 : 0));
		if (r->ff) {
			bust_ff_texture(r->ff, id, t);   /* the chip reads the bytes from here on */
		}
		return true;
	}
	if (p && r->nib_chip && !t->direct) {
		/* given up to the chip's own copy (tex_give_up): read once, it stays here */
		ok = bust_ff_texture_read(r->ff, id, p);
		r->tex_out[id - 1] |= 8;
	} else if (p && r->gl) {
		ok = bust_gl_texture_read(r->gl, id, p);
	}
#ifdef BUST_VULKAN
	else if (p && r->vk) {
		ok = bust_vk_texture_read(r->vk, id, p);
	}
#endif
	if (!ok) {
		bust_free(p); bust_errorf("gfx: texture %u's pixels could not be read back\n", (unsigned)id); return false;
	}
	if (t->direct) {
		t->rgba = p;
	} else {
		t->index = p;
	}
	r->tex_out[id - 1] = (u8)((r->tex_out[id - 1] & ~1) + (count && r->tex_out[id - 1] < 4 ? 2 : 0));
	return true;
}

static bool tex_need(bust_renderer *const r, u32 const id) { return tex_fetch(r, id, true); }

/* A texture for a draw. A chip that holds four-bit planes draws from its own view of every plane (ff.h): nothing reads
 * the texels here, so a plane is neither made bytes again nor counted as read. */
static bust_texture const *tex_drawn(bust_renderer *const r, u32 const id)
{
	if (r->nib_chip && id && id <= r->tex_count) {
		bust_texture const *const t = &r->tex[id - 1];
		return t->w && t->h ? t : NULL;
	}
	return bust_gfx_texture(r, id);
}

bool bust_gfx_texture_keep(bust_renderer *const r, u32 const id)
{
	if (r && r->nib_chip && id && id <= r->tex_count) {
		/* its plane is in memory as the chip reads it, and a block is read from that as it lies; a plane of bytes the
		 * chip holds a copy of (tex_give_up) is here from now on */
		if ((r->tex_out[id - 1] & 4) && !r->tex[id - 1].nib && !r->tex[id - 1].direct) {
			if (!tex_fetch(r, id, false)) {
				return false;
			}
			r->tex_out[id - 1] |= 8;
		}
		return true;
	}
	if (!r || id == 0 || id > r->tex_count || !tex_fetch(r, id, false)) {
		return false;
	}
	r->tex_out[id - 1] = (u8)((r->tex_out[id - 1] & ~1) | 4);   /* as one fetched back twice: tex_give_up leaves it */
	return true;
}

/* Every plane in memory: before the back end that holds them goes, or packs its atlas again from them. */
static void tex_need_all(bust_renderer *const r)
{
	for (u32 i = 0; i < r->tex_count; i++) {
		if (r->tex_out[i] & 1) {
			tex_fetch(r, i + 1, false);
		}
	}
}

/* The planes a GPU back end has held two frames unread are given up (it can hand them back: not OpenGL ES 2.0). Under
 * the chip of four-bit planes: a plane becomes one of those where its indices fit, and a plane of bytes the driver holds
 * a copy of its own of (rows the chip cannot read where they lie: ff.h `texture_read`) goes, unless it was read back
 * once already (tex_out 8: a plane something reads stays). */
static void tex_give_up(bust_renderer *const r)
{
	if (r->tex_keep) {
		return;
	}
	for (u32 i = 0; r->nib_chip && i < r->tex_count; i++) {
		bust_texture *const t = &r->tex[i];
		if (!t->w || !t->index || r->frame_no - r->tex_used[i] < 2) {
			continue;
		}
		if (r->tex_out[i] < 4) {
			tex_pack(r, i + 1);
			if (t->nib) {
				bust_ff_texture(r->ff, i + 1, t);
			}
		} else if (!t->direct && t->scale <= 1 && !(r->tex_out[i] & (1 | 8)) && bust_ff_texture_read(r->ff, i + 1, NULL)) {
			bust_free(t->index);
			t->index = NULL;
			r->tex_out[i] |= 1;
		}
	}
#ifdef BUST_VULKAN
	if (!r->vk && !(r->gl && bust_gl_reads_textures(r->gl))) {
		return;
	}
#else
	if (!(r->gl && bust_gl_reads_textures(r->gl))) {
		return;
	}
#endif
	size_t freed = 0;
	for (u32 i = 0; i < r->tex_count; i++) {
		bust_texture *const t = &r->tex[i];
		if ((r->tex_out[i] & 1) || r->tex_out[i] >= 4 || !t->w || r->frame_no - r->tex_used[i] < 2 || !(t->direct ? t->rgba : t->index)) {
			continue;
		}
		freed += (size_t)t->w * t->h * (t->direct ? 4 : 1);
		bust_free(t->index);
		bust_free(t->rgba);
		t->index = NULL;
		t->rgba = NULL;
		r->tex_out[i] |= 1;
	}
	/* a load's worth of planes at once (the frames after a round's or a screen's load): their pages back to the system */
	r->tex_freed += freed;
	if (r->tex_freed >= (1u << 20)) {
		bust_heap_trim(); r->tex_freed = 0;
	}
}

/* A texture's scale under TEXTURE UPSCALING: the scene's indexed ones at the renderer's, the rest as they are. A scaled
 * texture's own plane stays in memory (as bust_gfx_texture_keep keeps one): the GPU's copy is not the texture's, so it
 * cannot be read back, and a block written into it is scaled again from it. Its scaled plane (bust_texture.scaled) is
 * held only a while, for the back end. */
static void tex_scaled_drop(bust_texture *const t)
{
	bust_free(t->scaled);
	t->scaled = NULL;
}

/* The scaled planes, under every method. ADAPTIVE's scaler compares a texel's colours in the palette rows it is drawn
 * with, which only the draws tell (row_use), and every scaler's work is too long for a frame: so a texture goes up as a
 * stand-in, its texels repeated, and the real plane is made off the drawing thread once its cells'
 * rows are known, then uploaded over it (up_frame). A round's load draws its first frame behind the loading page and waits
 * for the planes (bust_gfx_upscale_busy). */

bool bust_gpu_name_weak(char const *const name)
{
	static char const *const families[] = {
		"PowerVR Rogue", "PowerVR SGX", "Mali-4", "Mali-T", "Mali-G31", "Mali-G51", "Mali-G52", "Mali-G57", "VideoCore", "V3D",
		"llvmpipe", "SwiftShader", "softpipe",
	};
	if (!name) {
		return false;
	}
	for (size_t i = 0; i < BUST_ARRAY_LEN(families); i++) {
		if (strstr(name, families[i])) {
			return true;
		}
	}
	char const *const adreno = strstr(name, "Adreno");
	if (!adreno) {
		return false;
	}
	char const *const digits = adreno + strcspn(adreno, "0123456789");
	long const model = strtol(digits, NULL, 10);   /* "Adreno (TM) 506" */
	return (model >= 200 && model < 530) || (model >= 600 && model < 620);
}

bool bust_gfx_gpu_weak(bust_renderer *const r)
{
	if (!r || !r->gpu) {
		return false;
	}
	if (!r->weak) {
		char const *const e = getenv("BUST_WEAK_GPU");
		char const *name = "";
#ifdef BUST_VULKAN
		if (r->vk) {
			name = bust_vk_device_name(r->vk);
		}
#endif
		if (r->gl) {
			name = bust_gl_driver(r->gl);
		}
		/* one the lite pipeline draws too: its views are the textures' own texels */
		r->weak = 1 + (e && *e ? *e != '0' : bust_gpu_name_weak(name) || (r->gl && bust_gl_is_lite(r->gl)));
	}
	return r->weak == 2;
}

/* Whether the attached back end's shaders run TEXTURE UPSCALING's filters: not on a weak GPU. */
static bool up_filters(bust_renderer *const r)
{
	if (bust_gfx_gpu_weak(r)) {
		return false;
	}
#ifdef BUST_VULKAN
	if (r->vk) {
		return true;
	}
#endif
	return r->gl && bust_gl_filters(r->gl);
}

/* The stand-in: each texel s x s times, unblended where the plane is classed. */
static u8 *up_stand_in(bust_texture const *const t)
{
	int const s = t->scale, w = (int)t->w, h = (int)t->h;
	u8 *const p = bust_alloc((size_t)w * s * (size_t)h * s);
	if (!p) {
		return NULL;
	}
	u8 const blend = t->classed ? BUST_UPSCALE_BLEND_NONE << BUST_UPSCALE_BLEND_SHIFT : 0;
	for (int y = 0; y < h; y++) {
		u8 *const row = p + (size_t)y * s * (size_t)w * s;
		for (int x = 0; x < w; x++) {
			memset(row + (size_t)x * s, t->index[(size_t)y * w + x] | blend, (size_t)s);
		}
		for (int j = 1; j < s; j++) {
			memcpy(row + (size_t)j * (size_t)w * s, row, (size_t)w * s);
		}
	}
	return p;
}

static inline int tex_cells_w(bust_texture const *const t) { return ((int)t->w + 3) / 4; }
static inline int tex_cells_h(bust_texture const *const t) { return ((int)t->h + 3) / 4; }

/* Every cell of t marked as wanting its plane scaled, where any has been drawn. */
static void up_want(bust_renderer *const r, bust_texture *const t)
{
	size_t const cells = (size_t)tex_cells_w(t) * (size_t)tex_cells_h(t);
	bool drawn = false;
	for (size_t i = 0; t->row_cells && i < cells && !drawn; i++) {
		drawn = t->row_cells[i] != 0;
	}
	if (drawn) {
		t->dirty[0] = t->dirty[1] = 0;
		t->dirty[2] = (u16)tex_cells_w(t);
		t->dirty[3] = (u16)tex_cells_h(t);
		r->rows_new = true;
	}
}

/* The scaled plane made for the back end and held a while (gpu_draw.h bust_gpu_plane takes it): a round's load sends its
 * textures to the back end several times (the upload, the back end's attach, the atlas's repack), each scaled once.
 * None is scaled here, whatever the method: where none is held (the first upload; an attach or a repack after the held
 * planes were dropped) the stand-in goes up and the plane is wanted again off the thread. */
static void tex_plane(bust_renderer *const r, bust_texture *const t)
{
	if (!t->scaled && t->index) {
		t->scaled = up_stand_in(t);
		t->real = false;
		up_want(r, t);
	}
	r->scaled_held |= t->scaled != NULL;
	r->scaled_frame = r->frame_no;
}

/* The method t is scaled by: the setting's; under ADAPTIVE a dancer's sheet by CONTOUR, whose curved outlines suit its
 * flat patches (the maintainer's comparison of the methods on the dancers). */
static int tex_method_for(bust_renderer const *const r, bust_texture const *const t)
{
	if (t->scene == BUST_SCENE_TEXT) {
		return r->upscale_text_method;
	}
	return r->upscale_method == BUST_UPSCALE_ADAPTIVE && t->scene == BUST_SCENE_DANCER ? BUST_UPSCALE_CONTOUR : r->upscale_method;
}

/* The scale TEXTURE UPSCALING gives t (1: as it is): the setting's for the scene's indexed textures; under ADAPTIVE a
 * dancer's no more than upscale_dancers. None under OpenGL's lite pipeline (gfx_gl.h bust_gl_is_lite). */
static int tex_scale_for(bust_renderer const *const r, bust_texture const *const t)
{
	if (r->gl && bust_gl_is_lite(r->gl)) {   /* the lite pipeline resolves a texture's own texels: no plane is scaled for it */
		return 1;
	}
	if (t->scene == BUST_SCENE_TEXT) {   /* the lettering: its own scale, the output's */
		return t->direct || r->upscale_text <= 1 ? 1 : r->upscale_text;
	}
	if (!t->scene || t->direct || r->upscale <= 1) {
		return 1;
	}
	if (r->upscale_method == BUST_UPSCALE_ADAPTIVE && t->scene == BUST_SCENE_DANCER && r->upscale > r->upscale_dancers) {
		return r->upscale_dancers;
	}
	return r->upscale;
}

/* Whether t's plane holds its blends above its indices (bust_texture.classed): 4-bit art scaled by ADAPTIVE, under shaders
 * that read them. */
static bool tex_classed(bust_renderer *const r, bust_texture const *const t)
{
	if (t->scale <= 1 || t->method != BUST_UPSCALE_ADAPTIVE || !t->index || !up_filters(r)) {
		return false;
	}
	size_t const texels = (size_t)t->w * t->h;
	size_t i = 0;
	while (i < texels && t->index[i] <= BUST_UPSCALE_INDEX_MASK) {
		i++;
	}
	return i == texels;
}

static void tex_scale(bust_renderer *const r, u32 const id)
{
	bust_texture *const t = &r->tex[id - 1];
	t->scale = (u8)tex_scale_for(r, t);
	t->method = (u8)tex_method_for(r, t);
	t->serial = ++r->up_serial;
	t->pending = t->real = false;
	memset(t->dirty, 0, sizeof t->dirty);
	t->classed = tex_classed(r, t);
	tex_scaled_drop(t);
	if (t->dump && !t->row_cells) {   /* BUST_TEX_DUMP: the rows of an unscaled texture too */
		t->row_cells = bust_calloc((size_t)tex_cells_w(t) * (size_t)tex_cells_h(t), sizeof(u32));
		memset(r->use_memo, 0, sizeof r->use_memo);
	}
	if (t->scale > 1) {
		r->tex_out[id - 1] |= 4;
		if (!t->row_cells) {   /* kept from one scale or method to the next: they are the texture's */
			t->row_cells = bust_calloc((size_t)tex_cells_w(t) * (size_t)tex_cells_h(t), sizeof(u32));
			memset(r->use_memo, 0, sizeof r->use_memo);
		}
		if (r->gpu) {
			tex_plane(r, t);
		}
	}
}

/* Every scaled plane a back end is about to be sent (an attach, a repack) made first, so that it scales each texture once. */
static void tex_planes(bust_renderer *const r)
{
	for (u32 i = 0; i < r->tex_count; i++) {
		if (r->tex[i].w && r->tex[i].scale > 1 && !r->tex[i].direct) {
			tex_plane(r, &r->tex[i]);
		}
	}
	r->scaled_frame = r->frame_no;
}

/* A polygon or a face draws texels u0..u1, v0..v1 of texture `id` with palette row `row`: its cells take the row
 * (bust_texture.row_cells), and those that had not are to be scaled again by it. A box asked last time is known (the
 * memo: a frame's draws are the last one's). An end on a texel's edge is the texel before it. */
static void row_use(bust_renderer *const r, u32 const id, u32 const row, f32 const u0, f32 const v0, f32 const u1, f32 const v1)
{
	bust_texture *const t = &r->tex[id - 1];
	if (!t->row_cells || !t->w) {
		return;
	}
	int const cw = tex_cells_w(t), ch = tex_cells_h(t);
	int x0 = (int)floorf(u0) >> 2, y0 = (int)floorf(v0) >> 2;
	int x1 = ((int)ceilf(u1) - 1) >> 2, y1 = ((int)ceilf(v1) - 1) >> 2;
	x1 = x1 < x0 ? x0 : x1;
	y1 = y1 < y0 ? y0 : y1;
	if (x0 < 0 || x1 >= cw) {   /* texels past an edge wrap: every column */
		x0 = 0; x1 = cw - 1;
	}
	if (y0 < 0 || y1 >= ch) {
		y0 = 0; y1 = ch - 1;
	}
	u32 const bit = 1u << (row < 30 ? row : 30);
	u64 const key = (u64)id | (u64)(row < 30 ? row : 30) << 20 | (u64)x0 << 25 | (u64)y0 << 34 | (u64)x1 << 43 | (u64)y1 << 52;
	u64 *const memo = &r->use_memo[(key ^ key >> 23 ^ key >> 41) % (sizeof r->use_memo / sizeof r->use_memo[0])];
	if (*memo == key) {
		return;
	}
	*memo = key;
	bool changed = false;
	for (int y = y0; y <= y1; y++) {
		u32 *const cells = t->row_cells + (size_t)y * (size_t)cw;
		for (int x = x0; x <= x1; x++) {
			changed |= !(cells[x] & bit);
			cells[x] |= bit;
		}
	}
	if (!changed || t->scale <= 1) {
		return;
	}
	if (!t->dirty[2]) {
		t->dirty[0] = (u16)x0; t->dirty[1] = (u16)y0; t->dirty[2] = (u16)(x1 + 1); t->dirty[3] = (u16)(y1 + 1);
	} else {
		t->dirty[0] = (u16)(x0 < t->dirty[0] ? x0 : t->dirty[0]);
		t->dirty[1] = (u16)(y0 < t->dirty[1] ? y0 : t->dirty[1]);
		t->dirty[2] = (u16)(x1 + 1 > t->dirty[2] ? x1 + 1 : t->dirty[2]);
		t->dirty[3] = (u16)(y1 + 1 > t->dirty[3] ? y1 + 1 : t->dirty[3]);
	}
	r->rows_new = true;
}

/* The scaled planes held dropped a second (60 frames) after their last use, with no repack pending. A plane with live
 * cells is kept while the texture is: a block written into it uploads its texels out of that plane. */
static void tex_scaled(bust_renderer *const r)
{
	if (!r->scaled_held || (r->gpu && bust_gpu_atlas_repack_wanted(&r->gpu->atlas)) || r->frame_no - r->scaled_frame < 60) {
		return;
	}
	for (u32 i = 0; i < r->tex_count; i++) {
		bust_texture *const t = &r->tex[i];
		if (!(t->live && t->scale > 1)) {   /* a live one's stays: its writes copy out of it */
			tex_scaled_drop(t);
		}
	}
	r->scaled_held = false;
}

/* BUST_TEX_DUMP=DIR: each indexed texture of the scene written there as it is uploaded (NNN_cC_WxH_rR.btx: "BTX1", then
 * w, h, the palette rows and the BUST_SCENE_* class as u32, the index plane, the rows' RGB555 entries), and when it goes
 * the palette rows each of its cells was drawn with (NNN.rows: bust_texture.row_cells), for build/upscaledump and
 * tools/dev/upscale_sheet.py. */
static char const *tex_dump_dir(void)
{
	static char const *dir;
	static bool read;
	if (!read) {
		dir = getenv("BUST_TEX_DUMP");
		read = true;
	}
	return dir && *dir ? dir : NULL;
}

static void tex_dump(bust_texture *const t)
{
	static u32 count;
	char const *const dir = tex_dump_dir();
	if (!dir || !t->scene || t->direct || !t->index || !t->clut) {
		return;
	}
	t->dump = ++count;
	char path[512];
	snprintf(path, sizeof path, "%s/%03u_c%d_%ux%u_r%u.btx", dir, t->dump - 1, t->scene, t->w, t->h, t->clut_count);
	FILE *const f = fopen(path, "wb");
	if (!f) {
		return;
	}
	u8 head[20] = { 'B', 'T', 'X', '1' };
	wr32(head + 4, t->w); wr32(head + 8, t->h); wr32(head + 12, t->clut_count); wr32(head + 16, t->scene);
	fwrite(head, 1, sizeof head, f);
	fwrite(t->index, 1, (size_t)t->w * t->h, f);
	for (u32 i = 0; i < t->clut_count * 256u; i++) {
		u8 e[2];
		wr16(e, t->clut[i]);
		fwrite(e, 1, 2, f);
	}
	fclose(f);
}

static void tex_dump_rows(bust_texture const *const t)
{
	char const *const dir = tex_dump_dir();
	if (!dir || !t->dump || !t->row_cells) {
		return;
	}
	char path[512];
	snprintf(path, sizeof path, "%s/%03u.rows", dir, t->dump - 1);
	FILE *const f = fopen(path, "wb");
	if (!f) {
		return;
	}
	size_t const cells = (size_t)((t->w + 3) / 4) * ((t->h + 3) / 4);
	for (size_t i = 0; i < cells; i++) {
		u8 e[4];
		wr32(e, t->row_cells[i]);
		fwrite(e, 1, 4, f);
	}
	fclose(f);
}

u32 bust_gfx_upload_texture(bust_renderer *const r, bust_texture *const t)
{
	if (!r || !t || t->w == 0 || t->h == 0) {
		return 0;
	}
	tex_dump(t);
	u32 const slot = tex_alloc_slot(r);
	if (!slot) {
		bust_texture_free(t);
		return 0;
	}
	r->tex[slot - 1] = *t;
	r->tex[slot - 1].id = slot;
	memset(t, 0, sizeof(*t));   /* the renderer owns the buffers now */
	tex_scale(r, slot);
	tex_pack(r, slot);
	if (r->ff) {
		bust_ff_texture(r->ff, slot, &r->tex[slot - 1]);
	}
	if (r->gl) {
		bust_gl_texture(r->gl, slot, &r->tex[slot - 1]);
	}
	VK_CALL(bust_vk_texture(r->vk, slot, &r->tex[slot - 1]));
	return slot;
}

u32 bust_gfx_upload_tim(bust_renderer *const r, void const *const tim, size_t const tim_size)
{
	bust_texture t;
	if (!r || !bust_tim_decode(tim, tim_size, &t)) {
		return 0;
	}
	return bust_gfx_upload_texture(r, &t);
}

/* The palette expanded for the rasterizer: per entry LUT_DRAWN | (STP << 24) | the 8-bit RGB (expand5 each channel), 0 for
 * the transparent texel (black without STP): one load a texel instead of the entry and three expansions. */
#define LUT_DRAWN 0x80000000u
static void lut_drop(bust_renderer *const r, u32 const id) { bust_free(r->lut[id - 1]); r->lut[id - 1] = NULL; }

static void orig_free(bust_renderer *const r, u32 const id)
{
	bust_texture *const o = &r->orig[id - 1];
	bust_free(o->index);
	bust_free(o->nib);
	bust_free(o->clut);
	memset(o, 0, sizeof(*o));
}

/* Before a texture's first change since its upload (or its last revert): its index plane and palette kept. The plane
 * is kept as it is held: its bytes, or its four bits a texel. */
static void orig_keep(bust_renderer *const r, u32 const id)
{
	bust_texture *const t = &r->tex[id - 1], *const o = &r->orig[id - 1];
	size_t const n = (size_t)t->w * t->h, c = (size_t)t->clut_count * 256 * sizeof(u16), packed = bust_texture_nib_row(t->w) * t->h;
	if (o->w) {
		/* kept at a palette change while the plane was the GPU's (unchanged since: a change brings it back first): the
		 * plane joins it now */
		if (!o->index && !o->nib && t->index) {
			o->index = bust_alloc(n);
			if (o->index) {
				memcpy(o->index, t->index, n);
			}
		}
		if (!o->index && !o->nib && t->nib) {
			o->nib = bust_alloc(packed);
			if (o->nib) {
				memcpy(o->nib, t->nib, packed);
			}
		}
		return;
	}
	/* under the chip of four-bit planes a plane held as bytes for now (one read lately) is kept as it will be held */
	o->nib = t->nib ? bust_alloc(packed) : t->index && r->nib_chip ? nib_from(t->index, t->w, t->h) : NULL;
	o->index = t->index && !o->nib ? bust_alloc(n) : NULL;
	o->clut = t->clut ? bust_alloc(c ? c : 1) : NULL;
	if ((t->index && !o->index && !o->nib) || (t->nib && !o->nib) || (t->clut && !o->clut)) {
		orig_free(r, id); return;
	}
	if (o->index) {
		memcpy(o->index, t->index, n);
	}
	if (o->nib && t->nib) {
		memcpy(o->nib, t->nib, packed);
	}
	if (o->clut) {
		memcpy(o->clut, t->clut, c);
	}
	o->w = t->w;
	o->h = t->h;
}

/* Texture `id` is about to go to the back end whole: a scaled one without its plane held goes as its stand-in, the plane
 * wanted again (tex_plane). */
static void tex_whole(bust_renderer *const r, u32 const id)
{
	bust_texture *const t = &r->tex[id - 1];
	if (t->scale > 1 && !t->direct && r->gpu) {
		tex_plane(r, t);
	}
}

/* A texture whose palette alone changed, to the back end: the rows where it holds the texture as it is, else the whole
 * of it (its plane fetched back). */
static void tex_send_palette(bust_renderer *const r, u32 const id)
{
	bust_texture const *const t = &r->tex[id - 1];
	bool done = !gpu(r);
	if (r->gl) {
		done = bust_gl_texture_palette(r->gl, id, t);
	}
#ifdef BUST_VULKAN
	if (r->vk) {
		done = bust_vk_texture_palette(r->vk, id, t);
	}
#endif
	if (done || !tex_need(r, id)) {
		return;
	}
	tex_whole(r, id);
	if (r->gl) {
		bust_gl_texture(r->gl, id, t);
	}
	VK_CALL(bust_vk_texture(r->vk, id, t));
}

bool bust_gfx_texture_revert(bust_renderer *const r, u32 const id)
{
	if (!r || id == 0 || id > r->tex_count) {
		return false;
	}
	bust_texture *const t = &r->tex[id - 1], *const o = &r->orig[id - 1];
	if (!o->w) {
		return false;
	}
	bool const plane = o->index || o->nib;   /* else the palette alone changed: the plane, wherever it is, is the upload's */
	if (o->nib && t->nib) {
		memcpy(t->nib, o->nib, bust_texture_nib_row(t->w) * t->h);
	} else if (plane && !(o->nib || t->nib ? tex_fetch(r, id, false) : tex_need(r, id))) {
		return false;
	} else if (o->nib && t->index) {
		nib_to(o->nib, t->w, t->h, t->index);
	} else if (o->index && t->index) {
		memcpy(t->index, o->index, (size_t)t->w * t->h);
		tex_scaled_drop(t);
	}
	if (o->clut && t->clut) {
		memcpy(t->clut, o->clut, (size_t)t->clut_count * 256 * sizeof(u16));
	}
	orig_free(r, id);
	lut_drop(r, id);
	if (r->ff) {
		bust_ff_texture(r->ff, id, t);
	}
	if (!plane) {
		tex_send_palette(r, id); return true;
	}
	t->writes++;   /* a plane being scaled read the texels as they were */
	tex_whole(r, id);
	if (r->gl) {
		bust_gl_texture(r->gl, id, t);
	}
	VK_CALL(bust_vk_texture(r->vk, id, t));
	return true;
}

/* the GL back end's waiting rectangles: one texture's dropped (it goes up whole, or goes), all of them uploaded */
static void gl_rect_drop(bust_renderer *const r, u32 const id)
{
	for (int i = 0; i < r->gl_rect_n; i++) {
		if (r->gl_rects[i].id == id) {
			r->gl_rects[i] = r->gl_rects[--r->gl_rect_n]; return;
		}
	}
}

/* ── ADAPTIVE's planes scaled off the drawing thread ── */

static void upscale_resend(bust_renderer *r);
static void gl_rect_mark(bust_renderer *r, u32 id, int x, int y, int w, int h);
static void gl_rects_flush(bust_renderer *r);

/* A plane to scale: copies of what the scaler reads, so the texture can change meanwhile. */
typedef struct {
	u32 id, serial;      /* the texture, and its plane's identity when this was queued */
	u8 writes;           /* its count of block writes then */
	bust_texture snap;   /* its plane, palette and cells, copied */
	u16 cells[4];        /* the cells whose rows changed: what to upload of the plane */
	s16 at[4];           /* a part alone: its first texel and its size in texels, wrapping past the edges (up_part); size 0: the whole plane */
	u8 *out;             /* the whole plane or the part, scaled */
	u64 ns;              /* what the scaling took */
} up_work;

static void up_work_free(void *const work)
{
	up_work *const w = work;
	bust_free(w->snap.index);
	bust_free(w->snap.clut);
	bust_free(w->snap.row_cells);
	bust_free(w->out);
	bust_free(w);
}

/* The texels of the cells c[0], c[1] to c[2], c[3] and those in the scaler's reach of them, as a rectangle that may wrap
 * past the texture's edges (the scaler's texels wrap): at[0], at[1] its first texel, inside the texture, at[2], at[3] its
 * size. False where that is the whole texture, and under the methods that scale a plane whole for any rectangle of it. */
static bool up_part(bust_texture const *const t, u16 const c[4], s16 at[4])
{
	if (t->method == BUST_UPSCALE_SCALE || t->method == BUST_UPSCALE_MMPX) {
		return false;
	}
	int const tw = (int)t->w, th = (int)t->h, reach = bust_upscale_reach_of(t);
	int x0 = c[0] * 4 - reach, x1 = (c[2] * 4 < tw ? c[2] * 4 : tw) + reach;
	int y0 = c[1] * 4 - reach, y1 = (c[3] * 4 < th ? c[3] * 4 : th) + reach;
	if (x1 - x0 >= tw) {
		x0 = 0; x1 = tw;
	}
	if (y1 - y0 >= th) {
		y0 = 0; y1 = th;
	}
	at[0] = (s16)((x0 % tw + tw) % tw);
	at[1] = (s16)((y0 % th + th) % th);
	at[2] = (s16)(x1 - x0);
	at[3] = (s16)(y1 - y0);
	return x1 - x0 < tw || y1 - y0 < th;
}

/* The pieces of the wrapping rectangle `at` that lie in the texture, four at most: each its first texel and size
 * (pc[k][0..3]) and its place inside the rectangle (pc[k][4], pc[k][5]). Returns how many. */
static int up_pieces(bust_texture const *const t, s16 const at[4], int pc[4][6])
{
	int const tw = (int)t->w, th = (int)t->h;
	int const xs[2][3] = { { at[0], at[0] + at[2] < tw ? at[2] : tw - at[0], 0 }, { 0, at[0] + at[2] - tw, tw - at[0] } };
	int const ys[2][3] = { { at[1], at[1] + at[3] < th ? at[3] : th - at[1], 0 }, { 0, at[1] + at[3] - th, th - at[1] } };
	int n = 0;
	for (int j = 0; j < 2; j++) {
		for (int i = 0; i < 2; i++) {
			if (xs[i][1] <= 0 || ys[j][1] <= 0) {
				continue;
			}
			pc[n][0] = xs[i][0]; pc[n][1] = ys[j][0]; pc[n][2] = xs[i][1]; pc[n][3] = ys[j][1];
			pc[n][4] = xs[i][2]; pc[n][5] = ys[j][2];
			n++;
		}
	}
	return n;
}

/* A work's part scaled: each of its pieces by the scaler's rectangle, which reads the texels around from the copy. */
static u8 *up_part_scale(up_work const *const w)
{
	int const s = w->snap.scale;
	size_t const stride = (size_t)w->at[2] * (size_t)s;
	u8 *const out = bust_alloc(stride * (size_t)w->at[3] * (size_t)s);
	int pc[4][6];
	int const n = up_pieces(&w->snap, w->at, pc);
	for (int k = 0; out && k < n; k++) {
		if (!bust_upscale_rect(&w->snap, w->snap.method, s, pc[k][0], pc[k][1], pc[k][2], pc[k][3],
			out + (size_t)pc[k][5] * (size_t)s * stride + (size_t)pc[k][4] * (size_t)s, stride)) {
			bust_free(out);
			return NULL;
		}
	}
	return out;
}

static void up_work_run(void *const work)
{
	up_work *const w = work;
	struct timespec t0, t1;
	clock_gettime(CLOCK_MONOTONIC, &t0);   /* as gfx_vk.c reads it: timespec_get is not in every platform's C library */
	w->out = w->at[2] ? up_part_scale(w) : bust_upscale_plane(&w->snap, w->snap.method, w->snap.scale);
	clock_gettime(CLOCK_MONOTONIC, &t1);
	w->ns = (u64)((s64)(t1.tv_sec - t0.tv_sec) * 1000000000 + (t1.tv_nsec - t0.tv_nsec));
}

/* t's live cells in its held plane as they are now: a plane scaled off the thread has them as they were when it was
 * queued. */
static void up_live_fill(bust_texture *const t)
{
	int const cw = tex_cells_w(t), ch = tex_cells_h(t), s = t->scale;
	size_t const stride = (size_t)t->w * (size_t)s;
	for (int cy = 0; cy < ch; cy++) {
		for (int cx = 0; cx < cw; cx++) {
			if (!(t->row_cells[(size_t)cy * (size_t)cw + (size_t)cx] & BUST_TEX_CELL_LIVE)) {
				continue;
			}
			int const x = cx * 4, y = cy * 4, w = x + 4 > (int)t->w ? (int)t->w - x : 4, h = y + 4 > (int)t->h ? (int)t->h - y : 4;
			bust_upscale_live(t, s, x, y, w, h, t->scaled + (size_t)y * (size_t)s * stride + (size_t)x * (size_t)s, stride);
		}
	}
}

/* The cells c[0], c[1] to c[2], c[3] with the cells the scaler's reach takes in around them (two cells at most; the whole
 * width or height where that passes an edge: the texels wrap). */
static void up_cells_reach(bust_texture const *const t, u16 c[4])
{
	int const cw = tex_cells_w(t), ch = tex_cells_h(t);
	bool const wide = c[0] < 2 || c[2] + 2 > cw, tall = c[1] < 2 || c[3] + 2 > ch;
	c[0] = (u16)(wide ? 0 : c[0] - 2);
	c[2] = (u16)(wide ? cw : c[2] + 2);
	c[1] = (u16)(tall ? 0 : c[1] - 2);
	c[3] = (u16)(tall ? ch : c[3] + 2);
}

/* The plane takes the place of the one held, and its texels of the cells c0..c1 and of those in the scaler's reach of
 * them go up. */
static void up_install(bust_renderer *const r, u32 const id, u8 *const plane, u16 const dirty[4])
{
	bust_texture *const t = &r->tex[id - 1];
	bust_free(t->scaled);
	t->scaled = plane;
	t->real = true;
	r->up_planes++;
	r->scaled_held = true;
	r->scaled_frame = r->frame_no;
	if (t->live) {
		up_live_fill(t);
	}
	u16 cells[4];
	memcpy(cells, dirty, sizeof cells);
	up_cells_reach(t, cells);
	int const x = cells[0] * 4, y = cells[1] * 4;
	int const x1 = cells[2] * 4 < (int)t->w ? cells[2] * 4 : (int)t->w, y1 = cells[3] * 4 < (int)t->h ? cells[3] * 4 : (int)t->h;
	if (x1 <= x || y1 <= y) {
		return;
	}
	r->up_texels += (u64)(x1 - x) * (u64)(y1 - y) * (u64)(t->scale * t->scale);
	if (r->gl) {
		gl_rect_mark(r, id, x, y, x1 - x, y1 - y);
	}
	VK_CALL(bust_vk_texture_rect(r->vk, id, t, x, y, x1 - x, y1 - y));
}

/* A part scaled takes its place in the plane the back end holds: pasted into the plane where gfx.c holds it and sent from
 * it, else sent as it is (bust_texture.patch), so no whole plane is kept for a block. */
static void up_install_part(bust_renderer *const r, u32 const id, u8 const *const out, s16 const at[4])
{
	bust_texture *const t = &r->tex[id - 1];
	int const s = t->scale;
	int pc[4][6];
	int const n = up_pieces(t, at, pc);
	r->up_planes++;
	if (t->scaled) {
		size_t const stride = (size_t)t->w * (size_t)s, from = (size_t)at[2] * (size_t)s;
		for (int k = 0; k < n; k++) {
			for (int row = 0; row < pc[k][3] * s; row++) {
				memcpy(t->scaled + ((size_t)pc[k][1] * (size_t)s + (size_t)row) * stride + (size_t)pc[k][0] * (size_t)s,
					out + ((size_t)pc[k][5] * (size_t)s + (size_t)row) * from + (size_t)pc[k][4] * (size_t)s, (size_t)pc[k][2] * (size_t)s);
			}
		}
		if (t->live) {
			up_live_fill(t);
		}
	} else {
		if (r->gl) {
			gl_rects_flush(r);   /* the texture's waiting blocks are not this part's texels */
		}
		t->patch = out;
		memcpy(t->patch_at, at, sizeof t->patch_at);
	}
	for (int k = 0; k < n; k++) {
		r->up_texels += (u64)pc[k][2] * (u64)pc[k][3] * (u64)(s * s);
		if (r->gl) {
			gl_rect_mark(r, id, pc[k][0], pc[k][1], pc[k][2], pc[k][3]);
			if (t->patch) {
				gl_rects_flush(r);   /* a piece at a time: two joined would pass the part */
			}
		}
		VK_CALL(bust_vk_texture_rect(r->vk, id, t, pc[k][0], pc[k][1], pc[k][2], pc[k][3]));
	}
	t->patch = NULL;
}

/* The cells a..b joined into t's dirty ones. */
static void up_dirty_join(bust_texture *const t, u16 const c[4])
{
	if (!t->dirty[2]) {
		memcpy(t->dirty, c, sizeof t->dirty);
		return;
	}
	t->dirty[0] = c[0] < t->dirty[0] ? c[0] : t->dirty[0];
	t->dirty[1] = c[1] < t->dirty[1] ? c[1] : t->dirty[1];
	t->dirty[2] = c[2] > t->dirty[2] ? c[2] : t->dirty[2];
	t->dirty[3] = c[3] > t->dirty[3] ? c[3] : t->dirty[3];
}

/* t's plane scaled here and now for its dirty cells. */
static void up_now(bust_renderer *const r, u32 const id)
{
	bust_texture *const t = &r->tex[id - 1];
	u16 cells[4];
	memcpy(cells, t->dirty, sizeof cells);
	memset(t->dirty, 0, sizeof t->dirty);
	u8 *const plane = bust_upscale_plane(t, t->method, t->scale);
	if (plane) {
		up_install(r, id, plane, cells);
	}
}

/* t's plane queued for its dirty cells; false where it could not be (no thread, no memory). */
static bool up_queue(bust_renderer *const r, u32 const id)
{
	bust_texture *const t = &r->tex[id - 1];
	if (!r->jobs && !r->up_sync) {
		char const *const e = getenv("BUST_UPSCALE_SYNC");
		r->up_sync = e && *e && *e != '0';
		r->jobs = r->up_sync ? NULL : bust_jobs_create(0);
		r->up_sync |= !r->jobs;
	}
	if (!r->jobs) {
		return false;
	}
	size_t const texels = (size_t)t->w * t->h, entries = (size_t)t->clut_count * 256;
	size_t const cells = (size_t)tex_cells_w(t) * (size_t)tex_cells_h(t);
	up_work *const w = bust_calloc(1, sizeof *w);
	if (!w) {
		return false;
	}
	w->snap = *t;
	w->snap.scaled = NULL;
	w->snap.rgba = NULL;
	w->snap.patch = NULL;
	/* the back end holds the plane: the dirty cells and what they reach alone; a live texture's without its plane held,
	 * whose live cells' texels could not be put back, whole */
	if (!(t->real && (t->scaled || !t->live) && up_part(t, t->dirty, w->at))) {
		memset(w->at, 0, sizeof w->at);
	}
	w->snap.index = bust_alloc(texels);
	w->snap.clut = bust_alloc(entries * sizeof(u16));
	w->snap.row_cells = bust_alloc(cells * sizeof(u32));
	if (!w->snap.index || !w->snap.clut || !w->snap.row_cells) {
		up_work_free(w);
		return false;
	}
	memcpy(w->snap.index, t->index, texels);
	memcpy(w->snap.clut, t->clut, entries * sizeof(u16));
	memcpy(w->snap.row_cells, t->row_cells, cells * sizeof(u32));
	w->id = id;
	w->serial = t->serial;
	w->writes = t->writes;
	memcpy(w->cells, t->dirty, sizeof w->cells);
	if (!bust_jobs_add(r->jobs, up_work_run, w)) {
		up_work_free(w);
		return false;
	}
	memset(t->dirty, 0, sizeof t->dirty);
	t->pending = true;
	r->up_jobs++;
	return true;
}

/* A finished work: its plane installed, unless the texture is another now (dropped) or was written into meanwhile (stale:
 * its cells wanted again, the written block showing its own texels until a plane comes that has them). */
static void up_done(bust_renderer *const r, up_work *const w)
{
	r->up_jobs--;
	r->up_ns += w->ns;
	bust_texture *const t = w->id <= r->tex_count ? &r->tex[w->id - 1] : NULL;
	if (t && t->w && t->serial == w->serial) {
		t->pending = false;
		if (w->out && t->writes == w->writes && w->at[2] && t->real && (t->scaled || !t->live)) {   /* not over a stand-in sent since */
			up_install_part(r, w->id, w->out, w->at);
		} else if (w->out && t->writes == w->writes && !w->at[2]) {
			up_install(r, w->id, w->out, w->cells);
			w->out = NULL;
		} else {
			r->up_stale++;
			up_dirty_join(t, w->cells);
			r->rows_new = true;
		}
	}
	up_work_free(w);
}

/* A frame's end: the finished planes taken in, and the textures whose cells took new rows this frame queued. */
static void up_frame(bust_renderer *const r)
{
	if (r->jobs) {
		for (up_work *w = bust_jobs_take(r->jobs); w; w = bust_jobs_take(r->jobs)) {
			up_done(r, w);
		}
	}
	if (!r->rows_new || !r->gpu) {
		return;
	}
	r->rows_new = false;
	for (u32 id = 1; id <= r->tex_count; id++) {
		bust_texture *const t = &r->tex[id - 1];
		if (!t->w || t->scale <= 1 || !t->dirty[2] || !t->index) {
			continue;
		}
		if (t->pending) {
			r->rows_new = true;   /* after the work it has out */
		} else if (!up_queue(r, id)) {
			up_now(r, id);
		}
	}
}

bool bust_gfx_upscale_busy(bust_renderer const *const r) { return r && r->gpu && (r->up_jobs > 0 || r->rows_new); }

void bust_gfx_upscale_counts(bust_renderer const *const r, int *const planes, int *const stale)
{
	*planes = r ? r->up_planes : 0;
	*stale = r ? r->up_stale : 0;
}

void bust_gfx_upscale_cost(bust_renderer const *const r, u64 *const ns, u64 *const texels)
{
	*ns = r ? r->up_ns : 0;
	*texels = r ? r->up_texels : 0;
}

void bust_gfx_upscale_finish(bust_renderer *const r)
{
	while (r && r->gpu && bust_gfx_upscale_busy(r)) {
		if (r->jobs) {
			bust_jobs_wait(r->jobs);
		}
		up_frame(r);
	}
}

void bust_gfx_set_upscale_dancers(bust_renderer *const r, int most)
{
	most = most < 1 ? 1 : most > 4 ? 4 : most;
	if (!r || r->upscale_dancers == most) {
		return;
	}
	r->upscale_dancers = most;
	if (r->upscale > 1 && r->upscale_method == BUST_UPSCALE_ADAPTIVE) {
		upscale_resend(r);
	}
}

void bust_gfx_set_upscale_detail(bust_renderer *const r, bool const whole)
{
	int const blend = whole ? BUST_UPSCALE_BLEND_NONE : BUST_UPSCALE_BLEND_ALL;
	if (!r || bust_upscale_detail_blend == blend) {
		return;
	}
	bust_upscale_detail_blend = blend;
	if (r->upscale > 1 && r->upscale_method == BUST_UPSCALE_ADAPTIVE) {
		upscale_resend(r);
	}
}

static void gl_rects_flush(bust_renderer *const r)
{
	for (int i = 0; i < r->gl_rect_n; i++) {
		u32 const id = r->gl_rects[i].id;
		if (r->gl && id >= 1 && id <= r->tex_count) {
			bust_gl_texture_rect_upload(r->gl, id, &r->tex[id - 1], r->gl_rects[i].x0, r->gl_rects[i].y0, r->gl_rects[i].x1 - r->gl_rects[i].x0,
				r->gl_rects[i].y1 - r->gl_rects[i].y0);
		}
	}
	r->gl_rect_n = 0;
}

/* a block of texture `id` changed under the GL back end: its texel kinds now, its upload merged into the frame's */
static void gl_rect_mark(bust_renderer *const r, u32 const id, int x, int y, int const w, int const h)
{
	if (!bust_gl_texture_rect_texels(r->gl, id, &r->tex[id - 1], x, y, w, h)) {
		gl_rect_drop(r, id); return;
	}
	for (int i = 0; i < r->gl_rect_n; i++) {
		if (r->gl_rects[i].id == id) {
			if (x < r->gl_rects[i].x0) {
				r->gl_rects[i].x0 = x;
			}
			if (y < r->gl_rects[i].y0) {
				r->gl_rects[i].y0 = y;
			}
			if (x + w > r->gl_rects[i].x1) {
				r->gl_rects[i].x1 = x + w;
			}
			if (y + h > r->gl_rects[i].y1) {
				r->gl_rects[i].y1 = y + h;
			}
			return;
		}
	}
	if (r->gl_rect_n == (int)(sizeof r->gl_rects / sizeof r->gl_rects[0])) {
		gl_rects_flush(r);
	}
	r->gl_rects[r->gl_rect_n].id = id;
	r->gl_rects[r->gl_rect_n].x0 = x; r->gl_rects[r->gl_rect_n].y0 = y;
	r->gl_rects[r->gl_rect_n].x1 = x + w; r->gl_rects[r->gl_rect_n].y1 = y + h;
	r->gl_rect_n++;
}

void bust_gfx_free_texture(bust_renderer *const r, u32 const id)
{
	if (!r || id == 0 || id > r->tex_count) {
		return;
	}
	bust_texture *const t = &r->tex[id - 1];
	orig_free(r, id);
	lut_drop(r, id);
	if (r->ff) {
		bust_ff_texture(r->ff, id, NULL);
	}
	if (r->gl) {
		bust_gl_texture(r->gl, id, NULL);
	}
	VK_CALL(bust_vk_texture(r->vk, id, NULL));
	bust_free(t->index);
	bust_free(t->nib);
	bust_free(t->rgba);
	bust_free(t->clut);
	bust_free(t->scaled);
	tex_dump_rows(t);
	bust_free(t->row_cells);
	memset(t, 0, sizeof(*t));
	r->tex_out[id - 1] = 0;
	r->tex_used[id - 1] = r->frame_no;   /* when it went: tex_reuse_slot */
	t->id = id;   /* the slot stays the id's until it is taken again, so live handles never shift */
}

bust_texture const *bust_gfx_texture_palette(bust_renderer const *const r, u32 const id)
{
	if (!r || id == 0 || id > r->tex_count || r->tex[id - 1].w == 0 || r->tex[id - 1].h == 0) {
		return NULL;
	}
	return &r->tex[id - 1];   /* its palette stays in memory: tex_give_up frees the planes alone */
}

bust_texture const *bust_gfx_texture(bust_renderer *const r, u32 const id)
{
	if (!r || id == 0 || id > r->tex_count) {
		return NULL;
	}
	bust_texture const *const t = &r->tex[id - 1];
	if (t->w == 0 || t->h == 0) {
		return NULL;
	}
	if (!tex_need(r, id)) {
		return NULL;   /* the caller reads its pixels */
	}
	return t;
}

/* A block was written into the texels x, y, w, h of texture `id`; the rectangle becomes the one to upload. No write scales
 * anything on this thread (a block of CONTOUR's at a sheet's edge took 4 to 12 ms, a stage's animated strip under SCALE or
 * MMPX 15 to 45 ms of every frame).
 * A dancer's sheet (a face or a hand swapped in): the block goes up as its texels repeated, and the plane is scaled again
 * off the thread from the sheet as it is now.
 * Any other texture (a stage's animation): the block's cells turn live (bust_texture.row_cells) and stay as they are, a
 * write costing its own texels, repeated. ADAPTIVE's scaler lets a live texel decide nothing around it; the first write
 * into a cell has the texels around it scaled again off the thread. */
static void tex_written(bust_renderer *const r, u32 const id, int *const x, int *const y, int *const w, int *const h)
{
	bust_texture *const t = &r->tex[id - 1];
	int const cw = tex_cells_w(t);
	int const cx0 = *x >> 2, cy0 = *y >> 2, cx1 = (*x + *w + 3) >> 2, cy1 = (*y + *h + 3) >> 2;
	if (t->scale <= 1 || !t->row_cells) {
		t->writes++;
		return;
	}
	if (t->scene == BUST_SCENE_DANCER) {
		t->writes++;
		u16 const cells[4] = { (u16)cx0, (u16)cy0, (u16)cx1, (u16)cy1 };
		up_dirty_join(t, cells);
		r->rows_new = true;
		if (t->scaled) {
			size_t const stride = (size_t)t->w * t->scale;
			bust_upscale_live(t, t->scale, *x, *y, *w, *h, t->scaled + (size_t)*y * t->scale * stride + (size_t)*x * t->scale, stride);
		}
		return;
	}
	bool fresh = false;
	for (int cy = cy0; cy < cy1; cy++) {
		u32 *const cells = t->row_cells + (size_t)cy * (size_t)cw;
		for (int cx = cx0; cx < cx1; cx++) {
			fresh |= !(cells[cx] & BUST_TEX_CELL_LIVE);
			cells[cx] |= BUST_TEX_CELL_LIVE;
		}
	}
	t->live = true;
	if (fresh) {
		t->writes++;   /* a plane being scaled read the cells as they were */
		u16 const cells[4] = { (u16)cx0, (u16)cy0, (u16)cx1, (u16)cy1 };
		up_dirty_join(t, cells);
		r->rows_new = true;
	}
	*x = cx0 * 4;
	*y = cy0 * 4;
	*w = (cx1 * 4 < (int)t->w ? cx1 * 4 : (int)t->w) - *x;
	*h = (cy1 * 4 < (int)t->h ? cy1 * 4 : (int)t->h) - *y;
	if (t->scaled) {
		size_t const stride = (size_t)t->w * t->scale;
		bust_upscale_live(t, t->scale, *x, *y, *w, *h, t->scaled + (size_t)*y * t->scale * stride + (size_t)*x * t->scale, stride);
	}
}

bool bust_gfx_texture_read_block(bust_renderer *const r, u32 const id, int const x, int const y, int const w, int const h, u8 *const out)
{
	if (!r || id == 0 || id > r->tex_count || !out) {
		return false;
	}
	bust_texture const *const t = &r->tex[id - 1];
	if (t->w == 0 || t->direct || w <= 0 || h <= 0 || x < 0 || y < 0 || x + w > (int)t->w || y + h > (int)t->h) {
		return false;
	}
	if (!t->nib && (!tex_need(r, id) || !t->index)) {
		return false;
	}
	for (int i = 0; i < h; i++) {
		if (t->nib) {
			nib_get(t->nib + (size_t)(y + i) * bust_texture_nib_row(t->w), x, w, out + (size_t)i * w);
		} else {
			memcpy(out + (size_t)i * w, t->index + (size_t)(y + i) * t->w + x, (size_t)w);
		}
	}
	return true;
}

enum { NIB_BLOCK_W = 1024 };   /* the widest block copied inside a four-bit plane as it lies */

bool bust_gfx_texture_copy_block(bust_renderer *const r, u32 const id, int const sx, int const sy, int const dx, int const dy, int const w, int const h)
{
	if (!r || id == 0 || id > r->tex_count) {
		return false;
	}
	bust_texture *const t = &r->tex[id - 1];
	u8 texels[NIB_BLOCK_W];
	bool const packed = t->nib && w <= NIB_BLOCK_W;   /* written as it is held: no bytes are made for it */
	if (t->w == 0 || t->direct || w <= 0 || h <= 0 || (!packed && (!tex_need(r, id) || !t->index))) {
		return false;
	}
	if (sx < 0 || sy < 0 || dx < 0 || dy < 0 || sx + w > (int)t->w || dx + w > (int)t->w
		|| sy + h > (int)t->h || dy + h > (int)t->h) {
		return false;
	}
	orig_keep(r, id);
	/* the rects may overlap: copy through a row buffer, top to bottom or bottom to top as memmove would */
	if (packed) {
		size_t const row = bust_texture_nib_row(t->w);
		for (int i = 0; i < h; i++) {
			int const y = dy <= sy ? i : h - 1 - i;
			nib_get(t->nib + (size_t)(sy + y) * row, sx, w, texels);
			nib_put(t->nib + (size_t)(dy + y) * row, dx, w, texels);
		}
	} else if (dy <= sy) {
		for (int y = 0; y < h; y++) {
			memmove(t->index + (size_t)(dy + y) * t->w + dx, t->index + (size_t)(sy + y) * t->w + sx, (size_t)w);
		}
	} else {
		for (int y = h - 1; y >= 0; y--) {
			memmove(t->index + (size_t)(dy + y) * t->w + dx, t->index + (size_t)(sy + y) * t->w + sx, (size_t)w);
		}
	}
	int ux = dx, uy = dy, uw = w, uh = h;
	tex_written(r, id, &ux, &uy, &uw, &uh);
	if (r->ff) {
		bust_ff_texels(r->ff, id, t, ux, uy, uw, uh);
	}
	if (r->gl) {
		gl_rect_mark(r, id, ux, uy, uw, uh);
	}
	VK_CALL(bust_vk_texture_rect(r->vk, id, t, ux, uy, uw, uh));
	return true;
}

bool bust_gfx_texture_write_block(bust_renderer *const r, u32 const id, int const dx, int const dy, u8 const *const src, int const stride, int const w, int const h)
{
	if (!r || id == 0 || id > r->tex_count || !src) {
		return false;
	}
	bust_texture *const t = &r->tex[id - 1];
	bool packed = t->nib != NULL;   /* written as it is held, when the block's indices fit */
	for (int y = 0; packed && y < h; y++) {
		for (int x = 0; x < w; x++) {
			packed &= src[(size_t)y * stride + x] <= 0xf;
		}
	}
	if (t->w == 0 || t->direct || w <= 0 || h <= 0 || (!packed && (!tex_need(r, id) || !t->index))) {
		return false;
	}
	if (dx < 0 || dy < 0 || dx + w > (int)t->w || dy + h > (int)t->h) {
		return false;
	}
	orig_keep(r, id);
	for (int y = 0; y < h; y++) {
		if (packed) {
			nib_put(t->nib + (size_t)(dy + y) * bust_texture_nib_row(t->w), dx, w, src + (size_t)y * stride);
		} else {
			memcpy(t->index + (size_t)(dy + y) * t->w + dx, src + (size_t)y * stride, (size_t)w);
		}
	}
	int ux = dx, uy = dy, uw = w, uh = h;
	tex_written(r, id, &ux, &uy, &uw, &uh);
	if (r->ff) {
		bust_ff_texels(r->ff, id, t, ux, uy, uw, uh);
	}
	if (r->gl) {
		gl_rect_mark(r, id, ux, uy, uw, uh);
	}
	VK_CALL(bust_vk_texture_rect(r->vk, id, t, ux, uy, uw, uh));
	return true;
}

bool bust_gfx_texture_clut_row(bust_renderer const *const r, u32 const id, u32 const row, u16 *const rgb555, u32 count)
{
	if (!r || id == 0 || id > r->tex_count || !rgb555) {
		return false;
	}
	bust_texture const *const t = &r->tex[id - 1];
	u16 const *const clut = t->clut;
	if (t->w == 0 || t->direct || !clut || row >= t->clut_count) {
		return false;
	}
	if (count > 256) {
		count = 256;
	}
	for (u32 i = 0; i < count; i++) {
		rgb555[i] = clut[(size_t)row * 256 + i];
	}
	return true;
}

bool bust_gfx_texture_set_clut_row(bust_renderer *const r, u32 const id, u32 row, u16 const *const rgb555, u32 count)
{
	if (!r || id == 0 || id > r->tex_count || !rgb555) {
		return false;
	}
	bust_texture *const t = &r->tex[id - 1];
	if (t->w == 0 || !t->clut || t->direct || row >= t->clut_count) {
		return false;
	}
	if (count > 256) {
		count = 256;
	}
	orig_keep(r, id);
	lut_drop(r, id);
	for (u32 i = 0; i < count; i++) {
		t->clut[(size_t)row * 256 + i] = rgb555[i];
	}
	if (r->ff) {
		bust_ff_palette(r->ff, id, t, row);
	}
	tex_send_palette(r, id);
	return true;
}

/* ── renderer lifecycle ────────────────────────────────────────────────────── */

static void view_scale_update(bust_renderer *const r)
{
	r->viewed = r->view_w || r->view_h || r->view_y0;
	r->vsx = r->viewed && r->view_w ? (f32)r->width / (f32)r->view_w : 1.0f;
	r->vsy = r->viewed && r->view_h ? (f32)r->height / (f32)r->view_h : 1.0f;
}

bust_renderer *bust_gfx_create(int width, int height)
{
	bust_renderer *const r = bust_calloc(1, sizeof(bust_renderer));
	if (!r) {
		return NULL;
	}
	r->depth_mode = BUST_DEPTH_SORT;
	r->upscale_dancers = BUST_UPSCALE_DANCERS;
	{ char const *const e = getenv("BUST_TEX_KEEP"); r->tex_keep = e && *e && *e != '0'; }
	ps1_tab_init();
	if (width < 1) {
		width = 1;
	}
	if (height < 1) {
		height = 1;
	}
	r->width = width;
	r->height = height;
	/* zeroed by the allocator: a GPU back end writes it only for a read-back, and pages never written take no memory */
	r->fb = bust_calloc((size_t)width * height, sizeof(u32));
	if (!r->fb) {
		bust_free(r);
		return NULL;
	}
	view_scale_update(r);
	return r;
}

/* The rasteriser's picture, which a frame drawn by a chip does not hold (bust_gfx_begin): made, zeroed, where it is
 * missing. False: no memory. */
static bool picture_have(bust_renderer *const r)
{
	if (!r->fb) {
		r->fb = bust_calloc((size_t)r->width * r->height, sizeof(u32));
	}
	return r->fb != NULL;
}

void bust_gfx_resize(bust_renderer *const r, int width, int height)
{
	if (!r) {
		return;
	}
	if (width < 1) {
		width = 1;
	}
	if (height < 1) {
		height = 1;
	}
	if (width == r->width && height == r->height) {
		return;
	}
	r->width = width;
	r->height = height;
	r->view_w = r->view_h = 0;
	view_scale_update(r);
	u32 *const fb = r->fb ? bust_calloc((size_t)width * height, sizeof(u32)) : NULL;   /* zeroed, its pages untouched (bust_gfx_create) */
	if (r->fb && !fb) {
		return;   /* keep the old buffer rather than losing the frame */
	}
	bust_free(r->fb);
	r->fb = fb;   /* none where none was held (a chip's frames): picture_have makes it */
	bust_free(r->zbuf);
	r->zbuf = NULL;
	if (r->gl) {
		bust_gl_resize(r->gl, width, height);
	}
	VK_CALL(bust_vk_resize(r->vk, width, height));
}

/* A depth mode as the GPU back ends number it (bust_gpu_frame depth_buffer). */
static int back_depth(bust_depth_mode mode)
{
	return mode == BUST_DEPTH_BUFFER ? 1 : mode == BUST_DEPTH_DANCERS ? 2 : mode == BUST_DEPTH_SCENE ? 3 : 0;
}

void bust_gfx_set_depth_mode(bust_renderer *const r, bust_depth_mode mode)
{
	if (!r) {
		return;
	}
	if (mode == BUST_DEPTH_SCENE && !gpu(r)) {
		mode = BUST_DEPTH_DANCERS;   /* the rasteriser's depth is a unit a 12 of distance */
	}
	if (r->ff) {
		mode = BUST_DEPTH_SORT;   /* the fixed-function pipeline paints in the sort's order */
	}
	if (r->depth_mode == mode) {
		return;
	}
	r->depth_mode = mode;
	bust_free(r->zbuf);
	r->zbuf = NULL;
	if (gpu(r)) {
		r->gpu->f.depth_buffer = back_depth(mode);
	}
}

bust_depth_mode bust_gfx_depth_mode(bust_renderer const *const r)
{
	return r ? r->depth_mode : BUST_DEPTH_SORT;
}

void bust_gfx_set_ps1_colour(bust_renderer *const r, bool const on)
{
	if (!r) {
		return;
	}
	r->ps1_colour = on;
	if (r->gl) {
		bust_gl_set_ps1_colour(r->gl, on);
	}
	VK_CALL(bust_vk_set_ps1_colour(r->vk, on));
}

void bust_gfx_set_frame16(bust_renderer *const r, bool const on)
{
	if (!r) {
		return;
	}
	r->frame16 = on;
	VK_CALL(bust_vk_set_frame16(r->vk, on));
}

void bust_gfx_set_dither(bust_renderer *const r, bool const on)
{
	if (!r) {
		return;
	}
	r->no_dither = !on;
	if (r->gl) {
		bust_gl_set_dither(r->gl, on);
	}
	VK_CALL(bust_vk_set_dither(r->vk, on));
}

/* The back end told of the filter the method's planes are drawn with (none unscaled), before their upload. */
static void upscale_filter(bust_renderer *const r)
{
	/* the scene's filter; ADAPTIVE's shaders run CONTOUR's as well (gpu_draw.h bust_gpu_filtered), the lettering's. With the
	 * scene unscaled, or drawn unfiltered on a weak GPU, the lettering's alone */
	bool const weak = bust_gfx_gpu_weak(r);
	int const filter = r->upscale > 1 && !weak ? bust_upscale_filter(r->upscale_method)
		: r->upscale_text > 1 ? bust_upscale_filter(r->upscale_text_method) : BUST_UPSCALE_FILTER_NONE;
	if (r->gl) {
		bust_gl_set_filter(r->gl, filter, weak);
	}
	VK_CALL(bust_vk_set_filter(r->vk, filter, weak));
}

/* A texture sent again at its scale and by its method as they are now: it finds a new place (the old one's room goes
 * back at the next repack, which the frame's end makes when one finds none). */
static void tex_resend(bust_renderer *const r, u32 const id)
{
	bust_texture *const t = &r->tex[id - 1];
	tex_scale(r, id);
	if (r->gl) {
		gl_rect_drop(r, id);
		bust_gl_texture(r->gl, id, t);
	}
	VK_CALL(bust_vk_texture(r->vk, id, t));
}

/* The scene's textures (`text` false) or the lettering's sent again at a new scale or by a new method. */
static void upscale_resend_of(bust_renderer *const r, bool const text)
{
	upscale_filter(r);
	for (u32 id = 1; id <= r->tex_count; id++) {
		bust_texture *const t = &r->tex[id - 1];
		if (!t->w || !t->scene || (t->scene == BUST_SCENE_TEXT) != text || t->direct || !tex_need(r, id)) {
			continue;
		}
		tex_resend(r, id);
	}
}

static void upscale_resend(bust_renderer *const r) { upscale_resend_of(r, false); }

void bust_gfx_set_upscale(bust_renderer *const r, int scale)
{
	if (!r) {
		return;
	}
	scale = scale < 2 ? 1 : scale > BUST_UPSCALE_MAX ? BUST_UPSCALE_MAX : scale;
	if (scale == (r->upscale > 1 ? r->upscale : 1)) {
		return;
	}
	r->upscale = scale;
	upscale_resend(r);
}

void bust_gfx_set_upscale_text(bust_renderer *const r, int scale, int const method)
{
	if (!r) {
		return;
	}
	scale = scale < 2 ? 1 : scale > BUST_UPSCALE_MAX ? BUST_UPSCALE_MAX : scale;
	if (scale == (r->upscale_text > 1 ? r->upscale_text : 1) && (method == r->upscale_text_method || scale == 1)) {
		return;
	}
	r->upscale_text = scale;
	r->upscale_text_method = method;
	upscale_resend_of(r, true);
}

void bust_gfx_lettering(bust_renderer *const r, u32 const id)
{
	if (!r || !id || id > r->tex_count) {
		return;
	}
	bust_texture *const t = &r->tex[id - 1];
	if (!t->w || t->direct || t->scene) {
		return;
	}
	t->scene = BUST_SCENE_TEXT;
	tex_dump(t);
	if (r->upscale_text > 1 && tex_need(r, id)) {
		upscale_filter(r);
		tex_resend(r, id);
	}
}

void bust_gfx_set_upscale_method(bust_renderer *const r, int method)
{
	if (!r) {
		return;
	}
	method = method < 0 || method >= BUST_UPSCALE_METHODS ? BUST_UPSCALE_ADAPTIVE : method;
	if (method == r->upscale_method) {
		return;
	}
	r->upscale_method = method;
	if (r->upscale > 1) {
		upscale_resend(r);
	}
}

int bust_gfx_upscale_method(bust_renderer const *const r) { return r ? r->upscale_method : BUST_UPSCALE_ADAPTIVE; }

int bust_gfx_upscale(bust_renderer const *const r) { return r && r->upscale > 1 ? r->upscale : 1; }

int bust_gfx_upscale_cap(bust_renderer const *const r)
{
	if (!r || !r->gpu) {
		return BUST_UPSCALE_MAX;
	}
	return r->gpu->atlas.max_h >= 8192 ? BUST_UPSCALE_MAX : 2;
}

bool bust_gfx_ps1_colour(bust_renderer const *const r) { return r && r->ps1_colour; }

bool bust_gfx_frame16(bust_renderer const *const r)
{
#ifdef BUST_VULKAN
	return r && r->vk && bust_vk_frame16(r->vk);
#else
	(void)r;
	return false;
#endif
}

void bust_gfx_destroy(bust_renderer *r)
{
	if (!r) {
		return;
	}
	bust_jobs_destroy(r->jobs, up_work_free);
	for (u32 i = 0; i < r->tex_count; i++) {
		tex_dump_rows(&r->tex[i]);
		bust_free(r->tex[i].row_cells);
		bust_free(r->tex[i].index);
		bust_free(r->tex[i].nib);
		bust_free(r->tex[i].rgba);
		bust_free(r->tex[i].clut);
		bust_free(r->tex[i].scaled);
		bust_free(r->orig[i].index);
		bust_free(r->orig[i].nib);
		bust_free(r->orig[i].clut);
		bust_free(r->lut[i]);
	}
	bust_free(r->tex);
	bust_free(r->orig);
	bust_free(r->lut);
	bust_free(r->tex_out);
	bust_free(r->tex_used);
	bust_free(r->ents);
	bust_free(r->ents_sorted);
	bust_free(r->sort_keys);
	bust_free(r->key_bits);
	bust_free(r->item_ref);
	VK_CALL(bust_vk_mesh_records(r->vk, NULL, 0, 0, 0));
	if (r->mp) {
		for (int i = 0; i < r->mp->meshes; i++) {
			bust_mchip_destroy(r->ff, r->mp->m[i].chip);
			bust_msoft_destroy(r->mp->m[i].soft);
		}
		bust_free(r->mp->v); bust_free(r->mp->f); bust_free(r->mp->kept_at); bust_free(r->mp->kept_shaded); bust_free(r->mp->ff_key);
		bust_free(r->mp->hand_face); bust_free(r->mp->hand_depth); bust_free(r->mp);
	}
	if (r->ff_reference) {
		bust_ff_destroy(r->ff);
	}
	if (r->ff_held) {
		bust_free(r->ff_held->v);
		bust_free(r->ff_held);
	}
	bust_free(r->zbuf);
	bust_free(r->mask);
	bust_free(r->fb);
	bust_free(r->frame.rgba);
	bust_free(r->flat_polys);
	bust_free(r->flat_rects);
	bust_free(r->flat_fb);
	bust_free(r->flat_mask);
	bust_pool_destroy(r->pool);
	bust_free(r);
}

static void flat_bake(bust_renderer *r);
static void flat_bake_box(bust_renderer *r);
static void flat_flush(bust_renderer *r);
static void flat_rect_draw(bust_renderer *r, struct flat_rect const *fr);
static void flat_keep(bust_renderer *r, bust_poly const *p);

void bust_gfx_begin(bust_renderer *r, u32 const clear_color)
{
	if (!r) {
		return;
	}
	memset(r->meas, 0, sizeof r->meas);
	memset(r->meas_whole, 0, sizeof r->meas_whole);
	r->mesh_skipped = 0;
	r->clip_y0 = r->clip_y1 = 0;
	r->clip_x0 = r->clip_x1 = 0;
	r->group = BUST_GROUP_NONE;
	r->ent_count = 0;   /* a frame that was never ended is discarded */
	r->item_count = 0;
	r->measure_only = false;
	r->frame_serial++;
	if (r->mp) {
		r->mp->used = r->mp->floats = false;
	}
	r->scene_on = false;
	/* the frame that just ended is shown by this one's polygons (BUST_GFX_FRAME_TEXTURE): with its layer, where the polygons
	 * of the last two frames sampled it (a tile-based GPU loads and stores only that part of the frame) */
	if (r->frame_used) {
		flat_bake_box(r);
	}
	memcpy(r->frame_box_last, r->frame_box, sizeof r->frame_box);
	r->frame_box[0] = r->frame_box[1] = r->frame_box[2] = r->frame_box[3] = 0;
	r->flat_on = r->twod_on = r->flat_frame = r->flat_baked = r->ended = false;
	r->flat_count = r->flat_rect_count = r->flat_pre = 0;
	if (r->gl) {
		r->frame_used = false;
		bust_gl_begin(r->gl, clear_color);
		return;
	}
#ifdef BUST_VULKAN
	if (r->vk) {
		r->frame_used = false;
		bust_vk_begin(r->vk, clear_color);
		return;
	}
#endif
	if (r->ff) {
		bust_ff_begin(r->ff, &(bust_ff_frame){ .w = r->width, .h = r->height, .clear = clear_color, .console = r->ps1_colour,
			.dither = r->ps1_colour && !r->no_dither });
		if (!r->ff_reference) {   /* the chip's own frame: none is kept here, and a read-back's picture went with its frame */
			r->frame_used = false;
			bust_free(r->fb);
			r->fb = NULL;
			return;
		}
	}
	if (!picture_have(r)) {
		return;
	}
	size_t const n = (size_t)r->width * r->height;
	if (r->frame_used) {
		/* the frame that just ended, for the polys that show it */
		r->frame_used = false;
		if (r->frame.w != (u32)r->width || r->frame.h != (u32)r->height) {
			bust_free(r->frame.rgba);
			r->frame.rgba = bust_alloc(n * 4);
			r->frame.w = r->frame.rgba ? (u32)r->width : 0;
			r->frame.h = r->frame.rgba ? (u32)r->height : 0;
			r->frame.direct = true;
		}
		if (r->frame.rgba) {
			for (size_t i = 0; i < n; i++) {
				u32 const c = r->fb[i];
				u8 *const o = r->frame.rgba + i * 4;
				o[0] = (u8)(c >> 16); o[1] = (u8)(c >> 8); o[2] = (u8)c; o[3] = 254;   /* STP set: the frame blends as the primitive says */
			}
		}
	}
	for (size_t i = 0; i < n; i++) {
		r->fb[i] = clear_color;
	}
	if (r->mask_size != n) {
		bust_free(r->mask);
		r->mask = bust_alloc(n);
		r->mask_size = r->mask ? n : 0;
	}
	if (r->mask) {
		memset(r->mask, 0, n);
	}
	if (r->depth_mode == BUST_DEPTH_BUFFER || r->depth_mode == BUST_DEPTH_DANCERS) {
		if (!r->zbuf) {
			r->zbuf = bust_alloc(n * sizeof(s32));
			if (r->zbuf) {
				memset(r->zbuf, 0, n * sizeof(s32));
			}
		}
		if (r->zbuf) {
			/* The far plane: the largest depth, so nothing is
			 * rejected before it is drawn. */
			for (size_t i = 0; i < n; i++) {
				r->zbuf[i] = 0xffff;
			}
		}
	}
	r->ent_count = 0;   /* a frame that was never ended is discarded */
}

u32 const *bust_gfx_pixels(bust_renderer *r)
{
	if (!r) {
		return NULL;
	}
	flat_bake(r);
	if (r->gl) {
		bust_gl_read(r->gl, r->fb);
	}
	if (!picture_have(r)) {
		return NULL;
	}
	if (ff_chip(r)) {
		bust_ff_read(r->ff, r->fb);   /* the chip's frame, read back */
	}
#ifdef BUST_VULKAN
	if (r->vk) {
		/* the read fills the frame at the target's size: a target out of step with the frame (seen once, a render
		 * resolution changed from the console in the debug freeze) would write past it; the target follows the frame */
		int vw = 0, vh = 0;
		bust_vk_frame_size(r->vk, &vw, &vh);
		if (vw != r->width || vh != r->height) {
			bust_warnf("vulkan: the target is %d x %d, the frame %d x %d: made again at the frame's size\n", vw, vh, r->width, r->height);
			bust_vk_resize(r->vk, r->width, r->height);
			return r->fb;
		}
		bust_vk_read(r->vk, r->fb);
	}
#endif
	return r->fb;
}

void bust_gfx_release_readback(bust_renderer *const r)
{
	if (!r || !gpu(r)) {
		return;
	}
	u32 *const fb = bust_calloc((size_t)r->width * r->height, sizeof(u32));   /* zeroed, its pages untouched (bust_gfx_create) */
	if (fb) {
		bust_free(r->fb);
		r->fb = fb;
	}
	if (r->gl) {
		bust_gl_release_readback(r->gl);
	}
	VK_CALL(bust_vk_release_readback(r->vk));
	bust_heap_trim();
}

u32 const *bust_gfx_present_pixels(bust_renderer *const r, int *const w, int *const h)
{
	if (!r) {
		return NULL;
	}
	if (!gpu(r) && r->flat_frame && r->ended && r->flat_fb) {
		*w = r->flat_w; *h = r->flat_h; return r->flat_fb;
	}
	*w = r->width; *h = r->height;
	return bust_gfx_pixels(r);
}

bool bust_gfx_read_rect(bust_renderer *const r, int x, int y, int w, int h, u32 *const out)
{
	if (!r || !out || w <= 0 || h <= 0 || w > 64 || x < 0 || y < 0 || x + w > r->width || y + h > r->height) {
		return false;
	}
	flat_bake(r);
	if (r->gl) {
		bust_gl_read_rect(r->gl, x, y, w, h, out); return true;
	}
	VK_CALL(bust_vk_read_rect(r->vk, x, y, w, h, out); return true);
	if (!r->fb) {
		return false;
	}
	for (int row = 0; row < h; row++) {
		memcpy(out + (size_t)row * w, r->fb + (size_t)(y + row) * r->width + x, (size_t)w * sizeof *out);
	}
	return true;
}

void bust_gfx_load_pixels(bust_renderer *const r, u32 const *px)
{
	if (!r || gpu(r) || !px || !r->fb) {
		return;
	}
	memcpy(r->fb, px, (size_t)bust_gfx_pixel_width(r) * (size_t)bust_gfx_pixel_height(r) * sizeof *px);
}

/* The attached back end's frame and textures. */
static void gpu_set(bust_renderer *const r)
{
	r->gpu = r->gl ? bust_gl_base(r->gl) : NULL;
	VK_CALL(r->gpu = bust_vk_base(r->vk));
	r->weak = 0;   /* another back end: asked again */
	if (r->gpu && r->ff) {
		bust_gfx_attach_ff(r, NULL);   /* the rasteriser's alone */
	}
	upscale_filter(r);
	for (u32 id = 1; r->gpu && id <= r->tex_count; id++) {   /* a texture uploaded before this back end, or under one of another kind */
		bust_texture *const t = &r->tex[id - 1];
		if (t->w && !t->direct && t->scale > 1 && tex_classed(r, t) != t->classed) {
			tex_scale(r, id);
		}
	}
}

/* A texture as held here, for the lite pipeline's views (bust_gl_set_texels_source). */
static bust_texture const *gl_texels_of(void *const user, u32 const id)
{
	bust_renderer const *const r = user;
	return id && id <= r->tex_count && r->tex[id - 1].w ? &r->tex[id - 1] : NULL;
}

void bust_gfx_attach_gl(bust_renderer *const r, bust_gl *const gl)
{
	if (!r) {
		return;
	}
	tex_need_all(r);          /* the planes the back end in place holds alone: the next one is sent them from memory */
	bust_gfx_mesh_reset(r);   /* the meshes were the other back end's */
	r->gl = gl;
	gpu_set(r);
	if (!gl) {
		return;
	}
	tex_planes(r);
	bust_gl_set_texels_source(gl, gl_texels_of, r);
	bust_gl_set_ps1_colour(gl, r->ps1_colour);
	bust_gl_set_dither(gl, !r->no_dither);
	bust_gl_resize(gl, r->width, r->height);
	r->gpu->f.depth_buffer = back_depth(r->depth_mode);
	for (u32 i = 0; i < r->tex_count; i++) {
		if (r->tex[i].w) {
			bust_gl_texture(gl, i + 1, &r->tex[i]);
		}
	}
}

bust_gl *bust_gfx_gl(bust_renderer *const r) { return r ? r->gl : NULL; }

void bust_gfx_load_begin(bust_renderer *const r)
{
	if (r) {
		VK_CALL(bust_vk_warm_begin(r->vk));
	}
}
void bust_gfx_load_wait(bust_renderer *const r)
{
	if (r) {
		VK_CALL(bust_vk_warm_wait(r->vk));
	}
}
bool bust_gfx_load_done(bust_renderer *const r)
{
#ifdef BUST_VULKAN
	if (r && r->vk) {
		return bust_vk_warm_done(r->vk);
	}
#endif
	(void)r;
	return true;
}

#ifdef BUST_VULKAN
void bust_gfx_attach_vk(bust_renderer *const r, bust_vk *const vk)
{
	if (!r) {
		return;
	}
	tex_need_all(r);
	bust_gfx_mesh_reset(r);
	r->vk = vk;
	gpu_set(r);
	if (!vk) {
		return;
	}
	tex_planes(r);
	bust_vk_set_store(vk, bust_gfx_gpu_weak(r) || bust_vk_tiled(vk));
	bust_vk_set_ps1_colour(vk, r->ps1_colour);
	bust_vk_set_frame16(vk, r->frame16);
	bust_vk_set_dither(vk, !r->no_dither);
	bust_vk_resize(vk, r->width, r->height);
	r->gpu->f.depth_buffer = back_depth(r->depth_mode);
	for (u32 i = 0; i < r->tex_count; i++) {
		if (r->tex[i].w) {
			bust_vk_texture(vk, i + 1, &r->tex[i]);
		}
	}
}

bust_vk *bust_gfx_vk(bust_renderer *const r) { return r ? r->vk : NULL; }
#else
struct bust_vk *bust_gfx_vk(bust_renderer *const r) { (void)r; return NULL; }
#endif
int bust_gfx_width(bust_renderer const *const r) { return r ? (r->view_w ? r->view_w : r->width) : 0; }
int bust_gfx_height(bust_renderer const *const r) { return r ? (r->view_h ? r->view_h : r->height) : 0; }
int bust_gfx_origin_x(bust_renderer const *const r) { return (bust_gfx_width(r) - 512) / 2; }
int bust_gfx_origin_y(bust_renderer const *const r) { return (bust_gfx_height(r) - BUST_GFX_HEIGHT) / 2 + (r ? r->view_y0 : 0); }
int bust_gfx_view_top(bust_renderer const *const r) { return r ? r->view_y0 : 0; }
int bust_gfx_view_bottom(bust_renderer const *const r) { return bust_gfx_height(r) + (r ? r->view_y0 : 0); }
int bust_gfx_pixel_width(bust_renderer const *const r) { return r ? r->width : 0; }
int bust_gfx_pixel_height(bust_renderer const *const r) { return r ? r->height : 0; }

void bust_gfx_set_view(bust_renderer *const r, int const view_w, int const view_h)
{
	if (!r) {
		return;
	}
	r->view_y0 = 0;
	if (view_w <= 0 || view_h <= 0) {
		r->view_w = r->view_h = 0; view_scale_update(r); return;
	}
	r->view_w = view_w;
	r->view_h = view_h;
	view_scale_update(r);
}

void bust_gfx_set_view_y0(bust_renderer *const r, int const y0)
{
	if (!r) {
		return;
	}
	r->view_y0 = y0;
	view_scale_update(r);
}

/* A drawing-space coordinate in framebuffer pixels. The scale is the same for
 * every vertex, so a shape keeps its form; the rounding is to the nearest
 * pixel, which is what the original's integer vertices amount to. */
static s16 view_x(bust_renderer const *const r, int v)
{
	if (!r->view_w) {
		return (s16)v;
	}
	return (s16)floorf((f32)v * (f32)r->width / (f32)r->view_w + 0.5f);
}

static s16 view_y(bust_renderer const *r, int v)
{
	if (!r->view_h) {
		return (s16)(v - r->view_y0);
	}
	return (s16)floorf((f32)(v - r->view_y0) * (f32)r->height / (f32)r->view_h + 0.5f);
}

void bust_gfx_draw_rect(bust_renderer *r, int x, int y, int w, int h, u32 color)
{
	if (!r || w <= 0 || h <= 0) {
		return;
	}
	if (r->flat_on || (r->ended && r->flat_frame)) {
		/* the layer's: under its polygons before the frame's end, over them after it (as the frame's own are) */
		if (r->flat_rect_count == r->flat_rect_cap) {
			u32 cap = r->flat_rect_cap ? r->flat_rect_cap * 2 : 64;
			struct flat_rect *const n = bust_realloc(r->flat_rects, cap * sizeof *n);
			if (!n) {
				return;
			}
			r->flat_rects = n;
			r->flat_rect_cap = cap;
		}
		struct flat_rect const fr = { x, y - r->view_y0, w, h, color };
		r->flat_rects[r->flat_rect_count++] = fr;
		if (r->ended) {
			flat_rect_draw(r, &fr);
		} else {
			r->flat_pre = r->flat_rect_count;
		}
		if (!r->flat_baked) {
			return;   /* the layer is in the frame too (a read-back): so is this */
		}
	}
	if (r->view_w || r->view_h || r->view_y0) {
		/* The rectangle's edges are mapped, not its size, so neighbouring
		 * rectangles still meet with no gap. */
		int x1 = view_x(r, x + w), y1 = view_y(r, y + h);
		x = view_x(r, x);
		y = view_y(r, y);
		w = x1 - x > 0 ? x1 - x : 1;
		h = y1 - y > 0 ? y1 - y : 1;
	}
	if (gpu(r)) {
		bust_gpu_frame_rect(&r->gpu->f, x, y, w, h, color);
		return;
	}
	if (ff_chip(r)) {
		/* the chip's frame: a flat rectangle among its runs, under the frame's polygons before its end, over them after */
		bust_poly p;
		memset(&p, 0, sizeof p);
		p.nverts = 4;
		f32 const x0 = (f32)x, y0 = (f32)y, x1 = (f32)(x + w), y1 = (f32)(y + h);
		p.x[0] = x0; p.y[0] = y0; p.x[1] = x1; p.y[1] = y0; p.x[2] = x1; p.y[2] = y1; p.x[3] = x0; p.y[3] = y1;
		for (int k = 0; k < 4; k++) {
			p.r[k] = (u8)(color >> 16); p.g[k] = (u8)(color >> 8); p.b[k] = (u8)color;
		}
		bust_ff_poly(r->ff, &p, NULL);
		return;
	}
	if (r->ps1_colour) {
		/* A flat fill: the console's colour, with no dither. */
		color = (ps1_channel((color >> 16) & 0xff, 0) << 16)
			| (ps1_channel((color >> 8) & 0xff, 0) << 8)
			| ps1_channel(color & 0xff, 0);
	}
	int x0 = x < 0 ? 0 : x;
	int const y0 = y < 0 ? 0 : y;
	int x1 = x + w, y1 = y + h;
	if (x1 > r->width) {
		x1 = r->width;
	}
	if (y1 > r->height) {
		y1 = r->height;
	}
	for (int py = y0; py < y1; py++) {
		u32 *const row = &r->fb[(size_t)py * r->width];
		for (int px = x0; px < x1; px++) {
			row[px] = (color & 0x00ffffffu) | 0xff000000u;
		}
	}
}

/* ── rasterisation ─────────────────────────────────────────────────────────── */

typedef struct {
	f32 x, y;    /* pixel space */
	f32 u, v;
	f32 r, g, b;
	f32 z;       /* the depth, interpolated per pixel */
	f32 iw;      /* 1 / view distance, for the perspective-correct mapping */
} gfx_vtx;

/* The rasteriser, to its triangle (raster_tri): not built where the machine's chip is the one renderer. */
#if !BUST_MACHINE_NO_VIDEO
/* The GPU's dither: added to the 8-bit channel before it is cut to 5 bits,
 * by the pixel's position modulo 4. */
static s8 const dither_matrix[4][4] = {
	{ -4,  0, -3,  1 },
	{  2, -2,  3, -1 },
	{ -3,  1, -4,  0 },
	{  3, -1,  2, -2 }
};

static s32 floor_div(s32 a, s32 b)
{
	s32 q = a / b, r = a % b;
	if (r != 0 && ((r < 0) != (b < 0))) {
		q--;
	}
	return q;
}

static s32 ceil_div(s32 a, s32 b)
{
	s32 q = a / b, r = a % b;
	if (r != 0 && ((r < 0) == (b < 0))) {
		q++;
	}
	return q;
}

/* Orient2d on fixed-point coordinates. */
static s64 edge_fn(s64 const ax, s64 const ay, s64 const bx, s64 const by, s64 px, s64 py)
{
	return (bx - ax) * (py - ay) - (by - ay) * (px - ax);
}

/* Top-left rule for a clockwise-on-screen triangle (positive area): a
 * horizontal edge is a top edge when it runs to the right, and a left edge
 * is one that runs upwards. Pixels exactly on the line belong to the
 * triangle that owns the edge, so the shared diagonal of a quad is shaded
 * once, not twice. */
/* Narrows [*k0, *k1] to the steps k where e + st k >= th (an edge function along a row). False when none is left. */
static bool span_limit(s64 const e, s64 const st, s64 const th, s64 *k0, s64 *k1)
{
	if (st == 0) {
		return e >= th && *k0 <= *k1;
	}
	if (st > 0) {
		s64 const n = th - e;   /* k >= ceil(n / st) */
		s64 k = n <= 0 ? -((-n) / st) : (n + st - 1) / st;
		if (k > *k0) {
			*k0 = k;
		}
	} else {
		s64 n = e - th, d = -st;   /* k <= floor(n / d) */
		s64 k = n >= 0 ? n / d : -((-n + d - 1) / d);
		if (k < *k1) {
			*k1 = k;
		}
	}
	return *k0 <= *k1;
}

static int edge_owns_line(s64 const ax, s64 const ay, s64 const bx, s64 const by)
{
	s64 const dx = bx - ax, dy = by - ay;
	if (dy == 0) {
		return dx > 0;
	}
	return dy < 0;
}

static u32 blend_pixel(bust_blend const mode, u32 const dst, u32 const src)
{
	switch (mode) {
	case BUST_BLEND_ADDITIVE: {
		u32 r = ((dst >> 16) & 0xff) + ((src >> 16) & 0xff);
		u32 g = ((dst >> 8) & 0xff) + ((src >> 8) & 0xff);
		u32 b = (dst & 0xff) + (src & 0xff);
		r = r > 255 ? 255 : r; g = g > 255 ? 255 : g; b = b > 255 ? 255 : b;
		return 0xff000000u | (r << 16) | (g << 8) | b;
	}
	case BUST_BLEND_SUBTRACTIVE: {
		s32 r = (s32)((dst >> 16) & 0xff) - (s32)((src >> 16) & 0xff);
		s32 g = (s32)((dst >> 8) & 0xff) - (s32)((src >> 8) & 0xff);
		s32 b = (s32)(dst & 0xff) - (s32)(src & 0xff);
		r = r < 0 ? 0 : r; g = g < 0 ? 0 : g; b = b < 0 ? 0 : b;
		return 0xff000000u | ((u32)r << 16) | ((u32)g << 8) | (u32)b;
	}
	case BUST_BLEND_AVG: {
		u32 r = (((dst >> 16) & 0xff) + ((src >> 16) & 0xff)) / 2;
		u32 g = (((dst >> 8) & 0xff) + ((src >> 8) & 0xff)) / 2;
		u32 b = ((dst & 0xff) + (src & 0xff)) / 2;
		return 0xff000000u | (r << 16) | (g << 8) | b;
	}
	case BUST_BLEND_QUARTER: {   /* B + F / 4 */
		u32 r = ((dst >> 16) & 0xff) + ((src >> 16) & 0xff) / 4;
		u32 g = ((dst >> 8) & 0xff) + ((src >> 8) & 0xff) / 4;
		u32 b = (dst & 0xff) + (src & 0xff) / 4;
		r = r > 255 ? 255 : r; g = g > 255 ? 255 : g; b = b > 255 ? 255 : b;
		return 0xff000000u | (r << 16) | (g << 8) | b;
	}
	case BUST_BLEND_OPAQUE:
	default:
		return 0xff000000u | (src & 0x00ffffffu);
	}
}

/* Nearest-neighbour texel fetch. Returns false when the texel is fully
 * transparent (alpha 0) and must not be written. *out_stp is the texel's STP
 * bit: a direct plane keeps it as alpha 254 (set) / 255 (clear). */
static int sample_texel(bust_texture const *tex, u32 const row, f32 const fu, f32 const fv,
	u32 *const out_r, u32 *const out_g, u32 *const out_b, bool *const out_stp)
{
	if (!tex || tex->w == 0 || tex->h == 0) {
		return 0;
	}
	s32 u = floor_s32(fu);
	s32 v = floor_s32(fv);
	/* the wrap only when outside: two integer divisions a pixel are the rasterizer's largest cost */
	if ((u32)u >= tex->w) {
		u %= (s32)tex->w;
		if (u < 0) {
			u += (s32)tex->w;
		}
	}
	if ((u32)v >= tex->h) {
		v %= (s32)tex->h;
		if (v < 0) {
			v += (s32)tex->h;
		}
	}
	size_t const o = (size_t)v * tex->w + (size_t)u;

	if (tex->direct) {
		u8 const *px = tex->rgba + o * 4;
		if (px[3] == 0) {
			return 0;
		}
		*out_r = px[0]; *out_g = px[1]; *out_b = px[2];
		*out_stp = px[3] == 254;
		return 1;
	}
	u32 const idx = tex->index[o];
	if (row >= tex->clut_count) {
		return 0;
	}
	u16 const c = tex->clut[(size_t)row * 256 + idx];
	u32 stp = (c >> 15) & 1;
	u32 const rgb = c & 0x7fff;
	if (!rgb && !stp) {
		return 0;   /* the canonical fully transparent texel */
	}
	*out_r = bust_expand5(c & 0x1f);
	*out_g = bust_expand5((c >> 5) & 0x1f);
	*out_b = bust_expand5((c >> 10) & 0x1f);
	*out_stp = stp != 0;
	return 1;
}

#endif

static u32 const *tex_lut(bust_renderer *const r, bust_texture const *const t)
{
	if (!t || t->direct || !t->clut || !t->clut_count || t->id == 0 || t->id > r->tex_count || &r->tex[t->id - 1] != t) {
		return NULL;
	}
	u32 **const slot = &r->lut[t->id - 1];
	if (*slot) {
		return *slot;
	}
	u32 const n = t->clut_count * 256;
	u32 *l = bust_alloc((size_t)n * sizeof(u32));
	if (!l) {
		return NULL;
	}
	for (u32 i = 0; i < n; i++) {
		u16 const c = t->clut[i];
		u32 stp = (c >> 15) & 1;
		l[i] = !(c & 0x7fff) && !stp ? 0 : LUT_DRAWN | stp << 24 | (u32)bust_expand5(c & 0x1f) << 16 | (u32)bust_expand5((c >> 5) & 0x1f) << 8
			| bust_expand5((c >> 10) & 0x1f);
	}
	return *slot = l;
}

#if !BUST_MACHINE_NO_VIDEO
/* A triangle's set-up for its row walk. */
typedef struct {
	bust_poly const *p;
	bust_texture const *tex;
	u32 const *lut;
	u32 lut_base;
	gfx_vtx v[3];
	s64 X[3], Y[3], area;
	int px0, px1, py0, py1;
	s64 st0, st1, st2, th0, th1, th2;
	f64 ia, da[6], at0[6], at1[6], at2[6];
	bool shaded;
} raster_setup;

#if defined(__GNUC__)
#define RASTER_INLINE inline __attribute__((always_inline))
#else
#define RASTER_INLINE inline
#endif

/* The row walk. persp, lut, zbuf and ps1 are constants at each call (raster_rows' variants), so the per-pixel tests of
 * the triangle's modes are compiled out of each variant; the arithmetic is the same in all of them. */
static RASTER_INLINE void raster_rows_body(bust_renderer *const r, raster_setup const *S, bool const persp, u32 const *const lut,
	bool const zbuf, bool const ps1)
{
	/* the set-up and the fields read per pixel in locals: a store to the framebuffer could alias them, so the compiler would
	 * load them again every pixel */
	bust_poly const *p = S->p;
	bust_texture const *tex = S->tex;
	u32 const lut_base = S->lut_base;
	gfx_vtx v[3];
	s64 X[3], Y[3];
	f64 da[6], at0[6], at1[6], at2[6];
	memcpy(v, S->v, sizeof(v)); memcpy(X, S->X, sizeof(X)); memcpy(Y, S->Y, sizeof(Y));
	memcpy(da, S->da, sizeof(da)); memcpy(at0, S->at0, sizeof(at0)); memcpy(at1, S->at1, sizeof(at1)); memcpy(at2, S->at2, sizeof(at2));
	s64 const area = S->area;
	int const px0 = S->px0, px1 = S->px1, py0 = S->py0, py1 = S->py1;
	s64 const st0 = S->st0, st1 = S->st1, st2 = S->st2, th0 = S->th0, th1 = S->th1, th2 = S->th2;
	f64 const ia = S->ia;
	bool const shaded = S->shaded;
	u32 *const fb = r->fb;
	s32 *const zb = r->zbuf;
	u8 *const mask = p->mask ? r->mask : NULL;
	/* BUST_DEPTH_DANCERS: only a dancer's face tests the buffer; any other polygon puts its pixels back to the far plane */
	bool const z_reset = zbuf && r->depth_mode == BUST_DEPTH_DANCERS && !p->zgroup;
	/* the whole buffer: a semi-transparent primitive (painted after the opaque ones, far to near) tests without writing */
	bool const z_keep = zbuf && r->depth_mode == BUST_DEPTH_BUFFER && p->blend != BUST_BLEND_OPAQUE;
	size_t const width = (size_t)r->width;
	bool const no_dither = r->no_dither;
	bust_blend const blend = p->blend;
	u32 const tw = tex ? tex->w : 0, th = tex ? tex->h : 0;
	u8 const *const tidx = tex ? tex->index : NULL;
	for (int py = py0; py <= py1; py++) {
		s64 const sy = (s64)py * GFX_SUB + GFX_SUB_HALF;
		s64 const sx0 = (s64)px0 * GFX_SUB + GFX_SUB_HALF;
		s64 r0 = edge_fn(X[1], Y[1], X[2], Y[2], sx0, sy);
		s64 r1 = edge_fn(X[2], Y[2], X[0], Y[0], sx0, sy);
		s64 r2 = edge_fn(X[0], Y[0], X[1], Y[1], sx0, sy);
		s64 k0 = 0, k1 = (s64)(px1 - px0);
		if (!span_limit(r0, st0, th0, &k0, &k1) || !span_limit(r1, st1, th1, &k0, &k1) || !span_limit(r2, st2, th2, &k0, &k1)) {
			continue;
		}
		s64 e0 = r0 + st0 * k0, e1 = r1 + st1 * k0, e2 = r2 + st2 * k0;
		f64 a[6] = { 0, 0, 0, 0, 0, 0 };
		if (!persp) {
			for (int k = 0; k < 6; k++) {
				a[k] = ((f64)e0 * at0[k] + (f64)e1 * at1[k] + (f64)e2 * at2[k]) * ia;
			}
		}
		for (int px = px0 + (int)k0; px <= px0 + (int)k1; px++, e0 += st0, e1 += st1, e2 += st2,
				a[0] += da[0], a[1] += da[1], a[2] += da[2], a[3] += da[3], a[4] += da[4], a[5] += da[5]) {

			f32 u, vv;
			f32 cr, cg, cb, z;
			if (persp) {
				f32 const l0 = (f32)e0 / (f32)area;
				f32 const l1 = (f32)e1 / (f32)area;
				f32 const l2 = (f32)e2 / (f32)area;
				/* Perspective-correct: what is linear on the screen is the
				 * attribute over the distance, and 1 over the distance. */
				f32 const a0 = l0 * v[0].iw, a1 = l1 * v[1].iw, a2 = l2 * v[2].iw;
				f32 const inv = 1.0f / (a0 + a1 + a2);
				u = (a0 * v[0].u + a1 * v[1].u + a2 * v[2].u) * inv;
				vv = (a0 * v[0].v + a1 * v[1].v + a2 * v[2].v) * inv;
				cr = (a0 * v[0].r + a1 * v[1].r + a2 * v[2].r) * inv;
				cg = (a0 * v[0].g + a1 * v[1].g + a2 * v[2].g) * inv;
				cb = (a0 * v[0].b + a1 * v[1].b + a2 * v[2].b) * inv;
				/* The depth interpolates linearly, so the Z buffer can resolve it per pixel. */
				z = l0 * v[0].z + l1 * v[1].z + l2 * v[2].z;
			} else {
				u = (f32)a[0]; vv = (f32)a[1]; cr = (f32)a[2]; cg = (f32)a[3]; cb = (f32)a[4]; z = (f32)a[5];
			}

			u32 sr, sg, sb;
			bool stp = true;   /* an untextured primitive blends everywhere */
			/* The PS1 interpolates the Gouraud colour to 8 bits first. */
			u32 sh_r = (u32)(cr + 0.5f), sh_g = (u32)(cg + 0.5f), sh_b = (u32)(cb + 0.5f);
			if (sh_r > 255) {
				sh_r = 255;
			}
			if (sh_g > 255) {
				sh_g = 255;
			}
			if (sh_b > 255) {
				sh_b = 255;
			}
			if (lut) {
				s32 iu = floor_s32(u), iv = floor_s32(vv);
				if ((u32)iu >= tw) {
					iu %= (s32)tw;
					if (iu < 0) {
						iu += (s32)tw;
					}
				}
				if ((u32)iv >= th) {
					iv %= (s32)th;
					if (iv < 0) {
						iv += (s32)th;
					}
				}
				u32 const c = lut[lut_base + tidx[(size_t)iv * tw + (size_t)iu]];
				if (!c) {
					continue;
				}
				sr = (c >> 16) & 0xff; sg = (c >> 8) & 0xff; sb = c & 0xff;
				stp = (c >> 24) & 1;
				sr = (sr * sh_r) / 128;
				sg = (sg * sh_g) / 128;
				sb = (sb * sh_b) / 128;
			} else if (tex) {
				if (!sample_texel(tex, p->clut_row, u, vv, &sr, &sg, &sb, &stp)) {
					continue;
				}
				/* Gouraud modulation: texel * vertex_colour / 128. */
				sr = (sr * sh_r) / 128;
				sg = (sg * sh_g) / 128;
				sb = (sb * sh_b) / 128;
			} else {
				sr = sh_r;
				sg = sh_g;
				sb = sh_b;
			}
			if (ps1) {
				/* the channels are at most 255 * 255 / 128 here: the table clamps them */
				u8 const *q = ps1_tab[(shaded && !no_dither ? dither_matrix[py & 3][px & 3] : 0) + 4];
				sr = q[sr];
				sg = q[sg];
				sb = q[sb];
			} else {
				if (sr > 255) {
					sr = 255;
				}
				if (sg > 255) {
					sg = 255;
				}
				if (sb > 255) {
					sb = 255;
				}
			}

			u32 const src_col = (sr << 16) | (sg << 8) | sb;
			size_t const off = (size_t)py * width + (size_t)px;

			/* The Z-buffer mode: the nearest fragment wins, and the
			 * primitive order does not matter. The depth grows with
			 * distance, so a smaller value is nearer. A tie goes to the
			 * later one, as the sorted order paints it: a face drawn
			 * twice (KERY's cylinder, a plain face and its textured
			 * semi-transparent copy) shows its second draw. */
			if (z_reset) {
				zb[off] = 0xffff;
			} else if (zbuf) {
				s32 zi = (s32)z;
				if (zi < 0) {
					zi = 0;
				}
				if (zi > 0xffff) {
					zi = 0xffff;
				}
				if (zi > zb[off]) {
					continue;
				}
				if (!z_keep) {
					zb[off] = zi;
				}
			}

			if (mask) {
				if (mask[off]) {
					continue;
				}
				mask[off] = 1;
			}
			/* A textured semi-transparent primitive blends only the texels whose
			 * STP bit is set; the others are written opaque. */
			if (!stp || blend == BUST_BLEND_OPAQUE) {
				fb[off] = 0xff000000u | src_col;
			} else {
				fb[off] = blend_pixel(blend, fb[off], src_col);
			}
		}
	}
}

static void raster_rows(bust_renderer *const r, raster_setup const *S, bool const persp)
{
	bool const zbuf = r->zbuf != NULL && !S->p->no_depth, ps1 = r->ps1_colour;
#define ROWS(PE, ZB, P1) do { if (S->lut) { raster_rows_body(r, S, PE, S->lut, ZB, P1); } else { raster_rows_body(r, S, PE, NULL, ZB, P1); } } while (0)
	switch ((persp ? 4 : 0) | (zbuf ? 2 : 0) | (ps1 ? 1 : 0)) {
	case 0: ROWS(false, false, false); break;
	case 1: ROWS(false, false, true); break;
	case 2: ROWS(false, true, false); break;
	case 3: ROWS(false, true, true); break;
	case 4: ROWS(true, false, false); break;
	case 5: ROWS(true, false, true); break;
	case 6: ROWS(true, true, false); break;
	default: ROWS(true, true, true); break;
	}
#undef ROWS
}

/* The fast path of a flat-coloured, non-perspective textured triangle whose u steps exactly one texel a pixel along a row and
 * whose v is constant along it (the menus' and the HUD's sprites; RESOURCES.md): the texels are walked by integer index.
 * Bit-identical to raster_rows_body: each row's start is the same plane evaluation, and a row is only taken when its u's
 * fraction is far enough from a texel edge that the per-pixel sum and its float cut floor to the same index; otherwise false
 * before anything is drawn and the general path runs. */
static bool raster_rows_fast(bust_renderer *const r, raster_setup const *S)
{
	bust_poly const *const p = S->p;
	bust_texture const *tex = S->tex;
	u32 const *const lut = S->lut;
	if (!lut || r->zbuf || p->mask || S->da[0] != 1.0 || S->da[1] != 0.0 || S->da[2] != 0.0 || S->da[3] != 0.0 || S->da[4] != 0.0) {
		return false;
	}
	u32 const tw = tex->w, th = tex->h;
	if (!tw || !th || tw > 4096) {
		return false;
	}
	/* first pass: every row's span and start, checked */
	for (int pass = 0; pass < 2; pass++) {
		for (int py = S->py0; py <= S->py1; py++) {
			s64 const sy = (s64)py * GFX_SUB + GFX_SUB_HALF;
			s64 const sx0 = (s64)S->px0 * GFX_SUB + GFX_SUB_HALF;
			s64 r0 = edge_fn(S->X[1], S->Y[1], S->X[2], S->Y[2], sx0, sy);
			s64 r1 = edge_fn(S->X[2], S->Y[2], S->X[0], S->Y[0], sx0, sy);
			s64 r2 = edge_fn(S->X[0], S->Y[0], S->X[1], S->Y[1], sx0, sy);
			s64 k0 = 0, k1 = (s64)(S->px1 - S->px0);
			if (!span_limit(r0, S->st0, S->th0, &k0, &k1) || !span_limit(r1, S->st1, S->th1, &k0, &k1) || !span_limit(r2, S->st2, S->th2, &k0, &k1)) {
				continue;
			}
			s64 const e0 = r0 + S->st0 * k0, e1 = r1 + S->st1 * k0, e2 = r2 + S->st2 * k0;
			f64 a[5];
			for (int k = 0; k < 5; k++) {
				a[k] = ((f64)e0 * S->at0[k] + (f64)e1 * S->at1[k] + (f64)e2 * S->at2[k]) * S->ia;
			}
			if (pass == 0) {
				f64 const fr = a[0] - floor(a[0]);
				if (fr < 1e-3 || fr > 1.0 - 1e-3 || fabs(a[0]) + (f64)(k1 - k0) > 4096.0) {
					return false;
				}
				continue;
			}
			int const x0 = S->px0 + (int)k0, x1 = S->px0 + (int)k1;
			s32 iu = floor_s32((f32)a[0]), iv = floor_s32((f32)a[1]);
			if ((u32)iv >= th) {
				iv %= (s32)th;
				if (iv < 0) {
					iv += (s32)th;
				}
			}
			if ((u32)iu >= tw) {
				iu %= (s32)tw;
				if (iu < 0) {
					iu += (s32)tw;
				}
			}
			u32 sh_r = (u32)((f32)a[2] + 0.5f), sh_g = (u32)((f32)a[3] + 0.5f), sh_b = (u32)((f32)a[4] + 0.5f);
			if (sh_r > 255) {
				sh_r = 255;
			}
			if (sh_g > 255) {
				sh_g = 255;
			}
			if (sh_b > 255) {
				sh_b = 255;
			}
			u8 const *const row = tex->index + (size_t)iv * tw;
			u32 const *const lb = lut + S->lut_base;
			u32 *const fb = r->fb + (size_t)py * (size_t)r->width;
			bool const ps1 = r->ps1_colour, dith = !r->no_dither;
			bust_blend const blend = p->blend;
			for (int px = x0; px <= x1; px++) {
				u32 const c = lb[row[iu]];
				if (++iu == (s32)tw) {
					iu = 0;
				}
				if (!c) {
					continue;
				}
				u32 sr = ((c >> 16) & 0xff) * sh_r / 128, sg = ((c >> 8) & 0xff) * sh_g / 128, sb = (c & 0xff) * sh_b / 128;
				if (ps1) {
					u8 const *q = ps1_tab[(dith ? dither_matrix[py & 3][px & 3] : 0) + 4];
					sr = q[sr]; sg = q[sg]; sb = q[sb];
				} else {
					if (sr > 255) {
						sr = 255;
					}
					if (sg > 255) {
						sg = 255;
					}
					if (sb > 255) {
						sb = 255;
					}
				}
				u32 const src_col = (sr << 16) | (sg << 8) | sb;
				if (!((c >> 24) & 1) || blend == BUST_BLEND_OPAQUE) {
					fb[px] = 0xff000000u | src_col;
				} else {
					fb[px] = blend_pixel(blend, fb[px], src_col);
				}
			}
		}
	}
	return true;
}

/* rows y0..y1 only: a band of the framebuffer (bust_gfx_end's) */
static void raster_tri(bust_renderer *const r, bust_poly const *const p, bust_texture const *tex, u32 const *const lut,
	int const i0, int const i1, int const i2, int y0, int y1)
{
	u32 const lut_base = lut ? p->clut_row * 256u : 0;
	gfx_vtx v[3];
	int const src[3] = { i0, i1, i2 };
	bool const persp = bust_poly_perspective(p);
	for (int k = 0; k < 3; k++) {
		int const s = src[k];
		/* The GTE's screen coordinates are already 0-based (0..511, 0..239). */
		v[k].x = p->x[s];
		v[k].y = p->y[s];
		v[k].u = p->u[s];
		v[k].v = p->v[s];
		v[k].r = (f32)p->r[s];
		v[k].g = (f32)p->g[s];
		v[k].b = (f32)p->b[s];
		v[k].z = (f32)p->depth[s];
		v[k].iw = persp ? 1.0f / p->vz[s] : 1.0f;
	}

	s64 X[3], Y[3];
	for (int k = 0; k < 3; k++) {
		X[k] = (s64)floorf(v[k].x * (f32)GFX_SUB + 0.5f);
		Y[k] = (s64)floorf(v[k].y * (f32)GFX_SUB + 0.5f);
	}

	bool const shaded = r->ff_shaded ? r->ff_shaded == 2 : bust_poly_shaded(p);
	s64 area = edge_fn(X[0], Y[0], X[1], Y[1], X[2], Y[2]);
	if (area == 0) {
		return;
	}
	if (area < 0) {
		/* Normalise the winding to positive area; the shape is unchanged. */
		gfx_vtx const tv = v[1]; v[1] = v[2]; v[2] = tv;
		s64 const tx = X[1]; X[1] = X[2]; X[2] = tx;
		s64 const ty = Y[1]; Y[1] = Y[2]; Y[2] = ty;
		area = -area;
	}

	s64 const minX = X[0] < X[1] ? (X[0] < X[2] ? X[0] : X[2]) : (X[1] < X[2] ? X[1] : X[2]);
	s64 const maxX = X[0] > X[1] ? (X[0] > X[2] ? X[0] : X[2]) : (X[1] > X[2] ? X[1] : X[2]);
	s64 const minY = Y[0] < Y[1] ? (Y[0] < Y[2] ? Y[0] : Y[2]) : (Y[1] < Y[2] ? Y[1] : Y[2]);
	s64 const maxY = Y[0] > Y[1] ? (Y[0] > Y[2] ? Y[0] : Y[2]) : (Y[1] > Y[2] ? Y[1] : Y[2]);

	int px0 = ceil_div((s32)(minX - GFX_SUB_HALF), GFX_SUB);
	int px1 = floor_div((s32)(maxX - GFX_SUB_HALF), GFX_SUB);
	int py0 = ceil_div((s32)(minY - GFX_SUB_HALF), GFX_SUB);
	int py1 = floor_div((s32)(maxY - GFX_SUB_HALF), GFX_SUB);
	if (px0 < 0) {
		px0 = 0;
	}
	if (py0 < y0) {
		py0 = y0;
	}
	if (px1 > r->width - 1) {
		px1 = r->width - 1;
	}
	if (py1 > y1) {
		py1 = y1;
	}
	if (px0 > px1 || py0 > py1) {
		return;
	}

	int const own0 = edge_owns_line(X[1], Y[1], X[2], Y[2]);
	int const own1 = edge_owns_line(X[2], Y[2], X[0], Y[0]);
	int const own2 = edge_owns_line(X[0], Y[0], X[1], Y[1]);

	/* Each edge function steps by a constant per pixel; a row's covered pixels are the span where all three pass (>= 0
	 * on an owned edge, > 0 otherwise), found exactly from the row's first values, so the pixels outside are not visited
	 * (a sprite's two triangles each walked the whole bounding box) and the functions are added to, not multiplied out. */
	s64 const st0 = -(Y[2] - Y[1]) * GFX_SUB, st1 = -(Y[0] - Y[2]) * GFX_SUB, st2 = -(Y[1] - Y[0]) * GFX_SUB;
	s64 const th0 = own0 ? 0 : 1, th1 = own1 ? 0 : 1, th2 = own2 ? 0 : 1;
	/* Without perspective each attribute is a plane: its step per pixel once per triangle, the row's start from the edge
	 * functions, then an add per pixel (three divisions and fifteen products a pixel before). Doubles, so a 1024-pixel
	 * row ends where the per-pixel sum lands. */
	f64 const ia = 1.0 / (f64)area;
	f64 da[6], at0[6], at1[6], at2[6];
	{
		f32 const *const src0[6] = { &v[0].u, &v[0].v, &v[0].r, &v[0].g, &v[0].b, &v[0].z };
		for (int k = 0; k < 6; k++) {
			size_t const off = (size_t)((char const *)src0[k] - (char const *)&v[0]);
			at0[k] = *(f32 const *)((char const *)&v[0] + off);
			at1[k] = *(f32 const *)((char const *)&v[1] + off);
			at2[k] = *(f32 const *)((char const *)&v[2] + off);
			da[k] = ((f64)st0 * at0[k] + (f64)st1 * at1[k] + (f64)st2 * at2[k]) * ia;
		}
	}
	raster_setup S = { .p = p, .tex = tex, .lut = lut, .lut_base = lut_base, .area = area, .px0 = px0, .px1 = px1, .py0 = py0,
		.py1 = py1, .st0 = st0, .st1 = st1, .st2 = st2, .th0 = th0, .th1 = th1, .th2 = th2, .ia = ia, .shaded = shaded };
	memcpy(S.v, v, sizeof(v)); memcpy(S.X, X, sizeof(X)); memcpy(S.Y, Y, sizeof(Y));
	memcpy(S.da, da, sizeof(da)); memcpy(S.at0, at0, sizeof(at0)); memcpy(S.at1, at1, sizeof(at1)); memcpy(S.at2, at2, sizeof(at2));
	static int fast = -1;   /* BUST_NO_FAST_SPRITES=1: the general path only (the identity check) */
	if (fast < 0) {
		fast = getenv("BUST_NO_FAST_SPRITES") ? 0 : 1;
	}
	if (!persp && tex && fast && raster_rows_fast(r, &S)) {
		return;
	}
	raster_rows(r, &S, persp);
}
#else
/* No rasteriser where the machine's chip is the one renderer (util/machine.h): nothing could show its picture. */
static void raster_tri(bust_renderer *const r, bust_poly const *const p, bust_texture const *tex, u32 const *const lut,
	int const i0, int const i1, int const i2, int y0, int y1)
{
	(void)r; (void)p; (void)tex; (void)lut; (void)i0; (void)i1; (void)i2; (void)y0; (void)y1;
}
#endif

/* ── submission and the ordering table ─────────────────────────────────────── */

void *bust_gfx_poly_dump;
int bust_gfx_dump_tag = -1;
int bust_gfx_dump_face[3] = { -1, -1, -1 };
int bust_gfx_dump_col[4] = { -1, -1, -1, -1 };

char const *const bust_gfx_group_names[BUST_GROUP_COUNT] = {
	"stage", "floor", "shadow1", "shadow2", "dancer1", "dancer2", "companion1", "companion2", "effects", "hud",
};

/* The scene's part of the polygons submitted now (gfx.h bust_gfx_part): the draw group's, the stage's without one. */
static u8 scene_part(bust_renderer const *const r) { return r->group >= 0 ? (u8)(r->group + 1) : (u8)BUST_PART_STAGE; }

void bust_gfx_set_group(bust_renderer *const r, int group)
{
	if (!r) {
		return;
	}
	if (group < BUST_GROUP_NONE || group >= BUST_GROUP_COUNT) {
		group = BUST_GROUP_NONE;
	}
	if (group != r->group && bust_gfx_poly_dump) {
		fprintf((FILE *)bust_gfx_poly_dump, "G %s\n", group >= 0 ? bust_gfx_group_names[group] : "none");
	}
	r->group = group;
}

void bust_gfx_set_measuring(bust_renderer *const r, bool const on)
{
	if (r) {
		r->unmeasured = !on;
	}
}

void bust_gfx_set_measure_only(bust_renderer *const r, bool const on)
{
	if (r) {
		r->measure_only = on;
	}
}

bool bust_gfx_measured(bust_renderer const *const r, int const group, bust_gfx_measure *const out)
{
	if (!r || group < 0 || group >= BUST_GROUP_COUNT || !r->meas_last[group].count) {
		return false;
	}
	if (out) {
		*out = r->meas_last[group];
	}
	return true;
}

bool bust_gfx_screen_begin(bust_renderer *const r, int const w, int const h)
{
	if (!r || !gpu(r) || w <= 0 || h <= 0) {
		return false;
	}
	/* the layer has one space a frame: the first that puts polygons in it keeps it, a later caller's are scaled into it
	 * (the console in window pixels beside the touch buttons' 256-high units) */
	bust_gpu_frame *const f = &r->gpu->f;
	if (f->screen_st.vtx_count && f->su_w > 0 && f->su_h > 0) {
		r->screen_sx = (f32)f->su_w / (f32)w;
		r->screen_sy = (f32)f->su_h / (f32)h;
	} else {
		f->su_w = w;
		f->su_h = h;
		r->screen_sx = r->screen_sy = 1.0f;
	}
	r->screen = true;
	return true;
}

void bust_gfx_screen_end(bust_renderer *const r)
{
	if (r) {
		r->screen = false;
	}
}

bool bust_gfx_screen_layer(bust_renderer const *const r) { return r && gpu(r); }

bool bust_gfx_ended(bust_renderer const *const r) { return r && r->ended; }

u32 bust_gfx_late_polys(bust_renderer const *const r) { return r ? r->late_polys : 0; }

/* A polygon's screen bounds over its vertices. */
static void poly_bounds(bust_poly const *const p, f32 *const minx, f32 *const maxx, f32 *const miny, f32 *const maxy)
{
	*minx = *maxx = p->x[0];
	*miny = *maxy = p->y[0];
	for (int i = 1; i < p->nverts; i++) {
		*minx = p->x[i] < *minx ? p->x[i] : *minx;
		*maxx = p->x[i] > *maxx ? p->x[i] : *maxx;
		*miny = p->y[i] < *miny ? p->y[i] : *miny;
		*maxy = p->y[i] > *maxy ? p->y[i] : *maxy;
	}
}

bool bust_gfx_offscreen(bust_renderer const *const r, bust_poly const *const p)
{
	if (!r || !p || p->nverts < 3 || p->nverts > 4 || p->texture == BUST_GFX_FRAME_TEXTURE) {
		return false;
	}
	f32 minx, maxx, miny, maxy;
	poly_bounds(p, &minx, &maxx, &miny, &maxy);
	f32 const top = (f32)r->view_y0;
	return maxx < 0.0f || maxy < top || minx > (f32)bust_gfx_width(r) || miny > top + (f32)bust_gfx_height(r);
}

/* Whether a polygon of three or four corners is a back face: the sign of its area by the shoelace, summed in doubles
 * (there the products of two floats are exact), against its winding. The sum is first made in single precision, with the
 * sum of its terms' sizes: each product is off by at most 2^-24 of itself and the seven additions by as much each, so a
 * sum larger than 2^-20 of the sizes (and than 2^-100, clear of the smallest floats' own steps) has the exact sum's
 * sign. Only a sum under that, a face seen nearly edge on, goes through the doubles, which a processor without
 * double-precision arithmetic (the PSP's) computes in software. */
static bool back_face(f32 const *const cx, f32 const *const cy, int const n, bool const cull_cw)
{
	f32 sum = 0.0f, sizes = 0.0f;
	for (int i = 0; i < n; i++) {
		int const j = i + 1 < n ? i + 1 : 0;
		f32 const a = cx[i] * cy[j], b = cx[j] * cy[i];
		sum += a - b;
		sizes += fabsf(a) + fabsf(b);
	}
	if (fabsf(sum) > sizes * 0x1p-20f + 0x1p-100f) {
		return cull_cw ? sum < 0.0f : sum > 0.0f;
	}
	f64 area = 0;
	area += (f64)cx[0] * cy[1] - (f64)cx[1] * cy[0];
	area += (f64)cx[1] * cy[2] - (f64)cx[2] * cy[1];
	if (n == 3) {
		area += (f64)cx[2] * cy[0] - (f64)cx[0] * cy[2];
	} else {
		area += (f64)cx[2] * cy[3] - (f64)cx[3] * cy[2];
		area += (f64)cx[3] * cy[0] - (f64)cx[0] * cy[3];
	}
	return cull_cw ? area <= 0 : area >= 0;
}

bool bust_gfx_culled(bust_renderer const *const r, bust_poly const *const p)
{
	/* the shoelace on the corners scaled as the entry's are in bust_gfx_submit (the same float operations); row 0 is the
	 * top of the screen, so a front face (CCW as seen) has a negative one */
	if (!r || !p || p->double_sided || p->nverts < 3 || p->nverts > 4) {
		return false;
	}
	f32 cx[4], cy[4];
	int const n = p->nverts;
	if (r->viewed) {
		f32 const sx = r->vsx, sy = r->vsy, y0 = (f32)r->view_y0;
		for (int i = 0; i < n; i++) {
			cx[i] = p->x[i] * sx; cy[i] = (p->y[i] - y0) * sy;
		}
	} else {
		for (int i = 0; i < n; i++) {
			cx[i] = p->x[i]; cy[i] = p->y[i];
		}
	}
	return back_face(cx, cy, n, p->cull_cw);
}

static void submit(bust_renderer *r, bust_poly const *p, bool tested);

/* Room for `n` more items; false when it cannot be made. */
static bool items_reserve(bust_renderer *const r, u32 n)
{
	if (r->item_count + n <= r->item_cap) {
		return true;
	}
	u32 cap = r->item_cap ? r->item_cap * 2 : 512;
	while (cap < r->item_count + n) {
		cap *= 2;
	}
	u32 *kb = bust_realloc(r->key_bits, (size_t)cap * sizeof(u32));
	if (kb) {
		r->key_bits = kb;
	}
	u32 *const ir = bust_realloc(r->item_ref, (size_t)cap * sizeof(u32));
	if (ir) {
		r->item_ref = ir;
	}
	u32 *const nk = bust_realloc(r->sort_keys, (size_t)cap * 4 * sizeof(u32));
	if (nk) {
		r->sort_keys = nk;
	}
	if (!kb || !ir || !nk) {
		return false;
	}
	r->item_cap = cap;
	return true;
}

/* A sort key (0x10000 less the sort depth: a larger key is nearer) as an integer in the float's order. */
static inline u32 key_bits_of(f32 const key)
{
	u32 bits;
	memcpy(&bits, &key, sizeof bits);
	return bits & 0x80000000u ? ~bits : bits | 0x80000000u;
}

void bust_gfx_set_clip_y(bust_renderer *const r, int const y0, int const y1)
{
	if (r) {
		r->clip_y0 = (f32)y0;
		r->clip_y1 = (f32)(y1 > y0 ? y1 : y0);
	}
}

void bust_gfx_set_clip_x(bust_renderer *const r, int const x0, int const x1)
{
	if (r) {
		r->clip_x0 = (f32)x0;
		r->clip_x1 = (f32)(x1 > x0 ? x1 : x0);
	}
}

/* Corner `k` of `p` moved along its edge to the corner `o` by `t` (0 stays, 1 is o's). */
static void corner_lerp(bust_poly *const p, bust_poly const *const s, int const k, int const o, f32 const t)
{
	f32 const a = 1.0f - t;
	p->x[k] = s->x[k] * a + s->x[o] * t;
	p->y[k] = s->y[k] * a + s->y[o] * t;
	p->u[k] = s->u[k] * a + s->u[o] * t;
	p->v[k] = s->v[k] * a + s->v[o] * t;
	p->vz[k] = s->vz[k] * a + s->vz[o] * t;
	p->zdist[k] = s->zdist[k] * a + s->zdist[o] * t;
	p->r[k] = (u8)((f32)s->r[k] * a + (f32)s->r[o] * t + 0.5f);
	p->g[k] = (u8)((f32)s->g[k] * a + (f32)s->g[o] * t + 0.5f);
	p->b[k] = (u8)((f32)s->b[k] * a + (f32)s->b[o] * t + 0.5f);
	p->depth[k] = (s32)((f32)s->depth[k] * a + (f32)s->depth[o] * t);
}

/* `p` cut to the clip band into `out`: false when nothing of it is in the band. A quad of a level top and bottom (bust_poly_quad's
 * corners: 0 1 on one line, 3 2 on the other) is cut exactly; any other shape is kept whole when it touches the band. */
static bool clip_y(bust_renderer const *const r, bust_poly const *const p, bust_poly *const out)
{
	f32 lo = p->y[0], hi = p->y[0];
	for (int i = 1; i < p->nverts; i++) {
		lo = p->y[i] < lo ? p->y[i] : lo;
		hi = p->y[i] > hi ? p->y[i] : hi;
	}
	if (hi <= r->clip_y0 || lo >= r->clip_y1) {
		return false;
	}
	*out = *p;
	if ((lo >= r->clip_y0 && hi <= r->clip_y1) || p->nverts != 4 || p->y[0] != p->y[1] || p->y[2] != p->y[3] || p->y[0] == p->y[3]) {
		return true;
	}
	f32 const ya = p->y[0], yb = p->y[3];
	f32 const ca = ya < r->clip_y0 ? r->clip_y0 : ya > r->clip_y1 ? r->clip_y1 : ya, cb = yb < r->clip_y0 ? r->clip_y0 : yb > r->clip_y1 ? r->clip_y1 : yb;
	f32 const ta = (ca - ya) / (yb - ya), tb = (yb - cb) / (yb - ya);
	static int const edge[2][2] = { { 0, 3 }, { 1, 2 } };
	for (int e = 0; e < 2; e++) {
		corner_lerp(out, p, edge[e][0], edge[e][1], ta);
		corner_lerp(out, p, edge[e][1], edge[e][0], tb);
	}
	return true;
}

/* `p` cut to the clip's columns into `out`: false when nothing of it is in them. A quad of upright sides (bust_poly_quad's
 * corners: 0 3 on one side, 1 2 on the other) is cut exactly; any other shape is kept whole when it touches them. */
static bool clip_x(bust_renderer const *const r, bust_poly const *const p, bust_poly *const out)
{
	f32 lo = p->x[0], hi = p->x[0];
	for (int i = 1; i < p->nverts; i++) {
		lo = p->x[i] < lo ? p->x[i] : lo;
		hi = p->x[i] > hi ? p->x[i] : hi;
	}
	if (hi <= r->clip_x0 || lo >= r->clip_x1) {
		return false;
	}
	*out = *p;
	if ((lo >= r->clip_x0 && hi <= r->clip_x1) || p->nverts != 4 || p->x[0] != p->x[3] || p->x[1] != p->x[2] || p->x[0] == p->x[1]) {
		return true;
	}
	f32 const xa = p->x[0], xb = p->x[1];
	f32 const ca = xa < r->clip_x0 ? r->clip_x0 : xa > r->clip_x1 ? r->clip_x1 : xa, cb = xb < r->clip_x0 ? r->clip_x0 : xb > r->clip_x1 ? r->clip_x1 : xb;
	f32 const ta = (ca - xa) / (xb - xa), tb = (xb - cb) / (xb - xa);
	static int const edge[2][2] = { { 0, 1 }, { 3, 2 } };
	for (int e = 0; e < 2; e++) {
		corner_lerp(out, p, edge[e][0], edge[e][1], ta);
		corner_lerp(out, p, edge[e][1], edge[e][0], tb);
	}
	return true;
}

void bust_gfx_submit(bust_renderer *const r, bust_poly const *const p) { submit(r, p, false); }
void bust_gfx_submit_front(bust_renderer *const r, bust_poly const *const p) { submit(r, p, true); }

static void submit(bust_renderer *const r, bust_poly const *p, bool const tested)
{
	if (p->texture && p->texture <= r->tex_count && r->tex[p->texture - 1].row_cells) {
		f32 u0 = p->u[0], u1 = u0, v0 = p->v[0], v1 = v0;
		for (int i = 1; i < p->nverts; i++) {
			u0 = p->u[i] < u0 ? p->u[i] : u0;
			u1 = p->u[i] > u1 ? p->u[i] : u1;
			v0 = p->v[i] < v0 ? p->v[i] : v0;
			v1 = p->v[i] > v1 ? p->v[i] : v1;
		}
		row_use(r, p->texture, p->clut_row, u0, v0, u1, v1);
	}
	if (!r || !p) {
		return;
	}
	if (p->nverts < 3 || p->nverts > 4) {
		return;
	}
	bust_poly cut, cut_x;
	if (r->clip_y1 > r->clip_y0) {
		if (!clip_y(r, p, &cut)) {
			return;
		}
		p = &cut;
	}
	if (r->clip_x1 > r->clip_x0) {
		if (!clip_x(r, p, &cut_x)) {
			return;
		}
		p = &cut_x;
	}
	if (r->screen) {
		if (gpu(r) && (r->screen_sx != 1.0f || r->screen_sy != 1.0f)) {
			bust_poly in = *p;
			for (int i = 0; i < in.nverts; i++) {
				in.x[i] *= r->screen_sx;
				in.y[i] *= r->screen_sy;
			}
			bust_gpu_layer_poly(r->gpu, &r->gpu->f.screen_st, &in);
		} else if (gpu(r)) {
			bust_gpu_layer_poly(r->gpu, &r->gpu->f.screen_st, p);
		}
		return;
	}
	if (r->flat_on && p->texture == BUST_GFX_FRAME_TEXTURE) {
		return;   /* the layer has no last frame of its own */
	}
	if (r->ended) {
		/* the frame is drawn: a polygon now would only be discarded by the next begin (a rectangle still goes over) */
		if (!r->late_polys++) {
			bust_warnf("gfx: a polygon submitted after the frame's end is dropped (bust_gfx_late_polys)\n");
		}
		return;
	}
	if (bust_gfx_poly_dump) {
		FILE *f = (FILE *)bust_gfx_poly_dump;
		f64 area = 0;
		for (int i = 0; i < p->nverts; i++) {
			int j = (i + 1) % p->nverts; area += (f64)p->x[i] * p->y[j] - (f64)p->x[j] * p->y[i];
		}
		int const culled = !p->double_sided && (p->cull_cw ? area <= 0 : area >= 0);   /* bust_gfx_end's back-face test */
		fprintf(f, "P %u %u %d %d", p->texture, p->clut_row, (int)p->blend, p->nverts);
		for (int i = 0; i < p->nverts; i++) {
			fprintf(f, " %.2f %.2f %.1f %.1f %02x%02x%02x", p->x[i], p->y[i], p->u[i], p->v[i], p->r[i], p->g[i], p->b[i]);
		}
		fprintf(f, " %d %d %d %d %d %d %d %d %d %d %d\n", (int)p->depth[0], culled, bust_gfx_dump_tag, bust_gfx_dump_face[0], bust_gfx_dump_face[1],
			bust_gfx_dump_face[2], bust_gfx_dump_col[0], bust_gfx_dump_col[1], bust_gfx_dump_col[2], bust_gfx_dump_col[3],
			p->sort_set ? (int)lroundf(p->sort_depth * 3.0f) : -1);   /* the sort key x 3 (the OT bucket for a mesh face) */   /* the sort key (scene.c: the two bucket corners' mean), -1 the corners' mean */
	}
	/* The PS1 GPU does not draw a polygon whose vertices are more than 1023
	 * apart horizontally or 511 vertically. The original has no near-plane
	 * clip (the GTE saturates a vertex behind the camera), so this rule is
	 * what removes the polygons that straddle the camera. */
	f32 minx, maxx, miny, maxy;
	poly_bounds(p, &minx, &maxx, &miny, &maxy);
	/* The limit is the GPU's, applied to the polygon as submitted: in the
	 * drawing space, which is the console's own units. */
	if (maxx - minx > 1023 || maxy - miny > 511) {
		return;
	}
	/* A back face goes no further (bust_gfx_culled): before the polygon is copied, keyed and sorted for nothing (a third
	 * of a battle frame's). */
	if (!tested && bust_gfx_culled(r, p)) {
		return;
	}
	/* the draw group's box (gfx.h bust_gfx_measured): the polygons the frame draws */
	if (r->group >= 0 && !r->unmeasured) {
		bust_gfx_measure *const m = &r->meas[r->group];
		for (int i = 0; i < p->nverts; i++) {
			if (!m->count && !i) {
				m->x0 = m->x1 = p->x[0]; m->y0 = m->y1 = p->y[0];
			}
			if (p->x[i] < m->x0) {
				m->x0 = p->x[i];
			}
			if (p->x[i] > m->x1) {
				m->x1 = p->x[i];
			}
			if (p->y[i] < m->y0) {
				m->y0 = p->y[i];
			}
			if (p->y[i] > m->y1) {
				m->y1 = p->y[i];
			}
			f32 const x = p->x[i], y = p->y[i];
			if (x > -1e6f && x < 1e6f && y > -1e6f && y < 1e6f && x == (f32)(s32)x && y == (f32)(s32)y) {
				r->meas_whole[r->group][0] += (s32)x;
				r->meas_whole[r->group][1] += (s32)y;
			} else {
				m->sx += x;
				m->sy += y;
			}
		}
		m->count += p->nverts;
	}
	if (r->measure_only) {
		return;
	}
	/* A polygon wholly past one edge of the drawing space covers no pixel: it goes no further (a fifth to a third of a
	 * battle's, the stage's parts behind the picture's edges; the dump and the groups' boxes above still have it). One that
	 * shows the last frame stays: it is what has the frame kept for the next (HIRO's screen, out of the picture for a
	 * while, would come back showing an old frame). */
	if (p->texture != BUST_GFX_FRAME_TEXTURE) {
		f32 const top = (f32)r->view_y0;
		if (maxx < 0.0f || maxy < top || minx > (f32)bust_gfx_width(r) || miny > top + (f32)bust_gfx_height(r)) {
			return;
		}
	}
	if (r->ent_count == r->ent_cap) {
		u32 cap = r->ent_cap ? r->ent_cap * 2 : 256;
		gfx_entry *n = bust_realloc(r->ents, cap * sizeof(gfx_entry));
		if (!n) {
			return;
		}
		r->ents = n;
		r->ent_cap = cap;
	}
	if (!items_reserve(r, 1)) {
		return;
	}
	gfx_entry *const e = &r->ents[r->ent_count];
	e->p = *p;
	e->scene = r->scene_on ? scene_part(r) : 0;
	e->flat = r->flat_on;
	e->twod = r->twod_on;
	e->p.no_depth = false;
	if (e->flat) {   /* kept in the drawing space: the layer's size is not the frame's */
		for (int i = 0; i < p->nverts; i++) {
			e->p.y[i] = p->y[i] - (f32)r->view_y0;
		}
	} else if (r->viewed) {
		/* Not rounded: a vertex that is not on a console pixel keeps the
		 * part of a pixel it has. The original's integers, scaled, are as
		 * exact as they were. */
		f32 const sx = r->vsx, sy = r->vsy;
		for (int i = 0; i < p->nverts; i++) {
			e->p.x[i] = p->x[i] * sx;
			e->p.y[i] = (p->y[i] - (f32)r->view_y0) * sy;
		}
	}
	e->seq = r->ent_count;
	/* The sort key: the average of the vertices' depths, inverted, so that
	 * a larger key is nearer.
	 *
	 * The original's ordering table buckets on a sum of two vertices'
	 * depths, shifted right by 3, and the hardware walks the buckets from
	 * the far end to the near one. The same numbers inverted give the
	 * same order. */
	/* in single precision, to the float the doubles gave: a mean of depths is an integer a double holds exactly, so its
	 * key was rounded once, at the float, as the integer's conversion rounds it; and a difference of two floats made
	 * in doubles (53 bits, past twice a float's 24 and two more) and then cut to a float is the float difference */
	f32 key;
	if (p->sort_set) {
		key = 65536.0f - p->sort_depth;
	} else {
		s64 sum = 0;
		for (int i = 0; i < p->nverts; i++) {
			sum += p->depth[i];
		}
		/* a sum within 32 bits (any the console's depths make) is divided in 32: a 32-bit processor divides 64 in software */
		bool const narrow = sum > -0x40000000 && sum < 0x40000000;
		key = narrow ? (f32)(0x10000 - (s32)sum / p->nverts) : (f32)(0x10000 - sum / p->nverts);
	}
	r->key_bits[r->item_count] = key_bits_of(key);
	r->item_ref[r->item_count++] = r->ent_count++;
}

/* The polygons' entries moved into the item order `order` (item_count of them), as the software bands walk them. The
 * second buffer is made at the first gather: a GPU back end reads the entries through the order and never gathers. */
static bool gather_entries(bust_renderer *const r, u32 const *order)
{
	if (r->sorted_cap < r->ent_cap) {
		gfx_entry *const ns = bust_realloc(r->ents_sorted, r->ent_cap * sizeof(gfx_entry));
		if (!ns) {
			return false;
		}
		r->ents_sorted = ns;
		r->sorted_cap = r->ent_cap;
	}
	for (u32 i = 0; i < r->item_count; i++) {
		r->ents_sorted[i] = r->ents[r->item_ref[order[i]]];
	}
	gfx_entry *const t = r->ents; r->ents = r->ents_sorted; r->ents_sorted = t;
	return true;
}

/* The items in key order, ties in submission order (a stable sort from the submission order: the qsort's comparison of
 * key then seq). An LSD radix sort on the key's bits (as an ordered integer): one pass counts all four digits, a digit
 * every key shares is skipped. The first pass that moves anything reads the keys where they are and writes (key, index)
 * pairs, the last one writes the indices alone. Returns the order as item indices (NULL: keep the submission order).
 * `gather` moves the polygons' entries into that order (the software bands walk them in turn; no mesh face is among
 * them there); the GPU path reads them through the indices, which saves copying the 200-byte entries (on a weak phone
 * CPU the copy was a third of the sort). */
static u32 const *sort_entries(bust_renderer *const r, bool const gather)
{
	u32 const n = r->item_count;
	if (n < 2) {
		return NULL;
	}
	if (!r->sort_keys || !r->key_bits) {
		return NULL;
	}
	u32 *ka = r->sort_keys, *kb = ka + 2 * (size_t)r->item_cap;   /* (key, index) pairs, or the indices */
	u32 const *const key = r->key_bits;
	u32 count[4][257];
	memset(count, 0, sizeof count);
	for (u32 i = 0; i < n; i++) {
		u32 const bits = key[i];
		count[0][(bits & 0xff) + 1]++;
		count[1][((bits >> 8) & 0xff) + 1]++;
		count[2][((bits >> 16) & 0xff) + 1]++;
		count[3][(bits >> 24) + 1]++;
	}
	int pass[4], passes = 0;
	for (int p = 0; p < 4; p++) {
		if (count[p][((key[0] >> (p * 8)) & 0xff) + 1] != n) {
			pass[passes++] = p;   /* else every key has this digit */
		}
	}
	if (!passes) {
		for (u32 i = 0; i < n; i++) {
			kb[i] = i;
		}
	}
	for (int k = 0; k < passes; k++) {
		int const shift = pass[k] * 8;
		bool const first = k == 0, last = k == passes - 1;
		u32 *const c = count[pass[k]];
		for (int d = 0; d < 256; d++) {
			c[d + 1] += c[d];
		}
		if (first && last) {
			for (u32 i = 0; i < n; i++) {
				kb[c[(key[i] >> shift) & 0xff]++] = i;
			}
		} else if (first) {
			for (u32 i = 0; i < n; i++) {
				u32 const o = c[(key[i] >> shift) & 0xff]++;
				kb[2 * o] = key[i];
				kb[2 * o + 1] = i;
			}
		} else if (last) {
			for (u32 i = 0; i < n; i++) {
				kb[c[(ka[2 * i] >> shift) & 0xff]++] = ka[2 * i + 1];
			}
		} else {
			for (u32 i = 0; i < n; i++) {
				u32 const o = c[(ka[2 * i] >> shift) & 0xff]++;
				kb[2 * o] = ka[2 * i];
				kb[2 * o + 1] = ka[2 * i + 1];
			}
		}
		u32 *const t = ka; ka = kb; kb = t;
	}
	if (!passes) {
		ka = kb;
	}
	if (!gather) {
		return ka;
	}
	return gather_entries(r, ka) ? NULL : ka;
}

/* An item of an unsorted frame painted after the opaque ones: a semi-transparent polygon or mesh face (not a 2D part's). */
static bool item_blended(bust_renderer const *const r, u32 const ref)
{
	if (ref & MESH_REF) {
		return r->mp && r->mp->f[ref & ~MESH_REF].blend != BUST_BLEND_OPAQUE;
	}
	gfx_entry const *const e = &r->ents[ref];
	return !e->twod && !e->flat && e->p.blend != BUST_BLEND_OPAQUE;
}

/* An unsorted frame's order (the whole depth buffer): the opaque 3D items as they were submitted, then the
 * semi-transparent ones far to near (the back ends test them without writing the depth, so each blends over what lies
 * behind it, another such polygon included: HIRO's beams), then the 2D parts' polygons (gfx_entry.twod) in the sort's
 * order, marked to be painted untested (bust_poly.no_depth). NULL when the frame has neither: the submission order as it
 * is. `gather` moves the entries into that order (the software bands), and the order is then theirs. */
static u32 const *twod_last(bust_renderer *const r, bool const gather)
{
	u32 const n = r->item_count;
	u32 later = 0;
	for (u32 i = 0; i < n; i++) {
		u32 const ref = r->item_ref[i];
		if (item_blended(r, ref) || (!(ref & MESH_REF) && r->ents[ref].twod && !r->ents[ref].flat)) {
			later++;
		}
	}
	if (!later || !r->sort_keys) {
		return NULL;
	}
	u32 const *const so = sort_entries(r, false);
	/* the result beside the sort's indices, in the pair array's other half (2n words each: n are the indices) */
	u32 *const out = so ? (u32 *)so + n : r->sort_keys, k = 0;
	for (u32 i = 0; i < n; i++) {
		u32 const ref = r->item_ref[i];
		if (!item_blended(r, ref) && ((ref & MESH_REF) || !r->ents[ref].twod || r->ents[ref].flat)) {
			out[k++] = i;
		}
	}
	for (u32 i = 0; i < n; i++) {
		u32 const it = so ? so[i] : i;
		if (item_blended(r, r->item_ref[it])) {
			out[k++] = it;
		}
	}
	for (u32 i = 0; i < n; i++) {
		u32 const it = so ? so[i] : i, ref = r->item_ref[it];
		if ((ref & MESH_REF) || !r->ents[ref].twod || r->ents[ref].flat) {
			continue;
		}
		r->ents[ref].p.no_depth = true;
		out[k++] = it;
	}
	if (!gather) {
		return out;
	}
	return gather_entries(r, out) ? NULL : out;
}

/* ── the GPU meshes ────────────────────────────────────────────────────────── */

int bust_gfx_max_frame(bust_renderer const *const r)
{
	if (!r) {
		return 0;
	}
	if (r->gl) {
		return bust_gl_max_frame(r->gl);
	}
#ifdef BUST_VULKAN
	if (r->vk) {
		return bust_vk_max_frame(r->vk);
	}
#endif
	return 0;
}

bool bust_gfx_mesh_capable(bust_renderer const *const r)
{
	if (!r) {
		return false;
	}
	if (r->gl) {
		return bust_gl_mesh_capable(r->gl);
	}
#ifdef BUST_VULKAN
	if (r->vk) {
		return bust_vk_mesh_capable(r->vk);
	}
#endif
	return bust_gfx_mesh_soft(r);
}

bool bust_gfx_mesh_soft(bust_renderer const *const r)
{
	/* BUST_FF_MESH=0: the pipeline's meshes stay the scene's polygons (a comparison's other side) */
	static int off = -1;
	if (off < 0) {
		char const *const e = getenv("BUST_FF_MESH");
		off = e && *e == '0';
	}
	return r && r->ff && !off;
}

u32 bust_gfx_mesh_epoch(bust_renderer const *const r) { return r ? r->mesh_epoch : 0; }
u32 bust_gfx_frame(bust_renderer const *const r) { return r ? r->frame_serial : 0; }
int bust_gfx_mesh_drawn(bust_renderer const *const r) { return r ? r->mesh_drawn : 0; }

void bust_gfx_set_mesh_skip(bust_renderer *const r, bool const on)
{
	if (r) {
		r->mesh_skip_off = !on;
	}
}

int bust_gfx_mesh_skipped(bust_renderer const *const r) { return r ? r->mesh_skipped : 0; }

int bust_gfx_texture_slots(bust_renderer const *const r) { return r ? (int)r->tex_count : 0; }

void bust_gfx_mesh_reset(bust_renderer *r)
{
	if (!r) {
		return;
	}
	r->mesh_epoch++;
	VK_CALL(bust_vk_mesh_records(r->vk, NULL, 0, 0, 0));   /* it holds pointers into the pool until its frame's end */
	if (!r->mp) {
		return;
	}
	for (int i = 0; i < r->mp->meshes; i++) {
		bust_mchip_destroy(r->ff, r->mp->m[i].chip);
		r->mp->m[i].chip = NULL;
		bust_msoft_destroy(r->mp->m[i].soft);
		r->mp->m[i].soft = NULL;
	}
	r->mp->faces = r->mp->meshes = r->mp->nodes = 0;
	r->mp->dirty0 = r->mp->dirty1 = 0;
	r->mp->used = false;
	/* the frame's faces of the meshes that are gone */
	u32 n = 0;
	for (u32 i = 0; i < r->item_count; i++) {
		if (!(r->item_ref[i] & MESH_REF)) {
			r->item_ref[n] = r->item_ref[i]; r->key_bits[n++] = r->key_bits[i];
		}
	}
	r->item_count = n;
}

/* The pool's arrays, which an empty pool need not hold. */
static void mesh_pool_arrays_free(mesh_pool *const mp)
{
	bust_free(mp->v); bust_free(mp->f); bust_free(mp->kept_at); bust_free(mp->kept_shaded); bust_free(mp->ff_key);
	mp->v = NULL; mp->f = NULL; mp->kept_at = NULL; mp->kept_shaded = NULL; mp->ff_key = NULL;
	mp->face_cap = 0;
}

void bust_gfx_mesh_trim(bust_renderer *const r)
{
	if (r && r->mp && !r->mp->faces) {
		mesh_pool_arrays_free(r->mp);
	}
}

static u32 mesh_layout(bust_renderer const *r) { return gpu(r) ? r->gpu->atlas.layout : 0; }

/* A mesh face's material under the fixed-function pipeline in one word: the texture's id, the palette row, the blend,
 * whether the frame dithers it (set when its corners are made) and, apart from the material, whether it is a quad. The
 * faces that follow each other in the frame's order with one material are one run (bust_gfx_end). */
enum {
	FF_KEY_ROW = 16, FF_KEY_BLEND = 27,
	FF_KEY_SHADED = 0x40000000u, FF_KEY_QUAD = 0x80000000u,
	FF_KEY_MATERIAL = 0x7fffffffu,
	FF_KEY_NONE = 0xffffffffu   /* no blend is 7: the texture or the row is past its bits */
};

static u32 ff_key(pool_face const *const pf)
{
	u32 const row = pf->row < 0 ? 0u : (u32)pf->row;
	if (pf->texture >= 0x10000u || row >= 0x800u || pf->blend >= 7) {
		return FF_KEY_NONE;
	}
	return pf->texture | row << FF_KEY_ROW | (u32)pf->blend << FF_KEY_BLEND | (pf->nverts == 4 ? FF_KEY_QUAD : 0);
}

/* The faces [f0, f1): each one's texture as the back end addresses it now, written into its record. A face whose
 * record changed is marked for the upload. */
static void mesh_place(bust_renderer *r, int const f0, int const f1)
{
	mesh_pool *const mp = r->mp;
	if (r->ff) {   /* the pipeline's driver addresses a texture by its id: no place to write, the material's word alone */
		for (int i = f0; i < f1; i++) {
			mp->ff_key[i] = ff_key(&mp->f[i]);
		}
		return;
	}
	for (int i = f0; i < f1; i++) {
		pool_face *pf = &mp->f[i];
		u16 tex[4] = { 0, 0, 0, 0 }, pal[4] = { 0, 0, 0, 0 };
		pf->dead = !gpu(r) || !bust_gpu_frame_mesh_place(&r->gpu->f, bust_gpu_tex_of(r->gpu, pf->texture), pf, mp->v[i].uv, mp->v[i].row, tex, pal);
		pal[3] = 1;   /* the 3D scene's (a shader effect's shade stage applies) */
		bust_mesh_rec *const v = &mp->v[i];
		if (!memcmp(v->tex, tex, sizeof tex) && !memcmp(v->pal, pal, sizeof pal)) {
			continue;
		}
		memcpy(v->tex, tex, sizeof tex);
		memcpy(v->pal, pal, sizeof pal);
		if (mp->dirty1 <= mp->dirty0) {
			mp->dirty0 = i; mp->dirty1 = i + 1;
		} else {
			if (i < mp->dirty0) {
				mp->dirty0 = i;
			}
			if (i + 1 > mp->dirty1) {
				mp->dirty1 = i + 1;
			}
		}
	}
}

/* Whether the meshes a chip can order go to one that transforms them itself (mesh_chip.h): under the fixed-function
 * pipeline, where its driver can (ff.h). Those are the meshes whose faces are all tested for the depth (the dancers',
 * the companions'), the layers (a floor, a shadow) and a stage's (bust_mesh_gface.chip). */
static bool chip_meshes(bust_renderer const *const r)
{
	return r->ff && bust_ff_mesh_capable(r->ff);
}

bool bust_gfx_mesh_layers(bust_renderer const *const r) { return r && chip_meshes(r); }

bool bust_gfx_mesh_layer(bust_renderer const *const r, int const mesh)
{
	return r && r->mp && mesh >= 1 && mesh <= r->mp->meshes && r->mp->m[mesh - 1].chip && r->mp->m[mesh - 1].layer;
}

static bust_mchip_face chip_face_of(pool_face const *const pf)
{
	return (bust_mchip_face){ pf->texture, (s16)(pf->texture ? pf->row : 0), pf->blend, pf->zgroup, pf->mask };
}

/* The mesh just made as the chip's own (records `o`, their tables `soft`), or NULL: not asked for, or it cannot be.
 * `*layer`: it is one. */
static bust_mchip *chip_mesh(bust_renderer *const r, bust_mesh_rec const *const o, bust_mesh_gface const *const faces, int const nfaces,
	bust_msoft const *const soft, bool *const layer)
{
	bool tested = chip_meshes(r), layered = tested;
	for (int i = 0; i < nfaces; i++) {
		tested = tested && (faces[i].zgroup || faces[i].chip);
		layered = layered && faces[i].layer && !faces[i].zgroup;
	}
	*layer = layered;
	if (!tested && !layered) {
		return NULL;
	}
	bust_mchip_face *const cf = bust_alloc((size_t)nfaces * sizeof *cf);
	if (!cf) {
		return NULL;
	}
	for (int i = 0; i < nfaces; i++) {
		cf[i] = (bust_mchip_face){ faces[i].texture, (s16)(faces[i].texture ? o[i].row : 0), faces[i].blend, faces[i].zgroup, layered && faces[i].mask };
	}
	bust_mchip *const c = bust_mchip_create(r->ff, soft, o, cf, nfaces);
	bust_free(cf);
	if (c && nfaces > 0 && faces[0].chip) {
		(void)bust_mchip_hand_back(c, r->ff, o);   /* without it the chip draws what it can of every face */
	}
	return c;
}

static bust_texture const *chip_texture(void *const ctx, u32 const id)
{
	return tex_drawn(ctx, id);
}

/* The depth a chip tests a polygon at (ff.h bust_ff_depth) from its key in the frame's order (key_bits_of: 0x10000 less
 * the sort depth, a unit of which is 4096 / 341 of distance). */
static f32 chip_depth_of(u32 const bits)
{
	u32 const raw = bits & 0x80000000u ? bits & 0x7fffffffu : ~bits;
	f32 key;
	memcpy(&key, &raw, sizeof key);
	return bust_ff_depth((65536.0f - key) * (4096.0f / 341.0f));
}

int bust_gfx_mesh_create(bust_renderer *const r, bust_mesh_rec const *const v, bust_mesh_gface const *const faces, int const nfaces, int const nodes)
{
	if (!r || !v || !faces || nfaces <= 0 || nodes <= 0 || !bust_gfx_mesh_capable(r)) {
		return 0;
	}
	if (!r->mp) {
		r->mp = bust_calloc(1, sizeof(mesh_pool));
		if (!r->mp) {
			return 0;
		}
		r->mp->layout = mesh_layout(r);
	}
	mesh_pool *const mp = r->mp;
	if (!mp->faces) {
		mp->layout = mesh_layout(r);
	}
	if (mp->meshes == BUST_MESH_MAX || mp->nodes + nodes > BUST_MESH_NODES_MAX) {
		return 0;
	}
	if (mp->faces + nfaces > mp->face_cap) {
		/* to the faces held and little past them: a round makes a handful of meshes once, and what a doubling leaves
		 * unused (a record is 128 bytes) is held for the whole round. In steps, so that the next round's few faces more
		 * find the room there; and an empty pool's arrays are let go before the larger ones are asked for, not copied
		 * beside them (0.6 MB twice over, which left the heap a hole no later block filled) */
		enum { STEP = 512 };
		int const cap = (mp->faces + nfaces + STEP - 1) / STEP * STEP;
		if (!mp->faces) {
			mesh_pool_arrays_free(mp);
		}
		bust_mesh_rec *const nv = bust_realloc(mp->v, (size_t)cap * sizeof *nv);
		if (nv) {
			mp->v = nv;
		}
		pool_face *const nf = bust_realloc(mp->f, (size_t)cap * sizeof *nf);
		if (nf) {
			mp->f = nf;
		}
		if (!nv || !nf) {
			return 0;
		}
		if (r->ff) {
			int *const na = bust_realloc(mp->kept_at, (size_t)cap * sizeof *na);
			if (na) {
				mp->kept_at = na;
			}
			u8 *const ns = bust_realloc(mp->kept_shaded, (size_t)cap);
			if (ns) {
				mp->kept_shaded = ns;
			}
			u32 *const nk = bust_realloc(mp->ff_key, (size_t)cap * sizeof *nk);
			if (nk) {
				mp->ff_key = nk;
			}
			if (!na || !ns || !nk) {
				return 0;
			}
		}
		mp->face_cap = cap;
	}
	pool_mesh *const m = &mp->m[mp->meshes];
	m->face0 = mp->faces;
	m->faces = nfaces;
	m->node0 = mp->nodes;
	m->nodes = nodes;
	bust_mesh_rec *const o = &mp->v[m->face0];
	memcpy(o, v, (size_t)nfaces * sizeof *o);
	for (int i = 0; i < nfaces; i++) {
		pool_face *const pf = &mp->f[m->face0 + i];
		memset(pf, 0, sizeof *pf);
		pf->texture = faces[i].texture;
		pf->mesh = (u8)mp->meshes;
		pf->row = v[i].row;
		pf->texels_ver = 0;
		pf->blend = faces[i].blend;
		pf->nverts = faces[i].nverts == 3 ? 3 : 4;
		pf->zgroup = faces[i].zgroup;
		bust_mesh_rec *const c = &o[i];
		for (int q = 0; q < 4; q++) {
			c->pos[q][3] = (s16)(c->pos[q][3] + m->node0);   /* the nodes as the frame's blocks number them */
		}
		for (int q = 0; q < 4; q++) {
			c->nrm[q][3] = (s16)(c->nrm[q][3] + m->node0);
		}
		c->node = (s16)(c->node + m->node0);
		c->nverts = pf->nverts;
		if (!pf->texture) {   /* the neutral texel is read where its corners name it (gpu_draw.h BUST_GPU_INSIDE) */
			memset(c->uv, 0, sizeof c->uv);
		}
		memset(c->pad, 0, sizeof c->pad);
		memset(c->tex, 0xff, sizeof c->tex);   /* no place yet: mesh_place writes and marks it */
	}
	m->soft = NULL;
	m->chip = NULL;
	m->layer = false;
	if (r->ff) {
		m->soft = bust_msoft_create(o, faces, nfaces, m->node0, nodes);
		if (!m->soft) {
			return 0;
		}
		bool layer = false;
		m->chip = chip_mesh(r, o, faces, nfaces, m->soft, &layer);
		m->layer = m->chip && layer;
		for (int i = 0; i < nfaces && m->layer; i++) {
			mp->f[m->face0 + i].mask = faces[i].mask;
		}
	}
	mp->faces += nfaces;
	mp->nodes += nodes;
	mp->texels_seen = 0;
	mesh_place(r, m->face0, m->face0 + nfaces);
	return ++mp->meshes;
}

void bust_gfx_mesh_frame(bust_renderer *const r, int const mesh, bust_mesh_frame const *const f, bust_mesh_node const *const node)
{
	if (!r || !r->mp || mesh < 1 || mesh > r->mp->meshes || !f || !node) {
		return;
	}
	mesh_pool *const mp = r->mp;
	pool_mesh const *const m = &mp->m[mesh - 1];
	for (int n = 0; n < m->nodes; n++) {
		bust_mesh_node const *const in = &node[n];
		memcpy(mp->node_m[m->node0 + n], in->m, sizeof in->m);
		s32 (*l)[4] = mp->node_l[m->node0 + n];
		for (int i = 0; i < 3; i++) {
			for (int j = 0; j < 3; j++) {
				l[i][j] = in->llm[i][j];
			}
		}
		l[0][3] = in->ir0;
		l[1][3] = in->hide ? 1 : 0;
		l[2][3] = mesh - 1;
	}
	s32 (*mi)[4] = mp->mesh_i[mesh - 1];
	for (int i = 0; i < 3; i++) {
		for (int j = 0; j < 3; j++) {
			mi[i][j] = f->lcm[i][j];
		}
		mi[i][3] = f->bk[i];
	}
	mi[3][0] = f->kind;
	if (f->kind != 1) {
		mp->floats = true;
	}
	mi[3][1] = f->h;
	mi[3][2] = f->lit ? 1 : 0;
	mi[3][3] = f->light_model;
	f32 (*mf)[4] = mp->mesh_f[mesh - 1];
	mf[0][0] = r->vsx;
	mf[0][1] = r->vsy;
	mf[0][2] = (f32)r->view_y0;
	mf[0][3] = (f32)f->x_shift;
	mf[1][0] = f->near;
	mf[1][1] = (f32)(f->colour[0] | f->colour[1] << 8 | f->colour[2] << 16);
	int const part = r->scene_on ? scene_part(r) : BUST_PART_STAGE;
	mf[1][2] = (f32)part;   /* mesh.vert's vScene */
	/* the part's outline: under the scene's depth with the float transform alone (the hull's faces are tested as the
	 * part's own are, pushed out in the view's space) */
	f32 const ow = r->outline_on && r->scene_on && r->depth_mode == BUST_DEPTH_SCENE && f->kind != 1 && part <= BUST_PART_EFFECTS
		? r->outline_w[part] : 0.0f;
	mf[1][3] = r->outline_marks ? (192.0f + 4.0f * (f32)part) / 255.0f : 1.0f;
	mf[2][0] = r->outline_rgb[0]; mf[2][1] = r->outline_rgb[1]; mf[2][2] = r->outline_rgb[2];
	mf[2][3] = ow;
	mp->m[mesh - 1].hull = ow > 0.0f;
	if (m->soft) {
		bust_msoft_frame sf = { .node_m = (s32 const (*)[3][4])mp->node_m, .node_l = (s32 const (*)[3][4])mp->node_l, .lit = f->lit,
			.light_model = f->light_model, .h = f->h, .x_shift = f->x_shift,
			.colour = (u32)f->colour[0] | (u32)f->colour[1] << 8 | (u32)f->colour[2] << 16,
			.sx = r->viewed ? r->vsx : 1.0f, .sy = r->viewed ? r->vsy : 1.0f, .y0 = r->viewed ? (f32)r->view_y0 : 0.0f,
			.depths = chip_meshes(r), .deeper = f->deeper,
			.right = bust_gfx_width(r), .top = r->view_y0, .bottom = r->view_y0 + bust_gfx_height(r), .skip = !r->mesh_skip_off };
		memcpy(sf.lcm, f->lcm, sizeof sf.lcm);
		memcpy(sf.bk, f->bk, sizeof sf.bk);
		mp->visible_mesh = 0;
		if (m->chip) {
			bust_mchip_frame(m->chip, r->ff, m->soft, &mp->v[m->face0], &sf);
			return;
		}
		bust_msoft_begin(m->soft, &sf);
		r->mesh_skipped += bust_msoft_skipped(m->soft);
	}
}

void bust_gfx_set_outline(bust_renderer *const r, f32 const *const width, f32 const *const rgb, bool const marks)
{
	if (!r) {
		return;
	}
	r->outline_on = false;
	r->outline_marks = marks;
	for (int i = 0; i <= BUST_PART_EFFECTS; i++) {
		r->outline_w[i] = width && width[i] > 0.0f ? width[i] : 0.0f;
		r->outline_on = r->outline_on || r->outline_w[i] > 0.0f;
	}
	for (int i = 0; i < 3; i++) {
		r->outline_rgb[i] = rgb ? rgb[i] : 0.0f;
	}
	if (r->gl) {
		bust_gl_set_outline(r->gl, r->outline_on);
	}
	VK_CALL(bust_vk_set_outline(r->vk, r->outline_on));
}

void bust_gfx_mesh_rows(bust_renderer *const r, int const mesh, s16 const *const row)
{
	if (!r || !r->mp || mesh < 1 || mesh > r->mp->meshes || !row) {
		return;
	}
	mesh_pool *const mp = r->mp;
	pool_mesh const *const m = &mp->m[mesh - 1];
	for (int i = 0; i < m->faces; i++) {
		int const fi = m->face0 + i;
		if (mp->v[fi].row == row[i]) {
			continue;
		}
		mp->v[fi].row = row[i];
		mp->f[fi].row = row[i];
		if (m->chip) {
			bust_mchip_face const cf = chip_face_of(&mp->f[fi]);
			bust_mchip_face_set(m->chip, i, &cf);
		}
		mp->f[fi].texels_ver = 0;   /* the row's texels are others */
		mp->texels_seen = 0;
		if (mp->dirty1 <= mp->dirty0) {
			mp->dirty0 = fi; mp->dirty1 = fi + 1;
		} else {
			if (fi < mp->dirty0) {
				mp->dirty0 = fi;
			}
			if (fi + 1 > mp->dirty1) {
				mp->dirty1 = fi + 1;
			}
		}
		mesh_place(r, fi, fi + 1);   /* the store's view is the row's (gpu_draw.h bust_gpu_store) */
	}
}

/* The faces of `face` the frame draws of a mesh transformed here (bust_msoft_drawn), their places in `face` in kept[]; the
 * draw group's box takes them. Their count. */
static int soft_drawn(bust_renderer *const r, pool_mesh const *const m, u32 const *const face, int const n, u32 *const kept)
{
	bust_gfx_measure *const gm = r->group >= 0 && !r->unmeasured ? &r->meas[r->group] : NULL;
	bust_msoft_box box = { 0 };
	int const drawn = bust_msoft_drawn(m->soft, face, n, kept, gm ? &box : NULL);
	if (gm && box.corners) {
		f32 const x0 = (f32)box.x0, x1 = (f32)box.x1, y0 = (f32)box.y0, y1 = (f32)box.y1;
		gm->x0 = !gm->count || x0 < gm->x0 ? x0 : gm->x0; gm->x1 = !gm->count || x1 > gm->x1 ? x1 : gm->x1;
		gm->y0 = !gm->count || y0 < gm->y0 ? y0 : gm->y0; gm->y1 = !gm->count || y1 > gm->y1 ? y1 : gm->y1;
		r->meas_whole[r->group][0] += box.sum_x;
		r->meas_whole[r->group][1] += box.sum_y;
		gm->count += box.corners;
	}
	return drawn;
}

int bust_gfx_mesh_chip(bust_renderer const *const r, int const mesh, u32 const **const own)
{
	if (!r || !r->mp || mesh < 1 || mesh > r->mp->meshes || !r->mp->m[mesh - 1].chip) {
		return -1;
	}
	return bust_mchip_own(r->mp->m[mesh - 1].chip, own);
}

u16 const *bust_gfx_mesh_points_sz(bust_renderer const *const r, int const mesh)
{
	if (!r || !r->mp || mesh < 1 || mesh > r->mp->meshes || !r->mp->m[mesh - 1].soft || r->mp->m[mesh - 1].chip) {
		return NULL;
	}
	return bust_msoft_sz(r->mp->m[mesh - 1].soft);
}

int bust_gfx_mesh_face_point(bust_renderer const *const r, int const mesh, int const face, int const corner)
{
	if (!r || !r->mp || mesh < 1 || mesh > r->mp->meshes || !r->mp->m[mesh - 1].soft) {
		return -1;
	}
	return bust_msoft_face_point(r->mp->m[mesh - 1].soft, face, corner);
}

int bust_gfx_mesh_visible(bust_renderer *const r, int const mesh, u32 *const face, int const n)
{
	if (!r || !r->mp || mesh < 1 || mesh > r->mp->meshes || !face || n <= 0 || r->screen || r->flat_on) {
		return n;
	}
	mesh_pool *const mp = r->mp;
	pool_mesh const *const m = &mp->m[mesh - 1];
	if (m->chip) {   /* the chip orders the others itself: the faces drawn at their own turn alone take a place */
		int own = 0;
		for (int k = 0; k < n; k++) {
			if (face[k] < (u32)m->faces && bust_mchip_face_own(m->chip, (int)face[k])) {
				face[own++] = face[k];
			}
		}
		return own;
	}
	if (!m->soft || !items_reserve(r, (u32)n)) {
		return n;
	}
	u32 *const kept = &r->item_ref[r->item_count];   /* the room the faces' items take next */
	int const drawn = soft_drawn(r, m, face, n, kept);
	for (int k = 0; k < drawn; k++) {   /* kept[k] is never under k */
		face[k] = face[kept[k]];
	}
	mp->visible_mesh = mesh;
	mp->visible_n = drawn;
	return drawn;
}

/* Room for `n` handed-back faces. */
static bool hand_room(mesh_pool *const mp, int const n)
{
	if (n <= mp->hand_cap) {
		return true;
	}
	int const cap = n + 64;
	u32 *const face = bust_realloc(mp->hand_face, (size_t)cap * sizeof *face);
	if (face) {
		mp->hand_face = face;
	}
	f32 *const depth = bust_realloc(mp->hand_depth, (size_t)cap * sizeof *depth);
	if (depth) {
		mp->hand_depth = depth;
	}
	if (!face || !depth) {
		return false;
	}
	mp->hand_cap = cap;
	return true;
}

/* The faces of a mesh the processor transforms as the frame's items: `face`, `depth` and `zgroup` as
 * bust_gfx_mesh_faces takes them, `tested` when the list is the one bust_gfx_mesh_visible left; the items' keys and
 * references go to `kb` and `ir` (room for n, `ir` read as scratch first). Returns the items made. */
static u32 soft_items(bust_renderer *const r, pool_mesh const *const m, u32 const *const face, f32 const *const depth, u8 const *const zgroup,
	int const n, bool const tested, u32 *const kb, u32 *const ir)
{
	mesh_pool *const mp = r->mp;
	u32 k = 0;
	/* The faces the frame draws alone take a place in its order: a back face, one past the console's size or one
	 * wholly outside the picture goes no further, as a polygon of the scene's pass (bust_gfx_submit). The draw
	 * group's box takes the drawn ones' corners. */
	u32 const drawn = tested ? (u32)n : (u32)soft_drawn(r, m, face, n, ir);
	if (r->measure_only) {
		return 0;
	}
	/* the drawn faces' corners, made now and kept by the pipeline: the sorted walk names them */
	bool const dithers = r->ps1_colour && !r->no_dither;
	int *const at = &mp->kept_at[m->face0];
	int base = -1;
	f32 sx, sy;
	if (drawn && bust_msoft_whole(m->soft, &sx, &sy)) {
		/* in the driver's own memory where it gives it, else through the layer's */
		bust_ff_direct direct;
		base = bust_ff_keep_direct(r->ff, (int)drawn * 4, sx, sy, &direct);
		bust_ff_wvtx *const room = base < 0 ? bust_ff_keep_room(r->ff, (int)drawn * 4) : NULL;
		if (base >= 0) {
			bust_ff_keep_direct_end(r->ff, bust_msoft_corners_direct(m->soft, face, tested ? NULL : ir, (int)drawn, &direct, at,
				&mp->kept_shaded[m->face0], dithers));
		} else if (room) {
			base = bust_ff_keep(r->ff, bust_msoft_corners(m->soft, face, tested ? NULL : ir, (int)drawn, room, at, &mp->kept_shaded[m->face0]), sx, sy);
		}
	}
	for (; k < drawn; k++) {   /* a face's place in `face` becomes its item: k never passes the place read */
		u32 const i = tested ? k : ir[k], fi = (u32)m->face0 + face[i];
		mp->kept_at[fi] = base < 0 ? -1 : base + mp->kept_at[fi];
		if (dithers && base >= 0 && mp->ff_key[fi] != FF_KEY_NONE) {
			mp->ff_key[fi] = (mp->ff_key[fi] & ~FF_KEY_SHADED) | (mp->kept_shaded[fi] ? FF_KEY_SHADED : 0);
		}
		if (zgroup) {
			mp->f[fi].zgroup = zgroup[i] != 0;
		}
		kb[k] = key_bits_of(65536.0f - depth[i]);
		ir[k] = MESH_REF | fi;
	}
	return k;
}

void bust_gfx_mesh_faces(bust_renderer *r, int const mesh, u32 const *const face, f32 const *const depth, u8 const *const zgroup, int const n)
{
	if (!r || !r->mp || mesh < 1 || mesh > r->mp->meshes || !face || !depth || r->screen || r->flat_on) {
		return;
	}
	mesh_pool *const mp = r->mp;
	pool_mesh const *const m = &mp->m[mesh - 1];
	bool const tested = mp->visible_mesh == mesh && mp->visible_n == n;   /* the list bust_gfx_mesh_visible left */
	mp->visible_mesh = 0;
	if (n < 0 || (n == 0 && !m->chip) || !items_reserve(r, (u32)n + 1)) {
		return;
	}
	u32 *kb = &r->key_bits[r->item_count], *ir = &r->item_ref[r->item_count];
	u32 k = 0;
	if (m->chip) {
		/* The chip tests and orders the mesh's opaque faces itself: they are one item, at the turn of a depth none of them
		 * is past (no farther than a mesh's faces go: the layers given a depth of their own stay behind); a face drawn at
		 * its own turn (a semi-transparent one: the only kind bust_gfx_mesh_visible left) is an item as any face. */
		if (r->measure_only) {
			return;
		}
		if (m->layer) {   /* a layer: its faces of the frame one item, at the first one's depth */
			if (n > 0) {
				bust_mchip_layer(m->chip, face, n);
				kb[0] = key_bits_of(65536.0f - depth[0]);
				ir[0] = MESH_REF | MESH_CHIP | (u32)(mesh - 1);
				r->item_count++;
				mp->used = true;
				r->chip_drawn = true;
			}
			return;
		}
		int handed = 0;
		for (int i = 0; i < n; i++) {
			if (face[i] >= (u32)m->faces) {
				continue;
			}
			u32 const fi = (u32)m->face0 + face[i];
			if (zgroup && mp->f[fi].zgroup != (zgroup[i] != 0)) {
				mp->f[fi].zgroup = zgroup[i] != 0;
				bust_mchip_face const cf = chip_face_of(&mp->f[fi]);
				bust_mchip_face_set(m->chip, (int)face[i], &cf);
			}
			if (bust_mchip_face_handed(m->chip, (int)face[i])) {
				if (hand_room(mp, handed + 1)) {
					mp->hand_face[handed] = face[i];
					mp->hand_depth[handed++] = depth[i];
				}
			} else if (bust_mchip_face_own(m->chip, (int)face[i])) {
				kb[k] = key_bits_of(65536.0f - depth[i]);
				ir[k++] = MESH_REF | fi;
			}
		}
		if (handed) {
			/* the faces handed back (mesh_chip.h bust_mchip_hand_back): the processor's polygons, as a mesh of its own makes them */
			bust_msoft_some(m->soft, mp->hand_face, handed);
			k += soft_items(r, m, mp->hand_face, mp->hand_depth, NULL, handed, false, kb + k, ir + k);
		}
		if (bust_mchip_grouped(m->chip)) {
			f32 const far = bust_mchip_far(m->chip) * (341.0f / 4096.0f);
			kb[k] = key_bits_of(65536.0f - (far > 5461.0f ? 5461.0f : far));
			ir[k++] = MESH_REF | MESH_CHIP | (u32)(mesh - 1);
		}
		r->item_count += k;
		if (k) {
			mp->used = true;
			r->chip_drawn = true;
		}
		return;
	}
	if (m->soft) {
		k = soft_items(r, m, face, depth, zgroup, n, tested, kb, ir);
		r->item_count += k;
		if (k) {
			mp->used = true;
		}
		return;
	}
	for (int i = 0; i < n; i++) {
		if (face[i] >= (u32)m->faces) {
			continue;
		}
		pool_face *const pf = &mp->f[(u32)m->face0 + face[i]];
		if (zgroup) {
			pf->zgroup = zgroup[i] != 0;
		}
		pf->hull = m->hull && pf->zgroup && pf->blend == BUST_BLEND_OPAQUE && (mp->v[(u32)m->face0 + face[i]].flags & BUST_MVTX_HULL);
		kb[k] = key_bits_of(65536.0f - depth[i]);
		ir[k++] = MESH_REF | ((u32)m->face0 + face[i]);
	}
	r->item_count += k;
	if (k) {
		mp->used = true;
	}
}

/* The kinds of texel each face's corners span, worked out again for the faces whose texture's may have changed. Every
 * face of the pool, drawn this frame or not, and only when some texture's kinds changed since the last time: the
 * frame's walk then reads them as they stand. */
static void mesh_texels(bust_renderer *const r)
{
	mesh_pool *const mp = r->mp;
	u32 const seen = r->gpu->atlas.texels_count + 1;
	if (!seen || mp->texels_seen == seen) {
		return;
	}
	mp->texels_seen = seen;
	for (int fi = 0; fi < mp->faces; fi++) {
		pool_face *const pf = &mp->f[fi];
		if (pf->dead) {
			continue;
		}
		u32 const ver = bust_gpu_texels_version(r->gpu, pf->texture) + 1;
		if (pf->texels_ver == ver) {
			continue;
		}
		bust_mesh_rec const *const c = &mp->v[fi];
		int u0 = c->uv[0][0], u1 = u0, v0 = c->uv[0][1], v1 = v0;
		for (int k = 1; k < pf->nverts; k++) {
			if (c->uv[k][0] < u0) {
				u0 = c->uv[k][0];
			}
			if (c->uv[k][0] > u1) {
				u1 = c->uv[k][0];
			}
			if (c->uv[k][1] < v0) {
				v0 = c->uv[k][1];
			}
			if (c->uv[k][1] > v1) {
				v1 = c->uv[k][1];
			}
		}
		pf->texels = (u8)bust_gpu_texels(r->gpu, pf->texture, c->row, u0, v0, u1, v1);
		pf->texels_ver = ver;
		if (pf->texture && pf->texture <= r->tex_count && c->row >= 0) {
			row_use(r, pf->texture, (u32)c->row, (f32)u0, (f32)v0, (f32)u1, (f32)v1);
		}
	}
}

/* Before a frame's draw: the faces the back end does not hold yet (new meshes, textures placed anew), and the frame's
 * nodes and meshes. */
static void mesh_frame_upload(bust_renderer *const r)
{
	mesh_pool *const mp = r->mp;
	if (!mp || !mp->used || !gpu(r)) {
		return;
	}
	u32 const layout = mesh_layout(r);
	if (layout != mp->layout) {   /* a texture moved (an upload, a repack): every face's place again */
		mp->layout = layout;
		mp->texels_seen = 0;
		mesh_place(r, 0, mp->faces);
	}
	mesh_texels(r);
	if (mp->dirty1 > mp->dirty0) {
		if (r->gl) {
			bust_gl_mesh_records(r->gl, mp->v, mp->dirty0, mp->dirty1 - mp->dirty0, mp->faces);
		}
		VK_CALL(bust_vk_mesh_records(r->vk, mp->v, mp->dirty0, mp->dirty1 - mp->dirty0, mp->faces));
		mp->dirty0 = mp->dirty1 = 0;
	}
	if (r->gl) {
		bust_gl_mesh_frame(r->gl, mp->node_m, mp->node_l, mp->mesh_i, mp->mesh_f, !mp->floats);
	}
	VK_CALL(bust_vk_mesh_frame(r->vk, mp->node_m, mp->node_l, mp->mesh_i, mp->mesh_f, !mp->floats));
}

enum { BUST_RASTER_PIXELS_PER_THREAD = 512 * 256 };
/* The software draw in bands of rows on the pool's threads: each band draws the whole list in order, clipped to its
 * rows, so every pixel sees the same polygons in the same order as on one thread (the output is identical). */
typedef struct { bust_renderer *r; int rows; } band_job;


static void draw_band(void *const ctx, int const band)
{
	band_job const *j = (band_job const *)ctx;
	bust_renderer *r = j->r;
	int const y0 = band * j->rows;
	int y1 = y0 + j->rows - 1;
	if (y1 > r->height - 1) {
		y1 = r->height - 1;
	}
	for (u32 i = 0; i < r->ent_count; i++) {
		gfx_entry const *const e = &r->ents[i];
		if (!e->draw || e->y1 < y0 || e->y0 > y1) {
			continue;
		}
		raster_tri(r, &e->p, e->tex, e->lut, 0, 1, 2, y0, y1);
		if (e->p.nverts == 4) {
			raster_tri(r, &e->p, e->tex, e->lut, 0, 2, 3, y0, y1);
		}
	}
}

/* ── the fixed-function pipeline ───────────────────────────────────────────── */

/* The mesh faces of one material that follow each other in the frame's order, their corners kept by the layer
 * (bust_ff_keep): gathered, they go to it in one call. */
enum { FF_BATCH = 256 };
typedef struct {
	bust_ff_state s;
	bust_texture const *t;
	f32 sx, sy;
	u32 mesh;       /* the faces' mesh: a mesh's corners are kept under its own scale */
	bool dithers;   /* the frame dithers its shaded faces: they are told from the others */
	int n;
	int at[FF_BATCH];
	u8 nverts[FF_BATCH];
} ff_batch;

static void ff_batch_flush(bust_renderer *const r, ff_batch *const b)
{
	if (b->n) {
		bust_ff_faces_kept(r->ff, &b->s, b->at, b->nverts, b->n, b->t, b->sx, b->sy);
		b->n = 0;
	}
}

/* The mesh faces of one material that follow each other in the order and whose corners the driver holds: a face is its
 * word (ff_key) and its corners' place, of any mesh. */
typedef struct {
	u32 material;   /* the faces' word under the frame's mask; FF_KEY_NONE: none gathered */
	u32 mask;       /* FF_KEY_MATERIAL, without the dither's bit in a frame that does not dither */
	int slot;       /* the material's ready state (ff_material), or -1 */
	int n, corners;
	int at[FF_BATCH];
	u8 nverts[FF_BATCH];
} ff_held;

static bust_ff_state ff_material_state(u32 const m)
{
	return (bust_ff_state){ m & 0xffffu, (m >> FF_KEY_ROW) & 0x7ffu, (u8)((m >> FF_KEY_BLEND) & 7u), 0, (m & FF_KEY_SHADED) != 0, false };
}

static void ff_mats_reset(bust_renderer *const r)
{
	memset(r->ff_mat_key, 0xff, sizeof r->ff_mat_key);
	r->ff_mat_count = 0;
	r->ff_mat_epoch = bust_ff_materials(r->ff);
}

/* The ready state of a material's word (bust_ff_material), or -1: found by the word while the layer's numbers stand, made
 * ready the first time. */
static int ff_material(bust_renderer *const r, u32 const material)
{
	if (r->ff_mat_epoch != bust_ff_materials(r->ff)) {
		ff_mats_reset(r);
	}
	u32 h = (material * 0x9e3779b1u) >> (32 - FF_MATS_BITS);
	for (u32 k; (k = r->ff_mat_key[h]) != FF_KEY_NONE; h = (h + 1) & (FF_MATS - 1)) {
		if (k == material) {
			return r->ff_mat_slot[h];
		}
	}
	u32 const texture = material & 0xffffu;
	bust_texture const *const tex = texture ? tex_drawn(r, texture) : NULL;
	int slot = -1;
	if (!texture || tex) {
		bust_ff_state const s = ff_material_state(material);
		slot = bust_ff_material(r->ff, &s, tex);
	}
	if (r->ff_mat_epoch != bust_ff_materials(r->ff)) {   /* the texture was brought back: the numbers before it are gone */
		ff_mats_reset(r);
		h = (material * 0x9e3779b1u) >> (32 - FF_MATS_BITS);
	}
	if (r->ff_mat_count < FF_MATS / 2) {
		while (r->ff_mat_key[h] != FF_KEY_NONE) {
			h = (h + 1) & (FF_MATS - 1);
		}
		r->ff_mat_key[h] = material;
		r->ff_mat_slot[h] = (s16)slot;
		r->ff_mat_count++;
	}
	return slot;
}

static void ff_held_flush(bust_renderer *const r, ff_held *const h)
{
	if (!h->n) {
		return;
	}
	if (h->slot >= 0) {
		bust_ff_faces_material(r->ff, h->slot, h->at, h->nverts, h->n, h->corners);
		r->mesh_drawn += (u32)h->n;
	} else {
		u32 const texture = h->material & 0xffffu;
		bust_texture const *const tex = texture ? tex_drawn(r, texture) : NULL;
		if (!texture || tex) {
			bust_ff_state const s = ff_material_state(h->material);
			bust_ff_faces_held(r->ff, &s, h->at, h->nverts, h->n, h->corners, tex);
			r->mesh_drawn += (u32)h->n;
		}
	}
	h->n = h->corners = 0;
}

/* A mesh's face to the layer, as its turn comes in the frame's order: named by its kept corners, into the batch of its
 * material; a face whose corners are not kept, with its corners from the mesh's own transform. */
static void ff_mesh_face(bust_renderer *const r, u32 const fi, ff_batch *const b)
{
	mesh_pool const *const mp = r->mp;
	pool_face const *const pf = &mp->f[fi];
	u32 const row = pf->row < 0 ? 0u : (u32)pf->row;
	int const at = mp->kept_at[fi];
	bool const shaded = at >= 0 && b->dithers && mp->kept_shaded[fi] != 0;
	if (b->n && (at < 0 || b->n == FF_BATCH || pf->texture != b->s.texture || row != b->s.row || pf->blend != b->s.blend || shaded != b->s.shaded
		|| (u32)pf->mesh != b->mesh)) {
		ff_batch_flush(r, b);
	}
	if (b->n) {   /* another of the batch's material */
		b->at[b->n] = at;
		b->nverts[b->n++] = pf->nverts;
		r->mesh_drawn++;
		return;
	}
	bust_texture const *tex = NULL;
	if (pf->texture) {
		tex = tex_drawn(r, pf->texture);
		if (!tex) {
			return;
		}
	}
	r->mesh_drawn++;
	pool_mesh const *const m = &mp->m[pf->mesh];
	bust_ff_state s = { pf->texture, row, pf->blend, 0, shaded, false };
	f32 sx, sy;
	bool const whole = bust_msoft_whole(m->soft, &sx, &sy);
	if (at >= 0) {
		b->s = s; b->t = tex; b->sx = sx; b->sy = sy; b->mesh = (u32)pf->mesh;
		b->at[0] = at; b->nverts[0] = pf->nverts;
		b->n = 1;
		return;
	}
	bool dithered = false;
	if (whole) {
		bust_ff_wvtx w[4];
		int const n = bust_msoft_face_whole(m->soft, (int)fi - m->face0, w, &dithered);
		s.shaded = dithered;
		bust_ff_face_whole(r->ff, &s, w, n, tex, sx, sy);
		return;
	}
	bust_ff_vtx v[4];
	int const n = bust_msoft_face(m->soft, (int)fi - m->face0, v, &dithered);
	s.shaded = dithered;
	bust_ff_face(r->ff, &s, v, n, tex);
}

/* The reference driver: a run drawn by the rasteriser into the renderer's own frame, as a chip would be asked to (the
 * tests' check of the layer: the pixels are the software path's). A run of one kind of texel is drawn with the other
 * kind's made transparent: a palette row's entries, or a copy of a direct plane. */
static void ff_ref_run(void *const self, bust_ff_state const *const s, bust_ff_vtx const *v, int const count, u8 const *const nverts, int const faces)
{
	(void)count;
	bust_renderer *const r = self;
	bust_texture const *tex = NULL;
	if (s->texture == BUST_GFX_FRAME_TEXTURE) {
		if (!r->frame.w) {
			return;
		}
		tex = &r->frame;
	} else if (s->texture) {
		tex = tex_drawn(r, s->texture);
		if (!tex) {
			return;
		}
	}
	u32 const *lut = tex_lut(r, tex);
	bust_poly p;
	memset(&p, 0, sizeof p);
	p.nverts = 3;
	p.texture = s->texture;
	p.clut_row = s->row;
	p.blend = (bust_blend)s->blend;
	p.mask = s->mask;
	u32 one[256];
	bust_texture cut;
	u8 *plane = NULL;
	if (tex && s->texels != (BUST_FF_CLEAR | BUST_FF_SET)) {
		bool const set = s->texels == BUST_FF_SET;
		if (lut) {
			if (s->row >= tex->clut_count) {
				return;
			}
			for (int i = 0; i < 256; i++) {
				u32 const c = lut[(size_t)s->row * 256 + i];
				one[i] = c && ((c >> 24) & 1) == (u32)set ? c : 0;
			}
			lut = one;
			p.clut_row = 0;
		} else if (tex->rgba) {
			size_t const n = (size_t)tex->w * tex->h;
			plane = bust_alloc(n * 4);
			if (!plane) {
				return;
			}
			memcpy(plane, tex->rgba, n * 4);
			for (size_t i = 0; i < n; i++) {
				u8 *const a = &plane[i * 4 + 3];
				if (*a && (*a == 254) != set) {
					*a = 0;
				}
			}
			cut = *tex;
			cut.rgba = plane;
			tex = &cut;
		}
	}
	r->ff_shaded = s->shaded ? 2 : 1;
	for (int i = 0; i < faces; v += nverts[i], i++) {
		for (int t = 0; t + 2 < nverts[i]; t++) {   /* a quad: 0 1 2, then 0 2 3 */
			int const corner[3] = { 0, t + 1, t + 2 };
			for (int k = 0; k < 3; k++) {
				bust_ff_vtx const *const c = &v[corner[k]];
				p.x[k] = c->x; p.y[k] = c->y; p.u[k] = c->u; p.v[k] = c->v;
				p.r[k] = c->r; p.g[k] = c->g; p.b[k] = c->b;
			}
			raster_tri(r, &p, tex, lut, 0, 1, 2, 0, r->height - 1);
		}
	}
	r->ff_shaded = 0;
	bust_free(plane);
}

void bust_gfx_attach_ff(bust_renderer *const r, bust_ff *const ff)
{
	if (!r) {
		return;
	}
	if (r->ff != ff) {
		bust_gfx_mesh_reset(r);   /* the meshes were the other pipeline's: a chip's are in its driver's memory */
		bust_gfx_mesh_trim(r);    /* and the pool grown under another back end has no arrays for the kept corners */
		tex_need_all(r);          /* and the planes held as it read them: bytes again for the next one */
	}
	if (r->ff_reference) {
		bust_ff_destroy(r->ff);
		r->ff_reference = false;
	}
	r->ff = ff;
	r->nib_chip = ff && bust_ff_capabilities(ff).nibble_planes;
	r->ff_mat_epoch = 0;   /* no pipeline's: the states made ready under the last one are not this one's */
	if (!ff) {
		return;
	}
	r->flat_w = r->flat_h = 0;   /* the 2D parts are the frame's own under it, as the PS1 types draw them */
	bust_gfx_set_depth_mode(r, BUST_DEPTH_SORT);
	for (u32 i = 0; i < r->tex_count; i++) {
		if (r->tex[i].w) {
			if (r->nib_chip) {
				/* a plane kept in memory for another back end's sake: this one's to hold its own way */
				r->tex_out[i] = r->tex[i].nib ? 1 : 0;
			}
			tex_pack(r, i + 1);
			bust_ff_texture(ff, i + 1, &r->tex[i]);
		}
	}
}

/* The reference driver as a chip that holds a frame's corners (struct ff_ref_held): a run of held faces is drawn from them
 * as ff_ref_run draws one, under the state given or one made ready. */
static void ff_ref_begin(void *const self, bust_ff_frame const *const f)
{
	(void)f;
	((bust_renderer *)self)->ff_held->count = 0;
}

static int ff_ref_keep_direct(void *const self, int const count, f32 const wx, f32 const wy, bust_ff_direct *const out)
{
	struct ff_ref_held *const h = ((bust_renderer *)self)->ff_held;
	if (count <= 0) {
		return -1;
	}
	if (h->count + count > h->cap) {
		int const cap = (h->count + count) * 2;
		bust_ff_dvtx *const nv = bust_realloc(h->v, (size_t)cap * sizeof *nv);
		if (!nv) {
			return -1;
		}
		h->v = nv;
		h->cap = cap;
	}
	bust_ff_places_for(&h->places, wx, wy, (f32)BUST_FF_SUB, (f32)BUST_FF_SUB, 0, 0);
	int const at = h->count;
	*out = (bust_ff_direct){ .v = &h->v[at], .places = &h->places, .textured_less = false };
	h->asked = count;
	h->count += count;
	return at;
}

static void ff_ref_keep_trim(void *const self, int const used)
{
	struct ff_ref_held *const h = ((bust_renderer *)self)->ff_held;
	if (used >= 0 && used <= h->asked) {
		h->count -= h->asked - used;
	}
	h->asked = 0;
}

static void ff_ref_run_kept(void *const self, bust_ff_state const *const s, int const *const at, u8 const *const nverts, int const faces)
{
	struct ff_ref_held const *const h = ((bust_renderer *)self)->ff_held;
	for (int i = 0; i < faces; i++) {
		bust_ff_vtx v[4];
		for (int c = 0; c < nverts[i]; c++) {
			bust_ff_dvtx const *const d = &h->v[at[i] + c];
			v[c] = (bust_ff_vtx){ d->x, d->y, (f32)d->u, (f32)d->v, (u8)(d->colour & 0xff), (u8)((d->colour >> 8) & 0xff), (u8)((d->colour >> 16) & 0xff), 0, 0.0f };
		}
		ff_ref_run(self, s, v, nverts[i], &nverts[i], 1);
	}
}

static bool ff_ref_material(void *const self, int const slot, bust_ff_state const *const s)
{
	if (slot < 0 || slot >= BUST_FF_MATERIALS) {
		return false;
	}
	((bust_renderer *)self)->ff_held->mat[slot] = *s;
	return true;
}

static void ff_ref_run_material(void *const self, int const slot, int const *const at, u8 const *const nverts, int const faces)
{
	ff_ref_run_kept(self, &((bust_renderer *)self)->ff_held->mat[slot], at, nverts, faces);
}

static bust_ff *ff_reference(bust_renderer *const r, bool const texel_kinds, bool const held)
{
	if (!r || gpu(r)) {
		return NULL;
	}
	bust_ff_driver d = { .self = r, .caps = { .texel_kinds = texel_kinds }, .run = ff_ref_run };
	if (held) {
		if (!r->ff_held) {
			r->ff_held = bust_calloc(1, sizeof *r->ff_held);
		}
		if (!r->ff_held) {
			return NULL;
		}
		d.begin = ff_ref_begin;
		d.keep_direct = ff_ref_keep_direct;
		d.keep_trim = ff_ref_keep_trim;
		d.run_kept = ff_ref_run_kept;
		d.material = ff_ref_material;
		d.run_material = ff_ref_run_material;
	}
	bust_ff *const ff = bust_ff_create(&d);
	if (!ff) {
		return NULL;
	}
	bust_gfx_attach_ff(r, ff);
	r->ff_reference = true;
	return ff;
}

bust_ff *bust_gfx_ff_reference(bust_renderer *const r, bool const texel_kinds) { return ff_reference(r, texel_kinds, false); }
bust_ff *bust_gfx_ff_reference_held(bust_renderer *const r, bool const texel_kinds) { return ff_reference(r, texel_kinds, true); }

bust_ff *bust_gfx_ff(bust_renderer const *const r) { return r ? r->ff : NULL; }

static void draw_software(bust_renderer *r)
{
	/* BUST_RASTER_THREADS=N: the threads, the caller included (1 = none). Otherwise one per BUST_RASTER_PIXELS_PER_THREAD
	 * of the frame, at most the machine's processors: at 512 x 256 the threads' wake-ups and each band's walk of the whole
	 * list cost more than they saved (16 threads: +60 % of the CPU for the same frames, .claude/docs/engine/RESOURCES.md). */
	char const *const e = getenv("BUST_RASTER_THREADS");
	int want = e && *e ? atoi(e) : 0;
	if (want <= 0) {
		/* the larger of the frame and the flat layer: the two are drawn in turn, and a pool is not remade between them */
		long px = (long)r->width * r->height;
		if (r->flat_fb && (long)r->flat_w * r->flat_h > px) {
			px = (long)r->flat_w * r->flat_h;
		}
		want = (int)((px + BUST_RASTER_PIXELS_PER_THREAD - 1) / BUST_RASTER_PIXELS_PER_THREAD);
		int const cpus = bust_pool_processors();
		if (want > cpus) {
			want = cpus;
		}
		if (want < 1) {
			want = 1;
		}
	}
	if (want > BUST_POOL_MAX) {
		want = BUST_POOL_MAX;
	}
	if (r->pool && bust_pool_threads(r->pool) != want) {
		bust_pool_destroy(r->pool); r->pool = NULL;
	}
	if (!r->pool) {
		r->pool = bust_pool_create(want);
	}
	int const threads = bust_pool_threads(r->pool);
	/* several bands a thread, taken as each finishes, so one with more of the scene's pixels does not hold the others
	 * up; 8 rows at least */
	int bands = threads > 1 ? threads * 8 : 1;
	if (bands > r->height / 8) {
		bands = r->height / 8 > 0 ? r->height / 8 : 1;
	}
	band_job j = { r, (r->height + bands - 1) / bands };
	bust_pool_run(r->pool, draw_band, &j, (r->height + j.rows - 1) / j.rows);
}

/* ── the flat layer ────────────────────────────────────────────────────────── */

void bust_gfx_set_flat_layer(bust_renderer *const r, int const w, int const h)
{
	if (!r) {
		return;
	}
	bool const on = w > 0 && h > 0 && !r->ff;   /* under the fixed-function pipeline the 2D parts are the frame's own */
	r->flat_w = on ? w : 0;
	r->flat_h = on ? h : 0;
}

bool bust_gfx_flat_layer(bust_renderer const *const r) { return r && r->flat_w > 0; }

void bust_gfx_unit_pixels(bust_renderer const *const r, f32 *const px_x, f32 *const px_y)
{
	*px_x = *px_y = 1.0f;
	if (!r) {
		return;
	}
	int const uw = bust_gfx_width(r), uh = bust_gfx_height(r);
	bool const flat = r->flat_on && r->flat_w > 0;
	if (uw > 0) {
		*px_x = (f32)(flat ? r->flat_w : r->width) / (f32)uw;
	}
	if (uh > 0) {
		*px_y = (f32)(flat ? r->flat_h : r->height) / (f32)uh;
	}
}

bool bust_gfx_flat_begin(bust_renderer *const r)
{
	if (!r || r->ended) {
		return false;
	}
	if (r->flat_w <= 0) {
		r->twod_on = true; return false;
	}
	r->flat_on = r->flat_frame = true;
	return true;
}

void bust_gfx_flat_end(bust_renderer *const r)
{
	if (r) {
		r->flat_on = r->twod_on = false;
	}
}

/* A polygon of the layer kept, in the order given, until the next frame begins. */
static void flat_keep(bust_renderer *const r, bust_poly const *const p)
{
	if (r->flat_count == r->flat_cap) {
		u32 const cap = r->flat_cap ? r->flat_cap * 2 : 256;
		bust_poly *n = bust_realloc(r->flat_polys, cap * sizeof *n);
		if (!n) {
			return;
		}
		r->flat_polys = n;
		r->flat_cap = cap;
	}
	r->flat_polys[r->flat_count++] = *p;
}

/* A flat fill of pixels (x0..x1, y0..y1) of a w x h buffer, clipped. */
static void fill_rect(u32 *const fb, int const w, int const h, int x0, int y0, int x1, int y1, u32 const color)
{
	if (x0 < 0) {
		x0 = 0;
	}
	if (y0 < 0) {
		y0 = 0;
	}
	if (x1 > w) {
		x1 = w;
	}
	if (y1 > h) {
		y1 = h;
	}
	for (int py = y0; py < y1; py++) {
		u32 *const row = &fb[(size_t)py * w];
		for (int px = x0; px < x1; px++) {
			row[px] = (color & 0x00ffffffu) | 0xff000000u;
		}
	}
}

/* A layer rectangle (drawing space) into a w x h buffer: its edges are mapped, so neighbours meet. */
static void flat_rect_fill(bust_renderer const *const r, struct flat_rect const *const fr, u32 *const fb, int const w, int const h)
{
	f32 const sx = (f32)w / (f32)bust_gfx_width(r), sy = (f32)h / (f32)bust_gfx_height(r);
	int const x0 = (int)floorf((f32)fr->x * sx + 0.5f), y0 = (int)floorf((f32)fr->y * sy + 0.5f);
	int x1 = (int)floorf((f32)(fr->x + fr->w) * sx + 0.5f), y1 = (int)floorf((f32)(fr->y + fr->h) * sy + 0.5f);
	if (x1 <= x0) {
		x1 = x0 + 1;
	}
	if (y1 <= y0) {
		y1 = y0 + 1;
	}
	fill_rect(fb, w, h, x0, y0, x1, y1, fr->color);
}

/* A rectangle that came after the frame's end: over the layer's polygons, now. */
static void flat_rect_draw(bust_renderer *const r, struct flat_rect const *const fr)
{
	if (gpu(r)) {
		bust_gpu_frame_flat_rect(&r->gpu->f, fr->x, fr->y, fr->w, fr->h, fr->color);
	} else if (r->flat_fb) {
		flat_rect_fill(r, fr, r->flat_fb, r->flat_w, r->flat_h);
	}
}

static void draw_software(bust_renderer *r);

/* The layer's polygons rasterised into a w x h buffer (the layer's own, or the frame's for a read-back), in their order. */
static void flat_raster(bust_renderer *const r, u32 *const fb, int const w, int const h, u8 *const mask)
{
	if (!r->flat_count || r->flat_count > r->ent_cap) {
		return;
	}
	f32 const sx = (f32)w / (f32)bust_gfx_width(r), sy = (f32)h / (f32)bust_gfx_height(r);
	u32 n = 0;
	for (u32 i = 0; i < r->flat_count; i++) {
		gfx_entry *const e = &r->ents[n];
		e->p = r->flat_polys[i];
		e->seq = n;
		e->flat = true;
		for (int k = 0; k < e->p.nverts; k++) {
			e->p.x[k] *= sx; e->p.y[k] *= sy;
		}
		e->tex = e->p.texture ? bust_gfx_texture(r, e->p.texture) : NULL;
		if (e->p.texture && !e->tex) {
			continue;
		}
		e->lut = tex_lut(r, e->tex);
		e->draw = !(e->lut && e->p.clut_row >= e->tex->clut_count);
		f32 miny = e->p.y[0], maxy = e->p.y[0];
		for (int k = 1; k < e->p.nverts; k++) {
			if (e->p.y[k] < miny) {
				miny = e->p.y[k];
			}
			if (e->p.y[k] > maxy) {
				maxy = e->p.y[k];
			}
		}
		e->y0 = floor_s32(miny) - 1;
		e->y1 = floor_s32(maxy) + 1;
		n++;
	}
	/* the rasteriser draws the renderer's entries into its frame: both are the layer's for this pass (no depth buffer:
	 * the layer is painted in order) */
	u32 *const keep_fb = r->fb;
	s32 *const keep_z = r->zbuf;
	u8 *const keep_mask = r->mask;
	int const keep_w = r->width, keep_h = r->height;
	r->fb = fb; r->width = w; r->height = h; r->zbuf = NULL; r->mask = mask;
	r->ent_count = n;
	draw_software(r);
	r->ent_count = 0;
	r->fb = keep_fb; r->width = keep_w; r->height = keep_h; r->zbuf = keep_z; r->mask = keep_mask;
}

/* The frame's end with a layer: the GPU back end is given the layer's rectangles and polygons (it draws them after the
 * picture is presented, at the window's pixels); the software one stretches the frame into the layer's buffer by whole
 * pixels and rasterises them over it there. */
static void flat_flush(bust_renderer *const r)
{
	if (!r->flat_frame) {
		return;
	}
	r->flat_on = false;
	if (gpu(r)) {
		bust_gpu_frame *const f = &r->gpu->f;
		f->fu_w = bust_gfx_width(r);
		f->fu_h = bust_gfx_height(r);
		f->poly_scene = 0;   /* a shade stage (gfx_gl.h bust_gl_effect) is the scene's, not the layer's */
		for (u32 i = 0; i < r->flat_pre; i++) {
			flat_rect_draw(r, &r->flat_rects[i]);
		}
		for (u32 i = 0; i < r->flat_count; i++) {
			bust_gpu_layer_poly(r->gpu, &f->flat_st, &r->flat_polys[i]);
		}
		return;
	}
	int const W = r->flat_w, H = r->flat_h;
	size_t const n = (size_t)W * (size_t)H;
	if (r->flat_fb_size != n) {
		bust_free(r->flat_fb);
		bust_free(r->flat_mask);
		r->flat_fb = bust_alloc(n * sizeof(u32));
		r->flat_mask = bust_alloc(n);
		r->flat_fb_size = r->flat_fb && r->flat_mask ? n : 0;
		if (!r->flat_fb_size) {
			bust_free(r->flat_fb); bust_free(r->flat_mask); r->flat_fb = NULL; r->flat_mask = NULL; return;
		}
	}
	memset(r->flat_mask, 0, n);
	/* a column of the layer reads the frame's column under it */
	static int *xmap;
	static int xmap_n;
	if (xmap_n < W) {
		int *const m = bust_realloc(xmap, (size_t)W * sizeof *m);
		if (!m) {
			return;
		}
		xmap = m;
		xmap_n = W;
	}
	for (int x = 0; x < W; x++) {
		xmap[x] = (int)(((s64)x * 2 + 1) * r->width / ((s64)W * 2));
	}
	for (int y = 0; y < H; y++) {
		u32 const *const src = r->fb + (size_t)(((s64)y * 2 + 1) * r->height / ((s64)H * 2)) * r->width;
		u32 *const dst = r->flat_fb + (size_t)y * W;
		if (W == r->width) {
			memcpy(dst, src, (size_t)W * sizeof *dst);
		} else {
			for (int x = 0; x < W; x++) {
				dst[x] = src[xmap[x]];
			}
		}
	}
	for (u32 i = 0; i < r->flat_pre; i++) {
		flat_rect_fill(r, &r->flat_rects[i], r->flat_fb, W, H);
	}
	flat_raster(r, r->flat_fb, W, H, r->flat_mask);
}

/* The layer drawn into the frame as well, at the frame's resolution: what reads the frame back (a shot, the debug freeze,
 * the polygons that show the last frame) gets the whole picture. Once a frame. */
static void flat_bake_in(bust_renderer *const r, bool const later, int const x, int const y, int const w, int const h)
{
	if (!r || !r->flat_frame || !r->ended || r->flat_baked) {
		return;
	}
	r->flat_baked = true;
	if (r->gl) {
		bust_gl_flat_bake(r->gl); return;
	}
	VK_CALL(if (later) bust_vk_flat_bake_later(r->vk, x, y, w, h); else bust_vk_flat_bake(r->vk, x, y, w, h); return);
	(void)later; (void)x; (void)y; (void)w; (void)h;
	for (u32 i = 0; i < r->flat_pre; i++) {
		flat_rect_fill(r, &r->flat_rects[i], r->fb, r->width, r->height);
	}
	flat_raster(r, r->fb, r->width, r->height, r->mask);
	for (u32 i = r->flat_pre; i < r->flat_rect_count; i++) {
		flat_rect_fill(r, &r->flat_rects[i], r->fb, r->width, r->height);
	}
}

static void flat_bake(bust_renderer *const r) { flat_bake_in(r, false, 0, 0, 0, 0); }

/* At a frame's begin, for its polygons that show the frame that just ended: the layer baked where the polygons of that
 * frame and the one before sampled the frame (the box of their texture coordinates, 2 pixels around it for a filter's
 * neighbours), the whole frame when they sampled past its edges (a wrap). Under Vulkan it is drawn with the frame that
 * begins (bust_vk_flat_bake_later). */
static void flat_bake_box(bust_renderer *const r)
{
	int b[4] = { r->frame_box[0], r->frame_box[1], r->frame_box[2], r->frame_box[3] };
	int const *l = r->frame_box_last;
	if (l[2] > l[0] && l[3] > l[1]) {
		if (b[2] <= b[0] || b[3] <= b[1]) {
			memcpy(b, l, sizeof b);
		} else {
			if (l[0] < b[0]) {
				b[0] = l[0];
			}
			if (l[1] < b[1]) {
				b[1] = l[1];
			}
			if (l[2] > b[2]) {
				b[2] = l[2];
			}
			if (l[3] > b[3]) {
				b[3] = l[3];
			}
		}
	}
	if (b[2] <= b[0] || b[3] <= b[1] || b[0] < 0 || b[1] < 0 || b[2] > r->width || b[3] > r->height) {
		flat_bake_in(r, true, 0, 0, 0, 0); return;
	}
	b[0] -= 2; b[1] -= 2; b[2] += 2; b[3] += 2;
	if (b[0] < 0) {
		b[0] = 0;
	}
	if (b[1] < 0) {
		b[1] = 0;
	}
	if (b[2] > r->width) {
		b[2] = r->width;
	}
	if (b[3] > r->height) {
		b[3] = r->height;
	}
	flat_bake_in(r, true, b[0], b[1], b[2] - b[0], b[3] - b[1]);
}

static void fx_view(bust_renderer const *r, f32 v[4]);

/* The GPU's atlas packed again from the live textures when it asked for it (it had no room while freed ones held some):
 * every texture given up is fetched back first (tex_need_all: a read back from the GPU, which waits for its work), then
 * all are uploaded again. A round's load asks for it as its textures replace the menus' (round_load_begin's page runs it,
 * main.c draw_loading); left to the frame's end it held the round's first frame (460 ms under a shared GPU at PS1 7X). */
/* The repack's order: the textures by their height in the atlas, tallest first (ties by id), so the shelves (gpu_draw.h
 * bust_gpu_shelves_place) fill with textures of one height: in upload order a 4X round left a third of its rows as gaps. */
typedef struct { u32 h, id; } repack_key;

static int repack_cmp(void const *const pa, void const *const pb)
{
	repack_key const *const a = pa, *const b = pb;
	if (a->h != b->h) {
		return a->h > b->h ? -1 : 1;
	}
	return a->id < b->id ? -1 : a->id > b->id;
}

/* Every texture to the back end, in the repack's order (id order where the list cannot be made): Vulkan's where it is
 * attached, else OpenGL's. */
static void repack_send(bust_renderer *const r, repack_key *const order)
{
	bool const vk = bust_gfx_vk(r) != NULL;
	u32 n = 0;
	for (u32 i = 0; i < r->tex_count; i++) {
		bust_texture const *const t = &r->tex[i];
		if (!t->w) {
			continue;
		}
		if (order) {
			order[n++] = (repack_key){ t->direct ? 0u : t->h * (t->scale > 1 ? t->scale : 1u), i + 1 };
		} else {
			if (!vk) {
				bust_gl_texture(r->gl, i + 1, &r->tex[i]);
			}
			VK_CALL(bust_vk_texture(r->vk, i + 1, &r->tex[i]));
		}
	}
	if (!order) {
		return;
	}
	qsort(order, n, sizeof *order, repack_cmp);
	for (u32 k = 0; k < n; k++) {
		u32 const id = order[k].id;
		if (!vk) {
			bust_gl_texture(r->gl, id, &r->tex[id - 1]);
		}
		VK_CALL(bust_vk_texture(r->vk, id, &r->tex[id - 1]));
	}
}

bool bust_gfx_repack(bust_renderer *const r)
{
	if (!r || !r->gpu || !bust_gpu_atlas_repack_wanted(&r->gpu->atlas)) {
		return false;
	}
	tex_need_all(r);
	tex_planes(r);
	/* again while the textures still find no room in a grown atlas or leave it short of its spare rows (a few passes at
	 * most: each grows it) */
	repack_key *const order = bust_alloc((size_t)(r->tex_count ? r->tex_count : 1) * sizeof *order);
	for (int pass = 0; pass < 4 && bust_gpu_atlas_repack_wanted(&r->gpu->atlas); pass++) {
		if (bust_gfx_vk(r)) {
			VK_CALL(bust_vk_atlas_clear(r->vk));
		} else {
			bust_gl_atlas_clear(r->gl);
		}
		repack_send(r, order);
		r->gpu->atlas.repacking = false;
		bust_gpu_atlas_spare(&r->gpu->atlas);
	}
	bust_free(order);
	return true;
}

void bust_gfx_end(bust_renderer *const r)
{
	if (!r) {
		return;
	}
	memcpy(r->meas_last, r->meas, sizeof r->meas_last);
	for (int g = 0; g < BUST_GROUP_COUNT; g++) {
		r->meas_last[g].sx += (f64)r->meas_whole[g][0];
		r->meas_last[g].sy += (f64)r->meas_whole[g][1];
	}
	up_frame(r);
	gl_rects_flush(r);   /* the frame's block copies, before any read back, give-up or draw */
	{   /* the frame's projection for a shader effect's post stage, then none until the next scene gives it again */
		f32 v[4];
		fx_view(r, v);
		if (r->gl) {
			bust_gl_set_fx_view(r->gl, v);
		}
#ifdef BUST_VULKAN
		if (r->vk) {
			bust_vk_set_fx_view(r->vk, v);
		}
#endif
		r->scene_h = 0;
	}
	bust_gfx_repack(r);
	tex_scaled(r);
	r->frame_no++;
	tex_give_up(r);
	mesh_frame_upload(r);
	r->mesh_drawn = 0;
	if (r->item_count == 0) {
		flat_flush(r);
		r->ended = true;
		if (r->ff) {
			bust_ff_end(r->ff);
		}
		if (r->gl) {
			bust_gl_end(r->gl);
		}
		VK_CALL(bust_vk_end(r->vk));
		return;
	}

	/* The PS1 ordering table is walked from the far end to the near end:
	 * the furthest polygon is drawn first, so the nearest is painted last
	 * and wins. With a Z buffer the order does not matter, so the sort is
	 * skipped. */
	u32 const *order = NULL;
	bool const sorted = gpu(r) ? r->depth_mode != BUST_DEPTH_BUFFER : (!r->zbuf || r->depth_mode == BUST_DEPTH_DANCERS);
	bool const gathered = !gpu(r) && !r->ff;   /* the rasteriser's bands walk the entries in turn; the pipeline takes them as they come */
	if (sorted) {
		BUST_SECT("sort", order = sort_entries(r, gathered));
	} else {
		order = twod_last(r, gathered);
	}

	/* A run of mesh faces goes to the back end in one call (it draws them from the meshes' own vertices): the numbers of
	 * the ones that follow each other in the order, handed over when a polygon comes between or the run is full. */
	mesh_pool const *const mp = r->mp;
	ff_batch batch;
	ff_held held;
	held.n = held.corners = 0;
	held.slot = -1;
	held.material = FF_KEY_NONE;
	held.mask = r->ps1_colour && !r->no_dither ? FF_KEY_MATERIAL : FF_KEY_MATERIAL & ~FF_KEY_SHADED;
	batch.n = 0;
	batch.dithers = r->ps1_colour && !r->no_dither;
	u32 run[256];
	int run_n = 0;
#define RUN_FLUSH() do { \
		if (gpu(r)) { \
			bust_gpu_frame_mesh_faces(&r->gpu->f, mp->f, mp->faces, run, run_n); \
		} \
		r->mesh_drawn += run_n; \
		run_n = 0; \
	} while (0)
	for (u32 i = 0; i < r->item_count; i++) {
		u32 const ref = r->item_ref[order ? order[i] : i];
		if (ref & MESH_REF) {
			u32 const fi = ref & ~MESH_REF;
			if (r->ff && r->chip_drawn) {   /* a mesh the chip transforms: its opaque faces, or one face at its turn */
				pool_mesh const *const cm = ref & MESH_CHIP ? &mp->m[ref & 0xffffu] : &mp->m[mp->f[fi].mesh];
				/* a face handed back this frame is the processor's: its kept corners, below */
				if (cm->chip && ((ref & MESH_CHIP) || !bust_mchip_face_handed(cm->chip, (int)fi - cm->face0))) {
					ff_held_flush(r, &held);
					held.material = FF_KEY_NONE;
					ff_batch_flush(r, &batch);
					if (ref & MESH_CHIP) {
						bust_mchip_draw(cm->chip, r->ff, chip_texture, r);
						r->mesh_drawn += (u32)cm->faces;
					} else {
						bust_mchip_draw_face(cm->chip, r->ff, (int)fi - cm->face0, chip_texture, r);
						r->mesh_drawn++;
					}
					continue;
				}
			}
			if (r->ff) {
				/* a face the driver holds the corners of: its word and its place are all the walk reads */
				u32 const key = mp->ff_key[fi];
				int const at = mp->kept_at[fi];
				if (key != FF_KEY_NONE && at >= 0 && !(at & BUST_FF_KEEP_OWN)) {
					u32 const material = key & held.mask;
					if (material != held.material || held.n == FF_BATCH) {
						ff_held_flush(r, &held);
						ff_batch_flush(r, &batch);
						held.material = material;
						held.slot = ff_material(r, material);
					}
					int const nverts = key & FF_KEY_QUAD ? 4 : 3;
					held.at[held.n] = at;
					held.nverts[held.n++] = (u8)nverts;
					held.corners += nverts;
					continue;
				}
				ff_held_flush(r, &held);
				held.material = FF_KEY_NONE;
				ff_mesh_face(r, fi, &batch);
				continue;
			}
			if (mp->f[fi].dead) {
				continue;
			}
			run[run_n++] = fi;
			if (run_n == (int)(sizeof run / sizeof run[0])) {
				RUN_FLUSH();
			}
			continue;
		}
		if (run_n) {
			RUN_FLUSH();
		}
		if (r->ff) {   /* before the polygon's texture is asked for: one brought back takes the ready materials with it */
			ff_held_flush(r, &held);
			held.material = FF_KEY_NONE;
		}
#if defined(__GNUC__)
		/* the sorted walk jumps through the entries: the one a few ahead is fetched while this one is drawn */
		if (order && i + 4 < r->item_count && !(r->item_ref[order[i + 4]] & MESH_REF)) {
			__builtin_prefetch(&r->ents[r->item_ref[order[i + 4]]]);
		}
#endif
		gfx_entry *const e = &r->ents[ref];
		bust_poly *const p = &e->p;
		e->draw = false;   /* the back faces never got here (bust_gfx_submit) */
		if (e->flat) {   /* the layer's, in this order, after the frame */
			if (sorted) {
				flat_keep(r, p);
			}
			continue;
		}
		bust_texture const *tex = NULL;
		if (p->texture == BUST_GFX_FRAME_TEXTURE) {
			/* the drawing space's texels to the framebuffer's */
			r->frame_used = true;
			if (r->gl) {
				bust_gl_frame_used(r->gl);
			}
			VK_CALL(bust_vk_frame_used(r->vk));
			f32 const sx = (f32)r->width / (f32)bust_gfx_width(r), sy = (f32)r->height / (f32)bust_gfx_height(r);
			int *const fb = r->frame_box;
			for (int k = 0; k < p->nverts; k++) {
				p->u[k] *= sx; p->v[k] *= sy;
				int const u0 = (int)floorf(p->u[k]), v0 = (int)floorf(p->v[k]), u1 = (int)ceilf(p->u[k]), v1 = (int)ceilf(p->v[k]);
				if (fb[2] <= fb[0]) {
					fb[0] = u0; fb[1] = v0; fb[2] = u1 > u0 ? u1 : u0 + 1; fb[3] = v1 > v0 ? v1 : v0 + 1; continue;
				}
				if (u0 < fb[0]) {
					fb[0] = u0;
				}
				if (v0 < fb[1]) {
					fb[1] = v0;
				}
				if (u1 > fb[2]) {
					fb[2] = u1;
				}
				if (v1 > fb[3]) {
					fb[3] = v1;
				}
			}
			if (!gpu(r) && !ff_chip(r)) {
				if (!r->frame.w) {
					continue;
				}
				tex = &r->frame;
			}
		} else if (p->texture) {
			tex = tex_drawn(r, p->texture);
			if (!tex) {
				continue;
			}
		}
		if (gpu(r)) {
			r->gpu->f.poly_scene = e->scene;
			bust_gpu_poly(r->gpu, p);
			continue;
		}
		if (r->ff) {
			ff_batch_flush(r, &batch);
			if (r->chip_drawn) {
				bust_ff_set_depth(r->ff, chip_depth_of(r->key_bits[order ? order[i] : i]));
			}
			bust_ff_poly(r->ff, p, tex);
			continue;
		}
		e->draw = true;
		e->tex = tex;
		e->lut = tex_lut(r, tex);
		if (e->lut && p->clut_row >= tex->clut_count) {
			e->draw = false;   /* sample_texel's: no texel of that row is drawn */
		}
		f32 miny = p->y[0], maxy = p->y[0];
		for (int k = 1; k < p->nverts; k++) {
			if (p->y[k] < miny) {
				miny = p->y[k];
			}
			if (p->y[k] > maxy) {
				maxy = p->y[k];
			}
		}
		e->y0 = floor_s32(miny) - 1;
		e->y1 = floor_s32(maxy) + 1;
	}
	if (run_n) {
		RUN_FLUSH();
	}
	if (r->ff) {
		ff_held_flush(r, &held);
		ff_batch_flush(r, &batch);
		if (r->chip_drawn) {
			bust_ff_set_depth(r->ff, 0.0f);
			r->chip_drawn = false;
		}
	}
#undef RUN_FLUSH
	if (!sorted && r->flat_frame) {
		/* a depth buffer leaves the frame unsorted; the layer has none and is painted in the sort's order */
		u32 const *const fo = sort_entries(r, false);
		for (u32 i = 0; i < r->item_count; i++) {
			u32 const ref = r->item_ref[fo ? fo[i] : i];
			if (ref & MESH_REF) {
				continue;
			}
			gfx_entry const *const e = &r->ents[ref];
			if (e->flat) {
				flat_keep(r, &e->p);
			}
		}
	}
	if (!gpu(r) && !r->ff) {
		draw_software(r);
	}
	r->ent_count = 0;
	r->item_count = 0;
	flat_flush(r);
	r->ended = true;
	if (r->ff) {
		bust_ff_end(r->ff);
	}
	if (r->gl) {
		bust_gl_end(r->gl);
	}
	VK_CALL(bust_vk_end(r->vk));
}


void bust_gfx_set_scene(bust_renderer *const r, bool const on)
{
	if (r) {
		r->scene_on = on;
	}
}

void bust_gfx_set_scene_view(bust_renderer *const r, int const h, int const x_shift)
{
	if (r) {
		r->scene_h = h; r->scene_x_shift = x_shift;
	}
}

/* The scene's projection in the frame's pixels, for a shader effect's post stage (gfx_gl.h bust_gl_set_fx_view): a point
 * (x, y, z) of the view is drawn at (cx + fx x / z, cy + fy y / z), as mesh.vert projects it (OFX 256, OFY 128, the drawing
 * space's scale and its y at the top). All 0 without a scene's projection this frame. */
static void fx_view(bust_renderer const *const r, f32 v[4])
{
	if (r->scene_h <= 0) {
		v[0] = v[1] = v[2] = v[3] = 0.0f; return;
	}
	v[0] = (f32)r->scene_h * r->vsx;
	v[1] = (f32)r->scene_h * r->vsy;
	v[2] = (f32)(256 + r->scene_x_shift) * r->vsx;
	v[3] = (f32)(128 - r->view_y0) * r->vsy;
}

void bust_gfx_tile(bust_renderer *const r, int const x, int const y, int const w, int const h, u32 const rgb, s32 const depth, bust_blend const blend)
{
	bust_poly p;
	bust_poly_quad(&p, (f32)x, (f32)y, (f32)(x + w), (f32)(y + h));
	bust_poly_flat(&p, (u8)(rgb >> 16), (u8)(rgb >> 8), (u8)rgb, depth);
	p.blend = blend;
	bust_gfx_submit(r, &p);
}
