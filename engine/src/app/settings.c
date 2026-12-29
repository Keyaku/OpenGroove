/* settings.c — the settings store. */
#include "settings.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../game/region.h"
#include "../gfx/upscale.h"
#include "../util/sink.h"
#include "paths.h"

/* The engine's own resolution. */
enum {
	BASE_WIDTH = 512,
	BASE_HEIGHT = 256,
};

char const *const bust_display_aspect_names[BUST_DISPLAY_ASPECT_COUNT] = { "4:3", "16:9", "16:10", "21:9", "32:9" };

int bust_display_aspect_of(int w, int const h)
{
	if (w <= 0 || h <= 0) {
		return -1;
	}
	static float const ratio[BUST_DISPLAY_ASPECT_COUNT] = { 4.0f / 3.0f, 16.0f / 9.0f, 16.0f / 10.0f, 21.0f / 9.0f, 32.0f / 9.0f };
	float r = (float)w / (float)h;
	int best = -1;
	float bd = 0.03f;
	for (int i = 0; i < BUST_DISPLAY_ASPECT_COUNT; i++) {
		float d = r / ratio[i] - 1.0f;
		if (d < 0) {
			d = -d;
		}
		if (d <= bd) {
			bd = d; best = i;
		}
	}
	return best;
}

/* The sizes offered without a platform list (the headless build, or no display): common modes of every shape. */
static bust_resolution const fallback_modes[] = {
	{ 3840, 2160 }, { 3440, 1440 }, { 2560, 1600 }, { 2560, 1440 }, { 2560, 1080 }, { 1920, 1200 }, { 1920, 1080 },
	{ 1680, 1050 }, { 1600, 1200 }, { 1600, 900 }, { 1440, 1080 }, { 1440, 900 }, { 1366, 768 }, { 1280, 1024 },
	{ 1280, 960 }, { 1280, 800 }, { 1280, 720 }, { 1024, 768 }, { 800, 600 }, { 640, 480 }, { 3840, 1080 },
};

/* The values a named preset stands for. */
typedef struct {
	int render_scale, present_mode, filter, ps1_colour, aspect, projection, depth, texturing, fog, lighting, renderer;
} preset_values;

struct bust_settings {
	bust_resolution resolution;   /* the framebuffer: derived (recompute_framebuffer) */
	int frame_limit;              /* the graphics device's largest image side (0: none known): the framebuffer stays inside it */
	int render_scale;             /* BUST_RENDER_SCALE_MATCH or 1..BUST_RENDER_SCALE_MAX */
	int match_times;              /* a phone's screen: the multiple of its resolution drawn at, 1..BUST_MATCH_TIMES_MAX, or BUST_MATCH_AUTO */
	int orientation;              /* BUST_ORIENT_*: a phone's (bust_settings_orientation) */
	f32 touch_block[2][4][3];     /* [upright][which]: the touch items' centre x, y and side (bust_settings_touch_block) */
	int window_type;              /* a bust_window_type */
	bust_resolution window;       /* the chosen window size (WINDOWED / FULLSCREEN) */
	bust_resolution output_res;   /* OUTPUT RESOLUTION, a mobile build's external display under EXTEND (0 x 0: the display's own) */
	bust_resolution window_by_type[BUST_WINDOW_TYPE_COUNT];   /* the last size each window type had (0 x 0: none yet): a type switch
	                                                           * brings its own back */
	int display_aspect;           /* a bust_display_aspect */
	bust_display_mode modes[BUST_DISPLAY_MODES_MAX];
	int mode_count;
	bust_resolution desktop;
	int output;                   /* a bust_output (the platform's) */
	bool has_touch;               /* the platform's */
	bool has_keyboard, has_pad;   /* the platform's: a keyboard, a controller connected now */
	int mobile;                   /* the platform's: 0 a desktop, BUST_OS_ANDROID or BUST_OS_IOS */
	bool weak_gpu;                /* bust_settings_set_weak_gpu */
	bool fixed_set;               /* bust_settings_set_fixed_set */
	int clock_now, clock_round_full;   /* bust_settings_set_clock */
	int mobile_renderer;          /* a mobile build's RENDERER, apart from the presets': 0 its default, else BUST_RENDERER_GL or _VULKAN */
	int external_count;           /* the platform's: the external display's modes (DISPLAY OUT), 0 without one */
	bool desktop_mode;            /* the platform's: a mobile device's desktop-like window (free-form, split, DeX, a PC-type device) */
	int active_renderer;
	int present_mode;
	bool present_chosen;          /* FIT MODE set by the player (saved only then) */
	char icon_brand[BUST_ICON_WORD];
	char icon_brand_before[BUST_ICON_WORD];   /* the icons a PS1 type replaced with the disc's own, back when it is left ("" none) */
	struct { char brand[BUST_ICON_WORD], layout[BUST_ICON_WORD]; } icon_layout[BUST_ICON_BRANDS_MAX];
	int icon_text;
	int difficulty;         /* 0..2 */
	int mono;               /* 0 stereo, 1 mono (mono_mode, 0x800615cc) */
	int bt_delay;           /* the Bluetooth output's SOUND DELAY, ms (BUST_BT_DELAY_MIN..MAX) */
	int alt_song;           /* 0 vocal, 1 instrumental (alt_song_flag, 0x800615d4) */
	bust_audio_levels audio;
	bust_display_options display;
	bust_input_map input;
	/* What the preset's values replaced, so CUSTOM can bring them back. */
	struct {
		preset_values v;
		int valid;
	} before_preset;
	int applying_preset;    /* set while a preset writes its values */
	/* PS1 (CUSTOM)'s values while another type is chosen (preset_values' order), valid when set */
	int ps1_custom[11];
	int ps1_custom_valid;
	int changes;
	u32 revision;           /* every change counted (bust_settings_revision) */
	struct bust_settings *held;   /* the SYSTEM rows as saved while the console's changes are only for the run (bust_settings_hold) */
	int (*handler)(void *user, int flags);
	void *handler_user;
};

/* ── The input map ────────────────────────────────────────────────────────── */

void bust_input_map_clear(bust_input_map *const map)
{
	if (!map) {
		return;
	}
	for (int a = 0; a < BUST_ACTION_COUNT; a++) {
		for (int i = 0; i < BUST_ACTION_KEYS; i++) {
			map->key[a][i] = BUST_INPUT_NONE;
		}
	}
}

void bust_input_map_default(bust_input_map *const map)
{
	if (!map) {
		return;
	}
	bust_input_map_clear(map);
	bust_input_map_set(map, BUST_ACTION_CONFIRM, BUST_KEY_ENTER, 'c');
	bust_input_map_set(map, BUST_ACTION_BACK, BUST_KEY_BACKSPACE, BUST_INPUT_NONE);
	bust_input_map_set(map, BUST_ACTION_MENU_UP, BUST_KEY_UP, BUST_INPUT_NONE);
	bust_input_map_set(map, BUST_ACTION_MENU_DOWN, BUST_KEY_DOWN, BUST_INPUT_NONE);
	bust_input_map_set(map, BUST_ACTION_MENU_LEFT, BUST_KEY_LEFT, BUST_INPUT_NONE);
	bust_input_map_set(map, BUST_ACTION_MENU_RIGHT, BUST_KEY_RIGHT, BUST_INPUT_NONE);
	bust_input_map_set(map, BUST_ACTION_L1, 'q', BUST_INPUT_NONE);
	bust_input_map_set(map, BUST_ACTION_R1, 'e', BUST_INPUT_NONE);
	bust_input_map_set(map, BUST_ACTION_SELECT, BUST_KEY_TAB, BUST_INPUT_NONE);
	bust_input_map_set(map, BUST_ACTION_PAUSE, 'p', BUST_INPUT_NONE);
	bust_input_map_set(map, BUST_ACTION_UP, BUST_KEY_UP, BUST_INPUT_NONE);
	bust_input_map_set(map, BUST_ACTION_DOWN, BUST_KEY_DOWN, BUST_INPUT_NONE);
	bust_input_map_set(map, BUST_ACTION_LEFT, BUST_KEY_LEFT, BUST_INPUT_NONE);
	bust_input_map_set(map, BUST_ACTION_RIGHT, BUST_KEY_RIGHT, BUST_INPUT_NONE);
	bust_input_map_set(map, BUST_ACTION_SQUARE, BUST_KEY_SPACE, BUST_KEY_MOUSE(3));
	bust_input_map_set(map, BUST_ACTION_CIRCLE, 'c', BUST_KEY_MOUSE_LEFT);
	bust_input_map_set(map, BUST_ACTION_TRIANGLE, 'z', BUST_KEY_MOUSE(4));
	bust_input_map_set(map, BUST_ACTION_CROSS, 'x', BUST_KEY_MOUSE_RIGHT);
	bust_input_map_set(map, BUST_ACTION_L2, '1', BUST_INPUT_NONE);
	bust_input_map_set(map, BUST_ACTION_ESCAPE, BUST_KEY_ESCAPE, BUST_INPUT_NONE);
}

static void remove_key(bust_input_map *map, int action, int key);

static bool unbound_action(bust_input_map const *const map, int const action)
{
	return bust_input_map_key(map, action, 0) == BUST_INPUT_NONE && bust_input_map_key(map, action, 1) == BUST_INPUT_NONE;
}

void bust_input_map_add_escape(bust_input_map *const map)
{
	if (!map) {
		return;
	}
	for (int a = 0; a < BUST_ACTION_COUNT; a++) {
		if (a != BUST_ACTION_ESCAPE) {
			remove_key(map, a, BUST_KEY_ESCAPE);
		}
	}
	bust_input_map_set(map, BUST_ACTION_ESCAPE, BUST_KEY_ESCAPE, BUST_INPUT_NONE);
	if (unbound_action(map, BUST_ACTION_BACK) && !bust_input_map_bound(map, BUST_KEY_BACKSPACE)) {
		bust_input_map_set(map, BUST_ACTION_BACK, BUST_KEY_BACKSPACE, BUST_INPUT_NONE);
	}
	if (unbound_action(map, BUST_ACTION_PAUSE) && !bust_input_map_bound(map, 'p')) {
		bust_input_map_set(map, BUST_ACTION_PAUSE, 'p', BUST_INPUT_NONE);
	}
	/* the menus' arrows, from a map saved before them: the battle directions' keys */
	if (unbound_action(map, BUST_ACTION_MENU_UP) && unbound_action(map, BUST_ACTION_MENU_DOWN) && unbound_action(map, BUST_ACTION_MENU_LEFT)
		&& unbound_action(map, BUST_ACTION_MENU_RIGHT)) {
		for (int d = 0; d < 4; d++) {
			for (int i = 0; i < BUST_ACTION_KEYS; i++) {
				map->key[BUST_ACTION_MENU_UP + d][i] = map->key[BUST_ACTION_UP + d][i];
			}
		}
	}
}

bool bust_action_menu(int const action)
{
	switch (action) {
	case BUST_ACTION_CONFIRM: case BUST_ACTION_BACK: case BUST_ACTION_MENU_UP: case BUST_ACTION_MENU_DOWN: case BUST_ACTION_MENU_LEFT:
	case BUST_ACTION_MENU_RIGHT: case BUST_ACTION_L1: case BUST_ACTION_R1: case BUST_ACTION_SELECT:
		return true;
	default:
		return false;
	}
}

bool bust_action_takes(int const action, int const key)
{
	if (action < 0 || action >= BUST_ACTION_COUNT || action == BUST_ACTION_ESCAPE || key < 0 || key >= BUST_KEY_COUNT || key == BUST_KEY_ESCAPE
		|| key == BUST_KEY_DELETE) {
		return false;
	}
	return !(bust_action_menu(action) && (key == BUST_KEY_MOUSE_LEFT || key == BUST_KEY_MOUSE_RIGHT));
}

char const *bust_action_name(int const action)
{
	static char const *const NAME[BUST_ACTION_COUNT] = {
		"CONFIRM", "BACK", "PAUSE", "UP", "DOWN", "LEFT", "RIGHT", "DODGE", "MOVE 1", "ATTACK", "MOVE 2", "MODE <", "MODE >", "LEVEL SKIP",
		"HELP / COSTUME", "ESCAPE", "UP", "DOWN", "LEFT", "RIGHT",
	};
	return action >= 0 && action < BUST_ACTION_COUNT ? NAME[action] : "?";
}

int bust_input_map_key(bust_input_map const *const map, int const action, int i)
{
	if (!map || action < 0 || action >= BUST_ACTION_COUNT || i < 0 || i >= BUST_ACTION_KEYS) {
		return BUST_INPUT_NONE;
	}
	return map->key[action][i];
}

bool bust_input_map_has(bust_input_map const *const map, int const action, int const key)
{
	if (key < 0) {
		return false;
	}
	for (int i = 0; i < BUST_ACTION_KEYS; i++) {
		if (bust_input_map_key(map, action, i) == key) {
			return true;
		}
	}
	return false;
}

bool bust_input_map_bound(bust_input_map const *const map, int const key)
{
	for (int a = 0; a < BUST_ACTION_COUNT; a++) {
		if (bust_input_map_has(map, a, key)) {
			return true;
		}
	}
	return false;
}

static void remove_key(bust_input_map *const map, int const action, int const key)
{
	int n = 0;
	for (int i = 0; i < BUST_ACTION_KEYS; i++) {
		if (map->key[action][i] != key) {
			map->key[action][n++] = map->key[action][i];
		}
	}
	while (n < BUST_ACTION_KEYS) {
		map->key[action][n++] = BUST_INPUT_NONE;
	}
}

/* `key` leaves every other action of `action`'s section. */
static void leave_section(bust_input_map *const map, int const key, int const action)
{
	for (int a = 0; a < BUST_ACTION_COUNT; a++) {
		if (a != action && a != BUST_ACTION_ESCAPE && bust_action_menu(a) == bust_action_menu(action)) {
			remove_key(map, a, key);
		}
	}
}

int bust_input_map_holder(bust_input_map const *const map, int const action, int const key)
{
	for (int a = 0; map && a < BUST_ACTION_COUNT; a++) {
		if (a != action && a != BUST_ACTION_ESCAPE && bust_action_menu(a) == bust_action_menu(action) && bust_input_map_has(map, a, key)) {
			return a;
		}
	}
	return -1;
}

bool bust_input_map_assign(bust_input_map *const map, int const key, int const action)
{
	if (!map || !bust_action_takes(action, key)) {
		return false;
	}
	bool const only = bust_input_map_has(map, action, key);
	leave_section(map, key, action);
	if (only) {
		bust_input_map_set(map, action, key, BUST_INPUT_NONE);
		return true;
	}
	for (int i = BUST_ACTION_KEYS - 1; i > 0; i--) {
		map->key[action][i] = map->key[action][i - 1];
	}
	map->key[action][0] = (s16)key;
	return true;
}

bool bust_input_map_put(bust_input_map *const map, int const action, int const place, int const key)
{
	if (!map || place < 0 || place >= BUST_ACTION_KEYS || action < 0 || action >= BUST_ACTION_COUNT || action == BUST_ACTION_ESCAPE) {
		return false;
	}
	if (key == BUST_INPUT_NONE) {
		map->key[action][place] = BUST_INPUT_NONE;
		return true;
	}
	if (!bust_action_takes(action, key)) {
		return false;
	}
	leave_section(map, key, action);
	for (int i = 0; i < BUST_ACTION_KEYS; i++) {
		if (map->key[action][i] == key) {
			map->key[action][i] = BUST_INPUT_NONE;
		}
	}
	map->key[action][place] = (s16)key;
	return true;
}

