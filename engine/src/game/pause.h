/* pause.h — the battle's pause menu (pause_check 0x800259b4, pause_menu
 * 0x80025af4; decomp/c_80022958_turn.c).
 *
 * START opens it; the battle clock stops. Up selects RETRY (choice 0) and
 * Down QUIT (choice 1) — they set the choice, they do not toggle it — and each
 * change plays cue 0x1f. START or CROSS confirms, but only after 30 frames
 * (the original ignores the press that opened the menu and any bounce).
 * RETRY restarts the round, QUIT leaves for the title. The layout is the
 * English column (language 0) of the EXE's per-language tables, read at run
 * time: line x `0x80054de0`, second line x `0x80054dec`, window width - 0x10
 * `0x80054df8`, strings `0x800555d4` (RETRY) and `0x800555ac` (QUIT).
 */
#ifndef BUST_GAME_PAUSE_H
#define BUST_GAME_PAUSE_H

#include "exe.h"

enum {
	BUST_PAUSE_LOCK_FRAMES = 30,
	BUST_PAUSE_CUE_OPEN = 0x23,
	BUST_PAUSE_CUE_MOVE = 0x1f,
};

typedef enum {
	BUST_PAUSE_NONE = 0,
	BUST_PAUSE_RETRY,
	BUST_PAUSE_QUIT,
	BUST_PAUSE_EXIT,       /* the port's Free Play prompt: EXIT STAGE, back to the select */
	BUST_PAUSE_YES,        /* the port's quit dialog */
	BUST_PAUSE_NO,
	BUST_PAUSE_CONTINUE,   /* the port's round end prompt: carry on */
	BUST_PAUSE_SKIP,       /* its Fever Time form: the finale skipped */
	BUST_PAUSE_MANUAL      /* Practice's pause: the manual over the held round */
} bust_pause_result;

typedef struct {
	bool active;
	int choice;       /* 0 RETRY, 1 QUIT (0x800687a8) */
	u32 frames;
	/* The layout, from the EXE. */
	int x1, x2, width;
	char retry[40], quit[40];   /* the rows' words (a network prompt's are longer, and a translation longer still) */
	int cue;          /* the cue to play this tick, or 0 */
	bool no_pad;      /* no digital pad connected (pause_check's second test): the taller window with the pad's picture */
	bool view;        /* the Dance View's CANCEL / QUIT dialog (view_mode_update 0x8003c3a8): no lock, CANCEL closes */
	bool prompt;      /* the port's Free Play end prompt: RETRY / EXIT STAGE / QUIT (choice 0 / 1 / 2), the rows centred */
	bool ask;         /* the port's quit dialog (Esc): REALLY QUIT? over YES / NO (choice 0 / 1), NO first; Circle is NO */
	bool end;         /* the port's round end prompt (Esc after a song ended): CONTINUE / RETRY / QUIT, or CONTINUE / SKIP / QUIT
	                   * over the Fever Time finale; no lock, BACK (Esc again) is CONTINUE */
	char exit[40], title[48];
	/* the port's ask prompts: lines above the title that explain it (font 1, the dimmer palette), info_count of them */
	char info[5][80];
	int info_count;
	bool skip;           /* the end prompt's second row skips the Fever Time finale (not RETRY) */
	bool two;            /* the port's Tutorial end prompt: the prompt's window with two rows, RESTART TUTORIAL / QUIT */
	bool manual;         /* Practice's pause (the port's): the prompt's three rows, RETRY / MANUAL / QUIT */
} bust_pause;

/* Reads the layout and the strings (English). False without the executable;
 * the defaults then stand. */
void bust_pause_init(bust_pause *p, bust_exe const *exe);

/* The Dance View's dialog (view_mode_update `0x8003c3a8`, decomp/f_8003586c_view_xa.c): the same window and bar, the
 * lines CANCEL (`0x80055598`) at x `0x80059c08` and QUIT (`0x800555ac`) at `0x80059c14`, width `0x80059c20`; a confirm
 * acts at once: CANCEL closes it (cue 0x24, result NONE), QUIT returns BUST_PAUSE_QUIT. */
void bust_pause_init_view(bust_pause *p, bust_exe const *exe);
enum {
	BUST_PAUSE_CUE_SELECT = 0x24,
	BUST_PAUSE_CUE_BACK = 0x1f,   /* BACK on the port's prompts: the back sound (frontend.h BUST_FE_CUE_BACK) */
};

/* The port's Free Play end prompt (not in the original): the pause's window with a third row between its two. */
void bust_pause_init_prompt(bust_pause *p, bust_exe const *exe);

/* The port's quit dialog (not in the original), in the pause's window. */
void bust_pause_init_ask(bust_pause *p, bust_exe const *exe);

/* The port's round end prompt (Esc from a song's end to the round's), the Free Play prompt's three rows: CONTINUE, then
 * SKIP over the Fever Time finale (`fever`) or RETRY, then QUIT. */
void bust_pause_init_end(bust_pause *p, bust_exe const *exe, bool fever);

/* The port's Tutorial end prompt: the Free Play prompt's window with two rows, RESTART TUTORIAL (BUST_PAUSE_RETRY) and QUIT. */
void bust_pause_init_tutorial(bust_pause *p, bust_exe const *exe);
/* The port's versus end prompt: the same two rows, REMATCH (BUST_PAUSE_RETRY) and EXIT (BUST_PAUSE_QUIT). */
void bust_pause_init_versus(bust_pause *p, bust_exe const *exe);
/* The port's loss prompt (ON LOSS PROMPT): the same two rows with the pause's own words, RETRY / QUIT. */
void bust_pause_init_loss(bust_pause *p, bust_exe const *exe);
/* Practice's pause (`on`, the port's) or the battle's own: Practice's has a third row between RETRY and QUIT, MANUAL
 * (BUST_PAUSE_MANUAL), in the Free Play prompt's window. Set before each opening: the battles share the one pause. */
void bust_pause_set_manual(bust_pause *p, bool on);
/* Opens the menu (pause_check). */
void bust_pause_open(bust_pause *p);

/* One frame with the buttons pressed on it (BUST_PAD_*); `p->cue` is the cue
 * the frame asks for. Returns what the player chose, if anything. */
bust_pause_result bust_pause_tick(bust_pause *p, unsigned pressed);

#endif
