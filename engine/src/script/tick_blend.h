/* tick_blend.h — a value between two ticks in whole numbers.
 *
 * The retained objects draw a record between its last two moves at a + (b - a) * w, w = (ticks since the last move +
 * the part of a tick drawn) / (the ticks between the two moves), worked in doubles (script/objects.c). The part of a
 * tick is an f32 and the gap one tick or two, so w is num / 2^bits for whole num and bits; where it is, with bits <= 31,
 * and a and b are whole numbers within BUST_BLEND_MOST, every step of the doubles is exact: b - a is whole, its product
 * with w is (b - a) * num / 2^bits with a numerator under 2^52, and the sum is
 *
 *     (a * 2^bits + (b - a) * num) / 2^bits,   the numerator under 2^53.
 *
 * The integers below give that numerator, and from it what the doubles' result was turned into (an f32, its floor, its
 * remainder), with no double operation: a machine without double-precision hardware runs a routine for each one.
 * tests/test_tick_blend.c holds them to the doubles. */
#ifndef BUST_SCRIPT_TICK_BLEND_H
#define BUST_SCRIPT_TICK_BLEND_H

#include <string.h>

#include "../util/bust_a_groove.h"

enum { BUST_BLEND_MOST = 1 << 19, BUST_BLEND_BITS = 31 };

/* w = (n + sub) / gap as num / 2^bits; false where it is none the sums hold (bits past BUST_BLEND_BITS), or no weight
 * (not 0 <= w < 1, a gap that is not one tick or two). */
static inline bool bust_blend_frac(s64 const n, f32 const sub, s64 const gap, u32 *const num, int *const bits)
{
	u32 b;
	memcpy(&b, &sub, sizeof b);
	u32 const exp = (b >> 23) & 0xff;
	if ((gap != 1 && gap != 2) || n < 0 || n >= gap || (b >> 31) || exp == 0 || exp >= 150) {
		return false;   /* a part that is negative, zero, subnormal, or 2^23 and more */
	}
	u32 man = (b & 0x7fffffu) | 0x800000u;   /* sub = man / 2^s */
	int s = 150 - (int)exp;
	while (!(man & 1)) {
		man >>= 1;
		s--;
	}
	if (s < 0 || s > BUST_BLEND_BITS - 1) {
		return false;   /* a part past the weights' range, or too fine */
	}
	u64 const top = ((u64)n << s) + man;   /* (n + sub) * 2^s */
	if (top >= (u64)gap << s) {
		return false;   /* w >= 1 */
	}
	*num = (u32)top;
	*bits = s + (gap == 2);
	return true;
}

/* x as a whole number within BUST_BLEND_MOST: read from the double's bits. Minus zero is none (it is not the integer 0's
 * double). */
static inline bool bust_blend_whole(f64 const x, s32 *const out)
{
	u64 b;
	memcpy(&b, &x, sizeof b);
	if (!b) {
		*out = 0;
		return true;
	}
	int const e = (int)((b >> 52) & 0x7ff) - 1023;
	if (e < 0 || e > 19) {
		return false;   /* under 1 (minus zero too), or past the range (an infinity, a NaN) */
	}
	u64 const man = (b & 0xfffffffffffffu) | 0x10000000000000u;
	int const part = 52 - e;   /* the bits under the units */
	if (man & (((u64)1 << part) - 1)) {
		return false;
	}
	s32 const v = (s32)(man >> part);
	if (v > BUST_BLEND_MOST) {
		return false;
	}
	*out = b >> 63 ? -v : v;
	return true;
}

static inline bool bust_blend_within(s64 const v) { return v >= -BUST_BLEND_MOST && v <= BUST_BLEND_MOST; }

/* The numerator of a + (b - a) * num / 2^bits over 2^bits (a and b within BUST_BLEND_MOST). */
static inline s64 bust_blend_mix(s32 const a, s32 const b, u32 const num, int const bits)
{
	return (s64)a * ((s64)1 << bits) + (s64)(b - a) * (s64)num;
}

/* floor(n / 2^bits), n within 2^53 either way: moved up by a multiple of the divisor, so the shift is of a number that
 * is not negative. */
static inline s64 bust_blend_floor(s64 const n, int const bits)
{
	u64 const up = (u64)1 << 62;
	return (s64)(((u64)n + up) >> bits) - (s64)(up >> bits);
}

/* (f32)(n / 2^bits) as the double's conversion rounds it: the numerator's, rounded once, over a power of two. */
static inline f32 bust_blend_f32(s64 const n, int const bits)
{
	f32 const whole = (f32)n;
	f32 const unit = (f32)((u32)1 << bits);
	return whole / unit;
}

/* floor of fmod(n / 2^bits, turn) brought into 0 .. turn (turn > 0, a turn's units): an angle as drawn. A turn that is a
 * power of two (they are) is a mask of the numerator's bits. */
static inline s64 bust_blend_turn(s64 const n, int const bits, s64 const turn)
{
	u64 const whole = (u64)turn << bits;
	if (!(whole & (whole - 1))) {
		return (s64)(((u64)n & (whole - 1)) >> bits);
	}
	s64 r = n % (s64)whole;
	if (r < 0) {
		r += (s64)whole;
	}
	return (s64)((u64)r >> bits);
}

#endif
