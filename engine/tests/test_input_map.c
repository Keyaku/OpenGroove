/* test_input_map.c — the keyboard's action map (app/settings.h): the defaults, assign (a key serves one action of a kind,
 * Esc serves only ESCAPE and is fixed, the old first key moves to the second place), put at a place, the two sections, the
 * mouse's buttons, set's normalisation, the escape and arrows migrations, the legacy
 * key -> button migration, the key bitmap's reading as the pad's bits in a menu and in play, key names. */
#include <stdio.h>
#include <string.h>

#include "../src/app/settings.h"

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

static void press_key(u8 *const bits, int const key) { bits[key / 8] |= (u8)(1 << (key % 8)); }

/* how many actions hold `key` */
static int holders(bust_input_map const *const m, int const key)
{
	int n = 0;
	for (int a = 0; a < BUST_ACTION_COUNT; a++) {
		if (bust_input_map_has(m, a, key)) {
			n++;
		}
	}
	return n;
}

static void test_defaults(void)
{
	bust_input_map m;
	bust_input_map_default(&m);
	CHECK(bust_input_map_key(&m, BUST_ACTION_CONFIRM, 0) == BUST_KEY_ENTER && bust_input_map_key(&m, BUST_ACTION_CONFIRM, 1) == 'c', "CONFIRM is Enter and C");
	CHECK(bust_input_map_key(&m, BUST_ACTION_BACK, 0) == BUST_KEY_BACKSPACE && bust_input_map_key(&m, BUST_ACTION_BACK, 1) == BUST_INPUT_NONE, "BACK is Backspace");
	CHECK(bust_input_map_key(&m, BUST_ACTION_ESCAPE, 0) == BUST_KEY_ESCAPE, "ESCAPE is Esc");
	CHECK(holders(&m, 'c') == 2, "C is CONFIRM and CROSS (a menu action and a play action) (%d)", holders(&m, 'c'));
	CHECK(holders(&m, BUST_KEY_ESCAPE) == 1, "Esc serves one action");
	/* every key held by one action only, but C */
	int shared = 0;
	for (int k = 0; k < BUST_KEY_COUNT; k++) {
		if (holders(&m, k) > 1) {
			shared++;
		}
	}
	CHECK(shared == 5, "only C and the arrows (the menus' and the steps') are shared by default (%d)", shared);
	CHECK(bust_input_map_has(&m, BUST_ACTION_CIRCLE, BUST_KEY_MOUSE_LEFT) && bust_input_map_has(&m, BUST_ACTION_CROSS, BUST_KEY_MOUSE_RIGHT)
		&& bust_input_map_has(&m, BUST_ACTION_SQUARE, BUST_KEY_MOUSE(3)) && bust_input_map_has(&m, BUST_ACTION_TRIANGLE, BUST_KEY_MOUSE(4)),
		"the mouse: left MOVE 1, right MOVE 2, button 4 DODGE, button 5 ATTACK");
	/* out-of-range reads */
	CHECK(bust_input_map_key(&m, -1, 0) == BUST_INPUT_NONE && bust_input_map_key(&m, BUST_ACTION_COUNT, 0) == BUST_INPUT_NONE
		&& bust_input_map_key(&m, 0, 2) == BUST_INPUT_NONE && bust_input_map_key(&m, 0, -1) == BUST_INPUT_NONE && bust_input_map_key(NULL, 0, 0) == BUST_INPUT_NONE, "out-of-range reads are NONE");
	CHECK(!bust_input_map_has(&m, 0, -1) && !bust_input_map_bound(&m, 'm') && bust_input_map_bound(&m, 'z'), "has / bound");
	bust_input_map_clear(&m);
	CHECK(holders(&m, BUST_KEY_ENTER) == 0 && !bust_input_map_bound(&m, 'z'), "clear unbinds every key");
	CHECK(bust_action_menu(BUST_ACTION_CONFIRM) && bust_action_menu(BUST_ACTION_MENU_UP) && bust_action_menu(BUST_ACTION_SELECT) && !bust_action_menu(BUST_ACTION_UP)
		&& !bust_action_menu(BUST_ACTION_CROSS) && !bust_action_menu(BUST_ACTION_L2) && !bust_action_menu(BUST_ACTION_ESCAPE), "the two sections");
	CHECK(!bust_action_takes(BUST_ACTION_ESCAPE, 'q') && !bust_action_takes(BUST_ACTION_BACK, BUST_KEY_ESCAPE) && !bust_action_takes(BUST_ACTION_CONFIRM, BUST_KEY_MOUSE_LEFT)
		&& !bust_action_takes(BUST_ACTION_MENU_UP, BUST_KEY_MOUSE_RIGHT) && bust_action_takes(BUST_ACTION_CONFIRM, BUST_KEY_MOUSE(2)) && bust_action_takes(BUST_ACTION_CIRCLE, BUST_KEY_MOUSE_LEFT),
		"Esc and ESCAPE are fixed; the left and right buttons are no menu action's");
	CHECK(!strcmp(bust_action_name(BUST_ACTION_L2), "LEVEL SKIP") && !strcmp(bust_action_name(BUST_ACTION_CIRCLE), "MOVE 1") && !strcmp(bust_action_name(99), "?"), "action names");
}

