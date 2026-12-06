/* pad.c — the controllers. */
#include "pad.h"

#include <string.h>

#include <SDL3/SDL.h>

char const *bust_pad_type_word(int const sdl_type)
{
	switch (sdl_type) {
	case SDL_GAMEPAD_TYPE_STANDARD: return "standard";
	case SDL_GAMEPAD_TYPE_XBOX360: return "xbox360";
	case SDL_GAMEPAD_TYPE_XBOXONE: return "xboxone";
	case SDL_GAMEPAD_TYPE_PS3: return "ps3";
	case SDL_GAMEPAD_TYPE_PS4: return "ps4";
	case SDL_GAMEPAD_TYPE_PS5: return "ps5";
	case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO: return "switch_pro";
	case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT: return "joycon_left";
	case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT: return "joycon_right";
	case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR: return "joycon_pair";
	case SDL_GAMEPAD_TYPE_GAMECUBE: return "gamecube";
#if SDL_VERSION_ATLEAST(3, 4, 18)   /* the Steam type is missing from older SDL3 headers (3.4.14 has none) */
	case SDL_GAMEPAD_TYPE_STEAM: return "steam";
#endif
	default: return "unknown";
	}
}

/* The facts the pad rules match (SDL reads Steam's record of the real pad behind its virtual one: the type, the ids and
 * the name are the real pad's under Steam Input). */
static void facts_of(bust_pad *const pad, SDL_Gamepad *const c)
{
	snprintf(pad->type, sizeof pad->type, "%s", bust_pad_type_word((int)SDL_GetGamepadType(c)));
	pad->vendor = SDL_GetGamepadVendor(c);
	pad->product = SDL_GetGamepadProduct(c);
	switch (SDL_GetGamepadButtonLabel(c, SDL_GAMEPAD_BUTTON_SOUTH)) {
	case SDL_GAMEPAD_BUTTON_LABEL_A: pad->south = BUST_PAD_LABEL_A; break;
	case SDL_GAMEPAD_BUTTON_LABEL_B: pad->south = BUST_PAD_LABEL_B; break;
	case SDL_GAMEPAD_BUTTON_LABEL_CROSS: pad->south = BUST_PAD_LABEL_CROSS; break;
	default: pad->south = BUST_PAD_LABEL_NONE; break;
	}
}

/* Adds a controller by joystick instance id. Returns the pad, or NULL (no room, not a gamepad, or already open: SDL
 * announces the pads present at start with an added event too, after bust_pad_open has opened them). */
static bust_pad *pad_add(bust_pads *const p, SDL_JoystickID const id)
{
	if (p->count >= (int)(sizeof(p->pads) / sizeof(p->pads[0]))) {
		return NULL;
	}
	if (!SDL_IsGamepad(id)) {
		return NULL;
	}
	for (int i = 0; i < p->count; i++) {
		if (p->pads[i].instance == (s32)id) {
			return NULL;
		}
	}
	SDL_Gamepad *const c = SDL_OpenGamepad(id);
	if (!c) {
		return NULL;
	}
	bust_pad *const pad = &p->pads[p->count];
	memset(pad, 0, sizeof(*pad));
	pad->handle = c;
	pad->index = p->count;
	pad->instance = (s32)id;
	facts_of(pad, c);
	char const *const name = SDL_GetGamepadName(c);
	snprintf(pad->name, sizeof(pad->name), "%s", name ? name : "controller");
	char const *const serial = SDL_GetGamepadSerial(c), *const path = SDL_GetGamepadPath(c);
	char key[sizeof pad->key];
	if (serial && *serial) {
		snprintf(key, sizeof key, "s:%s", serial);
	} else if (path && *path) {
		snprintf(key, sizeof key, "p:%s", path);
	} else {
		snprintf(key, sizeof key, "n:%04x:%04x:%s", pad->vendor, pad->product, name ? name : "controller");
	}
	memcpy(pad->key, key, sizeof key);
	p->count++;
	/* the player this pad was (back after a reconnect), else the first player without a connected pad: a pad back over
	 * another connection (a DS4 on USB after Bluetooth) has another key, and must not fall to player 2 while player 1 has
	 * none */
	int pl = -1;
	for (int k = 0; k < 2; k++) {
		if (pl >= 0) {
			break;
		}
		if (!p->owner[k] && p->owner_key[k][0] && !strcmp(p->owner_key[k], pad->key)) {
			pl = k;
		}
	}
	for (int k = 0; k < 2; k++) {
		if (pl >= 0) {
			break;
		}
		if (!p->owner[k]) {
			pl = k;
		}
	}
	if (pl >= 0) {
		p->owner[pl] = pad->instance; memcpy(p->owner_key[pl], pad->key, sizeof pad->key);
	}
	p->any = true;
	return pad;
}

