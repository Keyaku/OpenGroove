/* run.h — a run: the ladder of rounds, from the first opponent to the end.
 *
 * mode 13's exit (mode13_exit, 0x8001f8b4) decides what follows a round. A
 * round the human won steps the ladder and loads the next opponent; at cursor
 * 12 the run is cleared: the clear is recorded (mode_record_clear,
 * game/records.h) and the game leaves for the scene `scene_exit_kind 0x1b`
 * (the ending). A round not won leaves, after the battle's continue
 * countdown and GAME OVER tail, for scene kind 5 (the title).
 *
 * This module is the run's owner above app/battle.c: it turns "the round is
 * decided" into "load the next round" or "the run is over", keeps the totals
 * and records, and hands the end to the front-end through `bust_run_result_fn`.
 * There is no screen after a run: the caller leaves for the title (lost) or
 * the ending (cleared) as soon as the result is in.
 */
#ifndef BUST_APP_RUN_H
#define BUST_APP_RUN_H

#include "../game/records.h"
#include "../gfx/gfx.h"
#include "battle.h"

typedef enum {
	BUST_RUN_ACTIVE = 0,
	BUST_RUN_LOST,        /* scene kind 5: the round was not won */
	BUST_RUN_CLEARED      /* scene kind 0x1b: cursor 12 reached */
} bust_run_state;

/* What the front-end gets when a run ends. */
typedef struct {
	bust_run_state state;
	int dancer;            /* the human's dancer id */
	int difficulty;        /* 0 / 1 / 2 */
	int rounds_won;        /* opponents beaten (the ladder cursor) */
	s32 last_score;        /* the last round's score for the human */
	s32 total_score;       /* the score summed over the rounds played */
	int scene_kind;        /* the original's scene_exit_kind: 5 or 0x1b */
	bool newly_cleared;    /* this dancer's cleared byte went from 0 to 1 */
	bool unlocked5;        /* unlock_char5 / unlock_char3 became set with this clear (secret dancers 12 / 13: inferred) */
	bool unlocked3;
} bust_run_result;

typedef void (*bust_run_result_fn)(void *user, bust_run_result const *result);

typedef struct {
	bust_run_result result;
	bust_records *records;       /* the slot's record, or NULL */
	bust_run_result_fn hook;
	void *hook_user;
} bust_run;

/* A run begins with the human on `dancer`. `records` may be NULL. */
void bust_run_start(bust_run *run, int dancer, int difficulty, bust_records *records);
void bust_run_set_hook(bust_run *run, bust_run_result_fn fn, void *user);

typedef enum {
	BUST_RUN_STEP_NOT_DECIDED = 0,   /* the round is still being played */
	BUST_RUN_STEP_NEXT_ROUND,        /* the battle is on the next opponent: reload the round */
	BUST_RUN_STEP_ENDED              /* the run is over: run->result holds how */
} bust_run_step;

/* Called every frame after the battle ticks. When the round is decided it
 * steps the ladder: a win loads the next opponent into `b` (the caller then
 * calls bust_setup_load_round), the end fires the hook once. */
bust_run_step bust_run_update(bust_run *run, bust_battle_state *b);

#endif
