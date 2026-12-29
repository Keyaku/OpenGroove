/* options.c — see options.h. */
#include "options.h"

#include <stdio.h>
#include <string.h>

#include "../format/lang.h"
#include "../game/region.h"
#include "../script/page.h"
#include "frontend_draw.h"
#include "pad_icons.h"
#include "page_values.h"

/* the rows' text by id (scripts/data/text.bdat; the English text is also the help's key) */
static char const *row_label_id[BUST_SETTING_ROW_COUNT] = {
	[BUST_SETTING_ROW_PRESET] = "settings.graphics_type",
	[BUST_SETTING_ROW_WINDOW_TYPE] = "settings.window_type",
	[BUST_SETTING_ROW_WINDOW_RES] = "settings.window_resolution",
	[BUST_SETTING_ROW_DISPLAY_ASPECT] = "settings.display_aspect",
	[BUST_SETTING_ROW_FRAME_RATE] = "settings.frame_rate",
	[BUST_SETTING_ROW_VSYNC] = "settings.vsync",
	[BUST_SETTING_ROW_DITHER] = "settings.dithering",
	[BUST_SETTING_ROW_TEX_UPSCALE] = "settings.texture_upscaling",
	[BUST_SETTING_ROW_FONT_SMOOTH] = "settings.font_smoothing",
	[BUST_SETTING_ROW_RESOLUTION] = "settings.render_resolution",
	[BUST_SETTING_ROW_ASPECT] = "settings.render_aspect",
	[BUST_SETTING_ROW_RENDERER] = "settings.renderer",
	[BUST_SETTING_ROW_FILTER] = "settings.upscale_filter",
	[BUST_SETTING_ROW_PRESENT] = "settings.fit_mode",
	[BUST_SETTING_ROW_PROJECTION] = "settings.vertex_precision",
	[BUST_SETTING_ROW_TEXTURING] = "settings.texture_correction",
	[BUST_SETTING_ROW_DEPTH] = "settings.depth",
	[BUST_SETTING_ROW_PS1_COLOUR] = "settings.colour_depth",
	[BUST_SETTING_ROW_LIGHTING] = "settings.lighting",
	[BUST_SETTING_ROW_FOG] = "settings.depth_fog",
	[BUST_SETTING_ROW_ICON_SET] = "settings.controller_icons",
	[BUST_SETTING_ROW_ICON_LAYOUT] = "settings.icon_layout",
	[BUST_SETTING_ROW_ICON_TEXT] = "settings.icons_as_text",
	[BUST_SETTING_ROW_HUD] = "settings.show_hud",
	[BUST_SETTING_ROW_SCORE] = "settings.show_score",
	[BUST_SETTING_ROW_FPS] = "settings.show_fps",
	[BUST_SETTING_ROW_TOUCH] = "settings.touch_buttons",
	[BUST_SETTING_ROW_TOUCH_LAYOUT] = "settings.touch_layout",
	[BUST_SETTING_ROW_MENU_LETTERING] = "settings.menu_lettering",
	[BUST_SETTING_ROW_BG_ACTIVE] = "settings.active_in_background",
	[BUST_SETTING_ROW_BG_MUTE] = "settings.mute_in_background",
	[BUST_SETTING_ROW_ORIENTATION] = "settings.orientation",
	[BUST_SETTING_ROW_DISPLAY_OUT] = "settings.display_out",
	[BUST_SETTING_ROW_OUTPUT_RES] = "settings.output_resolution",
	[BUST_SETTING_ROW_MENU_CONFIRM] = "settings.confirm_button",   /* the menus' (the rows must fit beside their values: one long row stacks the whole list) */
	[BUST_SETTING_ROW_LOGOS] = "settings.logos",
	[BUST_SETTING_ROW_INTRO] = "settings.intro_movie",
	[BUST_SETTING_ROW_DISC] = "settings.game_data",
	[BUST_SETTING_ROW_ANNOUNCE] = "page.announce",
	[BUST_SETTING_ROW_LANGUAGE] = "settings.language",
	[BUST_SETTING_ROW_KEY_CONFIRM] = "settings.confirm",
	[BUST_SETTING_ROW_KEY_BACK] = "settings.back",
	[BUST_SETTING_ROW_KEY_PAUSE] = "settings.pause",
	[BUST_SETTING_ROW_KEY_UP] = "settings.up",
	[BUST_SETTING_ROW_KEY_DOWN] = "settings.down",
	[BUST_SETTING_ROW_KEY_LEFT] = "settings.left",
	[BUST_SETTING_ROW_KEY_RIGHT] = "settings.right",
	[BUST_SETTING_ROW_KEY_SQUARE] = "settings.dodge",
	[BUST_SETTING_ROW_KEY_CIRCLE] = "settings.move_1",
	[BUST_SETTING_ROW_KEY_TRIANGLE] = "settings.attack",
	[BUST_SETTING_ROW_KEY_CROSS] = "settings.move_2",
	[BUST_SETTING_ROW_KEY_L1] = "settings.mode_previous",
	[BUST_SETTING_ROW_KEY_R1] = "settings.mode_next",
	[BUST_SETTING_ROW_KEY_L2] = "settings.level_skip",
	[BUST_SETTING_ROW_KEY_SELECT] = "settings.help_costume",
	[BUST_SETTING_ROW_KEY_ESCAPE] = "settings.escape",
	[BUST_SETTING_ROW_KEY_MENU_UP] = "settings.menu_up",
	[BUST_SETTING_ROW_KEY_MENU_DOWN] = "settings.menu_down",
	[BUST_SETTING_ROW_KEY_MENU_LEFT] = "settings.menu_left",
	[BUST_SETTING_ROW_KEY_MENU_RIGHT] = "settings.menu_right",
	[BUST_SETTING_ROW_FACE_SQUARE] = "settings.pad_square",
	[BUST_SETTING_ROW_FACE_CIRCLE] = "settings.pad_circle",
	[BUST_SETTING_ROW_FACE_TRIANGLE] = "settings.pad_triangle",
	/* (named for the pages' files alone: no text of their own) */
	[BUST_SETTING_ROW_DIFFICULTY] = "page.difficulty",
	[BUST_SETTING_ROW_PROMPTS] = "page.prompts",
	[BUST_SETTING_ROW_INTRO_POSES] = "page.intro_poses",
	[BUST_SETTING_ROW_PRESS_EARLY] = "page.press_early",
	[BUST_SETTING_ROW_DANCER_ROAM] = "page.dancer_roam",
	[BUST_SETTING_ROW_FEVER_SKIP] = "page.fever_skip",
	[BUST_SETTING_ROW_LOSS_COUNTDOWN] = "page.loss_countdown",
	[BUST_SETTING_ROW_ENTERED_STEPS] = "page.entered_steps",
	[BUST_SETTING_ROW_ATTACK_BUTTON] = "page.attack_button",
	[BUST_SETTING_ROW_MUSIC_VOLUME] = "page.music_volume",
	[BUST_SETTING_ROW_SFX_VOLUME] = "page.sfx_volume",
	[BUST_SETTING_ROW_BT_DELAY] = "page.bt_delay",
	[BUST_SETTING_ROW_MONO] = "page.mono",
	[BUST_SETTING_ROW_ALT_SONG] = "page.alt_song",
	[BUST_SETTING_ROW_DEBUG_TOOLS] = "page.debug_tools",
	[BUST_SETTING_ROW_ERROR_LINE] = "page.error_line",
	[BUST_SETTING_ROW_DEBUG_TOUCH] = "page.debug_touch",
	[BUST_SETTING_ROW_VERSUS_UNLOCK] = "page.versus_unlock",
};