int bust_pad_open(bust_pads *const p)
{
	if (!p) {
		return 0;
	}
	memset(p, 0, sizeof(*p));
	p->last = -1;
	int n = 0;
	SDL_JoystickID *ids = SDL_GetGamepads(&n);
	for (int i = 0; ids && i < n; i++) {
		pad_add(p, ids[i]);
	}
	SDL_free(ids);
	return p->count;
}

/* `which` is the joystick instance id the event carries. */
bool bust_pad_event(bust_pads *const p, int const type, int const which)
{
	if (!p) {
		return false;
	}
	switch (type) {
	case SDL_EVENT_GAMEPAD_ADDED: {
		bust_pad const *const pad = pad_add(p, (SDL_JoystickID)which);
		return pad != NULL;
	}
	case SDL_EVENT_GAMEPAD_REMOVED: {
		for (int i = 0; i < p->count; i++) {
			if (p->pads[i].instance != which) {
				continue;
			}
			for (int k = 0; k < 2; k++) {
				if (p->owner[k] == which) {
					p->owner[k] = 0;   /* its key stays: the same pad back is that player's */
				}
			}
			SDL_CloseGamepad((SDL_Gamepad *)p->pads[i].handle);
			/* The list keeps its order, so the remaining pads shift down (player 2's pad becomes player 1's). */
			for (int j = i; j + 1 < p->count; j++) {
				p->pads[j] = p->pads[j + 1];
			}
			p->count--;
			memset(&p->pads[p->count], 0, sizeof(p->pads[0]));
			if (p->last == i) {
				p->last = -1;
			} else if (p->last > i) {
				p->last--;
			}
			p->any = p->count > 0;
			return true;
		}
		return false;
	}
	case SDL_EVENT_GAMEPAD_REMAPPED: {
		for (int i = 0; i < p->count; i++) {
			if (p->pads[i].instance != which) {
				continue;
			}
			facts_of(&p->pads[i], (SDL_Gamepad *)p->pads[i].handle);
			return true;
		}
		return false;
	}
	default:
		return false;
	}
}

/* The buttons a pad's state means: the face buttons by position (the rebind makes them the game's), the rest as they are.
 * The D-pad and the start button are the same everywhere, and the left
 * stick stands in for the D-pad on a pad that has no D-pad. */