void bust_input_map_set(bust_input_map *const map, int const action, int key0, int key1)
{
	if (!map || action < 0 || action >= BUST_ACTION_COUNT) {
		return;
	}
	if (key0 < 0 || key0 >= BUST_KEY_COUNT) {
		key0 = BUST_INPUT_NONE;
	}
	if (key1 < 0 || key1 >= BUST_KEY_COUNT || key1 == key0) {
		key1 = BUST_INPUT_NONE;   /* an empty first place stays empty: the places are the player's */
	}
	map->key[action][0] = (s16)key0;
	map->key[action][1] = (s16)key1;
}

/* The action a pad button bound before keys were actions meant; -1 for none. */
static int legacy_action(int const button)
{
	switch (button) {
	case BUST_PAD_SQUARE: return BUST_ACTION_SQUARE;
	case BUST_PAD_CIRCLE: return BUST_ACTION_CIRCLE;
	case BUST_PAD_TRIANGLE: return BUST_ACTION_TRIANGLE;
	case BUST_PAD_CROSS: return BUST_ACTION_CROSS;
	case BUST_PAD_START: return BUST_ACTION_CONFIRM;
	case BUST_PAD_SELECT: return BUST_ACTION_SELECT;
	case BUST_PAD_L2: return BUST_ACTION_L2;
	case BUST_PAD_UP: return BUST_ACTION_UP;
	case BUST_PAD_DOWN: return BUST_ACTION_DOWN;
	case BUST_PAD_LEFT: return BUST_ACTION_LEFT;
	case BUST_PAD_RIGHT: return BUST_ACTION_RIGHT;
	default: return -1;
	}
}

/* The key -> button defaults of the maps saved before keys were actions. */
static int legacy_default(int const key)
{
	switch (key) {
	case BUST_KEY_SPACE: return BUST_PAD_SQUARE;
	case 'z': return BUST_PAD_CIRCLE;
	case 'x': return BUST_PAD_TRIANGLE;
	case 'c': return BUST_PAD_CROSS;
	case BUST_KEY_ENTER: return BUST_PAD_START;
	case BUST_KEY_BACKSPACE: return BUST_PAD_SELECT;
	case '1': return BUST_PAD_L2;
	case BUST_KEY_UP: return BUST_PAD_UP;
	case BUST_KEY_DOWN: return BUST_PAD_DOWN;
	case BUST_KEY_LEFT: return BUST_PAD_LEFT;
	case BUST_KEY_RIGHT: return BUST_PAD_RIGHT;
	default: return BUST_INPUT_NONE;
	}
}

void bust_input_map_from_legacy(bust_input_map *const map, s32 const legacy[BUST_KEY_COUNT])
{
	if (!map) {
		return;
	}
	bust_input_map_default(map);
	if (!legacy) {
		return;
	}
	for (int k = 0; k < BUST_KEY_COUNT; k++) {
		int a = legacy_action(legacy[k]);
		if (a < 0 || legacy[k] == legacy_default(k) || bust_input_map_has(map, a, k)) {
			continue;
		}
		bust_input_map_assign(map, k, a);
	}
}

char const *bust_key_name(int const key)
{
	static char buf[8];
	switch (key) {
	case BUST_KEY_BACKSPACE: return "BACKSPACE";
	case BUST_KEY_TAB: return "TAB";
	case BUST_KEY_ENTER: return "ENTER";
	case BUST_KEY_ESCAPE: return "ESCAPE";
	case BUST_KEY_SPACE: return "SPACE";
	case BUST_KEY_UP: return "UP";
	case BUST_KEY_DOWN: return "DOWN";
	case BUST_KEY_LEFT: return "LEFT";
	case BUST_KEY_RIGHT: return "RIGHT";
	default: break;
	}
	if (key >= BUST_KEY_MOUSE(0) && key < BUST_KEY_MOUSE(BUST_MOUSE_KEYS)) {
		static char const *const MOUSE[3] = { "MOUSE L", "MOUSE R", "MOUSE M" };
		if (key < BUST_KEY_MOUSE(3)) {
			return MOUSE[key - BUST_KEY_MOUSE(0)];
		}
		snprintf(buf, sizeof buf, "MOUSE%d", key - BUST_KEY_MOUSE(0) + 1);
		return buf;
	}
	if (key > 32 && key < 127) {
		buf[0] = (char)(key >= 'a' && key <= 'z' ? key - 32 : key);
		buf[1] = 0;
		return buf;
	}
	if (key >= BUST_KEY_HID(58) && key <= BUST_KEY_HID(69)) {   /* F1..F12 */
		snprintf(buf, sizeof buf, "F%d", key - BUST_KEY_HID(58) + 1);
		return buf;
	}
	static char const *const MOD[8] = { "LCTRL", "LSHIFT", "LALT", "LGUI", "RCTRL", "RSHIFT", "RALT", "RGUI" };
	if (key >= 248 && key <= 255) {
		return MOD[key - 248];
	}
	if (key >= BUST_KEY_HID(89) && key <= BUST_KEY_HID(98)) {   /* the keypad's 1..9, 0 */
		snprintf(buf, sizeof buf, "KP%d", (key - BUST_KEY_HID(89) + 1) % 10);
		return buf;
	}
	return "?";
}

static bool key_set(u8 const *const keys, int const key)
{
	return key >= 0 && key < BUST_KEY_COUNT && ((keys[key / 8] >> (key % 8)) & 1);
}

bool bust_input_map_action(bust_input_map const *const map, u8 const *const keys, int const action)
{
	if (!map || !keys) {
		return false;
	}
	for (int i = 0; i < BUST_ACTION_KEYS; i++) {
		if (key_set(keys, bust_input_map_key(map, action, i))) {
			return true;
		}
	}
	return false;
}

u32 bust_input_map_pad(bust_input_map const *const map, u8 const *const keys, bool const menu)
{
	static u32 const BIT[BUST_ACTION_COUNT] = {
		[BUST_ACTION_CONFIRM] = BUST_PAD_CROSS, [BUST_ACTION_BACK] = BUST_PAD_BACK, [BUST_ACTION_PAUSE] = BUST_PAD_START,
		[BUST_ACTION_UP] = BUST_PAD_UP, [BUST_ACTION_DOWN] = BUST_PAD_DOWN, [BUST_ACTION_LEFT] = BUST_PAD_LEFT, [BUST_ACTION_RIGHT] = BUST_PAD_RIGHT,
		[BUST_ACTION_SQUARE] = BUST_PAD_SQUARE, [BUST_ACTION_CIRCLE] = BUST_PAD_CIRCLE, [BUST_ACTION_TRIANGLE] = BUST_PAD_TRIANGLE,
		[BUST_ACTION_CROSS] = BUST_PAD_CROSS, [BUST_ACTION_L1] = BUST_PAD_L1, [BUST_ACTION_R1] = BUST_PAD_R1,
		[BUST_ACTION_L2] = BUST_PAD_L2 | BUST_PAD_SELECT, [BUST_ACTION_SELECT] = BUST_PAD_SELECT,
		[BUST_ACTION_MENU_UP] = BUST_PAD_UP, [BUST_ACTION_MENU_DOWN] = BUST_PAD_DOWN, [BUST_ACTION_MENU_LEFT] = BUST_PAD_LEFT,
		[BUST_ACTION_MENU_RIGHT] = BUST_PAD_RIGHT,
	};
	if (!map || !keys) {
		return 0;
	}
	u32 out = 0;
	for (int a = 0; a < BUST_ACTION_COUNT; a++) {
		for (int i = 0; i < BUST_ACTION_KEYS; i++) {
			int const k = map->key[a][i];
			if (!key_set(keys, k)) {
				continue;
			}
			if (bust_action_menu(a) == menu) {
				out |= BIT[a];   /* the section in play */
			} else if (menu && k < BUST_KEY_MOUSE(0) && (a == BUST_ACTION_PAUSE || a == BUST_ACTION_SQUARE || a == BUST_ACTION_TRIANGLE)) {
				/* a key of no menu action: Start, Square and Triangle keep their menu uses */
				bool held = false;
				for (int m = 0; m < BUST_ACTION_COUNT && !held; m++) {
					held = bust_action_menu(m) && bust_input_map_has(map, m, k);
				}
				out |= held ? 0u : BIT[a];
			}
		}
	}
	return out;
}

/* ── The store ────────────────────────────────────────────────────────────── */

static void recompute_framebuffer(bust_settings *s);
static int changed(bust_settings *s, int flags);

bust_settings *bust_settings_create(void)
{
	bust_settings *const s = bust_calloc(1, sizeof(*s));
	if (!s) {
		return NULL;
	}
	s->resolution.width = BASE_WIDTH;
	s->resolution.height = BASE_HEIGHT;
	s->render_scale = 2;
	s->match_times = BUST_MATCH_AUTO;
	s->window_type = BUST_WINDOW_TYPE_WINDOWED;
	s->window.width = 1280;
	s->window.height = 720;
	s->display_aspect = BUST_DISPLAY_ASPECT_16_9;
	s->desktop.width = 1920;
	s->desktop.height = 1080;
	s->active_renderer = -1;
	s->present_mode = BUST_PRESENT_FIT;
	snprintf(s->icon_brand, sizeof s->icon_brand, "auto");
	s->difficulty = BUST_DIFFICULTY_DEFAULT;
	s->audio.music = 80;
	s->audio.sfx = 90;
	s->display.show_fps = 0;
	s->display.menu_confirm = -1;   /* until chosen, the disc's edition's (Circle on the Japanese disc, Cross on the others) */
	s->display.menu_lettering = BUST_MENU_LETTERING_CUSTOM;
	s->display.bg_active = 0;
	s->display.bg_mute = 1;
	s->display.language = 0;
	s->display.show_logos = 1;
	s->display.show_intro = 1;
	s->display.announce = 1;
	s->display.show_score = 0;
	s->display.show_hud = 1;
	s->display.dither = 0;   /* the console's dither comes with the PS1 types (bust_settings_set_preset) */
	s->display.font_smooth = BUST_FONT_SMOOTH_OFF;
	s->display.show_prompt = 1;
	s->display.intro_poses = -1;
	s->display.debug_tools = -1;
	s->display.error_line = -1;
	s->display.versus_unlock = -1;
	s->display.vsync = 1;
	s->display.filter = BUST_FILTER_NEAREST;
#ifdef BUST_VULKAN
	/* Vulkan by default where the build has it; a run where it does not start draws with OpenGL and the setting becomes
	 * OPENGL (main.c open_window), so the next start does not try it again */
	s->display.renderer = BUST_RENDERER_VULKAN;
#else
	s->display.renderer = BUST_RENDERER_GL;   /* OpenGL, the software rasteriser where it does not start */
#endif
	s->display.render_rate = BUST_RENDER_RATE_DEFAULT;   /* 60 whatever the disc (the settings exist before the disc is read) */
	s->display.lock_rate = 0;
	s->display.show_prompt = 1;
	s->display.aspect = BUST_ASPECT_FILL;
	s->display.preset = BUST_PRESET_CUSTOM;
	bust_input_map_default(&s->input);
	recompute_framebuffer(s);
	s->changes = 0;
	return s;
}

void bust_settings_destroy(bust_settings *const s)
{
	if (s) {
		bust_free(s->held);
	}
	bust_free(s);
}

bust_settings *bust_settings_clone(bust_settings const *const s)
{
	if (!s) {
		return NULL;
	}
	bust_settings *c = bust_alloc(sizeof *c);
	if (!c) {
		return NULL;
	}
	*c = *s;
	c->handler = NULL;
	c->handler_user = NULL;
	c->held = NULL;
	c->changes = 0;
	return c;
}

/* The display options the picture's settings hold (bust_settings_copy_graphics). */
#define GRAPHICS_FIELDS(X) X(filter) X(renderer) X(render_rate) X(lock_rate) X(vsync) X(ps1_colour) X(aspect) X(projection) \
	X(depth) X(lighting) X(fog) X(texturing) X(preset)

bool bust_settings_graphics_equal(bust_settings const *a, bust_settings const *b)
{
	if (!a || !b) {
		return a == b;
	}
#define EQ(f) if (a->display.f != b->display.f) { return false; }
	GRAPHICS_FIELDS(EQ)
#undef EQ
	if (a->mobile_renderer != b->mobile_renderer) {
		return false;
	}
	return a->render_scale == b->render_scale && a->match_times == b->match_times && a->window_type == b->window_type && a->window.width == b->window.width
		&& a->window.height == b->window.height && a->display_aspect == b->display_aspect && a->present_mode == b->present_mode;
}

void bust_settings_copy_graphics(bust_settings *const dst, bust_settings const *const src)
{
	if (!dst || !src || dst == src) {
		return;
	}
	bool const restart = dst->display.renderer != src->display.renderer || dst->mobile_renderer != src->mobile_renderer;
	dst->mobile_renderer = src->mobile_renderer;
#define CP(f) dst->display.f = src->display.f;
	GRAPHICS_FIELDS(CP)
#undef CP
	dst->render_scale = src->render_scale;
	dst->match_times = src->match_times;
	dst->window_type = src->window_type;
	dst->window = src->window;
	memcpy(dst->window_by_type, src->window_by_type, sizeof dst->window_by_type);
	dst->display_aspect = src->display_aspect;
	dst->present_mode = src->present_mode;
	memcpy(&dst->before_preset, &src->before_preset, sizeof dst->before_preset);
	memcpy(dst->ps1_custom, src->ps1_custom, sizeof dst->ps1_custom);
	dst->ps1_custom_valid = src->ps1_custom_valid;
	changed(dst, BUST_SETTING_RESIZE | BUST_SETTING_REPROJECT | (restart ? BUST_SETTING_RESTART : 0));
	recompute_framebuffer(dst);
}

/* The SYSTEM page's other rows (INTERFACE, BACKGROUND, STARTUP, LANGUAGE, the dither): with the picture's, what APPLY
 * carries (nothing on the page applies before it). */
#define SYSTEM_FIELDS(X) X(dither) X(show_fps) X(touch_buttons) X(bg_active) X(bg_mute) X(display_out) X(menu_lettering) X(menu_confirm) \
	X(language) X(show_logos) X(show_intro) X(announce) X(show_score) X(show_hud) X(tex_upscale) X(font_smooth)

bool bust_settings_system_equal(bust_settings const *a, bust_settings const *b)
{
	if (!a || !b) {
		return a == b;
	}
	if (!bust_settings_graphics_equal(a, b) || strcmp(a->icon_brand, b->icon_brand) || a->icon_text != b->icon_text
		|| memcmp(a->icon_layout, b->icon_layout, sizeof a->icon_layout)) {
		return false;
	}
#define EQ(f) if (a->display.f != b->display.f) { return false; }
	SYSTEM_FIELDS(EQ)
#undef EQ
	return a->orientation == b->orientation;
}

void bust_settings_copy_system(bust_settings *const dst, bust_settings const *const src)
{
	if (!dst || !src || dst == src) {
		return;
	}
#define CP(f) dst->display.f = src->display.f;
	SYSTEM_FIELDS(CP)
#undef CP
	memcpy(dst->icon_brand, src->icon_brand, sizeof dst->icon_brand);
	memcpy(dst->icon_brand_before, src->icon_brand_before, sizeof dst->icon_brand_before);
	memcpy(dst->icon_layout, src->icon_layout, sizeof dst->icon_layout);
	dst->icon_text = src->icon_text;
	dst->present_chosen = src->present_chosen;
	bust_settings_set_orientation(dst, src->orientation);   /* its changed() turns the window */
	bust_settings_copy_graphics(dst, src);   /* its changed() tells the handler: the frame, the projection, the renderer */
}

