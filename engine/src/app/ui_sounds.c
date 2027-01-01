/* ui_sounds.c — see ui_sounds.h. */
#include "ui_sounds.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../format/music.h"
#include "../game/cue.h"
#include "../script/bdat.h"
#include "../script/mod_files.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* A partial: a sine from f0 to f1 (exponential glide over the clip), starting at t0, with a 2 ms attack and an exponential
 * decay of time constant tau (seconds); amp in full scale. */
typedef struct { f64 t0, f0, f1, tau, amp; } partial;

static f64 noise_state = 0;
static u32 lcg = 0x2545f491u;
static f64 white(void)
{
	lcg = lcg * 1664525u + 1013904223u;
	return (f64)(lcg >> 8) / (f64)(1u << 23) - 1.0;
}

/* `dur` seconds of the partials, plus a low-passed noise burst (noise_amp, noise_tau; 0: none). */
static bool make(bust_sound *const s, char const *name, f64 dur, partial const *p, int np, f64 const noise_amp, f64 const noise_tau)
{
	u32 const n = (u32)(dur * BUST_UI_SOUND_RATE);
	s16 *const pcm = bust_alloc((size_t)n * sizeof(s16));
	if (!pcm) {
		return false;
	}
	f64 phase[8] = { 0 };
	noise_state = 0;
	for (u32 i = 0; i < n; i++) {
		f64 const t = (f64)i / BUST_UI_SOUND_RATE;
		f64 v = 0;
		for (int k = 0; k < np && k < 8; k++) {
			if (t < p[k].t0) {
				continue;
			}
			f64 const tt = t - p[k].t0;
			f64 const f = p[k].f0 * pow(p[k].f1 / p[k].f0, t / dur);
			phase[k] += 2.0 * M_PI * f / BUST_UI_SOUND_RATE;
			f64 const env = (tt < 0.002 ? tt / 0.002 : 1.0) * exp(-tt / p[k].tau);
			v += p[k].amp * env * sin(phase[k]);
		}
		if (noise_amp > 0) {
			noise_state += 0.18 * (white() - noise_state);   /* one pole, about 900 Hz */
			v += noise_amp * exp(-t / noise_tau) * noise_state * 3.0;
		}
		f64 const fade = i + 64 > n ? (f64)(n - i) / 64.0 : 1.0;   /* no click at the end */
		v *= fade;
		if (v > 0.98) {
			v = 0.98;
		}
		if (v < -0.98) {
			v = -0.98;
		}
		pcm[i] = (s16)lrint(v * 32767.0);
	}
	memset(s, 0, sizeof *s);
	snprintf(s->name, sizeof s->name, "%s", name);
	s->pcm = pcm;
	s->frames = n;
	s->rate = BUST_UI_SOUND_RATE;
	s->loop_start = -1;
	s->src_kind = BUST_SOUND_PCM;
	return true;
}

bool bust_ui_sounds_bank(bust_sound_bank *b)
{
	memset(b, 0, sizeof *b);
	enum { N = 6 };
	b->sounds = bust_calloc(N, sizeof(bust_sound));
	b->cues = bust_calloc(N, sizeof(bust_sound_cue));
	if (!b->sounds || !b->cues) {
		bust_sound_bank_free(b); return false;
	}
	lcg = 0x2545f491u;
	/* 0x100 confirm: two rising notes (G5 then D6) with a soft octave */
	static partial const confirm[] = { { 0.000, 784, 784, 0.050, 0.30 }, { 0.000, 1568, 1568, 0.030, 0.06 },
		{ 0.070, 1175, 1175, 0.080, 0.32 }, { 0.070, 2350, 2350, 0.040, 0.06 } };
	/* 0x101 move: one short C6 tick */
	static partial const move[] = { { 0.000, 1047, 1047, 0.012, 0.32 }, { 0.000, 2094, 2094, 0.006, 0.08 } };
	/* 0x102 the curtain shutting: a falling thump */
	static partial const shut[] = { { 0.000, 120, 50, 0.120, 0.55 }, { 0.000, 240, 100, 0.050, 0.15 } };
	/* 0x103 the versus select's shake: a longer thump with a ring */
	static partial const shake[] = { { 0.000, 140, 45, 0.180, 0.55 }, { 0.000, 280, 90, 0.070, 0.15 }, { 0.010, 330, 330, 0.200, 0.06 } };
	/* 0x1f back (the announcer bank's cue on the disc): the confirm's notes falling (D6 then G5) */
	static partial const back[] = { { 0.000, 1175, 1175, 0.050, 0.26 }, { 0.000, 2350, 2350, 0.030, 0.05 },
		{ 0.070, 784, 784, 0.080, 0.28 }, { 0.070, 1568, 1568, 0.040, 0.05 } };
	struct { u16 cue; char const *name; f64 dur; partial const *p; int np; f64 na, nt; } def[N] = {
		{ 0x100, "ui_confirm", 0.30, confirm, 4, 0, 0 },
		{ 0x101, "ui_move", 0.06, move, 2, 0, 0 },
		{ 0x102, "ui_shut", 0.55, shut, 2, 0.35, 0.030 },
		{ 0x103, "ui_shake", 0.80, shake, 3, 0.40, 0.050 },
		{ 0x1f, "ui_back", 0.30, back, 4, 0, 0 },
		{ 0x24, "ui_confirm_menu", 0.30, confirm, 4, 0, 0 },   /* a value row's toggle (the announcer bank's 0x24 on the disc) */
	};
	for (int i = 0; i < N; i++) {
		if (!make(&b->sounds[i], def[i].name, def[i].dur, def[i].p, def[i].np, def[i].na, def[i].nt)) {
			bust_sound_bank_free(b); return false;
		}
		b->count = i + 1;
		b->cues[i] = (bust_sound_cue){ def[i].cue, i, BUST_UI_SOUND_RATE, 100, 0, BUST_SOUND_GAIN_FULL, 64, 64 };
		b->cue_count = i + 1;
	}
	return true;
}

