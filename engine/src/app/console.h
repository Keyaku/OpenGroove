/* console.h — the debug console: one command a line, from its box (the key under Esc opens it anywhere; with `live` (the
 * default when someone plays) over the running game, else it freezes the game as the debug freeze does) or the control
 * socket (platform/debugd.h, tools/dev/bustctl.py); both run the same commands and the socket's lines show in the box's
 * log. Not in the original.
 *
 * The box is a window of its own over the picture, apart from the game's screens and their layout: a title bar (dragged,
 * it moves the box; its x closes it), the log with a scroll bar, the input line, a grip at the bottom right corner that
 * sizes it. Its text is a fixed-pitch font's (`font`), a cell a character. The line editor's keys are a window's and a
 * shell's (bust_console_edit); the mouse scrolls, selects and places the cursor (bust_console_mouse).
 *
 * Commands (help lists them: `help` the general ones, `help menu`, `help battle`; a battle's command refuses elsewhere):
 *   battle [N|CODE] [p1 CODE] [p2 CODE] [single] [announcer on|off]
 *                              start a battle from any screen: stage N of the run (1..12: the run's row, N's opponent on its
 *                              stage with the AI counter a run brings there; 12 is ROBO's) or the stage CODE, as dancer p1
 *                              (default the last one played), against p2 (default the stage's dancer); `single` plays that
 *                              round alone (no advance: Free Play's end), `announcer` overrides the setting
 *   end win|lose               end the battle now, the human ahead or behind
 *   audio [music|sfx|crowd|cue ID] [on|off]
 *                              mute or unmute the music, every sound, the crowd's loops, or one cue id (audio lists them)
 *   state                      the battle's numbers (stage, tick, beat, phase, tier, per side score / gauge / level)
 *   dancers [on|off|1|2]       draw both, none, or hide player 1's / player 2's dancer (with its companion and shadow)
 *   hud [on|off]               the battle HUD, and the prompt up (any: main.c prompts_draw), which takes no input while hidden
 *   light [on|off]             the lighting (dancers and stage); off draws the base colours
 *   shadows [on|off]           the dancers' planar shadows
 *   fog [on|off]               the depth fog
 *   auto [on|off|low|good|best] player 1 plays itself (F5), at a level (F6 cycles: LOW the prompted paths' worst, GOOD their best,
 *                              BEST GOOD plus the hidden chains)
 *   freecam [on|off]           the free camera (F7)
 *   fx 1|2 KIND                start an effect on a dancer (game/fx.h: 1 the hit's orbit, 2 the rising puffs, 4..8 the bursts)
 *   tier [off|0|1|2]           force the stage's score tier (F6)
 *   cheat [NAME [VALUE]]       list / read / set a cheat (game/mods.h names: player_attacks, cpu_attacks, player_start,
 *                              cpu_start, player_growth, cpu_growth, limit)
 *   pause / resume / step [N]  the debug freeze; N game frames, then frozen again
 *   speed [N|max]              the game's speed: N (1..16) game frames for each one of the wall clock, max one game frame a
 *                              loop whatever the clock (a test's run as fast as the machine draws); 1 the game's own. Above 1
 *                              the song stands and the battle's clock leaves it; back at 1 the song goes on from the clock
 *                              (a round is the same at any speed). Without N, the speed in force
 *   restart                    the stage from its start (R)
 *   reset                      the console's switches back to their defaults: dancers, hud, light, shadows, fog, stage,
 *                              hold, the audio mutes, tier off, auto and freecam off, KAPO's sky (sky reset, sky auto)
 *   stage [on|off]             the stage's mesh, floor and scripts' drawing (off leaves the sky and the dancers)
 *   hold [on|off]              the round stands still as under the pause (the beat, the music, the voices, the dancers'
 *                              moves) while the camera and the stage go on, with no prompt; off goes on from where it stood
 *   live [on|off]              the box opens over the running game instead of freezing it, drawn over each new
 *                              picture (the keyboard is the console's while it is open; pads still reach the game)
 *   sky early|late|auto | [N [top|body] [on|off]] | only N | all | gradient [on|off] | order orig|flip|N N N N N N N
 *       | halves orig|flip | interleave [on|off] | reset
 *                              KAPO's late sky (the clouds behind the opened doors, tier 2), part by part: strip N (0 the
 *                              lowest .. 6 the highest), its half-transparent top or opaque body; the strips' draw order,
 *                              first to last (the original's 6 5 4 3 2 1 0); the band's halves walked last to first (the
 *                              original's) or first to last; interleave (on by default) draws the strips across the halves
 *                              (every half's farthest strip, then the next), off half by half. Debug only, never saved
 *   lua CHUNK                  runs CHUNK in the content scripts' Lua state, prints its results
 *   mod list | check PATH | install PATH | pack DIR [ZIP]
 *                              the loaded mods with their credits; a mod's check (a directory or a .zip: what it brings and
 *                              what is missing, script/mod_check.h); its install into the mods' place; a directory as a .zip
 *   errors [on|off]            the error line: the heaviest recent message of the engine's log in red at the bottom (F8)
 *   clear                      the input line's log
 * A toggle without an argument flips. Every answer is one or more lines of text. */
