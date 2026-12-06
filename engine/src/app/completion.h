/* completion.h — a save slot's completion, as a percentage (the SAVES screen; .claude/docs/engine/ARCHITECTURE.md "The save slots").
 *
 * Three sources, in order:
 *   1. a mod's `completion.lua` (the scripts' `require "completion"`): a function called with the slot's state (below) that
 *      returns 0..100, or nil to leave it to the next source;
 *   2. the built-in formula, only when the content has the disc's whole set (its 14 dancers, ids 0..13, and its 12 stages):
 *      every dancer counts one point once cleared (its Dance View is open), and a dancer that has a lock (needs_clear /
 *      needs_unlock) one more once it can be picked; the percentage is the points earned over the points there are, rounded
 *      down, so 100 is only every dancer cleared. Custom dancers count as the disc's do;
 *   3. otherwise unknown (-1: the screen shows "??%").
 *
 * The script's argument (a table): `disc` (the disc's whole set is there), `builtin` (source 2's percentage, nil without the
 * set), `stages` (the stage count), `story_wins`, `songs_played`, `songs_cleared`, `best_score`, and `dancers`, an array of
 * { code, id, open (can be picked), cleared (Dance View open), locked (has a lock), played, best_score }. */
#ifndef BUST_APP_COMPLETION_H
#define BUST_APP_COMPLETION_H

#include "progress.h"

/* Whether the content has the disc's whole set (14 dancers, 12 stages). */
bool bust_completion_disc_set(void);

/* The built-in formula's percentage (source 2) over the roster, whatever the content. */
int bust_completion_builtin(bust_records const *r);

/* The slot's completion, 0..100, or -1 unknown. */
int bust_completion_percent(bust_progress const *g);

#endif
