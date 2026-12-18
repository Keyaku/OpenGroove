/* udp_link.c — a netplay link over UDP: datagrams with the link's own sequence numbers, acknowledgements and resends. */
#include "udp_link.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "group.h"
#include "wire.h"

enum {
	OUT_Q = 512,                     /* messages sent and not yet acknowledged */
	AHEAD = 256,                     /* messages received past a missing one */
	READY_Q = 512,                   /* messages received in order, not yet taken */
	HEAD = 12,                       /* magic and version, kind, 3 reserved, conn */
	DATA_HEAD = HEAD + 15,           /* + ack, clock, echo, hold, count */
	RELAY_HEAD = 9                   /* "OGRL", token, side */
};

#define KEEPALIVE_US    200000u      /* an empty DATA when nothing went for this long */
#define TIMEOUT_US    12000000u      /* nothing came for this long: closed (past the session's own limit, BUST_SESSION_QUIET_US) */
#define CONNECT_US     10000000u     /* a guest's or a punch's whole try */
#define HELLO_EVERY_US  200000u      /* CONNECT / PUNCH repeated */
#define GROUP_EVERY_US  500000u      /* a host's beacon by the group, at most this often */
#define RTO_MIN_US       40000u
#define RTO_MAX_US     1000000u

typedef enum { ROLE_HOST, ROLE_GUEST, ROLE_PUNCH } udp_role;

typedef struct {
	u32 seq;
	u16 len;
	u64 sent_us;                     /* 0: not yet sent */
	u8 bytes[BUST_NET_LINK_MAX];
} out_msg;

typedef struct {
	bool on;
	u16 len;
	u8 bytes[BUST_NET_LINK_MAX];
} held_msg;

enum { CHILDREN = 8 };

typedef struct udp_link udp_link;
struct udp_link {
	bust_link base;
	bust_sock sock;
	udp_role role;
	/* a host's further guests (spectators): children on its socket, which it reads for them */
	udp_link *parent;                /* a child's host (the socket is the host's) */
	udp_link *child[CHILDREN];
	int children;
	bool more;                       /* a host: other ends' CONNECTs make children */
	udp_link *fresh[CHILDREN];       /* children not yet taken */
	int fresh_count;
	u32 conn;
	bool bound;                      /* `peer` is the other end */
	bust_addr peer;
	bust_addr cand[8];
	int cands;
	bool relay_on;
	bool relay_set;                  /* the relay is known, for when the punch gives up or the other end turns it on */
	bust_addr relay;
	u32 relay_token;
	u8 relay_side;
	u8 beacon[BUST_UDP_BEACON_MAX];
	int beacon_len;
	bust_group group;                /* a host with a beacon: the local network's probes by the group */
	u64 group_sent;
	/* sending */
	out_msg out[OUT_Q];
	int out_head, out_count;
	u32 next_seq;
	/* receiving */
	u32 expect;
	held_msg ahead[AHEAD];
	held_msg ready[READY_Q];
	int ready_head, ready_count;
	bool ack_owed;
	/* the clock */
	u64 now, start_us, last_recv_us, last_send_us, last_hello_us;
	u32 peer_ts;                     /* the other end's last clock, ms */
	u64 peer_ts_at;
	u32 srtt_us, rttvar_us;
	float loss;
	u32 loss_seq;
};

static u32 rto(udp_link const *const u)
{
	u32 r = u->srtt_us ? u->srtt_us + 4 * u->rttvar_us : 200000u;
	return r < RTO_MIN_US ? RTO_MIN_US : r > RTO_MAX_US ? RTO_MAX_US : r;
}

static int head(u8 *const p, u8 const kind, u32 const conn)
{
	p[0] = 'O';
	p[1] = 'G';
	p[2] = 'N';
	p[3] = 1;
	p[4] = kind;
	p[5] = p[6] = p[7] = 0;
	wr32(p + 8, conn);
	return HEAD;
}

