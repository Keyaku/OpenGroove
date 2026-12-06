/* camcuts.h — the engine's own camera cuts, for a round without the disc's camera data.
 *
 * The director (game/camdir.h) plays 21 generic path sections relative to a dancer's focus point and the stage's own
 * sections (section 0 the intro) in world units. Without the disc's generic table (DFS1/G_COMM) or a stage's camera, these
 * stand in: shots made here from a few parameters each (orbits, push-ins, pull-outs, crane moves, tracks), in the
 * original's section format (.claude/docs/mechanics/Camera.md "The generic section table"): a block list of {u32 size; u16 count;
 * u16 flags 0x4000; count x {s16 eye[3], s16 target[3]}}, zero-terminated. Their scale follows the original's (an eye 1100
 * to 6900 units from its target, 60 to 240 records a section); the paths are the engine's own.
 */
#ifndef BUST_GAME_CAMCUTS_H
#define BUST_GAME_CAMCUTS_H

#include "../util/bust_a_groove.h"

enum { BUST_CAMCUTS_GENERIC = 21 };

/* The 21 generic sections as a block list (built once); `size` its bytes. */
u8 const *bust_camcuts_generic(size_t *size);
/* One stage section, the intro: a turn about the stage's centre closing in on it, in world units. */
u8 const *bust_camcuts_intro(size_t *size);

#endif
