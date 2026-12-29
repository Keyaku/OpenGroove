/* settings.h — the settings store and the settings screen.
 *
 * Everything a player can change lives here: the display resolution, the
 * controller's button icons, the input map, the audio levels, and the
 * presentation options.
 *
 * The settings are *runtime state*, not compile-time constants. The renderer
 * is told the framebuffer's size when it is created; the HUD, the projection
 * and the platform read the rest from here. A change takes effect on the
 * next frame, which is what lets a resolution change resize the framebuffer
 * rather than restart the engine.
 *
 * The store is deliberately small and plain: a struct of values, a set of
 * accessors, and a change callback for the parts of the engine that need to
 * react (the renderer resizing, the projection rebuilding, the window
 * resizing).
 */
#ifndef BUST_APP_SETTINGS_H
#define BUST_APP_SETTINGS_H

#include "../format/lang.h"
#include "../game/matcher.h"
#include "../game/region.h"
#include "../util/bust_a_groove.h"
#include "../util/math.h"

/* ── Display ─────────────────────────────────────────────────────────────── */

/* A size in pixels. */
/* A size in pixels. */
typedef struct {
	int width;
	int height;
} bust_resolution;

/* A display mode: its size and refresh rate (rounded; 0 unknown). */
typedef struct {
	int width;
	int height;
	int hz;
} bust_display_mode;

/* The render resolution: a multiple of the console's 512 x 256 (the picture's height is 256 x scale), or the window's own
 * size (MATCH WINDOW). The framebuffer follows it, the render aspect and the window (bust_settings_resolution). */
enum {
	BUST_RENDER_SCALE_MATCH = 0,
	BUST_RENDER_SCALE_MAX = 8,
};
/* The software renderer's cap: its cost grows with the pixels, a larger picture is OpenGL's. */
enum { BUST_RENDER_SCALE_SOFTWARE_MAX = 2 };

/* The window: a window of the chosen size, the desktop without a border (its size is the desktop's), or the display switched
 * to the chosen mode. */
typedef enum {
	BUST_WINDOW_TYPE_WINDOWED = 0,
	BUST_WINDOW_TYPE_BORDERLESS,
	BUST_WINDOW_TYPE_FULLSCREEN,
	BUST_WINDOW_TYPE_COUNT
} bust_window_type;

/* The display's shape, which only filters the window resolutions offered. */
typedef enum {
	BUST_DISPLAY_ASPECT_4_3 = 0,
	BUST_DISPLAY_ASPECT_16_9,
	BUST_DISPLAY_ASPECT_16_10,
	BUST_DISPLAY_ASPECT_21_9,
	BUST_DISPLAY_ASPECT_32_9,
	BUST_DISPLAY_ASPECT_COUNT
} bust_display_aspect;
extern char const *const bust_display_aspect_names[BUST_DISPLAY_ASPECT_COUNT];
/* The display aspect a size belongs to (within 3 %; 21:9 takes 64:27 and 43:18), or -1. */
int bust_display_aspect_of(int w, int h);

enum { BUST_DISPLAY_MODES_MAX = 64 };

/* Where the picture goes. DESKTOP: a window on a desktop (every window row applies). DEVICE: a phone's or handheld's own
 * screen, always its whole screen at its own size (no window type, size or display aspect to choose). PRESENTATION: the
 * device's picture on an external output (HDMI / DisplayPort): fullscreen on it, the window sizes the output's own modes. */
typedef enum {
	BUST_OUTPUT_DESKTOP = 0,
	BUST_OUTPUT_DEVICE,
	BUST_OUTPUT_PRESENTATION,
	BUST_OUTPUT_COUNT
} bust_output;

/* ── Controller icons ─────────────────────────────────────────────────────── */

/* ── Input map ───────────────────────────────────────────────────────────── */

/* The keyboard's and the mouse's actions, in two sections (bust_action_menu). MENUS: CONFIRM / BACK (the controller's Cross /
 * Circle, swapped under the Japanese layout), the menus' arrows, MODE < / MODE > (L1 / R1: Story / Free Play in the select),
 * HELP / COSTUME (Select). BATTLE: PAUSE (Start, also Start on a menu), the step directions, DODGE (Square), MOVE 1 (Circle),
 * ATTACK (Triangle), MOVE 2 (Cross), LEVEL SKIP (L2, pressed with Select: game/mods.h). ESCAPE is Esc alone and no other
 * action's: it opens the screen's prompt everywhere (REALLY QUIT? on the menus, the pause in a battle, the round end's prompt
 * after it: .claude/docs/engine/MENUS.md "Esc and the prompts") and cannot be rebound. Each action has up to BUST_ACTION_KEYS
 * keys; one key may serve a menu action and a battle action (C is CONFIRM and MOVE 2), never two of one section. The
 * numbers are saved: new actions are appended. */
typedef enum {
	BUST_ACTION_CONFIRM = 0,
	BUST_ACTION_BACK,
	BUST_ACTION_PAUSE,
	BUST_ACTION_UP,         /* the battle's directions */
	BUST_ACTION_DOWN,
	BUST_ACTION_LEFT,
	BUST_ACTION_RIGHT,
	BUST_ACTION_SQUARE,     /* DODGE */
	BUST_ACTION_CIRCLE,     /* MOVE 1 */
	BUST_ACTION_TRIANGLE,   /* ATTACK */
	BUST_ACTION_CROSS,      /* MOVE 2 */
	BUST_ACTION_L1,         /* MODE < */
	BUST_ACTION_R1,         /* MODE > */
	BUST_ACTION_L2,         /* LEVEL SKIP */
	BUST_ACTION_SELECT,     /* HELP / COSTUME */
	BUST_ACTION_ESCAPE,     /* Esc, fixed (a map saved before it lacks it: bust_input_map_add_escape) */
	BUST_ACTION_MENU_UP,    /* the menus' arrows (a map saved before them takes the battle's directions' keys) */
	BUST_ACTION_MENU_DOWN,
	BUST_ACTION_MENU_LEFT,
	BUST_ACTION_MENU_RIGHT,
	BUST_ACTION_COUNT
} bust_action;

enum { BUST_ACTION_KEYS = 2 };

/* A physical key: a key code 0..255. The ASCII keys are their character (letters lower case); the others are 128 plus their
 * USB HID usage (the SDL scancode) when it is below 128, and 248..255 the modifiers (HID 224..231). */
