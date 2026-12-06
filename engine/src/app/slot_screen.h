/* slot_screen.h — the SAVES screen, the options list's SAVES row (.claude/docs/engine/MENUS.md "The list component").
 *
 * The original saved to a Memory Card from its option screen; the port has save slots instead, so this is the port's own
 * screen: the six slots of the content played (script/play_key.h), each its name and its completion (app/completion.h) on the
 * right. An empty slot offers NEW GAME and COPY CURRENT HERE; a used one LOAD, COPY CURRENT HERE, RENAME and ERASE (those
 * that apply), and the destructive ones ask NO / YES first. Cross or Start chooses,
 * Circle or Triangle goes back a level (and closes the screen from the slot list).
 *
 * RENAME shows the name as BUST_SLOT_NAME_MAX letter places, each underlined, the place being
 * written blinking, and below it a grid of the characters a name holds with SPACE, EXIT and FINISH. The arrows move in the
 * grid, L1 / R1 move the place in the name; Cross writes the grid's character at the place and moves on (an error sound past
 * the last place), Square deletes the character before the place; BACK goes to EXIT, Start to FINISH (a second Start, or
 * Cross on them, asks NO / YES before leaving without the name or keeping it); Triangle offers a random dancer's name (the
 * content's names, read from the disc). The keyboard types at the place, Backspace deletes, Enter keeps, Esc leaves.
 * An empty name is the default.
 */
#ifndef BUST_APP_SLOT_SCREEN_H
#define BUST_APP_SLOT_SCREEN_H

#include "../game/scoring.h"
#include "../gfx/gfx.h"
#include "frontend_draw.h"
#include "slots.h"

/* What the screen is doing. */
typedef enum {
	BUST_SLOT_PICK = 0,   /* choosing a slot */
	BUST_SLOT_ERASE,      /* confirming an erase */
	BUST_SLOT_ACTION,     /* choosing what to do with the slot */
	BUST_SLOT_COPY,       /* confirming the copy over a used slot */
	BUST_SLOT_RENAME,     /* editing the slot's name */
	BUST_SLOT_RESTORE     /* a slot and its autosave copy each hold progress the other lacks: the copy over it, or not */
} bust_slot_screen_mode;

typedef struct {
	bust_slots *slots;
	int cursor;              /* the slot under the cursor */
	bust_slot_screen_mode mode;
	bool open;
	/* The slot chosen (its actions and their confirmations). */
	int erase_slot;
	int sub;                 /* the cursor in the actions or the NO / YES */
	bool left;               /* the last input left the screen by BACK (bust_fe_leave_cue) */
	int cue;                 /* the last input's menu cue (BUST_FE_SEL_CUE_MOVE / _CONFIRM, the select bank), 0 for none */
	bool drawn_art;          /* this frame's list was drawn in the menus' look (bust_slot_screen_draw then skips) */
	bool renamed;            /* the last input changed a name (the caller saves) */
	bool taken;              /* NEW GAME or COPY CURRENT HERE made a slot the one in use, the screen still up on the slots (the
	                          * caller saves and takes it, as on leaving) */
	bool keyboard;           /* RENAME: the name was tapped (the caller shows the system's keyboard) */
	char edit[BUST_SLOT_NAME_MAX + 1];   /* the name being edited */
	int place;               /* RENAME: the letter place written next, 0..BUST_SLOT_NAME_MAX (past the last) */
	int gx, gy;              /* RENAME: the grid's cursor (gy BUST_SLOT_GRID_ROWS: SPACE, EXIT, FINISH as gx 0..2) */
	int ask;                 /* RENAME: 0, or the question up: 1 leave without the name, 2 keep it (sub: NO / YES) */
	int pct[BUST_SLOT_COUNT];   /* each slot's completion (-1 unknown), as of the screen's last change */
	bool restore_close;      /* RESTORE: the screen closes once every marked slot is answered (else it goes on to the slots) */
	bust_rng name_rng;       /* RENAME's Triangle: the random dancer's name (the engine's own stream, not the C library's rand) */
} bust_slot_screen;

/* RENAME's grid: rows of characters, then the row of SPACE, EXIT and FINISH. */
enum {
	BUST_SLOT_GRID_ROWS = 4,
	BUST_SLOT_GRID_COLS = 10,
};
extern char const *const bust_slot_grid[BUST_SLOT_GRID_ROWS];
enum { BUST_SLOT_GRID_SPACE, BUST_SLOT_GRID_BACKSPACE, BUST_SLOT_GRID_FINISH };

/* Opens the screen. */
void bust_slot_screen_open(bust_slot_screen *sc, bust_slots *slots);

/* Opens it on the question of a slot marked at load (slots.h bust_slots_conflict), NO first: YES takes the autosave copy over
 * the slot, NO or BACK keeps the slot (bust_slots_resolve); the next marked slot is asked next. Once none is left the screen
 * closes (close) or shows the slots. */
void bust_slot_screen_open_restore(bust_slot_screen *sc, bust_slots *slots, bool close);

/* Draws the screen in the menus' look (frontend_draw.h bust_fe_draw_list), in the frame's polygon pass; nothing without the
 * art. */
void bust_slot_screen_draw_art(bust_slot_screen *sc, bust_renderer *r, bust_fe_art const *art, u32 ticks);

/* Draws the screen in the HUD font after the polygon pass, unless draw_art drew it this frame. */
void bust_slot_screen_draw(bust_slot_screen *sc, bust_renderer *r);

/* Typed text (UTF-8; only what names hold is kept) and the keyboard's editing keys while a name is edited; true when it was
 * (the keys then go to nothing else: the caller leaves the keyboard's buttons out of bust_slot_screen_input). */
bool bust_slot_screen_type(bust_slot_screen *sc, char const *text, bool backspace, bool enter, bool escape);
/* Whether a name is being edited (the keyboard types). */
bool bust_slot_screen_typing(bust_slot_screen const *sc);
/* Refreshes the slots' completion (the screen does it on open and on its own changes). */
void bust_slot_screen_refresh(bust_slot_screen *sc);
/* The slot whose dancers the bar shows (the slot under the cursor, or the chosen one), -1 none (an empty slot, a question). */
int bust_slot_screen_icons_slot(bust_slot_screen const *sc);

/* Feeds a button press. Returns true when the press was consumed. */
bool bust_slot_screen_input(bust_slot_screen *sc, u32 buttons);

/* The rows shown now (at most `max`, 48 bytes each), the cursor's row and the title; `values` (may be NULL) gets each row's
 * right column (the slots' completion, "" none). */
/* RENAME's bar middle: the slot's name as it is, then (a line of its own) its completion; false on the other screens. */
bool bust_slot_screen_bar_text(bust_slot_screen const *sc, char *out, int size);
/* Whether the screen asks a question (its first row the question's line, then NO and YES). */
bool bust_slot_screen_asking(bust_slot_screen const *sc);
int bust_slot_screen_rows(bust_slot_screen const *sc, char rows[][48], int max, int *cursor, char *title, int title_size);
int bust_slot_screen_rows_v(bust_slot_screen const *sc, char rows[][48], char values[][16], int max, int *cursor, char *title, int title_size);

/* The mouse (the port's): puts the cursor on row `row` of the list shown now (a slot, an action or NO / YES). */
bool bust_slot_screen_point(bust_slot_screen *sc, int row);

/* The slot the player settled on, or -1. */
int bust_slot_screen_choice(bust_slot_screen const *sc);

#endif