static void test_set_assign(void)
{
	bust_input_map m;
	bust_input_map_default(&m);
	/* set normalises: out-of-range keys become none, a duplicate second key is dropped, an empty first place stays empty */
	bust_input_map_set(&m, BUST_ACTION_L1, 'a', 'a');
	CHECK(bust_input_map_key(&m, BUST_ACTION_L1, 0) == 'a' && bust_input_map_key(&m, BUST_ACTION_L1, 1) == BUST_INPUT_NONE, "set: a duplicate second key is dropped");
	bust_input_map_set(&m, BUST_ACTION_L1, BUST_INPUT_NONE, 'b');
	CHECK(bust_input_map_key(&m, BUST_ACTION_L1, 0) == BUST_INPUT_NONE && bust_input_map_key(&m, BUST_ACTION_L1, 1) == 'b', "set: the places as given");
	bust_input_map_set(&m, BUST_ACTION_L1, 300, -7);   /* 300: past the mouse's codes */
	CHECK(bust_input_map_key(&m, BUST_ACTION_L1, 0) == BUST_INPUT_NONE && bust_input_map_key(&m, BUST_ACTION_L1, 1) == BUST_INPUT_NONE, "set: keys out of range are unbound");
	bust_input_map_set(&m, -1, 'a', 'b');
	bust_input_map_set(&m, BUST_ACTION_COUNT, 'a', 'b');
	bust_input_map_set(NULL, 0, 'a', 'b');
	CHECK(!bust_input_map_bound(&m, 'a'), "set on a bad action changes nothing");

	/* assign: a key to an action goes to its first place; the former first moves to the second */
	bust_input_map_default(&m);
	bust_input_map_assign(&m, 'j', BUST_ACTION_SQUARE);
	CHECK(bust_input_map_key(&m, BUST_ACTION_SQUARE, 0) == 'j' && bust_input_map_key(&m, BUST_ACTION_SQUARE, 1) == BUST_KEY_SPACE, "assign: J first, Space second (%d %d)", bust_input_map_key(&m, BUST_ACTION_SQUARE, 0), bust_input_map_key(&m, BUST_ACTION_SQUARE, 1));
	/* a third key pushes the oldest out */
	bust_input_map_assign(&m, 'k', BUST_ACTION_SQUARE);
	CHECK(bust_input_map_key(&m, BUST_ACTION_SQUARE, 0) == 'k' && bust_input_map_key(&m, BUST_ACTION_SQUARE, 1) == 'j' && !bust_input_map_has(&m, BUST_ACTION_SQUARE, BUST_KEY_SPACE), "assign: two places, the oldest out");
	/* assigning a key an action already holds makes it the only key */
	bust_input_map_assign(&m, 'k', BUST_ACTION_SQUARE);
	CHECK(bust_input_map_key(&m, BUST_ACTION_SQUARE, 0) == 'k' && bust_input_map_key(&m, BUST_ACTION_SQUARE, 1) == BUST_INPUT_NONE, "assign: the same key again leaves it alone");
	/* a key leaves the actions of the same kind it held: Z from CIRCLE (a play action) goes to TRIANGLE */
	bust_input_map_assign(&m, 'z', BUST_ACTION_TRIANGLE);
	CHECK(bust_input_map_has(&m, BUST_ACTION_TRIANGLE, 'z') && !bust_input_map_has(&m, BUST_ACTION_CIRCLE, 'z'), "assign: Z leaves CIRCLE for TRIANGLE");
	CHECK(holders(&m, 'z') == 1, "assign: Z serves one action");
	/* a key may serve a menu action and a play action: P (PAUSE) to CONFIRM keeps both */
	bust_input_map_assign(&m, 'p', BUST_ACTION_CONFIRM);
	CHECK(bust_input_map_has(&m, BUST_ACTION_CONFIRM, 'p') && bust_input_map_has(&m, BUST_ACTION_PAUSE, 'p'), "assign: P is CONFIRM and PAUSE");
	/* but two menu actions never share one: Backspace to CONFIRM leaves BACK */
	bust_input_map_assign(&m, BUST_KEY_BACKSPACE, BUST_ACTION_CONFIRM);
	CHECK(bust_input_map_has(&m, BUST_ACTION_CONFIRM, BUST_KEY_BACKSPACE) && !bust_input_map_has(&m, BUST_ACTION_BACK, BUST_KEY_BACKSPACE), "assign: Backspace leaves BACK for CONFIRM");
	/* Esc and ESCAPE are fixed: neither assign changes anything */
	bust_input_map const before = m;
	CHECK(!bust_input_map_assign(&m, BUST_KEY_ESCAPE, BUST_ACTION_BACK) && !bust_input_map_assign(&m, 'q', BUST_ACTION_ESCAPE) && !memcmp(&before, &m, sizeof m),
		"assign: Esc stays ESCAPE's alone");
	/* the left click on a menu action is refused; on a battle action it is taken */
	CHECK(!bust_input_map_assign(&m, BUST_KEY_MOUSE_LEFT, BUST_ACTION_BACK) && bust_input_map_assign(&m, BUST_KEY_MOUSE_LEFT, BUST_ACTION_TRIANGLE)
		&& bust_input_map_has(&m, BUST_ACTION_TRIANGLE, BUST_KEY_MOUSE_LEFT) && !bust_input_map_has(&m, BUST_ACTION_CIRCLE, BUST_KEY_MOUSE_LEFT), "assign: the left click moves to ATTACK");
	/* put: a key at a place, the other place kept; NONE empties a place; the key leaves its section's other actions */
	bust_input_map_default(&m);
	CHECK(bust_input_map_put(&m, BUST_ACTION_CIRCLE, 1, 'v') && bust_input_map_key(&m, BUST_ACTION_CIRCLE, 0) == 'c' && bust_input_map_key(&m, BUST_ACTION_CIRCLE, 1) == 'v',
		"put: V in MOVE 1's second place, C kept");
	CHECK(bust_input_map_put(&m, BUST_ACTION_CIRCLE, 0, BUST_INPUT_NONE) && bust_input_map_key(&m, BUST_ACTION_CIRCLE, 0) == BUST_INPUT_NONE
		&& bust_input_map_key(&m, BUST_ACTION_CIRCLE, 1) == 'v', "put: the first place emptied, the second kept");
	CHECK(bust_input_map_put(&m, BUST_ACTION_TRIANGLE, 1, 'v') && !bust_input_map_has(&m, BUST_ACTION_CIRCLE, 'v'), "put: V leaves MOVE 1 for ATTACK");
	CHECK(bust_input_map_put(&m, BUST_ACTION_TRIANGLE, 0, 'v') && bust_input_map_key(&m, BUST_ACTION_TRIANGLE, 0) == 'v' && bust_input_map_key(&m, BUST_ACTION_TRIANGLE, 1) == BUST_INPUT_NONE,
		"put: a key moved within the action is held once");
	CHECK(bust_input_map_put(&m, BUST_ACTION_BACK, 1, 'v') && bust_input_map_has(&m, BUST_ACTION_TRIANGLE, 'v'), "put: V is BACK and ATTACK (two sections)");
	CHECK(!bust_input_map_put(&m, BUST_ACTION_ESCAPE, 0, BUST_INPUT_NONE) && !bust_input_map_put(&m, BUST_ACTION_BACK, 2, 'w'), "put: ESCAPE and a third place refused");
	/* bad arguments */
	bust_input_map const c = m;
	bust_input_map_assign(&m, -1, BUST_ACTION_L1);
	bust_input_map_assign(&m, BUST_KEY_COUNT, BUST_ACTION_L1);
	bust_input_map_assign(&m, 'a', -1);
	bust_input_map_assign(&m, 'a', BUST_ACTION_COUNT);
	bust_input_map_assign(NULL, 'a', 0);
	CHECK(!memcmp(&c, &m, sizeof m), "assign with bad arguments changes nothing");
}