enum {
	BUST_INPUT_NONE = -1,
	BUST_KEY_COUNT = 264,     /* the keyboard's 256 codes, then the mouse's buttons (BUST_KEY_MOUSE) */
	BUST_KEY_BYTES = BUST_KEY_COUNT / 8,
	BUST_KEY_BACKSPACE = 8,
	BUST_KEY_TAB = 9,
	BUST_KEY_ENTER = 13,
	BUST_KEY_ESCAPE = 27,
	BUST_KEY_SPACE = 32,
	BUST_KEY_DELETE = 127,   /* empties a key's place on the KEYBOARD page: never bound there */
};
#define BUST_KEY_HID(u) (128 + (u))       /* a non-ASCII key by its HID usage (< 128) */
#define BUST_KEY_RIGHT BUST_KEY_HID(79)
#define BUST_KEY_LEFT BUST_KEY_HID(80)
#define BUST_KEY_DOWN BUST_KEY_HID(81)
#define BUST_KEY_UP BUST_KEY_HID(82)
/* A mouse button as a key: 0 left, 1 right, 2 middle (the wheel's click), 3 and 4 the side buttons (SDL's X1, X2), 5..7 any
 * further ones. Left and right are the menus' pointer: never a menu action's. */
enum { BUST_MOUSE_KEYS = 8 };
#define BUST_KEY_MOUSE(n) (256 + (n))
#define BUST_KEY_MOUSE_LEFT BUST_KEY_MOUSE(0)
#define BUST_KEY_MOUSE_RIGHT BUST_KEY_MOUSE(1)

/* `key[action][i]`: the action's keys, the first ones first, BUST_INPUT_NONE for an empty place. */
typedef struct {
	s16 key[BUST_ACTION_COUNT][BUST_ACTION_KEYS];
} bust_input_map;

/* The defaults: CONFIRM Enter / C, BACK Backspace, the menus' arrows the arrow keys, MODE < / > Q / E, HELP / COSTUME Tab;
 * PAUSE P, the steps the arrow keys, DODGE Space / mouse 4, MOVE 1 Z / left click, ATTACK X / mouse 5, MOVE 2 C / right
 * click, LEVEL SKIP 1; ESCAPE Esc. */
void bust_input_map_default(bust_input_map *map);
/* Every action unbound. */
void bust_input_map_clear(bust_input_map *map);

/* A saved map brought to this one: ESCAPE Esc alone, Esc no other action's (an action left with no key gets its default:
 * BACK Backspace, PAUSE P); a map saved before the menus' arrows gives them the battle directions' keys. */
void bust_input_map_add_escape(bust_input_map *map);

/* Whether `action` is in the MENUS section (CONFIRM, BACK, the menus' arrows, L1, R1, SELECT); ESCAPE is in neither. */
bool bust_action_menu(int action);
/* Whether the player may bind `key` to `action`: never ESCAPE, Esc or Delete, never a menu action on the mouse's left or right. */
bool bust_action_takes(int action, int key);
/* The action's name for the screens ("CONFIRM", "MOVE 1"); "?" out of range. */
char const *bust_action_name(int action);

/* The action's `i`th key, or BUST_INPUT_NONE. */
int bust_input_map_key(bust_input_map const *map, int action, int i);
/* Whether `key` is one of the action's keys. */
bool bust_input_map_has(bust_input_map const *map, int action, int key);
/* Whether `key` is bound to any action. */
bool bust_input_map_bound(bust_input_map const *map, int key);

/* Binds `key` as the action's first key (the first one moves to the second place, the second is dropped); a key already
 * the action's becomes its only one. The key leaves the other actions of its section. False (nothing changed) when the
 * action does not take it (bust_action_takes). */
bool bust_input_map_assign(bust_input_map *map, int key, int action);
/* The other action of `action`'s section that `key` is bound to (the one bust_input_map_put would take it from), -1 none. */
int bust_input_map_holder(bust_input_map const *map, int action, int key);
/* Puts `key` in the action's place `place` (0 or 1), or empties it (BUST_INPUT_NONE); the key leaves the action's other
 * place and the other actions of its section. False (nothing changed) when the action does not take it. */
bool bust_input_map_put(bust_input_map *map, int action, int place, int key);
/* Sets the action's keys as they are (the files' bindings): out-of-range keys are empty places. */
void bust_input_map_set(bust_input_map *map, int action, int key0, int key1);

/* The map built from a key -> pad-button table (the bindings saved before keys were actions, BUST_PAD_* bits or
 * BUST_INPUT_NONE): the defaults, with each binding the old defaults lacked put first on the action its button meant (Start is
 * CONFIRM, so Enter never pauses). */
void bust_input_map_from_legacy(bust_input_map *map, s32 const legacy[BUST_KEY_COUNT]);

/* A key's name for the screens ("ENTER", "F1", "Z"); "?" for an unnamed code. */
char const *bust_key_name(int key);

/* The pad bits a key set (a bit per key code, BUST_KEY_BYTES) gives. `menu`: the MENUS actions' bits (CONFIRM Cross and
 * BACK Circle, the menus' meanings after the Japanese swap; the arrows; L1, R1, Select); a keyboard key holding no menu
 * action also gives PAUSE's Start and DODGE's / ATTACK's Square / Triangle (the menus' own uses of them); the mouse gives
 * only its menu actions. Otherwise (a battle): the BATTLE actions' bits, LEVEL SKIP as L2 with Select. */
u32 bust_input_map_pad(bust_input_map const *map, u8 const *keys, bool menu);
/* Whether any of the action's keys is set in `keys`. */
bool bust_input_map_action(bust_input_map const *map, u8 const *keys, int action);

/* ── Audio ────────────────────────────────────────────────────────────────── */

typedef struct {
	int music;    /* 0..100 */
	int sfx;      /* 0..100 */
} bust_audio_levels;

/* ── Presentation ─────────────────────────────────────────────────────────── */

/* How the picture is fitted into the window (the fit mode). */
typedef enum {
	BUST_PRESENT_FIT = 0,     /* as large as fits at the picture's shape (a file's 1, the INTEGER fit once, reads as FIT) */
	BUST_PRESENT_STRETCH = 2  /* the whole window, whatever its shape */
} bust_present_mode;

/* How the framebuffer is scaled to the window.
 *
 * The original drew at 512x240 and the television's scanlines made it look
 * soft. On a PC the scaling is the port's choice, and each mode has a
 * different cost and a different look. */
typedef enum {
	BUST_FILTER_NEAREST = 0,  /* hard pixels: the sharpest, the most aliased */
	BUST_FILTER_LINEAR        /* a bilinear stretch: smooth, a little soft */
} bust_filter_mode;

/* How the picture is fitted into the window. */
typedef enum {
	BUST_ASPECT_FILL = 0,   /* fills the window, whatever its shape */
	BUST_ASPECT_4_3         /* a 4:3 picture, with bars where the window is wider */
} bust_aspect_mode;

