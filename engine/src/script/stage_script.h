/* stage_script.h — the scripted stage behaviours' runtime (.claude/docs/engine/CONTENT.md "The Lua runtime").
 *
 * A stage behaviour is a Lua module (a data/stages [behaviour] with script = stages.<name>); the engine names none.
 * The module returns callbacks, each given the instance (`self`; `self.params` is the entry's table) and the call's `ctx`:
 *
 *   init(self, ctx)                 the round's load
 *   tick(self, ctx)                 every tick, before the frames
 *   frame(self, ctx, dt)            once a game frame
 *   before_lights(self, ctx)        once a game frame, before the lights' frame
 *   after_lights(self, ctx)         once a game frame, after it
 *   camera(self, ctx)               every tick: the camera's placement as six numbers (eye x, y, z, target x, y, z) and a
 *                                   roll, or nothing to leave it to the director or the stage's path (ctx.camera: theirs)
 *
 *   draw(self, ctx)                 every draw of the scene, after the floor and the instance's sets drawn before, before
 *                                   its sets drawn after, the shadows and the dancers: bust.immediate's polygons, drawn
 *                                   where they are called (ctx.sub: the draw's place past ctx.tick)
 *   late_draw(self, ctx)            every draw, after the scene, the attacks and the instance's late sets, under the stage
 *                                   camera's view: the same, for what goes over them
 *
 * The game's own behaviours have neither draw hook, and a round without one runs no script in a draw: an instance shows its
 * retained sets (script/objects.h), drawn after the floor or after the scene and the attacks, and its horizon panorama
 * lists (bust.stage.pano(layer, key, list): scripts/stages/horizon/quads.lua has the format; model/panorama.h
 * bust_pano_quad).
 *
 * ctx: tier (the score tier), tick (the battle clock), gate (the beat / confirm gate word), turn (the chart's: 0 free, 1 / 2 a
 * player's), scores (both), human (the human player's index), camera (eye x y z, target x y z, roll as placed before the
 * scripts), dt (a game frame's ticks), practice,
 * small (a small world), dancers (their positions), codes and costumes (the dancers' codes and "A" / "B"), ids (their ids,
 * the absent one -1).
 *
 * The API (bust.math, bust.mesh, bust.scene, ...) is declared in script/api_list.h, by topic; .claude/docs/engine/CONTENT.md
 * "The API" lists it.
 */
#ifndef BUST_SCRIPT_STAGE_SCRIPT_H
#define BUST_SCRIPT_STAGE_SCRIPT_H

#include "../app/battle_setup.h"

/* The round's load: the stage's scripts are made and their init run. */
void bust_stage_scripts_init(bust_battle_setup *s, bust_battle_state *b);

/* The round goes: its stage instances, their object sets and panorama lists are freed, and the scene draws none of them.
 * True when there were instances. */
bool bust_stage_scripts_out(bust_battle_setup *s);

/* The hooks, at the registry's points (app/stage_behaviours.c). */
enum { BUST_STAGE_HOOK_TICK, BUST_STAGE_HOOK_FRAME, BUST_STAGE_HOOK_BEFORE_LIGHTS, BUST_STAGE_HOOK_AFTER_LIGHTS };
void bust_stage_scripts_run(bust_battle_setup *s, bust_battle_state *b, bust_renderer *r, int tier, int hook);

/* The scripts' camera hook (the first instance whose camera returns a placement); false when none does. */
bool bust_stage_scripts_camera(bust_battle_setup *s, bust_battle_state *b, int tier, bust_camera_placement *out);

/* The instances' late sets, after the scene and the attacks. */
void bust_stage_scripts_draw_late(bust_battle_setup *s, bust_renderer *r);

/* A Lua list of panorama quads (at stack index idx) into out; the count. */
int bust_stage_pano_quads(struct lua_State *L, int idx, bust_pano_quad *out, int max);

/* Tests: the stage whose tables bust.stage.table reads with no round running. */
void bust_stage_script_bind_code(char const *code);

/* Tests: the light animation bust.light.on / lights_turn_y act on when no round is running. */
void bust_stage_script_bind_lights(bust_light_anim *a);

/* Runs `expr` over the instance of the stage's script `index` (tests); `def` on an error. */
s64 bust_stage_script_eval(int index, char const *expr, s64 def);

#endif