/* Records a change and hands it to the handler. Returns false when the
 * handler refused it, in which case the caller rolls the value back. */
static int changed(bust_settings *s, int const flags)
{
	s->changes |= flags;
	s->revision++;
	if (s->handler) {
		if (!s->handler(s->handler_user, flags)) {
			s->changes &= ~flags;
			return 0;
		}
	}
	return 1;
}

/* A display setting changed by hand: the preset describes the picture no more. */
static void leave_preset(bust_settings *s)
{
	if (s->display.preset == BUST_PRESET_PS1_CUSTOM) {
		return;   /* its rows are the player's to change */
	}
	if (!s->applying_preset) {
		s->display.preset = BUST_PRESET_CUSTOM;
	}
}

int bust_settings_resolution(bust_settings const *s, int *w, int *const h)
{
	if (!s) {
		return 0;
	}
	if (w) {
		*w = s->resolution.width;
	}
	if (h) {
		*h = s->resolution.height;
	}
	return 1;
}

void bust_settings_window_size(bust_settings const *s, int *w, int *h)
{
	if (!s) {
		return;
	}
	bust_resolution r = bust_settings_window_type(s) == BUST_WINDOW_TYPE_BORDERLESS || s->fixed_set ? s->desktop : s->window;
	if (s->mobile && s->output == BUST_OUTPUT_PRESENTATION) {   /* OUTPUT RESOLUTION when the display offers it, else its own size */
		r = s->desktop;
		for (int i = 0; i < s->mode_count; i++) {
			if (s->modes[i].width == s->output_res.width && s->modes[i].height == s->output_res.height) {
				r = s->output_res;
			}
		}
	}
	if (w) {
		*w = r.width;
	}
	if (h) {
		*h = r.height;
	}
}

/* The framebuffer for the render scale, the render aspect and the window. A 4:3 picture is the console's shape
 * (512k x 256k, its pixels anamorphic: app/view.h); MATCH WINDOW takes the smallest k whose height reaches the window's.
 * A filled picture has square pixels: 256k tall at the window's shape (MATCH WINDOW: the window's own size), one pixel
 * wider when that would be the console's 2:1 shape, which the view reads as anamorphic. */
int bust_settings_drawn_render_scale(bust_settings const *s)
{
	if (!s) {
		return 1;
	}
	/* a phone draws at its screen's resolution, but PS1 (ORIGINAL) at its own (the preset's scale; PERFORMANCE is MATCH by
	 * its preset); the row is not listed there. On an external display (EXTEND) the row is back. */
	if (bust_settings_phone(s) && s->output != BUST_OUTPUT_PRESENTATION && !bust_settings_ps1_look(s)) {
		return BUST_RENDER_SCALE_MATCH;
	}
	int k = s->render_scale;
	if (BUST_RENDERER_ON_GPU(s->display.renderer)) {
		return k;
	}
	if (k == BUST_RENDER_SCALE_MATCH) {
		int ww = 0, wh = 0;
		bust_settings_window_size(s, &ww, &wh);
		return wh > BASE_HEIGHT * BUST_RENDER_SCALE_SOFTWARE_MAX ? BUST_RENDER_SCALE_SOFTWARE_MAX : k;
	}
	return k > BUST_RENDER_SCALE_SOFTWARE_MAX ? BUST_RENDER_SCALE_SOFTWARE_MAX : k;
}

static void recompute_framebuffer(bust_settings *s)
{
	int ww = 0, wh = 0;
	bust_settings_window_size(s, &ww, &wh);
	if (ww < 1) {
		ww = BASE_WIDTH;
	}
	if (wh < 1) {
		wh = BASE_HEIGHT;
	}
	/* a phone held upright: the picture across the screen's width in the console's 4:3, the controller below it
	 * (the platform puts the picture at the top; main.c gives the touch buttons the rest) */
	if (bust_settings_phone(s) && s->output != BUST_OUTPUT_PRESENTATION && wh > ww) {
		wh = ww * 3 / 4;
	}
	int fw, fh;
	int const scale = bust_settings_drawn_render_scale(s);
	if (s->display.aspect == BUST_ASPECT_4_3) {
		int k = scale;
		/* MATCH: the smallest k whose height reaches the window's, for a sharp scale down; on a phone the largest that
		 * fits its screen (no more pixels drawn than shown) */
		if (k == BUST_RENDER_SCALE_MATCH) {
			k = !bust_settings_phone(s) ? (wh + BASE_HEIGHT - 1) / BASE_HEIGHT
				: bust_settings_drawn_match_times(s) == BUST_MATCH_AUTO ? bust_settings_match_lines(wh, BUST_MATCH_AUTO) / BASE_HEIGHT
				: wh / BASE_HEIGHT * bust_settings_drawn_match_times(s);
		}
		if (k < 1) {
			k = 1;
		}
		fw = BASE_WIDTH * k;
		fh = BASE_HEIGHT * k;
	} else if (scale == BUST_RENDER_SCALE_MATCH) {
		fh = bust_settings_match_lines(wh, bust_settings_drawn_match_times(s));
		fw = (int)(((long)ww * fh + wh / 2) / wh);
	} else {
		fh = BASE_HEIGHT * scale;
		fw = (int)(((long)fh * ww + wh / 2) / wh);
	}
	{   /* inside the largest frame (the device's largest image where known), the shape kept */
		int const lim = bust_settings_frame_limit(s), big = fw > fh ? fw : fh;
		if (big > lim) {
			fw = (int)((long long)fw * lim / big);
			fh = (int)((long long)fh * lim / big);
			if (fw < 1) {
				fw = 1;
			}
			if (fh < 1) {
				fh = 1;
			}
		}
	}
	if (s->display.aspect != BUST_ASPECT_4_3 && (long)fw * BASE_HEIGHT == (long)fh * BASE_WIDTH && fw < bust_settings_frame_limit(s)) {
		fw++;
	}
	if (fw == s->resolution.width && fh == s->resolution.height) {
		return;
	}
	s->resolution.width = fw;
	s->resolution.height = fh;
	changed(s, BUST_SETTING_RESIZE | BUST_SETTING_REPROJECT);
}

int bust_settings_frame_limit(bust_settings const *const s)
{
	return s && s->frame_limit > 0 && s->frame_limit < BUST_FRAME_SIDE_MAX ? s->frame_limit : BUST_FRAME_SIDE_MAX;
}

void bust_settings_set_frame_limit(bust_settings *const s, int const side)
{
	if (!s || side < 0 || side == s->frame_limit) {
		return;
	}
	s->frame_limit = side;
	recompute_framebuffer(s);
}

int bust_settings_render_scale(bust_settings const *const s) { return s ? s->render_scale : 1; }

int bust_settings_match_times(bust_settings const *const s) { return s ? s->match_times : 1; }

int bust_settings_match_lines(int const screen, int const times)
{
	if (screen < 1) {
		return 1;
	}
	if (times != BUST_MATCH_AUTO) {
		return screen * (times < 1 ? 1 : times);
	}
	int const up = 2 * screen < BUST_MATCH_AUTO_LINES ? 2 * screen : BUST_MATCH_AUTO_LINES;
	return up > screen ? up : screen;
}

int bust_settings_drawn_match_times(bust_settings const *const s)
{
	if (!s || !bust_settings_phone(s) || s->output == BUST_OUTPUT_PRESENTATION || bust_settings_ps1_look(s)) {
		return 1;
	}
	return BUST_RENDERER_ON_GPU(bust_settings_renderer(s)) ? s->match_times : 1;   /* a mobile build's own choice of renderer */
}

void bust_settings_set_match_times(bust_settings *const s, int const times)
{
	if (!s || times < BUST_MATCH_AUTO || times > BUST_MATCH_TIMES_MAX || times == s->match_times) {
		return;
	}
	s->match_times = times;
	recompute_framebuffer(s);
}

void bust_settings_set_render_scale(bust_settings *const s, int const scale)
{
	if (!s || scale < 0 || scale > BUST_RENDER_SCALE_MAX) {
		return;
	}
	if (scale == s->render_scale) {
		return;
	}
	s->render_scale = scale;
	leave_preset(s);
	recompute_framebuffer(s);
}

int bust_settings_window_type(bust_settings const *const s)
{
	if (!s) {
		return 0;
	}
	if (s->output == BUST_OUTPUT_DEVICE) {
		return BUST_WINDOW_TYPE_BORDERLESS;
	}
	if (s->output == BUST_OUTPUT_PRESENTATION) {
		return BUST_WINDOW_TYPE_FULLSCREEN;
	}
	return s->window_type;
}

int bust_settings_output(bust_settings const *const s) { return s ? s->output : BUST_OUTPUT_DESKTOP; }

/* A window size the type offers: the current one when it is offered, else the largest offered. */
static void fit_window_to_choices(bust_settings *const s)
{
	bust_resolution c[BUST_DISPLAY_MODES_MAX];
	int n = bust_settings_window_choices(s, c, BUST_DISPLAY_MODES_MAX);
	if (n <= 0) {
		return;
	}
	for (int i = 0; i < n; i++) {
		if (c[i].width == s->window.width && c[i].height == s->window.height) {
			return;
		}
	}
	s->window = c[0];
}

void bust_settings_set_window_type(bust_settings *const s, int const type)
{
	if (!s || type < 0 || type >= BUST_WINDOW_TYPE_COUNT) {
		return;
	}
	if (type == s->window_type) {
		return;
	}
	s->window_by_type[s->window_type] = s->window;
	s->window_type = type;
	if (s->window_by_type[type].width > 0 && s->window_by_type[type].height > 0) {
		s->window = s->window_by_type[type];
	}
	fit_window_to_choices(s);
	s->window_by_type[type] = s->window;
	changed(s, BUST_SETTING_RESIZE);
	recompute_framebuffer(s);
}

void bust_settings_set_output(bust_settings *const s, int const output)
{
	if (!s || output < 0 || output >= BUST_OUTPUT_COUNT || output == s->output) {
		return;
	}
	s->output = output;
	fit_window_to_choices(s);
	changed(s, BUST_SETTING_RESIZE);
	recompute_framebuffer(s);
}

void bust_settings_set_window_size(bust_settings *const s, int w, int h)
{
	if (!s || w <= 0 || h <= 0) {
		return;
	}
	if (w == s->window.width && h == s->window.height) {
		return;
	}
	s->window.width = w;
	s->window.height = h;
	if (s->window_type >= 0 && s->window_type < BUST_WINDOW_TYPE_COUNT) {
		s->window_by_type[s->window_type] = s->window;
	}
	changed(s, BUST_SETTING_RESIZE);
	recompute_framebuffer(s);
}

int bust_settings_display_aspect(bust_settings const *const s) { return s ? s->display_aspect : 0; }

void bust_settings_set_display_aspect(bust_settings *const s, int const aspect)
{
	if (!s || aspect < 0 || aspect >= BUST_DISPLAY_ASPECT_COUNT) {
		return;
	}
	if (aspect == s->display_aspect) {
		return;
	}
	s->display_aspect = aspect;
	bust_resolution c[BUST_DISPLAY_MODES_MAX];
	int n = bust_settings_window_choices(s, c, BUST_DISPLAY_MODES_MAX);
	if (n > 0) {
		bust_settings_set_window_size(s, c[0].width, c[0].height);
	}
	changed(s, BUST_SETTING_NONE);
}

void bust_settings_set_display_modes(bust_settings *const s, bust_display_mode const *const modes, int n, int const desktop_w, int const desktop_h)
{
	if (!s) {
		return;
	}
	s->mode_count = 0;
	for (int i = 0; i < n && s->mode_count < BUST_DISPLAY_MODES_MAX; i++) {
		bool dup = false;
		for (int j = 0; j < s->mode_count && !dup; j++) {
			dup = s->modes[j].width == modes[i].width && s->modes[j].height == modes[i].height && s->modes[j].hz == modes[i].hz;
		}
		if (!dup && modes[i].width > 0 && modes[i].height > 0) {
			s->modes[s->mode_count++] = modes[i];
		}
	}
	if (desktop_w > 0 && desktop_h > 0) {
		s->desktop.width = desktop_w; s->desktop.height = desktop_h;
	}
	if (s->output != BUST_OUTPUT_DESKTOP) {
		fit_window_to_choices(s);
	}
	recompute_framebuffer(s);
}

int bust_settings_window_choices(bust_settings const *const s, bust_resolution *const out, int const max)
{
	if (!s || !out) {
		return 0;
	}
	int const type = bust_settings_window_type(s);
	if (type == BUST_WINDOW_TYPE_BORDERLESS) {
		if (max < 1) {
			return 0;
		}
		out[0] = s->desktop;
		return 1;
	}
	int const count = s->mode_count ? s->mode_count : (int)(sizeof fallback_modes / sizeof fallback_modes[0]);
	int n = 0;
	for (int i = 0; i < count; i++) {
		if (n >= max) {
			break;
		}
		bust_resolution const *const m = s->mode_count ? &(bust_resolution){ s->modes[i].width, s->modes[i].height } : &fallback_modes[i];
		if (s->output != BUST_OUTPUT_PRESENTATION && bust_display_aspect_of(m->width, m->height) != s->display_aspect) {
			continue;
		}
		if (type == BUST_WINDOW_TYPE_WINDOWED && (m->width >= s->desktop.width || m->height >= s->desktop.height)) {
			continue;
		}
		bool dup = false;
		for (int j = 0; j < n; j++) {
			if (dup) {
				break;
			}
			dup = out[j].width == m->width && out[j].height == m->height;
		}
		if (dup) {
			continue;
		}
		out[n++] = *m;
	}
	for (int i = 1; i < n; i++) {   /* largest first */
		for (int j = i; j > 0 && (long)out[j].width * out[j].height > (long)out[j - 1].width * out[j - 1].height; j--) {
			bust_resolution const t = out[j]; out[j] = out[j - 1]; out[j - 1] = t;
		}
	}
	return n;
}

int bust_settings_active_renderer(bust_settings const *const s) { return s ? s->active_renderer : -1; }
void bust_settings_set_active_renderer(bust_settings *const s, int kind)
{
	if (s) {
		s->active_renderer = kind;
	}
}

/* A mobile build keeps the picture's shape (the row is not listed there). */
int bust_settings_present_mode(bust_settings const *const s)
{
	if (!s || s->mobile) {
		return BUST_PRESENT_FIT;
	}
	return s->present_mode == BUST_PRESENT_STRETCH ? BUST_PRESENT_STRETCH : BUST_PRESENT_FIT;
}

void bust_settings_set_present_mode(bust_settings *const s, int const mode)
{
	if (!s || (mode != BUST_PRESENT_FIT && mode != BUST_PRESENT_STRETCH)) {
		return;
	}
	if (mode == s->present_mode) {
		return;
	}
	s->present_chosen = true;
	s->present_mode = mode;   /* the type stays: FIT MODE is free under any (options.c bust_option_locked) */
	changed(s, BUST_SETTING_RESIZE);
}

char const *bust_settings_icon_brand(bust_settings const *const s) { return s && s->icon_brand[0] ? s->icon_brand : "auto"; }

void bust_settings_set_icon_brand(bust_settings *const s, char const *const brand)
{
	if (!s || !brand || !brand[0] || strlen(brand) >= sizeof s->icon_brand || !strcmp(brand, s->icon_brand)) {
		return;
	}
	snprintf(s->icon_brand, sizeof s->icon_brand, "%s", brand);
	changed(s, BUST_SETTING_NONE);
}