/* How a vertex becomes a screen position.
 *
 * ORIGINAL is the console's: integer arithmetic, a rounded reciprocal and a
 * 12-bit window, so every vertex lands on a whole pixel of the 512x240
 * screen and a polygon behind the camera is flung out by the saturation.
 * ENHANCED is the same transform in floating point: vertices keep their
 * sub-pixel positions, and polygons are cut at the near plane. At a high
 * resolution the difference is the console's vertex wobble. */
typedef enum {
	BUST_PROJECTION_ORIGINAL = 0,
	BUST_PROJECTION_ENHANCED
} bust_projection_kind;

/* How a texture is mapped across a polygon. The console's GPU interpolated
 * texture coordinates linearly on the screen (AFFINE), so a large polygon
 * near the camera warps its texture. PERSPECTIVE divides per pixel and does
 * not warp; it needs the float projection, which provides the distance. */
typedef enum {
	BUST_TEXTURING_AFFINE = 0,
	BUST_TEXTURING_PERSPECTIVE
} bust_texturing_kind;

/* How the depth resolves: the original's sorted painting, or a depth buffer
 * (which draws translucent primitives in front of opaque ones correctly). */
typedef enum {
	BUST_DEPTH_KIND_SORT = 0,
	BUST_DEPTH_KIND_BUFFER,
	/* REFINED (SETTINGS.md "DEPTH"): the original's sort, with a depth buffer among each dancer's own faces. BUFFER is not
	 * offered on the page (the console's `system depth buffer`, `--depth buffer`) */
	BUST_DEPTH_KIND_REFINED
} bust_depth_kind;

/* How the dancers are lit: the original's vertex lighting (the GTE's NCDS on each corner's normal record, the default), or none
 * (the base colours), or one of the port's light models over the same lights (.claude/docs/engine/SHADERS.md "Light models"): SOFT
 * wraps the light past the terminator (half Lambert). A file's 3 (the FLAT model there was) reads as ORIGINAL. */
typedef enum {
	BUST_LIGHTING_ORIGINAL = 0,
	BUST_LIGHTING_OFF,
	BUST_LIGHTING_SOFT,
	BUST_LIGHTING_COUNT
} bust_lighting_kind;

/* The GTE depth cue on the lit faces (DQA / DQB: black from depth 12288 to 16384), or none. */
typedef enum {
	BUST_FOG_ORIGINAL = 0,
	BUST_FOG_OFF
} bust_fog_kind;

/* The graphics type: a named set of the picture's settings (the renderer, the render scale and aspect, the fit, the filter,
 * the colour depth, the projection, the texturing, the depth, the lighting and the fog; not the window, the display aspect,
 * the frame rate or the vsync).
 *
 * ORIGINAL (PS1) is the console's look as closely as the port can make it, on the engine's own rasteriser; its rows are
 * locked while it is chosen. PERFORMANCE is the same look on the OpenGL renderer. ENHANCED drops the limits: the window's
 * own resolution, widescreen, a filtered picture, no dither, the float projection with perspective-correct textures (still
 * the painter's sorting, the original lighting and fog). CUSTOM is anything else: changing one of those settings by hand
 * leaves a preset for CUSTOM, and choosing CUSTOM again brings back what the player had before the preset. PS1 (CUSTOM)
 * starts from ORIGINAL's values; its rows stay open (the render scale 1X / 2X; the renderer and the 4:3 picture kept) and a
 * change keeps it PS1 (CUSTOM), its values remembered (and saved) when another type is chosen. The numbers are stored in the
 * settings file, so they are not reordered. */
typedef enum {
	BUST_PRESET_ORIGINAL = 0,
	BUST_PRESET_CUSTOM = 1,
	BUST_PRESET_ENHANCED = 2,
	BUST_PRESET_PERFORMANCE = 3,
	BUST_PRESET_PS1_CUSTOM = 4,   /* PS1 (CUSTOM): ORIGINAL's values with the player's changes kept */
	BUST_PRESET_COUNT
} bust_graphics_preset;

/* Which renderer draws the frame. The original's own renderer is the
 * reference; the alternatives exist because a modern target may want a
 * different one. */
typedef enum {
	BUST_RENDERER_SOFTWARE = 0,  /* the engine's own rasteriser (always on) */
	BUST_RENDERER_SDL,           /* never implemented (both builds draw in software or GL); kept so old profiles load, read as SOFTWARE */
	BUST_RENDERER_GL,            /* OpenGL 3.3, in the windowed build */
	BUST_RENDERER_VULKAN         /* Vulkan 1.3 (gfx/gfx_vk.h), in a VULKAN=1 build; read as GL in a build without it */
} bust_renderer_kind;
/* The renderer draws on the GPU (OpenGL or Vulkan): the render scales past the software path's two. */
#define BUST_RENDERER_ON_GPU(k) ((k) == BUST_RENDERER_GL || (k) == BUST_RENDERER_VULKAN)

/* The render rate, in frames a second; 0 is "as fast as the machine can" (MAX). The *game* keeps the original's 50 (NTSC-U 60) frames a
 * second whatever this is: the battle's beat clock counts game frames, not render frames. The rates offered are the
 * display's (bust_settings_rate_choices). */
#define BUST_RENDER_RATE_ORIGINAL (bust_region_hz())   /* the game's own rate: 50 PAL, 60 NTSC-U (game/region.h) */
/* The default render rate, on every edition: 60, unlocked. */
enum {
	BUST_RENDER_RATE_DEFAULT = 60,
	BUST_RENDER_RATE_MAX = 0,
	BUST_RENDER_RATE_HALF = 30,   /* the choice below 60, for a machine that cannot hold it */
	BUST_RENDER_RATES_MAX = 16,
};

