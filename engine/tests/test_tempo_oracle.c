/* test_tempo_oracle.c — the music's beat against the chart's tempo, absolute.
 *
 * With the raw XA sectors the song's beat is the chart's M/N tempo (the tick
 * is exactly 20 ms); decoded from the ISO's 16-of-18-group logical sectors it
 * runs 1.125x fast. For each stage the onset envelope of the first 60 s of
 * its song is autocorrelated at the chart's beat period scaled by a factor
 * r (at the beat, 2-beat and bar level), and the best r must be 1.00 +- 0.02.
 *
 * Skipped when the disc tree's XA files are not raw
 * (tools/formats/xa_raw_extract.py makes them).
 */
#include <math.h>
#include <stdio.h>

#include "../src/format/music.h"
#include "../src/game/beat.h"
#include "../src/game/chart.h"
#include "../src/script/content.h"
#include "../src/util/bust_a_groove.h"
#define _USE_MATH_DEFINES
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

enum { SECONDS = 60, NFFT = 1024, HOP = 256, BINS = 128 };

/* The onset envelope: the positive spectral flux of the low BINS bins. */
static u32 onset_envelope(f64 const *const mono, u32 const n, f64 *const env)
{
	static double re[NFFT], im[NFFT], wr[NFFT], wi[NFFT];
	for (int i = 0; i < NFFT; i++) {
		double const a = -2.0 * M_PI * i / NFFT;
		wr[i] = cos(a);
		wi[i] = sin(a);
	}
	u32 const frames = n > NFFT ? (n - NFFT) / HOP : 0;
	static double prev[BINS];
	for (int b = 0; b < BINS; b++) {
		prev[b] = 0;
	}
	for (u32 k = 0; k < frames; k++) {
		for (int t = 0; t < NFFT; t++) {
			double const w = 0.5 - 0.5 * cos(2.0 * M_PI * t / (NFFT - 1));
			re[t] = mono[(size_t)k * HOP + t] * w;
			im[t] = 0.0;
		}
		for (int i = 1, j = 0; i < NFFT; i++) {
			int bit = NFFT >> 1;
			while (j & bit) {
				j ^= bit;
				bit >>= 1;
			}
			j ^= bit;
			if (i < j) {
				double const tr = re[i]; re[i] = re[j]; re[j] = tr;
				double const ti = im[i]; im[i] = im[j]; im[j] = ti;
			}
		}
		for (int len = 2; len <= NFFT; len <<= 1) {
			int const step = NFFT / len;
			for (int i = 0; i < NFFT; i += len) {
				for (int j = 0; j < len / 2; j++) {
					double const ur = wr[j * step], ui = wi[j * step];
					int a = i + j, b = a + len / 2;
					double const xr = re[b] * ur - im[b] * ui;
					double const xi = re[b] * ui + im[b] * ur;
					re[b] = re[a] - xr; im[b] = im[a] - xi;
					re[a] += xr;        im[a] += xi;
				}
			}
		}
		double s = 0;
		for (int b = 0; b < BINS; b++) {
			double const mag = log1p(sqrt(re[b] * re[b] + im[b] * im[b]));
			if (k > 0 && mag > prev[b]) {
				s += mag - prev[b];
			}
			prev[b] = mag;
		}
		env[k] = s;
	}
	return frames;
}

/* The autocorrelation at a (fractional) lag, normalised, peak over +-1. */
static double ac_at(f64 const *const env, u32 const frames, double const lag)
{
	int const l0 = (int)floor(lag + 0.5);
	double best = 0;
	for (int l = l0 - 1; l <= l0 + 1; l++) {
		if (l < 1 || (u32)l >= frames) {
			continue;
		}
		double s = 0;
		for (u32 q = (u32)l; q < frames; q++) {
			s += env[q] * env[q - l];
		}
		if (s > best) {
			best = s;
		}
	}
	return best;
}

int main(int const argc, char **const argv)
{
	{
		/* the charts and the stages are content scripts (CONTENT.md) */
		bust_assets *const ca = bust_assets_open(argc > 1 ? argv[1] : ".");
		if (!ca || !bust_content_ensure_default(ca)) {
			printf("no disc or content; skipped\nOK\n"); return 0;
		}
	}
	char const *const disc = argc > 1 ? argv[1] : ".";
	bust_music *const m = bust_music_create(disc);
	if (!m) {
		printf("no music player\n"); return 1;
	}
	if (!bust_music_play(m, 0) || !bust_music_is_raw(m)) {
		printf("the XA files are not raw (or absent); the tempo oracle is skipped\n");
		bust_music_destroy(m);
		return 0;
	}

	enum { N = 37800 * SECONDS };
	s16 *pcm = bust_alloc((size_t)N * 2 * sizeof(s16));
	f64 *mono = bust_alloc((size_t)N * sizeof(f64));
	f64 *env = bust_alloc((size_t)(N / HOP + 1) * sizeof(f64));
	if (!pcm || !mono || !env) {
		printf("no memory\n"); return 1;
	}

	for (int st = 0; st < BUST_STAGE_COUNT; st++) {
		if (!bust_music_play(m, bust_chart_music_channel(st))) {
			CHECK(false, "stage %d's song plays", st);
			continue;
		}
		u32 got = 0;
		while (got < N) {
			u32 chunk = N - got > 4096 ? 4096 : N - got;
			u32 const n = bust_music_read(m, pcm + got * 2, chunk);
			if (!n) {
				break;
			}
			got += n;
		}
		for (u32 k = 0; k < got; k++) {
			mono[k] = 0.5 * (pcm[k * 2] + pcm[k * 2 + 1]);
		}
		u32 const frames = onset_envelope(mono, got, env);

		double const fps = (double)BUST_XA_RATE_37800 / HOP;
		double const beat = bust_chart_ticks_per_beat(st) / (double)BUST_TICKS_PER_SECOND;
		double best_s = -1, best_r = 0;
		for (int ri = 0; ri <= 200; ri++) {
			double const r = 0.85 + 0.002 * ri;
			double s = 0;
			for (int k = 1; k <= 4; k *= 2) {
				s += ac_at(env, frames, fps * beat * k / r);
			}
			if (s > best_s) {
				best_s = s; best_r = r;
			}
		}
		printf("  stage %2d: the song's beat is the chart's x %.3f\n", st, best_r);
		CHECK(fabs(best_r - 1.0) < 0.02,
			"stage %d's beat is the chart's tempo (r = %.3f)", st, best_r);
	}
	bust_free(pcm);
	bust_free(mono);
	bust_free(env);
	bust_music_destroy(m);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
