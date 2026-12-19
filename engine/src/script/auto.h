/* auto.h — automation scripts: a Lua script that drives the engine through the player's own paths (CONTENT.md).
 *
 * The script runs as a coroutine resumed once per main-loop iteration. Its functions:
 *   wait(n)               let n loops pass (default 1)
 *   press(b, ...)         press logical pad buttons for one loop: "up" "down" "left" "right" "cross" "circle" "square"
 *                         "triangle" "start" "select" "l1" "r1" "l2" "r2"
 *   hold(b, ...)          keep buttons held until release(b, ...)
 *   key(c)                press a raw key for one loop (string.char(128 + 66) F9 the debug freeze, "r" the reset, "`" the
 *                         console's key, "\r" Enter, string.char(27) Esc)
 *   type(s)               type text this loop, as the system's text input (the console's input line; at most 23 bytes)
 *   touch(x, y)           a finger (the left mouse button) down at (x, y) of the drawing space, or moved there while down:
 *                         it stays down through waits; lift() raises it. With --touch-sim this is a touch screen's finger,
 *                         through the platform's own event path (the touch buttons, the menus' taps)
 *   lift()                the finger up
 *   state()               a read-only snapshot: { loop, screen, battle = {...} (sub: the part of a tick past it the scene was drawn at), camera = {...}, touch = { shown, {name, x, y, w, h}...,
 *                         screen = {x, y, w, h} (the whole output in the drawing space, while the buttons are on the screen layer) },
 *                         draw = { <group> = { x0, y0, x1, y1, cx, cy, n } ... } (the last frame's draw groups, gfx.h bust_gfx_group:
 *                         stage floor shadow1 shadow2 dancer1 dancer2 companion1 companion2 effects hud; the box and the corners'
 *                         mean in the drawing space, n the corners; a group not drawn is absent) }
 *   wait_until(f, n)      wait until f(state()) is true, at most n loops; false on time-out
 *   expect(cond, message) record a failure (the run then exits 1)
 *   console(line)         run a debug console line at this loop's end, its answer printed ("speed 8", "speed 1"; app/console.h)
 *   env(name)             an environment variable's value (nil when unset or empty)
 *   log(...)              print a line
 *   quit()                end the run (as does the script's end)
 *   page_open(name)       open the options page `name` ("system", "controls", "sound", "game", "shaders", ...) as its menu
 *                         row does; page_tab(n) shows its tab n; page_point(row) puts the cursor on a row (then press("cross")
 *                         runs an action, "start" applies staged settings); page_choose(row, n) sets an option row to its n-th
 *                         value as a click on that value does; page_slide(row, permille) sets a slider row as a drag along
 *                         its track does (0..1000); page_close() leaves it, staged changes dropped. Rows, tabs and
 *                         values count from 1. state().page: { name, tab, tabs, cursor, asking, ask (the question: 0 the row's,
 *                         1 KEEP THESE SETTINGS?, 2 APPLY CHANGES?, 3 a key's), sub (the answer under the cursor), pending
 *                         (staged changes wait for APPLY), capture (a key row waits for its key), rows = {
 *                         { label, kind ("header" "option" "action" "legend" "tab"), enabled, option, action, value, slider, listed
 *                         (an engine setting: Left / Right step it round its values), count (its values),
 *                         choices = { ... } } ... } } while one is open
 *   state().pass_us       the last loop pass's own time in microseconds (its pacing's wait left out): a freeze shows here
 *   state().micros        the wall clock in microseconds (bust_platform_micros), for a load's whole time
 * The screens: "title" "menu" "select" "versus" "options" "loading" "battle" "pause" "dance_view" "practice_result"
 * "credits" "movie" (the boot's movies too, outside the main loop: state() has the screen alone) "logos" (the boot's, likewise) "quit" (the Esc dialog) "free_prompt" (Free Play's end), "loss_prompt" (ON LOSS PROMPT's), "frozen" (the debug freeze) "console" (its
 * box open). */
#ifndef BUST_SCRIPT_AUTO_H
#define BUST_SCRIPT_AUTO_H

#include "../app/battle.h"
#include "../app/battle_setup.h"