typedef struct {
	int show_fps;
	int touch_buttons;      /* the port's on-screen touch buttons: a bust_touch_mode (app/touch_overlay.h; 0 AUTO) */
	int bg_active;          /* the port's: the game runs while the window is in the background (0: it freezes) */
	int bg_mute;            /* the port's: silent while in the background (with bg_active) */
	int display_out;        /* the port's, Android: DISPLAY OUT, a bust_display_out (the external display mirrors the phone, or shows the game) */
	int menu_lettering;     /* the port's: the main menu's rows and the titles in the label art (ORIGINAL) or the cut font (CUSTOM) */
	int menu_confirm;       /* the port's: which of Cross and Circle confirms in the menus (BUST_MENU_CONFIRM_*); the other goes back */
	int language;           /* the disc's language, 0..BUST_LANGS-1 (E F G I S): the files and EXE tables of that language, applied on APPLY, in place (main.c reload_language) */
	int show_logos;         /* the publisher logos at start (the port's switch) */
	int show_intro;         /* the opening movie at start */
	int announce;           /* the battle's loading page with the announcer; off: a plain NOW LOADING frame while it loads */
	int show_score;         /* the port's score digits and gauge bar (the original shows neither) */
	int show_hud;
	int show_prompt;
	int intro_poses;        /* the battle intro's timing: BUST_INTRO_POSES_PAL / _NTSC, or -1 the disc's edition (GAME page) */
	int press_early;        /* PRESS TIMING (the port's, GAME page): the press window moved this many ticks earlier, 0..BUST_PRESS_EARLY_MAX */
	int fever_skip;         /* FEVER TIME (the port's, GAME page): 1 the finale is never due (the win ends as any other), 0 plays it (the original's) */
	int attack_button;      /* ATTACK BUTTON (the port's, GAME page): 1 the attack's button beside the stock icons, lit while it can be used */
	int entered_steps;      /* ENTERED STEPS (the port's, GAME page): 1 the prompt rows' steps already entered are drawn dimmed, 0 the original's rows */
	int loss_countdown;     /* ON LOSS (the port's, GAME page): 1 the original's CONTINUE? countdown, 0 the port's RETRY / QUIT prompt */
	int dancer_roam;        /* DANCER WANDERING (the port's, GAME page): the steering's radius halved this many times, 0 (the original's) .. BUST_DANCER_ROAM_MAX */
	int debug_tools;        /* DEBUG TOOLS (EXTRA > DEBUG): -1 the build's default (on, off in a release build), 0 off, 1 on */
	int error_line;         /* ERROR LINE: -1 as the debug tools, 0 off, 1 on */
	int debug_touch;        /* DEBUG BUTTONS (EXTRA > DEBUG): the debug tools' touch buttons, 0 off (the default), 1 on */
	int versus_unlock;      /* UNLOCK 2 PLAYER: -1 the build's default (off under NDEBUG), 0 off, 1 on */
	int menu_help;          /* the port's: the menus' description box under the title (Select toggles it) */
	int vsync;              /* wait for the display's vertical blank */
	int filter;             /* a bust_filter_mode */
	int renderer;           /* a bust_renderer_kind */
	int render_rate;        /* frames a second, BUST_RENDER_RATE_MAX for no cap */
	int lock_rate;          /* draw only when the game clock says so */
	int ps1_colour;         /* COLOUR DEPTH, a bust_colour_depth: 24-bit, the console's 15-bit with the GPU's dither, or a 16-bit frame */
	int tex_upscale;        /* TEXTURE UPSCALING: OFF, AUTO or the scale (BUST_TEX_UPSCALE_*; gfx.h bust_gfx_set_upscale); off by default, AUTO with ENHANCED */
	int font_smooth;        /* FONT SMOOTHING: AUTO, ON or OFF, the default (BUST_FONT_SMOOTH_*) */
	int dither;             /* the dither under the 15-bit colour (off: plain truncation, banded); a setting of its own, whatever the graphics type */
	int aspect;             /* a bust_aspect_mode */
	int projection;         /* a bust_projection_kind */
	int depth;              /* a bust_depth_kind */
	int lighting;           /* a bust_lighting_kind */
	int fog;                /* a bust_fog_kind */
	int texturing;          /* a bust_texturing_kind */
	int preset;             /* a bust_graphics_preset */
} bust_display_options;

/* ── The store ────────────────────────────────────────────────────────────── */

typedef struct bust_settings bust_settings;

/* What a settings change may require the engine to do. */
typedef enum {
	BUST_SETTING_NONE = 0,
	BUST_SETTING_RESIZE = 1 << 0,   /* the framebuffer's size changed */
	BUST_SETTING_REPROJECT = 1 << 1, /* the projection must be rebuilt */
	BUST_SETTING_RESTART = 1 << 2,  /* the window must be recreated */
	BUST_SETTING_ORIENT = 1 << 3    /* a phone's ORIENTATION changed: the window made again, held the new way */
} bust_setting_change;

/* Creates the settings store with the defaults. */
bust_settings *bust_settings_create(void);
/* A copy of `like` (its device, displays and pads) with every stored choice at its default; the caller destroys it. */
bust_settings *bust_settings_defaults(bust_settings const *like);
void bust_settings_destroy(bust_settings *s);
/* A copy of the store (no change handler, no pending flags). */
bust_settings *bust_settings_clone(bust_settings const *s);
/* The picture's settings: the graphics type, the window (type, size, display aspect), the frame rate, the vsync and every
 * advanced graphics setting. Whether two stores hold the same; dst takes src's (the framebuffer recomputed, the change
 * flags raised: RESIZE, REPROJECT, RESTART when the renderer differs; the display modes and the active renderer stay). */
bool bust_settings_graphics_equal(bust_settings const *a, bust_settings const *b);
void bust_settings_copy_graphics(bust_settings *dst, bust_settings const *src);
/* The same over every row of the SYSTEM page (the picture's, INTERFACE, BACKGROUND, STARTUP, LANGUAGE): the screen stages
 * them all and APPLY copies them. */
bool bust_settings_system_equal(bust_settings const *a, bust_settings const *b);
void bust_settings_copy_system(bust_settings *dst, bust_settings const *src);

/* The accessors. Each returns the value and, when it differs from what it
 * was, sets the change flags and calls the change callback. */
/* The framebuffer's size: the render scale's, at the render aspect, for the window (bust_settings_window_size). */
int bust_settings_resolution(bust_settings const *s, int *w, int *h);
/* The framebuffer's largest side: BUST_FRAME_SIDE_MAX, or less where the graphics device's largest image is smaller
 * (bust_settings_set_frame_limit; 0: no device limit known). A frame past it keeps its shape and fits. */
enum { BUST_FRAME_SIDE_MAX = 16384 };
void bust_settings_set_frame_limit(bust_settings *s, int side);
int bust_settings_frame_limit(bust_settings const *s);
/* The render scale: BUST_RENDER_SCALE_MATCH or 1..BUST_RENDER_SCALE_MAX. */
int bust_settings_render_scale(bust_settings const *s);
void bust_settings_set_render_scale(bust_settings *s, int scale);
/* The scale drawn at: the stored one, under the software renderer at most BUST_RENDER_SCALE_SOFTWARE_MAX (MATCH there the
 * window's size while it is no taller than that many base frames, else the cap). The stored choice is kept, so OpenGL
 * gets it back. */
int bust_settings_drawn_render_scale(bust_settings const *s);
/* The touch buttons' two blocks as the player placed them (the layout editor; app/touch_overlay.h bust_touch_block: the
 * centre's x and y over the screen's width and height, the side over its short side; a side of 0 is the default place),
 * one layout for a screen held wide and one for a screen held upright. `which` 0 the d-pad, 1 the face buttons, 2 START,
 * 3 the controller's SELECT (a label's size 1 when placed). */
