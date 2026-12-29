/* test_math.c — the matrix helpers: M * inverse(M) is the identity, the affine products against the general ones, and
 * bust_lrintf against lrintf, bust_lroundf against lroundf. */
#include <math.h>
#include <string.h>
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

/* The product as its definition reads: the sixteen sums of four terms. */
static mat4 mul_plain(mat4 const *const a, mat4 const *const b)
{
	mat4 r;
	for (int i = 0; i < 4; i++) {
		for (int j = 0; j < 4; j++) {
			f32 s = 0;
			for (int k = 0; k < 4; k++) {
				s += a->m[i][k] * b->m[k][j];
			}
			r.m[i][j] = s;
		}
	}
	return r;
}

static u32 rng_state = 0x2545f491u;
static f32 rng(void)
{
	rng_state = rng_state * 1664525u + 1013904223u;
	u32 const pick = rng_state >> 28;
	if (pick == 0) {
		return 0.0f;
	}
	if (pick == 1) {
		return -0.0f;
	}
	return ((f32)(s32)(rng_state >> 8 & 0xffff) - 32768.0f) / (pick < 8 ? 4096.0f : 7.0f);
}

/* mat_mul's short path for matrices without a projection, and mat_trs, give the bits of the plain product. */
static void check_affine_paths(void)
{
	int differ = 0;
	for (int round = 0; round < 20000; round++) {
		mat4 a = mat_identity(), b = mat_identity();
		for (int i = 0; i < 3; i++) {
			for (int j = 0; j < 4; j++) {
				a.m[i][j] = rng();
				b.m[i][j] = rng();
			}
		}
		if (round % 5 == 4) {
			b.m[3][round % 4] = rng();   /* a last row of its own: the whole product */
		}
		mat4 const want = mul_plain(&a, &b), got = mat_mul(a, b);
		differ += memcmp(&want, &got, sizeof want) != 0;

		vec3 const t = { rng(), rng(), rng() }, sc = { rng(), rng(), rng() };
		mat4 const T = mat_translate(t.x, t.y, t.z), S = mat_scale(sc.x, sc.y, sc.z);
		mat4 const rs = mul_plain(&b, &S), trs = mul_plain(&T, &rs), got_trs = mat_trs(t, &b, sc);
		differ += memcmp(&trs, &got_trs, sizeof trs) != 0;
	}
	CHECK(differ == 0, "the affine products differ from the plain ones in %d cases", differ);
}

/* bust_lrintf is the C library's lrintf: the ties, both signs, the whole range a float has fractions in and past it. */
static void check_lrintf(void)
{
	int differ = 0;
	for (int k = -70000; k <= 70000 && !differ; k++) {
		f32 const tie = (f32)k + 0.5f, by = (f32)k * 0.37f;
		differ += bust_lrintf(tie) != (s32)lrintf(tie) || bust_lrintf(by) != (s32)lrintf(by);
	}
	u32 seed = 0x2545f491u;
	for (int i = 0; i < 2000000 && !differ; i++) {
		seed = seed * 1664525u + 1013904223u;
		u32 bits = seed;
		bits = (bits & 0x807fffffu) | (u32)(96 + (seed >> 9) % 62) << 23;   /* exponents 2^-31 .. 2^30 */
		f32 x;
		memcpy(&x, &bits, sizeof x);
		if (bust_lrintf(x) != (s32)lrintf(x)) {
			printf("  %g: %d, lrintf %ld\n", (double)x, (int)bust_lrintf(x), lrintf(x));
			differ++;
		}
	}
	static f32 const edge[] = { 0.0f, -0.0f, 0.5f, -0.5f, 1.5f, -1.5f, 2.5f, 8388607.5f, -8388607.5f, 8388608.0f, -8388608.0f, 8388609.0f,
		16777216.0f, -16777216.0f, 2147483520.0f, -2147483648.0f, 0.49999997f, -0.49999997f, 4194303.5f, 4194304.5f };
	for (int i = 0; i < BUST_ARRAY_LEN(edge); i++) {
		differ += bust_lrintf(edge[i]) != (s32)lrintf(edge[i]);
	}
	CHECK(differ == 0, "bust_lrintf differs from lrintf");
}

/* bust_lroundf is the C library's lroundf: the ties (away from zero), both signs, the values a step under a tie, the
 * whole range a float has fractions in and past it. */
static void check_lroundf(void)
{
	int differ = 0;
	for (int k = -70000; k <= 70000 && !differ; k++) {
		f32 const tie = (f32)k + 0.5f, by = (f32)k * 0.37f;
		differ += bust_lroundf(tie) != (s32)lroundf(tie) || bust_lroundf(by) != (s32)lroundf(by);
		differ += bust_lroundf(nextafterf(tie, 0.0f)) != (s32)lroundf(nextafterf(tie, 0.0f));
		differ += bust_lroundf(nextafterf(tie, 1e9f)) != (s32)lroundf(nextafterf(tie, 1e9f));
	}
	u32 seed = 0x9e3779b9u;
	for (int i = 0; i < 2000000 && !differ; i++) {
		seed = seed * 1664525u + 1013904223u;
		u32 bits = seed;
		bits = (bits & 0x807fffffu) | (u32)(96 + (seed >> 9) % 62) << 23;   /* exponents 2^-31 .. 2^30 */
		f32 x;
		memcpy(&x, &bits, sizeof x);
		if (bust_lroundf(x) != (s32)lroundf(x)) {
			printf("  %g: %d, lroundf %ld\n", (double)x, (int)bust_lroundf(x), lroundf(x));
			differ++;
		}
	}
	static f32 const edge[] = { 0.0f, -0.0f, 0.5f, -0.5f, 1.5f, -1.5f, 2.5f, -2.5f, 8388607.5f, -8388607.5f, 8388608.0f, -8388608.0f, 8388609.0f,
		16777216.0f, -16777216.0f, 2147483520.0f, -2147483648.0f, 0.49999997f, -0.49999997f, 4194303.5f, 4194304.5f };
	for (int i = 0; i < BUST_ARRAY_LEN(edge); i++) {
		differ += bust_lroundf(edge[i]) != (s32)lroundf(edge[i]);
	}
	CHECK(differ == 0, "bust_lroundf differs from lroundf");
}

int main(void)
{
	check_lrintf();
	check_lroundf();
	check_affine_paths();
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
