/* hit.h — the port's mouse targets: the screens register the rectangles of their rows as they draw (frame coordinates),
 * and the input looks a point up in the last finished frame's set. */
#ifndef BUST_APP_HIT_H
#define BUST_APP_HIT_H

#include "../util/bust_a_groove.h"

typedef enum {
	BUST_HIT_NONE = 0,
	BUST_HIT_MENU,      /* the menu's rows: index the row */
	BUST_HIT_SELECT,    /* the 1P select's list: index the slot */
	BUST_HIT_VERSUS,    /* the versus select's grid: index the cell */
	BUST_HIT_LIST,      /* a list screen's rows (bust_fe_draw_list): index the row */
	BUST_HIT_OPTION,    /* a settings page's value plate: index row | (value + 1) << 8 */
	BUST_HIT_PAUSE,     /* the pause's and the dialogs' rows: index the choice */
	BUST_HIT_PAD,       /* a click presses the pad bits `index` (an arrow) */
	BUST_HIT_CHOICE,    /* the practice result's choices: index the direction bit that picks it; pointing picks it, a click adds the confirm */
	BUST_HIT_DVIEW,     /* the Dance View menu's rows: index the row (pointing only: its Cross skips the move) */
	BUST_HIT_SLIDER,    /* a list row's slider (bust_fe_draw_list): index the row; a press or a held move sets its value */
	BUST_HIT_STAGE,     /* the versus select's names: index the stage in the picker's list; a click or a tap picks it */
	BUST_HIT_SWIPE,     /* the versus select's stage picture: a drag sideways that starts on it is Left or Right; a click is nothing */
	BUST_HIT_SCROLL,    /* a scrolling list's chevron: a click or a tap moves its view `index` rows (negative: up) */
	BUST_HIT_TAB,       /* a settings page's tab: a click or a tap opens tab `index` */
	BUST_HIT_COSTUME    /* the select's costume button: a click or a tap toggles A / B (the pad has no toggle) */
} bust_hit_kind;

/* Starts a frame's set (the one being drawn); the previous one stays the one looked up. */
void bust_hit_begin(void);
/* The targets this frame registered so far are dropped (a picture the pointer cannot reach: an external display's). */
void bust_hit_drop(void);
void bust_hit_add(bust_hit_kind kind, int index, int x0, int y0, int x1, int y1);
/* A button of the bottom bar (bust_fe_draw_bar): a BUST_HIT_PAD target that a prompt does not shut out, the bar being the
 * prompt's CONFIRM, BACK and HELP on a touch screen. */
void bust_hit_add_bar(int bits, int x0, int y0, int x1, int y1);
/* The last target (the frontmost: added last) of the finished set at (x, y); false over none. */
bool bust_hit_find(int x, int y, bust_hit_kind *kind, int *index);

/* Whether a pointer on a target of `kind` puts the cursor on it. On the selects' dancers a finger or a held button (`down`)
 * may be starting a drag, so only its release without one (`click`) does; a mouse with no button held points as it moves. */
bool bust_hit_points(bust_hit_kind kind, bool down, bool click);

/* The pointer's cursor state (the port's): hidden while the mouse points at no target (the screens draw no row as the cursor's),
 * shown again by pointing at a row or by any other input (the keys, the pad, the wheel). */
void bust_hit_set_cursor_hidden(bool hidden);
bool bust_hit_cursor_hidden(void);
/* The pointer moved the cursor last (it points at rows), not the keys or the pad: a list's view does not follow a cursor
 * the pointer moves, so a row half in view does not scroll under it. */
void bust_hit_set_pointer_owns(bool owns);
bool bust_hit_pointer_owns(void);
/* A prompt (REALLY QUIT?, the round end's) is up over the screen: the screens under it draw no row as the cursor's, and
 * the pointer reaches only the prompt's rows (BUST_HIT_PAUSE) and the bottom bar (bust_hit_add_bar): no pointing, drag or
 * wheel moves the screen under it. */
void bust_hit_set_under_prompt(bool on);
bool bust_hit_under_prompt(void);

/* A click-and-drag (the left button held and moved, or a touch): the vertical distance dragged this frame in frame pixels,
 * which a scrolling list takes (bust_hit_take_drag) to move its view; 0 when nothing is dragged. */
void bust_hit_add_drag(int dy);
int bust_hit_take_drag(void);
/* The wheel's notches this frame (positive: down, the rows below), which the scrolling list shown takes
 * (bust_hit_take_wheel) to move its view a row a notch, the selection unchanged. */
void bust_hit_add_wheel(int notches);
int bust_hit_take_wheel(void);
/* Targets added after it are cut to the lines y0..y1 (a list's scrolled rows); y1 <= y0: none. Every frame begins without one. */
void bust_hit_set_clip_y(int y0, int y1);
/* Where the next target goes; a target inserted at that mark later lies under the ones added since (they win). */
int bust_hit_mark(void);
void bust_hit_insert(int mark, bust_hit_kind kind, int index, int x0, int y0, int x1, int y1);
/* Both taken as the rows a list of row height PITCH moves its view down by (dragging up shows the rows below); *PART keeps
 * the drag's part of a row for the next call. */
int bust_hit_take_rows(int pitch, int *part);

#endif
