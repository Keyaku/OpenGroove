/* gpu_draw.c — see gpu_draw.h. */
#include "gpu_draw.h"

#include "upscale.h"

#include <limits.h>
#include <math.h>
#include <stdlib.h>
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
	if (a->pal_next + e->rows <= a->pal_h
			&& bust_gpu_shelves_place(&a->packer, a->w, a->h, e->w * s + 2 * BUST_GPU_RING, e->h * s + 2 * BUST_GPU_RING, &ox, &oy)) {
		e->atlas = true;
		e->ax = ox + BUST_GPU_RING;
		e->ay = oy + BUST_GPU_RING;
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

int bust_gpu_ring_parts(int const pw, int const ph, int const x, int const y, int const w, int const h, bust_gpu_ring_part out[8])
{
	bool const left = x == 0, right = x + w == pw, top = y == 0, bottom = y + h == ph;
	int n = 0;
	if (left) {
		out[n++] = (bust_gpu_ring_part){ 0, 0, 1, h, pw, y };
	}
	if (right) {
		out[n++] = (bust_gpu_ring_part){ w - 1, 0, 1, h, -1, y };
	}
	if (top) {
		out[n++] = (bust_gpu_ring_part){ 0, 0, w, 1, x, ph };
	}
	if (bottom) {
		out[n++] = (bust_gpu_ring_part){ 0, h - 1, w, 1, x, -1 };
	}
	if (left && top) {
		out[n++] = (bust_gpu_ring_part){ 0, 0, 1, 1, pw, ph };
	}
	if (right && top) {
		out[n++] = (bust_gpu_ring_part){ w - 1, 0, 1, 1, -1, ph };
	}
	if (left && bottom) {
		out[n++] = (bust_gpu_ring_part){ 0, h - 1, 1, 1, pw, -1 };
	}
	if (right && bottom) {
		out[n++] = (bust_gpu_ring_part){ w - 1, h - 1, 1, 1, -1, -1 };
	}
	return n;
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

/* ── the store ── */

/* Room in the store's tables for texture `id`. */
static bool store_reserve(bust_gpu_store *const s, u32 const id)
{
	if (id <= s->tex_cap) {
		return true;
	}
	u32 cap = s->tex_cap ? s->tex_cap : 64;
	while (cap < id) {
		cap *= 2;
	}
	u16 *const head = bust_realloc(s->head, cap * sizeof *head);
	if (!head) {
		return false;
	}
	s->head = head;
	u32 *const written = bust_realloc(s->written, cap * sizeof *written);
	if (!written) {
		return false;
	}
	s->written = written;
	memset(head + s->tex_cap, 0, (cap - s->tex_cap) * sizeof *head);
	memset(written + s->tex_cap, 0, (cap - s->tex_cap) * sizeof *written);
	s->tex_cap = cap;
	return true;
}

void bust_gpu_store_written(bust_gpu_store *const s, u32 const id)
{
	if (!s->on || !id || !store_reserve(s, id)) {
		return;
	}
	s->written[id - 1] = s->frame;
	for (int i = s->head[id - 1]; i; i = s->view[i - 1].next) {
		s->view[i - 1].written = s->frame;
	}
}

void bust_gpu_store_row(bust_gpu_store *const s, u32 const id, int const row)
{
	if (!s->on || !id || id > s->tex_cap) {
		return;
	}
	for (int i = s->head[id - 1]; i; i = s->view[i - 1].next) {
		if (s->view[i - 1].row == row) {
			s->view[i - 1].written = s->frame;
		}
	}
}

void bust_gpu_store_rect(bust_gpu_store *const s, bust_gpu_tex const *const t, u32 const id, int const x, int const y, int const w, int const h)
{
	if (!s->on || !id || id > s->tex_cap) {
		return;
	}
	int const sc = t->scale > 1 ? t->scale : 1, pw = t->w * sc, ph = t->h * sc;
	for (int i = s->head[id - 1]; i; i = s->view[i - 1].next) {
		bust_gpu_view *const v = &s->view[i - 1];
		if (!v->ready) {
			continue;   /* resolved whole when it is made ready */
		}
		/* the plane's texels the view holds, its ring among them; a texel written is also the ring's one a plane away */
		int const vx0 = v->x0 * sc - 1, vy0 = v->y0 * sc - 1, vx1 = v->x1 * sc + 1, vy1 = v->y1 * sc + 1;
		for (int k = 0; k < 9; k++) {
			int const ox = (k % 3 - 1) * pw, oy = (k / 3 - 1) * ph;
			int const a0 = x * sc + ox > vx0 ? x * sc + ox : vx0, b0 = y * sc + oy > vy0 ? y * sc + oy : vy0;
			int const a1 = (x + w) * sc + ox < vx1 ? (x + w) * sc + ox : vx1, b1 = (y + h) * sc + oy < vy1 ? (y + h) * sc + oy : vy1;
			if (a1 <= a0 || b1 <= b0) {
				continue;
			}
			if (s->patch_count == s->patch_cap) {
				int const cap = s->patch_cap ? s->patch_cap * 2 : 64;
				bust_gpu_store_job *const n = bust_realloc(s->patch, (size_t)cap * sizeof *n);
				if (!n) {
					v->written = s->frame;   /* the whole view, in its step */
					break;
				}
				s->patch = n;
				s->patch_cap = cap;
			}
			s->patch[s->patch_count++] = (bust_gpu_store_job){ v->sx + a0 - v->x0 * sc, v->sy + b0 - v->y0 * sc, a1 - a0, b1 - b0, a0, b0, id, v->row };
		}
	}
}

void bust_gpu_store_drop(bust_gpu_store *const s, u32 const id)
{
	if (!s->on || !id || id > s->tex_cap) {
		return;
	}
	for (int i = s->head[id - 1]; i;) {
		bust_gpu_view *const v = &s->view[i - 1];
		int const next = v->next;
		s->lost += (long)v->texels;
		memset(v, 0, sizeof *v);
		v->next = (u16)s->view_free;
		s->view_free = i;
		i = next;
	}
	s->head[id - 1] = 0;
	s->written[id - 1] = s->frame;
	int n = 0;
	for (int i = 0; i < s->patch_count; i++) {   /* its texels' rectangles too */
		if (s->patch[i].tex != id) {
			s->patch[n++] = s->patch[i];
		}
	}
	s->patch_count = n;
}

void bust_gpu_store_clear(bust_gpu_store *const s)
{
	if (!s->on) {
		return;
	}
	s->view_count = 0;
	s->view_free = 0;
	if (s->tex_cap) {
		memset(s->head, 0, s->tex_cap * sizeof *s->head);
	}
	s->sky_count = 0;
	s->used = s->lost = 0;
	s->patch_count = 0;
	s->reset = true;
	s->fresh = true;
	s->reset_at = s->frame + BUST_GPU_STORE_QUIET;
}

bool bust_gpu_store_stop(bust_gpu_store *const s)
{
	bool any = false;
	for (int i = 0; i < s->view_count; i++) {
		any |= s->view[i].ready;
		s->view[i].ready = false;
	}
	s->patch_count = 0;
	return any;
}

void bust_gpu_store_free(bust_gpu_store *const s)
{
	bust_free(s->view);
	bust_free(s->head);
	bust_free(s->written);
	bust_free(s->job);
	bust_free(s->patch);
	bust_free(s->order);
	bust_free(s->sky);
	memset(s, 0, sizeof *s);
}

/* Whether a view of t's palette row `row` can be: an unfiltered plane in the atlas (any indexed texture's where the back
 * end resolves the views from the textures themselves: any_plane), small enough for a vertex to carry the view's origin. */
static inline bool store_holds(bust_gpu_store const *const s, bust_gpu_tex const *const t, int const row)
{
	int const sc = t->scale > 1 ? t->scale : 1;
	return t->mode == 1 && (t->atlas || s->any_plane) && !(t->scale > 1 && t->filter) && row >= 0 && row < t->rows
		&& t->w * sc <= BUST_GPU_STORE_BIAS && t->h * sc <= BUST_GPU_STORE_BIAS;
}

bool bust_gpu_store_ask(bust_gpu_store *const s, bust_gpu_tex const *const t, u32 const id, int const row, f32 const u0, f32 const v0, f32 const u1, f32 const v1,
	u16 org[2])
{
	if (!s->on || row > 0xffff || !store_holds(s, t, row) || !store_reserve(s, id)) {
		return false;
	}
	/* the texels the polygon's fragments may be in but one past each end (the ring's): the box's sides on multiples of 4,
	 * a texel wide at least */
	int x0 = (int)floorf(u0) & ~3, y0 = (int)floorf(v0) & ~3, x1 = ((int)ceilf(u1) + 3) & ~3, y1 = ((int)ceilf(v1) + 3) & ~3;
	x1 = x1 > x0 ? x1 : x0 + 4;
	y1 = y1 > y0 ? y1 : y0 + 4;
	x1 = x1 < t->w ? x1 : t->w;
	y1 = y1 < t->h ? y1 : t->h;
	if (x1 <= x0) {   /* on the far edge alone */
		x0 = (t->w - 1) & ~3;
	}
	if (y1 <= y0) {
		y0 = (t->h - 1) & ~3;
	}
	bust_gpu_view *v = NULL;
	for (int i = s->head[id - 1]; i; i = s->view[i - 1].next) {
		if (s->view[i - 1].row == row) {
			v = &s->view[i - 1];
			break;
		}
	}
	if (!v) {
		int at = s->view_free;
		if (at) {
			s->view_free = s->view[at - 1].next;
		} else {
			if (s->view_count == s->view_cap) {
				int const cap = s->view_cap ? s->view_cap * 2 : 256;
				bust_gpu_view *const n = cap <= 0xffff ? bust_realloc(s->view, (size_t)cap * sizeof *n) : NULL;
				if (!n) {
					return false;
				}
				s->view = n;
				s->view_cap = cap;
			}
			at = ++s->view_count;
		}
		v = &s->view[at - 1];
		memset(v, 0, sizeof *v);
		v->tex = id;
		v->row = (u16)row;
		v->next = s->head[id - 1];
		s->head[id - 1] = (u16)at;
		v->quiet = BUST_GPU_STORE_QUIET;
		v->written = s->written[id - 1];
		v->wx0 = (s16)x0; v->wy0 = (s16)y0; v->wx1 = (s16)x1; v->wy1 = (s16)y1;
		v->asked = s->frame;
		return false;
	}
	if (v->ready && x0 >= v->x0 && y0 >= v->y0 && x1 <= v->x1 && y1 <= v->y1) {
		int const sc = t->scale > 1 ? t->scale : 1;
		org[0] = (u16)(v->sx - v->x0 * sc + BUST_GPU_STORE_BIAS);
		org[1] = (u16)(v->sy - v->y0 * sc + BUST_GPU_STORE_BIAS);
		return true;
	}
	if (x0 < v->wx0 || y0 < v->wy0 || x1 > v->wx1 || y1 > v->wy1) {
		v->wx0 = (s16)(x0 < v->wx0 ? x0 : v->wx0); v->wy0 = (s16)(y0 < v->wy0 ? y0 : v->wy0);
		v->wx1 = (s16)(x1 > v->wx1 ? x1 : v->wx1); v->wy1 = (s16)(y1 > v->wy1 ? y1 : v->wy1);
		v->asked = s->frame;
	}
	return false;
}

/* The store's sizes: the first that takes `need` texels and a rectangle w x h among those the back end makes (the last of
 * them when none does). At four bytes a texel: 2, 4, 8, 16, 24 and 32 MB. */
static void store_size(bust_gpu_store const *const s, long const need, int const w, int const h, int *const ow, int *const oh)
{
	static int const sizes[][2] = { { 1024, 512 }, { 2048, 512 }, { 2048, 1024 }, { 4096, 1024 }, { 4096, 1536 }, { 4096, 2048 } };
	*ow = sizes[0][0];
	*oh = sizes[0][1];
	for (size_t i = 0; i < sizeof sizes / sizeof sizes[0]; i++) {
		if (sizes[i][0] > s->max_w || sizes[i][1] > s->max_h) {
			break;
		}
		*ow = sizes[i][0];
		*oh = sizes[i][1];
		if ((long)*ow * *oh >= need && *ow >= w && *oh >= h) {
			break;
		}
	}
}

/* Room for a rectangle w x h in the store, under its skyline: the lowest place that takes it, the leftmost of those; the
 * skyline then runs over it (what lay under the rectangle's row beside lower columns is lost). A store has one size until
 * its next reset, so its views are packed closer than an atlas's shelves pack: by height first, any height beside any. */
static bool store_place(bust_gpu_store *const s, int const w, int const h, int *const ox, int *const oy)
{
	if (w > s->w || h > s->h) {
		return false;
	}
	if (s->sky_count + 2 > s->sky_cap) {
		int const cap = s->sky_cap ? s->sky_cap * 2 : 64;
		struct bust_gpu_sky *const n = bust_realloc(s->sky, (size_t)cap * sizeof *n);
		if (!n) {
			return false;
		}
		s->sky = n;
		s->sky_cap = cap;
	}
	if (!s->sky_count) {
		s->sky[0] = (struct bust_gpu_sky){ 0, (u16)s->w, 0 };
		s->sky_count = 1;
	}
	int best = -1, by = 0;
	for (int i = 0; i < s->sky_count && s->sky[i].x + w <= s->w; i++) {
		int y = 0;
		for (int j = i, left = w; left > 0; j++) {   /* the runs under the rectangle from run i's first column */
			y = s->sky[j].y > y ? s->sky[j].y : y;
			left -= s->sky[j].w;
		}
		if (y + h <= s->h && (best < 0 || y < by)) {
			best = i;
			by = y;
		}
	}
	if (best < 0) {
		return false;
	}
	int const x = s->sky[best].x;
	*ox = x;
	*oy = by;
	/* the rectangle's run in before run `best`; the runs it covers go, the last one's rest stays */
	memmove(&s->sky[best + 1], &s->sky[best], (size_t)(s->sky_count - best) * sizeof *s->sky);
	s->sky_count++;
	s->sky[best] = (struct bust_gpu_sky){ (u16)x, (u16)w, by + h };
	int j = best + 1;
	while (j < s->sky_count && s->sky[j].x + s->sky[j].w <= x + w) {
		j++;
	}
	if (j < s->sky_count && s->sky[j].x < x + w) {
		s->sky[j].w = (u16)(s->sky[j].x + s->sky[j].w - (x + w));
		s->sky[j].x = (u16)(x + w);
	}
	memmove(&s->sky[best + 1], &s->sky[j], (size_t)(s->sky_count - j) * sizeof *s->sky);
	s->sky_count -= j - (best + 1);
	return true;
}

/* qsort's: the views by their asked boxes' height, the tallest first (store_sort the views). */
static bust_gpu_view const *store_sort;
static int store_taller(void const *const a, void const *const b)
{
	bust_gpu_view const *const va = &store_sort[*(u16 const *)a], *const vb = &store_sort[*(u16 const *)b];
	int const ha = va->wy1 - va->wy0, hb = vb->wy1 - vb->wy0;
	return ha != hb ? hb - ha : (int)*(u16 const *)a - (int)*(u16 const *)b;
}

/* Room for one more of the step's rectangles; false out of memory. */
static bool store_room(bust_gpu_store *const s)
{
	if (s->job_count < s->job_cap) {
		return true;
	}
	int const cap = s->job_cap ? s->job_cap * 2 : 256;
	bust_gpu_store_job *const n = bust_realloc(s->job, (size_t)cap * sizeof *n);
	if (!n) {
		return false;
	}
	s->job = n;
	s->job_cap = cap;
	return true;
}

/* v's box and its ring among them (store_room first). */
static void store_job(bust_gpu_store *const s, bust_gpu_view const *const v, int const sc)
{
	s->job[s->job_count++] = (bust_gpu_store_job){ v->sx - 1, v->sy - 1, (v->x1 - v->x0) * sc + 2, (v->y1 - v->y0) * sc + 2, v->x0 * sc - 1, v->y0 * sc - 1,
		v->tex, v->row };
}

int bust_gpu_store_frame(bust_gpu_store *const s, bust_gpu const *const g, bool const hold, bool *const remake, bool *const changed)
{
	*remake = *changed = false;
	s->job_count = 0;
	if (!s->on) {
		return 0;
	}
	s->frame++;
	bool sorted = false;
	if (s->reset && (s32)(s->frame - s->reset_at) >= 0) {
		/* nothing drawn since the reset was called reads the store: emptied, at the size the boxes asked for take */
		long need = 0;
		int bw = 0, bh = 0;
		for (int i = 0; i < s->view_count; i++) {
			bust_gpu_view *const v = &s->view[i];
			if (!v->tex) {
				continue;
			}
			v->x0 = v->y0 = v->x1 = v->y1 = 0;
			v->texels = 0;
			bust_gpu_tex const *const t = bust_gpu_tex_of(g, v->tex);
			if (!t || !store_holds(s, t, v->row) || v->wx1 <= v->wx0) {
				continue;
			}
			int const sc = t->scale > 1 ? t->scale : 1, w = (v->wx1 - v->wx0) * sc + 2, h = (v->wy1 - v->wy0) * sc + 2;
			need += (long)w * h;
			bw = w > bw ? w : bw;
			bh = h > bh ? h : bh;
		}
		int w, h;
		need += need / 4;   /* a quarter for the shelves' gaps */
		store_size(s, need > s->min_texels ? need : s->min_texels, bw, bh, &w, &h);
		if (!s->fresh && (long)w * h < (long)s->w * s->h) {
			w = s->w; h = s->h;
		}
		s->min_texels = 0;
		sorted = true;
		*remake = w != s->w || h != s->h;
		s->w = w;
		s->h = h;
		s->sky_count = 0;
		s->used = s->lost = 0;
		s->reset = s->fresh = false;
		s->reset_last = s->frame;
		s->patch_count = 0;
	}
	/* what was written into the planes of the views this frame's polygons were placed by */
	for (int i = 0; i < s->patch_count; i++) {
		if (store_room(s)) {
			s->job[s->job_count++] = s->patch[i];
		}
	}
	s->patch_count = 0;
	if (sorted) {   /* every view is placed again: the tallest first (the heights are the planes' own: a round's are of one scale) */
		if (s->order_cap < s->view_count) {
			u16 *const n = bust_realloc(s->order, (size_t)s->view_cap * sizeof *n);
			sorted = n != NULL;
			if (n) {
				s->order = n;
				s->order_cap = s->view_cap;
			}
		}
		for (int i = 0; sorted && i < s->view_count; i++) {
			s->order[i] = (u16)i;
		}
		if (sorted && s->view_count) {   /* a store of no view has no order to sort (and no array: qsort may not be given none) */
			store_sort = s->view;
			qsort(s->order, (size_t)s->view_count, sizeof *s->order, store_taller);
		}
	}
	bool full = false;
	long live = BUST_GPU_STORE_LIVE;
	for (int n = 0; n < s->view_count; n++) {
		bust_gpu_view *const v = &s->view[sorted ? s->order[n] : n];
		if (!v->tex) {
			continue;
		}
		bust_gpu_tex const *const t = bust_gpu_tex_of(g, v->tex);
		if (!t || !store_holds(s, t, v->row)) {
			*changed |= v->ready;
			v->ready = false;
			continue;
		}
		int const sc = t->scale > 1 ? t->scale : 1;
		u32 const written = v->written;
		if (v->ready && written >= v->resolved) {
			/* written since: this frame's polygons were placed by the view, so it is resolved again. It stays where the
			 * frame's share of such texels takes it (a palette that cycles); else it is left, one that no frame's share
			 * takes until its texture stands still, each time for twice as long */
			if (store_room(s)) {
				store_job(s, v, sc);
			}
			if ((long)v->texels <= live) {
				live -= (long)v->texels;
				v->resolved = s->frame;
				continue;
			}
			v->ready = false;
			if ((long)v->texels > BUST_GPU_STORE_LIVE) {
				v->quiet = (u16)(v->quiet * 2 < BUST_GPU_STORE_QUIET_MAX ? v->quiet * 2 : BUST_GPU_STORE_QUIET_MAX);
			}
			*changed = true;
			continue;
		}
		if (hold || s->reset || v->wx1 <= v->wx0) {
			continue;
		}
		bool const moved = v->wx0 != v->x0 || v->wy0 != v->y0 || v->wx1 != v->x1 || v->wy1 != v->y1;
		/* its box settled and not just turned away (right after a reset each is placed as it stands, the tallest first), and
		 * its plane and row still, or its texels within the frame's share of those written */
		if ((v->ready && !moved) || (!sorted && (s->frame - v->asked < BUST_GPU_STORE_QUIET || (v->tried && s->frame - v->tried < BUST_GPU_STORE_QUIET)))) {
			continue;
		}
		int const w = (v->wx1 - v->wx0) * sc + 2, h = (v->wy1 - v->wy0) * sc + 2;
		bool const recent = s->frame - written < v->quiet;
		if ((recent && (long)w * h > live) || !store_room(s)) {
			continue;
		}
		if (moved) {
			int ox, oy;
			if (!store_place(s, w, h, &ox, &oy)) {
				full = true;
				v->tried = s->frame;
				continue;
			}
			s->lost += (long)v->texels;
			s->used += (long)w * h;
			v->texels = (u32)(w * h);
			v->x0 = v->wx0; v->y0 = v->wy0; v->x1 = v->wx1; v->y1 = v->wy1;
			v->sx = (u16)(ox + 1);
			v->sy = (u16)(oy + 1);
		}
		if (recent) {
			live -= (long)w * h;
		}
		store_job(s, v, sc);
		v->ready = true;
		v->resolved = s->frame;
		*changed = true;
	}
	/* no room. Right after a reset, every view placed again in the best order: the image is too small, and the next reset
	 * follows at once with a larger one. Else a reset packs them again, where that can give room: a larger image is to be
	 * had, or the views that moved left a quarter of this one behind. */
	int mw, mh;
	store_size(s, LONG_MAX, 0, 0, &mw, &mh);
	bool const larger = (long)mw * mh > (long)s->w * s->h;
	if (full && !s->reset && (sorted ? larger : (larger || s->lost * 4 >= (long)s->w * s->h) && s->frame - s->reset_last >= 4 * BUST_GPU_STORE_QUIET)) {
		if (sorted) {
			s->min_texels = (long)s->w * s->h + 1;
		}
		s->reset = true;
		s->reset_at = s->frame + 1;
		*changed |= bust_gpu_store_stop(s);
	}
	return s->job_count;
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
	f->plain.idx_count = f->plain.batch_count = 0;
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
	bust_free(f->plain.idx);
	bust_free(f->plain.batches);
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

/* An untextured polygon's mark: it reads the neutral texel, at the place its corners name (their texels are 0, 0). None in
 * a layer, whose pipelines wrap. */
static inline int inside_flag(bust_gpu_frame const *const f) { return f->inside_on && !f->in_layer ? BUST_GPU_INSIDE : 0; }

/* A rectangle's four corners (the caller reserved them). */
static void quad_corners(bust_gpu_frame *const f, int const x, int const y, int const w, int const h, u32 const color)
{
	u8 const r = (u8)(color >> 16), g = (u8)(color >> 8), b = (u8)color;
	f32 const x0 = (f32)x, y0 = (f32)y, x1 = (f32)(x + w), y1 = (f32)(y + h), z = f->quad_z;
	memcpy(f->cur_tex, f->flat_tex, sizeof f->cur_tex);
	memcpy(f->cur_pal, f->flat_pal, sizeof f->cur_pal);
	push_vtx(f, x0, y0, z, 0, 0, 0, r, g, b, 0, 0.0f);
	push_vtx(f, x1, y0, z, 0, 0, 0, r, g, b, 0, 0.0f);
	push_vtx(f, x1, y1, z, 0, 0, 0, r, g, b, 0, 0.0f);
	push_vtx(f, x0, y1, z, 0, 0, 0, r, g, b, 0, 0.0f);
}

void bust_gpu_frame_quad(bust_gpu_frame *const f, int const x, int const y, int const w, int const h, u32 const color)
{
	if (!bust_gpu_stream_reserve(&f->st, 4, 6)) {
		return;
	}
	quad_corners(f, x, y, w, h, color);
	bust_gpu_stream_batch(&f->st, BUST_GPU_ATLAS, BUST_BLEND_OPAQUE | inside_flag(f), bust_gpu_stream_tris(&f->st, 4), 0, 0);
}

void bust_gpu_frame_solid_quad(bust_gpu_frame *const f, int const x, int const y, int const w, int const h, u32 const color)
{
	if (!f->plain_on) {
		bust_gpu_frame_quad(f, x, y, w, h, color);
		return;
	}
	if (!bust_gpu_stream_reserve(&f->st, 4, 0)) {
		return;
	}
	quad_corners(f, x, y, w, h, color);
	bust_gpu_list_add(&f->plain, (u32)(f->st.vtx_count - 4), 6, BUST_GPU_ATLAS, BUST_BLEND_OPAQUE | inside_flag(f), 0, 0);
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

/* A solid polygon of an ordered frame: an untextured one into `plain` where the frame has it (an outline's hull has a
 * shader of its own), any other into the frame's own list. They are drawn by their depth alone: which list a polygon is
 * in changes a pixel only where two polygons of different lists have the same depth to the last bit (the first drawn
 * stands there; in one list, the one painted last). */
static inline void add_ordered_solid(bust_gpu_frame *const f, u32 const first, int const n, u32 const key, int const blend, int mode, int const src)
{
	if (f->plain_on && !mode && !(blend & BUST_GPU_HULL)) {
		bust_gpu_list_add(&f->plain, first, n, key, blend, 0, src);
		return;
	}
	add_solid(f, first, n, key, blend, mode, src);
}

/* A polygon of an ordered scene frame (order_scene) into its lists, by whether it is tested (blend | 0x200, not masked)
 * and the kinds of texel it spans. A tested one's opaque texels: the main list (solid) when it spans no transparent texel,
 * else `cut`, with its wave; unblended, every texel but the transparent; blended and textured, the ones without the STP
 * bit (| 0x800), its texels with the bit going to `blended` as a polygon of the next wave. Every other polygon goes to
 * `blended` whole, in the painter's order, with the wave it is painted in: both passes of a blended textured one that
 * spans texels without the STP bit (BUST_GPU_WHOLE), the blended pass alone of one that spans none, the shader without
 * the test where it spans no transparent texel (BUST_GPU_SOLID). */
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
			add_ordered_solid(f, first, n, akey, blend | w << BUST_GPU_WAVE_SHIFT, mode, src);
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
				add_ordered_solid(f, first, n, akey, flags | BUST_BLEND_OPAQUE | w << BUST_GPU_WAVE_SHIFT, mode, src);
			} else {
				bust_gpu_list_add(&f->cut, first, n, akey, flags | BUST_BLEND_OPAQUE | 0x800 | w << BUST_GPU_WAVE_SHIFT, mode, src);
			}
		}
		if (stp) {
			bust_gpu_list_add(&f->blended, first, n, akey, blend | wave_tester(f) << BUST_GPU_WAVE_SHIFT, mode, src);
		}
		return;
	}
	/* painted over what was painted before it: untested, or tested against the depth without writing it (flat and blended).
	 * A blended textured one has both its passes only where it spans a texel without the STP bit (or is masked): with
	 * STP-set texels alone the first pass would shade the whole polygon and draw no pixel of it. */
	bool const two = !flat && bl != BUST_BLEND_OPAQUE && (mask || opaque);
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
	int const bl = blend & 0xff, in = blend & (BUST_GPU_INSIDE | BUST_GPU_STORED);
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
		add_ordered_solid(f, first, n, akey, BUST_BLEND_OPAQUE | in, mode, src);
	}
	if (cut) {
		bust_gpu_list_add(&f->cut, first, n, akey, (bl == BUST_BLEND_OPAQUE ? BUST_BLEND_OPAQUE : BUST_BLEND_OPAQUE | 0x800) | in, mode, src);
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
	bool inside = true;   /* an untextured one reads the neutral texel where its corners name it: their texels are 0, 0 */
	bool stored = false, near = false;
	/* row_keys with a store, an unblended polygon outside the layers: drawn in the store's batch, an untextured one too */
	bool const merged = f->row_keys && f->store && f->store->w && !f->in_layer && (blend & 0xff) == BUST_BLEND_OPAQUE;
	bool plain = false;   /* an untextured polygon in the store's batch: it reads no texel of it (aPal's fourth) */
	f32 su = 0.0f, sv = 0.0f;   /* row_keys: the whole periods taken off the corners' texels */
	memcpy(f->cur_tex, f->flat_tex, sizeof f->cur_tex);
	memcpy(f->cur_pal, f->flat_pal, sizeof f->cur_pal);
	if (merged && !p->texture) {
		plain = stored = true;
		f->cur_tex[0] = f->cur_tex[1] = BUST_GPU_STORE_BIAS;
	}
	if (frame) {
		/* the frame's copy is made at the end, before the draw: its batch is skipped there when there is none */
		key = akey = BUST_GFX_FRAME_TEXTURE;
		mode = 2;
		inside = false;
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
		if (f->row_keys) {
			if (mode == 1) {
				if (p->clut_row >= (u32)t->rows || p->clut_row >= BUST_GPU_ROW_MAX || p->texture >> BUST_GPU_ROW_SHIFT) {
					return;   /* a row its palette has not: nothing is drawn (the palette shaders' own test) */
				}
				key = akey = bust_gpu_row_key(p->texture, p->clut_row);
			}
			f32 u0 = p->u[0], u1 = u0, v0 = p->v[0], v1 = v0;
			for (int i = 1; i < p->nverts; i++) {
				u0 = p->u[i] < u0 ? p->u[i] : u0;
				u1 = p->u[i] > u1 ? p->u[i] : u1;
				v0 = p->v[i] < v0 ? p->v[i] : v0;
				v1 = p->v[i] > v1 ? p->v[i] : v1;
			}
			inside = u0 >= 0.0f && v0 >= 0.0f && u1 <= (f32)t->w && v1 <= (f32)t->h;
			if (!inside) {   /* from the period its least corner is in: a sampler without highp floats has few bits past a texture's size */
				f32 const tw = (f32)t->w, th = (f32)t->h;
				su = tw * floorf(u0 / tw);
				sv = th * floorf(v0 / th);
				su -= su > u0 ? tw : 0.0f;
				sv -= sv > v0 ? th : 0.0f;
				near = u1 - su <= 2.0f * tw && v1 - sv <= 2.0f * th;
			} else if (merged && mode == 1 && bust_gpu_store_ask(f->store, t, p->texture, (int)p->clut_row, u0, v0, u1, v1, f->cur_tex)) {
				stored = true;   /* its texels in the store: the vertices' place is the view's origin, the batch the store's */
				key = akey = BUST_GPU_ATLAS;
			}
		}
		if (f->in_layer && mode == 1 && t->scale > 1 && t->filter) {
			blend |= BUST_GPU_FILTERED | (t->filter == BUST_UPSCALE_FILTER_CONTOUR ? BUST_GPU_LETTER : 0);
		}
		if (f->inside_on && !f->in_layer) {
			f32 u0 = p->u[0], u1 = u0, v0 = p->v[0], v1 = v0;
			for (int i = 1; i < p->nverts; i++) {
				u0 = p->u[i] < u0 ? p->u[i] : u0;
				u1 = p->u[i] > u1 ? p->u[i] : u1;
				v0 = p->v[i] < v0 ? p->v[i] : v0;
				v1 = p->v[i] > v1 ? p->v[i] : v1;
			}
			inside = bust_gpu_tex_inside(t, u0, v0, u1, v1);
			/* its texels in the store: the vertices' place is the view's origin, their mode 3 (the vertex shaders') */
			stored = inside && f->store && bust_gpu_store_ask(f->store, t, p->texture, (int)p->clut_row, u0, v0, u1, v1, f->cur_tex);
			if (stored) {
				f->cur_pal[2] = 3;
			}
		}
	}
	blend |= (inside ? (f->row_keys ? BUST_GPU_INSIDE : inside_flag(f)) : 0) | (stored ? BUST_GPU_STORED : 0) | (near ? BUST_GPU_NEAR : 0);
	if (f->row_keys) {   /* aPal there: the corners' least colour, which the shader adds to the rest of each (few bits of a float to interpolate) */
		u8 lo[3] = { p->r[0], p->g[0], p->b[0] };
		for (int i = 1; i < p->nverts; i++) {
			lo[0] = p->r[i] < lo[0] ? p->r[i] : lo[0];
			lo[1] = p->g[i] < lo[1] ? p->g[i] : lo[1];
			lo[2] = p->b[i] < lo[2] ? p->b[i] : lo[2];
		}
		f->cur_pal[0] = lo[0]; f->cur_pal[1] = lo[1]; f->cur_pal[2] = lo[2];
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
		f->cur_pal[3] = f->row_keys ? plain : f->poly_scene ? (u16)(f->poly_scene | p->light[i] << 8) : 0;
		push_vtx(f, p->x[i], p->y[i],
			ordered ? oz : scene && zg ? sz : f->depth_buffer == 2 && !zg ? 1.0f   /* the far plane: resets the dancers' depth */
				: f->mesh_frame ? bust_gfx_mesh_depth(d) : (f32)d / 65535.0f,
			mode ? p->u[i] - su : 0.0f, !mode ? 0.0f : frame && f->frame_up ? (f32)f->h - p->v[i] : p->v[i] - sv, (f32)p->clut_row,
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

bool bust_gpu_frame_mesh_place(bust_gpu_frame const *const f, bust_gpu_tex const *const t, bust_mesh_pface *const pf, s16 const uv[4][2], int const row, u16 tex[4],
	u16 pal[4])
{
	memcpy(tex, f->flat_tex, sizeof f->flat_tex);   /* as bust_gpu_frame_poly places a polygon's */
	memcpy(pal, f->flat_pal, sizeof f->flat_pal);
	pf->key = BUST_GPU_ATLAS;
	pf->mode = 0;
	pf->atlas = true;
	pf->inside = true;   /* an untextured face's texels are 0, 0 (gfx.c bust_gfx_mesh_create) */
	pf->stored = false;
	if (!pf->texture) {
		return true;
	}
	if (!t || !t->mode) {
		return false;
	}
	tex_place(t, tex, pal);
	pf->mode = (u8)t->mode;
	pf->atlas = t->atlas;
	int u0 = uv[0][0], u1 = u0, v0 = uv[0][1], v1 = v0;
	for (int k = 1; k < pf->nverts; k++) {
		u0 = uv[k][0] < u0 ? uv[k][0] : u0;
		u1 = uv[k][0] > u1 ? uv[k][0] : u1;
		v0 = uv[k][1] < v0 ? uv[k][1] : v0;
		v1 = uv[k][1] > v1 ? uv[k][1] : v1;
	}
	pf->inside = bust_gpu_tex_inside(t, (f32)u0, (f32)v0, (f32)u1, (f32)v1);
	if (pf->inside && f->inside_on && f->store && bust_gpu_store_ask(f->store, t, pf->texture, row, (f32)u0, (f32)v0, (f32)u1, (f32)v1, tex)) {
		pf->stored = true;
		pal[2] = 3;
	}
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

/* A face's marks for its batch: `in` the frame's (inside_flag) where its texels lie inside its texture, and the store's. */
static inline int face_marks(bust_mesh_pface const *const pf, int const in) { return (pf->inside ? in : 0) | (pf->stored ? BUST_GPU_STORED : 0); }

void bust_gpu_frame_mesh_faces(bust_gpu_frame *const f, bust_mesh_pface const *const pool, int const total, u32 const *const face, int const n)
{
	if (n <= 0 || total <= 0 || !bust_gpu_stream_reserve(&f->st, 0, 12 * n)) {
		return;
	}
	bool const ordered = order_frame(f), scene = f->depth_buffer == BUST_DEPTH_SCENE && !ordered, waves = order_scene(f);
	int const in = inside_flag(f);
	if (!ordered && !scene) {
		int const zg = f->depth_buffer == 2 ? 0x200 : 0;
		for (int i = 0; i < n; i++) {
			bust_mesh_pface const *const pf = &pool[face[i]];
			add_solid(f, face[i] * 4, pf->nverts == 4 ? 6 : 3, pf->key, pf->blend | (pf->zgroup ? zg : 0) | face_marks(pf, in), pf->mode, 1);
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
				scene_indices(f, first, pf->nverts == 4 ? 6 : 3, pf->key, pf->atlas ? BUST_GPU_ATLAS : pf->key, pf->blend | (pf->zgroup ? 0x200 : 0) | face_marks(pf, in), pf->mode, 1,
					pf->key == BUST_GFX_FRAME_TEXTURE ? BUST_TEXELS_ALL : pf->texels);
				continue;
			}
			add_solid(f, first, pf->nverts == 4 ? 6 : 3, pf->key, pf->blend | (pf->zgroup ? 0x200 : 0) | face_marks(pf, in), pf->mode, 1);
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
		int const sb = BUST_BLEND_OPAQUE | face_marks(pf, in);   /* a solid face's batch */
		/* most faces are unblended with no transparent texel: order_indices' solid list, written here */
		if (pf->blend == BUST_BLEND_OPAQUE && (!pf->mode || (!(texels & BUST_TEXELS_CLEAR) && (texels & (BUST_TEXELS_OPAQUE | BUST_TEXELS_STP))))) {
			if (!pf->mode && f->plain_on) {   /* add_ordered_solid's: the solid list's run goes on past it */
				bust_gpu_list_add(&f->plain, first, ni, akey, sb, 0, 1);
				continue;
			}
			bust_gpu_poly_indices(&f->st.idx[f->st.idx_count], first, ni);
			f->st.idx_count += ni;
			if (solid && solid->tex == akey && solid->blend == sb) {
				solid->count += ni;
			} else {
				bust_gpu_stream_batch(&f->st, akey, sb, ni, pf->mode, 1);
				solid = f->st.batch_count ? &f->st.batches[f->st.batch_count - 1] : NULL;
				if (solid && (solid->tex != akey || solid->blend != sb || solid->src != 1)) {
					solid = NULL;   /* no room was made for it */
				}
			}
			continue;
		}
		solid = NULL;
		order_indices(f, first, ni, key, akey, pf->blend | face_marks(pf, in), pf->mode, 1, texels);
	}
	f->order_next = place;
	morder_range(f, lo, hi);
}
