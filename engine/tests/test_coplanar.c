/* test_coplanar.c — the faces on another face's plane and over it (model/coplanar.h): a decal on a wall is marked with
 * its wall, at any tilt of the plane and two units off it; tiles that share an edge or a corner, faces on
 * planes apart, faces back to back and faces that cross are not; a face drawn from both sides is marked against either
 * facing; a face without area is left alone. */
#include <stdio.h>
#include <string.h>

#include "../src/model/coplanar.h"
#include "../src/util/math.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)

enum { MOST = 16 };
static f32 const GAP = 4.0f, TOUCH = 0.5f;

/* A face of the plane through `o` spanned by `u` and `v`, lifted `h` along their normal: the corners at (a, b) pairs. */
static bust_coplanar_face on(vec3 const o, vec3 const u, vec3 const v, f32 const h, f32 const (*const at)[2], int const n)
{
	bust_coplanar_face f = { .n = (u8)n };
	vec3 const up = v3_norm(v3_cross(u, v));
	for (int k = 0; k < n; k++) {
		f.p[k] = v3_add(v3_add(o, v3_add(v3_scale(u, at[k][0]), v3_scale(v, at[k][1]))), v3_scale(up, h));
	}
	return f;
}

static bust_coplanar_face turned(bust_coplanar_face f)
{
	vec3 const t = f.p[1];   /* the outline the other way round */
	f.p[1] = f.p[3];
	f.p[3] = t;
	return f;
}

static void planes(vec3 const o, vec3 const u, vec3 const v, char const *const what)
{
	static f32 const wall[4][2] = { { 0, 0 }, { 100, 0 }, { 100, 100 }, { 0, 100 } };
	static f32 const wall_from[4][2] = { { 100, 100 }, { 0, 100 }, { 0, 0 }, { 100, 0 } };   /* the same from another corner */
	static f32 const decal[4][2] = { { 30, 30 }, { 60, 30 }, { 60, 60 }, { 30, 60 } };
	static f32 const tri[3][2] = { { 90, 90 }, { 140, 90 }, { 90, 140 } };              /* over the wall's corner */
	static f32 const beside[4][2] = { { 100, 0 }, { 200, 0 }, { 200, 100 }, { 100, 100 } }; /* shares an edge */
	static f32 const corner[4][2] = { { 100, 100 }, { 200, 100 }, { 200, 200 }, { 100, 200 } };
	static f32 const far_tri[3][2] = { { 101, 101 }, { 150, 101 }, { 101, 150 } };       /* beside the wall's corner */
	static f32 const away[4][2] = { { 200, 0 }, { 300, 0 }, { 300, 100 }, { 200, 100 } };
	static f32 const thin[4][2] = { { 10, 10 }, { 20, 10 }, { 30, 10 }, { 40, 10 } };    /* no area */
	u8 mark[MOST];
	{
		bust_coplanar_face const f[] = { on(o, u, v, 0, wall, 4), on(o, u, v, 0, decal, 4), on(o, u, v, 0, beside, 4), on(o, u, v, 0, corner, 4),
			on(o, u, v, 0, thin, 4) };
		CHECK(bust_coplanar_mark(f, 5, GAP, TOUCH, mark), "%s: marked", what);
		CHECK(mark[0] && mark[1], "%s: a decal and its wall (%d %d)", what, mark[0], mark[1]);
		CHECK(!mark[2] && !mark[3], "%s: tiles that share an edge or a corner (%d %d)", what, mark[2], mark[3]);
		CHECK(!mark[4], "%s: a face without area", what);
	}
	{
		bust_coplanar_face const f[] = { on(o, u, v, 0, wall, 4), on(o, u, v, 0, far_tri, 3) };
		CHECK(bust_coplanar_mark(f, 2, GAP, TOUCH, mark), "%s: marked", what);
		CHECK(!mark[0] && !mark[1], "%s: a triangle beside the corner, their boxes meeting", what);
	}
	{
		bust_coplanar_face const f[] = { on(o, u, v, 0, wall_from, 4), on(o, u, v, 2, tri, 3), on(o, u, v, 0, away, 4) };
		CHECK(bust_coplanar_mark(f, 3, GAP, TOUCH, mark), "%s: marked", what);
		CHECK(mark[0] && mark[1] && !mark[2], "%s: a triangle two units off over the corner (%d %d %d)", what, mark[0], mark[1], mark[2]);
	}
	{
		bust_coplanar_face const f[] = { on(o, u, v, 0, wall, 4), on(o, u, v, 9, decal, 4) };
		CHECK(bust_coplanar_mark(f, 2, GAP, TOUCH, mark), "%s: marked", what);
		CHECK(!mark[0] && !mark[1], "%s: planes nine units apart", what);
	}
	{
		bust_coplanar_face f[] = { on(o, u, v, 0, wall, 4), turned(on(o, u, v, 1, decal, 4)) };
		CHECK(bust_coplanar_mark(f, 2, GAP, TOUCH, mark), "%s: marked", what);
		CHECK(!mark[0] && !mark[1], "%s: back to back", what);
		f[1].two_sided = true;
		CHECK(bust_coplanar_mark(f, 2, GAP, TOUCH, mark), "%s: marked", what);
		CHECK(mark[0] && mark[1], "%s: a face drawn from both sides", what);
	}
	{
		/* a face across the wall's plane, through its middle */
		bust_coplanar_face cross = on(o, u, v, 0, decal, 4);
		vec3 const up = v3_norm(v3_cross(u, v));
		cross.p[2] = v3_add(cross.p[2], v3_scale(up, 40));
		cross.p[3] = v3_add(cross.p[3], v3_scale(up, 40));
		cross.p[0] = v3_add(cross.p[0], v3_scale(up, -40));
		cross.p[1] = v3_add(cross.p[1], v3_scale(up, -40));
		bust_coplanar_face const f[] = { on(o, u, v, 0, wall, 4), cross };
		CHECK(bust_coplanar_mark(f, 2, GAP, TOUCH, mark), "%s: marked", what);
		CHECK(!mark[0] && !mark[1], "%s: faces that cross", what);
	}
}

int main(void)
{
	planes(v3(0, 0, 0), v3(1, 0, 0), v3(0, 1, 0), "the xy plane");
	planes(v3(-500, 20, 3000), v3(0, 0, 1), v3(1, 0, 0), "the floor's plane");
	planes(v3(120, -40, 77), v3_norm(v3(1, 2, 0.5f)), v3_norm(v3(-2, 1, 0)), "a tilted plane");
	u8 none[1] = { 7 };
	CHECK(bust_coplanar_mark(NULL, 0, GAP, TOUCH, none) && none[0] == 7, "no face: nothing written");
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
