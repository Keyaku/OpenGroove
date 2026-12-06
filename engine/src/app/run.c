/* run.c — a run: the ladder of rounds. */
#include "run.h"

#include <string.h>

void bust_run_start(bust_run *const run, int const dancer, int const difficulty, bust_records *const records)
{
	memset(run, 0, sizeof(*run));
	run->result.state = BUST_RUN_ACTIVE;
	run->result.dancer = dancer;
	run->result.difficulty = difficulty;
	run->records = records;
}

void bust_run_set_hook(bust_run *const run, bust_run_result_fn const fn, void *const user)
{
	run->hook = fn;
	run->hook_user = user;
}

static void end_run(bust_run *const run, bust_run_state const state, int const kind)
{
	bust_run_result *const r = &run->result;
	r->state = state;
	r->scene_kind = kind;
	if (state == BUST_RUN_CLEARED && run->records) {
		/* mode_record_clear: the human's moveset id is the one marked. */
		bool const before = r->dancer >= 0 && r->dancer < BUST_ROSTER_MAX
			&& run->records->cleared[r->dancer];
		u8 const had5 = run->records->unlock5, had3 = run->records->unlock3;
		bust_records_mark_clear(run->records, r->dancer, r->difficulty);
		r->newly_cleared = !before;
		r->unlocked5 = !had5 && run->records->unlock5;
		r->unlocked3 = !had3 && run->records->unlock3;
	}
	if (run->hook) {
		run->hook(run->hook_user, r);
	}
}

bust_run_step bust_run_update(bust_run *const run, bust_battle_state *const b)
{
	if (run->result.state != BUST_RUN_ACTIVE) {
		return BUST_RUN_STEP_ENDED;
	}
	if (b->phase != BUST_PHASE_DONE) {
		return BUST_RUN_STEP_NOT_DECIDED;
	}

	bust_run_result *const r = &run->result;
	if (b->result == BUST_ROUND_RETRY) {
		/* mode13_exit, not ahead with the retry bit: the AI level is forgotten and the same round starts again
		 * (nothing is scored, the cursor does not move). */
		b->ladder.ai_level = 0;
		b->ladder.ai_level_saved = 0;
		bust_battle_restart(b);
		return BUST_RUN_STEP_NEXT_ROUND;
	}
	r->last_score = b->ctx.score[b->human];
	r->total_score += r->last_score;
	r->rounds_won = b->ladder.cursor;
	switch (b->result) {
	case BUST_ROUND_NEXT:
		if (bust_battle_next_round(b) >= 0) {
			return BUST_RUN_STEP_NEXT_ROUND;
		}
		end_run(run, BUST_RUN_LOST, 5);
		return BUST_RUN_STEP_ENDED;
	case BUST_ROUND_CLEARED:
		end_run(run, BUST_RUN_CLEARED, 0x1b);
		return BUST_RUN_STEP_ENDED;
	default:
		end_run(run, BUST_RUN_LOST, 5);
		return BUST_RUN_STEP_ENDED;
	}
}
