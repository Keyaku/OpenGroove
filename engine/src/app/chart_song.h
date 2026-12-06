/* chart_song.h — the engine's own song for a chart (.claude/docs/engine/STAGES.md "Music"): a stage of its own whose `music` is
 * "@chart" plays a drum-and-bass loop synthesised on its chart's beats, so a stage without a song still has its beat
 * heard where the chart puts it (the debug stage's). No sample data: every voice is computed (as app/ui_sounds.c). */
#ifndef BUST_APP_CHART_SONG_H
#define BUST_APP_CHART_SONG_H

#include "../script/content.h"

/* The song for chart `c` at `tick_hz` (the region's vblank) as interleaved stereo 16-bit at `rate`: its beats at
 * start_tick + k x total_ticks / beats ticks, a count-in on the four beats before the first, a kick on every beat, a clap
 * on the second and fourth of each bar, hats between, a bass line and a pad over a four-bar loop, the hats doubling and an
 * arpeggio joining as the song goes on, and three seconds after the last beat. The buffer is the caller's (bust_free). */
s16 *bust_chart_song_make(bust_chart_def const *c, f64 tick_hz, u32 rate, u32 *frames);

#endif
