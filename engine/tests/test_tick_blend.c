/* test_tick_blend.c — a value between two ticks in whole numbers (script/tick_blend.h) against the doubles it stands
 * for (script/objects.c's blends), bit for bit: the weight as a fraction, the blend's numerator, and what is made of the
 * result (an f32, its floor, its truncation, an angle within its turn, a ray's second end); a double read as a whole
 * number. No game data. */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../src/script/tick_blend.h"

/* each step of the doubles rounded on its own, as objects.c's are */
#if defined(__clang__)
#pragma STDC FP_CONTRACT OFF
#elif defined(__GNUC__)
#pragma GCC optimize("fp-contract=off")
#endif

static int failures;
#define CHECK(c, ...) do { if (!(c)) { if (failures < 20) { printf("FAIL: " __VA_ARGS__); printf("\n"); } failures++; } } while (0)

static u32 seed = 0x2545f491u;
static u32 rnd(void)
{
	seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
	return seed;
}

static s32 rnd_within(s32 const most) { return (s32)(rnd() % (2 * (u32)most + 1)) - most; }

/* a part of a tick: any f32 in 0 .. 1, a short fraction, or a small one */
static f32 rnd_sub(void)
{
	u32 const kind = rnd() % 4;
	if (kind == 0) {
		return (f32)(rnd() % 1024) / 1024.0f;
	}
	if (kind == 1) {
		return (f32)(rnd() >> 8) / 16777216.0f;
	}
	if (kind == 2) {
		return (f32)(rnd() % 60 + 1) / 60.0f;
	}
	return ldexpf((f32)(rnd() >> 8) / 16777216.0f, -(int)(rnd() % 12));
}

static bool same_bits(f32 const a, f32 const b) { return memcmp(&a, &b, sizeof a) == 0; }

/* blend_w's weight (objects.c) */
static bool weight(s64 const n, f32 const sub, s64 const gap, f64 *const w)
{
	if (!(sub > 0.0f)) {
		return false;
	}
	f64 const v = gap < 1 || gap > 2 ? -1.0 : ((f64)n + (f64)sub) / (f64)gap;
	*w = v;
	return !(v >= 1.0 || v < 0.0);
}

static void test_weights(void)
{
	int fractions = 0, weights = 0, coarse = 0, coarse_fractions = 0;
	for (int i = 0; i < 400000; i++) {
		s64 const n = (s64)(rnd() % 4) - 1, gap = (s64)(rnd() % 4);
		f32 const sub = rnd_sub();
		f64 w = 0;
		bool const ok = weight(n, sub, gap, &w);
		u32 num = 0;
		int bits = 0;
		bool const frac = bust_blend_frac(n, sub, gap, &num, &bits);
		weights += ok;
		fractions += frac;
		CHECK(!frac || ok, "a fraction of no weight: n %d sub %a gap %d", (int)n, (double)sub, (int)gap);
		if (!frac) {
			coarse += ok && n >= 0 && sub >= 1.0f / 64.0f;   /* a tick before the move is left to the doubles */
			continue;
		}
		coarse_fractions += sub >= 1.0f / 64.0f;
		CHECK(bits >= 1 && bits <= BUST_BLEND_BITS, "bits %d", bits);
		CHECK(ldexp((f64)num, -bits) == w, "the fraction %u / 2^%d is not the weight %a (n %d sub %a gap %d)", (unsigned)num, bits, w, (int)n,
			(double)sub, (int)gap);
	}
	CHECK(weights > 50000 && fractions > 40000, "few weights tried: %d, %d fractions", weights, fractions);
	CHECK(coarse == 0, "%d weights of a part of 1/64 and more are no fraction", coarse);
	CHECK(coarse_fractions > 30000, "few such fractions: %d", coarse_fractions);
	u32 num;
	int bits;
	CHECK(!bust_blend_frac(0, 0.0f, 1, &num, &bits), "a part of nothing is a weight");
	CHECK(!bust_blend_frac(0, -0.5f, 1, &num, &bits), "a negative part is a weight");
	CHECK(!bust_blend_frac(0, 1.0f, 1, &num, &bits), "a whole tick over a gap of one is a weight");
	CHECK(!bust_blend_frac(1, 0.5f, 1, &num, &bits), "a tick and a half over a gap of one is a weight");
	CHECK(bust_blend_frac(0, 1.5f, 2, &num, &bits) && num == 3 && bits == 2, "1.5 over 2 is 3/4 (got %u / 2^%d)", (unsigned)num, bits);
	CHECK(bust_blend_frac(1, 0.25f, 2, &num, &bits) && num == 5 && bits == 3, "1.25 over 2 is 5/8 (got %u / 2^%d)", (unsigned)num, bits);
	CHECK(!bust_blend_frac(0, 1e-12f, 1, &num, &bits), "a part too fine is a fraction");
	CHECK(!bust_blend_frac(0, NAN, 1, &num, &bits) && !bust_blend_frac(0, INFINITY, 1, &num, &bits), "a NaN or an infinity is a weight");
}

