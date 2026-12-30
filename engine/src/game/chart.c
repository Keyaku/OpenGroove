/* chart.c — the per-stage chart. */
#include "chart.h"

#include <string.h>

#include "../script/content.h"
#include "beat.h"

/* The stages, in the stage id order. The stage table at 0x80059a50 (and the
 * language copies up to 0x80059b10) holds the twelve stage file names, and the
 * loader indexes it with the stage id (`lang * 12 + loader_stage_id`), so the
 * stage id IS the index: HEAT 0 ... ROBO 11. The same order is the dancer id
 * (game/roster.h). The order is not reversed: the loader's indexing (decomp
 * f_8003586c_loader.c `TBL_STAGE_NAMES`), the EXE's dancer-name table at
 * 0x80054d98 and the RAM's stage struct (FRIE = 2, .claude/docs/decomp/Functions.md)
 * all agree. The charts and the music are indexed by the id. */
/* The labels are the roster's codes (game/roster.h): stage id = dancer id for ids 0..11. */

/* The charts (headers and move codes) are content: the scripts extracted from the EXE's table at 0x80051530 (24
 * streams: ids 0..11 the stages' songs, 12..23 their alternate songs), read through the registry (script/content.h).
 * Each stream is the four header halfwords, then the move codes up to the -1 marker; a code is `(turn << 8) | beats`:
 * the high byte is the turn (1 player 1, 2 player 2, 0 a free section; the gate's bits 2-3, 0x80021b30), the low byte
 * the section's length in beats (it replaces the countdown at 0x80068740). After the last code the -1 marker clears the
 * turn bits and the rest of the song is a free section (.claude/docs/mechanics/Timing.md). */
static bust_chart_def const *chart_def(int const stage)
{
	bust_content const *const c = bust_content_get();
	if (!c->loaded || stage < 0 || stage >= BUST_CONTENT_CHARTS) {
		return NULL;
	}
	return &c->chart[stage];
}

bool bust_chart_header_get(int const stage, bust_chart_header *const out)
{
	bust_chart_def const *const d = chart_def(stage);
	if (!out || !d) {
		return false;
	}
	out->start_tick = (u32)d->start_tick;
	out->total_ticks = (u32)d->total_ticks;
	out->beats = (u32)d->beats;
	out->packed = (u32)d->packed;
	return true;
}

f64 bust_chart_ticks_per_beat(int const stage)
{
	bust_chart_def const *const d = chart_def(stage);
	if (!d || !d->beats) {
		return 0.0;
	}
	return (f64)d->total_ticks / (f64)d->beats;
}

f64 bust_chart_bpm(int const stage)
{
	f64 const ticks = bust_chart_ticks_per_beat(stage);
	if (ticks <= 0.0) {
		return 0.0;
	}
	/* The chart's tick is the vblank's, 20 ms on this PAL disc. */
	return 60.0 / (ticks / BUST_TICKS_PER_SECOND);
}

f64 bust_chart_music_bpm(int const stage)
{
	/* The tempo the song on the disc actually plays at: the chart's M/N.
	 * Measured against the raw XA audio the song's beat is the chart's to
	 * 0.2% for all twelve stages (tests/test_tempo_oracle.c, .claude/docs/formats/Audio.md),
	 * so the chart's tick is the vblank's. It is a separate name because the two
	 * are different things: the chart's clock and the song. */
	return bust_chart_bpm(stage);
}

f64 bust_chart_bar_seconds(int const stage)
{
	f64 const ticks = bust_chart_ticks_per_beat(stage);
	return (f64)BUST_BEATS_PER_BAR * ticks / BUST_TICKS_PER_SECOND;
}

int bust_chart_bars(int const stage)
{
	bust_chart_def const *const d = chart_def(stage);
	return d ? d->beats / BUST_BEATS_PER_BAR : 0;
}

/* The stage id of a stage code: its index in the roster order. */
int bust_chart_stage_of(char const *const code)
{
	if (!code) {
		return -1;
	}
	int const n = bust_content_stage_count() ? bust_content_stage_count() : BUST_STAGE_COUNT;
	for (int i = 0; i < n; i++) {
		if (!strcmp(bust_stage_code(i), code)) {
			return i;
		}
	}
	return -1;
}

/* The music channel a stage plays. The channel is the chart stage id, and
 * the channel names the XA file (channel >> 3) and the interleave class
 * inside it (channel & 7). */
int bust_chart_music_channel(int const stage)
{
	if (stage < 0 || stage >= BUST_CHART_STAGE_COUNT) {
		return -1;
	}
	return stage;
}

int bust_chart_alt_music_channel(int const stage, bool const alt)
{
	bust_content const *const c = bust_content_get();
	if (stage < 0 || stage >= c->stage_count || !c->loaded) {
		return -1;
	}
	return alt ? bust_content_stage_def(c, stage)->alt_channel : bust_content_stage_def(c, stage)->music_channel;
}


int bust_chart_stream_level(int const stage, int const index)
{
	bust_chart_def const *const d = chart_def(stage);
	if (!d || index < 0 || index >= d->code_count) {
		return -1;
	}
	return (d->codes[index] >> 8);
}

