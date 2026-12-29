/* lobby.c — the rendezvous server's side: rooms and the relay. */
#include "lobby.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "rendezvous.h"
#include "udp_link.h"

#if !defined(_WIN32) && !BUST_NET_NONE   /* the wait in bust_lobby_pump: the rendezvous server's */
#define HAVE_POLL 1
#include <poll.h>
#endif

#define QUIET_US        15000000u   /* an unpaired room nobody asks after */
#define PAIRED_US       60000000u   /* a paired room without relay traffic */
#define RELAYED_US     600000000u   /* a relayed room after its last datagram */
#define WINDOW_US       10000000u

typedef struct {
	bool used;
	bool paired;
	char code[BUST_RZ_CODE + 1];
	u32 token;
	u32 conn;
	u16 proto;
	u8 edition;
	u32 content;
	bust_addr pub[2];
	u8 priv[2][20];
	int priv_len[2];
	char name[2][BUST_NET_NAME];
	u64 seen;
	u64 relay_seen;
	u64 window_start;
	u32 window_bytes;
	bool relayed;
} room;

struct bust_lobby {
	bust_sock sock;
	room rooms[BUST_LOBBY_ROOMS];
	u64 now;
	u64 last_sweep;
	u32 seed;
	bool verbose;
	u64 relay_bytes;
};

static u32 rnd(bust_lobby *const l)
{
	l->seed ^= l->seed << 13;
	l->seed ^= l->seed >> 17;
	l->seed ^= l->seed << 5;
	return l->seed;
}

static void say(bust_lobby const *const l, char const *const what, room const *const r, bust_addr const *const a)
{
	if (!l->verbose) {
		return;
	}
	char t[64] = "";
	if (a) {
		bust_addr_text(a, t, sizeof(t));
	}
	printf("lobby: %s %s %s\n", what, r ? r->code : "", t);
	fflush(stdout);
}

bust_lobby *bust_lobby_open(u16 const port)
{
	bust_sock s = bust_sock_udp(AF_INET6, port);
	if (s == BUST_SOCK_NONE) {
		s = bust_sock_udp(AF_INET, port);
	}
	if (s == BUST_SOCK_NONE) {
		return NULL;
	}
	bust_lobby *const l = calloc(1, sizeof(*l));
	if (!l) {
		bust_sock_close(s);
		return NULL;
	}
	l->sock = s;
	l->seed = (u32)time(NULL) * 2654435761u ^ (u32)(uintptr_t)l ^ 0x9e3779b9u;
	if (!l->seed) {
		l->seed = 1;
	}
	return l;
}

void bust_lobby_close(bust_lobby *const l)
{
	if (l) {
		bust_sock_close(l->sock);
		free(l);
	}
}

u16 bust_lobby_port(bust_lobby const *const l) { return bust_sock_port(l->sock); }
void bust_lobby_verbose(bust_lobby *const l, bool const on) { l->verbose = on; }

void bust_lobby_counts(bust_lobby const *const l, int *const rooms, int *const paired, int *const relayed, u64 *const relay_bytes)
{
	*rooms = *paired = *relayed = 0;
	for (int i = 0; i < BUST_LOBBY_ROOMS; i++) {
		room const *const r = &l->rooms[i];
		if (r->used) {
			(*rooms)++;
			*paired += r->paired;
			*relayed += r->relayed;
		}
	}
	*relay_bytes = l->relay_bytes;
}

static void send_kind(bust_lobby *const l, bust_addr const *const to, u8 const kind, u8 const *const body, int const n)
{
	u8 p[BUST_RZ_MSG];
	int k = bust_rz_write_head(p, kind);
	if (n > 0 && k + n <= (int)sizeof(p)) {
		memcpy(p + k, body, (size_t)n);
		k += n;
	}
	bust_sock_sendto(l->sock, p, k, to);
}

static void send_error(bust_lobby *const l, bust_addr const *const to, bust_rz_why const why)
{
	u8 const b = (u8)why;
	send_kind(l, to, BUST_RZ_ERROR, &b, 1);
}

static void send_room(bust_lobby *const l, room const *const r)
{
	u8 b[BUST_RZ_CODE + 4];
	memcpy(b, r->code, BUST_RZ_CODE);
	wr32(b + BUST_RZ_CODE, r->token);
	send_kind(l, &r->pub[0], BUST_RZ_ROOM, b, sizeof(b));
}

