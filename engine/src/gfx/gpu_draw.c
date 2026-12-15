/* gpu_draw.c — see gpu_draw.h. */
#include "gpu_draw.h"

#include "upscale.h"

#include <math.h>
#include <string.h>

void bust_gpu_list_add(bust_gpu_list *const l, u32 const first, int const n, u32 const tex, int const blend, int const mode, int const src)
{
	if (l->idx_count + n > l->idx_cap) {
		int const nc = l->idx_cap ? l->idx_cap * 2 : 6144;
		u32 *const nn = bust_realloc(l->idx, (size_t)nc * sizeof(u32));
		if (!nn) {
			return;
		}
		l->idx = nn;
		l->idx_cap = nc;
	}
	bust_gpu_poly_indices(&l->idx[l->idx_count], first, n);
	l->idx_count += n;
	bust_gpu_batch *b = l->batch_count ? &l->batches[l->batch_count - 1] : NULL;
	if (b && b->tex == tex && b->blend == blend && b->mode == mode && b->src == src) {
		b->count += n; return;
	}
	if (l->batch_count == l->batch_cap) {
		int const nc = l->batch_cap ? l->batch_cap * 2 : 64;
		bust_gpu_batch *const nn = bust_realloc(l->batches, (size_t)nc * sizeof(bust_gpu_batch));
		if (!nn) {
			return;
		}
		l->batches = nn;
		l->batch_cap = nc;
	}
	b = &l->batches[l->batch_count++];
	b->tex = tex;
	b->blend = blend;
	b->first = l->idx_count - n;
	b->count = n;
	b->mode = mode;
	b->src = src;
}

void bust_gpu_triangles_reverse(u32 *const ix, int n)
{
	for (int a = 0, b = n - 3; a < b; a += 3, b -= 3) {
		for (int k = 0; k < 3; k++) {
			u32 const t = ix[a + k]; ix[a + k] = ix[b + k]; ix[b + k] = t;
		}
	}
}

u8 *bust_gpu_palette_rgba(bust_texture const *const t)
{
	size_t const n = (size_t)t->clut_count * 256;
	u8 *const pal = bust_alloc(n * 4);
	if (!pal) {
		return NULL;
	}
	for (size_t i = 0; i < n; i++) {
		u16 const c = t->clut[i];
		u32 const stp = (c >> 15) & 1;
		u32 const rgb = c & 0x7fff;
		pal[i * 4 + 0] = bust_expand5(c & 0x1f);
		pal[i * 4 + 1] = bust_expand5((c >> 5) & 0x1f);
		pal[i * 4 + 2] = bust_expand5((c >> 10) & 0x1f);
		pal[i * 4 + 3] = (u8)(!rgb && !stp ? 0 : (stp ? 255 : 128));
	}
	return pal;
}

bool bust_gpu_stream_reserve(bust_gpu_stream *const s, int const nv, int const ni)
{
	if (s->vtx_count + nv > s->vtx_cap) {
		int nc = s->vtx_cap ? s->vtx_cap * 2 : 4096;
		while (nc < s->vtx_count + nv) {
			nc *= 2;
		}
		bust_gpu_vtx *const n = bust_realloc(s->vtx, (size_t)nc * sizeof(bust_gpu_vtx));
		if (!n) {
			return false;
		}
		s->vtx = n;
		s->vtx_cap = nc;
	}
	if (s->idx_count + ni > s->idx_cap) {
		int nc = s->idx_cap ? s->idx_cap * 2 : 6144;
		while (nc < s->idx_count + ni) {
			nc *= 2;
		}
		u32 *const n = bust_realloc(s->idx, (size_t)nc * sizeof(u32));
		if (!n) {
			return false;
		}
		s->idx = n;
		s->idx_cap = nc;
	}
	return true;
}

void bust_gpu_stream_vtx(bust_gpu_stream *const s, u16 const tex[4], u16 const pal[4], f32 const x, f32 const y, f32 const z, f32 const u, f32 const v, f32 const row,
	u8 const r, u8 const g, u8 b, u8 const shaded, f32 w)
{
	bust_gpu_vtx *const o = &s->vtx[s->vtx_count++];
	o->x = x; o->y = y; o->z = z;
	o->u = u; o->v = v; o->row = row;
	o->r = r; o->g = g; o->b = b; o->a = shaded;
	o->w = w;
	memcpy(o->tex, tex, sizeof o->tex);
	memcpy(o->pal, pal, sizeof o->pal);
}

int bust_gpu_stream_tris(bust_gpu_stream *const s, int const nv)
{
	u32 const b = (u32)(s->vtx_count - nv);
	u32 *const o = &s->idx[s->idx_count];
	o[0] = b; o[1] = b + 1; o[2] = b + 2;
	if (nv == 4) {
		o[3] = b; o[4] = b + 2; o[5] = b + 3;
	}
	int const n = nv == 4 ? 6 : 3;
	s->idx_count += n;
	return n;
}

