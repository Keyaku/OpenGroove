/* dht.h — a read-only client of the BitTorrent Mainline DHT: the internet's rendezvous with no server of the game's own.
 *
 * The Mainline DHT (BEP 5) is a Kademlia table of millions of nodes run by BitTorrent clients: a node keeps, for a 20-byte
 * key (an "info hash"), the addresses that announced themselves under it. Two devices that compute the same key (two
 * friends' shared secret folded with the day: net/presence.h) both announce themselves under it and ask for it; each
 * learns the other's address as the internet sees it (its router's), and the two punch through their routers from the
 * socket they announced from (net/udp_link.h).
 *
 * This client asks and announces only: it is read-only (BEP 43, "ro": nodes do not put it in their tables and send it
 * no queries) and keeps no routing table, only a pool of nodes that answered, seeded from a few public bootstrap nodes
 * and the pool saved by the last run. A lookup walks towards the key by XOR distance (get_peers, four in flight), collects
 * the addresses announced there, and, asked to, announces this device to the closest nodes that gave it a token
 * (announce_peer, the port implied: the one the router mapped for the socket). Each answer also says the address the
 * node saw this device at (BEP 42's "ip"): this device's address on the internet, with no STUN server. IPv6 nodes
 * (BEP 32's "nodes6") are asked too when the socket is dual-stack.
 *
 * The socket is the caller's: the caller reads it and hands this client the datagrams that start with 'd' (bencoded);
 * the game's own datagrams start otherwise ("OGN", "OGF"). .claude/docs/engine/NETPLAY.md "The DHT".
 */
#ifndef BUST_NET_DHT_H
#define BUST_NET_DHT_H

#include "sock.h"

enum {
	BUST_DHT_ID = 20,          /* a node's id, a key */
	BUST_DHT_POOL = 128,       /* the nodes kept that answered */
	BUST_DHT_BOOT = 8,         /* the bootstrap nodes */
	BUST_DHT_LOOKUPS = 12,     /* lookups at once */
	BUST_DHT_CANDS = 32,       /* a lookup's nodes, nearest first */
	BUST_DHT_PEERS = 16,       /* a lookup's addresses found */
	BUST_DHT_K = 8,            /* a lookup ends once the 8 nearest nodes answered (or failed) */
	BUST_DHT_ALPHA = 4,        /* queries in flight a lookup */
	BUST_DHT_TOKEN = 40
};
#define BUST_DHT_QUERY_US 2000000u    /* a query unanswered this long failed */
#define BUST_DHT_LOOKUP_US 30000000u  /* a lookup's longest */

typedef struct {
	u8 id[BUST_DHT_ID];
	bust_addr addr;
	u64 seen;                  /* its last answer (0 none: loaded from the file) */
} bust_dht_node;

typedef struct {
	u8 id[BUST_DHT_ID];
	bool id_known;             /* a bootstrap node's id comes with its first answer */
	bust_addr addr;
	u8 state;                  /* 0 not asked, 1 asked, 2 answered, 3 failed */
	u16 tid;
	u64 sent;
	u8 token[BUST_DHT_TOKEN];
	u8 token_len;
} bust_dht_cand;

typedef struct {
	bool on;
	u8 key[BUST_DHT_ID];
	bool announce;             /* announce this device to the nearest nodes once the walk ends */
	u16 port;                  /* the port announced: 0 implied (the one the node sees) */
	bust_dht_cand c[BUST_DHT_CANDS];
	int count;
	bust_addr peer[BUST_DHT_PEERS];
	int peer_count;
	int announced;             /* the announces sent */
	bool done;
	u64 started;
} bust_dht_lookup;

typedef struct {
	bust_sock sock;            /* the caller's */
	bool v6;                   /* the socket is dual-stack: IPv6 nodes are asked too */
	u8 id[BUST_DHT_ID];
	bust_dht_node *pool;       /* BUST_DHT_POOL; from bust_dht_init to bust_dht_free, as `look` */
	int pool_count;
	bust_addr boot[BUST_DHT_BOOT];
	int boot_count;
	bust_dht_lookup *look;     /* BUST_DHT_LOOKUPS */
	u16 next_tid;
	bust_addr external[2];     /* this device's address as the nodes see it: [0] IPv4, [1] IPv6 */
	bool external_on[2];
	u32 queries, answers;      /* counts, for the log */
	u64 now;
} bust_dht;

/* A client on `sock` (dual-stack when `v6`): a fresh random id, nothing in the pool. False without memory. The record's
 * tables are its own until bust_dht_free (`d` is not one in use: nothing is given back here). */
bool bust_dht_init(bust_dht *d, bust_sock sock, bool v6);
void bust_dht_free(bust_dht *d);
/* A new socket for the same client (the last went to a link): the lookups go on from it. */
void bust_dht_rebind(bust_dht *d, bust_sock sock, bool v6);
void bust_dht_add_boot(bust_dht *d, bust_addr const *a);
/* A node into the pool (an answer, the file): kept if new, the oldest unseen dropped when full. */
void bust_dht_add_node(bust_dht *d, u8 const id[BUST_DHT_ID], bust_addr const *a, u64 seen);
/* The pool as text and back (`OGD1`, then a line a node: its id in hexadecimal, its address). */
int bust_dht_save(bust_dht const *d, char *out, int cap);
void bust_dht_load(bust_dht *d, char const *text);

/* A lookup of `key`: its slot, -1 when all are busy. With `announce`, this device is announced at the end on `port`
 * (0: the port the nodes see). */
int bust_dht_start(bust_dht *d, u8 const key[BUST_DHT_ID], bool announce, u16 port, u64 now_us);
void bust_dht_stop(bust_dht *d, int slot);
bool bust_dht_done(bust_dht const *d, int slot);
/* A lookup's addresses found so far. */
int bust_dht_peers(bust_dht const *d, int slot, bust_addr *out, int max);

/* A datagram read from the socket: true when it was the DHT's (taken). */
bool bust_dht_feed(bust_dht *d, u8 const *buf, int len, bust_addr const *from, u64 now_us);
/* The lookups' work: queries sent, timeouts. Every pass. */
void bust_dht_pump(bust_dht *d, u64 now_us);
/* This device's address on the internet as the nodes report it (`v6` false: IPv4); false when none said yet. */
bool bust_dht_external(bust_dht const *d, bool v6, bust_addr *out);

/* Bencode, read-only (exposed for the tests): the value at `p` skipped (NULL when malformed or past `end`); a dictionary's
 * value for `key` (NULL none); a string's bytes and length; an integer. */
u8 const *bust_benc_skip(u8 const *p, u8 const *end);
u8 const *bust_benc_get(u8 const *dict, u8 const *end, char const *key);
bool bust_benc_str(u8 const *p, u8 const *end, u8 const **s, int *len);
bool bust_benc_int(u8 const *p, u8 const *end, long long *v);

#endif