/* A datagram out, through the relay when it is on; the test's loss drops some. */
static void emit(udp_link *const u, bust_addr const *const to, u8 const *const p, int const len)
{
	if (u->loss > 0.0f) {
		u->loss_seq = u->loss_seq * 1103515245u + 12345u;
		if ((float)((u->loss_seq >> 8) & 0xffff) / 65536.0f < u->loss) {
			return;
		}
	}
	if (u->relay_on) {
		u8 w[BUST_UDP_MTU + RELAY_HEAD];
		w[0] = 'O';
		w[1] = 'G';
		w[2] = 'R';
		w[3] = 'L';
		wr32(w + 4, u->relay_token);
		w[8] = u->relay_side;
		memcpy(w + RELAY_HEAD, p, (size_t)len);
		bust_sock_sendto(u->sock, w, len + RELAY_HEAD, &u->relay);
	} else {
		bust_sock_sendto(u->sock, p, len, to);
	}
	u->base.sent_bytes += (u64)len;
	u->last_send_us = u->now;
}

static void send_kind(udp_link *const u, bust_addr const *const to, u8 const kind, u8 const why)
{
	u8 p[16];
	int n = head(p, kind, u->conn);
	if (kind == BUST_UDP_CLOSE) {
		p[n++] = why;
	}
	emit(u, to, p, n);
}

static void opened(udp_link *const u, bust_addr const *const from)
{
	if (!u->bound) {
		u->peer = *from;
		u->bound = true;
	}
	if (u->base.state == BUST_LINK_CONNECTING) {
		u->base.state = BUST_LINK_OPEN;
		char a[52];
		bust_addr_text(&u->peer, a, sizeof(a));
		if (!u->base.what[0] || u->role != ROLE_GUEST) {
			snprintf(u->base.what, sizeof(u->base.what), "%s%s", a, u->relay_on ? " (relayed)" : "");
		}
		bust_log("net: UDP link open with %s", u->base.what);
	}
	u->last_recv_us = u->now;
}

/* A message in order goes to the ready queue, then the ones held behind it. */
static void deliver(udp_link *const u, u8 const *const bytes, int const len)
{
	if (u->ready_count >= READY_Q) {
		bust_link_fail(&u->base, "the received messages were not taken");
		return;
	}
	held_msg *const r = &u->ready[(u->ready_head + u->ready_count) % READY_Q];
	r->len = (u16)len;
	memcpy(r->bytes, bytes, (size_t)len);
	u->ready_count++;
	u->expect++;
	while (u->ahead[u->expect % AHEAD].on) {
		held_msg *const h = &u->ahead[u->expect % AHEAD];
		h->on = false;
		if (u->ready_count >= READY_Q) {
			bust_link_fail(&u->base, "the received messages were not taken");
			return;
		}
		u->ready[(u->ready_head + u->ready_count) % READY_Q] = *h;
		u->ready_count++;
		u->expect++;
	}
}

static void take_data(udp_link *const u, u8 const *const p, int const len)
{
	if (len < DATA_HEAD) {
		return;
	}
	u32 const ack = rd32(p + 12);
	u32 const ts = rd32(p + 16);
	u32 const echo = rd32(p + 20);
	u32 const hold = rd16(p + 24);
	int const count = p[26];
	/* acknowledged: everything before `ack` */
	while (u->out_count > 0 && (s32)(u->out[u->out_head].seq - ack) < 0) {
		u->out_head = (u->out_head + 1) % OUT_Q;
		u->out_count--;
	}
	u->peer_ts = ts;
	u->peer_ts_at = u->now;
	if (echo) {
		s64 const rtt = (s64)(u32)(u->now / 1000u) - (s64)echo - (s64)hold;
		if (rtt >= 0 && rtt < 10000) {
			u32 const r = (u32)rtt * 1000u;
			if (!u->srtt_us) {
				u->srtt_us = r;
				u->rttvar_us = r / 2;
			} else {
				u32 const d = r > u->srtt_us ? r - u->srtt_us : u->srtt_us - r;
				u->rttvar_us = (3 * u->rttvar_us + d) / 4;
				u->srtt_us = (7 * u->srtt_us + r) / 8;
			}
			u->base.rtt_us = u->srtt_us;
		}
	}
	int off = DATA_HEAD;
	for (int i = 0; i < count && off + 6 <= len; i++) {
		u32 const seq = rd32(p + off);
		int const n = rd16(p + off + 4);
		off += 6;
		if (n <= 0 || n > BUST_NET_LINK_MAX || off + n > len) {
			break;
		}
		u->ack_owed = true;
		s32 const d = (s32)(seq - u->expect);
		if (d == 0) {
			deliver(u, p + off, n);
		} else if (d > 0 && d < AHEAD) {
			held_msg *const h = &u->ahead[seq % AHEAD];
			h->on = true;
			h->len = (u16)n;
			memcpy(h->bytes, p + off, (size_t)n);
		}
		off += n;
	}
}

