/* frontend.h — the front end's screens as pure logic: the title, the main
 * menu and the character select.
 *
 * Reconstructed from .claude/docs/mechanics/FrontEnd.md (the mode graph and the rules
 * each screen applies). Nothing here draws or reads a device: `bust_fe_tick`
 * takes the buttons pressed this tick and returns what the screen asks for,
 * so the rules are testable and the drawing (app/frontend_draw.c) is separate.
 */
#ifndef BUST_GAME_FRONTEND_H
#define BUST_GAME_FRONTEND_H

#include "../script/layout.h"
#include "menu_intro.h"
#include "records.h"
#include "region.h"
#include "repeat.h"
#include "roster.h"
#include "sel_slide.h"
#include "select_intro.h"
#include "vs_intro.h"

typedef enum {
	BUST_FE_TITLE = 0,    /* modes 5/6 */
	BUST_FE_MENU,         /* modes 9/10 */
	BUST_FE_SELECT,       /* modes 11/12 (the 1P select; `kind` says what it is for) */
	BUST_FE_VERSUS        /* modes 15/16 (the two-player select) */
} bust_fe_screen;

/* The main menu's items, in the original's order (the overlay's dispatch
 * table: 11 {SELECT, kind 1}, 15 {SELECT2P, kind 2}, 11 {kind 3}, 19, 11 {kind 4}); also the index of a row's original label
 * art (app/frontend_draw.c). */
typedef enum {
	BUST_FE_ITEM_LADDER = 0,
	BUST_FE_ITEM_VERSUS,
	BUST_FE_ITEM_PRACTICE,
	BUST_FE_ITEM_OPTION,
	BUST_FE_ITEM_DANCE_VIEW
} bust_fe_item;

/* The `scene_kind` the menu hands the select (0x800615b8). */
typedef enum {
	BUST_KIND_LADDER = 1,
	BUST_KIND_VERSUS = 2,
	BUST_KIND_PRACTICE = 3,
	BUST_KIND_DANCE_VIEW = 4
} bust_scene_kind;

/* What a menu row does (.claude/docs/engine/MENUS.md "The list component"). The screens play the original's leave first; a list opens in place. */
typedef enum {
	BUST_FE_ACT_NONE = 0,
	BUST_FE_ACT_LADDER,       /* the 1P select, kind 1 */
	BUST_FE_ACT_VERSUS,       /* the two-player select */
	BUST_FE_ACT_PRACTICE,     /* the 1P select, kind 3 */
	BUST_FE_ACT_DANCE_VIEW,   /* the 1P select, kind 4 */
	BUST_FE_ACT_MENU,         /* another list (the row's target), in place */
	BUST_FE_ACT_BACK,         /* the parent list, in place */
	BUST_FE_ACT_SOUND,        /* the original option screen's SOUND page */
	BUST_FE_ACT_GAME,         /* its GAME page */
	BUST_FE_ACT_SAVES,        /* the save slots */
	BUST_FE_ACT_PC_SETTINGS,  /* the PC settings */
	BUST_FE_ACT_SCRIPT,       /* a Lua callback (the row's script reference); it answers with another action */
	BUST_FE_ACT_PAGE,         /* a page of settings (the row's target: menus/<page>.lua, app/option_page.h) */
	BUST_FE_ACT_CONTROLS,     /* the key and pad bindings (the PC settings screen's CONTROLS page) */
	BUST_FE_ACT_MANUAL,       /* the in-game manual (app/manual_screen.h) */
	BUST_FE_ACT_NETWORK       /* netplay's NETWORK screen (app/netplay.h) */
} bust_fe_action;

enum {
	BUST_FE_LABEL_MAX = 28,
	BUST_FE_NAME_MAX = 24,
};

/* One row of a menu list: its label (the original's art, or text in the menus' font), what it does, whether it is offered. */
typedef struct {
	u8 action;                 /* BUST_FE_ACT_* */
	s8 art;                    /* BUST_FE_ITEM_* for the original's label art, -1 for the text label */
	bool enabled;              /* drawn dimmed and skipped by the cursor when false */
	char label[BUST_FE_LABEL_MAX];
	char target[BUST_FE_NAME_MAX];   /* ACT_MENU: the list's name; ACT_PAGE: the page's */
	int script;                /* ACT_SCRIPT: the script's reference */
} bust_fe_row;

