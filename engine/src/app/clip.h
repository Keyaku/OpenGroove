/* clip.h — near-plane clipping of a polygon in view space.
 *
 * The original does not clip: a vertex at or behind the camera relies on the
 * GTE saturating its divide, which flings the polygon across the screen, and
 * the GPU's size limit throws the worst of them away (gfx.c, `bust_gfx_submit`).
 * That is exact only because its screen coordinates are integers in a 12-bit
 * window. A projection that keeps sub-pixel positions in floating point has no
 * such saturation, so a polygon that crosses the camera's plane must be cut
 * there, or the near floor and walls would vanish or smear.
 *
 * The cut is Sutherland-Hodgman against the plane z = near, with the
 * attributes interpolated along the cut edge. Vertices keep their order, so
 * a polygon's winding (which the culling reads) is preserved.
 */
#ifndef BUST_APP_CLIP_H
#define BUST_APP_CLIP_H

#include "../util/bust_a_groove.h"
#include "../util/math.h"

/* A cut quad has at most five vertices; four-sided input plus the plane. */
enum { BUST_CLIP_MAX = 8 };

typedef struct {
	vec3 p;        /* the view-space position; z is the distance forward */
	f32 u, v;      /* texture coordinates */
	f32 c[4];      /* colour, then the light (bust_poly.light) */
} bust_clip_vtx;

/* Clips `n` vertices (3 or more) against z >= near. Writes the result to
 * `out` (room for BUST_CLIP_MAX) and returns its vertex count: n when
 * nothing needed cutting, 0 when the whole polygon is behind the plane. */
int bust_clip_near(bust_clip_vtx const *in, int n, f32 near, bust_clip_vtx *out);

#endif
