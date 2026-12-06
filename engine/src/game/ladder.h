/* ladder.h — the run: a ladder of opponents.
 *
 * decomp/b_8001be08_modes.c: mode13_init (0x8001f15c), chart_move_build
 * (0x8001f5b4), mode13_run (the counter's clamp), mode13_exit (0x8001f8b4).
 * `0x80054ce8[row*12 + cursor]` is the next opponent's id, which is also the
 * stage and song id.
 */
#ifndef BUST_GAME_LADDER_H
#define BUST_GAME_LADDER_H

#include "roster.h"
#include "scoring.h"


typedef enum {
	BUST_ROUND_LOST = 0,   /* not ahead: the run ends */
	BUST_ROUND_NEXT,       /* ahead: the cursor stepped, the next opponent follows */
	BUST_ROUND_CLEARED,    /* ahead at the last step: the run is cleared */
	BUST_ROUND_RETRY       /* behind, and Start was pressed in the continue countdown: the same round again */
} bust_round_result;

typedef struct {
	u8 row;               /* 0x80068750 */
	s8 cursor;            /* 0x80068763 */
	u8 ai_level;          /* 0x80068751: the AI aggression counter */
	u8 ai_level_saved;    /* 0x80068758 */
	s8 difficulty;        /* 0x80068762: 0 / 1 / 2 */
	s32 stage_id;         /* 0x80068752: the opponent's id = stage = song */
	s32 moveset[2];       /* 0x80068770 */
	u8 alt_costume[2];    /* 0x80068754 */
	int human;            /* the active player */
	bool custom;          /* the port's STAGE ORDER WEIGHTED: `order` replaces the row */
	s8 order[BUST_LADDER_COLS];
	s8 venue[BUST_LADDER_COLS];   /* WEIGHTED: the round's stage when a custom stage took it, else -1 (the opponent's own) */
	u8 len;               /* the run's rounds (0: 12): the row's length, set with the opponent */
} bust_ladder;

/* mode13_init: draws the row (rand mod 4, signed as the original expands it),
 * zeroes the cursor and seeds the counter from the difficulty. */
void bust_ladder_init(bust_ladder *l, bust_rng *rng, int difficulty, int human, int human_dancer);

/* The opponent at the cursor, per chart_move_build: sets stage_id,
 * moveset[other], the secret-dancer remap and the mirror-match costume. */
int bust_ladder_opponent(bust_ladder *l, bust_data const *d);

/* The opponent chart_move_build would pick, without changing the state. */
int bust_ladder_peek(bust_ladder const *l, bust_data const *d);

/* The run moved to opponent `opp`'s round in its row (the first column it has): the cursor there and the counter it would
 * carry (bust_ladder_story_level's rule: each earlier round won with `round_score`). False (nothing changed) when the row
 * does not have it or the order is the port's own. --battle --stage: the stage is its own place in the run. */
bool bust_ladder_seek(bust_ladder *l, bust_data const *d, int opp, s32 round_score);

/* mode13_run: the counter's per-frame clamp for the difficulty. */
void bust_ladder_clamp(bust_ladder *l);

/* mode13_exit: a round ended. `ahead` is the human's PF_AHEAD, `score` the
 * human's score word. */
bust_round_result bust_ladder_round_end(bust_ladder *l, bool ahead, s32 score);

/* The port's Free Play: the AI counter a run at `difficulty` would carry into the round against stage `stage`, averaged over
 * the ladder rows' places of that stage (.claude/docs/mechanics/Runs.md "The stage order and the difficulty curve"): each earlier
 * round won with `round_score` (score / 15000) and the stage numbers' nudges, then the difficulty's clamp. The in-round
 * increments are left out. A stage in no row gets the difficulty's seed. */
u8 bust_ladder_story_level(bust_data const *d, int difficulty, int stage, s32 round_score);

/* The port's STAGE ORDER WEIGHTED (scripts/data/story_order.bdat, .claude/docs/mechanics/Runs.md "The stage order"): the dancers
 * of the content's rows 0..3 but row 0's last each get a key, its `place` (by dancer id) plus a uniform draw in
 * [-spread, spread]; the BUST_LADDER_COLS - 1 lowest keys in key order, then row 0's last. Draws from `rng`; returns the
 * run's length (0 without rows). */
int bust_ladder_weighted_order(bust_data const *d, f32 const place[BUST_ROSTER_MAX], f32 spread, bust_rng *rng,
	s8 order[BUST_LADDER_COLS]);
/* WEIGHTED's custom stages (ids `custom`, the content's slots after the disc's twelve): as many venues as rounds but the
 * last are drawn without replacement from the rounds' own stages (weight 1 each) and the custom stages (`weight` each);
 * each custom stage drawn takes its home dancer's round (bust_stage_dancer) when that is in the run and free, else a
 * random free round but the last. `venue[k]` is the custom stage of round k or -1. No custom stage, or `weight` 0: all -1. */
void bust_ladder_weighted_venues(s8 const *order, int len, s16 const *custom, int ncustom, f32 weight, bust_rng *rng,
	s8 venue[BUST_LADDER_COLS]);
/* The run's order from now on: `order` (and `venue`, NULL for none) instead of the row, `len` rounds. */
void bust_ladder_set_order(bust_ladder *l, s8 const *order, s8 const *venue, int len);
/* The stage of the round at the cursor against `opp`: the venue a custom stage took, else the opponent's own. */
int bust_ladder_stage(bust_ladder const *l, int opp);
/* bust_ladder_story_level over the weighted order: the counter averaged over `samples` drawn orders (a fixed seed). */
u8 bust_ladder_story_level_weighted(bust_data const *d, int difficulty, int stage, s32 round_score,
	f32 const place[BUST_ROSTER_MAX], f32 spread, int samples);

#endif
