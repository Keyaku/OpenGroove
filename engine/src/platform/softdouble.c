/* softdouble.c — the compiler's double arithmetic for a processor whose floating-point unit is single precision alone
 * (a MIPS with -msingle-float: the PSP's): the routines the compiler calls for every operation on a double, in place of
 * its library's own, which work through a general unpacked form (libgcc's fp-bit) and cost hundreds of instructions an
 * operation, thousands a division or a 64-bit conversion (.claude/docs/engine/PSP.md "The doubles").
 *
 * IEEE 754 binary64 with the default rounding (to nearest, ties to even), the denormals included, no flags: what the
 * hardware of the other machines gives, to the bit (tests/test_softdouble.c compares each routine with the host's own
 * arithmetic). A NaN out is quiet; an operation without a result gives the positive one. A conversion to an integer
 * truncates; out of range it gives the nearest integer of the type, and 0 for a NaN.
 *
 * Built where the platform's build defines BUST_SOFT_DOUBLE (the routines under the compiler's names, linked before
 * its library: never optimised at the link, which would lose the names), and by the test, under names of its own
 * (BUST_SOFT_DOUBLE_TEST). The code keeps to 32-bit halves where a 64-bit shift would be a call of its own. */
#if defined(BUST_SOFT_DOUBLE) || defined(BUST_SOFT_DOUBLE_TEST)

#include "../util/bust_a_groove.h"

#ifdef BUST_SOFT_DOUBLE_TEST
#define SD(name, lib) bust_sd_##name
#else
#define SD(name, lib) lib
#endif

#define SIGN  0x8000000000000000ull
#define INF   0x7ff0000000000000ull
#define QUIET 0x0008000000000000ull
#define HID   0x0010000000000000ull   /* a normal number's implicit bit */
#define FRAC  0x000fffffffffffffull

enum { BIAS = 0x3ff, EXP_MAX = 0x7ff };

typedef union { f64 f; u64 u; } df;
typedef union { f32 f; u32 u; } sf;

static inline u64 bits(f64 const f) { df const v = { .f = f }; return v.u; }
static inline f64 dbl(u64 const u) { df const v = { .u = u }; return v.f; }

/* the zeros above a 64-bit word's highest set bit (never 0) */
static inline int clz64(u64 const v)
{
	u32 const hi = (u32)(v >> 32);
	return hi ? __builtin_clz(hi) : 32 + __builtin_clz((u32)v);
}

/* v << n and v >> n for n in 0 .. 63, on halves: a 32-bit processor's compiler calls its library for these */
static inline u64 shl64(u64 const v, unsigned const n)
{
	u32 const hi = (u32)(v >> 32), lo = (u32)v;
	if (n >= 32) {
		return (u64)(lo << (n - 32)) << 32;
	}
	if (!n) {
		return v;
	}
	return (u64)(hi << n | lo >> (32 - n)) << 32 | (u32)(lo << n);
}

static inline u64 shr64(u64 const v, unsigned const n)
{
	u32 const hi = (u32)(v >> 32), lo = (u32)v;
	if (n >= 32) {
		return hi >> (n - 32);
	}
	if (!n) {
		return v;
	}
	return (u64)(hi >> n) << 32 | (u32)(lo >> n | hi << (32 - n));
}

/* v >> n (n in 1 .. 63) with the bits shifted out kept as one: the low bit is set if any of them was */
static inline u64 shr_sticky(u64 const v, unsigned const n)
{
	return shr64(v, n) | (shl64(v, 64 - n) != 0);
}

/* A denormal's significand (never 0) shifted up to the implicit bit's place; returns its exponent as a normal's. */
static inline int normal(u64 *const m)
{
	int const sh = clz64(*m) - 11;
	*m = shl64(*m, (unsigned)sh);
	return 1 - sh;
}

/* The double of sign `sign`, exponent field `e` (any integer) and significand `m`: its implicit bit at bit 55, two
 * more bits under the last place and one for all the rest (bit 0: set if anything lies under it). Rounded to nearest,
 * ties to even; past the largest it is an infinity, under the smallest normal a denormal or a zero. */