char const *bust_settings_icon_layout(bust_settings const *const s, char const *const brand)
{
	for (int i = 0; s && brand && i < BUST_ICON_BRANDS_MAX; i++) {
		if (s->icon_layout[i].brand[0] && !strcmp(s->icon_layout[i].brand, brand)) {
			return s->icon_layout[i].layout;
		}
	}
	return "";
}

/* Puts `brand`'s layout; true when it changed. */
static bool icon_layout_put(bust_settings *const s, char const *const brand, char const *const layout)
{
	if (!s || !brand || !brand[0] || !layout || strlen(brand) >= BUST_ICON_WORD || strlen(layout) >= BUST_ICON_WORD) {
		return false;
	}
	int slot = -1;
	for (int i = 0; i < BUST_ICON_BRANDS_MAX; i++) {
		if (slot >= 0) {
			break;
		}
		if (!strcmp(s->icon_layout[i].brand, brand)) {
			slot = i;
		}
	}
	for (int i = 0; i < BUST_ICON_BRANDS_MAX; i++) {
		if (slot >= 0) {
			break;
		}
		if (!s->icon_layout[i].brand[0]) {
			slot = i;
		}
	}
	if (slot < 0) {
		slot = BUST_ICON_BRANDS_MAX - 1;   /* full: the last place is reused */
	}
	if (!strcmp(s->icon_layout[slot].brand, brand) && !strcmp(s->icon_layout[slot].layout, layout)) {
		return false;
	}
	snprintf(s->icon_layout[slot].brand, BUST_ICON_WORD, "%s", brand);
	snprintf(s->icon_layout[slot].layout, BUST_ICON_WORD, "%s", layout);
	return true;
}

void bust_settings_set_icon_layout(bust_settings *const s, char const *const brand, char const *const layout)
{
	if (icon_layout_put(s, brand, layout)) {
		changed(s, BUST_SETTING_NONE);
	}
}

bool bust_settings_icon_text(bust_settings const *const s) { return s && s->icon_text; }

void bust_settings_set_icon_text(bust_settings *const s, bool const text)
{
	if (!s || (s->icon_text != 0) == text) {
		return;
	}
	s->icon_text = text;
	changed(s, BUST_SETTING_NONE);
}

int bust_settings_music_volume(bust_settings const *const s) { return s ? s->audio.music : 0; }

void bust_settings_set_music_volume(bust_settings *const s, int v)
{
	if (!s) {
		return;
	}
	if (v < 0) {
		v = 0;
	}
	if (v > 100) {
		v = 100;
	}
	if (v == s->audio.music) {
		return;
	}
	s->audio.music = v;
	changed(s, BUST_SETTING_NONE);
}

int bust_settings_sfx_volume(bust_settings const *const s) { return s ? s->audio.sfx : 0; }

void bust_settings_set_sfx_volume(bust_settings *const s, int v)
{
	if (!s) {
		return;
	}
	if (v < 0) {
		v = 0;
	}
	if (v > 100) {
		v = 100;
	}
	if (v == s->audio.sfx) {
		return;
	}
	s->audio.sfx = v;
	changed(s, BUST_SETTING_NONE);
}

/* On a phone's own screen the app freezes behind the others whatever the file holds (the system's way; the rows are not
 * listed) */
int bust_settings_bg_active(bust_settings const *const s) { return s && !bust_settings_phone(s) ? s->display.bg_active : 0; }
void bust_settings_set_bg_active(bust_settings *const s, int v)
{
	if (!s) {
		return;
	}
	v = v != 0;
	if (v == s->display.bg_active) {
		return;
	}
	s->display.bg_active = v;
	changed(s, BUST_SETTING_NONE);
}
int bust_settings_bg_mute(bust_settings const *const s) { return s && !bust_settings_phone(s) ? s->display.bg_mute : 1; }
void bust_settings_set_bg_mute(bust_settings *const s, int v)
{
	if (!s) {
		return;
	}
	v = v != 0;
	if (v == s->display.bg_mute) {
		return;
	}
	s->display.bg_mute = v;
	changed(s, BUST_SETTING_NONE);
}

int bust_settings_menu_lettering(bust_settings const *const s) { return s ? s->display.menu_lettering : BUST_MENU_LETTERING_ORIGINAL; }

void bust_settings_set_menu_lettering(bust_settings *const s, int v)
{
	if (!s) {
		return;
	}
	v = v == BUST_MENU_LETTERING_CUSTOM ? BUST_MENU_LETTERING_CUSTOM : BUST_MENU_LETTERING_ORIGINAL;
	if (v == s->display.menu_lettering) {
		return;
	}
	s->display.menu_lettering = v;
	changed(s, BUST_SETTING_NONE);
}

int bust_settings_menu_confirm(bust_settings const *const s)
{
	int v = s ? s->display.menu_confirm : -1;
	if (v == BUST_MENU_CONFIRM_CROSS || v == BUST_MENU_CONFIRM_CIRCLE) {
		return v;
	}
	return bust_edition_get()->confirm_circle ? BUST_MENU_CONFIRM_CIRCLE : BUST_MENU_CONFIRM_CROSS;
}

void bust_settings_set_menu_confirm(bust_settings *const s, int v)
{
	if (!s) {
		return;
	}
	v = v == BUST_MENU_CONFIRM_CIRCLE ? BUST_MENU_CONFIRM_CIRCLE : BUST_MENU_CONFIRM_CROSS;
	if (v == s->display.menu_confirm) {
		return;
	}
	s->display.menu_confirm = v;
	changed(s, BUST_SETTING_NONE);
}

u32 bust_settings_menu_buttons(bust_settings const *const s, u32 b)
{
	if (bust_settings_menu_confirm(s) != BUST_MENU_CONFIRM_CIRCLE) {
		return b;
	}
	u32 x = b & (BUST_PAD_CROSS | BUST_PAD_CIRCLE);
	return (b & ~x) | ((x & BUST_PAD_CROSS) ? BUST_PAD_CIRCLE : 0) | ((x & BUST_PAD_CIRCLE) ? BUST_PAD_CROSS : 0);
}

int bust_settings_language(bust_settings const *const s) { return s ? s->display.language : 0; }

void bust_settings_set_language(bust_settings *const s, int lang)
{
	if (!s) {
		return;
	}
	lang = lang >= 0 && lang < BUST_LANG_CHOICES ? lang : 0;   /* the disc's five and Japanese (format/lang.h) */
	if (lang == s->display.language) {
		return;
	}
	s->display.language = lang;
	changed(s, BUST_SETTING_NONE);
}

int bust_settings_show_logos(bust_settings const *const s) { return s ? s->display.show_logos : 1; }

void bust_settings_set_show_logos(bust_settings *const s, int on)
{
	if (!s) {
		return;
	}
	on = on ? 1 : 0;
	if (on == s->display.show_logos) {
		return;
	}
	s->display.show_logos = on;
	changed(s, BUST_SETTING_NONE);
}

int bust_settings_show_intro(bust_settings const *const s) { return s ? s->display.show_intro : 1; }

void bust_settings_set_show_intro(bust_settings *const s, int on)
{
	if (!s) {
		return;
	}
	on = on ? 1 : 0;
	if (on == s->display.show_intro) {
		return;
	}
	s->display.show_intro = on;
	changed(s, BUST_SETTING_NONE);
}

int bust_settings_announce(bust_settings const *const s) { return s ? s->display.announce : 1; }

void bust_settings_set_announce(bust_settings *const s, int on)
{
	if (!s) {
		return;
	}
	on = on ? 1 : 0;
	if (on == s->display.announce) {
		return;
	}
	s->display.announce = on;
	changed(s, BUST_SETTING_NONE);
}

int bust_settings_touch_buttons(bust_settings const *const s) { return s ? s->display.touch_buttons : 0; }

int bust_settings_orientation(bust_settings const *const s) { return s ? s->orientation : BUST_ORIENT_LANDSCAPE; }

void bust_settings_set_orientation(bust_settings *const s, int const o)
{
	if (!s || o < 0 || o >= BUST_ORIENT_COUNT || o == s->orientation) {
		return;
	}
	s->orientation = o;
	if (o == BUST_ORIENT_PORTRAIT && s->display.touch_buttons == 2) {
		s->display.touch_buttons = 1;   /* upright: never HIDE (SHOW) */
	}
	changed(s, BUST_SETTING_ORIENT);
}

void bust_settings_touch_block(bust_settings const *const s, int const upright, int const which, f32 v[3])
{
	v[0] = v[1] = v[2] = 0.0f;
	if (s && which >= 0 && which < 4) {
		memcpy(v, s->touch_block[upright ? 1 : 0][which], 3 * sizeof(f32));
	}
}

void bust_settings_set_touch_block(bust_settings *const s, int const upright, int const which, f32 const v[3])
{
	if (!s || which < 0 || which >= 4) {
		return;
	}
	f32 *b = s->touch_block[upright ? 1 : 0][which];
	for (int i = 0; i < 3; i++) {
		b[i] = v[i] < 0.0f ? 0.0f : v[i] > 1.0f ? 1.0f : v[i];
	}
}

void bust_settings_set_touch_buttons(bust_settings *const s, int const mode)
{
	if (!s || mode < 0 || mode > 2 || mode == s->display.touch_buttons) {
		return;
	}
	s->display.touch_buttons = mode;
	changed(s, BUST_SETTING_NONE);
}

static bool named_preset(int p);
static int matches_preset(bust_settings const *s, int preset);
bool bust_settings_has_touch(bust_settings const *const s) { return s && s->has_touch; }
void bust_settings_set_weak_gpu(bust_settings *const s, bool const weak)
{
	if (s) {
		s->weak_gpu = weak;
	}
}

bool bust_settings_weak_gpu(bust_settings const *const s) { return s && s->weak_gpu; }

void bust_settings_set_device(bust_settings *const s, int const mobile, bool const desktop_mode)
{
	if (!s) {
		return;
	}
	bool const was_phone = bust_settings_phone(s);
	s->mobile = mobile;
	s->desktop_mode = desktop_mode;
	/* a phone has no PS1 (CUSTOM): its rows (GRAPHICS) are not listed there; the PS1 look is PS1 (ORIGINAL). Nor CUSTOM
	 * (options.c preset_allows): one a file brings is the named type its values are, when they are one's */
	if (bust_settings_phone(s) && s->display.preset == BUST_PRESET_PS1_CUSTOM) {
		bust_settings_set_preset(s, BUST_PRESET_ORIGINAL);
	}
	for (int p = 0; bust_settings_phone(s) && s->display.preset == BUST_PRESET_CUSTOM && p < BUST_PRESET_COUNT; p++) {
		if (named_preset(p) && matches_preset(s, p)) {
			s->display.preset = p;
			s->display.dither = p == BUST_PRESET_ORIGINAL;   /* as bust_settings_set_preset gives it */
		}
	}
	if (bust_settings_phone(s) != was_phone) {
		recompute_framebuffer(s);   /* the render scale is the screen's on a phone */
	}
}
bool bust_settings_mobile(bust_settings const *const s) { return s && s->mobile; }

int bust_settings_mobile_os(bust_settings const *const s) { return s ? s->mobile : 0; }
int bust_settings_display_out(bust_settings const *const s) { return s ? s->display.display_out : 0; }
void bust_settings_set_display_out(bust_settings *const s, int v)
{
	if (!s || v < 0 || v >= BUST_DISPLAY_OUT_COUNT || v == s->display.display_out) {
		return;
	}
	s->display.display_out = v;
	changed(s, BUST_SETTING_NONE);
}
void bust_settings_set_external(bust_settings *const s, bust_display_mode const *const modes, int const count)
{
	(void)modes;
	if (s) {
		s->external_count = count > 0 ? count : 0;
	}
}
int bust_settings_external_count(bust_settings const *const s) { return s ? s->external_count : 0; }
u32 bust_settings_fold(bust_settings const *const s, u32 const h) { return s ? bust_fnv(h, s, sizeof *s) : h; }
void bust_settings_output_res(bust_settings const *const s, int *w, int *h)
{
	if (w) {
		*w = s ? s->output_res.width : 0;
	}
	if (h) {
		*h = s ? s->output_res.height : 0;
	}
}
void bust_settings_set_output_res(bust_settings *const s, int w, int h)
{
	if (!s || (w == s->output_res.width && h == s->output_res.height)) {
		return;
	}
	s->output_res.width = w > 0 ? w : 0;
	s->output_res.height = h > 0 ? h : 0;
	recompute_framebuffer(s);
	changed(s, BUST_SETTING_NONE);
}
bool bust_settings_extend(bust_settings const *const s) { return s && s->external_count > 0 && s->display.display_out == BUST_DISPLAY_OUT_EXTEND; }
bool bust_settings_phone(bust_settings const *const s) { return s && s->mobile && !s->desktop_mode; }
void bust_settings_set_has_touch(bust_settings *const s, bool on)
{
	if (s) {
		s->has_touch = on;
	}
}
void bust_settings_set_has_input(bust_settings *const s, bool const keyboard, bool const pad)
{
	if (s) {
		s->has_keyboard = keyboard; s->has_pad = pad;
	}
}
bool bust_settings_has_keyboard(bust_settings const *const s) { return s && s->has_keyboard; }
bool bust_settings_has_pad(bust_settings const *const s) { return s && s->has_pad; }

int bust_settings_show_fps(bust_settings const *const s) { return s ? s->display.show_fps : 0; }

void bust_settings_set_show_fps(bust_settings *const s, int on)
{
	if (!s) {
		return;
	}
	on = on ? 1 : 0;
	if (on == s->display.show_fps) {
		return;
	}
	s->display.show_fps = on;
	changed(s, BUST_SETTING_NONE);
}

int bust_settings_show_score(bust_settings const *const s) { return s ? s->display.show_score : 0; }

void bust_settings_set_show_score(bust_settings *const s, int on)
{
	if (!s) {
		return;
	}
	on = on ? 1 : 0;
	if (on == s->display.show_score) {
		return;
	}
	s->display.show_score = on;
	changed(s, BUST_SETTING_NONE);
}

int bust_settings_show_hud(bust_settings const *const s) { return s ? s->display.show_hud : 0; }

void bust_settings_set_show_hud(bust_settings *const s, int on)
{
	if (!s) {
		return;
	}
	on = on ? 1 : 0;
	if (on == s->display.show_hud) {
		return;
	}
	s->display.show_hud = on;
	changed(s, BUST_SETTING_NONE);
}

int bust_settings_dither(bust_settings const *const s) { return s ? s->display.dither : 1; }

void bust_settings_set_dither(bust_settings *const s, int on)
{
	if (!s) {
		return;
	}
	on = on ? 1 : 0;
	if (on == s->display.dither) {
		return;
	}
	s->display.dither = on;
	changed(s, BUST_SETTING_NONE);
}

int bust_settings_tex_upscale(bust_settings const *const s) { return s ? s->display.tex_upscale : 0; }

void bust_settings_set_tex_upscale(bust_settings *const s, int v)
{
	if (!s) {
		return;
	}
	v = v < 0 ? 0 : v > BUST_TEX_UPSCALE_MAX ? BUST_TEX_UPSCALE_MAX : v;
	if (v == s->display.tex_upscale) {
		return;
	}
	s->display.tex_upscale = v;
	changed(s, BUST_SETTING_NONE);
}

int bust_settings_font_smooth(bust_settings const *const s) { return s ? s->display.font_smooth : BUST_FONT_SMOOTH_OFF; }

