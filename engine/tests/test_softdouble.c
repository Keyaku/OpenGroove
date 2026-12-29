/* test_softdouble.c — the double arithmetic of a processor without doubles (src/platform/softdouble.c) against this
 * machine's own: every routine gives the hardware's bits, on the special values, on random bit patterns and on the
 * operands that round hard (exponents near each other, significands of few bits, results at the denormals' edge). */
#include <stdio.h>
#include <string.h>

#define BUST_SOFT_DOUBLE_TEST
#include "../src/platform/softdouble.c"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { if (failures < 40) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); } failures++; } \
} while (0)

static u64 g_seed = 0x9e3779b97f4a7c15ull;
static u64 rnd(void)
{
	g_seed ^= g_seed << 13; g_seed ^= g_seed >> 7; g_seed ^= g_seed << 17;
	return g_seed;
}

static bool is_nan(u64 const u) { return (u & ~SIGN) > INF; }
/* the same double: the same bits, or a NaN for a NaN (its sign and payload are the machine's own) */
static bool same(u64 const got, u64 const want) { return got == want || (is_nan(got) && is_nan(want)); }

static u64 const SPECIAL[] = {
	0, SIGN, 1, SIGN | 1, 2, FRAC, FRAC - 1, HID, HID + 1, HID | FRAC, 0x0020000000000000ull, SIGN | HID,
	0x3ff0000000000000ull, 0xbff0000000000000ull, 0x3ff0000000000001ull, 0x3fefffffffffffffull, 0x4000000000000000ull,
	0x3fe0000000000000ull, 0x4008000000000000ull, 0x3fd5555555555555ull, 0x4024000000000000ull, 0x40b0000000000000ull,
	0x41dfffffffc00000ull, 0x41e0000000000000ull, 0x41efffffffe00000ull, 0x41f0000000000000ull, 0x43dfffffffffffffull,
	0x43e0000000000000ull, 0x43efffffffffffffull, 0x43f0000000000000ull, 0xc1e0000000000000ull, 0xc3e0000000000000ull,
	0x4340000000000000ull, 0x433fffffffffffffull, 0x4350000000000000ull, 0x36a0000000000000ull, 0x3690000000000000ull,
	0x47efffffe0000000ull, 0x47efffffefffffffull, 0x47effffff0000000ull, 0x47f0000000000000ull, 0x3810000000000000ull,
	0x380fffffffffffffull, 0x7fe0000000000000ull, 0x7fefffffffffffffull, 0xffefffffffffffffull, INF, SIGN | INF,
	INF | QUIET, SIGN | INF | QUIET | 5, INF | 1,
};
enum { SPECIALS = sizeof SPECIAL / sizeof SPECIAL[0] };

/* A double of the kind `kind` picks: any bits; a significand of few bits (the ties); a whole number. */
static u64 operand(unsigned const kind)
{
	u64 const r = rnd();
	if (kind == 1) {
		unsigned const keep = (unsigned)(rnd() % 53);
		return r & ~((1ull << keep) - 1);
	}
	if (kind == 2) {
		df const v = { .f = (f64)(s64)(r >> (rnd() % 64)) * ((rnd() & 1) ? 1.0 : -1.0) };
		return v.u;
	}
	if (kind == 3) {
		return SPECIAL[r % SPECIALS];
	}
	return r;
}

/* b with its exponent set near a's (within `span`) or near what puts a result of a and b at the denormals' edge */
static u64 near(u64 const a, u64 const b, unsigned const mode, int const span)
{
	int const ea = (int)(a >> 52) & EXP_MAX;
	int e = ea + (int)(rnd() % (unsigned)(2 * span + 1)) - span;
	if (mode == 1) {
		e = BIAS - ea + (int)(rnd() % 120) - 60;   /* a product near the smallest */
	} else if (mode == 2) {
		e = ea + BIAS - (int)(rnd() % 120) + 60;   /* a quotient near the smallest */
	} else if (mode == 3) {
		e = 2 * BIAS + BIAS - ea + (int)(rnd() % 8) - 4;   /* a product near the largest */
	}
	e = e < 0 ? 0 : e > EXP_MAX - 1 ? EXP_MAX - 1 : e;
	return (b & ~INF) | (u64)(u32)e << 52;
}

