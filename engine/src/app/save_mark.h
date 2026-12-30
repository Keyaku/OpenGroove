/* save_mark.h — the mark that says the saves are being read or written: the memory card's icon, its brightness pulsing,
 * at one place on every screen (the layout's notice.save: the visible top right, under SHOW FPS's line and a page's
 * title, over its tabs), from the use's
 * start until BUST_SAVE_MARK_MS after its end, so that a write of a few milliseconds is seen. The icon is the disc's (the
 * save's icon in the executable, app/icons.h); where there is none, a card drawn of flat boxes. */
#ifndef BUST_APP_SAVE_MARK_H
#define BUST_APP_SAVE_MARK_H

#include "../format/assets.h"
#include "../gfx/gfx.h"

enum {
	BUST_SAVE_MARK_MS = 500,       /* shown this long after a use's end */
	BUST_SAVE_MARK_PULSE_MS = 500, /* from dim to bright and back */
	BUST_SAVE_MARK_W = 21,         /* the frame's units: 14 lines high, as wide on a screen (a line is 1.5 units wide); the
	                                * room between a page's title and its tabs */
	BUST_SAVE_MARK_H = 14,
	BUST_SAVE_MARK_DIM = 0x38      /* the pulse's low shade; 0x80, the icon's own colours, is its high */
};

/* A read or a write of the saves begins, and ends; from any thread. */
void bust_save_mark_begin(void);
void bust_save_mark_end(void);

/* Whether the mark shows at `now` (bust_platform_ticks), and its shade then. */
bool bust_save_mark_shown(u32 now);
int bust_save_mark_shade(u32 now);

/* The mark's box in the frame `r` draws: x0, y0, x1, y1 (x1 and y1 past its end). */
void bust_save_mark_box(bust_renderer *r, int box[4]);

/* Makes the mark's icon ahead of its first drawing: it is read from the disc's executable, which the start has in memory
 * and a round does not (bust_assets_drop_files), so made at the first save it would hold that pass for the file's read. */
void bust_save_mark_ready(bust_renderer *r, bust_assets *a);

/* Draws the mark where it shows at `now`, with the icon of `a`'s disc (NULL, or a disc without one: the drawn card);
 * whether it drew. Among the 2D parts that close a frame. */
bool bust_save_mark_draw(bust_renderer *r, bust_assets *a, u32 now);

#endif
