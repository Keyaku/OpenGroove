/* fake_dht.h — a small DHT of fake nodes on the loopback for the tests (test_dht.c, test_presence.c).
 *
 * Each node, on its own UDP port, answers get_peers (its token "tk", the addresses announced under the key, every other
 * node as compact IPv4 nodes, the asker's address as BEP 42's "ip") and announce_peer (the token checked, the port
 * implied). fake_dht_start opens the nodes; fake_dht_step answers what waits.
 */
#ifndef BUST_TEST_FAKE_DHT_H
#define BUST_TEST_FAKE_DHT_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/net/dht.h"

enum { NODES = 6, STORE = 16 };

typedef struct {
	bust_sock sock;
	u16 port;
	u8 id[20];
	u8 key[STORE][20];
	bust_addr peer[STORE];
	int stored;
	int queries;
} fake_node;

static fake_node node[NODES];

static void w_raw(u8 **const p, char const *const s)
{
	size_t const n = strlen(s);
	memcpy(*p, s, n);
	*p += n;
}
static void w_bytes(u8 **const p, void const *const b, int const n)
{
	char len[16];
	snprintf(len, sizeof(len), "%d:", n);
	w_raw(p, len);
	memcpy(*p, b, (size_t)n);
	*p += n;
}

static void compact(bust_addr const *const a, u8 out[6])
{
	u8 packed[19];
	bust_addr_pack(a, packed);
	memcpy(out, packed + 1, 6);
}

static void fake_answer(fake_node *const f, u8 const *const buf, int const len, bust_addr const *const from)
{
	u8 const *const end = buf + len;
	u8 const *q, *t, *ih;
	int qn, tn, ihn;
	u8 const *const a = bust_benc_get(buf, end, "a");
	if (!bust_benc_str(bust_benc_get(buf, end, "q"), end, &q, &qn) || !bust_benc_str(bust_benc_get(buf, end, "t"), end, &t, &tn)
		|| !a || !bust_benc_str(bust_benc_get(a, end, "info_hash"), end, &ih, &ihn) || ihn != 20) {
		return;
	}
	f->queries++;
	u8 out[1500];
	u8 *p = out;
	u8 me[6];
	compact(from, me);
	w_raw(&p, "d2:ip");
	w_bytes(&p, me, 6);
	w_raw(&p, "1:rd2:id");
	w_bytes(&p, f->id, 20);
	if (qn == 13 && !memcmp(q, "announce_peer", 13)) {
		u8 const *tok;
		int tokn;
		long long implied = 0;
		bust_benc_int(bust_benc_get(a, end, "implied_port"), end, &implied);
		if (bust_benc_str(bust_benc_get(a, end, "token"), end, &tok, &tokn) && tokn == 2 && !memcmp(tok, "tk", 2) && implied == 1
			&& f->stored < STORE) {
			memcpy(f->key[f->stored], ih, 20);
			f->peer[f->stored++] = *from;
		}
	} else {
		u8 nodes[NODES * 26];
		int nn = 0;
		for (int i = 0; i < NODES; i++) {
			if (&node[i] == f) {
				continue;
			}
			memcpy(nodes + nn, node[i].id, 20);
			bust_addr la;
			bust_addr_loopback(node[i].port, &la);
			compact(&la, nodes + nn + 20);
			nn += 26;
		}
		w_raw(&p, "5:nodes");
		w_bytes(&p, nodes, nn);
		w_raw(&p, "5:token");
		w_bytes(&p, "tk", 2);
		int found = 0;
		for (int i = 0; i < f->stored; i++) {
			found += !memcmp(f->key[i], ih, 20);
		}
		if (found) {
			w_raw(&p, "6:valuesl");
			for (int i = 0; i < f->stored; i++) {
				if (!memcmp(f->key[i], ih, 20)) {
					u8 c[6];
					compact(&f->peer[i], c);
					w_bytes(&p, c, 6);
				}
			}
			w_raw(&p, "e");
		}
	}
	w_raw(&p, "e1:t");
	w_bytes(&p, t, tn);
	w_raw(&p, "1:y1:re");
	bust_sock_sendto(f->sock, out, (int)(p - out), from);
}

static void fake_dht_start(void)
{
	for (int i = 0; i < NODES; i++) {
		node[i].sock = bust_sock_udp(AF_INET, 0);
		node[i].port = bust_sock_port(node[i].sock);
		node[i].stored = 0;
		for (int j = 0; j < 20; j++) {
			node[i].id[j] = (u8)rand();
		}
	}
}

static void fake_dht_step(void)
{
	u8 buf[1500];
	bust_addr from;
	for (int i = 0; i < NODES; i++) {
		int n;
		while ((n = bust_sock_recvfrom(node[i].sock, buf, sizeof(buf), &from)) > 0) {
			fake_answer(&node[i], buf, n, &from);
		}
	}
}

static void fake_dht_stop(void)
{
	for (int i = 0; i < NODES; i++) {
		bust_sock_close(node[i].sock);
		node[i].sock = BUST_SOCK_NONE;   /* a step after this reads nobody else's socket */
	}
}

#endif