void bust_gpu_stream_batch(bust_gpu_stream *const s, u32 const tex, int const blend, int const count, int mode, int const src)
{
	bust_gpu_batch *b = s->batch_count ? &s->batches[s->batch_count - 1] : NULL;
	if (b && b->tex == tex && b->blend == blend && b->src == src) {
		b->count += count; return;
	}
	if (s->batch_count == s->batch_cap) {
		int const nc = s->batch_cap ? s->batch_cap * 2 : 256;
		bust_gpu_batch *const n = bust_realloc(s->batches, (size_t)nc * sizeof(bust_gpu_batch));
		if (!n) {
			return;
		}
		s->batches = n;
		s->batch_cap = nc;
	}
	b = &s->batches[s->batch_count++];
	b->tex = tex;
	b->blend = blend;
	b->first = s->idx_count - count;   /* in indices */
	b->count = count;
	b->mode = mode;
	b->src = src;
}

void bust_gpu_stream_free(bust_gpu_stream *const s)
{
	bust_free(s->vtx);
	bust_free(s->idx);
	bust_free(s->batches);
	memset(s, 0, sizeof *s);
}

void bust_gpu_frame_trim(bust_gpu_frame *const f)
{
	bust_gpu_stream_free(&f->st);
	bust_gpu_stream_free(&f->screen_st);
	bust_gpu_stream_free(&f->flat_st);
}

bool bust_gpu_shelves_place(bust_gpu_shelves *const p, int const atlas_w, int const atlas_h, int w, int h, int *ox, int *oy)
{
	if (w > atlas_w || h > atlas_h) {
		return false;
	}
	int best = -1;
	for (int i = 0; i < p->count; i++) {
		bust_gpu_shelf const *const sh = &p->shelf[i];
		if (sh->h < h || sh->h > h + h / 4 + 8 || sh->x + w > atlas_w) {
			continue;
		}
		if (best < 0 || sh->h < p->shelf[best].h) {
			best = i;
		}
	}
	if (best < 0) {
		int const sh_h = (h + 7) & ~7;
		if (p->top + sh_h > atlas_h) {
			return false;
		}
		if (p->count == p->cap) {
			int nc = p->cap ? p->cap * 2 : 64;
			bust_gpu_shelf *const n = bust_realloc(p->shelf, (size_t)nc * sizeof(bust_gpu_shelf));
			if (!n) {
				return false;
			}
			p->shelf = n;
			p->cap = nc;
		}
		best = p->count++;
		p->shelf[best] = (bust_gpu_shelf){ p->top, sh_h, 0 };
		p->top += sh_h;
	}
	*ox = p->shelf[best].x;
	*oy = p->shelf[best].y;
	p->shelf[best].x += w;
	return true;
}

/* ── the textures ── */

bool bust_gpu_atlas_put(bust_gpu_atlas *const a, bust_gpu_tex *const e)
{
	int ox, oy;
	int const s = e->scale > 1 ? e->scale : 1;
	if (a->pal_next + e->rows <= a->pal_h && bust_gpu_shelves_place(&a->packer, a->w, a->h, e->w * s, e->h * s, &ox, &oy)) {
		e->atlas = true;
		e->ax = ox;
		e->ay = oy;
		e->pbase = a->pal_next;
		e->pcap = e->rows;
		a->pal_next += e->rows;
		return true;
	}
	a->no_room = true;
	a->want += (long)e->w * s * e->h * s;
	if (a->pal_next + e->rows > a->pal_h) {
		a->pal_grow = a->pal_h < a->pal_max_h;
	} else {
		a->grow = a->h < a->max_h;
	}
	return false;
}

void bust_gpu_atlas_empty(bust_gpu_atlas *a)
{
	a->grow = a->pal_grow = false;
	a->packer.count = 0;
	a->packer.top = 0;
	a->pal_next = 0;
	a->lost = 0;
	a->want = 0;
	a->no_room = false;
	a->layout++;
	a->repacking = true;
}

u8 const *bust_gpu_scaled_part(bust_texture const *const t, int const s, int const x, int const y, int const w, int const h, int *const stride, bool *const owned)
{
	if (t->patch && t->scale == s) {
		int const tw = (int)t->w, th = (int)t->h;
		int const ox = ((x - t->patch_at[0]) % tw + tw) % tw, oy = ((y - t->patch_at[1]) % th + th) % th;
		if (ox + w <= t->patch_at[2] && oy + h <= t->patch_at[3]) {
			*owned = false;
			*stride = t->patch_at[2] * s;
			return t->patch + (size_t)oy * (size_t)s * (size_t)*stride + (size_t)ox * (size_t)s;
		}
	}
	if (t->scaled && t->scale == s) {
		*owned = false;
		*stride = (int)t->w * s;
		return t->scaled + (size_t)y * s * t->w * s + (size_t)x * s;
	}
	u8 *const part = bust_alloc((size_t)w * h * s * s);
	*owned = part != NULL;
	*stride = w * s;
	if (part) {
		bust_upscale_live(t, s, x, y, w, h, part, (size_t)w * s);
	}
	return part;
}