/* PEER to side `s` of a paired room: the other side's addresses and name. */
static void send_peer(bust_lobby *const l, room const *const r, int const s)
{
	u8 b[BUST_RZ_MSG];
	wr32(b, r->token);
	wr32(b + 4, r->conn);
	b[8] = (u8)s;
	int n = 9;
	n += bust_addr_pack(&r->pub[s ^ 1], b + n);
	if (r->priv_len[s ^ 1] > 0) {
		memcpy(b + n, r->priv[s ^ 1], (size_t)r->priv_len[s ^ 1]);
		n += r->priv_len[s ^ 1];
	} else {
		b[n++] = 0;
	}
	memcpy(b + n, r->name[s ^ 1], BUST_NET_NAME);
	n += BUST_NET_NAME;
	send_kind(l, &r->pub[s], BUST_RZ_PEER, b, n);
}

static room *find_addr(bust_lobby *const l, bust_addr const *const a, int *const side)
{
	for (int i = 0; i < BUST_LOBBY_ROOMS; i++) {
		room *const r = &l->rooms[i];
		if (!r->used) {
			continue;
		}
		for (int s = 0; s < (r->paired ? 2 : 1); s++) {
			if (bust_addr_equal(&r->pub[s], a)) {
				*side = s;
				return r;
			}
		}
	}
	return NULL;
}

static room *find_code(bust_lobby *const l, char const *const code)
{
	for (int i = 0; i < BUST_LOBBY_ROOMS; i++) {
		if (l->rooms[i].used && !strcmp(l->rooms[i].code, code)) {
			return &l->rooms[i];
		}
	}
	return NULL;
}

static room *find_token(bust_lobby *const l, u32 const token)
{
	for (int i = 0; i < BUST_LOBBY_ROOMS; i++) {
		if (l->rooms[i].used && l->rooms[i].token == token) {
			return &l->rooms[i];
		}
	}
	return NULL;
}

static room *new_room(bust_lobby *const l)
{
	for (int i = 0; i < BUST_LOBBY_ROOMS; i++) {
		room *const r = &l->rooms[i];
		if (r->used) {
			continue;
		}
		memset(r, 0, sizeof(*r));
		r->used = true;
		do {
			for (int k = 0; k < BUST_RZ_CODE; k++) {
				r->code[k] = BUST_RZ_ALPHABET[rnd(l) % (sizeof(BUST_RZ_ALPHABET) - 1)];
			}
			r->code[BUST_RZ_CODE] = 0;
			r->used = false;
		} while (find_code(l, r->code));
		r->used = true;
		do {
			r->token = rnd(l);
		} while (!r->token);
		r->conn = rnd(l) | 1u;
		r->seen = l->now;
		return r;
	}
	return NULL;
}

/* The fields after a request's code: proto, edition, content, name, the player's own address. */
typedef struct {
	u16 proto;
	u8 edition;
	u32 content;
	char name[BUST_NET_NAME];
	u8 priv[20];
	int priv_len;
} player;

static bool read_player(u8 const *const p, int const len, player *const out)
{
	if (len < 7 + BUST_NET_NAME + 1) {
		return false;
	}
	memset(out, 0, sizeof(*out));
	out->proto = rd16(p);
	out->edition = p[2];
	out->content = rd32(p + 3);
	memcpy(out->name, p + 7, BUST_NET_NAME - 1);
	int const off = 7 + BUST_NET_NAME;
	bust_addr a;
	int const n = bust_addr_unpack(p + off, len - off, &a);
	if (n > 0 && n <= (int)sizeof(out->priv)) {
		memcpy(out->priv, p + off, (size_t)n);
		out->priv_len = n;
	}
	return true;
}

static void fill_side(room *const r, int const s, bust_addr const *const from, player const *const pl)
{
	r->pub[s] = *from;
	memcpy(r->priv[s], pl->priv, sizeof(r->priv[s]));
	r->priv_len[s] = pl->priv_len;
	memcpy(r->name[s], pl->name, BUST_NET_NAME);
}

static void pair(bust_lobby *const l, room *const r, bust_addr const *const from, player const *const pl)
{
	fill_side(r, 1, from, pl);
	r->paired = true;
	r->seen = l->now;
	say(l, "paired", r, from);
	send_peer(l, r, 0);
	send_peer(l, r, 1);
}

