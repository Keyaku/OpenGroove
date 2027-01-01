/* dht.c — a read-only client of the BitTorrent Mainline DHT (BEP 5, 32, 42, 43). */
#include "dht.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "crypto.h"

#ifndef _WIN32
#include <arpa/inet.h>
#endif

enum { MAX_DEPTH = 16, PACKET = 1500 };

/* --- bencode, read --- */

static u8 const *benc_skip_depth(u8 const *p, u8 const *const end, int const depth)
{
	if (!p || p >= end || depth > MAX_DEPTH) {
		return NULL;
	}
	if (*p == 'i') {
		p++;
		if (p < end && *p == '-') {
			p++;
		}
		u8 const *const digits = p;
		while (p < end && *p >= '0' && *p <= '9') {
			p++;
		}
		return p > digits && p < end && *p == 'e' ? p + 1 : NULL;
	}
	if (*p == 'l' || *p == 'd') {
		bool const dict = *p == 'd';
		p++;
		while (p < end && *p != 'e') {
			if (dict && !(*p >= '0' && *p <= '9')) {
				return NULL;   /* a dictionary's keys are strings */
			}
			p = benc_skip_depth(p, end, depth + 1);
			if (dict) {
				p = benc_skip_depth(p, end, depth + 1);
			}
			if (!p) {
				return NULL;
			}
		}
		return p < end ? p + 1 : NULL;
	}
	u8 const *s;
	int len;
	if (!bust_benc_str(p, end, &s, &len)) {
		return NULL;
	}
	return s + len;
}

u8 const *bust_benc_skip(u8 const *const p, u8 const *const end) { return benc_skip_depth(p, end, 0); }

bool bust_benc_str(u8 const *p, u8 const *const end, u8 const **const s, int *const len)
{
	if (!p || p >= end || *p < '0' || *p > '9') {
		return false;
	}
	long n = 0;
	while (p < end && *p >= '0' && *p <= '9') {
		n = n * 10 + (*p - '0');
		if (n > 65536) {
			return false;
		}
		p++;
	}
	if (p >= end || *p != ':' || end - (p + 1) < n) {
		return false;
	}
	*s = p + 1;
	*len = (int)n;
	return true;
}

bool bust_benc_int(u8 const *p, u8 const *const end, long long *const v)
{
	if (!p || p >= end || *p != 'i') {
		return false;
	}
	p++;
	bool neg = false;
	if (p < end && *p == '-') {
		neg = true;
		p++;
	}
	long long n = 0;
	int digits = 0;
	while (p < end && *p >= '0' && *p <= '9' && digits < 18) {
		n = n * 10 + (*p - '0');
		p++;
		digits++;
	}
	if (!digits || p >= end || *p != 'e') {
		return false;
	}
	*v = neg ? -n : n;
	return true;
}

u8 const *bust_benc_get(u8 const *dict, u8 const *const end, char const *const key)
{
	if (!dict || dict >= end || *dict != 'd') {
		return NULL;
	}
	size_t const klen = strlen(key);
	u8 const *p = dict + 1;
	while (p < end && *p != 'e') {
		u8 const *k;
		int kn;
		if (!bust_benc_str(p, end, &k, &kn)) {
			return NULL;
		}
		u8 const *const value = k + kn;
		if ((size_t)kn == klen && memcmp(k, key, klen) == 0) {
			return value < end ? value : NULL;
		}
		p = bust_benc_skip(value, end);
	}
	return NULL;
}

/* --- bencode, written: a buffer filled in order (the keys of a dictionary sorted by the caller) --- */

typedef struct {
	u8 *p;
	int n, cap;
	bool bad;
} wbuf;

static void put(wbuf *const w, void const *const b, int const n)
{
	if (w->bad || w->n + n > w->cap) {
		w->bad = true;
		return;
	}
	memcpy(w->p + w->n, b, (size_t)n);
	w->n += n;
}
static void put_raw(wbuf *const w, char const *const s) { put(w, s, (int)strlen(s)); }
static void put_bytes(wbuf *const w, void const *const b, int const n)
{
	char len[16];
	snprintf(len, sizeof(len), "%d:", n);
	put_raw(w, len);
	put(w, b, n);
}
static void put_str(wbuf *const w, char const *const s) { put_bytes(w, s, (int)strlen(s)); }
static void put_int(wbuf *const w, long long const v)
{
	char t[32];
	snprintf(t, sizeof(t), "i%llde", v);
	put_raw(w, t);
}

/* --- nodes --- */

