/* portmap.h — asking the router to forward a UDP port to this device: PCP, NAT-PMP, UPnP.
 *
 * A router that forwards the friends' port (net/presence.h) lets a friend reach this device even when its own router
 * and this one cannot punch through to each other (a symmetric NAT on one side). The router is asked in the protocols
 * routers speak, the cheapest first: PCP (RFC 6887) and NAT-PMP (RFC 6886), one datagram each way to the gateway's port
 * 5351, then UPnP's Internet Gateway Device through miniupnpc (third_party/miniupnpc), asking the gateway straight before
 * searching the network (a firewall lets in the answer to a datagram sent to that address, not to a multicast). The
 * mapping asks for the socket's own port outside (the router may give another), for an hour; it is renewed while the
 * presence runs and removed when the presence stops. Every call blocks: the app runs them on a thread of their own.
 * .claude/docs/engine/NETPLAY.md "Port mapping".
 */
#ifndef BUST_NET_PORTMAP_H
#define BUST_NET_PORTMAP_H

#include "sock.h"

typedef enum { BUST_PORTMAP_NONE = 0, BUST_PORTMAP_PCP, BUST_PORTMAP_NATPMP, BUST_PORTMAP_UPNP } bust_portmap_way;

typedef struct {
	bust_portmap_way way;      /* how the port is forwarded; NONE: it is not */
	u16 port;                  /* this device's */
	u16 ext;                   /* the router's */
	bust_addr gateway;         /* PCP, NAT-PMP: who was asked */
	u8 nonce[12];              /* PCP: names the mapping; kept for its renewal and removal */
	char control[256];         /* UPnP: the router's control URL and service type, what the removal needs */
	char service[128];
	char lan[64];              /* this device's address as the router sees it ("" unknown) */
	char wan[64];              /* the router's public address ("" unknown) */
} bust_portmap;

/* Finds the router and asks for UDP `port` to be forwarded to this device for `lease_s` seconds. False (and `why`) when
 * no router answers, or it refuses. `pm` holds the last mapping when this renews it, zeros the first time. */
bool bust_portmap_add(bust_portmap *pm, u16 port, int lease_s, char *why, size_t why_size);
/* The mapping removed (nothing when none was made). */
void bust_portmap_remove(bust_portmap *pm);
/* PCP, then NAT-PMP, at that gateway (its port in the address): bust_portmap_add's first part, apart for the tests. */
bool bust_portmap_ask(bust_portmap *pm, bust_addr const *gateway, u16 port, int lease_s, char *why, size_t why_size);

/* The default route's IPv4 gateway as text; false where the system does not say (iOS). */
bool bust_net_gateway(char *out, int cap);

#endif