u8 const *bust_gpu_plane(bust_gpu_tex const *const e, bust_texture const *const t, bool *const owned)
{
	*owned = e->scale > 1 && !t->scaled;
	if (e->scale > 1 && t->scaled) {
		return t->scaled;   /* gfx.c tex_plane's */
	}
	if (!*owned) {
		return t->index;
	}
	u8 *const p = bust_alloc((size_t)t->w * e->scale * (size_t)t->h * e->scale);
	if (p) {
		bust_upscale_live(t, e->scale, 0, 0, (int)t->w, (int)t->h, p, (size_t)t->w * e->scale);
	} else {
		bust_errorf("gfx: texture of %d x %d not scaled %dX: out of memory\n", e->w, e->h, e->scale);
	}
	return p;
}

void bust_gpu_tex_keep(bust_gpu_atlas *a, bust_gpu_tex *const e, bust_texture const *const t, int const x, int const y, int w, int h, bool const palette)
{
	if (palette) {
		bust_texels_palette(&e->tk, t, e->rows, &a->texels_count);
	}
	bust_texels_cells(&e->tk, t, e->w, e->h, e->rows, e->mode == 1 ? e->scale : 1, x, y, w, h, &a->texels_count);
}

u8 *bust_gpu_direct_rgba(bust_texture const *const t)
{
	size_t const n = (size_t)t->w * t->h;
	u8 *const px = bust_alloc(n * 4);
	if (!px) {
		return NULL;
	}
	memcpy(px, t->rgba, n * 4);
	for (size_t i = 0; i < n; i++) {
		u8 const a = px[i * 4 + 3];
		px[i * 4 + 3] = a == 0 ? 0 : (a == 254 ? 255 : 128);
	}
	return px;
}

void bust_gpu_direct_alpha_back(u8 *const px, size_t const n)
{
	for (size_t i = 0; i < n; i++) {
		u8 const a = px[i * 4 + 3]; px[i * 4 + 3] = a == 0 ? 0 : a == 255 ? 254 : 255;
	}
}

/* ── a frame ── */

bool bust_gpu_frame_flat_place(bust_gpu_frame *const f, bust_gpu_atlas *a, u8 row[256 * 4])
{
	int ox = 0, oy = 0;
	if (a->pal_next >= a->pal_h || !bust_gpu_shelves_place(&a->packer, a->w, a->h, 1, 1, &ox, &oy)) {
		return false;
	}
	memset(row, 128, 256 * 4);
	f->flat_tex[0] = (u16)ox; f->flat_tex[1] = (u16)oy; f->flat_tex[2] = 1; f->flat_tex[3] = 1;
	f->flat_pal[0] = (u16)a->pal_next; f->flat_pal[1] = 1; f->flat_pal[2] = 1; f->flat_pal[3] = 0;
	a->pal_next++;
	return true;
}

static void stream_clear(bust_gpu_stream *const s) { s->vtx_count = s->idx_count = s->batch_count = 0; }

void bust_gpu_frame_begin(bust_gpu_frame *const f, u32 const clear_color)
{
	stream_clear(&f->st);
	stream_clear(&f->screen_st);
	stream_clear(&f->flat_st);
	f->pre_count = f->post_count = 0;
	f->ended = false;
	f->mesh_frame = false;
	f->clear_color = clear_color;
	f->order_state = 0;
	f->order_next = 0;
	f->rank_next = 0;
	f->wave = 1;
	f->wave_writer = false;
	f->cut.idx_count = f->cut.batch_count = 0;
	f->blended.idx_count = f->blended.batch_count = 0;
	f->morder_lo = f->morder_hi = 0;
}

void bust_gpu_frame_free(bust_gpu_frame *const f)
{
	bust_gpu_stream_free(&f->st);
	bust_gpu_stream_free(&f->screen_st);
	bust_gpu_stream_free(&f->flat_st);
	bust_free(f->pre);
	bust_free(f->post);
	bust_free(f->cut.idx);
	bust_free(f->cut.batches);
	bust_free(f->blended.idx);
	bust_free(f->blended.batches);
	bust_free(f->morder);
	memset(f, 0, sizeof *f);
}

static void rect_add(bust_gpu_rect **const list, int *const count, int *const cap, bust_gpu_rect const r)
{
	if (*count == *cap) {
		int const nc = *cap ? *cap * 2 : 1024;
		bust_gpu_rect *const n = bust_realloc(*list, (size_t)nc * sizeof(bust_gpu_rect));
		if (!n) {
			return;
		}
		*list = n;
		*cap = nc;
	}
	(*list)[(*count)++] = r;
}

void bust_gpu_frame_rect(bust_gpu_frame *const f, int const x, int const y, int const w, int const h, u32 const color)
{
	if (w <= 0 || h <= 0) {
		return;
	}
	int const x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
	int const x1 = x + w > f->w ? f->w : x + w, y1 = y + h > f->h ? f->h : y + h;
	if (x1 <= x0 || y1 <= y0) {
		return;
	}
	bust_gpu_rect const r = { (s16)x0, (s16)y0, (s16)(x1 - x0), (s16)(y1 - y0), color };
	if (f->ended) {
		rect_add(&f->post, &f->post_count, &f->post_cap, r);
	} else {
		rect_add(&f->pre, &f->pre_count, &f->pre_cap, r);
	}
}

