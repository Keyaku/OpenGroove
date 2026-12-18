/* test_net_drop.c — a netplay session through a drop (net/session.h).
 *
 * Two sessions on a memory link in a round. Silence: a link that carries nothing for 5 s leaves both open and the round's
 * items held in it arrive after, in order; 11 s closes both (TIMEOUT). PAUSE and GO: the host stops at tick 1000, the guest (asked) at 1050;
 * the host's GO has the guest go on 50 ticks after the host, at instants a second or more ahead. A stream that breaks with
 * a decision under way: both wait, a new link brings RESUME each way and the decision arrives, once; a link to a stranger's
 * session is dropped and the wait goes on; no new link for 10 s closes the session.
 */
#include <stdio.h>
#include <string.h>

#include "../src/net/link.h"
#include "../src/net/session.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); fflush(stdout); failures++; } \
} while (0)

static bust_session s[2];
static u64 t;

static void pump(int const steps, u64 const step_us)
{
	for (int i = 0; i < steps; i++) {
		t += step_us;
		bust_session_pump(&s[0], t);
		bust_session_pump(&s[1], t);
	}
}

static bust_msg_hello hello(char const *const name, u32 const nonce)
{
	bust_msg_hello h;
	memset(&h, 0, sizeof(h));
	h.nonce = nonce;
	snprintf(h.name, sizeof(h.name), "%s", name);
	snprintf(h.version, sizeof(h.version), "test");
	return h;
}

/* Both sessions in a round's play over a fresh memory pair; the links in *a, *b. */
static bool to_play(bust_link **const a, bust_link **const b)
{
	bust_link_mem_pair(a, b, 20000);
	bust_msg_hello const h0 = hello("HOST", 1), h1 = hello("GUEST", 2);
	bust_session_begin(&s[0], *a, 0, &h0, NULL);
	bust_session_begin(&s[1], *b, 1, &h1, NULL);
	pump(100, 10000);
	if (!bust_session_open(&s[0]) || !bust_session_open(&s[1])) {
		return false;
	}
	bust_msg_round r;
	memset(&r, 0, sizeof(r));
	r.seed = 7;
	bust_session_round(&s[0], &r);
	pump(10, 10000);
	bust_session_loaded(&s[0]);
	bust_session_loaded(&s[1]);
	pump(200, 10000);
	if (!s[0].start_at || !s[1].start_at) {
		return false;
	}
	bust_session_playing(&s[0]);
	bust_session_playing(&s[1]);
	return s[0].state == BUST_SESSION_PLAYING && s[1].state == BUST_SESSION_PLAYING;
}

static void decision(int const side, u32 const pulse)
{
	bust_net_out o;
	memset(&o, 0, sizeof(o));
	o.kind = BUST_NET_OUT_DECISION;
	o.decision.pulse = pulse;
	o.decision.scanned = true;
	o.decision.scan.code = (s32)(100 + pulse);
	bust_session_battle_out(&s[side], &o);
}

/* The decisions the side took from the other, in order: their pulses as a count and whether they run 1.. with no gap. */
static int taken(int const side, u32 *const next)
{
	int n = 0;
	bust_net_out o;
	while (bust_session_battle_in(&s[side], &o)) {
		if (o.kind == BUST_NET_OUT_DECISION) {
			if (o.decision.pulse != *next) {
				return -1;
			}
			(*next)++;
			n++;
		}
	}
	return n;
}

static void test_silence(void)
{
	bust_link *a, *b;
	CHECK(to_play(&a, &b), "a round's play");
	u32 next = 1;
	decision(1, 1);
	pump(20, 10000);
	CHECK(taken(0, &next) == 1, "a decision before the cut");
	bust_link_mem_cut(a, true);
	decision(1, 2);
	pump(500, 10000);   /* 5 s of nothing */
	CHECK(bust_session_open(&s[0]) && bust_session_open(&s[1]), "both open after 5 s of silence");
	CHECK(bust_session_quiet(&s[0]) >= 4900000u, "the host heard nothing for %llu ms", (unsigned long long)(bust_session_quiet(&s[0]) / 1000));
	bust_link_mem_cut(a, false);
	decision(1, 3);
	pump(30, 10000);
	CHECK(taken(0, &next) == 2 && next == 4, "after the cut the decisions held in it and the next come, in order (next %u)", next);
	bust_session_free(&s[0]);
	bust_session_free(&s[1]);

	CHECK(to_play(&a, &b), "a round's play again");
	bust_link_mem_cut(a, true);
	pump(1100, 10000);   /* 11 s */
	CHECK(s[0].state == BUST_SESSION_CLOSED && s[1].state == BUST_SESSION_CLOSED && s[0].why == BUST_NET_WHY_TIMEOUT,
		"11 s of silence closes both (%s)", s[0].why_text);
	bust_session_free(&s[0]);
	bust_session_free(&s[1]);
}

