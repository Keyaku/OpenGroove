/* lobby.h — the rendezvous server's side (net/rendezvous.h): rooms and the relay.
 *
 * One UDP socket. A room is made by CREATE (a code, a token) and joined by JOIN with its code; once it has its two players, every request of either is answered with PEER again
 * (an answer lost is sent anew). A room's relay forwards each "OGRL" datagram carrying its token to its other side, taking
 * the sender's address as its side's (a router that moves a mapping), up to BUST_LOBBY_RELAY_BYTES per 10 s. A room nobody
 * asks after for 15 s goes (60 s once paired, 10 min after its relay's last datagram). The engine's tools/lobby runs one;
 * tests/test_net.c runs one on the loopback. .claude/docs/engine/NETPLAY.md "The internet".
 */
#ifndef BUST_NET_LOBBY_H
#define BUST_NET_LOBBY_H

#include "sock.h"

enum {
	BUST_LOBBY_ROOMS = 1024,
	BUST_LOBBY_RELAY_BYTES = 400 * 1024   /* a room's relay per 10 s: about 40 KB/s, ten times a round's traffic */
};

typedef struct bust_lobby bust_lobby;

/* A server on UDP `port` (0: any). NULL when it cannot bind. */
bust_lobby *bust_lobby_open(u16 port);
void bust_lobby_close(bust_lobby *l);
u16 bust_lobby_port(bust_lobby const *l);
/* Reads every datagram waiting, answers, relays, and lets go of the rooms gone quiet. `wait_ms` > 0 waits that long for one
 * first (the server's loop). */
void bust_lobby_pump(bust_lobby *l, u64 now_us, int wait_ms);
/* The counts (the server's log line). */
void bust_lobby_counts(bust_lobby const *l, int *rooms, int *paired, int *relayed, u64 *relay_bytes);
/* The events as lines on stdout (the server's), or quiet (the tests). */
void bust_lobby_verbose(bust_lobby *l, bool on);

#endif
