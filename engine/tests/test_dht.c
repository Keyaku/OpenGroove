/* test_dht.c — the DHT client (net/dht.h) against a small DHT of its own on the loopback.
 *
 * Six fake nodes, each on its own UDP port, answer get_peers (their token, the addresses announced under the key, every
 * other node as compact nodes, the asker's address as BEP 42's "ip") and announce_peer (the token checked, the port
 * implied). Device A announces itself under a key; device B looks the key up and finds A's address, announcing itself
 * too; A looks again and finds B. Both learn their own address as the nodes saw it. Another key finds nothing. The pool
 * saved as text and loaded back keeps the nodes. Bencode: a dictionary's values found, malformed and truncated input
 * refused, and the client fed thousands of random and cut datagrams without a fault.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/net/dht.h"
#include "fake_dht.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); fflush(stdout); failures++; } \
} while (0)

typedef struct {
	bust_sock sock;
	bust_dht d;
	u16 port;
} device;

static void step(device *const dev, int const ndev, u64 const now)
{
	u8 buf[1500];
	bust_addr from;
	fake_dht_step();
	for (int i = 0; i < ndev; i++) {
		int n;
		while ((n = bust_sock_recvfrom(dev[i].sock, buf, sizeof(buf), &from)) > 0) {
			bust_dht_feed(&dev[i].d, buf, n, &from, now);
		}
		bust_dht_pump(&dev[i].d, now);
	}
}

/* Runs until the lookup is done (simulated time: the loopback answers within the step). */
static bool run(device *const dev, int const ndev, int const who, int const slot, u64 *const now)
{
	for (int i = 0; i < 4000; i++) {
		step(dev, ndev, *now);
		if (bust_dht_done(&dev[who].d, slot)) {
			for (int j = 0; j < 20; j++) {   /* the announces' answers */
				step(dev, ndev, *now);
			}
			return true;
		}
		*now += 1000;   /* loopback datagrams are there at the next read: simulated time only */
	}
	return false;
}

static bool has_port(bust_addr const *const a, int const n, u16 const port)
{
	for (int i = 0; i < n; i++) {
		if (bust_addr_port(&a[i]) == port) {
			return true;
		}
	}
	return false;
}

static void bencode_checks(void)
{
	u8 const ok[] = "d1:ad2:id3:abc5:valuei-42ee1:q4:ping1:t2:xy1:y1:qe";
	u8 const *const end = ok + sizeof(ok) - 1;
	CHECK(bust_benc_skip(ok, end) == end, "a whole message skipped to its end");
	u8 const *const a = bust_benc_get(ok, end, "a");
	u8 const *s;
	int n;
	long long v = 0;
	CHECK(a && bust_benc_str(bust_benc_get(a, end, "id"), end, &s, &n) && n == 3 && !memcmp(s, "abc", 3), "a nested string");
	CHECK(bust_benc_int(bust_benc_get(a, end, "value"), end, &v) && v == -42, "a nested integer");
	CHECK(!bust_benc_get(ok, end, "zz"), "a missing key");
	for (size_t cut = 0; cut + 1 < sizeof(ok) - 1; cut++) {
		CHECK(bust_benc_skip(ok, ok + cut) == NULL, "cut at %zu refused", cut);
	}
	u8 const bad1[] = "d3:abci1e";           /* unterminated */
	u8 const bad2[] = "di1ei2ee";            /* a key that is not a string */
	u8 const bad3[] = "9999999:x";           /* a length past the end */
	u8 const bad4[] = "ie";                  /* an integer without digits */
	CHECK(!bust_benc_skip(bad1, bad1 + sizeof(bad1) - 1) && !bust_benc_skip(bad2, bad2 + sizeof(bad2) - 1)
		&& !bust_benc_skip(bad3, bad3 + sizeof(bad3) - 1) && !bust_benc_skip(bad4, bad4 + sizeof(bad4) - 1), "malformed refused");
	u8 deep[64];
	for (int i = 0; i < 32; i++) {
		deep[i] = 'l';
		deep[63 - i] = 'e';
	}
	CHECK(!bust_benc_skip(deep, deep + 64), "nesting past the limit refused");
}

