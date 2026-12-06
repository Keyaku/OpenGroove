/* chart_song.c — see chart_song.h. */
#include "chart_song.h"

#include <math.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* the four-bar loop's roots (A minor: A F C G), MIDI note numbers an octave above the bass */
static int const ROOT[4] = { 45, 41, 48, 43 };
static int const CHORD[4][3] = { { 57, 60, 64 }, { 53, 57, 60 }, { 55, 60, 64 }, { 55, 59, 62 } };

static f64 hz(int const note) { return 440.0 * pow(2.0, (note - 69) / 12.0); }

typedef struct { f32 *l, *r; u32 n, rate; u32 rng; } mixbuf;

static f64 rnd(mixbuf *const b) { b->rng = b->rng * 1664525u + 1013904223u; return (f64)(b->rng >> 8) / (f64)(1u << 23) - 1.0; }

static void add(mixbuf *const b, u32 i, f64 v, f64 const pan)
{
	if (i >= b->n) {
		return;
	}
	b->l[i] += (f32)(v * (1.0 - pan));
	b->r[i] += (f32)(v * (1.0 + pan));
}

/* a kick: a sine dropping from 150 to 45 Hz, 0.3 s */
static void kick(mixbuf *const b, f64 const t, f64 const amp)
{
	u32 const s = (u32)(t * b->rate), n = (u32)(0.32 * b->rate);
	f64 ph = 0;
	for (u32 k = 0; k < n; k++) {
		f64 const u = (f64)k / b->rate;
		ph += 2.0 * M_PI * (45.0 + 105.0 * exp(-u / 0.035)) / b->rate;
		add(b, s + k, amp * sin(ph) * exp(-u / 0.09) * (u < 0.002 ? u / 0.002 : 1.0), 0);
	}
}

/* noise through a one-pole high pass: a hat (short, bright) or a clap (three bursts and a tail) */
static void noise(mixbuf *const b, f64 const t, f64 const dur, f64 const tau, f64 const amp, f64 const hp, f64 const pan, int const bursts)
{
	u32 const s = (u32)(t * b->rate), n = (u32)(dur * b->rate);
	f64 prev = 0, y = 0;
	for (u32 k = 0; k < n; k++) {
		f64 const u = (f64)k / b->rate, x = rnd(b);
		y = hp * (y + x - prev);
		prev = x;
		f64 env = exp(-u / tau);
		if (bursts > 1) {   /* the clap's flams 10 ms apart */
			f64 const w = fmod(u, 0.010);
			env = u < 0.010 * bursts ? exp(-w / 0.003) : exp(-(u - 0.010 * bursts) / tau);
		}
		add(b, s + k, amp * y * env, pan);
	}
}

/* a plucked tone: a few odd harmonics (a soft square), an exponential decay */
static void pluck(mixbuf *const b, f64 const t, f64 const f, f64 const dur, f64 const tau, f64 const amp, f64 const pan)
{
	u32 const s = (u32)(t * b->rate), n = (u32)(dur * b->rate);
	for (u32 k = 0; k < n; k++) {
		f64 const u = (f64)k / b->rate, ph = 2.0 * M_PI * f * u;
		f64 const v = sin(ph) + sin(3 * ph) / 3.0 * exp(-u / (tau * 0.5)) + sin(5 * ph) / 6.0 * exp(-u / (tau * 0.25));
		add(b, s + k, amp * v * exp(-u / tau) * (u < 0.004 ? u / 0.004 : 1.0), pan);
	}
}

/* a pad chord: detuned sines with a slow swell and release over `dur` */
static void pad(mixbuf *const b, f64 const t, int const *const notes, int const nn, f64 const dur, f64 const amp)
{
	u32 const s = (u32)(t * b->rate), n = (u32)(dur * b->rate);
	for (u32 k = 0; k < n; k++) {
		f64 const u = (f64)k / b->rate;
		f64 const env = fmin(1.0, u / 0.4) * fmin(1.0, (dur - u) / 0.4);
		f64 v = 0;
		for (int q = 0; q < nn; q++) {
			f64 const f = hz(notes[q]);
			v += sin(2.0 * M_PI * f * 1.003 * u) + sin(2.0 * M_PI * f * 0.997 * u);
		}
		add(b, s + k, amp * env * v / (2.0 * nn), 0);
	}
}

