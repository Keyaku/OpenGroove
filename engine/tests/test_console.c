/* test_console.c — the debug console (app/console.h): the commands' effects and answers, the input line's editing and log. */
#include <stdio.h>
#include <string.h>

#include "../src/app/console.h"
#include "../src/app/settings.h"
#include "../src/format/sfx.h"

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

int main(void)
{
	bust_console c;
	bust_console_init(&c);
	char out[1024];
	bool autoplay = false, freecam = false;
	int tier = -1;
	c.autoplay = &autoplay;
	c.freecam = &freecam;
	c.tier = &tier;

	CHECK(bust_console_exec(&c, "help", out, sizeof out) && strstr(out, "cheat"), "help lists the commands");
	CHECK(!bust_console_exec(&c, "nonsense", out, sizeof out) && strstr(out, "unknown"), "an unknown command (%s)", out);
	/* outside a battle the battle's commands refuse and change nothing */
	CHECK(!bust_console_exec(&c, "state", out, sizeof out) && strstr(out, "only in a battle"), "state outside a battle (%s)", out);
	CHECK(!bust_console_exec(&c, "hud off", out, sizeof out) && !c.hide_hud, "hud refused outside a battle");
	CHECK(!bust_console_exec(&c, "restart", out, sizeof out) && !c.want_reset, "restart refused outside a battle");
	CHECK(bust_console_exec(&c, "help battle", out, sizeof out) && strstr(out, "end win"), "help battle (%s)", out);
	CHECK(bust_console_exec(&c, "help menu", out, sizeof out) && strstr(out, "battle [N|CODE]"), "help menu (%s)", out);
	/* a battle from anywhere: the run's stage 12, alone, the announcer off */
	CHECK(bust_console_exec(&c, "battle 12 single announcer off", out, sizeof out) && c.want_battle.on && c.want_battle.number == 12 &&
		c.want_battle.single && c.want_battle.announcer == 0 && c.want_battle.stage == -1, "battle 12 single announcer off");
	CHECK(!bust_console_exec(&c, "battle 13", out, sizeof out), "battle 13 refused");
	CHECK(bust_console_exec(&c, "audio music off", out, sizeof out) && c.mute_music, "audio music off");
	CHECK(bust_console_exec(&c, "audio cue 0x15 off", out, sizeof out) && bust_sfx_cue_muted(0x15), "audio cue 0x15 off (%s)", out);
	bust_console_exec(&c, "audio cue 0x15 on", out, sizeof out);
	CHECK(!bust_sfx_cue_muted(0x15), "audio cue 0x15 on");
	c.in_battle = true;
	CHECK(!bust_console_exec(&c, "end draw", out, sizeof out) && bust_console_exec(&c, "end win", out, sizeof out) && c.want_end == 1, "end win");
	int level = BUST_AUTO_BEST;
	c.auto_level = &level;
	CHECK(bust_console_exec(&c, "auto low", out, sizeof out) && level == BUST_AUTO_LOW && autoplay, "auto low (%s)", out);
	autoplay = false;
	bust_console_exec(&c, "dancers off", out, sizeof out);
	CHECK(c.hide_dancer[0] && c.hide_dancer[1] && !strcmp(out, "dancers off"), "dancers off (%s)", out);
	bust_console_exec(&c, "dancers", out, sizeof out);
	CHECK(!c.hide_dancer[0] && !c.hide_dancer[1], "dancers flips back on");
	bust_console_exec(&c, "dancers 2", out, sizeof out);
	CHECK(!c.hide_dancer[0] && c.hide_dancer[1], "dancers 2 hides player 2's");
	bust_console_exec(&c, "hud off", out, sizeof out);
	bust_console_exec(&c, "light", out, sizeof out);
	CHECK(c.hide_hud && c.no_light && !strcmp(out, "light off"), "hud off, light flipped off (%s)", out);
	CHECK(!bust_console_exec(&c, "shadows maybe", out, sizeof out) && !c.no_shadow, "a bad switch is refused");
	bust_console_exec(&c, "auto on", out, sizeof out);
	bust_console_exec(&c, "freecam", out, sizeof out);
	CHECK(autoplay && freecam, "auto and freecam reach the main loop's flags");
	{   /* reset: the switches back to their defaults, the stage not restarted */
		bool const hud = c.hide_hud, light = c.no_light, au = autoplay;
		bust_console_exec(&c, "stage off", out, sizeof out);
		bust_console_exec(&c, "hold on", out, sizeof out);
		bust_console_exec(&c, "tier 2", out, sizeof out);
		CHECK(c.hide_stage && c.hold && tier == 2, "stage off, hold on, tier 2 (%s)", out);
		CHECK(bust_console_exec(&c, "reset", out, sizeof out) && !c.hide_hud && !c.no_light && !c.hide_stage && !c.hold && tier == -1 &&
			!autoplay && !freecam && !c.want_reset, "reset puts the switches back, no restart (%s)", out);
		c.hide_hud = hud; c.no_light = light; autoplay = au; freecam = true;
	}
	bust_console_exec(&c, "tier 2", out, sizeof out);
	CHECK(tier == 2, "tier 2");
	bust_console_exec(&c, "tier off", out, sizeof out);
	CHECK(tier == -1 && !bust_console_exec(&c, "tier 7", out, sizeof out), "tier off; 7 refused");
	CHECK(!bust_console_exec(&c, "cheat", out, sizeof out) && strstr(out, "no save"), "no cheats without a save");
	bust_mods m;
	memset(&m, 0, sizeof m);
	c.mods = &m;
	bust_console_exec(&c, "cheat cpu_attacks 2", out, sizeof out);
	CHECK(m.attacks[1] == BUST_MOD_ATTACKS_NONE && !strcmp(out, "cpu_attacks 2"), "a cheat set (%s)", out);
	CHECK(!bust_console_exec(&c, "cheat limit 9", out, sizeof out) && !bust_console_exec(&c, "cheat nope", out, sizeof out),
		"a bad cheat value or name is refused");
	bust_battle_set_mods(NULL);
	bust_console_exec(&c, "step 3", out, sizeof out);
	bust_console_exec(&c, "restart", out, sizeof out);
	bust_console_exec(&c, "pause", out, sizeof out);
	CHECK(c.want_step == 3 && c.want_reset && c.want_pause == 1, "step, restart and pause are requests for the loop");
	CHECK(!bust_console_exec(&c, "lua return 1", out, sizeof out) && strstr(out, "no Lua"), "lua without a state");

	/* the input line: typing, backspace, enter logs the line and its answer, the history comes back with Up */
	bust_console_type(&c, "hud onX");
	bust_console_key(&c, false, true, false, false);
	CHECK(!strcmp(c.input, "hud on"), "typed and backspaced (%s)", c.input);
	bust_console_key(&c, true, false, false, false);
	CHECK(!c.hide_hud && c.log_count == 2 && !strcmp(c.log[0], "> hud on") && !strcmp(c.log[1], "hud on") && !c.len,
		"enter runs the line and logs it (%d)", c.log_count);
	bust_console_key(&c, false, false, true, false);
	CHECK(!strcmp(c.input, "hud on"), "up recalls the last line");
	bust_console_key(&c, false, false, false, true);
	CHECK(!c.len, "down past the newest empties the line");
	for (int i = 0; i < BUST_CONSOLE_LOG; i++) {
		bust_console_type(&c, "fog"); bust_console_key(&c, true, false, false, false);
	}
	CHECK(c.log_count == BUST_CONSOLE_LOG && !strcmp(c.log[BUST_CONSOLE_LOG - 1], c.no_fog ? "fog off" : "fog on"), "the log keeps the newest lines");
	/* the history keeps a line once when it repeats the one before (`hud on`, `fog` x n, `hud on` is three lines) */
	CHECK(c.history_count == 2 && !strcmp(c.history[0], "hud on") && !strcmp(c.history[1], "fog"), "a repeated line is kept once (%d)",
		c.history_count);
	bust_console_type(&c, "hud on");
	bust_console_key(&c, true, false, false, false);
	CHECK(c.history_count == 3 && !strcmp(c.history[2], "hud on"), "a line apart from its repeat is kept (%d)", c.history_count);
	/* the socket's lines are logged as typed ones, marked net> */
	bust_console_remote(&c, "hud off\n", out, sizeof out);
	CHECK(c.hide_hud && !strcmp(c.log[BUST_CONSOLE_LOG - 2], "net> hud off") && !strcmp(c.log[BUST_CONSOLE_LOG - 1], "hud off")
		&& !strcmp(out, "hud off"), "a socket line runs and is logged (%s / %s)", c.log[BUST_CONSOLE_LOG - 2], out);
	bust_console_scroll(&c, 1000);
	CHECK(c.scroll == BUST_CONSOLE_LOG - 1, "the scroll stops at the oldest line (%d)", c.scroll);
	bust_console_scroll(&c, -1000);
	CHECK(c.scroll == 0, "and at the newest");

	/* the drop-down's place: half the picture from the top, the 5x7 font at the frame's scale */
	{
		bust_console_geom g = bust_console_geometry(512, 256);
		CHECK(g.band_h == 128 && g.scale == 1 && g.cols == 84 && g.rows == 12, "1x: band 128, scale 1, 84 x 12 (%d %d %d %d)",
			g.band_h, g.scale, g.cols, g.rows);
		g = bust_console_geometry(1024, 512);
		CHECK(g.band_h == 256 && g.scale == 2 && g.cols == 84 && g.rows == 12, "2x: the same rows and columns, doubled (%d %d %d)",
			g.scale, g.cols, g.rows);
		/* an upright screen: scaled by its shorter side, the width, so its text is the size it has held across */
		bust_console_geom const up = bust_console_geometry(360, 808), across = bust_console_geometry(808, 360);
		CHECK(up.scale == across.scale && up.scale == 1 && up.cols == 58 && up.rows > across.rows,
			"upright: scale %d (across %d), %d columns, %d rows (across %d)", up.scale, across.scale, up.cols, up.rows, across.rows);
		g = bust_console_geometry(683, 256);
		CHECK(g.cols == 112, "a wider frame holds more columns (%d)", g.cols);
		static u32 px[1024 * 512];
		for (size_t i = 0; i < BUST_ARRAY_LEN(px); i++) {
			px[i] = 0x00ffffffu;
		}
		bust_console_compose(&c, px, 1024, 512);
		CHECK(px[(size_t)400 * 1024 + 500] == 0x00ffffffu, "below the band the picture is untouched");
		CHECK(px[(size_t)256 * 1024 + 500] == 0x00c08030u && px[(size_t)257 * 1024] == 0x00c08030u
			&& px[(size_t)258 * 1024] == 0x00ffffffu, "the band's edge: two rows at 2x");
		CHECK(px[(size_t)10 * 1024 + 1000] == 0x0047474fu, "the band darkens the picture (%06x)", px[(size_t)10 * 1024 + 1000]);
		/* the input line's ] at the margin, on the row above the edge */
		int iy = 256 - 8 - 18 + 2, lit = 0;
		for (int y = iy; y < iy + 14; y++) {
			for (int x = 8; x < 18; x++) {
				lit += px[(size_t)y * 1024 + x] == 0x0080ff80u;
			}
		}
		CHECK(lit > 0, "the input line is drawn at the band's foot (%d pixels)", lit);
	}

	bust_console_type(&c, "clear");
	bust_console_key(&c, true, false, false, false);
	CHECK(c.log_count == 0, "clear empties the log");

	/* system and its completion: the SYSTEM rows on the settings, Tab growing the word, a second Tab listing */
	bust_settings *const set = bust_settings_create();
	c.settings = set;
	CHECK(bust_console_exec(&c, "system lighting soft", out, sizeof out) && bust_settings_lighting(set) == BUST_LIGHTING_SOFT,
		"system lighting soft (%s)", out);
	CHECK(!bust_console_exec(&c, "system lighting nope", out, sizeof out) && bust_settings_lighting(set) == BUST_LIGHTING_SOFT,
		"a value the row lacks is refused and the row kept (%s)", out);
	c.len = 0; c.input[0] = 0;
	bust_console_type(&c, "sys");
	bust_console_complete(&c);
	CHECK(!strcmp(c.input, "system "), "Tab completes the command (%s)", c.input);
	bust_console_type(&c, "light");
	bust_console_complete(&c);
	CHECK(!strcmp(c.input, "system lighting "), "Tab completes the row (%s)", c.input);
	bust_console_type(&c, "s");
	bust_console_complete(&c);
	CHECK(!strcmp(c.input, "system lighting soft "), "Tab completes the value (%s)", c.input);
	c.len = 0; c.input[0] = 0;
	bust_console_type(&c, "system lighting ");
	int const before = c.log_count;
	bust_console_complete(&c);
	CHECK(c.log_count == before, "one Tab with several choices lists nothing");
	bust_console_complete(&c);
	CHECK(c.log_count > before && strstr(c.log[c.log_count - 1], "original") && strstr(c.log[c.log_count - 1], "soft"),
		"a second Tab lists the values (%s)", c.log_count > before ? c.log[c.log_count - 1] : "");
	CHECK(bust_settings_lighting(set) == BUST_LIGHTING_SOFT, "listing the values leaves the setting as it was");
	/* ab: the row last set by system flipped back and forth; before any, nothing */
	{
		bust_console ab;
		bust_console_init(&ab);
		bust_settings *const s2 = bust_settings_create();
		ab.settings = s2;
		int const dither = bust_settings_dither(s2);
		CHECK(!bust_console_exec(&ab, "ab", out, sizeof out) && strstr(out, "no row"), "ab before any system change: nothing (%s)", out);
		int const was = bust_settings_lighting(s2);
		CHECK(bust_console_exec(&ab, "system lighting soft", out, sizeof out) && bust_settings_lighting(s2) == BUST_LIGHTING_SOFT, "set lighting");
		CHECK(bust_console_exec(&ab, "ab", out, sizeof out) && bust_settings_lighting(s2) == was, "ab: lighting back (%s)", out);
		CHECK(bust_console_exec(&ab, "ab", out, sizeof out) && bust_settings_lighting(s2) == BUST_LIGHTING_SOFT, "ab: lighting soft again (%s)", out);
		CHECK(bust_settings_dither(s2) == dither, "ab leaves the other rows");
		CHECK(!bust_console_exec(&ab, "system lighting nope", out, sizeof out) && bust_console_exec(&ab, "ab", out, sizeof out)
			&& bust_settings_lighting(s2) == was, "a refused value leaves the pair (%s)", out);
		ab.settings = NULL;
		bust_settings_destroy(s2);
	}
	c.settings = NULL;
	bust_settings_destroy(set);
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
