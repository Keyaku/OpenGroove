/* test_settings_file.c — the settings file (app/settings.c): a save and load round trip over the fields a player changes, the
 * ranges a hand-edited file is held to (volumes clamped, bad enums ignored, press_early 0..BUST_PRESS_EARLY_MAX), unknown
 * keys and comments, missing and empty files, clone / equal / copy, the setters' own rules. No disc. */
#include <stdio.h>
#include <string.h>

#include <unistd.h>

#include "../src/app/settings.h"

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

static char path[128];

static void write_file(char const *const text)
{
	FILE *const f = fopen(path, "w");
	if (f) {
		fputs(text, f); fclose(f);
	}
}

static bust_settings *loaded(char const *const text)
{
	write_file(text);
	bust_settings *s = bust_settings_create();
	CHECK(bust_settings_load(s, path), "load of a hand-written file");
	return s;
}

static void test_round_trip(void)
{
	bust_settings *const a = bust_settings_create();
	bust_settings_set_music_volume(a, 37);
	bust_settings_set_sfx_volume(a, 64);
	bust_settings_set_difficulty(a, 2);
	bust_settings_set_mono(a, 1);
	bust_settings_set_alt_song(a, 1);
	bust_settings_set_language(a, 3);
	bust_settings_set_show_logos(a, 0);
	bust_settings_set_show_intro(a, 0);
	bust_settings_set_announce(a, 0);
	bust_settings_set_show_score(a, 1);
	bust_settings_set_show_hud(a, 0);
	bust_settings_set_show_prompt(a, 0);
	bust_settings_set_press_early(a, 3);
	bust_settings_set_menu_help(a, 1);
	bust_settings_set_touch_buttons(a, 2);
	bust_settings_set_show_fps(a, 1);
	bust_settings_set_bg_active(a, 1);
	bust_settings_set_bg_mute(a, 1);
	bust_settings_set_icon_text(a, true);
	bust_settings_set_icon_brand(a, "xbox");
	bust_settings_set_render_rate(a, 144);
	bust_settings_set_lock_rate(a, 1);
	bust_settings_set_vsync(a, 0);
	bust_settings_set_window_type(a, BUST_WINDOW_TYPE_WINDOWED);
	bust_settings_set_window_size(a, 1600, 900);
	bust_settings_set_render_scale(a, 3);
	bust_input_map m;
	bust_input_map_default(&m);
	bust_input_map_set(&m, BUST_ACTION_SQUARE, 'a', 's');
	bust_settings_set_input_map(a, &m);

	snprintf(path, sizeof path, "/tmp/bust_settings_test_%d.txt", (int)getpid());
	CHECK(bust_settings_save(a, path), "save");
	bust_settings *const b = bust_settings_create();
	CHECK(bust_settings_load(b, path), "load");

	CHECK(bust_settings_music_volume(b) == 37 && bust_settings_sfx_volume(b) == 64, "volumes %d %d", bust_settings_music_volume(b), bust_settings_sfx_volume(b));
	CHECK(bust_settings_difficulty(b) == 2 && bust_settings_mono(b) == 1 && bust_settings_alt_song(b) == 1, "game options");
	CHECK(bust_settings_language(b) == 3, "language %d", bust_settings_language(b));
	CHECK(bust_settings_show_logos(b) == 0 && bust_settings_show_intro(b) == 0 && bust_settings_announce(b) == 0, "startup switches");
	CHECK(bust_settings_show_score(b) == 1 && bust_settings_show_hud(b) == 0 && bust_settings_show_prompt(b) == 0, "hud switches");
	CHECK(bust_settings_press_early(b) == 3, "press_early %d", bust_settings_press_early(b));
	CHECK(bust_settings_menu_help(b) == 1 && bust_settings_touch_buttons(b) == 2 && bust_settings_show_fps(b) == 1, "interface switches");
	CHECK(bust_settings_bg_active(b) == 1 && bust_settings_bg_mute(b) == 1 && bust_settings_icon_text(b), "background and icons");
	CHECK(!strcmp(bust_settings_icon_brand(b), "xbox"), "icon brand %s", bust_settings_icon_brand(b));
	CHECK(bust_settings_render_rate(b) == 144 && bust_settings_vsync(b) == 0, "rate, vsync");
	{   /* the lock round-trips as stored (in force only where the game's own rate is offered: never PAL's 50) */
		char again[300];
		snprintf(again, sizeof again, "%s.again", path);
		bool lock = false;
		if (bust_settings_save(b, again)) {
			FILE *f = fopen(again, "r");
			char line[256];
			while (f && fgets(line, sizeof line, f)) {
				if (!strncmp(line, "lock_rate 1", 11)) {
					lock = true;
				}
			}
			if (f) {
				fclose(f);
			}
			remove(again);
		}
		CHECK(lock, "the lock saved and loaded");
	}
	int w, h;
	bust_settings_window_size(b, &w, &h);
	CHECK(bust_settings_window_type(b) == BUST_WINDOW_TYPE_WINDOWED && w == 1600 && h == 900, "window %dx%d", w, h);
	CHECK(bust_settings_render_scale(b) == 3, "render scale %d", bust_settings_render_scale(b));
	CHECK(bust_input_map_has(bust_settings_input_map(b), BUST_ACTION_SQUARE, 'a') && bust_input_map_has(bust_settings_input_map(b), BUST_ACTION_SQUARE, 's')
		&& !bust_input_map_has(bust_settings_input_map(b), BUST_ACTION_SQUARE, BUST_KEY_SPACE), "the rebind survives");
	CHECK(bust_settings_graphics_equal(a, b), "the picture's settings are equal");
	CHECK(bust_settings_system_equal(a, b), "the system page's settings are equal");

	/* a second save of the loaded store writes the same file */
	char path2[160];
	snprintf(path2, sizeof path2, "%s.2", path);
	CHECK(bust_settings_save(b, path2), "second save");
	FILE *const f1 = fopen(path, "rb"), *const f2 = fopen(path2, "rb");
	int same = f1 && f2;
	while (same) {
		int const c1 = fgetc(f1), c2 = fgetc(f2);
		if (c1 != c2) {
			same = 0;
		}
		if (c1 == EOF || c2 == EOF) {
			break;
		}
	}
	CHECK(same, "save, load, save is a fixed point");
	if (f1) {
		fclose(f1);
	}
	if (f2) {
		fclose(f2);
	}
	remove(path2);
	bust_settings_destroy(a);
	bust_settings_destroy(b);
}

