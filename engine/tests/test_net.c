/* test_net.c — the netplay stack: the messages, the links, the session, and a whole round through them.
 *
 * Without data: every message written and read back; the UDP link on the loopback with a fifth of its datagrams lost
 * (everything arrives once and in order); the stream link on a loopback TCP pair; two sessions over a link with a delay
 * and clocks five seconds apart (the handshake and its refusals, the clock offset, the picks, the round's start at one
 * instant, the battle's items, the end, leaving). With the disc: a versus round played by two battles through two sessions
 * on the lossy UDP link ends as the same round on one device (tests/test_netsync.c's policy).
 */
#include <stdlib.h>
#include <string.h>

#include "../src/app/battle.h"
#include "../src/net/discover.h"
#include "../src/net/lobby.h"
#include "../src/net/rendezvous.h"
#include "../src/net/session.h"
#include "../src/net/stream_link.h"
#include "../src/net/udp_link.h"
#include "../src/net/wire.h"
#include "../src/script/content.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

static bool same_msg(bust_msg const *const a, bust_msg const *const b)
{
	u8 x[BUST_NET_MSG_MAX], y[BUST_NET_MSG_MAX];
	int const n = bust_msg_write(a, x, sizeof(x)), m = bust_msg_write(b, y, sizeof(y));
	return n > 0 && n == m && memcmp(x, y, (size_t)n) == 0;
}

static void round_trip(bust_msg const *const m, char const *const what)
{
	u8 buf[BUST_NET_MSG_MAX];
	int const n = bust_msg_write(m, buf, sizeof(buf));
	bust_msg back;
	CHECK(n > 0 && bust_msg_read(buf, n, &back) && same_msg(m, &back), "%s: written and read back (%d bytes)", what, n);
	CHECK(n <= 1 || !bust_msg_read(buf, n - 1, &back), "%s: one byte short does not read", what);
}

static void test_wire(void)
{
	bust_msg m;
	memset(&m, 0, sizeof(m));
	m.type = BUST_MSG_HELLO;
	m.u.hello = (bust_msg_hello){ BUST_NET_PROTO, 2, 1, 0xdeadbeefu, 77, { 1, 0, 1, 0 }, "0.3.0-test", "PLAYER" };
	round_trip(&m, "HELLO");
	memset(&m, 0, sizeof(m));
	m.type = BUST_MSG_PONG;
	m.u.pong.t0 = 0x123456789abcull;
	m.u.pong.t1 = 1;
	m.u.pong.t2 = ~0ull;
	round_trip(&m, "PONG");
	memset(&m, 0, sizeof(m));
	m.type = BUST_MSG_FE;
	m.u.fe.gen = 3;
	m.u.fe.first_tick = 77;
	m.u.fe.count = BUST_NET_FE_MAX;
	for (int i = 0; i < BUST_NET_FE_MAX; i++) {
		m.u.fe.pressed[i] = (u16)(i * 31);
		m.u.fe.held[i] = (u16)(i * 7 + 1);
		m.u.fe.point[i] = (u8)(i % 3);
		m.u.fe.stage[i] = (u8)(i % 5);
	}
	round_trip(&m, "FE");
	memset(&m, 0, sizeof(m));
	m.type = BUST_MSG_ROUND;
	m.u.round = (bust_msg_round){ 3, 0xcafef00du, { 2, 13 }, { 0, 1 }, 7, 1, 1 };
	round_trip(&m, "ROUND");
	memset(&m, 0, sizeof(m));
	m.type = BUST_MSG_PADS;
	m.u.pads.first_tick = 4000;
	m.u.pads.count = BUST_NET_PADS_MAX;
	for (int i = 0; i < BUST_NET_PADS_MAX; i++) {
		m.u.pads.held[i] = (u16)(i * 977);
	}
	round_trip(&m, "PADS");
	memset(&m, 0, sizeof(m));
	m.type = BUST_MSG_DECISION;
	m.u.decision = (bust_net_decision){ 41, true, { -1, true, 4 } };
	round_trip(&m, "DECISION");
	memset(&m, 0, sizeof(m));
	m.type = BUST_MSG_CHECK;
	m.u.check = (bust_net_check){ 41, 123456, -3, 0x8c, -1, 0x0820, 61, -2, 3, 1, 13 };
	round_trip(&m, "CHECK");
	memset(&m, 0, sizeof(m));
	m.type = BUST_MSG_START;
	m.u.start.round = 2;
	m.u.start.at = 99999999999ull;
	round_trip(&m, "START");
	u8 junk[4] = { 0xee, 1, 2, 3 };
	bust_msg back;
	CHECK(!bust_msg_read(junk, 4, &back), "an unknown type does not read");
	m.type = BUST_MSG_PADS;
	m.u.pads.count = BUST_NET_PADS_MAX + 1;
	u8 buf[BUST_NET_MSG_MAX];
	CHECK(bust_msg_write(&m, buf, sizeof(buf)) == 0, "too many samples are not written");
}