static void check_pair(u64 const a, u64 const b)
{
	df const x = { .u = a }, y = { .u = b };
	volatile f64 const vx = x.f, vy = y.f;
	df const sum = { .f = vx + vy }, dif = { .f = vx - vy }, pro = { .f = vx * vy }, quo = { .f = vx / vy };
	df const s = { .f = bust_sd_add(x.f, y.f) }, d = { .f = bust_sd_sub(x.f, y.f) }, p = { .f = bust_sd_mul(x.f, y.f) }, q = { .f = bust_sd_div(x.f, y.f) };
	CHECK(same(s.u, sum.u), "%016llx + %016llx = %016llx, not %016llx", (unsigned long long)a, (unsigned long long)b, (unsigned long long)sum.u, (unsigned long long)s.u);
	CHECK(same(d.u, dif.u), "%016llx - %016llx = %016llx, not %016llx", (unsigned long long)a, (unsigned long long)b, (unsigned long long)dif.u, (unsigned long long)d.u);
	CHECK(same(p.u, pro.u), "%016llx * %016llx = %016llx, not %016llx", (unsigned long long)a, (unsigned long long)b, (unsigned long long)pro.u, (unsigned long long)p.u);
	CHECK(same(q.u, quo.u), "%016llx / %016llx = %016llx, not %016llx", (unsigned long long)a, (unsigned long long)b, (unsigned long long)quo.u, (unsigned long long)q.u);
	bool const nan = is_nan(a) || is_nan(b);
	CHECK((bust_sd_lt(x.f, y.f) < 0) == (vx < vy) && (bust_sd_le(x.f, y.f) <= 0) == (vx <= vy) && (bust_sd_gt(x.f, y.f) > 0) == (vx > vy)
		&& (bust_sd_ge(x.f, y.f) >= 0) == (vx >= vy) && (bust_sd_eq(x.f, y.f) == 0) == (vx == vy) && (bust_sd_ne(x.f, y.f) != 0) == (vx != vy)
		&& (bust_sd_unord(x.f, y.f) != 0) == nan, "%016llx against %016llx", (unsigned long long)a, (unsigned long long)b);
}

static void check_one(u64 const a)
{
	df const x = { .u = a };
	volatile f64 const vx = x.f;
	sf const want = { .f = (f32)vx }, got = { .f = bust_sd_to_single(x.f) };
	CHECK(got.u == want.u || (is_nan(a) && (got.u & 0x7fffffffu) > 0x7f800000u), "%016llx as a single is %08x, not %08x", (unsigned long long)a, want.u, got.u);
	/* to the integers where the language defines the conversion (in range), and the type's ends past it */
	if (vx > -2147483649.0 && vx < 2147483648.0) {
		CHECK(bust_sd_to_s32(x.f) == (s32)vx, "%016llx as s32 is %d, not %d", (unsigned long long)a, (s32)vx, bust_sd_to_s32(x.f));
	}
	if (vx > -1.0 && vx < 4294967296.0) {
		CHECK(bust_sd_to_u32(x.f) == (u32)vx, "%016llx as u32 is %u, not %u", (unsigned long long)a, (u32)vx, bust_sd_to_u32(x.f));
	}
	if (vx >= -9223372036854775808.0 && vx < 9223372036854775808.0) {
		CHECK(bust_sd_to_s64(x.f) == (s64)vx, "%016llx as s64 is %lld, not %lld", (unsigned long long)a, (long long)(s64)vx, (long long)bust_sd_to_s64(x.f));
	}
	if (vx > -1.0 && vx < 18446744073709551616.0) {
		CHECK(bust_sd_to_u64(x.f) == (u64)vx, "%016llx as u64 is %llu, not %llu", (unsigned long long)a, (unsigned long long)(u64)vx, (unsigned long long)bust_sd_to_u64(x.f));
	}
}