static void test_clamp(void)
{
	bust_settings *s = loaded("music_volume 250\nsfx_volume -40\n");
	CHECK(bust_settings_music_volume(s) == 100 && bust_settings_sfx_volume(s) == 0, "volumes clamp to 0..100 (%d %d)", bust_settings_music_volume(s), bust_settings_sfx_volume(s));
	bust_settings_destroy(s);

	/* press_early: the ends of its range load, out of range stays default; 0 is never written */
	bust_settings *const d = bust_settings_create();
	int const def = bust_settings_press_early(d);
	CHECK(def == 0, "press_early defaults to 0 (%d)", def);
	bust_settings_destroy(d);
	char line[64];
	for (int v = -2; v <= BUST_PRESS_EARLY_MAX + 3; v++) {
		snprintf(line, sizeof line, "press_early %d\n", v);
		s = loaded(line);
		int const want = v >= 0 && v <= BUST_PRESS_EARLY_MAX ? v : def;
		CHECK(bust_settings_press_early(s) == want, "press_early %d loads as %d (want %d)", v, bust_settings_press_early(s), want);
		bust_settings_destroy(s);
	}
	s = bust_settings_create();
	bust_settings_set_press_early(s, 0);
	snprintf(path, sizeof path, "/tmp/bust_settings_test_%d.txt", (int)getpid());
	CHECK(bust_settings_save(s, path), "save");
	FILE *f = fopen(path, "r");
	char buf[8192] = { 0 };
	size_t n = f ? fread(buf, 1, sizeof buf - 1, f) : 0;
	if (f) {
		fclose(f);
	}
	CHECK(n > 0 && !strstr(buf, "press_early"), "press_early 0 is not written");
	bust_settings_set_press_early(s, 4);
	bust_settings_set_press_early(s, BUST_PRESS_EARLY_MAX + 1);
	CHECK(bust_settings_press_early(s) == 4, "a setter value above the range is refused (%d)", bust_settings_press_early(s));
	bust_settings_set_press_early(s, -1);
	CHECK(bust_settings_press_early(s) == 4, "a negative value is refused (%d)", bust_settings_press_early(s));
	bust_settings_set_press_early(s, 0);
	CHECK(bust_settings_press_early(s) == 0, "0 sets it back");
	bust_settings_destroy(s);

	/* enums and ranges ignored when out of range */
	s = loaded("difficulty 7\nwindow_type 9\nwindow 0 0\nrender_scale 99\nlanguage 99\ntouch_buttons 5\nfilter 99\nrenderer 99\nrender_hz 5000\n");
	CHECK(bust_settings_difficulty(s) == BUST_DIFFICULTY_DEFAULT, "difficulty 7 ignored (%d)", bust_settings_difficulty(s));
	CHECK(bust_settings_window_type(s) >= 0 && bust_settings_window_type(s) < BUST_WINDOW_TYPE_COUNT, "window_type 9 ignored");
	int w, h;
	bust_settings_window_size(s, &w, &h);
	CHECK(w > 0 && h > 0, "window 0 0 ignored (%dx%d)", w, h);
	CHECK(bust_settings_render_scale(s) >= 0 && bust_settings_render_scale(s) <= BUST_RENDER_SCALE_MAX, "render_scale 99 ignored (%d)", bust_settings_render_scale(s));
	CHECK(bust_settings_language(s) == 0, "language 99 reads as English (%d)", bust_settings_language(s));
	CHECK(bust_settings_touch_buttons(s) == 0, "touch_buttons 5 ignored (%d)", bust_settings_touch_buttons(s));
	CHECK(bust_settings_filter(s) >= 0 && bust_settings_filter(s) <= BUST_FILTER_LINEAR, "filter 99 ignored");
	CHECK(bust_settings_render_rate(s) <= 1000, "render_hz 5000 ignored (%d)", bust_settings_render_rate(s));
	bust_settings_destroy(s);

	/* flags are booleans */
	s = loaded("show_hud 7\nshow_fps 3\nmono 9\nannounce 2\n");
	CHECK(bust_settings_show_hud(s) == 1 && bust_settings_show_fps(s) == 1 && bust_settings_mono(s) == 1 && bust_settings_announce(s) == 1, "nonzero flags load as 1");
	bust_settings_destroy(s);
}