void bust_settings_set_font_smooth(bust_settings *const s, int const v)
{
	if (!s || v < BUST_FONT_SMOOTH_AUTO || v > BUST_FONT_SMOOTH_OFF || v == s->display.font_smooth) {
		return;
	}
	s->display.font_smooth = v;
	changed(s, BUST_SETTING_NONE);
}

bool bust_font_smoothed(bust_settings const *const s, bool const round, bool const weak)
{
	int const v = bust_settings_font_smooth(s);
	if (v != BUST_FONT_SMOOTH_AUTO) {
		return v == BUST_FONT_SMOOTH_ON;
	}
	return bust_settings_tex_upscale(s) != BUST_TEX_UPSCALE_OFF && !(round && weak);
}

int bust_settings_difficulty(bust_settings const *const s)
{
	return s ? s->difficulty : BUST_DIFFICULTY_DEFAULT;
}

void bust_settings_set_difficulty(bust_settings *const s, int d)
{
	if (!s) {
		return;
	}
	if (d < 0) {
		d = 0;
	}
	if (d >= BUST_DIFFICULTY_COUNT) {
		d = BUST_DIFFICULTY_COUNT - 1;
	}
	if (d == s->difficulty) {
		return;
	}
	s->difficulty = d;
	changed(s, BUST_SETTING_NONE);
}

int bust_settings_bt_delay(bust_settings const *const s)
{
	return s ? s->bt_delay : 0;
}

void bust_settings_set_bt_delay(bust_settings *const s, int const ms)
{
	if (!s || ms < BUST_BT_DELAY_MIN || ms > BUST_BT_DELAY_MAX || ms == s->bt_delay) {
		return;
	}
	s->bt_delay = ms;
	changed(s, BUST_SETTING_NONE);
}

int bust_settings_mono(bust_settings const *const s)
{
	return s ? s->mono : 0;
}

void bust_settings_set_mono(bust_settings *const s, int v)
{
	if (!s) {
		return;
	}
	v = v ? 1 : 0;
	if (v == s->mono) {
		return;
	}
	s->mono = v;
	changed(s, BUST_SETTING_NONE);
}

int bust_settings_alt_song(bust_settings const *const s)
{
	return s ? s->alt_song : 0;
}

void bust_settings_set_alt_song(bust_settings *const s, int v)
{
	if (!s) {
		return;
	}
	v = v ? 1 : 0;
	if (v == s->alt_song) {
		return;
	}
	s->alt_song = v;
	changed(s, BUST_SETTING_NONE);
}

int bust_settings_show_prompt(bust_settings const *const s)
{
	return s ? s->display.show_prompt : 0;
}

void bust_settings_set_show_prompt(bust_settings *const s, int on)
{
	if (!s) {
		return;
	}
	on = on ? 1 : 0;
	if (on == s->display.show_prompt) {
		return;
	}
	s->display.show_prompt = on;
	changed(s, BUST_SETTING_NONE);
}

int bust_settings_intro_poses(bust_settings const *const s)
{
	int const v = s ? s->display.intro_poses : -1;
	return v == BUST_INTRO_POSES_PAL || v == BUST_INTRO_POSES_NTSC ? v : bust_region_is_ntsc() ? BUST_INTRO_POSES_NTSC : BUST_INTRO_POSES_PAL;
}

int bust_settings_intro_poses_choice(bust_settings const *const s) { return s ? s->display.intro_poses : -1; }

void bust_settings_set_intro_poses(bust_settings *const s, int const v)
{
	if (!s || (v != -1 && v != BUST_INTRO_POSES_PAL && v != BUST_INTRO_POSES_NTSC) || v == s->display.intro_poses) {
		return;
	}
	s->display.intro_poses = v;
	changed(s, BUST_SETTING_NONE);
}

int bust_settings_press_early(bust_settings const *const s) { return s ? s->display.press_early : 0; }
int bust_settings_dancer_roam(bust_settings const *const s) { return s ? s->display.dancer_roam : 0; }
int bust_settings_fever_skip(bust_settings const *const s) { return s ? s->display.fever_skip : 0; }
int bust_settings_loss_countdown(bust_settings const *const s) { return s ? s->display.loss_countdown : 0; }
int bust_settings_entered_steps(bust_settings const *const s) { return s ? s->display.entered_steps : 0; }
int bust_settings_attack_button(bust_settings const *const s) { return s ? s->display.attack_button : 0; }

static int g_debug_arg = -1, g_error_line_arg = -1;
void bust_debug_override(int const tools, int const error_line) { g_debug_arg = tools; g_error_line_arg = error_line; }

bool bust_debug_tools_on(bust_settings const *const s)
{
#ifdef BUST_RELEASE
	(void)s;
	return false;   /* a release build has none: neither --debug nor EXTRA > DEBUG turns them on */
#else
	if (g_debug_arg >= 0) {
		return g_debug_arg;
	}
	if (s && s->display.debug_tools >= 0) {
		return s->display.debug_tools;
	}
	return true;
#endif
}

bool bust_error_line_on(bust_settings const *const s)
{
	if (g_error_line_arg >= 0) {
		return g_error_line_arg;
	}
	if (s && s->display.error_line >= 0) {
		return s->display.error_line;
	}
	return bust_debug_tools_on(s);
}

int bust_settings_debug_tools(bust_settings const *const s) { return s ? s->display.debug_tools : -1; }
int bust_settings_debug_touch(bust_settings const *const s) { return s ? s->display.debug_touch : 0; }
bool bust_debug_touch_on(bust_settings const *const s) { return bust_debug_tools_on(s) && bust_settings_debug_touch(s) == 1; }

void bust_settings_set_debug_touch(bust_settings *const s, int const v)
{
	int const on = v ? 1 : 0;
	if (!s || on == s->display.debug_touch) {
		return;
	}
	s->display.debug_touch = on;
	changed(s, BUST_SETTING_NONE);
}
int bust_settings_error_line(bust_settings const *const s) { return s ? s->display.error_line : -1; }

void bust_settings_set_debug_tools(bust_settings *const s, int const v)
{
	if (!s || v < -1 || v > 1 || v == s->display.debug_tools) {
		return;
	}
	s->display.debug_tools = v;
	changed(s, BUST_SETTING_NONE);
}

void bust_settings_set_error_line(bust_settings *const s, int const v)
{
	if (!s || v < -1 || v > 1 || v == s->display.error_line) {
		return;
	}
	s->display.error_line = v;
	changed(s, BUST_SETTING_NONE);
}

int bust_settings_versus_unlock(bust_settings const *const s) { return s ? s->display.versus_unlock : -1; }

void bust_settings_set_versus_unlock(bust_settings *const s, int const v)
{
	if (!s || v < -1 || v > 1 || v == s->display.versus_unlock) {
		return;
	}
	s->display.versus_unlock = v;
	changed(s, BUST_SETTING_NONE);
}

bool bust_versus_unlocked(bust_settings const *const s)
{
	if (s && s->display.versus_unlock >= 0) {
		return s->display.versus_unlock;
	}
#ifdef NDEBUG
	return false;
#else
	return true;
#endif
}

void bust_settings_set_press_early(bust_settings *const s, int const ticks)
{
	if (!s || ticks < 0 || ticks > BUST_PRESS_EARLY_MAX || ticks == s->display.press_early) {
		return;
	}
	s->display.press_early = ticks;
	changed(s, BUST_SETTING_NONE);
}

void bust_settings_set_fever_skip(bust_settings *const s, int const v)
{
	if (!s || v < 0 || v > 1 || v == s->display.fever_skip) {
		return;
	}
	s->display.fever_skip = v;
	changed(s, BUST_SETTING_NONE);
}

void bust_settings_set_loss_countdown(bust_settings *const s, int const v)
{
	if (!s || v < 0 || v > 1 || v == s->display.loss_countdown) {
		return;
	}
	s->display.loss_countdown = v;
	changed(s, BUST_SETTING_NONE);
}

void bust_settings_set_attack_button(bust_settings *const s, int const v)
{
	if (!s || v < 0 || v > 1 || v == s->display.attack_button) {
		return;
	}
	s->display.attack_button = v;
	changed(s, BUST_SETTING_NONE);
}

void bust_settings_set_entered_steps(bust_settings *const s, int const v)
{
	if (!s || v < 0 || v > 1 || v == s->display.entered_steps) {
		return;
	}
	s->display.entered_steps = v;
	changed(s, BUST_SETTING_NONE);
}

void bust_settings_set_dancer_roam(bust_settings *const s, int const v)
{
	if (!s || v < 0 || v > BUST_DANCER_ROAM_MAX || v == s->display.dancer_roam) {
		return;
	}
	s->display.dancer_roam = v;
	changed(s, BUST_SETTING_NONE);
}

int bust_settings_menu_help(bust_settings const *const s) { return s ? s->display.menu_help : 0; }

void bust_settings_set_menu_help(bust_settings *const s, int on)
{
	if (!s) {
		return;
	}
	on = on ? 1 : 0;
	if (on == s->display.menu_help) {
		return;
	}
	s->display.menu_help = on;
	changed(s, BUST_SETTING_NONE);
}

/* A mobile build always waits for the display (its compositor shows whole frames only: a frame not waited for is dropped).
 * Elsewhere UNLIMITED draws without waiting for it, whatever the VSYNC row holds (the row is locked at OFF then): a wait
 * would cap it at the display's rate, which is that rate's own row. */
int bust_settings_vsync(bust_settings const *const s)
{
	if (!s) {
		return 0;
	}
	if (s->mobile) {
		return 1;
	}
	return bust_settings_render_hz(s) == BUST_RENDER_RATE_MAX ? 0 : s->display.vsync;
}

void bust_settings_set_vsync(bust_settings *const s, int on)
{
	if (!s) {
		return;
	}
	on = on ? 1 : 0;
	if (on == s->display.vsync) {
		return;
	}
	s->display.vsync = on;
	changed(s, BUST_SETTING_NONE);
}

/* The upscale filter is the PS1 types' (their low-resolution picture stretched to the window); the others draw at the
 * window's resolution, nearest. */
int bust_settings_filter(bust_settings const *const s) { return s && bust_settings_ps1_look(s) ? s->display.filter : BUST_FILTER_NEAREST; }

void bust_settings_set_filter(bust_settings *const s, int const mode)
{
	if (!s) {
		return;
	}
	if (mode < 0 || mode > BUST_FILTER_LINEAR) {
		return;
	}
	if (mode == s->display.filter) {
		return;
	}
	s->display.filter = mode;
	leave_preset(s);
	/* The filter changes how the framebuffer is scaled, so the window has
	 * to be told. */
	changed(s, BUST_SETTING_REPROJECT);
}

/* A mobile build draws with Vulkan (a build with it) or OpenGL, its own choice whatever the graphics type holds: the
 * software rasteriser is not offered there. On Android Vulkan until the player or a start that failed says OpenGL; on iOS
 * OpenGL until the player says Vulkan (there it is MoltenVK's, on Metal: 27 MB more on the tested phone, iOS 15 on). */
int bust_settings_renderer(bust_settings const *s)
{
	if (!s) {
		return 0;
	}
	if (!s->mobile) {
		return s->display.renderer;
	}
#ifdef BUST_VULKAN
	if (s->mobile == BUST_OS_IOS) {
		return s->mobile_renderer == BUST_RENDERER_VULKAN ? BUST_RENDERER_VULKAN : BUST_RENDERER_GL;
	}
	return s->mobile_renderer == BUST_RENDERER_GL ? BUST_RENDERER_GL : BUST_RENDERER_VULKAN;
#else
	return BUST_RENDERER_GL;
#endif
}

/* The rates offered without the display's: the fixed list for a display that reports none. No 50 Hz: a picture rate of the
 * PAL console's, which the game's own clock does not need (ARCHITECTURE.md "The heard clock") and which sits unevenly on
 * the 60 Hz screens nearly every machine has. */
static int const fallback_rates[] = { 60, 90, 120, 144 };
/* The frame caps offered below the display's top rate besides its own rates (a cap is the pacing's, not a display mode: on
 * Wayland SDL lists one rate per display, the current mode's). */
static int const cap_rates[] = { 60, 90, 120, 144, 165, 240 };

/* Inserts hz into the ascending, duplicate-free out[0..n); the new count. */
static int add_rate(int *const out, int n, int const max, int const hz)
{
	int k = 0;
	while (k < n && out[k] < hz) {
		k++;
	}
	if ((k < n && out[k] == hz) || n >= max) {
		return n;
	}
	for (int j = n; j > k; j--) {
		out[j] = out[j - 1];
	}
	out[k] = hz;
	return n + 1;
}

/* The rates of the modes at w x h (any size when w is 0) into out (ascending, no duplicates); the count. */
static int mode_rates(bust_settings const *s, int w, int h, int *const out, int const max)
{
	int n = 0;
	for (int i = 0; i < s->mode_count && n < max; i++) {
		bust_display_mode const *const m = &s->modes[i];
		if (m->hz <= 0 || (w && (m->width != w || m->height != h))) {
			continue;
		}
		n = add_rate(out, n, max, m->hz);
	}
	return n;
}

int bust_settings_rate_choices(bust_settings const *s, int *const out, int const max)
{
	if (!s || !out || max < 1) {
		return 0;
	}
	int w = 0, h = 0;
	bust_settings_window_size(s, &w, &h);
	if (bust_settings_window_type(s) != BUST_WINDOW_TYPE_FULLSCREEN) {
		w = s->desktop.width; h = s->desktop.height;
	}
	int n = mode_rates(s, w, h, out, max - 1);
	if (n == 0) {
		n = mode_rates(s, 0, 0, out, max - 1);
	}
	if (n == 0) {
		for (int i = 0; i < (int)(sizeof fallback_rates / sizeof fallback_rates[0]); i++) {
			if (n >= max - 1) {
				break;
			}
			out[n++] = fallback_rates[i];
		}
	}
	int const top = out[n - 1];
	for (int i = 0; i < (int)(sizeof cap_rates / sizeof cap_rates[0]); i++) {
		if (cap_rates[i] < top) {
			n = add_rate(out, n, max - 1, cap_rates[i]);
		}
	}
	if (top >= 55) {   /* a display's own rates under 55 Hz (50 Hz TV modes) when it has 60 or more */
		int k = 0;
		for (int i = 0; i < n; i++) {
			if (out[i] >= 55) {
				out[k++] = out[i];
			}
		}
		n = k;
	}
	if (s->display.preset == BUST_PRESET_ORIGINAL) {
		/* PS1 (ORIGINAL): 60 alone (the display's top one when it is below), no UNLIMITED */
		int k = 0;
		for (int i = 0; i < n; i++) {
			if (out[i] == 60) {
				out[k++] = out[i];
			}
		}
		if (k == 0) {
			out[k++] = top;
		}
		return k;
	}
	int const fast = n;   /* the display's rates and the caps between them */
	/* 30, for a machine that cannot hold 60: half the pictures on a display of 60 or more (not on a 50 Hz one, where it
	 * would sit unevenly) */
	if (top >= 55) {
		n = add_rate(out, n, max - 1, BUST_RENDER_RATE_HALF);
	}
	/* a display of one rate has no UNLIMITED; nor has a mobile build (its compositor drops the frames past the display's rate) */
	if (fast > 1 && !s->mobile) {
		out[n++] = BUST_RENDER_RATE_MAX;
	}
	return n;
}

/* The lock holds only where the display offers the game's rate (50 Hz PAL, 60 NTSC-U): a display without it draws at its
 * own rate. */