static void test_migration(void)
{
	/* a map saved before ESCAPE: Esc is on another action and ESCAPE is empty */
	bust_input_map m;
	bust_input_map_default(&m);
	bust_input_map_set(&m, BUST_ACTION_ESCAPE, BUST_INPUT_NONE, BUST_INPUT_NONE);
	bust_input_map_set(&m, BUST_ACTION_BACK, BUST_KEY_ESCAPE, BUST_INPUT_NONE);
	bust_input_map_set(&m, BUST_ACTION_PAUSE, BUST_INPUT_NONE, BUST_INPUT_NONE);
	bust_input_map_add_escape(&m);
	CHECK(bust_input_map_key(&m, BUST_ACTION_ESCAPE, 0) == BUST_KEY_ESCAPE && holders(&m, BUST_KEY_ESCAPE) == 1, "escape migration: Esc is ESCAPE's alone");
	CHECK(bust_input_map_key(&m, BUST_ACTION_BACK, 0) == BUST_KEY_BACKSPACE, "escape migration: an empty BACK gets Backspace (%d)", bust_input_map_key(&m, BUST_ACTION_BACK, 0));
	CHECK(bust_input_map_key(&m, BUST_ACTION_PAUSE, 0) == 'p', "escape migration: an empty PAUSE gets P");
	/* a map saved before the menus' arrows: they take the steps' keys */
	bust_input_map_default(&m);
	bust_input_map_set(&m, BUST_ACTION_UP, 'w', BUST_INPUT_NONE);
	for (int d = 0; d < 4; d++) {
		bust_input_map_set(&m, BUST_ACTION_MENU_UP + d, BUST_INPUT_NONE, BUST_INPUT_NONE);
	}
	bust_input_map_add_escape(&m);
	CHECK(bust_input_map_key(&m, BUST_ACTION_MENU_UP, 0) == 'w' && bust_input_map_key(&m, BUST_ACTION_MENU_LEFT, 0) == BUST_KEY_LEFT, "arrows migration: the steps' keys");
	/* a BACK already bound is left alone */
	bust_input_map_default(&m);
	bust_input_map_set(&m, BUST_ACTION_BACK, 'b', BUST_INPUT_NONE);
	bust_input_map_add_escape(&m);
	CHECK(bust_input_map_key(&m, BUST_ACTION_BACK, 0) == 'b', "escape migration: a bound BACK stays");
	bust_input_map_add_escape(NULL);

	/* the legacy key -> button map: only the bindings the old defaults lacked carry over */
	s32 legacy[BUST_KEY_COUNT];
	for (int k = 0; k < BUST_KEY_COUNT; k++) {
		legacy[k] = BUST_INPUT_NONE;
	}
	legacy['m'] = BUST_PAD_SQUARE;     /* M was bound to Square by the old defaults */
	legacy['n'] = BUST_PAD_START;      /* N was bound to Start by the old defaults: now CONFIRM */
	legacy[' '] = BUST_PAD_SQUARE;     /* the old default: nothing new */
	legacy['v'] = BUST_PAD_L1;         /* no action then: ignored */
	bust_input_map_from_legacy(&m, legacy);
	CHECK(bust_input_map_has(&m, BUST_ACTION_SQUARE, 'm') && bust_input_map_has(&m, BUST_ACTION_SQUARE, BUST_KEY_SPACE), "legacy: M joins Square, Space stays");
	CHECK(bust_input_map_has(&m, BUST_ACTION_CONFIRM, 'n'), "legacy: Start's key becomes CONFIRM");
	CHECK(!bust_input_map_bound(&m, 'v'), "legacy: a key with no action is dropped");
	CHECK(bust_input_map_has(&m, BUST_ACTION_ESCAPE, BUST_KEY_ESCAPE), "legacy: the defaults underneath include ESCAPE");
	bust_input_map_from_legacy(&m, NULL);
	CHECK(bust_input_map_key(&m, BUST_ACTION_CONFIRM, 0) == BUST_KEY_ENTER && !bust_input_map_bound(&m, 'm'), "legacy NULL: the defaults");
}