/* A hand clap, cue 0x08 of the resident bank: noise through a band-pass round 1.5 kHz, three strikes 9 ms apart and the
 * room's tail, brought to the level of the disc's clip as it is heard (its first 40 ms: rms 5500 at the cue's volume). */
static bool make_clap(bust_sound *s)
{
	enum { RATE = BUST_UI_SOUND_RATE, FRAMES = RATE * 30 / 100, LOUD = RATE * 4 / 100 };
	f64 *const v = bust_alloc(FRAMES * sizeof *v);
	s16 *const pcm = bust_alloc(FRAMES * sizeof(s16));
	if (!pcm || !v) {
		bust_free(pcm); bust_free(v); return false;
	}
	f64 const f = 2.0 * sin(M_PI * 1500.0 / RATE), damp = 0.9;
	f64 low = 0.0, band = 0.0, sum = 0.0;
	for (int i = 0; i < FRAMES; i++) {
		f64 const t = (f64)i / RATE;
		int const snd_clap = t < 0.009 ? 0 : t < 0.018 ? 1 : 2;
		f64 const since = t - 0.009 * snd_clap, env = snd_clap < 2 ? exp(-since / 0.006) : exp(-since / 0.035);
		low += f * band;
		band += f * (white() - low - damp * band);
		v[i] = band * env;
		sum += i < LOUD ? v[i] * v[i] : 0.0;
	}
	f64 const gain = sum > 0.0 ? 5500.0 / sqrt(sum / LOUD) : 0.0;
	for (int i = 0; i < FRAMES; i++) {
		f64 const fade = i + 64 > FRAMES ? (f64)(FRAMES - i) / 64.0 : 1.0;
		pcm[i] = (s16)lrint(24000.0 * tanh(v[i] * gain * fade / 24000.0));
	}
	bust_free(v);
	memset(s, 0, sizeof *s);
	snprintf(s->name, sizeof s->name, "clap");
	s->pcm = pcm;
	s->frames = FRAMES;
	s->rate = RATE;
	s->loop_start = -1;
	s->src_kind = BUST_SOUND_PCM;
	return true;
}

/* The announcer bank's cues the engine makes without the disc's (JOCYUS_<l>.DFS entry 0; .claude/docs/mechanics/Cues.md): the
 * battle's non-voice cues as tones, the result lines 0x10..0x12 as jingles; the other voice lines are left to the files. */
static partial const heat[] = { { 0.000, 523, 1047, 0.40, 0.16 }, { 0.000, 659, 1319, 0.40, 0.14 }, { 0.000, 784, 1568, 0.40, 0.14 },
	{ 0.000, 1047, 2093, 0.25, 0.05 } };
static partial const miss[] = { { 0.000, 330, 300, 0.12, 0.30 }, { 0.000, 660, 600, 0.06, 0.06 }, { 0.160, 262, 220, 0.25, 0.30 },
	{ 0.160, 524, 440, 0.10, 0.06 } };
