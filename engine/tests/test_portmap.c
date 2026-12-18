/* test_portmap.c — a port forwarded by a router that speaks PCP, NAT-PMP, both or neither (net/portmap.h).
 *
 * A fake gateway on the loopback, on a thread: the mapping is made, keeps its nonce when renewed, is given another port
 * when the one asked for is taken, is removed with a lifetime of 0; an older router answers PCP with its own version and
 * is asked by NAT-PMP; a refusal says so; a silent gateway gives up; an answer for another mapping is not taken.
 */
#include <pthread.h>
#include <stdio.h>
#include <string.h>

#include "../src/net/portmap.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

typedef enum { PCP, PMP, PCP_REFUSES, PMP_REFUSES, SILENT, WRONG_NONCE } kind;
static struct {
	bust_sock sock;
	bust_addr addr;
	kind k;
	u16 give;                  /* the outside port given */
	int adds, dels, other_nonce;
	u8 nonce[12];
	u32 lease;
	volatile bool quit;
} r;

static u16 r16(u8 const *const p) { return (u16)(p[0] << 8 | p[1]); }

static void *router(void *const arg)
{
	(void)arg;
	while (!r.quit) {
		u8 q[1100], a[60];
		bust_addr from;
		int const n = bust_sock_recvfrom(r.sock, q, sizeof(q), &from);
		if (n < 2) {
			struct timespec const t = { 0, 1000000 };
			nanosleep(&t, NULL);
			continue;
		}
		memset(a, 0, sizeof(a));
		if (r.k == SILENT) {
			continue;
		}
		bool const pcp = q[0] == 2;
		if (pcp && (r.k == PMP || r.k == PMP_REFUSES)) {   /* NAT-PMP's answer to a version it does not know */
			a[1] = 0x80 | q[1];
			a[3] = 1;
			bust_sock_sendto(r.sock, a, 8, &from);
			continue;
		}
		if (pcp) {
			u32 const lease = (u32)r16(q + 4) << 16 | r16(q + 6);
			r.lease = lease;
			r.adds += lease != 0;
			r.dels += lease == 0;
			r.other_nonce += r.adds + r.dels > 1 && memcmp(r.nonce, q + 24, 12) != 0;
			memcpy(r.nonce, q + 24, 12);
			a[0] = 2;
			a[1] = 0x81;
			a[3] = r.k == PCP_REFUSES ? 2 : 0;   /* not authorized */
			memcpy(a + 24, q + 24, 18);
			a[24] ^= r.k == WRONG_NONCE;
			a[42] = (u8)(r.give >> 8);
			a[43] = (u8)r.give;
			static u8 const wan[16] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff, 203, 0, 113, 7 };
			memcpy(a + 44, wan, 16);
			bust_sock_sendto(r.sock, a, 60, &from);
		} else if (r.k == WRONG_NONCE) {
			continue;   /* only PCP's answer is looked at */
		} else if (q[1] == 0) {
			static u8 const wan[12] = { 0, 128, 0, 0, 0, 0, 0, 9, 203, 0, 113, 8 };
			bust_sock_sendto(r.sock, wan, 12, &from);
		} else if (n == 12) {
			r.lease = (u32)r16(q + 8) << 16 | r16(q + 10);
			r.adds += r.lease != 0;
			r.dels += r.lease == 0;
			a[1] = 129;
			a[3] = r.k == PMP_REFUSES ? 2 : 0;
			memcpy(a + 8, q + 4, 2);
			a[10] = (u8)(r.give >> 8);
			a[11] = (u8)r.give;
			bust_sock_sendto(r.sock, a, 16, &from);
		}
	}
	return NULL;
}

static void as(kind const k, u16 const give)
{
	r.k = k;
	r.give = give;
	r.adds = r.dels = r.other_nonce = 0;
}

int main(void)
{
	r.sock = bust_sock_udp(AF_INET, 0);
	bust_addr_loopback(bust_sock_port(r.sock), &r.addr);
	pthread_t t;
	if (r.sock == BUST_SOCK_NONE || pthread_create(&t, NULL, router, NULL) != 0) {
		printf("no socket\n");
		return 1;
	}
	bust_portmap pm;
	char why[128];

	memset(&pm, 0, sizeof(pm));
	as(PCP, 40000);
	CHECK(bust_portmap_ask(&pm, &r.addr, 40000, 3600, why, sizeof(why)) && pm.way == BUST_PORTMAP_PCP && pm.ext == 40000, "PCP maps the port");
	CHECK(!strcmp(pm.wan, "203.0.113.7") && !strcmp(pm.lan, "127.0.0.1") && r.lease == 3600, "its address %s, this device's %s, %u s", pm.wan, pm.lan, r.lease);
	CHECK(bust_portmap_ask(&pm, &r.addr, 40000, 3600, why, sizeof(why)) && r.adds == 2 && !r.other_nonce, "renewed as the same mapping");
	bust_portmap_remove(&pm);
	CHECK(r.dels == 1 && !r.other_nonce && pm.way == BUST_PORTMAP_NONE, "removed as the same mapping");
	bust_portmap_remove(&pm);
	CHECK(r.dels == 1, "nothing left to remove");

	as(PCP, 51234);
	CHECK(bust_portmap_ask(&pm, &r.addr, 40000, 3600, why, sizeof(why)) && pm.ext == 51234 && pm.port == 40000, "another port outside");
	bust_portmap_remove(&pm);

	as(PMP, 40001);
	CHECK(bust_portmap_ask(&pm, &r.addr, 40001, 3600, why, sizeof(why)) && pm.way == BUST_PORTMAP_NATPMP && pm.ext == 40001, "NAT-PMP maps the port");
	CHECK(!strcmp(pm.wan, "203.0.113.8"), "and says its address (%s)", pm.wan);
	bust_portmap_remove(&pm);
	CHECK(r.dels == 1 && r.lease == 0, "removed");

	as(PCP_REFUSES, 1);
	CHECK(!bust_portmap_ask(&pm, &r.addr, 40002, 3600, why, sizeof(why)) && strstr(why, "PCP: 2"), "a PCP refusal (%s)", why);
	as(PMP_REFUSES, 1);
	CHECK(!bust_portmap_ask(&pm, &r.addr, 40002, 3600, why, sizeof(why)) && strstr(why, "NAT-PMP: 2"), "a NAT-PMP refusal (%s)", why);
	as(WRONG_NONCE, 40003);
	CHECK(!bust_portmap_ask(&pm, &r.addr, 40003, 3600, why, sizeof(why)), "an answer for another mapping is not taken");
	as(SILENT, 1);
	CHECK(!bust_portmap_ask(&pm, &r.addr, 40004, 3600, why, sizeof(why)) && pm.way == BUST_PORTMAP_NONE, "a silent router (%s)", why);

	char gw[48];
	bool const known = bust_net_gateway(gw, sizeof(gw));
	bust_addr a;
	CHECK(!known || bust_addr_parse(gw, 5351, &a), "the gateway is an address");
	printf("this machine's gateway: %s\n", known ? "known" : "none");

	r.quit = true;
	pthread_join(t, NULL);
	bust_sock_close(r.sock);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
