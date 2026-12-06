/* debugctl.h — the debug controls.
 *
 * Three keys, for testing the port without a Memory Card and without the
 * original's menus:
 *
 *   R  reset the stage. The music, the camera and the chart go back to
 *      where they started, so a run can be repeated without quitting.
 *      There is a half-second cooldown, so a held key does not reset
 *      repeatedly.
 *   F9 freeze the game loop. This is a debug pause, not the original's
 *      pause: nothing moves, and the music stops being pulled. The
 *      frozen picture carries the debug layer (the loop frame, the stage,
 *      the battle tick, the camera...); while frozen, H hides / shows it
 *      (the picture alone, for a screenshot; software renderer) and N
 *      runs one game step and freezes again (main.c).
 *
 *   F5 player 1 plays itself as a perfect player following the HUD: at each confirm the move of the last prompt row (the
 *      second, level-gated row when it shows: it scores about three times the first)
 *      with perfect timing, the dodge (0xaa) when an attack is pending, never an attack; the moves go through the human
 *      handler's checks and the scoring's acceptance rules unchanged (game/turn.h bust_turn_scripted_update), F6 steps the stage's score tier (off, 0, 1, 2: the stage's
 *      animations and effects by tier without playing for it), F7 a free camera (first person: WASD, Space / C, the mouse or
 *      the arrows); a line at the top says which are on (main.c).
 *
 * The controls are read from the raw key presses, so they work whatever
 * the player has bound the pad's buttons to.
 */
#ifndef BUST_APP_DEBUGCTL_H
#define BUST_APP_DEBUGCTL_H

#include "../util/bust_a_groove.h"

/* The states the debug controls can be in. */
typedef enum {
	BUST_DEBUG_NONE = 0,
	BUST_DEBUG_RESET,   /* the stage was reset this frame */
	BUST_DEBUG_PAUSE    /* the pause was toggled this frame */
} bust_debug_action;

typedef struct {
	bool paused;        /* the game loop is frozen */
	u32 reset_cool;     /* the ticks until the next reset is allowed */
	bool was_p;         /* the pause key's previous state */
	bool was_r;         /* the reset key's previous state */
} bust_debug_ctl;

/* Starts the controls. */
void bust_debug_init(bust_debug_ctl *d);

/* Reads the raw key presses and applies the controls.
 *
 * `keys` is the platform's key state, one flag per key code; `paused` is
 * the caller's current pause state, and is updated.
 *
 * Returns what happened: a reset, a pause toggle, or nothing. */
bust_debug_action bust_debug_poll(bust_debug_ctl *d, u8 const *keys, int key_count,
	bool *paused);

/* The keys the controls use, as the platform's key codes. */
#define BUST_DEBUG_KEY_RESET 'r'
enum { BUST_DEBUG_KEY_PAUSE = 128 + 66 };   /* F9 (HID 66): P is the keyboard's PAUSE */

/* The reset's cooldown, in ticks (the game runs at 50 a second, so half a
 * second is 25). */
enum { BUST_DEBUG_RESET_COOLDOWN = 25 };

#endif