static u64 pack(u64 const sign, int e, u64 m)
{
	if (e >= EXP_MAX) {
		return INF | sign;
	}
	if (e <= 0) {
		unsigned const sh = (unsigned)(1 - e);
		m = sh < 64 ? shr_sticky(m, sh) : 1;
		e = 0;
	}
	u64 r = ((m >> 3) & FRAC) | (u64)(u32)e << 52 | sign;
	unsigned const under = (unsigned)m & 7;
	if (under > 4 || (under == 4 && (r & 1))) {
		r++;   /* a carry out of the significand goes into the exponent, as it should */
	}
	return r;
}

static u64 add(u64 a, u64 b)
{
	u64 aa = a & ~SIGN, ba = b & ~SIGN;
	if (aa - 1 >= INF - 1 || ba - 1 >= INF - 1) {   /* a zero, an infinity or a NaN */
		if (aa > INF) {
			return a | QUIET;
		}
		if (ba > INF) {
			return b | QUIET;
		}
		if (aa == INF) {
			return (a ^ b) == SIGN ? INF | QUIET : a;   /* an infinity less itself */
		}
		if (ba == INF) {
			return b;
		}
		if (!aa) {
			return ba ? b : a & b;   /* two zeros: negative only if both are */
		}
		return a;
	}
	if (ba > aa) {   /* a is the larger */
		u64 const t = a, ta = aa;
		a = b; b = t; aa = ba; ba = ta;
	}
	int ea = (int)(aa >> 52), eb = (int)(ba >> 52);
	u64 ma = aa & FRAC, mb = ba & FRAC;
	if (ea) {
		ma |= HID;
	} else {
		ea = normal(&ma);
	}
	if (eb) {
		mb |= HID;
	} else {
		eb = normal(&mb);
	}
	ma <<= 3; mb <<= 3;   /* three bits under the last place: two and the rest's */
	unsigned const apart = (unsigned)(ea - eb);
	if (apart) {
		mb = apart < 64 ? shr_sticky(mb, apart) : 1;
	}
	u64 const sign = a & SIGN;
	if ((a ^ b) & SIGN) {
		ma -= mb;
		if (!ma) {
			return 0;
		}
		if (ma < HID << 3) {   /* the high bits cancelled */
			int const sh = clz64(ma) - 8;
			ma = shl64(ma, (unsigned)sh);
			ea -= sh;
		}
	} else {
		ma += mb;
		if (ma & HID << 4) {
			ma = ma >> 1 | (ma & 1);
			ea++;
		}
	}
	return pack(sign, ea, ma);
}

static u64 mul(u64 const a, u64 const b)
{
	int ea = (int)(a >> 52) & EXP_MAX, eb = (int)(b >> 52) & EXP_MAX;
	u64 const sign = (a ^ b) & SIGN;
	u64 ma = a & FRAC, mb = b & FRAC;
	if ((unsigned)(ea - 1) >= EXP_MAX - 1 || (unsigned)(eb - 1) >= EXP_MAX - 1) {
		u64 const aa = a & ~SIGN, ba = b & ~SIGN;
		if (aa > INF) {
			return a | QUIET;
		}
		if (ba > INF) {
			return b | QUIET;
		}
		if (aa == INF) {
			return ba ? INF | sign : INF | QUIET;   /* an infinity times zero */
		}
		if (ba == INF) {
			return aa ? INF | sign : INF | QUIET;
		}
		if (!aa || !ba) {
			return sign;
		}
		if (!ea) {
			ea = normal(&ma);
		}
		if (!eb) {
			eb = normal(&mb);
		}
	}
	/* 53 bits by 53 bits, the second 11 places up: the product's high word then holds the significand at bit 52 or 51 */
	ma |= HID;
	mb = (mb | HID) << 11;
	u32 const a1 = (u32)(ma >> 32), a0 = (u32)ma, b1 = (u32)(mb >> 32), b0 = (u32)mb;
	u64 const p00 = (u64)a0 * b0, p01 = (u64)a0 * b1, p10 = (u64)a1 * b0, p11 = (u64)a1 * b1;
	u64 const mid = (p00 >> 32) + (u32)p01 + (u32)p10;
	u64 lo = (u64)(u32)p00 | mid << 32;
	u64 hi = p11 + (p01 >> 32) + (p10 >> 32) + (mid >> 32);
	int e = ea + eb - BIAS;
	if (hi & HID) {
		e++;
	} else {
		hi = hi << 1 | lo >> 63;
		lo <<= 1;
	}
	return pack(sign, e, hi << 3 | lo >> 61 | ((lo << 3) != 0));
}

