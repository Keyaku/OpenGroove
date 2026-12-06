/* early_cues.h — a dancer's clip sound events (type 2) ahead of their ticks, for an output heard long after it is written
 * to (a Bluetooth one, .claude/docs/engine/ARCHITECTURE.md "The heard clock"). A playing clip's events are known from its
 * start: each tick the events up to `lead` ticks on are given out, once each. Those in a clip's first `lead` ticks come
 * with its start, as early as they can; one given out stays given out if the clip is then cut short. */
#ifndef BUST_APP_EARLY_CUES_H
#define BUST_APP_EARLY_CUES_H

#include "battle.h"

enum { BUST_EARLY_CUES_MAX_LEAD = 60 };   /* ticks */

typedef struct {
	bool on;      /* this plays the dancer's clip sounds, in place of the events as they pass */
	int clip;     /* the clip under way and its start tick: one playing of it */
	u32 start;
	u32 done;     /* the tick the events are given out through */
	f32 at;       /* the clip's frame there */
} bust_early_cues;

/* The cues due at the battle's tick with `lead` ticks in front (0: none, the state goes off when the clip under way ends,
 * so no event is heard twice); their count, at most `max`. *owned: whether the cues given here are the ones to play, not the
 * events that pass now. Called at each pose; a second call in a tick gives nothing more. */
int bust_early_cues_step(bust_early_cues *e, bust_battle_state const *b, int player, int lead, u16 *out, int max, bool *owned);

#endif
