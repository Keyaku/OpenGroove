/* test_console.c — the debug console (app/console.h): the commands' effects and answers, the input line's editing, the
 * history's search, the completion, the log, and the box: its layout, its pixels and the mouse on it. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/app/console.h"
#include "../src/app/settings.h"
#include "../src/format/font.h"
#include "../src/format/sfx.h"
#include "../src/gfx/upscale.h"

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
	{   /* upscale: ADAPTIVE's two choices for the run */
		CHECK(bust_console_exec(&c, "upscale", out, sizeof out) && strstr(out, "method ADAPTIVE") && strstr(out, "dancers 4") && strstr(out, "detail soft"),
			"upscale says its state (%s)", out);
		CHECK(bust_console_exec(&c, "upscale method mmpx", out, sizeof out) && c.up_method == BUST_UPSCALE_MMPX, "upscale method mmpx (%s)", out);
		CHECK(bust_console_exec(&c, "upscale method next", out, sizeof out) && c.up_method == BUST_UPSCALE_SMOOTH && !strcmp(out, "upscale method SMOOTH"),
			"upscale method next (%s)", out);
		CHECK(bust_console_exec(&c, "upscale method next", out, sizeof out) && bust_console_exec(&c, "upscale method next", out, sizeof out)
			&& c.up_method == BUST_UPSCALE_ADAPTIVE, "upscale method next comes round to ADAPTIVE (%s)", out);
		CHECK(bust_console_exec(&c, "upscale method prev", out, sizeof out) && c.up_method == BUST_UPSCALE_CONTOUR, "upscale method prev (%s)", out);
		CHECK(!bust_console_exec(&c, "upscale method bicubic", out, sizeof out) && c.up_method == BUST_UPSCALE_CONTOUR, "upscale method takes a method's name alone (%s)", out);
		CHECK(bust_console_exec(&c, "upscale method ADAPTIVE", out, sizeof out) && c.up_method == BUST_UPSCALE_ADAPTIVE, "upscale method ADAPTIVE (%s)", out);
		CHECK(bust_console_exec(&c, "upscale dancers 2", out, sizeof out) && c.up_dancers == 2, "upscale dancers 2 (%s)", out);
		CHECK(bust_console_exec(&c, "upscale dancers off", out, sizeof out) && c.up_dancers == 1, "upscale dancers off (%s)", out);
		CHECK(bust_console_exec(&c, "upscale dancers 3", out, sizeof out) && bust_console_exec(&c, "upscale dancers 0", out, sizeof out)
			&& c.up_dancers == 1 && !strcmp(out, "upscale dancers off"), "upscale dancers 0 is off (%s)", out);
		CHECK(!bust_console_exec(&c, "upscale dancers 7", out, sizeof out) && c.up_dancers == 1, "upscale dancers 7 is refused (%s)", out);
		CHECK(bust_console_exec(&c, "upscale detail whole", out, sizeof out) && c.up_whole, "upscale detail whole (%s)", out);
		CHECK(bust_console_exec(&c, "upscale detail soft", out, sizeof out) && !c.up_whole, "upscale detail soft (%s)", out);
		CHECK(!bust_console_exec(&c, "upscale detail sharp", out, sizeof out) && !c.up_whole, "upscale detail takes whole or soft alone (%s)", out);
	}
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
	bust_console_edit(&c, BUST_EDIT_BACKSPACE);
	CHECK(!strcmp(c.input, "hud on") && c.cur == 6, "typed and backspaced (%s)", c.input);
	bust_console_edit(&c, BUST_EDIT_ENTER);
	CHECK(!c.hide_hud && c.log_count == 2 && !strcmp(c.log[0], "> hud on") && !strcmp(c.log[1], "hud on") && !c.len && !c.cur,
		"enter runs the line and logs it (%d)", c.log_count);
	bust_console_edit(&c, BUST_EDIT_UP);
	CHECK(!strcmp(c.input, "hud on") && c.cur == 6, "up recalls the last line, the cursor at its end");
	bust_console_edit(&c, BUST_EDIT_DOWN);
	CHECK(!c.len, "down past the newest gives the empty line back");
	{   /* an empty line runs nothing and is not logged: it says how to get help, once */
		int const before = c.log_count, history = c.history_count;
		bust_console_edit(&c, BUST_EDIT_ENTER);
		CHECK(c.log_count == before + 1 && strstr(c.log[before], "help") && c.history_count == history, "an empty Enter says how to get help (%s)",
			c.log[c.log_count - 1]);
		bust_console_edit(&c, BUST_EDIT_ENTER);
		bust_console_type(&c, "   ");
		bust_console_edit(&c, BUST_EDIT_ENTER);
		CHECK(c.log_count == before + 1 && !c.len && c.history_count == history, "more empty Enters add nothing (%d lines)", c.log_count - before);
	}
	{   /* the cursor: Left, Right, Home, End, by words with Ctrl; typing and deleting happen where it stands */
		bust_console_type(&c, "system lighting");
		bust_console_edit(&c, BUST_EDIT_HOME);
		CHECK(c.cur == 0, "Home (%d)", c.cur);
		bust_console_edit(&c, BUST_EDIT_RIGHT);
		bust_console_edit(&c, BUST_EDIT_RIGHT);
		bust_console_edit(&c, BUST_EDIT_LEFT);
		CHECK(c.cur == 1, "Right, Right, Left (%d)", c.cur);
		bust_console_type(&c, "Y");
		CHECK(!strcmp(c.input, "sYystem lighting") && c.cur == 2, "typed at the cursor (%s)", c.input);
		bust_console_edit(&c, BUST_EDIT_BACKSPACE);
		bust_console_edit(&c, BUST_EDIT_DELETE);
		CHECK(!strcmp(c.input, "sstem lighting") && c.cur == 1, "Backspace before the cursor, Delete at it (%s)", c.input);
		bust_console_type(&c, "y");
		bust_console_edit(&c, BUST_EDIT_END);
		CHECK(c.cur == c.len && c.len == 15, "End (%d)", c.cur);
		bust_console_edit(&c, BUST_EDIT_LEFT | BUST_EDIT_CTRL);
		CHECK(c.cur == 7, "Ctrl-Left: the word's start (%d)", c.cur);
		bust_console_edit(&c, BUST_EDIT_LEFT | BUST_EDIT_CTRL);
		bust_console_edit(&c, BUST_EDIT_RIGHT | BUST_EDIT_CTRL);
		CHECK(c.cur == 6, "Ctrl-Right: the word's end (%d)", c.cur);
		bust_console_edit(&c, 'e' | BUST_EDIT_CTRL);
		CHECK(c.cur == c.len, "Ctrl-E");
		bust_console_edit(&c, 'a' | BUST_EDIT_CTRL);
		CHECK(c.cur == 0, "Ctrl-A");
		/* whole words: Ctrl-Backspace before the cursor, Ctrl-Delete after it; a symbol parts two words */
		bust_console_edit(&c, 'u' | BUST_EDIT_CTRL);
		bust_console_type(&c, "lua return a.bcd+ef");
		bust_console_edit(&c, BUST_EDIT_BACKSPACE | BUST_EDIT_CTRL);
		CHECK(!strcmp(c.input, "lua return a.bcd+"), "Ctrl-Backspace: the word (%s)", c.input);
		bust_console_edit(&c, BUST_EDIT_BACKSPACE | BUST_EDIT_CTRL);
		CHECK(!strcmp(c.input, "lua return a."), "Ctrl-Backspace: the symbol and the word before it (%s)", c.input);
		bust_console_edit(&c, BUST_EDIT_HOME);
		bust_console_edit(&c, BUST_EDIT_DELETE | BUST_EDIT_CTRL);
		CHECK(!strcmp(c.input, " return a.") && c.cur == 0, "Ctrl-Delete: the word after (%s)", c.input);
		bust_console_edit(&c, BUST_EDIT_DELETE | BUST_EDIT_CTRL);
		CHECK(!strcmp(c.input, " a."), "Ctrl-Delete: the space and the word after it (%s)", c.input);
		/* Ctrl-U cuts the line, Ctrl-Y puts it back; Ctrl-K from the cursor, Ctrl-W the word before */
		bust_console_edit(&c, 'u' | BUST_EDIT_CTRL);
		CHECK(!c.len && !strcmp(c.kill, " a."), "Ctrl-U cuts the line (%s)", c.kill);
		bust_console_type(&c, "fog");
		bust_console_edit(&c, 'y' | BUST_EDIT_CTRL);
		CHECK(!strcmp(c.input, "fog a.") && c.cur == 6, "Ctrl-Y puts it back at the cursor (%s)", c.input);
		bust_console_edit(&c, BUST_EDIT_HOME);
		bust_console_edit(&c, BUST_EDIT_RIGHT | BUST_EDIT_CTRL);
		bust_console_edit(&c, 'k' | BUST_EDIT_CTRL);
		CHECK(!strcmp(c.input, "fog") && !strcmp(c.kill, " a."), "Ctrl-K cuts from the cursor (%s)", c.input);
		bust_console_edit(&c, 'w' | BUST_EDIT_CTRL);
		CHECK(!c.len && !strcmp(c.kill, "fog"), "Ctrl-W cuts the word before (%s)", c.kill);
		/* the selection (Shift with the cursor's keys): typing replaces it, Ctrl-C copies it, Ctrl-X cuts it, Ctrl-V asks
		 * for the system's clipboard */
		bust_console_type(&c, "light off");
		bust_console_edit(&c, BUST_EDIT_LEFT | BUST_EDIT_SHIFT | BUST_EDIT_CTRL);
		CHECK(c.cur == 6 && c.sel == 9, "Shift-Ctrl-Left selects the word (%d..%d)", c.cur, c.sel);
		bust_console_edit(&c, 'c' | BUST_EDIT_CTRL);
		CHECK(c.clip_new && !strcmp(c.clip, "off") && !strcmp(c.input, "light off"), "Ctrl-C copies the selection (%s)", c.clip);
		c.clip_new = false;
		bust_console_type(&c, "on");
		CHECK(!strcmp(c.input, "light on") && c.cur == 8 && c.sel == 8, "typing replaces the selection (%s)", c.input);
		bust_console_edit(&c, BUST_EDIT_HOME | BUST_EDIT_SHIFT);
		bust_console_edit(&c, 'x' | BUST_EDIT_CTRL);
		CHECK(c.clip_new && !strcmp(c.clip, "light on") && !c.len, "Ctrl-X cuts the selection (%s)", c.clip);
		c.clip_new = false;
		bust_console_edit(&c, 'c' | BUST_EDIT_CTRL);
		CHECK(!c.clip_new, "Ctrl-C with nothing to copy leaves the clipboard");
		bust_console_edit(&c, 'v' | BUST_EDIT_CTRL);
		CHECK(c.want_paste, "Ctrl-V asks for the clipboard");
		c.want_paste = false;
		bust_console_type(&c, "fog on\nhud off");
		CHECK(!strcmp(c.input, "fog on"), "a paste is its first line (%s)", c.input);
		bust_console_edit(&c, 'u' | BUST_EDIT_CTRL);
	}
	for (int i = 0; i < BUST_CONSOLE_LOG; i++) {
		bust_console_type(&c, "fog"); bust_console_edit(&c, BUST_EDIT_ENTER);
	}
	CHECK(c.log_count == BUST_CONSOLE_LOG && !strcmp(c.log[BUST_CONSOLE_LOG - 1], c.no_fog ? "fog off" : "fog on"), "the log keeps the newest lines");
	/* the history keeps a line once when it repeats the one before (`hud on`, `fog` x n, `hud on` is three lines) */
	CHECK(c.history_count == 2 && !strcmp(c.history[0], "hud on") && !strcmp(c.history[1], "fog"), "a repeated line is kept once (%d)",
		c.history_count);
	bust_console_type(&c, "hud on");
	bust_console_edit(&c, BUST_EDIT_ENTER);
	CHECK(c.history_count == 3 && !strcmp(c.history[2], "hud on"), "a line apart from its repeat is kept (%d)", c.history_count);
	{   /* Up and Down search the history by what is typed, as a shell does, and keep the typed line */
		static char const *const lines[] = { "hud off", "fog on", "hold on", "hud on", "freecam off", "hud" };
		for (int i = 0; i < BUST_ARRAY_LEN(lines); i++) {
			bust_console_type(&c, lines[i]); bust_console_edit(&c, BUST_EDIT_ENTER);
		}
		bust_console_type(&c, "hu");
		bust_console_edit(&c, BUST_EDIT_UP);
		CHECK(!strcmp(c.input, "hud"), "Up: the newest line that begins with what is typed (%s)", c.input);
		bust_console_edit(&c, BUST_EDIT_UP);
		CHECK(!strcmp(c.input, "hud on"), "Up again: the one before, the lines between passed over (%s)", c.input);
		bust_console_edit(&c, BUST_EDIT_UP);
		CHECK(!strcmp(c.input, "hud off"), "and the one before that (%s)", c.input);
		bust_console_edit(&c, BUST_EDIT_UP);
		CHECK(!strcmp(c.input, "hud on"), "and the oldest, a `hud on` again (%s)", c.input);
		bust_console_edit(&c, BUST_EDIT_UP);
		CHECK(!strcmp(c.input, "hud on"), "Up past the oldest match leaves the line (%s)", c.input);
		bust_console_edit(&c, BUST_EDIT_DOWN);
		bust_console_edit(&c, BUST_EDIT_DOWN);
		bust_console_edit(&c, BUST_EDIT_DOWN);
		CHECK(!strcmp(c.input, "hud"), "Down comes back through them (%s)", c.input);
		bust_console_edit(&c, BUST_EDIT_DOWN);
		CHECK(!strcmp(c.input, "hu") && c.cur == 2, "Down past the newest: the line as it was typed (%s)", c.input);
		bust_console_edit(&c, BUST_EDIT_DOWN);
		CHECK(!strcmp(c.input, "hu"), "Down again leaves it (%s)", c.input);
		/* a recalled line edited is the typed line from there on */
		bust_console_edit(&c, BUST_EDIT_UP);
		bust_console_type(&c, " off");
		bust_console_edit(&c, BUST_EDIT_DOWN);
		CHECK(!strcmp(c.input, "hud off"), "an edited recall is the line being typed (%s)", c.input);
		bust_console_edit(&c, 'u' | BUST_EDIT_CTRL);
		bust_console_type(&c, "zz");
		bust_console_edit(&c, BUST_EDIT_UP);
		CHECK(!strcmp(c.input, "zz"), "Up with no line beginning so leaves what is typed (%s)", c.input);
		bust_console_edit(&c, 'u' | BUST_EDIT_CTRL);
	}
	/* the socket's lines are logged as typed ones, marked net> */
	bust_console_remote(&c, "hud off\n", out, sizeof out);
	CHECK(c.hide_hud && !strcmp(c.log[BUST_CONSOLE_LOG - 2], "net> hud off") && !strcmp(c.log[BUST_CONSOLE_LOG - 1], "hud off")
		&& !strcmp(out, "hud off"), "a socket line runs and is logged (%s / %s)", c.log[BUST_CONSOLE_LOG - 2], out);

	/* the box: laid out on a space, by its text's size; the built-in font under 12 pixels to the em or without a font */
	{
		bust_console_geom g = bust_console_layout(&c, 512, 256);
		CHECK(g.text_px == 8 && g.cw == 6 && g.ch == 9 && g.unit == 1, "512 x 256: the built-in font at 1x (%d, %d x %d)", g.text_px, g.cw, g.ch);
		CHECK(g.x >= 0 && g.y >= 0 && g.x + g.w <= 512 && g.y + g.h <= 256 && g.w == 512 && g.h == 153, "the box inside the space (%d,%d %dx%d)",
			g.x, g.y, g.w, g.h);
		CHECK(g.cols == 82 && g.rows == 13 && c.cols == g.cols && c.rows == g.rows, "its log: 82 x 13 (%d x %d)", g.cols, g.rows);
		CHECK(g.pane_y > g.title_h && g.pane_y + g.pane_h < g.in_y && g.in_y + g.in_h < g.h && g.bar_x + g.bar_w == g.pane_x + g.pane_w
			&& g.log_x + g.cols * g.cw <= g.bar_x, "the title, the pane, the bar and the field do not overlap");
		g = bust_console_layout(&c, 1920, 1080);
		CHECK(g.text_px == 16 && g.cw == 12 && g.unit == 2 && g.w == 1920 * 62 / 100 && g.h == 648 && g.x == (1920 - g.w) / 2 && g.y == 64,
			"1920 x 1080: text 16, the box 62 %% by 60 %% (%d, %d,%d %dx%d)", g.text_px, g.x, g.y, g.w, g.h);
		g = bust_console_layout(&c, 2560, 1440);
		CHECK(g.text_px == 24 && g.unit == 3, "2560 x 1440: text 24 (%d)", g.text_px);
		/* an upright screen: the text by its shorter side, the box as wide as the space */
		bust_console_geom const up = bust_console_layout(&c, 1080, 2400), across = bust_console_layout(&c, 2400, 1080);
		CHECK(up.text_px == across.text_px && up.w == 1080 && up.rows > across.rows, "upright: text %d (across %d), %d wide, %d rows (across %d)",
			up.text_px, across.text_px, up.w, up.rows, across.rows);
		/* the display's density, where known: no smaller than 16 of its points */
		c.density = 2.625f;
		g = bust_console_layout(&c, 1080, 2400);
		CHECK(g.text_px == 40, "a dense display: text 40 (%d)", g.text_px);
		c.keyboard_below = true;
		c.box_for[0] = 0;
		g = bust_console_layout(&c, 1080, 2400);
		CHECK(g.y + g.h <= 2400 * 44 / 100, "above a touch keyboard: the box in the top 44 %% (%d..%d)", g.y, g.y + g.h);
		/* below the debug buttons' row, drawn over it at the space's top */
		c.keep_top = 200;
		c.box_for[0] = 0;
		g = bust_console_layout(&c, 1080, 2400);
		CHECK(g.y == 200 && g.y + g.h <= 2400 * 44 / 100, "below the debug buttons' row (%d..%d)", g.y, g.y + g.h);
		c.density = 0; c.keyboard_below = false; c.keep_top = 0;
	}
	{   /* the log's scroll, by rows, within what the box does not show */
		bust_console_geom const g = bust_console_layout(&c, 512, 256);
		int const most = g.total - g.rows;
		CHECK(g.total >= BUST_CONSOLE_LOG && c.scroll == 0 && g.top == most, "the newest rows show (%d rows, first %d)", g.total, g.top);
		bust_console_scroll(&c, 1000);
		CHECK(c.scroll == most, "the scroll stops at the oldest row (%d of %d)", c.scroll, most);
		CHECK(bust_console_layout(&c, 512, 256).top == 0 && bust_console_layout(&c, 512, 256).thumb_y == g.pane_y, "the bar's thumb at the top");
		bust_console_scroll(&c, -1000);
		CHECK(c.scroll == 0, "and at the newest");
		bust_console_edit(&c, BUST_EDIT_PAGE_UP);
		CHECK(c.scroll == g.rows - 1, "Page Up: a page less a row (%d)", c.scroll);
		bust_console_edit(&c, BUST_EDIT_HOME | BUST_EDIT_CTRL);
		CHECK(c.scroll == most, "Ctrl-Home: the oldest row");
		bust_console_edit(&c, BUST_EDIT_END | BUST_EDIT_CTRL);
		CHECK(c.scroll == 0, "Ctrl-End: the newest");
	}
	{   /* the box's pixels over a picture: opaque inside, the picture untouched outside; the same pixels at any place */
		static u32 px[1024 * 512], moved[1024 * 512];
		for (size_t i = 0; i < BUST_ARRAY_LEN(px); i++) {
			px[i] = moved[i] = 0x00ff00ffu;
		}
		bust_console_geom const g = bust_console_layout(&c, 1024, 512);
		bust_console_compose(&c, px, 1024, 512);
		int outside = 0, inside = 0;
		for (int y = 0; y < 512; y++) {
			for (int x = 0; x < 1024; x++) {
				bool const in = x >= g.x && x < g.x + g.w && y >= g.y && y < g.y + g.h;
				outside += !in && px[(size_t)y * 1024 + x] != 0x00ff00ffu;
				inside += in && px[(size_t)y * 1024 + x] == 0x00ff00ffu;
			}
		}
		CHECK(!outside && !inside, "the box is opaque and the picture round it untouched (%d outside, %d inside)", outside, inside);
		/* text in the title, in the log and on the input line */
		int title = 0, log = 0, input = 0;
		bust_console_type(&c, "fog");
		bust_console_compose(&c, px, 1024, 512);
		for (int y = 0; y < g.h; y++) {
			for (int x = 0; x < g.w; x++) {
				u32 const v = px[(size_t)(g.y + y) * 1024 + (g.x + x)];
				title += y < g.title_h && v == 0x00e8e8e8u;
				log += y >= g.pane_y && y < g.pane_y + g.pane_h && x < g.bar_x && v != 0x0016181cu;
				input += y >= g.in_y && y < g.in_y + g.in_h && v == 0x0090ff90u;
			}
		}
		CHECK(title > 20 && log > 200 && input > 20, "the title, the log and the input line are drawn (%d, %d, %d pixels)", title, log, input);
		/* the cursor's bar after the typed text, then before it */
		int const cx = g.x + g.in_text_x + 3 * g.cw, cy = g.y + g.in_y + g.unit + g.ch / 2;
		CHECK(px[(size_t)cy * 1024 + cx] == 0x00e8e8e8u, "the cursor after the text (%06x)", px[(size_t)cy * 1024 + cx]);
		bust_console_edit(&c, BUST_EDIT_HOME);
		bust_console_compose(&c, px, 1024, 512);
		CHECK(px[(size_t)cy * 1024 + cx] != 0x00e8e8e8u && px[(size_t)cy * 1024 + g.x + g.in_text_x] == 0x00e8e8e8u, "Home moves it to the line's start");
		bust_console_edit(&c, 'u' | BUST_EDIT_CTRL);
		/* the mouse: outside the box it is the game's */
		CHECK(!bust_console_mouse(&c, 1024, 512, g.x + g.w / 2, g.y + g.h + 20, true, true, false, 0) && c.drag == BUST_CONSOLE_DRAG_NONE,
			"a click outside the box is not the console's");
		bust_console_mouse(&c, 1024, 512, g.x + g.w / 2, g.y + g.h + 20, false, false, true, 0);
		/* the wheel scrolls the log */
		CHECK(bust_console_mouse(&c, 1024, 512, g.x + 40, g.y + g.pane_y + 10, false, false, false, 2) && c.scroll == 6, "the wheel: three rows a notch (%d)", c.scroll);
		bust_console_mouse(&c, 1024, 512, g.x + 40, g.y + g.pane_y + 10, false, false, false, -2);
		/* the bar's thumb dragged to the track's top: the oldest row; a click on the track pages */
		bust_console_geom const at = bust_console_layout(&c, 1024, 512);
		int const bx = g.x + at.bar_x + at.bar_w / 2;
		bust_console_mouse(&c, 1024, 512, bx, g.y + at.thumb_y + 1, true, true, false, 0);
		CHECK(c.drag == BUST_CONSOLE_DRAG_BAR, "the thumb is held (%d)", c.drag);
		bust_console_mouse(&c, 1024, 512, bx, g.y + at.pane_y - 30, false, true, false, 0);
		CHECK(c.scroll == at.total - at.rows, "the thumb dragged to the top: the oldest row (%d of %d)", c.scroll, at.total - at.rows);
		bust_console_mouse(&c, 1024, 512, bx, g.y + at.pane_y + at.pane_h + 30, false, true, false, 0);
		bust_console_mouse(&c, 1024, 512, bx, g.y + at.pane_y + at.pane_h + 30, false, false, true, 0);
		CHECK(c.scroll == 0 && c.drag == BUST_CONSOLE_DRAG_NONE, "dragged to the foot and let go: the newest (%d)", c.scroll);
		bust_console_mouse(&c, 1024, 512, bx, g.y + at.pane_y + 2, true, true, false, 0);
		bust_console_mouse(&c, 1024, 512, bx, g.y + at.pane_y + 2, false, false, true, 0);
		CHECK(c.scroll == at.rows - 1, "a click on the track above the thumb: a page back (%d)", c.scroll);
		bust_console_scroll(&c, -1000);
		/* a drag over the log selects its text; Ctrl-C copies it, the lines apart */
		bust_console_exec(&c, "clear", out, sizeof out);
		bust_console_log(&c, "first line");
		bust_console_log(&c, "second line");
		bust_console_geom const lg = bust_console_layout(&c, 1024, 512);
		bust_console_mouse(&c, 1024, 512, lg.x + lg.log_x + 6 * lg.cw, lg.y + lg.log_y + lg.ch / 2, true, true, false, 0);
		bust_console_mouse(&c, 1024, 512, lg.x + lg.log_x + 6 * lg.cw, lg.y + lg.log_y + lg.ch + lg.ch / 2, false, true, false, 0);
		bust_console_mouse(&c, 1024, 512, lg.x + lg.log_x + 6 * lg.cw, lg.y + lg.log_y + lg.ch + lg.ch / 2, false, false, true, 0);
		CHECK(c.picked && c.pick_a[0] == 0 && c.pick_a[1] == 6 && c.pick_b[0] == 1 && c.pick_b[1] == 6, "a drag over the log selects (%d,%d to %d,%d)",
			c.pick_a[0], c.pick_a[1], c.pick_b[0], c.pick_b[1]);
		bust_console_edit(&c, 'c' | BUST_EDIT_CTRL);
		CHECK(c.clip_new && !strcmp(c.clip, "line\nsecond"), "Ctrl-C copies the log's selection (%s)", c.clip);
		c.clip_new = false;
		bust_console_compose(&c, px, 1024, 512);
		u32 const *const row0 = px + (size_t)(lg.y + lg.log_y) * 1024 + lg.x + lg.log_x, *const row1 = row0 + (size_t)lg.ch * 1024;
		CHECK(row0[5 * lg.cw] == 0x0016181cu && row0[6 * lg.cw] == 0x002f4f8cu && row0[10 * lg.cw] == 0x002f4f8cu && row0[11 * lg.cw] == 0x0016181cu
			&& row1[0] == 0x002f4f8cu && row1[5 * lg.cw] == 0x002f4f8cu && row1[6 * lg.cw] == 0x0016181cu,
			"the selection is drawn: the first line from its start to the line's end, the last to its end");
		bust_console_mouse(&c, 1024, 512, lg.x + lg.log_x + 6 * lg.cw, lg.y + lg.log_y + lg.ch / 2, true, true, false, 0);
		bust_console_mouse(&c, 1024, 512, lg.x + lg.log_x + 6 * lg.cw, lg.y + lg.log_y + lg.ch / 2, false, false, true, 0);
		CHECK(!c.picked, "a click selects nothing");
		/* a click on the input line places the cursor, a drag selects */
		bust_console_type(&c, "system lighting");
		int const iy = lg.y + lg.in_y + lg.in_h / 2;
		bust_console_mouse(&c, 1024, 512, lg.x + lg.in_text_x + 7 * lg.cw, iy, true, true, false, 0);
		CHECK(c.cur == 7 && c.sel == 7 && c.drag == BUST_CONSOLE_DRAG_INPUT, "a click on the line places the cursor (%d)", c.cur);
		bust_console_mouse(&c, 1024, 512, lg.x + lg.in_text_x + 40 * lg.cw, iy, false, true, false, 0);
		bust_console_mouse(&c, 1024, 512, lg.x + lg.in_text_x + 40 * lg.cw, iy, false, false, true, 0);
		CHECK(c.cur == 15 && c.sel == 7, "a drag selects to the line's end (%d..%d)", c.sel, c.cur);
		bust_console_edit(&c, 'c' | BUST_EDIT_CTRL);
		CHECK(c.clip_new && !strcmp(c.clip, "lighting"), "and Ctrl-C copies it (%s)", c.clip);
		c.clip_new = false;
		bust_console_edit(&c, 'u' | BUST_EDIT_CTRL);
		/* the title bar drags the box, which stays inside the space and is painted the same there */
		bust_console_compose(&c, px, 1024, 512);
		u32 const serial = c.serial - c.moves;
		bust_console_mouse(&c, 1024, 512, lg.x + 30, lg.y + 4, true, true, false, 0);
		u32 const held = c.serial - c.moves;
		bust_console_mouse(&c, 1024, 512, lg.x + 30 + 57, lg.y + 4 + 33, false, true, false, 0);
		bust_console_geom mv = bust_console_layout(&c, 1024, 512);
		CHECK(mv.x == lg.x + 57 && mv.y == lg.y + 33 && mv.w == lg.w && mv.h == lg.h && c.serial - c.moves == held && held == serial + 1,
			"the title drags the box (%d,%d from %d,%d)", mv.x, mv.y, lg.x, lg.y);
		bust_console_compose(&c, moved, 1024, 512);
		int differ = 0;
		for (int y = 0; y < lg.h; y++) {
			differ += memcmp(px + (size_t)(lg.y + y) * 1024 + lg.x, moved + (size_t)(mv.y + y) * 1024 + mv.x, (size_t)lg.w * sizeof *px) != 0;
		}
		CHECK(!differ, "the moved box holds the same pixels (%d rows differ)", differ);
		bust_console_mouse(&c, 1024, 512, 5000, 5000, false, true, false, 0);
		mv = bust_console_layout(&c, 1024, 512);
		CHECK(mv.x + mv.w == 1024 && mv.y + mv.h == 512, "dragged past the space, it stops at its edge (%d,%d)", mv.x, mv.y);
		bust_console_mouse(&c, 1024, 512, 5000, 5000, false, false, true, 0);
		/* the corner grip sizes it, down to 20 columns by 2 rows */
		bust_console_mouse(&c, 1024, 512, mv.x + mv.w - 3, mv.y + mv.h - 3, true, true, false, 0);
		CHECK(c.drag == BUST_CONSOLE_DRAG_SIZE, "the grip is held (%d)", c.drag);
		bust_console_mouse(&c, 1024, 512, mv.x + mv.w - 3 - 200, mv.y + mv.h - 3 - 60, false, true, false, 0);
		bust_console_geom sz = bust_console_layout(&c, 1024, 512);
		CHECK(sz.w == mv.w - 200 && sz.h == mv.h - 60 && sz.x == mv.x && sz.y == mv.y && sz.cols < mv.cols && sz.rows < mv.rows,
			"the grip sizes the box (%dx%d from %dx%d)", sz.w, sz.h, mv.w, mv.h);
		bust_console_mouse(&c, 1024, 512, 0, 0, false, true, false, 0);
		bust_console_mouse(&c, 1024, 512, 0, 0, false, false, true, 0);
		sz = bust_console_layout(&c, 1024, 512);
		CHECK(sz.cols == 20 && sz.rows == 2, "no smaller than 20 columns by 2 rows (%d x %d)", sz.cols, sz.rows);
		/* the title bar's x asks to close */
		bust_console_mouse(&c, 1024, 512, sz.x + sz.close_x + 3, sz.y + 4, true, true, false, 0);
		bust_console_mouse(&c, 1024, 512, sz.x + sz.close_x + 3, sz.y + 4, false, false, true, 0);
		CHECK(c.want_close && c.drag == BUST_CONSOLE_DRAG_NONE, "the x asks to close the box");
		c.want_close = false;
		/* a line longer than the field: the part with the cursor shows */
		for (int i = 0; i < 6; i++) {
			bust_console_type(&c, "0123456789");
		}
		sz = bust_console_layout(&c, 1024, 512);
		CHECK(c.in_first == 60 - (sz.in_cols - 1) && c.in_first > 0, "a long line shows its end, where the cursor is (%d, %d columns)", c.in_first, sz.in_cols);
		bust_console_edit(&c, BUST_EDIT_HOME);
		bust_console_layout(&c, 1024, 512);
		CHECK(c.in_first == 0, "and its start after Home (%d)", c.in_first);
		bust_console_edit(&c, 'u' | BUST_EDIT_CTRL);
	}
	{   /* the text's font: a fixed-pitch face from 12 pixels to the em, the same cell for every character */
		char err[200] = "";
		char const *const dir = getenv("BUST_FONTS");
		char path[1200];
		snprintf(path, sizeof path, "%s/DotGothic16-Regular.ttf", dir && *dir ? dir : "build/fonts");
		bust_font *const font = bust_font_load(path, err, sizeof err);
		if (!font) {
			printf("  (no font at %s: the box's font text is not checked)\n", path);
		} else {
			bust_console f;
			bust_console_init(&f);
			f.font = font;
			bust_console_geom g = bust_console_layout(&f, 512, 256);
			CHECK(g.cw == 6 && g.ch == 9, "under 12 pixels the built-in font draws (%d x %d)", g.cw, g.ch);
			g = bust_console_layout(&f, 1920, 1080);
			CHECK(g.text_px == 16 && g.cw == 8 && g.ch >= 16 && g.ch <= 24, "the font at 16 pixels: a cell of 8 x %d", g.ch);
			CHECK(g.cols >= 90, "the box holds 90 columns or more (%d)", g.cols);
			bust_console_log(&f, "The quick brown fox jumps over the lazy dog 0123456789 []{}()_|");
			bust_console_type(&f, "upscale dancers 4");
			static u32 px[1920 * 1080];
			memset(px, 0, sizeof px);
			bust_console_compose(&f, px, 1920, 1080);
			/* the log's line: ink in every cell but the spaces', none past its cell's rows, and shades between the text's
			 * colour and the pane's (the coverage blended) */
			char const *const t = f.log[0];
			int empty = 0, spill = 0, shades = 0;
			for (int k = 0; t[k]; k++) {
				int ink = 0;
				for (int y = 0; y < g.ch; y++) {
					for (int x = 0; x < g.cw; x++) {
						u32 const v = px[(size_t)(g.y + g.log_y + y) * 1920 + (size_t)(g.x + g.log_x + k * g.cw + x)];
						ink += v != 0x0016181cu;
						shades += v != 0x0016181cu && v != 0x00d8d8d8u;
					}
				}
				empty += (t[k] != ' ') != (ink > 0);
			}
			for (int x = 0; x < g.cols * g.cw; x++) {
				spill += px[(size_t)(g.y + g.log_y + g.ch) * 1920 + (size_t)(g.x + g.log_x + x)] != 0x0016181cu;
			}
			CHECK(!empty && !spill && shades > 0, "a cell a character: %d cells wrong, %d pixels past the row, %d blended", empty, spill, shades);
			bust_console_release(NULL);
			f.font = NULL;
			bust_font_close(font);
		}
	}
	bust_console_release(NULL);

	bust_console_type(&c, "clear");
	bust_console_edit(&c, BUST_EDIT_ENTER);
	CHECK(c.log_count == 0, "clear empties the log");
	bust_console_log(&c, "a line");
	bust_console_edit(&c, 'l' | BUST_EDIT_CTRL);
	CHECK(c.log_count == 0, "and so does Ctrl-L");

	/* system and its completion: the SYSTEM rows on the settings, Tab growing the word, a second Tab listing */
	bust_settings *const set = bust_settings_create();
	c.settings = set;
	CHECK(bust_console_exec(&c, "system lighting soft", out, sizeof out) && bust_settings_lighting(set) == BUST_LIGHTING_SOFT,
		"system lighting soft (%s)", out);
	CHECK(!bust_console_exec(&c, "system lighting nope", out, sizeof out) && bust_settings_lighting(set) == BUST_LIGHTING_SOFT,
		"a value the row lacks is refused and the row kept (%s)", out);
	bust_console_edit(&c, 'u' | BUST_EDIT_CTRL);
	bust_console_type(&c, "sys");
	bust_console_complete(&c);
	CHECK(!strcmp(c.input, "system "), "Tab completes the command (%s)", c.input);
	bust_console_type(&c, "light");
	bust_console_complete(&c);
	CHECK(!strcmp(c.input, "system lighting "), "Tab completes the row (%s)", c.input);
	bust_console_type(&c, "s");
	bust_console_complete(&c);
	CHECK(!strcmp(c.input, "system lighting soft "), "Tab completes the value (%s)", c.input);
	bust_console_edit(&c, 'u' | BUST_EDIT_CTRL);
	bust_console_type(&c, "system lighting ");
	int const before = c.log_count;
	bust_console_complete(&c);
	CHECK(c.log_count == before, "one Tab with several choices lists nothing");
	bust_console_complete(&c);
	CHECK(c.log_count > before && strstr(c.log[c.log_count - 1], "original") && strstr(c.log[c.log_count - 1], "soft"),
		"a second Tab lists the values (%s)", c.log_count > before ? c.log[c.log_count - 1] : "");
	CHECK(bust_settings_lighting(set) == BUST_LIGHTING_SOFT, "listing the values leaves the setting as it was");
	{   /* the list is in order: the words by their letters, the numbers by their value before them */
		char const *const row = c.log[c.log_count - 1];
		char words[BUST_CONSOLE_LINE], *save = NULL, last[48] = "";
		snprintf(words, sizeof words, "%s", row);
		int unsorted = 0, n = 0;
		for (char *t = strtok_r(words, " ", &save); t; t = strtok_r(NULL, " ", &save), n++) {
			unsorted += strcmp(last, t) > 0;
			snprintf(last, sizeof last, "%s", t);
		}
		CHECK(n > 2 && !unsorted, "the choices are listed in order (%s)", row);
		bust_console_edit(&c, 'u' | BUST_EDIT_CTRL);
		bust_console_type(&c, "speed ");
		bust_console_complete(&c);
		bust_console_complete(&c);
		CHECK(!strcmp(c.log[c.log_count - 1], "1  2  4  8  16  max"), "numbers by their value, then the words (%s)", c.log[c.log_count - 1]);
		bust_console_edit(&c, 'u' | BUST_EDIT_CTRL);
		bust_console_complete(&c);
		bust_console_complete(&c);
		CHECK(!strncmp(c.log[c.log_count - 1], "ab  audio  auto  battle", 23) || strstr(c.log[c.log_count - 2], "ab  audio  auto  battle")
			|| strstr(c.log[c.log_count - 3], "ab  audio  auto  battle"), "the commands in order (%s)", c.log[c.log_count - 1]);
	}
	{   /* upscale and its arguments complete; a word completes where the cursor is, what follows it kept */
		bust_console_edit(&c, 'u' | BUST_EDIT_CTRL);
		bust_console_type(&c, "ups");
		bust_console_complete(&c);
		CHECK(!strcmp(c.input, "upscale "), "Tab completes upscale (%s)", c.input);
		bust_console_type(&c, "da");
		bust_console_complete(&c);
		CHECK(!strcmp(c.input, "upscale dancers "), "and its argument (%s)", c.input);
		bust_console_complete(&c);
		bust_console_complete(&c);
		CHECK(!strcmp(c.log[c.log_count - 1], "2  3  4  off"), "and lists the argument's values (%s)", c.log[c.log_count - 1]);
		bust_console_type(&c, "o");
		bust_console_complete(&c);
		CHECK(!strcmp(c.input, "upscale dancers off "), "and completes one (%s)", c.input);
		bust_console_edit(&c, 'u' | BUST_EDIT_CTRL);
		bust_console_type(&c, "upscale det");
		bust_console_complete(&c);
		bust_console_type(&c, "w");
		bust_console_complete(&c);
		CHECK(!strcmp(c.input, "upscale detail whole "), "upscale detail whole (%s)", c.input);
		bust_console_edit(&c, 'u' | BUST_EDIT_CTRL);
		bust_console_type(&c, "sys lighting");
		bust_console_edit(&c, BUST_EDIT_HOME);
		bust_console_edit(&c, BUST_EDIT_RIGHT | BUST_EDIT_CTRL);
		bust_console_complete(&c);
		CHECK(!strcmp(c.input, "system lighting") && c.cur == 6, "a word completed at the cursor, the rest kept (%s, %d)", c.input, c.cur);
		bust_console_edit(&c, 'u' | BUST_EDIT_CTRL);
	}
	/* ab: the row last set by system flipped back and forth; before any, TEXTURE UPSCALING between OFF and AUTO */
	{
		bust_console ab;
		bust_console_init(&ab);
		bust_settings *const s2 = bust_settings_create();
		ab.settings = s2;
		bust_settings_set_tex_upscale(s2, BUST_TEX_UPSCALE_OFF);
		CHECK(bust_console_exec(&ab, "ab", out, sizeof out) && bust_settings_tex_upscale(s2) == BUST_TEX_UPSCALE_AUTO, "ab: off to auto (%s)", out);
		CHECK(bust_console_exec(&ab, "ab", out, sizeof out) && bust_settings_tex_upscale(s2) == BUST_TEX_UPSCALE_OFF, "ab: back to off (%s)", out);
		int const was = bust_settings_lighting(s2);
		CHECK(bust_console_exec(&ab, "system lighting soft", out, sizeof out) && bust_settings_lighting(s2) == BUST_LIGHTING_SOFT, "set lighting");
		CHECK(bust_console_exec(&ab, "ab", out, sizeof out) && bust_settings_lighting(s2) == was, "ab: lighting back (%s)", out);
		CHECK(bust_console_exec(&ab, "ab", out, sizeof out) && bust_settings_lighting(s2) == BUST_LIGHTING_SOFT, "ab: lighting soft again (%s)", out);
		CHECK(bust_settings_tex_upscale(s2) == BUST_TEX_UPSCALE_OFF, "ab leaves the other rows");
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
