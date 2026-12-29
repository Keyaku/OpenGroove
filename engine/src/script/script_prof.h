/* script_prof.h — the behaviour scripts' cost, per module and hook: calls, time and the bytes the Lua state allocated
 * during them (.claude/docs/engine/CONTENT.md "Profiling the scripts").
 *
 * Off by default; BUST_SCRIPT_PROF=1 turns it on from the start and prints the table when the run ends, the debug
 * console's `prof` shows, resets and switches it. Off, a hook pays one branch. */
#ifndef BUST_SCRIPT_PROF_H
#define BUST_SCRIPT_PROF_H

#include <stddef.h>

#include "../util/bust_a_groove.h"

typedef struct {
	bool on;
	u64 t0, a0;
} bust_prof_mark;

void bust_script_prof_set(bool on);
bool bust_script_prof_on(void);
void bust_script_prof_reset(void);

/* Around one hook call: `module` the script's name (stages.lasers), `hook` the hook's (draw). */
bust_prof_mark bust_script_prof_begin(void);
void bust_script_prof_end(bust_prof_mark const *m, char const *module, char const *hook);

/* The table as text, the costliest first: module, hook, calls, total and per-call time, the longest call, bytes per call
 * and the most a call allocated. The length written (cut to n - 1). */
size_t bust_script_prof_report(char *out, size_t n);

#endif