typedef enum {
	BUST_FE_NONE = 0,
	BUST_FE_START_LADDER,      /* the select confirmed, kind 1: dancer() and costume_b() are set */
	BUST_FE_START_PRACTICE,    /* kind 3 */
	BUST_FE_START_FREE_PLAY,   /* kind 1 in Free Play (the port's): dancer() against fp_opponent */
	BUST_FE_START_TUTORIAL,    /* kind 3 in Tutorial (the port's): dancer() with fp_opponent, the roulette's */
	BUST_FE_START_DANCE_VIEW,  /* kind 4 */
	BUST_FE_OPEN_SAVES,        /* the save slots */
	BUST_FE_OPEN_NETWORK,      /* netplay: two devices (app/netplay.h) */
	BUST_FE_OPEN_PC_SETTINGS,  /* the PC settings */
	BUST_FE_OPEN_CONTROLS,     /* the key and pad bindings */
	BUST_FE_RUN_SCRIPT,        /* a row's Lua action: bust_fe_script_row() names it; answer with bust_fe_perform() */
	BUST_FE_OPEN_VERSUS,       /* the menu's versus item (kept for callers: the select opens itself) */
	BUST_FE_START_VERSUS,      /* the two-player select finished: versus_dancer(), versus_stage() */
	BUST_FE_OPEN_PAGE,         /* a page of settings: bust_frontend.page names it */
	BUST_FE_OPEN_MANUAL        /* the in-game manual */
} bust_fe_event;

/* The cues the screens play (the announcer bank, JOCYUS_E: Cues.md). */
enum {
	BUST_FE_BANK_MENU = 0,
	BUST_FE_BANK_SELECT = 1,
};
/* The 1P select's own sounds (SELECT.DBI `sfx_play`, its bank `SELECT_E.BPE` entry 0): the cursor, the confirm, the curtain's slam. */
enum {
	BUST_FE_SEL_CUE_MOVE = 0x101,
	BUST_FE_SEL_CUE_CONFIRM = 0x100,
	BUST_FE_SEL_CUE_SLAM = 0x102,
	BUST_FE_CUE_MOVE = 0x1f,
	BUST_FE_CUE_CONFIRM = 0x24,
};
/* The port's back sounds: every BACK that goes back plays VAG 24 (`000_s00_v24`, cue 0x1f, the menu
 * tick), on every screen; leaving a dancer select (1P, versus, practice, the Dance View's) plays VAG 28 (`000_s00_v28`,
 * cue 0x24, the confirm). */
enum {
	BUST_FE_CUE_BACK = 0x1f,
	BUST_FE_CUE_SELECT_EXIT = 0x24,
};
/* The PC settings' answer to CONFIRM SETTINGS?: the level-up cue, JOCYUS_E VAG 25. A value row's
 * toggle by the confirm button plays BUST_FE_CUE_CONFIRM (VAG 28). */
enum { BUST_FE_CUE_SETTINGS_KEPT = 0x20 };
/* Leaving an OPTIONS page (SOUND, GAME, SAVES, CONTROLS, SYSTEM): the original's SOUND / GAME play nothing
 * (ADVER's page leave). Every page takes its leave cue from here; BUST_FE_LEAVE_CUE_ON 1 plays the enter cue
 * (BUST_FE_SEL_CUE_CONFIRM) on leaving instead. */
enum { BUST_FE_LEAVE_CUE_ON = 0 };
/* Every page's BACK plays the back sound (BUST_FE_CUE_BACK). */
static inline int bust_fe_leave_cue(void) { return BUST_FE_CUE_BACK; }

enum {
	BUST_FE_MENU_MAX = 16,
	BUST_FE_MENU_DEPTH = 6,
};