char const *bust_option_label(int const row)
{
	return row >= 0 && row_label_id[row] && !strncmp(row_label_id[row], "settings.", 9) ? bust_text(row_label_id[row]) : "";
}

char const *bust_option_name(int const row)
{
	char const *const id = row >= 0 && row < BUST_SETTING_ROW_COUNT ? row_label_id[row] : NULL;
	char const *const dot = id ? strchr(id, '.') : NULL;
	return dot ? dot + 1 : id;
}

int bust_option_find(char const *const name)
{
	static char const *names[BUST_SETTING_ROW_COUNT];   /* the rows' names, taken once: a page asks for each of its rows every draw */
	static bool taken;
	if (!taken) {
		for (int row = 0; row < BUST_SETTING_ROW_COUNT; row++) {
			names[row] = bust_option_name(row);
		}
		taken = true;
	}
	for (int row = 0; row < BUST_SETTING_ROW_COUNT; row++) {
		if (names[row] && names[row][0] == name[0] && !strcmp(names[row], name)) {
			return row;
		}
	}
	return -1;
}

bool bust_option_stages(int const row)
{
	return (row >= BUST_SETTING_ROW_PRESET && row <= BUST_SETTING_ROW_DITHER) || row == BUST_SETTING_ROW_LANGUAGE
		|| (row >= BUST_SETTING_ROW_ORIENTATION && row <= BUST_SETTING_ROW_OUTPUT_RES);
}

int bust_option_action(int const row)
{
	return row >= BUST_SETTING_ROW_KEY_CONFIRM && row <= BUST_SETTING_ROW_KEY_MENU_RIGHT ? row - BUST_SETTING_ROW_KEY_CONFIRM : -1;
}

/* ── The values ───────────────────────────────────────────────────────────── */

static void put(char *const out, size_t const n, char const *const id) { snprintf(out, n, "%s", bust_text(id)); }

/* RENDER RESOLUTION's list: a phone's own screen has its multiples, the others the console's; the software renderer and
 * PS1 (CUSTOM) have two sizes (BUST_RENDER_SCALE_SOFTWARE_MAX), without MATCH */
static bool res_phone(bust_settings const *const s) { return bust_settings_phone(s) && bust_settings_output(s) != BUST_OUTPUT_PRESENTATION; }
static bool res_custom(bust_settings const *const s) { return bust_settings_preset(s) == BUST_PRESET_PS1_CUSTOM; }
static bool res_two(bust_settings const *const s) { return res_custom(s) || !BUST_RENDERER_ON_GPU(bust_settings_renderer(s)); }
static int res_count(bust_option_ctx const *const c)
{
	return res_phone(c->s) ? BUST_MATCH_TIMES_MAX - BUST_MATCH_AUTO + 1 : res_two(c->s) ? BUST_RENDER_SCALE_SOFTWARE_MAX : BUST_RENDER_SCALE_MAX + 1;
}
static int res_get(bust_option_ctx const *const c)
{
	if (res_phone(c->s)) {
		return bust_settings_match_times(c->s) - BUST_MATCH_AUTO;
	}
	if (!res_two(c->s)) {
		return bust_settings_render_scale(c->s);
	}
	int const k = res_custom(c->s) ? bust_settings_render_scale(c->s) : bust_settings_drawn_render_scale(c->s);
	if (!res_custom(c->s) && k == BUST_RENDER_SCALE_MATCH) {
		return BUST_RENDER_SCALE_SOFTWARE_MAX - 1;
	}
	return k < 1 ? 0 : k > BUST_RENDER_SCALE_SOFTWARE_MAX ? BUST_RENDER_SCALE_SOFTWARE_MAX - 1 : k - 1;
}
static void res_set(bust_option_ctx const *const c, int const v)
{
	if (res_phone(c->s)) {
		bust_settings_set_match_times(c->s, v + BUST_MATCH_AUTO);
	} else {
		bust_settings_set_render_scale(c->s, res_two(c->s) ? v + 1 : v);
	}
}
/* TEXTURE UPSCALING's scales by hand are for a GPU that runs its filters; a weak one has OFF and AUTO */
static bool upscale_allows(bust_option_ctx const *const c, int const v) { return v <= BUST_TEX_UPSCALE_AUTO || !bust_settings_weak_gpu(c->s); }
/* TEXTURE UPSCALING: OFF, AUTO, then the scale */
static void upscale_text(bust_option_ctx const *const c, int v, char *const out, size_t const n)
{
	v = v < 0 ? bust_settings_tex_upscale(c->s) : v;
	if (v == BUST_TEX_UPSCALE_OFF) {
		put(out, n, "settings.off");
	} else if (v == BUST_TEX_UPSCALE_AUTO) {
		put(out, n, "settings.auto");
	} else {
		snprintf(out, n, "%dX", v);
	}
}

static void res_text(bust_option_ctx const *const c, int const v, char *const out, size_t const n)
{
	bool const phone = res_phone(c->s);
	int const k = v < 0 ? bust_settings_drawn_render_scale(c->s) : phone ? BUST_RENDER_SCALE_MATCH : res_two(c->s) ? v + 1 : v;
	int const times = v < 0 ? bust_settings_drawn_match_times(c->s) : phone ? v + BUST_MATCH_AUTO : 1;
	if (k != BUST_RENDER_SCALE_MATCH) {
		snprintf(out, n, "PS1 %dX", k);   /* a multiple of the console's picture (256 lines), named so beside a screen's */
	} else if (times == BUST_MATCH_AUTO) {
		snprintf(out, n, "%s %d", bust_text("settings.auto"), BUST_MATCH_AUTO_LINES);
	} else if (times > 1) {
		snprintf(out, n, "%s %dX", bust_text("settings.match"), times);
	} else {
		put(out, n, "settings.match");   /* the window's size; MATCH WINDOW stacked the list at 512 */
	}
}

/* GRAPHICS TYPE: chosen from the settings as the page opened, so a type passed over leaves nothing behind
 * (bust_settings_choose_preset). CUSTOM and PS1 (CUSTOM) are made by changing the rows a type sets, so each is offered only
 * where one of those rows would be listed under it (a phone lists none under CUSTOM); a phone has no PS1 (CUSTOM) either. */
