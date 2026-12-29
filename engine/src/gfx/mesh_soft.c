/* mesh_soft.c — a mesh's faces transformed, tested and lit on the processor (mesh_soft.h). */
#include "mesh_soft.h"

#include <string.h>

#include "../model/light.h"
#include "../util/gte.h"

typedef struct {
	s16 p[3];
	u16 node;
} soft_point;

/* In a shade's `fresh`: its colour of this frame is made, and its direct words. */
enum { FRESH = 1, FRESH_DIRECT = 2 };

/* A corner's colour source: a shade record under its lighting node, or a literal colour (`lit` clear: the normal and
 * the node are zero). */
typedef struct {
	s16 n[3];
	u16 node;
	u32 base;   /* r | g << 8 | b << 16, the record's squarings << 24 */
	bool lit;
} soft_shade;

typedef struct {
	u16 p[4];       /* each corner's point and shade */
	u16 s[4];
	s16 uv[4][2];
	u8 flags, nverts;
	bool textured;
} soft_face;

/* A node's points: where they lie in the table, their box in the node's space, and whether every face that names one
 * of them names no other node's (a face across two nodes is not told by one node's box). */
typedef struct {
	int first, count;
	s16 lo[3], hi[3];
	bool alone;
} soft_run;

struct bust_msoft {
	soft_face *face;
	soft_point *point;
	soft_run *run;      /* by the node's number less node0 */
	soft_shade *shade;
	s16 (*scr)[2];      /* a point's screen x, y of this frame, before the x shift */
	u16 *sz;            /* a point's SZ3 of this frame */
	f32 *depth;         /* and the depth a chip tests it at, in a frame that asks for it (bust_msoft_frame.depths) */
	u32 *col;           /* a shade's colour of this frame, where `fresh` has FRESH */
	u32 (*dcol)[2];     /* and as a direct corner's word, of an untextured face and of a textured one, where it has FRESH_DIRECT */
	u8 *fresh;
	s16 (*llm)[3][3];   /* the frame's light matrices of the mesh's nodes */
	int faces, points, shades, node0, nodes;
	int skipped;        /* bust_msoft_skipped */
	s32 reach;          /* the points' largest coordinate, as a size */
	bust_msoft_frame f;
	bool whole;         /* the frame's offset is a whole one (bust_msoft_whole) */
	s32 y0;             /* then that offset */
	bust_light light;
	bool light_narrow;  /* its colour sums stay within 32 bits (light.h bust_light_narrow) */
};

/* An open-addressed table of the indices of `words`-word keys, for the tables' making. */
typedef struct {
	u32 *slot;   /* index + 1; 0 empty */
	u32 cap;
} dedupe;

static bool dedupe_init(dedupe *const d, u32 const most)
{
	d->cap = 64;
	while (d->cap < most * 2u) {
		d->cap *= 2;
	}
	d->slot = bust_calloc(d->cap, sizeof *d->slot);
	return d->slot != NULL;
}

static u32 hash_words(u32 const *const w, int const n)
{
	u32 h = 0x9e3779b1u;
	for (int i = 0; i < n; i++) {
		h = (h ^ w[i]) * 0x85ebca6bu;
		h ^= h >> 15;
	}
	return h;
}

static soft_point point_of(bust_mesh_rec const *const c, int const k)
{
	return (soft_point){ { c->pos[k][0], c->pos[k][1], c->pos[k][2] }, (u16)c->pos[k][3] };
}

static soft_shade shade_of(bust_mesh_rec const *const c, int const k)
{
	if (!(c->flags & BUST_MVTX_LIT)) {
		return (soft_shade){ { 0, 0, 0 }, 0, c->base[k] & 0xffffffu, false };
	}
	return (soft_shade){ { c->nrm[k][0], c->nrm[k][1], c->nrm[k][2] }, (u16)c->nrm[k][3], c->base[k], true };
}

