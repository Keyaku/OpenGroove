/* option_page.h — a page of settings from the menu files (script/page.h), opened by a list's row: SYSTEM, CONTROLS, SOUND,
 * GAME, CHEATS, DEBUG, SHADERS or a mod's own. The rows, their widgets and their look are the file's; the values are
 * app/page_values.h's and app/options.h's.
 *
 * Up / down walk the rows (headings are skipped, and rows that are not available; a locked setting takes the cursor, so the
 * help can say why), left / right step a setting's value round its choices (Cross steps it forward; with a plate a choice,
 * left and right stop at the last), Cross on an action or a pick runs it (asking NO / YES first when it has a question),
 * Circle or Triangle closes.
 *
 * A page's tabs are switched with L1 / R1, or a click or a tap on a name; a change not applied waits whichever tab is open.
 *
 * A setting that stages (options.h bust_option_stages) waits for APPLY (Start, or the title band's button) in a copy
 * (staging.h); any other is in force as it changes. Leaving with changes asks APPLY CHANGES?; a change that can lose the
 * picture asks KEEP THESE SETTINGS? with a countdown, whose end puts the old ones back.
 *
 * A sound test plays by PLAY alone (Cross, or the legend's PLAY), never by a click or a tap on its row; STOP (Triangle, or the
 * legend's STOP) never leaves the page, and BACK does nothing for BUST_PAGE_GUARD_MS after it. The bar keeps CONFIRM and BACK:
 * on a test its CONFIRM, a click or a tap on the selected test row and a sideways drag on its name step the list. */
#ifndef BUST_APP_OPTION_PAGE_H
#define BUST_APP_OPTION_PAGE_H

#include "../game/mods.h"
#include "../game/records.h"
#include "../gfx/gfx.h"
#include "../script/page.h"
#include "frontend_draw.h"
#include "options.h"
#include "settings.h"
#include "staging.h"

/* What the caller does for the page. */
enum {
	BUST_PAGE_EV_NONE, BUST_PAGE_EV_CALIBRATE,
	BUST_PAGE_EV_PLAY_SONG, BUST_PAGE_EV_STOP_SONG, BUST_PAGE_EV_PLAY_SFX, BUST_PAGE_EV_STOP_SFX,   /* the sound tests (app/page_values.h test_song, test_sfx) */
	BUST_PAGE_EV_TOUCH_LAYOUT, BUST_PAGE_EV_IMPORT, BUST_PAGE_EV_DISC,
	BUST_PAGE_EV_BENCHMARK   /* the SHADERS page's BENCHMARK answered YES: main.c opens the test (app/shader_test.h) */
};

/* The question up: a row's own (NO, YES), KEEP THESE SETTINGS? (REVERT, KEEP), APPLY CHANGES? (APPLY, DISCARD, CANCEL), a
 * captured key another action of its section has (NO, YES: it moves). */
typedef enum { BUST_PAGE_ASK_ROW, BUST_PAGE_ASK_KEEP, BUST_PAGE_ASK_LEAVE, BUST_PAGE_ASK_KEY, BUST_PAGE_ASK_BENCHMARK } bust_page_ask;
enum { BUST_PAGE_LEAVE_APPLY, BUST_PAGE_LEAVE_DISCARD, BUST_PAGE_LEAVE_CANCEL };
enum { BUST_PAGE_KEEP_MS = 10000, BUST_PAGE_GUARD_MS = 500 };

typedef struct {
	bool open;
	char name[24];
	char title[BUST_PAGE_TEXT];
	bust_page_row rows[BUST_PAGE_ROWS];
	int count;
	int cursor;
	char tabs[BUST_PAGE_TABS][BUST_PAGE_TEXT];   /* the tabs with rows to show; `rows` are the open one's */
	int tab_count, tab;
	int scroll;           /* the plain drawing's first row */
	bool asking;
	int ask_kind;         /* a bust_page_ask */
	int sub;              /* the answer the cursor is on */
	int ask_ms;           /* KEEP's countdown, running (`counting`) once the renderer asked for is the one in use */
	bool counting, leave_after;
	bust_staging staging;
	bust_rebind rebind;   /* the slot's face buttons, given back when the page closes */
	bust_input_map keys, keys_opened;   /* the KEYBOARD rows edit `keys`; APPLY puts them in force (the slot's, else the
	                                     * settings': page_values.h), DISCARD goes back to `keys_opened` */
	int key_capture;      /* the action whose next key is awaited (bust_action), -1 none */
	int key_place;        /* a key row's place in focus (0 or 1; -1 none, the mouse on the row off both): Left / Right move it, a
	                       * capture fills it, Delete empties it */
	bool key_fresh;       /* the capture began on a pointer this frame: its own click is no key */
	bool pointer_shut;    /* a capture ended: the pointer acts on nothing until every mouse button is up */
	int ask_key[3];       /* BUST_PAGE_ASK_KEY's: the action, its place, the key */
	bool lists;           /* the page shows [rows]: the settings pages' sounds, Square confirms, Start is APPLY's */
	bust_mods *mods;      /* the slot's */
	bust_records *records;
	bool changed;         /* a setting or the record changed since the last look (the caller saves and hands the mods on) */
	int event;            /* BUST_PAGE_EV_*: of the last input, cleared by the caller */
	bool testing;         /* a test track plays: Triangle or leaving the page stops it */
	int sfx_ms;           /* a test effect plays for as long yet (the caller gives its length) */
	int guard_ms;
	bust_look look;       /* the page's own (app/look.h) */
	int label_w[2], value_w[2], slide_w[2];   /* the widest name, choice and slider value of every tab's rows, fonts 2 and 1 */
	u64 slide_sound_us;   /* when a slider's sound last played (bust_option_page_slide_sound) */
	int cue;              /* the last input's menu cue (BUST_FE_SEL_CUE_*, BUST_FE_CUE_*), 0 none */
	bool drawn_art;
	bool covered;         /* the calibration is over the page: no help for its rows */
	u32 key;              /* what the rows were last read from (bust_option_page_follow) */
	u32 rows_sum;         /* the rows that read gave */
	int reads;            /* the times the rows were read */
} bust_option_page;