/* 2^63 / d rounded down to within two parts in 10^9, never above it (and never over 32 bits), for d in 2^31 .. 2^32 - 1:
 * one division of 16 bits, then a step of Newton's (x' = x (2 - d x)), which never passes the root. */
static inline u32 reciprocal(u32 const d)
{
	u32 const x = (0xffffffffu / (d >> 16)) << 15;
	u32 const two_less = (u32)(0u - (u32)(((u64)x * d) >> 32));   /* 2 - d x, 31 bits under the point */
	u64 const y = ((u64)x * two_less) >> 31;
	return y > 0xffffffffu ? 0xffffffffu : (u32)y;
}

static u64 divide(u64 const a, u64 const b)
{
	int ea = (int)(a >> 52) & EXP_MAX, eb = (int)(b >> 52) & EXP_MAX;
	u64 const sign = (a ^ b) & SIGN;
	u64 ma = a & FRAC, mb = b & FRAC;
	if ((unsigned)(ea - 1) >= EXP_MAX - 1 || (unsigned)(eb - 1) >= EXP_MAX - 1) {
		u64 const aa = a & ~SIGN, ba = b & ~SIGN;
		if (aa > INF) {
			return a | QUIET;
		}
		if (ba > INF) {
			return b | QUIET;
		}
		if (aa == INF) {
			return ba == INF ? INF | QUIET : INF | sign;
		}
		if (ba == INF) {
			return sign;
		}
		if (!ba) {
			return aa ? INF | sign : INF | QUIET;   /* zero by zero has no result */
		}
		if (!aa) {
			return sign;
		}
		if (!ea) {
			ea = normal(&ma);
		}
		if (!eb) {
			eb = normal(&mb);
		}
	}
	ma |= HID; mb |= HID;
	/* q = ma * 2^54 / mb rounded down, in two steps of the divisor's reciprocal: 30 bits of it (three less than the
	 * estimate, which may be two over: the remainder stays positive), then the rest from that remainder; the last
	 * remainder, exact, corrects what the estimate left (within four). */
	u32 const x = reciprocal((u32)(mb >> 21));
	u32 const q1 = (u32)(((u64)(u32)(ma >> 21) * x) >> 33) - 3;
	u32 const b1 = (u32)(mb >> 32), b0 = (u32)mb;
	u64 const r1 = (ma << 30) - ((u64)q1 * b0 + ((u64)(q1 * b1) << 32));   /* under 2^57: 64 bits of it are all of it */
	u32 const q2 = (u32)(((u64)(u32)(r1 >> 25) * x) >> 35);
	u64 q = ((u64)q1 << 24) + q2;
	s64 r = (s64)((r1 << 24) - ((u64)q2 * b0 + ((u64)(q2 * b1) << 32)));
	while (r < 0) {
		q--; r += (s64)mb;
	}
	while (r >= (s64)mb) {
		q++; r -= (s64)mb;
	}
	/* q is in 2^53 .. 2^55: 53 bits and one or two under them, and the remainder says whether anything follows */
	int e = ea - eb + BIAS;
	if (q & (1ull << 54)) {
		q <<= 1;
	} else {
		q <<= 2;
		e--;
	}
	return pack(sign, e, q | (r != 0));
}

/* -1, 0 or 1 as a is under, equal to or over b; 2 when one is a NaN */
static int compare(u64 const a, u64 const b)
{
	u64 const aa = a & ~SIGN, ba = b & ~SIGN;
	if (aa > INF || ba > INF) {
		return 2;
	}
	if (!(aa | ba)) {
		return 0;   /* the two zeros are equal */
	}
	s64 const sa = (s64)a, sb = (s64)b;
	if ((sa & sb) >= 0) {   /* not both negative: the words order as the numbers */
		return sa < sb ? -1 : sa != sb;
	}
	return sa > sb ? -1 : sa != sb;
}

f64 SD(add, __adddf3)(f64 const a, f64 const b) { return dbl(add(bits(a), bits(b))); }
f64 SD(sub, __subdf3)(f64 const a, f64 const b) { return dbl(add(bits(a), bits(b) ^ SIGN)); }
f64 SD(mul, __muldf3)(f64 const a, f64 const b) { return dbl(mul(bits(a), bits(b))); }
f64 SD(div, __divdf3)(f64 const a, f64 const b) { return dbl(divide(bits(a), bits(b))); }

