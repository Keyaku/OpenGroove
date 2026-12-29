#include "math.h"
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#include <math.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

/* A quarter-period sine table, 1024 entries, values in [-4096, 4096].
 * Reconstructed with the same rounding as the original's table, so a
 * rotation matches the source bit-exactly. */
static s16 sin_tab[1024];
static int sin_tab_ready;

static void sin_tab_init(void)
{
	for (int i = 0; i < 1024; i++) {
		double const a = (double)i * (M_PI / 2048.0); /* 1024 entries == 90 degrees */
		double const v = sin(a) * 4096.0;
		s32 r = (s32)lround(v);
		if (r > 4096) {
			r = 4096;
		}
		if (r < -4096) {
			r = -4096;
		}
		sin_tab[i] = (s16)r;
	}
	sin_tab_ready = 1;
}

s16 const *bust_sin_table(void)
{
	if (!sin_tab_ready) {
		sin_tab_init();
	}
	return sin_tab;
}

vec3 v3(f32 const x, f32 const y, f32 const z) { vec3 r = { x, y, z }; return r; }
vec3 v3_add(vec3 const a, vec3 const b) { return v3(a.x + b.x, a.y + b.y, a.z + b.z); }
vec3 v3_sub(vec3 const a, vec3 const b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
vec3 v3_scale(vec3 const a, f32 s) { return v3(a.x * s, a.y * s, a.z * s); }
f32 v3_dot(vec3 const a, vec3 const b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
vec3 v3_cross(vec3 const a, vec3 const b)
{
	return v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}
f32 v3_len(vec3 const a) { return sqrtf(v3_dot(a, a)); }
vec3 v3_norm(vec3 const a)
{
	f32 l = v3_len(a);
	return l > 1e-8f ? v3_scale(a, 1.0f / l) : a;
}

mat4 mat_identity(void)
{
	mat4 m = { { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 }, { 0, 0, 0, 1 } } };
	return m;
}

mat4 mat_mul(mat4 const a, mat4 const b)
{
	mat4 r;
	mat_mul_into(&r, &a, &b);
	return r;
}

mat4 mat_translate(f32 x, f32 const y, f32 const z)
{
	mat4 m = mat_identity();
	m.m[0][3] = x; m.m[1][3] = y; m.m[2][3] = z;
	return m;
}

mat4 mat_scale(f32 x, f32 y, f32 const z)
{
	mat4 m = mat_identity();
	m.m[0][0] = x; m.m[1][1] = y; m.m[2][2] = z;
	return m;
}

mat4 mat_trs(vec3 const t, mat4 const *const r, vec3 const s)
{
	mat4 m;
	mat_trs_into(&m, t, r, s);
	return m;
}

/* The sine and cosine of an angle of 4096 to a turn, as sinf and cosf give them for it. A pose asks for the same angles
 * tick after tick, twelve a node, and a C library may work them out in doubles (newlib's sinf does), which a processor
 * without double arithmetic runs in software: each angle within two turns of zero is worked out once and kept, the
 * float's bits + 1 in a word (0: not yet), so any thread reads a whole value. */
enum { TRIG_HALF = 8192 };
static _Atomic u32 trig_sin[TRIG_HALF * 2], trig_cos[TRIG_HALF * 2];

static inline void trig4096(s16 const a, f32 *const s, f32 *const c)
{
	f32 const x = (f32)a * (2.0f * (f32)M_PI / 4096.0f);
	if (a < -TRIG_HALF || a >= TRIG_HALF) {
		*s = sinf(x); *c = cosf(x);
		return;
	}
	u32 const i = (u32)(a + TRIG_HALF);
	u32 sb = atomic_load_explicit(&trig_sin[i], memory_order_relaxed), cb = atomic_load_explicit(&trig_cos[i], memory_order_relaxed);
	if (!sb || !cb) {
		f32 const sv = sinf(x), cv = cosf(x);
		memcpy(&sb, &sv, sizeof sb); memcpy(&cb, &cv, sizeof cb);
		sb++; cb++;
		atomic_store_explicit(&trig_sin[i], sb, memory_order_relaxed);
		atomic_store_explicit(&trig_cos[i], cb, memory_order_relaxed);
	}
	sb--; cb--;
	memcpy(s, &sb, sizeof sb); memcpy(c, &cb, sizeof cb);
}

/* Reproduces the engine's RotMatrix (fcn.8001dfac): M = Rz * Ry * Rx,
 * angles in 4096-per-revolution units. The engine stores the result as
 * s16 elements scaled by 4096 in the matrix, i.e. unit length == 4096.
 * Here the matrix is unit-normalised (scale 1.0) for float math; callers
 * that need the raw 4096-scaled form use bust_rot_matrix_raw. */
void mat_rotate_ps1_into(mat4 *const m, s16 const rx, s16 const ry, s16 const rz)
{
	f32 cx, sx, cy, sy, cz, sz;
	trig4096(rx, &sx, &cx);
	trig4096(ry, &sy, &cy);
	trig4096(rz, &sz, &cz);
	m->m[0][0] = cz * cy;
	m->m[0][1] = cz * sy * sx - sz * cx;
	m->m[0][2] = cz * sy * cx + sz * sx;
	m->m[1][0] = sz * cy;
	m->m[1][1] = sz * sy * sx + cz * cx;
	m->m[1][2] = sz * sy * cx - cz * sx;
	m->m[2][0] = -sy;
	m->m[2][1] = cy * sx;
	m->m[2][2] = cy * cx;
	m->m[0][3] = m->m[1][3] = m->m[2][3] = 0.0f;
	m->m[3][0] = m->m[3][1] = m->m[3][2] = 0.0f;
	m->m[3][3] = 1.0f;
}

mat4 mat_rotate_ps1(s16 const rx, s16 const ry, s16 const rz)
{
	mat4 m;
	mat_rotate_ps1_into(&m, rx, ry, rz);
	return m;
}

mat4 mat_rotate_xyz(s16 rx, s16 ry, s16 const rz)
{
	f32 cx, sx, cy, sy, cz, sz;
	trig4096(rx, &sx, &cx);
	trig4096(ry, &sy, &cy);
	trig4096(rz, &sz, &cz);
	mat4 m = mat_identity();
	m.m[0][0] = cy * cz;
	m.m[0][1] = -cy * sz;
	m.m[0][2] = sy;
	m.m[1][0] = sx * sy * cz + cx * sz;
	m.m[1][1] = -sx * sy * sz + cx * cz;
	m.m[1][2] = -sx * cy;
	m.m[2][0] = -cx * sy * cz + sx * sz;
	m.m[2][1] = cx * sy * sz + sx * cz;
	m.m[2][2] = cx * cy;
	return m;
}

vec3 mat_transform_point(mat4 const m, vec3 const p)
{
	return mat_point(&m, p);
}

vec3 mat_transform_dir(mat4 const m, vec3 const p)
{
	return v3(m.m[0][0] * p.x + m.m[0][1] * p.y + m.m[0][2] * p.z,
		m.m[1][0] * p.x + m.m[1][1] * p.y + m.m[1][2] * p.z,
		m.m[2][0] * p.x + m.m[2][1] * p.y + m.m[2][2] * p.z);
}

mat4 mat_inverse_affine(mat4 const m)
{
	mat4 r = mat_identity();
	f32 const det = m.m[0][0] * (m.m[1][1] * m.m[2][2] - m.m[1][2] * m.m[2][1])
		- m.m[0][1] * (m.m[1][0] * m.m[2][2] - m.m[1][2] * m.m[2][0])
		+ m.m[0][2] * (m.m[1][0] * m.m[2][1] - m.m[1][1] * m.m[2][0]);
	if (fabsf(det) < 1e-12f) {
		return r;
	}
	f32 const inv = 1.0f / det;
	/* The inverse of the 3x3 is the transposed cofactor matrix over the determinant: the cofactor of (i, j) lands at (j, i). */
	for (int i = 0; i < 3; i++) {
		for (int j = 0; j < 3; j++) {
			f32 const c = (m.m[(i + 1) % 3][(j + 1) % 3] * m.m[(i + 2) % 3][(j + 2) % 3]
				- m.m[(i + 1) % 3][(j + 2) % 3] * m.m[(i + 2) % 3][(j + 1) % 3]) * inv;
			r.m[j][i] = c;
		}
	}
	for (int i = 0; i < 3; i++) {
		r.m[i][3] = -(r.m[i][0] * m.m[0][3] + r.m[i][1] * m.m[1][3] + r.m[i][2] * m.m[2][3]);
	}
	return r;
}

mat4 mat_invert(mat4 m)
{
	/* General 4x4 inverse: the adjugate (the transposed cofactor matrix) over the determinant. */
	f32 a[4][4];
	for (int i = 0; i < 4; i++) {
		for (int j = 0; j < 4; j++) {
			a[i][j] = m.m[i][j];
		}
	}
	f32 cof[4][4];
	for (int i = 0; i < 4; i++) {
		for (int j = 0; j < 4; j++) {
			f32 s3[3][3];
			for (int y = 0, ry = 0; y < 4; y++) {
				if (y == i) {
					continue;
				}
				for (int x = 0, rx = 0; x < 4; x++) {
					if (x == j) {
						continue;
					}
					s3[ry][rx++] = a[y][x];
				}
				ry++;
			}
			f32 const d = s3[0][0] * (s3[1][1] * s3[2][2] - s3[1][2] * s3[2][1])
				- s3[0][1] * (s3[1][0] * s3[2][2] - s3[1][2] * s3[2][0])
				+ s3[0][2] * (s3[1][0] * s3[2][1] - s3[1][1] * s3[2][0]);
			cof[i][j] = ((i + j) & 1) ? -d : d;
		}
	}
	f32 const det = a[0][0] * cof[0][0] + a[0][1] * cof[0][1] + a[0][2] * cof[0][2] + a[0][3] * cof[0][3];
	mat4 r = mat_identity();
	if (fabsf(det) < 1e-20f) {
		return r;
	}
	f32 const id = 1.0f / det;
	for (int i = 0; i < 4; i++) {
		for (int j = 0; j < 4; j++) {
			r.m[i][j] = cof[j][i] * id;
		}
	}
	return r;
}

void bust_project(mat4 const *const view, mat4 const *const proj, vec3 const model, vec3 *const view_out,
	f32 *const sx, f32 *const sy, f32 *const inv_z)
{
	vec3 const vp = mat_transform_point(*view, model);
	if (view_out) {
		*view_out = vp;
	}
	vec3 const cp = mat_transform_point(*proj, vp);
	f32 const w = vp.z;
	f32 const iz = 1.0f / (w < 1.0f ? 1.0f : w);
	*sx = cp.x * iz;
	*sy = cp.y * iz;
	*inv_z = iz;
}

f32 bust_asin(f32 const v) { return asinf(v); }
f32 bust_acos(f32 const v) { return acosf(v); }
f32 bust_atan2(f32 y, f32 x) { return atan2f(y, x); }

/* ── VectorNormalS (0x8004a740, helper 0x8004a770) ────────────────────────── */

/* The routine's 192-entry s16 table at 0x8005c76c: entry i (the normalised
 * square sum 0x40 + i) = floor(4096 * sqrt(64 / (64 + i))), generated exactly
 * by the largest t with t * t * (64 + i) <= 2^30. */
static s16 vns_tab[192];
static int vns_ready;

void bust_vector_normal_s(s16 const in[3], s16 out[3])
{
	if (!vns_ready) {
		for (int i = 0; i < 192; i++) {
			s32 t = 4096;
			while ((s64)t * t * (64 + i) > (1LL << 30)) {
				t--;
			}
			vns_tab[i] = (s16)t;
		}
		vns_ready = 1;
	}
	/* SQR (sf = 0): MAC1..3 = IR^2; the sum is a 32-bit register */
	u32 sum = 0;
	for (int i = 0; i < 3; i++) {
		sum += (u32)((s32)in[i] * in[i]);
	}
	s32 const v0 = (s32)sum;
	/* LZCR: the leading sign bits of the sum (32 for zero) */
	int lz = 0;
	u32 const top = (u32)v0 >> 31;
	while (lz < 32 && (((u32)v0 >> (31 - lz)) & 1) == top) {
		lz++;
	}
	int const v1 = lz & ~1;
	int const sh = (31 - v1) >> 1;
	int const t3 = v1 - 24;
	s32 t4 = t3 >= 0 ? (s32)((u32)v0 << t3) : v0 >> (24 - v1);
	t4 -= 0x40;
	/* A sum of 2^31 or more (|v| > 46340) indexes before the table in the EXE; clamp */
	int idx = t4 < 0 ? 0 : t4 > 191 ? 191 : t4;
	s32 const ir0 = vns_tab[idx];
	/* GPF (sf = 0): MAC = IR * IR0, then an arithmetic shift of (31 - lz') / 2 */
	for (int i = 0; i < 3; i++) {
		out[i] = (s16)(((s32)in[i] * ir0) >> (sh & 31));
	}
}

/* SquareRoot0's table (0x8005c5d8, 192 s16): entry i = floor(512 * sqrt(64 + i)), generated exactly. */
static s16 sqrt0_tab[192];
static int sqrt0_ready;

s32 bust_square_root0(s32 const v)
{
	if (!sqrt0_ready) {
		for (int i = 0; i < 192; i++) {
			s32 t = 8192;
			while ((s64)t * t > (s64)(64 + i) << 18) {
				t--;
			}
			sqrt0_tab[i] = (s16)t;
		}
		sqrt0_ready = 1;
	}
	/* LZCR: the leading sign bits (32 for zero, which returns 0) */
	int lz = 0;
	u32 const top = (u32)v >> 31;
	while (lz < 32 && (((u32)v >> (31 - lz)) & 1) == top) {
		lz++;
	}
	if (lz == 32) {
		return 0;
	}
	int const n = lz & ~1;
	int const sh = (31 - n) >> 1;
	s32 const a = n >= 24 ? (s32)((u32)v << (n - 24)) : v >> (24 - n);
	int idx = a - 0x40;
	/* a negative v indexes outside the table in the EXE; clamp */
	idx = idx < 0 ? 0 : idx > 191 ? 191 : idx;
	return (s32)(((u32)sqrt0_tab[idx] << sh) >> 12);
}

static s16 ratan_tab[1025];
static int ratan_ready;

void bust_ratan2_set_table(s16 const tab[1025])
{
	memcpy(ratan_tab, tab, sizeof ratan_tab);
	ratan_ready = 1;
}

s32 bust_ratan2(s32 y, s32 x)
{
	if (!ratan_ready) {
		return (s32)lround(atan2((f64)y, (f64)x) * 2048.0 / M_PI);
	}
	int const nx = x < 0, ny = y < 0;
	if (nx) {
		x = -x;
	}
	if (ny) {
		y = -y;
	}
	if (!x && !y) {
		return 0;
	}
	s32 a;
	if (y < x) {
		a = ratan_tab[(y & 0x7fe00000) ? y / (x >> 10) : (y << 10) / x];
	} else {
		a = 0x400 - ratan_tab[(x & 0x7fe00000) ? x / (y >> 10) : (x << 10) / y];
	}
	if (nx) {
		a = 0x800 - a;
	}
	return ny ? -a : a;
}

void bust_rot_matrix_gte(s16 const r[3], s16 m[3][3])
{
	s32 const sx = bust_sin(r[0]), cx = bust_cos(r[0]), sy = bust_sin(r[1]), cy = bust_cos(r[1]);
	s32 const sz = bust_sin(r[2]), cz = bust_cos(r[2]);
	s32 const czsy = (cz * sy) >> 12, sysz = (sy * sz) >> 12;
	m[0][0] = (s16)((cy * cz) >> 12);
	m[0][1] = (s16)(((sz * -cx) >> 12) + ((czsy * sx) >> 12));
	m[0][2] = (s16)(((sz * sx) >> 12) + ((czsy * cx) >> 12));
	m[1][0] = (s16)((cy * sz) >> 12);
	m[1][1] = (s16)(((cz * cx) >> 12) + ((sysz * sx) >> 12));
	m[1][2] = (s16)(((cz * -sx) >> 12) + ((sysz * cx) >> 12));
	m[2][0] = (s16)-sy;
	m[2][1] = (s16)((cy * sx) >> 12);
	m[2][2] = (s16)((cy * cx) >> 12);
}

/* the 0x8005c8f8 lookups: a negative angle reads its magnitude's entry, the sine negated */
static void libgte_sincos(s32 const a, s32 *const sn, s32 *const cs)
{
	bool const neg = a < 0;
	s32 const k = (neg ? -a : a) & 0xfff;
	*sn = neg ? -bust_sin(k) : bust_sin(k);
	*cs = bust_cos(k);
}

/* 32-bit products (mult / multu's lo) shifted as s32 */
static s32 mul12(s32 const a, s32 const b) { return (s32)((u32)a * (u32)b) >> 12; }

void bust_rot_matrix_libgte(s16 const r[3], s16 m[3][3])
{
	s32 sx, cx, sy, cy, sz, cz;
	libgte_sincos(r[0], &sx, &cx);
	libgte_sincos(r[1], &sy, &cy);
	libgte_sincos(r[2], &sz, &cz);
	s32 const czmsy = mul12(cz, -sy), szmsy = mul12(sz, -sy);
	m[0][0] = (s16)mul12(cz, cy);
	m[0][1] = (s16)((s32)((u32)0 - (u32)sz * (u32)cy) >> 12);
	m[0][2] = (s16)sy;
	m[1][0] = (s16)(mul12(sz, cx) - mul12(czmsy, sx));
	m[1][1] = (s16)(mul12(cz, cx) + mul12(szmsy, sx));
	m[1][2] = (s16)((s32)((u32)0 - (u32)cy * (u32)sx) >> 12);
	m[2][0] = (s16)(mul12(sz, sx) + mul12(czmsy, cx));
	m[2][1] = (s16)(mul12(cz, sx) - mul12(szmsy, cx));
	m[2][2] = (s16)mul12(cy, cx);
}

static void rot_rows_apply(s32 const a, s16 m[3][3], int const i0, int const i1)
{
	s32 s, c;
	libgte_sincos(a, &s, &c);
	for (int j = 0; j < 3; j++) {
		s32 const r0 = m[i0][j], r1 = m[i1][j];
		m[i0][j] = (s16)((s32)((u32)c * (u32)r0 - (u32)s * (u32)r1) >> 12);
		m[i1][j] = (s16)((s32)((u32)s * (u32)r0 + (u32)c * (u32)r1) >> 12);
	}
}

void bust_rot_matrix_z_apply(s32 const a, s16 m[3][3]) { rot_rows_apply(a, m, 0, 1); }
void bust_rot_matrix_x_apply(s32 const a, s16 m[3][3]) { rot_rows_apply(a, m, 1, 2); }

void bust_apply_matrix_lv(s16 const m[3][3], s32 const v[3], s32 out[3])
{
	s32 hi[3], lo[3];
	for (int k = 0; k < 3; k++) {
		s32 const a = v[k] < 0 ? -v[k] : v[k];
		hi[k] = v[k] < 0 ? -(a >> 15) : a >> 15;
		lo[k] = v[k] < 0 ? -(a & 0x7fff) : a & 0x7fff;
	}
	for (int i = 0; i < 3; i++) {
		s64 h = 0, l = 0;
		for (int k = 0; k < 3; k++) {
			h += (s64)m[i][k] * hi[k]; l += (s64)m[i][k] * lo[k];
		}
		out[i] = (s32)(l >> 12) + (s32)h * 8;
	}
}

static s32 gte_sat16(s64 const v)
{
	return v < -0x8000 ? -0x8000 : v > 0x7fff ? 0x7fff : (s32)v;
}

void bust_gte_comp(bust_gte_matrix const *const a, bust_gte_matrix const *const b, bust_gte_matrix *const out)
{
	for (int i = 0; i < 3; i++) {
		for (int j = 0; j < 3; j++) {
			s64 acc = 0;
			for (int k = 0; k < 3; k++) {
				acc += (s64)a->r[i][k] * b->r[k][j];
			}
			out->r[i][j] = (s16)gte_sat16(acc >> 12);
		}
		s64 acc = 0;
		for (int k = 0; k < 3; k++) {
			acc += (s64)a->r[i][k] * (s16)b->t[k];
		}
		out->t[i] = (s32)(acc >> 12) + a->t[i];
	}
}

void bust_gte_scale(bust_gte_matrix *m, s32 const s[3])
{
	for (int j = 0; j < 3; j++) {
		for (int i = 0; i < 3; i++) {
			m->r[i][j] = (s16)gte_sat16(((s64)m->r[i][j] * (s16)s[j]) >> 12);
		}
	}
}

bust_gte_matrix bust_gte_from_mat4(mat4 m)
{
	bust_gte_matrix g;
	for (int i = 0; i < 3; i++) {
		for (int j = 0; j < 3; j++) {
			g.r[i][j] = (s16)gte_sat16(lrintf(m.m[i][j] * 4096.0f));
		}
		g.t[i] = (s32)lrintf(m.m[i][3]);
	}
	return g;
}

mat4 bust_gte_to_mat4(bust_gte_matrix const *const g)
{
	mat4 m = mat_identity();
	for (int i = 0; i < 3; i++) {
		for (int j = 0; j < 3; j++) {
			m.m[i][j] = (f32)g->r[i][j] / 4096.0f;
		}
		m.m[i][3] = (f32)g->t[i];
	}
	return m;
}