#ifndef BUST_APP_CONSOLE_H
#define BUST_APP_CONSOLE_H

#include "../util/bust_a_groove.h"
#include "../util/edit_keys.h"
#include "battle.h"

struct lua_State;
struct bust_font;

enum {
	BUST_CONSOLE_LINE = 120,
	BUST_CONSOLE_LOG = 256,
	BUST_CONSOLE_HISTORY = 64,
	BUST_CONSOLE_ROWS = 200,   /* the most rows of the log the box shows */
	BUST_CONSOLE_CLIP = 8192,
	BUST_SPEED_MAX = 0,   /* speed max: one game frame a loop */
	BUST_SPEED_TOP = 16,
};

/* What a held mouse button is doing to the box. */
enum { BUST_CONSOLE_DRAG_NONE, BUST_CONSOLE_DRAG_MOVE, BUST_CONSOLE_DRAG_SIZE, BUST_CONSOLE_DRAG_BAR, BUST_CONSOLE_DRAG_INPUT,
	BUST_CONSOLE_DRAG_LOG };

typedef struct {
	/* the debug view the main loop applies each frame */
	bool hide_dancer[2];
	bool hide_hud;
	bool no_light;
	bool no_shadow;
	bool no_fog;
	/* the debug keys' state, shared with the main loop (F5, F7, F6: -1 off) */
	bool *autoplay;
	int *auto_level;             /* BUST_AUTO_* */
	bool *freecam;
	bool *error_line;            /* the error line's switch (F8) */
	int *tier;
	/* what the main loop does for the console: a reset, a pause change (-1 none, 0 resume, 1 pause), N steps */
	bool want_reset;
	int want_pause;
	int want_step;
	/* a battle to start (battle): the stage (-1 by the run's number), the run's number (0: by the stage), the dancers (-1
	 * default), single round, the announcer (-1 the setting) */
	struct { bool on; int stage, number, p1, p2, announcer; bool single, tutorial; } want_battle;
	bool want_mods;              /* a mod was installed: the main loop loads the mods again */
	int want_end;                /* end: 1 win, 2 lose, 3 fever (a win at level 6) */
	bool mute_music, mute_sfx, mute_crowd;
	int up_method;               /* upscale method NAME: upscale.h's BUST_UPSCALE_*, ADAPTIVE (0) until the console says */
	int up_dancers;              /* upscale dancers N: the most ADAPTIVE scales the dancers' textures by (1: not at all) */
	bool up_whole;               /* upscale detail whole: ADAPTIVE draws texel-sized detail unblended */
	int up_text;                 /* upscale text NAME|off: the lettering's method (upscale.h), -1 left as it is */
	bool hide_stage;             /* stage off: the stage's mesh, floor and scripts' drawing left out (the sky stays) */
	bool live;                   /* live: the box opens over the running game (no freeze), drawn over each new picture */
	bool hold;                   /* hold: the round stands as under the pause (its clock, music and dancers), the camera and the
	                              * stage going on, no prompt drawn */
	int speed;                   /* speed: game frames per wall-clock frame (1 the game's own), BUST_SPEED_MAX one a loop */
	/* the targets (NULL: the command answers that it is not available) */
	bust_battle_state *battle;
	bool in_battle;
	int stage_tier;              /* the tier drawn this frame (state) */
	bust_mods *mods;            /* the current save's cheats */
	struct bust_settings *settings;   /* the live settings (system) */
	struct lua_State *lua;
	/* the box */
	bool open;
	u32 serial;   /* counts every change to what the box shows or where (its redraw) */
	u32 moves;    /* those of them that only moved it: its pixels are painted again when serial - moves changes */
	int scroll;   /* the log's rows scrolled back from the newest (the wheel, the bar, Page Up / Page Down) */
	char input[BUST_CONSOLE_LINE];
	int len;
	int cur, sel;   /* the cursor (the character it stands before) and the selection's other end (cur: nothing selected) */
	int in_first;   /* the first character the input field shows (a line longer than the field) */
	char draft[BUST_CONSOLE_LINE];   /* the line as typed when Up left it: what Up and Down search the history by, and Down's last stop */
	char kill[BUST_CONSOLE_LINE];    /* the text last cut by Ctrl-U, Ctrl-K, Ctrl-W, Ctrl-Backspace or Ctrl-Delete (Ctrl-Y's) */
	char clip[BUST_CONSOLE_CLIP];    /* text copied or cut for the system's clipboard; clip_new: the caller has yet to take it */
	bool clip_new;
	bool want_paste;   /* Ctrl-V: the caller types the system's clipboard in (bust_console_type) */
	bool want_close;   /* the title bar's x was clicked: the caller closes the box as the console's key does */
	struct bust_font const *font;   /* the text's font, a fixed-pitch one (NULL, or under 12 pixels: the built-in 5 x 7) */
	f32 density;       /* the space's pixels a point of the display where the box is laid out on the window (0: unknown, or a picture) */
	bool keyboard_below;   /* a touch keyboard takes the space's foot while the box is open: the box is placed in its top 44 % */
	int keep_top;      /* the space's rows from its top the box stays below (the debug touch buttons', drawn there) */
	int box[4];        /* the box on the space it was last laid out on: x, y, w, h */
	int box_for[2], box_px;   /* that space's size and the text's: another one places the box anew */
	int cols, rows;    /* the log's columns and rows in the box, at its last layout */
	int drag, grab[2]; /* BUST_CONSOLE_DRAG_*, and where in the dragged part the button went down */
	bool picked;       /* the log holds a selection: from pick_a to pick_b, a line and a column each */
	int pick_a[2], pick_b[2];
	char log[BUST_CONSOLE_LOG][BUST_CONSOLE_LINE];
	int log_count;
	char history[BUST_CONSOLE_HISTORY][BUST_CONSOLE_LINE];
	int history_count, history_at;
	char history_path[512];   /* where the lines run are kept between runs (bust_console_history_file); empty: not kept */
	/* Tab's completion: the serial its last press left, whether that press found several choices, whether it listed them */
	u32 tab_serial;
	bool tab_ambiguous, tab_listed;
	/* A/B (bust_console_ab): the SYSTEM row last set by `system ROW VALUE` and the value it had before; empty: none yet */
	char ab_row[48], ab_other[96];
} bust_console;