static int const preset_order[] = { BUST_PRESET_ORIGINAL, BUST_PRESET_PS1_CUSTOM, BUST_PRESET_PERFORMANCE, BUST_PRESET_ENHANCED, BUST_PRESET_CUSTOM };
bool bust_option_in_preset(bust_settings const *const s, int const row)
{
	switch (row) {
	case BUST_SETTING_ROW_RESOLUTION:   /* a phone's own screen: its multiples, which no type sets */
		return !res_phone(s);
	case BUST_SETTING_ROW_RENDERER:     /* a mobile build's own choice under any type */
		return !bust_settings_mobile(s);
	case BUST_SETTING_ROW_ASPECT: case BUST_SETTING_ROW_FILTER: case BUST_SETTING_ROW_PROJECTION: case BUST_SETTING_ROW_TEXTURING:
	case BUST_SETTING_ROW_DEPTH: case BUST_SETTING_ROW_PS1_COLOUR: case BUST_SETTING_ROW_LIGHTING: case BUST_SETTING_ROW_FOG:
		return true;
	default:
		return false;
	}
}
/* Whether a row a type sets would be listed under a type of the PS1 look (`ps1`) or another: UPSCALE FILTER is the PS1 look's
 * alone (bust_option_hidden); the other rows do not depend on the type. */
static bool preset_members_listed(bust_settings const *const s, bool const ps1)
{
	for (int row = 0; row < BUST_SETTING_ROW_COUNT; row++) {
		if (bust_option_in_preset(s, row) && (row == BUST_SETTING_ROW_FILTER ? ps1 : !bust_option_hidden(s, row))) {
			return true;
		}
	}
	return false;
}
static bool preset_allows(bust_option_ctx const *const c, int const v)
{
	int const p = preset_order[v];
	if (p == BUST_PRESET_PS1_CUSTOM) {
		return !bust_settings_phone(c->s) && preset_members_listed(c->s, true);
	}
	return p != BUST_PRESET_CUSTOM || preset_members_listed(c->s, false);
}
static void preset_set(bust_option_ctx const *const c, int const v) { bust_settings_choose_preset(c->s, c->opened, preset_order[v]); }

/* COLOUR DEPTH: 16-BIT is the Vulkan back end's alone; the others draw 24-bit under it, and the row says so */
static bool colour_allows(bust_option_ctx const *const c, int const v) { return v != BUST_COLOUR_16 || bust_settings_renderer(c->s) == BUST_RENDERER_VULKAN; }
static int colour_get(bust_option_ctx const *const c)
{
	int const v = bust_settings_colour_depth(c->s);
	return colour_allows(c, v) ? v : BUST_COLOUR_24;
}

/* SOFTWARE, OPENGL, and VULKAN in a build with it; a mobile build has no SOFTWARE */
static int const renderer_order[] = { BUST_RENDERER_SOFTWARE, BUST_RENDERER_GL, BUST_RENDERER_VULKAN };
static bool renderer_allows(bust_option_ctx const *const c, int const v)
{
#ifdef BUST_VULKAN
	return v > 0 || !bust_settings_mobile(c->s);
#else
	return renderer_order[v] != BUST_RENDERER_VULKAN;
#endif
}

/* WINDOW RESOLUTION: the choices come largest first, Right goes up in size */
static int window_list(bust_option_ctx const *const c, bust_resolution *const m)
{
	int const n = bust_settings_window_choices(c->s, m, BUST_DISPLAY_MODES_MAX);
	return n > 1 ? n : 0;
}
static int window_count(bust_option_ctx const *const c)
{
	bust_resolution m[BUST_DISPLAY_MODES_MAX];
	return window_list(c, m);
}
static int window_get(bust_option_ctx const *const c)
{
	bust_resolution m[BUST_DISPLAY_MODES_MAX];
	int const n = window_list(c, m);
	int w = 0, h = 0;
	bust_settings_window_size(c->s, &w, &h);
	for (int i = 0; i < n; i++) {
		if (m[i].width == w && m[i].height == h) {
			return n - 1 - i;
		}
	}
	return n - 1;   /* a size of its own steps from the largest */
}
static void window_set(bust_option_ctx const *const c, int const v)
{
	bust_resolution m[BUST_DISPLAY_MODES_MAX];
	int const n = window_list(c, m);
	bust_settings_set_window_size(c->s, m[n - 1 - v].width, m[n - 1 - v].height);
}
static void window_text(bust_option_ctx const *const c, int const v, char *const out, size_t const n)
{
	bust_resolution m[BUST_DISPLAY_MODES_MAX];
	int w = 0, h = 0;
	if (v < 0) {
		bust_settings_window_size(c->s, &w, &h);
	} else {
		int const count = window_list(c, m);
		w = m[count - 1 - v].width;
		h = m[count - 1 - v].height;
	}
	snprintf(out, n, "%dX%d", w, h);   /* the list stays in two columns at 512 (3840 X 2160 is 1 px too wide for one) */
}

/* OUTPUT RESOLUTION: AUTO (the display's own mode), then the display's sizes, largest first */
static int output_list(bust_option_ctx const *const c, bust_resolution *const m)
{
	m[0] = (bust_resolution){ 0, 0 };
	return 1 + bust_settings_window_choices(c->s, m + 1, BUST_DISPLAY_MODES_MAX);
}
static int output_count(bust_option_ctx const *const c)
{
	bust_resolution m[BUST_DISPLAY_MODES_MAX + 1];
	return output_list(c, m);
}
static int output_get(bust_option_ctx const *const c)
{
	bust_resolution m[BUST_DISPLAY_MODES_MAX + 1];
	int const n = output_list(c, m);
	int w = 0, h = 0;
	bust_settings_output_res(c->s, &w, &h);
	for (int i = 1; i < n; i++) {
		if (m[i].width == w && m[i].height == h) {
			return i;
		}
	}
	return 0;
}
static void output_set(bust_option_ctx const *const c, int const v)
{
	bust_resolution m[BUST_DISPLAY_MODES_MAX + 1];
	output_list(c, m);
	bust_settings_set_output_res(c->s, m[v].width, m[v].height);
}
static void output_text(bust_option_ctx const *const c, int const v, char *const out, size_t const n)
{
	bust_resolution m[BUST_DISPLAY_MODES_MAX + 1];
	int w = 0, h = 0;
	if (v < 0) {
		bust_settings_output_res(c->s, &w, &h);
	} else {
		output_list(c, m);
		w = m[v].width;
		h = m[v].height;
	}
	if (w > 0 && h > 0) {
		snprintf(out, n, "%dX%d", w, h);
	} else {
		put(out, n, "settings.auto");
	}
}

static void aspect_text(bust_option_ctx const *const c, int const v, char *const out, size_t const n)
{
	snprintf(out, n, "%s", bust_display_aspect_names[v < 0 ? bust_settings_display_aspect(c->s) : v]);
}

