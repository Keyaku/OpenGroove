/* test_settings_page.c — the SYSTEM and CONTROLS pages (app/option_page.h): what they list, their navigation, the staged and
 * the immediate changes, the questions, the reset. */
#include <stdio.h>
#include <string.h>

#include "../src/app/battle.h"
#include "../src/app/option_page.h"
#include "../src/app/page_values.h"
#include "../src/app/settings_console.h"
#include "../src/format/lang.h"

static int failures;

/* A page's rows for given settings, every tab's: a heading's or a tab's row is -1, an action's OTHER. */
typedef struct { int row; char const *heading; } entry;
enum { OTHER = BUST_SETTING_ROW_COUNT };
static int entries(bust_settings *const s, char const *const page, entry const **const out)
{
	static bust_page_row rows[BUST_PAGE_ROWS];
	static entry e[BUST_PAGE_ROWS];
	static bust_rebind rebind;
	bust_rebind_default(&rebind);
	bust_option_ctx const c = { s, s, NULL, &rebind, NULL };
	bust_page_ctx const ctx = { false };
	char title[BUST_PAGE_TEXT];
	int const n = bust_option_page_rows(page, &c, &ctx, rows, title, (int)sizeof title);
	int k = 0;
	for (int i = 0; i < n; i++) {
		bool const head = rows[i].kind == BUST_PAGE_HEADER || rows[i].kind == BUST_PAGE_TAB;
		k -= head && k > 0 && e[k - 1].row < 0;   /* a tab without rows is not shown */
		if (!head || rows[i].label[0]) {
			e[k++] = (entry){ head ? -1 : rows[i].setting >= 0 ? rows[i].setting : OTHER, rows[i].label };
		}
	}
	*out = e;
	return k;
}

static void open_page(bust_option_page *const pg, char const *const name, bust_settings *const s)
{
	bust_page_values_set_settings(s);
	bust_option_page_open(pg, name, NULL, NULL);
}

/* The open page's row of setting `row`, its tab opened; -1 none. */
static int find(bust_option_page *const pg, int const row)
{
	int const was = pg->tab;
	bust_option_page_refresh(pg);
	for (int t = 0; t < (pg->tab_count > 0 ? pg->tab_count : 1); t++) {
		bust_option_page_tab(pg, (was + t) % (pg->tab_count > 0 ? pg->tab_count : 1));
		for (int i = 0; i < pg->count; i++) {
			if (pg->rows[i].setting == row) {
				return i;
			}
		}
	}
	bust_option_page_tab(pg, was);
	return -1;
}

static int cur(bust_option_page const *const pg) { return pg->rows[pg->cursor].setting; }
static void at_row(bust_option_page *const pg, int const row) { pg->cursor = find(pg, row); }

/* The row can be changed (a locked one only takes the cursor). */
static bool unlocked(bust_option_page *const pg, int const row)
{
	int const i = find(pg, row);
	return i >= 0 && pg->rows[i].enabled;
}

/* KEEP THESE SETTINGS? answered KEEP, when a change asked it. */
static void keep(bust_option_page *sc, bust_settings *const s)
{
	if (!sc->asking || sc->ask_kind != BUST_PAGE_ASK_KEEP) {
		return;
	}
	bust_settings_set_active_renderer(s, bust_settings_renderer(s));
	sc->sub = 1;
	bust_option_page_input(sc, BUST_PAD_CROSS, NULL, 0);
}

/* APPLY, and KEEP THESE SETTINGS? answered KEEP when it asks. */
static void apply_yes(bust_option_page *sc, bust_settings *const s)
{
	bust_option_page_input(sc, BUST_PAD_START, NULL, 0);
	keep(sc, s);
}

/* Leaves, discarding any change (APPLY CHANGES? DISCARD). */
static void discard(bust_option_page *sc)
{
	bust_option_page_input(sc, BUST_PAD_BACK, NULL, 0);
	if (sc->asking) {
		sc->sub = BUST_PAGE_LEAVE_DISCARD; bust_option_page_input(sc, BUST_PAD_CROSS, NULL, 0);
	}
}

/* Whether a page's entries hold the row. */
static bool has_row(entry const *const entries, int const count, int const row)
{
	bool found = false;
	for (int i = 0; i < count; i++) {
		found |= entries[i].row == row;
	}
	return found;
}

#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

