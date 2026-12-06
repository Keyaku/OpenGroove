/* test_platform_events.c — the background freeze's wake-up (platform/sdl.h bust_platform_input_pending,
 * bust_platform_drop_motion): a quit or a window's close request is found behind any number of a pad's or the mouse's
 * motion events (a pad in use leaves dozens queued when the window loses focus, and nothing drains the queue while the
 * game is frozen), and the frozen loop's drop of the motion events keeps the wake-up events. */
#include <stdio.h>

#include <SDL3/SDL.h>

#include "../src/platform/sdl.h"

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

static void push(Uint32 const type, int const count)
{
	for (int i = 0; i < count; i++) {
		SDL_Event e;
		SDL_zero(e);
		e.type = type;
		SDL_PushEvent(&e);
	}
}

static int queued(void) { return SDL_PeepEvents(NULL, 0, SDL_PEEKEVENT, SDL_EVENT_FIRST, SDL_EVENT_LAST); }

int main(void)
{
	if (!SDL_Init(SDL_INIT_EVENTS)) {
		printf("SDL_Init: %s; skipped\nOK\n", SDL_GetError()); return 0;
	}
	bust_platform p;
	SDL_zero(p);
	printf("test: the background freeze's wake-up\n");

	push(SDL_EVENT_GAMEPAD_AXIS_MOTION, 150);
	push(SDL_EVENT_JOYSTICK_AXIS_MOTION, 150);
	CHECK(!bust_platform_input_pending(&p), "a pad's motion alone does not wake the frozen loop");
	push(SDL_EVENT_QUIT, 1);
	CHECK(bust_platform_input_pending(&p), "a quit behind 300 motion events wakes it");
	SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);

	push(SDL_EVENT_MOUSE_MOTION, 100);
	push(SDL_EVENT_GAMEPAD_UPDATE_COMPLETE, 100);
	push(SDL_EVENT_WINDOW_CLOSE_REQUESTED, 1);
	CHECK(bust_platform_input_pending(&p), "a window's close request behind 200 motion events wakes it");
	bust_platform_drop_motion(&p);
	CHECK(queued() == 1, "the frozen loop's drop leaves the close request alone (%d events left)", queued());
	CHECK(bust_platform_input_pending(&p), "and it still wakes the loop");

	SDL_Quit();
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