int bust_chart_stream_countdown(int const stage, int const index)
{
	bust_chart_def const *const d = chart_def(stage);
	if (!d || index < 0 || index >= d->code_count) {
		return -1;
	}
	return (d->codes[index] & 0xff);
}

int bust_chart_stream_bars(int const stage, int const index)
{
	/* The low byte is a beat count. */
	return bust_chart_stream_countdown(stage, index);
}

int bust_chart_stream_length(int const stage)
{
	bust_chart_def const *const d = chart_def(stage);
	return d ? d->code_count : 0;
}

/* ── The stage's chart stream ─────────────────────────────────────────────── */

void bust_chart_stream_start(bust_chart_stream *const s, int const stage)
{
	if (!s) {
		return;
	}
	/* The code is -1 until the first one is consumed; the countdown
	 * says when that happens. */
	s->code = -1;
	s->level = 0;
	s->countdown = 0;
	s->index = 0;
	s->expired = false;
	s->beat = 0;
	s->ended = false;
	/* The countdown starts at the header's packed parameter plus one, in
	 * beats: the first code is consumed when it runs out. */
	bust_chart_header h;
	if (bust_chart_header_get(stage, &h)) {
		s->countdown = (h.packed & 0xff) + 1;
	}
}

bool bust_chart_stream_advance(bust_chart_stream *const s, int const stage)
{
	if (!s) {
		return false;
	}
	s->beat++;   /* the beat counter 0x80068498, incremented before the walk (0x80021ab0) */
	s->edge = false;
	/* The countdown runs down once a beat. */
	if (s->countdown > 0) {
		s->countdown--;
		if (s->countdown > 0) {
			return false;
		}
	}
	/* It has run out: the next code is consumed. */
	int const len = bust_chart_stream_length(stage);
	if (s->index >= len) {
		/* The -1 at the end of the stream: the turn bits are cleared and the countdown becomes the beats the song has left,
		 * N - beat (0x80021b5c: lhu 0x800687da minus the beat counter into 0x80068740), so the rest of the song is a free
		 * section whose prompts show (the HUD hides them at a countdown of 1 or less). */
		s->code = -1;
		s->level = 0;
		s->ended = true;
		s->edge = true;   /* 0x80021b40: the -1 raises the code edge too, with the turn bits cleared */
		bust_chart_header h;
		int const left = bust_chart_header_get(stage, &h) ? (int)h.beats - s->beat : 0;
		s->countdown = left > 0 ? left : 0;
		return false;
	}
	int const lv = bust_chart_stream_level(stage, s->index);
	int const cd = bust_chart_stream_countdown(stage, s->index);
	s->index++;
	if (lv >= 0) {
		s->code = lv;
		s->level = lv;
	}
	/* The low byte resets the countdown, in beats. */
	s->countdown = cd > 0 ? cd : 1;
	s->edge = true;
	return true;
}

/* ── The chart's sections ─────────────────────────────────────────────────── */

/* the beat the codes end on: the lead-in and every code's beats */
static int codes_end(bust_chart_def const *const d)
{
	int at = d->packed & 0xff;
	for (int k = 0; k < d->code_count; k++) {
		at += d->codes[k] & 0xff;
	}
	return at;
}

int bust_chart_section_count(int const stage)
{
	bust_chart_def const *const d = chart_def(stage);
	if (!d || !d->beats) {
		return 0;
	}
	return 1 + d->code_count + (codes_end(d) < d->beats);
}

int bust_chart_section_turn(int const stage, int const section)
{
	bust_chart_def const *const d = chart_def(stage);
	if (!d || section < 1 || section > d->code_count) {
		return 0;
	}
	return d->codes[section - 1] >> 8;
}

int bust_chart_section_start(int const stage, int const section)
{
	bust_chart_def const *const d = chart_def(stage);
	if (!d || section < 1) {
		return 0;
	}
	int at = d->packed & 0xff;
	for (int k = 0; k < d->code_count && k < section - 1; k++) {
		at += d->codes[k] & 0xff;
	}
	return at;
}

int bust_chart_section_beats(int const stage, int const section)
{
	bust_chart_def const *const d = chart_def(stage);
	if (!d || section < 0 || section > d->code_count + 1) {
		return 0;
	}
	if (section == 0) {
		return d->packed & 0xff;
	}
	if (section <= d->code_count) {
		return d->codes[section - 1] & 0xff;
	}
	return d->beats > codes_end(d) ? d->beats - codes_end(d) : 0;
}

char const *bust_chart_section_name(int const stage, int const section)
{
	bust_chart_def const *const d = chart_def(stage);
	if (!d || section < 0 || section > d->code_count + 1) {
		return "";
	}
	return d->names[section];
}

int bust_chart_stream_section(bust_chart_stream const *const s, int const stage)
{
	bust_chart_def const *const d = chart_def(stage);
	if (!s || !d) {
		return 0;
	}
	return s->ended ? d->code_count + 1 : s->index;
}

int bust_chart_stream_section_beat(bust_chart_stream const *const s, int const stage)
{
	if (!s) {
		return 0;
	}
	int const at = s->beat - 1 - bust_chart_section_start(stage, bust_chart_stream_section(s, stage));
	return at > 0 ? at : 0;
}
