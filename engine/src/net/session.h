/* session.h — a netplay session: two devices on one link, from the handshake to the rounds' ends.
 *
 * The host is side 0 (player 1), the guest side 1. The session's states:
 *
 *   LINKING    the link is joining (a host waits here for its guest)
 *   HELLO      the link is open; each end sends KEY (net/crypto.h: the key exchange, in clear), then, sealed like every
 *              later message, HELLO (protocol, edition, content, version, name), and checks the other's
 *   LOBBY      the versus select, in lockstep: each end sends its side's presses and held buttons for each of the select's
 *              ticks (FE), a few ticks ahead of running them; both run a tick once both sides' inputs for it are in, so
 *              both selects step through the same states
 *   LOADING    the host sent a round's set-up; each end loads it behind its page and sends LOADED
 *   STARTING   both loaded: the host chose the song's start, an instant of its own clock, and sent it; the guest moves it
 *              onto its clock by the measured offset
 *   PLAYING    the round: the battle's items (pads, decisions, checks: game/netsync.h) go both ways
 *   ENDED      the round is over: each end sends its choice (rematch, back to the select)
 *   CLOSED     left, refused or lost: `why`
 *
 * The clocks: each end sends PING every quarter second before the round and every second in it; the answer carries the
 * answerer's clock at the ping's arrival and at the answer. The guest keeps the offset of the sample with the shortest
 * round trip among the last eight (NTP's rule). .claude/docs/engine/NETPLAY.md "The session".
 *
 * A drop: nothing from the other end for BUST_SESSION_QUIET_US closes the session; until then it waits. In a round each
 * device that stops (its battle held too long, or told the other stopped) sends PAUSE with its tick; once the host has
 * both, it sends GO: an instant at which the later tick plays, the other device starting as many ticks before it. A link
 * that breaks (a stream's socket) leaves the session waiting for a new one (bust_session_relink): each end then sends
 * RESUME (sealed apart, with the session's token and the count of messages it opened) and resends what the other has
 * not opened, kept until an ACK says it has.
 */
#ifndef BUST_NET_SESSION_H
#define BUST_NET_SESSION_H

#include "crypto.h"
#include "link.h"
#include "wire.h"

typedef enum {
	BUST_SESSION_IDLE = 0,
	BUST_SESSION_LINKING,
	BUST_SESSION_HELLO,
	BUST_SESSION_LOBBY,
	BUST_SESSION_LOADING,
	BUST_SESSION_STARTING,
	BUST_SESSION_PLAYING,
	BUST_SESSION_ENDED,
	BUST_SESSION_CLOSED
} bust_session_state;

enum {
	BUST_SESSION_INBOX = 2048,
	BUST_SESSION_CLOCKS = 8,
	BUST_SESSION_FE = 512,
	BUST_SESSION_OUTBOX = 65536,      /* the sealed messages kept until acknowledged (bytes) */
	BUST_SESSION_QUIET_US = 10000000  /* nothing heard this long: the session ends */
};

/* A side's input for one of the select's ticks. */
typedef struct {
	u32 tick;
	u16 pressed;
	u16 held;
	u8 point;                  /* a tapped cell + 1 (0 none) */
	u8 stage;                  /* a tapped stage + 1 (0 none) */
	u16 gen;                   /* received: the select's generation (the session's round count when it was sent) */
} bust_session_fe;

typedef struct {
	bust_link *link;           /* owned: freed with the session */
	bust_session_state state;
	int side;                  /* 0 the host, 1 the guest */
	bust_msg_hello mine;
	bust_msg_hello theirs;
	bool hello_got;
	/* the encryption: the exchange, then the keys */
	bust_net_kx kx;
	bool kx_ready;             /* this end's half made */
	bust_net_keys keys;
	bool keyed;                /* both halves in: every message sealed */
	u8 their_id[BUST_NET_PUB]; /* the other's identity (its public key) */
	/* the sealed messages out, in a ring of [u16 length][bytes]: kept until the other acknowledges them, handed to the
	 * link in order (a full link queue holds them back) */
	u8 *out;                   /* BUST_SESSION_OUTBOX bytes, held from the begin to the free; NULL otherwise */
	int out_head, out_used;
	u64 out_first;             /* the seal number of the oldest kept */
	u32 out_kept;
	u64 out_sent;              /* the first not yet handed to the link */
	u64 acked_sent;            /* the count this end last acknowledged */
	u64 ack_at;
	/* a drop */
	u64 heard_at;              /* the last message from the other end */
	bool relinking;            /* the link broke: a new one awaited (bust_session_relink) */
	bool resume_wait;          /* a new link: the other's RESUME awaited */
	bool resume_sent;
	bool paused[2];            /* by side: PAUSE sent or received in this round */
	u32 pause_ms[2];           /* where each side stopped, in ms of the song (editions tick at other rates) */
	u32 tick_us;               /* this battle's tick */
	bool mixed;                /* the other device plays the other edition (PAL against NTSC-U) */
	u64 go_at;                 /* this device goes on at this instant of its clock (0 none) */
	/* a spectator (BUST_NET_ROLE_SPECTATOR): the host's session with one, or the spectator's own */
	bool spectator;
	/* a phone as a controller (BUST_NET_ROLE_CONTROLLER): the host's pad is the guest's buttons */
	bool controller;
	u32 ctrl_held;             /* the host: the buttons the controller holds */
	u64 ctrl_at;               /* when they last came */
	u8 why;                    /* bust_net_why, once CLOSED */
	char why_text[96];
	u64 now;
	u64 linked_at;             /* when the link opened */
	/* the clocks */
	s64 offset_us;             /* the host's clock less this device's: 0 on the host */
	u32 rtt_us;                /* the shortest round trip among the samples */
	bool clock_known;
	u64 last_ping_us;
	struct { s64 offset; u32 rtt; } clock[BUST_SESSION_CLOCKS];
	int clocks;
	int clock_next;
	/* the select: the other side's inputs not yet taken, this side's not yet sent */
	bust_session_fe fe_in[BUST_SESSION_FE];
	int fe_head, fe_count;
	bust_msg_fe fe_out;
	/* the round */
	u16 round;                 /* the round set up last (0 none yet) */
	bust_msg_round setup;
	bool setup_got;            /* a set-up came (guest; cleared by the reader) */
	bool loaded[2];
	u64 start_at;              /* the song's start on this device's clock, 0 not yet known */
	u8 end_choice[2];          /* by side: 0 none, 1 rematch, 2 back to the select */
	/* the battle's items from the other side, in order */
	bust_net_out *in;          /* BUST_SESSION_INBOX of them, held from the begin to the free; NULL otherwise */
	int in_head, in_count;
	/* this side's pad samples not yet sent */
	bust_msg_pads pads;
	/* counts */
	u32 msgs_in, msgs_out;
	u32 bad;                   /* messages that did not parse */
} bust_session;

