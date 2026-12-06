/* matcher.h — the pad history ring and the move matcher.
 *
 * The original samples the pad every vblank, keeps the last 150 samples per
 * player in a ring (0x8002a060) and, on the confirm pulse, searches the ring
 * for the step records of the dancer's moves (0x8002a118 / 0x8002a20c). The
 * samples use the PS1 pad word, so the step bytes in the EXE's tables can be
 * used as they are:
 *
 *   d-pad nibble (word bits 15-12)   0x10 up, 0x20 right, 0x40 down, 0x80 left
 *   face nibble  (word bits  7-4)    1 triangle, 2 circle, 4 cross, 8 square
 */
#ifndef BUST_GAME_MATCHER_H
#define BUST_GAME_MATCHER_H

#include "tables.h"

/* The engine's logical buttons (what the rebind produces). The first eight
 * are the port's historical bits; CROSS is the fourth face button the
 * original's move lists use (.claude/docs/engine/BATTLE.md, Hypotheses). */
enum {
	BUST_PAD_SQUARE = 0x01,
	BUST_PAD_CIRCLE = 0x02,
	BUST_PAD_TRIANGLE = 0x04,
	BUST_PAD_START = 0x08,
	BUST_PAD_UP = 0x10,
	BUST_PAD_DOWN = 0x20,
	BUST_PAD_LEFT = 0x40,
	BUST_PAD_RIGHT = 0x80,
	BUST_PAD_CROSS = 0x100,
	BUST_PAD_SELECT = 0x1000,   /* the pad's Select (Share / Create / Back): the original's Start+Select exits, costume B */
};
#define BUST_PAD_BACK     BUST_PAD_CIRCLE   /* the port's menus go back on Circle (Cross under the Japanese confirm: the bits are swapped before) */
enum {
	BUST_PAD_L1 = 0x2000,   /* the shoulders (LB / RB; Q / E on the keyboard): the port's Story / Free Play switch */
	BUST_PAD_R1 = 0x4000,
	BUST_PAD_L2 = 0x8000,   /* the left trigger (1 on the keyboard): with Select, the 1P mode's level skip (game/mods.h) */
};

/* The PS1 pad word's bits. */
enum {
	BUST_PSX_UP = 0x1000,
	BUST_PSX_RIGHT = 0x2000,
	BUST_PSX_DOWN = 0x4000,
	BUST_PSX_LEFT = 0x8000,
	BUST_PSX_START = 0x0800,
	BUST_PSX_TRIANGLE = 0x0010,
	BUST_PSX_CIRCLE = 0x0020,
	BUST_PSX_CROSS = 0x0040,
	BUST_PSX_SQUARE = 0x0080,
	BUST_PSX_L2 = 0x0001,
	BUST_PSX_SELECT = 0x0100,
};

enum { BUST_PAD_RING_LEN = 150 };

typedef struct {
	u16 held;   /* +0 pressed mask */
	u16 rise;   /* +2 newly pressed this sample */
	u16 fall;   /* +4 newly released this sample */
} bust_pad_entry;

typedef struct {
	bust_pad_entry ring[BUST_PAD_RING_LEN];
	s32 cursor;   /* index of the newest entry (0x800691a0) */
	u16 prev;     /* the previous sample's held mask */
} bust_pad_history;

/* The PS1 pad word for a logical button mask. */
u16 bust_pad_to_psx(u32 logical);

void bust_pad_history_init(bust_pad_history *h);

/* Appends one sample (0x8002a060): the cursor steps first and wraps at 150. */
void bust_pad_push(bust_pad_history *h, u16 held);

/* True when the step record occurs, in order, in the newest `frames` entries
 * (0x8002a20c, including the quirk that one frame can consume a d-pad step
 * and then a face step). */
bool bust_match_sequence(bust_pad_history const *h, bust_steps const *steps, int frames);

/* How many of the step record's steps occur, in order from its first, in the newest `frames` entries (the prefix
 * bust_match_sequence would have found so far; the port's ENTERED STEPS mark). */
int bust_match_progress(bust_pad_history const *h, bust_steps const *steps, int frames);

/* The code of the first matching move (0x8002a118), or -1. A slot is searched
 * when `face_nibble & slot_mask[slot]` is non-zero; `face_nibble` is
 * (held >> 4) & 0xf of the sample that triggered the match. */
s32 bust_matcher_find(bust_pad_history const *h, bust_match_set const *set,
	u8 const *slot_mask, u32 face_nibble, int frames);

#endif