/* The compiler tests each result against 0 with its own operator (a < b is __ltdf2(a, b) < 0): with a NaN the result
 * is on the side that makes the test false. */
int SD(eq, __eqdf2)(f64 const a, f64 const b) { return compare(bits(a), bits(b)) != 0; }
int SD(ne, __nedf2)(f64 const a, f64 const b) { return compare(bits(a), bits(b)) != 0; }
int SD(lt, __ltdf2)(f64 const a, f64 const b) { int const c = compare(bits(a), bits(b)); return c == 2 ? 1 : c; }
int SD(le, __ledf2)(f64 const a, f64 const b) { int const c = compare(bits(a), bits(b)); return c == 2 ? 1 : c; }
int SD(gt, __gtdf2)(f64 const a, f64 const b) { int const c = compare(bits(a), bits(b)); return c == 2 ? -1 : c; }
int SD(ge, __gedf2)(f64 const a, f64 const b) { int const c = compare(bits(a), bits(b)); return c == 2 ? -1 : c; }
int SD(unord, __unorddf2)(f64 const a, f64 const b) { return compare(bits(a), bits(b)) == 2; }

/* ---- from the integers ---- */

static inline u64 from_u32(u32 const v, u64 const sign)
{
	if (!v) {
		return 0;
	}
	int const sh = __builtin_clz(v);
	u32 const top = v << sh;   /* the highest bit at bit 31: the implicit one */
	return sign | (u64)(u32)(BIAS + 31 - sh) << 52 | (u64)(top & 0x7fffffffu) << 21;
}

static inline u64 from_u64(u64 const v, u64 const sign)
{
	if (!(v >> 32)) {
		return from_u32((u32)v, sign);
	}
	int const sh = __builtin_clz((u32)(v >> 32));
	u64 const top = shl64(v, (unsigned)sh);   /* 53 bits and 11 under them */
	u64 r = sign | (u64)(u32)(BIAS + 63 - sh) << 52 | ((top >> 11) & FRAC);
	unsigned const under = (unsigned)top & 0x7ff;
	if (under > 0x400 || (under == 0x400 && (r & 1))) {
		r++;
	}
	return r;
}

/* a 64-bit integer as a single, rounded once (through a double it would be rounded twice) */
static inline u32 single_from_u64(u64 const v, u32 const sign)
{
	if (!v) {
		return 0;
	}
	int const sh = clz64(v);
	u64 const top = shl64(v, (unsigned)sh);   /* 24 bits and 40 under them */
	u32 r = sign | (u32)(127 + 63 - sh) << 23 | ((u32)(top >> 40) & 0x7fffffu);
	u64 const under = top & 0xffffffffffull, half = 0x8000000000ull;
	if (under > half || (under == half && (r & 1))) {
		r++;
	}
	return r;
}

static inline f32 sgl(u32 const u) { sf const v = { .u = u }; return v.f; }

f64 SD(from_s32, __floatsidf)(s32 const v) { return dbl(from_u32(v < 0 ? 0u - (u32)v : (u32)v, v < 0 ? SIGN : 0)); }
f64 SD(from_u32, __floatunsidf)(u32 const v) { return dbl(from_u32(v, 0)); }
f64 SD(from_s64, __floatdidf)(s64 const v) { return dbl(from_u64(v < 0 ? 0ull - (u64)v : (u64)v, v < 0 ? SIGN : 0)); }
f64 SD(from_u64, __floatundidf)(u64 const v) { return dbl(from_u64(v, 0)); }
f32 SD(single_from_s64, __floatdisf)(s64 const v) { return sgl(single_from_u64(v < 0 ? 0ull - (u64)v : (u64)v, v < 0 ? 0x80000000u : 0)); }
f32 SD(single_from_u64, __floatundisf)(u64 const v) { return sgl(single_from_u64(v, 0)); }

/* ---- to the integers ---- */