/* Title timing: the fade-in runs to 0x400 in steps of 0x20 per tick, PUSH
 * START blinks every 0x1a ticks, and 0x5db ticks without a Start start the
 * demo (0x800ad038; FrontEnd.md). */
enum {
	BUST_FE_FADE_FULL = 0x400,
	BUST_FE_FADE_STEP = 0x20,
};
#define BUST_FE_BLINK_TICKS BUST_BY_REGION(0x1a, 0x20)   /* NTSC-U 0x20 (adver_mode6_title) */
enum { BUST_FE_FADE_OUT_STEP = 0x40 };   /* the port's fade-out: 16 ticks */
#define BUST_FE_IDLE_TICKS BUST_BY_REGION(0x5db, 0x707)   /* 30 s: NTSC-U 0x707 */

typedef struct {
	bust_fe_screen screen;
	u32 ticks;               /* ticks on this screen */
	int fade;                /* the title's fade, 0..BUST_FE_FADE_FULL */
	bool blink_on;           /* 0x801a45a2: PUSH START is drawn */
	int blink_t;             /* 0x801a45a0: ticks since the last flip (runs once the fade is done) */
	bool title_leaving;      /* the port's fade-out after Start (bust_fe_set_title_fade_out): fade runs down to 0, then the menu */
	bool title_confirm_now;  /* the fade-out began this tick: the confirm sounds at the press (0x800ad0f0's sfx 0x24) */
	/* The menu: the list shown (its rows from the menu script) and the lists it was opened from. */
	char menu_name[BUST_FE_NAME_MAX];
	char menu_title[BUST_FE_LABEL_MAX];
	int menu_count;
	bust_fe_row menu_row[BUST_FE_MENU_MAX];
	int menu_cursor;
	int menu_depth;
	struct { char name[BUST_FE_NAME_MAX]; int cursor; } menu_stack[BUST_FE_MENU_DEPTH];
	int script_row;          /* the row whose Lua action BUST_FE_RUN_SCRIPT asks for */
	char page[BUST_FE_NAME_MAX];   /* the page BUST_FE_OPEN_PAGE asks for */
	u8 menu_pending;         /* the screen (BUST_FE_ACT_*) the menu's leave goes to */
	bool menu_switched;      /* a list opened or closed this tick (its cue) */
	bust_menu_intro menu_intro;  /* the menu's intro (noise, header, rows, shake) and leave; the cursor waits for it */
	bool menu_timed_out;     /* the menu's song ended: its leave goes to the title */
	bool left_to_title;      /* a select left with no choice goes to the title (its song ended: next mode 5), else to the menu
	                          * (Start with Select: next mode 9; the port's Triangle); SELECT 0x8009ffa8, SELECT2P 0x8009f7c4 */
	/* The select. */
	bust_scene_kind kind;
	int slot;                /* the cursor, 0..13 */
	bool costume_b;
	int chosen;              /* the dancer id on confirm */
	/* The port's Free Play (kind 1 only; L1 / R1 switch it while the own dancer is picked): the first confirm keeps the
	 * dancer and opens the opponent's pick (fp_phase 1, its own cursor fp_slot); the second runs the select's confirm. */
	bool free_play;
	int fp_phase;
	int fp_slot;
	int fp_opponent;
	/* The port's Tutorial (kind 3 only; L1 / R1 switch it while the own dancer is picked): the confirm draws the opponent
	 * at once (fp_opponent) and starts the roulette on the second side (fp_phase 2, no input but the confirm that stops
	 * it): fp_slot steps through the main dancers, slower each step, and ends on the opponent's; then the select's confirm. */
	bool tutorial;
	int tut_steps;           /* the roulette's steps left */
	int tut_total;           /* its steps in all */
	int tut_wait;            /* ticks to its next step */
	int point;               /* the port's mouse: a row / slot / cell to put the cursor on at the next tick (-1 none) */
	bool point_moved;        /* the pointer moved the select's cursor this tick (its move sound: cue_hover) */
	bool cue_hover;          /* `cue` is a pointer's move on a select: played on one voice, each cutting the last */
	int sel_scroll;          /* the port's: the name list's scroll in pixels (bust_fe_sel_rows past ten rows) */
	int sel_top;             /* the list's first shown row: moved by the wheel or a drag (sel_wheel), or to keep a moved cursor shown */
	int sel_cursor_row;      /* the cursor's row the last tick: the view follows the cursor only when it moves */
	int sel_shown;           /* the rows the list shows above the touch screen's bottom bar (bust_fe_set_sel_shown); 0 all of them */
	int sel_end_gap;         /* the lines between the list's end and that bar when it is scrolled to its last row (main.c): the scroll stops them short */
	int sel_wheel;           /* the rows the wheel and a drag move the view this tick (main.c), positive: down */
	int sel_swipe[2];        /* a swipe on a side of the select this tick (main.c): 1 to the left, -1 to the right; 0 none */
	bust_sel_intro sel_intro;/* the select's intro (noise, slide, shake); the cursor waits for it */
	/* the portraits' slide on a cursor change (game/sel_slide.h): player 1's, and the port's Free Play opponent's; the last
	 * move's direction of each cursor (1 up, 0 down: 0x801ca862) */
	bust_sel_slide sel_slide[2];
	/* Drawn between ticks: the draw's place past the last tick (0..1; 0 on the ticks and under PS1 (ORIGINAL), set by the
	 * app before drawing) and the select's moving values before the last tick (its curtains, sway and portrait slides),
	 * which the draw blends toward the current ones (bust_fe_drawn_select). */
	f32 draw_sub;
	bool sel_prev_ok;
	s16 sel_prev_curtain[2], sel_prev_sway[3];
	s16 sel_prev_tv_angle[2]; u8 sel_prev_tv_mode[2];   /* the sides' TV switch before this tick */
	bust_sel_intro sel_prev_intro;   /* the whole select before this tick: the columns, the list and the band between ticks */
	bust_sel_slide sel_prev_slide[2];
	bust_menu_intro menu_prev;   /* the main menu's and the versus select's intro states before the last tick */
	bust_vs_intro vs_prev;
	u8 sel_slide_dir[2];
	bool sel_quick;          /* the port's quicker portrait swap (sel_slide.h BUST_SEL_SLIDE_STEP_QUICK): every preset but ORIGINAL (main.c) */
	u32 sel_seed;            /* advanced per select entry: the intro's rand() seed */
	bool sel_confirmed_now;  /* the select's confirm began this tick (its cue) */
	bool sel_left_cue;       /* the port's Triangle began a leave this tick (the menu's cue) */
	bool back_cue;           /* a BACK this tick that goes back (BUST_FE_CUE_BACK) */
	int music_fade_request;  /* > 0: fade the music out over this many ticks (the select's exit, `0x8003cc0c(0x50)`); the caller clears it */
	u32 held;                /* the buttons held now (bust_fe_set_held): the select's cursor repeats from them */
	u32 held2;               /* player 2's (versus: Start with Select on either pad) */
	bust_dir_repeat rep;     /* the hold-repeat (repeat.h; 0x801ca858 / 0x801ca868 are its counter and its fast flag) */
	/* What the screens consult. */
	bust_records const *records;
	bool two_pads;           /* the versus item shows only with two digital pads */
	int cue;                 /* the cue this tick asks for (0x1f move, 0x24 confirm; on the select its own 0x101 / 0x100 / 0x102), or 0 */
	int cue_bank;            /* where `cue` lives: BUST_FE_BANK_MENU (the loaded stage bank) or BUST_FE_BANK_SELECT (SELECT_E.BPE entry 0) */
	int sel_cue;             /* the select's confirm asked for a sound this tick (0x102 when the curtain shuts) */
	/* The versus select (SELECT2P, FrontEnd.md): a 2 x 7 grid, a cursor and a phase per port (0x800a3508: 0 choosing,
	 * 1 locked and picking the stage (the first to lock), 2 ready); both ready start the exit. */
	int v_cursor[2];
	bool versus_locked;      /* the 2 player row was chosen without a second player's input (the app shows a notice and clears it) */
	bool no_dancers;         /* set when a game row was chosen and the content has no dancer (the app shows a notice and clears it) */
	int v_page;              /* the port's: the grid's page of 14 cells shown (a roster past 14 dancers), the last moved cursor's */
	int v_phase[2];
	int v_stage;             /* index into the stage list */
	bust_vs_intro vs_intro;  /* the versus select's intro (noise, header, cells, groups, shake); the cursors wait for it */
	int v_picker;            /* the port picking the stage (0x800a3515 - 1), -1 none */
	/* The port's way out: BACK on a player still choosing a dancer puts up their leave tag
	 * (their highlight hidden, their input BACK only; BACK again takes it down); with both tags up either player's confirm
	 * leaves. v_leave_order[0] is the first tag's port, [1] the second's, -1 none (the order they are drawn in). */
	bool v_leave[2];
	int v_leave_order[2];
	/* a network select (the caller's, each pass): a player's own tag and confirm leave, as the EXIT held by either player
	 * does on their own device: each may leave a session alone, which ends it for both */
	bool v_leave_alone;
	/* The way out held, player 1 being the master: the bar's EXIT under the pointer or player 1's BACK held for
	 * BUST_VS_EXIT_HOLD ticks leaves whatever the players have chosen. v_exit_held is the caller's each pass (the pointer's),
	 * v_exit_hold the ticks so far. */
	bool v_exit_held;
	int v_exit_hold;
	int v_stage_tap;         /* the pointer's: the stage whose name was tapped (an index into the stage list), taken at the next tick while player 1 picks the stage; -1 none */
	int v_pulse_t[2], v_pulse_a[2];   /* the cursor frames' pulse (SELECT2P 0x800a34f4 / 0x800a34e0, 0x800a0674) */
	int v_stage_pulse_t, v_stage_pulse_a;   /* the stage frame's (0x800a34f8 / 0x800a34e4, 0x800a0bd8) */
	int v_dancer[2], v_stage_id;
	int v_costume[2];        /* 0x80068754 per port: B on SELECT at the lock, or the partner's flipped on the same dancer */
	bool demo_due;           /* the title idled out: the original runs a demo battle */
} bust_frontend;