void bust_settings_touch_block(bust_settings const *s, int upright, int which, f32 v[3]);
void bust_settings_set_touch_block(bust_settings *s, int upright, int which, f32 const v[3]);
/* A phone's ORIENTATION (ANDROID / IOS SETTINGS): the game held wide (BUST_ORIENT_LANDSCAPE, the default) or upright, the
 * picture on top and the touch controller below (BUST_ORIENT_PORTRAIT). */
enum { BUST_ORIENT_LANDSCAPE = 0, BUST_ORIENT_PORTRAIT, BUST_ORIENT_COUNT };
int bust_settings_orientation(bust_settings const *s);
void bust_settings_set_orientation(bust_settings *s, int o);
/* A phone's own screen draws at its resolution (MATCH) or at a multiple of it, 1..BUST_MATCH_TIMES_MAX a side: the
 * RENDER RESOLUTION row there (AUTO 1440, MATCH, MATCH 2X, MATCH 3X). BUST_MATCH_AUTO, the default: the picture's height
 * toward BUST_MATCH_AUTO_LINES, never under the screen's nor over twice it (a 720-line screen draws 1440, a 1080-line one
 * 1440, a 1440-line one its own; beyond them the eye no longer tells, and the pixels cost the battery). The software
 * renderer and the PS1 types draw at 1. */
enum {
	BUST_MATCH_TIMES_MAX = 3,
	BUST_MATCH_AUTO = 0,
	BUST_MATCH_AUTO_LINES = 1440,
};
/* The picture's height on a phone's screen of `screen` lines under the multiple `times` (BUST_MATCH_AUTO included). */
int bust_settings_match_lines(int screen, int times);
int bust_settings_match_times(bust_settings const *s);
void bust_settings_set_match_times(bust_settings *s, int times);
/* The multiple drawn at: the stored one where bust_settings_phone's screen is matched under a GPU renderer, else 1. */
int bust_settings_drawn_match_times(bust_settings const *s);
/* Where the picture goes (bust_output; the platform's, not saved). DEVICE reads as BORDERLESS at the device's screen,
 * PRESENTATION as FULLSCREEN on the output's modes, whatever the saved window type. */
int bust_settings_output(bust_settings const *s);
void bust_settings_set_output(bust_settings *s, int output);
/* The window type and the window's size (for BORDERLESS the desktop's). The window size is the chosen mode; it does not
 * change the preset. */
int bust_settings_window_type(bust_settings const *s);
void bust_settings_set_window_type(bust_settings *s, int type);
void bust_settings_window_size(bust_settings const *s, int *w, int *h);
void bust_settings_set_window_size(bust_settings *s, int w, int h);
int bust_settings_display_aspect(bust_settings const *s);
/* Changing the display aspect moves the window size to the largest offered mode of that shape. */
void bust_settings_set_display_aspect(bust_settings *s, int aspect);
/* The display's modes (the platform's; without one a fixed list of common sizes) and the desktop's size. */
void bust_settings_set_display_modes(bust_settings *s, bust_display_mode const *modes, int n, int desktop_w, int desktop_h);
/* The window sizes offered for the window type and display aspect, largest first: WINDOWED the modes smaller than the
 * desktop, BORDERLESS the desktop alone, FULLSCREEN every mode; filtered to the display aspect (PRESENTATION: every mode
 * of the output). One entry a size. Returns the count. */
int bust_settings_window_choices(bust_settings const *s, bust_resolution *out, int max);
/* The renderer the running window was opened with (a renderer change applies at the next start). */
int bust_settings_active_renderer(bust_settings const *s);
void bust_settings_set_active_renderer(bust_settings *s, int kind);
int bust_settings_present_mode(bust_settings const *s);
void bust_settings_set_present_mode(bust_settings *s, int mode);
/* The controller icons (app/pad_icons.h, .claude/docs/engine/CONTROLLERS.md): the brand ("auto" the default, "original", or an
 * icons.bdat brand key), the layout chosen for each brand ("" none yet), and the buttons as text. Words of up to
 * BUST_ICON_WORD - 1 characters; the brand's layouts are remembered for up to BUST_ICON_BRANDS_MAX brands. */
enum {
	BUST_ICON_WORD = 24,
	BUST_ICON_BRANDS_MAX = 8,
};
char const *bust_settings_icon_brand(bust_settings const *s);
void bust_settings_set_icon_brand(bust_settings *s, char const *brand);
char const *bust_settings_icon_layout(bust_settings const *s, char const *brand);
void bust_settings_set_icon_layout(bust_settings *s, char const *brand, char const *layout);
bool bust_settings_icon_text(bust_settings const *s);
void bust_settings_set_icon_text(bust_settings *s, bool text);
int bust_settings_music_volume(bust_settings const *s);
void bust_settings_set_music_volume(bust_settings *s, int v);
int bust_settings_sfx_volume(bust_settings const *s);
void bust_settings_set_sfx_volume(bust_settings *s, int v);
/* The menus' confirm button: Cross (the international layout, Circle goes back) or Circle (the Japanese, Cross goes back);
 * until chosen, the disc's edition's (the Japanese disc's menus confirm on Circle). */
enum {
	BUST_MENU_CONFIRM_CROSS = 0,
	BUST_MENU_CONFIRM_CIRCLE = 1,
	BUST_MENU_LETTERING_ORIGINAL = 0,
	BUST_MENU_LETTERING_CUSTOM = 1,
};
int bust_settings_bg_active(bust_settings const *s);
void bust_settings_set_bg_active(bust_settings *s, int v);
int bust_settings_bg_mute(bust_settings const *s);
void bust_settings_set_bg_mute(bust_settings *s, int v);
int bust_settings_menu_lettering(bust_settings const *s);
void bust_settings_set_menu_lettering(bust_settings *s, int v);
int bust_settings_menu_confirm(bust_settings const *s);
void bust_settings_set_menu_confirm(bust_settings *s, int v);
/* A menu's buttons under the confirm setting: Cross and Circle traded under the Japanese one, unchanged otherwise. */
u32 bust_settings_menu_buttons(bust_settings const *s, u32 buttons);
int bust_settings_language(bust_settings const *s);
void bust_settings_set_language(bust_settings *s, int lang);
int bust_settings_show_logos(bust_settings const *s);
void bust_settings_set_show_logos(bust_settings *s, int on);
int bust_settings_show_intro(bust_settings const *s);
int bust_settings_announce(bust_settings const *s);
void bust_settings_set_announce(bust_settings *s, int on);
void bust_settings_set_show_intro(bust_settings *s, int on);
/* TOUCH BUTTONS (app/touch_overlay.h bust_touch_mode: AUTO, SHOW, HIDE), and whether the machine has a touch screen
 * (the platform's, not saved: the row is listed only then, or on a device's screen). */