/* FRAME RATE: the display's rates, MAX last (bust_settings_rate_choices); a stored rate it lacks reads as the one drawn at */
static int rate_count(bust_option_ctx const *const c)
{
	int hz[BUST_RENDER_RATES_MAX];
	return bust_settings_rate_choices(c->s, hz, BUST_RENDER_RATES_MAX);
}
static int rate_get(bust_option_ctx const *const c)
{
	int hz[BUST_RENDER_RATES_MAX];
	int const n = bust_settings_rate_choices(c->s, hz, BUST_RENDER_RATES_MAX), now = bust_settings_render_hz(c->s);
	for (int i = 0; i < n; i++) {
		if (hz[i] == now) {
			return i;
		}
	}
	return 0;
}
static void rate_set(bust_option_ctx const *const c, int const v)
{
	int hz[BUST_RENDER_RATES_MAX];
	bust_settings_rate_choices(c->s, hz, BUST_RENDER_RATES_MAX);
	bust_settings_set_render_rate(c->s, hz[v]);
	/* the lock to the game's own rate, 50 or 60 Hz (lock_rate, not a row of its own) follows the choice: left on, it would
	 * draw at 50 whatever the row said */
	bust_settings_set_lock_rate(c->s, bust_settings_render_rate(c->s) == BUST_RENDER_RATE_ORIGINAL);
}
static void rate_text(bust_option_ctx const *const c, int const v, char *const out, size_t const n)
{
	int hz[BUST_RENDER_RATES_MAX];
	bust_settings_rate_choices(c->s, hz, BUST_RENDER_RATES_MAX);
	int const r = v < 0 ? bust_settings_render_hz(c->s) : hz[v];
	if (r == BUST_RENDER_RATE_MAX) {
		put(out, n, "settings.max");
	} else if (r == BUST_RENDER_RATE_ORIGINAL) {
		snprintf(out, n, "%d (%s)", r, bust_region_is_ntsc() ? bust_text("settings.ntsc") : bust_text("settings.pal"));
	} else {
		snprintf(out, n, "%d", r);
	}
	if (v < 0 && bust_settings_lock_rate(c->s) && r != BUST_RENDER_RATE_ORIGINAL) {   /* the settings file's lock overrides the choice */
		size_t const k = strlen(out);
		snprintf(out + k, n - k, " (LOCKED %d)", BUST_RENDER_RATE_ORIGINAL);
	}
}

/* SORTED, REFINED (the sort with a depth buffer among each dancer's own faces); BUFFER is not offered (a stored or
 * console-set BUFFER shows as it is and steps to these two) */
static int const depth_order[] = { BUST_DEPTH_KIND_SORT, BUST_DEPTH_KIND_REFINED };
static void depth_text(bust_option_ctx const *const c, int const v, char *const out, size_t const n)
{
	int const d = v < 0 ? bust_settings_depth(c->s) : depth_order[v];
	put(out, n, d == BUST_DEPTH_KIND_BUFFER ? "settings.buffer" : d == BUST_DEPTH_KIND_REFINED ? "settings.depth_refined" : "settings.sorted");
}

static int const lighting_order[] = { BUST_LIGHTING_ORIGINAL, BUST_LIGHTING_SOFT, BUST_LIGHTING_OFF };
static int const present_order[] = { BUST_PRESENT_FIT, BUST_PRESENT_STRETCH };

/* CONTROLLER ICONS: AUTO, ORIGINAL, then the manifest's brands */
static char const *brand_key(int const i) { return i == 0 ? BUST_ICON_BRAND_AUTO : i == 1 ? BUST_ICON_BRAND_ORIGINAL : bust_padicons_brand_key(i - 2); }
static int brand_count(bust_option_ctx const *const c) { (void)c; return 2 + bust_padicons_brands(); }
static int brand_get(bust_option_ctx const *const c)
{
	for (int i = 0; i < brand_count(c); i++) {
		if (!strcmp(brand_key(i), bust_settings_icon_brand(c->s))) {
			return i;
		}
	}
	return 0;
}
static void brand_set(bust_option_ctx const *const c, int const v) { bust_settings_set_icon_brand(c->s, brand_key(v)); }
static void brand_text(bust_option_ctx const *const c, int v, char *const out, size_t const n)
{
	v = v < 0 ? brand_get(c) : v;
	snprintf(out, n, "%s", v == 0 ? bust_text("settings.auto") : v == 1 ? bust_text("settings.original") : bust_padicons_brand_name(v - 2));
}

/* ICON LAYOUT: the brand's pads */
static int layout_brand(bust_option_ctx const *const c) { return bust_padicons_brand_find(bust_settings_icon_brand(c->s)); }
static int layout_count(bust_option_ctx const *const c) { return bust_padicons_layouts(layout_brand(c)); }
static int layout_get(bust_option_ctx const *const c)
{
	int const b = layout_brand(c), cur = bust_padicons_resolve_now(c->s).layout;
	for (int i = 0; i < layout_count(c); i++) {
		if (bust_padicons_layout_at(b, i) == cur) {
			return i;
		}
	}
	return 0;
}
static void layout_set(bust_option_ctx const *const c, int const v)
{
	bust_settings_set_icon_layout(c->s, bust_settings_icon_brand(c->s), bust_padicons_layout_key(bust_padicons_layout_at(layout_brand(c), v)));
}
static void layout_text(bust_option_ctx const *const c, int const v, char *const out, size_t const n)
{
	bust_icons_scheme const ic = bust_padicons_resolve_now(c->s);
	if (v < 0 && ic.kind == BUST_ICONS_ORIGINAL) {
		put(out, n, "settings.original");
	} else if (v < 0 && ic.kind == BUST_ICONS_KEYBOARD) {
		put(out, n, "settings.keyboard");
	} else {
		snprintf(out, n, "%s", bust_padicons_layout_name(v < 0 ? ic.layout : bust_padicons_layout_at(layout_brand(c), v)));
	}
}

static int icon_text_get(bust_settings const *const s) { return bust_settings_icon_text(s); }
static void icon_text_set(bust_settings *const s, int const v) { bust_settings_set_icon_text(s, v != 0); }

/* A value with the button's icon before its text (frontend_draw.h BUST_FE_VALUE_ICON). */
static void icon_value(char *const out, size_t const n, int const btn, char const *const text)
{
	if (btn < 0) {
		snprintf(out, n, "%s", text);
	} else {
		snprintf(out, n, "%c%c%s", BUST_FE_VALUE_ICON, 'A' + btn, text);
	}
}

/* CONFIRM BUTTON: the button's icon in the set in force, by the slot's rebind; X (INTERNATIONAL) stacked the list at 512 */
static int const confirm_order[] = { BUST_MENU_CONFIRM_CROSS, BUST_MENU_CONFIRM_CIRCLE };
/* CONFIRM BUTTON under AUTO icons with the keyboard alone: no pad's Cross or Circle to choose between (its keys are its own) */
static bool confirm_moot(bust_settings const *const s)
{
	char const *const brand = bust_settings_icon_brand(s);
	return strcmp(brand, BUST_ICON_BRAND_ORIGINAL) && bust_padicons_brand_find(brand) < 0 && bust_padicons_keyboard_only();
}

static void confirm_text(bust_option_ctx const *const c, int const v, char *const out, size_t const n)
{
	if (v < 0 && confirm_moot(c->s)) {
		snprintf(out, n, "--");
		return;
	}
	bool const jp = (v < 0 ? bust_settings_menu_confirm(c->s) : confirm_order[v]) == BUST_MENU_CONFIRM_CIRCLE;
	icon_value(out, n, bust_padicons_button_of(jp ? BUST_PAD_CIRCLE : BUST_PAD_CROSS, c->rebind),
		jp ? bust_text("settings.japanese") : bust_text("settings.western"));
}