int main(void)
{
	bust_settings *const s = bust_settings_create();
	bust_option_page sc;
	memset(&sc, 0, sizeof(sc));
	open_page(&sc, "system", s);
	entry const *e;
	int n;

	/* A device's screen hides the window rows; a presentation output keeps WINDOW RESOLUTION. */
	{
		bust_settings *d = bust_settings_create();
		entry const *de;
		int has[3];
		for (int out = BUST_OUTPUT_DESKTOP; out <= BUST_OUTPUT_PRESENTATION; out++) {
			bust_settings_set_output(d, out);
			int const dn = entries(d, "system", &de);
			memset(has, 0, sizeof has);
			for (int i = 0; i < dn; i++) {
				if (de[i].row == BUST_SETTING_ROW_WINDOW_TYPE) {
					has[0] = 1;
				}
				if (de[i].row == BUST_SETTING_ROW_WINDOW_RES) {
					has[1] = 1;
				}
				if (de[i].row == BUST_SETTING_ROW_DISPLAY_ASPECT) {
					has[2] = 1;
				}
			}
			int const want_res = out != BUST_OUTPUT_DEVICE, want_rest = out == BUST_OUTPUT_DESKTOP;
			CHECK(has[0] == want_rest && has[1] == want_res && has[2] == want_rest, "output %d: window rows %d %d %d", out, has[0], has[1], has[2]);
		}
		bust_settings_destroy(d);
	}
	/* A phone's own screen: no RENDER RESOLUTION, no BACKGROUND (heading and rows), OUTPUT RESOLUTION for WINDOW RESOLUTION
	 * and ANDROID SETTINGS last; OpenGL, the screen's resolution, frozen in the background whatever is stored. A desktop-like
	 * window lists RENDER RESOLUTION and BACKGROUND again; iOS has no rows of its own (no heading); a desktop none. */
	{
		bust_settings *d = bust_settings_create();
		entry const *de;
		bust_settings_set_renderer(d, BUST_RENDERER_SOFTWARE);
		bust_settings_set_bg_active(d, 1);
		bust_settings_set_output(d, BUST_OUTPUT_DEVICE);
		for (int k = 0; k < 4; k++) {
			int const os = k == 0 ? BUST_OS_ANDROID : k == 1 ? BUST_OS_ANDROID : k == 2 ? BUST_OS_IOS : 0;
			bool const desk = k == 1;
			bust_settings_set_device(d, os, desk);
			int dn = entries(d, "system", &de);
			int res = 0, bg = 0, bghead = 0, out = 0, win = 0, android = -1, last_head = -1;
			for (int i = 0; i < dn; i++) {
				if (de[i].row == BUST_SETTING_ROW_RESOLUTION) {
					res = 1;
				}
				if (de[i].row == BUST_SETTING_ROW_BG_ACTIVE || de[i].row == BUST_SETTING_ROW_BG_MUTE) {
					bg++;
				}
				if (de[i].row < 0 && !strcmp(de[i].heading, "BACKGROUND")) {
					bghead = 1;
				}
				if (de[i].row == BUST_SETTING_ROW_DISPLAY_OUT || de[i].row == BUST_SETTING_ROW_OUTPUT_RES) {
					out++;
				}
				if (de[i].row == BUST_SETTING_ROW_WINDOW_RES) {
					win = 1;
				}
				if (de[i].row < 0) {
					last_head = i;
				}
				if (de[i].row < 0 && (!strcmp(de[i].heading, "ANDROID SETTINGS") || !strcmp(de[i].heading, "IOS SETTINGS"))) {
					android = i;
				}
			}
			bool const phone = os && !desk;
			int adv = 0, vsync = 0;
			for (int i = 0; i < dn; i++) {
				if (de[i].row < 0 && !strcmp(de[i].heading, "GRAPHICS")) {
					adv = 1;
				}
				if (de[i].row == BUST_SETTING_ROW_VSYNC) {
					vsync = 1;
				}
			}
			/* RENDER RESOLUTION everywhere: a phone's own screen offers the multiples of its resolution */
			CHECK(res == 1 && bg == (phone ? 0 : 2) && bghead == !phone, "device %d: RENDER RESOLUTION %d, BACKGROUND rows %d heading %d", k, res, bg, bghead);
#ifdef BUST_VULKAN
			int const mobile_rend = 1;   /* the RENDERER row: OpenGL or Vulkan */
#else
			int const mobile_rend = 0;
#endif
			int const phone_adv = 3 + mobile_rend;   /* RENDER RESOLUTION, TEXTURE UPSCALING, FONT SMOOTHING, and the RENDERER row */
			int rend = 0, adv_rows = 0, in_adv = 0;
			for (int i = 0; i < dn; i++) {
				if (de[i].row < 0) {
					in_adv = !strcmp(de[i].heading, "GRAPHICS");
				} else {
					adv_rows += in_adv;
				}
				if (de[i].row == BUST_SETTING_ROW_RENDERER) {
					rend = 1;
				}
			}
			CHECK(adv == 1 && (!phone || adv_rows == phone_adv) && vsync == !os && (bust_settings_vsync(d) == 1 || !os),
				"device %d: GRAPHICS %d (%d rows), VSYNC %d", k, adv, adv_rows, vsync);
			CHECK(rend == (os ? mobile_rend : 1), "device %d: RENDERER listed %d", k, rend);
#ifdef BUST_VULKAN
			/* a mobile build's own renderer: Vulkan on Android until OpenGL is chosen, OpenGL on iOS (MoltenVK there) until Vulkan is */
			if (os) {
				bust_settings *const fresh = bust_settings_create();   /* no choice made yet */
				bust_settings_set_device(fresh, os, desk);
				CHECK(bust_settings_renderer(fresh) == (os == BUST_OS_IOS ? BUST_RENDERER_GL : BUST_RENDERER_VULKAN), "device %d: the renderer by default %d", k,
					bust_settings_renderer(fresh));
				bust_settings_set_renderer(fresh, os == BUST_OS_IOS ? BUST_RENDERER_VULKAN : BUST_RENDERER_GL);
				CHECK(bust_settings_renderer(fresh) == (os == BUST_OS_IOS ? BUST_RENDERER_VULKAN : BUST_RENDERER_GL), "device %d: the other one chosen", k);
				bust_settings_destroy(fresh);
			}
#endif
			if (os) {   /* a mobile build's renderer: Vulkan first, OpenGL the other choice, never the software one, apart from the graphics types */
				int const r0 = bust_settings_renderer(d);
#ifdef BUST_VULKAN
				CHECK(r0 == BUST_RENDERER_VULKAN, "device %d: starts on Vulkan (%d)", k, r0);
				bust_settings_set_renderer(d, BUST_RENDERER_SOFTWARE);
				CHECK(bust_settings_renderer(d) == BUST_RENDERER_VULKAN, "device %d: no software renderer", k);
				bust_settings_set_renderer(d, BUST_RENDERER_GL);
				CHECK(bust_settings_renderer(d) == BUST_RENDERER_GL, "device %d: OpenGL chosen", k);
				int const pr = bust_settings_preset(d);
				bust_settings_set_preset(d, pr == BUST_PRESET_ORIGINAL ? BUST_PRESET_PERFORMANCE : BUST_PRESET_ORIGINAL);
				CHECK(bust_settings_renderer(d) == BUST_RENDERER_GL, "device %d: a graphics type leaves the renderer", k);
				bust_settings_set_renderer(d, BUST_RENDERER_VULKAN);
				CHECK(bust_settings_renderer(d) == BUST_RENDERER_VULKAN && bust_settings_preset(d) != BUST_PRESET_CUSTOM,
					"device %d: Vulkan chosen under a graphics type", k);
				bust_settings_set_preset(d, pr);
#else
				CHECK(r0 == BUST_RENDERER_GL, "device %d: OpenGL (%d)", k, r0);
#endif
			}
			int rates[BUST_RENDER_RATES_MAX], nr = bust_settings_rate_choices(d, rates, BUST_RENDER_RATES_MAX), max = 0;
			for (int i = 0; i < nr; i++) {
				max |= rates[i] == BUST_RENDER_RATE_MAX;
			}
			CHECK(max == !os, "device %d: MAX offered %d", k, max);
			int orient = 0;
			for (int i = 0; i < dn; i++) {
				orient += de[i].row == BUST_SETTING_ROW_ORIENTATION;
			}
			/* ORIENTATION on a phone's own screen, either system; the heading where the system has a row */
			CHECK(orient == (phone ? 1 : 0), "device %d: ORIENTATION listed %d", k, orient);
			CHECK(out == (os == BUST_OS_ANDROID && phone ? 2 : 0) && (android >= 0) == (os && phone) && (android < 0 || android == last_head),
				"device %d: the system's rows %d under heading %d (last %d)", k, out, android, last_head);
			CHECK(win == 0 || !os, "device %d: a mobile build lists no WINDOW RESOLUTION", k);
#ifdef BUST_VULKAN
			int const mobile_first = BUST_RENDERER_VULKAN;
#else
			int const mobile_first = BUST_RENDERER_GL;
#endif
			CHECK(bust_settings_renderer(d) == (os ? mobile_first : BUST_RENDERER_SOFTWARE), "device %d: renderer %d", k, bust_settings_renderer(d));
			CHECK(bust_settings_bg_active(d) == !phone, "device %d: ACTIVE IN BACKGROUND %d", k, bust_settings_bg_active(d));
			CHECK(!phone || bust_settings_drawn_render_scale(d) == BUST_RENDER_SCALE_MATCH, "device %d: the screen's resolution", k);
		}
		/* a phone: PS1 (CUSTOM) becomes PS1 (ORIGINAL), drawn at its own scale (not the screen's); PERFORMANCE and ENHANCED
		 * match the screen; no FIT MODE (always FIT) */
		bust_settings_set_device(d, 0, false);
		bust_settings_set_preset(d, BUST_PRESET_PS1_CUSTOM);
		bust_settings_set_device(d, BUST_OS_ANDROID, false);
		CHECK(bust_settings_preset(d) == BUST_PRESET_ORIGINAL, "phone: PS1 (CUSTOM) -> %d", bust_settings_preset(d));
		CHECK(bust_settings_drawn_render_scale(d) == 1, "phone: PS1 (ORIGINAL) at its own scale (%d)", bust_settings_drawn_render_scale(d));
		{
			int dn = entries(d, "system", &de), fit = 0;
			for (int i = 0; i < dn; i++) {
				fit |= de[i].row == BUST_SETTING_ROW_PRESENT;
			}
			CHECK(!fit && bust_settings_present_mode(d) == BUST_PRESENT_FIT, "phone, PS1: no FIT MODE, FIT");
			bust_settings_set_preset(d, BUST_PRESET_PERFORMANCE);
			CHECK(bust_settings_drawn_render_scale(d) == BUST_RENDER_SCALE_MATCH, "phone, PERFORMANCE: the screen's resolution");
			bust_settings_set_preset(d, BUST_PRESET_ENHANCED);
			dn = entries(d, "system", &de);
			fit = 0;
			for (int i = 0; i < dn; i++) {
				fit |= de[i].row == BUST_SETTING_ROW_PRESENT;
			}
			CHECK(!fit && bust_settings_drawn_render_scale(d) == BUST_RENDER_SCALE_MATCH, "phone, ENHANCED: no FIT MODE (%d), the screen's resolution", fit);
			{   /* the multiples of the screen's resolution: stored, drawn under a GPU renderer, not under the PS1 types */
				int w1 = 0, h1 = 0, w2 = 0, h2 = 0, w3 = 0, h3 = 0, wa = 0, ha = 0;
				CHECK(bust_settings_match_times(d) == BUST_MATCH_AUTO, "phone: AUTO by default (%d)", bust_settings_match_times(d));
				bust_settings_resolution(d, &wa, &ha);
				bust_settings_set_match_times(d, 1);
				bust_settings_resolution(d, &w1, &h1);
				{   /* AUTO: toward 1440 lines, never under the screen's nor over twice it */
					int const want = h1 * 2 < BUST_MATCH_AUTO_LINES ? h1 * 2 : h1 > BUST_MATCH_AUTO_LINES ? h1 : BUST_MATCH_AUTO_LINES;
					CHECK(ha == want && bust_settings_match_lines(h1, BUST_MATCH_AUTO) == want, "phone: AUTO draws %d lines over %d (want %d)", ha, h1, want);
					CHECK(bust_settings_match_lines(720, BUST_MATCH_AUTO) == 1440 && bust_settings_match_lines(1080, BUST_MATCH_AUTO) == 1440
						&& bust_settings_match_lines(1440, BUST_MATCH_AUTO) == 1440 && bust_settings_match_lines(600, BUST_MATCH_AUTO) == 1200
						&& bust_settings_match_lines(1600, BUST_MATCH_AUTO) == 1600, "AUTO's lines: 720 1080 1440 600 1600 screens");
				}
				bust_settings_set_match_times(d, 2);
				bust_settings_resolution(d, &w2, &h2);
				bust_settings_set_match_times(d, BUST_MATCH_TIMES_MAX + 1);   /* refused */
				CHECK(w2 == w1 * 2 && h2 == h1 * 2 && bust_settings_match_times(d) == 2, "phone: MATCH 2X draws %dx%d over %dx%d", w2, h2, w1, h1);
				bust_settings_set_preset(d, BUST_PRESET_ORIGINAL);
				CHECK(bust_settings_drawn_match_times(d) == 1 && bust_settings_match_times(d) == 2, "phone, PS1: the console's picture, the multiple kept");
				bust_settings_set_preset(d, BUST_PRESET_ENHANCED);
				bust_settings_set_match_times(d, 1);
				bust_settings_resolution(d, &w3, &h3);
				CHECK(w3 == w1 && h3 == h1, "phone: MATCH again (%dx%d)", w3, h3);
			}
		}
		/* EXTEND on an external display lists RENDER RESOLUTION again and unlocks DISPLAY OUT */
		bust_settings_set_device(d, BUST_OS_ANDROID, false);
		bust_display_mode const tv = { 1920, 1080, 60 };
		bust_settings_set_external(d, &tv, 1);
		bust_settings_set_display_out(d, BUST_DISPLAY_OUT_EXTEND);
		bust_settings_set_output(d, BUST_OUTPUT_PRESENTATION);
		int dn = entries(d, "system", &de), res = 0;
		for (int i = 0; i < dn; i++) {
			res |= de[i].row == BUST_SETTING_ROW_RESOLUTION;
		}
		CHECK(res && bust_settings_extend(d), "EXTEND: RENDER RESOLUTION listed (%d), extend %d", res, bust_settings_extend(d));
		bust_settings_destroy(d);
	}
	n = entries(s, "system", &e);

	/* The page's headings, in order; the cursor skips them. */
	static char const *const heads[] = { "DISPLAY", "GRAPHICS", "INTERFACE", "BACKGROUND", "STARTUP", "GAME DATA" };
	int hk = 0;
	for (int i = 0; i < n; i++) {
		if (e[i].row < 0) {
			CHECK(hk < 6 && !strcmp(e[i].heading, heads[hk]), "heading %d is %s", hk, e[i].heading); hk++;
		}
	}
	CHECK(hk == 6, "six headings (%d)", hk);
	CHECK(cur(&sc) == BUST_SETTING_ROW_PRESET && sc.tab_count == 4, "the cursor starts on GRAPHICS TYPE, DISPLAY's first row, of four tabs (%d)", sc.tab_count);
	bust_option_page_input(&sc, BUST_PAD_UP, NULL, 0);
	CHECK(cur(&sc) < 0 && !strcmp(sc.rows[sc.cursor].action, "reset"), "up from the top wraps to the last row, the reset (BACK is the bar's)");
	bust_option_page_input(&sc, BUST_PAD_DOWN, NULL, 0);
	CHECK(cur(&sc) == BUST_SETTING_ROW_PRESET, "and back");
	CHECK(!bust_option_page_point(&sc, n), "past the rows: not a row a click confirms");
	CHECK(cur(&sc) == BUST_SETTING_ROW_PRESET, "past the rows the pointer takes nothing");
	bust_option_page_input(&sc, BUST_PAD_BACK, NULL, 0);
	CHECK(!sc.open && sc.cue == bust_fe_leave_cue() && sc.cue == BUST_FE_CUE_BACK, "BACK leaves with the back sound");
	open_page(&sc, "system", s);
	/* a sound only for what changed: the cursor moving, a value switching */
	bust_option_page_input(&sc, BUST_PAD_DOWN, NULL, 0);
	CHECK(sc.cue == BUST_FE_SEL_CUE_MOVE, "a cursor move sounds");
	open_page(&sc, "controls", s);
	at_row(&sc, BUST_SETTING_ROW_KEY_UP);
	bust_option_page_input(&sc, BUST_PAD_LEFT, NULL, 0);
	CHECK(sc.cue == 0, "left on a row that does not change is silent");
	bust_option_page_input(&sc, BUST_PAD_CROSS, NULL, 0);
	CHECK(sc.key_capture >= 0 && sc.cue == BUST_FE_SEL_CUE_MOVE, "confirm on a key row starts the capture with the step's sound");
	sc.key_capture = -1;
	sc.cue = 0;
	bust_option_page_choose(&sc, sc.cursor, 1);
	CHECK(sc.key_capture >= 0 && sc.key_place == 1 && sc.cue == BUST_FE_SEL_CUE_MOVE, "a click on a key's place: the step's sound too");
	sc.key_capture = -1;
	open_page(&sc, "system", s);
	at_row(&sc, BUST_SETTING_ROW_PRESET);
	bust_option_page_input(&sc, BUST_PAD_CROSS, NULL, 0);
	CHECK(sc.cue == BUST_FE_SEL_CUE_MOVE && (bust_option_page_pending(&sc) || sc.asking), "confirm on a value row takes its next value, with the step's sound");
	for (int t = 0; t < 8; t++) {
		keep(&sc, s); bust_option_page_input(&sc, BUST_PAD_CROSS, NULL, 0);
	}
	CHECK(sc.cue == BUST_FE_SEL_CUE_MOVE, "confirm keeps cycling past the last value (wraps)");
	keep(&sc, s);
	discard(&sc);
	open_page(&sc, "system", s);
	at_row(&sc, BUST_SETTING_ROW_FPS);
	bust_option_page_input(&sc, BUST_PAD_DOWN, NULL, 0);
	CHECK(cur(&sc) == BUST_SETTING_ROW_BG_ACTIVE, "down skips the BACKGROUND heading");
	CHECK(!bust_option_page_point(&sc, sc.cursor - 1) && bust_option_page_point(&sc, sc.cursor), "a heading is no row a click confirms, a value row is");
	CHECK(cur(&sc) == BUST_SETTING_ROW_BG_ACTIVE, "pointing at a heading does nothing");

	/* Left and right change the row's staged value; nothing reaches the settings before APPLY. */
	/* LANGUAGE steps through the disc's five languages and Japanese (the port's text) both ways and wraps */
	at_row(&sc, BUST_SETTING_ROW_LANGUAGE);
	bust_option_page_input(&sc, BUST_PAD_RIGHT, NULL, 0);
	CHECK(bust_settings_language(sc.staging.staged) == 1 && bust_settings_language(s) == 0, "right on LANGUAGE stages FRANCAIS, the settings keep ENGLISH");
	bust_option_page_input(&sc, BUST_PAD_LEFT, NULL, 0);
	bust_option_page_input(&sc, BUST_PAD_LEFT, NULL, 0);
	CHECK(bust_settings_language(sc.staging.staged) == BUST_LANG_JAPANESE, "left from ENGLISH wraps to the last (Japanese)");
	bust_option_page_input(&sc, BUST_PAD_LEFT, NULL, 0);
	CHECK(bust_settings_language(sc.staging.staged) == BUST_LANGS - 1, "then ESPANOL");
	bust_option_page_input(&sc, BUST_PAD_RIGHT, NULL, 0);
	bust_option_page_input(&sc, BUST_PAD_RIGHT, NULL, 0);
	CHECK(bust_settings_language(sc.staging.staged) == 0, "right from the last wraps to ENGLISH");
	/* the software renderer offers 1X and 2X only */
	bust_settings_set_render_scale(s, 1);
	open_page(&sc, "system", s);
	at_row(&sc, BUST_SETTING_ROW_RESOLUTION);
	bust_option_page_input(&sc, BUST_PAD_RIGHT, NULL, 0);
	bust_option_page_input(&sc, BUST_PAD_RIGHT, NULL, 0);
	CHECK(bust_settings_render_scale(s) == 1, "software: 1X, 2X, back to 1X (%d)", bust_settings_render_scale(s));
	discard(&sc);
	bust_settings_set_renderer(s, BUST_RENDERER_GL);   /* the rest steps past 2X */
	bust_settings_set_active_renderer(s, BUST_RENDERER_GL);
	open_page(&sc, "system", s);
	at_row(&sc, BUST_SETTING_ROW_RESOLUTION);
	int const k0 = bust_settings_render_scale(s);

	/* The render scale is staged: the settings keep theirs until APPLY. */
	bust_option_page_input(&sc, BUST_PAD_RIGHT, NULL, 0);
	CHECK(bust_settings_render_scale(sc.staging.staged) == k0 + 1 && bust_settings_render_scale(s) == k0 && !sc.asking,
		"right stages a higher render scale, the settings keep theirs, no question (%d -> %d)", k0, bust_settings_render_scale(sc.staging.staged));
	CHECK(bust_option_page_pending(&sc), "a changed picture offers APPLY");
	bust_option_page_input(&sc, BUST_PAD_LEFT, NULL, 0);
	CHECK(!bust_option_page_pending(&sc), "back where it started: no APPLY");

	/* APPLY CHANGES?: leaving with a change asks, APPLY first; CANCEL (or BACK) stays on the changed page, DISCARD puts it
	 * back and leaves, APPLY applies and leaves. */
	bust_option_page_input(&sc, BUST_PAD_RIGHT, NULL, 0);
	bust_option_page_input(&sc, BUST_PAD_BACK, NULL, 0);
	CHECK(sc.asking && sc.ask_kind == BUST_PAGE_ASK_LEAVE && sc.sub == BUST_PAGE_LEAVE_APPLY && sc.open, "BACK with a change asks APPLY CHANGES? (APPLY first)");
	bust_option_page_tick(&sc, 100000);
	CHECK(sc.asking, "no countdown on APPLY CHANGES?");
	bust_option_page_input(&sc, BUST_PAD_BACK, NULL, 0);
	CHECK(!sc.asking && sc.open && bust_settings_render_scale(sc.staging.staged) == k0 + 1, "BACK is CANCEL: it stays, the change kept on the page");
	bust_option_page_input(&sc, BUST_PAD_BACK, NULL, 0);
	bust_option_page_input(&sc, BUST_PAD_UP, NULL, 0);
	CHECK(sc.sub == BUST_PAGE_LEAVE_CANCEL, "Up from APPLY wraps to CANCEL (%d)", sc.sub);
	bust_option_page_input(&sc, BUST_PAD_CROSS, NULL, 0);
	CHECK(!sc.asking && sc.open && bust_settings_render_scale(sc.staging.staged) == k0 + 1, "CANCEL stays");
	bust_option_page_input(&sc, BUST_PAD_BACK, NULL, 0);
	bust_option_page_input(&sc, BUST_PAD_DOWN, NULL, 0);
	bust_option_page_input(&sc, BUST_PAD_CROSS, NULL, 0);
	CHECK(!sc.open && bust_settings_render_scale(s) == k0, "DISCARD puts it back and leaves (%d)", bust_settings_render_scale(s));
	open_page(&sc, "system", s);
	at_row(&sc, BUST_SETTING_ROW_RESOLUTION);
	bust_option_page_input(&sc, BUST_PAD_RIGHT, NULL, 0);
	bust_option_page_input(&sc, BUST_PAD_BACK, NULL, 0);
	bust_option_page_input(&sc, BUST_PAD_CROSS, NULL, 0);
	CHECK(!sc.open && !sc.asking && bust_settings_render_scale(s) == k0 + 1, "APPLY applies and leaves (%d)", bust_settings_render_scale(s));
	bust_settings_set_render_scale(s, k0);
	/* a windowed frame rate cannot lose the picture: APPLY keeps it without a question */
	open_page(&sc, "system", s);
	at_row(&sc, BUST_SETTING_ROW_FRAME_RATE);
	{
		int const hz0 = bust_settings_render_hz(s);
		bust_option_page_input(&sc, BUST_PAD_RIGHT, NULL, 0);
		bust_option_page_input(&sc, BUST_PAD_START, NULL, 0);
		CHECK(!sc.asking && bust_settings_render_hz(s) != hz0 && !bust_option_page_pending(&sc), "a windowed FRAME RATE applies with no question (%d -> %d)", hz0, bust_settings_render_hz(s));
		bust_settings_set_render_rate(s, hz0);
	}
	open_page(&sc, "system", s);
	at_row(&sc, BUST_SETTING_ROW_RESOLUTION);

	/* APPLY (Start, or the last row) keeps such changes without a question: leaving after it does not ask. */
	bust_option_page_input(&sc, BUST_PAD_RIGHT, NULL, 0);
	bust_option_page_input(&sc, BUST_PAD_START, NULL, 0);
	CHECK(!sc.asking && !bust_option_page_pending(&sc) && bust_settings_render_scale(s) == k0 + 1, "APPLY keeps them");
	bust_settings_set_render_scale(s, k0);

	/* A row that can lose the display (here the renderer) is staged, shown, and waits for APPLY (asking at once would hide what was changed); APPLY then asks CONFIRM SETTINGS? with a countdown, NO first; the
	 * countdown starts once the renderer is the one asked for, a long frame counts 100 ms, the end reverts. */
	bust_settings_set_preset(s, BUST_PRESET_CUSTOM);
	open_page(&sc, "system", s);
	at_row(&sc, BUST_SETTING_ROW_RENDERER);
	int const rd0 = bust_settings_renderer(s);
	bust_option_page_input(&sc, BUST_PAD_RIGHT, NULL, 0);
	CHECK(!sc.asking && bust_settings_renderer(s) == rd0 && bust_settings_renderer(sc.staging.staged) != rd0 && bust_option_page_pending(&sc),
		"the renderer is staged, not applied, no question");
	bust_option_page_input(&sc, BUST_PAD_START, NULL, 0);
	CHECK(sc.asking && sc.ask_kind == BUST_PAGE_ASK_KEEP && sc.sub == 0 && bust_settings_renderer(s) != rd0, "APPLY switches it and asks (REVERT first)");
	bust_settings_set_active_renderer(s, rd0);   /* a switch still under way */
	for (int t = 0; t < 50; t++) {
		bust_option_page_tick(&sc, 1000);
	}
	CHECK(sc.asking && sc.ask_ms == BUST_PAGE_KEEP_MS, "no countdown before the renderer is the one asked for (%d)", sc.ask_ms);
	bust_settings_set_active_renderer(s, bust_settings_renderer(s));
	bust_option_page_tick(&sc, 5000);
	bust_option_page_tick(&sc, 5000);
	CHECK(sc.asking && sc.ask_ms == BUST_PAGE_KEEP_MS - 100, "a long frame counts 100 ms (%d)", sc.ask_ms);
	for (int t = 0; t < 100; t++) {
		bust_option_page_tick(&sc, 100);
	}
	CHECK(!sc.asking && bust_settings_renderer(s) == rd0 && bust_settings_renderer(sc.staging.staged) == rd0, "the countdown's end reverts, the staged row too");
	bust_option_page_input(&sc, BUST_PAD_RIGHT, NULL, 0);
	bust_option_page_input(&sc, BUST_PAD_START, NULL, 0);
	bust_option_page_input(&sc, BUST_PAD_DOWN, NULL, 0);
	bust_option_page_input(&sc, BUST_PAD_CROSS, NULL, 0);
	CHECK(!sc.asking && bust_settings_renderer(s) != rd0 && sc.cue == BUST_FE_CUE_SETTINGS_KEPT && !bust_option_page_pending(&sc),
		"YES keeps it, with the level-up cue (%x)", sc.cue);
	bust_option_page_input(&sc, BUST_PAD_LEFT, NULL, 0);
	bust_option_page_input(&sc, BUST_PAD_START, NULL, 0);
	bust_option_page_input(&sc, BUST_PAD_CROSS, NULL, 0);
	CHECK(!sc.asking && bust_settings_renderer(s) != rd0, "REVERT reverts the second switch");
	/* leaving through APPLY CHANGES? with such a change: the keep question first, and KEEP then leaves */
	bust_option_page_input(&sc, BUST_PAD_LEFT, NULL, 0);
	bust_option_page_input(&sc, BUST_PAD_BACK, NULL, 0);
	bust_option_page_input(&sc, BUST_PAD_CROSS, NULL, 0);
	CHECK(sc.asking && sc.ask_kind == BUST_PAGE_ASK_KEEP && sc.open && sc.leave_after, "APPLY on leaving asks KEEP THESE SETTINGS? first");
	bust_settings_set_active_renderer(s, bust_settings_renderer(s));
	bust_option_page_input(&sc, BUST_PAD_DOWN, NULL, 0);
	bust_option_page_input(&sc, BUST_PAD_CROSS, NULL, 0);
	CHECK(!sc.asking && !sc.open && bust_settings_renderer(s) == rd0, "KEEP then leaves");
	open_page(&sc, "system", s);
	at_row(&sc, BUST_SETTING_ROW_RENDERER);
	bust_option_page_input(&sc, BUST_PAD_RIGHT, NULL, 0);
	apply_yes(&sc, s);
	/* the dither needs no question either */
	at_row(&sc, BUST_SETTING_ROW_DITHER);
	int const dd = bust_settings_dither(s);
	bust_option_page_input(&sc, BUST_PAD_RIGHT, NULL, 0);
	CHECK(!sc.asking && bust_settings_dither(sc.staging.staged) != dd && bust_settings_dither(s) == dd, "DITHERING is staged, asks nothing");
	bust_option_page_input(&sc, BUST_PAD_RIGHT, NULL, 0);
	/* a graphics type stages the renderer it stands for (GL, then PS1 (ORIGINAL), must not keep GL); its
	 * other rows reach the settings at once */
	bust_settings_set_renderer(s, BUST_RENDERER_SOFTWARE);
	bust_settings_set_active_renderer(s, BUST_RENDERER_SOFTWARE);
	open_page(&sc, "system", s);
	at_row(&sc, BUST_SETTING_ROW_PRESET);
	for (int k = 0; k < 5 && bust_settings_preset(sc.staging.staged) != BUST_PRESET_ORIGINAL; k++) {
		bust_option_page_input(&sc, BUST_PAD_RIGHT, NULL, 0);
	}
	CHECK(bust_settings_preset(sc.staging.staged) == BUST_PRESET_ORIGINAL && bust_settings_renderer(sc.staging.staged) == BUST_RENDERER_GL
		&& bust_settings_renderer(s) == BUST_RENDERER_SOFTWARE, "PS1 (ORIGINAL) stages the GL renderer (%d)", bust_settings_renderer(sc.staging.staged));
	apply_yes(&sc, s);
	CHECK(bust_settings_renderer(s) == BUST_RENDERER_GL && bust_settings_preset(s) == BUST_PRESET_ORIGINAL, "and APPLY sets it");

	/* The graphics types in order: PS1 (ORIGINAL), PS1 (CUSTOM), PERFORMANCE, ENHANCED, CUSTOM; ORIGINAL locks the advanced rows. */
	bust_settings_set_preset(s, BUST_PRESET_CUSTOM);
	open_page(&sc, "system", s);
	at_row(&sc, BUST_SETTING_ROW_PRESET);
	static int const order[] = { BUST_PRESET_ORIGINAL, BUST_PRESET_PS1_CUSTOM, BUST_PRESET_PERFORMANCE, BUST_PRESET_ENHANCED, BUST_PRESET_CUSTOM };
	for (int k = 0; k < 5; k++) {
		bust_option_page_input(&sc, BUST_PAD_RIGHT, NULL, 0);
		CHECK(bust_settings_preset(sc.staging.staged) == order[k], "graphics type %d is %d (%d)", k, order[k], bust_settings_preset(sc.staging.staged));
	}
	bust_option_page_input(&sc, BUST_PAD_RIGHT, NULL, 0);
	CHECK(bust_settings_preset(sc.staging.staged) == BUST_PRESET_ORIGINAL, "PS1 (ORIGINAL)");
	CHECK(!unlocked(&sc, BUST_SETTING_ROW_RENDERER) && bust_option_page_selectable(&sc, find(&sc, BUST_SETTING_ROW_RENDERER)), "ORIGINAL locks the renderer row, which still takes the cursor");
	at_row(&sc, BUST_SETTING_ROW_RENDERER);
	bust_option_page_input(&sc, BUST_PAD_RIGHT, NULL, 0);
	CHECK(!sc.cue && sc.rows[sc.cursor].lock && !strcmp(sc.rows[sc.cursor].lock, "graphics_type"), "a press on it does nothing, and the help has the reason");
	at_row(&sc, BUST_SETTING_ROW_HUD);
	CHECK(!strcmp(bust_settings_icon_brand(sc.staging.staged), "original"), "the PS1 type brings the original icons");
	bust_option_page_input(&sc, BUST_PAD_DOWN, NULL, 0);
	CHECK(cur(&sc) == BUST_SETTING_ROW_SCORE, "then SHOW SCORE (%d)", cur(&sc));
	at_row(&sc, BUST_SETTING_ROW_DISPLAY_ASPECT);
	bust_option_page_input(&sc, BUST_PAD_DOWN, NULL, 0);
	CHECK(cur(&sc) == BUST_SETTING_ROW_PRESENT, "FIT MODE is in DISPLAY, free under any type");
	bust_settings_set_window_type(sc.staging.staged, BUST_WINDOW_TYPE_BORDERLESS);
	CHECK(!unlocked(&sc, BUST_SETTING_ROW_WINDOW_RES), "BORDERLESS locks WINDOW RESOLUTION");
	CHECK(!unlocked(&sc, BUST_SETTING_ROW_DISPLAY_ASPECT), "and DISPLAY ASPECT");
	bust_settings_set_window_type(sc.staging.staged, BUST_WINDOW_TYPE_WINDOWED);
	CHECK(unlocked(&sc, BUST_SETTING_ROW_WINDOW_RES), "WINDOWED frees it");
	{
		/* BACKGROUND: ACTIVE IN BACKGROUND off (the default) freezes the game unfocused, and locks MUTE IN BACKGROUND */
		CHECK(!bust_settings_bg_active(s) && bust_settings_bg_mute(s), "the background rows, off and muted by default");
		CHECK(unlocked(&sc, BUST_SETTING_ROW_BG_ACTIVE) && !unlocked(&sc, BUST_SETTING_ROW_BG_MUTE), "MUTE IN BACKGROUND locked while the game freezes");
		bust_settings_set_bg_active(sc.staging.staged, 1);
		CHECK(unlocked(&sc, BUST_SETTING_ROW_BG_MUTE), "and free when it runs (as staged)");
		bust_settings_set_bg_active(sc.staging.staged, 0);
	}
	/* DITHERING is the one picture row the PS1 type leaves open: immediate, and the type stays */
	at_row(&sc, BUST_SETTING_ROW_DITHER);
	int const dith = bust_settings_dither(sc.staging.staged);
	CHECK(unlocked(&sc, BUST_SETTING_ROW_DITHER), "ORIGINAL leaves DITHERING open");
	bust_option_page_input(&sc, BUST_PAD_CROSS, NULL, 0);
	CHECK(bust_settings_dither(sc.staging.staged) == !dith && bust_settings_preset(sc.staging.staged) == BUST_PRESET_ORIGINAL,
		"DITHERING switches (staged) and keeps PS1 (ORIGINAL)");
	bust_option_page_input(&sc, BUST_PAD_CROSS, NULL, 0);
	at_row(&sc, BUST_SETTING_ROW_FRAME_RATE);
	bust_option_page_input(&sc, BUST_PAD_RIGHT, NULL, 0);
	CHECK(bust_settings_preset(sc.staging.staged) == BUST_PRESET_ORIGINAL, "the frame rate keeps ORIGINAL");
	bust_option_page_input(&sc, BUST_PAD_LEFT, NULL, 0);
	bust_settings_set_preset(sc.staging.staged, BUST_PRESET_CUSTOM);
	CHECK(unlocked(&sc, BUST_SETTING_ROW_RENDERER), "CUSTOM unlocks them");

	/* The choices wrap both ways (BUST_SETTINGS_WRAP): the frame rate 30 .. UNLIMITED (staged; no 50 Hz). */
	at_row(&sc, BUST_SETTING_ROW_FRAME_RATE);
	bust_settings_set_render_rate(sc.staging.staged, 144);
	bust_option_page_input(&sc, BUST_PAD_RIGHT, NULL, 0);
	CHECK(bust_settings_render_rate(sc.staging.staged) == BUST_RENDER_RATE_MAX, "144 then MAX (%d)", bust_settings_render_rate(sc.staging.staged));
	bust_option_page_input(&sc, BUST_PAD_RIGHT, NULL, 0);
	CHECK(bust_settings_render_rate(sc.staging.staged) == 30, "UNLIMITED then 30 (%d)", bust_settings_render_rate(sc.staging.staged));
	bust_option_page_input(&sc, BUST_PAD_LEFT, NULL, 0);
	CHECK(bust_settings_render_rate(sc.staging.staged) == BUST_RENDER_RATE_MAX, "30 left to UNLIMITED (%d)", bust_settings_render_rate(sc.staging.staged));
	CHECK(!bust_settings_lock_rate(sc.staging.staged), "no lock on a PAL disc: its 50 is not offered");

	/* The window rows: the type, the resolution through the offered sizes (Right goes larger), the display aspect. */
	at_row(&sc, BUST_SETTING_ROW_WINDOW_RES);
	bust_settings_set_window_size(sc.staging.staged, 1280, 720);
	bust_option_page_input(&sc, BUST_PAD_RIGHT, NULL, 0);
	int ww = 0, wh = 0;
	bust_settings_window_size(sc.staging.staged, &ww, &wh);
	CHECK(ww > 1280 && bust_display_aspect_of(ww, wh) == BUST_DISPLAY_ASPECT_16_9, "right: a larger 16:9 window (%dx%d)", ww, wh);
	discard(&sc);
	open_page(&sc, "system", s);

	/* SHOW HUD is in force as it changes: no APPLY, and neither DISCARD nor a staged row's APPLY takes it back. */
	at_row(&sc, BUST_SETTING_ROW_HUD);
	int const hud = bust_settings_show_hud(s);
	bust_option_page_input(&sc, BUST_PAD_SQUARE, NULL, 0);
	CHECK(bust_settings_show_hud(s) != hud && !bust_option_page_pending(&sc), "the HUD row toggles at once");
	at_row(&sc, BUST_SETTING_ROW_VSYNC);
	int const vs = bust_settings_vsync(s);
	bust_option_page_input(&sc, BUST_PAD_CROSS, NULL, 0);
	CHECK(bust_option_page_pending(&sc) && bust_settings_vsync(s) == vs, "VSYNC waits for APPLY");
	discard(&sc);
	CHECK(bust_settings_show_hud(s) != hud && bust_settings_vsync(s) == vs, "DISCARD leaves the HUD row's change");

	/* RESET TO DEFAULTS: NO first; the staged rows wait for APPLY, the others are back at once. */
	{
		bust_settings *const fresh = bust_settings_create();
		bust_settings_set_show_hud(s, !bust_settings_show_hud(fresh));
		bust_settings_set_vsync(s, !bust_settings_vsync(fresh));
		bust_settings_set_difficulty(s, 2);
		open_page(&sc, "system", s);
		sc.cursor = sc.count - 1;
		bust_option_page_input(&sc, BUST_PAD_CROSS, NULL, 0);
		CHECK(sc.asking && sc.ask_kind == BUST_PAGE_ASK_ROW && sc.sub == 0, "the reset asks, NO first");
		bust_option_page_input(&sc, BUST_PAD_DOWN, NULL, 0);
		bust_option_page_input(&sc, BUST_PAD_CROSS, NULL, 0);
		CHECK(!sc.asking && bust_settings_show_hud(s) == bust_settings_show_hud(fresh) && bust_settings_vsync(s) != bust_settings_vsync(fresh)
			&& bust_option_page_pending(&sc), "SHOW HUD is back, the picture's rows wait");
		apply_yes(&sc, s);
		CHECK(bust_settings_vsync(s) == bust_settings_vsync(fresh) && bust_settings_preset(s) == bust_settings_preset(fresh)
			&& bust_settings_renderer(s) == bust_settings_renderer(fresh), "APPLY puts them back (type %d, %d)", bust_settings_preset(s), bust_settings_preset(fresh));
		CHECK(bust_settings_difficulty(s) == 2, "another page's setting stays");
		bust_settings_destroy(fresh);
	}

	/* A tap (a finger): the first selects, the next steps a setting's choices; on an action it only selects. A mouse click does it at once. */
	{
		int const score = find(&sc, BUST_SETTING_ROW_SCORE);
		at_row(&sc, BUST_SETTING_ROW_FPS);
		CHECK(!bust_option_page_tap(&sc, score, true) && sc.cursor == score, "the first tap selects");
		CHECK(bust_option_page_tap(&sc, score, true), "the second confirms");
		CHECK(bust_option_page_tap(&sc, score, false), "a click confirms at once");
		int const disc = find(&sc, BUST_SETTING_ROW_DISC);
		CHECK(!bust_option_page_tap(&sc, disc, true) && !bust_option_page_tap(&sc, disc, true) && sc.cursor == disc, "an action is the bar's button's");
		CHECK(bust_option_page_tap(&sc, disc, false), "a click runs it");
	}

	/* CONTROLS: an action's row has two places; Left / Right pick one, the capture fills it, Delete empties it, Esc cancels. */
	open_page(&sc, "controls", s);
	CHECK(cur(&sc) == BUST_SETTING_ROW_ICON_SET, "CONTROLS opens on its first row, CONTROLLER ICONS (%d)", cur(&sc));
	at_row(&sc, BUST_SETTING_ROW_KEY_PAUSE);
	bust_option_page_input(&sc, BUST_PAD_SQUARE, NULL, 0);
	CHECK(sc.key_capture == BUST_ACTION_PAUSE, "the pause row starts a capture (%d)", sc.key_capture);
	u8 keys[BUST_KEY_BYTES] = { 0 };
	keys['q' / 8] |= (u8)(1u << ('q' % 8));
	bust_option_page_input(&sc, 0, keys, 256);
	CHECK(sc.key_capture < 0, "the capture ends");
	CHECK(bust_input_map_key(&sc.keys, BUST_ACTION_PAUSE, 0) == 'q' &&
		bust_input_map_key(&sc.keys, BUST_ACTION_PAUSE, 1) == BUST_INPUT_NONE &&
		bust_input_map_has(&sc.keys, BUST_ACTION_L1, 'q'), "Q pauses in P's place (Q still MODE <: another section)");
	bust_option_page_input(&sc, BUST_PAD_RIGHT, NULL, 0);
	CHECK(sc.key_place == 1 && sc.key_capture < 0, "Right: the second place");
	bust_option_page_input(&sc, BUST_PAD_SQUARE, NULL, 0);
	memset(keys, 0, sizeof keys);
	keys['p' / 8] |= (u8)(1u << ('p' % 8));
	bust_option_page_input(&sc, 0, keys, 256);
	CHECK(bust_input_map_key(&sc.keys, BUST_ACTION_PAUSE, 0) == 'q' && bust_input_map_key(&sc.keys, BUST_ACTION_PAUSE, 1) == 'p',
		"P in the second place, Q kept");
	bust_option_page_input(&sc, BUST_PAD_SQUARE, NULL, 0);
	memset(keys, 0, sizeof keys);
	keys[BUST_KEY_ESCAPE / 8] |= (u8)(1u << (BUST_KEY_ESCAPE % 8));
	bust_option_page_input(&sc, 0, keys, 256);
	CHECK(sc.key_capture < 0 && sc.open && bust_input_map_key(&sc.keys, BUST_ACTION_PAUSE, 1) == 'p', "Esc cancels the capture, the page stays");
	memset(keys, 0, sizeof keys);
	keys[BUST_KEY_DELETE / 8] |= (u8)(1u << (BUST_KEY_DELETE % 8));
	bust_option_page_input(&sc, 0, keys, 256);
	CHECK(bust_input_map_key(&sc.keys, BUST_ACTION_PAUSE, 1) == BUST_INPUT_NONE && bust_input_map_key(&sc.keys, BUST_ACTION_PAUSE, 0) == 'q',
		"Delete empties the place in focus");
	/* a tap on a place picks it and awaits its key; the left click is no CONFIRM key */
	at_row(&sc, BUST_SETTING_ROW_KEY_CONFIRM);
	bust_option_page_choose(&sc, sc.cursor, 1);
	CHECK(sc.key_capture == BUST_ACTION_CONFIRM && sc.key_place == 1, "a tap on CONFIRM's second place awaits its key");
	at_row(&sc, BUST_SETTING_ROW_KEY_CIRCLE);
	sc.key_capture = -1;   /* CONFIRM's capture left (at_row only moves the cursor) */
	sc.key_fresh = false;
	bust_input_map_put(&sc.keys, BUST_ACTION_CIRCLE, 1, BUST_INPUT_NONE);   /* the left click MOVE 1's no more: free to take */
	bust_option_page_choose(&sc, sc.cursor, 0);
	memset(keys, 0, sizeof keys);
	keys[BUST_KEY_MOUSE_LEFT / 8] |= (u8)(1u << (BUST_KEY_MOUSE_LEFT % 8));
	bust_option_page_input(&sc, 0, keys, BUST_KEY_COUNT);
	CHECK(sc.key_capture == BUST_ACTION_CIRCLE && bust_input_map_key(&sc.keys, BUST_ACTION_CIRCLE, 0) == 'c', "the click that picked MOVE 1's place is no key");
	bust_option_page_input(&sc, 0, keys, BUST_KEY_COUNT);
	CHECK(sc.key_capture < 0 && bust_input_map_key(&sc.keys, BUST_ACTION_CIRCLE, 0) == BUST_KEY_MOUSE_LEFT, "the next left click is MOVE 1's");
	CHECK(bust_option_page_pointer_shut(&sc, true) && bust_option_page_pointer_shut(&sc, true), "the pointer shut while the button taken is down");
	CHECK(!bust_option_page_pointer_shut(&sc, false) && !bust_option_page_pointer_shut(&sc, true), "open again once it is up");
	/* the mouse on a key row off both places: none in focus; Delete does nothing; Confirm takes the first */
	CHECK(bust_option_page_key_row(&sc, sc.cursor) && bust_option_page_point_place(&sc, sc.cursor, -1) && sc.key_place == -1, "no place in focus");
	memset(keys, 0, sizeof keys);
	keys[BUST_KEY_DELETE / 8] |= (u8)(1u << (BUST_KEY_DELETE % 8));
	bust_option_page_input(&sc, 0, keys, 256);
	CHECK(bust_input_map_key(&sc.keys, BUST_ACTION_CIRCLE, 0) == BUST_KEY_MOUSE_LEFT, "Delete on no place empties nothing");
	bust_option_page_point_place(&sc, sc.cursor, 1);
	CHECK(sc.key_place == 1, "the mouse on the second place focuses it");
	bust_option_page_point_place(&sc, sc.cursor, -1);
	bust_option_page_input(&sc, BUST_PAD_SQUARE, NULL, 0);
	CHECK(sc.key_capture == BUST_ACTION_CIRCLE && sc.key_place == 0 && bust_option_page_pointer_shut(&sc, false), "Confirm from no place: the first, the pointer shut");
	bust_option_page_cancel_capture(&sc);
	CHECK(sc.key_capture < 0 && bust_option_page_pointer_shut(&sc, true) && bust_input_map_key(&sc.keys, BUST_ACTION_CIRCLE, 0) == BUST_KEY_MOUSE_LEFT,
		"a press off the list cancels the capture, no key taken");
	sc.pointer_shut = false;
	at_row(&sc, BUST_SETTING_ROW_KEY_CONFIRM);
	bust_option_page_choose(&sc, sc.cursor, 1);
	bust_option_page_input(&sc, 0, NULL, 0);   /* the frame of the tap */
	memset(keys, 0, sizeof keys);
	keys[BUST_KEY_MOUSE_LEFT / 8] |= (u8)(1u << (BUST_KEY_MOUSE_LEFT % 8));
	bust_option_page_input(&sc, 0, keys, BUST_KEY_COUNT);
	CHECK(sc.key_capture == BUST_ACTION_CONFIRM && !bust_input_map_has(&sc.keys, BUST_ACTION_CONFIRM, BUST_KEY_MOUSE_LEFT), "the left click passed over");
	memset(keys, 0, sizeof keys);
	keys[BUST_KEY_MOUSE(2) / 8] |= (u8)(1u << (BUST_KEY_MOUSE(2) % 8));
	bust_option_page_input(&sc, 0, keys, BUST_KEY_COUNT);
	CHECK(sc.key_capture < 0 && bust_input_map_key(&sc.keys, BUST_ACTION_CONFIRM, 1) == BUST_KEY_MOUSE(2), "the middle button taken");
	at_row(&sc, BUST_SETTING_ROW_KEY_CROSS);
	bust_option_page_input(&sc, BUST_PAD_SQUARE, NULL, 0);
	CHECK(sc.key_capture == BUST_ACTION_CROSS, "the cross row captures cross");
	memset(keys, 0, sizeof keys);
	keys['v' / 8] |= (u8)(1u << ('v' % 8));
	bust_option_page_input(&sc, 0, keys, 256);
	CHECK(sc.key_place == 1 && bust_input_map_key(&sc.keys, BUST_ACTION_CROSS, 1) == 'v', "V is MOVE 2's second key (the place column kept across rows)");

	/* The list scrolls: drawn on the console screen, every row comes into view under the cursor. */
	{
		bust_renderer *const sr = bust_gfx_create(512, 256);
		open_page(&sc, "system", s);
		bust_option_page_tab(&sc, 1);
		for (int row = 0; row < sc.count; row++) {
			sc.cursor = row;
			if (!bust_option_page_selectable(&sc, row)) {
				continue;
			}
			bust_gfx_begin(sr, 0);
			bust_option_page_draw(&sc, sr);
			bust_gfx_end(sr);
			bust_option_page_layout_t l;
			bust_option_page_layout(512, 256, &l);
			int const y = l.rows_y + l.row_pitch * (row - sc.scroll);
			CHECK(row >= sc.scroll && y + 7 < l.footer_y, "row %d in view (scroll %d, y %d)", row, sc.scroll, y);
		}
		bust_option_page_layout_t fl;
		bust_option_page_layout(512, 256, &fl);
		CHECK((sc.scroll > 0) == (sc.count > fl.fit), "the list scrolls when its %d rows are more than fit (%d)", sc.count, fl.fit);
		bust_gfx_destroy(sr);
	}

	/* The circle button closes the screen. */
	CHECK(sc.open, "the screen is open");
	bust_option_page_input(&sc, BUST_PAD_CIRCLE, NULL, 0);
	CHECK(!sc.open, "the circle button closes it");

	/* A captured key: the action's own already changes nothing; another action's (its section) asks first. */
	{
		open_page(&sc, "controls", s);
		bust_option_page_tab(&sc, 2);
		at_row(&sc, BUST_SETTING_ROW_KEY_SQUARE);
		u8 k[BUST_KEY_BYTES] = { 0 };
		bust_input_map const opened = sc.keys;
		sc.key_place = 1;
		bust_option_page_input(&sc, BUST_PAD_SQUARE, NULL, 0);
		k[' ' / 8] |= (u8)(1u << (' ' % 8));
		bust_option_page_input(&sc, 0, k, 256);
		CHECK(sc.key_capture < 0 && !sc.asking && sc.cue == BUST_FE_SEL_CUE_CONFIRM && !memcmp(&opened, &sc.keys, sizeof opened),
			"Space on DODGE's second place: DODGE's already, nothing changes, the confirm's sound");
		bust_option_page_input(&sc, BUST_PAD_SQUARE, NULL, 0);
		memset(k, 0, sizeof k);
		k['z' / 8] |= (u8)(1u << ('z' % 8));
		bust_option_page_input(&sc, 0, k, 256);
		CHECK(sc.key_capture < 0 && sc.asking && sc.ask_kind == BUST_PAGE_ASK_KEY && sc.sub == 0 && !memcmp(&opened, &sc.keys, sizeof opened),
			"Z (ATTACK's) on DODGE: asked first, NO in focus, nothing changed yet");
		bust_option_page_input(&sc, BUST_PAD_CROSS, NULL, 0);
		CHECK(!sc.asking && !memcmp(&opened, &sc.keys, sizeof opened), "NO: nothing changes");
		bust_option_page_input(&sc, BUST_PAD_SQUARE, NULL, 0);
		bust_option_page_input(&sc, 0, k, 256);
		sc.sub = 1;
		bust_option_page_input(&sc, BUST_PAD_CROSS, NULL, 0);
		CHECK(!sc.asking && bust_input_map_key(&sc.keys, BUST_ACTION_SQUARE, 1) == 'z' && !bust_input_map_has(&sc.keys, BUST_ACTION_TRIANGLE, 'z'),
			"YES: Z is DODGE's second key, ATTACK's no more");
		bust_option_page_abandon(&sc);
	}

	/* A loaded slot's keys are what the game reads (main.c keys_map): the page binds into them, not into the settings'. */
	{
		bust_input_map slot_keys, before;
		bust_input_map_default(&slot_keys);
		before = *bust_settings_input_map(s);
		bust_page_values_set_input(&slot_keys);
		open_page(&sc, "controls", s);
		bust_option_page_tab(&sc, 2);
		at_row(&sc, BUST_SETTING_ROW_KEY_TRIANGLE);
		sc.key_place = 0;
		bust_option_page_input(&sc, BUST_PAD_SQUARE, NULL, 0);
		u8 k[BUST_KEY_BYTES] = { 0 };
		k['v' / 8] |= (u8)(1u << ('v' % 8));
		bust_option_page_input(&sc, 0, k, 256);
		CHECK(sc.key_capture < 0 && bust_input_map_key(&sc.keys, BUST_ACTION_TRIANGLE, 0) == 'v' && bust_input_map_key(&slot_keys, BUST_ACTION_TRIANGLE, 0) == 'z'
			&& !sc.changed && bust_option_page_pending(&sc), "V bound to ATTACK waits for APPLY: the slot's keys as they were, nothing saved");
		bust_option_page_input(&sc, BUST_PAD_START, NULL, 0);
		CHECK(bust_input_map_key(&slot_keys, BUST_ACTION_TRIANGLE, 0) == 'v' && sc.changed && !bust_option_page_pending(&sc), "APPLY: V in the slot's keys, the slot to be saved");
		CHECK(!memcmp(&before, bust_settings_input_map(s), sizeof before), "the settings' keys untouched");
		sc.changed = false;
		at_row(&sc, BUST_SETTING_ROW_KEY_TRIANGLE);
		sc.key_place = 0;
		bust_option_page_input(&sc, BUST_PAD_SQUARE, NULL, 0);
		memset(k, 0, sizeof k);
		k['b' / 8] |= (u8)(1u << ('b' % 8));
		bust_option_page_input(&sc, 0, k, 256);
		bust_option_page_abandon(&sc);
		CHECK(bust_input_map_key(&slot_keys, BUST_ACTION_TRIANGLE, 0) == 'v' && !sc.changed, "a binding not applied is dropped with the page");
		CHECK(bust_page_values_input() == &slot_keys, "the page reads the slot's keys");
		bust_page_values_set_input(NULL);
		CHECK(bust_page_values_input() == bust_settings_input_map(s), "no slot: the settings' keys");
	}

	/* The key-to-button mapping. */
	bust_input_map map;
	bust_input_map_default(&map);
	u8 pressed[BUST_KEY_BYTES] = { 0 };
	pressed[(BUST_KEY_RIGHT) / 8] |= (u8)(1u << ((BUST_KEY_RIGHT) % 8));   /* the right key */
	pressed['c' / 8] |= (u8)(1u << ('c' % 8));                  /* the circle key */
	u32 const buttons = bust_input_map_pad(&map, pressed, false);
	CHECK(buttons & BUST_PAD_RIGHT, "the right key maps to right");
	CHECK(buttons & BUST_PAD_CIRCLE, "the c key maps to circle");
	CHECK(!(buttons & BUST_PAD_UP), "the up key is not pressed");

	{
		/* the layout fits every drawing space: the columns, the rows and the footer inside w x h */
		static int const size[][2] = { { 512, 256 }, { 455, 256 }, { 341, 256 }, { 256, 192 }, { 200, 150 }, { 1920, 1080 } };
		for (size_t k = 0; k < sizeof size / sizeof size[0]; k++) {
			int const w = size[k][0], h = size[k][1];
			bust_option_page_layout_t l;
			bust_option_page_layout(w, h, &l);
			bool const fits = l.value_x + l.value_chars * 6 <= w && l.footer_y + 7 <= h && l.rows_y + l.fit * l.row_pitch <= l.footer_y + l.line &&
				l.fit >= 1 && l.x >= 12 && (l.stacked || l.value_x >= l.x + 16 * 6);
			if (!fits) {
				printf("FAIL: the settings layout at %d x %d (value x %d, %d chars, footer %d, %d rows)\n", w, h, l.value_x, l.value_chars, l.footer_y, l.fit); failures++;
			}
		}
	}

	{
		/* the menus' look (frontend_draw.h bust_fe_draw_list): at every size and cursor the cursor's row is shown, the rows,
		 * their frame (y - 5 .. y + 22, + 18 stacked) and the columns stay inside w x h, under the 33-line header band */
		static int const size[][2] = { { 512, 256 }, { 455, 256 }, { 341, 256 }, { 256, 192 }, { 200, 150 }, { 1920, 1080 } };
		for (size_t k = 0; k < sizeof size / sizeof size[0]; k++) {
			int w = size[k][0], h = size[k][1], bad = 0;
			for (int stacked = 0; stacked < 2; stacked++) {
				for (int cur = 0; cur < n; cur++) {
					bust_fe_list_layout_t l;
					bust_fe_list_layout(w, h, n, cur, stacked != 0, &l);
					int const last_y = l.top + l.pitch * (l.shown - 1);
					if (cur < l.first || cur >= l.first + l.shown || l.shown < 1 || l.top - 5 < 33 || last_y + (stacked ? 41 : 23) > h ||
						l.x0 - 11 < 0 || l.x1 + 12 > w || l.x1 - l.x0 < 100) {
						bad++;
					}
				}
			}
			if (bad) {
				printf("FAIL: the list layout at %d x %d (%d cases)\n", w, h, bad); failures++;
			}
		}
		bust_fe_list_layout_t l;
		bust_fe_list_layout(512, 256, 5, 0, false, &l);
		CHECK(l.top == 46 && l.pitch == 36 && l.shown == 5, "five rows from y 46 (under the band), 36 apart (top %d, pitch %d)", l.top, l.pitch);
		bust_fe_list_layout(512, 256, n, 0, false, &l);
		/* eight since the bar is 36 lines (nine at 24), at the least pitch, the last row's frame above the bar */
		CHECK(l.shown == 8 && l.first == 0 && l.pitch >= 20 && l.top + l.pitch * 7 + 23 <= 256 - BUST_FE_BAR_H, "eight shown of the long list (%d, pitch %d)",
			l.shown, l.pitch);
	}

	{   /* DEPTH: the page steps SORTED <-> REFINED only; BUFFER is the console's (and a stored value steps back into the two) */
		bust_settings *const d = bust_settings_create();
		char ans[256];
		bust_settings_set_depth(d, BUST_DEPTH_KIND_SORT);
		CHECK(bust_settings_console(d, "depth", "next", ans, sizeof ans) == 1 && bust_settings_depth(d) == BUST_DEPTH_KIND_REFINED, "SORTED -> REFINED (%s)", ans);
		bust_settings_console(d, "depth", "next", ans, sizeof ans);
		CHECK(bust_settings_depth(d) == BUST_DEPTH_KIND_SORT, "REFINED -> SORTED: BUFFER is not on the row (%s)", ans);
		CHECK(bust_settings_console(d, "depth", "buffer", ans, sizeof ans) == 1 && bust_settings_depth(d) == BUST_DEPTH_KIND_BUFFER, "the console sets BUFFER (%s)", ans);
		bust_settings_console(d, "depth", "next", ans, sizeof ans);
		CHECK(bust_settings_depth(d) != BUST_DEPTH_KIND_BUFFER, "a step from BUFFER lands on the row's two (%s)", ans);
		bust_settings_destroy(d);
	}

	{   /* the console's SYSTEM changes are for the run: a save writes the rows as they were, the rest as they are, until
	     * `system changes apply`; `revert` puts them back */
		bust_settings *const d = bust_settings_create();
		char ans[256];
		bust_settings_set_depth(d, BUST_DEPTH_KIND_SORT);
		bust_settings_set_difficulty(d, 1);
		CHECK(!bust_settings_held(d) && !bust_settings_saved_view(d), "nothing held at first");
		bust_settings_console(d, "depth", NULL, ans, sizeof ans);
		CHECK(!bust_settings_held(d), "reading a row holds nothing");
		CHECK(bust_settings_console(d, "depth", "refined", ans, sizeof ans) == 1 && bust_settings_held(d), "a change holds the rows (%s)", ans);
		bust_settings_set_difficulty(d, 2);   /* the GAME page's, changed meanwhile */
		bust_settings *const v = bust_settings_saved_view(d);
		CHECK(v && bust_settings_depth(v) == BUST_DEPTH_KIND_SORT && bust_settings_difficulty(v) == 2,
			"the save has the held row and the other change (depth %d, difficulty %d)", v ? bust_settings_depth(v) : -1, v ? bust_settings_difficulty(v) : -1);
		bust_settings_destroy(v);
		CHECK(bust_settings_depth(d) == BUST_DEPTH_KIND_REFINED, "the run has the change");
		CHECK(bust_settings_console(d, "changes", "revert", ans, sizeof ans) == 0 && !bust_settings_held(d)
			&& bust_settings_depth(d) == BUST_DEPTH_KIND_SORT && bust_settings_difficulty(d) == 2, "revert puts the held rows back only (%s)", ans);
		bust_settings_console(d, "depth", "refined", ans, sizeof ans);
		CHECK(bust_settings_console(d, "changes", "apply", ans, sizeof ans) == 0 && !bust_settings_held(d) && !bust_settings_saved_view(d)
			&& bust_settings_depth(d) == BUST_DEPTH_KIND_REFINED, "apply: the run's rows are the saved ones (%s)", ans);
		CHECK(bust_settings_console(d, "changes", "bogus", ans, sizeof ans) < 0, "an unknown changes word refused");
		bust_settings_destroy(d);
	}

	{   /* GAME DATA's DISC: Left / Right do nothing; Cross asks nothing and is the page's event, on which the main loop opens the
	     * packs' table (app/packs_page.h) */
		bust_option_page sd;
		memset(&sd, 0, sizeof sd);
		open_page(&sd, "system", s);
		at_row(&sd, BUST_SETTING_ROW_DISC);
		CHECK(cur(&sd) == BUST_SETTING_ROW_DISC, "SYSTEM lists the GAME DATA row");
		bust_option_page_input(&sd, BUST_PAD_RIGHT, NULL, 0);
		CHECK(!sd.asking && !(sd.event == BUST_PAGE_EV_DISC), "Right on GAME DATA asks nothing");
		bust_option_page_input(&sd, BUST_PAD_CROSS, NULL, 0);
		CHECK(!sd.asking && sd.event == BUST_PAGE_EV_DISC && sd.open, "Cross asks for the packs' table, with no question");
		bust_option_page_abandon(&sd);
	}

	{   /* TEXTURE UPSCALING on a weak GPU: OFF and AUTO alone, and the help box's text says why; a file's scale by hand stays till the row is changed */
		bust_settings *const g = bust_settings_create();
		bust_rebind rb;
		bust_rebind_default(&rb);
		bust_option_ctx const gc = { g, g, NULL, &rb, NULL };
		bust_option_page pg;
		char text[512];
		for (int weak = 0; weak < 2; weak++) {
			bust_settings_set_weak_gpu(g, weak != 0);
			bust_settings_set_tex_upscale(g, BUST_TEX_UPSCALE_OFF);
			bool seen[BUST_TEX_UPSCALE_MAX + 1] = { false };
			for (int k = 0; k < 8; k++) {
				bust_option_step(&gc, BUST_SETTING_ROW_TEX_UPSCALE, 1);
				seen[bust_settings_tex_upscale(g)] = true;
			}
			CHECK(seen[BUST_TEX_UPSCALE_OFF] && seen[BUST_TEX_UPSCALE_AUTO], "OFF and AUTO are offered (weak %d)", weak);
			CHECK(seen[2] == !weak && seen[3] == !weak && seen[4] == !weak, "2X to 4X are %soffered (weak %d)", weak ? "not " : "", weak);
			open_page(&pg, "system", g);
			at_row(&pg, BUST_SETTING_ROW_TEX_UPSCALE);
			char const *const key = pg.rows[pg.cursor].help[0] ? pg.rows[pg.cursor].help : pg.rows[pg.cursor].label;
			CHECK(bust_script_help("system", key, text, (int)sizeof text) && (strstr(text, "too slow") != NULL) == (weak != 0), "the help box (weak %d): %s", weak, text);
			bust_option_page_abandon(&pg);
		}
		bust_settings_set_tex_upscale(g, 3);
		CHECK(bust_option_get(&gc, BUST_SETTING_ROW_TEX_UPSCALE) == 3, "a stored 3X is shown");
		bust_option_step(&gc, BUST_SETTING_ROW_TEX_UPSCALE, 1);
		CHECK(bust_settings_tex_upscale(g) <= BUST_TEX_UPSCALE_AUTO, "and left for OFF or AUTO");
		bust_settings_destroy(g);
	}

	{   /* COLOUR DEPTH: 16-BIT is offered under Vulkan alone, where the help box names it; a stored 16-BIT reads 24-BIT under
		 * another renderer and stays in the settings */
		bust_settings *const g = bust_settings_create();
		bust_rebind rb;
		bust_rebind_default(&rb);
		bust_option_ctx const gc = { g, g, NULL, &rb, NULL };
		bust_option_page pg;
		char text[512];
		static int const kinds[3] = { BUST_RENDERER_SOFTWARE, BUST_RENDERER_GL, BUST_RENDERER_VULKAN };
		for (int k = 0; k < 3; k++) {
			bool const vulkan = kinds[k] == BUST_RENDERER_VULKAN;
			bust_settings_set_renderer(g, kinds[k]);
			if (bust_settings_renderer(g) != kinds[k]) {
				continue;   /* a build without it */
			}
			bust_settings_set_colour_depth(g, BUST_COLOUR_24);
			bool seen[BUST_COLOUR_COUNT] = { false };
			for (int n = 0; n < 6; n++) {
				bust_option_step(&gc, BUST_SETTING_ROW_PS1_COLOUR, 1);
				seen[bust_settings_colour_depth(g)] = true;
			}
			CHECK(seen[BUST_COLOUR_24] && seen[BUST_COLOUR_PS1] && seen[BUST_COLOUR_16] == vulkan, "COLOUR DEPTH: 24-BIT and 15-BIT are offered, 16-BIT %s (renderer %d)",
				vulkan ? "too" : "not", kinds[k]);
			bust_settings_set_colour_depth(g, BUST_COLOUR_16);
			bust_option_text(&gc, BUST_SETTING_ROW_PS1_COLOUR, -1, text, sizeof text);
			CHECK(bust_option_get(&gc, BUST_SETTING_ROW_PS1_COLOUR) == (vulkan ? BUST_COLOUR_16 : BUST_COLOUR_24) && bust_settings_colour_depth(g) == BUST_COLOUR_16,
				"COLOUR DEPTH: a stored 16-BIT reads %s (renderer %d): %s", vulkan ? "16-BIT" : "24-BIT", kinds[k], text);
			open_page(&pg, "system", g);
			at_row(&pg, BUST_SETTING_ROW_PS1_COLOUR);
			char const *const key = pg.rows[pg.cursor].help[0] ? pg.rows[pg.cursor].help : pg.rows[pg.cursor].label;
			CHECK(bust_script_help("system", key, text, (int)sizeof text) && (strstr(text, "16-bit") != NULL) == vulkan, "COLOUR DEPTH's help box (renderer %d): %s", kinds[k], text);
			bust_option_page_abandon(&pg);
		}
		bust_settings_destroy(g);
	}

	{   /* GRAPHICS TYPE offers CUSTOM and PS1 (CUSTOM) only where a row a graphics type sets is listed: a desktop, not a phone,
		 * whose GRAPHICS rows are the renderer alone and its screen's multiples */
		for (int phone = 0; phone < 2; phone++) {
			bust_settings *const g = bust_settings_create();
			bust_settings_set_device(g, phone ? BUST_OS_ANDROID : 0, false);
			bust_rebind rb;
			bust_rebind_default(&rb);
			bust_option_ctx const gc = { g, g, NULL, &rb, NULL };
			bool seen[BUST_PRESET_COUNT] = { false };
			for (int k = 0; k < 12; k++) {
				bust_option_step(&gc, BUST_SETTING_ROW_PRESET, 1);
				seen[bust_settings_preset(g)] = true;
			}
			CHECK(seen[BUST_PRESET_CUSTOM] == !phone && seen[BUST_PRESET_PS1_CUSTOM] == !phone, "%s: CUSTOM %s", phone ? "a phone" : "a desktop",
				phone ? "is not offered" : "is offered");
			CHECK(seen[BUST_PRESET_ORIGINAL] && seen[BUST_PRESET_PERFORMANCE] && seen[BUST_PRESET_ENHANCED], "the named types are offered");
			bust_settings_destroy(g);
		}
		bust_settings *const f = bust_settings_create();   /* a file's CUSTOM with ENHANCED's values, opened on a phone */
		bust_settings_set_preset(f, BUST_PRESET_ENHANCED);
		bust_settings_set_fog(f, BUST_FOG_ORIGINAL);   /* a row changed (CUSTOM), then put back */
		bust_settings_set_fog(f, BUST_FOG_OFF);
		CHECK(bust_settings_preset(f) == BUST_PRESET_CUSTOM, "a changed row makes CUSTOM");
		bust_settings_set_device(f, BUST_OS_ANDROID, false);
		CHECK(bust_settings_preset(f) == BUST_PRESET_ENHANCED, "a phone's CUSTOM with ENHANCED's values is ENHANCED (%d)", bust_settings_preset(f));
		bust_settings_destroy(f);
	}
	bust_settings_destroy(s);
	printf("%s\n", failures ? "FAILURES" : "OK");

	{   /* CONTROLS: TOUCH LAYOUT first with a touch screen; the keyboard's rows on a desktop or with a keyboard; the controller's
		 * with a controller or a touch screen */
		bust_settings *c = bust_settings_create();
		entry const *ce = NULL;
		int cn;
		#define HAS(R) has_row(ce, cn, (R))
		bust_settings_set_device(c, BUST_OS_IOS, false);   /* a phone */
		bust_settings_set_has_touch(c, true);
		bust_settings_set_has_input(c, false, false);
		cn = entries(c, "controls", &ce);
		int tl = -1, ic = -1, kc = -1;
		for (int i = 0; i < cn; i++) {
			if (ce[i].row == BUST_SETTING_ROW_TOUCH_LAYOUT) {
				tl = i;
			}
			if (ce[i].row == BUST_SETTING_ROW_ICON_SET) {
				ic = i;
			}
			if (ce[i].row == BUST_SETTING_ROW_FACE_SQUARE) {
				kc = i;
			}
		}
		CHECK(ce[0].row < 0 && ic == 1 && tl > ic && kc > tl && ce[tl - 1].row == BUST_SETTING_ROW_TOUCH && ce[tl - 2].row < 0,
			"a phone: BUTTONS first, then TOUCH SCREEN (TOUCH BUTTONS, TOUCH LAYOUT), then the controller (%d %d %d)", ic, tl, kc);
		{   /* upright: TOUCH BUTTONS offers AUTO and SHOW, not HIDE */
			bust_settings_set_touch_buttons(c, 2);
			bust_settings_set_orientation(c, BUST_ORIENT_PORTRAIT);
			CHECK(bust_settings_touch_buttons(c) == 1, "turned upright, HIDE becomes SHOW (%d)", bust_settings_touch_buttons(c));
			bust_settings_set_orientation(c, BUST_ORIENT_LANDSCAPE);
		}
		CHECK(!HAS(BUST_SETTING_ROW_KEY_CONFIRM) && HAS(BUST_SETTING_ROW_FACE_SQUARE), "no keyboard: its rows hidden; touch: the controller's shown");
		bust_settings_set_has_input(c, true, false);
		cn = entries(c, "controls", &ce);
		CHECK(HAS(BUST_SETTING_ROW_KEY_CONFIRM), "a keyboard connected to the phone: its rows");
		bust_settings_set_device(c, 0, false);   /* a desktop without touch or controller */
		bust_settings_set_has_touch(c, false);
		bust_settings_set_has_input(c, false, false);
		cn = entries(c, "controls", &ce);
		CHECK(HAS(BUST_SETTING_ROW_KEY_CONFIRM) && !HAS(BUST_SETTING_ROW_FACE_SQUARE) && !HAS(BUST_SETTING_ROW_TOUCH_LAYOUT) && !HAS(BUST_SETTING_ROW_TOUCH),
			"a desktop: the keyboard's rows, no controller's, no TOUCH SCREEN rows");
		for (int i = 0; i < cn; i++) {
			CHECK(!(ce[i].row < 0 && (i + 1 == cn || ce[i + 1].row < 0)), "no heading without rows (%d)", i);
		}
		bust_settings_set_has_input(c, false, true);
		cn = entries(c, "controls", &ce);
		CHECK(HAS(BUST_SETTING_ROW_FACE_SQUARE), "a controller connected: its rows");
		#undef HAS
		bust_settings_destroy(c);
	}

	/* A machine of one graphics set: of the picture's rows RENDER ASPECT, DITHERING and FRAME RATE alone; no window's,
	 * no BACKGROUND, no keyboard's without one; no heading left without rows */
	{
		bust_settings *const c = bust_settings_create();
		entry const *ce = NULL;
		bust_settings_set_has_input(c, false, true);
		bust_settings_set_fixed_set(c, true);
		int cn = entries(c, "system", &ce);
		for (int row = BUST_SETTING_ROW_PRESET; row <= BUST_SETTING_ROW_FONT_SMOOTH; row++) {
			bool const want = row == BUST_SETTING_ROW_ASPECT || row == BUST_SETTING_ROW_DITHER || row == BUST_SETTING_ROW_FRAME_RATE;
			CHECK(has_row(ce, cn, row) == want, "a fixed set: row %d %s", row, want ? "listed" : "not listed");
		}
		CHECK(!has_row(ce, cn, BUST_SETTING_ROW_BG_ACTIVE) && !has_row(ce, cn, BUST_SETTING_ROW_BG_MUTE) && has_row(ce, cn, BUST_SETTING_ROW_LANGUAGE)
			&& has_row(ce, cn, BUST_SETTING_ROW_HUD), "a fixed set: no BACKGROUND rows, the rest of SYSTEM there");
		for (int i = 0; i < cn; i++) {
			CHECK(!(ce[i].row < 0 && (i + 1 == cn || ce[i + 1].row < 0)), "a fixed set: no heading without rows (%d)", i);
		}
		cn = entries(c, "controls", &ce);
		CHECK(!has_row(ce, cn, BUST_SETTING_ROW_KEY_CONFIRM) && has_row(ce, cn, BUST_SETTING_ROW_FACE_SQUARE), "a fixed set: the controller's rows, no keyboard's");
		/* the processor's clock is the system's: no row; under the round's clock FRAME RATE's help says a round is drawn at 30 */
		bust_display_mode const m = { 480, 272, 60 };
		bust_settings_set_display_modes(c, &m, 1, 480, 272);
		bust_option_ctx const oc = { .s = c, .live = c };
		bust_settings_set_clock(c, 333, 266);
		CHECK(!bust_option_limit(&oc, BUST_SETTING_ROW_FRAME_RATE), "FRAME RATE's own help at a clock that holds a round's rate");
		bust_settings_set_clock(c, 222, 266);
		char const *const lr = bust_option_limit(&oc, BUST_SETTING_ROW_FRAME_RATE);
		CHECK(bust_settings_round_hz(c) == BUST_ROUND_HZ_SLOW && lr && !strcmp(lr, "FRAME RATE, SLOW ROUND"), "under it a round at 30, and the row's help says so (%s)", lr ? lr : "-");
		cn = entries(c, "system", &ce);
		for (int i = 0; i < cn; i++) {
			char const *const name = ce[i].row < 0 ? NULL : bust_option_name(ce[i].row);
			CHECK(!name || !strstr(name, "clock"), "no row of the clock (%d)", i);
		}
		bust_settings_destroy(c);
	}

	/* The rows follow a change made outside the page (the platform's: an external display) and are read again only then. */
	{
		bust_settings *d = bust_settings_create();
		bust_settings_set_device(d, BUST_OS_ANDROID, false);
		bust_settings_set_output(d, BUST_OUTPUT_DEVICE);
		bust_option_page_set_check(false);
		bust_option_page pg;
		memset(&pg, 0, sizeof pg);
		open_page(&pg, "system", d);
		int const at = find(&pg, BUST_SETTING_ROW_DISPLAY_OUT);
		CHECK(at >= 0 && pg.rows[at].lock, "DISPLAY OUT locked without an external display (row %d)", at);
		int reads = pg.reads;
		bust_option_page_follow(&pg);
		CHECK(pg.reads == reads, "nothing changed: the rows kept (%d reads)", pg.reads - reads);
		bust_display_mode const m = { 1920, 1080, 60 };
		bust_settings_set_external(d, &m, 1);
		bust_option_page_follow(&pg);
		CHECK(pg.reads == reads + 1 && at >= 0 && !pg.rows[at].lock, "an external display: the rows read again (%d), DISPLAY OUT open", pg.reads - reads);
		reads = pg.reads;
		bust_option_page_follow(&pg);
		CHECK(pg.reads == reads, "then kept again (%d reads)", pg.reads - reads);
		bust_option_page_set_check(true);
		bust_option_page_follow(&pg);
		CHECK(pg.reads == reads + 1 && pg.count > 0, "the check reads a kept page anyway (%d)", pg.reads - reads);
		bust_settings_destroy(d);
	}

	return failures ? 1 : 0;
}