static void test_tolerance(void)
{
	/* comments, unknown keys, blank lines and a key without a value do not stop the rest */
	bust_settings *s = loaded("# a comment\n\nno_such_key 12\nmusic_volume 11\nanother_unknown\nsfx_volume 22\n");
	CHECK(bust_settings_music_volume(s) == 11, "a value before the unknown key (%d)", bust_settings_music_volume(s));
	CHECK(bust_settings_sfx_volume(s) == 22, "a value after the unknown keys (%d)", bust_settings_sfx_volume(s));
	bust_settings_destroy(s);
	/* a truncated final line */
	s = loaded("music_volume 44\nsfx_vol");
	CHECK(bust_settings_music_volume(s) == 44, "a truncated last line leaves the earlier values (%d)", bust_settings_music_volume(s));
	bust_settings_destroy(s);
	/* a non-number where a number goes does not stop the parse */
	s = loaded("music_volume abc\nsfx_volume 33\n");
	CHECK(bust_settings_sfx_volume(s) == 33 || bust_settings_sfx_volume(s) == 90, "a non-number's neighbour: sfx %d", bust_settings_sfx_volume(s));
	bust_settings_destroy(s);
	/* an empty file is a valid file: the defaults stay */
	bust_settings *const d = bust_settings_create();
	s = loaded("");
	CHECK(bust_settings_music_volume(s) == bust_settings_music_volume(d) && bust_settings_sfx_volume(s) == bust_settings_sfx_volume(d), "an empty file keeps the defaults");
	bust_settings_destroy(d);
	bust_settings_destroy(s);
	/* a missing file and NULL arguments are false */
	s = bust_settings_create();
	CHECK(!bust_settings_load(s, "/tmp/bust_no_such_dir_x/none.txt"), "a missing file");
	CHECK(!bust_settings_load(s, NULL) && !bust_settings_load(NULL, path) && !bust_settings_save(s, NULL) && !bust_settings_save(NULL, path), "NULL arguments");
	CHECK(!bust_settings_save(s, "/tmp/bust_no_such_dir_x/none.txt"), "an unwritable path");
	bust_settings_destroy(s);
	/* the last value of a repeated key wins */
	s = loaded("music_volume 10\nmusic_volume 20\n");
	CHECK(bust_settings_music_volume(s) == 20, "the last duplicate wins (%d)", bust_settings_music_volume(s));
	bust_settings_destroy(s);
	/* a load raises the resize and reproject flags once */
	s = loaded("music_volume 10\n");
	int const ch = bust_settings_take_changes(s);
	CHECK((ch & BUST_SETTING_RESIZE) && (ch & BUST_SETTING_REPROJECT) && bust_settings_take_changes(s) == 0, "a load's change flags %d", ch);
	bust_settings_destroy(s);
}

