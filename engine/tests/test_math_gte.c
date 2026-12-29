/* test_math_gte.c — the PS1 integer math (util/math.h) beyond the float matrices: the sine table's symmetries, the GTE-style
 * matrix products and scales, ApplyMatrixLV, SquareRoot0's error bound, VectorNormalS, the angle functions; and the
 * coprocessor's vertex sums in 32 bits (util/gte.h bust_gte_mac_narrow) against the 64-bit ones. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/util/gte.h"
#include "../src/util/math.h"

#define PI_ 3.14159265358979323846

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

static void test_sine(void)
{
	s16 const *const t = bust_sin_table();
	CHECK(t[0] == 0, "sin 0 is 0");
	/* the table is round(sin * 4096) */
	int worst = 0;
	for (int i = 0; i < 1024; i++) {
		double const want = sin((double)i * 2.0 * PI_ / 4096.0) * 4096.0;
		int d = abs((int)lrint(want) - t[i]);
		if (d > worst) {
			worst = d;
		}
	}
	CHECK(worst <= 1, "the table is within 1 of round(sin x 4096) (worst %d)", worst);
	int bad = 0;
	for (int a = -4096; a <= 8192; a++) {
		if (bust_sin(a) != bust_sin(a & 4095)) {
			bad++;                 /* a turn is 4096 */
		}
		if (bust_sin(a) != -bust_sin(a + 2048)) {
			bad++;                /* half a turn flips */
		}
		if (bust_sin(a) != bust_sin(2048 - a)) {
			bad++;                 /* symmetric about a quarter */
		}
		if (bust_cos(a) != bust_sin(a + 1024)) {
			bad++;
		}
		if (abs(bust_sin(a)) > 4096 || abs(bust_cos(a)) > 4096) {
			bad++;
		}
	}
	CHECK(bad == 0, "%d sine symmetry violations", bad);
	CHECK(bust_sin(1024) == 4096 && bust_sin(3072) == -4096 && bust_cos(0) == 4096 && bust_cos(2048) == -4096 && bust_cos(1024) == 0, "the quarter points");
	CHECK(bust_sin(512) == bust_cos(512), "45 degrees: sin = cos (%d, %d)", bust_sin(512), bust_cos(512));
	/* sin^2 + cos^2 = 1 within the table's rounding */
	int worst2 = 0;
	for (int a = 0; a < 4096; a++) {
		int const e = abs(bust_sin(a) * bust_sin(a) + bust_cos(a) * bust_cos(a) - 4096 * 4096);
		if (e > worst2) {
			worst2 = e;
		}
	}
	CHECK(worst2 < 4096 * 4, "sin^2 + cos^2 within %d of 4096^2", worst2);
	/* The table is the double sine of each angle of the turn, rounded half away from zero (what a stage script worked out
	 * for itself before it read the table: bust.math.sin), with no value near enough to a half for a C library's last
	 * bit to change it: the same table on every machine. */
	int differ = 0;
	double nearest = 1.0;
	for (int a = -8192; a <= 16384; a++) {
		double const x = sin((double)(a & 0xfff) * PI_ / 2048.0) * 4096.0, c = cos((double)a * PI_ / 2048.0) * 4096.0;
		differ += bust_sin(a) != (int)(x >= 0 ? floor(x + 0.5) : -floor(-x + 0.5));
		differ += bust_cos(a) != (int)(c >= 0 ? floor(c + 0.5) : -floor(-c + 0.5));
		double const off = fabs(fabs(x) - floor(fabs(x)) - 0.5);
		nearest = off < nearest ? off : nearest;
	}
	CHECK(differ == 0, "%d angles whose rounded double sine or cosine is not the table's", differ);
	CHECK(nearest > 1e-6, "a sine x 4096 within %g of a half: the rounding would depend on the C library", nearest);
}