/* A lobby relaying for the links under test (test_rendezvous), pumped with them. */
static bust_lobby *g_relay;

/* Two links pumped on one clock until both are open; messages both ways checked in order. */
static void exchange(bust_link *const a, bust_link *const b, int const count, u64 *const now, char const *const what)
{
	int sent[2] = { 0, 0 }, got[2] = { 0, 0 };
	bool order = true;
	bust_link *const l[2] = { a, b };
	for (int step = 0; step < 20000 && (got[0] < count || got[1] < count); step++) {
		*now += 5000;
		if (g_relay) {
			bust_lobby_pump(g_relay, *now, 0);
		}
		for (int i = 0; i < 2; i++) {
			bust_link_pump(l[i], *now);
			while (l[i]->state == BUST_LINK_OPEN && sent[i] < count && sent[i] - got[i ^ 1] < 200) {
				u8 msg[64];
				int const n = 4 + sent[i] % 50;
				memset(msg, (u8)sent[i], (size_t)n);
				wr32(msg, (u32)sent[i]);
				if (!bust_link_send(l[i], msg, n)) {
					break;
				}
				sent[i]++;
			}
			u8 in[BUST_NET_MSG_MAX];
			int n;
			while ((n = bust_link_recv(l[i], in, sizeof(in))) > 0) {
				int const k = (int)rd32(in);
				order = order && k == got[i] && n == 4 + k % 50 && (n == 4 || in[n - 1] == (u8)k);
				got[i]++;
			}
		}
	}
	CHECK(got[0] == count && got[1] == count, "%s: %d and %d of %d messages arrived", what, got[0], got[1], count);
	CHECK(order, "%s: each once, whole and in order", what);
}

static void test_udp(void)
{
	bust_link *const host = bust_udp_link_host(0);
	CHECK(host != NULL, "a UDP host on any port");
	if (!host) {
		return;
	}
	u16 const port = bust_udp_link_port(host);
	bust_addr to;
	bust_addr_loopback(port, &to);
	bust_link *const guest = bust_udp_link_connect(&to);
	bust_udp_link_set_loss(host, 0.2f);
	bust_udp_link_set_loss(guest, 0.2f);
	u64 now = 1000000;
	exchange(host, guest, 3000, &now, "UDP, a fifth lost");
	CHECK(host->rtt_us > 0 && guest->rtt_us > 0, "the round trip measured (%u, %u us)", host->rtt_us, guest->rtt_us);

	/* a second guest is turned away */
	bust_link *const other = bust_udp_link_connect(&to);
	for (int i = 0; i < 50 && other->state == BUST_LINK_CONNECTING; i++) {
		now += 20000;
		bust_link_pump(other, now);
		bust_link_pump(host, now);
		bust_link_pump(guest, now);
	}
	CHECK(other->state == BUST_LINK_CLOSED, "a second guest is refused (%s)", other->error);
	bust_link_free(other);

	/* further guests (spectators) on the host's port: children, each its own link; the guest's link goes on */
	bust_udp_link_set_loss(host, 0.0f);
	bust_udp_link_set_loss(guest, 0.0f);
	bust_udp_link_more(host, true);
	bust_link *spect[2] = { bust_udp_link_connect(&to), bust_udp_link_connect(&to) };
	bust_link *kid[2] = { NULL, NULL };
	int got_kid[2] = { 0, 0 }, got_spect[2] = { 0, 0 }, got_guest = 0;
	for (int i = 0; i < 300; i++) {
		now += 10000;
		bust_link_pump(host, now);
		bust_link_pump(guest, now);
		for (int k = 0; k < 2; k++) {
			bust_link_pump(spect[k], now);
			if (!kid[k]) {
				kid[k] = bust_udp_link_take_more(host);
			}
			if (kid[k]) {
				bust_link_pump(kid[k], now);
				if (i < 100 && kid[k]->state == BUST_LINK_OPEN) {
					u8 const m[3] = { 'K', (u8)k, (u8)i };
					bust_link_send(kid[k], m, 3);
				}
				u8 in[BUST_NET_MSG_MAX];
				int n;
				while ((n = bust_link_recv(kid[k], in, sizeof(in))) > 0) {
					got_kid[k] += n == 3 && in[0] == 'S' && in[1] == (u8)k;
				}
			}
			if (i < 100 && spect[k]->state == BUST_LINK_OPEN) {
				u8 const m[3] = { 'S', (u8)k, (u8)i };
				bust_link_send(spect[k], m, 3);
			}
			u8 in[BUST_NET_MSG_MAX];
			int n;
			while ((n = bust_link_recv(spect[k], in, sizeof(in))) > 0) {
				got_spect[k] += n == 3 && in[0] == 'K' && in[1] == (u8)k;
			}
		}
		if (i < 100) {
			u8 const m[2] = { 'G', (u8)i };
			bust_link_send(host, m, 2);
		}
		u8 in[BUST_NET_MSG_MAX];
		while (bust_link_recv(guest, in, sizeof(in)) > 0) {
			got_guest++;
		}
	}
	CHECK(kid[0] && kid[1] && kid[0] != kid[1], "two spectators taken as the host's children");
	CHECK(got_kid[0] >= 95 && got_kid[1] >= 95 && got_spect[0] >= 95 && got_spect[1] >= 95,
		"each child and its spectator hear each other only (%d %d %d %d of about 100)", got_kid[0], got_kid[1], got_spect[0], got_spect[1]);
	CHECK(got_guest >= 95 && host->state == BUST_LINK_OPEN, "the guest's link goes on beside them (%d)", got_guest);
	bust_link_free(kid[1]);
	bust_link_free(spect[1]);
	for (int i = 0; i < 2; i++) {
		now += 10000;
		bust_link_pump(host, now);
		bust_link_pump(spect[0], now);
	}
	CHECK(kid[0]->state == BUST_LINK_OPEN, "a child that goes leaves the others");

	/* the guest leaves: the host hears it */
	bust_udp_link_set_loss(guest, 0.0f);
	bust_link_free(guest);
	for (int i = 0; i < 20 && host->state == BUST_LINK_OPEN; i++) {
		now += 20000;
		bust_link_pump(host, now);
	}
	CHECK(host->state == BUST_LINK_CLOSED, "the host hears the guest close");
	bust_link_free(host);
	CHECK(kid[0]->state == BUST_LINK_CLOSED, "the host gone, its children close (%s)", kid[0]->error);
	bust_link_free(kid[0]);
	bust_link_free(spect[0]);

	/* nobody answers: the guest gives up */
	bust_addr nowhere;
	bust_addr_loopback(port, &nowhere);
	bust_link *const lone = bust_udp_link_connect(&nowhere);
	for (int i = 0; i < 700 && lone->state == BUST_LINK_CONNECTING; i++) {
		now += 20000;
		bust_link_pump(lone, now);
	}
	CHECK(lone->state == BUST_LINK_CLOSED, "a guest with no host gives up (%s)", lone->error);
	bust_link_free(lone);

	/* two ends punching through to each other */
	bust_sock const sa = bust_sock_udp(AF_INET, 0), sb = bust_sock_udp(AF_INET, 0);
	bust_addr ca, cb;
	bust_addr_loopback(bust_sock_port(sb), &cb);
	bust_addr_loopback(bust_sock_port(sa), &ca);
	bust_link *const pa = bust_udp_link_punch(sa, &cb, 1, 0x5eed);
	bust_link *const pb = bust_udp_link_punch(sb, &ca, 1, 0x5eed);
	exchange(pa, pb, 500, &now, "UDP punched");
	bust_link_free(pa);
	bust_link_free(pb);
}