static void test_copies(void)
{
	bust_settings *const a = bust_settings_create();
	bust_settings *const c = bust_settings_clone(a);
	CHECK(c && bust_settings_graphics_equal(a, c) && bust_settings_system_equal(a, c), "a clone is equal");
	CHECK(bust_settings_take_changes(c) == 0, "a clone has no pending changes");
	bust_settings_set_music_volume(c, 12);
	CHECK(bust_settings_music_volume(a) != 12, "a clone is independent");

	bust_settings_set_render_rate(c, 120);
	bust_settings_set_vsync(c, !bust_settings_vsync(a));
	CHECK(!bust_settings_graphics_equal(a, c), "a changed rate differs");
	bust_settings_copy_graphics(a, c);
	CHECK(bust_settings_graphics_equal(a, c) && bust_settings_render_rate(a) == 120, "copy_graphics carries the rate");
	CHECK(bust_settings_music_volume(a) != 12, "copy_graphics leaves the audio");

	bust_settings_set_show_fps(c, !bust_settings_show_fps(a));
	bust_settings_set_dither(c, !bust_settings_dither(a));
	CHECK(!bust_settings_system_equal(a, c), "the system page differs");
	bust_settings_copy_system(a, c);
	CHECK(bust_settings_system_equal(a, c) && bust_settings_show_fps(a) == bust_settings_show_fps(c), "copy_system carries the switches");
	CHECK(bust_settings_graphics_equal(NULL, NULL) && !bust_settings_graphics_equal(a, NULL), "NULL equality");
	bust_settings_destroy(a);
	bust_settings_destroy(c);
}

static int handled_flags;
static int on_change(void *const user, int const flags) { (void)user; handled_flags |= flags; return 1; }