void bust_console_init(bust_console *c);
/* Runs one command line; the answer (lines separated by '\n', no trailing one) goes into out. Returns false for an unknown
 * command or a bad argument. */
bool bust_console_exec(bust_console *c, char const *line, char *out, size_t out_size);
/* A/B, to compare two settings at a touch (`ab`, the debug buttons' A/B): the SYSTEM row last set by `system ROW VALUE` back
 * to the value it had before, the one it leaves kept for the next press, so the presses flip between the two. Before any
 * such change: TEXTURE UPSCALING between OFF and AUTO. The row's new value as `system` writes it goes into out; false when
 * the row refused (locked here). */
bool bust_console_ab(bust_console *c, char *out, size_t out_size);
/* Typed or pasted text into the input line at the cursor, over the selection (UTF-8: only printable ASCII is kept, a tab
 * as a space, up to the first line's end). */
void bust_console_type(bust_console *c, char const *text);
/* An editing key (util/edit_keys.h: a BUST_EDIT_* key or a letter, with BUST_EDIT_CTRL / BUST_EDIT_SHIFT):
 *   Enter                    runs the line, logs it with its answer and keeps it in the history; an empty line runs
 *                            nothing and says once how to get help
 *   Left, Right, Home, End   move the cursor (with Ctrl: by a word; Ctrl-Home / Ctrl-End: the log's oldest / newest row);
 *                            with Shift they select
 *   Backspace, Delete        the character before / at the cursor, or the selection; with Ctrl the word before / after
 *                            (a word: letters, digits and '_'; the symbols and spaces before it go with it)
 *   Up, Down                 the history's lines that begin with what was typed, older / newer; the typed line is kept
 *                            and Down comes back to it
 *   Page Up, Page Down       the log by a page; Tab: bust_console_complete
 *   Ctrl-C, Ctrl-X, Ctrl-V   copy (the log's selection, else the line's, else the whole line), cut the line's selection,
 *                            paste (clip / clip_new, want_paste: the caller holds the system's clipboard)
 *   Ctrl-U, Ctrl-K, Ctrl-W   cut the whole line, the line from the cursor, the word before it; Ctrl-Y puts the last cut
 *                            back at the cursor
 *   Ctrl-A, Ctrl-E           the line's start and end; Ctrl-L empties the log */
