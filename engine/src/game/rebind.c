/* rebind.c — the face buttons' bindings. */
#include "rebind.h"

#include "../game/matcher.h"

/* The keyboard's default keys, and the controller's default buttons.
 *
 * The controller's face buttons are positional: the platform's A is the
 * bottom one, B the right, X the left and Y the top.
 *
 * The game names its three after the PlayStation shapes, and the
 * original's own mapping is: the game's **square** is the PlayStation
 * *cross* - the left position - and the PlayStation's own square is the
 * one the game never asks for. The circle is the right position and the
 * triangle the top, on both families.
 *
 * So the defaults are the left, the right and the top, and the bottom
 * position is the spare. */
static int const default_key[BUST_FACE_COUNT] = { ' ', 'z', 'x' };
static int const default_pad[BUST_FACE_COUNT] = {
	BUST_PHYS_FACE_LEFT, BUST_PHYS_FACE_RIGHT, BUST_PHYS_FACE_TOP
};

void bust_rebind_default(bust_rebind *const r)
{
	if (!r) {
		return;
	}
	for (int i = 0; i < BUST_FACE_COUNT; i++) {
		r->key[i] = default_key[i];
		r->pad[i] = default_pad[i];
	}
}

bool bust_rebind_valid(bust_rebind const *const r)
{
	if (!r) {
		return false;
	}
	/* Every logical button needs a physical one. */
	for (int i = 0; i < BUST_FACE_COUNT; i++) {
		if (r->key[i] < 0) {
			return false;
		}
		if (r->pad[i] <= 0) {
			return false;
		}
	}
	/* And no physical button may serve two logical ones: a press would
	 * then satisfy both, and the prompt's order would be ambiguous. */
	for (int i = 0; i < BUST_FACE_COUNT; i++) {
		for (int j = i + 1; j < BUST_FACE_COUNT; j++) {
			if (r->key[i] == r->key[j]) {
				return false;
			}
			if (r->pad[i] == r->pad[j]) {
				return false;
			}
		}
	}
	return true;
}

u32 bust_rebind_press(bust_rebind const *const r, u32 const pressed)
{
	if (!r) {
		return pressed;
	}
	u32 out = pressed & (BUST_PAD_UP | BUST_PAD_DOWN | BUST_PAD_LEFT | BUST_PAD_RIGHT |
		BUST_PAD_START);
	/* The face buttons: the physical one becomes the logical one. */
	for (int i = 0; i < BUST_FACE_COUNT; i++) {
		int const phys = r->pad[i];
		if (phys > 0 && (pressed & (u32)phys)) {
			out |= (u32)(1u << i);
		}
	}
	return out;
}

u32 bust_rebind_key_press(bust_rebind const *const r, int const key)
{
	/* The keyboard's face buttons: a key code becomes the logical
	 * button it is bound to. */
	if (!r || key < 0) {
		return 0;
	}
	for (int i = 0; i < BUST_FACE_COUNT; i++) {
		if (r->key[i] == key) {
			return (u32)(1u << i);
		}
	}
	return 0;
}