enum {
	BUST_VS_EXIT_HOLD = 100,   /* EXIT held this many ticks (2 s) leaves the versus select */
	BUST_VS_EXIT_TAP = 15      /* held longer than this, its release is no tap */
};

/* The song (XA channel / song index) a screen plays, or -1 for none: the title none; the main menu `0x1e` (+ 2 per
 * language); the 1P and the two-player select `0x1f` (+ 2 per language) for the ladder and versus, `0xc` for practice and
 * the dance view; the option screen `0xc` (ADVER.DBI 0x8009f..., SELECT.DBI 0x8009ced4; .claude/docs/mechanics/FrontEnd.md). */
int bust_fe_song(bust_frontend const *f);
enum { BUST_FE_SONG_OPTION = 0xc };

/* What the menus' rows depend on. */
typedef struct {
	bool two_pads;      /* two pads are connected */
	bool any_cleared;   /* some dancer has finished a run */
} bust_fe_menu_ctx;

/* The source of a menu list's rows (the menu scripts, script/menu.h): fills `rows` for the list `name` in order, its `title`
 * (BUST_FE_LABEL_MAX), and returns their count, -1 when there is no such list. Without a source the menu has no rows. */
typedef int (*bust_fe_menu_source)(void *user, char const *name, bust_fe_menu_ctx const *ctx, bust_fe_row *rows, int max, char *title);
void bust_fe_set_menu_source(bust_fe_menu_source fn, void *user);