s16 *bust_chart_song_make(bust_chart_def const *const c, f64 const tick_hz, u32 const rate, u32 *const frames)
{
	if (!c || c->beats <= 0 || c->total_ticks <= 0 || tick_hz <= 0) {
		return NULL;
	}
	f64 const beat = (f64)c->total_ticks / c->beats / tick_hz, t0 = c->start_tick / tick_hz;
	f64 const len = t0 + c->beats * beat + 3.0;
	mixbuf b;
	memset(&b, 0, sizeof b);
	b.rate = rate;
	b.n = (u32)(len * rate);
	b.rng = 0x9e3779b9u;
	b.l = bust_calloc(b.n, sizeof *b.l);
	b.r = bust_calloc(b.n, sizeof *b.r);
	if (!b.l || !b.r) {
		bust_free(b.l); bust_free(b.r); return NULL;
	}
	/* the count-in: four sticks on the beats before the first */
	for (int k = -4; k < 0; k++) {
		if (t0 + k * beat >= 0) {
			noise(&b, t0 + k * beat, 0.05, 0.012, 0.35, 0.35, 0, 1);
		}
	}
	if (t0 > 0.5) {
		pad(&b, 0, CHORD[0], 3, fmin(t0, 8.0), 0.10);   /* the intro's swell */
	}
	for (int k = 0; k < c->beats; k++) {
		f64 const t = t0 + k * beat;
		int const bar = k / 4, chord = bar % 4, in_bar = k % 4;
		f64 const build = fmin(1.0, (f64)k / c->beats * 2.0);   /* the song's build: 0 -> 1 by its half */
		kick(&b, t, 0.85);
		if (in_bar == 1 || in_bar == 3) {
			noise(&b, t, 0.25, 0.08, 0.30, 0.6, 0.1, 3);
		}
		noise(&b, t + beat / 2, 0.06, 0.018, 0.16, 0.9, -0.3, 1);   /* the off-beat hat */
		if (build > 0.4) {
			noise(&b, t + beat / 4, 0.04, 0.012, 0.07, 0.95, 0.3, 1); noise(&b, t + 3 * beat / 4, 0.04, 0.012, 0.07, 0.95, 0.3, 1);
		}
		/* the bass: the root on the beat, its octave on the off-beat */
		pluck(&b, t, hz(ROOT[chord] - 12), beat * 0.9, 0.22, 0.30, 0);
		pluck(&b, t + beat / 2, hz(ROOT[chord]), beat * 0.45, 0.10, 0.18, 0);
		if (in_bar == 0) {
			pad(&b, t, CHORD[chord], 3, beat * 4, 0.08 + 0.04 * build);
		}
		if (build >= 1.0) {   /* the arpeggio: the chord's notes up an octave on the sixteenths */
			for (int q = 0; q < 4; q++) {
				pluck(&b, t + q * beat / 4, hz(CHORD[chord][q % 3] + 12), beat / 4, 0.06, 0.07, q % 2 ? 0.4 : -0.4);
			}
		}
	}
	/* to 16 bits through a soft clip */
	s16 *const out = bust_alloc((size_t)b.n * 4);
	for (u32 i = 0; out && i < b.n; i++) {
		out[2 * i] = (s16)lrint(tanh(b.l[i] * 0.9) * 26000.0);
		out[2 * i + 1] = (s16)lrint(tanh(b.r[i] * 0.9) * 26000.0);
	}
	bust_free(b.l);
	bust_free(b.r);
	if (out) {
		*frames = b.n;
	}
	return out;
}