static partial const levelup[] = { { 0.000, 523, 523, 0.10, 0.22 }, { 0.090, 659, 659, 0.10, 0.22 }, { 0.180, 784, 784, 0.10, 0.22 },
	{ 0.270, 1047, 1047, 0.45, 0.26 }, { 0.270, 2093, 2093, 0.20, 0.05 } };
static partial const pause[] = { { 0.000, 880, 880, 0.06, 0.28 }, { 0.090, 659, 659, 0.12, 0.28 } };
static partial const win[] = { { 0.000, 523, 523, 0.12, 0.20 }, { 0.110, 659, 659, 0.12, 0.20 }, { 0.220, 784, 784, 0.12, 0.20 },
	{ 0.330, 1047, 1047, 0.60, 0.22 }, { 0.330, 659, 659, 0.60, 0.10 }, { 0.330, 784, 784, 0.60, 0.10 } };
static partial const lose[] = { { 0.000, 392, 392, 0.15, 0.22 }, { 0.150, 370, 370, 0.15, 0.22 }, { 0.300, 349, 349, 0.15, 0.22 },
	{ 0.450, 330, 320, 0.70, 0.24 } };
static partial const other[] = { { 0.000, 784, 784, 0.20, 0.20 }, { 0.000, 1175, 1175, 0.20, 0.10 } };
static partial const confirm2[] = { { 0.000, 784, 784, 0.050, 0.30 }, { 0.000, 1568, 1568, 0.030, 0.06 },
	{ 0.070, 1175, 1175, 0.080, 0.32 }, { 0.070, 2350, 2350, 0.040, 0.06 } };
static partial const back2[] = { { 0.000, 1175, 1175, 0.050, 0.26 }, { 0.000, 2350, 2350, 0.030, 0.05 },
	{ 0.070, 784, 784, 0.080, 0.28 }, { 0.070, 1568, 1568, 0.040, 0.05 } };
static partial const n0[] = { { 0, 523, 523, 0.08, 0.3 } }, n1[] = { { 0, 587, 587, 0.08, 0.3 } }, n2[] = { { 0, 659, 659, 0.08, 0.3 } },
	n3[] = { { 0, 784, 784, 0.08, 0.3 } }, n4[] = { { 0, 880, 880, 0.08, 0.3 } };

bool bust_ui_sound_unlock(bust_sound *const s)
{
	/* B5 E6 G#6, then B6 held with its octave and its third below: an E major chord no cue of the game's makes */
	static partial const unlock[] = { { 0.000, 988, 988, 0.060, 0.22 }, { 0.070, 1319, 1319, 0.060, 0.22 }, { 0.140, 1661, 1661, 0.060, 0.22 },
		{ 0.210, 1976, 1976, 0.300, 0.26 }, { 0.210, 1661, 1661, 0.260, 0.10 }, { 0.210, 1319, 1319, 0.260, 0.10 }, { 0.210, 3951, 3951, 0.090, 0.05 } };
	return make(s, "ra_unlock", 1.10, unlock, 7, 0, 0);
}

/* One clip from a file (a 16-bit FLAC or PCM WAVE), mixed to mono at its own rate. */
static bool from_file(bust_sound *const s, char const *path)
{
	s16 *st = NULL;
	u32 frames = 0, rate = 0;
	if (!bust_audio_file_decode(path, &st, &frames, &rate) || !frames) {
		bust_free(st); return false;
	}
	s16 *const mono = bust_alloc((size_t)frames * sizeof(s16));
	if (!mono) {
		bust_free(st); return false;
	}
	for (u32 k = 0; k < frames; k++) {
		mono[k] = (s16)(((s32)st[2 * k] + (s32)st[2 * k + 1]) / 2);
	}
	bust_free(st);
	memset(s, 0, sizeof *s);
	char const *const base = strrchr(path, '/');
	snprintf(s->name, sizeof s->name, "%.31s", base ? base + 1 : path);
	s->pcm = mono;
	s->frames = frames;
	s->rate = rate;
	s->loop_start = -1;
	s->src_kind = BUST_SOUND_PCM;
	return true;
}

