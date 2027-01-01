/* netsync.h — a versus round played on two devices: the bookkeeping of the confirm pulses' judgements.
 *
 * In a versus round the pad only counts at a confirm pulse (the human update's scan_press). Each device judges its own
 * player there (its pad ring, its heard clock, its PRESS TIMING) and sends the scan's result, a decision; the other device
 * runs the same human update with that scan in scan_press's place (bust_battle_ctx.scan_in). The rules' outcome (the
 * scores, the gauges, the PlayerStates) is then the same on both devices; the presentation (the camera, the stage's
 * scripts, the sparks, the rand() stream) is each device's own.
 *
 * The local side's pulse runs on its tick; the other side's waits for its decision (battle.c net_rules, net_resolve):
 * the deferred update, the steal transfer and the gauge's clamp run when it comes, which must be before the next beat
 * (bust_battle_net_waits holds the battle's tick until then). After each pulse the device sends its own side's outcome, a
 * check; a check that differs from this device's copy is a desync, and the side's owner wins.
 * .claude/docs/engine/NETPLAY.md "The round".
 */
#ifndef BUST_GAME_NETSYNC_H
#define BUST_GAME_NETSYNC_H

#include "scoring.h"

/* A side's judgement at a confirm pulse. */
typedef struct {
	u32 pulse;      /* the round's confirm pulse, from 0 */
	bool scanned;   /* the update scanned the pad (a free section or the side's own turn, no wind-up, no special done) */
	bust_scan scan;
} bust_net_decision;

/* A side's outcome after a pulse (both updates, the steal transfer and the gauge's clamp). The flags leave out the ones the
 * next tick clears (RESET, SCORED, REJECTED); the level is the gauge's. */
typedef struct {
	u32 pulse;
	s32 score;
	s32 gauge;
	u16 last_move;
	s16 combo;
	u16 flags;
	u16 chain_state;
	s16 countdown;
	u16 timing_err;
	s16 energy;
	s16 attack_param;
} bust_net_check;

#define BUST_NET_CHECK_FLAGS ((u16)~(BUST_PF_RESET | BUST_PF_SCORED | BUST_PF_REJECTED))

enum {
	BUST_NET_INBOX = 8,     /* decisions held ahead of their pulse */
	BUST_NET_CHECKS = 8,    /* pulses whose checks are kept for the comparison */
	BUST_NET_PADS = 1024,   /* the other side's pad samples not yet in its ring */
	BUST_NET_OUT = 512      /* what this device has to send, not yet taken by the session */
};

/* A pulse as the host resolved it, for a spectator: both decisions and both sides' outcome after it. */
typedef struct {
	u32 pulse;
	u32 tick;                  /* the host's battle tick of the pulse */
	bust_net_decision d[2];
	bust_net_check k[2];
} bust_net_watch;
enum { BUST_NET_WATCHES = 256 };   /* a spectator's pulses held ahead (it plays behind the players: up to a whole round) */
typedef enum { BUST_NET_OUT_PAD = 1, BUST_NET_OUT_DECISION, BUST_NET_OUT_CHECK, BUST_NET_OUT_WATCH, BUST_NET_OUT_PROGRESS } bust_net_out_kind;

/* One item to send. */
typedef struct {
	u8 kind;                  /* bust_net_out_kind */
	u32 tick;                 /* PAD: the battle tick the sample was taken on; PROGRESS: the host's resolved tick */
	u16 held;                 /* PAD: the logical buttons */
	bust_net_decision decision;
	bust_net_check check;
	bust_net_watch watch;      /* WATCH: the host's resolved pulse, for its spectators */
	u16 round;                 /* an item come in: the session's round it belongs to (a spectator may still watch the one before) */
} bust_net_out;