int main(void)
{
	bencode_checks();
	if (!bust_sock_init()) {
		printf("no sockets\n");
		return 1;
	}
	srand(7);
	fake_dht_start();
	device dev[2];
	for (int i = 0; i < 2; i++) {
		dev[i].sock = bust_sock_udp(AF_INET, 0);
		dev[i].port = bust_sock_port(dev[i].sock);
		bust_dht_init(&dev[i].d, dev[i].sock, false);
		bust_addr boot;
		bust_addr_loopback(node[i].port, &boot);   /* each knows one bootstrap node */
		bust_dht_add_boot(&dev[i].d, &boot);
	}
	u8 key[20], other[20];
	for (int j = 0; j < 20; j++) {
		key[j] = (u8)(j * 13 + 1);
		other[j] = (u8)(j * 7 + 99);
	}
	u64 now = 1000000;
	int const sa = bust_dht_start(&dev[0].d, key, true, 0, now);
	CHECK(sa >= 0 && run(dev, 2, 0, sa, &now), "A's lookup ends");
	CHECK(dev[0].d.look[sa].announced >= 1, "A announced (%d)", dev[0].d.look[sa].announced);
	int stored = 0;
	for (int i = 0; i < NODES; i++) {
		stored += node[i].stored;
	}
	CHECK(stored >= 1, "the nodes hold A (%d)", stored);
	int const sb = bust_dht_start(&dev[1].d, key, true, 0, now);
	CHECK(sb >= 0 && run(dev, 2, 1, sb, &now), "B's lookup ends");
	bust_addr found[BUST_DHT_PEERS];
	int nf = bust_dht_peers(&dev[1].d, sb, found, BUST_DHT_PEERS);
	CHECK(has_port(found, nf, dev[0].port), "B finds A's address (%d found)", nf);
	bust_dht_stop(&dev[0].d, sa);
	int const sa2 = bust_dht_start(&dev[0].d, key, false, 0, now);
	CHECK(run(dev, 2, 0, sa2, &now), "A's second lookup ends");
	nf = bust_dht_peers(&dev[0].d, sa2, found, BUST_DHT_PEERS);
	CHECK(has_port(found, nf, dev[1].port), "A finds B's address");
	int const so = bust_dht_start(&dev[0].d, other, false, 0, now);
	CHECK(run(dev, 2, 0, so, &now) && bust_dht_peers(&dev[0].d, so, found, BUST_DHT_PEERS) == 0, "another key finds no one");
	bust_addr ext;
	CHECK(bust_dht_external(&dev[0].d, false, &ext) && bust_addr_port(&ext) == dev[0].port, "A's own address as the nodes saw it");
	CHECK(dev[0].d.pool_count >= NODES - 1, "the pool holds the nodes that answered (%d)", dev[0].d.pool_count);

	static char text[16384];
	int const tn = bust_dht_save(&dev[0].d, text, sizeof(text));
	static bust_dht loaded;
	bust_dht_init(&loaded, BUST_SOCK_NONE, false);
	bust_dht_load(&loaded, text);
	CHECK(tn > 5 && loaded.pool_count == dev[0].d.pool_count, "the pool saved and loaded (%d of %d)", loaded.pool_count, dev[0].d.pool_count);
	bool same = loaded.pool_count > 0;
	for (int i = 0; i < loaded.pool_count && same; i++) {
		same = !memcmp(loaded.pool[i].id, dev[0].d.pool[i].id, 20) && bust_addr_equal(&loaded.pool[i].addr, &dev[0].d.pool[i].addr);
	}
	CHECK(same, "the same nodes, ids and addresses");
	bust_dht_load(&loaded, "not a pool");
	bust_dht_load(&loaded, "OGD1\nzz 1.2.3.4:5\n0123\n");
	bust_dht_free(&loaded);
	bust_dht_stop(&loaded, 0);   /* a slot kept past the client's end */
	CHECK(loaded.pool_count == 0 && bust_dht_done(&loaded, 0) && bust_dht_peers(&loaded, 0, found, BUST_DHT_PEERS) == 0, "freed: empty, its slots done");

	/* random and cut datagrams: never a fault, the lookups unharmed */
	int const sf = bust_dht_start(&dev[1].d, other, false, 0, now);
	bust_addr junk_from;
	bust_addr_loopback(node[0].port, &junk_from);
	u8 junk[600];
	for (int i = 0; i < 20000; i++) {
		int const n = 1 + rand() % (int)sizeof(junk);
		for (int j = 0; j < n; j++) {
			junk[j] = (u8)"d1:ei0123456789lr:tyq"[rand() % 21];
		}
		junk[0] = 'd';
		bust_dht_feed(&dev[1].d, junk, n, &junk_from, now);
	}
	u8 msg[1500];
	u8 *p = msg;
	w_raw(&p, "d2:ip6:abcdef1:rd2:id20:aaaaaaaaaaaaaaaaaaaa5:nodes26:bbbbbbbbbbbbbbbbbbbbcdefgh5:token2:tk6:valuesl6:ABCDEFee1:t2:zz1:y1:re");
	for (int cut = 1; cut < (int)(p - msg); cut++) {
		bust_dht_feed(&dev[1].d, msg, cut, &junk_from, now);
	}
	CHECK(run(dev, 2, 1, sf, &now), "a lookup still ends after the junk");

	fake_dht_stop();
	for (int i = 0; i < 2; i++) {
		bust_sock_close(dev[i].sock);
	}
	if (failures) {
		printf("%d failure(s)\n", failures);
		return 1;
	}
	printf("ok\n");
	return 0;
}
