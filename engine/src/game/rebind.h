/* rebind.h — the face buttons' bindings.
 *
 * The game has three face buttons, named for the PlayStation shapes:
 * **square**, **circle** and **triangle**. The prompt sequences name them
 * by their bit, so a rebind has to translate the player's choice into the
 * bit the game uses.
 *
 * The port lets the player choose which *physical* button plays which
 * logical one, on the keyboard and on the controller. The rules never see
 * the difference: the rebind is applied to the press mask before it is
 * matched against the prompt.
 *
 * The bindings are **per save slot**, because they are how the player
 * plays. The PC settings are shared; these are not.
 */
#ifndef BUST_GAME_REBIND_H
#define BUST_GAME_REBIND_H

#include "../util/bust_a_groove.h"

/* The **physical** face buttons, by position.
 *
 * The game names its three face buttons after the PlayStation shapes, but
 * a pad has four positions and the player may bind any of them to any of
 * the game's buttons. The platform reports the physical positions, and the
 * rebind turns them into the game's logical buttons.
 *
 * The bits are their own: the game's BUST_PAD_* bits mean the *logical*
 * buttons, so the physical ones must not share their values. */
enum {
	BUST_PHYS_FACE_BOTTOM = 0x100,   /* the platform's A */
	BUST_PHYS_FACE_RIGHT = 0x200,   /* the platform's B */
	BUST_PHYS_FACE_LEFT = 0x400,   /* the platform's X */
	BUST_PHYS_FACE_TOP = 0x800,   /* the platform's Y */
	BUST_PHYS_FACE_MASK = 0xf00,
};

/* The three face buttons, as the game names them. */
typedef enum {
	BUST_FACE_SQUARE = 0,
	BUST_FACE_CIRCLE,
	BUST_FACE_TRIANGLE,
	BUST_FACE_COUNT
} bust_face_button;

/* The rebind: which physical button plays which logical one.
 *
 * `map[logical]` is the physical button's identifier. The identifiers are
 * the platform's own: for the keyboard, a key code; for a controller, the
 * logical button's own bit. */
typedef struct {
	/* The keyboard: the key code bound to each logical face button. */
	int key[BUST_FACE_COUNT];
	/* The controller: the physical button bound to each logical one.
	 * The platform's face buttons are positional, so these are the
	 * BUST_PAD_* bits of the *physical* button. */
	int pad[BUST_FACE_COUNT];
} bust_rebind;

/* The defaults: the keyboard's space, z and x; the controller's left,
 * right and top. */
void bust_rebind_default(bust_rebind *r);

/* True when the binding is usable: every logical button has a physical
 * one, and no physical button is used twice.
 *
 * A face button with no physical button would make its prompts
 * impossible to enter, and two logical buttons on one physical button
 * would make them ambiguous - so those bindings are refused. */
bool bust_rebind_valid(bust_rebind const *r);

/* Translates a press mask from the physical buttons into the logical ones
 * the game's rules use.
 *
 * `pressed` is a mask of the physical buttons; the result is a mask of the
 * BUST_PAD_* bits. The directions and the start button pass through. */
u32 bust_rebind_press(bust_rebind const *r, u32 pressed);

/* The logical buttons a key press triggers, by the rebind. The keyboard's
 * directions and start are bound separately, in the input map. */
u32 bust_rebind_key_press(bust_rebind const *r, int key);

#endif
