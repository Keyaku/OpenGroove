/* turn.h — the per-player update: produce a code, hand it to a handler.
 *
 * decomp/b_8001be08_turn.c: human_player_update (0x80021d40) and
 * cpu_player_update (0x80020890). Each runs once a frame.
 */
#ifndef BUST_GAME_TURN_H
#define BUST_GAME_TURN_H

#include "scoring.h"

void bust_turn_human_update(bust_battle_ctx *c, int p);
void bust_turn_cpu_update(bust_battle_ctx *c, int p);
/* Practice's matching (turn_beat_handler 0x80032fdc, decomp/e_8002f628_practice_mode.c): only PF_RESET / PF_SCORED cleared
 * a tick (no chart-code combo reset, no level from the gauge: the level moves only by the caller's finish rule), on a confirm
 * the move armed by the newest face press is matched against the move set's free list whatever the turn, a miss resets
 * (the caller plays the miss cue), then score_move_result. No steal, wind-up or gauge. */
void bust_turn_practice_update(bust_battle_ctx *c, int p);
/* The human's turn handler with the move given instead of matched from the pad (debug autoplay): on a confirm `code` is the
 * move the player entered with perfect timing (-1 none); everything after the matcher (the steal / dodge check, the
 * scoring, the acceptance rules) is the human handler's. */
void bust_turn_scripted_update(bust_battle_ctx *c, int p, s32 code);

#endif
