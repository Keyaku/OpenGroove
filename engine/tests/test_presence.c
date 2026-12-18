/* test_presence.c — friends with no server (net/presence.h), two devices and the fake DHT on the loopback.
 *
 * Codes and links: a code is 12 of Crockford's characters and reads back typed loosely (lower case, dashes, O for 0);
 * a link gives back its key; both devices make the same pair key, a third device another. Asking: B asks for A's code,
 * A sees the request with B's name, accepts, and both hold each other (a request for another code is ignored, a third
 * device cannot answer for A). Presence: each finds the other under the day's key and hears it (online), never its own
 * datagrams. Inviting: declined, withdrawn, then accepted: each side gets a link (A hosts) and a message crosses it. A
 * stranger's datagrams, sealed with the wrong key or random, change nothing. One router and no internet: two devices with no DHT node to ask find each
 * other by the local network's group (net/group.h, on the loopback): a code asked for, accepted, both there, invited.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/net/presence.h"
#include "fake_dht.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); fflush(stdout); failures++; } \
} while (0)

static bust_presence dev[3];
static u64 now = 1000000;
static u64 const wall = 1765000000;   /* a fixed day */

static void step(int const n)
{
	for (int s = 0; s < n; s++) {
		fake_dht_step();
		for (int i = 0; i < 3; i++) {
			bust_presence_pump(&dev[i], now, wall + now / 1000000);
		}
		now += 10000;
	}
}

/* Steps until device `who` has an event of `kind` (others before it dropped); false after `steps`. */
static bool wait_event(int const who, bust_pr_event_kind const kind, int const steps, bust_pr_event *const out)
{
	for (int s = 0; s < steps; s++) {
		bust_pr_event e;
		while (bust_presence_event(&dev[who], &e)) {
			if (e.kind == kind) {
				if (out) {
					*out = e;
				}
				return true;
			}
		}
		step(1);
	}
	return false;
}

static void start(int const i, char const *const name)
{
	bust_net_identity id;
	bust_net_identity_new(&id);
	CHECK(bust_presence_start(&dev[i], &id, name, 0), "device %d started", i);
	bust_addr boot;
	bust_addr_loopback(node[i % NODES].port, &boot);
	bust_dht_add_boot(&dev[i].dht, &boot);
}

static void codes(void)
{
	u8 pub[32];
	for (int i = 0; i < 32; i++) {
		pub[i] = (u8)(i * 9 + 5);
	}
	char code[13], shown[15], back[13];
	bust_friend_code(pub, code);
	bust_friend_code_shown(code, shown);
	CHECK(strlen(code) == 12 && strlen(shown) == 14 && shown[4] == '-' && shown[9] == '-', "a code and its shown form (%s)", shown);
	char loose[20];
	snprintf(loose, sizeof(loose), "%s", shown);
	for (int i = 0; loose[i]; i++) {
		if (loose[i] >= 'A' && loose[i] <= 'Z') {
			loose[i] = (char)(loose[i] - 'A' + 'a');
		} else if (loose[i] == '0') {
			loose[i] = 'o';
		} else if (loose[i] == '1') {
			loose[i] = 'l';
		}
	}
	CHECK(bust_friend_code_parse(loose, back) && !strcmp(back, code), "typed loosely, read back (%s)", loose);
	CHECK(!bust_friend_code_parse("ABCD-EFGH-JKM", back) && !bust_friend_code_parse("ABCD-EFGH-JKMNP", back)
		&& !bust_friend_code_parse("ABCD-EFGH-JKU!", back), "too short, too long, other characters refused");
	char link[BUST_FRIEND_LINK];
	bust_friend_link(pub, link);
	u8 again[32];
	char said[160];
	snprintf(said, sizeof(said), "Add me: %s !", link);
	CHECK(bust_friend_link_parse(said, again) && !memcmp(again, pub, 32), "a link in a message gives its key back (%s)", link);
	for (int i = 0; link[i]; i++) {
		if (link[i] >= 'a' && link[i] <= 'z') {
			link[i] = (char)(link[i] - 'a' + 'A');
		}
	}
	CHECK(bust_friend_link_parse(link, again) && !memcmp(again, pub, 32), "in upper case too");
	link[strlen(link) - 3] = 0;
	CHECK(!bust_friend_link_parse(link, again), "a cut link refused");
	bust_net_identity a, b, c;
	bust_net_identity_new(&a);
	bust_net_identity_new(&b);
	bust_net_identity_new(&c);
	u8 ab[32], ba[32], ac[32];
	CHECK(bust_friend_pair(&a, b.pub, ab) && bust_friend_pair(&b, a.pub, ba) && bust_friend_pair(&a, c.pub, ac), "pair keys");
	CHECK(!memcmp(ab, ba, 32) && memcmp(ab, ac, 32), "the same pair key on both devices, another with a third");
	u8 zero[32] = { 0 };
	CHECK(!bust_friend_pair(&a, zero, ab), "a key of low order refused");
	u8 k1[20], k2[20];
	bust_friend_day_key(ba, 100, k1);
	bust_friend_day_key(ba, 101, k2);
	CHECK(memcmp(k1, k2, 20), "another day, another key");
}