int bust_settings_lock_rate(bust_settings const *const s)
{
	if (!s || !s->display.lock_rate) {
		return 0;
	}
	int c[BUST_RENDER_RATES_MAX];
	int n = bust_settings_rate_choices(s, c, BUST_RENDER_RATES_MAX);
	for (int i = 0; i < n; i++) {
		if (c[i] == BUST_RENDER_RATE_ORIGINAL) {
			return 1;
		}
	}
	return 0;
}

void bust_settings_set_lock_rate(bust_settings *const s, int on)
{
	if (!s) {
		return;
	}
	on = on ? 1 : 0;
	if (on == s->display.lock_rate) {
		return;
	}
	s->display.lock_rate = on;
	changed(s, BUST_SETTING_NONE);
}

int bust_settings_render_rate(bust_settings const *const s)
{
	return s ? s->display.render_rate : BUST_RENDER_RATE_ORIGINAL;
}

int bust_settings_render_hz(bust_settings const *const s)
{
	if (!s) {
		return BUST_RENDER_RATE_ORIGINAL;
	}
	int const want = s->display.render_rate;
	int c[BUST_RENDER_RATES_MAX];
	int n = bust_settings_rate_choices(s, c, BUST_RENDER_RATES_MAX);
	if (n == 1) {
		return c[0];
	}
	if (c[n - 1] == BUST_RENDER_RATE_MAX) {
		if (want == BUST_RENDER_RATE_MAX) {
			return want;
		}
		n--;   /* without MAX */
	} else if (want == BUST_RENDER_RATE_MAX) {
		return c[n - 1];   /* no MAX offered (PS1): the top rate */
	}
	if (n < 1) {
		return want;
	}
	/* 30 is drawn only when it is the stored rate: a stored rate the display lacks (an older file's 50) draws at the
	 * largest offered below it among the others, else their smallest */
	int best = -1;
	for (int i = 0; i < n; i++) {
		if (c[i] == BUST_RENDER_RATE_HALF && want != BUST_RENDER_RATE_HALF) {
			continue;
		}
		if (best < 0 || c[i] <= want) {
			best = c[i];
		}
	}
	return best < 0 ? c[0] : best;
}

void bust_settings_set_render_rate(bust_settings *const s, int rate)
{
	if (!s) {
		return;
	}
	if (rate < 0 || rate > 1000) {
		rate = BUST_RENDER_RATE_DEFAULT;   /* 0 (MAX) is a choice */
	}
	if (rate == s->display.render_rate) {
		return;
	}
	s->display.render_rate = rate;
	changed(s, BUST_SETTING_NONE);
}

void bust_settings_set_renderer(bust_settings *const s, int kind)
{
	if (!s) {
		return;
	}
	if (kind < 0 || kind > BUST_RENDERER_VULKAN) {
		return;
	}
	if (kind == BUST_RENDERER_SDL) {
		kind = BUST_RENDERER_SOFTWARE;   /* no SDL renderer exists: a saved SDL is the software one */
	}
#ifndef BUST_VULKAN
	if (kind == BUST_RENDERER_VULKAN) {
		kind = BUST_RENDERER_GL;
	}
#endif
	if (s->mobile) {   /* its own choice: a graphics type does not set it, and it leaves none */
		if (s->applying_preset || !BUST_RENDERER_ON_GPU(kind) || kind == bust_settings_renderer(s)) {
			return;
		}
		s->mobile_renderer = kind;
		changed(s, BUST_SETTING_RESTART);
		return;
	}
	if (kind == s->display.renderer) {
		return;
	}
	s->display.renderer = kind;
	leave_preset(s);
	changed(s, BUST_SETTING_RESTART);
	recompute_framebuffer(s);   /* the software cap (bust_settings_drawn_render_scale) */
}

int bust_settings_colour_depth(bust_settings const *const s) { return s ? s->display.ps1_colour : BUST_COLOUR_24; }

void bust_settings_set_colour_depth(bust_settings *const s, int const depth)
{
	if (!s || depth < 0 || depth >= BUST_COLOUR_COUNT || depth == s->display.ps1_colour) {
		return;
	}
	s->display.ps1_colour = depth;
	leave_preset(s);
	changed(s, BUST_SETTING_NONE);
}

int bust_settings_ps1_colour(bust_settings const *const s) { return s && s->display.ps1_colour == BUST_COLOUR_PS1; }

void bust_settings_set_ps1_colour(bust_settings *const s, int const on) { bust_settings_set_colour_depth(s, on ? BUST_COLOUR_PS1 : BUST_COLOUR_24); }

int bust_settings_aspect(bust_settings const *const s) { return s ? s->display.aspect : 0; }

void bust_settings_set_aspect(bust_settings *const s, int const mode)
{
	if (!s || mode < 0 || mode > BUST_ASPECT_4_3) {
		return;
	}
	if (mode == s->display.aspect) {
		return;
	}
	s->display.aspect = mode;
	leave_preset(s);
	changed(s, BUST_SETTING_NONE);
	recompute_framebuffer(s);
}

int bust_settings_preset(bust_settings const *const s)
{
	return s ? s->display.preset : BUST_PRESET_CUSTOM;
}

int bust_settings_projection(bust_settings const *const s) { return s ? s->display.projection : 0; }

void bust_settings_set_projection(bust_settings *const s, int const kind)
{
	if (!s || kind < 0 || kind > BUST_PROJECTION_ENHANCED) {
		return;
	}
	if (kind == s->display.projection) {
		return;
	}
	s->display.projection = kind;
	leave_preset(s);
	/* The projection is rebuilt. */
	changed(s, BUST_SETTING_REPROJECT);
}

int bust_settings_texturing(bust_settings const *const s) { return s ? s->display.texturing : 0; }

void bust_settings_set_texturing(bust_settings *const s, int const kind)
{
	if (!s || kind < 0 || kind > BUST_TEXTURING_PERSPECTIVE) {
		return;
	}
	if (kind == s->display.texturing) {
		return;
	}
	s->display.texturing = kind;
	leave_preset(s);
	changed(s, BUST_SETTING_NONE);
}

int bust_settings_lighting(bust_settings const *const s) { return s ? s->display.lighting : 0; }

void bust_settings_set_lighting(bust_settings *const s, int const kind)
{
	if (!s || kind < 0 || kind >= BUST_LIGHTING_COUNT) {
		return;
	}
	if (kind == s->display.lighting) {
		return;
	}
	s->display.lighting = kind;
	leave_preset(s);
	changed(s, BUST_SETTING_NONE);
}

int bust_settings_fog(bust_settings const *const s) { return s ? s->display.fog : 0; }

void bust_settings_set_fog(bust_settings *const s, int const kind)
{
	if (!s || kind < 0 || kind > BUST_FOG_OFF) {
		return;
	}
	if (kind == s->display.fog) {
		return;
	}
	s->display.fog = kind;
	leave_preset(s);
	changed(s, BUST_SETTING_NONE);
}

int bust_settings_depth(bust_settings const *const s) { return s ? s->display.depth : 0; }

void bust_settings_set_depth(bust_settings *const s, int const kind)
{
	if (!s || kind < 0 || kind > BUST_DEPTH_KIND_REFINED) {
		return;
	}
	if (kind == s->display.depth) {
		return;
	}
	s->display.depth = kind;
	leave_preset(s);
	changed(s, BUST_SETTING_NONE);
}


static preset_values const presets[BUST_PRESET_COUNT] = {
	/* PS1 draws through GL: the console's look is the projection, the sort and the 15-bit colour,
	 * the same under both renderers (99 to 99.9 % of a battle frame's pixels equal), at well under half the CPU on a weak
	 * device (.claude/docs/engine/RESOURCES.md); a machine without GL 3.3 / GLES 3.0 falls back to software (main.c switch_renderer) */
	[BUST_PRESET_ORIGINAL] = { 1, BUST_PRESENT_FIT, BUST_FILTER_NEAREST, 1, BUST_ASPECT_4_3, BUST_PROJECTION_ORIGINAL,
		BUST_DEPTH_KIND_SORT, BUST_TEXTURING_AFFINE, BUST_FOG_ORIGINAL, BUST_LIGHTING_ORIGINAL, BUST_RENDERER_GL },
	[BUST_PRESET_PS1_CUSTOM] = { 1, BUST_PRESENT_FIT, BUST_FILTER_NEAREST, 1, BUST_ASPECT_4_3, BUST_PROJECTION_ORIGINAL,
		BUST_DEPTH_KIND_SORT, BUST_TEXTURING_AFFINE, BUST_FOG_ORIGINAL, BUST_LIGHTING_ORIGINAL, BUST_RENDERER_GL },
	/* PERFORMANCE: the PS1 look's picture (4:3, the console's colour, projection and texturing) at the window's resolution,
	 * moving at the chosen frame rate (bust_settings_ps1_look is false: drawn between ticks, the battle every frame) */
	[BUST_PRESET_PERFORMANCE] = { BUST_RENDER_SCALE_MATCH, BUST_PRESENT_FIT, BUST_FILTER_NEAREST, 1, BUST_ASPECT_4_3, BUST_PROJECTION_ORIGINAL,
		BUST_DEPTH_KIND_SORT, BUST_TEXTURING_AFFINE, BUST_FOG_ORIGINAL, BUST_LIGHTING_ORIGINAL, BUST_RENDERER_GL },
	/* The depth is the sort with a depth buffer among the dancers' own faces (REFINED): the stage layers coplanar faces
	 * whose look depends on the painting order, and a whole depth buffer picks another winner (seen on the FRIE stage's
	 * right wall), while a dancer's own parts (STRI's crossed arms) hide each other as they should. */
	/* The light is the port's SOFT model (the original's highlights and dark lights kept, never darker than the
	 * original's: model/light.h) and the depth fog is off: the enhanced picture's own look. */
	[BUST_PRESET_ENHANCED] = { BUST_RENDER_SCALE_MATCH, BUST_PRESENT_FIT, BUST_FILTER_NEAREST, 0, BUST_ASPECT_FILL,
		BUST_PROJECTION_ENHANCED, BUST_DEPTH_KIND_REFINED, BUST_TEXTURING_PERSPECTIVE, BUST_FOG_OFF, BUST_LIGHTING_SOFT,
		BUST_RENDERER_GL },
};

/* A preset's render scale. PS1 (ORIGINAL) is 1x on every display (the console's 256 lines then
 * scale by whole steps: INTEGER fills 1280 of 1440 lines where 2x fills 1024). */
static int preset_scale(bust_settings const *const s, int const preset)
{
	(void)s;
	return presets[preset].render_scale;
}

bool bust_settings_ps1_look(bust_settings const *const s)
{
	return s && (s->display.preset == BUST_PRESET_ORIGINAL || s->display.preset == BUST_PRESET_PS1_CUSTOM);
}

static bool console_pace_at(bust_settings const *const s, int const hz)
{
	return bust_settings_ps1_look(s) && !(s->fixed_set && (hz == BUST_RENDER_RATE_MAX || hz >= BUST_CONSOLE_PACE_UNDER));
}

bool bust_settings_console_pace(bust_settings const *const s) { return console_pace_at(s, bust_settings_round_hz(s)); }
bool bust_settings_console_pace_menus(bust_settings const *const s) { return console_pace_at(s, bust_settings_render_hz(s)); }

static bool named_preset(int const p) { return p == BUST_PRESET_ORIGINAL || p == BUST_PRESET_PERFORMANCE || p == BUST_PRESET_ENHANCED; }

/* ENHANCED's renderer (settings.h bust_settings_set_enhanced_renderer). */
static int enhanced_renderer = BUST_RENDERER_GL;

/* A named type's values: the table's, ENHANCED with the renderer measured for this machine. */
static preset_values preset_of(int const preset)
{
	preset_values v = presets[preset];
	if (preset == BUST_PRESET_ENHANCED) {
		v.renderer = enhanced_renderer;
	}
	return v;
}

int bust_settings_enhanced_renderer(void) { return enhanced_renderer; }

void bust_settings_set_enhanced_renderer(bust_settings *const s, int kind)
{
	if (kind != BUST_RENDERER_GL && kind != BUST_RENDERER_VULKAN) {
		return;
	}
#ifndef BUST_VULKAN
	kind = BUST_RENDERER_GL;
#endif
	enhanced_renderer = kind;
	if (s && s->display.preset == BUST_PRESET_ENHANCED && s->display.renderer != kind) {
		s->applying_preset = 1;   /* the type's own value: it stays ENHANCED */
		bust_settings_set_renderer(s, kind);
		s->applying_preset = 0;
	}
}

static int matches_preset(bust_settings const *const s, int const preset)
{
	if (!named_preset(preset)) {
		return 0;
	}
	preset_values const pv = preset_of(preset), *const v = &pv;
	return s->render_scale == preset_scale(s, preset)
		&& s->present_mode == v->present_mode
		&& (preset != BUST_PRESET_ORIGINAL || s->display.filter == v->filter)   /* the filter is the PS1 types' alone */
		&& s->display.ps1_colour == v->ps1_colour
		&& s->display.aspect == v->aspect
		&& s->display.projection == v->projection
		&& s->display.depth == v->depth
		&& s->display.texturing == v->texturing
		&& s->display.fog == v->fog
		&& s->display.lighting == v->lighting
		&& s->display.renderer == v->renderer;
}

static void apply_values(bust_settings *const s, preset_values const *const v)
{
	bust_settings_set_render_scale(s, v->render_scale);
	bust_settings_set_present_mode(s, v->present_mode);
	bust_settings_set_filter(s, v->filter);
	bust_settings_set_colour_depth(s, v->ps1_colour);
	bust_settings_set_aspect(s, v->aspect);
	bust_settings_set_projection(s, v->projection);
	bust_settings_set_depth(s, v->depth);
	bust_settings_set_texturing(s, v->texturing);
	bust_settings_set_fog(s, v->fog);
	bust_settings_set_lighting(s, v->lighting);
	bust_settings_set_renderer(s, v->renderer);
}

_Static_assert(sizeof(preset_values) == sizeof(int[11]), "preset_values is PS1 (CUSTOM)'s eleven ints");

static void capture_values(bust_settings const *const s, preset_values *v)
{
	*v = (preset_values){ s->render_scale, s->present_mode, s->display.filter, s->display.ps1_colour, s->display.aspect,
		s->display.projection, s->display.depth, s->display.texturing, s->display.fog, s->display.lighting, s->display.renderer };
}

/* The values written as they are (no setter's checks or changes: a copy of another settings' own). */
static void store_values(bust_settings *s, preset_values const *v)
{
	s->render_scale = v->render_scale;
	s->present_mode = v->present_mode;
	s->display.filter = v->filter;
	s->display.ps1_colour = v->ps1_colour;
	s->display.aspect = v->aspect;
	s->display.projection = v->projection;
	s->display.depth = v->depth;
	s->display.texturing = v->texturing;
	s->display.fog = v->fog;
	s->display.lighting = v->lighting;
	s->display.renderer = v->renderer;
}

/* The one graphics set's values (settings.h bust_settings_set_fixed_set): PS1 (ORIGINAL)'s on the engine's own rasteriser,
 * with the aspect the player has, held as PS1 (CUSTOM), the type an aspect's change stays in; no upscaled texel or letter.
 * DITHERING is left as it stands. */
static void fixed_values(bust_settings *const s)
{
	preset_values v = presets[BUST_PRESET_ORIGINAL];
	v.aspect = s->display.aspect;
	v.renderer = BUST_RENDERER_SOFTWARE;
	store_values(s, &v);
	s->display.preset = BUST_PRESET_PS1_CUSTOM;
	s->display.tex_upscale = BUST_TEX_UPSCALE_OFF;
	s->display.font_smooth = BUST_FONT_SMOOTH_OFF;
	s->display.vsync = 1;
}