/* a phone held upright has its controller under the picture: AUTO or SHOW, never HIDE */
static bool touch_allows(bust_option_ctx const *const c, int const v)
{
	return v < 2 || !bust_settings_phone(c->s) || bust_settings_orientation(c->s) != BUST_ORIENT_PORTRAIT;
}

/* LANGUAGE: the edition's languages, then Japanese (the port's text, any edition: format/lang.h) */
static bool language_allows(bust_option_ctx const *const c, int const v) { (void)c; return v == BUST_LANG_JAPANESE || bust_region_has_lang(v); }
static void language_text(bust_option_ctx const *const c, int const v, char *const out, size_t const n)
{
	snprintf(out, n, "%s", bust_lang_name(v < 0 ? bust_settings_language(c->s) : v));
}

/* GAME DATA: the edition played; Confirm opens its page (app/packs_page.h) */
static void disc_text(bust_option_ctx const *const c, int const v, char *const out, size_t const n)
{
	(void)c;
	(void)v;
	snprintf(out, n, "%s", bust_region_detected() ? bust_region_name(bust_region_get()) : "-");
}

/* The pad's face buttons: the physical button each of the three has, never one another has (two on one button would make the
 * prompts ambiguous). */
static struct { int phys, btn; char const *text; } const faces[] = {
	{ BUST_PHYS_FACE_BOTTOM, BUST_BTN_BOTTOM, "settings.bottom" }, { BUST_PHYS_FACE_RIGHT, BUST_BTN_RIGHT, "settings.right" },
	{ BUST_PHYS_FACE_LEFT, BUST_BTN_LEFT, "settings.left" }, { BUST_PHYS_FACE_TOP, BUST_BTN_TOP, "settings.top" },
};
static int face_of(int const row) { return row == BUST_SETTING_ROW_FACE_SQUARE ? BUST_FACE_SQUARE : row == BUST_SETTING_ROW_FACE_CIRCLE ? BUST_FACE_CIRCLE : row == BUST_SETTING_ROW_FACE_TRIANGLE ? BUST_FACE_TRIANGLE : -1; }
static int face_get(bust_option_ctx const *const c, int const face)
{
	for (int i = 0; i < BUST_ARRAY_LEN(faces); i++) {
		if (faces[i].phys == c->rebind->pad[face]) {
			return i;
		}
	}
	return -1;
}
static bool face_allows(bust_option_ctx const *const c, int const face, int const v)
{
	for (int i = 0; i < BUST_FACE_COUNT; i++) {
		if (i != face && (c->rebind->pad[i] & faces[v].phys)) {
			return false;
		}
	}
	return true;
}
/* no icon while the touch screen is the device in hand */
static void face_text(bust_option_ctx const *const c, int const face, int v, char *const out, size_t const n)
{
	v = v < 0 ? face_get(c, face) : v;
	if (v < 0) {
		snprintf(out, n, "-");
	} else {
		icon_value(out, n, bust_padicons_scheme()->touch ? -1 : faces[v].btn, bust_text(faces[v].text));
	}
}

static int const on_first[] = { 1, 0 };   /* ON, then OFF */
static int const poses_order[] = { -1, BUST_INTRO_POSES_PAL, BUST_INTRO_POSES_NTSC };   /* AUTO first */
static int tools_get(bust_settings const *const s) { return bust_debug_tools_on(s) ? 1 : 0; }
static int versus_unlock_get(bust_settings const *const s) { return bust_versus_unlocked(s) ? 1 : 0; }
static int error_line_get(bust_settings const *const s) { return bust_error_line_on(s) ? 1 : 0; }

/* ── The table ────────────────────────────────────────────────────────────── */

/* A setting with a getter and a setter is `count` values, stored as `order` says (NULL: as they are numbered), shown by
 * `texts`; the functions beside them serve the rows whose list, value or text depends on the rest. */
typedef struct {
	int count;
	bool number;   /* any number: no list of values */
	int (*sget)(bust_settings const *s);
	void (*sset)(bust_settings *s, int v);
	char const *const *texts;
	int const *order;
	bool (*allows)(bust_option_ctx const *c, int v);
	int (*count_of)(bust_option_ctx const *c);
	int (*get)(bust_option_ctx const *c);
	void (*set)(bust_option_ctx const *c, int v);
	void (*text)(bust_option_ctx const *c, int v, char *out, size_t n);   /* v < 0: the value in force */
} option;

#define TEXTS(...) (char const *const[]){ __VA_ARGS__ }
static char const *const off_on[] = { "settings.off", "settings.on" };
#define SWITCH(name) { .count = 2, .sget = bust_settings_##name, .sset = bust_settings_set_##name, .texts = off_on }
#define VALUES(n, name, ...) { .count = (n), .sget = bust_settings_##name, .sset = bust_settings_set_##name, .texts = TEXTS(__VA_ARGS__) }

