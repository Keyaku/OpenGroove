/* stream_link.c — a netplay link over a reliable byte stream. */
#include "stream_link.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "wire.h"

enum {
	OUT_BYTES = 1 << 16,       /* bytes queued for the stream */
	IN_BYTES = 1 << 14         /* bytes read, not yet a whole message */
};

#define KEEPALIVE_US 1000000u
#define TIMEOUT_US  12000000u   /* past the session's own limit (BUST_SESSION_QUIET_US): a drop decides there */
#define CONNECT_US  15000000u

typedef struct {
	bust_link base;
	bust_sock sock;            /* BUST_SOCK_NONE for a pipe */
	bust_stream_pipe pipe;
	bool connecting;
	int packet;                /* a socket of packets (L2CAP's SEQPACKET): a write at most this many bytes (0: a stream) */
	int packet_in;             /* and a read into at least this many (a packet read short loses its rest) */
	u8 *out;
	int out_head, out_count;
	u8 in[IN_BYTES];
	int in_len;
	u64 now, start_us, last_recv_us, last_send_us;
} stream_link;

static int raw_write(stream_link *const s, u8 const *const p, int const n)
{
	if (s->sock == BUST_SOCK_NONE) {
		return s->pipe.write(s->pipe.user, p, n);
	}
	return bust_sock_send(s->sock, p, s->packet && n > s->packet ? s->packet : n);
}

static int raw_read(stream_link *const s, u8 *const p, int const n)
{
	return s->sock != BUST_SOCK_NONE ? bust_sock_recv(s->sock, p, n) : s->pipe.read(s->pipe.user, p, n);
}

static bool queue(stream_link *const s, u8 const *const p, int const n)
{
	if (s->out_count + n > OUT_BYTES) {
		bust_link_fail(&s->base, "the other end reads nothing");
		return false;
	}
	for (int i = 0; i < n; i++) {
		s->out[(s->out_head + s->out_count + i) % OUT_BYTES] = p[i];
	}
	s->out_count += n;
	return true;
}

static void drain(stream_link *const s)
{
	while (s->out_count > 0) {
		int const run = s->out_head + s->out_count > OUT_BYTES ? OUT_BYTES - s->out_head : s->out_count;
		int const n = raw_write(s, s->out + s->out_head, run);
		if (n < 0) {
			bust_link_fail(&s->base, "the stream broke");
			return;
		}
		if (n == 0) {
			return;
		}
		s->out_head = (s->out_head + n) % OUT_BYTES;
		s->out_count -= n;
		s->base.sent_bytes += (u64)n;
		s->last_send_us = s->now;
	}
}

static bool stream_send(bust_link *const l, u8 const *const msg, int const len)
{
	stream_link *const s = (stream_link *)l;
	if (len <= 0 || len > BUST_NET_LINK_MAX) {
		return false;
	}
	u8 h[2];
	wr16(h, (u16)len);
	return queue(s, h, 2) && queue(s, msg, len);
}

static int stream_recv(bust_link *const l, u8 *const buf, int const cap)
{
	stream_link *const s = (stream_link *)l;
	for (;;) {
		if (s->in_len < 2) {
			return 0;
		}
		int const n = rd16(s->in);
		if (n > BUST_NET_LINK_MAX) {
			bust_link_fail(l, "a message of %d bytes", n);
			return 0;
		}
		if (s->in_len < 2 + n || n > cap) {
			return 0;
		}
		memcpy(buf, s->in + 2, (size_t)n);
		memmove(s->in, s->in + 2 + n, (size_t)(s->in_len - 2 - n));
		s->in_len -= 2 + n;
		if (n > 0) {
			return n;   /* an empty one is the keep-alive */
		}
	}
}

static void stream_pump(bust_link *const l, u64 const now_us)
{
	stream_link *const s = (stream_link *)l;
	s->now = now_us;
	if (!s->start_us) {
		s->start_us = now_us;
		s->last_recv_us = now_us;
	}
	if (l->state == BUST_LINK_CLOSED) {
		return;
	}
	if (s->connecting) {
		int const c = bust_sock_connected(s->sock);
		if (c < 0) {
			bust_link_fail(l, "no answer from %s", l->what);
			return;
		}
		if (c == 0) {
			if (now_us - s->start_us > CONNECT_US) {
				bust_link_fail(l, "no answer from %s", l->what);
			}
			return;
		}
		s->connecting = false;
		s->last_recv_us = now_us;
	}
	if (l->state == BUST_LINK_CONNECTING) {
		l->state = BUST_LINK_OPEN;
		bust_log("net: stream link open with %s", l->what);
	}
	while (s->in_len < IN_BYTES && IN_BYTES - s->in_len >= s->packet_in) {   /* a packet read short loses its rest: whole ones only */
		int const n = raw_read(s, s->in + s->in_len, IN_BYTES - s->in_len);
		if (n < 0) {
			bust_link_fail(l, "the other end closed");
			return;
		}
		if (n == 0) {
			break;
		}
		s->in_len += n;
		l->recv_bytes += (u64)n;
		s->last_recv_us = now_us;
	}
	if (now_us - s->last_recv_us > TIMEOUT_US) {
		bust_link_fail(l, "no answer for %u s", (unsigned)(TIMEOUT_US / 1000000u));
		return;
	}
	if (s->out_count == 0 && now_us - s->last_send_us > KEEPALIVE_US) {
		u8 const z[2] = { 0, 0 };
		queue(s, z, 2);
	}
	drain(s);
}

static void stream_free(bust_link *const l)
{
	stream_link *const s = (stream_link *)l;
	if (s->sock != BUST_SOCK_NONE) {
		bust_sock_close(s->sock);
	} else if (s->pipe.close) {
		s->pipe.close(s->pipe.user);
	}
	free(s->out);
	free(s);
}

static bust_link_ops const stream_ops = { stream_send, stream_recv, stream_pump, stream_free };

static stream_link *stream_new(char const *const what)
{
	stream_link *const s = calloc(1, sizeof(*s));
	if (!s) {
		return NULL;
	}
	s->out = malloc(OUT_BYTES);
	if (!s->out) {
		free(s);
		return NULL;
	}
	s->base.ops = &stream_ops;
	s->base.state = BUST_LINK_CONNECTING;
	s->sock = BUST_SOCK_NONE;
	snprintf(s->base.what, sizeof(s->base.what), "%s", what ? what : "?");
	return s;
}

bust_link *bust_stream_link_socket(bust_sock const sock, bool const connecting, char const *const what)
{
	if (sock == BUST_SOCK_NONE) {
		return NULL;
	}
	stream_link *const s = stream_new(what);
	if (!s) {
		bust_sock_close(sock);
		return NULL;
	}
	s->sock = sock;
	s->connecting = connecting;
	return &s->base;
}

bust_link *bust_stream_link_pipe(bust_stream_pipe const *const pipe, char const *const what)
{
	stream_link *const s = stream_new(what);
	if (!s) {
		return NULL;
	}
	s->pipe = *pipe;
	return &s->base;
}

bust_link *bust_stream_link_packets(bust_sock const sock, bool const connecting, char const *const what, int const send_max, int const recv_max)
{
	bust_link *const l = bust_stream_link_socket(sock, connecting, what);
	if (l) {
		stream_link *const s = (stream_link *)l;
		s->packet = send_max > 0 && send_max < IN_BYTES ? send_max : 0;
		s->packet_in = recv_max > 0 && recv_max < IN_BYTES ? recv_max : 0;
	}
	return l;
}