/* A host on the loopback answers a probe with its beacon. */
static void test_discover(void)
{
	bust_link *const host = bust_udp_link_host(0);
	if (!host) {
		CHECK(false, "a host to find");
		return;
	}
	u8 beacon[BUST_UDP_BEACON_MAX];
	int const n = bust_beacon_write(beacon, sizeof(beacon), 1, 0, bust_udp_link_port(host), "HOSTNAME", "0.3.0");
	bust_udp_link_set_beacon(host, beacon, n);
	bust_discover d;
	CHECK(bust_discover_start(&d, bust_udp_link_port(host)), "a probe socket");
	u64 now = 1000000;
	for (int i = 0; i < 100 && d.count == 0; i++) {
		bust_discover_pump(&d, now += 20000);
		bust_link_pump(host, now);
	}
	CHECK(d.count >= 1 && !strcmp(d.host[0].name, "HOSTNAME") && bust_addr_port(&d.host[0].addr) == bust_udp_link_port(host)
		&& d.host[0].proto == BUST_NET_PROTO && !d.host[0].busy, "the host found by its beacon (%d)", d.count);
	bust_link_free(host);
	for (int i = 0; i < 300 && d.count > 0; i++) {
		bust_discover_pump(&d, now += 20000);
	}
	CHECK(d.count == 0, "a silent host is forgotten");
	bust_discover_stop(&d);
}

/* The local network's group alone (net/group.h), as between two devices whose firewalls drop the broadcasts and the direct
 * answers: a host hears the probe for its port by the group and answers by it and straight, not one for another port; the
 * guest then joins from the socket it searched with. */