void bust_msoft_destroy(bust_msoft *const m)
{
	if (!m) {
		return;
	}
	bust_free(m->face); bust_free(m->point); bust_free(m->run); bust_free(m->shade); bust_free(m->scr); bust_free(m->sz); bust_free(m->depth); bust_free(m->col); bust_free(m->dcol); bust_free(m->fresh);
	bust_free(m->llm);
	bust_free(m);
}

bust_msoft *bust_msoft_create(bust_mesh_rec const *const v, bust_mesh_gface const *const faces, int const nfaces, int const node0, int const nodes)
{
	if (!v || !faces || nfaces <= 0 || nodes <= 0) {
		return NULL;
	}
	bust_msoft *const m = bust_calloc(1, sizeof *m);
	dedupe dp = { 0 }, ds = { 0 };
	u32 const corners = (u32)nfaces * 4u;
	soft_point *const pt = bust_alloc(corners * sizeof *pt);
	soft_shade *const sh = bust_alloc(corners * sizeof *sh);
	bool ok = m && pt && sh && dedupe_init(&dp, corners) && dedupe_init(&ds, corners);
	if (ok) {
		m->face = bust_calloc((size_t)nfaces, sizeof *m->face);
		m->llm = bust_calloc((size_t)nodes, sizeof *m->llm);
		m->run = bust_calloc((size_t)nodes, sizeof *m->run);
		ok = m->face && m->llm && m->run;
	}
	u32 np = 0, ns = 0;
	for (int i = 0; i < nfaces && ok; i++) {
		bust_mesh_rec const *const c = &v[i];
		soft_face *const o = &m->face[i];
		o->flags = c->flags;
		o->nverts = c->nverts == 3 ? 3 : 4;
		o->textured = faces[i].texture != 0;
		for (int k = 0; k < 4 && ok; k++) {
			int const e = k < o->nverts ? k : 0;
			o->uv[k][0] = c->uv[e][0]; o->uv[k][1] = c->uv[e][1];
			if (c->pos[e][3] < node0 || c->pos[e][3] >= node0 + nodes) {
				ok = false; break;
			}
			soft_point const p = point_of(c, e);
			u32 const pw[2] = { (u32)(u16)p.p[0] | (u32)(u16)p.p[1] << 16, (u32)(u16)p.p[2] | (u32)p.node << 16 };
			u32 at = hash_words(pw, 2) & (dp.cap - 1);
			while (dp.slot[at] && memcmp(&pt[dp.slot[at] - 1], &p, sizeof p) != 0) {
				at = (at + 1) & (dp.cap - 1);
			}
			if (!dp.slot[at]) {
				pt[np] = p;
				dp.slot[at] = ++np;
			}
			o->p[k] = (u16)(dp.slot[at] - 1);
			soft_shade s = shade_of(c, e);
			if (s.lit && (s.node < node0 || s.node >= node0 + nodes)) {
				ok = false; break;
			}
			u32 const sw[3] = { (u32)(u16)s.n[0] | (u32)(u16)s.n[1] << 16, (u32)(u16)s.n[2] | (u32)s.node << 16, s.base ^ (s.lit ? 0x80000000u : 0) };
			at = hash_words(sw, 3) & (ds.cap - 1);
			while (ds.slot[at]) {
				soft_shade const *const q = &sh[ds.slot[at] - 1];
				if (q->lit == s.lit && q->base == s.base && q->node == s.node && q->n[0] == s.n[0] && q->n[1] == s.n[1] && q->n[2] == s.n[2]) {
					break;
				}
				at = (at + 1) & (ds.cap - 1);
			}
			if (!ds.slot[at]) {
				sh[ns] = s;
				ds.slot[at] = ++ns;
			}
			o->s[k] = (u16)(ds.slot[at] - 1);
			ok = np <= 0x10000u && ns <= 0x10000u;
		}
	}
	bust_free(dp.slot); bust_free(ds.slot);
	if (ok) {
		m->point = bust_alloc(np * sizeof *m->point);
		m->shade = bust_alloc(ns * sizeof *m->shade);
		m->scr = bust_calloc(np, sizeof *m->scr);
		m->sz = bust_calloc(np, sizeof *m->sz);
		m->col = bust_calloc(ns, sizeof *m->col);
		m->dcol = bust_calloc(ns, sizeof *m->dcol);
		m->fresh = bust_calloc(ns, 1);
		ok = m->point && m->shade && m->scr && m->sz && m->col && m->dcol && m->fresh;
	}
	/* the points in their nodes' order, the faces naming them there: a frame reads a node's matrix once for its points */
	u32 *const first = ok ? bust_calloc((size_t)nodes + 1, sizeof *first) : NULL;
	u16 *const moved = ok ? bust_alloc((np ? np : 1) * sizeof *moved) : NULL;
	ok = ok && first && moved;
	if (ok) {
		for (u32 i = 0; i < np; i++) {
			first[pt[i].node - node0 + 1]++;
		}
		for (int n = 0; n < nodes; n++) {
			first[n + 1] += first[n];
		}
		for (u32 i = 0; i < np; i++) {
			u32 const at = first[pt[i].node - node0]++;
			m->point[at] = pt[i];
			moved[i] = (u16)at;
			for (int k = 0; k < 3; k++) {
				s32 const size = pt[i].p[k] < 0 ? -(s32)pt[i].p[k] : pt[i].p[k];
				m->reach = size > m->reach ? size : m->reach;
			}
		}
		for (int n = 0; n < nodes; n++) {
			m->run[n].first = n ? (int)first[n - 1] : 0;   /* first[n] is now the end of node n's points */
			m->run[n].count = (int)first[n] - m->run[n].first;
			m->run[n].alone = true;
		}
		for (u32 i = 0; i < np; i++) {
			soft_point const *const q = &m->point[i];
			soft_run *const r = &m->run[q->node - node0];
			bool const begun = (int)i > r->first;
			for (int k = 0; k < 3; k++) {
				r->lo[k] = !begun || q->p[k] < r->lo[k] ? q->p[k] : r->lo[k];
				r->hi[k] = !begun || q->p[k] > r->hi[k] ? q->p[k] : r->hi[k];
			}
		}
		for (int i = 0; i < nfaces; i++) {
			bool across = false;
			for (int k = 0; k < 4; k++) {
				m->face[i].p[k] = moved[m->face[i].p[k]];
				across = across || m->point[m->face[i].p[k]].node != m->point[m->face[i].p[0]].node;
			}
			for (int k = 0; k < 4 && across; k++) {
				m->run[m->point[m->face[i].p[k]].node - node0].alone = false;
			}
		}
		memcpy(m->shade, sh, ns * sizeof *sh);
		m->faces = nfaces; m->points = (int)np; m->shades = (int)ns; m->node0 = node0; m->nodes = nodes;
	}
	bust_free(first); bust_free(moved);
	bust_free(pt); bust_free(sh);
	if (!ok) {
		bust_msoft_destroy(m);
		return NULL;
	}
	return m;
}

