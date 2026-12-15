/* edit_keys.h — a text field's editing keys, as the platform reports them (platform/sdl.h bust_platform.edit_keys) and a
 * line editor takes them (app/console.h bust_console_edit): a key's code, BUST_EDIT_CTRL and BUST_EDIT_SHIFT added while
 * they are held. A letter held with Ctrl is its lower-case ASCII code (Ctrl+C: 'c' | BUST_EDIT_CTRL); the codes below
 * stay under the printable ones. */
#ifndef BUST_UTIL_EDIT_KEYS_H
#define BUST_UTIL_EDIT_KEYS_H

enum {
	BUST_EDIT_ENTER = 1,
	BUST_EDIT_BACKSPACE,
	BUST_EDIT_DELETE,
	BUST_EDIT_LEFT,
	BUST_EDIT_RIGHT,
	BUST_EDIT_HOME,
	BUST_EDIT_END,
	BUST_EDIT_UP,
	BUST_EDIT_DOWN,
	BUST_EDIT_PAGE_UP,
	BUST_EDIT_PAGE_DOWN,
	BUST_EDIT_TAB,
	BUST_EDIT_KEY = 0xff,     /* the key's part of a code */
	BUST_EDIT_CTRL = 0x100,
	BUST_EDIT_SHIFT = 0x200,
};

#endif
