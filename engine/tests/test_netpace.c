/* test_netpace.c — netplay's songs kept in step and the presses of a held clock (game/netpace.c).
 * Two devices' songs are simulated with a distance between them, a way that takes its time and now and then much longer:
 * the one ahead slows until they meet and only that one; a device behind, or in step, plays at its own speed. Then a hold's
 * presses: each tick that makes up for it takes the presses of its own moment, two taps of a button stay two. */
#include "../src/game/netpace.h"

#include <stdio.h>
#include <string.h>

static int failures;

#define CHECK(cond, ...) do { \
	if (!(cond)) { \
		printf("FAIL: "); \
		printf(__VA_ARGS__); \
		printf("\n"); \
		failures++; \
	} \
} while (0)

#define PULSE 1.72   /* seconds between two pulses */

/* The songs `ahead` seconds apart (the first device's ahead), the way `way_us` each time: the distance after `pulses`. */
static double play(double ahead, int const pulses, u32 const way_us, double *const least_a, double *const least_b)
{
	bust_net_pace a, b;
	bust_net_pace_reset(&a);
	bust_net_pace_reset(&b);
	*least_a = *least_b = 1.0;
	double at_a = 1.0, at_b = 1.0 + ahead;   /* when each device's song reaches the next pulse */
	for (int i = 0; i < pulses; i++) {
		u32 const spike = i % 3 == 1 ? 180000u : i % 5 == 2 ? 60000u : 0u;   /* the Wi-Fi's bad moments */
		u64 const ta = (u64)(at_a * 1e6), tb = (u64)(at_b * 1e6);
		u32 const rtt = 2 * way_us;
		/* each device hears of its own pulse and of the other's in the order they come */
		if (ta <= tb + way_us + spike) {
			bust_net_pace_here(&a, (u32)i, ta, rtt);
			bust_net_pace_there(&a, (u32)i, tb + way_us + spike, rtt);
		} else {
			bust_net_pace_there(&a, (u32)i, tb + way_us + spike, rtt);
			bust_net_pace_here(&a, (u32)i, ta, rtt);
		}
		bust_net_pace_there(&b, (u32)i, ta + way_us, rtt);
		bust_net_pace_here(&b, (u32)i, tb, rtt);
		double const sa = bust_net_pace_speed(&a), sb = bust_net_pace_speed(&b);
		*least_a = sa < *least_a ? sa : *least_a;
		*least_b = sb < *least_b ? sb : *least_b;
		at_a += PULSE / sa;
		at_b += PULSE / sb;
	}
	return at_b - at_a;
}

static void test_pace(void)
{
	double la, lb;
	double left = play(0.25, 40, 5000, &la, &lb);
	CHECK(left < 0.03 && left > -0.005, "250 ms apart: in step within 40 pulses (%.1f ms left)", left * 1000);
	CHECK(la < 1.0 && la >= 1.0 - BUST_PACE_MOST && lb == 1.0, "the one ahead alone slows, by 2%% at most (%.4f, %.4f)", la, lb);
	left = play(-0.25, 40, 40000, &la, &lb);
	CHECK(left > -0.03 && left < 0.005 && la == 1.0 && lb < 1.0, "the other way round, 40 ms between them (%.1f ms left)", left * 1000);
	left = play(0.0, 40, 60000, &la, &lb);
	CHECK(la == 1.0 && lb == 1.0, "in step: neither slows, whatever the way takes (%.4f, %.4f)", la, lb);
	bust_net_pace p;
	bust_net_pace_reset(&p);
	bust_net_pace_here(&p, 0, 1000000, 0);
	bust_net_pace_there(&p, 0, 1400000, 0);
	CHECK(bust_net_pace_ahead(&p) == 0, "one pulse says nothing yet");
}

static void test_held_presses(void)
{
	enum { A = 1, B = 2 };
	bust_pad_log l;
	bust_pad_log_clear(&l);
	u64 const t = 1000000;
	bust_pad_log_add(&l, t, 0, A);             /* a tap the last tick had not sampled */
	bust_pad_log_add(&l, t + 16000, 0, 0);
	bust_pad_log_add(&l, t + 50000, B, B);     /* B held from here, */
	bust_pad_log_add(&l, t + 66000, B, 0);
	bust_pad_log_add(&l, t + 82000, 0, 0);     /* to here */
	bust_pad_log_add(&l, t + 130000, B, B);    /* and again */
	bust_pad_log_add(&l, t + 160000, 0, 0);
	u32 got[10];
	u64 from = 0;
	for (int i = 0; i < 10; i++) {
		u64 const to = t + (u64)i * 20000;
		got[i] = bust_pad_log_tick(&l, from, to);
		from = to;
	}
	static u32 const want[10] = { A, 0, 0, B, B, 0, 0, B, 0, 0 };
	CHECK(!memcmp(got, want, sizeof(got)), "each tick samples its own moment; two taps of a button stay two");
	CHECK(bust_pad_log_after(&l, t + 100000) == B && !bust_pad_log_after(&l, t + 130000), "the presses after a moment");
	bust_pad_log_clear(&l);
	for (int i = 0; i < BUST_PAD_LOG + 20; i++) {
		bust_pad_log_add(&l, t + (u64)i * 1000, 0, i == BUST_PAD_LOG + 10 ? B : A);
	}
	CHECK(l.count == BUST_PAD_LOG && (l.e[l.count - 1].pressed & B), "a full log loses no press");
}

int main(void)
{
	test_pace();
	test_held_presses();
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
