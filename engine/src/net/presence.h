/* presence.h — friends on the internet with no server: finding them, asking to be friends, inviting.
 *
 * A friend is another device's identity key (net/crypto.h) both devices accepted. While a player is on the NETWORK screen
 * this device keeps one UDP socket, and through it:
 *
 *  - for each friend, the pair's key (BLAKE2b keyed by the two identities' X25519 secret: only the two of them can make
 *    it) folded with the day gives a 20-byte DHT key (net/dht.h); both announce themselves under it and look it up, so
 *    each finds the other's address as the internet sees it, and nobody else can tell whose key it is;
 *  - every datagram between friends ("OGF", then sealed with XChaCha20-Poly1305 under the pair's key, a random nonce in
 *    front, nothing in clear that names either) says who is there (PING / PONG, which also open both routers' mappings),
 *    invites, answers an invitation, withdraws one;
 *  - this device's friend code (12 characters from its identity key) folded the same way gives the DHT key under which
 *    it can be asked to be friends; an asker announces itself under a second key of the code, which the asked device
 *    looks up and sends to, so that its router lets the asker's datagrams in: a request names the asker's key and name in clear, and the answer is sealed to that
 *    key alone (an ephemeral X25519 key in front), carrying the answering device's key, which the asker checks against
 *    the code (or the key) it asked for.
 *
 * Two devices behind one router cannot use its public address, so both the PINGs and the requests go by the local network's
 * group too (net/group.h): each then has the other's address there and talks to it as to any other.
 *
 * An accepted invitation hands the socket to a UDP link punching to the friend's address (net/udp_link.h), which the
 * PINGs have already opened: the one who invited hosts. Nothing here is read but what opens with a friend's key, a
 * well-formed request (a few kept, the rest dropped) or an answer sealed to this device. .claude/docs/engine/NETPLAY.md
 * "Friends".
 */
#ifndef BUST_NET_PRESENCE_H
#define BUST_NET_PRESENCE_H

#include "crypto.h"
#include "dht.h"
#include "group.h"
#include "link.h"

enum {
	BUST_FRIENDS = 32,
	BUST_FRIEND_NAME = 16,
	BUST_FRIEND_CODE = 12,     /* the code's characters (shown in three fours, "XXXX-XXXX-XXXX") */
	BUST_FRIEND_LINK = 80,     /* "opengroove://friend/" and the key's 52 characters */
	BUST_PR_ADDRS = 6,         /* a friend's addresses tried */
	BUST_PR_REQUESTS = 4,      /* requests to this device waiting for the player */
	BUST_PR_ASKS = 4,          /* this device's requests under way */
	BUST_PR_EVENTS = 16
};
#define BUST_PR_ONLINE_US 20000000u   /* a friend heard from this recently is there */

typedef struct {
	u8 pub[BUST_NET_KEY];
	char name[BUST_FRIEND_NAME];
	/* this run's */
	u8 pair[BUST_NET_KEY];
	bust_addr addr[BUST_PR_ADDRS];   /* found under the pair's key */
	int addr_count;
	bust_addr heard_at;        /* where its last datagram came from (the address that works) */
	u64 heard;                 /* when (0 never this run) */
	u64 pinged;
	u64 grouped;               /* its PING by the local network's group: when, how many */
	u32 groups;
	int slot;                  /* its DHT lookup, -1 none */
	u64 looked;
	u32 looks;
} bust_pr_friend;

typedef enum {
	BUST_PR_EV_REQUEST = 1,    /* someone asks to be friends (bust_presence_requests) */
	BUST_PR_EV_ADDED,          /* a friend added (asked here and accepted there, or accepted here): save the list */
	BUST_PR_EV_INVITED,        /* a friend invites this device: `friend` */
	BUST_PR_EV_DECLINED,       /* the friend invited declined */
	BUST_PR_EV_WITHDRAWN,      /* the friend who invited withdrew it, or went */
	BUST_PR_EV_LINK,           /* an invitation accepted: bust_presence_take_link */
	BUST_PR_EV_UNANSWERED      /* a request to be friends had no answer within two minutes */
} bust_pr_event_kind;

typedef struct {
	bust_pr_event_kind kind;
	int friend;                /* its index, -1 none */
} bust_pr_event;

typedef struct {
	u8 pub[BUST_NET_KEY];
	char name[BUST_FRIEND_NAME];
	bust_addr from;
	u64 at;
} bust_pr_request;

typedef struct {
	bool on;
	bool by_code;              /* only the code is known; else the key */
	char code[BUST_FRIEND_CODE + 1];
	u8 pub[BUST_NET_KEY];
	int slot;
	int tell;                  /* the lookup that announces this device as asking, -1 none */
	bool told;
	u64 started, sent;
	bust_addr answered;        /* the device with the code answered from here (len 0 none) */
	u64 near_sent;
} bust_pr_ask;