static option const options[BUST_SETTING_ROW_COUNT] = {
	[BUST_SETTING_ROW_PRESET] = { .count = BUST_ARRAY_LEN(preset_order), .sget = bust_settings_preset, .order = preset_order, .allows = preset_allows, .set = preset_set,
		.texts = TEXTS("settings.ps1_original", "settings.ps1_custom", "settings.performance", "settings.enhanced", "settings.custom") },
	[BUST_SETTING_ROW_WINDOW_TYPE] = VALUES(BUST_WINDOW_TYPE_COUNT, window_type, "settings.windowed", "settings.borderless", "settings.fullscreen"),
	[BUST_SETTING_ROW_WINDOW_RES] = { .count_of = window_count, .get = window_get, .set = window_set, .text = window_text },
	[BUST_SETTING_ROW_DISPLAY_ASPECT] = { .count = BUST_DISPLAY_ASPECT_COUNT, .sget = bust_settings_display_aspect, .sset = bust_settings_set_display_aspect, .text = aspect_text },
	[BUST_SETTING_ROW_FRAME_RATE] = { .count_of = rate_count, .get = rate_get, .set = rate_set, .text = rate_text },
	[BUST_SETTING_ROW_VSYNC] = SWITCH(vsync),
	[BUST_SETTING_ROW_RESOLUTION] = { .count_of = res_count, .get = res_get, .set = res_set, .text = res_text },
	[BUST_SETTING_ROW_ASPECT] = VALUES(2, aspect, "settings.widescreen", "settings.4_3_original"),
	[BUST_SETTING_ROW_RENDERER] = { .count = BUST_ARRAY_LEN(renderer_order), .sget = bust_settings_renderer, .sset = bust_settings_set_renderer, .order = renderer_order,
		.allows = renderer_allows, .texts = TEXTS("settings.software", "settings.opengl", "settings.vulkan") },
	[BUST_SETTING_ROW_FILTER] = VALUES(2, filter, "settings.nearest", "settings.linear"),
	[BUST_SETTING_ROW_PRESENT] = { .count = 2, .sget = bust_settings_present_mode, .sset = bust_settings_set_present_mode, .order = present_order,
		.texts = TEXTS("settings.fit", "settings.stretch") },
	[BUST_SETTING_ROW_PROJECTION] = VALUES(2, projection, "settings.ps1_wobble", "settings.precise"),
	[BUST_SETTING_ROW_TEXTURING] = VALUES(2, texturing, "settings.off_ps1", "settings.on"),
	[BUST_SETTING_ROW_DEPTH] = { .count = 2, .sget = bust_settings_depth, .sset = bust_settings_set_depth, .order = depth_order, .text = depth_text },
	[BUST_SETTING_ROW_PS1_COLOUR] = { .count = BUST_COLOUR_COUNT, .get = colour_get, .sset = bust_settings_set_colour_depth, .allows = colour_allows,
		.texts = TEXTS("settings.24_bit", "settings.15_bit_ps1", "settings.16_bit") },
	[BUST_SETTING_ROW_LIGHTING] = { .count = BUST_LIGHTING_COUNT, .sget = bust_settings_lighting, .sset = bust_settings_set_lighting, .order = lighting_order,
		.texts = TEXTS("settings.original", "settings.light_soft", "settings.off") },
	[BUST_SETTING_ROW_FOG] = VALUES(2, fog, "settings.original", "settings.off"),
	[BUST_SETTING_ROW_DITHER] = SWITCH(dither),
	[BUST_SETTING_ROW_TEX_UPSCALE] = { .count = BUST_TEX_UPSCALE_MAX + 1, .sget = bust_settings_tex_upscale, .sset = bust_settings_set_tex_upscale,
		.allows = upscale_allows, .text = upscale_text },
	[BUST_SETTING_ROW_FONT_SMOOTH] = { .count = 3, .sget = bust_settings_font_smooth, .sset = bust_settings_set_font_smooth,
		.texts = TEXTS("settings.auto", "settings.on", "settings.off") },
	[BUST_SETTING_ROW_ICON_SET] = { .count_of = brand_count, .get = brand_get, .set = brand_set, .text = brand_text },
	[BUST_SETTING_ROW_ICON_LAYOUT] = { .count_of = layout_count, .get = layout_get, .set = layout_set, .text = layout_text },
	[BUST_SETTING_ROW_ICON_TEXT] = { .count = 2, .sget = icon_text_get, .sset = icon_text_set, .texts = off_on },
	[BUST_SETTING_ROW_HUD] = SWITCH(show_hud),
	[BUST_SETTING_ROW_SCORE] = SWITCH(show_score),
	[BUST_SETTING_ROW_FPS] = SWITCH(show_fps),
	[BUST_SETTING_ROW_TOUCH] = { .count = 3, .sget = bust_settings_touch_buttons, .sset = bust_settings_set_touch_buttons, .allows = touch_allows,
		.texts = TEXTS("settings.auto", "settings.show", "settings.hide") },
	[BUST_SETTING_ROW_TOUCH_LAYOUT] = { .texts = TEXTS("settings.edit") },   /* actions: their text is what they do */
	[BUST_SETTING_ROW_DISC] = { .text = disc_text },
	[BUST_SETTING_ROW_MENU_CONFIRM] = { .count = 2, .sget = bust_settings_menu_confirm, .sset = bust_settings_set_menu_confirm, .order = confirm_order, .text = confirm_text },
	[BUST_SETTING_ROW_MENU_LETTERING] = VALUES(2, menu_lettering, "settings.original", "settings.custom"),
	[BUST_SETTING_ROW_BG_ACTIVE] = SWITCH(bg_active),
	[BUST_SETTING_ROW_BG_MUTE] = SWITCH(bg_mute),
	[BUST_SETTING_ROW_LOGOS] = SWITCH(show_logos),
	[BUST_SETTING_ROW_INTRO] = SWITCH(show_intro),
	[BUST_SETTING_ROW_ANNOUNCE] = { .count = 2, .sget = bust_settings_announce, .sset = bust_settings_set_announce, .order = on_first },
	[BUST_SETTING_ROW_PROMPTS] = { .count = 2, .sget = bust_settings_show_prompt, .sset = bust_settings_set_show_prompt, .order = on_first },
	[BUST_SETTING_ROW_DIFFICULTY] = { .count = BUST_DIFFICULTY_COUNT, .sget = bust_settings_difficulty, .sset = bust_settings_set_difficulty },
	[BUST_SETTING_ROW_INTRO_POSES] = { .count = 3, .sget = bust_settings_intro_poses_choice, .sset = bust_settings_set_intro_poses, .order = poses_order },
	[BUST_SETTING_ROW_PRESS_EARLY] = { .count = BUST_PRESS_EARLY_MAX + 1, .sget = bust_settings_press_early, .sset = bust_settings_set_press_early },   /* 0 (the original's) .. 5 ticks */
	[BUST_SETTING_ROW_DANCER_ROAM] = { .count = BUST_DANCER_ROAM_MAX + 1, .sget = bust_settings_dancer_roam, .sset = bust_settings_set_dancer_roam },
	[BUST_SETTING_ROW_FEVER_SKIP] = { .count = 2, .sget = bust_settings_fever_skip, .sset = bust_settings_set_fever_skip },
	[BUST_SETTING_ROW_LOSS_COUNTDOWN] = { .count = 2, .sget = bust_settings_loss_countdown, .sset = bust_settings_set_loss_countdown },
	[BUST_SETTING_ROW_ENTERED_STEPS] = { .count = 2, .sget = bust_settings_entered_steps, .sset = bust_settings_set_entered_steps },
	[BUST_SETTING_ROW_ATTACK_BUTTON] = { .count = 2, .sget = bust_settings_attack_button, .sset = bust_settings_set_attack_button },
	[BUST_SETTING_ROW_MUSIC_VOLUME] = { .number = true, .sget = bust_settings_music_volume, .sset = bust_settings_set_music_volume },   /* percent */
	[BUST_SETTING_ROW_SFX_VOLUME] = { .number = true, .sget = bust_settings_sfx_volume, .sset = bust_settings_set_sfx_volume },
	[BUST_SETTING_ROW_BT_DELAY] = { .number = true, .sget = bust_settings_bt_delay, .sset = bust_settings_set_bt_delay },   /* ms */
	[BUST_SETTING_ROW_MONO] = { .count = 2, .sget = bust_settings_mono, .sset = bust_settings_set_mono },
	[BUST_SETTING_ROW_ALT_SONG] = { .count = 2, .sget = bust_settings_alt_song, .sset = bust_settings_set_alt_song },
	/* the DEBUG page's; unset: what is in force (the build's default; the error line as the tools) */
	[BUST_SETTING_ROW_DEBUG_TOOLS] = { .count = 2, .sget = tools_get, .sset = bust_settings_set_debug_tools },
	[BUST_SETTING_ROW_ERROR_LINE] = { .count = 2, .sget = error_line_get, .sset = bust_settings_set_error_line },
	[BUST_SETTING_ROW_DEBUG_TOUCH] = { .count = 2, .sget = bust_settings_debug_touch, .sset = bust_settings_set_debug_touch },
	[BUST_SETTING_ROW_VERSUS_UNLOCK] = { .count = 2, .sget = versus_unlock_get, .sset = bust_settings_set_versus_unlock },
	[BUST_SETTING_ROW_ORIENTATION] = VALUES(BUST_ORIENT_COUNT, orientation, "settings.landscape", "settings.portrait"),
	[BUST_SETTING_ROW_DISPLAY_OUT] = VALUES(BUST_DISPLAY_OUT_COUNT, display_out, "settings.mirror", "settings.extend"),
	[BUST_SETTING_ROW_OUTPUT_RES] = { .count_of = output_count, .get = output_get, .set = output_set, .text = output_text },
	[BUST_SETTING_ROW_LANGUAGE] = { .count = BUST_LANG_CHOICES, .sget = bust_settings_language, .sset = bust_settings_set_language, .allows = language_allows, .text = language_text },
};