bool bust_announcer_fallback_bank(bust_sound_bank *const b)
{
	memset(b, 0, sizeof *b);
	enum { GEN = 14, MAXF = 64 };
	struct { u16 cue; char const *name; f64 dur; partial const *p; int np; f64 na, nt; } def[GEN] = {
		{ 0x00, "scale_0", 0.20, n0, 1, 0, 0 }, { 0x01, "scale_1", 0.20, n1, 1, 0, 0 }, { 0x02, "scale_2", 0.20, n2, 1, 0, 0 },
		{ 0x03, "scale_3", 0.20, n3, 1, 0, 0 }, { 0x04, "scale_4", 0.20, n4, 1, 0, 0 },
		{ 0x0f, "heat", 1.00, heat, 4, 0.20, 0.15 },
		{ 0x10, "result_other", 0.50, other, 2, 0, 0 },
		{ 0x11, "result_ahead", 1.20, win, 6, 0, 0 },
		{ 0x12, "result_behind", 1.40, lose, 4, 0, 0 },
		{ 0x15, "miss", 0.60, miss, 4, 0, 0 },
		{ 0x1f, "menu_back", 0.30, back2, 4, 0, 0 },
		{ 0x20, "level_up", 1.00, levelup, 5, 0, 0 },
		{ 0x23, "pause", 0.40, pause, 2, 0, 0 },
		{ 0x24, "menu_confirm", 0.30, confirm2, 4, 0, 0 },
	};
	/* the files: data/sound_files.bdat [sounds: cue file volume] (a mod's first), relative to that table's directory */
	u16 fcue[MAXF];
	int fvol[MAXF], nf = 0;
	char (*const fpath)[1024] = bust_calloc(MAXF, sizeof *fpath);
	{
		char path[1200], err[300] = "";
		bust_engine_file("data/sound_files.bdat", path, sizeof path);
		bdat *const f = bdat_load(path, err, sizeof err);
		int const sec = f ? bdat_section(f, "sounds") : -1;
		int const nrows = sec >= 0 && bdat_columns(f, sec) == 3 && fpath ? bdat_rows(f, sec) : 0;
		for (int i = 0; i < nrows; i++) {
			if (nf >= MAXF) {
				break;
			}
			char num[16], file[512], vol[16];
			if (!bdat_row_text(f, sec, i, 0, num, sizeof num) || !bdat_row_text(f, sec, i, 1, file, sizeof file)) {
				continue;
			}
			bdat_row_text(f, sec, i, 2, vol, sizeof vol);
			char const *const slash = strrchr(path, '/');
			snprintf(fpath[nf], sizeof fpath[nf], "%.*s/%s", slash ? (int)(slash - path) : 1, slash ? path : ".", file);
			fcue[nf] = (u16)strtol(num, NULL, 0);
			fvol[nf] = vol[0] ? (int)strtol(vol, NULL, 0) : 100;
			nf++;
		}
		if (f) {
			bdat_free(f);
		}
	}
	int const cap = GEN + nf + 1;   /* and the clap */
	b->sounds = bust_calloc((size_t)cap, sizeof(bust_sound));
	b->cues = bust_calloc((size_t)cap, sizeof(bust_sound_cue));
	if (!b->sounds || !b->cues) {
		bust_free(fpath); bust_sound_bank_free(b); return false;
	}
	/* the files first: a cue the files give is not made */
	for (int i = 0; i < nf; i++) {
		if (!from_file(&b->sounds[b->count], fpath[i])) {
			bust_errorf("sound: %s is neither a 16-bit FLAC nor a 16-bit PCM WAVE\n", fpath[i]); continue;
		}
		b->cues[b->cue_count++] = (bust_sound_cue){ fcue[i], b->count, b->sounds[b->count].rate, fvol[i], 0, BUST_SOUND_GAIN_FULL, 64, 64 };
		b->count++;
	}
	bust_free(fpath);
	lcg = 0x2545f491u;
	for (int i = 0; i < GEN; i++) {
		bool given = false;
		for (int k = 0; k < b->cue_count; k++) {
			given |= b->cues[k].cue == def[i].cue;
		}
		if (given) {
			continue;
		}
		if (!make(&b->sounds[b->count], def[i].name, def[i].dur, def[i].p, def[i].np, def[i].na, def[i].nt)) {
			bust_sound_bank_free(b); return false;
		}
		b->cues[b->cue_count++] = (bust_sound_cue){ def[i].cue, b->count, BUST_UI_SOUND_RATE, 100, 0, BUST_SOUND_GAIN_FULL, 64, 64 };
		b->count++;
	}
	bool clap = false;
	for (int k = 0; k < b->cue_count; k++) {
		clap |= b->cues[k].cue == BUST_CUE_CLAP;
	}
	if (!clap) {
		if (!make_clap(&b->sounds[b->count])) {
			bust_sound_bank_free(b);
			return false;
		}
		b->cues[b->cue_count++] = (bust_sound_cue){ BUST_CUE_CLAP, b->count, BUST_UI_SOUND_RATE, 127, 0, BUST_SOUND_GAIN_FULL, 64, 64 };
		b->count++;
	}
	return true;
}
