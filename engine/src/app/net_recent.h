/* net_recent.h — the players this device played over the network: their identity (net/crypto.h), name, how to join them
 * again, and the tally between them.
 *
 * Kept in `net_recent.txt` beside the settings, newest first, at most BUST_NET_RECENT: a line "OGR1", then one line an
 * opponent: the identity key's 64 hexadecimal digits, wins, losses, draws (this device's player's), the last time played
 * (seconds since 1970), the address that joined them ("-" none), then the name to the line's end. An opponent is known by
 * its key alone: a name that changes is taken, a key that changes is someone else. .claude/docs/engine/NETPLAY.md "Recent
 * opponents".
 */
#ifndef BUST_APP_NET_RECENT_H
#define BUST_APP_NET_RECENT_H

#include "../util/bust_a_groove.h"

enum { BUST_NET_RECENT = 8, BUST_NET_RECENT_NAME = 16, BUST_NET_RECENT_ADDRESS = 48 };

typedef struct {
	u8 key[32];
	char name[BUST_NET_RECENT_NAME];
	char address[BUST_NET_RECENT_ADDRESS];   /* "HOST:PORT" this device joined them at; "" none (they joined this one, a room) */
	u16 wins, losses, draws;
	u64 when;
} bust_net_recent;

typedef struct {
	bust_net_recent e[BUST_NET_RECENT];
	int count;
} bust_net_recents;

/* The file read (none, or not one: empty). */
void bust_net_recent_load(bust_net_recents *r, char const *path);
/* The file written; false when it cannot be. */
bool bust_net_recent_save(bust_net_recents const *r, char const *path);
/* The opponent with this key, NULL none. */
bust_net_recent *bust_net_recent_find(bust_net_recents *r, u8 const key[32]);
/* An opponent met: its name, and its address when this device joined it at one (NULL keeps the one known), the time;
 * first in the list (the oldest dropped when full). */
bust_net_recent *bust_net_recent_meet(bust_net_recents *r, u8 const key[32], char const *name, char const *address, u64 when);
/* A round's end against it: 1 won, 0 a draw, -1 lost. */
void bust_net_recent_result(bust_net_recents *r, u8 const key[32], int result);

#endif