static void test_pad_bits(void)
{
	bust_input_map m;
	bust_input_map_default(&m);
	u8 keys[BUST_KEY_BYTES];

	memset(keys, 0, sizeof keys);
	press_key(keys, BUST_KEY_ENTER);
	CHECK(bust_input_map_pad(&m, keys, true) == BUST_PAD_CROSS, "menu: Enter is Cross (%x)", bust_input_map_pad(&m, keys, true));
	CHECK(bust_input_map_pad(&m, keys, false) == 0, "play: Enter is no move");
	memset(keys, 0, sizeof keys);
	press_key(keys, BUST_KEY_BACKSPACE);
	CHECK(bust_input_map_pad(&m, keys, true) == BUST_PAD_BACK, "menu: Backspace is BACK (Circle)");
	memset(keys, 0, sizeof keys);
	press_key(keys, 'c');
	CHECK(bust_input_map_pad(&m, keys, true) == BUST_PAD_CROSS, "menu: C confirms, and is not also a move");
	CHECK(bust_input_map_pad(&m, keys, false) == BUST_PAD_CIRCLE, "play: C is the Circle move (MOVE 1)");
	memset(keys, 0, sizeof keys);
	press_key(keys, 'p');
	CHECK(bust_input_map_pad(&m, keys, false) == BUST_PAD_START && bust_input_map_pad(&m, keys, true) == BUST_PAD_START, "P is Start in play and in a menu");
	memset(keys, 0, sizeof keys);
	press_key(keys, BUST_KEY_UP);
	press_key(keys, 'z');
	press_key(keys, 'x');
	u32 const want = BUST_PAD_UP | BUST_PAD_CROSS | BUST_PAD_TRIANGLE;
	CHECK(bust_input_map_pad(&m, keys, false) == want, "play: Up + Z + X = Up + Triangle + Cross (%x)", bust_input_map_pad(&m, keys, false));
	/* in a menu the Circle and Cross actions do not press their own buttons: Z and C belong to the confirm / back of the menus */
	CHECK((bust_input_map_pad(&m, keys, true) & BUST_PAD_CIRCLE) == 0, "menu: Z (the CIRCLE action) presses no Circle");
	CHECK(bust_input_map_pad(&m, keys, true) & BUST_PAD_UP, "menu: Up is Up");
	/* the sections apart: W the menus' UP alone, I the steps' UP alone */
	bust_input_map_put(&m, BUST_ACTION_MENU_UP, 1, 'w');
	bust_input_map_put(&m, BUST_ACTION_UP, 1, 'i');
	memset(keys, 0, sizeof keys);
	press_key(keys, 'w');
	CHECK(bust_input_map_pad(&m, keys, true) == BUST_PAD_UP && bust_input_map_pad(&m, keys, false) == 0, "W: Up on a menu, nothing in a battle");
	memset(keys, 0, sizeof keys);
	press_key(keys, 'i');
	CHECK(bust_input_map_pad(&m, keys, true) == 0 && bust_input_map_pad(&m, keys, false) == BUST_PAD_UP, "I: Up in a battle, nothing on a menu");
	/* LEVEL SKIP is L2 with Select, in a battle */
	memset(keys, 0, sizeof keys);
	press_key(keys, '1');
	CHECK(bust_input_map_pad(&m, keys, false) == (BUST_PAD_L2 | BUST_PAD_SELECT) && bust_input_map_pad(&m, keys, true) == 0, "1: the level skip in a battle");
	/* the mouse: its battle buttons only in a battle (no Triangle's BACK on a menu from button 5) */
	memset(keys, 0, sizeof keys);
	press_key(keys, BUST_KEY_MOUSE(4));
	press_key(keys, BUST_KEY_MOUSE_LEFT);
	CHECK(bust_input_map_pad(&m, keys, false) == (BUST_PAD_TRIANGLE | BUST_PAD_CIRCLE) && bust_input_map_pad(&m, keys, true) == 0, "mouse: ATTACK and MOVE 1 in a battle, nothing on a menu");
	/* two keys of one action are one press */
	memset(keys, 0, sizeof keys);
	press_key(keys, BUST_KEY_ENTER);
	press_key(keys, 'c');
	CHECK(bust_input_map_pad(&m, keys, true) == BUST_PAD_CROSS, "menu: Enter + C is one Cross");
	CHECK(bust_input_map_action(&m, keys, BUST_ACTION_CONFIRM) && !bust_input_map_action(&m, keys, BUST_ACTION_BACK), "action state");
	CHECK(bust_input_map_pad(&m, NULL, true) == 0 && bust_input_map_pad(NULL, keys, true) == 0 && !bust_input_map_action(NULL, keys, 0), "NULL arguments");
	/* every action's every key reaches the pad in play, and none reaches it for an empty map */
	bust_input_map e;
	bust_input_map_clear(&e);
	memset(keys, 0xff, sizeof keys);
	CHECK(bust_input_map_pad(&e, keys, false) == 0, "an empty map reads no pad bit");
	/* an out-of-range key bit in the map does not read outside the bitmap */
	bust_input_map_set(&e, BUST_ACTION_UP, 255, BUST_INPUT_NONE);
	CHECK(bust_input_map_pad(&e, keys, false) == BUST_PAD_UP, "key 255 is a valid key");
}

