/* discover.h — finding hosts on the local network.
 *
 * A joining device broadcasts PROBE datagrams (net/udp_link.h's kind 6) to the game port every second; every host waiting
 * on that port answers with its BEACON, and both go by the local network's group too (net/group.h), past the firewalls: the protocol, the edition, whether it has a guest already, its port, its player's
 * name and the engine's version. The list keeps what answered within the last 4 seconds.
 * .claude/docs/engine/NETPLAY.md "The local network".
 */
#ifndef BUST_NET_DISCOVER_H
#define BUST_NET_DISCOVER_H

#include "group.h"
#include "sock.h"
#include "wire.h"

enum { BUST_DISCOVER_MAX = 16 };

typedef struct {
	bust_addr addr;            /* the host's game address (its port) */
	u16 proto;
	u8 edition;
	bool busy;
	bool controller;           /* it waits for a phone as its controller, not a player */
	bool watchable;            /* its round may be watched (a spectator joins it beside its guest) */
	char name[BUST_NET_NAME];
	char version[BUST_NET_VERSION];
	u64 seen_us;
} bust_found_host;

typedef struct {
	bust_sock sock;
	bust_group group;          /* the hosts' answers by the group (a firewall drops the straight ones) */
	u16 port;                  /* the port probed */
	u64 last_probe_us;
	bust_found_host host[BUST_DISCOVER_MAX];
	int count;
	bool changed;              /* the list changed since the reader cleared it */
} bust_discover;

/* Starts probing `port` (BUST_NET_PORT). False without a socket. */
bool bust_discover_start(bust_discover *d, u16 port);
void bust_discover_stop(bust_discover *d);
/* Stopped, the socket kept for the caller: a link to a host found goes from it (bust_udp_link_connect_from). */
bust_sock bust_discover_take(bust_discover *d);
/* Probes, reads answers, drops the silent ones. */
void bust_discover_pump(bust_discover *d, u64 now_us);

/* The local network's broadcasts received while the Wi-Fi dozes (Android's multicast lock; nothing elsewhere): on while
 * searching or hosting there. */
void bust_net_multicast(bool on);
/* The Wi-Fi's power saving off while a session runs on a network (Android's low latency lock; nothing elsewhere). */
void bust_net_wifi_awake(bool on);

/* The radio the links go by can be used: its switch is on (BUST_NET_ADHOC's; true elsewhere). */
bool bust_net_radio_on(void);

/* This device's own IPv4 addresses on its networks (not the loopback), as text: their count (at most `max`). */
int bust_net_local_addresses(char out[][48], int max);

/* A host's beacon: the bytes a host's link answers probes with. */
enum { BUST_BEACON_BUSY = 1, BUST_BEACON_CONTROLLER = 2, BUST_BEACON_WATCHABLE = 4 };
int bust_beacon_write(u8 *out, int cap, u8 edition, u8 flags, u16 port, char const *name, char const *version);
bool bust_beacon_read(u8 const *in, int len, bust_found_host *out);

#endif
