/* link.c — the links' shared parts, and two links joined in memory (the tests). */
#include "link.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "wire.h"

void bust_link_fail(bust_link *const l, char const *const fmt, ...)
{
	if (l->state == BUST_LINK_CLOSED) {
		return;
	}
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(l->error, sizeof(l->error), fmt, ap);
	va_end(ap);
	l->state = BUST_LINK_CLOSED;
	bust_log("net: link to %s closed: %s", l->what[0] ? l->what : "?", l->error);
}

enum { MEM_QUEUE = 4096 };

typedef struct {
	u64 due;
	int len;
	u8 bytes[BUST_NET_LINK_MAX];
} mem_msg;

typedef struct mem_link {
	bust_link base;
	struct mem_link *peer;
	mem_msg *q;                /* what the peer sent this end, by arrival */
	int head, count;
	u64 now, delay;
	bool peer_gone;
	bool cut;                  /* nothing reaches this end (held until the cut ends, as a reliable link resends) */
} mem_link;

static bool mem_send(bust_link *const l, u8 const *const msg, int const len)
{
	mem_link *const m = (mem_link *)l;
	if (!m->peer || len <= 0 || len > BUST_NET_LINK_MAX || m->peer->count >= MEM_QUEUE) {
		return false;
	}
	mem_link *const p = m->peer;
	mem_msg *const e = &p->q[(p->head + p->count) % MEM_QUEUE];
	e->due = p->now + m->delay;   /* on the receiver's clock: the two ends' clocks may differ */
	e->len = len;
	memcpy(e->bytes, msg, (size_t)len);
	p->count++;
	l->sent_bytes += (u64)len;
	return true;
}

static int mem_recv(bust_link *const l, u8 *const buf, int const cap)
{
	mem_link *const m = (mem_link *)l;
	if (m->cut || m->count <= 0 || m->q[m->head].due > m->now || m->q[m->head].len > cap) {
		return 0;
	}
	mem_msg const *const e = &m->q[m->head];
	memcpy(buf, e->bytes, (size_t)e->len);
	m->head = (m->head + 1) % MEM_QUEUE;
	m->count--;
	l->recv_bytes += (u64)e->len;
	return e->len;
}

static void mem_pump(bust_link *const l, u64 const now_us)
{
	mem_link *const m = (mem_link *)l;
	m->now = now_us;
	if (m->peer_gone && m->count == 0) {
		bust_link_fail(l, "the other end closed");
	}
}

static void mem_free(bust_link *const l)
{
	mem_link *const m = (mem_link *)l;
	if (m->peer) {
		m->peer->peer = NULL;
		m->peer->peer_gone = true;
	}
	free(m->q);
	free(m);
}

static bust_link_ops const mem_ops = { mem_send, mem_recv, mem_pump, mem_free };

void bust_link_mem_pair(bust_link **const a, bust_link **const b, u64 const delay_us)
{
	mem_link *const x = calloc(1, sizeof(*x)), *const y = calloc(1, sizeof(*y));
	x->q = calloc(MEM_QUEUE, sizeof(mem_msg));
	y->q = calloc(MEM_QUEUE, sizeof(mem_msg));
	x->base.ops = y->base.ops = &mem_ops;
	x->base.state = y->base.state = BUST_LINK_OPEN;
	snprintf(x->base.what, sizeof(x->base.what), "memory B");
	snprintf(y->base.what, sizeof(y->base.what), "memory A");
	x->base.rtt_us = y->base.rtt_us = (u32)(2 * delay_us);
	x->peer = y;
	y->peer = x;
	x->delay = y->delay = delay_us;
	*a = &x->base;
	*b = &y->base;
}

void bust_link_mem_cut(bust_link *const l, bool const cut)
{
	mem_link *const m = (mem_link *)l;
	m->cut = cut;
	if (m->peer) {
		m->peer->cut = cut;
	}
}

void bust_link_mem_break(bust_link *const l)
{
	mem_link *const m = (mem_link *)l;
	m->count = 0;   /* what was under way is lost with the stream */
	bust_link_fail(l, "the stream broke");
	if (m->peer) {
		m->peer->count = 0;
		bust_link_fail(&m->peer->base, "the stream broke");
	}
}