static void test_pause_go(void)
{
	bust_link *a, *b;
	CHECK(to_play(&a, &b), "a round's play");
	bust_session_pause(&s[0], 1000, 20000);
	pump(5, 10000);
	CHECK(bust_session_pause_asked(&s[1]) && !bust_session_pause_asked(&s[0]), "the guest is asked to stop");
	CHECK(!bust_session_go_at(&s[0]) && !bust_session_go_at(&s[1]), "no GO before both stopped");
	bust_session_pause(&s[1], 1050, 20000);
	u64 const asked = t;
	pump(10, 10000);
	u64 const g0 = bust_session_go_at(&s[0]), g1 = bust_session_go_at(&s[1]);
	CHECK(g0 && g1, "both have their instant");
	s64 const apart = (s64)g1 + s[1].offset_us - (s64)g0;   /* on the host's clock (the guest's clock is the host's less the offset) */
	CHECK(apart > 975000 && apart < 1025000, "the guest, 50 ticks ahead, goes on 1 s after the host (%lld ms; the offset's error)", (long long)(apart / 1000));
	CHECK(g0 >= asked + 1000000u, "the host goes on at least a second after the GO (%llu ms)", (unsigned long long)((g0 - asked) / 1000));
	bust_session_resumed(&s[0]);
	bust_session_resumed(&s[1]);
	CHECK(!bust_session_go_at(&s[0]) && !s[0].paused[0] && !s[0].paused[1], "gone on: a later drop starts afresh");
	bust_session_free(&s[0]);
	bust_session_free(&s[1]);
}

static void test_relink(void)
{
	bust_link *a, *b;
	CHECK(to_play(&a, &b), "a round's play");
	u32 next = 1;
	for (u32 p = 1; p <= 3; p++) {
		decision(1, p);
	}
	pump(30, 10000);
	CHECK(taken(0, &next) == 3, "three decisions");
	decision(1, 4);
	decision(1, 5);
	bust_link_mem_break(a);   /* 4 and 5 lost with the stream */
	pump(5, 10000);
	CHECK(bust_session_relinking(&s[0]) && bust_session_relinking(&s[1]) && bust_session_open(&s[0]), "both wait for a new link");
	decision(1, 6);   /* sent while there is none: kept */

	/* a stranger's session on the new link's other end */
	bust_link *x, *y;
	bust_link_mem_pair(&x, &y, 20000);
	static bust_session other;
	bust_msg_hello const ho = hello("OTHER", 9);
	bust_session_begin(&other, y, 1, &ho, NULL);
	bust_session_relink(&s[0], x);
	for (int i = 0; i < 30; i++) {
		pump(1, 10000);
		bust_session_pump(&other, t);
	}
	CHECK(bust_session_relinking(&s[0]) && bust_session_open(&s[0]), "a stranger's link is dropped and the host waits on");
	bust_session_free(&other);

	bust_link *c, *d;
	bust_link_mem_pair(&c, &d, 20000);
	bust_session_relink(&s[0], c);
	bust_session_relink(&s[1], d);
	pump(40, 10000);
	CHECK(!bust_session_relinking(&s[0]) && !s[0].resume_wait && !s[1].resume_wait, "RESUME each way");
	CHECK(taken(0, &next) == 3 && next == 7, "the lost decisions and the one kept arrive, once, in order (next %u)", next);
	decision(1, 7);
	pump(20, 10000);
	CHECK(taken(0, &next) == 1 && s[0].state == BUST_SESSION_PLAYING, "and the round goes on");

	bust_link_mem_break(c);
	pump(1050, 10000);   /* 10.5 s with no new link */
	CHECK(s[0].state == BUST_SESSION_CLOSED && s[0].why == BUST_NET_WHY_TIMEOUT, "no new link for 10 s: closed (%s)", s[0].why_text);
	bust_session_free(&s[0]);
	bust_session_free(&s[1]);
}

int main(void)
{
	t = 1000000;
	test_silence();
	test_pause_go();
	test_relink();
	printf("%s\n", failures ? "FAILED" : "OK");
	return failures != 0;
}