/* Opens the page `name` over the slot's settings and record; false (closed) when the page cannot be read. */
bool bust_option_page_open(bust_option_page *pg, char const *name, bust_mods *mods, bust_records *records);
/* Closes it, what was not applied put back (the game quits, or the menus are left at once). */
void bust_option_page_abandon(bust_option_page *pg);

/* The rows `name` shows for the settings `c->s`, every tab's, each tab's after its BUST_PAGE_TAB row (a [rows] page's hidden ones left out, its locked ones not enabled). */
int bust_option_page_rows(char const *name, bust_option_ctx const *c, bust_page_ctx const *ctx, bust_page_row *rows, char *title, int title_size);

/* Opens tab `tab`, the cursor on its first row; false when it is the open one or there is none. */
bool bust_option_page_tab(bust_option_page *pg, int tab);

/* The open page's rows read again: a condition they follow changed. */
void bust_option_page_refresh(bust_option_page *pg);
/* Each draw: the rows read again only when what they are read from changed (the settings, staged, live and opened, with the
 * platform's facts in them: displays, outputs; the rebinds and keys, the mods, the mods' settings, the shaders, the record,
 * the language, the Bluetooth output, the disc's options). Under BUST_STRICT_DATA (or bust_option_page_set_check) a kept page
 * is read anyway and a difference reported: something the rows follow is missing from the key. */
void bust_option_page_follow(bust_option_page *pg);
void bust_option_page_set_check(bool on);
/* `ms` of real time passed: KEEP's countdown (at most 100 a call: a stalled frame does not eat it), the test effect, the guard. */
void bust_option_page_tick(bust_option_page *pg, int ms);

/* Feeds a button press and the keys pressed (a key row awaiting one takes it); true when it was used. */
bool bust_option_page_input(bust_option_page *pg, u32 buttons, u8 const *keys, int key_count);

/* Whether the staged rows differ from what the page opened with (APPLY is offered). */
bool bust_option_page_pending(bust_option_page const *pg);
/* The row `i` can take the cursor. */
bool bust_option_page_selectable(bust_option_page const *pg, int i);
/* A sound test plays: the bar's right button is STOP on a test row. */
bool bust_option_page_playing(bust_option_page const *pg);

/* The mouse (the port's): the cursor on shown row `row`. */
bool bust_option_page_point(bust_option_page *pg, int row);
/* Row `row`'s value as the page reads it (its setting's, or the page value's; -1 none): what a choice sets it to. */
int bust_option_page_value(bust_option_page const *pg, int row);
/* Ends a key's capture with no key (as Esc does), the pointer shut until its buttons are up. */
void bust_option_page_cancel_capture(bust_option_page *pg);
/* Shown row `row` binds an action's keys (a KEYBOARD row). */
bool bust_option_page_key_row(bust_option_page const *pg, int row);
/* The mouse on row `row`'s value `place`: on a key row the place in focus (-1: on the row, off both places: none, and a click
 * there does nothing); on another row as bust_option_page_point. */
bool bust_option_page_point_place(bust_option_page *pg, int row, int place);
/* Whether the pointer is shut out: while a capture waits (the mouse's buttons are keys then), and after it until no mouse
 * button (`buttons`: one held, pressed or released this pass) is down. */
bool bust_option_page_pointer_shut(bust_option_page *pg, bool buttons);
/* A click or a tap (`touch`) on shown row `row`: true when it is to act as Confirm does. A finger's first tap selects the
 * row; on the selected one it steps a setting's choices. Actions are a click's, or the bar's button's; on a sound test a
 * click or a tap on the selected row steps its list (the cue in `cue`), and only PLAY plays. */
bool bust_option_page_tap(bust_option_page *pg, int row, bool touch);

/* Whether everything is open in the record: the four unlock flags and every dancer's cleared run (the Dance View). */
bool bust_option_page_all_unlocked(bust_records const *r);

/* The pointer on row `row`'s slider (bust_fe_list_slider_at): the row's value set there. */
void bust_option_page_slide(bust_option_page *pg, int row, int permille);
/* The step's sound for a slider pressed or let go (now_us: bust_platform_ticks_us), not again within the hold-repeat's step
 * (game/repeat.h BUST_REPEAT_NEXT ticks of 20 ms): a tap is one sound. Sliding between them is silent. */
void bust_option_page_slide_sound(bust_option_page *pg, u64 now_us);
/* A click on value `choice`'s own plate of row `row` (hit.h BUST_HIT_OPTION). */
void bust_option_page_choose(bust_option_page *pg, int row, int choice);

void bust_option_page_draw_art(bust_option_page *pg, bust_renderer *r, bust_fe_art const *art, u32 ticks);
void bust_option_page_draw(bust_option_page *pg, bust_renderer *r);

/* The plain drawing's layout for a drawing space of w x h (the HUD's 6-pixel font): the text column, the value column
 * (stacked under the label when too narrow), how many characters a value keeps, the rows that fit between the title and the
 * footer. */
typedef struct {
	int line, margin, x, value_x, value_chars, title_y, rows_y, footer_y, fit, row_pitch;
	bool stacked;
} bust_option_page_layout_t;
void bust_option_page_layout(int w, int h, bust_option_page_layout_t *l);

#endif