void bust_msoft_light(bust_msoft *const m, bust_msoft_frame const *const f)
{
	m->f = *f;
	m->y0 = (s32)f->y0;
	/* a corner is within 11 bits before the shift and the offset: with these it stays within 16 */
	m->whole = (f32)m->y0 == f->y0 && f->x_shift > -16384 && f->x_shift < 16384 && m->y0 > -16384 && m->y0 < 16384;
	memcpy(m->light.lcm, f->lcm, sizeof m->light.lcm);
	memcpy(m->light.bk, f->bk, sizeof m->light.bk);
	m->light_narrow = bust_light_narrow(&m->light);
	for (int n = 0; n < m->nodes; n++) {
		s32 const (*const l)[4] = f->node_l[m->node0 + n];
		for (int i = 0; i < 3; i++) {
			for (int j = 0; j < 3; j++) {
				m->llm[n][i][j] = (s16)l[i][j];
			}
		}
	}
	memset(m->fresh, 0, (size_t)m->shades);
}

/* Whether every point of the node's box lies off one side of the frame's screen, and that side's far end as a screen
 * place. The box's corners under the matrix bound MAC1..3 of each of its points (a sum's least and most, a term at a
 * time; the shift keeps the order); the divide is at least the farthest point's (gte.h bust_gte_div_least), so a point
 * right of the eye is no farther left than the least x times it, and so on for the other sides. A side is tried where
 * its far end is itself outside the screen: the coprocessor holds a place to that window. */