static void test_rot_gte(void)
{
	s16 zero[3] = { 0, 0, 0 }, m[3][3];
	bust_rot_matrix_gte(zero, m);
	int id = 1;
	for (int i = 0; i < 3; i++) {
		for (int j = 0; j < 3; j++) {
			if (m[i][j] != (i == j ? 4096 : 0)) {
				id = 0;
			}
		}
	}
	CHECK(id, "no rotation is the identity (4096 = 1.0)");
	/* a quarter turn about z sends x to y: column 0 is (0, 1, 0) */
	s16 const rz[3] = { 0, 0, 1024 };
	bust_rot_matrix_gte(rz, m);
	CHECK(m[0][0] == 0 && m[1][0] == 4096 && m[0][1] == -4096 && m[2][2] == 4096, "a quarter turn about z: [%d %d; %d %d]", m[0][0], m[0][1], m[1][0], m[1][1]);
	/* every rotation is orthonormal to the integer pipeline's rounding */
	int worst = 0;
	for (int k = 0; k < 200; k++) {
		s16 const r[3] = { (s16)(k * 97 % 4096), (s16)(k * 211 % 4096), (s16)(k * 53 % 4096) };
		bust_rot_matrix_gte(r, m);
		for (int a = 0; a < 3; a++) {
			for (int b = a; b < 3; b++) {
				int dot = 0;
				for (int c = 0; c < 3; c++) {
					dot += m[a][c] * m[b][c];
				}
				int const e = abs(dot - (a == b ? 4096 * 4096 : 0));
				if (e > worst) {
					worst = e;
				}
			}
		}
	}
	CHECK(worst < 4096 * 16, "rows orthonormal within %d of 4096^2 (0.4%%)", worst);
	/* libgte's RotMatrix of nothing is the identity too */
	bust_rot_matrix_libgte(zero, m);
	CHECK(m[0][0] == 4096 && m[1][1] == 4096 && m[2][2] == 4096 && m[0][1] == 0 && m[2][0] == 0, "libgte: no rotation is the identity");
	/* the roll and RotMatrixX: a half turn negates the rows they turn */
	s16 q[3][3] = { { 4096, 0, 0 }, { 0, 4096, 0 }, { 0, 0, 4096 } };
	bust_rot_matrix_z_apply(2048, q);
	CHECK(q[0][0] == -4096 && q[1][1] == -4096 && q[2][2] == 4096, "z roll by a half turn: rows 0 and 1 negate");
	s16 q2[3][3] = { { 4096, 0, 0 }, { 0, 4096, 0 }, { 0, 0, 4096 } };
	bust_rot_matrix_x_apply(2048, q2);
	CHECK(q2[0][0] == 4096 && q2[1][1] == -4096 && q2[2][2] == -4096, "x roll by a half turn: rows 1 and 2 negate");
	s16 q3[3][3] = { { 4096, 0, 0 }, { 0, 4096, 0 }, { 0, 0, 4096 } };
	bust_rot_matrix_z_apply(0, q3);
	CHECK(q3[0][0] == 4096 && q3[1][1] == 4096 && q3[0][1] == 0, "a zero roll changes nothing");
}

static void test_gte_matrix(void)
{
	bust_gte_matrix id;
	memset(&id, 0, sizeof id);
	for (int i = 0; i < 3; i++) {
		id.r[i][i] = 4096;
	}
	bust_gte_matrix a;
	memset(&a, 0, sizeof a);
	for (int i = 0; i < 3; i++) {
		for (int j = 0; j < 3; j++) {
			a.r[i][j] = (s16)(i * 300 - j * 170 + 7);
		}
	}
	a.t[0] = 100; a.t[1] = -250; a.t[2] = 4000;
	bust_gte_matrix o;
	bust_gte_comp(&id, &a, &o);
	CHECK(!memcmp(o.r, a.r, sizeof a.r) && o.t[0] == a.t[0] && o.t[1] == a.t[1] && o.t[2] == a.t[2], "identity x a is a");
	bust_gte_comp(&a, &id, &o);
	CHECK(!memcmp(o.r, a.r, sizeof a.r) && o.t[0] == a.t[0] && o.t[1] == a.t[1] && o.t[2] == a.t[2], "a x identity is a");
	/* saturation: 4096 x 4096 x 8 overflows an s16 */
	bust_gte_matrix big;
	memset(&big, 0, sizeof big);
	for (int i = 0; i < 3; i++) {
		for (int j = 0; j < 3; j++) {
			big.r[i][j] = 32767;
		}
	}
	bust_gte_comp(&big, &big, &o);
	CHECK(o.r[0][0] == 32767, "the product saturates at the top (%d)", o.r[0][0]);
	for (int i = 0; i < 3; i++) {
		for (int j = 0; j < 3; j++) {
			big.r[i][j] = (s16)(i == 0 ? -32768 : 32767);
		}
	}
	bust_gte_comp(&big, &big, &o);
	CHECK(o.r[0][0] == -32768 || o.r[0][0] == 32767, "and at the bottom (%d)", o.r[0][0]);
	/* scale: each column times s >> 12 */
	bust_gte_matrix sc = id;
	s32 s[3] = { 2048, 4096, -4096 };
	bust_gte_scale(&sc, s);
	CHECK(sc.r[0][0] == 2048 && sc.r[1][1] == 4096 && sc.r[2][2] == -4096 && sc.r[0][1] == 0, "scale: columns x (0.5, 1, -1)");
	/* float conversion round trip */
	mat4 f = mat_identity();
	f.m[0][3] = 12.0f; f.m[1][3] = -400.0f; f.m[2][3] = 77.0f;
	f.m[0][0] = 0.5f; f.m[1][1] = -0.25f;
	bust_gte_matrix const g = bust_gte_from_mat4(f);
	CHECK(g.r[0][0] == 2048 && g.r[1][1] == -1024 && g.r[2][2] == 4096 && g.t[0] == 12 && g.t[1] == -400 && g.t[2] == 77, "from_mat4's words");
	mat4 const back = bust_gte_to_mat4(&g);
	int same = 1;
	for (int i = 0; i < 4; i++) {
		for (int j = 0; j < 4; j++) {
			if (fabsf(back.m[i][j] - f.m[i][j]) > 1.0f / 4096) {
				same = 0;
			}
		}
	}
	CHECK(same, "to_mat4 undoes from_mat4 within one unit");
	/* a rotation beyond the s16 range is saturated, not wrapped */
	mat4 huge = mat_identity();
	huge.m[0][0] = 100.0f;
	CHECK(bust_gte_from_mat4(huge).r[0][0] == 32767, "an element over 8.0 saturates");
}