static void test_group(void)
{
	bust_group_set_where(BUST_GROUP_LOOPBACK);
	bust_link *const host = bust_udp_link_host(0);
	bust_group g;
	bust_sock const s = bust_sock_udp(AF_INET, 0);
	if (!host || s == BUST_SOCK_NONE || !bust_group_open(&g)) {
		printf("skip: the group's port is not to be had here\n");
		return;
	}
	u16 const port = bust_udp_link_port(host);
	u8 beacon[BUST_UDP_BEACON_MAX];
	bust_udp_link_set_beacon(host, beacon, bust_beacon_write(beacon, sizeof(beacon), 1, 0, port, "HOSTNAME", "0.5.0"));
	u64 now = 1000000;
	u8 buf[256];
	bust_addr from;
	bust_link_pump(host, now);          /* joined */
	bust_group_recv(&g, buf, sizeof(buf), &from, now);
	for (int other = 1; other >= 0; other--) {
		u8 probe[12] = { 'O', 'G', 'N', 1, BUST_UDP_PROBE };
		wr32(probe + 8, (u32)port + (u32)other);
		bust_group_send(s, probe, sizeof(probe));
		int by_group = 0, straight = 0;
		for (int i = 0; i < 20; i++) {
			bust_link_pump(host, now += 20000);
			int n;
			while ((n = bust_group_recv(&g, buf, sizeof(buf), &from, now)) > 0) {
				by_group += n > 12 && buf[4] == BUST_UDP_BEACON && bust_addr_port(&from) == port;
			}
			while ((n = bust_sock_recvfrom(s, buf, sizeof(buf), &from)) > 0) {
				straight += n > 12 && buf[4] == BUST_UDP_BEACON && bust_addr_port(&from) == port;
			}
		}
		CHECK(by_group == !other && straight == !other, "a probe for %s port: answered %d by the group, %d straight", other ? "another" : "the host's",
			by_group, straight);
	}
	u8 const notice[] = "NOTIFY * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nX-OPENGROOVE: 4f47\r\n\r\n";
	bust_addr to;
	bust_addr_loopback(1900, &to);
	bust_sock_sendto(s, notice, sizeof(notice) - 1, &to);
	CHECK(bust_group_recv(&g, buf, sizeof(buf), &from, now) == 0, "another device's notice is not the game's");
	bust_addr_loopback(port, &to);
	bust_link *const guest = bust_udp_link_connect_from(s, &to);
	for (int i = 0; i < 100 && guest && guest->state != BUST_LINK_OPEN; i++) {
		bust_link_pump(guest, now += 20000);
		bust_link_pump(host, now);
	}
	CHECK(guest && guest->state == BUST_LINK_OPEN && host->state == BUST_LINK_OPEN, "joined from the socket that searched");
	bust_link_free(guest);
	bust_link_free(host);
	bust_group_close(&g);
	bust_group_set_where(BUST_GROUP_NOWHERE);
}

static void test_stream(void)
{
	bust_sock const l = bust_sock_listen(AF_INET, 0);
	CHECK(l != BUST_SOCK_NONE, "a TCP listener");
	if (l == BUST_SOCK_NONE) {
		return;
	}
	bust_addr to;
	bust_addr_loopback(bust_sock_port(l), &to);
	bust_link *const c = bust_stream_link_socket(bust_sock_connect(&to), true, "loopback");
	bust_sock acc = BUST_SOCK_NONE;
	u64 now = 1000000;
	for (int i = 0; i < 500 && acc == BUST_SOCK_NONE; i++) {
		bust_link_pump(c, now += 1000);
		acc = bust_sock_accept(l, NULL);
	}
	CHECK(acc != BUST_SOCK_NONE, "the connection accepted");
	bust_sock_close(l);
	if (acc == BUST_SOCK_NONE) {
		bust_link_free(c);
		return;
	}
	bust_link *const s = bust_stream_link_socket(acc, false, "accepted");
	exchange(c, s, 3000, &now, "stream");
	bust_link_free(s);
	for (int i = 0; i < 20 && c->state == BUST_LINK_OPEN; i++) {
		bust_link_pump(c, now += 1000);
	}
	CHECK(c->state == BUST_LINK_CLOSED, "the other end's close is heard");
	bust_link_free(c);
}

static bust_msg_hello hello(char const *const name, u32 const content, u32 const nonce)
{
	bust_msg_hello h;
	memset(&h, 0, sizeof(h));
	h.edition = 1;
	h.content = content;
	h.nonce = nonce;
	snprintf(h.version, sizeof(h.version), "test");
	snprintf(h.name, sizeof(h.name), "%s", name);
	return h;
}

/* Two sessions over a link with `delay_us` one way; the guest's clock is `skew_us` ahead of the host's. */
static void pump_both(bust_session *const s, u64 const t, s64 const skew_us)
{
	bust_session_pump(&s[0], t);
	bust_session_pump(&s[1], (u64)((s64)t + skew_us));
}