static void answer_probe(udp_link *const u, bust_addr const *const from)
{
	if (u->role != ROLE_HOST || u->beacon_len <= 0) {
		return;
	}
	u8 p[16 + BUST_UDP_BEACON_MAX];
	int const n = head(p, BUST_UDP_BEACON, 0);
	memcpy(p + n, u->beacon, (size_t)u->beacon_len);
	bust_sock_sendto(u->sock, p, n + u->beacon_len, from);   /* never through the relay: a LAN's own answer */
}

/* The probes that came by the group: answered straight (which opens this device's firewall to the prober) and by the group
 * (which the prober's lets in). */
static void pump_group(udp_link *const u)
{
	u8 p[BUST_GROUP_MAX];
	bust_addr from;
	int len;
	while ((len = bust_group_recv(&u->group, p, sizeof(p), &from, u->now)) > 0) {
		if (len < HEAD || p[0] != 'O' || p[1] != 'G' || p[2] != 'N' || p[3] != 1 || p[4] != BUST_UDP_PROBE
			|| rd32(p + 8) != bust_sock_port(u->sock)) {
			continue;
		}
		answer_probe(u, &from);
		if (!u->group_sent || u->now - u->group_sent >= GROUP_EVERY_US) {
			u->group_sent = u->now;
			u8 b[HEAD + BUST_UDP_BEACON_MAX];
			int const n = head(b, BUST_UDP_BEACON, 0);
			memcpy(b + n, u->beacon, (size_t)u->beacon_len);
			bust_group_send(u->sock, b, n + u->beacon_len);
		}
	}
}

static void relay_on(udp_link *const u)
{
	u->relay_on = true;
	u->bound = true;
	u->peer = u->relay;
	u->start_us = u->now;
	u->last_recv_us = u->now;
	u->last_hello_us = 0;
	if (u->role == ROLE_PUNCH) {
		u->cand[0] = u->relay;
		u->cands = 1;
	}
	if (u->base.state == BUST_LINK_OPEN) {
		char a[52];
		bust_addr_text(&u->relay, a, sizeof(a));
		snprintf(u->base.what, sizeof(u->base.what), "%s (relayed)", a);
	}
	bust_log("net: UDP link through the relay");
}

static udp_link *udp_new(bust_sock sock, udp_role role);

/* The host's child for that end and connection, NULL none. */
static udp_link *child_of(udp_link const *const u, bust_addr const *const a, u32 const conn)
{
	for (int i = 0; i < u->children; i++) {
		if (u->child[i]->conn == conn && bust_addr_equal(&u->child[i]->peer, a)) {
			return u->child[i];
		}
	}
	return NULL;
}

/* A further guest on the host's socket, open at once (NULL: the host takes none, or has its fill). */
static udp_link *child_new(udp_link *const u, bust_addr const *const a, u32 const conn)
{
	if (!u->more || u->children >= CHILDREN || u->fresh_count >= CHILDREN) {
		return NULL;
	}
	udp_link *const c = udp_new(u->sock, ROLE_HOST);
	if (!c) {
		return NULL;
	}
	c->parent = u;
	c->conn = conn;
	c->now = u->now;
	opened(c, a);
	u->child[u->children++] = c;
	u->fresh[u->fresh_count++] = c;
	return c;
}