void bust_settings_set_fixed_set(bust_settings *const s, bool const on)
{
	if (!s || on == s->fixed_set) {
		return;
	}
	s->fixed_set = on;
	if (on) {
		fixed_values(s);
	}
	recompute_framebuffer(s);
	changed(s, BUST_SETTING_NONE);
}

bool bust_settings_fixed_set(bust_settings const *const s) { return s && s->fixed_set; }

void bust_settings_set_clock(bust_settings *const s, int const mhz, int const round_full)
{
	if (!s || (mhz == s->clock_now && round_full == s->clock_round_full)) {
		return;
	}
	s->clock_now = mhz > 0 ? mhz : 0;
	s->clock_round_full = round_full;
	changed(s, BUST_SETTING_NONE);
}

int bust_settings_clock(bust_settings const *const s) { return s ? s->clock_now : 0; }

bool bust_settings_round_slowed(bust_settings const *const s)
{
	if (!s || s->clock_now == 0 || s->clock_now >= s->clock_round_full) {
		return false;
	}
	int const hz = bust_settings_render_hz(s);
	return hz == BUST_RENDER_RATE_MAX || hz > BUST_ROUND_HZ_SLOW;
}

int bust_settings_round_hz(bust_settings const *const s)
{
	return bust_settings_round_slowed(s) ? BUST_ROUND_HZ_SLOW : bust_settings_render_hz(s);
}

/* A PS1 type: the console's look, ORIGINAL or CUSTOM. */
static bool ps1_preset(int const preset) { return preset == BUST_PRESET_ORIGINAL || preset == BUST_PRESET_PS1_CUSTOM; }

/* TEXTURE UPSCALING as a graphics type gives it: AUTO with ENHANCED, OFF with the others. */
static int type_upscale(int const preset) { return preset == BUST_PRESET_ENHANCED ? BUST_TEX_UPSCALE_AUTO : BUST_TEX_UPSCALE_OFF; }

void bust_settings_set_preset(bust_settings *s, int const preset)
{
	if (!s || preset < 0 || preset >= BUST_PRESET_COUNT) {
		return;
	}
	if (preset == s->display.preset || s->fixed_set) {
		return;
	}

	if (s->display.preset == BUST_PRESET_PS1_CUSTOM) {   /* PS1 (CUSTOM)'s values, for its next choice */
		preset_values c;
		capture_values(s, &c);
		memcpy(s->ps1_custom, &c, sizeof s->ps1_custom);
		s->ps1_custom_valid = 1;
	}
	s->applying_preset = 1;
	if (preset == BUST_PRESET_CUSTOM) {
		if (s->before_preset.valid) {
			apply_values(s, &s->before_preset.v);
			s->before_preset.valid = 0;
		}
		/* nothing saved (the file named a preset): CUSTOM starts from the preset's values */
	} else {
		/* A named preset. What the player had is remembered once, when
		 * leaving CUSTOM: going from one preset to another keeps it. */
		if (s->display.preset == BUST_PRESET_CUSTOM) {
			capture_values(s, &s->before_preset.v);
			s->before_preset.valid = 1;
		}
		preset_values v = preset_of(preset);
		v.render_scale = preset_scale(s, preset);
		if (preset == BUST_PRESET_PS1_CUSTOM && s->ps1_custom_valid) {
			memcpy(&v, s->ps1_custom, sizeof v);
		}
		apply_values(s, &v);
	}
	s->applying_preset = 0;
	bool const ps1_was = ps1_preset(s->display.preset), ps1_now = ps1_preset(preset);
	s->display.preset = preset;
	/* the console's dither with the PS1 types, none with PERFORMANCE and ENHANCED; CUSTOM keeps what it had (the row stays
	 * free under each) */
	if (preset != BUST_PRESET_CUSTOM) {
		s->display.dither = ps1_now;
	}
	if (preset != BUST_PRESET_CUSTOM) {   /* TEXTURE UPSCALING: the type's (AUTO with ENHANCED, OFF with the others); CUSTOM keeps it */
		s->display.tex_upscale = type_upscale(preset);
	}
	/* the PS1 types bring the disc's own button icons with them (the row stays free); leaving them gives back the icons
	 * they replaced */
	if (ps1_now && !ps1_was) {
		snprintf(s->icon_brand_before, sizeof s->icon_brand_before, "%s", s->icon_brand);
		snprintf(s->icon_brand, sizeof s->icon_brand, "original");
	} else if (ps1_now) {
		snprintf(s->icon_brand, sizeof s->icon_brand, "original");
	} else if (ps1_was && s->icon_brand_before[0]) {
		if (!strcmp(s->icon_brand, "original")) {
			snprintf(s->icon_brand, sizeof s->icon_brand, "%s", s->icon_brand_before);
		}
		s->icon_brand_before[0] = 0;
	}
	changed(s, BUST_SETTING_NONE);
}

void bust_settings_choose_preset(bust_settings *const dst, bust_settings const *const base, int const preset)
{
	if (!dst || preset < 0 || preset >= BUST_PRESET_COUNT) {
		return;
	}
	if (!base || base == dst) {
		bust_settings_set_preset(dst, preset); return;
	}
	bust_settings *t = bust_settings_clone(base);
	if (!t) {
		return;
	}
	bust_settings_set_preset(t, preset);
	bool const ps1_was = ps1_preset(dst->display.preset), ps1_now = ps1_preset(preset);
	bool const restart = dst->display.renderer != t->display.renderer;
	preset_values v;
	capture_values(t, &v);
	store_values(dst, &v);
	dst->display.preset = t->display.preset;
	if (preset != BUST_PRESET_CUSTOM) {
		dst->display.tex_upscale = t->display.tex_upscale;   /* TEXTURE UPSCALING, as bust_settings_set_preset sets it */
	}
	memcpy(&dst->before_preset, &t->before_preset, sizeof dst->before_preset);
	memcpy(dst->ps1_custom, t->ps1_custom, sizeof dst->ps1_custom);
	dst->ps1_custom_valid = t->ps1_custom_valid;
	if (ps1_now || ps1_was) {
		memcpy(dst->icon_brand, t->icon_brand, sizeof dst->icon_brand);
		memcpy(dst->icon_brand_before, t->icon_brand_before, sizeof dst->icon_brand_before);
	}
	bust_settings_destroy(t);
	changed(dst, BUST_SETTING_RESIZE | BUST_SETTING_REPROJECT | (restart ? BUST_SETTING_RESTART : 0));
	recompute_framebuffer(dst);
}

bust_input_map const *bust_settings_input_map(bust_settings const *const s)
{
	return s ? &s->input : NULL;
}

void bust_settings_set_input_map(bust_settings *const s, bust_input_map const *const map)
{
	if (!s || !map) {
		return;
	}
	s->input = *map;
	changed(s, BUST_SETTING_NONE);
}

u32 bust_settings_revision(bust_settings const *const s) { return s ? s->revision : 0; }

void bust_settings_hold(bust_settings *const s)
{
	if (s && !s->held) {
		s->held = bust_settings_clone(s);
	}
}

bool bust_settings_held(bust_settings const *const s) { return s && s->held; }

void bust_settings_commit_held(bust_settings *const s)
{
	if (!s || !s->held) {
		return;
	}
	bust_settings_destroy(s->held);
	s->held = NULL;
}

void bust_settings_revert_held(bust_settings *const s)
{
	if (!s || !s->held) {
		return;
	}
	bust_settings *const h = s->held;
	s->held = NULL;
	bust_settings_copy_system(s, h);   /* its changed() calls tell the handler: the frame, the projection, the renderer */
	bust_settings_destroy(h);
}

bust_settings *bust_settings_saved_view(bust_settings const *const s)
{
	if (!s || !s->held) {
		return NULL;
	}
	bust_settings *c = bust_settings_clone(s);
	if (c) {
		bust_settings_copy_system(c, s->held);
	}
	return c;
}

int bust_settings_take_changes(bust_settings *const s)
{
	if (!s) {
		return 0;
	}
	int f = s->changes;
	s->changes = 0;
	return f;
}

void bust_settings_set_change_handler(bust_settings *const s,
	int (*handler)(void *user, int flags), void *const user)
{
	if (!s) {
		return;
	}
	s->handler = handler;
	s->handler_user = user;
}

/* ── Persistence ──────────────────────────────────────────────────────────── */

/* The settings file's one-number lines, written and read by this table: the key, the field, its range, what a value outside
 * it becomes, and when the line is left out. The lines of another shape are settings_emit's and bust_settings_load's own. */
typedef enum {
	FIELD_IGNORE,   /* the line is not taken */
	FIELD_SWITCH,   /* any number but 0 is 1 */
	FIELD_CLAMP,    /* the nearest end */
	FIELD_FIRST     /* the range's first */
} field_rule;
typedef enum { FIELD_ALWAYS, FIELD_NOT_NEGATIVE, FIELD_NOT_ZERO } field_written;

static struct {
	char const *key;
	size_t at;
	int lo, hi;
	field_rule rule;
	field_written written;
} const file_fields[] = {
#define FIELD(key, field, lo, hi, rule, written) { key, offsetof(struct bust_settings, field), lo, hi, rule, written }
	FIELD("render_scale", render_scale, 0, BUST_RENDER_SCALE_MAX, FIELD_IGNORE, FIELD_ALWAYS),
	FIELD("match_times", match_times, BUST_MATCH_AUTO, BUST_MATCH_TIMES_MAX, FIELD_IGNORE, FIELD_ALWAYS),
	FIELD("window_type", window_type, 0, BUST_WINDOW_TYPE_COUNT - 1, FIELD_IGNORE, FIELD_ALWAYS),
	FIELD("display_aspect", display_aspect, 0, BUST_DISPLAY_ASPECT_COUNT - 1, FIELD_IGNORE, FIELD_ALWAYS),
	FIELD("icon_text", icon_text, 0, 1, FIELD_SWITCH, FIELD_ALWAYS),
	FIELD("music_volume", audio.music, 0, 100, FIELD_CLAMP, FIELD_ALWAYS),
	FIELD("sfx_volume", audio.sfx, 0, 100, FIELD_CLAMP, FIELD_ALWAYS),
	FIELD("show_fps", display.show_fps, 0, 1, FIELD_SWITCH, FIELD_ALWAYS),
	FIELD("touch_buttons", display.touch_buttons, 0, 2, FIELD_IGNORE, FIELD_ALWAYS),
	FIELD("orientation", orientation, 0, BUST_ORIENT_COUNT - 1, FIELD_IGNORE, FIELD_ALWAYS),
	FIELD("menu_confirm", display.menu_confirm, BUST_MENU_CONFIRM_CROSS, BUST_MENU_CONFIRM_CIRCLE, FIELD_FIRST, FIELD_NOT_NEGATIVE),
	FIELD("menu_lettering", display.menu_lettering, BUST_MENU_LETTERING_ORIGINAL, BUST_MENU_LETTERING_CUSTOM, FIELD_FIRST, FIELD_ALWAYS),
	FIELD("bg_active", display.bg_active, 0, 1, FIELD_SWITCH, FIELD_ALWAYS),
	FIELD("bg_mute", display.bg_mute, 0, 1, FIELD_SWITCH, FIELD_ALWAYS),
	FIELD("display_out", display.display_out, 0, BUST_DISPLAY_OUT_COUNT - 1, FIELD_IGNORE, FIELD_ALWAYS),
	FIELD("language", display.language, 0, BUST_LANG_CHOICES - 1, FIELD_FIRST, FIELD_ALWAYS),
	FIELD("show_logos", display.show_logos, 0, 1, FIELD_SWITCH, FIELD_ALWAYS),
	FIELD("show_intro", display.show_intro, 0, 1, FIELD_SWITCH, FIELD_ALWAYS),
	FIELD("announce", display.announce, 0, 1, FIELD_SWITCH, FIELD_ALWAYS),
	FIELD("show_score", display.show_score, 0, 1, FIELD_SWITCH, FIELD_ALWAYS),
	FIELD("show_hud", display.show_hud, 0, 1, FIELD_SWITCH, FIELD_ALWAYS),
	FIELD("difficulty", difficulty, 0, BUST_DIFFICULTY_COUNT - 1, FIELD_IGNORE, FIELD_ALWAYS),
	FIELD("alt_song", alt_song, 0, 1, FIELD_SWITCH, FIELD_ALWAYS),
	FIELD("mono", mono, 0, 1, FIELD_SWITCH, FIELD_ALWAYS),
	FIELD("bt_delay", bt_delay, BUST_BT_DELAY_MIN, BUST_BT_DELAY_MAX, FIELD_CLAMP, FIELD_NOT_ZERO),
	FIELD("show_prompt", display.show_prompt, 0, 1, FIELD_SWITCH, FIELD_ALWAYS),
	FIELD("intro_poses", display.intro_poses, BUST_INTRO_POSES_PAL, BUST_INTRO_POSES_NTSC, FIELD_IGNORE, FIELD_NOT_NEGATIVE),
	FIELD("press_early", display.press_early, 0, BUST_PRESS_EARLY_MAX, FIELD_IGNORE, FIELD_NOT_ZERO),
	FIELD("dancer_roam", display.dancer_roam, 0, BUST_DANCER_ROAM_MAX, FIELD_IGNORE, FIELD_NOT_ZERO),
	FIELD("fever_skip", display.fever_skip, 0, 1, FIELD_IGNORE, FIELD_NOT_ZERO),
	FIELD("loss_countdown", display.loss_countdown, 0, 1, FIELD_IGNORE, FIELD_NOT_ZERO),
	FIELD("entered_steps", display.entered_steps, 0, 1, FIELD_IGNORE, FIELD_NOT_ZERO),
	FIELD("attack_button", display.attack_button, 0, 1, FIELD_IGNORE, FIELD_NOT_ZERO),
	FIELD("debug_tools", display.debug_tools, 0, 1, FIELD_IGNORE, FIELD_NOT_NEGATIVE),
	FIELD("error_line", display.error_line, 0, 1, FIELD_IGNORE, FIELD_NOT_NEGATIVE),
	FIELD("debug_touch", display.debug_touch, 0, 1, FIELD_IGNORE, FIELD_ALWAYS),
	FIELD("versus_unlock", display.versus_unlock, 0, 1, FIELD_IGNORE, FIELD_NOT_NEGATIVE),
	FIELD("menu_help", display.menu_help, 0, 1, FIELD_SWITCH, FIELD_ALWAYS),
	FIELD("vsync", display.vsync, 0, 1, FIELD_SWITCH, FIELD_ALWAYS),
	FIELD("filter", display.filter, 0, BUST_FILTER_LINEAR, FIELD_IGNORE, FIELD_ALWAYS),
	FIELD("renderer", display.renderer, 0, BUST_RENDERER_VULKAN, FIELD_IGNORE, FIELD_ALWAYS),
	FIELD("renderer_mobile", mobile_renderer, BUST_RENDERER_GL, BUST_RENDERER_VULKAN, FIELD_IGNORE, FIELD_NOT_ZERO),
	FIELD("render_hz", display.render_rate, 0, 1000, FIELD_IGNORE, FIELD_ALWAYS),
	FIELD("lock_rate", display.lock_rate, 0, 1, FIELD_SWITCH, FIELD_ALWAYS),
	FIELD("ps1_colour", display.ps1_colour, 0, BUST_COLOUR_COUNT - 1, FIELD_IGNORE, FIELD_ALWAYS),
	FIELD("dither", display.dither, 0, 1, FIELD_SWITCH, FIELD_ALWAYS),
	FIELD("tex_upscale", display.tex_upscale, 0, BUST_TEX_UPSCALE_MAX, FIELD_IGNORE, FIELD_ALWAYS),
	FIELD("font_smooth", display.font_smooth, 0, BUST_FONT_SMOOTH_OFF, FIELD_IGNORE, FIELD_ALWAYS),
	FIELD("aspect", display.aspect, 0, BUST_ASPECT_4_3, FIELD_IGNORE, FIELD_ALWAYS),
	FIELD("projection", display.projection, 0, BUST_PROJECTION_ENHANCED, FIELD_IGNORE, FIELD_ALWAYS),
	FIELD("depth", display.depth, 0, BUST_DEPTH_KIND_REFINED, FIELD_IGNORE, FIELD_ALWAYS),
	FIELD("lighting", display.lighting, BUST_LIGHTING_ORIGINAL, BUST_LIGHTING_COUNT - 1, FIELD_FIRST, FIELD_ALWAYS),
	FIELD("fog", display.fog, 0, BUST_FOG_OFF, FIELD_IGNORE, FIELD_ALWAYS),
	FIELD("texturing", display.texturing, 0, BUST_TEXTURING_PERSPECTIVE, FIELD_IGNORE, FIELD_ALWAYS),
	FIELD("preset", display.preset, 0, BUST_PRESET_COUNT - 1, FIELD_IGNORE, FIELD_ALWAYS),
#undef FIELD
};
#define FILE_FIELDS (sizeof file_fields / sizeof file_fields[0])