/* The row whose Lua action is due (after BUST_FE_RUN_SCRIPT). */
bust_fe_row const *bust_fe_script_row(bust_frontend const *f);
/* Does `action` (with `target` for ACT_MENU) as if a row asked for it: a script's answer. Returns the event it raises. */
bust_fe_event bust_fe_perform(bust_frontend *f, int action, char const *target);
/* Whether the list `name` has rows offered now (the main menu's EXTRA row asks for "extra"). */
bool bust_fe_menu_has_rows(bust_frontend const *f, char const *name);

/* The title's fade-out on Start / Cross before the menu (the port's; the original cuts to
 * mode 9 at once: 0x800ad0f0). Off by default (the tests replay the original); the engine turns it on. */
void bust_fe_set_title_fade_out(bool on);
void bust_fe_init(bust_frontend *f, bust_records const *records, bool two_pads);
/* Whether a second player's input is there (the menus' `two_pads` condition: the VERSUS row): the list shown is refreshed. */
void bust_fe_set_two_pads(bust_frontend *f, bool on);

/* The dancer id of a select slot: the table at 0x800a5628. */
int bust_fe_slot_dancer(int slot);

/* The slots the cursor may rest on: slots 0..9 always, 10..13 by the record
 * (0x3ff | clear_a<<10 | clear_b<<11 | unlock5<<12 | unlock3<<13). In the
 * dance view (kind 4) a slot is open only when its dancer has cleared a run. */