int bust_settings_touch_buttons(bust_settings const *s);
void bust_settings_set_touch_buttons(bust_settings *s, int mode);
bool bust_settings_has_touch(bust_settings const *s);
/* A keyboard and a controller connected now (the platform's, each pass; not saved): CONTROLS lists their rows only then. */
void bust_settings_set_has_input(bust_settings *s, bool keyboard, bool pad);
bool bust_settings_has_keyboard(bust_settings const *s);
bool bust_settings_has_pad(bust_settings const *s);
void bust_settings_set_has_touch(bust_settings *s, bool on);
/* The device (the platform's, not saved): a mobile build (Android, iOS) and whether its window is desktop-like (free-form,
 * split, Samsung DeX, a PC-type device). A mobile build draws with OpenGL (bust_settings_renderer), always waits for the
 * display and has no MAX rate (bust_settings_vsync, rate_choices). A phone (mobile, not desktop-like) also has no
 * PS1 (CUSTOM) (moved to PS1 (ORIGINAL)), draws at its screen's resolution but under PS1 (ORIGINAL) (bust_settings_ps1_look)
 * and freezes in the background (bust_settings_drawn_render_scale, bg_active, bg_mute): those rows are not listed there. */
void bust_settings_set_device(bust_settings *s, int mobile_os, bool desktop_mode);
/* The mobile build's system: 0 none (a desktop), BUST_OS_ANDROID or BUST_OS_IOS (the heading of its own rows). */
enum {
	BUST_OS_ANDROID = 1,
	BUST_OS_IOS = 2,
};
int bust_settings_mobile_os(bust_settings const *s);
/* DISPLAY OUT (Android): MIRROR, the system's own copy of the phone's screen on an external display, or EXTEND, the game
 * there and the touch controller on the phone (Android's Presentation). Saved; in force only with an external display. */
typedef enum { BUST_DISPLAY_OUT_MIRROR = 0, BUST_DISPLAY_OUT_EXTEND, BUST_DISPLAY_OUT_COUNT } bust_display_out;
int bust_settings_display_out(bust_settings const *s);
void bust_settings_set_display_out(bust_settings *s, int v);
/* The external display's modes (the platform's, not saved; none: no external display). OUTPUT RESOLUTION picks among them
 * (the window size of the PRESENTATION output). */
void bust_settings_set_external(bust_settings *s, bust_display_mode const *modes, int count);
int bust_settings_external_count(bust_settings const *s);
/* Every value of `s` (the platform's facts too) folded into `h` (bust_fnv): a settings page's change key. */
u32 bust_settings_fold(bust_settings const *s, u32 h);
/* OUTPUT RESOLUTION: the external display's mode under EXTEND (0 x 0, AUTO: the display's own). Saved. */
void bust_settings_output_res(bust_settings const *s, int *w, int *h);
void bust_settings_set_output_res(bust_settings *s, int w, int h);
/* EXTEND chosen and an external display there. */
bool bust_settings_extend(bust_settings const *s);
bool bust_settings_mobile(bust_settings const *s);
/* Whether the GPU drawing is a weak one (gfx.h bust_gfx_gpu_weak), told by main.c: TEXTURE UPSCALING then offers OFF and
 * AUTO alone (options.c) and is drawn without its filters. Not stored. */
void bust_settings_set_weak_gpu(bust_settings *s, bool weak);
bool bust_settings_weak_gpu(bust_settings const *s);
/* A machine of one graphics set (the PSP, whose chip draws the fixed-function pipeline: gfx/ff.h), told by main.c: the PS1
 * type's values, the console's colour and the screen's own size whatever the file or a graphics type says. RENDER ASPECT,
 * DITHERING and FRAME RATE stay the player's, the only rows of the picture listed there (options.c bust_option_hidden);
 * its FRAME RATE is the round's too (bust_settings_console_pace). Not stored. */
void bust_settings_set_fixed_set(bust_settings *s, bool on);
bool bust_settings_fixed_set(bust_settings const *s);
/* A machine whose processor's clock the system grants (util/machine.h BUST_MACHINE_CLOCK), told by main.c: the clock in
 * force (MHz; 0: no such machine) and the lowest a round's picture is drawn every pass at, `round_full`. The clock is
 * the system's: no row, not stored. */
void bust_settings_set_clock(bust_settings *s, int mhz, int round_full);
int bust_settings_clock(bust_settings const *s);
/* A round's pictures a second (a round and its pause, practice's play, the Dance View): FRAME RATE, but
 * BUST_ROUND_HZ_SLOW under a clock below `round_full`, where a round's pass does not fit a faster picture's time. The
 * menus keep FRAME RATE. */
enum { BUST_ROUND_HZ_SLOW = 30 };
int bust_settings_round_hz(bust_settings const *s);
bool bust_settings_round_slowed(bust_settings const *s);
bool bust_settings_phone(bust_settings const *s);
int bust_settings_show_fps(bust_settings const *s);
void bust_settings_set_show_fps(bust_settings *s, int on);
int bust_settings_show_hud(bust_settings const *s);
/* The port's score digits and gauge bar over the battle (off: the original's HUD). */
int bust_settings_show_score(bust_settings const *s);
void bust_settings_set_show_score(bust_settings *s, int on);
void bust_settings_set_show_hud(bust_settings *s, int on);
int bust_settings_dither(bust_settings const *s);
void bust_settings_set_dither(bust_settings *s, int on);
/* TEXTURE UPSCALING: OFF, AUTO (the scale the 3D frame's size calls for: upscale.h bust_upscale_auto, decided as a round
 * loads, main.c tex_scale_of) or the scale itself, 2X to BUST_TEX_UPSCALE_MAX. Off on a fresh file; the graphics types
 * set it (AUTO with ENHANCED, OFF with the others; CUSTOM keeps it), the row stays free. Stored in the settings file. */
enum { BUST_TEX_UPSCALE_OFF = 0, BUST_TEX_UPSCALE_AUTO = 1, BUST_TEX_UPSCALE_MAX = 4 };
int bust_settings_tex_upscale(bust_settings const *s);
void bust_settings_set_tex_upscale(bust_settings *s, int v);
/* FONT SMOOTHING, the lettering's scaling (gfx.h bust_gfx_set_upscale_text): AUTO (with TEXTURE UPSCALING on, but not in a
 * round on a weak GPU: bust_font_smoothed), ON or OFF everywhere. Off on a fresh file; no graphics type sets it. Stored
 * in the settings file. */
enum { BUST_FONT_SMOOTH_AUTO = 0, BUST_FONT_SMOOTH_ON = 1, BUST_FONT_SMOOTH_OFF = 2 };
int bust_settings_font_smooth(bust_settings const *s);
void bust_settings_set_font_smooth(bust_settings *s, int v);
/* Whether the lettering is smoothed for the settings: `round`, a battle, practice or the Dance View is up or loading;
 * `weak`, the GPU is a weak one (gfx.h bust_gfx_gpu_weak). */