typedef struct {
	bool on;
	bust_sock sock;
	bool v6;
	bust_group group;          /* the local network's: friends behind the same router (net/group.h) */
	bust_dht dht;
	bust_net_identity id;
	char name[BUST_FRIEND_NAME];
	char code[BUST_FRIEND_CODE + 1];
	u8 code_key[BUST_DHT_ID];
	int code_slot;
	u64 code_at;
	u8 asks_key[BUST_DHT_ID];  /* where those who ask for the code announce themselves */
	int asks_slot;
	u64 asks_at, asks_sent;
	u16 mapped_port;           /* a port the router forwards to the socket (net/portmap.h), announced instead of the
	                            * socket's; 0 none */
	bool hold;                 /* the caller's: nothing is sent to an address found yet, the router's answer about the port
	                            * still to come (a datagram sent before it leaves the router a mapping of its own for that
	                            * address, which the resends keep and which hides the forwarded port) */
	u16 announced_port;        /* the one the announces made so far were for */
	bust_pr_friend f[BUST_FRIENDS];
	int count;
	bust_pr_request req[BUST_PR_REQUESTS];
	int req_count;
	bust_pr_ask ask[BUST_PR_ASKS];
	/* an invitation: sent by this device (`inviting`) or received (`invited`) */
	int inviting, invited;     /* friend, -1 none */
	u32 invite_id;
	u64 invite_at, invite_sent;
	bool accepted;             /* the invited side accepted: the link is being made */
	u32 seen_invites[8];       /* invitations already shown (a resend is not a new one) */
	int seen_count;
	bust_link *link;
	int link_side;
	bust_pr_event ev[BUST_PR_EVENTS];
	int ev_head, ev_count;
	u32 day;                   /* the day the pair keys are for (days since 1970, UTC) */
	u64 now;
	u64 wall;                  /* seconds since 1970 */
} bust_presence;

/* Friend codes and links (the identity's public key). */
void bust_friend_code(u8 const pub[BUST_NET_KEY], char out[BUST_FRIEND_CODE + 1]);
/* The code shown: "XXXX-XXXX-XXXX". */
void bust_friend_code_shown(char const code[BUST_FRIEND_CODE + 1], char out[BUST_FRIEND_CODE + 3]);
/* Typed text as a code: dashes and spaces skipped, lower case taken, O read as 0 and I or L as 1. False when not 12 of
 * the code's characters. */
bool bust_friend_code_parse(char const *text, char out[BUST_FRIEND_CODE + 1]);
void bust_friend_link(u8 const pub[BUST_NET_KEY], char out[BUST_FRIEND_LINK]);
/* A link ("opengroove://friend/KEY", also in upper case or with text around it) as the key. */
bool bust_friend_link_parse(char const *text, u8 pub[BUST_NET_KEY]);
/* The two identities' pair key (the same on both devices); false when the result is all zeros (a key of low order). */
bool bust_friend_pair(bust_net_identity const *me, u8 const their[BUST_NET_KEY], u8 pair[BUST_NET_KEY]);
/* The DHT keys: a pair's for a day, a code's. */
void bust_friend_day_key(u8 const pair[BUST_NET_KEY], u32 day, u8 out[BUST_DHT_ID]);
void bust_friend_code_key(char const code[BUST_FRIEND_CODE + 1], u8 out[BUST_DHT_ID]);
/* Where those who ask for a code announce themselves. */
void bust_friend_asks_key(char const code[BUST_FRIEND_CODE + 1], u8 out[BUST_DHT_ID]);

/* The presence started on a socket (`port` 0: any), with this device's identity and name; the DHT's pool and bootstrap
 * nodes are the caller's to add (pr->dht) before the first pump. False when no socket is to be had. */
bool bust_presence_start(bust_presence *pr, bust_net_identity const *id, char const *name, u16 port);
void bust_presence_stop(bust_presence *pr);
/* A friend into the list (the file, an acceptance); its index, -1 when full or the key unusable. */
int bust_presence_add(bust_presence *pr, u8 const pub[BUST_NET_KEY], char const *name);
void bust_presence_remove(bust_presence *pr, int friend);
int bust_presence_find(bust_presence const *pr, u8 const pub[BUST_NET_KEY]);
bool bust_presence_online(bust_presence const *pr, int friend);

/* Asks to be friends with the device whose code (or key) this is; false when too many are under way. */
bool bust_presence_ask_code(bust_presence *pr, char const code[BUST_FRIEND_CODE + 1]);
bool bust_presence_ask_key(bust_presence *pr, u8 const pub[BUST_NET_KEY]);
int bust_presence_asking(bust_presence const *pr);
/* The requests waiting, and the player's answer to one (accepted: a friend, the answer sent). */
int bust_presence_requests(bust_presence const *pr);
void bust_presence_answer(bust_presence *pr, int request, bool accept);

/* An invitation to a friend there; withdrawn. The invited side's answer. */
bool bust_presence_invite(bust_presence *pr, int friend);
void bust_presence_withdraw(bust_presence *pr);
void bust_presence_reply(bust_presence *pr, bool accept);
/* The link an accepted invitation made (once): `side` 0 this device invited (it hosts), 1 it was invited. The presence
 * has a new socket after it. */
bust_link *bust_presence_take_link(bust_presence *pr, int *side);

/* The next event, false none. */
bool bust_presence_event(bust_presence *pr, bust_pr_event *out);
/* Every pass: the socket read, the lookups, the PINGs, the resends. `wall` seconds since 1970 (the day, the messages'
 * times). */
void bust_presence_pump(bust_presence *pr, u64 now_us, u64 wall);

/* The datagrams (exposed for the tests). */
enum { BUST_PR_PING = 1, BUST_PR_PONG, BUST_PR_INVITE, BUST_PR_ACCEPT, BUST_PR_DECLINE, BUST_PR_WITHDRAW };

#endif
