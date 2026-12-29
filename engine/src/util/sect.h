/* sect.h — where a pass's time goes: named parts of the loop timed and logged (BUST_SECT=N: every N passes, the mean
 * of each part in microseconds a pass and how many times a pass it ran).
 *
 *   BUST_SECT("scene", bust_scene_render(&a->scene, a->r));
 *
 * A part is the statement it wraps; parts nest (each counts all of its own time, the parts inside it too). Off, a part
 * costs one test. The clock is the caller's (bust_sect_start): the platform's microseconds, which on an emulated
 * console follow the instructions run. One thread's: the parts are the main loop's, and a movie's, whose picture is a
 * pass. */
#ifndef BUST_UTIL_SECT_H
#define BUST_UTIL_SECT_H

#include "bust_a_groove.h"

typedef struct bust_sect {
	char const *name;
	u64 us;
	u32 calls;
	u64 mark;   /* `us` and `calls` at the last stretch's end */
	u32 mark_calls;
	bool listed;
	struct bust_sect *next;
} bust_sect;

extern bool bust_sect_on;
/* A number of the caller's printed with each report (the round's tick: two runs are compared at one moment of a round). */
extern u32 bust_sect_tag;

/* Reads BUST_SECT; `clock` gives microseconds. */
void bust_sect_start(u64 (*clock)(void));
u64 bust_sect_now(void);
void bust_sect_add(bust_sect *s, u64 since);
/* A pass ended: after every N of them the parts are logged (`sect: name: us a pass, calls a pass`) and cleared. */
void bust_sect_pass(void);

/* A stretch of the loop ended (a picture's passes): with `what`, the parts' time over it is logged in one line
 * (`sect: WHAT: draw 21034 x2, scene 9120, ...`, microseconds and the times it ran when not once, the parts of 100 us and more), which is for the one
 * stretch that ran long, where a report's means hide it. The next stretch starts here either way. */
void bust_sect_stretch(char const *what);

#define BUST_SECT(label, statement) \
	do { \
		static bust_sect sect_ = { .name = label }; \
		u64 const sect_t0_ = bust_sect_on ? bust_sect_now() : 0; \
		statement; \
		if (bust_sect_on) { \
			bust_sect_add(&sect_, sect_t0_); \
		} \
	} while (0)

#endif
