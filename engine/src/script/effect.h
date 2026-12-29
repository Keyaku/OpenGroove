/* effect.h — the scripted effects' runtime (.claude/docs/engine/CONTENT.md "The Lua runtime").
 *
 * An effect is a Lua module (a dancer's data/dancers [effect] with script = effects.<name>); the
 * engine names none. The module returns a table of callbacks, each given the instance (`self`, its state; `self.params` is
 * the dancer's attack_effect table) and the call's context `ctx`:
 *
 *   init(self)                      once, when the round's effect is made
 *   event(self, ctx, arg, timer)    the clip's attack event (char_event_b); returns the cue it plays, or nil
 *   hand(self, ctx, cmd)            a clip's hand command (char_event_a)
 *   frame(self, ctx, dt)            the update, once a game frame
 *   draw(self, ctx)                 the draw: quads through bust.quad / bust.billboard / bust.rot_billboard
 *   active(self)                    whether anything is still running or drawn
 *
 * ctx: side, gate (the beat / confirm gate word), small (a small world), body / target / companion (the attacker, the other
 * dancer, the other's companion when out: pos, home, flags, countdown, scale, head, chest, dancer, and the target traits
 * pair_shift, beam_ground, head_offset, prop_scale_add, squash_companion, companion_z, squash_floor; `which` names it for
 * bust.dancer.point / bust.dancer.hand / bust.dancer.to_view), own / other / other_scale (the event's positions and the other's intensity), art
 * (the dancer's overlay art: uv, tex_u, tex_v, vec, common, rows, tab, cells, points).
 *
 * The API (bust.math, bust.dancer, bust.draw, ...) is declared in script/api_list.h, by topic; .claude/docs/engine/CONTENT.md
 * "The API" lists it.
 */
#ifndef BUST_SCRIPT_EFFECT_H
#define BUST_SCRIPT_EFFECT_H

#include "../game/attack.h"

/* Makes `a`'s effect from the module `script` with the dancer's attack_effect table; false (and no effect) on an error. */
bool bust_effect_make(bust_attack *a, char const *script, char const *dancer_code);
void bust_effect_free(bust_attack *a);
/* `dst` becomes a copy of `src`'s effect: its own instance, the same module and a deep copy of its state (the run-ahead frame
 * for drawing between ticks steps the copy, the effect itself untouched). */
void bust_effect_copy(bust_attack *dst, bust_attack const *src);

/* The art's table made now and kept (the events' and the hand commands' ctx.art): a round's start makes it, not the
 * attack's first event in mid-round. */
void bust_effect_warm_art(bust_attack_art const *art);

int bust_effect_event(bust_attack *a, bust_attack_art const *art, int arg, s32 timer, s32 const own[3], s32 const other[3],
	s32 other_scale, bool small, bust_attack_body const *body, bust_attack_body const *target, bust_rng *rng);
void bust_effect_frame(bust_attack *a, s32 dt, bust_rng *rng, bool small, bust_attack_body const *body,
	bust_attack_body const *target);
int bust_effect_draw(bust_attack const *a, bust_attack_project project,
	bust_attack_project project_view, void *user, bust_attack_quad *out, int max);
void bust_effect_hand(bust_attack *a, bust_attack_art const *art, int cmd, bust_attack_body const *body, bust_rng *rng);
bool bust_effect_active(bust_attack const *a);

/* Runs `expr` (a Lua expression over `self`, the instance) and returns its integer value (tests); `def` on an error. */
s64 bust_effect_eval(bust_attack const *a, char const *expr, s64 def);

/* The game's one rand() stream (the battle's), which bust.math.shared_rng() hands the scripts; NULL none. */
void bust_effect_set_shared_rng(bust_rng *rng);

/* Runs the Lua chunk `chunk` as a function of (self, data), `data` the bytes given (tests: loading and comparing an
 * instance against a RAM block); true when it returns nil or true; a string result (or the error) goes to `out`. */
bool bust_effect_run(bust_attack const *a, char const *chunk, char const *name, void const *data, size_t len, char *out,
	size_t out_len);

#endif
