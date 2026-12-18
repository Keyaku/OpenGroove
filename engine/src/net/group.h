/* group.h — the local network's group: the game's small datagrams sent to every device on it.
 *
 * Two devices behind one router seldom reach each other by the router's public address, and a computer's firewall drops
 * both a stranger's datagram and the direct answer to a broadcast. What the usual firewalls let in is SSDP's multicast
 * group (239.255.255.250, UDP port 1900). So a datagram that has to find devices goes there too, as an SSDP search
 * (M-SEARCH) for a service of the game's own, its bytes in hexadecimal in a header: other devices on the group skip a
 * search for a service they do not have. Each copy of the game listens on the group's port beside whatever else does.
 *
 * A datagram goes out of the socket it speaks for, so its sender's address is the one to answer; once both ends have sent
 * to each other's address, both firewalls take the rest for answers. Nothing is read from the group but a search for this
 * service. .claude/docs/engine/NETPLAY.md "The group".
 */
#ifndef BUST_NET_GROUP_H
#define BUST_NET_GROUP_H

#include "sock.h"

enum { BUST_GROUP_MAX = 240 };   /* the largest datagram carried */

typedef struct {
	bool on;
	bust_sock sock;
	u64 joined;                /* when the interfaces were last joined (a network may come up later) */
} bust_group;

/* Listens to the group; false (and nothing received) where the port or the group is not to be had. */
bool bust_group_open(bust_group *g);
void bust_group_close(bust_group *g);
/* The next datagram from the group (this device's own come back too), 0 when none waits. Call every pass. */
int bust_group_recv(bust_group *g, u8 *buf, int cap, bust_addr *from, u64 now_us);
/* A datagram to the group, out of `s` (a UDP socket, IPv4 or dual-stack), on every network this device is on. */
void bust_group_send(bust_sock s, u8 const *buf, int len);
/* Tests: the group on the loopback alone, or nowhere, so a test neither hears nor troubles the real network. */
typedef enum { BUST_GROUP_NETWORKS = 0, BUST_GROUP_LOOPBACK, BUST_GROUP_NOWHERE } bust_group_where;
void bust_group_set_where(bust_group_where where);

#endif