static void take(udp_link *const u, u8 *p, int len, bust_addr const *const from)
{
	bool via_relay = false;
	if (len >= RELAY_HEAD && p[0] == 'O' && p[1] == 'G' && p[2] == 'R' && p[3] == 'L') {
		if (!u->relay_set || !bust_addr_equal(from, &u->relay) || rd32(p + 4) != u->relay_token) {
			return;
		}
		if (!u->relay_on) {
			relay_on(u);   /* the other end went through the relay: so does this one */
		}
		p += RELAY_HEAD;
		len -= RELAY_HEAD;
		via_relay = true;
	}
	if (len < 12 || p[0] != 'O' || p[1] != 'G' || p[2] != 'N' || p[3] != 1) {
		return;
	}
	u8 const kind = p[4];
	u32 const conn = rd32(p + 8);
	if (kind == BUST_UDP_PROBE) {
		answer_probe(u, from);
		return;
	}
	bust_addr const *const src = via_relay ? &u->relay : from;
	if (u->base.state == BUST_LINK_CLOSED) {
		return;
	}
	if (u->role == ROLE_HOST && kind == BUST_UDP_CONNECT) {
		if (!u->bound) {
			u->conn = conn;
			opened(u, src);
		}
		udp_link *c = child_of(u, src, conn);
		if (bust_addr_equal(src, &u->peer) && conn == u->conn) {
			send_kind(u, src, BUST_UDP_ACCEPT, 0);
		} else if (c || (c = child_new(u, src, conn)) != NULL) {
			send_kind(c, src, BUST_UDP_ACCEPT, 0);
		} else {
			static u32 told;
			if (told != conn) {
				told = conn;
				char a[52];
				bust_addr_text(src, a, sizeof(a));
				bust_log("net: %s turned away: %s", a, u->more ? "the spectators are full" : "the host has its guest");
			}
			u32 const keep = u->conn;
			u->conn = conn;
			send_kind(u, src, BUST_UDP_CLOSE, 1);   /* busy: one guest */
			u->conn = keep;
		}
		return;
	}
	if (conn != u->conn || (u->bound && !bust_addr_equal(src, &u->peer))) {
		udp_link *const c = u->children ? child_of(u, src, conn) : NULL;
		if (c) {
			take(c, p, len, src);   /* a child's datagram (no relay: a spectator comes straight) */
		}
		return;
	}
	switch (kind) {
	case BUST_UDP_ACCEPT:
		if (u->role == ROLE_GUEST) {
			opened(u, src);
		}
		break;
	case BUST_UDP_PUNCH:
		if (u->role == ROLE_PUNCH) {
			bool const was = u->base.state == BUST_LINK_OPEN;
			opened(u, src);
			if (!was) {
				send_kind(u, src, BUST_UDP_PUNCH, 0);
			}
		}
		break;
	case BUST_UDP_DATA:
		if (u->role != ROLE_HOST || u->bound) {
			opened(u, src);
			take_data(u, p, len);
		}
		break;
	case BUST_UDP_CLOSE:
		if (u->bound) {
			bust_link_fail(&u->base, len > 12 && p[12] == 1 ? "the host has a guest already" : "the other end closed");
		}
		break;
	default:
		break;
	}
	if (u->bound) {
		u->last_recv_us = u->now;
		u->base.recv_bytes += (u64)len;
	}
}

/* DATA datagrams: the acknowledgement, the clocks and the messages due; an empty one keeps the link alive. */
static void flush(udp_link *const u)
{
	u32 const timeout = rto(u);
	int i = 0;
	int sent = 0;
	do {
		u8 p[BUST_UDP_MTU];
		int n = head(p, BUST_UDP_DATA, u->conn);
		wr32(p + 12, u->expect);
		wr32(p + 16, (u32)(u->now / 1000u) | 1u);   /* never 0: 0 is "no clock" */
		wr32(p + 20, u->peer_ts);
		u64 const held = u->peer_ts ? (u->now - u->peer_ts_at) / 1000u : 0;
		wr16(p + 24, (u16)(held > 0xffff ? 0xffff : held));
		n = DATA_HEAD;
		int count = 0;
		for (; i < u->out_count && count < 255; i++) {
			out_msg *const m = &u->out[(u->out_head + i) % OUT_Q];
			if (m->sent_us && u->now - m->sent_us < timeout) {
				continue;
			}
			if (n + 6 + m->len > BUST_UDP_MTU) {
				break;
			}
			wr32(p + n, m->seq);
			wr16(p + n + 4, m->len);
			memcpy(p + n + 6, m->bytes, m->len);
			n += 6 + m->len;
			m->sent_us = u->now;
			count++;
		}
		p[26] = (u8)count;
		if (count == 0 && !u->ack_owed && u->now - u->last_send_us < KEEPALIVE_US) {
			break;
		}
		emit(u, &u->peer, p, n);
		u->ack_owed = false;
		sent++;
	} while (i < u->out_count && sent < 8);
}

static bool udp_send(bust_link *const l, u8 const *const msg, int const len)
{
	udp_link *const u = (udp_link *)l;
	if (len <= 0 || len > BUST_NET_LINK_MAX || u->out_count >= OUT_Q) {
		if (u->out_count >= OUT_Q) {
			bust_link_fail(l, "the other end acknowledges nothing");
		}
		return false;
	}
	out_msg *const m = &u->out[(u->out_head + u->out_count) % OUT_Q];
	m->seq = u->next_seq++;
	m->len = (u16)len;
	m->sent_us = 0;
	memcpy(m->bytes, msg, (size_t)len);
	u->out_count++;
	return true;
}