static void test_setters(void)
{
	bust_settings *const s = bust_settings_create();
	bust_settings_set_change_handler(s, on_change, NULL);
	bust_settings_set_music_volume(s, -5);
	CHECK(bust_settings_music_volume(s) == 0, "a negative volume sets 0");
	bust_settings_set_music_volume(s, 500);
	CHECK(bust_settings_music_volume(s) == 100, "a large volume sets 100");
	bust_settings_set_difficulty(s, 9);
	CHECK(bust_settings_difficulty(s) == BUST_DIFFICULTY_COUNT - 1, "difficulty clamps to the top (%d)", bust_settings_difficulty(s));
	bust_settings_set_difficulty(s, -1);
	CHECK(bust_settings_difficulty(s) == 0, "difficulty clamps to 0");
	bust_settings_set_language(s, 99);
	CHECK(bust_settings_language(s) == 0, "an unknown language is English");
	bust_settings_set_touch_buttons(s, 3);
	CHECK(bust_settings_touch_buttons(s) == 0, "touch_buttons 3 refused");
	int const poses = bust_settings_intro_poses_choice(s);
	bust_settings_set_intro_poses(s, 5);
	CHECK(bust_settings_intro_poses_choice(s) == poses, "intro_poses 5 refused (%d -> %d)", poses, bust_settings_intro_poses_choice(s));
	bust_settings_set_render_rate(s, 5000);
	CHECK(bust_settings_render_rate(s) == BUST_RENDER_RATE_DEFAULT, "an absurd rate falls back to the default (%d)", bust_settings_render_rate(s));
	bust_settings_set_render_rate(s, 0);
	CHECK(bust_settings_render_rate(s) == 0, "0 is MAX, a choice");
	bust_settings_set_window_size(s, 800, 600);
	CHECK(handled_flags != 0, "the change handler heard the window's change (%d)", handled_flags);
	/* the same value again raises nothing */
	bust_settings_take_changes(s);
	bust_settings_set_sfx_volume(s, bust_settings_sfx_volume(s));
	CHECK(bust_settings_take_changes(s) == 0, "an unchanged value raises nothing");
	/* NULL stores read as defaults and ignore writes */
	bust_settings_set_music_volume(NULL, 3);
	CHECK(bust_settings_press_early(NULL) == 0 && bust_settings_music_volume(NULL) >= 0, "NULL store reads");
	bust_settings_destroy(s);
}

/* ENHANCED's renderer is the one the renderer benchmark names (settings.h bust_settings_set_enhanced_renderer). */
static void test_enhanced_renderer(void)
{
	bust_settings *const s = bust_settings_create();
	bust_settings_set_preset(s, BUST_PRESET_ENHANCED);
	CHECK(bust_settings_renderer(s) == BUST_RENDERER_GL && bust_settings_enhanced_renderer() == BUST_RENDERER_GL, "ENHANCED draws with OpenGL until measured");
#ifdef BUST_VULKAN
	bust_settings_set_enhanced_renderer(s, BUST_RENDERER_VULKAN);
	CHECK(bust_settings_renderer(s) == BUST_RENDERER_VULKAN && bust_settings_preset(s) == BUST_PRESET_ENHANCED,
		"measured for Vulkan: an ENHANCED settings object draws with it and stays ENHANCED (%d, %d)", bust_settings_renderer(s), bust_settings_preset(s));
	bust_settings_set_preset(s, BUST_PRESET_PERFORMANCE);
	CHECK(bust_settings_renderer(s) == BUST_RENDERER_GL, "PERFORMANCE keeps OpenGL");
	bust_settings_set_preset(s, BUST_PRESET_ENHANCED);
	CHECK(bust_settings_renderer(s) == BUST_RENDERER_VULKAN, "ENHANCED chosen again takes the measured renderer");
	CHECK(bust_settings_save(s, path), "saved");
	bust_settings_set_enhanced_renderer(NULL, BUST_RENDERER_GL);   /* as a new run starts */
	bust_settings *const t = bust_settings_create();
	CHECK(bust_settings_load(t, path) && bust_settings_preset(t) == BUST_PRESET_ENHANCED && bust_settings_renderer(t) == BUST_RENDERER_VULKAN,
		"the file's ENHANCED with Vulkan loads as ENHANCED (%d, %d)", bust_settings_preset(t), bust_settings_renderer(t));
	CHECK(bust_settings_enhanced_renderer() == BUST_RENDERER_VULKAN, "and its renderer is the type's again");
	bust_settings_set_renderer(t, BUST_RENDERER_SOFTWARE);
	CHECK(bust_settings_preset(t) == BUST_PRESET_CUSTOM, "another renderer chosen by hand leaves for CUSTOM");
	bust_settings_destroy(t);
	bust_settings_set_enhanced_renderer(NULL, BUST_RENDERER_GL);
#endif
	bust_settings_destroy(s);
}

int main(void)
{
	printf("test: the settings file\n");
	snprintf(path, sizeof path, "/tmp/bust_settings_test_%d.txt", (int)getpid());
	test_round_trip();
	test_clamp();
	test_tolerance();
	test_copies();
	test_setters();
	test_enhanced_renderer();
	remove(path);
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