static inline void push_vtx(bust_gpu_frame *const f, f32 const x, f32 const y, f32 const z, f32 const u, f32 const v, f32 const row, u8 const r, u8 const g, u8 const b, u8 const shaded, f32 const w)
{
	bust_gpu_stream_vtx(&f->st, f->cur_tex, f->cur_pal, x, y, z, u, v, row, r, g, b, shaded, w);
}

void bust_gpu_frame_quad(bust_gpu_frame *const f, int const x, int const y, int const w, int const h, u32 const color)
{
	if (!bust_gpu_stream_reserve(&f->st, 4, 6)) {
		return;
	}
	u8 const r = (u8)(color >> 16), g = (u8)(color >> 8), b = (u8)color;
	f32 const x0 = (f32)x, y0 = (f32)y, x1 = (f32)(x + w), y1 = (f32)(y + h), z = f->quad_z;
	memcpy(f->cur_tex, f->flat_tex, sizeof f->cur_tex);
	memcpy(f->cur_pal, f->flat_pal, sizeof f->cur_pal);
	push_vtx(f, x0, y0, z, 0, 0, 0, r, g, b, 0, 0.0f);
	push_vtx(f, x1, y0, z, 0, 0, 0, r, g, b, 0, 0.0f);
	push_vtx(f, x1, y1, z, 0, 0, 0, r, g, b, 0, 0.0f);
	push_vtx(f, x0, y1, z, 0, 0, 0, r, g, b, 0, 0.0f);
	bust_gpu_stream_batch(&f->st, BUST_GPU_ATLAS, BUST_BLEND_OPAQUE, bust_gpu_stream_tris(&f->st, 4), 0, 0);
}

/* Whether this frame's polygons are drawn in the painter's order through the depth buffer, decided at the frame's first
 * polygon: the sort is the depth (no depth buffer of the settings'), and no vertex has a distance of its own for the GPU
 * to cut at the near plane (the meshes on whole pixels), since a polygon's depth is then its place and not its distance.
 * Under the scene's depth the frame is ordered another way (order_state 3, order_scene): the tested faces go first by
 * their own depth, the rest is painted over them in its order (scene_indices). */
static bool order_frame(bust_gpu_frame *const f)
{
	if (f->in_layer) {
		return false;
	}
	if (!f->order_state) {
		f->order_state = f->order_on && !f->depth_buffer && !f->order_barred && (!f->mesh_frame || f->mesh_whole) ? 1
			: f->order_scene_on && f->depth_buffer == BUST_DEPTH_SCENE && !f->order_barred ? 3 : 2;
	}
	return f->order_state == 1;
}

static bool order_scene(bust_gpu_frame *const f)
{
	if (f->in_layer) {
		return false;
	}
	(void)order_frame(f);
	return f->order_state == 3;
}

/* An ordered scene frame's waves. The painter's draw paints a tested polygon (the scene's depth's zgroup) where it is not
 * behind the tested ones painted before it, and any other polygon untested, over all that was painted before it. Here
 * the tested polygons' opaque texels are drawn first, by their own depth alone (their order is free: each is a step
 * nearer than the one painted before it, bust_gfx_rank_bias), and the rest after them in the painter's order. What an
 * untested polygon may cover is then told by a number instead of by the order: each run of polygons that are not
 * tested writers starts a wave; a tested polygon writes the wave it was painted in into the stencil with its depth, and
 * a polygon of wave j is drawn where the stencil holds a wave under j: over the tested ones painted before it, under
 * those painted after it. Seven bits hold a wave: past BUST_GPU_WAVE_LAST a tested polygon stays in the painter's list
 * (LATE), painted in its place with the depth test as the painter's draw paints it. */
static inline int wave_writer(bust_gpu_frame *const f)
{
	if (f->wave > BUST_GPU_WAVE_LAST) {
		return 0;
	}
	f->wave_writer = true;
	return f->wave;
}

static inline int wave_tester(bust_gpu_frame *const f)
{
	if (f->wave_writer) {
		f->wave_writer = false; f->wave++;
	}
	return f->wave;
}

/* A polygon's indices into the frame's own list (the caller reserved them) and its batch. */
static inline void add_solid(bust_gpu_frame *const f, u32 const first, int const n, u32 const key, int const blend, int mode, int const src)
{
	bust_gpu_poly_indices(&f->st.idx[f->st.idx_count], first, n);
	f->st.idx_count += n;
	bust_gpu_stream_batch(&f->st, key, blend, n, mode, src);
}

/* A polygon of an ordered scene frame (order_scene) into its lists, by whether it is tested (blend | 0x200, not masked)
 * and the kinds of texel it spans. A tested one's opaque texels: the main list (solid) when it spans no transparent texel,
 * else `cut`, with its wave; unblended, every texel but the transparent; blended and textured, the ones without the STP
 * bit (| 0x800), its texels with the bit going to `blended` as a polygon of the next wave. Every other polygon goes to
 * `blended` whole, in the painter's order, with the wave it is painted in: both passes of a blended textured one
 * (BUST_GPU_WHOLE), the shader without the test where it spans no transparent texel (BUST_GPU_SOLID). */