static void check_integer(u64 const v)
{
	volatile s64 const s = (s64)v;
	volatile u64 const u = v;
	volatile s32 const s3 = (s32)v;
	volatile u32 const u3 = (u32)v;
	df const a = { .f = (f64)s }, b = { .f = (f64)u }, c = { .f = (f64)s3 }, d = { .f = (f64)u3 };
	df const ga = { .f = bust_sd_from_s64(s) }, gb = { .f = bust_sd_from_u64(u) }, gc = { .f = bust_sd_from_s32(s3) }, gd = { .f = bust_sd_from_u32(u3) };
	CHECK(ga.u == a.u && gb.u == b.u && gc.u == c.u && gd.u == d.u, "the integer %016llx as a double", (unsigned long long)v);
	sf const e = { .f = (f32)s }, f = { .f = (f32)u }, ge = { .f = bust_sd_single_from_s64(s) }, gf = { .f = bust_sd_single_from_u64(u) };
	CHECK(ge.u == e.u && gf.u == f.u, "the integer %016llx as a single: %08x %08x, not %08x %08x", (unsigned long long)v, e.u, f.u, ge.u, gf.u);
}

static void check_single(u32 const v)
{
	sf const x = { .u = v };
	volatile f32 const vx = x.f;
	df const want = { .f = (f64)vx }, got = { .f = bust_sd_from_single(x.f) };
	CHECK(same(got.u, want.u), "the single %08x as a double is %016llx, not %016llx", v, (unsigned long long)want.u, (unsigned long long)got.u);
}

int main(void)
{
	for (int i = 0; i < SPECIALS; i++) {
		check_one(SPECIAL[i]);
		for (int j = 0; j < SPECIALS; j++) {
			check_pair(SPECIAL[i], SPECIAL[j]);
		}
	}
	for (int n = 0; n < 1200000; n++) {
		unsigned const ka = (unsigned)(rnd() % 4), kb = (unsigned)(rnd() % 4);
		u64 const a = operand(ka), b = operand(kb);
		check_pair(a, b);
		check_pair(a, near(a, b, 0, 2));       /* sums that cancel and carry */
		check_pair(a, near(a, b, 0, 64));      /* every distance a sum aligns over */
		check_pair(a, near(a, b, 1, 0));
		check_pair(a, near(a, b, 2, 0));
		check_pair(a, near(a, b, 3, 0));
		check_pair(a, (a & ~FRAC) | ((a + (rnd() % 5) - 2) & FRAC));   /* quotients about 1, differences of a few last places */
		check_one(a);
		check_one(near(0x3ff0000000000000ull, a, 0, 70));   /* about the integers' ranges */
		check_one(near(0x3810000000000000ull, a, 0, 30));   /* about the smallest single */
		check_one(near(0x47e0000000000000ull, a, 0, 4));    /* about the largest */
	}
	/* out of an integer's range: the type's ends, and 0 for a NaN */
	CHECK(bust_sd_to_s32(1e10) == 0x7fffffff && bust_sd_to_s32(-1e10) == -0x7fffffff - 1 && bust_sd_to_u32(1e10) == 0xffffffffu, "a 32-bit integer's ends");
	CHECK(bust_sd_to_s64(1e19) == 0x7fffffffffffffffll && bust_sd_to_s64(-1e19) == -0x7fffffffffffffffll - 1 && bust_sd_to_u64(1e20) == 0xffffffffffffffffull, "a 64-bit integer's ends");
	{
		df const nan = { .u = INF | QUIET };
		CHECK(!bust_sd_to_s32(nan.f) && !bust_sd_to_u32(nan.f) && !bust_sd_to_s64(nan.f) && !bust_sd_to_u64(nan.f), "a NaN as an integer is 0");
	}
	for (int n = 0; n < 3000000; n++) {
		u64 const r = rnd();
		check_integer(r);
		check_integer(r >> (rnd() % 64));
		check_integer((1ull << (rnd() % 64)) + (rnd() % 5) - 2);
		check_integer(r & ~((1ull << (rnd() % 64)) - 1));
		check_single((u32)r);
		check_single((u32)(r >> 32) & 0x807fffffu);   /* the denormal singles */
	}
	u32 const edges[] = { 0, 0x80000000u, 1, 0x7fffffu, 0x800000u, 0x7f7fffffu, 0x7f800000u, 0xff800000u, 0x7fc00000u, 0x7f800001u, 0x3f800000u };
	for (unsigned i = 0; i < sizeof edges / sizeof edges[0]; i++) {
		check_single(edges[i]);
	}
	printf(failures ? "%d FAILED\n" : "OK\n", failures);
	return failures != 0;
}