static void test_blends(void)
{
	static s64 const turns[] = { 0x1000, 0x10000, 360, 1000, 3 };
	int done = 0;
	while (done < 300000) {
		s64 const gap = 1 + (s64)(rnd() % 2), n = (s64)(rnd() % (u32)gap);
		f32 const sub = rnd_sub();
		f64 w = 0;
		u32 num = 0;
		int bits = 0;
		if (!weight(n, sub, gap, &w) || !bust_blend_frac(n, sub, gap, &num, &bits)) {
			continue;
		}
		done++;
		u32 const kind = rnd() % 4;
		s32 const most = kind == 0 ? BUST_BLEND_MOST : kind == 1 ? 4096 : kind == 2 ? 300 : 3;
		s32 a = rnd_within(most), b = rnd_within(most);
		if (rnd() % 16 == 0) {
			a = rnd() % 2 ? BUST_BLEND_MOST : -BUST_BLEND_MOST;
			b = rnd() % 2 ? BUST_BLEND_MOST : -BUST_BLEND_MOST;
		}
		/* the place between two ticks (pos_drawn) */
		f64 const d = (f64)a + ((f64)b - (f64)a) * w;
		s64 const mixed = bust_blend_mix(a, b, num, bits);
		CHECK(ldexp((f64)mixed, -bits) == d, "%d to %d at %u / 2^%d: %a, the numerator gives %a", (int)a, (int)b, (unsigned)num, bits, d,
			ldexp((f64)mixed, -bits));
		CHECK(same_bits((f32)d, bust_blend_f32(mixed, bits)), "%d to %d at %u / 2^%d: the f32 %a, got %a", (int)a, (int)b, (unsigned)num, bits,
			(double)(f32)d, (double)bust_blend_f32(mixed, bits));
		/* an extent (drawn_extent) */
		CHECK((s64)floor(d) == bust_blend_floor(mixed, bits), "%d to %d: the floor %d, got %d", (int)a, (int)b, (int)floor(d),
			(int)bust_blend_floor(mixed, bits));
		/* a set in whole units (set_drawn): towards zero; minus zero is left to the doubles */
		s64 const cut = mixed < 0 ? -bust_blend_floor(-mixed, bits) : bust_blend_floor(mixed, bits);
		CHECK((s64)trunc(d) == cut, "%d to %d: truncated %d, got %d", (int)a, (int)b, (int)trunc(d), (int)cut);
		CHECK(!(trunc(d) == 0 && signbit(trunc(d))) || (cut == 0 && mixed < 0), "%d to %d: a minus zero not told", (int)a, (int)b);
		/* a ray's second end (draw_lines): the first as drawn plus a whole offset */
		s32 const off = rnd_within(2 * most);
		f64 const end = d + (f64)off;
		s64 const end_n = mixed + (s64)off * ((s64)1 << bits);
		CHECK(same_bits((f32)end, bust_blend_f32(end_n, bits)), "%d to %d and %d: the end's f32 %a, got %a", (int)a, (int)b, (int)off,
			(double)(f32)end, (double)bust_blend_f32(end_n, bits));
		/* an angle the short way round (drawn_turn, drawn_angle) */
		s64 const turn = turns[rnd() % (sizeof turns / sizeof turns[0])];
		s64 step = ((s64)b - (s64)a) % turn;
		if (step < 0) {
			step += turn;
		}
		if ((f64)step > (f64)turn / 2) {
			step -= turn;
		}
		s64 step_whole = ((s64)b - (s64)a) % turn;
		if (step_whole < 0) {
			step_whole += turn;
		}
		if (2 * step_whole > turn) {
			step_whole -= turn;
		}
		CHECK(step == step_whole, "the short way of %d in %d: %d, got %d", (int)(b - a), (int)turn, (int)step, (int)step_whole);
		f64 v = fmod((f64)a + (f64)step * w, (f64)turn);
		if (v < 0) {
			v += (f64)turn;
		}
		s64 const angle = bust_blend_turn(bust_blend_mix(a, (s32)(a + step), num, bits), bits, turn);
		CHECK((s64)floor(v) == angle && (s64)trunc(v) == angle, "the angle from %d by %d in %d: %d, got %d", (int)a, (int)step, (int)turn,
			(int)floor(v), (int)angle);
	}
}

static void test_whole(void)
{
	static f64 const none[] = { 0.5, -0.5, 1.5, 524288.5, 524289.0, -524289.0, 1e9, -1e9, 1e300, 4.9e-324, 0.99999999999 };
	s32 v = 7;
	CHECK(bust_blend_whole(0.0, &v) && v == 0, "0 is whole");
	CHECK(!bust_blend_whole(-0.0, &v), "minus zero is the integer 0's double");
	CHECK(!bust_blend_whole((f64)NAN, &v) && !bust_blend_whole((f64)INFINITY, &v) && !bust_blend_whole(-(f64)INFINITY, &v), "a NaN or an infinity is whole");
	for (size_t i = 0; i < sizeof none / sizeof none[0]; i++) {
		CHECK(!bust_blend_whole(none[i], &v), "%a is taken for a whole number within the range", none[i]);
	}
	for (s32 i = -BUST_BLEND_MOST; i <= BUST_BLEND_MOST; i += i > -70000 && i < 70000 ? 1 : 97) {
		CHECK(bust_blend_whole((f64)i, &v) && v == i, "%d is not read back (got %d)", (int)i, (int)v);
		if (i) {
			CHECK(!bust_blend_whole((f64)i + 0.25, &v) && !bust_blend_whole(nextafter((f64)i, 0.0), &v), "a number beside %d is whole", (int)i);
		}
	}
	CHECK(bust_blend_whole((f64)BUST_BLEND_MOST, &v) && bust_blend_whole(-(f64)BUST_BLEND_MOST, &v), "the range's ends are whole");
	CHECK(bust_blend_within(BUST_BLEND_MOST) && bust_blend_within(-BUST_BLEND_MOST) && !bust_blend_within(BUST_BLEND_MOST + 1)
		&& !bust_blend_within(-BUST_BLEND_MOST - 1), "the range");
}

int main(void)
{
	test_weights();
	test_blends();
	test_whole();
	if (failures > 20) {
		printf("... %d failures in all\n", failures);
	}
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