static bool run_off(soft_run const *const r, s32 const im[3][4], bust_msoft_frame const *const f, s16 off[2])
{
	s32 mn[3], mx[3];
	for (int i = 0; i < 3; i++) {
		s64 lo = im[i][3], hi = im[i][3];
		for (int j = 0; j < 3; j++) {
			s64 const a = (s64)im[i][j] * r->lo[j], b = (s64)im[i][j] * r->hi[j];
			lo += a < b ? a : b;
			hi += a < b ? b : a;
		}
		lo >>= 12; hi >>= 12;
		if (lo < -0x7fffffff || hi > 0x7fffffff) {
			return false;
		}
		mn[i] = (s32)lo; mx[i] = (s32)hi;
	}
	u32 const far = mx[2] < 0 ? 0 : mx[2] > 0xffff ? 0xffff : (u32)mx[2];
	s64 const div = bust_gte_div_least((u32)f->h, far);
	s32 const x0 = mn[0] < -0x8000 ? -0x8000 : mn[0] > 0x7fff ? 0x7fff : mn[0], x1 = mx[0] < -0x8000 ? -0x8000 : mx[0] > 0x7fff ? 0x7fff : mx[0];
	s32 const y0 = mn[1] < -0x8000 ? -0x8000 : mn[1] > 0x7fff ? 0x7fff : mn[1], y1 = mx[1] < -0x8000 ? -0x8000 : mx[1] > 0x7fff ? 0x7fff : mx[1];
	s32 const shift = f->x_shift;
	if (x0 > 0 && BUST_GTE_XY_MAX + shift > f->right && BUST_GTE_OFX + (s32)((x0 * div) >> 16) + shift > f->right) {
		off[0] = BUST_GTE_XY_MAX; off[1] = 0;
		return true;
	}
	if (x1 < 0 && BUST_GTE_XY_MIN + shift < 0 && BUST_GTE_OFX + (s32)((x1 * div) >> 16) + shift < 0) {
		off[0] = BUST_GTE_XY_MIN; off[1] = 0;
		return true;
	}
	if (y0 > 0 && BUST_GTE_XY_MAX > f->bottom && BUST_GTE_OFY + (s32)((y0 * div) >> 16) > f->bottom) {
		off[0] = 0; off[1] = BUST_GTE_XY_MAX;
		return true;
	}
	if (y1 < 0 && BUST_GTE_XY_MIN < f->top && BUST_GTE_OFY + (s32)((y1 * div) >> 16) < f->top) {
		off[0] = 0; off[1] = BUST_GTE_XY_MIN;
		return true;
	}
	return false;
}

