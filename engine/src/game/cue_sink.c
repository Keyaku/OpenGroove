/* cue_sink.c — the app's hook into the default cue player. */
#include "cue.h"

static bust_cue_sink_fn sink;
static void *sink_user;

void bust_cue_set_sink(bust_cue_sink_fn const fn, void *const user)
{
	sink = fn;
	sink_user = user;
}

void bust_cue_sink_dispatch(bust_cue const *const c)
{
	if (sink) {
		sink(sink_user, c);
	}
}