static int closer(u8 const key[BUST_DHT_ID], u8 const a[BUST_DHT_ID], u8 const b[BUST_DHT_ID])
{
	for (int i = 0; i < BUST_DHT_ID; i++) {
		u8 const x = a[i] ^ key[i], y = b[i] ^ key[i];
		if (x != y) {
			return x < y ? -1 : 1;
		}
	}
	return 0;
}

static bool sendable(bust_dht const *const d, bust_addr const *const a)
{
	if (a->sa.ss_family == AF_INET6) {
		if (!d->v6) {
			return false;
		}
		/* an IPv4-mapped address is IPv4 */
		return true;
	}
	return a->sa.ss_family == AF_INET;
}

/* Addresses a DHT should never be told to reach: none, the unspecified one, a port of 0. */
static bool usable(bust_addr const *const a)
{
	if (bust_addr_port(a) == 0) {
		return false;
	}
	u8 packed[19];
	int const n = bust_addr_pack(a, packed);
	for (int i = 1; i < n - 2; i++) {
		if (packed[i]) {
			return true;
		}
	}
	return false;
}

void bust_dht_free(bust_dht *const d)
{
	bust_free(d->pool);
	bust_free(d->look);
	memset(d, 0, sizeof(*d));
}

bool bust_dht_init(bust_dht *const d, bust_sock const sock, bool const v6)
{
	memset(d, 0, sizeof(*d));
	d->pool = bust_calloc(BUST_DHT_POOL, sizeof(*d->pool));
	d->look = bust_calloc(BUST_DHT_LOOKUPS, sizeof(*d->look));
	if (!d->pool || !d->look) {
		bust_dht_free(d); return false;
	}
	d->sock = sock;
	d->v6 = v6;
	if (!bust_net_random(d->id, sizeof(d->id))) {
		for (int i = 0; i < BUST_DHT_ID; i++) {
			d->id[i] = (u8)(rand() >> 3);
		}
	}
	bust_net_random(&d->next_tid, sizeof(d->next_tid));
	return true;
}

void bust_dht_rebind(bust_dht *const d, bust_sock const sock, bool const v6)
{
	d->sock = sock;
	d->v6 = v6;
	for (int i = 0; i < BUST_DHT_LOOKUPS; i++) {   /* the queries in flight went out from the old socket: ask again */
		bust_dht_lookup *const l = &d->look[i];
		for (int j = 0; j < l->count; j++) {
			if (l->c[j].state == 1) {
				l->c[j].state = 0;
			}
		}
	}
}

void bust_dht_add_boot(bust_dht *const d, bust_addr const *const a)
{
	if (d->boot_count < BUST_DHT_BOOT && usable(a)) {
		d->boot[d->boot_count++] = *a;
	}
}

void bust_dht_add_node(bust_dht *const d, u8 const id[BUST_DHT_ID], bust_addr const *const a, u64 const seen)
{
	if (!usable(a)) {
		return;
	}
	for (int i = 0; i < d->pool_count; i++) {
		if (bust_addr_equal(&d->pool[i].addr, a)) {
			memcpy(d->pool[i].id, id, BUST_DHT_ID);
			if (seen > d->pool[i].seen) {
				d->pool[i].seen = seen;
			}
			return;
		}
	}
	int at = d->pool_count;
	if (at == BUST_DHT_POOL) {   /* full: the node heard from longest ago goes */
		at = 0;
		for (int i = 1; i < d->pool_count; i++) {
			if (d->pool[i].seen < d->pool[at].seen) {
				at = i;
			}
		}
	} else {
		d->pool_count++;
	}
	memcpy(d->pool[at].id, id, BUST_DHT_ID);
	d->pool[at].addr = *a;
	d->pool[at].seen = seen;
}

int bust_dht_save(bust_dht const *const d, char *const out, int const cap)
{
	int n = snprintf(out, (size_t)cap, "OGD1\n");
	for (int i = 0; i < d->pool_count && n < cap; i++) {
		if (!d->pool[i].seen) {
			continue;   /* only nodes that answered this run */
		}
		char hex[BUST_DHT_ID * 2 + 1];
		for (int j = 0; j < BUST_DHT_ID; j++) {
			snprintf(hex + j * 2, 3, "%02x", d->pool[i].id[j]);
		}
		char addr[64];
		bust_addr_text(&d->pool[i].addr, addr, sizeof(addr));
		n += snprintf(out + n, (size_t)(cap - n), "%s %s\n", hex, addr);
	}
	return n < cap ? n : cap - 1;
}