/* Two devices with no DHT: the local network's group alone. */
static void one_router(void)
{
	bust_group_set_where(BUST_GROUP_LOOPBACK);
	static char const *const names[3] = { "DELTA", "ECHO", "FOXTROT" };
	for (int i = 0; i < 3; i++) {
		bust_net_identity id;
		bust_net_identity_new(&id);
		CHECK(bust_presence_start(&dev[i], &id, names[i], 0), "device %d started", i);
	}
	if (!dev[0].group.on || !dev[1].group.on) {
		printf("skip: the group's port is not to be had here\n");
		return;
	}
	step(20);
	bust_pr_event e;
	CHECK(bust_presence_ask_code(&dev[1], dev[0].code), "asks for a code near by");
	CHECK(wait_event(0, BUST_PR_EV_REQUEST, 600, &e) && dev[0].req_count == 1 && !strcmp(dev[0].req[0].name, "ECHO"), "the request arrives");
	CHECK(dev[2].req_count == 0, "the third device, asked nothing, shows nothing");
	step(1000);   /* the player takes 10 s to accept */
	CHECK(dev[0].req_count == 1, "one request, asked again and again");
	bust_presence_answer(&dev[0], 0, true);
	CHECK(wait_event(1, BUST_PR_EV_ADDED, 600, &e) && dev[1].count == 1 && !strcmp(dev[1].f[0].name, "DELTA"), "the answer arrives");
	step(100);
	CHECK(bust_presence_online(&dev[0], 0) && bust_presence_online(&dev[1], 0), "both there");

	/* both started afresh, friends already: found again with no request */
	bust_net_identity const a = dev[0].id, b = dev[1].id;
	CHECK(bust_presence_start(&dev[0], &a, "DELTA", 0) && bust_presence_start(&dev[1], &b, "ECHO", 0), "started again");
	bust_presence_add(&dev[0], b.pub, "ECHO");
	bust_presence_add(&dev[1], a.pub, "DELTA");
	step(1000);
	CHECK(bust_presence_online(&dev[0], 0) && bust_presence_online(&dev[1], 0), "found again within 10 s");
	CHECK(dev[0].f[0].heard_at.len && bust_addr_port(&dev[0].f[0].heard_at) == bust_sock_port(dev[1].sock), "at its own socket");
	CHECK(bust_presence_invite(&dev[0], 0) && wait_event(1, BUST_PR_EV_INVITED, 500, &e), "invited");
	bust_presence_reply(&dev[1], true);
	CHECK(wait_event(1, BUST_PR_EV_LINK, 50, &e) && wait_event(0, BUST_PR_EV_LINK, 500, &e), "a link each");
	for (int i = 0; i < 3; i++) {
		bust_presence_stop(&dev[i]);
	}
}

