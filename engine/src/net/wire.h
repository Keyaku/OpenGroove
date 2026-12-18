/* wire.h — the netplay session's messages, as bytes.
 *
 * A message is a type byte and its fields, little-endian (rd16 / rd32 / wr16 / wr32), never a struct cast. Every link
 * (UDP, a Bluetooth or TCP stream, the in-memory pair) carries them whole, once and in order. .claude/docs/engine/NETPLAY.md
 * "The messages".
 */
#ifndef BUST_NET_WIRE_H
#define BUST_NET_WIRE_H

#include "../game/netsync.h"

enum {
	BUST_NET_PROTO = 3,        /* the session's protocol: both ends must speak the same (3: each side's select inputs from tick 0, its own delay) */
	BUST_NET_MSG_MAX = 256,    /* the longest message */
	BUST_NET_LINK_MAX = 320,   /* the longest a link carries: a sealed message (net/crypto.h) or a RESUME */
	BUST_NET_PUB = 32,         /* a public key (X25519) */
	BUST_NET_NAME = 16,        /* a player's name, NUL-padded */
	BUST_NET_VERSION = 24,     /* the engine's version text */
	BUST_NET_PADS_MAX = 64,    /* pad samples in one PADS message */
	BUST_NET_FE_MAX = 32       /* select ticks in one FE message */
};

typedef enum {
	BUST_MSG_HELLO = 1,        /* who and what: the first message each way */
	BUST_MSG_REFUSE,           /* the handshake failed: why */
	BUST_MSG_PING,             /* the sender's clock */
	BUST_MSG_PONG,             /* the ping's clock, the answerer's at its arrival and at the answer */
	BUST_MSG_FE,               /* the select in lockstep: a run of a side's presses and held buttons, by the select's tick */
	BUST_MSG_ROUND,            /* the host's: a round's set-up */
	BUST_MSG_LOADED,           /* the round is built here, its song waits */
	BUST_MSG_START,            /* the host's: the song starts at this instant of its clock */
	BUST_MSG_PADS,             /* a run of a side's pad samples */
	BUST_MSG_DECISION,         /* a side's judgement at a confirm pulse (game/netsync.h) */
	BUST_MSG_CHECK,            /* a side's outcome after one */
	BUST_MSG_END,              /* a choice at the round's end */
	BUST_MSG_LEAVE,            /* the session ends */
	BUST_MSG_KEY,              /* the key exchange's half, the first message each way and the only one in clear */
	BUST_MSG_PAUSE,            /* a drop in the round: this side stopped at this tick */
	BUST_MSG_GO,               /* the host's: both sides go on, the later tick at this instant of its clock */
	BUST_MSG_ACK,              /* the messages opened so far (a new link resends from there) */
	BUST_MSG_CTRL,             /* a controller's buttons held (a phone as a controller: BUST_NET_ROLE_CONTROLLER) */
	BUST_MSG_WATCH,            /* the host to a spectator: a pulse's two decisions and the two sides' outcome after it */
	BUST_MSG_PROGRESS          /* the host to a spectator: its round has run to this tick (every WATCH before it is sent) */
} bust_msg_type;

/* HELLO's role: the host, a player joining it, a controller joining it (a phone whose buttons are the host's pad), a
 * spectator joining it (a third device that watches the rounds). */
enum { BUST_NET_ROLE_HOST = 0, BUST_NET_ROLE_PLAYER = 1, BUST_NET_ROLE_CONTROLLER = 2, BUST_NET_ROLE_SPECTATOR = 3 };

/* A pulse as the host resolved it, for a spectator (game/netsync.h). */
typedef bust_net_watch bust_msg_watch;

/* Why a handshake was refused, or a session left. */
typedef enum {
	BUST_NET_WHY_NONE = 0,
	BUST_NET_WHY_PROTO,        /* another protocol */
	BUST_NET_WHY_EDITION,      /* another edition of the disc (PAL, NTSC-U, Japanese: other clocks) */
	BUST_NET_WHY_CONTENT,      /* other rules, dancers or stages (mods) */
	BUST_NET_WHY_BUSY,         /* already in a session */
	BUST_NET_WHY_QUIT,         /* the player left */
	BUST_NET_WHY_TIMEOUT,      /* nothing came for too long */
	BUST_NET_WHY_ERROR,        /* the other end broke the protocol */
	BUST_NET_WHY_ROLE          /* a player at a host waiting for a controller, or the other way round */
} bust_net_why;

typedef struct {
	u16 proto;
	u8 edition;                /* game/region.h's edition */
	u8 role;                   /* BUST_NET_ROLE_* */
	u32 content;               /* the content's fingerprint (the rules, the roster, the charts) */
	u32 nonce;                 /* a random number: two ends that drew the same are one program talking to itself */
	u8 records[4];             /* the clear and unlock record's flags (game/records.h: clear_a, clear_b, unlock5, unlock3) */
	char version[BUST_NET_VERSION];
	char name[BUST_NET_NAME];
} bust_msg_hello;

typedef struct {
	u16 gen;                   /* the select's: the session's round count when it opened (a later select drops an earlier one's) */
	u32 first_tick;            /* the select's tick of the first entry */
	u8 count;
	u16 pressed[BUST_NET_FE_MAX];
	u16 held[BUST_NET_FE_MAX];
	u8 point[BUST_NET_FE_MAX];   /* a tapped cell + 1 (0 none) */
	u8 stage[BUST_NET_FE_MAX];   /* a tapped stage + 1 (0 none) */
} bust_msg_fe;

typedef struct {
	u16 round;                 /* the session's round number (a rematch counts) */
	u32 seed;
	s8 dancer[2];
	u8 costume[2];
	s8 stage;
	u8 alt_song;
	u8 lead;                   /* the side that picked first (bust_battle_set_lead) */
} bust_msg_round;

typedef struct {
	u32 first_tick;
	u8 count;
	u16 held[BUST_NET_PADS_MAX];
} bust_msg_pads;

typedef struct {
	u8 type;
	union {
		bust_msg_hello hello;
		struct { u8 why; } refuse;
		struct { u64 t0; } ping;
		struct { u64 t0, t1, t2; } pong;
		bust_msg_fe fe;
		bust_msg_round round;
		struct { u16 round; } loaded;
		struct { u16 round; u64 at; } start;
		bust_msg_pads pads;
		bust_net_decision decision;
		bust_net_check check;
		struct { u16 round; u8 rematch; } end;
		struct { u8 why; } leave;
		struct { u8 version; u8 e[BUST_NET_PUB]; u8 s[BUST_NET_PUB]; } key;   /* ephemeral and identity public keys */
		struct { u16 round; u32 tick; } pause;   /* tick: where the side stopped, in ms of the song */
		struct { u16 round; u64 at; u32 tick; } go;     /* tick: the later side's place, in ms of the song */
		struct { u64 count; } ack;
		struct { u32 held; } ctrl;   /* the game's pad bits (BUST_PAD_*) */
		bust_msg_watch watch;
		struct { u32 tick; } progress;
	} u;
} bust_msg;

/* The message as bytes: their count (at most BUST_NET_MSG_MAX), 0 for a message that cannot be written. */
int bust_msg_write(bust_msg const *m, u8 *out, int cap);
/* The bytes as a message: false when they are not one (unknown type, too short). */
bool bust_msg_read(u8 const *in, int len, bust_msg *m);

#endif