static void test_names(void)
{
	CHECK(!strcmp(bust_key_name(BUST_KEY_ENTER), "ENTER") && !strcmp(bust_key_name(BUST_KEY_ESCAPE), "ESCAPE") && !strcmp(bust_key_name(BUST_KEY_TAB), "TAB")
		&& !strcmp(bust_key_name(BUST_KEY_SPACE), "SPACE") && !strcmp(bust_key_name(BUST_KEY_BACKSPACE), "BACKSPACE"), "named keys");
	CHECK(!strcmp(bust_key_name('a'), "A") && !strcmp(bust_key_name('1'), "1") && !strcmp(bust_key_name(BUST_KEY_UP), "UP") && !strcmp(bust_key_name(BUST_KEY_RIGHT), "RIGHT"), "letters, digits, arrows");
	CHECK(!strcmp(bust_key_name(BUST_KEY_HID(58)), "F1") && !strcmp(bust_key_name(BUST_KEY_HID(69)), "F12"), "function keys");
	CHECK(!strcmp(bust_key_name(248), "LCTRL") && !strcmp(bust_key_name(255), "RGUI"), "modifiers");
	CHECK(!strcmp(bust_key_name(BUST_KEY_HID(89)), "KP1") && !strcmp(bust_key_name(BUST_KEY_HID(98)), "KP0"), "the keypad");
	CHECK(!strcmp(bust_key_name(1), "?") && !strcmp(bust_key_name(BUST_INPUT_NONE), "?"), "an unknown key");
	CHECK(!strcmp(bust_key_name(BUST_KEY_MOUSE_LEFT), "MOUSE L") && !strcmp(bust_key_name(BUST_KEY_MOUSE(2)), "MOUSE M") && !strcmp(bust_key_name(BUST_KEY_MOUSE(3)), "MOUSE4"),
		"the mouse's buttons");
}

int main(void)
{
	printf("test: the input map\n");
	test_defaults();
	test_set_assign();
	test_migration();
	test_pad_bits();
	test_names();
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
