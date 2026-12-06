/* chart.h — the per-stage chart.
 *
 * The original embeds a chart stream per stage in the EXE, at the pointers
 * in the table at 0x80051530. Each stream starts with a header of four
 * halfwords:
 *
 *     hw[0]  the start tick
 *     hw[1]  M, the song's total tick span
 *     hw[2]  N, the number of beats
 *     hw[3]  a packed parameter
 *
 * and the move codes follow. The tempo is the table's step, M/N ticks per
 * beat: a tick is 20 ms on the PAL disc, so the beat is M/N * 20 ms and the
 * bar (four beats) is 4 * M/N / 50 s.
 *
 * The steps are NOT all the same. The stages' tempos run from 104 to 141
 * BPM, and the music agrees: the song a stage plays has that stage's beat.
 * So the chart and the song are two views of one tempo.
 *
 * The stage ids are the roster order (game/roster.h): HEAT 0, STRI 1, FRIE 2,
 * HAM 3, KERY 4, SYOW 5, PINK 6, KITY 7, HIRO 8, GAS 9, KAPO 10, ROBO 11 (the
 * EXE's stage file-name table, which the loader indexes with the id). The chart table has 24 entries: ids
 * 12..23 are the alternate-song (instrumental) charts of stages 0..11.
 *
 * The RE is in the parent repo's .claude/docs/mechanics/Timing.md.
 */
#ifndef BUST_GAME_CHART_H
#define BUST_GAME_CHART_H

#include "../util/bust_a_groove.h"
#include "roster.h"

/* The chart table's size. The ids cycle past the twelve stages. */
enum { BUST_CHART_STAGE_COUNT = 24 };

/* The stages, in stage id order (= the roster order, game/roster.h). */
enum { BUST_STAGE_COUNT = 12 };
/* A stage's code: the roster's (stage id = dancer id 0..11), one list for both. */
#define bust_stage_codes bust_roster_codes

/* A stage's chart header. */
typedef struct {
	u32 start_tick;   /* hw[0] */
	u32 total_ticks;  /* hw[1], M */
	u32 beats;        /* hw[2], N */
	u32 packed;       /* hw[3] */
} bust_chart_header;

/* The stage's chart header. The chart id is 0..23. */
bool bust_chart_header_get(int stage, bust_chart_header *out);
/* The XA channel of a stage's song: the stage id, plus 0x10 for the alternate (instrumental) song (0x80021954). */
int bust_chart_alt_music_channel(int stage, bool alt);

/* The stage's tempo: the ticks per beat, as the fraction M/N. */
f64 bust_chart_ticks_per_beat(int stage);

/* The stage's tempo in beats per minute, on the chart's own clock. */
f64 bust_chart_bpm(int stage);

/* The tempo the song on the disc actually plays at.
 *
 * The chart's M/N *is* the song's tempo: measuring the disc's audio, the
 * ratio between a song's beat and the chart's tempo is exactly 1 at the
 * chart's own metrical level, and an exact metric ratio otherwise. There
 * is no global tempo-scaling factor. */
f64 bust_chart_music_bpm(int stage);

/* The stage's stream, read as the game reads it.
 *
 * Each code is `(turn << 8) | beats`: the high byte is whose turn the
 * section is (1 = player 1, 2 = player 2, 0 = free) and the low byte the
 * number of **beats** it lasts (Timing.md, "The low byte is a BEAT count").
 * The function name says "bars"; the value is in beats. */
int bust_chart_stream_bars(int stage, int index);

/* The stage's bar length in seconds. */
f64 bust_chart_bar_seconds(int stage);

/* The number of bars in the stage's song. */
int bust_chart_bars(int stage);

/* The stage id of a stage code, or -1 if the code is not a stage. */
int bust_chart_stage_of(char const *code);

/* The music channel a stage plays. The channel is the chart stage id, and
 * the channel names the XA file (channel >> 3) and the interleave class
 * inside it (channel & 7). */
int bust_chart_music_channel(int stage);

/* ── The per-stage chart streams ─────────────────────────────────────────── */

/* Each stage's stream is a list of codes, each `(turn << 8) | beats`: the
 * high byte says whose turn it is (1 = player 1, 2 = player 2, 0 = a free
 * section; it is called `level` in the API for historical reasons) and the
 * low byte is the number of beats the code lasts.
 *
 * The game reads one code per bar group. */
enum { BUST_CHART_STREAM_MAX = 16 };

/* The turn the stage's code number `index` switches to (0, 1 or 2), or -1. */
int bust_chart_stream_level(int stage, int index);

/* The countdown the stage's code number `index` sets, or -1. */
int bust_chart_stream_countdown(int stage, int index);

/* How many codes the stage's stream has. */
int bust_chart_stream_length(int stage);

/* The stage's chart, as the game drives it.
 *
 * The stream's codes carry the **turn** the section belongs to (not a
 * difficulty or a chart row) and a **countdown in beats** to the next code.
 * After the last code the turn is 0, as at the original's `-1` marker. The countdown is
 * decremented once a beat, and a code is consumed when it expires: its low
 * byte resets the countdown, and its high byte sets the level.
 *
 * The countdown is a *relative interval* between groups, not a per-bar
 * listing, so the codes do not sum to the song's bar count. */
typedef struct {
	int code;         /* the next code to consume, or -1 at the end */
	int level;        /* the turn the last code set: 1, 2, or 0 (free; also after the end) */
	int countdown;    /* the beats until the next code */
	int index;        /* the next code's index in the stream */
	bool expired;     /* the countdown has run out */
	int beat;         /* the beat the countdown was last advanced to */
	bool ended;       /* the end marker was read: the tail, a free section to the song's end */
	bool edge;        /* the last beat raised the gate's code edge (0x20): a new code, or the end marker */
} bust_chart_stream;

/* The chart's sections (.claude/docs/engine/CHARTS.md): 0 the free lead-in, k the stream's code k - 1, then the tail when the
 * codes end before the song does. A section's turn (0 free, 1 / 2 a player's), its first beat (0-based) and length in
 * beats, and its name ("" without one: only an authored chart names them). */
int bust_chart_section_count(int stage);
int bust_chart_section_turn(int stage, int section);
int bust_chart_section_start(int stage, int section);
int bust_chart_section_beats(int stage, int section);
char const *bust_chart_section_name(int stage, int section);
/* The section the stream is in, and the beat within it (0-based). */
int bust_chart_stream_section(bust_chart_stream const *s, int stage);
int bust_chart_stream_section_beat(bust_chart_stream const *s, int stage);

/* Starts the stream on a stage. The countdown begins at the header's
 * packed parameter plus one. */
void bust_chart_stream_start(bust_chart_stream *s, int stage);

/* Advances the stream by one beat. Returns true when a code was consumed
 * (and the level may have changed). */
bool bust_chart_stream_advance(bust_chart_stream *s, int stage);

#endif