static void test_apply_lv(void)
{
	s16 const m[3][3] = { { 4096, 0, 0 }, { 0, 4096, 0 }, { 0, 0, 4096 } };
	s32 v[3] = { 123456789, -987654, 31 }, out[3];
	bust_apply_matrix_lv(m, v, out);
	CHECK(out[0] == v[0] && out[1] == v[1] && out[2] == v[2], "the identity keeps a 32-bit vector (%d %d %d)", out[0], out[1], out[2]);
	s16 const half[3][3] = { { 2048, 0, 0 }, { 0, 2048, 0 }, { 0, 0, -2048 } };
	s32 const w[3] = { 2000000, -1000, 7 };
	bust_apply_matrix_lv(half, w, out);
	CHECK(abs(out[0] - 1000000) <= 1 && abs(out[1] + 500) <= 1 && abs(out[2] + 3) <= 1, "half and a flip: %d %d %d", out[0], out[1], out[2]);
	/* a permutation */
	s16 const p[3][3] = { { 0, 4096, 0 }, { 0, 0, 4096 }, { 4096, 0, 0 } };
	s32 const u[3] = { 11, 22, 33 };
	bust_apply_matrix_lv(p, u, out);
	CHECK(out[0] == 22 && out[1] == 33 && out[2] == 11, "a permutation matrix: %d %d %d", out[0], out[1], out[2]);
}

static void test_sqrt_normal(void)
{
	CHECK(bust_square_root0(0) == 0, "sqrt 0");
	int bad_sqrt = 0;
	for (s32 v = 1 << 14; v < 0x7fffffff / 3 && v > 0; v += 1 + v / 37) {   /* eight significant bits: a step of 1/64 in the argument */
		double const want = sqrt((double)v);
		int const got = bust_square_root0(v);
		if (got > want + 0.01 || want - got > 1.0 + want * 0.0079) {
			bad_sqrt++;
		}
	}
	CHECK(bad_sqrt == 0, "SquareRoot0 is never above the root and at most one table step (0.8%%) + 1 below: %d off", bad_sqrt);
	CHECK(bust_square_root0(10334 * 10334) == 10290, "the documented 10334^2 gives 10290 (%d)", bust_square_root0(10334 * 10334));
	CHECK(bust_square_root0(64) >= 7 && bust_square_root0(64) <= 8, "sqrt 64 is %d", bust_square_root0(64));

	/* VectorNormalS: the result has length ~4096 in the input's direction; the zero vector stays zero */
	s16 z[3] = { 0, 0, 0 }, out[3];
	bust_vector_normal_s(z, out);
	CHECK(!out[0] && !out[1] && !out[2], "the zero vector stays zero");
	int bad = 0;
	for (int k = 1; k < 300; k++) {
		s16 const in[3] = { (s16)(k * 37 % 2000 - 900), (s16)(k * 91 % 3000 - 1500), (s16)(k * 13 % 500 + 1) };
		bust_vector_normal_s(in, out);
		double const len = sqrt((double)out[0] * out[0] + (double)out[1] * out[1] + (double)out[2] * out[2]);
		if (fabs(len - 4096.0) > 4096.0 * 0.01) {
			bad++;
		}
		double const li = sqrt((double)in[0] * in[0] + (double)in[1] * in[1] + (double)in[2] * in[2]);
		for (int c = 0; c < 3; c++) {
			if (fabs(out[c] - in[c] / li * 4096.0) > 4096.0 * 0.012) {
				bad++;
			}
		}
	}
	CHECK(bad == 0, "%d normalisations off by more than 1.2%%", bad);
	s16 const axis[3] = { 0, 5000, 0 };
	bust_vector_normal_s(axis, out);
	CHECK(out[0] == 0 && out[2] == 0 && out[1] > 4050 && out[1] <= 4096 + 12, "an axis normalises to 4096 (%d)", out[1]);
}

