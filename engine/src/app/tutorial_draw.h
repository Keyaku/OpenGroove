/* tutorial_draw.h — the Tutorial's lessons on screen.
 *
 * A lesson's page is up to three boxes of text, each pointing at the HUD part it explains (a frame round the part and a
 * line to it), and the press line at the frame's bottom ("Press <button> to continue"). The boxes fade in and out with the
 * director's fade (tutorial.h); the press line does not. The texts are English here, each with an id the language's
 * sentence file translates it by (translate.h bust_tr_id); the buttons are the icon set's in force.
 */
#ifndef BUST_APP_TUTORIAL_DRAW_H
#define BUST_APP_TUTORIAL_DRAW_H

#include "../gfx/gfx.h"
#include "hud_art.h"
#include "tutorial.h"

/* Draws the page that is up, in the 2D layer (after bust_gfx_flat_begin). */
void bust_tutorial_draw(bust_renderer *r, bust_tutorial const *t, bust_battle_state const *b, bust_hud_art const *hud);

/* A page's box's English text (NULL past its boxes); the line under the page's lowest box in the language set, `*cut`
 * true when a text did not fit its box's lines; a press line's width: for checking the texts against the frame. */
char const *bust_tutorial_text(int page, int box);
int bust_tutorial_page_bottom(int page, bool *cut);
int bust_tutorial_press_width(int need);
/* Whether a page's box (or, with page -1, press line `box`) has a text of its own in the language set. */
bool bust_tutorial_translated(int page, int box);
/* The press lines' English texts: 0 confirm, 1 dodge, 2 attack, 3 the touch screen's confirm. */
char const *bust_tutorial_press_text(int need);

#endif