typedef struct {
	bool on;
	int local;                /* the side this device plays */
	u32 pulse;                /* confirm pulses this round */
	/* the other side's decisions not yet taken */
	bust_net_decision inbox[BUST_NET_INBOX];
	bool inbox_on[BUST_NET_INBOX];
	/* the other side's pad samples not yet pushed into its ring */
	u16 pads[BUST_NET_PADS];
	int pad_head;
	int pad_count;
	/* the other side's pulse waiting for its decision: the pulse's gate word and clock (the deferred update runs in them) */
	bool pending;
	u32 pend_pulse;
	u32 pend_tick;
	s32 shown_score;          /* the local side's score and flags before the pending pulse: what the presentation shows */
	u16 shown_flags;          /* until the other side's decision for it is in (bust_battle_shown_score) */
	u32 pend_gate;
	u32 pend_phase;           /* the clock's phase at the pulse: the onset bust_beat_time(phase) must not pass before it ends */
	s32 pend_snapshot;
	s32 pend_counter;
	s32 pend_countdown;
	bool pend_end;            /* the pulse ended the stream: the song's end waits for it */
	bust_net_decision pend_local;   /* this side's decision at that pulse (the host's WATCH item) */
	/* a spectator: no side of its own, both from the host's WATCH items, played behind the players */
	bool mixed;               /* the other device's edition ticks at another rate: the checks leave the ticks out (timing error, countdown) */
	bool watching;
	bust_net_watch *watch;    /* BUST_NET_WATCHES; the record's own, as `out`, from bust_net_sync_init to bust_net_sync_free */
	bool watch_on[BUST_NET_WATCHES];
	u32 ready_tick;           /* the host's round has run this far (PROGRESS): ticks up to it may run */
	/* the checks: this device's of both sides and the other device's of its side, by pulse */
	bust_net_check own[BUST_NET_CHECKS][2];
	bool own_on[BUST_NET_CHECKS];
	bust_net_check theirs[BUST_NET_CHECKS];
	bool theirs_on[BUST_NET_CHECKS];
	u32 done;                 /* pulses complete on this device */
	/* what this device sends */
	bust_net_out *out;        /* BUST_NET_OUT */
	int out_head;
	int out_count;
	/* the counts */
	u32 stalls;               /* waits for a late decision */
	u32 stall_ticks;          /* passes of the game loop held by them */
	bool stalled;             /* the last bust_battle_tick waited */
	u32 late_max;             /* the most ticks a decision came after its pulse */
	u32 desyncs;              /* checks that differed */
	u32 lost;                 /* items dropped on a full queue */
} bust_net_sync;

/* Netplay on for side `local`; everything of a round cleared. `n` is zeroed or was set by this before. Without memory the
 * record is off and the answer false. */
bool bust_net_sync_init(bust_net_sync *n, int local);
void bust_net_sync_free(bust_net_sync *n);
/* A round starts: the pulses, the queues and the checks cleared; on and local kept. */
void bust_net_sync_round(bust_net_sync *n);

/* The other side's decision; one for a pulse already taken is dropped. */
void bust_net_sync_decision(bust_net_sync *n, bust_net_decision const *d);
/* Takes the other side's decision for `pulse`: false when it has not come. */
bool bust_net_sync_take(bust_net_sync *n, u32 pulse, bust_net_decision *out);
bool bust_net_sync_has(bust_net_sync const *n, u32 pulse);

/* A spectator: the host's resolved pulse (one for a pulse already taken is dropped); taken at that pulse; how far the
 * host's round has run (every WATCH before it is in). */
void bust_net_sync_watch_in(bust_net_sync *n, bust_net_watch const *w);
bool bust_net_sync_watch_take(bust_net_sync *n, u32 pulse, bust_net_watch *out);
void bust_net_sync_progress(bust_net_sync *n, u32 tick);
/* The other side's next pad sample; popped in order. */
void bust_net_sync_pad(bust_net_sync *n, u16 held);
bool bust_net_sync_pop_pad(bust_net_sync *n, u16 *held);

/* Queues an item to send; taken in order by bust_net_sync_next_out. */
void bust_net_sync_emit(bust_net_sync *n, bust_net_out const *o);
bool bust_net_sync_next_out(bust_net_sync *n, bust_net_out *o);

/* Side p's check after `pulse`, from the rules' state. */
bust_net_check bust_net_check_of(bust_battle_ctx const *c, int p, u32 pulse);
/* Whether two checks agree. */
bool bust_net_check_equal(bust_net_check const *a, bust_net_check const *b);

/* This device's checks of both sides after a pulse that completed. Returns the other side's check for that pulse when it
 * came first and differs (*out filled, true): the owner's state to take. */
bool bust_net_sync_own(bust_net_sync *n, bust_net_check const both[2], bust_net_check *out);
/* The other device's check of its side. True (*out its check) when this device's copy for that pulse is known and
 * differs. */
bool bust_net_sync_theirs(bust_net_sync *n, bust_net_check const *c, bust_net_check *out);

#endif