static void request(bust_lobby *const l, u8 const kind, u8 const *const p, int const len, bust_addr const *const from)
{
	int side = 0;
	room *const known = find_addr(l, from, &side);
	if (known && kind != BUST_RZ_CANCEL) {   /* a request again (an answer lost): the answer again */
		known->seen = l->now;
		if (known->paired) {
			send_peer(l, known, side);
		} else {
			send_room(l, known);
		}
		return;
	}
	player pl;
	switch (kind) {
	case BUST_RZ_CREATE: {
		if (!read_player(p, len, &pl)) {
			return;
		}
		room *const r = new_room(l);
		if (!r) {
			send_error(l, from, BUST_RZ_WHY_BUSY);
			return;
		}
		r->proto = pl.proto;
		r->edition = pl.edition;
		r->content = pl.content;
		fill_side(r, 0, from, &pl);
		say(l, "room", r, from);
		send_room(l, r);
		return;
	}
	case BUST_RZ_JOIN: {
		if (len < BUST_RZ_CODE) {
			return;
		}
		char code[BUST_RZ_CODE + 1];
		memcpy(code, p, BUST_RZ_CODE);
		code[BUST_RZ_CODE] = 0;
		if (!read_player(p + BUST_RZ_CODE, len - BUST_RZ_CODE, &pl)) {
			return;
		}
		room *const r = find_code(l, code);
		if (!r) {
			send_error(l, from, BUST_RZ_WHY_NO_ROOM);
		} else if (r->paired) {
			send_error(l, from, BUST_RZ_WHY_FULL);
		} else if (r->proto != pl.proto || r->edition != pl.edition || r->content != pl.content) {
			send_error(l, from, BUST_RZ_WHY_OTHER);
		} else {
			pair(l, r, from, &pl);
		}
		return;
	}
	case BUST_RZ_CANCEL: {
		if (known && !known->paired) {
			say(l, "cancelled", known, from);
			known->used = false;
		}
		return;
	}
	default:
		return;
	}
}

static void relay(bust_lobby *const l, u8 const *const p, int const len, bust_addr const *const from)
{
	if (len < 9 + 12) {
		return;
	}
	room *const r = find_token(l, rd32(p + 4));
	if (!r || !r->paired) {
		return;
	}
	int const s = p[8] & 1;
	if (l->now - r->window_start > WINDOW_US) {
		r->window_start = l->now;
		r->window_bytes = 0;
	}
	if (r->window_bytes + (u32)len > BUST_LOBBY_RELAY_BYTES) {
		return;
	}
	r->window_bytes += (u32)len;
	if (!bust_addr_equal(&r->pub[s], from)) {
		r->pub[s] = *from;   /* the router moved the mapping, or the first relayed datagram from a punched socket */
	}
	if (!r->relayed) {
		r->relayed = true;
		say(l, "relaying", r, from);
	}
	r->relay_seen = l->now;
	l->relay_bytes += (u64)len;
	bust_sock_sendto(l->sock, p, len, &r->pub[s ^ 1]);
}

static void sweep(bust_lobby *const l)
{
	for (int i = 0; i < BUST_LOBBY_ROOMS; i++) {
		room *const r = &l->rooms[i];
		if (!r->used) {
			continue;
		}
		u64 const last = r->relay_seen > r->seen ? r->relay_seen : r->seen;
		u64 const keep = r->relayed ? RELAYED_US : r->paired ? PAIRED_US : QUIET_US;
		if (l->now - last > keep) {
			say(l, "gone", r, NULL);
			r->used = false;
		}
	}
}

void bust_lobby_pump(bust_lobby *const l, u64 const now_us, int const wait_ms)
{
	l->now = now_us;
#if HAVE_POLL
	if (wait_ms > 0) {
		struct pollfd pf = { l->sock, POLLIN, 0 };
		poll(&pf, 1, wait_ms);
	}
#else
	(void)wait_ms;
#endif
	u8 buf[BUST_UDP_RELAY_MAX];
	for (int k = 0; k < 4096; k++) {
		bust_addr from;
		int const n = bust_sock_recvfrom(l->sock, buf, sizeof(buf), &from);
		if (n <= 0) {
			break;
		}
		if (n >= 9 && buf[0] == 'O' && buf[1] == 'G' && buf[2] == 'R' && buf[3] == 'L') {
			relay(l, buf, n, &from);
			continue;
		}
		u8 kind;
		if (bust_rz_read_head(buf, n, &kind)) {
			request(l, kind, buf + 6, n - 6, &from);
		}
	}
	if (now_us - l->last_sweep > 1000000u) {
		l->last_sweep = now_us;
		sweep(l);
	}
}
