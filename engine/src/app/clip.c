/* clip.c — see clip.h. */
#include "clip.h"

static bust_clip_vtx lerp_vtx(bust_clip_vtx const *const a, bust_clip_vtx const *const b, f32 const t)
{
	bust_clip_vtx o;
	o.p = v3(a->p.x + (b->p.x - a->p.x) * t,
		a->p.y + (b->p.y - a->p.y) * t,
		a->p.z + (b->p.z - a->p.z) * t);
	o.u = a->u + (b->u - a->u) * t;
	o.v = a->v + (b->v - a->v) * t;
	for (int k = 0; k < 3; k++) {
		o.c[k] = a->c[k] + (b->c[k] - a->c[k]) * t;
	}
	return o;
}

int bust_clip_near(bust_clip_vtx const *in, int n, f32 near, bust_clip_vtx *out)
{
	int count = 0;
	if (n < 3 || n > BUST_CLIP_MAX - 1) {
		return 0;
	}
	for (int i = 0; i < n; i++) {
		bust_clip_vtx const *const a = &in[i];
		bust_clip_vtx const *const b = &in[(i + 1) % n];
		bool const a_in = a->p.z >= near;
		bool const b_in = b->p.z >= near;
		if (a_in) {
			out[count++] = *a;
		}
		if (a_in != b_in) {
			/* The edge crosses the plane: the new vertex is where. */
			f32 const t = (near - a->p.z) / (b->p.z - a->p.z);
			bust_clip_vtx m = lerp_vtx(a, b, t);
			m.p.z = near;   /* exactly, whatever the rounding */
			out[count++] = m;
		}
	}
	return count < 3 ? 0 : count;
}