void bust_msoft_begin(bust_msoft *const m, bust_msoft_frame const *const f)
{
	bust_msoft_light(m, f);
	s32 const h = f->h;
	bool const skip = f->skip && h > 0 && h <= BUST_GTE_DIV_H_MOST;
	m->skipped = 0;
	soft_point const *p = m->point;
	soft_point const *const end = p + m->points;
	s16 (*o)[2] = m->scr;
	u16 *z = m->sz;
	while (p < end) {
		/* a node's points follow each other in the table: its matrix is read once for their run, and the run is made in
		 * 32-bit sums where they hold it (gte.h bust_gte_narrow) */
		u32 const node = p->node;
		s32 im[3][4];
		memcpy(im, f->node_m[node], sizeof im);
		bool const narrow = bust_gte_narrow(im, m->reach);
		soft_run const *const run = &m->run[node - (u32)m->node0];
		s16 off[2];
		if (skip && run->alone && run_off(run, im, f, off)) {
			/* the distances stay each point's own: a face's depth is read whether it is drawn or not */
			m->skipped += run->count;
			do {
				s32 const mac2 = narrow ? (im[2][3] + im[2][0] * p->p[0] + im[2][1] * p->p[1] + im[2][2] * p->p[2]) >> 12
					: bust_gte_mac_row(im[2], p->p[0], p->p[1], p->p[2]);
				(*o)[0] = off[0]; (*o)[1] = off[1];
				*z++ = (u16)(mac2 < 0 ? 0 : mac2 > 0xffff ? 0xffff : mac2);
				p++; o++;
			} while (p < end && p->node == node);
			continue;
		}
		do {
			s32 mac[3], sx, sy, sz;
			if (narrow) {
				bust_gte_mac_narrow(im, p->p[0], p->p[1], p->p[2], mac);
			} else {
				bust_gte_mac(im, p->p[0], p->p[1], p->p[2], mac);
			}
			bust_gte_screen(mac, h, &sx, &sy, &sz);
			(*o)[0] = (s16)sx; (*o)[1] = (s16)sy;
			*z++ = (u16)sz;
			p++; o++;
		} while (p < end && p->node == node);
	}
	if (f->depths) {
		if (!m->depth) {
			m->depth = bust_calloc((size_t)(m->points > 0 ? m->points : 1), sizeof *m->depth);
		}
		if (m->depth) {
			for (int i = 0; i < m->points; i++) {
				m->depth[i] = bust_ff_depth((f32)((s32)m->sz[i] + f->deeper));
			}
		}
	}
}

void bust_msoft_some(bust_msoft *const m, u32 const *const face, int const n)
{
	bust_msoft_frame const *const f = &m->f;
	if (f->depths && !m->depth) {
		m->depth = bust_calloc((size_t)(m->points > 0 ? m->points : 1), sizeof *m->depth);
	}
	for (int i = 0; i < n; i++) {
		if (face[i] >= (u32)m->faces) {
			continue;
		}
		soft_face const *const sf = &m->face[face[i]];
		for (int c = 0; c < sf->nverts; c++) {
			soft_point const *const p = &m->point[sf->p[c]];
			s32 mac[3], sx, sy, sz;
			bust_gte_mac(f->node_m[p->node], p->p[0], p->p[1], p->p[2], mac);
			bust_gte_screen(mac, f->h, &sx, &sy, &sz);
			m->scr[sf->p[c]][0] = (s16)sx; m->scr[sf->p[c]][1] = (s16)sy;
			m->sz[sf->p[c]] = (u16)sz;
			if (f->depths && m->depth) {
				m->depth[sf->p[c]] = bust_ff_depth((f32)(sz + f->deeper));
			}
		}
	}
}

