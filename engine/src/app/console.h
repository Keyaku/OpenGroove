/* console.h — the debug console: one command a line, from its drop-down (the key under Esc opens it anywhere; with `live` (the default when someone plays) over the running game, else it freezes
 * the game as the debug freeze does) or the control socket (platform/debugd.h, tools/dev/bustctl.py); both run the same
 * commands and the socket's lines show in the drop-down's log. Not in the original.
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
 *   live [on|off]              the drop-down opens over the running game instead of freezing it, drawn over each new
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
#include "battle.h"

struct lua_State;

enum {
	BUST_CONSOLE_LINE = 120,
	BUST_CONSOLE_LOG = 64,
	BUST_CONSOLE_HISTORY = 64,
	BUST_SPEED_MAX = 0,   /* speed max: one game frame a loop */
	BUST_SPEED_TOP = 16,
};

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
	bool hide_stage;             /* stage off: the stage's mesh, floor and scripts' drawing left out (the sky stays) */
	bool live;                   /* live: the drop-down opens over the running game (no freeze), drawn over each new picture */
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
	/* the drop-down */
	bool open;
	u32 serial;   /* counts every change to what the drop-down shows (its redraw) */
	int scroll;   /* log rows scrolled back from the newest (Page Up / Page Down) */
	char input[BUST_CONSOLE_LINE];
	int len;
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
 * to the value it had before, the one it leaves kept for the next press, so the presses flip between the two. The row's new
 * value as `system` writes it goes into out; false before any such change, or when the row refused (locked here). */
bool bust_console_ab(bust_console *c, char *out, size_t out_size);
/* The input line's keys: typed text (UTF-8, only printable ASCII is kept), and the editing keys. Enter runs the line and
 * logs it with its answer. */
void bust_console_type(bust_console *c, char const *text);
/* The mod at `path` (a directory or a .zip, unpacked under the state directory) checked, a line a finding to say; false
 * when it is not a mod. */
bool bust_console_mod_check(char const *path, void (*say)(void *user, int level, char const *line), void *user, int *errors);
/* A line of the engine's log (bust_log_at) into the drop-down's log. */
void bust_console_log(bust_console *c, char const *line);
void bust_console_key(bust_console *c, bool enter, bool backspace, bool up, bool down);
/* Tab: the word being typed completed as far as its choices agree (the commands, their arguments, `system`'s rows and
 * values, `cheat`'s names); a second Tab with nothing more to complete lists the choices in the log. */
void bust_console_complete(bust_console *c);
/* The history kept between runs, as a shell's: `path` read now (a line a command, the newest last), and every line run
 * appended to it (the file cut back to BUST_CONSOLE_HISTORY lines when it is read). NULL: not kept. */
void bust_console_history_file(bust_console *c, char const *path);
/* A line from the control socket: run as a typed one and logged with its answer, the line marked "net>". */
void bust_console_remote(bust_console *c, char const *line, char *out, size_t out_size);
/* Page Up / Page Down: the log scrolled back by `rows` (negative: forward), within what it holds. */
void bust_console_scroll(bust_console *c, int rows);

/* The drop-down's place on a w x h picture: its band from the top (h / 2), the text scale (the shorter side / 256 rounded
 * down, at least 1: the 5x7 font in the 256-line frame's pixels; an upright screen's text as large as held across), the
 * margin, the row height and the columns a row holds. */
typedef struct { int band_h, scale, margin, row_h, cols, rows; } bust_console_geom;
bust_console_geom bust_console_geometry(int w, int h);
/* Draws the drop-down over px (w x h, 0x00RRGGBB): the band darkened over the picture, the log wrapped at the columns
 * (newest at the bottom), the input line and the band's edge. The CPU's own drawing, so it is the same under either
 * renderer (the caller presents the pixels). */
void bust_console_compose(bust_console const *c, u32 *px, int w, int h);
/* The drop-down as the renderer's polygons, on its screen layer (gfx.h bust_gfx_screen_begin: the window's own w x h
 * pixels, over the presented picture): the band dimmed by blending (two halvings with black and the blue cast added, as
 * bust_console_compose's quarter), its text one texture made again only when what the drop-down shows changes. False
 * without the screen layer (the software renderer: compose over the read picture). */
struct bust_renderer;
bool bust_console_draw(bust_console const *c, struct bust_renderer *r, int w, int h);

#endif
