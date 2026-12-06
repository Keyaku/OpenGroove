/* test_shortcuts.c — the PC shortcuts in the platform's event read: a key pressed with Ctrl, Alt or Super held is the
 * shortcut's and never the game's; Alt+Enter asks for the full-screen toggle, Alt+F4 quits; the modifier keys alone and
 * plain keys stay the game's.
 *   SDL_VIDEODRIVER=offscreen build/test_test_shortcuts */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "../src/platform/sdl.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

static void key(SDL_Keycode const k, SDL_Scancode const sc, SDL_Keymod const mod, bool const down)
{
	SDL_Event e;
	memset(&e, 0, sizeof e);
	e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
	e.key.key = k;
	e.key.scancode = sc;
	e.key.mod = mod;
	e.key.down = down;
	SDL_PushEvent(&e);
}

static bool pressed(bust_platform const *const p, int const kc) { return (p->keys_pressed[kc / 8] >> (kc % 8)) & 1; }

int main(void)
{
	if (!getenv("SDL_VIDEODRIVER")) {
		SDL_setenv_unsafe("SDL_VIDEODRIVER", "offscreen", 0);
	}
	static bust_platform p;
	if (!bust_platform_open(&p, "test", 512, 256)) {
		printf("no SDL video; skipped\nOK\n"); return 0;
	}
	int const enter = 13, lalt = 248 + (SDL_SCANCODE_LALT - SDL_SCANCODE_LCTRL);

	/* Enter alone is the game's */
	key(SDLK_RETURN, SDL_SCANCODE_RETURN, SDL_KMOD_NONE, true);
	bust_platform_poll_input(&p);
	CHECK(pressed(&p, enter) && !p.fullscreen_toggle, "Enter alone is a game key");
	key(SDLK_RETURN, SDL_SCANCODE_RETURN, SDL_KMOD_NONE, false);
	bust_platform_poll_input(&p);

	/* Alt+Enter: the Alt key itself is seen, the Enter is not; the toggle is asked for */
	key(SDLK_LALT, SDL_SCANCODE_LALT, SDL_KMOD_LALT, true);
	key(SDLK_RETURN, SDL_SCANCODE_RETURN, SDL_KMOD_LALT, true);
	bust_platform_poll_input(&p);
	CHECK(!pressed(&p, enter), "Alt+Enter is no Enter press");
	CHECK(pressed(&p, lalt), "the Alt key itself is still a key");
	CHECK(p.fullscreen_toggle, "Alt+Enter asks for the full-screen toggle");
	p.fullscreen_toggle = false;
	key(SDLK_RETURN, SDL_SCANCODE_RETURN, SDL_KMOD_LALT, false);
	key(SDLK_LALT, SDL_SCANCODE_LALT, SDL_KMOD_NONE, false);
	bust_platform_poll_input(&p);

	/* Ctrl+C: neither the C nor a toggle */
	key('c', SDL_SCANCODE_C, SDL_KMOD_LCTRL, true);
	bust_platform_poll_input(&p);
	CHECK(!pressed(&p, 'c') && !p.fullscreen_toggle, "Ctrl+C is no C press");
	key('c', SDL_SCANCODE_C, SDL_KMOD_LCTRL, false);
	bust_platform_poll_input(&p);

	/* Alt+F4 quits */
	CHECK(!bust_platform_quit(&p), "not quitting yet");
	key(SDLK_F4, SDL_SCANCODE_F4, SDL_KMOD_LALT, true);
	bust_platform_poll_input(&p);
	CHECK(bust_platform_quit(&p), "Alt+F4 quits");

	bust_platform_close(&p);
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
