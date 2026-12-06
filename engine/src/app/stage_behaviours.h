/* stage_behaviours.h — where the stage behaviours run in the battle loop (.claude/docs/engine/CONTENT.md "The Lua runtime").
 *
 * Every stage behaviour is a script (scripts/data/stages names them; script/stage_script.h is their runtime). This
 * runs their hooks in a fixed order: their setup at the round's load, then each tick, each game frame before the lights'
 * frame and after it.
 */
#ifndef BUST_APP_STAGE_BEHAVIOURS_H
#define BUST_APP_STAGE_BEHAVIOURS_H

#include "battle_setup.h"

/* The round's load: the scripts' poses and the stage's wind reset, the stage's scripts made. */
void bust_stage_behaviours_init(bust_battle_setup *s, bust_battle_state *b);

/* One tick of the battle after the score tier is known: the scripts' per-tick and per-game-frame hooks, the lights' frame
 * (light animation) in its place among them. */
void bust_stage_behaviours_tick(bust_battle_setup *s, bust_battle_state *b, bust_renderer *r, int tier);
/* An animated .glb set's node worlds at `tick` (fractional between ticks: the draws of the smooth graphics types). */
void bust_stage_world_at(bust_battle_setup *s, f64 tick);

#endif