static void test_session(void)
{
	/* refusals */
	static bust_session s[2];
	bust_link *a, *b;
	bust_link_mem_pair(&a, &b, 20000);
	bust_msg_hello const h0 = hello("HOST", 1, 1), h1 = hello("GUEST", 2, 2);
	bust_session_begin(&s[0], a, 0, &h0, NULL);
	bust_session_begin(&s[1], b, 1, &h1, NULL);
	u64 t = 1000000;
	for (int i = 0; i < 50; i++) {
		pump_both(s, t += 10000, 0);
	}
	CHECK(s[0].state == BUST_SESSION_CLOSED && s[0].why == BUST_NET_WHY_CONTENT && s[1].state == BUST_SESSION_CLOSED,
		"other content is refused both ways (%s / %s)", s[0].why_text, s[1].why_text);
	bust_session_free(&s[0]);
	bust_session_free(&s[1]);

	bust_link_mem_pair(&a, &b, 20000);
	bust_msg_hello const same = hello("SELF", 1, 9);
	bust_session_begin(&s[0], a, 0, &same, NULL);
	bust_session_begin(&s[1], b, 1, &same, NULL);
	for (int i = 0; i < 50; i++) {
		pump_both(s, t += 10000, 0);
	}
	CHECK(s[0].state == BUST_SESSION_CLOSED && s[0].why == BUST_NET_WHY_ERROR, "a program talking to itself is refused");
	bust_session_free(&s[0]);
	bust_session_free(&s[1]);

	/* editions: PAL (0) and NTSC-U (1) meet, marked mixed; the Japanese (2) only itself; a spectator only its host's */
	static struct { u8 host, guest; bool watch, open, mixed; char const *what; } const eds[] = {
		{ 0, 1, false, true, true, "PAL and NTSC-U meet" },
		{ 1, 0, false, true, true, "NTSC-U and PAL meet" },
		{ 1, 1, false, true, false, "the same edition: not mixed" },
		{ 2, 2, false, true, false, "Japanese and Japanese meet" },
		{ 0, 2, false, false, false, "PAL and Japanese are refused" },
		{ 2, 1, false, false, false, "Japanese and NTSC-U are refused" },
		{ 0, 1, true, false, false, "a spectator of the other edition is refused" },
	};
	for (size_t e = 0; e < sizeof(eds) / sizeof(eds[0]); e++) {
		bust_link_mem_pair(&a, &b, 20000);
		bust_msg_hello eh = hello("HOST", 1, 1), eg = hello("GUEST", 1, 2);
		eh.edition = eds[e].host;
		eg.edition = eds[e].guest;
		bust_session_begin(&s[0], a, 0, &eh, NULL);
		bust_session_begin(&s[1], b, 1, &eg, NULL);
		if (eds[e].watch) {
			bust_session_set_spectator(&s[1]);
		}
		for (int i = 0; i < 100; i++) {
			pump_both(s, t += 10000, 0);
		}
		bool const open = s[0].state == BUST_SESSION_LOBBY && s[1].state == BUST_SESSION_LOBBY;
		bool const refused = s[0].state == BUST_SESSION_CLOSED && s[1].state == BUST_SESSION_CLOSED
			&& (s[0].why == BUST_NET_WHY_EDITION || s[1].why == BUST_NET_WHY_EDITION);
		CHECK(eds[e].open ? open && s[0].mixed == eds[e].mixed && s[1].mixed == eds[e].mixed : refused,
			"%s (states %d %d, %s / %s)", eds[e].what, (int)s[0].state, (int)s[1].state, s[0].why_text, s[1].why_text);
		bust_session_free(&s[0]);
		bust_session_free(&s[1]);
	}

	/* a session: clocks 5 s apart, 30 ms each way */
	s64 const skew = 5000000;
	bust_link_mem_pair(&a, &b, 30000);
	bust_msg_hello const g = hello("GUEST", 1, 2);
	bust_session_begin(&s[0], a, 0, &h0, NULL);
	bust_session_begin(&s[1], b, 1, &g, NULL);
	for (int i = 0; i < 400; i++) {
		pump_both(s, t += 5000, skew);
	}
	CHECK(s[0].state == BUST_SESSION_LOBBY && s[1].state == BUST_SESSION_LOBBY, "both in the select");
	CHECK(strcmp(s[1].theirs.name, "HOST") == 0 && strcmp(s[0].theirs.name, "GUEST") == 0, "the names known");
	s64 const off_err = s[1].offset_us + skew;
	CHECK(s[1].clock_known && off_err > -6000 && off_err < 6000, "the guest's offset %lld us (error %lld)",
		(long long)s[1].offset_us, (long long)off_err);
	CHECK(s[1].rtt_us >= 45000 && s[1].rtt_us < 75000, "the round trip %u us (two 30 ms ways, pumped every 5 ms)", s[1].rtt_us);

	for (u32 k = 0; k < 40; k++) {
		bust_session_fe const fe = { k, (u16)(k == 10 ? 0x100 : 0), (u16)k, (u8)(k == 12 ? 5 : 0), 0, 0 };
		bust_session_fe_out(&s[1], &fe);
		if (k % 3 == 0) {
			pump_both(s, t += 5000, skew);
		}
	}
	for (int i = 0; i < 20; i++) {
		pump_both(s, t += 5000, skew);
	}
	bust_session_fe e;
	u32 fe_n = 0;
	bool fe_order = true;
	while (bust_session_fe_in(&s[0], &e)) {
		fe_order = fe_order && e.tick == fe_n && e.held == (u16)fe_n && e.pressed == (fe_n == 10 ? 0x100 : 0) && e.point == (fe_n == 12 ? 5 : 0);
		fe_n++;
	}
	CHECK(fe_n == 40 && fe_order, "the guest's select inputs reach the host in order (%u)", fe_n);

	bust_msg_round const setup = { 0, 1234, { 2, 5 }, { 0, 1 }, 7, 0, 1 };
	bust_session_round(&s[0], &setup);
	for (int i = 0; i < 20; i++) {
		pump_both(s, t += 5000, skew);
	}
	CHECK(s[1].setup_got && s[1].setup.seed == 1234 && s[1].setup.stage == 7 && s[1].state == BUST_SESSION_LOADING,
		"the round's set-up reaches the guest");
	bust_session_loaded(&s[1]);
	for (int i = 0; i < 10; i++) {
		pump_both(s, t += 5000, skew);
	}
	CHECK(s[0].start_at == 0, "no start before both are loaded");
	bust_session_loaded(&s[0]);
	for (int i = 0; i < 20; i++) {
		pump_both(s, t += 5000, skew);
	}
	s64 const start_err = (s64)s[1].start_at - skew - (s64)s[0].start_at;
	CHECK(s[0].start_at > t - 100000 && s[1].start_at != 0 && start_err > -6000 && start_err < 6000,
		"one instant on both clocks (error %lld us)", (long long)start_err);

	bust_session_playing(&s[0]);
	bust_session_playing(&s[1]);
	for (u32 k = 0; k < 150; k++) {
		bust_net_out o;
		memset(&o, 0, sizeof(o));
		o.kind = BUST_NET_OUT_PAD;
		o.tick = 100 + k;
		o.held = (u16)k;
		bust_session_battle_out(&s[0], &o);
		if (k == 75) {
			o.kind = BUST_NET_OUT_DECISION;
			o.decision.pulse = 3;
			o.decision.scanned = true;
			o.decision.scan.code = 61;
			bust_session_battle_out(&s[0], &o);
		}
		pump_both(s, t += 5000, skew);
	}
	for (int i = 0; i < 20; i++) {
		pump_both(s, t += 5000, skew);
	}
	bust_net_out in;
	int pads = 0;
	bool order = true, decision_in_place = false;
	while (bust_session_battle_in(&s[1], &in)) {
		if (in.kind == BUST_NET_OUT_PAD) {
			order = order && in.tick == 100u + (u32)pads && in.held == (u16)pads;
			pads++;
		} else if (in.kind == BUST_NET_OUT_DECISION) {
			decision_in_place = pads == 76 && in.decision.scan.code == 61;
		}
	}
	CHECK(pads == 150 && order, "the pad samples arrive in runs, in order (%d)", pads);
	CHECK(decision_in_place, "the decision arrives after the samples before it");

	bust_session_end(&s[0], true);
	bust_session_end(&s[1], false);
	for (int i = 0; i < 20; i++) {
		pump_both(s, t += 5000, skew);
	}
	CHECK(s[0].end_choice[1] == 2 && s[1].end_choice[0] == 1, "the end choices cross");
	bust_session_leave(&s[1], BUST_NET_WHY_QUIT);
	for (int i = 0; i < 20; i++) {
		pump_both(s, t += 5000, skew);
	}
	CHECK(s[0].state == BUST_SESSION_CLOSED && s[0].why == BUST_NET_WHY_QUIT, "the host hears the guest leave (%s)", s[0].why_text);
	bust_session_free(&s[0]);
	bust_session_free(&s[1]);
}


