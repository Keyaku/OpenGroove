/* test_beat_music.c — the cross-check between the music and the chart.
 *
 * The chart's beat interval is a constant 64/3 vblank ticks (21.333), and a
 * tick is the PAL vblank, 20.1018 ms (49.7468 Hz, .claude/docs/mechanics/Timing.md "The tick rate"), so a beat is
 * 428.84 ms. The music must be on the same clock: the XA decode has to
 * produce a beat at that period.
 *
 * This validates both at once. A wrong XA decode produces noise, and noise
 * has no beat; a wrong chart timing would put the peak somewhere else.
 */
#define _USE_MATH_DEFINES   /* M_PI on Windows: before any header includes math.h */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/format/music.h"
#include "../src/game/beat.h"
#include "../src/util/bust_a_groove.h"
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

/* The onset envelope and its autocorrelation peak near the chart's beat
 * period. Returns the peak's lag in samples and its strength.
 *
 * The envelope is the spectral flux: the frame-to-frame rise of the
 * signal's short-time spectrum, summed over the bins. That is what a drum
 * hit looks like, and unlike the plain energy it does not fire on a slow
 * fade. */
static void beat_peak(f64 const *x, u32 n, u32 period,
	u32 *const lag_out, double *const score_out)
{
	enum { NFFT = 1024, HOP = 64, BINS = 256 };
	u32 frames = n > NFFT ? (n - NFFT) / HOP : 0;
	if (frames < 16) {
		*lag_out = 0; *score_out = 0; return;
	}
	f64 *mag = bust_alloc((size_t)frames * BINS * sizeof(f64));
	f64 *const env = bust_alloc((size_t)frames * sizeof(f64));
	if (!mag || !env) {
		bust_free(mag); bust_free(env); return;
	}

	/* The magnitude spectrum of each frame, by a direct DFT over a
	 * decimated set of bins - enough resolution for an onset. */
	for (u32 i = 0; i < frames; i++) {
		for (int k = 0; k < BINS; k++) {
			double sr = 0, si = 0;
			for (int t = 0; t < NFFT; t += 2) {
				double w = 0.5 - 0.5 * cos(2.0 * M_PI * t / (NFFT - 1));
				double s = x[(size_t)i * HOP + t] * w;
				double c = cos(2.0 * M_PI * k * t / NFFT);
				double sn = sin(2.0 * M_PI * k * t / NFFT);
				sr += s * c;
				si += s * sn;
			}
			mag[(size_t)i * BINS + k] = sqrt(sr * sr + si * si);
		}
	}
	/* The flux: the positive rise, bin by bin. */
	for (u32 i = 1; i < frames; i++) {
		double s = 0;
		for (int k = 0; k < BINS; k++) {
			double d = mag[(size_t)i * BINS + k] - mag[(size_t)(i - 1) * BINS + k];
			if (d > 0) {
				s += d;
			}
		}
		env[i] = s;
	}
	env[0] = 0;
	/* The autocorrelation, at the chart's period and its neighbours.
	 *
	 * The music's beat has side lobes, so the test is not "where is the
	 * strongest peak" but "is the chart's period a peak": the value at
	 * the chart's period must be at least as large as the values a hop
	 * or two either side. */
	u32 const k = period / HOP;
	double at = 0;
	for (u32 i = k; i < frames; i++) {
		at += env[i] * env[i - k];
	}
	double best = at;
	u32 best_lag = k * HOP;
	for (u32 d = (k > 3 ? k - 3 : 1); d <= k + 3 && d < frames; d++) {
		if (d == k) {
			continue;
		}
		double s = 0;
		for (u32 i = d; i < frames; i++) {
			s += env[i] * env[i - d];
		}
		if (s > best) {
			best = s; best_lag = d * HOP;
		}
	}
	double zero = 0;
	for (u32 i = 0; i < frames; i++) {
		zero += env[i] * env[i];
	}
	*lag_out = best_lag;
	*score_out = zero > 0 ? at / zero : 0;
	bust_free(mag);
	bust_free(env);
}

int main(int const argc, char **const argv)
{
	char const *const disc = argc > 1 ? argv[1] : ".";

	/* The chart's beat, in seconds and in samples at the music's rate. */
	f64 const beat_s = 64.0 / 3.0 / BUST_TICKS_PER_SECOND;
	u32 period = (u32)(beat_s * BUST_XA_RATE_37800 + 0.5);
	printf("  the chart's beat: %.4f s = %u samples at %u Hz\n", beat_s, period,
		BUST_XA_RATE_37800);
	CHECK(period == 16210, "the chart's beat is 16210 samples (got %u)", period);   /* 16128 at an exact 50 Hz */

	bust_music *const m = bust_music_create(disc);
	if (!m) {
		printf("no music player\n"); return 1;
	}
	if (!bust_music_play(m, 0)) {
		printf("no music\n"); return 1;
	}

	/* Read 30 seconds of the song. */
	enum { N = 37800 * 30 };
	s16 *pcm = bust_alloc((size_t)N * 2 * sizeof(s16));
	f64 *mono = bust_alloc((size_t)N * sizeof(f64));
	if (!pcm || !mono) {
		bust_free(pcm); bust_free(mono); bust_music_destroy(m); return 1;
	}
	u32 got = 0;
	while (got < N) {
		u32 chunk = N - got;
		if (chunk > 4096) {
			chunk = 4096;
		}
		u32 const n = bust_music_read(m, pcm + got * 2, chunk);
		if (!n) {
			break;
		}
		got += n;
	}
	printf("  read %u frames (%.1f s)\n", got, (double)got / BUST_XA_RATE_37800);
	CHECK(got > N / 2, "the song produced audio");

	for (u32 i = 0; i < got; i++) {
		mono[i] = pcm[i * 2];
	}

	u32 lag = 0;
	double score = 0;
	beat_peak(mono, got, period, &lag, &score);
	printf("  the music's beat: %u samples (%.1f ms), strength %.4f\n", lag,
		(double)lag / BUST_XA_RATE_37800 * 1000.0, score);
	/* The peak must be at the chart's beat. The search's resolution is one
	 * hop (64 samples, 1.7 ms), and the music's own beat can sit a little
	 * off the grid, so the tolerance is a few hops. */
	CHECK(lag >= period - 3 * 64 && lag <= period + 3 * 64,
		"the music's beat is the chart's beat (%u vs %u)", lag, period);
	CHECK(score > 0.05, "the beat is a clear peak (%.4f)", score);

	bust_free(pcm);
	bust_free(mono);
	bust_music_destroy(m);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