bool bust_font_smoothed(bust_settings const *s, bool round, bool weak);
int bust_settings_show_prompt(bust_settings const *s);
void bust_settings_set_show_prompt(bust_settings *s, int on);
/* The intro poses' timing (GAME > INTRO POSES): PAL's or NTSC-U's. Both start the ready clip 0x1db
 * of their own vblanks before the first beat: NTSC-U's 7.94 s ends the longest intro on it, PAL's 9.55 s ends them early.
 * The getter gives the disc's edition until one is chosen. */
enum {
	BUST_INTRO_POSES_PAL = 0,
	BUST_INTRO_POSES_NTSC = 1,
};
int bust_settings_intro_poses(bust_settings const *s);
/* -1 AUTO (the disc's edition, the default), else the chosen edition's. */
void bust_settings_set_intro_poses(bust_settings *s, int v);
int bust_settings_intro_poses_choice(bust_settings const *s);
/* PRESS TIMING: the confirm's press window moved earlier by this many ticks (0, the original's window: 4 ticks before the
 * beat to 5 after; .claude/docs/mechanics/Timing.md "Press timing") */
enum { BUST_PRESS_EARLY_MAX = 5 };
int bust_settings_press_early(bust_settings const *s);
void bust_settings_set_press_early(bust_settings *s, int ticks);
/* DANCER WANDERING: 0 ORIGINAL (the dancers steered home past 480 units), 1 LESS (240), 2 MINIMAL (120). */
enum { BUST_DANCER_ROAM_MAX = 2 };
int bust_settings_dancer_roam(bust_settings const *s);
/* FEVER TIME: 0 PLAY (the original's), 1 SKIP (the finale never due: the win ends as any other, the winner's animation and then
 * the round's end). */
int bust_settings_fever_skip(bust_settings const *s);
/* ON LOSS (the port's, GAME page): what a lost Story round shows: 0 the port's RETRY / QUIT prompt, 1 the original's
 * CONTINUE? countdown. */
int bust_settings_loss_countdown(bust_settings const *s);
void bust_settings_set_loss_countdown(bust_settings *s, int v);
/* ENTERED STEPS (the port's, GAME page): 0 ORIGINAL, 1 DIMMED: a prompt row's steps already entered, as the confirm would
 * find them now (game/matcher.h bust_match_progress), are drawn dimmed. */
int bust_settings_entered_steps(bust_settings const *s);
/* ATTACK BUTTON (the port's, GAME page): 0 ORIGINAL, 1 SHOWN: the attack's button beside the stock icons, lit while an attack
 * can be made (app/battle.h bust_battle_attack_ready). */
int bust_settings_attack_button(bust_settings const *s);
void bust_settings_set_attack_button(bust_settings *s, int v);
void bust_settings_set_entered_steps(bust_settings *s, int v);
void bust_settings_set_fever_skip(bust_settings *s, int v);
void bust_settings_set_dancer_roam(bust_settings *s, int v);
/* The debug tools and the error line (.claude/docs/engine/TESTING.md "Debug tools"): -1 unset, 0 off, 1 on. */
int bust_settings_debug_tools(bust_settings const *s);
void bust_settings_set_debug_tools(bust_settings *s, int v);
int bust_settings_error_line(bust_settings const *s);
void bust_settings_set_error_line(bust_settings *s, int v);
/* UNLOCK 2 PLAYER (EXTRA > DEBUG, in every build): the main menu offers the 2 player game without a second player's input.
 * The setting (-1 unset, 0 off, 1 on), and what is in force: unset, on but under NDEBUG. */
int bust_settings_versus_unlock(bust_settings const *s);
void bust_settings_set_versus_unlock(bust_settings *s, int v);
bool bust_versus_unlocked(bust_settings const *s);
/* What is in force: the debug tools (the setting, else on, off in a release build: BUST_RELEASE) and the error line (its
 * setting, else as the tools). The command line's --debug / --error-line override both for the run
 * (bust_debug_override: -1 none, 0 off, 1 on). */
bool bust_debug_tools_on(bust_settings const *s);
/* DEBUG BUTTONS: the debug tools' touch buttons (CONSOLE, FREEZE, A/B: main.c debug_touch), shown on a touch screen while
 * the debug tools are on; never in a release build, which has no row for it. */
int bust_settings_debug_touch(bust_settings const *s);
void bust_settings_set_debug_touch(bust_settings *s, int v);
bool bust_debug_touch_on(bust_settings const *s);
bool bust_error_line_on(bust_settings const *s);
void bust_debug_override(int tools, int error_line);
/* The menus' description box (the port's accessibility help; off by default). */
int bust_settings_menu_help(bust_settings const *s);
void bust_settings_set_menu_help(bust_settings *s, int on);
int bust_settings_vsync(bust_settings const *s);
void bust_settings_set_vsync(bust_settings *s, int on);
int bust_settings_filter(bust_settings const *s);
void bust_settings_set_filter(bust_settings *s, int mode);
int bust_settings_renderer(bust_settings const *s);
/* The PS1 look's motion (PS1 (ORIGINAL), PS1 (CUSTOM)): a battle's picture changes once a game frame as the console's
 * (every second vblank: 25 Hz PAL, 30 NTSC-U; main.c battle_frame), nothing is drawn between ticks, the stage objects and
 * the placement step at that rate. The other types draw every frame at the chosen rate. */
bool bust_settings_ps1_look(bust_settings const *s);
/* That motion is in force: under the PS1 look, but on a machine of one graphics set drawing BUST_CONSOLE_PACE_UNDER
 * pictures a second and more. Such a machine has no other type to choose for a smooth round, so its FRAME RATE is the
 * round's as well (bust_settings_round_hz): 30 keeps the console's pictures, a higher rate draws every pass as the other
 * types do. */
enum { BUST_CONSOLE_PACE_UNDER = 45 };
bool bust_settings_console_pace(bust_settings const *s);
/* The same outside a round, where the rate is FRAME RATE itself (a round's may be lower: bust_settings_round_hz). */
bool bust_settings_console_pace_menus(bust_settings const *s);
void bust_settings_set_renderer(bust_settings *s, int kind);
/* The renderer the ENHANCED type draws with: OpenGL until the renderer benchmark (app/renderer_bench.h) names the faster
 * of the two on this machine. One value for every settings object of the run. With `s`, a settings object whose type
 * is ENHANCED takes the renderer too. */
void bust_settings_set_enhanced_renderer(bust_settings *s, int kind);
int bust_settings_enhanced_renderer(void);
/* The chosen render rate (frames a second, 0 MAX), as stored. */
int bust_settings_render_rate(bust_settings const *s);
/* The render rate to draw at: the chosen one when the display offers it, else the largest offered rate below it (the
 * smallest when none is), MAX as MAX. */