/* Two players meet through a lobby on the loopback: a room by its code; then a second room whose pair's punch cannot get
 * through goes through the lobby's relay. */
static void pump_rz(bust_lobby *const l, bust_rendezvous *const a, bust_rendezvous *const b, u64 *const now, int const steps)
{
	for (int i = 0; i < steps; i++) {
		*now += 20000;
		bust_lobby_pump(l, *now, 0);
		bust_rz_pump(a, *now);
		bust_rz_pump(b, *now);
		bust_lobby_pump(l, *now, 0);
	}
}

static void test_rendezvous(void)
{
	bust_lobby *const l = bust_lobby_open(0);
	CHECK(l != NULL, "a lobby on any port");
	if (!l) {
		return;
	}
	char server[32];
	snprintf(server, sizeof(server), "127.0.0.1:%u", (unsigned)bust_lobby_port(l));
	bust_msg_hello const h0 = hello("HOST", 7, 1), h1 = hello("GUEST", 7, 2), other = hello("OTHER", 8, 3);
	static bust_rendezvous a, b;
	u64 now = 1000000;

	CHECK(bust_rz_start(&a, server, BUST_RZ_CREATE, NULL, &h0), "a room asked for");
	memset(&b, 0, sizeof(b));
	b.sock = BUST_SOCK_NONE;
	pump_rz(l, &a, &b, &now, 20);
	CHECK(a.state == BUST_RZ_WAITING && strlen(a.code) == BUST_RZ_CODE, "the room made: %s", a.code);
	char code[8];
	snprintf(code, sizeof(code), "%s", a.code);

	CHECK(bust_rz_start(&b, server, BUST_RZ_JOIN, "QQQQQQ", &h1) || b.state == BUST_RZ_FAILED, "a wrong code asked for");
	pump_rz(l, &a, &b, &now, 20);
	CHECK(b.state == BUST_RZ_FAILED, "no room has a wrong code (%s)", b.error);
	bust_rz_stop(&b);
	CHECK(bust_rz_start(&b, server, BUST_RZ_JOIN, code, &other), "another content asked for the room");
	pump_rz(l, &a, &b, &now, 20);
	CHECK(b.state == BUST_RZ_FAILED, "other content is turned away (%s)", b.error);
	bust_rz_stop(&b);
	char lower[8];
	for (int i = 0; i < 7; i++) {
		lower[i] = (char)(code[i] >= 'A' && code[i] <= 'Z' ? code[i] - 'A' + 'a' : code[i]);
	}
	CHECK(bust_rz_start(&b, server, BUST_RZ_JOIN, lower, &h1), "the room joined by its code in lower case");
	pump_rz(l, &a, &b, &now, 20);
	CHECK(a.state == BUST_RZ_PAIRED && b.state == BUST_RZ_PAIRED && a.side == 0 && b.side == 1 && a.conn == b.conn && a.token == b.token
		&& !strcmp(a.peer_name, "GUEST") && !strcmp(b.peer_name, "HOST"), "paired: sides %u %u", a.side, b.side);
	bust_link *const la = bust_rz_link(&a), *const lb = bust_rz_link(&b);
	CHECK(la && lb, "the punch links");
	if (la && lb) {
		g_relay = l;
		exchange(la, lb, 300, &now, "punched by the lobby");
		g_relay = NULL;
		CHECK(!bust_udp_link_relayed(la) && !bust_udp_link_relayed(lb), "straight, no relay");
	}
	bust_link_free(la);
	bust_link_free(lb);

	/* a second room */
	CHECK(bust_rz_start(&a, server, BUST_RZ_CREATE, NULL, &h0), "a second room asked for");
	memset(&b, 0, sizeof(b));
	b.sock = BUST_SOCK_NONE;
	pump_rz(l, &a, &b, &now, 10);
	CHECK(a.state == BUST_RZ_WAITING && strcmp(a.code, code) != 0, "the second room made: %s", a.code);
	CHECK(bust_rz_start(&b, server, BUST_RZ_JOIN, a.code, &h1), "the second room joined");
	pump_rz(l, &a, &b, &now, 20);
	CHECK(a.state == BUST_RZ_PAIRED && b.state == BUST_RZ_PAIRED && a.side == 0 && b.side == 1, "the two paired");

	/* the relay: candidates that lead nowhere, so the punch gives up and both go through the lobby */
	a.peer_public = b.peer_public;
	bust_addr_loopback(9, &a.peer_public);
	a.peer_private_on = false;
	bust_addr_loopback(9, &b.peer_public);
	b.peer_private_on = false;
	bust_link *const ra = bust_rz_link(&a), *const rb = bust_rz_link(&b);
	if (ra && rb) {
		g_relay = l;
		exchange(ra, rb, 300, &now, "relayed by the lobby");
		g_relay = NULL;
		CHECK(bust_udp_link_relayed(ra) && bust_udp_link_relayed(rb), "both relayed");
		int rooms, paired, relayed;
		u64 bytes;
		bust_lobby_counts(l, &rooms, &paired, &relayed, &bytes);
		CHECK(relayed >= 1 && bytes > 0, "the lobby relayed %llu bytes", (unsigned long long)bytes);
	}
	bust_link_free(ra);
	bust_link_free(rb);
	bust_lobby_close(l);
}