void bust_console_edit(bust_console *c, int key);
/* The mouse over the box laid out on a w x h space, (x, y) there: whether the left button went down, is down or went up
 * since the last call, and the wheel's notches (positive: back through the log). The title bar drags the box and its x
 * asks to close it (want_close), the corner grip sizes it, the scroll bar's thumb drags and its track pages, a drag
 * over the log selects its text, a click or a drag on the input line places the cursor or selects. True while the mouse
 * is the console's (over the box, or a drag begun on it): the click is not the game's. */
bool bust_console_mouse(bust_console *c, int w, int h, int x, int y, bool pressed, bool held, bool released, int wheel);
/* The mod at `path` (a directory or a .zip, unpacked under the state directory) checked, a line a finding to say; false
 * when it is not a mod. */
bool bust_console_mod_check(char const *path, void (*say)(void *user, int level, char const *line), void *user, int *errors);
/* A line of the engine's log (bust_log_at) into the box's log. */
void bust_console_log(bust_console *c, char const *line);
/* Tab: the word before the cursor completed as far as its choices agree (the commands, their arguments, `system`'s rows
 * and values, `cheat`'s names); a second Tab with nothing more to complete lists the choices in the log, in order (the
 * numbers by value, then the words by their letters). */
void bust_console_complete(bust_console *c);
/* The history kept between runs, as a shell's: `path` read now (a line a command, the newest last), and every line run
 * appended to it (the file cut back to BUST_CONSOLE_HISTORY lines when it is read). NULL: not kept. */
void bust_console_history_file(bust_console *c, char const *path);
/* A line from the control socket: run as a typed one and logged with its answer, the line marked "net>". */
void bust_console_remote(bust_console *c, char const *line, char *out, size_t out_size);
/* The log scrolled back by `rows` (negative: forward), within what it holds past the box's rows. */
void bust_console_scroll(bust_console *c, int rows);

/* The box on a w x h space (the window's pixels on the renderer's screen layer, else the picture's), placed there the
 * first time (62 % of the width or 90 columns, 60 % of the height, across the middle near the top) and kept inside it:
 * the box, and inside it from its own corner the text's size and cell, the title bar's height and the close button's
 * left edge, the log's pane with its text's first cell, columns and rows, the scroll bar and its thumb, the input field
 * with its text's left edge, the corner grip's side; the log's rows in all and the first one shown. `unit` is the
 * text's size / 8: the edge's width and the measure of the margins. */
typedef struct {
	int x, y, w, h;
	int text_px, unit, cw, ch, pad, title_h, close_x;
	int pane_x, pane_y, pane_w, pane_h, log_x, log_y, cols, rows;
	int bar_x, bar_w, thumb_y, thumb_h;
	int in_x, in_y, in_w, in_h, in_text_x, in_cols;
	int grip, total, top;
} bust_console_geom;
bust_console_geom bust_console_layout(bust_console *c, int w, int h);
/* Draws the box over px (w x h, 0x00RRGGBB), opaque: the CPU's own drawing, so it is the same under either renderer
 * (the caller presents the pixels). */
void bust_console_compose(bust_console *c, u32 *px, int w, int h);
/* The box on the renderer's screen layer (gfx.h bust_gfx_screen_begin: the window's own w x h pixels, over the presented
 * picture): the same pixels bust_console_compose draws, held as textures made again only when what the box shows
 * changes. False without the screen layer (the software renderer: compose over the read picture). */
struct bust_renderer;
bool bust_console_draw(bust_console *c, struct bust_renderer *r, int w, int h);
/* The closed box holds nothing: its painted pixels, its textures on `r` (NULL: none there) and its glyphs are freed. */
void bust_console_release(struct bust_renderer *r);

#endif
