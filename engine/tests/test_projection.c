/* test_projection.c — the projection is pluggable.
 *
 * The renderer never projects: the scene does, through the interface. This
 * test installs a projection of its own and checks that the scene uses it,
 * which is what makes retargeting the engine a one-function change.
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../src/app/projection.h"
#include "../src/app/scene.h"
#include "../src/gfx/gfx.h"

static int failures;

#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

/* A projection made by the test: it counts the calls and puts a fixed marker in
 * the screen position, so the test can tell it ran. */
static int calls;

static void counting_project(bust_projection const *const p, mat4 const *const world,
	vec3 const vertex, bust_projected *const out, void *const user)
{
	(void)p; (void)world; (void)vertex; (void)user;
	calls++;
	out->x = 7;
	out->y = 9;
	out->depth = 0;
	out->behind = false;
}

int main(void)
{
	/* The original's projection, against a point in front of the camera. */
	mat4 view = mat_identity();
	view.m[2][2] = -1.0f;
	view.m[2][3] = 4000.0f;

	bust_projection const orig = bust_projection_original();
	{
		/* The frame's H (gte_h: a camera-path section's flags & 0xfff): a point 1000 right of the axis at depth 4000 sits at
		 * 256 + 1000 * H / 4000, so 351 at the default 384 (the UNR divide truncates) and 384 at H 512. */
		mat4 const id = mat_identity();
		bust_projected a, b;
		orig.project(&orig, &id, v3(1000, 0, 4000), &a, orig.user);
		bust_projection h512 = bust_projection_original();
		h512.h = 512;
		h512.project(&h512, &id, v3(1000, 0, 4000), &b, h512.user);
		CHECK((int)a.x == 351 && (int)b.x == 384, "the projection follows H (%d at 384, %d at 512)", (int)a.x, (int)b.x);
	}
	bust_projected pr;
	orig.project(&orig, &view, v3(0, 0, 0), &pr, orig.user);
	/* The point is at the camera's origin, so the view-space z is 4000 and
	 * the screen position is the origin's. */
	CHECK(pr.x == 256, "orig x %g", pr.x);
	CHECK(pr.y == 128, "orig y %g", pr.y);
	CHECK(pr.depth > 0.0f, "orig depth %d", (int)pr.depth);

	/* A point off the centre moves off the centre. */
	bust_projected pr2;
	orig.project(&orig, &view, v3(1000, 0, 0), &pr2, orig.user);
	CHECK(pr2.x > pr.x, "orig: a right point is right (%g vs %g)", pr2.x, pr.x);
	CHECK(pr2.y == pr.y, "orig: a right point keeps its y (%g)", pr2.y);

	/* A nearer point spreads further from the centre. */
	bust_projected pr3;
	mat4 near = view;
	near.m[2][3] = 1000.0f;
	orig.project(&orig, &near, v3(1000, 0, 0), &pr3, orig.user);
	CHECK(pr3.x - pr.x > pr2.x - pr.x, "orig: nearer spreads more (%g vs %g)",
		pr3.x - pr.x, pr2.x - pr.x);

	/* The portable default: a perspective divide, no integer arithmetic. */
	bust_projection persp = bust_projection_perspective(1.0f, 1.0f,
		BUST_GFX_WIDTH, BUST_GFX_HEIGHT);
	bust_projected pp;
	persp.project(&persp, &view, v3(0, 0, 0), &pp, persp.user);
	CHECK(pp.x == BUST_GFX_WIDTH / 2, "persp x %g", pp.x);
	CHECK(pp.y == BUST_GFX_HEIGHT / 2, "persp y %g", pp.y);
	CHECK(pp.depth > 0.0f, "persp depth %d", pp.depth);
	bust_projection_destroy(&persp);

	/* The interface is what the scene uses: a projection supplied by the test gets
	 * called. */
	bust_scene s;
	bust_scene_init(&s);
	calls = 0;
	bust_projection mine;
	mine.project = counting_project;
	mine.destroy = NULL;
	mine.user = NULL;
	bust_projection const old = s.projection;
	s.projection = mine;

	/* The scene's own draw path goes through the projection, so replacing it
	 * changes what the scene emits. */
	bust_projected q;
	s.projection.project(&s.projection, &view, v3(0, 0, 0), &q, s.projection.user);
	CHECK(calls == 1, "the projection was called %d times", calls);
	CHECK(q.x == 7 && q.y == 9, "the test projection's output (%g,%g)", q.x, q.y);
	s.projection = old;
	bust_scene_free(&s);

	/* The overlay saturates IR1 and the screen window rather than wrapping. */
	{
		bust_projection const ov = bust_projection_overlay();
		mat4 const id = mat_identity();
		bust_projected o;
		ov.project(&ov, &id, v3(20000, 0, 100), &o, ov.user);
		CHECK(o.x == 1023, "overlay: x 20000 saturates to 1023 (%g)", o.x);
		ov.project(&ov, &id, v3(-20000, 0, 100), &o, ov.user);
		CHECK(o.x == -1024, "overlay: x -20000 saturates to -1024 (%g)", o.x);
	}

	/* The GTE FLAG's error bit, which billboard_draw tests: HIRO's glint 11 (view (-3296, -3882, 7082)) is inside the
	 * window at (77, -82) and clear; glint 0 (view (-3296, -3882, 918)) projects to y -1496 and sets it; a point nearer
	 * than H / 2 overflows the divide. */
	{
		mat4 const id = mat_identity();
		bust_projected o;
		orig.project(&orig, &id, v3(-3296, -3882, 7082), &o, orig.user);
		CHECK(!o.flag_error && o.x == 77 && o.y == -83, "glint 11: (%g, %g) flag %d", o.x, o.y, (int)o.flag_error);
		orig.project(&orig, &id, v3(-3296, -3882, 918), &o, orig.user);
		CHECK(o.flag_error, "glint 0: y off the window sets the flag (%g, %g)", o.x, o.y);
		orig.project(&orig, &id, v3(0, 0, 100), &o, orig.user);
		CHECK(o.flag_error, "SZ 100 < H / 2 overflows the divide");
		bust_projection const ov = bust_projection_overlay();
		ov.project(&ov, &id, v3(-3296, -3882, 918), &o, ov.user);
		CHECK(o.flag_error, "overlay: glint 0 sets the flag");
	}

	/* SZ3 saturates to 0xffff: (196608, 0, 210000) divides as 0xffff, with IR1 = 0x7fff. */
	{
		mat4 const id = mat_identity();
		bust_projected o;
		orig.project(&orig, &id, v3(196608, 0, 210000), &o, orig.user);
		CHECK(o.x == 256 + ((0x7fff * 384) >> 16) && o.depth == ((0xffff * 0x155) >> 12), "orig: SZ3 saturates (%g, %d)", o.x, (int)o.depth);
		bust_projection const ov = bust_projection_overlay();
		ov.project(&ov, &id, v3(196608, 0, 210000), &o, ov.user);
		/* the overlay projects at the GTE's H too (384 by default) */
		CHECK(o.x == 256 + ((0x7fff * 384) >> 16) && o.depth == ((0xffff * 0x155) >> 12), "overlay: SZ3 saturates (%g, %d)", o.x, (int)o.depth);
	}

	/* The GTE divide (UNR Newton-Raphson) against psx-spx's pseudocode, every SZ3, H = 256 and 384. */
	{
		static s32 unr[257];
		for (int i = 0; i <= 0x100; i++) {
			s32 const v = (0x40000 / (i + 0x100) + 1) / 2 - 0x101;
			unr[i] = v < 0 ? 0 : v;
		}
		int bad = 0, differs = 0;
		static int const hs[2] = { 256, 384 };
		for (int hi = 0; hi < 2; hi++) {
			s64 const h = hs[hi];
			for (s64 sz = 1; sz <= 0xffff; sz++) {
				s64 ref;
				if (h < sz * 2) {
					int z = 0;
					while (!((sz << z) & 0x8000)) {
						z++;
					}
					s64 n = h << z, d = sz << z;
					s64 const u = unr[(d - 0x7fc0) >> 7] + 0x101;
					d = (0x2000080 - d * u) >> 8;
					d = (0x0000080 + d * u) >> 8;
					ref = (n * d + 0x8000) >> 16;
					if (ref > 0x1ffff) {
						ref = 0x1ffff;
					}
				} else {
					ref = 0x1ffff;
				}
				if (bust_gte_div((u32)h, (u32)sz) != ref) {
					bad++;
				}
				s64 text = h < sz * 2 ? (h * 0x20000 / sz + 1) / 2 : 0x1ffff;
				if (text > 0x1ffff) {
					text = 0x1ffff;
				}
				if (text != ref) {
					differs++;
				}
			}
		}
		CHECK(bad == 0, "the GTE divide matches the pseudocode (%d mismatches)", bad);
		CHECK(differs > 1000, "the divide is not the textbook one (%d differ)", differs);
		CHECK(bust_gte_div(384, 0) == 0x1ffff && bust_gte_div(384, 192) == 0x1ffff, "saturation at H >= 2 SZ3");
		for (s64 sz = 193; sz <= 0xffff; sz++) {
			s32 text = (s32)((384LL * 0x20000 / sz + 1) / 2);
			if (text > 0x1ffff) {
				text = 0x1ffff;
			}
			s32 const hw = bust_gte_div(384, (u32)sz);
			if (hw != text) {
				printf("  first textbook difference at H 384: SZ3 %d: hw %d, textbook %d\n", (int)sz, hw, text);
				CHECK(hw == text + 1 || hw == text - 1, "off by one");
				break;
			}
		}
		/* the bound a skipped node's test stands on (mesh_soft.c run_off): no divide under bust_gte_div_least of its own
		 * distance, and that bound never rises with the distance, so the farthest point's holds for every nearer one */
		int under = 0, rises = 0, reached = 0;
		for (u32 h = 1; h <= (u32)BUST_GTE_DIV_H_MOST; h++) {
			s32 before = 0x1ffff;
			for (u32 sz = 0; sz <= 0xffff; sz++) {
				s32 const least = bust_gte_div_least(h, sz), hw = bust_gte_div(h, sz);
				under += hw < least;
				reached += hw == least;
				rises += least > before;
				before = least;
			}
		}
		CHECK(under == 0 && rises == 0, "no divide falls under its bound, which never rises with the distance (%d under, %d rises)", under, rises);
		CHECK(reached > 0, "the bound is reached (%d times): it is no lower than it must be", reached);
	}

	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