/* The round of tests/test_netsync.c through two sessions on the lossy UDP link. */
enum { NO_SCRIPT = -2, STAGE = 2, DANCER0 = 2, DANCER1 = 5, SEED = 7 };

static s32 policy(bust_battle_state const *const b, int const p, u32 const pulse)
{
	bust_player_state const *const ps = &b->ctx.ps[p];
	u32 const turn = BUST_BG_TURN(b->ctx.gate);
	if (ps->flags & BUST_PF_STEAL_PENDING) {
		return pulse % 3 == 0 ? -1 : BUST_CODE_STEAL;
	}
	if (turn == (u32)p + 1) {
		return (ps->flags & BUST_PF_CHAIN_ACTIVE) ? (s32)(s16)ps->chain_state + 1 : 60;
	}
	if (turn != 0) {
		return NO_SCRIPT;
	}
	if (ps->energy > 0 && (pulse + (u32)p) % 4 == 1) {
		return BUST_CODE_ATTACK;
	}
	if ((pulse + (u32)p) % 7 == 3) {
		return -1;
	}
	return b->hud_count[p] > 0 && b->hud[p][b->hud_count[p] - 1].code > 0 ? b->hud[p][b->hud_count[p] - 1].code : 1;
}

static void script_side(bust_battle_state *const b, int const p, u32 const pulses)
{
	s32 const code = policy(b, p, pulses);
	b->ctx.script_on[p] = code != NO_SCRIPT;
	b->ctx.script_code[p] = code;
}

