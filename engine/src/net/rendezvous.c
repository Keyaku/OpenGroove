/* rendezvous.c — meeting over the internet: the player's side of the rendezvous. */
#include "rendezvous.h"

#include <stdio.h>
#include <string.h>

#include "discover.h"
#include "udp_link.h"

#define RESEND_US   1000000u
#define GIVE_UP_US 10000000u   /* no answer at all */
#define STALL_US    2000000u   /* a gap between two pumps longer than this: the device was busy */

int bust_rz_write_head(u8 *const out, u8 const kind)
{
	out[0] = 'O';
	out[1] = 'G';
	out[2] = 'R';
	out[3] = 'Z';
	out[4] = BUST_RZ_VERSION;
	out[5] = kind;
	return 6;
}

bool bust_rz_read_head(u8 const *const in, int const len, u8 *const kind)
{
	if (len < 6 || in[0] != 'O' || in[1] != 'G' || in[2] != 'R' || in[3] != 'Z' || in[4] != BUST_RZ_VERSION) {
		return false;
	}
	*kind = in[5];
	return true;
}

void bust_rz_code_clean(char const *const in, char out[BUST_RZ_CODE + 1])
{
	int n = 0;
	for (char const *p = in ? in : ""; *p && n < BUST_RZ_CODE; p++) {
		char c = *p;
		if (c >= 'a' && c <= 'z') {
			c = (char)(c - 'a' + 'A');
		}
		if (c && strchr(BUST_RZ_ALPHABET, c)) {
			out[n++] = c;
		}
	}
	out[n] = 0;
}

static void fail(bust_rendezvous *const rz, char const *const why)
{
	rz->state = BUST_RZ_FAILED;
	snprintf(rz->error, sizeof(rz->error), "%s", why);
	bust_log("net: rendezvous: %s", why);
}

bool bust_rz_start(bust_rendezvous *const rz, char const *const server, bust_rz_kind const kind, char const *const code,
	bust_msg_hello const *const hello)
{
	memset(rz, 0, sizeof(*rz));
	rz->sock = BUST_SOCK_NONE;
	rz->kind = kind;
	if (!server || !server[0]) {
		fail(rz, "no server set");
		return false;
	}
	if (!bust_addr_parse(server, BUST_RZ_PORT, &rz->server)) {
		fail(rz, "the server's name does not resolve");
		return false;
	}
	rz->sock = bust_sock_udp(rz->server.sa.ss_family == AF_INET6 ? AF_INET6 : AF_INET, 0);
	if (rz->sock == BUST_SOCK_NONE) {
		fail(rz, "no socket");
		return false;
	}
	u8 *const p = rz->request;
	int n = bust_rz_write_head(p, (u8)kind);
	if (kind == BUST_RZ_JOIN) {
		char c[BUST_RZ_CODE + 1];
		bust_rz_code_clean(code, c);
		if ((int)strlen(c) != BUST_RZ_CODE) {
			fail(rz, "a room's code is six letters");
			return false;
		}
		memcpy(p + n, c, BUST_RZ_CODE);
		n += BUST_RZ_CODE;
		snprintf(rz->code, sizeof(rz->code), "%s", c);
	}
	wr16(p + n, hello->proto ? hello->proto : BUST_NET_PROTO);
	p[n + 2] = hello->edition;
	wr32(p + n + 3, hello->content);
	n += 7;
	memset(p + n, 0, BUST_NET_NAME);
	memcpy(p + n, hello->name, strnlen(hello->name, BUST_NET_NAME - 1));
	n += BUST_NET_NAME;
	/* this device's address on its own network: two players behind one router reach each other there */
	char local[1][48];
	bust_addr own;
	if (bust_net_local_addresses(local, 1) == 1 && bust_addr_parse(local[0], bust_sock_port(rz->sock), &own)) {
		n += bust_addr_pack(&own, p + n);
	} else {
		p[n++] = 0;
	}
	rz->request_len = n;
	rz->state = BUST_RZ_ASKING;
	return true;
}