static int udp_recv(bust_link *const l, u8 *const buf, int const cap)
{
	udp_link *const u = (udp_link *)l;
	if (u->ready_count <= 0 || u->ready[u->ready_head].len > cap) {
		return 0;
	}
	held_msg const *const r = &u->ready[u->ready_head];
	memcpy(buf, r->bytes, r->len);
	u->ready_head = (u->ready_head + 1) % READY_Q;
	u->ready_count--;
	return r->len;
}

static void udp_pump(bust_link *const l, u64 const now_us)
{
	udp_link *const u = (udp_link *)l;
	u->now = now_us;
	if (!u->start_us) {
		u->start_us = now_us;
		u->last_recv_us = now_us;
	}
	u8 buf[BUST_UDP_MTU + RELAY_HEAD + 64];
	for (int k = 0; k < 256 && !u->parent; k++) {   /* a child's datagrams come through its host's reads */
		bust_addr from;
		int const n = bust_sock_recvfrom(u->sock, buf, sizeof(buf), &from);
		if (n <= 0) {
			break;
		}
		take(u, buf, n, &from);
	}
	pump_group(u);
	if (l->state == BUST_LINK_CLOSED) {
		return;
	}
	if (l->state == BUST_LINK_CONNECTING) {
		if (u->role == ROLE_PUNCH && u->relay_set && !u->relay_on && now_us - u->start_us > BUST_UDP_PUNCH_RELAY_US) {
			relay_on(u);   /* no way through the routers: the relay */
		}
		if (u->role != ROLE_HOST && now_us - u->start_us > CONNECT_US) {
			bust_link_fail(l, u->role == ROLE_PUNCH ? "no way through the routers" : "no answer from the host");
			return;
		}
		if (u->role != ROLE_HOST && (!u->last_hello_us || now_us - u->last_hello_us >= HELLO_EVERY_US)) {
			u->last_hello_us = now_us;
			for (int i = 0; i < (u->relay_on ? 1 : u->cands); i++) {
				send_kind(u, &u->cand[i], u->role == ROLE_GUEST ? BUST_UDP_CONNECT : BUST_UDP_PUNCH, 0);
			}
		}
		return;
	}
	if (now_us - u->last_recv_us > TIMEOUT_US) {
		bust_link_fail(l, "no answer for %u s", (unsigned)(TIMEOUT_US / 1000000u));
		return;
	}
	if (u->role == ROLE_PUNCH && now_us - u->start_us < 2000000u && now_us - u->last_hello_us >= HELLO_EVERY_US) {
		/* the other end may still be punching: a few more for its side of the NATs */
		u->last_hello_us = now_us;
		send_kind(u, &u->peer, BUST_UDP_PUNCH, 0);
	}
	flush(u);
}

static void udp_free(bust_link *const l)
{
	udp_link *const u = (udp_link *)l;
	if (u->bound && l->state == BUST_LINK_OPEN && u->sock != BUST_SOCK_NONE) {
		for (int i = 0; i < 3; i++) {
			send_kind(u, &u->peer, BUST_UDP_CLOSE, 0);
		}
	}
	if (u->parent) {   /* a child: off its host's lists; the socket is the host's */
		udp_link *const h = u->parent;
		for (int i = 0; i < h->children; i++) {
			if (h->child[i] == u) {
				h->child[i] = h->child[--h->children];
				break;
			}
		}
		for (int i = 0; i < h->fresh_count; i++) {
			if (h->fresh[i] == u) {
				h->fresh[i] = h->fresh[--h->fresh_count];
				break;
			}
		}
		free(u);
		return;
	}
	for (int i = 0; i < u->children; i++) {   /* the host goes: its children lose the socket */
		udp_link *const c = u->child[i];
		c->parent = NULL;
		c->sock = BUST_SOCK_NONE;
		bust_link_fail(&c->base, "the host stopped");
	}
	for (int i = 0; i < u->fresh_count; i++) {   /* never taken: nobody else frees them */
		free(u->fresh[i]);
	}
	bust_group_close(&u->group);
	bust_sock_close(u->sock);
	free(u);
}

static bust_link_ops const udp_ops = { udp_send, udp_recv, udp_pump, udp_free };