static u32 logical_buttons(SDL_Gamepad *const c)
{
	u32 out = 0;
	/* The D-pad. */
	if (SDL_GetGamepadButton(c, SDL_GAMEPAD_BUTTON_DPAD_UP)) {
		out |= BUST_PAD_UP;
	}
	if (SDL_GetGamepadButton(c, SDL_GAMEPAD_BUTTON_DPAD_DOWN)) {
		out |= BUST_PAD_DOWN;
	}
	if (SDL_GetGamepadButton(c, SDL_GAMEPAD_BUTTON_DPAD_LEFT)) {
		out |= BUST_PAD_LEFT;
	}
	if (SDL_GetGamepadButton(c, SDL_GAMEPAD_BUTTON_DPAD_RIGHT)) {
		out |= BUST_PAD_RIGHT;
	}
	/* The start button. */
	if (SDL_GetGamepadButton(c, SDL_GAMEPAD_BUTTON_START)) {
		out |= BUST_PAD_START;
	}
	/* The face buttons, reported by **position**: the platform's south is
	 * the bottom one, east the right, west the left and north the top. The
	 * rebind turns the positions into the game's logical buttons.
	 *
	 * SDL3's names are positional on every pad (a Nintendo pad's B is its
	 * south), so the default rebind is the same for every model: left the
	 * game's square, right its circle, top its triangle, bottom the cross.
	 * Only the icon differs (app/pad_icons.h).
	 */
	if (SDL_GetGamepadButton(c, SDL_GAMEPAD_BUTTON_SOUTH)) {
		out |= BUST_PHYS_FACE_BOTTOM;
	}
	if (SDL_GetGamepadButton(c, SDL_GAMEPAD_BUTTON_EAST)) {
		out |= BUST_PHYS_FACE_RIGHT;
	}
	if (SDL_GetGamepadButton(c, SDL_GAMEPAD_BUTTON_WEST)) {
		out |= BUST_PHYS_FACE_LEFT;
	}
	if (SDL_GetGamepadButton(c, SDL_GAMEPAD_BUTTON_NORTH)) {
		out |= BUST_PHYS_FACE_TOP;
	}
	/* Select, the shoulders, the triggers (half travel). */
	if (SDL_GetGamepadButton(c, SDL_GAMEPAD_BUTTON_BACK)) {
		out |= BUST_PHYS_SELECT;
	}
	if (SDL_GetGamepadButton(c, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER)) {
		out |= BUST_PHYS_L1;
	}
	if (SDL_GetGamepadButton(c, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER)) {
		out |= BUST_PHYS_R1;
	}
	if (SDL_GetGamepadAxis(c, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > 16000) {
		out |= BUST_PHYS_L2;
	}
	if (SDL_GetGamepadAxis(c, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > 16000) {
		out |= BUST_PHYS_R2;
	}
	/* The left stick stands in for the D-pad. */
	int const dead = 12000;
	Sint16 const ax = SDL_GetGamepadAxis(c, SDL_GAMEPAD_AXIS_LEFTX);
	Sint16 const ay = SDL_GetGamepadAxis(c, SDL_GAMEPAD_AXIS_LEFTY);
	if (ax < -dead) {
		out |= BUST_PAD_LEFT;
	} else if (ax > dead) {
		out |= BUST_PAD_RIGHT;
	}
	if (ay < -dead) {
		out |= BUST_PAD_UP;
	} else if (ay > dead) {
		out |= BUST_PAD_DOWN;
	}
	Sint16 const rx = SDL_GetGamepadAxis(c, SDL_GAMEPAD_AXIS_RIGHTX), ry = SDL_GetGamepadAxis(c, SDL_GAMEPAD_AXIS_RIGHTY);
	if (rx < -dead || rx > dead || ry < -dead || ry > dead) {
		out |= BUST_PHYS_RSTICK;
	}
	return out;
}

u32 bust_pad_buttons(bust_pads const *const p)
{
	if (!p) {
		return 0;
	}
	u32 out = 0;
	for (int i = 0; i < p->count; i++) {
		SDL_Gamepad *const c = (SDL_Gamepad *)p->pads[i].handle;
		if (!c) {
			continue;
		}
		out |= logical_buttons(c);
	}
	return out;
}

u32 bust_pad_buttons_of(bust_pads const *const p, int const index)
{
	if (!p || index < 0 || index >= p->count) {
		return 0;
	}
	SDL_Gamepad *const c = (SDL_Gamepad *)p->pads[index].handle;
	return c ? logical_buttons(c) : 0;
}

int bust_pad_slot_of(bust_pads const *const p, s32 const instance)
{
	for (int i = 0; p && i < p->count; i++) {
		if (p->pads[i].handle && p->pads[i].instance == instance) {
			return i;
		}
	}
	return -1;
}

u32 bust_pad_button_bit(int const button)
{
	switch (button) {
	case SDL_GAMEPAD_BUTTON_DPAD_UP: return BUST_PAD_UP;
	case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return BUST_PAD_DOWN;
	case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return BUST_PAD_LEFT;
	case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return BUST_PAD_RIGHT;
	case SDL_GAMEPAD_BUTTON_START: return BUST_PAD_START;
	case SDL_GAMEPAD_BUTTON_SOUTH: return BUST_PHYS_FACE_BOTTOM;
	case SDL_GAMEPAD_BUTTON_EAST: return BUST_PHYS_FACE_RIGHT;
	case SDL_GAMEPAD_BUTTON_WEST: return BUST_PHYS_FACE_LEFT;
	case SDL_GAMEPAD_BUTTON_NORTH: return BUST_PHYS_FACE_TOP;
	case SDL_GAMEPAD_BUTTON_BACK: return BUST_PHYS_SELECT;
	case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return BUST_PHYS_L1;
	case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return BUST_PHYS_R1;
	default: return 0;
	}
}

void bust_pad_close(bust_pads *const p)
{
	if (!p) {
		return;
	}
	for (int i = 0; i < p->count; i++) {
		if (p->pads[i].handle) {
			SDL_CloseGamepad((SDL_Gamepad *)p->pads[i].handle);
		}
	}
	memset(p, 0, sizeof(*p));
}

bust_pad const *bust_pad_active(bust_pads const *const p)
{
	if (!p || p->count <= 0) {
		return NULL;
	}
	int k = bust_pad_player(p, 0);
	if (k >= 0) {
		return &p->pads[k];
	}
	return &p->pads[p->last >= 0 && p->last < p->count ? p->last : 0];
}

void bust_pad_used(bust_pads *const p, int const index)
{
	if (!p || index < 0 || index >= p->count) {
		return;
	}
	p->last = index;
	s32 const id = p->pads[index].instance;
	if (p->owner[0] == id || p->owner[1] == id) {
		return;
	}
	for (int k = 0; k < 2; k++) {   /* a pad no player has: the first player without a connected pad takes it */
		if (p->owner[k]) {
			continue;
		}
		p->owner[k] = id;
		memcpy(p->owner_key[k], p->pads[index].key, sizeof p->owner_key[k]);
		return;
	}
}

int bust_pad_player(bust_pads const *const p, int const player)
{
	if (!p || player < 0 || player > 1 || !p->owner[player]) {
		return -1;
	}
	return bust_pad_slot_of(p, p->owner[player]);
}