/* A session on `link` (taken: freed with it) as side `side`; `hello` is this end's (its role set from the side); `id` this
 * device's identity (NULL: one made for this session alone). */
void bust_session_begin(bust_session *s, bust_link *link, int side, bust_msg_hello const *hello, bust_net_identity const *id);
/* The link, the messages, the clocks; called every pass with the time now. */
void bust_session_pump(bust_session *s, u64 now_us);
/* Leaves (LEAVE sent, the link flushed and freed): the session is CLOSED. */
void bust_session_leave(bust_session *s, bust_net_why why);
void bust_session_free(bust_session *s);
bool bust_session_open(bust_session const *s);   /* past the handshake and not closed */

/* The select: this side's input for one of its ticks (sent in runs), and the other side's in order. */
void bust_session_fe_out(bust_session *s, bust_session_fe const *in);
bool bust_session_fe_in(bust_session *s, bust_session_fe *out);
/* The host: a round's set-up (its round number taken from the session); both ends go to LOADING. */
void bust_session_round(bust_session *s, bust_msg_round const *setup);
/* This end has built the round and waits for its song's start. */
void bust_session_loaded(bust_session *s);
/* The round runs (the song started): PLAYING. */
void bust_session_playing(bust_session *s);
/* This side's choice at the round's end: rematch or back to the select. */
void bust_session_end(bust_session *s, bool rematch);
/* Back to the select (both ends, after an END back or a rematch's refusal). */
void bust_session_lobby(bust_session *s);

/* A controller's session (before the link opens): the host waits for a controller, not a player; the guest is one. The
 * handshake then needs no same edition or content (a pad plays any disc). */
void bust_session_set_controller(bust_session *s);
/* The controller's buttons out (the guest; sent when they change, and twice a second). */
void bust_session_ctrl_out(bust_session *s, u32 held);

/* A spectator's session (before the link opens): the host's with one (it waits for a spectator) or the spectator's own.
 * The host then sends it each round (ROUND and START, the start `delay_us` after the players'), the round's resolved
 * pulses (WATCH, from the battle's out items) and how far the round has run (PROGRESS); the spectator's come in as battle
 * items (BUST_NET_OUT_WATCH, BUST_NET_OUT_PROGRESS). The edition and the content must match (the spectator plays the round). */
void bust_session_set_spectator(bust_session *s);
void bust_session_watch_round(bust_session *s, bust_msg_round const *setup, u64 start_at, u64 delay_us);
void bust_session_watch_item(bust_session *s, bust_net_watch const *w);
void bust_session_watch_progress(bust_session *s, u32 tick);

/* A drop in the round. pause: this side stops at `tick` (PAUSE sent); `tick_us` the battle's tick. pause_asked: the other
 * side stopped and this one has not. go_at: the instant this device goes on (its clock), 0 until GO; resumed: gone on. */
void bust_session_pause(bust_session *s, u32 tick, u32 tick_us);
bool bust_session_pause_asked(bust_session const *s);
u64 bust_session_go_at(bust_session const *s);
void bust_session_resumed(bust_session *s);
/* How long nothing has come from the other end (µs). */
u64 bust_session_quiet(bust_session const *s);
/* The last measured round trip (µs; 0 none yet): the connection meter's (rtt_us is the shortest of the last eight). */
u32 bust_session_rtt_now(bust_session const *s);
/* The link broke and a new one is awaited; relink gives it (taken), the old one freed. A new link whose RESUME does not
 * check out is dropped and the wait goes on. */
bool bust_session_relinking(bust_session const *s);
void bust_session_relink(bust_session *s, bust_link *link);

/* The battle's items: this side's out (a PAD's samples are sent in runs), the other side's in. */
void bust_session_battle_out(bust_session *s, bust_net_out const *o);
bool bust_session_battle_in(bust_session *s, bust_net_out *o);
/* The next one without taking it (a spectator leaves the next round's items until it watches that round). */
bool bust_session_battle_peek(bust_session const *s, bust_net_out *o);

/* The why's words for the screens. */
char const *bust_session_why(bust_net_why why);

#endif
