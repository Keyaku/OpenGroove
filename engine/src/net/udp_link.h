/* udp_link.h — a netplay link over UDP: datagrams with the link's own sequence numbers, acknowledgements and resends.
 *
 * Every datagram starts "OGN" and the link's version. A host waits on a port for the first guest's CONNECT; a guest sends
 * CONNECT to an address until the ACCEPT; two ends behind NATs send PUNCH to each other's candidate addresses until one
 * gets through; through a relay (net/rendezvous.h) every datagram goes to the relay wrapped with the room's token. Each
 * DATA datagram carries the acknowledgement (the next sequence number expected), the sender's clock and the echo of the
 * other's (the round trip), and the messages not yet acknowledged that are due: new ones, and old ones past the
 * retransmission time. A host also answers LAN probes with its beacon (net/discover.h).
 * .claude/docs/engine/NETPLAY.md "UDP".
 */
#ifndef BUST_NET_UDP_LINK_H
#define BUST_NET_UDP_LINK_H

#include "link.h"
#include "sock.h"

enum {
	BUST_NET_PORT = 37373,           /* the default game port (the host's, and the LAN probes') */
	BUST_UDP_MTU = 1200,             /* the largest datagram sent: under every path's MTU */
	BUST_UDP_BEACON_MAX = 96,
	BUST_UDP_RELAY_MAX = BUST_UDP_MTU + 64   /* a relayed datagram: the link's largest and the relay's wrapping */
};
#define BUST_UDP_PUNCH_RELAY_US 4000000u   /* a punch's try before the relay */

/* A host on `port` (0: any): waits for one guest. NULL when the port cannot be bound. */
bust_link *bust_udp_link_host(u16 port);
/* A guest joining a host at `to`. */
bust_link *bust_udp_link_connect(bust_addr const *to);
/* The same from a socket of the caller's (taken): the one the host was found with (net/discover.h), which the host has
 * answered and its firewall therefore lets in. */
bust_link *bust_udp_link_connect_from(bust_sock sock, bust_addr const *to);
/* Two ends that know each other's candidate addresses (a rendezvous gave them) and a connection number: both send until
 * one datagram gets through. Takes `sock` (the socket the rendezvous used, whose NAT mapping the other end was told). */
bust_link *bust_udp_link_punch(bust_sock sock, bust_addr const *cands, int count, u32 conn);
/* The relay at `relay` (net/rendezvous.h), its room's `token` and this end's `side`: on now, or (`now` false) kept for later:
 * a punch that has not got through after BUST_UDP_PUNCH_RELAY_US goes through it, and a datagram the other end sent through
 * it turns it on here too. Every datagram then goes to the relay, wrapped with the token and the side. */
void bust_udp_link_relay(bust_link *l, bust_addr const *relay, u32 token, u8 side, bool now);
bool bust_udp_link_relayed(bust_link const *l);
/* Whether a link is one of these. */
bool bust_udp_link_is(bust_link const *l);
/* A host's further guests (a round's spectators): with `more` on, a CONNECT from another end than its guest makes a child
 * link on the same port, open at once (at most 8); take_more gives the next not yet taken (NULL none). The host reads the
 * socket for its children (pump it); they close when it goes. */
void bust_udp_link_more(bust_link *host, bool on);
bust_link *bust_udp_link_take_more(bust_link *host);
/* A host's answer to the LAN probes (net/discover.h builds it), broadcast ones and the group's (net/group.h). */
void bust_udp_link_set_beacon(bust_link *l, u8 const *beacon, int len);
/* The port the link's socket is bound to. */
u16 bust_udp_link_port(bust_link const *l);
/* Test only: drop this fraction (0..1) of the datagrams sent, by a fixed sequence. */
void bust_udp_link_set_loss(bust_link *l, float loss);

/* The datagram kinds (the byte after the magic). */
enum { BUST_UDP_CONNECT = 1, BUST_UDP_ACCEPT, BUST_UDP_DATA, BUST_UDP_CLOSE, BUST_UDP_PUNCH, BUST_UDP_PROBE, BUST_UDP_BEACON };

#endif
