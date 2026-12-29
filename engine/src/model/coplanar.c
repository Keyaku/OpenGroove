/* coplanar.c — see coplanar.h. */
#include "coplanar.h"

#include <stdlib.h>
#include <string.h>

#include "../util/math.h"

/* A face made ready: its plane (a unit normal; none for a face without area), its box, and its place in the list. */
typedef struct {
	vec3 normal, low, high;
	f32 at;        /* the plane: normal . p = at */
	int face;
	bool flat;     /* it has a plane */
} ready;

static int by_low_x(void const *const a, void const *const b)
{
	f32 const x = ((ready const *)a)->low.x, y = ((ready const *)b)->low.x;
	return (x > y) - (x < y);
}

static f32 least(f32 const a, f32 const b) { return a < b ? a : b; }
static f32 most(f32 const a, f32 const b) { return a > b ? a : b; }

static void ready_make(ready *const r, bust_coplanar_face const *const f, int const face)
{
	r->face = face;
	r->low = r->high = f->p[0];
	for (int k = 1; k < f->n; k++) {
		r->low = v3(least(r->low.x, f->p[k].x), least(r->low.y, f->p[k].y), least(r->low.z, f->p[k].z));
		r->high = v3(most(r->high.x, f->p[k].x), most(r->high.y, f->p[k].y), most(r->high.z, f->p[k].z));
	}
	/* the normal of the largest of the corners' triangles from the first: a quad's first three may be in a line */
	vec3 best = v3(0, 0, 0);
	f32 area = 0;
	for (int k = 1; k + 1 < f->n; k++) {
		vec3 const c = v3_cross(v3_sub(f->p[k], f->p[0]), v3_sub(f->p[k + 1], f->p[0]));
		f32 const a = v3_dot(c, c);
		if (a > area) {
			area = a;
			best = c;
		}
	}
	r->flat = area > 0;
	r->normal = r->flat ? v3_norm(best) : best;
	r->at = v3_dot(r->normal, f->p[0]);
}

/* Whether every corner of `f` is within `gap` of the plane of `r`. */
static bool on_plane(ready const *const r, bust_coplanar_face const *const f, f32 const gap)
{
	for (int k = 0; k < f->n; k++) {
		f32 const d = v3_dot(r->normal, f->p[k]) - r->at;
		if (d > gap || d < -gap) {
			return false;
		}
	}
	return true;
}

/* The corners' span along `axis`. */
static void span(bust_coplanar_face const *const f, vec3 const axis, f32 *const low, f32 *const high)
{
	*low = *high = v3_dot(axis, f->p[0]);
	for (int k = 1; k < f->n; k++) {
		f32 const d = v3_dot(axis, f->p[k]);
		*low = least(*low, d);
		*high = most(*high, d);
	}
}

/* Whether a direction of the plane (across a line between two corners of `of`) parts the two faces: their spans along
 * it meet by `touch` or less. The lines between every two corners hold the outline's edges, and a direction that parts
 * two outlines parts them whichever line gave it (a quad's diagonals too). */
static bool parted(bust_coplanar_face const *const of, bust_coplanar_face const *const a, bust_coplanar_face const *const b, vec3 const normal,
	f32 const touch)
{
	for (int i = 0; i < of->n; i++) {
		for (int j = i + 1; j < of->n; j++) {
			vec3 const across = v3_cross(normal, v3_sub(of->p[j], of->p[i]));
			if (v3_dot(across, across) <= 0) {
				continue;
			}
			vec3 const axis = v3_norm(across);
			f32 a0, a1, b0, b1;
			span(a, axis, &a0, &a1);
			span(b, axis, &b0, &b1);
			if (least(a1, b1) - most(a0, b0) <= touch) {
				return true;
			}
		}
	}
	return false;
}

bool bust_coplanar_mark(bust_coplanar_face const *const f, int const n, f32 const gap, f32 const touch, u8 *const mark)
{
	if (n <= 0) {
		return true;
	}
	memset(mark, 0, (size_t)n);
	ready *const r = bust_alloc((size_t)n * sizeof *r);
	if (!r) {
		return false;
	}
	for (int i = 0; i < n; i++) {
		ready_make(&r[i], &f[i], i);
	}
	/* by the boxes' low x: a face's partners are the ones after it whose box begins before its own ends */
	qsort(r, (size_t)n, sizeof *r, by_low_x);
	for (int i = 0; i < n; i++) {
		ready const *const a = &r[i];
		if (!a->flat) {
			continue;
		}
		bust_coplanar_face const *const fa = &f[a->face];
		for (int j = i + 1; j < n && r[j].low.x <= a->high.x + gap; j++) {
			ready const *const b = &r[j];
			bust_coplanar_face const *const fb = &f[b->face];
			if (!b->flat || b->low.y > a->high.y + gap || a->low.y > b->high.y + gap || b->low.z > a->high.z + gap || a->low.z > b->high.z + gap) {
				continue;
			}
			bool const either = fa->two_sided || fb->two_sided;
			if (!either && v3_dot(a->normal, b->normal) <= 0) {
				continue;
			}
			if (!on_plane(a, fb, gap) || !on_plane(b, fa, gap)) {
				continue;
			}
			if (parted(fa, fa, fb, a->normal, touch) || parted(fb, fa, fb, a->normal, touch)) {
				continue;
			}
			mark[a->face] = 1;
			mark[b->face] = 1;
		}
	}
	bust_free(r);
	return true;
}
