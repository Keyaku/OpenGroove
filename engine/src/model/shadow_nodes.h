/* shadow_nodes.h — which body node each shadow piece rides on.
 *
 * A dancer's mesh carries its shadow as type-4 nodes (flat hulls of the body parts, in stream order); `shadow_draw` (0x8002e338) draws
 * the n-th piece through the world matrix of body node `list[n]`, the list being the third argument it is given (`CharStruct + 0x36d2`,
 * right after the 30-byte node map at `+0x36b4`). The overlay's init function and post-build hook write the list and the hand
 * commands of its char_event_a hook rewrite entries; both are content (the dancer scripts' `shadow_nodes` and `shadow_writes`). */
#ifndef BUST_MODEL_SHADOW_NODES_H
#define BUST_MODEL_SHADOW_NODES_H

#include "../script/content.h"

/* The list the init and the post-build hook leave for the dancer `code` ("HEAT", "STRI", ...), `*count` entries; NULL for an unknown code. */
u8 const *bust_shadow_nodes(char const *code, int *count);

/* Applies the command `cmd`'s shadow-list writes to `list` (BUST_SHADOW_PIECES entries). */
void bust_shadow_apply(char const *code, u32 cmd, u8 *list);

/* A clip's start on `list`: the hook's commands 1 and 4 (dancer_cmd issues them), which put the two hand pieces back on
 * the default hands. Nothing else of the list changes: a piece another command moved for good stays (SYOW's release). */
void bust_shadow_clip_start(char const *code, u8 *list);

#endif
