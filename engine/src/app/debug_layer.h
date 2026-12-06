/* debug_layer.h — the debug freeze's overlay: the game's internal values at the frozen frame, drawn over the picture.
 * Read-only: it never changes the game's state. */
#ifndef BUST_APP_DEBUG_LAYER_H
#define BUST_APP_DEBUG_LAYER_H

#include "battle.h"
#include "battle_setup.h"

/* Draws after bust_gfx_end (into the framebuffer's pixels). `in_battle` false shows the front end's line only. */
void bust_debug_layer_draw(bust_renderer *r, bust_battle_state const *b, bust_battle_setup const *s, bool in_battle,
	int fe_screen, int frame);

#endif
