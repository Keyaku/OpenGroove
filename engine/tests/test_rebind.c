/* test_rebind.c — the face buttons' bindings.
 *
 * The game has three face buttons, named for the PlayStation shapes. A pad
 * has four physical positions, and the player may bind any of them to any
 * of the game's buttons.
 *
 * Two rules the binding must satisfy:
 *   - every logical button needs a physical one, or its prompts could not
 *     be entered at all;
 *   - no physical button may serve two logical ones, or a press would
 *     satisfy both and the prompt's order would be ambiguous.
 */
#include <stdio.h>

#include "../src/game/matcher.h"
#include "../src/game/rebind.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

int main(void)
{
	bust_rebind r;
	bust_rebind_default(&r);
	CHECK(bust_rebind_valid(&r), "the defaults are usable");
	/* The defaults: the keyboard's space, z and x; the pad's left, right
	 * and top. */
	CHECK(r.key[BUST_FACE_SQUARE] == ' ', "the square's key");
	CHECK(r.key[BUST_FACE_CIRCLE] == 'z', "the circle's key");
	CHECK(r.key[BUST_FACE_TRIANGLE] == 'x', "the triangle's key");
	CHECK(r.pad[BUST_FACE_SQUARE] == BUST_PHYS_FACE_LEFT,
		"the square's pad button (the PlayStation cross)");
	CHECK(r.pad[BUST_FACE_CIRCLE] == BUST_PHYS_FACE_RIGHT,
		"the circle's pad button");
	CHECK(r.pad[BUST_FACE_TRIANGLE] == BUST_PHYS_FACE_TOP,
		"the triangle's pad button");

	/* A press of the physical buttons becomes the logical ones. */
	u32 out = bust_rebind_press(&r, BUST_PHYS_FACE_LEFT);
	CHECK(out == BUST_PAD_SQUARE, "the left button plays the square (%#x)", out);
	out = bust_rebind_press(&r, BUST_PHYS_FACE_RIGHT);
	CHECK(out == BUST_PAD_CIRCLE, "the right button plays the circle (%#x)", out);
	out = bust_rebind_press(&r, BUST_PHYS_FACE_TOP);
	CHECK(out == BUST_PAD_TRIANGLE, "the top button plays the triangle (%#x)", out);
	/* The bottom button is not bound by default, so it does nothing. */
	out = bust_rebind_press(&r, BUST_PHYS_FACE_BOTTOM);
	CHECK(out == 0, "an unbound button does nothing (%#x)", out);
	/* The directions and the start pass through. */
	out = bust_rebind_press(&r, BUST_PAD_UP | BUST_PAD_START);
	CHECK(out == (BUST_PAD_UP | BUST_PAD_START), "the directions pass through");

	/* A rebind: swap the square and the triangle. */
	r.pad[BUST_FACE_SQUARE] = BUST_PHYS_FACE_TOP;
	r.pad[BUST_FACE_TRIANGLE] = BUST_PHYS_FACE_BOTTOM;
	CHECK(bust_rebind_valid(&r), "the swapped rebind is usable");
	out = bust_rebind_press(&r, BUST_PHYS_FACE_TOP);
	CHECK(out == BUST_PAD_SQUARE, "the top button now plays the square");
	out = bust_rebind_press(&r, BUST_PHYS_FACE_BOTTOM);
	CHECK(out == BUST_PAD_TRIANGLE, "the bottom button now plays the triangle");

	/* An invalid rebind: two logical buttons on one physical button. */
	r.pad[BUST_FACE_CIRCLE] = BUST_PHYS_FACE_TOP;
	CHECK(!bust_rebind_valid(&r), "two logical buttons on one physical is refused");
	/* And one with no physical button. */
	bust_rebind_default(&r);
	r.pad[BUST_FACE_CIRCLE] = 0;
	CHECK(!bust_rebind_valid(&r), "a button with no physical one is refused");
	/* And the keyboard's side. */
	bust_rebind_default(&r);
	r.key[BUST_FACE_CIRCLE] = r.key[BUST_FACE_SQUARE];
	CHECK(!bust_rebind_valid(&r), "two logical buttons on one key is refused");

	/* The keyboard's press. */
	bust_rebind_default(&r);
	CHECK(bust_rebind_key_press(&r, 'z') == BUST_PAD_CIRCLE, "'z' plays the circle");
	CHECK(bust_rebind_key_press(&r, 'q') == 0, "an unbound key does nothing");
	r.key[BUST_FACE_CIRCLE] = 'q';
	CHECK(bust_rebind_key_press(&r, 'q') == BUST_PAD_CIRCLE, "the rebound key plays it");
	CHECK(bust_rebind_key_press(&r, 'z') == 0, "the old key no longer does");

	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