static int hexval(char const c)
{
	return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

void bust_dht_load(bust_dht *const d, char const *text)
{
	if (!text || strncmp(text, "OGD1\n", 5) != 0) {
		return;
	}
	text += 5;
	while (*text) {
		char const *const eol = strchr(text, '\n');
		size_t const len = eol ? (size_t)(eol - text) : strlen(text);
		if (len > BUST_DHT_ID * 2 + 1 && len < 128 && text[BUST_DHT_ID * 2] == ' ') {
			u8 id[BUST_DHT_ID];
			bool ok = true;
			for (int j = 0; j < BUST_DHT_ID && ok; j++) {
				int const hi = hexval(text[j * 2]), lo = hexval(text[j * 2 + 1]);
				ok = hi >= 0 && lo >= 0;
				id[j] = (u8)(hi << 4 | lo);
			}
			char addr[128];
			memcpy(addr, text + BUST_DHT_ID * 2 + 1, len - BUST_DHT_ID * 2 - 1);
			addr[len - BUST_DHT_ID * 2 - 1] = 0;
			bust_addr a;
			/* numeric addresses only (the file is this client's own): no name lookup */
			if (ok && (addr[0] == '[' || (addr[0] >= '0' && addr[0] <= '9')) && bust_addr_parse(addr, 0, &a)) {
				bust_dht_add_node(d, id, &a, 0);
			}
		}
		text += len + (eol ? 1 : 0);
	}
}

/* --- queries --- */

static void send_query(bust_dht *const d, bust_dht_lookup const *const l, bust_dht_cand *const c, bool const announce)
{
	u8 buf[PACKET];
	wbuf w = { buf, 0, sizeof(buf), false };
	c->tid = d->next_tid++;
	u8 tid[2] = { (u8)(c->tid >> 8), (u8)c->tid };
	put_raw(&w, "d1:ad");
	put_str(&w, "id");
	put_bytes(&w, d->id, BUST_DHT_ID);
	if (announce) {
		put_str(&w, "implied_port");
		put_int(&w, l->port ? 0 : 1);
		put_str(&w, "info_hash");
		put_bytes(&w, l->key, BUST_DHT_ID);
		put_str(&w, "port");
		put_int(&w, l->port ? l->port : 1);
		put_str(&w, "token");
		put_bytes(&w, c->token, c->token_len);
	} else {
		put_str(&w, "info_hash");
		put_bytes(&w, l->key, BUST_DHT_ID);
		put_str(&w, "want");
		put_raw(&w, d->v6 ? "l2:n42:n6e" : "l2:n4e");
	}
	put_raw(&w, "e");
	put_str(&w, "q");
	put_str(&w, announce ? "announce_peer" : "get_peers");
	put_str(&w, "ro");
	put_int(&w, 1);
	put_str(&w, "t");
	put_bytes(&w, tid, 2);
	put_str(&w, "y");
	put_str(&w, "q");
	put_raw(&w, "e");
	if (w.bad) {
		return;
	}
	c->sent = d->now;
	d->queries++;
	if (bust_sock_sendto(d->sock, buf, w.n, &c->addr) < 0 && !announce) {
		c->state = 3;   /* unreachable (no route: an IPv6 node on an IPv4-only line) */
	}
}

/* A node into a lookup's list, nearest first; the list's farthest unasked one makes room. */
static void cand_add(bust_dht_lookup *const l, u8 const *const id, bust_addr const *const a)
{
	for (int i = 0; i < l->count; i++) {
		if (bust_addr_equal(&l->c[i].addr, a)) {
			return;
		}
	}
	bust_dht_cand nc;
	memset(&nc, 0, sizeof(nc));
	nc.addr = *a;
	if (id) {
		memcpy(nc.id, id, BUST_DHT_ID);
		nc.id_known = true;
	} else {
		for (int i = 0; i < BUST_DHT_ID; i++) {
			nc.id[i] = (u8)~l->key[i];   /* unknown: sorted last */
		}
	}
	int at = l->count;
	while (at > 0 && closer(l->key, nc.id, l->c[at - 1].id) < 0) {
		at--;
	}
	if (l->count == BUST_DHT_CANDS) {
		if (at == BUST_DHT_CANDS) {
			return;
		}
		int drop = BUST_DHT_CANDS - 1;   /* the farthest not under way */
		while (drop >= at && l->c[drop].state == 1) {
			drop--;
		}
		if (drop < at) {
			return;
		}
		memmove(&l->c[drop], &l->c[drop + 1], sizeof(l->c[0]) * (size_t)(l->count - drop - 1));
		l->count--;
	}
	memmove(&l->c[at + 1], &l->c[at], sizeof(l->c[0]) * (size_t)(l->count - at));
	l->c[at] = nc;
	l->count++;
}

static void cand_resort(bust_dht_lookup *const l, int const i)
{
	bust_dht_cand const c = l->c[i];
	memmove(&l->c[i], &l->c[i + 1], sizeof(l->c[0]) * (size_t)(l->count - i - 1));
	l->count--;
	int at = l->count;
	while (at > 0 && closer(l->key, c.id, l->c[at - 1].id) < 0) {
		at--;
	}
	memmove(&l->c[at + 1], &l->c[at], sizeof(l->c[0]) * (size_t)(l->count - at));
	l->c[at] = c;
	l->count++;
}

int bust_dht_start(bust_dht *const d, u8 const key[BUST_DHT_ID], bool const announce, u16 const port, u64 const now_us)
{
	int slot = -1;
	for (int i = 0; i < BUST_DHT_LOOKUPS; i++) {
		if (!d->look[i].on) {
			slot = i;
			break;
		}
	}
	if (slot < 0) {
		return -1;
	}
	bust_dht_lookup *const l = &d->look[slot];
	memset(l, 0, sizeof(*l));
	l->on = true;
	memcpy(l->key, key, BUST_DHT_ID);
	l->announce = announce;
	l->port = port;
	l->started = now_us;
	for (int i = 0; i < d->pool_count; i++) {
		if (sendable(d, &d->pool[i].addr)) {
			cand_add(l, d->pool[i].id, &d->pool[i].addr);
		}
	}
	for (int i = 0; i < d->boot_count; i++) {
		if (sendable(d, &d->boot[i])) {
			cand_add(l, NULL, &d->boot[i]);
		}
	}
	return slot;
}

void bust_dht_stop(bust_dht *const d, int const slot)
{
	if (d->look && slot >= 0 && slot < BUST_DHT_LOOKUPS) {
		d->look[slot].on = false;
	}
}

bool bust_dht_done(bust_dht const *const d, int const slot)
{
	return !d->look || slot < 0 || slot >= BUST_DHT_LOOKUPS || !d->look[slot].on || d->look[slot].done;
}

int bust_dht_peers(bust_dht const *const d, int const slot, bust_addr *const out, int const max)
{
	if (!d->look || slot < 0 || slot >= BUST_DHT_LOOKUPS || !d->look[slot].on) {
		return 0;
	}
	bust_dht_lookup const *const l = &d->look[slot];
	int const n = l->peer_count < max ? l->peer_count : max;
	memcpy(out, l->peer, sizeof(out[0]) * (size_t)n);
	return n;
}

bool bust_dht_external(bust_dht const *const d, bool const v6, bust_addr *const out)
{
	if (!d->external_on[v6]) {
		return false;
	}
	*out = d->external[v6];
	return true;
}

/* The compact forms: 4 + 2 or 16 + 2 bytes, the port big-endian. */
static bool compact_addr(u8 const *const b, int const n, bust_addr *const out)
{
	u8 packed[19];
	if (n == 6) {
		packed[0] = 4;
		memcpy(packed + 1, b, 6);
		return bust_addr_unpack(packed, 7, out) == 7;
	}
	if (n == 18) {
		packed[0] = 6;
		memcpy(packed + 1, b, 18);
		return bust_addr_unpack(packed, 19, out) == 19;
	}
	return false;
}

static void take_nodes(bust_dht *const d, bust_dht_lookup *const l, u8 const *const r, u8 const *const end, char const *const key, int const ip)
{
	u8 const *s;
	int n;
	if (!bust_benc_str(bust_benc_get(r, end, key), end, &s, &n)) {
		return;
	}
	int const each = BUST_DHT_ID + ip + 2;
	for (int i = 0; i + each <= n; i += each) {
		bust_addr a;
		if (compact_addr(s + i + BUST_DHT_ID, ip + 2, &a) && usable(&a) && sendable(d, &a)) {
			cand_add(l, s + i, &a);
		}
	}
}

static void take_values(bust_dht_lookup *const l, u8 const *const r, u8 const *const end)
{
	u8 const *p = bust_benc_get(r, end, "values");
	if (!p || *p != 'l') {
		return;
	}
	p++;
	while (p && p < end && *p != 'e') {
		u8 const *s;
		int n;
		if (!bust_benc_str(p, end, &s, &n)) {
			return;
		}
		bust_addr a;
		if (compact_addr(s, n, &a) && usable(&a)) {
			bool seen = false;
			for (int i = 0; i < l->peer_count && !seen; i++) {
				seen = bust_addr_equal(&l->peer[i], &a);
			}
			if (!seen && l->peer_count < BUST_DHT_PEERS) {
				l->peer[l->peer_count++] = a;
			}
		}
		p = s + n;
	}
}

bool bust_dht_feed(bust_dht *const d, u8 const *const buf, int const len, bust_addr const *const from, u64 const now_us)
{
	if (len < 2 || buf[0] != 'd') {
		return false;
	}
	d->now = now_us;
	u8 const *const end = buf + len;
	if (!bust_benc_skip(buf, end)) {
		return true;   /* malformed: the DHT's, dropped */
	}
	u8 const *ys;
	int yn;
	if (!bust_benc_str(bust_benc_get(buf, end, "y"), end, &ys, &yn) || yn != 1 || ys[0] != 'r') {
		return true;   /* a query (read-only: unanswered) or an error */
	}
	u8 const *ts;
	int tn;
	if (!bust_benc_str(bust_benc_get(buf, end, "t"), end, &ts, &tn) || tn != 2) {
		return true;
	}
	u16 const tid = (u16)(ts[0] << 8 | ts[1]);
	u8 const *const r = bust_benc_get(buf, end, "r");
	if (!r || *r != 'd') {
		return true;
	}
	u8 const *ids;
	int idn;
	if (!bust_benc_str(bust_benc_get(r, end, "id"), end, &ids, &idn) || idn != BUST_DHT_ID) {
		return true;
	}
	for (int li = 0; li < BUST_DHT_LOOKUPS; li++) {
		bust_dht_lookup *const l = &d->look[li];
		if (!l->on) {
			continue;
		}
		for (int i = 0; i < l->count; i++) {
			bust_dht_cand *const c = &l->c[i];
			if (c->state != 1 && !(c->state == 2 && l->done) ) {
				continue;
			}
			if (c->tid != tid || !bust_addr_equal(&c->addr, from)) {
				continue;
			}
			d->answers++;
			bust_dht_add_node(d, ids, from, now_us);
			u8 const *ip;
			int ipn;
			if (bust_benc_str(bust_benc_get(buf, end, "ip"), end, &ip, &ipn)) {
				bust_addr ext;
				if (compact_addr(ip, ipn, &ext) && usable(&ext)) {
					d->external[ipn == 18] = ext;
					d->external_on[ipn == 18] = true;
				}
			}
			if (c->state == 2) {
				return true;   /* an announce's answer */
			}
			c->state = 2;
			u8 const *tok;
			int tokn;
			if (bust_benc_str(bust_benc_get(r, end, "token"), end, &tok, &tokn) && tokn > 0 && tokn <= BUST_DHT_TOKEN) {
				memcpy(c->token, tok, (size_t)tokn);
				c->token_len = (u8)tokn;
			}
			take_values(l, r, end);
			bool const known = c->id_known;
			memcpy(c->id, ids, BUST_DHT_ID);
			c->id_known = true;
			if (!known) {
				cand_resort(l, i);
			}
			take_nodes(d, l, r, end, "nodes", 4);
			if (d->v6) {
				take_nodes(d, l, r, end, "nodes6", 16);
			}
			return true;
		}
	}
	return true;
}

void bust_dht_pump(bust_dht *const d, u64 const now_us)
{
	d->now = now_us;
	for (int li = 0; li < BUST_DHT_LOOKUPS; li++) {
		bust_dht_lookup *const l = &d->look[li];
		if (!l->on || l->done) {
			continue;
		}
		int flying = 0;
		for (int i = 0; i < l->count; i++) {
			bust_dht_cand *const c = &l->c[i];
			if (c->state == 1 && now_us - c->sent > BUST_DHT_QUERY_US) {
				c->state = 3;
			}
			flying += c->state == 1;
		}
		/* the walk: the nearest not yet asked among the nearest K that have not failed */
		int live = 0, waiting = 0;
		for (int i = 0; i < l->count && live < BUST_DHT_K; i++) {
			bust_dht_cand *const c = &l->c[i];
			if (c->state == 3) {
				continue;
			}
			live++;
			if (c->state == 0 && flying < BUST_DHT_ALPHA) {
				c->state = 1;
				send_query(d, l, c, false);
				flying += c->state == 1;
			}
			waiting += c->state != 2;
		}
		bool const ended = (waiting == 0 && flying == 0) || now_us - l->started > BUST_DHT_LOOKUP_US;
		if (!ended) {
			continue;
		}
		l->done = true;
		if (l->announce) {
			int sent = 0;
			for (int i = 0; i < l->count && sent < BUST_DHT_K; i++) {
				bust_dht_cand *const c = &l->c[i];
				if (c->state == 2 && c->token_len) {
					send_query(d, l, c, true);
					sent++;
				}
			}
			l->announced = sent;
		}
	}
}