static inline void scene_indices(bust_gpu_frame *const f, u32 const first, int const n, u32 const key, u32 const akey, int const blend, int const mode, int const src,
	int const texels)
{
	int const bl = blend & 0xff, flags = blend & ~0xff;
	bool const mask = (blend & 0x100) != 0, tested = (blend & 0x200) != 0 && !mask, flat = !mode;
	bool const opaque = flat || (texels & BUST_TEXELS_OPAQUE), stp = !flat && (texels & BUST_TEXELS_STP), clear = !flat && (texels & BUST_TEXELS_CLEAR);
	if (bl == BUST_BLEND_OPAQUE && !opaque && !stp) {
		return;   /* transparent texels alone: nothing is drawn */
	}
	if (tested && bl == BUST_BLEND_OPAQUE) {
		int const w = wave_writer(f);
		if (!w) {
			bust_gpu_list_add(&f->blended, first, n, akey, blend | BUST_GPU_LATE | (clear ? 0 : BUST_GPU_SOLID) | BUST_GPU_WAVE_LAST << BUST_GPU_WAVE_SHIFT, mode, src);
		} else if (!clear) {
			add_solid(f, first, n, akey, blend | w << BUST_GPU_WAVE_SHIFT, mode, src);
		} else {
			bust_gpu_list_add(&f->cut, first, n, akey, blend | w << BUST_GPU_WAVE_SHIFT, mode, src);
		}
		return;
	}
	if (tested && !flat) {
		if (opaque) {
			int const w = wave_writer(f);
			if (!w) {
				bust_gpu_list_add(&f->blended, first, n, key, blend | BUST_GPU_WHOLE | BUST_GPU_LATE | BUST_GPU_WAVE_LAST << BUST_GPU_WAVE_SHIFT, mode, src);
				return;
			}
			if (!clear && !stp) {
				add_solid(f, first, n, akey, flags | BUST_BLEND_OPAQUE | w << BUST_GPU_WAVE_SHIFT, mode, src);
			} else {
				bust_gpu_list_add(&f->cut, first, n, akey, flags | BUST_BLEND_OPAQUE | 0x800 | w << BUST_GPU_WAVE_SHIFT, mode, src);
			}
		}
		if (stp) {
			bust_gpu_list_add(&f->blended, first, n, akey, blend | wave_tester(f) << BUST_GPU_WAVE_SHIFT, mode, src);
		}
		return;
	}
	/* painted over what was painted before it: untested, or tested against the depth without writing it (flat and blended) */
	bool const two = !flat && bl != BUST_BLEND_OPAQUE;
	bust_gpu_list_add(&f->blended, first, n, two ? key : akey, blend | (two ? BUST_GPU_WHOLE : 0) | (bl == BUST_BLEND_OPAQUE && !clear ? BUST_GPU_SOLID : 0)
		| wave_tester(f) << BUST_GPU_WAVE_SHIFT, mode, src);
}

/* A polygon of an ordered frame into its lists, by the kinds of texel it spans (BUST_TEXELS_*; a flat polygon's mode
 * is 0). Unblended, every texel but the transparent ones is drawn: solid (the main lists) when it spans none, else
 * `cut`. Blended and textured, its texels without the STP bit are drawn opaque (solid when it spans no other kind, else
 * `cut`, | 0x800) and those with it blended (`blended`); a list it has no texel for is left out. Flat and blended, or
 * masked (the stencil needs it in the order, both its passes): `blended`. akey: the key of its texels' batch drawn in
 * one pass (the atlas's whatever its blend): its opaque texels, and in `blended` its STP-set ones unless it is masked;
 * key: a masked one's, its two passes drawn batch by batch as the painter's batches have them. */
static inline void order_indices(bust_gpu_frame *const f, u32 const first, int const n, u32 key, u32 akey, int const blend, int mode, int const src, int const texels)
{
	int const bl = blend & 0xff;
	bool const mask = (blend & 0x100) != 0, flat = !mode;
	bool const opaque = flat || (texels & BUST_TEXELS_OPAQUE), stp = !flat && (texels & BUST_TEXELS_STP), clear = !flat && (texels & BUST_TEXELS_CLEAR);
	bool solid = false, cut = false, blended = false;
	if (mask || (flat && bl != BUST_BLEND_OPAQUE)) {
		blended = true;
	} else if (bl == BUST_BLEND_OPAQUE) {
		solid = !clear && (opaque || stp); cut = clear && (opaque || stp);
	} else {
		solid = opaque && !clear && !stp; cut = opaque && !solid; blended = stp;
	}
	if (solid) {
		add_solid(f, first, n, akey, BUST_BLEND_OPAQUE, mode, src);
	}
	if (cut) {
		bust_gpu_list_add(&f->cut, first, n, akey, bl == BUST_BLEND_OPAQUE ? BUST_BLEND_OPAQUE : BUST_BLEND_OPAQUE | 0x800, mode, src);
	}
	if (blended) {
		bust_gpu_list_add(&f->blended, first, n, mask ? key : akey, blend, mode, src);
	}
}

