/* presence.c — friends on the internet with no server: finding them, asking to be friends, inviting. */
#include "presence.h"

#include <stdio.h>
#include <string.h>

#include "monocypher.h"
#include "udp_link.h"

static char const B32[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";   /* Crockford's: no I, L, O, U */
static char const LINK_HEAD[] = "opengroove://friend/";

enum {
	VERSION = 1,
	T_FRIEND = 1, T_REQUEST, T_ANSWER, T_HERE,   /* the datagram's type, after "OGF" and the version */
	HEAD = 5,
	NAME = BUST_FRIEND_NAME,
	PAYLOAD_MAX = 64,
	PACKET = 1500
};
#define DAY_S 86400u
#define EDGE_S 7200u                  /* within this of midnight the next or last day's key is tried too */
#define FRESH_S 600                   /* a friend's datagram's time: at most this far from this device's */
#define LOOK_FIRST_US 15000000u       /* a friend not found yet: looked up again this often for its first 8 lookups */
#define LOOK_LATER_US 60000000u       /*   then this often */
#define LOOK_FOUND_US 300000000u      /* a friend there: the announce refreshed */
#define CODE_EVERY_US 600000000u      /* this device's code announced again */
#define PING_FOUND_US 5000000u        /* a friend there: kept in touch (its router's mapping kept open) */
#define PING_SEEK_US 2000000u         /* a friend's addresses not answering yet */
#define GROUP_FIRST_US 3000000u       /* a friend not there: its PING by the local network's group this often, 10 times */
#define GROUP_LATER_US 15000000u      /*   then this often */
#define ASK_EVERY_US 2000000u
#define ASK_LONGEST_US 120000000u
#define ASKS_EVERY_US 20000000u       /* who asks for this device's code, looked up */
#define INVITE_EVERY_US 1000000u
#define INVITE_LONGEST_US 60000000u

/* --- codes, links, keys --- */

static void b32_bits(u8 const *const in, int const bytes, char *const out, int const chars)
{
	for (int i = 0; i < chars; i++) {
		int v = 0;
		for (int b = 0; b < 5; b++) {
			int const bit = i * 5 + b;
			int const byte = bit / 8;
			v = v << 1 | (byte < bytes ? (in[byte] >> (7 - bit % 8)) & 1 : 0);
		}
		out[i] = B32[v];
	}
	out[chars] = 0;
}

static int b32_value(char c)
{
	if (c >= 'a' && c <= 'z') {
		c = (char)(c - 'a' + 'A');
	}
	if (c == 'O') {
		c = '0';
	} else if (c == 'I' || c == 'L') {
		c = '1';
	}
	char const *const at = c ? strchr(B32, c) : NULL;
	return at ? (int)(at - B32) : -1;
}

void bust_friend_code(u8 const pub[BUST_NET_KEY], char out[BUST_FRIEND_CODE + 1])
{
	static char const label[] = "OpenGroove friend code 1";
	u8 h[32];
	crypto_blake2b_ctx ctx;
	crypto_blake2b_init(&ctx, sizeof(h));
	crypto_blake2b_update(&ctx, (u8 const *)label, sizeof(label) - 1);
	crypto_blake2b_update(&ctx, pub, BUST_NET_KEY);
	crypto_blake2b_final(&ctx, h);
	b32_bits(h, sizeof(h), out, BUST_FRIEND_CODE);
}

void bust_friend_code_shown(char const code[BUST_FRIEND_CODE + 1], char out[BUST_FRIEND_CODE + 3])
{
	snprintf(out, BUST_FRIEND_CODE + 3, "%.4s-%.4s-%.4s", code, code + 4, code + 8);
}

bool bust_friend_code_parse(char const *text, char out[BUST_FRIEND_CODE + 1])
{
	int n = 0;
	for (; text && *text; text++) {
		if (*text == '-' || *text == ' ') {
			continue;
		}
		int const v = b32_value(*text);
		if (v < 0 || n == BUST_FRIEND_CODE) {
			return false;
		}
		out[n++] = B32[v];
	}
	out[n] = 0;
	return n == BUST_FRIEND_CODE;
}

void bust_friend_link(u8 const pub[BUST_NET_KEY], char out[BUST_FRIEND_LINK])
{
	char key[53];
	b32_bits(pub, BUST_NET_KEY, key, 52);
	snprintf(out, BUST_FRIEND_LINK, "%s%s", LINK_HEAD, key);
}

bool bust_friend_link_parse(char const *const text, u8 pub[BUST_NET_KEY])
{
	if (!text) {
		return false;
	}
	size_t const hl = sizeof(LINK_HEAD) - 1;
	char const *at = NULL;
	for (char const *p = text; *p && !at; p++) {   /* anywhere in the text, any case */
		size_t i = 0;
		while (i < hl && p[i] && (p[i] | 0x20) == LINK_HEAD[i]) {
			i++;
		}
		if (i == hl) {
			at = p + hl;
		}
	}
	if (!at) {
		return false;
	}
	u8 bits[33];
	memset(bits, 0, sizeof(bits));
	for (int i = 0; i < 52; i++) {
		int const v = b32_value(at[i]);
		if (v < 0) {
			return false;
		}
		for (int b = 0; b < 5; b++) {
			int const bit = i * 5 + b;
			if (bit < 264 && (v >> (4 - b) & 1)) {
				bits[bit / 8] |= (u8)(0x80 >> (bit % 8));
			}
		}
	}
	if (b32_value(at[52]) >= 0) {
		return false;   /* longer than a key */
	}
	memcpy(pub, bits, BUST_NET_KEY);
	return true;
}

bool bust_friend_pair(bust_net_identity const *const me, u8 const their[BUST_NET_KEY], u8 pair[BUST_NET_KEY])
{
	static char const label[] = "OpenGroove friends 1";
	u8 shared[32];
	crypto_x25519(shared, me->secret, their);
	u8 zero = 0;
	for (int i = 0; i < 32; i++) {
		zero |= shared[i];
	}
	if (!zero) {
		return false;
	}
	/* both public keys in one order, the lower first: the same input on both devices */
	bool const mine_first = memcmp(me->pub, their, BUST_NET_KEY) < 0;
	crypto_blake2b_ctx ctx;
	crypto_blake2b_keyed_init(&ctx, BUST_NET_KEY, shared, sizeof(shared));
	crypto_blake2b_update(&ctx, (u8 const *)label, sizeof(label) - 1);
	crypto_blake2b_update(&ctx, mine_first ? me->pub : their, BUST_NET_KEY);
	crypto_blake2b_update(&ctx, mine_first ? their : me->pub, BUST_NET_KEY);
	crypto_blake2b_final(&ctx, pair);
	crypto_wipe(shared, sizeof(shared));
	return true;
}

void bust_friend_day_key(u8 const pair[BUST_NET_KEY], u32 const day, u8 out[BUST_DHT_ID])
{
	u8 msg[12] = { 'O', 'G', 'F', ' ', 'd', 'a', 'y', ' ' };
	wr32(msg + 8, day);
	crypto_blake2b_keyed(out, BUST_DHT_ID, pair, BUST_NET_KEY, msg, sizeof(msg));
}

static void code_key(char const label[12], char const code[BUST_FRIEND_CODE + 1], u8 out[BUST_DHT_ID])
{
	u8 msg[11 + BUST_FRIEND_CODE];
	memcpy(msg, label, 11);
	memcpy(msg + 11, code, BUST_FRIEND_CODE);
	crypto_blake2b(out, BUST_DHT_ID, msg, sizeof(msg));
}

void bust_friend_code_key(char const code[BUST_FRIEND_CODE + 1], u8 out[BUST_DHT_ID]) { code_key("OGF code 1 ", code, out); }
void bust_friend_asks_key(char const code[BUST_FRIEND_CODE + 1], u8 out[BUST_DHT_ID]) { code_key("OGF asks 1 ", code, out); }

/* --- the list --- */

static void push(bust_presence *const pr, bust_pr_event_kind const kind, int const friend)
{
	if (pr->ev_count == BUST_PR_EVENTS) {
		return;
	}
	bust_pr_event *const e = &pr->ev[(pr->ev_head + pr->ev_count++) % BUST_PR_EVENTS];
	e->kind = kind;
	e->friend = friend;
}

bool bust_presence_event(bust_presence *const pr, bust_pr_event *const out)
{
	if (!pr->ev_count) {
		return false;
	}
	*out = pr->ev[pr->ev_head];
	pr->ev_head = (pr->ev_head + 1) % BUST_PR_EVENTS;
	pr->ev_count--;
	return true;
}

int bust_presence_find(bust_presence const *const pr, u8 const pub[BUST_NET_KEY])
{
	for (int i = 0; i < pr->count; i++) {
		if (!memcmp(pr->f[i].pub, pub, BUST_NET_KEY)) {
			return i;
		}
	}
	return -1;
}

static void name_copy(char *const out, u8 const *const in)
{
	memcpy(out, in, NAME);
	out[NAME - 1] = 0;
	for (int i = 0; out[i]; i++) {
		if ((u8)out[i] < 0x20) {
			out[i] = '?';
		}
	}
}

int bust_presence_add(bust_presence *const pr, u8 const pub[BUST_NET_KEY], char const *const name)
{
	int i = bust_presence_find(pr, pub);
	if (i < 0) {
		if (pr->count == BUST_FRIENDS || !memcmp(pub, pr->id.pub, BUST_NET_KEY)) {
			return -1;
		}
		bust_pr_friend f;
		memset(&f, 0, sizeof(f));
		memcpy(f.pub, pub, BUST_NET_KEY);
		if (!bust_friend_pair(&pr->id, pub, f.pair)) {
			return -1;
		}
		f.slot = -1;
		i = pr->count++;
		pr->f[i] = f;
	}
	if (name && name[0]) {
		snprintf(pr->f[i].name, sizeof(pr->f[i].name), "%s", name);
	}
	return i;
}

void bust_presence_remove(bust_presence *const pr, int const friend)
{
	if (friend < 0 || friend >= pr->count) {
		return;
	}
	if (pr->f[friend].slot >= 0) {
		bust_dht_stop(&pr->dht, pr->f[friend].slot);
	}
	if (pr->inviting == friend || pr->invited == friend) {
		pr->inviting = pr->invited = -1;
	}
	pr->inviting -= pr->inviting > friend;
	pr->invited -= pr->invited > friend;
	crypto_wipe(pr->f[friend].pair, BUST_NET_KEY);
	memmove(&pr->f[friend], &pr->f[friend + 1], sizeof(pr->f[0]) * (size_t)(pr->count - friend - 1));
	pr->count--;
}

bool bust_presence_online(bust_presence const *const pr, int const friend)
{
	return friend >= 0 && friend < pr->count && pr->f[friend].heard && pr->now - pr->f[friend].heard < BUST_PR_ONLINE_US;
}

/* --- the socket --- */

static bool open_socket(bust_presence *const pr, u16 const port)
{
	pr->v6 = true;
	pr->sock = bust_sock_udp(AF_INET6, port);
	if (pr->sock == BUST_SOCK_NONE) {
		pr->v6 = false;
		pr->sock = bust_sock_udp(AF_INET, port);
	}
	if (pr->sock == BUST_SOCK_NONE && port) {   /* the port taken (another copy): any */
		return open_socket(pr, 0);
	}
	return pr->sock != BUST_SOCK_NONE;
}

bool bust_presence_start(bust_presence *const pr, bust_net_identity const *const id, char const *const name, u16 const port)
{
	bust_presence_stop(pr);
	memset(pr, 0, sizeof(*pr));
	pr->id = *id;
	snprintf(pr->name, sizeof(pr->name), "%s", name ? name : "");
	pr->inviting = pr->invited = -1;
	pr->code_slot = pr->asks_slot = -1;
	bust_friend_code(id->pub, pr->code);
	bust_friend_code_key(pr->code, pr->code_key);
	bust_friend_asks_key(pr->code, pr->asks_key);
	if (!open_socket(pr, port)) {
		return false;
	}
	if (!bust_dht_init(&pr->dht, pr->sock, pr->v6)) {
		bust_sock_close(pr->sock);
		pr->sock = BUST_SOCK_NONE;
		return false;
	}
	bust_group_open(&pr->group);
	pr->on = true;
	return true;
}

void bust_presence_stop(bust_presence *const pr)
{
	if (!pr->on) {
		return;
	}
	if (pr->inviting >= 0) {
		bust_presence_withdraw(pr);
	}
	if (pr->invited >= 0 && !pr->accepted) {
		bust_presence_reply(pr, false);
	}
	bust_group_close(&pr->group);
	bust_sock_close(pr->sock);
	pr->sock = BUST_SOCK_NONE;
	bust_link_free(pr->link);
	pr->link = NULL;
	for (int i = 0; i < pr->count; i++) {
		crypto_wipe(pr->f[i].pair, BUST_NET_KEY);
	}
	crypto_wipe(&pr->id, sizeof(pr->id));
	bust_dht_free(&pr->dht);
	pr->on = false;
}

static void head(u8 *const p, u8 const type)
{
	p[0] = 'O';
	p[1] = 'G';
	p[2] = 'F';
	p[3] = VERSION;
	p[4] = type;
}

static void wr64(u8 *const p, u64 const v)
{
	wr32(p, (u32)v);
	wr32(p + 4, (u32)(v >> 32));
}
static u64 rd64(u8 const *const p) { return (u64)rd32(p) | (u64)rd32(p + 4) << 32; }

/* A friend's datagram: the kind, which of the two sent it (the one with the lower key, or not: a device never takes its
 * own datagram for its friend's, both sealing under one key), the time, then the kind's fields. `to` NULL: by the local
 * network's group. */
static void send_friend(bust_presence *const pr, int const friend, u8 const kind, u32 const id, bust_addr const *const to)
{
	bust_pr_friend const *const f = &pr->f[friend];
	u8 plain[PAYLOAD_MAX];
	memset(plain, 0, sizeof(plain));
	plain[0] = kind;
	plain[1] = memcmp(pr->id.pub, f->pub, BUST_NET_KEY) < 0;
	wr64(plain + 2, pr->wall);
	wr32(plain + 10, id);
	memcpy(plain + 14, pr->name, strnlen(pr->name, NAME - 1));
	int const n = 14 + NAME;
	u8 out[HEAD + 24 + PAYLOAD_MAX + BUST_NET_MAC];
	head(out, T_FRIEND);
	int const sealed = bust_net_seal_once(f->pair, plain, n, out + HEAD, (int)sizeof(out) - HEAD);
	if (sealed && to) {
		bust_sock_sendto(pr->sock, out, HEAD + sealed, to);
	} else if (sealed) {
		bust_group_send(pr->sock, out, HEAD + sealed);
	}
}

static void send_friend_all(bust_presence *const pr, int const friend, u8 const kind, u32 const id)
{
	bust_pr_friend const *const f = &pr->f[friend];
	if (f->heard) {
		send_friend(pr, friend, kind, id, &f->heard_at);
		return;
	}
	for (int i = 0; i < f->addr_count; i++) {
		send_friend(pr, friend, kind, id, &f->addr[i]);
	}
}

/* A request: the code asked for, the asker's key and name, in clear. `to` NULL: by the local network's group. */
static void send_request(bust_presence *const pr, char const code[BUST_FRIEND_CODE + 1], bust_addr const *const to)
{
	u8 out[HEAD + BUST_FRIEND_CODE + BUST_NET_KEY + NAME];
	memset(out, 0, sizeof(out));
	head(out, T_REQUEST);
	memcpy(out + HEAD, code, BUST_FRIEND_CODE);
	memcpy(out + HEAD + BUST_FRIEND_CODE, pr->id.pub, BUST_NET_KEY);
	memcpy(out + HEAD + BUST_FRIEND_CODE + BUST_NET_KEY, pr->name, strnlen(pr->name, NAME - 1));
	if (to) {
		bust_sock_sendto(pr->sock, out, (int)sizeof(out), to);
	} else {
		bust_group_send(pr->sock, out, (int)sizeof(out));
	}
}

/* "The device with this code is here": to an asker, whose datagrams this device's router and firewall let in after it.
 * `to` NULL: by the local network's group. */
static void send_here(bust_presence *const pr, bust_addr const *const to)
{
	u8 out[HEAD + BUST_FRIEND_CODE];
	head(out, T_HERE);
	memcpy(out + HEAD, pr->code, BUST_FRIEND_CODE);
	if (to) {
		bust_sock_sendto(pr->sock, out, (int)sizeof(out), to);
	} else {
		bust_group_send(pr->sock, out, (int)sizeof(out));
	}
}

/* The key an answer to `asker` is sealed with, from the X25519 result with the answer's ephemeral key `e_pub`. */
static void answer_key(u8 const shared[32], u8 const e_pub[32], u8 const asker[32], u8 key[32])
{
	static char const label[] = "OGF answer 1";
	crypto_blake2b_ctx ctx;
	crypto_blake2b_keyed_init(&ctx, 32, shared, 32);
	crypto_blake2b_update(&ctx, (u8 const *)label, sizeof(label) - 1);
	crypto_blake2b_update(&ctx, e_pub, 32);
	crypto_blake2b_update(&ctx, asker, 32);
	crypto_blake2b_final(&ctx, key);
}

/* An answer: sealed to the asker alone, carrying this device's key and name and the asker's key. */
static void send_answer(bust_presence *const pr, u8 const asker[BUST_NET_KEY], bust_addr const *const to)
{
	u8 e_secret[32], e_pub[32], shared[32], key[32];
	if (!bust_net_random(e_secret, sizeof(e_secret))) {
		return;
	}
	crypto_x25519_public_key(e_pub, e_secret);
	crypto_x25519(shared, e_secret, asker);
	answer_key(shared, e_pub, asker, key);
	u8 plain[BUST_NET_KEY * 2 + NAME];
	memset(plain, 0, sizeof(plain));
	memcpy(plain, pr->id.pub, BUST_NET_KEY);
	memcpy(plain + BUST_NET_KEY, pr->name, strnlen(pr->name, NAME - 1));
	memcpy(plain + BUST_NET_KEY + NAME, asker, BUST_NET_KEY);
	u8 out[HEAD + 32 + 24 + sizeof(plain) + BUST_NET_MAC];
	head(out, T_ANSWER);
	memcpy(out + HEAD, e_pub, 32);
	int const sealed = bust_net_seal_once(key, plain, (int)sizeof(plain), out + HEAD + 32, (int)sizeof(out) - HEAD - 32);
	if (sealed) {
		bust_sock_sendto(pr->sock, out, HEAD + 32 + sealed, to);
	}
	crypto_wipe(e_secret, sizeof(e_secret));
	crypto_wipe(shared, sizeof(shared));
	crypto_wipe(key, sizeof(key));
}

static void add_addr(bust_pr_friend *f, bust_addr const *a);

/* --- asking --- */

static void lookup_stop(bust_presence *const pr, int *const slot)
{
	if (*slot >= 0) {
		bust_dht_stop(&pr->dht, *slot);
		*slot = -1;
	}
}

static void ask_end(bust_presence *const pr, bust_pr_ask *const a)
{
	lookup_stop(pr, &a->slot);
	lookup_stop(pr, &a->tell);
	a->on = false;
}

static bool ask(bust_presence *const pr, char const code[BUST_FRIEND_CODE + 1], u8 const *const pub)
{
	if (!strcmp(code, pr->code)) {
		return false;   /* this device's own */
	}
	bust_pr_ask *slot = NULL;
	for (int i = 0; i < BUST_PR_ASKS; i++) {
		if (pr->ask[i].on && !strcmp(pr->ask[i].code, code)) {
			return true;   /* already asking */
		}
		if (!pr->ask[i].on && !slot) {
			slot = &pr->ask[i];
		}
	}
	if (!slot) {
		return false;
	}
	memset(slot, 0, sizeof(*slot));
	slot->on = true;
	slot->by_code = pub == NULL;
	if (pub) {
		memcpy(slot->pub, pub, BUST_NET_KEY);
	}
	memcpy(slot->code, code, BUST_FRIEND_CODE + 1);
	slot->slot = slot->tell = -1;
	slot->started = pr->now;   /* 0 before the first pass: set there */
	return true;
}

bool bust_presence_ask_code(bust_presence *const pr, char const code[BUST_FRIEND_CODE + 1]) { return pr->on && ask(pr, code, NULL); }

bool bust_presence_ask_key(bust_presence *const pr, u8 const pub[BUST_NET_KEY])
{
	char code[BUST_FRIEND_CODE + 1];
	bust_friend_code(pub, code);
	return pr->on && ask(pr, code, pub);
}

int bust_presence_asking(bust_presence const *const pr)
{
	int n = 0;
	for (int i = 0; i < BUST_PR_ASKS; i++) {
		n += pr->ask[i].on;
	}
	return n;
}

int bust_presence_requests(bust_presence const *const pr) { return pr->req_count; }

void bust_presence_answer(bust_presence *const pr, int const request, bool const accept)
{
	if (request < 0 || request >= pr->req_count) {
		return;
	}
	bust_pr_request const r = pr->req[request];
	memmove(&pr->req[request], &pr->req[request + 1], sizeof(pr->req[0]) * (size_t)(pr->req_count - request - 1));
	pr->req_count--;
	if (!accept) {
		return;   /* no answer: the asker gives up on its own */
	}
	int const f = bust_presence_add(pr, r.pub, r.name);
	if (f >= 0) {
		add_addr(&pr->f[f], &r.from);   /* pinged at once: no lookup needed to find it */
		send_answer(pr, r.pub, &r.from);
		push(pr, BUST_PR_EV_ADDED, f);
	}
}

/* --- inviting --- */

bool bust_presence_invite(bust_presence *const pr, int const friend)
{
	if (!pr->on || !bust_presence_online(pr, friend) || pr->inviting >= 0 || pr->invited >= 0) {
		return false;
	}
	pr->inviting = friend;
	bust_net_random(&pr->invite_id, sizeof(pr->invite_id));
	pr->invite_id |= 1;   /* never 0 */
	pr->invite_at = pr->now;
	pr->invite_sent = 0;
	return true;
}

void bust_presence_withdraw(bust_presence *const pr)
{
	if (pr->inviting < 0) {
		return;
	}
	for (int i = 0; i < 3; i++) {
		send_friend_all(pr, pr->inviting, BUST_PR_WITHDRAW, pr->invite_id);
	}
	pr->inviting = -1;
}

static void make_link(bust_presence *const pr, int const friend, int const side)
{
	bust_pr_friend const *const f = &pr->f[friend];
	bust_addr cands[BUST_PR_ADDRS + 1];
	int n = 0;
	if (f->heard) {
		cands[n++] = f->heard_at;
	}
	for (int i = 0; i < f->addr_count && n < BUST_PR_ADDRS + 1; i++) {
		if (!f->heard || !bust_addr_equal(&f->addr[i], &f->heard_at)) {
			cands[n++] = f->addr[i];
		}
	}
	bust_link *const l = bust_udp_link_punch(pr->sock, cands, n, pr->invite_id);
	pr->sock = BUST_SOCK_NONE;   /* the link's now */
	if (l) {
		snprintf(l->what, sizeof(l->what), "%.40s (internet)", f->name[0] ? f->name : "?");
		bust_link_free(pr->link);
		pr->link = l;
		pr->link_side = side;
		push(pr, BUST_PR_EV_LINK, friend);
	}
	pr->inviting = pr->invited = -1;
	pr->accepted = false;
	for (int i = 0; i < pr->count; i++) {
		pr->f[i].groups = 0;   /* the new socket told to the local network soon */
	}
	if (open_socket(pr, 0)) {
		bust_dht_rebind(&pr->dht, pr->sock, pr->v6);
	}
}

void bust_presence_reply(bust_presence *const pr, bool const accept)
{
	if (pr->invited < 0) {
		return;
	}
	int const f = pr->invited;
	if (!accept) {
		send_friend_all(pr, f, BUST_PR_DECLINE, pr->invite_id);
		pr->invited = -1;
		return;
	}
	send_friend_all(pr, f, BUST_PR_ACCEPT, pr->invite_id);
	send_friend_all(pr, f, BUST_PR_ACCEPT, pr->invite_id);
	pr->accepted = true;
	make_link(pr, f, 1);
}

bust_link *bust_presence_take_link(bust_presence *const pr, int *const side)
{
	bust_link *const l = pr->link;
	pr->link = NULL;
	if (side) {
		*side = pr->link_side;
	}
	return l;
}

/* --- reading --- */

static bool own_address(bust_presence const *const pr, bust_addr const *const a)
{
	bust_addr ext;
	for (int v6 = 0; v6 < 2; v6++) {
		if (bust_dht_external(&pr->dht, v6, &ext) && bust_addr_equal(&ext, a)) {
			return true;
		}
	}
	return false;
}

/* A friend's datagram opened: whose it is, -1 for nobody's, this device's own come back, or one too old. */
static int open_friend(bust_presence const *const pr, u8 const *const p, int const n, u8 plain[PAYLOAD_MAX])
{
	for (int i = 0; i < pr->count; i++) {
		bust_pr_friend const *const f = &pr->f[i];
		if (bust_net_open_once(f->pair, p, n, plain, PAYLOAD_MAX) < 14 + NAME) {
			continue;
		}
		bool const theirs_lower = memcmp(f->pub, pr->id.pub, BUST_NET_KEY) < 0;
		s64 const age = (s64)rd64(plain + 2) - (s64)pr->wall;
		return plain[1] == theirs_lower && age <= FRESH_S && age >= -FRESH_S ? i : -1;
	}
	return -1;
}

static void take_friend(bust_presence *const pr, u8 const *const p, int const n, bust_addr const *const from)
{
	u8 plain[PAYLOAD_MAX];
	int const i = open_friend(pr, p, n, plain);
	if (i >= 0) {
		bust_pr_friend *const f = &pr->f[i];
		u8 const kind = plain[0];
		u32 const id = rd32(plain + 10);
		f->heard = pr->now;
		f->heard_at = *from;
		if (plain[14]) {
			name_copy(f->name, plain + 14);
		}
		switch (kind) {
		case BUST_PR_PING:
			send_friend(pr, i, BUST_PR_PONG, 0, from);
			break;
		case BUST_PR_INVITE:
			if (pr->invited == i && pr->invite_id == id) {
				break;
			}
			for (int s = 0; s < pr->seen_count; s++) {
				if (pr->seen_invites[s] == id) {
					return;
				}
			}
			if (pr->invited >= 0 || pr->inviting >= 0 || pr->link) {
				send_friend(pr, i, BUST_PR_DECLINE, id, from);   /* busy */
				break;
			}
			memmove(&pr->seen_invites[1], &pr->seen_invites[0], sizeof(pr->seen_invites[0]) * 7);
			pr->seen_invites[0] = id;
			pr->seen_count += pr->seen_count < 8;
			pr->invited = i;
			pr->invite_id = id;
			pr->invite_at = pr->now;
			push(pr, BUST_PR_EV_INVITED, i);
			break;
		case BUST_PR_ACCEPT:
			if (pr->inviting == i && pr->invite_id == id) {
				make_link(pr, i, 0);
			}
			break;
		case BUST_PR_DECLINE:
			if (pr->inviting == i && pr->invite_id == id) {
				pr->inviting = -1;
				push(pr, BUST_PR_EV_DECLINED, i);
			}
			break;
		case BUST_PR_WITHDRAW:
			if (pr->invited == i && pr->invite_id == id && !pr->accepted) {
				pr->invited = -1;
				push(pr, BUST_PR_EV_WITHDRAWN, i);
			}
			break;
		default:
			break;
		}
	}
}

static void take_request(bust_presence *const pr, u8 const *const p, int const n, bust_addr const *const from)
{
	if (n < BUST_FRIEND_CODE + BUST_NET_KEY + NAME || memcmp(p, pr->code, BUST_FRIEND_CODE) != 0) {
		return;
	}
	u8 const *const pub = p + BUST_FRIEND_CODE;
	if (!memcmp(pub, pr->id.pub, BUST_NET_KEY)) {
		return;
	}
	int const f = bust_presence_find(pr, pub);
	if (f >= 0) {   /* a friend already (its answer was lost): answered again */
		send_answer(pr, pub, from);
		return;
	}
	for (int i = 0; i < pr->req_count; i++) {
		if (!memcmp(pr->req[i].pub, pub, BUST_NET_KEY)) {
			pr->req[i].from = *from;   /* asked again */
			return;
		}
	}
	if (pr->req_count == BUST_PR_REQUESTS) {
		return;
	}
	bust_pr_request *const r = &pr->req[pr->req_count++];
	memcpy(r->pub, pub, BUST_NET_KEY);
	name_copy(r->name, p + BUST_FRIEND_CODE + BUST_NET_KEY);
	r->from = *from;
	r->at = pr->now;
	push(pr, BUST_PR_EV_REQUEST, -1);
}

static void take_answer(bust_presence *const pr, u8 const *const p, int const n, bust_addr const *const from)
{
	if (n < 32 + 24 + BUST_NET_MAC) {
		return;
	}
	u8 shared[32], key[32];
	crypto_x25519(shared, pr->id.secret, p);
	answer_key(shared, p, pr->id.pub, key);
	u8 plain[BUST_NET_KEY * 2 + NAME];
	int const got = bust_net_open_once(key, p + 32, n - 32, plain, sizeof(plain));
	crypto_wipe(shared, sizeof(shared));
	crypto_wipe(key, sizeof(key));
	if (got != (int)sizeof(plain) || memcmp(plain + BUST_NET_KEY + NAME, pr->id.pub, BUST_NET_KEY) != 0) {
		return;
	}
	u8 const *const pub = plain;
	char code[BUST_FRIEND_CODE + 1];
	bust_friend_code(pub, code);
	for (int i = 0; i < BUST_PR_ASKS; i++) {
		bust_pr_ask *const a = &pr->ask[i];
		if (!a->on || strcmp(a->code, code) != 0 || (!a->by_code && memcmp(a->pub, pub, BUST_NET_KEY) != 0)) {
			continue;
		}
		char name[NAME];
		name_copy(name, plain + BUST_NET_KEY);
		int const f = bust_presence_add(pr, pub, name);
		if (f >= 0) {
			add_addr(&pr->f[f], from);
		}
		ask_end(pr, a);
		if (f >= 0) {
			push(pr, BUST_PR_EV_ADDED, f);
		}
		return;
	}
}

/* The device with a code answers: where to ask for it. */
static void take_here(bust_presence *const pr, u8 const *const p, int const n, bust_addr const *const from)
{
	for (int i = 0; i < BUST_PR_ASKS && n == BUST_FRIEND_CODE; i++) {
		if (pr->ask[i].on && !memcmp(pr->ask[i].code, p, BUST_FRIEND_CODE)) {
			pr->ask[i].answered = *from;
		}
	}
}

static void take(bust_presence *const pr, u8 const *const buf, int const n, bust_addr const *const from)
{
	if (bust_dht_feed(&pr->dht, buf, n, from, pr->now)) {
		return;
	}
	if (n >= 12 && buf[0] == 'O' && buf[1] == 'G' && buf[2] == 'N' && buf[4] == BUST_UDP_PUNCH && pr->inviting >= 0
		&& rd32(buf + 8) == pr->invite_id) {
		/* the invited device's punch: it accepted, its ACCEPT lost */
		pr->f[pr->inviting].heard_at = *from;
		pr->f[pr->inviting].heard = pr->now;
		make_link(pr, pr->inviting, 0);
		return;
	}
	if (n < HEAD || buf[0] != 'O' || buf[1] != 'G' || buf[2] != 'F' || buf[3] != VERSION) {
		return;
	}
	switch (buf[4]) {
	case T_FRIEND:
		take_friend(pr, buf + HEAD, n - HEAD, from);
		break;
	case T_REQUEST:
		take_request(pr, buf + HEAD, n - HEAD, from);
		break;
	case T_ANSWER:
		take_answer(pr, buf + HEAD, n - HEAD, from);
		break;
	case T_HERE:
		take_here(pr, buf + HEAD, n - HEAD, from);
		break;
	default:
		break;
	}
}

/* From the local network's group: a friend's PING gives its address there (it is there once it answers at it); a request for
 * this device's code is told where this device is, so that the asker asks straight; that answer is the address to ask at. */
static void take_group(bust_presence *const pr, u8 const *const buf, int const n, bust_addr const *const from)
{
	if (n < HEAD || buf[0] != 'O' || buf[1] != 'G' || buf[2] != 'F' || buf[3] != VERSION) {
		return;
	}
	u8 const *const p = buf + HEAD;
	int const len = n - HEAD;
	if (buf[4] == T_FRIEND) {
		u8 plain[PAYLOAD_MAX];
		int const i = open_friend(pr, p, len, plain);
		if (i >= 0 && plain[0] == BUST_PR_PING) {
			add_addr(&pr->f[i], from);
		}
	} else if (buf[4] == T_REQUEST && len >= BUST_FRIEND_CODE && !memcmp(p, pr->code, BUST_FRIEND_CODE)) {
		send_here(pr, NULL);
		send_here(pr, from);
	} else if (buf[4] == T_HERE) {
		take_here(pr, p, len, from);
	}
}

/* --- the pass --- */

static void add_addr(bust_pr_friend *const f, bust_addr const *const a)
{
	for (int i = 0; i < f->addr_count; i++) {
		if (bust_addr_equal(&f->addr[i], a)) {
			return;
		}
	}
	if (f->addr_count == BUST_PR_ADDRS) {   /* the oldest out */
		memmove(&f->addr[0], &f->addr[1], sizeof(f->addr[0]) * (BUST_PR_ADDRS - 1));
		f->addr_count--;
	}
	f->addr[f->addr_count++] = *a;
	f->pinged = 0;   /* tried at once */
}

/* The day whose key a lookup uses: today's, every other lookup the neighbouring day's near midnight (two clocks a little
 * apart on either side of it). */
static u32 look_day(bust_presence const *const pr, u32 const looks)
{
	u32 const into = (u32)(pr->wall % DAY_S);
	if (looks & 1) {
		if (into < EDGE_S) {
			return pr->day - 1;
		}
		if (into > DAY_S - EDGE_S) {
			return pr->day + 1;
		}
	}
	return pr->day;
}

/* Whether the DHT has a node to ask: none before the bootstrap nodes are known, or with no internet at all. */
static bool dht_ready(bust_presence const *const pr) { return pr->dht.pool_count > 0 || pr->dht.boot_count > 0; }

static void pump_friends(bust_presence *const pr)
{
	for (int i = 0; i < pr->count; i++) {
		bust_pr_friend *const f = &pr->f[i];
		bool const there = bust_presence_online(pr, i);
		if (f->slot >= 0) {
			bust_addr found[BUST_DHT_PEERS];
			int const n = bust_dht_peers(&pr->dht, f->slot, found, BUST_DHT_PEERS);
			for (int k = 0; k < n; k++) {
				if (!own_address(pr, &found[k])) {
					add_addr(f, &found[k]);
				}
			}
			if (bust_dht_done(&pr->dht, f->slot)) {
				bust_dht_stop(&pr->dht, f->slot);
				f->slot = -1;
			}
		} else if (dht_ready(pr)) {
			u64 const every = there ? LOOK_FOUND_US : f->looks < 8 ? LOOK_FIRST_US : LOOK_LATER_US;
			if (!f->looked || pr->now - f->looked >= every) {
				u8 key[BUST_DHT_ID];
				bust_friend_day_key(f->pair, look_day(pr, f->looks), key);
				f->slot = bust_dht_start(&pr->dht, key, true, pr->mapped_port, pr->now);
				if (f->slot >= 0) {
					f->looked = pr->now;
					f->looks++;
				}
			}
		}
		if (!there && (!f->grouped || pr->now - f->grouped >= (f->groups < 10 ? GROUP_FIRST_US : GROUP_LATER_US))) {
			f->grouped = pr->now;
			f->groups++;
			send_friend(pr, i, BUST_PR_PING, 0, NULL);
		}
		u64 const ping_every = there ? PING_FOUND_US : PING_SEEK_US;
		if (!pr->hold && (there || f->addr_count) && (!f->pinged || pr->now - f->pinged >= ping_every)) {
			f->pinged = pr->now;
			if (there) {
				send_friend(pr, i, BUST_PR_PING, 0, &f->heard_at);
			} else {
				for (int k = 0; k < f->addr_count; k++) {
					send_friend(pr, i, BUST_PR_PING, 0, &f->addr[k]);
				}
			}
		}
	}
}

static void pump_asks(bust_presence *const pr)
{
	for (int i = 0; i < BUST_PR_ASKS; i++) {
		bust_pr_ask *const a = &pr->ask[i];
		if (!a->on) {
			continue;
		}
		if (!a->started) {
			a->started = pr->now;   /* asked before the first pass */
		}
		if (pr->now - a->started > ASK_LONGEST_US) {
			ask_end(pr, a);
			push(pr, BUST_PR_EV_UNANSWERED, -1);   /* not there, or not accepted */
			continue;
		}
		if (!a->near_sent || pr->now - a->near_sent >= ASK_EVERY_US) {
			a->near_sent = pr->now;
			send_request(pr, a->code, a->answered.len ? &a->answered : NULL);
		}
		if (!dht_ready(pr)) {
			continue;
		}
		if (!a->told && a->tell < 0) {   /* asking, announced: the other device's router lets in only whom it sent to */
			u8 key[BUST_DHT_ID];
			bust_friend_asks_key(a->code, key);
			a->tell = bust_dht_start(&pr->dht, key, true, pr->mapped_port, pr->now);
		} else if (a->tell >= 0 && bust_dht_done(&pr->dht, a->tell)) {
			bust_dht_stop(&pr->dht, a->tell);
			a->tell = -1;
			a->told = true;
		}
		if (a->slot < 0 || (bust_dht_done(&pr->dht, a->slot) && pr->now - a->sent > ASK_EVERY_US * 8)) {
			if (a->slot >= 0) {
				bust_dht_stop(&pr->dht, a->slot);
			}
			u8 key[BUST_DHT_ID];
			bust_friend_code_key(a->code, key);
			a->slot = bust_dht_start(&pr->dht, key, false, 0, pr->now);
			a->sent = pr->now;
		}
		if (!pr->hold && a->slot >= 0 && pr->now - a->sent >= ASK_EVERY_US) {
			bust_addr found[BUST_DHT_PEERS];
			int const n = bust_dht_peers(&pr->dht, a->slot, found, BUST_DHT_PEERS);
			for (int k = 0; k < n; k++) {
				if (!own_address(pr, &found[k])) {
					send_request(pr, a->code, &found[k]);
				}
			}
			if (n) {
				a->sent = pr->now;
			}
		}
	}
}

/* Who asks for this device's code: each one's address is sent to, over and over while the lookup stands. */
static void pump_asked(bust_presence *const pr)
{
	if (dht_ready(pr) && (!pr->asks_at || pr->now - pr->asks_at >= ASKS_EVERY_US)) {
		lookup_stop(pr, &pr->asks_slot);
		pr->asks_slot = bust_dht_start(&pr->dht, pr->asks_key, false, 0, pr->now);
		pr->asks_at = pr->now;
	}
	if (!pr->hold && pr->asks_slot >= 0 && pr->now - pr->asks_sent >= ASK_EVERY_US) {
		bust_addr found[BUST_DHT_PEERS];
		int const n = bust_dht_peers(&pr->dht, pr->asks_slot, found, BUST_DHT_PEERS);
		pr->asks_sent = pr->now;
		for (int k = 0; k < n; k++) {
			if (!own_address(pr, &found[k])) {
				send_here(pr, &found[k]);
			}
		}
	}
}

static void pump_invite(bust_presence *const pr)
{
	if (pr->inviting >= 0) {
		if (pr->now - pr->invite_at > INVITE_LONGEST_US) {
			int const f = pr->inviting;
			bust_presence_withdraw(pr);
			push(pr, BUST_PR_EV_DECLINED, f);
		} else if (!pr->invite_sent || pr->now - pr->invite_sent >= INVITE_EVERY_US) {
			pr->invite_sent = pr->now;
			send_friend_all(pr, pr->inviting, BUST_PR_INVITE, pr->invite_id);
		}
	}
	if (pr->invited >= 0 && !pr->accepted && pr->now - pr->invite_at > INVITE_LONGEST_US) {
		int const f = pr->invited;
		pr->invited = -1;
		push(pr, BUST_PR_EV_WITHDRAWN, f);
	}
}

void bust_presence_pump(bust_presence *const pr, u64 const now_us, u64 const wall)
{
	if (!pr->on) {
		return;
	}
	pr->now = now_us;
	pr->wall = wall;
	u32 const day = (u32)(wall / DAY_S);
	if (day != pr->day) {
		pr->day = day;
		for (int i = 0; i < pr->count; i++) {
			pr->f[i].looked = 0;   /* the new day's key at once */
		}
	}
	if (pr->sock != BUST_SOCK_NONE) {
		u8 buf[PACKET];
		bust_addr from;
		for (int i = 0; i < 256; i++) {
			int const n = bust_sock_recvfrom(pr->sock, buf, sizeof(buf), &from);
			if (n <= 0) {
				break;
			}
			take(pr, buf, n, &from);
			if (pr->sock == BUST_SOCK_NONE) {
				break;
			}
		}
	}
	if (pr->sock == BUST_SOCK_NONE) {
		return;
	}
	if (pr->mapped_port != pr->announced_port) {   /* forwarded since, or no more: everything announced again, at that port */
		pr->announced_port = pr->mapped_port;
		pr->code_at = 0;
		lookup_stop(pr, &pr->code_slot);
		for (int i = 0; i < pr->count; i++) {
			pr->f[i].looked = 0;
			lookup_stop(pr, &pr->f[i].slot);
		}
		for (int i = 0; i < BUST_PR_ASKS; i++) {
			if (pr->ask[i].on) {
				pr->ask[i].told = false;
				lookup_stop(pr, &pr->ask[i].tell);
			}
		}
	}
	u8 said[BUST_GROUP_MAX];
	bust_addr who;
	int got;
	while ((got = bust_group_recv(&pr->group, said, sizeof(said), &who, now_us)) > 0) {
		take_group(pr, said, got, &who);
	}
	bust_dht_pump(&pr->dht, now_us);
	if (pr->code_slot >= 0 && bust_dht_done(&pr->dht, pr->code_slot)) {
		bust_dht_stop(&pr->dht, pr->code_slot);
		pr->code_slot = -1;
	}
	if (pr->code_slot < 0 && dht_ready(pr) && (!pr->code_at || now_us - pr->code_at >= CODE_EVERY_US)) {
		pr->code_slot = bust_dht_start(&pr->dht, pr->code_key, true, pr->mapped_port, now_us);
		if (pr->code_slot >= 0) {
			pr->code_at = now_us;
		}
	}
	pump_friends(pr);
	pump_asks(pr);
	pump_asked(pr);
	pump_invite(pr);
}