s32 SD(to_s32, __fixdfsi)(f64 const f)
{
	u64 const a = bits(f);
	int const k = ((int)(a >> 52) & EXP_MAX) - BIAS;   /* the highest bit's place */
	if (k < 0) {
		return 0;
	}
	if (k >= 31) {
		return (a & ~SIGN) > INF ? 0 : a & SIGN ? (s32)-0x7fffffff - 1 : 0x7fffffff;
	}
	u32 const m = ((u32)((a & FRAC) >> 21) | 0x80000000u) >> (31 - k);
	return a & SIGN ? -(s32)m : (s32)m;
}

u32 SD(to_u32, __fixunsdfsi)(f64 const f)
{
	u64 const a = bits(f);
	if (a & SIGN) {
		return (u32)SD(to_s32, __fixdfsi)(f);   /* as the compiler's library: the signed conversion's bits */
	}
	int const k = (int)(a >> 52) - BIAS;
	if (k < 0) {
		return 0;
	}
	if (k >= 32) {
		return a > INF ? 0 : 0xffffffffu;
	}
	return ((u32)((a & FRAC) >> 21) | 0x80000000u) >> (31 - k);
}

static inline u64 magnitude(u64 const a, int const k)   /* k in 0 .. 63 */
{
	u64 const m = (a & FRAC) | HID;
	return k >= 52 ? shl64(m, (unsigned)(k - 52)) : shr64(m, (unsigned)(52 - k));
}

s64 SD(to_s64, __fixdfdi)(f64 const f)
{
	u64 const a = bits(f);
	int const k = ((int)(a >> 52) & EXP_MAX) - BIAS;
	if (k < 0) {
		return 0;
	}
	if (k >= 63) {
		return (a & ~SIGN) > INF ? 0 : a & SIGN ? (s64)-0x7fffffffffffffffll - 1 : 0x7fffffffffffffffll;
	}
	u64 const m = magnitude(a, k);
	return a & SIGN ? -(s64)m : (s64)m;
}

u64 SD(to_u64, __fixunsdfdi)(f64 const f)
{
	u64 const a = bits(f);
	if (a & SIGN) {
		return (u64)SD(to_s64, __fixdfdi)(f);
	}
	int const k = (int)(a >> 52) - BIAS;
	if (k < 0) {
		return 0;
	}
	if (k >= 64) {
		return a > INF ? 0 : 0xffffffffffffffffull;
	}
	return magnitude(a, k);
}

/* ---- the singles ---- */

f64 SD(from_single, __extendsfdf2)(f32 const f)
{
	sf const v = { .f = f };
	u64 const sign = (u64)(v.u >> 31) << 63;
	int e = (int)(v.u >> 23) & 0xff;
	u32 m = v.u & 0x7fffffu;
	if (e == 0xff) {
		return dbl(sign | INF | (m ? QUIET | (u64)m << 29 : 0));
	}
	if (!e) {
		if (!m) {
			return dbl(sign);
		}
		int const sh = __builtin_clz(m) - 8;   /* a denormal single is a normal double */
		m = (m << sh) & 0x7fffffu;
		e = 1 - sh;
	}
	return dbl(sign | (u64)(u32)(e - 127 + BIAS) << 52 | (u64)m << 29);
}

f32 SD(to_single, __truncdfsf2)(f64 const f)
{
	u64 const a = bits(f);
	u32 const sign = (u32)(a >> 63) << 31;
	int e = (int)(a >> 52) & EXP_MAX;
	if (e == EXP_MAX) {
		return sgl(sign | 0x7f800000u | (a & FRAC ? 0x400000u | (u32)((a & FRAC) >> 29) : 0));
	}
	if (!e) {
		return sgl(sign);   /* a zero, or a denormal double: far under the smallest single */
	}
	/* 24 bits, two under them and one for the rest */
	u32 m = (u32)(((a & FRAC) | HID) >> 26) | ((a & 0x3ffffffu) != 0);
	e += 127 - BIAS;
	if (e >= 0xff) {
		return sgl(sign | 0x7f800000u);
	}
	if (e <= 0) {
		unsigned const sh = (unsigned)(1 - e);
		m = sh < 32 ? m >> sh | ((m << (32 - sh)) != 0) : 1;
		e = 0;
	}
	u32 r = sign | (u32)e << 23 | ((m >> 3) & 0x7fffffu);
	unsigned const under = m & 7;
	if (under > 4 || (under == 4 && (r & 1))) {
		r++;
	}
	return sgl(r);
}

#else
typedef int bust_softdouble_unused;   /* a translation unit is never empty */
#endif
