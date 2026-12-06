/* cue.c — the default cue player: logs, and hands the cue to the app's sink.
 *
 * This is the file the audio package replaces; the sink lives in cue_sink.c
 * so that the app's registration still links when it is gone. */
#include "cue.h"

#include <stdio.h>

int bust_cue_debug;

void bust_cue_play(bust_cue const *const c)
{
	if (!c) {
		return;
	}
	if (bust_cue_debug) {
		bust_infof("cue: slot %d id 0x%x vol %d +%d ticks\n", c->voice_slot,
			c->sfx_id, c->volume, c->tick_offset);
	}
	bust_cue_sink_dispatch(c);
}