/* The kinds of texel a textured polygon's corners span. */
static int poly_span_texels(bust_gpu_frame *const f, bust_poly const *const p, bust_gpu_tex const *const t)
{
	f32 u0 = p->u[0], u1 = u0, v0 = p->v[0], v1 = v0;
	for (int i = 1; i < p->nverts; i++) {
		f32 const pu = p->u[i], pv = p->v[i];
		if (pu < u0) {
			u0 = pu;
		}
		if (pu > u1) {
			u1 = pu;
		}
		if (pv < v0) {
			v0 = pv;
		}
		if (pv > v1) {
			v1 = pv;
		}
	}
	int const m = bust_gpu_texel_margin(t);
	return bust_texels_memo_of(&f->tmemo, p->texture, &t->tk, t->mode, t->w, t->h, t->rows, (int)p->clut_row,
		(int)floorf(u0) - m, (int)floorf(v0) - m, (int)floorf(u1) + m, (int)floorf(v1) + m);
}

/* A texture's place as the vertices address it: aTex, and aPal's first three. */
static void tex_place(bust_gpu_tex const *const t, u16 tex[4], u16 pal[4])
{
	tex[0] = (u16)(t->atlas ? t->ax : 0); tex[1] = (u16)(t->atlas ? t->ay : 0);
	bool const scaled = t->mode == 1 && t->scale > 1;
	tex[2] = (u16)(t->w | (scaled ? (t->scale - 1) << BUST_GPU_SCALE_SHIFT | (t->filter ? BUST_GPU_FILTER_BIT : 0) : 0));
	tex[3] = (u16)(t->h | (scaled && t->filter == BUST_UPSCALE_FILTER_CONTOUR ? BUST_GPU_CONTOUR_BIT : 0));
	pal[0] = (u16)(t->atlas ? t->pbase : 0); pal[1] = (u16)t->rows; pal[2] = (u16)t->mode;
}

void bust_gpu_frame_poly(bust_gpu_frame *const f, bust_poly const *const p, bust_gpu_tex const *const t)
{
	int const ni = p->nverts == 4 ? 6 : 3;
	if (!bust_gpu_stream_reserve(&f->st, p->nverts, ni)) {
		return;
	}
	bool const frame = p->texture == BUST_GFX_FRAME_TEXTURE;
	bool const scene = f->depth_buffer == BUST_DEPTH_SCENE;
	bool const zg = (f->depth_buffer == 2 || scene) && p->zgroup;   /* its own batch, depth-tested */
	/* | 0x400: a 2D part's under the whole depth buffer, painted untested */
	int blend = (int)p->blend | (p->mask ? 0x100 : 0) | (zg ? 0x200 : 0) | (f->depth_buffer == 1 && p->no_depth ? 0x400 : 0);
	u32 key = BUST_GPU_ATLAS, akey = BUST_GPU_ATLAS;   /* akey: the batch of its texels drawn in one pass, in an ordered frame */
	int mode = 0;
	memcpy(f->cur_tex, f->flat_tex, sizeof f->cur_tex);
	memcpy(f->cur_pal, f->flat_pal, sizeof f->cur_pal);
	if (frame) {
		/* the frame's copy is made at the end, before the draw: its batch is skipped there when there is none */
		key = akey = BUST_GFX_FRAME_TEXTURE;
		mode = 2;
		f->cur_tex[0] = 0; f->cur_tex[1] = 0;   /* a direct texture's place: the shader adds it to the texel */
		f->cur_tex[2] = (u16)f->w; f->cur_tex[3] = (u16)f->h;
		f->cur_pal[2] = 2;
	} else if (p->texture) {
		if (!t || !t->mode) {
			return;   /* a texture that is gone: nothing to draw */
		}
		mode = t->mode;
		tex_place(t, f->cur_tex, f->cur_pal);
		akey = t->atlas ? BUST_GPU_ATLAS : p->texture;
		key = (blend & 0xff) == BUST_BLEND_OPAQUE ? akey : p->texture;
		if (f->in_layer && mode == 1 && t->scale > 1 && t->filter) {
			blend |= BUST_GPU_FILTERED | (t->filter == BUST_UPSCALE_FILTER_CONTOUR ? BUST_GPU_LETTER : 0);
		}
	}
	bool const ordered = order_frame(f), waves = order_scene(f);
	f32 const oz = ordered ? bust_gpu_order_depth(f->order_next++) : 0.0f;
	f32 const step = scene && zg ? bust_gfx_rank_bias(f->rank_next++) : 0.0f;   /* nearer than the polygons painted before it */
	u8 const shaded = bust_poly_shaded(p) ? 255 : 0;
	bool const persp = bust_poly_perspective(p);
	for (int i = 0; i < p->nverts; i++) {   /* each corner once; the triangles are 0 1 2 (and 0 2 3) */
		s32 d = p->depth[i];
		if (d < 0) {
			d = 0;
		}
		if (d > 0xffff) {
			d = 0xffff;
		}
		f32 sz = 0.0f;
		if (scene && zg) {
			sz = bust_gfx_scene_depth(p, i) - step;
			if (sz < 0.0f) {
				sz = 0.0f;
			}
		}
		/* the vertex's aPal.w: the scene's part (the shade stage's fx_part), and above it the corner's light (fx_light) */
		f->cur_pal[3] = f->poly_scene ? (u16)(f->poly_scene | p->light[i] << 8) : 0;
		push_vtx(f, p->x[i], p->y[i],
			ordered ? oz : scene && zg ? sz : f->depth_buffer == 2 && !zg ? 1.0f   /* the far plane: resets the dancers' depth */
				: f->mesh_frame ? bust_gfx_mesh_depth(d) : (f32)d / 65535.0f,
			p->u[i], frame && f->frame_up ? (f32)f->h - p->v[i] : p->v[i], (f32)p->clut_row,
			p->r[i], p->g[i], p->b[i], shaded, persp ? p->vz[i] : 0.0f);
	}
	if (ordered || waves) {
		int const texels = mode && !frame ? poly_span_texels(f, p, t) : BUST_TEXELS_ALL;
		if (waves) {
			scene_indices(f, (u32)(f->st.vtx_count - p->nverts), ni, key, akey, blend, mode, 0, texels);
		} else {
			order_indices(f, (u32)(f->st.vtx_count - p->nverts), ni, key, akey, blend, mode, 0, texels);
		}
		return;
	}
	bust_gpu_stream_batch(&f->st, key, blend, bust_gpu_stream_tris(&f->st, p->nverts), mode, 0);
}