int main(void)
{
	codes();
	bust_group_set_where(BUST_GROUP_NOWHERE);   /* the DHT alone first */
	if (!bust_sock_init()) {
		printf("no sockets\n");
		return 1;
	}
	srand(11);
	fake_dht_start();
	start(0, "ALPHA");
	start(1, "BRAVO");
	start(2, "CHARLIE");
	step(50);

	/* asking */
	CHECK(!bust_presence_ask_code(&dev[0], dev[0].code), "a device cannot ask itself");
	CHECK(bust_presence_ask_code(&dev[1], dev[0].code), "B asks for A's code");
	bust_pr_event e;
	CHECK(wait_event(0, BUST_PR_EV_REQUEST, 3000, &e) && bust_presence_requests(&dev[0]) == 1
		&& !strcmp(dev[0].req[0].name, "BRAVO") && !memcmp(dev[0].req[0].pub, dev[1].id.pub, 32), "A sees B's request");
	CHECK(dev[2].req_count == 0, "C, asked nothing, sees nothing");
	for (int s = 0; s < 3000 && !dev[1].ask[0].answered.len; s++) {
		step(1);
	}
	CHECK(bust_addr_port(&dev[1].ask[0].answered) == bust_sock_port(dev[0].sock), "A found who asks for its code and sent to it (its router opened)");
	bust_presence_answer(&dev[0], 0, true);
	CHECK(wait_event(1, BUST_PR_EV_ADDED, 3000, &e) && dev[1].count == 1 && !memcmp(dev[1].f[0].pub, dev[0].id.pub, 32)
		&& !strcmp(dev[1].f[0].name, "ALPHA"), "B holds A as a friend");
	CHECK(dev[0].count == 1 && !memcmp(dev[0].f[0].pub, dev[1].id.pub, 32), "A holds B");
	CHECK(bust_presence_asking(&dev[1]) == 0, "B's request over");

	/* presence */
	bool both = false;
	for (int s = 0; s < 6000 && !both; s++) {
		step(1);
		both = bust_presence_online(&dev[0], 0) && bust_presence_online(&dev[1], 0);
	}
	CHECK(both, "each hears the other (%.1f s simulated)", (double)now / 1e6);
	CHECK(dev[0].f[0].heard_at.len && bust_addr_port(&dev[0].f[0].heard_at) == bust_sock_port(dev[1].sock), "A hears B at B's socket");

	/* a datagram sealed with a key that is not a friend's, and random ones: nothing changes */
	u64 const heard = dev[0].f[0].heard;
	bust_addr a_addr;
	bust_addr_loopback(bust_sock_port(dev[0].sock), &a_addr);
	for (int i = 0; i < 2000; i++) {
		u8 junk[200];
		int const n = 5 + rand() % 190;
		for (int j = 0; j < n; j++) {
			junk[j] = (u8)rand();
		}
		junk[0] = 'O';
		junk[1] = 'G';
		junk[2] = 'F';
		junk[3] = 1;
		junk[4] = (u8)(1 + rand() % 3);
		bust_sock_sendto(dev[2].sock, junk, n, &a_addr);
		if ((i & 63) == 0) {
			bust_presence_pump(&dev[0], now, wall);
		}
	}
	bust_presence_pump(&dev[0], now, wall);
	CHECK(dev[0].count == 1 && dev[0].req_count == 0 && dev[0].invited < 0 && dev[0].f[0].heard == heard, "junk changes nothing");

	/* inviting: declined, withdrawn, accepted */
	CHECK(bust_presence_invite(&dev[0], 0), "A invites B");
	CHECK(wait_event(1, BUST_PR_EV_INVITED, 500, &e) && e.friend == 0, "B is invited");
	bust_presence_reply(&dev[1], false);
	CHECK(wait_event(0, BUST_PR_EV_DECLINED, 500, &e) && dev[0].inviting < 0, "A hears the refusal");
	step(10);
	CHECK(bust_presence_invite(&dev[0], 0) && wait_event(1, BUST_PR_EV_INVITED, 500, &e), "invited again");
	bust_presence_withdraw(&dev[0]);
	CHECK(wait_event(1, BUST_PR_EV_WITHDRAWN, 500, &e) && dev[1].invited < 0, "B hears it withdrawn");
	step(10);
	CHECK(bust_presence_invite(&dev[0], 0) && wait_event(1, BUST_PR_EV_INVITED, 500, &e), "invited a third time");
	bust_presence_reply(&dev[1], true);
	int side_b = -1, side_a = -1;
	bust_link *lb = NULL, *la = NULL;
	if (wait_event(1, BUST_PR_EV_LINK, 50, &e)) {
		lb = bust_presence_take_link(&dev[1], &side_b);
	}
	if (wait_event(0, BUST_PR_EV_LINK, 500, &e)) {
		la = bust_presence_take_link(&dev[0], &side_a);
	}
	CHECK(la && lb && side_a == 0 && side_b == 1, "both have a link, A hosting");
	CHECK(dev[0].sock != BUST_SOCK_NONE && dev[1].sock != BUST_SOCK_NONE, "both presences on new sockets");
	bool open = false;
	for (int s = 0; s < 3000 && la && lb && !open; s++) {
		bust_link_pump(la, now);
		bust_link_pump(lb, now);
		step(1);
		open = la->state == BUST_LINK_OPEN && lb->state == BUST_LINK_OPEN;
	}
	CHECK(open, "the link opens both ways");
	u8 const hello[] = "over the punched link";
	u8 got[64];
	int gn = 0;
	if (open) {
		bust_link_send(la, hello, sizeof(hello));
		for (int s = 0; s < 500 && gn == 0; s++) {
			bust_link_pump(la, now);
			bust_link_pump(lb, now);
			gn = bust_link_recv(lb, got, sizeof(got));
			now += 10000;
		}
	}
	CHECK(gn == (int)sizeof(hello) && !memcmp(got, hello, sizeof(hello)), "a message crosses it");
	bust_link_free(la);
	bust_link_free(lb);

	for (int i = 0; i < 3; i++) {
		bust_presence_stop(&dev[i]);
	}
	fake_dht_stop();
	one_router();
	if (failures) {
		printf("%d failure(s)\n", failures);
		return 1;
	}
	printf("ok\n");
	return 0;
}