static udp_link *udp_new(bust_sock const sock, udp_role const role)
{
	if (sock == BUST_SOCK_NONE) {
		return NULL;
	}
	udp_link *const u = calloc(1, sizeof(*u));
	if (!u) {
		bust_sock_close(sock);
		return NULL;
	}
	u->base.ops = &udp_ops;
	u->base.state = BUST_LINK_CONNECTING;
	u->sock = sock;
	u->role = role;
	return u;
}

static bust_sock udp_any(int const family, u16 const port)
{
	bust_sock s = bust_sock_udp(AF_INET6, port);
	if (s == BUST_SOCK_NONE || family == AF_INET) {
		bust_sock_close(s);
		s = bust_sock_udp(AF_INET, port);
	}
	return s;
}

bust_link *bust_udp_link_host(u16 const port)
{
	udp_link *const u = udp_new(udp_any(AF_INET6, port), ROLE_HOST);
	if (!u) {
		return NULL;
	}
	bust_sock_broadcast(u->sock);
	snprintf(u->base.what, sizeof(u->base.what), "port %u", (unsigned)bust_sock_port(u->sock));
	return &u->base;
}

bust_link *bust_udp_link_connect(bust_addr const *const to) { return bust_udp_link_connect_from(udp_any(to->sa.ss_family, 0), to); }

bust_link *bust_udp_link_connect_from(bust_sock const sock, bust_addr const *const to)
{
	udp_link *const u = udp_new(sock, ROLE_GUEST);
	if (!u) {
		return NULL;
	}
	u->cand[0] = *to;
	u->cands = 1;
	u->peer = *to;
	u->bound = true;
	static u32 tries;
	u32 const seed = ((u32)(uintptr_t)u ^ (u32)bust_sock_port(u->sock) << 16 ^ ++tries) * 2654435761u;
	u->conn = seed ? seed : 1;
	bust_addr_text(to, u->base.what, sizeof(u->base.what));
	return &u->base;
}

bust_link *bust_udp_link_punch(bust_sock const sock, bust_addr const *const cands, int const count, u32 const conn)
{
	udp_link *const u = udp_new(sock, ROLE_PUNCH);
	if (!u) {
		return NULL;
	}
	u->cands = count < 8 ? count : 8;
	for (int i = 0; i < u->cands; i++) {
		u->cand[i] = cands[i];
	}
	u->conn = conn;
	return &u->base;
}

void bust_udp_link_relay(bust_link *const l, bust_addr const *const relay, u32 const token, u8 const side, bool const now)
{
	udp_link *const u = (udp_link *)l;
	u->relay_set = true;
	u->relay = *relay;
	u->relay_token = token;
	u->relay_side = side;
	if (now) {
		relay_on(u);
	}
}

bool bust_udp_link_relayed(bust_link const *const l) { return ((udp_link const *)l)->relay_on; }
bool bust_udp_link_is(bust_link const *const l) { return l && l->ops == &udp_ops; }

void bust_udp_link_set_beacon(bust_link *const l, u8 const *const beacon, int const len)
{
	udp_link *const u = (udp_link *)l;
	u->beacon_len = len < 0 ? 0 : len > BUST_UDP_BEACON_MAX ? BUST_UDP_BEACON_MAX : len;
	memcpy(u->beacon, beacon, (size_t)u->beacon_len);
	if (u->role == ROLE_HOST && !u->group.on) {
		bust_group_open(&u->group);
	}
}

u16 bust_udp_link_port(bust_link const *const l) { return bust_sock_port(((udp_link const *)l)->sock); }

void bust_udp_link_set_loss(bust_link *const l, float const loss)
{
	udp_link *const u = (udp_link *)l;
	u->loss = loss;
	u->loss_seq = 12345;
}

void bust_udp_link_more(bust_link *const l, bool const on)
{
	if (bust_udp_link_is(l)) {
		((udp_link *)l)->more = on;
	}
}

bust_link *bust_udp_link_take_more(bust_link *const l)
{
	if (!bust_udp_link_is(l)) {
		return NULL;
	}
	udp_link *const u = (udp_link *)l;
	if (!u->fresh_count) {
		return NULL;
	}
	udp_link *const c = u->fresh[0];
	memmove(u->fresh, u->fresh + 1, sizeof(u->fresh[0]) * (size_t)(u->fresh_count - 1));
	u->fresh_count--;
	return &c->base;
}