bool bust_option_is_number(int const row) { return row >= 0 && options[row].number; }

int bust_option_count(bust_option_ctx const *const c, int const row)
{
	return face_of(row) >= 0 ? BUST_ARRAY_LEN(faces) : options[row].count_of ? options[row].count_of(c) : options[row].count;
}

int bust_option_get(bust_option_ctx const *const c, int const row)
{
	option const *const o = &options[row];
	if (face_of(row) >= 0) {
		return face_get(c, face_of(row));
	}
	if (o->get || !o->sget) {
		return o->get ? o->get(c) : -1;
	}
	int const v = o->sget(c->s);
	if (!o->order) {
		return v;
	}
	for (int i = 0; i < o->count; i++) {
		if (o->order[i] == v) {
			return i;
		}
	}
	return -1;
}

bool bust_option_allows(bust_option_ctx const *const c, int const row, int const v)
{
	if (v < 0 || v >= bust_option_count(c, row)) {
		return false;
	}
	return face_of(row) >= 0 ? face_allows(c, face_of(row), v) : !options[row].allows || options[row].allows(c, v);
}

void bust_option_set(bust_option_ctx const *const c, int const row, int const v)
{
	option const *const o = &options[row];
	if (o->number) {
		o->sset(c->s, v);
		return;
	}
	if (!bust_option_allows(c, row, v)) {
		return;
	}
	if (face_of(row) >= 0) {
		c->rebind->pad[face_of(row)] = faces[v].phys;
	} else if (o->set) {
		o->set(c, v);
	} else {
		o->sset(c->s, o->order ? o->order[v] : v);
	}
}

void bust_option_text(bust_option_ctx const *const c, int const row, int v, char *const out, size_t const n)
{
	option const *const o = &options[row];
	out[0] = 0;
	if (face_of(row) >= 0) {
		face_text(c, face_of(row), v, out, n);
	} else if (bust_option_action(row) >= 0) {   /* the action's keys, up to two */
		bust_input_map const *const map = c->keys ? c->keys : bust_page_values_input();
		for (int i = 0; i < BUST_ACTION_KEYS; i++) {
			int const k = bust_input_map_key(map, bust_option_action(row), i);
			size_t const len = strlen(out);
			if (k != BUST_INPUT_NONE) {
				snprintf(out + len, n - len, "%s%s", len ? " " : "", bust_key_name(k));
			}
		}
		if (!out[0]) {
			snprintf(out, n, "-");
		}
	} else if (o->text) {
		o->text(c, v, out, n);
	} else if (o->texts) {
		v = v < 0 ? bust_option_get(c, row) : v;
		put(out, n, o->texts[v < 0 ? 0 : v]);
	}
}

bool bust_option_step(bust_option_ctx const *const c, int const row, int const dir)
{
	int const n = bust_option_count(c, row);
	char before[64], after[64];
	bust_option_text(c, row, -1, before, sizeof before);
	int v = bust_option_get(c, row);
	v = v < 0 ? 0 : v;
	for (int k = 0; k < n; k++) {
		v = (v + (dir < 0 ? n - 1 : 1)) % n;
		if (bust_option_allows(c, row, v)) {
			bust_option_set(c, row, v);
			break;
		}
	}
	bust_option_text(c, row, -1, after, sizeof after);
	return strcmp(before, after) != 0;
}

/* (the screen drawn without the disc's art has the HUD's font alone) */
void bust_option_plain(char *const v, size_t const n)
{
	if (v[0] != BUST_FE_VALUE_ICON || !v[1]) {
		return;
	}
	static char const *const ps[4] = { "X", "O", "SQ", "TR" };
	int const btn = v[1] - 'A';
	bust_icons_scheme const *const ic = bust_padicons_scheme();
	char const *const name = ic->kind == BUST_ICONS_ORIGINAL ? (btn >= 0 && btn < 4 ? ps[btn] : "") : bust_padicons_short(ic->layout, btn);
	char t[64];
	snprintf(t, sizeof t, "%s %s", name, v + 2);
	size_t const k = strlen(t) < n ? strlen(t) : n - 1;
	memcpy(v, t, k);
	v[k] = 0;
}

/* ── When a row is listed, and when it can change ─────────────────────────── */

/* A row the output has no use for: a device's own screen has no window to choose (type, size, shape); a presentation output
 * is always fullscreen, its sizes its own modes whatever their shape. A phone's own screen also draws at its own resolution
 * and freezes in the background, the system's way (bust_settings_phone): those rows come back in a desktop-like window.
 * The keyboard's rows are a desktop's, or with a keyboard connected a phone's or a fixed set's machine's; the controller's
 * need one connected or a touch screen (its buttons are the touch buttons' too). */
