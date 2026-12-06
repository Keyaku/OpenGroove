/* animmap.h — the move id to animation clip mapping.
 *
 * The game's move ids and the character's animation clips are two different
 * spaces. The move id is what the chart asks for and what the prompt
 * describes; the clip is what the dancer plays.
 *
 * The mapping is the original's own: the command moves (the letters, the
 * neutral pose and the finishes) map to clips 0..50, the solos to 51..59,
 * and the reaction states to 60..83. The table is read back from the EXE
 * and cross-checked against the Dance View's menu table.
 *
 * The RE is in the parent repo's .claude/docs/formats/Animations.md ("Clip names — FINAL") and
 * the machine-readable map in `proprietary/re/_shared/anim_map.json`.
 */
#ifndef BUST_GAME_ANIMMAP_H
#define BUST_GAME_ANIMMAP_H

#include "../util/bust_a_groove.h"

/* The battle's idle: the WAIT clip. */
enum { BUST_CLIP_WAIT = 60 };

/* The clip a move id plays. Returns -1 for a move id with no clip. */
int bust_anim_clip_for_move(int move_id);

/* The clip a reaction state plays. Returns -1 for an unknown state. */
int bust_anim_clip_for_state(int state_id);

/* The clip a dancer command's animation id plays: a move id (0..72) or a
 * reaction state (100..182), as the handlers pass them to dancer_cmd.
 * Returns -1 for an id the table does not map. */
int bust_anim_clip_for_id(int id);

/* dancer_cmd's translation (0x80030160) with the context the original uses: a command
 * move (id < 0x24) whose clip is `base` of an alternate row plays the row's `alt` when
 * the dancer's CURRENT clip is the row's cond0 or cond1 (EXE table 0x800558a8, 15 rows
 * {base, alt, cond0, cond1}). Other ids are as bust_anim_clip_for_id. */
int bust_anim_clip_in_context(int id, int current_clip);

/* A two-part move (ids 200..299): the first clip and the one queued after it
 * (`idx = (id + 0x38) & 0xff` into the EXE's pair tables 0x80055940/0x80055948); -1 for an
 * id that is not one, or whose entry is unused. */
int bust_anim_pair_first(int id);
int bust_anim_pair_second(int id);

#endif
