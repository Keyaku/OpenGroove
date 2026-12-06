/* hand_swaps.h — the dancers' alternate body parts (.claude/docs/formats/Animations.md "The second root in a battle").
 *
 * A clip's action events (clip header records {1, frame, arg}, model.h bust_clip.events) call the dancer overlay's
 * char_event_a hook, which relinks a body node's first child to one of the second root's nodes: the alternate hands. The
 * swaps are content, computed from the overlays (extract/extract_hands.c); commands 1 and 4 are each slot's default, issued
 * again at every clip start.
 */
#ifndef BUST_MODEL_HAND_SWAPS_H
#define BUST_MODEL_HAND_SWAPS_H

#include "../util/bust_a_groove.h"

/* The relink a command makes for dancer `code`; false when the command is not a hand swap. */
bool bust_hand_swap_lookup(char const *code, u16 cmd, int *parent, int *child);
/* The default child of `parent` (its command 1 or 4), or -1 when `parent` is not a swap slot. */
int bust_hand_default(char const *code, int parent);

#endif