bool bust_fe_slot_open(bust_frontend const *f, int slot);
/* Whether the slot's dancer has cleared a run (the select's star). */
bool bust_fe_slot_cleared(bust_frontend const *f, int slot);
/* The 1P select's name list rows: the ten of the art, then the open unlockable slots (the port's; the original draws ten rows
 * and its cursor reaches the unlocked slots with no row). Fills `rows` with slots, returns the count. */
int bust_fe_sel_rows(bust_frontend const *f, int rows[BUST_ROSTER_MAX]);
/* The 1P select's slots and the versus grid's cells: the roster's dancers in the selects' orders. */
int bust_fe_slot_count(void);
int bust_fe_vs_cell_count(void);
/* The disc art's index for a slot, a cell or a picker stage: the code's place in data/select_order.bdat's list as written
 * (the disc's pictures are in that order), -1 when the list does not name it (no art: its name in text). */
int bust_fe_slot_art(int slot);
int bust_fe_vs_cell_art(int cell);
int bust_fe_vs_stage_art(int index);
/* The row of a slot in that list (-1 when it has none). */
int bust_fe_sel_row_of(bust_frontend const *f, int slot);
#define BUST_FE_SEL_PITCH bust_lay_i("select.row_pitch", 0)   /* the name list's row pitch (scripts/data/layout [select]) */
#define BUST_FE_SEL_SHOWN bust_lay_i("select.rows_shown", 0)
/* The rows the name list shows: BUST_FE_SEL_SHOWN, or the fewer that end above the bottom bar (set each frame by the app; a
 * change brings the cursor's row back into the view). */
int bust_fe_sel_shown(bust_frontend const *f);
void bust_fe_set_sel_shown(bust_frontend *f, int rows);

/* The buttons held now, for the next tick (the select's hold-repeat, `0x800a18e4`). */
/* The select's costume button (a click or a tap: the port's): A / B while the own dancer is being picked. */
void bust_fe_costume_toggle(bust_frontend *f);
static inline void bust_fe_set_held(bust_frontend *f, u32 held) { f->held = held; }
/* The costume the select shows: the costume button's (a click or a tap, app/main.c), the other one while SELECT is held during the own
 * dancer's pick (the original's SELECT held at the confirm, B from the default A) */
static inline bool bust_fe_costume_shown(bust_frontend const *f)
{
	return f->costume_b != (f->fp_phase == 0 && !f->sel_intro.confirm && (f->held & BUST_PAD_SELECT) != 0);
}
static inline void bust_fe_set_held2(bust_frontend *f, u32 held) { f->held2 = held; }

/* The menu's leave: the trace's wait from the music fade's start to the next mode (as the selects'). */
enum { BUST_MENU_LEAVE_TICKS = 82 };

/* The select's (or the main menu's) song has ended with no choice made: the original leaves to the menu (SELECT `0x8009d314` phase 3, SELECT2P
 * `0x8009d298`). */
void bust_fe_select_song_ended(bust_frontend *f);

/* One tick with the buttons that went down on it (BUST_PAD_*). */
/* The select's intro state and portrait slides as drawn: between the last tick's and this tick's at draw_sub (a slide only
 * within one phase), else as they are. */