static void test_round(bust_assets *const a)
{
	static bust_battle_state one, d[2];
	bust_battle_start_versus(&one, a, SEED, DANCER0, DANCER1, 0, 0, STAGE);
	u32 pulses = 0, last = 0;
	while (one.phase != BUST_PHASE_DONE) {
		script_side(&one, 0, pulses);
		script_side(&one, 1, pulses);
		bust_battle_tick(&one);
		if ((one.ctx.gate & BUST_BG_CONFIRM) && one.clock.tick != last) {
			pulses++;
		}
		last = one.clock.tick;
	}

	bust_link *const host = bust_udp_link_host(0);
	bust_addr to;
	bust_addr_loopback(bust_udp_link_port(host), &to);
	bust_link *const guest = bust_udp_link_connect(&to);
	bust_udp_link_set_loss(host, 0.1f);
	bust_udp_link_set_loss(guest, 0.1f);
	static bust_session s[2];
	bust_msg_hello const h0 = hello("HOST", 7, 1), h1 = hello("GUEST", 7, 2);
	bust_session_begin(&s[0], host, 0, &h0, NULL);
	bust_session_begin(&s[1], guest, 1, &h1, NULL);
	u64 t = 1000000;
	for (int i = 0; i < 200 && !(bust_session_open(&s[0]) && bust_session_open(&s[1])); i++) {
		bust_session_pump(&s[0], t += 10000);
		bust_session_pump(&s[1], t);
	}
	CHECK(bust_session_open(&s[0]) && bust_session_open(&s[1]), "the sessions open over UDP");
	u32 k[2] = { 0, 0 }, lt[2] = { 0, 0 };
	for (int i = 0; i < 2; i++) {
		bust_battle_start_versus(&d[i], a, SEED, DANCER0, DANCER1, 0, 0, STAGE);
		bust_battle_net_begin(&d[i], i);
	}
	for (int step = 0; step < 60000 && (d[0].phase != BUST_PHASE_DONE || d[1].phase != BUST_PHASE_DONE); step++) {
		t += 20100;
		for (int i = 0; i < 2; i++) {
			bust_session_pump(&s[i], t);
			bust_net_out o;
			while (bust_session_battle_in(&s[i], &o)) {
				if (o.kind == BUST_NET_OUT_PAD) {
					bust_battle_net_pad(&d[i], o.held);
				} else if (o.kind == BUST_NET_OUT_DECISION) {
					bust_battle_net_decision(&d[i], &o.decision);
				} else if (o.kind == BUST_NET_OUT_CHECK) {
					bust_battle_net_check(&d[i], &o.check);
				}
			}
			if (d[i].phase != BUST_PHASE_DONE) {
				script_side(&d[i], i, k[i]);
				bust_battle_tick(&d[i]);
				if (!d[i].net.stalled && (d[i].ctx.gate & BUST_BG_CONFIRM) && d[i].clock.tick != lt[i]) {
					k[i]++;
				}
				lt[i] = d[i].clock.tick;
			}
			while (bust_battle_net_out(&d[i], &o)) {
				bust_session_battle_out(&s[i], &o);
			}
		}
	}
	for (int i = 0; i < 2; i++) {
		CHECK(d[i].phase == BUST_PHASE_DONE, "device %d's round ends", i);
		for (int p = 0; p < 2; p++) {
			CHECK(d[i].ctx.score[p] == one.ctx.score[p] && d[i].ctx.gauge[p] == one.ctx.gauge[p],
				"device %d ends side %d at %d / %d, one device at %d / %d", i, p, d[i].ctx.score[p], d[i].ctx.gauge[p],
				one.ctx.score[p], one.ctx.gauge[p]);
		}
		CHECK(d[i].net.desyncs == 0 && d[i].net.lost == 0, "device %d: no desync, nothing dropped", i);
		printf("  UDP round, device %d: late at most %u ticks, held %u, %u messages in, %u out, rtt %u us\n", i,
			d[i].net.late_max, d[i].net.stall_ticks, s[i].msgs_in, s[i].msgs_out, s[i].rtt_us);
	}
	printf("  scores %d - %d\n", one.ctx.score[0], one.ctx.score[1]);
	bust_session_free(&s[0]);
	bust_session_free(&s[1]);
	bust_battle_free(&one);
	bust_battle_free(&d[0]);
	bust_battle_free(&d[1]);
}

int main(int const argc, char **const argv)
{
	test_wire();
	test_udp();
	bust_group_set_where(BUST_GROUP_NOWHERE);   /* the tests stay off the real network's group */
	test_discover();
	test_group();
	test_stream();
	test_session();
	test_rendezvous();
	if (argc >= 2 && argv[1][0]) {
		bust_assets *const a = bust_assets_open(argv[1]);
		if (a && bust_content_ensure_default(a)) {
			test_round(a);
		} else {
			printf("no disc content; the round skipped\n");
		}
	} else {
		printf("no disc tree; the round skipped\n");
	}
	printf("%s\n", failures ? "FAILED" : "OK");
	return failures != 0;
}
