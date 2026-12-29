/* test_settings.c — the settings store. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/app/settings.h"
#include "../src/gfx/gfx.h"

static int failures;

#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

int main(void)
{
	bust_settings *s = bust_settings_create();
	CHECK(s != NULL, "the store");
	if (!s) {
		return 1;
	}

	/* The defaults: a 1280 x 720 window, the picture filled at twice the console's height (square pixels), the HUD on. */
	int w = 0, h = 0;
	bust_settings_resolution(s, &w, &h);
	CHECK(w == 910 && h == 512, "the default framebuffer %dx%d", w, h);
	CHECK(bust_settings_show_hud(s) == 1, "the HUD is on by default");

	/* The render scale: a 4:3 picture is the console's shape at k x 512 x 256; MATCH WINDOW the smallest k reaching the
	 * window's height. A filled picture: 256k tall at the window's shape; MATCH WINDOW the window itself. */
	bust_settings_set_renderer(s, BUST_RENDERER_SOFTWARE);   /* the software renderer's caps (OpenGL is the default) */
	bust_settings_set_aspect(s, BUST_ASPECT_4_3);
	bust_settings_set_render_scale(s, 3);
	bust_settings_resolution(s, &w, &h);
	CHECK(w == 1024 && h == 512 && bust_settings_render_scale(s) == 3, "the software renderer draws 3x at its 2x cap, keeping the choice: %dx%d", w, h);
	bust_settings_set_render_scale(s, BUST_RENDER_SCALE_MATCH);
	bust_settings_resolution(s, &w, &h);
	CHECK(w == 1024 && h == 512, "and MATCH for a 720-line window at 2x too: %dx%d", w, h);
	bust_settings_set_render_scale(s, 3);
	bust_settings_set_renderer(s, BUST_RENDERER_GL);
	bust_settings_take_changes(s);
	bust_settings_set_renderer(s, BUST_RENDERER_SOFTWARE);
	bust_settings_set_render_scale(s, 2);
	bust_settings_take_changes(s);
	bust_settings_set_render_scale(s, 3);
	bust_settings_take_changes(s);
	bust_settings_set_renderer(s, BUST_RENDERER_GL);
	bust_settings_resolution(s, &w, &h);
	CHECK(w == 1536 && h == 768, "4:3 at 3x under OpenGL: %dx%d", w, h);
	int flags = bust_settings_take_changes(s);
	CHECK((flags & BUST_SETTING_RESIZE) && (flags & BUST_SETTING_REPROJECT), "the resize and reproject flags (%d)", flags);
	CHECK(bust_settings_take_changes(s) == 0, "the flags are cleared");
	bust_settings_set_render_scale(s, 3);
	CHECK(bust_settings_take_changes(s) == 0, "an unchanged value raises nothing");
	bust_settings_set_render_scale(s, BUST_RENDER_SCALE_MATCH);
	bust_settings_resolution(s, &w, &h);
	CHECK(w == 1536 && h == 768, "4:3 matching a 720-line window: 3x (%dx%d)", w, h);
	bust_settings_set_aspect(s, BUST_ASPECT_FILL);
	bust_settings_resolution(s, &w, &h);
	CHECK(w == 1280 && h == 720, "filled, matching the window: %dx%d", w, h);
	/* The frame stays inside the device's largest image, and inside BUST_FRAME_SIDE_MAX whatever the window: the shape kept. */
	bust_settings_set_frame_limit(s, 1000);
	bust_settings_resolution(s, &w, &h);
	CHECK(w == 1000 && h == 562, "a 1280 x 720 frame inside a 1000 limit: %dx%d", w, h);
	bust_settings_set_frame_limit(s, 0);
	bust_settings_resolution(s, &w, &h);
	CHECK(w == 1280 && h == 720 && bust_settings_frame_limit(s) == BUST_FRAME_SIDE_MAX, "no device limit: %dx%d", w, h);
	bust_settings_set_window_size(s, 40000, 30000);
	bust_settings_resolution(s, &w, &h);
	CHECK(w == BUST_FRAME_SIDE_MAX && h == 12288, "a 40000 x 30000 window's frame: %dx%d", w, h);
	bust_settings_set_window_size(s, 1280, 720);
	bust_settings_resolution(s, &w, &h);
	CHECK(w == 1280 && h == 720, "the window back: %dx%d", w, h);
	bust_settings_take_changes(s);
	bust_settings_set_render_scale(s, 1);
	bust_settings_resolution(s, &w, &h);
	CHECK(w == 455 && h == 256, "filled at 1x: %dx%d", w, h);
	bust_settings_set_display_aspect(s, BUST_DISPLAY_ASPECT_4_3);
	bust_settings_window_size(s, &w, &h);
	CHECK(bust_display_aspect_of(w, h) == BUST_DISPLAY_ASPECT_4_3 && w < 1920, "the window moves to a 4:3 size under the desktop (%dx%d)", w, h);
	bust_settings_set_window_size(s, 1024, 512);
	bust_settings_resolution(s, &w, &h);
	CHECK(w == 513 && h == 256, "a 2:1 window at 1x is one pixel wider than the console's anamorphic shape (%dx%d)", w, h);

	/* The window resolutions offered: the display aspect's modes, under the desktop when windowed, the desktop alone
	 * borderless, every mode fullscreen; largest first. */
	static bust_display_mode const modes[] = { { 1920, 1080, 0 }, { 1280, 720, 0 }, { 1600, 900, 0 }, { 1024, 768, 0 }, { 2560, 1440, 0 }, { 800, 600, 0 } };
	bust_settings_set_display_modes(s, modes, 6, 1920, 1080);
	bust_settings_set_display_aspect(s, BUST_DISPLAY_ASPECT_16_9);
	bust_resolution c[BUST_DISPLAY_MODES_MAX];
	int n = bust_settings_window_choices(s, c, BUST_DISPLAY_MODES_MAX);
	CHECK(n == 2 && c[0].width == 1600 && c[1].width == 1280, "windowed 16:9: 1600 and 1280 (%d)", n);
	bust_settings_window_size(s, &w, &h);
	CHECK(w == 1600 && h == 900, "the aspect change takes the largest offered (%dx%d)", w, h);
	bust_settings_set_window_type(s, BUST_WINDOW_TYPE_FULLSCREEN);
	n = bust_settings_window_choices(s, c, BUST_DISPLAY_MODES_MAX);
	CHECK(n == 4 && c[0].width == 2560, "fullscreen 16:9: four modes, 2560 first (%d)", n);
	bust_settings_set_window_type(s, BUST_WINDOW_TYPE_BORDERLESS);
	bust_settings_window_size(s, &w, &h);
	CHECK(bust_settings_window_choices(s, c, BUST_DISPLAY_MODES_MAX) == 1 && w == 1920 && h == 1080, "borderless: the desktop (%dx%d)", w, h);
	bust_settings_set_window_type(s, BUST_WINDOW_TYPE_WINDOWED);
	bust_settings_set_window_size(s, 1280, 720);
	bust_settings_take_changes(s);

	/* The frame rates offered: the refresh rates of the display's modes at the window's size, ascending, MAX last, no 50 Hz
	 * beside 60 or more; a stored rate the display lacks draws at the largest offered below it (the smallest when none is),
	 * and the lock to the game's rate needs that rate offered. */
	{
		bust_settings *r = bust_settings_create();
		static bust_display_mode const rm[] = { { 1920, 1080, 60 }, { 1920, 1080, 144 }, { 1920, 1080, 50 }, { 1280, 720, 75 }, { 1920, 1080, 60 } };
		bust_settings_set_display_modes(r, rm, 5, 1920, 1080);
		int hz[BUST_RENDER_RATES_MAX];
		int k = bust_settings_rate_choices(r, hz, BUST_RENDER_RATES_MAX);
		CHECK(k == 6 && hz[0] == 30 && hz[1] == 60 && hz[2] == 90 && hz[3] == 120 && hz[4] == 144 && hz[5] == BUST_RENDER_RATE_MAX,
			"30, the desktop's rates and the caps below its top, its 50 Hz mode left out, UNLIMITED: 30 60 90 120 144 (%d)", k);
		CHECK(bust_settings_render_hz(r) == 60 && !bust_settings_lock_rate(r), "the default: drawn at 60, unlocked");
		bust_settings_set_render_rate(r, BUST_RENDER_RATE_ORIGINAL);
		bust_settings_set_lock_rate(r, 1);
		CHECK(bust_settings_render_hz(r) == 60 && !bust_settings_lock_rate(r), "a stored 50, not offered: drawn at 60, no lock (%d)", bust_settings_render_hz(r));
		bust_settings_set_render_rate(r, 100);
		CHECK(bust_settings_render_hz(r) == 90, "100 not offered: drawn at 90 (%d)", bust_settings_render_hz(r));
		bust_settings_set_render_rate(r, 30);
		CHECK(bust_settings_render_hz(r) == 30 && bust_settings_vsync(r) == 1, "30 chosen: drawn at 30 (%d)", bust_settings_render_hz(r));
		bust_settings_set_render_rate(r, 40);
		CHECK(bust_settings_render_hz(r) == 60, "a stored 40: 60, not 30 (%d)", bust_settings_render_hz(r));
		bust_settings_set_render_rate(r, 100);
		/* PS1 (ORIGINAL): 60 alone; a faster stored rate or MAX draws at 60, and leaving the type gives it back */
		bust_settings_set_preset(r, BUST_PRESET_ORIGINAL);
		k = bust_settings_rate_choices(r, hz, BUST_RENDER_RATES_MAX);
		CHECK(k == 1 && hz[0] == 60, "PS1: 60 (%d)", k);
		CHECK(bust_settings_render_hz(r) == 60, "PS1: a stored 100 draws at 60 (%d)", bust_settings_render_hz(r));
		bust_settings_set_render_rate(r, BUST_RENDER_RATE_MAX);
		CHECK(bust_settings_render_hz(r) == 60, "PS1: a stored MAX draws at 60 (%d)", bust_settings_render_hz(r));
		bust_settings_set_render_rate(r, 144);
		bust_settings_set_preset(r, BUST_PRESET_CUSTOM);
		CHECK(bust_settings_render_hz(r) == 144, "CUSTOM again: the stored 144 (%d)", bust_settings_render_hz(r));
		bust_settings_set_render_rate(r, BUST_RENDER_RATE_ORIGINAL);
		static bust_display_mode const phone[] = { { 1280, 720, 60 } };
		bust_settings_set_output(r, BUST_OUTPUT_DEVICE);
		bust_settings_set_display_modes(r, phone, 1, 1280, 720);
		k = bust_settings_rate_choices(r, hz, BUST_RENDER_RATES_MAX);
		CHECK(k == 2 && hz[0] == 30 && hz[1] == 60, "a 60 Hz screen offers 30 and 60, no UNLIMITED (%d)", k);
		CHECK(bust_settings_render_hz(r) == 60 && !bust_settings_lock_rate(r), "the stored 50 draws at 60, no lock");
		static bust_display_mode const tv50[] = { { 1280, 720, 50 } };
		bust_settings_set_display_modes(r, tv50, 1, 1280, 720);
		k = bust_settings_rate_choices(r, hz, BUST_RENDER_RATES_MAX);
		CHECK(k == 1 && hz[0] == 50, "a 50 Hz screen offers 50 alone (%d)", k);
		bust_settings_set_render_rate(r, BUST_RENDER_RATE_MAX);
		CHECK(bust_settings_render_hz(r) == 50, "a stored MAX draws at the one rate (%d)", bust_settings_render_hz(r));
		bust_settings_set_display_modes(r, phone, 1, 1280, 720);
		bust_settings_set_render_rate(r, BUST_RENDER_RATE_ORIGINAL);
		/* a device's screen: borderless at its own size whatever was saved */
		bust_settings_set_window_type(r, BUST_WINDOW_TYPE_WINDOWED);
		bust_settings_window_size(r, &w, &h);
		CHECK(bust_settings_window_type(r) == BUST_WINDOW_TYPE_BORDERLESS && w == 1280 && h == 720, "the device's screen (%dx%d)", w, h);
		/* a presentation output: fullscreen, every mode of the output whatever its shape */
		static bust_display_mode const tv[] = { { 3840, 2160, 30 }, { 1920, 1080, 60 }, { 1920, 1080, 50 }, { 1024, 768, 60 } };
		bust_settings_set_output(r, BUST_OUTPUT_PRESENTATION);
		bust_settings_set_display_modes(r, tv, 4, 3840, 2160);
		bust_resolution pc[BUST_DISPLAY_MODES_MAX];
		k = bust_settings_window_choices(r, pc, BUST_DISPLAY_MODES_MAX);
		CHECK(bust_settings_window_type(r) == BUST_WINDOW_TYPE_FULLSCREEN && k == 3 && pc[0].width == 3840 && pc[2].width == 1024,
			"presentation: the output's three sizes (%d)", k);
		bust_settings_set_window_size(r, 1920, 1080);
		k = bust_settings_rate_choices(r, hz, BUST_RENDER_RATES_MAX);
		CHECK(k == 2 && hz[0] == 30 && hz[1] == 60, "1920x1080 on the output: 30 and 60, its 50 Hz mode left out (%d)", k);
		bust_settings_destroy(r);
	}

	/* The graphics type. The defaults are CUSTOM; ORIGINAL (PS1) sets the console's look and CUSTOM gives back what was
	 * there. The window, the display aspect and the frame rate never leave a preset. */
	CHECK(bust_settings_preset(s) == BUST_PRESET_CUSTOM, "no preset by default");
	bust_settings_set_render_scale(s, 2);
	bust_settings_set_filter(s, BUST_FILTER_LINEAR);
	bust_settings_set_ps1_colour(s, 0);
	bust_settings_set_preset(s, BUST_PRESET_ORIGINAL);
	bust_settings_resolution(s, &w, &h);
	CHECK(w == 512 && h == 256, "ORIGINAL on a 1080-line desktop: the console's framebuffer at 1x, %dx%d", w, h);
	{
		bust_settings *t = bust_settings_create();
		bust_display_mode const m = { 800, 480, 60 };
		bust_settings_set_display_modes(t, &m, 1, 800, 480);
		bust_settings_set_preset(t, BUST_PRESET_ORIGINAL);
		int tw = 0, th = 0;
		bust_settings_resolution(t, &tw, &th);
		CHECK(tw == 512 && th == 256, "ORIGINAL on a 480-line display: 1x, %dx%d", tw, th);
		bust_settings_destroy(t);
	}
	CHECK(bust_settings_filter(s) == BUST_FILTER_NEAREST, "ORIGINAL: nearest filtering");
	CHECK(bust_settings_ps1_colour(s) == 1, "ORIGINAL: the console's colour");
	CHECK(bust_settings_aspect(s) == BUST_ASPECT_4_3, "ORIGINAL: a 4:3 picture");
	CHECK(bust_settings_present_mode(s) == BUST_PRESENT_FIT, "ORIGINAL: the fit");
	CHECK(bust_settings_renderer(s) == BUST_RENDERER_GL, "ORIGINAL: OpenGL");
	CHECK(bust_settings_preset(s) == BUST_PRESET_ORIGINAL, "the preset is ORIGINAL");
	CHECK(bust_settings_take_changes(s) & BUST_SETTING_RESIZE, "ORIGINAL raises the resize flag");
	bust_settings_set_window_size(s, 1600, 900);
	bust_settings_set_display_aspect(s, BUST_DISPLAY_ASPECT_4_3);
	bust_settings_set_window_type(s, BUST_WINDOW_TYPE_FULLSCREEN);
	bust_settings_set_render_rate(s, 60);
	bust_settings_set_vsync(s, 0);
	CHECK(bust_settings_preset(s) == BUST_PRESET_ORIGINAL, "the window, the display aspect, the frame rate and the vsync keep ORIGINAL");
	bust_settings_set_window_type(s, BUST_WINDOW_TYPE_WINDOWED);
	bust_settings_set_display_aspect(s, BUST_DISPLAY_ASPECT_16_9);
	bust_settings_set_render_rate(s, BUST_RENDER_RATE_ORIGINAL);
	bust_settings_set_vsync(s, 1);

	/* Changing one value by hand leaves ORIGINAL. */
	bust_settings_set_ps1_colour(s, 0);
	CHECK(bust_settings_preset(s) == BUST_PRESET_CUSTOM, "a hand change leaves ORIGINAL");
	bust_settings_set_ps1_colour(s, 1);
	CHECK(bust_settings_preset(s) == BUST_PRESET_CUSTOM, "putting it back by hand stays CUSTOM");

	/* CUSTOM after ORIGINAL restores the values from before it. */
	bust_settings_set_render_scale(s, 2);
	bust_settings_set_filter(s, BUST_FILTER_LINEAR);
	bust_settings_set_ps1_colour(s, 0);
	bust_settings_set_preset(s, BUST_PRESET_ORIGINAL);
	bust_settings_set_preset(s, BUST_PRESET_CUSTOM);
	CHECK(bust_settings_render_scale(s) == 2, "CUSTOM restores the render scale");
	CHECK(bust_settings_filter(s) == BUST_FILTER_NEAREST, "CUSTOM presents nearest (the upscale filter is the PS1 types' alone)");
	CHECK(bust_settings_ps1_colour(s) == 0, "CUSTOM restores the colour");

	/* COLOUR DEPTH's third value, the frame in 16 bits: no type's own, not the console's colour, kept by the file and by
	 * PS1 (CUSTOM)'s values */
	{
		bust_settings *const cd = bust_settings_create();
		bust_settings_set_preset(cd, BUST_PRESET_ENHANCED);
		bust_settings_set_colour_depth(cd, BUST_COLOUR_16);
		CHECK(bust_settings_colour_depth(cd) == BUST_COLOUR_16 && !bust_settings_ps1_colour(cd) && bust_settings_preset(cd) == BUST_PRESET_CUSTOM,
			"16-bit leaves ENHANCED and is not the console's colour");
		bust_settings_set_colour_depth(cd, BUST_COLOUR_COUNT);
		CHECK(bust_settings_colour_depth(cd) == BUST_COLOUR_16, "a depth past the last is not taken");
		char const *const cp = "/tmp/bust-test-settings-depth.txt";
		CHECK(bust_settings_save(cd, cp), "the save");
		bust_settings *const cl = bust_settings_create();
		bust_settings_load(cl, cp);
		CHECK(bust_settings_colour_depth(cl) == BUST_COLOUR_16 && bust_settings_preset(cl) == BUST_PRESET_CUSTOM, "16-bit survives the file (%d)", bust_settings_colour_depth(cl));
		FILE *const cf = fopen(cp, "a");
		if (cf) {
			fputs("ps1_colour 7\n", cf); fclose(cf);
		}
		bust_settings_load(cl, cp);
		CHECK(bust_settings_colour_depth(cl) == BUST_COLOUR_16, "a file's depth past the last is not taken (%d)", bust_settings_colour_depth(cl));
		remove(cp);
		bust_settings_destroy(cl);
		bust_settings_set_preset(cd, BUST_PRESET_PS1_CUSTOM);
		CHECK(bust_settings_colour_depth(cd) == BUST_COLOUR_PS1, "PS1 (CUSTOM) starts with the console's colour");
		bust_settings_set_colour_depth(cd, BUST_COLOUR_16);
		CHECK(bust_settings_preset(cd) == BUST_PRESET_PS1_CUSTOM, "16-bit by hand keeps PS1 (CUSTOM)");
		bust_settings_set_preset(cd, BUST_PRESET_ENHANCED);
		CHECK(bust_settings_colour_depth(cd) == BUST_COLOUR_24, "ENHANCED is 24-bit");
		bust_settings_set_preset(cd, BUST_PRESET_PS1_CUSTOM);
		CHECK(bust_settings_colour_depth(cd) == BUST_COLOUR_16, "PS1 (CUSTOM) brings its 16-bit back (%d)", bust_settings_colour_depth(cd));
		bust_settings_destroy(cd);
	}

	/* PS1 (CUSTOM): ORIGINAL's values, a hand change keeps the type, and its values come back after another type */
	{
		bust_settings *const pc = bust_settings_create();
		bust_settings_set_preset(pc, BUST_PRESET_PS1_CUSTOM);
		CHECK(bust_settings_render_scale(pc) == 1 && bust_settings_ps1_colour(pc) == 1 && bust_settings_aspect(pc) == BUST_ASPECT_4_3,
			"PS1 (CUSTOM) starts as ORIGINAL");
		bust_settings_set_render_scale(pc, 2);
		bust_settings_set_filter(pc, BUST_FILTER_LINEAR);
		CHECK(bust_settings_preset(pc) == BUST_PRESET_PS1_CUSTOM, "a hand change keeps PS1 (CUSTOM)");
		bust_settings_set_preset(pc, BUST_PRESET_ENHANCED);
		bust_settings_set_preset(pc, BUST_PRESET_PS1_CUSTOM);
		CHECK(bust_settings_render_scale(pc) == 2 && bust_settings_filter(pc) == BUST_FILTER_LINEAR, "its values come back (%dx)",
			bust_settings_render_scale(pc));
		char const *const pp = "/tmp/bust-test-ps1c.txt";
		bust_settings_set_preset(pc, BUST_PRESET_ORIGINAL);
		CHECK(bust_settings_render_scale(pc) == 1, "ORIGINAL is 1x again");
		CHECK(bust_settings_save(pc, pp), "the save");
		bust_settings *const pl = bust_settings_create();
		bust_settings_load(pl, pp);
		bust_settings_set_preset(pl, BUST_PRESET_PS1_CUSTOM);
		CHECK(bust_settings_render_scale(pl) == 2 && bust_settings_filter(pl) == BUST_FILTER_LINEAR, "PS1 (CUSTOM)'s values survive the file");
		bust_settings_save(pl, pp);
		bust_settings *const pm = bust_settings_create();
		bust_settings_load(pm, pp);
		CHECK(bust_settings_preset(pm) == BUST_PRESET_PS1_CUSTOM && bust_settings_render_scale(pm) == 2, "a file in PS1 (CUSTOM) loads as it");
		remove(pp);
		bust_settings_destroy(pc); bust_settings_destroy(pl); bust_settings_destroy(pm);
	}

	/* PERFORMANCE: the PS1 picture on OpenGL at the window's resolution, with the smooth motion (not the PS1 look's);
	 * the PS1 types keep the console's motion. */
	bust_settings_set_preset(s, BUST_PRESET_PERFORMANCE);
	CHECK(bust_settings_renderer(s) == BUST_RENDERER_GL && bust_settings_projection(s) == BUST_PROJECTION_ORIGINAL
		&& bust_settings_ps1_colour(s) == 1 && bust_settings_render_scale(s) == BUST_RENDER_SCALE_MATCH && !bust_settings_ps1_look(s),
		"PERFORMANCE: the PS1 picture at MATCH, smooth");
	bust_settings_set_preset(s, BUST_PRESET_ORIGINAL);
	CHECK(bust_settings_ps1_look(s), "PS1 (ORIGINAL): the PS1 look");
	bust_settings_set_preset(s, BUST_PRESET_PS1_CUSTOM);
	CHECK(bust_settings_ps1_look(s), "PS1 (CUSTOM): the PS1 look");
	bust_settings_set_preset(s, BUST_PRESET_CUSTOM);
	CHECK(bust_settings_renderer(s) == BUST_RENDERER_GL, "CUSTOM restores the renderer (GL: its values came from hand changes under ORIGINAL)");

	/* The preset survives a save and a load; a hand-edited file that says
	 * ORIGINAL with other values is CUSTOM. */
	bust_settings_set_alt_song(s, 1);
	CHECK(bust_settings_menu_buttons(s, BUST_PAD_CROSS | BUST_PAD_UP) == (BUST_PAD_CROSS | BUST_PAD_UP), "Cross confirms by default");
	bust_settings_set_menu_confirm(s, BUST_MENU_CONFIRM_CIRCLE);
	CHECK(bust_settings_menu_buttons(s, BUST_PAD_CROSS | BUST_PAD_UP) == (BUST_PAD_CIRCLE | BUST_PAD_UP) &&
		bust_settings_menu_buttons(s, BUST_PAD_CIRCLE) == BUST_PAD_CROSS &&
		bust_settings_menu_buttons(s, BUST_PAD_CIRCLE | BUST_PAD_CROSS) == (BUST_PAD_CIRCLE | BUST_PAD_CROSS), "the Japanese confirm trades the two");
	bust_settings_set_show_logos(s, 0);
	bust_settings_set_preset(s, BUST_PRESET_ORIGINAL);
	bust_settings_set_window_type(s, BUST_WINDOW_TYPE_FULLSCREEN);
	bust_settings_set_window_size(s, 1600, 900);
	char const *const ppath = "/tmp/bust-test-settings.txt";
	CHECK(bust_settings_save(s, ppath), "the save");
	bust_settings *ps2 = bust_settings_create();
	CHECK(bust_settings_load(ps2, ppath), "the load");
	CHECK(bust_settings_preset(ps2) == BUST_PRESET_ORIGINAL, "the preset survives the file");
	CHECK(bust_settings_alt_song(ps2) == 1, "the song variant survives the file");
	CHECK(bust_settings_menu_confirm(ps2) == BUST_MENU_CONFIRM_CIRCLE && !bust_settings_show_logos(ps2) && bust_settings_show_intro(ps2),
		"the menu confirm and the start switches survive the file");
	CHECK(bust_settings_ps1_colour(ps2) == 1 && bust_settings_aspect(ps2) == BUST_ASPECT_4_3,
		"the colour and the aspect survive the file");
	bust_settings_window_size(ps2, &w, &h);
	CHECK(bust_settings_window_type(ps2) == BUST_WINDOW_TYPE_FULLSCREEN && w == 1600 && h == 900
		&& bust_settings_display_aspect(ps2) == BUST_DISPLAY_ASPECT_16_9, "the window survives the file (%dx%d)", w, h);
	FILE *f = fopen(ppath, "a");
	if (f) {
		fputs("filter 1\n", f); fclose(f);
	}
	bust_settings *const ps3 = bust_settings_create();
	bust_settings_load(ps3, ppath);
	CHECK(bust_settings_preset(ps3) == BUST_PRESET_CUSTOM, "an edited ORIGINAL file is CUSTOM");
	bust_settings_destroy(ps2);
	bust_settings_destroy(ps3);
	remove(ppath);
	/* PS1 (ORIGINAL) saved at 2x by an earlier version loads as the preset at 1x */
	CHECK(bust_settings_save(s, ppath), "the save");
	f = fopen(ppath, "a");
	if (f) {
		fputs("render_scale 2\n", f); fclose(f);
	}
	bust_settings *const ps4 = bust_settings_create();
	bust_settings_load(ps4, ppath);
	CHECK(bust_settings_preset(ps4) == BUST_PRESET_ORIGINAL && bust_settings_render_scale(ps4) == 1,
		"an ORIGINAL file at 2x is ORIGINAL at 1x (%d, %dx)", bust_settings_preset(ps4), bust_settings_render_scale(ps4));
	bust_settings_destroy(ps4);
	remove(ppath);
	/* a file of an earlier version: its framebuffer height is the render scale */
	f = fopen(ppath, "w");
	if (f) {
		fputs("resolution 1024 512\nwindow_scale 3\n", f); fclose(f);
	}
	bust_settings *const old = bust_settings_create();
	bust_settings_load(old, ppath);
	CHECK(bust_settings_render_scale(old) == 2, "an old file's 1024x512 is 2x (%d)", bust_settings_render_scale(old));
	bust_settings_destroy(old);
	remove(ppath);
	bust_settings_set_window_type(s, BUST_WINDOW_TYPE_WINDOWED);
	bust_settings_set_preset(s, BUST_PRESET_CUSTOM);
	bust_settings_take_changes(s);

	/* The ENHANCED preset: the window's own resolution, the float projection, no dither, a filtered picture, and the
	 * original's painter's sorting, lighting and fog. */
	CHECK(bust_settings_projection(s) == BUST_PROJECTION_ORIGINAL && bust_settings_depth(s) == BUST_DEPTH_KIND_SORT,
		"the original projection and sorting by default");
	bust_settings_set_render_scale(s, 3);
	bust_settings_set_filter(s, BUST_FILTER_LINEAR);
	bust_settings_take_changes(s);
	bust_settings_set_preset(s, BUST_PRESET_ENHANCED);
	bust_settings_resolution(s, &w, &h);
	bust_settings_window_size(s, &n, NULL);
	CHECK(bust_settings_render_scale(s) == BUST_RENDER_SCALE_MATCH && w == n, "ENHANCED: the window's resolution (%dx%d)", w, h);
	CHECK(bust_settings_projection(s) == BUST_PROJECTION_ENHANCED, "ENHANCED: the float projection");
	CHECK(bust_settings_depth(s) == BUST_DEPTH_KIND_REFINED, "ENHANCED: the sort with the dancers' own depth");
	CHECK(bust_settings_texturing(s) == BUST_TEXTURING_PERSPECTIVE, "ENHANCED: perspective-correct textures");
	CHECK(bust_settings_fog(s) == BUST_FOG_OFF && bust_settings_lighting(s) == BUST_LIGHTING_SOFT, "ENHANCED: no depth fog, the SOFT light");
	CHECK(bust_settings_filter(s) == BUST_FILTER_NEAREST && bust_settings_ps1_colour(s) == 0
		&& bust_settings_aspect(s) == BUST_ASPECT_FILL, "ENHANCED: nearest, no dither, fills the window");
	flags = bust_settings_take_changes(s);
	CHECK((flags & BUST_SETTING_RESIZE) && (flags & BUST_SETTING_REPROJECT),
		"ENHANCED raises the resize and reproject flags (%d)", flags);
	/* Preset to preset keeps what the player had before the first. */
	bust_settings_set_preset(s, BUST_PRESET_ORIGINAL);
	CHECK(bust_settings_projection(s) == BUST_PROJECTION_ORIGINAL && bust_settings_ps1_colour(s) == 1,
		"ORIGINAL from ENHANCED");
	CHECK(bust_settings_texturing(s) == BUST_TEXTURING_AFFINE, "ORIGINAL: the console's affine mapping");
	bust_settings_set_preset(s, BUST_PRESET_CUSTOM);
	CHECK(bust_settings_render_scale(s) == 3, "CUSTOM still restores the player's own values");
	/* Choosing the projection by hand leaves a preset. */
	bust_settings_set_preset(s, BUST_PRESET_ENHANCED);
	bust_settings_set_projection(s, BUST_PROJECTION_ORIGINAL);
	CHECK(bust_settings_preset(s) == BUST_PRESET_CUSTOM, "a hand change of the projection leaves ENHANCED");
	/* The file keeps the preset and the new values. */
	bust_settings_set_preset(s, BUST_PRESET_ENHANCED);
	char const *const epath = "/tmp/bust-test-settings-enh.txt";
	CHECK(bust_settings_save(s, epath), "the save (enhanced)");
	bust_settings *const es = bust_settings_create();
	CHECK(bust_settings_load(es, epath), "the load (enhanced)");
	CHECK(bust_settings_preset(es) == BUST_PRESET_ENHANCED && bust_settings_projection(es) == BUST_PROJECTION_ENHANCED,
		"ENHANCED survives the file");
	bust_settings_destroy(es);
	remove(epath);
	bust_settings_set_preset(s, BUST_PRESET_CUSTOM);
	bust_settings_take_changes(s);

	/* The volumes are clamped to 0..100. */
	bust_settings_set_music_volume(s, 500);
	CHECK(bust_settings_music_volume(s) == 100, "the music volume %d",
		bust_settings_music_volume(s));
	bust_settings_set_sfx_volume(s, -20);
	CHECK(bust_settings_sfx_volume(s) == 0, "the sfx volume %d",
		bust_settings_sfx_volume(s));

	/* The input map: the actions' default keys (two at most), a key serving a menu action and a play action. */
	bust_input_map const *const map = bust_settings_input_map(s);
	CHECK(map != NULL, "the input map");
	if (map) {
		CHECK(bust_input_map_key(map, BUST_ACTION_CONFIRM, 0) == BUST_KEY_ENTER && bust_input_map_key(map, BUST_ACTION_CONFIRM, 1) == 'c', "confirm: Enter, C");
		CHECK(bust_input_map_key(map, BUST_ACTION_BACK, 0) == BUST_KEY_BACKSPACE && bust_input_map_key(map, BUST_ACTION_BACK, 1) == BUST_INPUT_NONE, "back: Backspace");
		CHECK(bust_input_map_key(map, BUST_ACTION_PAUSE, 0) == 'p' && bust_input_map_key(map, BUST_ACTION_PAUSE, 1) == BUST_INPUT_NONE, "pause: P");
		CHECK(bust_input_map_key(map, BUST_ACTION_ESCAPE, 0) == BUST_KEY_ESCAPE && !strcmp(bust_action_name(BUST_ACTION_ESCAPE), "ESCAPE"), "escape: Esc");
		CHECK(bust_input_map_has(map, BUST_ACTION_UP, BUST_KEY_UP) && bust_input_map_has(map, BUST_ACTION_RIGHT, BUST_KEY_RIGHT), "the arrows");
		CHECK(bust_input_map_has(map, BUST_ACTION_SQUARE, ' ') && bust_input_map_has(map, BUST_ACTION_CIRCLE, 'c') &&
			bust_input_map_has(map, BUST_ACTION_TRIANGLE, 'z') && bust_input_map_has(map, BUST_ACTION_CROSS, 'x'), "the moves: C MOVE 1, X MOVE 2, Z ATTACK");
		CHECK(bust_input_map_has(map, BUST_ACTION_L1, 'q') && bust_input_map_has(map, BUST_ACTION_R1, 'e') && bust_input_map_has(map, BUST_ACTION_L2, '1'), "the shoulders");
		CHECK(!bust_input_map_bound(map, 0) && bust_input_map_key(map, -1, 0) == BUST_INPUT_NONE, "an unbound key, a bad action");

		/* the keys as pad bits: on a menu Enter and C confirm (Cross), Backspace goes back, Esc is no button, Z does nothing;
		 * in a battle Enter does nothing, C is Cross, P is Start, Esc no button (ESCAPE is read as an action) */
		u8 k[BUST_KEY_COUNT / 8];
#define PRESS(key) (memset(k, 0, sizeof k), k[(key) / 8] = (u8)(1u << ((key) % 8)), k)
		CHECK(bust_input_map_pad(map, PRESS(BUST_KEY_ENTER), true) == BUST_PAD_CROSS, "menu: Enter confirms");
		CHECK(bust_input_map_pad(map, PRESS('c'), true) == BUST_PAD_CROSS, "menu: C confirms");
		CHECK(bust_input_map_pad(map, PRESS(BUST_KEY_BACKSPACE), true) == BUST_PAD_BACK, "menu: Backspace goes back");
		CHECK(bust_input_map_pad(map, PRESS(BUST_KEY_ESCAPE), true) == 0, "menu: Esc is no button");
		CHECK(bust_input_map_pad(map, PRESS('p'), true) == BUST_PAD_START, "menu: P is Start");
		CHECK(bust_input_map_pad(map, PRESS('c'), true) == BUST_PAD_CROSS, "menu: C confirms, the Circle move no back");
		CHECK(bust_input_map_pad(map, PRESS(' '), true) == BUST_PAD_SQUARE, "menu: Square");
		CHECK(bust_input_map_pad(map, PRESS(BUST_KEY_ENTER), false) == 0, "battle: Enter never pauses");
		CHECK(bust_input_map_pad(map, PRESS('x'), false) == BUST_PAD_CROSS && bust_input_map_pad(map, PRESS('c'), false) == BUST_PAD_CIRCLE, "battle: X is Cross, C is Circle");
		CHECK(bust_input_map_pad(map, PRESS(BUST_KEY_ESCAPE), false) == 0, "battle: Esc is no button");
		CHECK(bust_input_map_pad(map, PRESS('p'), false) == BUST_PAD_START, "battle: P pauses");
		CHECK(bust_input_map_action(map, PRESS(BUST_KEY_ESCAPE), BUST_ACTION_ESCAPE), "Esc is ESCAPE");
		CHECK(bust_input_map_pad(map, PRESS(BUST_KEY_TAB), false) == 0 && bust_input_map_pad(map, PRESS(BUST_KEY_TAB), true) == BUST_PAD_SELECT,
			"Tab is Select on a menu (HELP / COSTUME), nothing in a battle");
		CHECK(bust_input_map_action(map, PRESS(BUST_KEY_BACKSPACE), BUST_ACTION_BACK), "Backspace is BACK");
#undef PRESS
	}

	/* Assigning: the new key goes first and the old first second; a key the action holds becomes its only one; the key leaves
	 * the other actions of its kind, not those of the other kind. */
	bust_input_map one;
	bust_input_map_default(&one);
	bust_input_map_assign(&one, 'v', BUST_ACTION_CONFIRM);
	CHECK(bust_input_map_key(&one, BUST_ACTION_CONFIRM, 0) == 'v' && bust_input_map_key(&one, BUST_ACTION_CONFIRM, 1) == BUST_KEY_ENTER, "assign: V, Enter");
	bust_input_map_assign(&one, 'v', BUST_ACTION_CONFIRM);
	CHECK(bust_input_map_key(&one, BUST_ACTION_CONFIRM, 0) == 'v' && bust_input_map_key(&one, BUST_ACTION_CONFIRM, 1) == BUST_INPUT_NONE, "assign again: V alone");
	bust_input_map_assign(&one, 'z', BUST_ACTION_UP);
	CHECK(bust_input_map_has(&one, BUST_ACTION_UP, 'z') && !bust_input_map_has(&one, BUST_ACTION_CIRCLE, 'z'), "Z leaves Circle for Up");
	bust_input_map_assign(&one, BUST_KEY_HID(58), BUST_ACTION_BACK);   /* F1 */
	bust_input_map_assign(&one, BUST_KEY_HID(58), BUST_ACTION_SQUARE);
	CHECK(bust_input_map_has(&one, BUST_ACTION_BACK, BUST_KEY_HID(58)) && bust_input_map_has(&one, BUST_ACTION_SQUARE, BUST_KEY_HID(58)), "F1 is BACK and Square");
	CHECK(!strcmp(bust_key_name(BUST_KEY_HID(58)), "F1") && !strcmp(bust_key_name('c'), "C") && !strcmp(bust_key_name(BUST_KEY_ENTER), "ENTER"),
		"the key names");

	/* The map survives a save and load. */
	bust_settings_set_input_map(s, &one);
	char const *const path = "bust_test_settings.txt";
	CHECK(bust_settings_save(s, path), "save");
	bust_settings *s2 = bust_settings_create();
	CHECK(bust_settings_load(s2, path), "load");
	if (s2) {
		int w1 = 0, h1 = 0;
		bust_settings_resolution(s, &w1, &h1);
		bust_settings_resolution(s2, &w, &h);
		CHECK(w == w1 && h == h1, "the loaded framebuffer %dx%d (%dx%d)", w, h, w1, h1);
		/* a save from before the 512x256 console shape (1280 x 600): 2x */
		FILE *const old_file = fopen("bust_test_settings_old.txt", "w");
		if (old_file) {
			fputs("resolution 1280 600\n", old_file); fclose(old_file);
		}
		bust_settings *const s3 = bust_settings_create();
		CHECK(bust_settings_load(s3, "bust_test_settings_old.txt"), "load the old save");
		CHECK(bust_settings_render_scale(s3) == 2, "the old console shape migrates: %dx", bust_settings_render_scale(s3));
		bust_settings_destroy(s3);
		remove("bust_test_settings_old.txt");
		CHECK(!memcmp(bust_settings_input_map(s2), &one, sizeof one), "the whole map survives the save");
		bust_settings_destroy(s2);
	}
	remove(path);

	/* A file from before keys were actions (key -> pad button lines): the bindings the old defaults lacked carry over to the
	 * action their button meant (Start is CONFIRM), the rest are the new defaults. */
	FILE *const old2 = fopen(path, "w");
	if (old2) {
		fprintf(old2, "input_map 2\nkey 13 %d\nkey 8 %d\nkey 102 %d\nkey 118 %d\nkey 99 %d\n",
			BUST_PAD_START, BUST_PAD_SELECT, BUST_PAD_RIGHT, BUST_PAD_START, BUST_PAD_CROSS);
		fclose(old2);
	}
	bust_settings *const s5 = bust_settings_create();
	CHECK(bust_settings_load(s5, path), "load an old file");
	bust_input_map const *const m5 = bust_settings_input_map(s5);
	CHECK(bust_input_map_key(m5, BUST_ACTION_CONFIRM, 0) == 'v' && bust_input_map_key(m5, BUST_ACTION_CONFIRM, 1) == BUST_KEY_ENTER, "V (was Start) is CONFIRM");
	CHECK(bust_input_map_key(m5, BUST_ACTION_RIGHT, 0) == 'f' && bust_input_map_key(m5, BUST_ACTION_RIGHT, 1) == BUST_KEY_RIGHT, "F joins Right");
	CHECK(bust_input_map_has(m5, BUST_ACTION_BACK, BUST_KEY_BACKSPACE) && !bust_input_map_has(m5, BUST_ACTION_SELECT, BUST_KEY_BACKSPACE), "Backspace (the old default Select) is BACK");
	CHECK(bust_input_map_has(m5, BUST_ACTION_PAUSE, 'p') && !bust_input_map_has(m5, BUST_ACTION_PAUSE, BUST_KEY_ENTER), "Enter never pauses");
	bust_settings_destroy(s5);
	remove(path);

	/* A file from before ESCAPE (input_map 3, actions 0..14): Esc leaves BACK and PAUSE for ESCAPE, the rest as saved. */
	FILE *const old3 = fopen(path, "w");
	if (old3) {
		fprintf(old3, "input_map 3\nbind 0 13 99\nbind 1 27 8\nbind 2 27 112\nbind 7 32 -1\n");
		fclose(old3);
	}
	bust_settings *const s6 = bust_settings_create();
	CHECK(bust_settings_load(s6, path), "load an input_map 3 file");
	bust_input_map const *const m6 = bust_settings_input_map(s6);
	CHECK(bust_input_map_key(m6, BUST_ACTION_BACK, 0) == BUST_KEY_BACKSPACE && bust_input_map_key(m6, BUST_ACTION_BACK, 1) == BUST_INPUT_NONE, "BACK: Backspace alone");
	CHECK(bust_input_map_key(m6, BUST_ACTION_PAUSE, 0) == 'p' && bust_input_map_key(m6, BUST_ACTION_PAUSE, 1) == BUST_INPUT_NONE, "PAUSE: P alone");
	CHECK(bust_input_map_key(m6, BUST_ACTION_ESCAPE, 0) == BUST_KEY_ESCAPE, "ESCAPE: Esc");
	bust_settings_destroy(s6);
	remove(path);
	/* Esc is fixed: neither Esc to another action nor a key to ESCAPE is taken */
	bust_input_map two;
	bust_input_map_default(&two);
	bust_input_map_assign(&two, BUST_KEY_ESCAPE, BUST_ACTION_BACK);
	CHECK(!bust_input_map_has(&two, BUST_ACTION_BACK, BUST_KEY_ESCAPE) && bust_input_map_key(&two, BUST_ACTION_ESCAPE, 0) == BUST_KEY_ESCAPE, "Esc to BACK refused");
	bust_input_map_assign(&two, 'c', BUST_ACTION_ESCAPE);
	CHECK(bust_input_map_has(&two, BUST_ACTION_CONFIRM, 'c') && bust_input_map_has(&two, BUST_ACTION_CIRCLE, 'c') && !bust_input_map_has(&two, BUST_ACTION_ESCAPE, 'c'), "C to ESCAPE refused");

	/* Each window type keeps its last size: WINDOWED 1600 x 900, FULLSCREEN 2560 x 1440, back and forth. */
	{
		bust_settings *written = bust_settings_create();
		bust_display_mode const m[3] = { { 2560, 1440, 60 }, { 1920, 1080, 60 }, { 1600, 900, 60 } };
		bust_settings_set_display_modes(written, m, 3, 2560, 1440);
		bust_settings_set_window_type(written, BUST_WINDOW_TYPE_WINDOWED);
		bust_settings_set_window_size(written, 1600, 900);
		bust_settings_set_window_type(written, BUST_WINDOW_TYPE_FULLSCREEN);
		bust_settings_set_window_size(written, 2560, 1440);
		bust_settings_set_window_type(written, BUST_WINDOW_TYPE_WINDOWED);
		int ww = 0, wh = 0;
		bust_settings_window_size(written, &ww, &wh);
		CHECK(ww == 1600 && wh == 900, "WINDOWED gets its 1600 x 900 back (%dx%d)", ww, wh);
		bust_settings_set_window_type(written, BUST_WINDOW_TYPE_FULLSCREEN);
		bust_settings_window_size(written, &ww, &wh);
		CHECK(ww == 2560 && wh == 1440, "FULLSCREEN its 2560 x 1440 (%dx%d)", ww, wh);
		CHECK(bust_settings_save(written, "bust_test_window_types.txt"), "save");
		bust_settings *w2 = bust_settings_create();
		bust_settings_set_display_modes(w2, m, 3, 2560, 1440);
		CHECK(bust_settings_load(w2, "bust_test_window_types.txt"), "load");
		bust_settings_set_window_type(w2, BUST_WINDOW_TYPE_WINDOWED);
		bust_settings_window_size(w2, &ww, &wh);
		CHECK(ww == 1600 && wh == 900, "and after a save and load (%dx%d)", ww, wh);
		remove("bust_test_window_types.txt");
		bust_settings_destroy(w2);
		bust_settings_destroy(written);
	}

	/* The renderer takes its size from the settings. */
	bust_renderer *const r = bust_gfx_create(512, 256);
	CHECK(r != NULL, "the renderer");
	if (r) {
		bust_gfx_resize(r, 1024, 512);
		CHECK(bust_gfx_width(r) == 1024 && bust_gfx_height(r) == 512,
			"the resized renderer %dx%d", bust_gfx_width(r), bust_gfx_height(r));
		/* The depth mode: the original sorts, a Z buffer resolves per
		 * pixel. */
		CHECK(bust_gfx_depth_mode(r) == BUST_DEPTH_SORT, "the default depth mode");
		bust_gfx_set_depth_mode(r, BUST_DEPTH_BUFFER);
		CHECK(bust_gfx_depth_mode(r) == BUST_DEPTH_BUFFER, "the z buffer mode");
		bust_gfx_destroy(r);
	}

	/* Lighting: the original's vertex lighting is the default; OFF is the unlit alternative; both presets restore the original's. */
	{
		bust_settings *const l = bust_settings_create();
		CHECK(bust_settings_lighting(l) == BUST_LIGHTING_ORIGINAL, "the default lighting is the original's");
		bust_settings_set_lighting(l, 7);
		CHECK(bust_settings_lighting(l) == BUST_LIGHTING_ORIGINAL, "an invalid lighting value is ignored");
		bust_settings_set_lighting(l, BUST_LIGHTING_OFF);
		CHECK(bust_settings_lighting(l) == BUST_LIGHTING_OFF, "lighting can be turned off");
		CHECK(bust_settings_preset(l) == BUST_PRESET_CUSTOM, "changing the lighting leaves the preset");
		char const *const lp = "/tmp/bust-test-lighting.txt";
		CHECK(bust_settings_save(l, lp), "the settings save");
		bust_settings *const l2 = bust_settings_create();
		bust_settings_load(l2, lp);
		CHECK(bust_settings_lighting(l2) == BUST_LIGHTING_OFF, "the lighting round-trips through the file");
		bust_settings_set_preset(l, BUST_PRESET_ORIGINAL);
		CHECK(bust_settings_lighting(l) == BUST_LIGHTING_ORIGINAL, "the Original preset restores the original's lighting");
		remove(lp);
		bust_settings_destroy(l2);
		bust_settings_destroy(l);
	}

	/* Browsing the graphics type on the screen's staged copy: a type passed over leaves nothing behind (the button icons
	 * must not stay on ORIGINAL after going past PS1 (ORIGINAL)) */
	{
		bust_settings *const base = bust_settings_create();
		bust_settings_set_preset(base, BUST_PRESET_ENHANCED);
		bust_settings_set_icon_brand(base, "xbox");
		bust_settings_set_show_fps(base, 0);
		bust_settings *const st = bust_settings_clone(base), *const perf = bust_settings_clone(base);
		bust_settings_set_preset(perf, BUST_PRESET_PERFORMANCE);
		bust_settings_set_show_fps(st, 1);   /* another row edited in the same visit */
		bust_settings_choose_preset(st, base, BUST_PRESET_ORIGINAL);
		CHECK(!strcmp(bust_settings_icon_brand(st), "original") && bust_settings_preset(st) == BUST_PRESET_ORIGINAL, "PS1 (ORIGINAL) staged with its icons");
		bust_settings_choose_preset(st, base, BUST_PRESET_PS1_CUSTOM);
		bust_settings_choose_preset(st, base, BUST_PRESET_PERFORMANCE);
		CHECK(!strcmp(bust_settings_icon_brand(st), "xbox"), "passing the PS1 types leaves the icons as they were (%s)", bust_settings_icon_brand(st));
		CHECK(bust_settings_graphics_equal(st, perf), "PERFORMANCE staged as from the opened settings");
		CHECK(bust_settings_show_fps(st) == 1, "the visit's other rows stay");
		bust_settings_choose_preset(st, base, BUST_PRESET_ENHANCED);
		CHECK(bust_settings_graphics_equal(st, base), "back on the opened type: its values exactly");
		CHECK(!strcmp(bust_settings_icon_brand(base), "xbox") && bust_settings_preset(base) == BUST_PRESET_ENHANCED, "the opened settings untouched");
		/* a PS1 type applied, then left another time: the icons it replaced come back, also through the file */
		bust_settings_set_preset(base, BUST_PRESET_ORIGINAL);
		CHECK(!strcmp(bust_settings_icon_brand(base), "original"), "PS1 (ORIGINAL) applied brings its icons");
		bust_settings *const later = bust_settings_clone(base);
		bust_settings_choose_preset(later, base, BUST_PRESET_PERFORMANCE);
		CHECK(!strcmp(bust_settings_icon_brand(later), "xbox"), "leaving the PS1 types gives back the icons before (%s)", bust_settings_icon_brand(later));
		bust_settings_set_preset(base, BUST_PRESET_ENHANCED);
		CHECK(!strcmp(bust_settings_icon_brand(base), "xbox"), "so does a type set directly (%s)", bust_settings_icon_brand(base));
		bust_settings_destroy(later);
		bust_settings_destroy(perf);
		bust_settings_destroy(st);
		bust_settings_destroy(base);
	}

	bust_settings_destroy(s);
	printf("%s\n", failures ? "FAILURES" : "OK");

	{   /* ORIENTATION: landscape by default, kept in the file, the change told (the window is made again) */
		bust_settings *const o = bust_settings_create();
		CHECK(bust_settings_orientation(o) == BUST_ORIENT_LANDSCAPE, "landscape by default");
		bust_settings_take_changes(o);
		bust_settings_set_orientation(o, BUST_ORIENT_PORTRAIT);
		CHECK(bust_settings_orientation(o) == BUST_ORIENT_PORTRAIT && (bust_settings_take_changes(o) & BUST_SETTING_ORIENT), "portrait chosen, the change told");
		bust_settings_set_orientation(o, 7);
		CHECK(bust_settings_orientation(o) == BUST_ORIENT_PORTRAIT, "an unknown value refused");
		char const *const orient_path = "build/test_settings_orientation.txt";
		CHECK(bust_settings_save(o, orient_path), "saved");
		bust_settings *const reread = bust_settings_create();
		CHECK(bust_settings_load(reread, orient_path) && bust_settings_orientation(reread) == BUST_ORIENT_PORTRAIT, "read back");
		bust_settings_destroy(reread);
		bust_settings_destroy(o);
	}

	/* DITHERING follows the graphics type: off on a fresh file (CUSTOM) and under PERFORMANCE and ENHANCED, on under the PS1
	 * types; CUSTOM keeps what it had; a reset gives the type's; a phone the same. */
	{
		bust_settings *d = bust_settings_create();
		CHECK(bust_settings_preset(d) == BUST_PRESET_CUSTOM && !bust_settings_dither(d), "a fresh file: CUSTOM, no dither");
		int const order[] = { BUST_PRESET_ORIGINAL, BUST_PRESET_PERFORMANCE, BUST_PRESET_PS1_CUSTOM, BUST_PRESET_ENHANCED, BUST_PRESET_ORIGINAL };
		int const want[] = { 1, 0, 1, 0, 1 };
		for (int i = 0; i < 5; i++) {
			bust_settings_set_preset(d, order[i]);
			CHECK(bust_settings_dither(d) == want[i], "type %d: dither %d (want %d)", order[i], bust_settings_dither(d), want[i]);
		}
		bust_settings_set_preset(d, BUST_PRESET_CUSTOM);
		CHECK(bust_settings_dither(d) == 1, "CUSTOM keeps the dither it had");
		bust_settings_set_preset(d, BUST_PRESET_PERFORMANCE);
		bust_settings_set_dither(d, 1);
		CHECK(bust_settings_preset(d) == BUST_PRESET_PERFORMANCE && bust_settings_dither(d) == 1, "the row stays free: PERFORMANCE with the dither turned on");
		bust_settings *r = bust_settings_defaults(d);
		CHECK(r && !bust_settings_dither(r), "a reset under PERFORMANCE: no dither");
		bust_settings_destroy(r);
		bust_settings_destroy(d);
		bust_settings *ph = bust_settings_create();
		bust_settings_set_device(ph, BUST_OS_ANDROID, false);
		CHECK(bust_settings_dither(ph) == (bust_settings_preset(ph) == BUST_PRESET_ORIGINAL), "a phone's fresh file: type %d, dither %d",
			bust_settings_preset(ph), bust_settings_dither(ph));
		bust_settings_set_preset(ph, BUST_PRESET_ORIGINAL);
		CHECK(bust_settings_dither(ph) == 1, "a phone under PS1 ORIGINAL: dithered");
		bust_settings_destroy(ph);
	}

	/* A machine of one graphics set: the PS1 look's values on the engine's rasteriser, the console's colour and the frame
	 * for its screen, whatever the settings held, a graphics type or a file says; RENDER ASPECT and DITHERING stay the
	 * player's, through a file and a reset */
	{
		bust_settings *const d = bust_settings_create();
		bust_settings_set_preset(d, BUST_PRESET_ENHANCED);
		bust_settings_set_tex_upscale(d, 3);
		bust_settings_set_font_smooth(d, BUST_FONT_SMOOTH_ON);
		bust_settings_set_vsync(d, 0);
		char const *const fp = "/tmp/bust-test-settings-fixed.txt";
		CHECK(bust_settings_save(d, fp), "the save");
		bust_display_mode const m = { 480, 272, 60 };
		bust_settings_set_display_modes(d, &m, 1, 480, 272);
		CHECK(!bust_settings_fixed_set(d), "no fixed set unless told");
		bust_settings_set_fixed_set(d, true);
		#define FIXED(S) (bust_settings_fixed_set(S) && bust_settings_ps1_look(S) && bust_settings_ps1_colour(S) && bust_settings_render_scale(S) == 1 \
			&& bust_settings_projection(S) == BUST_PROJECTION_ORIGINAL && bust_settings_depth(S) == BUST_DEPTH_KIND_SORT \
			&& bust_settings_texturing(S) == BUST_TEXTURING_AFFINE && bust_settings_lighting(S) == BUST_LIGHTING_ORIGINAL \
			&& bust_settings_fog(S) == BUST_FOG_ORIGINAL && bust_settings_renderer(S) == BUST_RENDERER_SOFTWARE \
			&& bust_settings_filter(S) == BUST_FILTER_NEAREST && bust_settings_present_mode(S) == BUST_PRESENT_FIT \
			&& bust_settings_tex_upscale(S) == BUST_TEX_UPSCALE_OFF && bust_settings_font_smooth(S) == BUST_FONT_SMOOTH_OFF && bust_settings_vsync(S) == 1)
		CHECK(FIXED(d), "the set over ENHANCED's values (type %d, depth %d, scale %d)", bust_settings_preset(d), bust_settings_colour_depth(d), bust_settings_render_scale(d));
		CHECK(bust_settings_aspect(d) == BUST_ASPECT_FILL && !bust_settings_dither(d), "the aspect and the dither as they stood (%d, %d)", bust_settings_aspect(d), bust_settings_dither(d));
		int w = 0, h = 0;
		bust_settings_resolution(d, &w, &h);
		CHECK(w == 452 && h == 256, "the frame for a 480 x 272 screen, whatever the window's size held: %d x %d", w, h);
		bust_settings_set_aspect(d, BUST_ASPECT_4_3);
		bust_settings_resolution(d, &w, &h);
		CHECK(FIXED(d) && bust_settings_aspect(d) == BUST_ASPECT_4_3 && w == 512 && h == 256, "4:3 chosen: the set stays, the console's frame (%d x %d)", w, h);
		bust_settings_set_dither(d, 1);
		CHECK(FIXED(d) && bust_settings_dither(d) == 1, "the dither turned on: the set stays");
		bust_settings_set_preset(d, BUST_PRESET_ENHANCED);
		CHECK(FIXED(d) && bust_settings_dither(d) == 1 && bust_settings_aspect(d) == BUST_ASPECT_4_3, "a graphics type is not taken");
		bust_settings *const r = bust_settings_defaults(d);
		CHECK(r && FIXED(r) && !bust_settings_dither(r) && bust_settings_aspect(r) == BUST_ASPECT_FILL, "a reset: the set, a fresh file's aspect and no dither");
		bust_settings_destroy(r);
		CHECK(bust_settings_load(d, fp), "ENHANCED's file read");
		CHECK(FIXED(d) && bust_settings_aspect(d) == BUST_ASPECT_FILL && !bust_settings_dither(d), "a file of other values: the set, the file's aspect and dither");
		bust_settings_set_aspect(d, BUST_ASPECT_4_3);
		bust_settings_set_dither(d, 1);
		CHECK(bust_settings_save(d, fp), "the save");
		bust_settings *const l = bust_settings_create();
		bust_settings_set_fixed_set(l, true);
		CHECK(bust_settings_load(l, fp) && FIXED(l) && bust_settings_aspect(l) == BUST_ASPECT_4_3 && bust_settings_dither(l) == 1, "the player's two rows survive the file");
		/* its FRAME RATE is the round's: 30 keeps the console's pictures, the screen's 60 draws every pass */
		int hz[BUST_RENDER_RATES_MAX];
		bust_settings_set_display_modes(l, &m, 1, 480, 272);
		int const rates = bust_settings_rate_choices(l, hz, BUST_RENDER_RATES_MAX);
		CHECK(rates == 2 && hz[0] == BUST_RENDER_RATE_HALF && hz[1] == 60, "the set's rates on a 60 Hz screen: 30 and 60 (%d: %d, %d)", rates, hz[0], rates > 1 ? hz[1] : 0);
		CHECK(bust_settings_render_hz(l) == 60 && !bust_settings_console_pace(l), "at 60 the round is drawn every pass");
		bust_settings_set_render_rate(l, BUST_RENDER_RATE_HALF);
		CHECK(FIXED(l) && bust_settings_render_hz(l) == BUST_RENDER_RATE_HALF && bust_settings_console_pace(l), "at 30 the console's pictures");
		bust_settings_set_render_rate(l, 60);
		CHECK(FIXED(l) && !bust_settings_console_pace(l), "and back");
		bust_settings_set_fixed_set(l, false);
		bust_settings_set_preset(l, BUST_PRESET_ORIGINAL);
		CHECK(bust_settings_render_hz(l) == 60 && bust_settings_console_pace(l), "without the set the PS1 type keeps the console's pictures at 60");
		bust_settings_set_preset(l, BUST_PRESET_PERFORMANCE);
		CHECK(!bust_settings_console_pace(l), "and another type never has them");
		#undef FIXED
		remove(fp);
		bust_settings_destroy(l);
		bust_settings_destroy(d);
	}

	/* A machine whose processor's clock the system grants: no row and nothing in the file; under the lowest clock that
	 * keeps a round's FRAME RATE a round is drawn at 30 and the menus at FRAME RATE */
	{
		char const *const fp = "/tmp/bust-test-settings-clock.txt";
		bust_display_mode const m = { 480, 272, 60 };
		bust_settings *const l = bust_settings_create();
		CHECK(bust_settings_clock(l) == 0 && !bust_settings_round_slowed(l) && bust_settings_round_hz(l) == bust_settings_render_hz(l),
			"no clock unless told: no round slowed");
		bust_settings_set_fixed_set(l, true);
		bust_settings_set_display_modes(l, &m, 1, 480, 272);
		bust_settings_set_clock(l, 333, 266);
		CHECK(bust_settings_clock(l) == 333, "the clock told (%d)", bust_settings_clock(l));
		CHECK(bust_settings_render_hz(l) == 60 && bust_settings_round_hz(l) == 60 && !bust_settings_round_slowed(l) && !bust_settings_console_pace(l),
			"at it a round is drawn at FRAME RATE");
		bust_settings_set_clock(l, 266, 266);
		CHECK(bust_settings_clock(l) == 266 && bust_settings_round_hz(l) == 60 && !bust_settings_console_pace(l), "and at the lowest that keeps a round's rate");
		bust_settings_set_clock(l, 222, 266);
		CHECK(bust_settings_clock(l) == 222 && bust_settings_round_slowed(l) && bust_settings_round_hz(l) == BUST_ROUND_HZ_SLOW
			&& bust_settings_render_hz(l) == 60 && bust_settings_console_pace(l) && !bust_settings_console_pace_menus(l),
			"under it: a round at 30, the console's pictures, FRAME RATE still 60 and the menus drawn every pass");
		bust_settings_set_render_rate(l, BUST_RENDER_RATE_HALF);
		CHECK(!bust_settings_round_slowed(l) && bust_settings_round_hz(l) == BUST_RENDER_RATE_HALF && bust_settings_console_pace(l), "FRAME RATE 30: nothing to slow");
		bust_settings_set_render_rate(l, 60);
		bust_settings_set_clock(l, 222, 222);
		CHECK(!bust_settings_round_slowed(l) && bust_settings_round_hz(l) == 60, "a round that holds FRAME RATE at this clock is not slowed");
		bust_settings_set_clock(l, 222, 266);
		CHECK(bust_settings_save(l, fp), "the save");
		{
			char line[256];
			bool named = false;
			FILE *const in = fopen(fp, "r");
			while (in && fgets(line, sizeof line, in)) {
				named = named || strstr(line, "clock") != NULL;
			}
			if (in) {
				fclose(in);
			}
			CHECK(in && !named, "the file names no clock");
		}
		bust_settings *const f = bust_settings_create();
		CHECK(bust_settings_load(f, fp) && bust_settings_clock(f) == 0 && !bust_settings_round_slowed(f), "and a loaded file sets none");
		bust_settings_set_clock(f, 222, 266);
		bust_settings *const r = bust_settings_defaults(f);
		CHECK(r && bust_settings_clock(r) == 222 && bust_settings_round_slowed(r), "a reset keeps the machine's clock");
		bust_settings_destroy(r);
		bust_settings_set_clock(f, 0, 0);
		CHECK(bust_settings_clock(f) == 0 && !bust_settings_round_slowed(f), "the clock taken back");
		bust_settings_destroy(f);
		remove(fp);
		bust_settings_destroy(l);
	}

	/* TEXTURE UPSCALING follows the graphics type: OFF on a fresh file (a phone's too), AUTO under ENHANCED, OFF under the
	 * others; CUSTOM keeps it; the row stays free; a reset gives the type's; the settings screen's choice of a type sets it
	 * as a choice outside it does. */
	{
		bust_settings *d = bust_settings_create();
		CHECK(bust_settings_tex_upscale(d) == BUST_TEX_UPSCALE_OFF, "a fresh file: no upscaling");
		int const order[] = { BUST_PRESET_ENHANCED, BUST_PRESET_ORIGINAL, BUST_PRESET_ENHANCED, BUST_PRESET_PERFORMANCE, BUST_PRESET_PS1_CUSTOM, BUST_PRESET_ENHANCED };
		int const want[] = { BUST_TEX_UPSCALE_AUTO, BUST_TEX_UPSCALE_OFF, BUST_TEX_UPSCALE_AUTO, BUST_TEX_UPSCALE_OFF, BUST_TEX_UPSCALE_OFF, BUST_TEX_UPSCALE_AUTO };
		for (int i = 0; i < 6; i++) {
			bust_settings_set_preset(d, order[i]);
			CHECK(bust_settings_tex_upscale(d) == want[i], "type %d: upscaling %d (want %d)", order[i], bust_settings_tex_upscale(d), want[i]);
		}
		bust_settings_set_preset(d, BUST_PRESET_CUSTOM);
		CHECK(bust_settings_tex_upscale(d) == BUST_TEX_UPSCALE_AUTO, "CUSTOM keeps the upscaling it had");
		bust_settings_set_preset(d, BUST_PRESET_ENHANCED);
		bust_settings_set_tex_upscale(d, 3);
		CHECK(bust_settings_preset(d) == BUST_PRESET_ENHANCED && bust_settings_tex_upscale(d) == 3, "the row stays free: ENHANCED at 3X");
		bust_settings *r = bust_settings_defaults(d);
		CHECK(r && bust_settings_preset(r) == BUST_PRESET_CUSTOM && bust_settings_tex_upscale(r) == BUST_TEX_UPSCALE_OFF, "a reset: the fresh file's CUSTOM, no upscaling");
		bust_settings_destroy(r);
		bust_settings *opened = bust_settings_clone(d), *staged = bust_settings_clone(d);
		bust_settings_choose_preset(staged, opened, BUST_PRESET_ENHANCED);
		CHECK(staged && bust_settings_tex_upscale(staged) == 3, "the screen opened under ENHANCED at 3X: ENHANCED again keeps 3X");
		bust_settings_destroy(opened);
		bust_settings_destroy(staged);
		bust_settings_set_preset(d, BUST_PRESET_ORIGINAL);
		opened = bust_settings_clone(d);
		staged = bust_settings_clone(d);
		bust_settings_choose_preset(staged, opened, BUST_PRESET_ENHANCED);
		CHECK(staged && bust_settings_tex_upscale(staged) == BUST_TEX_UPSCALE_AUTO, "the screen opened under PS1 (ORIGINAL): ENHANCED gives AUTO");
		bust_settings_choose_preset(staged, opened, BUST_PRESET_PERFORMANCE);
		CHECK(staged && bust_settings_tex_upscale(staged) == BUST_TEX_UPSCALE_OFF, "and PERFORMANCE no upscaling");
		bust_settings_destroy(opened);
		bust_settings_destroy(staged);
		bust_settings_destroy(d);
		bust_settings *ph = bust_settings_create();
		bust_settings_set_device(ph, BUST_OS_ANDROID, false);
		CHECK(bust_settings_tex_upscale(ph) == BUST_TEX_UPSCALE_OFF, "a phone's fresh file: no upscaling");
		bust_settings_destroy(ph);
	}

	/* FONT SMOOTHING: OFF on a fresh file and after a reset; AUTO with TEXTURE UPSCALING and not in a weak GPU's round; ON
	 * and OFF whatever the rest; no graphics type touches it */
	{
		bust_settings *const d = bust_settings_create();
		CHECK(bust_settings_font_smooth(d) == BUST_FONT_SMOOTH_OFF, "a fresh file: OFF");
		for (int v = BUST_FONT_SMOOTH_AUTO; v <= BUST_FONT_SMOOTH_OFF; v++) {
			bust_settings_set_font_smooth(d, v);
			for (int k = 0; k < 8; k++) {
				bool const up = (k & 1) != 0, round = (k & 2) != 0, weak = (k & 4) != 0;
				bust_settings_set_tex_upscale(d, up ? BUST_TEX_UPSCALE_AUTO : BUST_TEX_UPSCALE_OFF);
				bool const want = v == BUST_FONT_SMOOTH_AUTO ? up && !(round && weak) : v == BUST_FONT_SMOOTH_ON;
				CHECK(bust_font_smoothed(d, round, weak) == want, "font smoothing %d, upscaling %d, round %d, weak %d", v, up, round, weak);
			}
			bust_settings_set_preset(d, BUST_PRESET_ENHANCED);
			bust_settings_set_preset(d, BUST_PRESET_ORIGINAL);
			CHECK(bust_settings_font_smooth(d) == v, "the graphics types leave the row at %d", v);
		}
		bust_settings_set_font_smooth(d, BUST_FONT_SMOOTH_ON);
		bust_settings_set_font_smooth(d, BUST_FONT_SMOOTH_OFF + 1);
		CHECK(bust_settings_font_smooth(d) == BUST_FONT_SMOOTH_ON, "a value past OFF is refused");
		bust_settings *const r = bust_settings_defaults(d);
		CHECK(r && bust_settings_font_smooth(r) == BUST_FONT_SMOOTH_OFF, "a reset: OFF");
		bust_settings_destroy(r);
		bust_settings_destroy(d);
	}

	{   /* a weak GPU by its driver's name */
		static struct { char const *name; bool weak; } const gpus[] = {
			{ "PowerVR Rogue GX6250 (Vulkan 1.3)", true }, { "OpenGL ES 3.2, PowerVR Rogue GE8320", true }, { "Mali-G52 MC2", true }, { "Mali-T860 (Panfrost)", true },
			{ "Adreno (TM) 506", true }, { "Turnip Adreno (TM) 618", true }, { "V3D 7.1.7", true }, { "llvmpipe (LLVM 21.1, 256 bits)", true },
			{ "Mali-G715", false }, { "Mali-G78", false }, { "Adreno (TM) 540", false }, { "Adreno (TM) 740", false }, { "PowerVR DXT-48-1536", false },
			{ "AMD Radeon RX 9070 XT (RADV GFX1201)", false }, { "Intel(R) UHD Graphics 620", false }, { "NVIDIA GeForce GTX 1650", false }, { "", false }, { NULL, false },
		};
		for (size_t i = 0; i < sizeof gpus / sizeof gpus[0]; i++) {
			CHECK(bust_gpu_name_weak(gpus[i].name) == gpus[i].weak, "%s: weak is not %d", gpus[i].name ? gpus[i].name : "(none)", gpus[i].weak);
		}
	}

	return failures ? 1 : 0;
}
