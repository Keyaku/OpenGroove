/* test_clip.c — the near-plane clipper and the float projection. */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../src/app/clip.h"
#include "../src/app/projection.h"

static int failures;

#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

static bust_clip_vtx vtx(f32 x, f32 y, f32 z, f32 const u, f32 const v, f32 const c)
{
	bust_clip_vtx o;
	o.p = v3(x, y, z);
	o.u = u; o.v = v;
	o.c[0] = o.c[1] = o.c[2] = c;
	return o;
}

/* The shoelace area of the x/y of a polygon, for its winding. */
static f32 area_xy(bust_clip_vtx const *const v, int n)
{
	f32 a = 0.0f;
	for (int i = 0; i < n; i++) {
		int const j = (i + 1) % n;
		a += v[i].p.x * v[j].p.y - v[j].p.x * v[i].p.y;
	}
	return a;
}

int main(void)
{
	printf("test: the near-plane clip\n");
	bust_clip_vtx out[BUST_CLIP_MAX];

	/* Entirely in front: returned as it came. */
	bust_clip_vtx const quad[4] = {
		vtx(0, 0, 500, 0, 0, 10), vtx(100, 0, 500, 64, 0, 20),
		vtx(100, 100, 600, 64, 64, 30), vtx(0, 100, 600, 0, 64, 40) };
	int n = bust_clip_near(quad, 4, 192.0f, out);
	CHECK(n == 4 && memcmp(out, quad, sizeof(quad)) == 0, "all in front: %d vertices, unchanged", n);

	/* Entirely behind: nothing. */
	bust_clip_vtx const behind[3] = { vtx(0, 0, 10, 0, 0, 0), vtx(5, 0, 20, 0, 0, 0), vtx(0, 5, 30, 0, 0, 0) };
	CHECK(bust_clip_near(behind, 3, 192.0f, out) == 0, "all behind: nothing");

	/* One corner of a quad behind: five vertices, the two new ones on the
	 * plane, the attributes interpolated, the winding kept. */
	bust_clip_vtx const cut[4] = {
		vtx(0, 0, 100, 0, 0, 0), vtx(100, 0, 400, 100, 0, 100),
		vtx(100, 100, 400, 100, 100, 100), vtx(0, 100, 400, 0, 100, 0) };
	n = bust_clip_near(cut, 4, 200.0f, out);
	CHECK(n == 5, "a cut corner makes %d vertices (want 5)", n);
	int on_plane = 0;
	for (int i = 0; i < n; i++) {
		if (fabsf(out[i].p.z - 200.0f) < 1e-3f) {
			on_plane++;
		}
	}
	CHECK(on_plane == 2, "two vertices lie on the plane (%d)", on_plane);
	for (int i = 0; i < n; i++) {
		CHECK(out[i].p.z >= 200.0f - 1e-3f, "vertex %d is in front (z %g)", i, (double)out[i].p.z);
	}
	/* The edge (0,0,100)->(100,0,400) crosses z = 200 a third of the way:
	 * x 33.33, u 33.33, colour 33.33. */
	int found = 0;
	for (int i = 0; i < n; i++) {
		if (fabsf(out[i].p.x - 100.0f / 3.0f) < 0.01f && fabsf(out[i].p.y) < 1e-3f) {
			found = 1;
			CHECK(fabsf(out[i].u - 100.0f / 3.0f) < 0.01f && fabsf(out[i].c[0] - 100.0f / 3.0f) < 0.01f,
				"the cut vertex's uv %g and colour %g follow the edge", (double)out[i].u, (double)out[i].c[0]);
		}
	}
	CHECK(found, "the cut vertex on the top edge");
	CHECK(area_xy(out, n) * area_xy(quad, 4) > 0.0f, "the winding is preserved");

	/* Two vertices of a triangle behind: a triangle again. */
	bust_clip_vtx const tri[3] = { vtx(0, 0, 500, 0, 0, 0), vtx(50, 0, 100, 0, 0, 0), vtx(0, 50, 100, 0, 0, 0) };
	n = bust_clip_near(tri, 3, 200.0f, out);
	CHECK(n == 3, "a triangle with two vertices behind stays a triangle (%d)", n);

	printf("test: the float projection against the original\n");
	mat4 view = mat_identity();
	view.m[2][2] = -1.0f;
	view.m[2][3] = 4000.0f;
	bust_projection const orig = bust_projection_original();
	bust_projection enh = bust_projection_enhanced();
	bust_projection const orig_o = bust_projection_overlay();
	bust_projection const enh_o = bust_projection_enhanced_overlay();
	CHECK(enh.to_view && enh.project_view && enh.near > 0.0f, "the enhanced projection has the view-space path");
	CHECK(!orig.to_view && !orig.project_view, "the original has not");

	/* Points across the screen at several distances: the float result is
	 * within a pixel of the original's rounded integer. */
	f32 worst = 0.0f, worst_o = 0.0f, worst_depth = 0.0f;
	int count = 0;
	for (int z = -3000; z <= 3000; z += 1000) {
		for (int x = -2000; x <= 2000; x += 500) {
			for (int y = -1000; y <= 1000; y += 500) {
				bust_projected a, b, c, d;
				vec3 const pt = v3((f32)x, (f32)y, (f32)z);
				orig.project(&orig, &view, pt, &a, NULL);
				enh.project(&enh, &view, pt, &b, enh.user);
				orig_o.project(&orig_o, &view, pt, &c, NULL);
				enh_o.project(&enh_o, &view, pt, &d, enh_o.user);
				/* Away from the saturated edge of the 12-bit window. */
				if (a.x > -1000 && a.x < 1000 && a.y > -1000 && a.y < 1000) {
					f32 const e = fmaxf(fabsf(a.x - b.x), fabsf(a.y - b.y));
					if (e > worst) {
						worst = e;
					}
					f32 const dd = fabsf((f32)(a.depth - b.depth));
					if (dd > worst_depth) {
						worst_depth = dd;
					}
					count++;
				}
				if (c.x > -1000 && c.x < 1000 && c.y > -1000 && c.y < 1000) {
					f32 const e = fmaxf(fabsf(c.x - d.x), fabsf(c.y - d.y));
					if (e > worst_o) {
						worst_o = e;
					}
				}
			}
		}
	}
	printf("  %d points: worst position error %.3f px (mesh), %.3f px (overlay), depth %.1f\n",
		count, (double)worst, (double)worst_o, (double)worst_depth);
	CHECK(count > 100, "enough sample points (%d)", count);
	CHECK(worst <= 1.0f, "the mesh projection is within a pixel (worst %g)", (double)worst);
	CHECK(worst_o <= 1.0f, "the overlay projection is within a pixel (worst %g)", (double)worst_o);
	CHECK(worst_depth <= 2.0f, "the depth matches the hardware's scale (worst %g)", (double)worst_depth);

	/* It keeps what the original rounds away: two points a tenth of a pixel
	 * apart land on different float positions but the same integer. */
	bust_projected p1, p2, o1, o2;
	enh.project(&enh, &view, v3(100.0f, 0, 0), &p1, enh.user);
	enh.project(&enh, &view, v3(101.0f, 0, 0), &p2, enh.user);
	orig.project(&orig, &view, v3(100.0f, 0, 0), &o1, NULL);
	orig.project(&orig, &view, v3(101.0f, 0, 0), &o2, NULL);
	CHECK(p2.x > p1.x && p2.x - p1.x < 0.2f, "one world unit is a fraction of a pixel (%g)", (double)(p2.x - p1.x));
	CHECK(o1.x == o2.x, "...which the original rounds to the same pixel");

	/* The shift applies to the float path too. */
	bust_projected s0, s1;
	enh.project(&enh, &view, v3(100.0f, 0, 0), &s0, enh.user);
	enh.x_shift = 85;
	enh.project(&enh, &view, v3(100.0f, 0, 0), &s1, enh.user);
	CHECK(fabsf(s1.x - s0.x - 85.0f) < 1e-3f, "the x shift moves the float projection");

	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