int bust_msoft_drawn(bust_msoft const *const m, u32 const *const face, int const n, u32 *const kept, bust_msoft_box *const box)
{
	s16 const (*const scr)[2] = (s16 const (*)[2])m->scr;
	s32 const shift = m->f.x_shift, right = m->f.right, top = m->f.top, bottom = m->f.bottom;
	bust_msoft_box b = box ? *box : (bust_msoft_box){ 0 };
	int k = 0;
	for (int i = 0; i < n; i++) {
		if (face[i] >= (u32)m->faces) {
			continue;
		}
		soft_face const *const sf = &m->face[face[i]];
		s16 const *const a = scr[sf->p[0]], *const c1 = scr[sf->p[1]], *const c2 = scr[sf->p[2]];
		s32 const ax = a[0], ay = a[1], bx = c1[0], by = c1[1], cx = c2[0], cy = c2[1];
		/* twice the signed area, as the sum of the edges' cross products comes to (coordinates within 11 bits: exact); a
		 * back face, half a closed body's, is told before its box is made */
		int const nv = sf->nverts;
		s32 dx = 0, dy = 0, area;
		if (nv == 4) {
			s16 const *const c3 = scr[sf->p[3]];
			dx = c3[0]; dy = c3[1];
			area = (ax - cx) * (by - dy) - (bx - dx) * (ay - cy);
		} else {
			area = (bx - ax) * (cy - ay) - (cx - ax) * (by - ay);
		}
		if (area <= 0 && !(sf->flags & BUST_MVTX_DOUBLE)) {
			continue;
		}
		s32 x0 = ax < bx ? ax : bx, x1 = ax < bx ? bx : ax, y0 = ay < by ? ay : by, y1 = ay < by ? by : ay;
		x0 = cx < x0 ? cx : x0; x1 = cx > x1 ? cx : x1;
		y0 = cy < y0 ? cy : y0; y1 = cy > y1 ? cy : y1;
		s32 sx = ax + bx + cx, sy = ay + by + cy;
		if (nv == 4) {
			x0 = dx < x0 ? dx : x0; x1 = dx > x1 ? dx : x1;
			y0 = dy < y0 ? dy : y0; y1 = dy > y1 ? dy : y1;
			sx += dx; sy += dy;
		}
		if (x1 - x0 > 1023 || y1 - y0 > 511) {
			continue;
		}
		x0 += shift; x1 += shift;
		if (x1 < 0 || y1 < top || x0 > right || y0 > bottom) {
			continue;
		}
		kept[k++] = (u32)i;
		if (!box) {
			continue;
		}
		if (!b.corners) {
			b.x0 = x0; b.x1 = x1; b.y0 = y0; b.y1 = y1;
		} else {
			b.x0 = x0 < b.x0 ? x0 : b.x0; b.x1 = x1 > b.x1 ? x1 : b.x1;
			b.y0 = y0 < b.y0 ? y0 : b.y0; b.y1 = y1 > b.y1 ? y1 : b.y1;
		}
		b.sum_x += sx + nv * shift;
		b.sum_y += sy;
		b.corners += nv;
	}
	if (box) {
		*box = b;
	}
	return k;
}

/* A shade's colour of this frame, r | g << 8 | b << 16: lit by its node's light matrix and cued by its node's IR0 when
 * the frame lights the mesh (scene.c emit_face), else its base. */
static u32 shade_colour(bust_msoft *const m, u32 const si)
{
	if (m->fresh[si] & FRESH) {
		return m->col[si];
	}
	soft_shade const *const s = &m->shade[si];
	u32 c = s->base & 0xffffffu;
	if (s->lit && m->f.lit) {
		s16 const (*const llm)[3] = (s16 const (*)[3])m->llm[s->node - m->node0];
		int const sqr = (int)(s->base >> 24);
		c = m->f.light_model == 1 ? bust_light_soft_rgb(llm, &m->light, s->n[0], s->n[1], s->n[2], sqr, c, m->light_narrow)
			: bust_light_sqr_rgb(llm, &m->light, s->n[0], s->n[1], s->n[2], sqr, c, m->light_narrow);
		s32 const ir0 = m->f.node_l[s->node][0][3];
		if (ir0) {
			s32 const r = (s32)(c & 0xff), g = (s32)((c >> 8) & 0xff), b = (s32)(c >> 16);
			c = ((u32)(r - ((r * ir0) >> 12)) & 0xff) | ((u32)(g - ((g * ir0) >> 12)) & 0xff) << 8 | ((u32)(b - ((b * ir0) >> 12)) & 0xff) << 16;
		}
	}
	m->col[si] = c;
	m->fresh[si] |= FRESH;
	return c;
}

u32 bust_msoft_shade_colour(bust_msoft *const m, int const shade) { return shade_colour(m, (u32)shade); }

int bust_msoft_shades(bust_msoft const *const m) { return m->shades; }

bool bust_msoft_shade_lit(bust_msoft const *const m, int const shade) { return m->shade[shade].lit; }

u32 bust_msoft_shade_source(bust_msoft const *const m, int const shade, s16 n[3], int *const node)
{
	soft_shade const *const s = &m->shade[shade];
	n[0] = s->n[0]; n[1] = s->n[1]; n[2] = s->n[2];
	*node = s->node;
	return s->base;
}

int bust_msoft_face_shade(bust_msoft const *const m, int const face, int const corner)
{
	if (face < 0 || face >= m->faces || corner < 0 || corner >= m->face[face].nverts) {
		return -1;
	}
	return m->face[face].s[corner];
}

