/* gte.h — the console's geometry coprocessor's arithmetic that more than one part of the engine repeats: its perspective
 * divide, and a vertex through a node's matrix to the screen (RTPS). app/projection.c is the scene's projection; the
 * meshes' transform on the processor (gfx/mesh_soft.c) runs the same integers. */
#ifndef BUST_UTIL_GTE_H
#define BUST_UTIL_GTE_H

#include "bust_a_groove.h"

/* The screen's origin the transform adds, and the window its screen coordinates saturate to. */
enum {
	BUST_GTE_OFX = 256,
	BUST_GTE_OFY = 128,
	BUST_GTE_XY_MIN = -1024,
	BUST_GTE_XY_MAX = 1023,
};

/* The UNR table: unr[i] = max(0, (0x40000 / (i + 0x100) + 1) / 2 - 0x101), i = 0..0x100. */
extern u8 const bust_gte_unr[257];

/* The perspective divide (RTPS / RTPT): min(0x1ffff, H * 0x10000 / SZ3) by the hardware's Newton-Raphson on the UNR
 * table, not an exact quotient. It saturates to 0x1ffff when H >= 2 * SZ3 (SZ3 = 0 included). */
static inline s32 bust_gte_div(u32 const h, u32 sz3)
{
	sz3 &= 0xffff;
	if (h >= sz3 * 2) {
		return 0x1ffff;
	}
	int z = 0;
#if defined(__GNUC__)
	z = __builtin_clz(sz3) - 16;
#else
	while (!(sz3 & (0x8000u >> z))) {
		z++;
	}
#endif
	u32 const n = h << z;
	s32 const d = (s32)(sz3 << z);               /* 0x8000..0xffff */
	s32 const u = bust_gte_unr[((d & 0x7fff) + 0x40) >> 7] + 0x101;
	s32 const r = ((0x80 - u * d) >> 8) & 0x1ffff;
	u32 const recip = (u32)((u * r + 0x80) >> 8);
	u64 const res = ((u64)recip * n + 0x8000) >> 16;
	return res > 0x1ffff ? 0x1ffff : (s32)res;
}

/* What bust_gte_div gives at least, for a projection distance of BUST_GTE_DIV_H_MOST at most: the exact quotient
 * min(0x1ffff, h * 0x10000 / sz3), which falls as sz3 grows, less BUST_GTE_DIV_UNDER (tests/test_projection.c tries every
 * pair). A bound on the divide of every point no farther than sz3. */
enum { BUST_GTE_DIV_UNDER = 2, BUST_GTE_DIV_H_MOST = 1023 };

static inline s32 bust_gte_div_least(u32 const h, u32 const sz3)
{
	if (h >= sz3 * 2) {
		return 0x1ffff;
	}
	u32 const q = (h << 16) / sz3;
	return q > 0x1ffff ? 0x1ffff - BUST_GTE_DIV_UNDER : q > BUST_GTE_DIV_UNDER ? (s32)q - BUST_GTE_DIV_UNDER : 0;
}

/* MAC1..3 of a vertex under a matrix in the coprocessor's integers (the rotation 4096 = 1.0, the translation as it
 * is): (t + R . v) >> 12, each a 64-bit sum. */
static inline s32 bust_gte_mac_row(s32 const row[4], s32 const x, s32 const y, s32 const z)
{
	return (s32)(((s64)row[3] + (s64)row[0] * x + (s64)row[1] * y + (s64)row[2] * z) >> 12);
}

static inline void bust_gte_mac(s32 const im[3][4], s32 const x, s32 const y, s32 const z, s32 mac[3])
{
	mac[0] = bust_gte_mac_row(im[0], x, y, z);
	mac[1] = bust_gte_mac_row(im[1], x, y, z);
	mac[2] = bust_gte_mac_row(im[2], x, y, z);
}

/* True when the matrix's sums stay within 32 bits for every vertex within `reach` of the origin on each axis: the sizes
 * of a row's terms sum under 2^31, so no partial sum leaves 32 bits either, and bust_gte_mac_narrow gives bust_gte_mac's
 * numbers. */
static inline bool bust_gte_narrow(s32 const im[3][4], s32 const reach)
{
	for (int i = 0; i < 3; i++) {
		s64 most = im[i][3] < 0 ? -(s64)im[i][3] : im[i][3];
		for (int j = 0; j < 3; j++) {
			most += (im[i][j] < 0 ? -(s64)im[i][j] : im[i][j]) * reach;
		}
		if (most > 0x7fffffff) {
			return false;
		}
	}
	return true;
}

/* bust_gte_mac in 32-bit sums, for a matrix and vertices bust_gte_narrow passed: a 32-bit processor makes each 64-bit
 * term in several instructions. */
static inline void bust_gte_mac_narrow(s32 const im[3][4], s32 const x, s32 const y, s32 const z, s32 mac[3])
{
	mac[0] = (im[0][3] + im[0][0] * x + im[0][1] * y + im[0][2] * z) >> 12;
	mac[1] = (im[1][3] + im[1][0] * x + im[1][1] * y + im[1][2] * z) >> 12;
	mac[2] = (im[2][3] + im[2][0] * x + im[2][1] * y + im[2][2] * z) >> 12;
}

/* The perspective step on MAC1..3 with the projection distance h: the screen x, y (the origin added, inside the
 * window) and SZ3 (0..0xffff). A vertex at or behind the eye is left to the saturations, as on the console. */
static inline void bust_gte_screen(s32 const mac[3], s32 const h, s32 *const sx, s32 *const sy, s32 *const sz)
{
	s32 const sz3 = mac[2] < 0 ? 0 : mac[2] > 0xffff ? 0xffff : mac[2];
	s32 const div = bust_gte_div((u32)h, (u32)sz3);
	s32 const ir1 = mac[0] < -0x8000 ? -0x8000 : mac[0] > 0x7fff ? 0x7fff : mac[0];
	s32 const ir2 = mac[1] < -0x8000 ? -0x8000 : mac[1] > 0x7fff ? 0x7fff : mac[1];
	s32 const rx = (s32)((((s64)BUST_GTE_OFX << 16) + (s64)ir1 * div) >> 16);
	s32 const ry = (s32)((((s64)BUST_GTE_OFY << 16) + (s64)ir2 * div) >> 16);
	*sx = rx < BUST_GTE_XY_MIN ? BUST_GTE_XY_MIN : rx > BUST_GTE_XY_MAX ? BUST_GTE_XY_MAX : rx;
	*sy = ry < BUST_GTE_XY_MIN ? BUST_GTE_XY_MIN : ry > BUST_GTE_XY_MAX ? BUST_GTE_XY_MAX : ry;
	*sz = sz3;
}

#endif