/* What the script may read, filled by the main loop before each resume. */
typedef struct {
	int loop;
	char const *screen;
	bust_battle_state const *battle;   /* NULL outside a battle */
	bust_battle_setup const *setup;
	char const *menu;     /* the menu list shown (the main menu and its lists), NULL elsewhere */
	int menu_cursor;
	int menu_bottom;      /* where the last shown row ends (its frame's foot, or a text row's letters'), in the drawing space (state().menu.bottom) */
	bool select;          /* the 1P select is up (state().select): its cursor's slots (the opponent's -1 but at its pick) and the list's first row */
	int select_slot, select_opponent, select_top;
	/* the touch buttons drawn this frame, in the drawing space (state().touch: shown, and { name, x, y, w, h } each) */
	bool touch_shown;
	int touch_count;
	struct { char const *name; int x, y, w, h; } touch[16];
	struct bust_renderer const *r;   /* the last ended frame's draw groups (state().draw) */
	bool touch_screen;    /* the buttons are on the screen layer: screen_* the output's extent in the drawing space (state().touch.screen) */
	int screen_x0, screen_y0, screen_x1, screen_y1;
	bool versus;                    /* the versus select is up: player 1's phase (0 the dancer, 1 the stage, 2 ready) and leave tag, the stage picked, EXIT's hold in ticks */
	int versus_phase, versus_stage, versus_hold;
	bool versus_tag;
	/* the 1P select's Tutorial mode and its roulette (state().select.tutorial, .roulette) */
	bool select_tutorial, select_roulette;
	/* the Tutorial's director on a Tutorial round, NULL elsewhere (state().tutorial: page (-1 none), frozen, need, fade,
	 * part, hud) */
	struct bust_tutorial_view { int page, need, fade, part, hud; bool frozen; } const *tutorial;
	int menu_last_y;      /* the last shown row's y (state().menu.last_y) */
	bool help;            /* the menus' help box is on (the shared setting menu_help; state().help) */
	void const *page;     /* the options page open (app/option_page.h bust_option_page; state().page), NULL none */
	u32 pass_us;          /* the last loop pass's own time (state().pass_us) */
	u64 micros;           /* the wall clock (state().micros) */
	/* the SHADERS page's BENCHMARK screen (app/shader_test.h bust_shader_test; state().shader_test: stage, permille,
	 * fps_with, fps_without, slow), NULL while it is not up */
	void const *shader_test;
	int cheevos;          /* RetroAchievements: the loaded set's achievements (state().cheevos), 0 without a set, -1 without a client */
} bust_auto_view;

/* What the script asks for this loop. */
typedef struct {
	u32 pressed;        /* logical buttons pressed this loop */
	u32 held;           /* logical buttons held */
	char keys[8];       /* raw keys pressed this loop (0-terminated) */
	char text[128];     /* text typed this loop (type(s); the console's input line) */
	char console[256];  /* console lines to run this loop, each ended by '\n' (console(line)) */
	bool quit;
	char shot[512];     /* shot(path): write this loop's picture to path once drawn ("" none) */
	int touch;          /* this loop's finger event: 0 none, 1 down, 2 up, 3 moved (touch / lift) */
	int touch_x, touch_y;   /* its place in the drawing space */
	char page_open[24];   /* page_open(name): the options page to open ("" none) */
	int page_tab, page_point, page_choose;   /* page_tab / page_point / page_choose: the tab or row + 1 (0 none) */
	int page_value;       /* page_choose's value, from 0 */
	int page_slide, page_permille;   /* page_slide: the row + 1 (0 none) and the place along its track, 0..1000 */
	bool page_close;
} bust_auto_input;

/* Loads `path` as the automation script; false (with a message) on an error. */
bool bust_auto_start(char const *path);
bool bust_auto_active(void);
/* Whether the script used touch(): the touch buttons and the menus' pointer then run under the automation. */
bool bust_auto_touches(void);
/* Resumes the script for this loop and returns what it asks for. */
void bust_auto_step(bust_auto_view const *view, bust_auto_input *out);
/* The failures recorded by expect() (and script errors). */
int bust_auto_failures(void);

#endif