u16 const *bust_msoft_sz(bust_msoft const *const m) { return m->sz; }

int bust_msoft_skipped(bust_msoft const *const m) { return m->skipped; }

int bust_msoft_face_point(bust_msoft const *const m, int const face, int const corner)
{
	if (face < 0 || face >= m->faces || corner < 0 || corner >= m->face[face].nverts) {
		return -1;
	}
	return m->face[face].p[corner];
}

bool bust_msoft_whole(bust_msoft const *const m, f32 *const sx, f32 *const sy)
{
	*sx = m->f.sx; *sy = m->f.sy;
	return m->whole;
}

/* What a face's corners are made from, read once for a run of faces (a store into the corners or the faces' marks
 * would have each read again). */
typedef struct {
	s16 const (*scr)[2];
	u8 const *fresh;
	u32 const *col;
	s32 shift, y0;
	u32 mine;
} corner_src;

static corner_src corners_of(bust_msoft const *const m)
{
	return (corner_src){ (s16 const (*)[2])m->scr, m->fresh, m->col, m->f.x_shift, m->y0, m->f.colour };
}

/* A face's corners on the whole pixels of the drawing space, each colour with `mark` in it; true when the console
 * dithers the face. */
static inline bool face_corners(bust_msoft *const m, corner_src const *const src, soft_face const *const sf, bust_ff_wvtx *const v, u32 const mark)
{
	int const n = sf->nverts;
	bool const own = (sf->flags & BUST_MVTX_MESH_COLOUR) != 0;
	u32 c0 = 0;
	bool vary = false;
	for (int k = 0; k < n; k++) {
		s16 const *const q = src->scr[sf->p[k]];
		u32 const si = sf->s[k];
		u32 const c = own ? src->mine : (src->fresh[si] & FRESH) ? src->col[si] : shade_colour(m, si);
		if (k == 0) {
			c0 = c;
		} else if (c != c0) {
			vary = true;
		}
		v[k].x = (s16)(q[0] + src->shift);
		v[k].y = (s16)(q[1] - src->y0);
		v[k].u = sf->uv[k][0];
		v[k].v = sf->uv[k][1];
		v[k].rgb = c | mark;
	}
	return (sf->flags & BUST_MVTX_SHADED) != 0 || vary;
}

int bust_msoft_face_whole(bust_msoft *const m, int const face, bust_ff_wvtx v[4], bool *const shaded)
{
	soft_face const *const sf = &m->face[face];
	corner_src const src = corners_of(m);
	*shaded = face_corners(m, &src, sf, v, 0);
	return sf->nverts;
}

int bust_msoft_corners(bust_msoft *const m, u32 const *const face, u32 const *const kept, int const n, bust_ff_wvtx *const out, int *const at,
	u8 *const shaded)
{
	corner_src const src = corners_of(m);
	soft_face const *const faces = m->face;
	int count = 0;
	for (int k = 0; k < n; k++) {
		u32 const fi = face[kept ? kept[k] : (u32)k];
		soft_face const *const sf = &faces[fi];
		at[fi] = count;
		shaded[fi] = face_corners(m, &src, sf, &out[count], sf->textured ? BUST_FF_KEPT_TEXTURED : 0);
		count += sf->nverts;
	}
	return count;
}

/* A shade's direct words of this frame made (its colour first). */
static void shade_direct(bust_msoft *const m, u32 const si, bool const less)
{
	u32 const c = shade_colour(m, si);
	m->dcol[si][0] = bust_ff_direct_colour(c, false);
	m->dcol[si][1] = bust_ff_direct_colour(c, less);
	m->fresh[si] |= FRESH_DIRECT;
}

/* bust_msoft_corners_direct's faces: one pass from the points and the shades to the chip's corners. `dithers` and
 * `deep` are constants where this is expanded: a frame that does not dither compares no colours, and one no chip tests
 * reads no depth. */