static void test_angles(void)
{
	CHECK(fabsf(bust_asin(1.0f) - (float)(PI_ / 2)) < 1e-6f && fabsf(bust_acos(1.0f)) < 1e-6f && fabsf(bust_atan2(1.0f, 1.0f) - (float)(PI_ / 4)) < 1e-6f, "the float angle functions");
	CHECK(fabsf(bust_atan2(0.0f, -1.0f) - (float)PI_) < 1e-6f && fabsf(bust_atan2(-1.0f, 0.0f) + (float)(PI_ / 2)) < 1e-6f, "atan2's quadrants");
	/* ratan2, with no table loaded: the exact angle in 4096ths, the quadrants unfolded */
	CHECK(bust_ratan2(0, 100) == 0 && bust_ratan2(100, 0) == 1024 && bust_ratan2(0, -100) == 2048, "ratan2 on the axes: %d %d %d", bust_ratan2(0, 100), bust_ratan2(100, 0), bust_ratan2(0, -100));
	CHECK(bust_ratan2(100, 100) == 512 && bust_ratan2(100, -100) == 1536 && (bust_ratan2(-100, 100) & 4095) == 3584, "ratan2 on the diagonals");
	int bad = 0;
	for (int a = 1; a < 4096; a += 7) {
		s32 const x = (s32)lrint(cos(a * 2 * PI_ / 4096) * 10000), y = (s32)lrint(sin(a * 2 * PI_ / 4096) * 10000);
		int const got = bust_ratan2(y, x) & 4095;
		int d = abs(got - a);
		if (d > 2048) {
			d = 4096 - d;
		}
		if (d > 3) {
			bad++;
		}
	}
	CHECK(bad == 0, "%d ratan2 results more than 3 units from the angle", bad);
}

/* A matrix bust_gte_narrow passes gives bust_gte_mac's numbers in 32-bit sums for every vertex within the reach, the
 * reach's own corners included; one a single term past 32 bits is refused. */
static void test_mac_narrow(void)
{
	u32 seed = 77;
	int passed = 0, bad = 0;
	for (int t = 0; t < 20000; t++) {
		s32 im[3][4];
		int const scale = t % 5;   /* rotations of 1.0, larger ones, and entries near the limit */
		for (int i = 0; i < 3; i++) {
			for (int j = 0; j < 3; j++) {
				seed = seed * 1664525u + 1013904223u;
				s32 const span = scale == 0 ? 4097 : scale == 1 ? 20000 : scale == 2 ? 40000 : scale == 3 ? 70000 : 300000;
				im[i][j] = (s32)((seed >> 8) % (u32)(2 * span + 1)) - span;
			}
			seed = seed * 1664525u + 1013904223u;
			im[i][3] = (s32)(seed >> (t % 3 == 0 ? 2 : 6)) - (s32)(0x80000000u >> (t % 3 == 0 ? 2 : 6));
		}
		seed = seed * 1664525u + 1013904223u;
		s32 const reach = 1 + (s32)((seed >> 8) % 32768u);
		if (!bust_gte_narrow(im, reach)) {
			continue;
		}
		passed++;
		for (int k = 0; k < 24; k++) {
			s32 v[3];
			for (int c = 0; c < 3; c++) {
				seed = seed * 1664525u + 1013904223u;
				v[c] = k < 8 ? ((k >> c) & 1 ? reach : -reach) : (s32)((seed >> 8) % (u32)(2 * reach + 1)) - reach;
			}
			s32 wide[3], narrow[3];
			bust_gte_mac(im, v[0], v[1], v[2], wide);
			bust_gte_mac_narrow(im, v[0], v[1], v[2], narrow);
			if (memcmp(wide, narrow, sizeof wide) != 0) {
				bad++;
			}
		}
	}
	CHECK(passed > 4000, "matrices whose sums stay within 32 bits (%d of 20000)", passed);
	CHECK(bad == 0, "%d vertices whose 32-bit sums are not the 64-bit ones", bad);
	s32 const edge[3][4] = { { 0x10000, 0, 0, 0 }, { 0, 4096, 0, 0 }, { 0, 0, 4096, 0 } };
	CHECK(bust_gte_narrow(edge, 32767), "a term of 2^31 - 2^16 stays within 32 bits");
	CHECK(!bust_gte_narrow(edge, 32768), "a term of 2^31 does not");
	s32 const far[3][4] = { { 4096, 0, 0, 0x7fffffff }, { 0, 4096, 0, 0 }, { 0, 0, 4096, 0 } };
	CHECK(!bust_gte_narrow(far, 1), "nor a translation at the top of 32 bits with any vertex");
}

int main(void)
{
	printf("test: the PS1 integer math\n");
	test_sine();
	test_rot_gte();
	test_gte_matrix();
	test_apply_lv();
	test_sqrt_normal();
	test_angles();
	test_mac_narrow();
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
