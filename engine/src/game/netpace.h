/* netpace.h — a netplay round's two songs kept in step, and the presses made while the round's clock is held.
 *
 * Each device's round follows its own song as it is heard there. The song on one device can run behind the other's (a
 * longer way to the speaker, a gap in the sound); the device ahead then waits for each of the other's decisions, and its
 * clock is held at the beat after the pulse once the distance passes the time left there (battle.c bust_battle_net_waits).
 * Both measure the distance from the decisions alone: when one came against when the same pulse's was made here, less the
 * way between. The device ahead plays its song a little slower until they meet.
 * .claude/docs/engine/NETPLAY.md "The songs in step".
 */
#ifndef BUST_GAME_NETPACE_H
#define BUST_GAME_NETPACE_H

#include "../util/bust_a_groove.h"

enum {
	BUST_PACE_PULSES = 8,       /* the pulses whose times are kept */
	BUST_PACE_OF = 4,           /* the distance is the least of the last so many: a datagram's late arrival only adds to one */
	BUST_PACE_NEAR_US = 15000,  /* nearer than this is in step: a pass of the loop on each side */
	BUST_PACE_OVER_US = 10000000   /* a distance is made up over this long, */
};
#define BUST_PACE_MOST 0.02     /* but never faster than this share of the song's speed (a third of a semitone) */

typedef struct {
	u64 here[BUST_PACE_PULSES];    /* when the pulse's decision was made here and when the other side's came (0 not yet) */
	u64 there[BUST_PACE_PULSES];
	u32 pulse[BUST_PACE_PULSES];
	s64 ahead[BUST_PACE_OF];       /* the last measured distances, in microseconds (this device ahead: above 0) */
	u32 count;
} bust_net_pace;

/* A round starts (or goes on after a stop). */
void bust_net_pace_reset(bust_net_pace *p);
/* Pulse `pulse`'s decision made here, or the other side's come, at `now_us`; rtt_us: the round trip between the two. */
void bust_net_pace_here(bust_net_pace *p, u32 pulse, u64 now_us, u32 rtt_us);
void bust_net_pace_there(bust_net_pace *p, u32 pulse, u64 now_us, u32 rtt_us);
/* How far ahead of the other device's song this one runs (0: behind, in step, or not known yet). */
u32 bust_net_pace_ahead(bust_net_pace const *p);
/* The speed the song is played at here: 1, or a little under. */
double bust_net_pace_speed(bust_net_pace const *p);

enum { BUST_PAD_LOG = 64 };

/* The pad as each pass of the loop read it while the clock was held. */
typedef struct {
	struct { u64 us; u32 held, pressed; } e[BUST_PAD_LOG];
	int count;
} bust_pad_log;

void bust_pad_log_clear(bust_pad_log *l);
/* A pass's pad; one with nothing new is left out. */
void bust_pad_log_add(bust_pad_log *l, u64 us, u32 held, u32 pressed);
/* The pad a tick that stands for the time after `from_us` up to `to_us` samples: the buttons held at its end and those
 * pressed in it. */
u32 bust_pad_log_tick(bust_pad_log const *l, u64 from_us, u64 to_us);
/* The buttons pressed after `us`. */
u32 bust_pad_log_after(bust_pad_log const *l, u64 us);

#endif