bool bust_option_hidden(bust_settings const *const s, int const row)
{
	if (row == BUST_SETTING_ROW_TOUCH_LAYOUT) {
		return !bust_settings_has_touch(s);
	}
	bool const fixed = bust_settings_fixed_set(s);
	if (bust_option_action(row) >= 0) {
		return (bust_settings_mobile(s) || fixed) && !bust_settings_has_keyboard(s);
	}
	/* a machine of one graphics set (settings.h bust_settings_set_fixed_set): of the picture's rows RENDER ASPECT and
	 * DITHERING alone, and the picture's rate; it has no window, and nothing behind the game */
	if (fixed && row <= BUST_SETTING_ROW_FONT_SMOOTH && row != BUST_SETTING_ROW_ASPECT && row != BUST_SETTING_ROW_DITHER
		&& row != BUST_SETTING_ROW_FRAME_RATE) {
		return true;
	}
	if (fixed && (row == BUST_SETTING_ROW_BG_ACTIVE || row == BUST_SETTING_ROW_BG_MUTE)) {
		return true;
	}
	if (row >= BUST_SETTING_ROW_FACE_SQUARE && row <= BUST_SETTING_ROW_FACE_TRIANGLE) {
		return !bust_settings_has_pad(s) && !bust_settings_has_touch(s);
	}
	if (row == BUST_SETTING_ROW_FILTER) {
		return !bust_settings_ps1_look(s);   /* the other types draw at the window's size */
	}
	int const out = bust_settings_output(s);
	if (row == BUST_SETTING_ROW_TOUCH) {
		return out == BUST_OUTPUT_DESKTOP && !bust_settings_has_touch(s);
	}
	if (bust_settings_phone(s) && (row == BUST_SETTING_ROW_BG_ACTIVE || row == BUST_SETTING_ROW_BG_MUTE)) {
		return true;
	}
	/* a phone: of GRAPHICS the RENDERER alone (the graphics type sets the rest), and RENDER RESOLUTION on an external display (EXTEND);
	 * a mobile build has no FIT MODE (always FIT) */
#ifndef BUST_VULKAN
	if (bust_settings_mobile(s) && row == BUST_SETTING_ROW_RENDERER) {
		return true;   /* OpenGL alone: nothing to choose */
	}
#endif
	/* its own screen: the multiples of its resolution, which a GPU renderer draws (the PS1 types keep the console's) */
	if (bust_settings_phone(s) && row == BUST_SETTING_ROW_RESOLUTION && out != BUST_OUTPUT_PRESENTATION) {
		return bust_settings_ps1_look(s) || !BUST_RENDERER_ON_GPU(bust_settings_renderer(s));
	}
	if (bust_settings_phone(s) && row > BUST_SETTING_ROW_RESOLUTION && row <= BUST_SETTING_ROW_DITHER && row != BUST_SETTING_ROW_PRESENT
		&& row != BUST_SETTING_ROW_RENDERER) {
		return true;
	}
	if (bust_settings_mobile(s) && row == BUST_SETTING_ROW_PRESENT) {
		return true;
	}
	if (bust_settings_mobile(s) && row == BUST_SETTING_ROW_VSYNC) {
		return true;   /* a mobile build always waits for the display */
	}
	/* DISPLAY OUT and its resolution are a phone's on Android (a Presentation); a desktop-like window (DeX, ChromeOS, free-form)
	 * is on the screen it uses already. A mobile build's output size is OUTPUT RESOLUTION's. */
	if (row == BUST_SETTING_ROW_ORIENTATION) {
		return !bust_settings_phone(s);   /* a phone's own screen, either system */
	}
	if (row == BUST_SETTING_ROW_DISPLAY_OUT || row == BUST_SETTING_ROW_OUTPUT_RES) {
		return bust_settings_mobile_os(s) != BUST_OS_ANDROID || !bust_settings_phone(s);
	}
	if (row == BUST_SETTING_ROW_WINDOW_RES && bust_settings_mobile(s)) {
		return true;
	}
	if (out == BUST_OUTPUT_DESKTOP) {
		return false;
	}
	return row == BUST_SETTING_ROW_WINDOW_TYPE || row == BUST_SETTING_ROW_DISPLAY_ASPECT
		|| (row == BUST_SETTING_ROW_WINDOW_RES && out == BUST_OUTPUT_DEVICE);
}

char const *bust_option_limit(bust_option_ctx const *const c, int const row)
{
	if (row == BUST_SETTING_ROW_PS1_COLOUR) {
		return colour_allows(c, BUST_COLOUR_16) ? "COLOUR DEPTH, 16-BIT" : NULL;
	}
	if (row == BUST_SETTING_ROW_FRAME_RATE) {   /* a round is drawn at 30 under the clock in force */
		return bust_settings_round_slowed(c->s) ? "FRAME RATE, SLOW ROUND" : NULL;
	}
	return row == BUST_SETTING_ROW_TEX_UPSCALE && bust_settings_weak_gpu(c->s) ? "UPSCALING, SLOW GPU" : NULL;
}

/* The advanced graphics rows: the ORIGINAL (PS1) graphics type (as staged) locks them. WINDOW RESOLUTION and DISPLAY
 * ASPECT are the desktop's under BORDERLESS. */
char const *bust_option_lock(bust_option_ctx const *const c, int const row)
{
	bust_settings const *const s = c->s;
	switch (row) {
	case BUST_SETTING_ROW_BG_MUTE:   /* a frozen game is silent anyway */
		return bust_settings_bg_active(s) ? NULL : "background";
	case BUST_SETTING_ROW_DISPLAY_OUT:
		return bust_settings_external_count(c->live) > 0 ? NULL : "no_display";
	case BUST_SETTING_ROW_OUTPUT_RES: {   /* the external display's modes, once EXTEND is applied and shown there */
		bust_resolution m[BUST_DISPLAY_MODES_MAX];
		return bust_settings_output(c->live) == BUST_OUTPUT_PRESENTATION && bust_settings_extend(c->live)
			&& bust_settings_window_choices(s, m, BUST_DISPLAY_MODES_MAX) >= 1 ? NULL : "extend";
	}
	case BUST_SETTING_ROW_VSYNC:   /* UNLIMITED does not wait for the display */
		return bust_settings_render_hz(s) == BUST_RENDER_RATE_MAX ? "unlimited" : NULL;
	case BUST_SETTING_ROW_ICON_LAYOUT:
	case BUST_SETTING_ROW_ICON_TEXT: {
		/* AUTO's layout is the pad in hand's (locked); ORIGINAL has neither; a brand of one layout has nothing to choose */
		char const *const brand = bust_settings_icon_brand(s);
		if (!strcmp(brand, BUST_ICON_BRAND_ORIGINAL)) {
			return "icons_original";
		}
		if (row == BUST_SETTING_ROW_ICON_TEXT) {
			return NULL;
		}
		int const b = bust_padicons_brand_find(brand);
		return b < 0 ? "icons_auto" : bust_padicons_layouts(b) < 2 ? "one_choice" : NULL;
	}
	case BUST_SETTING_ROW_MENU_CONFIRM:
		return confirm_moot(s) ? "keyboard_only" : NULL;
	case BUST_SETTING_ROW_FRAME_RATE: {
		int hz[BUST_RENDER_RATES_MAX];
		return bust_settings_rate_choices(s, hz, BUST_RENDER_RATES_MAX) < 2 ? "one_choice" : NULL;
	}
	case BUST_SETTING_ROW_WINDOW_RES:
	case BUST_SETTING_ROW_DISPLAY_ASPECT:   /* the desktop's under BORDERLESS */
		return bust_settings_window_type(s) == BUST_WINDOW_TYPE_BORDERLESS ? "borderless" : NULL;
	default:
		break;
	}
	if (row == BUST_SETTING_ROW_RENDERER && bust_settings_mobile(s)) {
		return NULL;   /* OPENGL or VULKAN under any graphics type */
	}
	/* PS1 (CUSTOM): the renderer and the 4:3 picture stay, the other rows are the player's. PS1 (ORIGINAL) has them all but
	 * FIT MODE, which is how the picture sits in the window */
	int const preset = bust_settings_preset(s);
	if (preset == BUST_PRESET_PS1_CUSTOM) {
		return row == BUST_SETTING_ROW_RENDERER || row == BUST_SETTING_ROW_ASPECT ? "graphics_type" : NULL;
	}
	return preset == BUST_PRESET_ORIGINAL && row >= BUST_SETTING_ROW_RESOLUTION && row <= BUST_SETTING_ROW_FOG
		&& row != BUST_SETTING_ROW_PRESENT ? "graphics_type" : NULL;
}