static void take(bust_rendezvous *const rz, u8 const *const p, int const len)
{
	u8 kind;
	if (!bust_rz_read_head(p, len, &kind)) {
		return;
	}
	rz->last_heard = rz->now;
	switch (kind) {
	case BUST_RZ_ROOM:
		if (len >= 6 + BUST_RZ_CODE + 4) {
			memcpy(rz->code, p + 6, BUST_RZ_CODE);
			rz->code[BUST_RZ_CODE] = 0;
			rz->token = rd32(p + 6 + BUST_RZ_CODE);
			if (rz->state == BUST_RZ_ASKING) {
				bust_log("net: rendezvous: room %s made", rz->code);
			}
			rz->state = BUST_RZ_WAITING;
		}
		break;
	case BUST_RZ_PEER: {
		if (len < 6 + 9 || rz->state == BUST_RZ_PAIRED) {
			break;
		}
		rz->token = rd32(p + 6);
		rz->conn = rd32(p + 10);
		rz->side = p[14] & 1;
		int off = 15;
		int const a = bust_addr_unpack(p + off, len - off, &rz->peer_public);
		if (!a) {
			break;
		}
		off += a;
		int const b = off < len ? bust_addr_unpack(p + off, len - off, &rz->peer_private) : 0;
		rz->peer_private_on = b > 0;
		off += b ? b : 1;
		if (off + BUST_NET_NAME <= len) {
			memcpy(rz->peer_name, p + off, BUST_NET_NAME - 1);
			rz->peer_name[BUST_NET_NAME - 1] = 0;
		}
		char t[64];
		bust_addr_text(&rz->peer_public, t, sizeof(t));
		bust_log("net: rendezvous: paired with %s at %s, side %u", rz->peer_name, t, (unsigned)rz->side);
		rz->state = BUST_RZ_PAIRED;
		break;
	}
	case BUST_RZ_ERROR: {
		static char const *const why[] = { "the server refused", "no room has that code", "the room is full",
			"the other player has another version of the game", "the server is full" };
		u8 const w = len > 6 && p[6] < 5 ? p[6] : 0;
		fail(rz, why[w]);
		break;
	}
	default:
		break;
	}
}

void bust_rz_pump(bust_rendezvous *const rz, u64 const now_us)
{
	u64 const before = rz->now;
	rz->now = now_us;
	if (rz->state != BUST_RZ_ASKING && rz->state != BUST_RZ_WAITING) {
		return;
	}
	if (!rz->started) {
		rz->started = now_us;
		rz->last_heard = now_us;
	} else if (now_us - before > STALL_US) {
		rz->last_heard = now_us;   /* this device was busy (nothing pumped): the server's silence is not counted */
	}
	u8 buf[256];
	bust_addr from;
	int n;
	while ((n = bust_sock_recvfrom(rz->sock, buf, sizeof(buf), &from)) > 0) {
		if (bust_addr_equal(&from, &rz->server)) {
			take(rz, buf, n);
		}
	}
	if (rz->state != BUST_RZ_ASKING && rz->state != BUST_RZ_WAITING) {
		return;
	}
	if (now_us - rz->last_heard > GIVE_UP_US) {
		fail(rz, rz->state == BUST_RZ_ASKING ? "no answer from the server" : "the server stopped answering");
		return;
	}
	if (!rz->last_sent || now_us - rz->last_sent >= RESEND_US) {
		rz->last_sent = now_us;
		bust_sock_sendto(rz->sock, rz->request, rz->request_len, &rz->server);
	}
}

void bust_rz_stop(bust_rendezvous *const rz)
{
	if (rz->sock != BUST_SOCK_NONE) {
		if (rz->state == BUST_RZ_ASKING || rz->state == BUST_RZ_WAITING) {
			u8 p[16];
			int const n = bust_rz_write_head(p, BUST_RZ_CANCEL);
			wr32(p + n, rz->token);
			bust_sock_sendto(rz->sock, p, n + 4, &rz->server);
		}
		bust_sock_close(rz->sock);
		rz->sock = BUST_SOCK_NONE;
	}
	rz->state = BUST_RZ_IDLE;
}

bust_link *bust_rz_link(bust_rendezvous *const rz)
{
	if (rz->state != BUST_RZ_PAIRED || rz->sock == BUST_SOCK_NONE) {
		return NULL;
	}
	bust_addr cands[2];
	int count = 0;
	cands[count++] = rz->peer_public;
	if (rz->peer_private_on && !bust_addr_equal(&rz->peer_private, &rz->peer_public)) {
		cands[count++] = rz->peer_private;
	}
	bust_link *const l = bust_udp_link_punch(rz->sock, cands, count, rz->conn);
	rz->sock = BUST_SOCK_NONE;   /* the link's now */
	if (l) {
		bust_udp_link_relay(l, &rz->server, rz->token, rz->side, false);
		snprintf(l->what, sizeof(l->what), "%.40s (internet)", rz->peer_name[0] ? rz->peer_name : "?");
	}
	rz->state = BUST_RZ_IDLE;
	return l;
}