static inline int corners_direct(bust_msoft *const m, u32 const *const face, u32 const *const kept, int const n, bust_ff_direct const *const d,
	int *const at, u8 *const shaded, bool const dithers, bool const deep)
{
	s16 const (*const scr)[2] = (s16 const (*)[2])m->scr;
	f32 const *const depth = m->depth;
	u8 const *const fresh = m->fresh;
	u32 const (*const dcol)[2] = (u32 const (*)[2])m->dcol;
	u32 const *const col = m->col;
	soft_face const *const faces = m->face;
	bust_ff_places const *const places = d->places;
	bool const less = d->textured_less;
	s32 const shift = m->f.x_shift, y0 = m->y0;
	u32 const mine = m->f.colour;
	u32 const mine_d[2] = { bust_ff_direct_colour(mine, false), bust_ff_direct_colour(mine, less) };
	bust_ff_dvtx *o = d->v;
	int count = 0;
	for (int k = 0; k < n; k++) {
		u32 const fi = face[kept ? kept[k] : (u32)k];
		soft_face const *const sf = &faces[fi];
		int const nv = sf->nverts, textured = sf->textured;
		at[fi] = count;
		count += nv;
		bool const own = (sf->flags & BUST_MVTX_MESH_COLOUR) != 0;
		u32 c0 = 0;
		bool vary = false;
		for (int c = 0; c < nv; c++, o++) {
			s16 const *const q = scr[sf->p[c]];
			u32 word = mine_d[textured];
			if (!own) {
				u32 const si = sf->s[c];
				if (!(fresh[si] & FRESH_DIRECT)) {
					shade_direct(m, si, less);
				}
				word = dcol[si][textured];
				if (dithers) {
					if (c == 0) {
						c0 = col[si];
					} else if (col[si] != c0) {
						vary = true;
					}
				}
			}
			o->u = sf->uv[c][0];
			o->v = sf->uv[c][1];
			o->colour = word;
			o->x = bust_ff_places_x(places, q[0] + shift);
			o->y = bust_ff_places_y(places, q[1] - y0);
			o->z = deep ? depth[sf->p[c]] : 0.0f;
		}
		if (dithers) {
			shaded[fi] = (sf->flags & BUST_MVTX_SHADED) != 0 || vary;
		}
	}
	return count;
}

int bust_msoft_corners_direct(bust_msoft *const m, u32 const *const face, u32 const *const kept, int const n, bust_ff_direct const *const d,
	int *const at, u8 *const shaded, bool const dithers)
{
	if (m->f.depths && m->depth) {
		return dithers ? corners_direct(m, face, kept, n, d, at, shaded, true, true) : corners_direct(m, face, kept, n, d, at, shaded, false, true);
	}
	return dithers ? corners_direct(m, face, kept, n, d, at, shaded, true, false) : corners_direct(m, face, kept, n, d, at, shaded, false, false);
}

int bust_msoft_face(bust_msoft *const m, int const face, bust_ff_vtx v[4], bool *const shaded)
{
	soft_face const *const sf = &m->face[face];
	int const n = sf->nverts;
	f32 const sx = m->f.sx, sy = m->f.sy, y0 = m->f.y0;
	s32 const shift = m->f.x_shift;
	bool const own = (sf->flags & BUST_MVTX_MESH_COLOUR) != 0;
	u32 c0 = 0;
	bool vary = false;
	for (int k = 0; k < n; k++) {
		s16 const *const q = m->scr[sf->p[k]];
		u32 const c = own ? m->f.colour : shade_colour(m, sf->s[k]);
		if (k == 0) {
			c0 = c;
		} else if (c != c0) {
			vary = true;
		}
		v[k].x = (f32)(q[0] + shift) * sx;
		v[k].y = ((f32)q[1] - y0) * sy;
		v[k].u = (f32)sf->uv[k][0];
		v[k].v = (f32)sf->uv[k][1];
		v[k].r = (u8)(c & 0xff); v[k].g = (u8)((c >> 8) & 0xff); v[k].b = (u8)((c >> 16) & 0xff);
		v[k].pad = 0;
	}
	*shaded = (sf->flags & BUST_MVTX_SHADED) != 0 || vary;
	return n;
}
