/*
 * a_800156c4_geom.c - small vector/geometry helpers (0x80019930-0x80019ec4).
 *
 * Range 0x800156c4-0x8001ba88, slice "geom".  s32 vectors are 3 consecutive words (stride 4)
 * for the callers in this file; the cross product callee writes a 16-byte VECTOR.  The GTE
 * pieces (dot product via MVMVA, LZCR-based range reduction) are rewritten as plain C and
 * verified against the disassembly.  Details: .claude/docs/decomp/a_800156c4.md.
 */
#include "types.h"

extern void fn_8004b55c(const s32 *a, const s32 *b, s32 *out);	/* libgte OuterProduct-style cross product, out = a x b (VECTOR) */

/* Leading bits equal to the sign bit, 1..32: COP2 LZCR. */
static u32 lzcr(s32 v)
{
	u32 x = (u32)(v ^ (v >> 31));
	u32 n = 0;

	if (x == 0)
		return 32;
	while (!(x & 0x80000000u)) {
		x <<= 1;
		n++;
	}
	return n;
}

/*
 * 0x80019da4 vec3_dot_s16 - dot product of two s32[3] vectors using only the low 16 bits
 * (sign-extended) of each component: GTE MVMVA with RT row 3 = b, V0 = a, no shift (sf=0).
 * Side effect: clobbers GTE rotation matrix words RT31..RT33 and V0 (callers reload the
 * rotation afterwards).  Returns MAC3.
 */
s32 vec3_dot_s16(const s32 a[3], const s32 b[3])
{
	return (s32)(s16)b[0] * (s16)a[0] + (s32)(s16)b[1] * (s16)a[1] + (s32)(s16)b[2] * (s16)a[2];
}

/* 0x80019df8 min3 - smallest of three signed values (spelled as a compare tree in the original). */
s32 min3(s32 a, s32 b, s32 c)
{
	if (b <= a)
		return a < c ? b : (b < c ? b : c);
	return b < c ? a : (a < c ? a : c);
}

/*
 * 0x80019e58 vec3_scale_down - out = v >> k with k = 0x12 - min(LZCR(v[i])) when positive,
 * so the largest component keeps at most 18 significant bits (room for the 3 products of a
 * dot/cross product); out = v otherwise.
 */
void vec3_scale_down(const s32 v[3], s32 out[3])
{
	u32 lz0 = lzcr(v[0]), lz1 = lzcr(v[1]), lz2 = lzcr(v[2]);
	s32 k = 0x12 - min3((s32)lz0, (s32)lz1, (s32)lz2);
	s32 x = v[0], y = v[1], z = v[2];

	out[0] = x;
	out[1] = y;
	out[2] = z;
	if (k > 0) {
		out[0] = x >> k;
		out[1] = y >> k;
		out[2] = z >> k;
	}
}

/*
 * 0x80019ec4 vec2_scale_down - two-component version: out = v >> ((0x11 - min(LZCR)) & 31).
 * The condition tested is LZCR(v[1]) > 0 (always true for LZCR), and the shift count is masked
 * to 5 bits by the hardware shift, so inputs smaller than 2^14 are shifted by a large count
 * (result 0 or -1).  Preserved as in the original; callers pass large dot products.
 */
void vec2_scale_down(const s32 v[2], s32 out[2])
{
	s32 x = v[0], y = v[1];
	u32 lzx = lzcr(x), lzy = lzcr(y);
	u32 m = lzx < lzy ? lzx : lzy;

	out[0] = x;
	out[1] = y;
	if ((s32)lzy > 0) {
		out[0] = x >> ((0x11 - m) & 31);
		out[1] = y >> ((0x11 - m) & 31);
	}
}

/*
 * 0x80019930 point_in_triangle - sign test of point p against triangle a,b,c.  The three
 * edge cross products (p-a)x(b-a), (p-b)x(c-b), (p-c)x(a-c) are range-reduced (vec3_scale_down)
 * and their pairwise dots must be positive: n0.n1 > 0 and n0.n2 > 0 (all three on the same side).
 * Operands are s32[3] world points.
 */
int point_in_triangle(const s32 *a, const s32 *b, const s32 *c, const s32 *p)
{
	s32 d0[4], d1[4], cross[4], n0[4], n1[4], n2[4];

	d0[0] = p[0] - a[0]; d0[1] = p[1] - a[1]; d0[2] = p[2] - a[2];
	d1[0] = b[0] - a[0]; d1[1] = b[1] - a[1]; d1[2] = b[2] - a[2];
	fn_8004b55c(d0, d1, cross);
	vec3_scale_down(cross, n0);

	d0[0] = p[0] - b[0]; d0[1] = p[1] - b[1]; d0[2] = p[2] - b[2];
	d1[0] = c[0] - b[0]; d1[1] = c[1] - b[1]; d1[2] = c[2] - b[2];
	fn_8004b55c(d0, d1, cross);
	vec3_scale_down(cross, n1);
	if (vec3_dot_s16(n0, n1) < 1)
		return 0;

	d0[0] = p[0] - c[0]; d0[1] = p[1] - c[1]; d0[2] = p[2] - c[2];
	d1[0] = a[0] - c[0]; d1[1] = a[1] - c[1]; d1[2] = a[2] - c[2];
	fn_8004b55c(d0, d1, cross);
	vec3_scale_down(cross, n2);
	return vec3_dot_s16(n0, n2) > 0;
}

/*
 * 0x80019b58 segment_plane_intersect - intersect the line p1->p2 with the plane through
 * p3,p4,p5.  n = (p4-p3)x(p5-p3); num = n.(p3-p1), den = n.(p2-p1); both are range-reduced
 * with vec2_scale_down; hit = p1 + num*(p2-p1)/den.  Returns 1 (failure) when den == 0 (the
 * output is then NOT written) or when a computed coordinate falls outside s16 range (the
 * output is written up to the offending coordinate); returns 0 and fills out[3] on success.
 */
int segment_plane_intersect(const s32 *p1, const s32 *p2, const s32 *p3, const s32 *p4, const s32 *p5, s32 *out)
{
	s32 e1[4], e2[4], n[4], nd[2], red[2];

	e1[0] = p4[0] - p3[0]; e1[1] = p4[1] - p3[1]; e1[2] = p4[2] - p3[2];
	e2[0] = p5[0] - p3[0]; e2[1] = p5[1] - p3[1]; e2[2] = p5[2] - p3[2];
	fn_8004b55c(e1, e2, n);
	nd[1] = n[0] * (p2[0] - p1[0]) + n[1] * (p2[1] - p1[1]) + n[2] * (p2[2] - p1[2]);	/* den */
	nd[0] = (p3[0] - p1[0]) * n[0] + (p3[1] - p1[1]) * n[1] + (p3[2] - p1[2]) * n[2];	/* num */
	vec2_scale_down(nd, red);
	if (red[1] == 0)
		return 1;
	out[0] = p1[0] + (red[0] * (p2[0] - p1[0])) / red[1];
	if ((u32)(out[0] + 0x8000) >= 0x10000)
		return 1;
	out[1] = p1[1] + (red[0] * (p2[1] - p1[1])) / red[1];
	if ((u32)(out[1] + 0x8000) >= 0x10000)
		return 1;
	out[2] = p1[2] + (red[0] * (p2[2] - p1[2])) / red[1];
	return (u32)(out[2] + 0x8000) >= 0x10000;
}