int bust_settings_render_hz(bust_settings const *s);
/* The rates offered, ascending, MAX (0) last (no MAX when the display has one rate: that rate alone, the row locked): the refresh rates of the display's modes at the window's size (any size when
 * none matches); without the platform's modes, or none carrying a rate, 50 60 90 120 144. Returns the count. */
int bust_settings_rate_choices(bust_settings const *s, int *out, int max);
void bust_settings_set_render_rate(bust_settings *s, int rate);
int bust_settings_lock_rate(bust_settings const *s);
void bust_settings_set_lock_rate(bust_settings *s, int on);
/* COLOUR DEPTH. 24-bit; the console's 15-bit (gfx.h bust_gfx_set_ps1_colour); or the frame in 16 bits
 * (bust_gfx_set_frame16), which only the Vulkan back end draws: the others show 24-bit under it. */
typedef enum { BUST_COLOUR_24, BUST_COLOUR_PS1, BUST_COLOUR_16, BUST_COLOUR_COUNT } bust_colour_depth;
int bust_settings_colour_depth(bust_settings const *s);
void bust_settings_set_colour_depth(bust_settings *s, int depth);
/* The console's colour: COLOUR DEPTH at 15-bit, and the choice between it (on) and 24-bit. */
int bust_settings_ps1_colour(bust_settings const *s);
void bust_settings_set_ps1_colour(bust_settings *s, int on);
int bust_settings_projection(bust_settings const *s);
/* Saves with the projection and the preset replaced (a one-run projection leaves the file's own). */
bool bust_settings_save_with_projection(bust_settings const *s, char const *path, int projection, int preset);
void bust_settings_set_projection(bust_settings *s, int kind);
int bust_settings_texturing(bust_settings const *s);
void bust_settings_set_texturing(bust_settings *s, int kind);
int bust_settings_lighting(bust_settings const *s);
void bust_settings_set_lighting(bust_settings *s, int kind);
int bust_settings_fog(bust_settings const *s);
void bust_settings_set_fog(bust_settings *s, int kind);
int bust_settings_depth(bust_settings const *s);
void bust_settings_set_depth(bust_settings *s, int kind);
int bust_settings_aspect(bust_settings const *s);
void bust_settings_set_aspect(bust_settings *s, int mode);
/* The preset in force. Choosing ORIGINAL sets the resolution, the filter,
 * the colour, the aspect, the projection and the depth to the preset's
 * values; choosing CUSTOM restores what they were before. */
int bust_settings_preset(bust_settings const *s);
void bust_settings_set_preset(bust_settings *s, int preset);
/* The settings screen's browsing of the graphics type: `dst` (the staged copy) takes `preset` as `base` (the settings when
 * the screen opened) would after bust_settings_set_preset, but only what a preset owns: its values, the type, the
 * remembered CUSTOM / PS1 (CUSTOM) values, and the icon brand when a PS1 type is chosen or left. Passing over a type
 * leaves nothing of it behind (going past PS1 (ORIGINAL) does not leave the icons on ORIGINAL). */
void bust_settings_choose_preset(bust_settings *dst, bust_settings const *base, int preset);
/* The difficulty (0 easy, 1 normal, 2 hard): the original's byte at
 * 0x80068762, which seeds the AI counter (0 / 0x14 / 0x32) and picks its
 * per-frame window. A run reads it when it starts. Default 1. Saved with the
 * slot (app/slots.c, the block's +0x28 byte) as the original's card does. */
enum {
	BUST_DIFFICULTY_COUNT = 3,
	BUST_DIFFICULTY_DEFAULT = 1,
};
/* The music variant (the original's option SOUND page, alt_song_flag): 0 VOCAL, 1 INSTRUMENTAL; read when a round begins. */
/* SOUND DELAY (the SOUND page's BLUETOOTH section): how much later than the system says a Bluetooth output is heard, in ms.
 * The heard clock takes it while the sound goes to such an output (platform/sdl.h bust_platform_set_bluetooth_delay). Below
 * 0: the system says more than the output has. */
enum {
	BUST_BT_DELAY_MIN = -200,
	BUST_BT_DELAY_MAX = 500,
};
int bust_settings_bt_delay(bust_settings const *s);
void bust_settings_set_bt_delay(bust_settings *s, int ms);
/* STEREO (0) or MONO (1) output (mono_mode, 0x800615cc). */
int bust_settings_mono(bust_settings const *s);
void bust_settings_set_mono(bust_settings *s, int v);
int bust_settings_alt_song(bust_settings const *s);
void bust_settings_set_alt_song(bust_settings *s, int v);
int bust_settings_difficulty(bust_settings const *s);
void bust_settings_set_difficulty(bust_settings *s, int d);
bust_input_map const *bust_settings_input_map(bust_settings const *s);
void bust_settings_set_input_map(bust_settings *s, bust_input_map const *map);

/* The change flags raised by the last modification, and the callback that
 * acts on them. The callback is called with the flags; returning false means
 * the change could not be applied and the settings are rolled back. */
int bust_settings_take_changes(bust_settings *s);
/* A count of every change made, flagged or not: a reader that keeps the last one sees that something changed. */
u32 bust_settings_revision(bust_settings const *s);
/* The console's SYSTEM changes are for the run: the first one keeps the rows as they were (hold), a save writes those
 * (bust_settings_saved_view: a copy with the held SYSTEM rows, the rest live; NULL when nothing is held, destroyed by the
 * caller); commit makes the live rows the saved ones (`system changes apply`, the SYSTEM page's APPLY), revert puts the
 * held ones back live (`system changes revert`). */
void bust_settings_hold(bust_settings *s);
bool bust_settings_held(bust_settings const *s);
void bust_settings_commit_held(bust_settings *s);
void bust_settings_revert_held(bust_settings *s);
bust_settings *bust_settings_saved_view(bust_settings const *s);
void bust_settings_set_change_handler(bust_settings *s,
	int (*handler)(void *user, int flags), void *user);

/* Writes the settings to a file and reads them back. Returns false on
 * failure. The file is a flat list of `key value` lines, so it stays
 * readable and editable. */
bool bust_settings_save(bust_settings const *s, char const *path);

/* A hash of the bytes bust_settings_save would write (with projection / preset in place of the settings' own when
 * projection >= 0, as bust_settings_save_with_projection): equal hashes, an unchanged file. */
u64 bust_settings_fingerprint(bust_settings const *s, int projection, int preset);
/* Those bytes themselves in a new block (bust_free), their count in *size; NULL without memory. */
u8 *bust_settings_file_bytes(bust_settings const *s, int projection, int preset, size_t *size);
bool bust_settings_load(bust_settings *s, char const *path);

/* The default settings file path, under the player's config directory. */
char const *bust_settings_default_path(void);

#endif