void bust_fe_drawn_select(bust_frontend const *f, bust_sel_intro *intro, bust_sel_slide slide[2]);
/* The main menu's and the versus select's intro states as drawn: their slides, sway, fades and collapse between the last
 * tick's and this tick's at draw_sub, within one sub-state (a state change is drawn as it is). */
void bust_fe_drawn_menu(bust_frontend const *f, bust_menu_intro *out);
void bust_fe_drawn_vs(bust_frontend const *f, bust_vs_intro *out);
/* Something on the screen moves between the last tick and this one (the draws between ticks have something to show). */
bool bust_fe_moving(bust_frontend const *f);
bust_fe_event bust_fe_tick(bust_frontend *f, u32 pressed);

/* Opens the versus select directly (after a versus battle the original returns to it, mode 15). */
void bust_fe_open_versus(bust_frontend *f);
/* The versus select's pointer for one port (netplay's lockstep: either device's taps, applied before the tick on both): a
 * tapped cell takes the port's cursor while it chooses, a tapped stage the picker's while it picks the stage. */
void bust_fe_vs_point(bust_frontend *f, int port, int cell);
void bust_fe_vs_stage_point(bust_frontend *f, int port, int stage);
/* Opens the main menu (its intro), as from the title: where a battle's QUIT goes (the port's; the original's goes to the title). */
void bust_fe_open_menu(bust_frontend *f);
/* The single player select after a Free Play round (the port's EXIT STAGE), in Story Mode as every way back in. */
void bust_fe_open_free_play(bust_frontend *f);
/* The Dance View's select (the port's: its dialog's QUIT; the original leaves to the title, mode 31 {5}). */
void bust_fe_open_dance_view(bust_frontend *f);
/* The second side shows a dancer of its own: Free Play's opponent pick, the Tutorial's roulette. */
static inline bool bust_fe_second_pick(bust_frontend const *f) { return (f->free_play || f->tutorial) && f->fp_phase >= 1; }
/* The Tutorial's roulette runs (the second side's dancer is drawn dimmed, as one not open). */
static inline bool bust_fe_roulette(bust_frontend const *f) { return f->tutorial && f->fp_phase == 2 && f->tut_steps > 0; }
/* The roulette's dancers: the slots of the dancers with a stage of their own, in the select's order. Returns the count. */
int bust_fe_tutorial_slots(int slots[BUST_ROSTER_MAX]);
/* The roulette's length in ticks for `steps` steps (its steps slow down: 2 ticks at first, 10 at the end). */
int bust_fe_roulette_ticks(int steps);

/* The same with player 2's buttons, which only the versus select reads. */
bust_fe_event bust_fe_tick2(bust_frontend *f, u32 pressed, u32 pressed2);

/* The versus select's grid cell -> dancer id (SELECT2P@0x800a3304) and the stage list. */
int bust_fe_vs_cell_dancer(int cell);
int bust_fe_vs_stage_id(int index);
/* The picker's stages: the disc's twelve, then the custom slots (script/custom_stage.h). */
int bust_fe_vs_stage_count(void);
bool bust_fe_vs_cell_open(bust_frontend const *f, int cell);
bool bust_fe_vs_stage_open(bust_frontend const *f, int index);
/* The brightness of port `port`'s cursor frame (SELECT2P `0x800a0674`): 255, dipping to 128 and back over 32 ticks after
 * 8 ticks held; steady 255 once the port has locked its dancer (0x800a351e). */
int bust_fe_vs_cursor_shade(bust_frontend const *f, int port);
/* The stage picture's frame (0x800a0bd8): blue with no picker; while a port picks, its colour (yellow for player 1, red
 * for player 2) pulsing as the cursors' (0xff - sin * 0x7f), steady once the stage is picked. */
u32 bust_fe_vs_stage_frame_rgb(bust_frontend const *f);

/* The dancer chosen (BUST_FE_START_*), and whether costume B was asked for. */
int bust_fe_dancer(bust_frontend const *f);

#endif
