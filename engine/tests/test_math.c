/* test_math.c — the matrix helpers: M * inverse(M) is the identity. */
#include <math.h>
#include <stdio.h>

#include "../src/util/math.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

static void check_identity(char const *const what, mat4 const m, mat4 const inv, f32 const tol)
{
	mat4 const p = mat_mul(m, inv);
	for (int i = 0; i < 4; i++) {
		for (int j = 0; j < 4; j++) {
			f32 const want = i == j ? 1.0f : 0.0f;
			CHECK(fabsf(p.m[i][j] - want) <= tol, "%s: M * inverse(M) [%d][%d] = %g", what, i, j, p.m[i][j]);
		}
	}
}

int main(void)
{
	/* a pure rotation: the inverse is the transpose */
	mat4 const r = mat_rotate_ps1(300, 700, 1100);
	mat4 const ri = mat_inverse_affine(r);
	check_identity("rotation (affine)", r, ri, 1e-4f);
	for (int i = 0; i < 3; i++) {
		for (int j = 0; j < 3; j++) {
			CHECK(fabsf(ri.m[i][j] - r.m[j][i]) <= 1e-4f, "rotation inverse is the transpose [%d][%d]", i, j);
		}
	}
	check_identity("rotation (general)", r, mat_invert(r), 1e-4f);

	/* a scaled rotation with a translation */
	mat4 const m = mat_mul(mat_translate(10.0f, -20.0f, 30.0f), mat_mul(r, mat_scale(2.0f, 3.0f, 0.5f)));
	check_identity("scaled rotation + translation (affine)", m, mat_inverse_affine(m), 1e-4f);
	check_identity("scaled rotation + translation (general)", m, mat_invert(m), 1e-4f);

	/* a general 4x4 */
	mat4 g = mat_identity();
	f32 const v[16] = { 2, 1, 0, 3, 1, 3, 1, 0, 0, 1, 4, 2, 1, 0, 2, 5 };
	for (int i = 0; i < 4; i++) {
		for (int j = 0; j < 4; j++) {
			g.m[i][j] = v[i * 4 + j];
		}
	}
	check_identity("general 4x4", g, mat_invert(g), 1e-4f);

	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
