/* test_pad.c — the controller list over SDL's virtual joysticks: a pad present at start is opened once (SDL also announces
 * it with an added event), its face positions and the extra buttons are read, an unplug (the removed event carries the
 * instance id) closes the right pad. */
#include <stdio.h>

#include <SDL3/SDL.h>

#include "../src/platform/pad.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

static void pump(bust_pads *const p)
{
	SDL_Event ev;
	SDL_UpdateJoysticks();
	while (SDL_PollEvent(&ev)) {
		if (ev.type == SDL_EVENT_GAMEPAD_ADDED || ev.type == SDL_EVENT_GAMEPAD_REMOVED || ev.type == SDL_EVENT_GAMEPAD_REMAPPED) {
			bust_pad_event(p, (int)ev.type, (int)ev.gdevice.which);
		}
	}
}

int main(void)
{
	printf("test: the controllers\n");
	/* only the virtual pads below (vendor / product 0): a real controller on the machine would take a slot */
	SDL_SetHint(SDL_HINT_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT, "0x0000/0x0000");
	SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "0");
	if (!SDL_Init(SDL_INIT_GAMEPAD)) {
		printf("no SDL gamepad subsystem; skipped\nOK\n"); return 0;
	}
	SDL_VirtualJoystickDesc desc;
	SDL_INIT_INTERFACE(&desc);
	desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
	desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
	desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
	SDL_JoystickID const a = SDL_AttachVirtualJoystick(&desc), b = SDL_AttachVirtualJoystick(&desc);
	if (!a || !b) {
		printf("no virtual joysticks (%s); skipped\nOK\n", SDL_GetError()); SDL_Quit(); return 0;
	}
	bust_pads p;
	bust_pad_open(&p);
	pump(&p);   /* the added events for the two pads already open */
	CHECK(p.count == 2, "two pads, each opened once (%d)", p.count);
	SDL_Joystick *const j0 = SDL_GetGamepadJoystick((SDL_Gamepad *)p.pads[0].handle);
	SDL_Joystick *const j1 = SDL_GetGamepadJoystick((SDL_Gamepad *)p.pads[1].handle);
	SDL_SetJoystickVirtualButton(j1, SDL_GAMEPAD_BUTTON_WEST, true);
	SDL_SetJoystickVirtualButton(j1, SDL_GAMEPAD_BUTTON_BACK, true);
	SDL_SetJoystickVirtualButton(j1, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, true);
	SDL_SetJoystickVirtualAxis(j1, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 32767);
	SDL_SetJoystickVirtualButton(j0, SDL_GAMEPAD_BUTTON_SOUTH, true);
	pump(&p);
	u32 const b1 = bust_pad_buttons_of(&p, 1), b0 = bust_pad_buttons_of(&p, 0);
	CHECK(b1 == (BUST_PHYS_FACE_LEFT | BUST_PHYS_SELECT | BUST_PHYS_R1 | BUST_PHYS_R2), "pad 1: the left face, Select, R1, R2 (%#x)", b1);
	CHECK(b0 == BUST_PHYS_FACE_BOTTOM, "pad 0: the bottom face (%#x)", b0);
	/* unplug the first: the second becomes pad 0 */
	SDL_JoystickID const id1 = SDL_GetJoystickID(j1);
	SDL_DetachVirtualJoystick(SDL_GetJoystickID(j0));
	pump(&p);
	CHECK(p.count == 1 && p.pads[0].instance == (s32)id1, "the first unplugged: one pad left, the second (%d)", p.count);
	CHECK(bust_pad_buttons_of(&p, 0) & BUST_PHYS_FACE_LEFT, "its buttons read as pad 0");
	bust_pad_close(&p);
	SDL_Quit();
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
