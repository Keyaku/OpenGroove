/* ff_screen.h — a chip's screen under the fixed-function pipeline (ff.h), for a driver whose chip shows one of several
 * buffers and changes it at a blank: the finished frames on their way to the screen, the buffer the next frame is drawn
 * in, and the wait for a blank. No chip is known here: the driver gives the screen's own calls.
 * .claude/docs/engine/ARCHITECTURE.md "The fixed-function pipeline", a screen of buffers.
 *
 * A buffer is a number of the driver's (an offset in its chip's memory). A finished frame goes up at a blank of the
 * screen while the next is drawn in another buffer: one is on the screen, one may be set for the next blank (pending:
 * the screen takes it then), and one more may be finished behind that (ready), set once the pending one is up and its
 * own blank is the next.
 */
#ifndef BUST_GFX_FF_SCREEN_H
#define BUST_GFX_FF_SCREEN_H

#include "../util/bust_a_groove.h"

#define BUST_FF_NO_BUFFER 0xffffffffu

enum { BUST_FF_SCREEN_UPS = 8 };   /* the blanks the last frames went up at, kept for bust_ff_screen_shows */

/* The screen's own calls. `line`, `micros` and the three numbers are for a system whose wait, called a moment before a
 * blank, comes back at the blank after it (bust_ff_screen_next_blank); `line` NULL: its wait is called whenever. */
typedef struct {
	void *self;
	u32 (*count)(void *self);              /* the blanks the screen has begun */
	void (*wait)(void *self);              /* comes back at a blank's start: the system's wait */
	void (*set)(void *self, u32 buffer);   /* the screen shows `buffer` from its next blank on */
	int (*line)(void *self);               /* the line the screen is at, counted from a blank's start */
	u32 (*micros)(void *self);             /* a clock, in microseconds */
	int lines;                             /* the screen's lines from a blank's start to the next one's */
	int near_lines;                        /* so near the next blank it is not waited for but watched */
	u32 near_us;                           /* and for no longer than this */
} bust_ff_screen_calls;

typedef struct {
	bust_ff_screen_calls c;
	u32 on, pending, ready;   /* the buffers on the screen, set for the next blank and finished behind it; BUST_FF_NO_BUFFER: none */
	u32 up_blank;             /* the blank the one on the screen went up at; the pending one's; the soonest the ready one may */
	u32 pending_blank, ready_due;
	u32 seen;                 /* the count of the screen's blanks when it was last read here (bust_ff_screen_advance) */
	bool unpaced;             /* the last one put up waited for no blank: the next frame may be drawn in the buffer on the screen */
	u32 ups[BUST_FF_SCREEN_UPS];
	int up_count;
} bust_ff_screen;

/* A screen showing `on`, nothing on its way. */
void bust_ff_screen_init(bust_ff_screen *s, bust_ff_screen_calls const *calls, u32 on);
/* The buffers were made again: `on` is the screen's, and nothing is on its way (after bust_ff_screen_drain). */
void bust_ff_screen_reset(bust_ff_screen *s, u32 on);

/* The buffers as the screen's blanks pass: the pending one is on the screen from its blank, and the ready one is set for
 * the next blank once nothing is pending and that blank is the one it is due at, or a later one. The count of blanks,
 * as read here. */
u32 bust_ff_screen_advance(bust_ff_screen *s);

/* The start of the screen's next blank, for a caller that last looked at the count of them when this did (`seen`): at
 * once when one began since. In the screen's last `near_lines` lines the count is watched instead of waited for, for
 * `near_us` at the most: a system's wait called in its own last moment before a blank comes back at the blank after
 * it, and a pass that ended just before its blank would begin a whole blank late with nothing having run over. */
void bust_ff_screen_next_blank(bust_ff_screen const *s);
/* The same, then the buffers moved on (bust_ff_screen_advance). */
void bust_ff_screen_wait(bust_ff_screen *s);
/* Every finished buffer is on the screen. */
void bust_ff_screen_drain(bust_ff_screen *s);

/* A finished buffer for the screen: up at the next blank, and `blanks` of them after the one before it at the soonest.
 * The one before it is set first, where it still waits for its blank. */
void bust_ff_screen_enqueue(bust_ff_screen *s, u32 at, int blanks);
/* A finished buffer for the screen's next blank, in the place of any that still waits for one: no blank is waited for,
 * here or by the next frame. */
void bust_ff_screen_put(bust_ff_screen *s, u32 at);

/* Whether `at` is on the screen or on its way there, as of the last advance. */
static inline bool bust_ff_screen_holds(bust_ff_screen const *const s, u32 const at)
{
	return at == s->on || at == s->pending || at == s->ready;
}

/* The buffer the next frame is drawn into: one of frames[count] that is not on the screen, nor on its way there, nor
 * `keep` (the last finished frame's, which is still read). With every one taken the screen's next blank frees one; after
 * a put that waited for none, the one on the screen is drawn into as it shows, when it is one of them. */
u32 bust_ff_screen_draw(bust_ff_screen *s, u32 const *frames, int count, u32 keep);

/* The blanks at which what went up since the last call did, the oldest first: up to `max` into blank[], their count. */
int bust_ff_screen_shows(bust_ff_screen *s, u32 *blank, int max);

#endif