void bust_gpu_frame_layer_poly(bust_gpu_frame *const f, bust_gpu_stream *const layer, bust_poly const *const p, bust_gpu_tex const *const t)
{
	if (p->texture == BUST_GFX_FRAME_TEXTURE) {
		return;
	}
	int const depth = f->depth_buffer;
	f->depth_buffer = 0;
	f->in_layer = true;
	bust_gpu_stream_swap(&f->st, layer);
	bust_gpu_frame_poly(f, p, t);
	bust_gpu_stream_swap(&f->st, layer);
	f->in_layer = false;
	f->depth_buffer = depth;
}

void bust_gpu_frame_flat_rect(bust_gpu_frame *const f, int const x, int const y, int const w, int const h, u32 const color)
{
	if (w <= 0 || h <= 0) {
		return;
	}
	bust_gpu_stream_swap(&f->st, &f->flat_st);
	bust_gpu_frame_quad(f, x, y, w, h, color);
	bust_gpu_stream_swap(&f->st, &f->flat_st);
}

bool bust_gpu_frame_mesh_place(bust_gpu_frame const *const f, bust_gpu_tex const *const t, bust_mesh_pface *const pf, u16 tex[4], u16 pal[4])
{
	memcpy(tex, f->flat_tex, sizeof f->flat_tex);   /* as bust_gpu_frame_poly places a polygon's */
	memcpy(pal, f->flat_pal, sizeof f->flat_pal);
	pf->key = BUST_GPU_ATLAS;
	pf->mode = 0;
	pf->atlas = true;
	if (!pf->texture) {
		return true;
	}
	if (!t || !t->mode) {
		return false;
	}
	tex_place(t, tex, pal);
	pf->mode = (u8)t->mode;
	pf->atlas = t->atlas;
	pf->key = t->atlas && pf->blend == BUST_BLEND_OPAQUE ? BUST_GPU_ATLAS : pf->texture;
	return true;
}

/* The corners [lo, hi) of the faces lo..hi into the range of depths this frame wrote. */
static void morder_range(bust_gpu_frame *const f, u32 lo, u32 hi)
{
	int const a = (int)lo * 4, b = (int)hi * 4 + 4;
	if (f->morder_hi <= f->morder_lo) {
		f->morder_lo = a; f->morder_hi = b;
	}
	if (a < f->morder_lo) {
		f->morder_lo = a;
	}
	if (b > f->morder_hi) {
		f->morder_hi = b;
	}
}

