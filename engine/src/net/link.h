/* link.h — a netplay link: whole messages, delivered once and in order, between two devices.
 *
 * The session (net/session.h) speaks only to this interface. Kinds:
 *
 *   UDP      net/udp_link.c: datagrams with the link's own acknowledgements and resends; a host waiting on a port, a guest
 *            joining an address, two ends punching through their NATs, or both through a relay
 *   stream   net/stream_link.c: a reliable byte stream with a length before each message: a TCP socket, a Bluetooth
 *            RFCOMM or L2CAP socket, or bytes a platform's own Bluetooth API carries (Android, Apple)
 *   memory   two links joined in the program (the tests)
 *
 * .claude/docs/engine/NETPLAY.md "Transports".
 */
#ifndef BUST_NET_LINK_H
#define BUST_NET_LINK_H

#include "../util/bust_a_groove.h"

typedef enum {
	BUST_LINK_CONNECTING = 0,  /* not yet joined to the other end */
	BUST_LINK_OPEN,            /* messages go both ways */
	BUST_LINK_CLOSED           /* closed, failed or timed out: `error` says why */
} bust_link_state;

typedef struct bust_link bust_link;

typedef struct {
	/* Queues a whole message (at most BUST_NET_LINK_MAX bytes). False when the link is closed or its queue full. */
	bool (*send)(bust_link *l, u8 const *msg, int len);
	/* The next whole message: its length, 0 when none waits. */
	int (*recv)(bust_link *l, u8 *buf, int cap);
	/* The link's own work at time `now_us`: reading, sending, resending, keeping alive, timing out. Called every pass. */
	void (*pump)(bust_link *l, u64 now_us);
	void (*free)(bust_link *l);
} bust_link_ops;

struct bust_link {
	bust_link_ops const *ops;
	bust_link_state state;
	char what[64];             /* the other end, for the screens and the log: an address, a device's name */
	char error[96];            /* why it closed */
	u32 rtt_us;                /* the round trip as the link measures it, 0 unknown */
	u64 sent_bytes, recv_bytes;
};

static inline bool bust_link_send(bust_link *const l, u8 const *const msg, int const len)
{
	return l && l->state != BUST_LINK_CLOSED && l->ops->send(l, msg, len);
}
static inline int bust_link_recv(bust_link *const l, u8 *const buf, int const cap) { return l ? l->ops->recv(l, buf, cap) : 0; }
static inline void bust_link_pump(bust_link *const l, u64 const now_us)
{
	if (l) {
		l->ops->pump(l, now_us);
	}
}
static inline void bust_link_free(bust_link *const l)
{
	if (l) {
		l->ops->free(l);
	}
}
void bust_link_fail(bust_link *l, char const *fmt, ...);

/* Two links joined in memory: what one sends the other receives `delay_us` later by the receiver's clock (the times its
 * pumps are given; the two ends' clocks may differ). */
void bust_link_mem_pair(bust_link **a, bust_link **b, u64 delay_us);
/* The tests' faults on a memory pair: cut (nothing arrives either way while it lasts, the ends still open; what was sent
 * arrives after, as over a reliable link that resends), break (both ends closed at once, what was under way lost: a stream
 * that broke). */
void bust_link_mem_cut(bust_link *l, bool cut);
void bust_link_mem_break(bust_link *l);

#endif
