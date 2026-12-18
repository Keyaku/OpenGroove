/* rendezvous.h — meeting over the internet: a small server pairs two players, tells each the other's addresses, and relays
 * their datagrams when their routers let none through.
 *
 * The server (tools/lobby, `opengroove-lobby`) listens on UDP (BUST_RZ_PORT). A player creates a room (the server answers
 * with a six-letter code to give a friend) or joins a room by its code (of the same protocol, edition and content). Network
 * play is between friends: there is no matching of strangers. Each request carries the player's name and its address on its own
 * network; the server sees the address its datagrams come from (the router's side). Once paired, both get PEER: the room's
 * token, a connection number, their side (the room's creator hosts), and the other's two
 * addresses. Both then punch (net/udp_link.h) from the same socket the server saw; a punch that does not get through in
 * BUST_UDP_PUNCH_RELAY_US goes through the server, which forwards each "OGRL" datagram of a room to the room's other side.
 * A request is sent again every second until answered; a waiting player's requests keep its room or its place alive.
 * Every datagram starts "OGRZ" and the version; the fields are little-endian. .claude/docs/engine/NETPLAY.md "The internet".
 */
#ifndef BUST_NET_RENDEZVOUS_H
#define BUST_NET_RENDEZVOUS_H

#include "link.h"
#include "sock.h"
#include "wire.h"

enum {
	BUST_RZ_PORT = 37374,
	BUST_RZ_VERSION = 1,
	BUST_RZ_CODE = 6,          /* a room's code: letters and digits that cannot be read as one another */
	BUST_RZ_MSG = 128
};

/* The kinds (the byte after the version). */
typedef enum {
	BUST_RZ_CREATE = 1,        /* player: a room (proto u16, edition u8, content u32, name, its own address) */
	BUST_RZ_JOIN,              /* player: a room by its code (code, then as CREATE) */
	BUST_RZ_CANCEL = 4,        /* player: no more (the token, 0 none) */
	BUST_RZ_ROOM = 10,         /* server: the room is made, waiting (code, token) */
	BUST_RZ_PEER,              /* server: paired (token, conn, side, the other's router address and own address, its name) */
	BUST_RZ_ERROR = 13         /* server: why u8 (bust_rz_why) */
} bust_rz_kind;

typedef enum {
	BUST_RZ_WHY_NONE = 0,
	BUST_RZ_WHY_NO_ROOM,       /* no room has that code */
	BUST_RZ_WHY_FULL,          /* the room has its two players */
	BUST_RZ_WHY_OTHER,         /* the room's player has another version, edition or content */
	BUST_RZ_WHY_BUSY           /* the server has no room left */
} bust_rz_why;

/* The room codes' letters. */
#define BUST_RZ_ALPHABET "ACDEFHJKLMNPQRTUVWXY34679"

typedef enum {
	BUST_RZ_IDLE = 0,
	BUST_RZ_ASKING,            /* sending the request */
	BUST_RZ_WAITING,           /* a room made (its code): waiting for the other player */
	BUST_RZ_PAIRED,            /* PEER came: bust_rz_link */
	BUST_RZ_FAILED             /* error, or no answer */
} bust_rz_state;

typedef struct {
	bust_rz_state state;
	bust_rz_kind kind;         /* what was asked */
	bust_sock sock;            /* the socket the server sees (handed to the link) */
	bust_addr server;
	u8 request[BUST_RZ_MSG];
	int request_len;
	u64 now, started, last_sent, last_heard;
	char code[BUST_RZ_CODE + 1];   /* the room's */
	u32 token;
	u32 conn;
	u8 side;
	bust_addr peer_public;
	bust_addr peer_private;
	bool peer_private_on;
	char peer_name[BUST_NET_NAME];
	char error[96];
} bust_rendezvous;

/* Asks the server at `server` ("host[:port]") for a room (CREATE) or a room by `code` (JOIN), with
 * this device's handshake (its protocol, edition, content and name). False (and rz->error) when the server's name does not
 * resolve or no socket opens. */
bool bust_rz_start(bust_rendezvous *rz, char const *server, bust_rz_kind kind, char const *code, bust_msg_hello const *hello);
/* Sends, reads, gives up (10 s without an answer). */
void bust_rz_pump(bust_rendezvous *rz, u64 now_us);
/* Stops (CANCEL to the server) and closes the socket (unless a link took it). */
void bust_rz_stop(bust_rendezvous *rz);
/* PAIRED: the link that punches to the other player (the relay set for when it cannot); the socket goes with it. */
bust_link *bust_rz_link(bust_rendezvous *rz);
/* A code as typed: upper case, only the alphabet's letters kept. */
void bust_rz_code_clean(char const *in, char out[BUST_RZ_CODE + 1]);

/* The datagrams (the server's and the tests'). */
int bust_rz_write_head(u8 *out, u8 kind);
bool bust_rz_read_head(u8 const *in, int len, u8 *kind);

#endif