void bust_gpu_frame_mesh_faces(bust_gpu_frame *const f, bust_mesh_pface const *const pool, int const total, u32 const *const face, int const n)
{
	if (n <= 0 || total <= 0 || !bust_gpu_stream_reserve(&f->st, 0, 12 * n)) {
		return;
	}
	bool const ordered = order_frame(f), scene = f->depth_buffer == BUST_DEPTH_SCENE && !ordered, waves = order_scene(f);
	if (!ordered && !scene) {
		int const zg = f->depth_buffer == 2 ? 0x200 : 0;
		for (int i = 0; i < n; i++) {
			bust_mesh_pface const *const pf = &pool[face[i]];
			add_solid(f, face[i] * 4, pf->nverts == 4 ? 6 : 3, pf->key, pf->blend | (pf->zgroup ? zg : 0), pf->mode, 1);
		}
		return;
	}
	/* an ordered frame: each face's place in the order as its corners' depth (mesh.vert aOrder), then its lists; the
	 * scene's depth: each zgroup face's step nearer for its place among them */
	if (total * 4 > f->morder_cap) {
		int nc = f->morder_cap ? f->morder_cap : 16384;
		while (nc < total * 4) {
			nc *= 2;
		}
		f32 *const nn = bust_realloc(f->morder, (size_t)nc * sizeof(f32));
		if (!nn) {
			return;
		}
		f->morder = nn;
		f->morder_cap = nc;
	}
	f32 *const mo = f->morder;
	u32 lo = face[0], hi = face[0];
	if (scene) {
		for (int i = 0; i < n; i++) {
			u32 const fi = face[i], first = fi * 4;
			bust_mesh_pface const *const pf = &pool[fi];
			f32 const step = pf->zgroup ? bust_gfx_rank_bias(f->rank_next++) : 0.0f;
			mo[first] = step; mo[first + 1] = step; mo[first + 2] = step; mo[first + 3] = step;
			if (fi < lo) {
				lo = fi;
			}
			if (fi > hi) {
				hi = fi;
			}
			if (waves) {   /* the tested faces' opaque texels first, the rest in the painter's order (scene_indices) */
				scene_indices(f, first, pf->nverts == 4 ? 6 : 3, pf->key, pf->atlas ? BUST_GPU_ATLAS : pf->key, pf->blend | (pf->zgroup ? 0x200 : 0), pf->mode, 1,
					pf->key == BUST_GFX_FRAME_TEXTURE ? BUST_TEXELS_ALL : pf->texels);
				continue;
			}
			add_solid(f, first, pf->nverts == 4 ? 6 : 3, pf->key, pf->blend | (pf->zgroup ? 0x200 : 0), pf->mode, 1);
		}
		if (waves) {   /* the run's outlines after it, as below: tested faces without a texel */
			for (int i = 0; i < n; i++) {
				bust_mesh_pface const *const pf = &pool[face[i]];
				if (pf->hull) {
					scene_indices(f, face[i] * 4, pf->nverts == 4 ? 6 : 3, BUST_GPU_ATLAS, BUST_GPU_ATLAS, BUST_BLEND_OPAQUE | 0x200 | BUST_GPU_HULL, 0, 1, BUST_TEXELS_OPAQUE);
				}
			}
			morder_range(f, lo, hi);
			return;
		}
		/* the run's faces of an outlined part again, as its hull (gfx.h bust_gfx_set_outline): tested and written as the
		 * faces themselves, right after them in the painter's order, so what is painted later treats the line as the part */
		for (int i = 0; i < n; i++) {
			bust_mesh_pface const *const pf = &pool[face[i]];
			if (pf->hull) {
				add_solid(f, face[i] * 4, pf->nverts == 4 ? 6 : 3, BUST_GPU_ATLAS, BUST_BLEND_OPAQUE | 0x200 | BUST_GPU_HULL, 0, 1);
			}
		}
		morder_range(f, lo, hi);
		return;
	}
	u32 place = f->order_next;
	bust_gpu_batch *solid = NULL;   /* the solid list's last batch while this run's last face went into it */
	for (int i = 0; i < n; i++) {
		u32 const fi = face[i], first = fi * 4;
		bust_mesh_pface const *const pf = &pool[fi];
		f32 const oz = bust_gpu_order_depth(place++);
		mo[first] = oz; mo[first + 1] = oz; mo[first + 2] = oz; mo[first + 3] = oz;
		if (fi < lo) {
			lo = fi;
		}
		if (fi > hi) {
			hi = fi;
		}
		u32 const key = pf->key, akey = pf->atlas ? BUST_GPU_ATLAS : key;
		int const ni = pf->nverts == 4 ? 6 : 3;
		int const texels = key == BUST_GFX_FRAME_TEXTURE ? BUST_TEXELS_ALL : pf->texels;
		/* most faces are unblended with no transparent texel: order_indices' solid list, written here */
		if (pf->blend == BUST_BLEND_OPAQUE && (!pf->mode || (!(texels & BUST_TEXELS_CLEAR) && (texels & (BUST_TEXELS_OPAQUE | BUST_TEXELS_STP))))) {
			bust_gpu_poly_indices(&f->st.idx[f->st.idx_count], first, ni);
			f->st.idx_count += ni;
			if (solid && solid->tex == akey) {
				solid->count += ni;
			} else {
				bust_gpu_stream_batch(&f->st, akey, BUST_BLEND_OPAQUE, ni, pf->mode, 1);
				solid = f->st.batch_count ? &f->st.batches[f->st.batch_count - 1] : NULL;
				if (solid && (solid->tex != akey || solid->blend != BUST_BLEND_OPAQUE || solid->src != 1)) {
					solid = NULL;   /* no room was made for it */
				}
			}
			continue;
		}
		solid = NULL;
		order_indices(f, first, ni, key, akey, pf->blend, pf->mode, 1, texels);
	}
	f->order_next = place;
	morder_range(f, lo, hi);
}
