/* credits.h — the credits (modes 25/26, ENDING.DBI; .claude/docs/decomp/overlay_ending.md).
 *
 * The credit text is a table of 12-byte records at overlay address 0x8009e71c
 * (12-byte records `{s16 x; u16 y; u32 0; char *str}`, 169 lines on the E disc), read from the disc's
 * BIN1/ENDING.DBI at run time. The text scrolls up one pixel per tick
 * (`ending_total_time`), drawn from x 0xa2, starting at y 0x100 - time; the scroll
 * ends after 0x186c ticks or when the song ends or Start is pressed. The
 * overlay's twelve cross-faded pictures (ENDING.BPE) are not reproduced.
 */
#ifndef BUST_GAME_CREDITS_H
#define BUST_GAME_CREDITS_H

#include "../util/bust_a_groove.h"
#include "region.h"

enum {
	BUST_CREDITS_MAX_LINES = 256,
	BUST_CREDITS_TEXT_MAX = 48,
};
#define BUST_CREDITS_END_TICKS BUST_BY_REGION(0x186c, 0x1d9c)   /* NTSC-U 0x1d9c (ending_mode26_update) */
enum {
	BUST_CREDITS_X = 0xa2,
	BUST_CREDITS_SONG = 0xf,
};

typedef struct {
	int x, y;
	char text[BUST_CREDITS_TEXT_MAX];
} bust_credit_line;

typedef struct {
	bust_credit_line line[BUST_CREDITS_MAX_LINES];
	int count;
	u32 ticks;        /* ending_total_time */
	bool done;        /* Start was pressed */
	bool scrolled;    /* past the scroll's end (0x8019316c): the end only when no song plays */
} bust_credits;

/* Reads the credit table from an ENDING.DBI image ("DBI_", copy size, zero size,
 * payload loaded at 0x8009cca8). False when it is not one or holds no lines. */
bool bust_credits_load(bust_credits *c, u8 const *dbi, size_t size);

/* One tick; `start` is the active player's Start edge. */
void bust_credits_tick(bust_credits *c, bool start);

/* The y on screen of a line now (it scrolls up from the bottom). */
int bust_credits_line_y(bust_credits const *c, int i);

#endif