/* The line `key`'s number into its field; false when the table has no such key. */
static bool field_read(bust_settings *const s, char const *const key, FILE *f)
{
	for (size_t i = 0; i < FILE_FIELDS; i++) {
		if (strcmp(key, file_fields[i].key)) {
			continue;
		}
		int const lo = file_fields[i].lo, hi = file_fields[i].hi;
		int a;
		if (fscanf(f, "%d", &a) != 1) {
			return true;
		}
		if (file_fields[i].rule == FIELD_SWITCH) {
			a = a != 0;
		} else if (a < lo || a > hi) {
			if (file_fields[i].rule == FIELD_IGNORE) {
				return true;
			}
			a = file_fields[i].rule == FIELD_CLAMP && a > hi ? hi : lo;
		}
		*(int *)((char *)s + file_fields[i].at) = a;
		return true;
	}
	return false;
}

bust_settings *bust_settings_defaults(bust_settings const *const like)
{
	bust_settings *const d = bust_settings_clone(like), *const fresh = bust_settings_create();
	if (d && fresh) {
		for (size_t i = 0; i < FILE_FIELDS; i++) {
			*(int *)((char *)d + file_fields[i].at) = *(int const *)((char const *)fresh + file_fields[i].at);
		}
		bust_settings_copy_system(d, fresh);
		d->display.dither = ps1_preset(d->display.preset);   /* the default the type gives */
		d->display.tex_upscale = d->display.preset == BUST_PRESET_CUSTOM ? BUST_TEX_UPSCALE_OFF : type_upscale(d->display.preset);
		if (bust_settings_mobile(like)) {
			d->mobile_renderer = fresh->mobile_renderer;
		}
		if (d->fixed_set) {   /* the one set again; its DITHERING a fresh file's */
			fixed_values(d);
			d->display.dither = fresh->display.dither;
		}
	}
	bust_settings_destroy(fresh);
	return d;
}

/* A flat "key value" file, one setting per line, with '#' comments. */
static void settings_emit(bust_settings const *const s, bust_sink *f)
{
	bust_sink_printf(f, "# bust_a_groove settings\n");
	for (size_t i = 0; i < FILE_FIELDS; i++) {
		int const v = *(int const *)((char const *)s + file_fields[i].at);
		if (file_fields[i].written == FIELD_NOT_NEGATIVE ? v >= 0 : file_fields[i].written == FIELD_ALWAYS || v) {
			bust_sink_printf(f, "%s %d\n", file_fields[i].key, v);
		}
	}
	bust_sink_printf(f, "window %d %d\n", s->window.width, s->window.height);
	bust_sink_printf(f, "output_res %d %d\n", s->output_res.width, s->output_res.height);
	for (int t = 0; t < BUST_WINDOW_TYPE_COUNT; t++) {
		if (s->window_by_type[t].width > 0) {
			bust_sink_printf(f, "window_of_type %d %d %d\n", t, s->window_by_type[t].width, s->window_by_type[t].height);
		}
	}
	if (s->present_chosen) {
		bust_sink_printf(f, "present_mode %d\n", s->present_mode);
	}
	bust_sink_printf(f, "icon_brand %s\n", bust_settings_icon_brand(s));
	if (s->icon_brand_before[0]) {
		bust_sink_printf(f, "icon_brand_before %s\n", s->icon_brand_before);
	}
	for (int i = 0; i < BUST_ICON_BRANDS_MAX; i++) {
		if (s->icon_layout[i].brand[0] && s->icon_layout[i].layout[0]) {
			bust_sink_printf(f, "icon_layout %s %s\n", s->icon_layout[i].brand, s->icon_layout[i].layout);
		}
	}
	for (int u = 0; u < 2; u++) {
		for (int w = 0; w < 4; w++) {   /* a placed item alone: upright, which, then x, y and side in ten-thousandths */
			if (s->touch_block[u][w][2] > 0.0f) {
				bust_sink_printf(f, "touch_block %d %d %d %d %d\n", u, w, (int)(s->touch_block[u][w][0] * 10000.0f + 0.5f),
					(int)(s->touch_block[u][w][1] * 10000.0f + 0.5f), (int)(s->touch_block[u][w][2] * 10000.0f + 0.5f));
			}
		}
	}
	if (s->ps1_custom_valid && s->display.preset != BUST_PRESET_PS1_CUSTOM) {
		bust_sink_printf(f, "ps1_custom");
		for (int i = 0; i < 11; i++) {
			bust_sink_printf(f, " %d", s->ps1_custom[i]);
		}
		bust_sink_printf(f, "\n");
	}
	/* The input map (input_map 3): one line per action, its two keys (-1 an empty place). */
	bust_sink_printf(f, "input_map 3\n");
	for (int a = 0; a < BUST_ACTION_COUNT; a++) {
		bust_sink_printf(f, "bind %d %d %d\n", a, bust_input_map_key(&s->input, a, 0), bust_input_map_key(&s->input, a, 1));
	}
}

bool bust_settings_save(bust_settings const *const s, char const *const path)
{
	if (!s || !path) {
		return false;
	}
	FILE *f = fopen(path, "w");
	if (!f) {
		return false;
	}
	bust_sink o;
	bust_sink_init(&o, f);
	settings_emit(s, &o);
	if (fclose(f) != 0) {
		o.ok = false;
	}
	return o.ok;
}

u64 bust_settings_fingerprint(bust_settings const *const s, int projection, int preset)
{
	if (!s) {
		return 0;
	}
	bust_settings c = *s;
	if (projection >= 0) {
		c.display.projection = projection; c.display.preset = preset;
	}
	bust_sink o;
	bust_sink_init(&o, NULL);
	settings_emit(&c, &o);
	return o.hash;
}

u8 *bust_settings_file_bytes(bust_settings const *const s, int const projection, int const preset, size_t *const size)
{
	if (!s) {
		return NULL;
	}
	bust_settings c = *s;
	if (projection >= 0) {
		c.display.projection = projection; c.display.preset = preset;
	}
	bust_sink o;
	bust_sink_init_mem(&o);
	settings_emit(&c, &o);
	if (!o.ok) {
		bust_free(o.mem); return NULL;
	}
	*size = o.len;
	return o.mem;
}

bool bust_settings_save_with_projection(bust_settings const *const s, char const *const path, int projection, int preset)
{
	if (!s) {
		return false;
	}
	bust_settings c = *s;
	c.display.projection = projection;
	c.display.preset = preset;
	return bust_settings_save(&c, path);
}

bool bust_settings_load(bust_settings *const s, char const *const path)
{
	if (!s || !path) {
		return false;
	}
	FILE *f = fopen(path, "r");
	if (!f) {
		return false;
	}

	/* The bindings: input_map 3's actions, or an older file's key -> button lines, migrated to actions at the end (only the
	 * bindings the old defaults lacked carry over, so input_map 2's whole map and an older file's additions read alike). */
	bust_input_map map;
	bust_input_map_default(&map);
	s32 legacy[BUST_KEY_COUNT];
	for (int k = 0; k < BUST_KEY_COUNT; k++) {
		legacy[k] = BUST_INPUT_NONE;
	}
	bool legacy_keys = false, binds = false, has_escape = false, has_arrows = false;

	char key[64];
	while (fscanf(f, "%63s", key) == 1) {
		int a = 0, b = 0, c = 0;
		if (field_read(s, key, f)) {
			continue;
		}
		if (!strcmp(key, "window")) {
			if (fscanf(f, "%d %d", &a, &b) == 2 && a > 0 && b > 0) {
				s->window.width = a; s->window.height = b;
			}
		} else if (!strcmp(key, "output_res")) {
			if (fscanf(f, "%d %d", &a, &b) == 2 && a >= 0 && b >= 0) {
				s->output_res.width = a; s->output_res.height = b;
			}
		} else if (!strcmp(key, "window_of_type")) {
			if (fscanf(f, "%d %d %d", &a, &b, &c) == 3 && a >= 0 && a < BUST_WINDOW_TYPE_COUNT && b > 0 && c > 0) {
				s->window_by_type[a] = (bust_resolution){ b, c };
			}
		} else if (!strcmp(key, "resolution")) {
			/* an older file's key: the framebuffer itself; its height in 256s is the render scale */
			if (fscanf(f, "%d %d", &a, &b) == 2 && a > 0 && b > 0) {
				int const k = b / BASE_HEIGHT;
				s->render_scale = k < 1 ? 1 : k > BUST_RENDER_SCALE_MAX ? BUST_RENDER_SCALE_MAX : k;
			}
		} else if (!strcmp(key, "window_scale")) {
			if (fscanf(f, "%d", &a) != 1) {
				a = 0;   /* an older file's key: the window is its own setting */
			}
		} else if (!strcmp(key, "present_mode")) {
			if (fscanf(f, "%d", &a) == 1 && (a == BUST_PRESENT_FIT || a == 1 || a == BUST_PRESENT_STRETCH)) {
				s->present_mode = a == BUST_PRESENT_STRETCH ? a : BUST_PRESENT_FIT; s->present_chosen = true;
			}
		} else if (!strcmp(key, "icon_set")) {
			if (fscanf(f, "%d", &a) != 1) {
				a = 0;   /* a bad value is AUTO */
			}
		} else if (!strcmp(key, "icon_brand")) {
			char w[BUST_ICON_WORD];
			if (fscanf(f, "%23s", w) == 1) {
				snprintf(s->icon_brand, sizeof s->icon_brand, "%s", w);
			}
		} else if (!strcmp(key, "icon_brand_before")) {
			char w[BUST_ICON_WORD];
			if (fscanf(f, "%23s", w) == 1) {
				snprintf(s->icon_brand_before, sizeof s->icon_brand_before, "%s", w);
			}
		} else if (!strcmp(key, "icon_layout")) {
			char button[BUST_ICON_WORD], l[BUST_ICON_WORD];
			if (fscanf(f, "%23s %23s", button, l) == 2) {
				icon_layout_put(s, button, l);
			}
		} else if (!strcmp(key, "touch_block")) {
			int u = 0, w = 0, x = 0, y = 0, sz = 0;
			if (fscanf(f, "%d %d %d %d %d", &u, &w, &x, &y, &sz) == 5 && u >= 0 && u < 2 && w >= 0 && w < 4) {
				f32 const v[3] = { (f32)x / 10000.0f, (f32)y / 10000.0f, (f32)sz / 10000.0f };
				bust_settings_set_touch_block(s, u, w, v);
			}
		} else if (!strcmp(key, "render_rate")) {   /* the older files: an index into 50 60 90 120 144 MAX */
			static int const old_rates[] = { 50, 60, 90, 120, 144, 0 };
			if (fscanf(f, "%d", &a) == 1 && a >= 0 && a < 6) {
				s->display.render_rate = old_rates[a];
			}
		} else if (!strcmp(key, "ps1_custom")) {
			int v[11], k = 0;
			while (k < 11 && fscanf(f, "%d", &v[k]) == 1) {
				k++;
			}
			if (k == 11) {
				memcpy(s->ps1_custom, v, sizeof v); s->ps1_custom_valid = 1;
			}
		} else if (!strcmp(key, "input_map")) {
			if (fscanf(f, "%d", &a) != 1) {
				break;
			}
		} else if (!strcmp(key, "bind")) {
			if (fscanf(f, "%d %d %d", &a, &b, &c) == 3) {
				bust_input_map_set(&map, a, b, c);
				if (a == BUST_ACTION_ESCAPE) {
					has_escape = true;
				} else {
					binds = true;
					has_arrows |= a >= BUST_ACTION_MENU_UP && a <= BUST_ACTION_MENU_RIGHT;
				}
			}
		} else if (!strcmp(key, "key")) {
			if (fscanf(f, "%d %d", &a, &b) == 2 && a >= 0 && a < BUST_KEY_COUNT) {
				legacy[a] = b; legacy_keys = true;
			}
		}
	}
	fclose(f);

#ifndef BUST_VULKAN
	if (s->display.renderer == BUST_RENDERER_VULKAN) {
		s->display.renderer = BUST_RENDERER_GL;   /* a build without it: OpenGL */
	}
#endif
	if (legacy_keys) {
		bust_input_map_from_legacy(&map, legacy);
	} else if (binds || has_escape) {
		if (!has_arrows) {   /* saved before the menus' arrows: they follow the player's directions */
			for (int d = 0; d < 4; d++) {
				bust_input_map_set(&map, BUST_ACTION_MENU_UP + d, BUST_INPUT_NONE, BUST_INPUT_NONE);
			}
		}
		bust_input_map_add_escape(&map);   /* Esc ESCAPE's alone, whatever the file says */
	}
	s->input = map;
	/* A file that names a preset but carries other values (edited by hand) is
	 * CUSTOM. */
	if (s->display.preset == BUST_PRESET_ORIGINAL && s->render_scale == 2) {
		s->render_scale = 1;   /* PS1 is 1x */
	}
	if (s->display.preset == BUST_PRESET_PERFORMANCE && s->render_scale == 1) {
		s->render_scale = BUST_RENDER_SCALE_MATCH;   /* PERFORMANCE was 1x */
	}
	/* ENHANCED's renderer is the one measured for the machine: the file holds the last one it was given */
	if (s->display.preset == BUST_PRESET_ENHANCED && BUST_RENDERER_ON_GPU(s->display.renderer)) {
		enhanced_renderer = s->display.renderer;
	}
	if (s->display.preset != BUST_PRESET_CUSTOM && s->display.preset != BUST_PRESET_PS1_CUSTOM && !matches_preset(s, s->display.preset)) {
		s->display.preset = BUST_PRESET_CUSTOM;
	}
	if (bust_display_aspect_of(s->window.width, s->window.height) >= 0) {
		s->display_aspect = bust_display_aspect_of(s->window.width, s->window.height);
	}
	if (s->fixed_set) {
		fixed_values(s);
	}
	s->resolution.width = s->resolution.height = 0;
	recompute_framebuffer(s);
	s->changes = BUST_SETTING_RESIZE | BUST_SETTING_REPROJECT;
	return true;
}

char const *bust_settings_default_path(void)
{
	return bust_default_settings_path();
}
