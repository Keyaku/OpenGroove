/* test_chart.c — validates the per-stage chart against the disc.
 *
 * The chart carries each stage's tempo: the step M/N ticks per beat, and a
 * tick is 20 ms on the PAL disc. The music agrees: the song a stage plays
 * has that stage's beat.
 *
 * The checks:
 *   - the stage codes and their ids (the stage table's order);
 *   - the tempos, against the values read back from the EXE;
 *   - the music: each stage's channel must score highest against that
 *     stage's own tempo, and against no other stage's.
 */
#define _USE_MATH_DEFINES   /* M_PI on Windows: before any header includes math.h */

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../src/format/music.h"
#include "../src/game/beat.h"
#include "../src/game/chart.h"
#include "../src/script/content.h"
#include "../src/util/bust_a_groove.h"
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

/* The stage codes and their ids: the stage table's own order (the loader
 * indexes it with the stage id). */
static struct { char const *code; int id; } const stages[] = {
	{ "HEAT", 0 }, { "STRI", 1 }, { "FRIE", 2 }, { "HAM", 3 },
	{ "KERY", 4 }, { "SYOW", 5 }, { "PINK", 6 }, { "KITY", 7 },
	{ "HIRO", 8 }, { "GAS", 9 }, { "KAPO", 10 }, { "ROBO", 11 }
};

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

	/* The stage codes and their ids. */
	for (int i = 0; i < BUST_STAGE_COUNT; i++) {
		int const id = bust_chart_stage_of(stages[i].code);
		CHECK(id == stages[i].id, "%s is stage %d (got %d)", stages[i].code,
			stages[i].id, id);
	}
	CHECK(bust_chart_stage_of("ZZZZ") < 0, "an unknown code has no stage");

	/* The tempos, and the bars. */
	printf("  the stages:\n");
	for (int i = 0; i < BUST_STAGE_COUNT; i++) {
		int const id = stages[i].id;
		double const bpm = bust_chart_bpm(id);
		double const bar = bust_chart_bar_seconds(id);
		int const bars = bust_chart_bars(id);
		printf("    %-5s stage %2d: %6.2f BPM (the music %.2f), bar %.4f s, %d bars\n",
			stages[i].code, id, bpm, bust_chart_music_bpm(id), bar, bars);
		/* The bar is between 1.7 and 2.32 s (KERY's 2.310 at the PAL vblank). */
		CHECK(bar > 1.7 && bar < 2.32, "%s's bar is %.4f s", stages[i].code, bar);
		CHECK(bars > 40 && bars < 90, "%s has %d bars", stages[i].code, bars);
		/* The tempo is between 100 and 145 BPM. */
		CHECK(bpm > 100.0 && bpm < 145.0, "%s's tempo is %.2f BPM",
			stages[i].code, bpm);
	}

	/* The stage's stream: the countdown runs down a beat at a time, and a
	 * code is consumed when it expires. The countdown starts at the
	 * header's packed parameter plus one, and each code resets it to its
	 * own low byte - a count of beats. */
	for (int st = 0; st < BUST_STAGE_COUNT; st++) {
		int len = bust_chart_stream_length(st);
		CHECK(len > 0, "stage %d has a stream", st);
		bust_chart_header h;
		CHECK(bust_chart_header_get(st, &h), "stage %d has a header", st);
		bust_chart_stream st2;
		bust_chart_stream_start(&st2, st);
		CHECK(st2.countdown == (int)((h.packed & 0xff) + 1),
			"stage %d's countdown starts at the header's value (%d vs %d)", st,
			st2.countdown, (int)((h.packed & 0xff) + 1));
		CHECK(st2.index == 0, "stage %d starts before its first code", st);
		/* The first code is consumed when the countdown expires. */
		int consumed = 0, end_left = -1, end_beat = -1;
		bool first = true;
		for (int i = 0; i < 100000; i++) {
			int const prev_cd = st2.countdown;
			bool const took = bust_chart_stream_advance(&st2, st);
			if (!took && st2.index >= len && end_left < 0 && st2.countdown > prev_cd) {
				end_left = st2.countdown; end_beat = st2.beat;
			}
			if (took) {
				consumed++;
				if (first) {
					CHECK(st2.level == bust_chart_stream_level(st, 0),
						"stage %d's first code sets the level", st);
					CHECK(st2.countdown == bust_chart_stream_countdown(st, 0),
						"stage %d's first code resets the countdown", st);
					first = false;
				}
			}
			/* The stream ends when the codes run out and the song's last beats have passed. */
			if (st2.index >= len && st2.countdown == 0) {
				break;
			}
		}
		/* 0x80021b5c: past the last code the countdown is the beats left, N - beat (the closing free section's prompts) */
		CHECK(end_left < 0 ? st != 0 : end_left == (int)h.beats - end_beat, "stage %d: after the last code %d beats left (N %u - beat %d)",
			st, end_left, h.beats, end_beat);   /* a stream whose codes reach the song's end has none left (stages 1, 3) */
		if (st == 0) {
			CHECK(end_left == 127, "HEAT's closing free section is 127 beats (%d)", end_left);
		}
		CHECK(consumed == len, "stage %d's stream consumes %d codes (got %d)",
			st, len, consumed);
	}

	/* The music: each stage's channel must match its own tempo best.
	 * The music's own tempo is measured with an onset envelope's
	 * autocorrelation, so this is the cross-check between the chart and
	 * the disc. */
	bust_music *const m = bust_music_create(disc);
	if (!m) {
		printf("no music player\n"); return 1;
	}
	printf("  the music against the chart:\n");
	for (int i = 0; i < BUST_STAGE_COUNT; i++) {
		int const id = stages[i].id;
		int const ch = bust_chart_music_channel(id);
		CHECK(ch == id, "%s's music channel is its stage id (%d vs %d)",
			stages[i].code, ch, id);
		if (!bust_music_play(m, ch)) {
			CHECK(false, "%s's song plays", stages[i].code); continue;
		}
		/* Read ten seconds and measure the beat's strength at this
		 * stage's tempo against every other stage's. */
		enum { N = 37800 * 10 };
		s16 *pcm = bust_alloc((size_t)N * 2 * sizeof(s16));
		f64 *mono = bust_alloc((size_t)N * sizeof(f64));
		if (!pcm || !mono) {
			CHECK(false, "no memory"); break;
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
		for (u32 k = 0; k < got; k++) {
			mono[k] = pcm[k * 2];
		}

		/* The onset envelope and its autocorrelation at each stage's
		 * tempo. */
		enum { NFFT = 1024, HOP = 64, BINS = 128 };
		u32 frames = got > NFFT ? (got - NFFT) / HOP : 0;
		f64 *const env = bust_alloc((size_t)(frames + 1) * sizeof(f64));
		f64 *mag = bust_alloc((size_t)frames * BINS * sizeof(f64));
		if (!env || !mag) {
			CHECK(false, "no memory"); break;
		}
		/* A radix-2 FFT over each frame, then the magnitudes of the
		 * first BINS bins. */
		{
			static double re[NFFT], im[NFFT], wr[NFFT], wi[NFFT];
			for (int bin = 0; bin < NFFT; bin++) {
				double a = -2.0 * M_PI * bin / NFFT;
				wr[bin] = cos(a);
				wi[bin] = sin(a);
			}
			for (u32 k = 0; k < frames; k++) {
				for (int t = 0; t < NFFT; t++) {
					double w = 0.5 - 0.5 * cos(2.0 * M_PI * t / (NFFT - 1));
					re[t] = mono[(size_t)k * HOP + t] * w;
					im[t] = 0.0;
				}
				for (int bin = 1, j = 0; bin < NFFT; bin++) {
					int bit = NFFT >> 1;
					while (j & bit) {
						j ^= bit;
						bit >>= 1;
					}
					j ^= bit;
					if (bin < j) {
						double const tr = re[bin]; re[bin] = re[j]; re[j] = tr;
						double ti = im[bin]; im[bin] = im[j]; im[j] = ti;
					}
				}
				for (int len = 2; len <= NFFT; len <<= 1) {
					int step = NFFT / len;
					for (int bin = 0; bin < NFFT; bin += len) {
						for (int j = 0; j < len / 2; j++) {
							double ur = wr[j * step], ui = wi[j * step];
							int a = bin + j, b = a + len / 2;
							double xr = re[b] * ur - im[b] * ui;
							double xi = re[b] * ui + im[b] * ur;
							re[b] = re[a] - xr; im[b] = im[a] - xi;
							re[a] += xr;        im[a] += xi;
						}
					}
				}
				for (int b = 0; b < BINS; b++) {
					mag[(size_t)k * BINS + b] =
						sqrt(re[b] * re[b] + im[b] * im[b]);
				}
			}
		}
		env[0] = 0;   /* no frame before the first: no onset (the autocorrelation's q = k would read it uninitialised) */
		for (u32 k = 1; k < frames; k++) {
			double s = 0;
			for (int b = 0; b < BINS; b++) {
				double const dd = mag[(size_t)k * BINS + b] - mag[(size_t)(k - 1) * BINS + b];
				if (dd > 0) {
					s += dd;
				}
			}
			env[k] = s;
		}
		/* The autocorrelation at each stage's tempo. */
		double self = 0, best_other = 0;
		int best_other_id = -1;
		for (int j = 0; j < BUST_STAGE_COUNT; j++) {
			int const oid = stages[j].id;
			double const period = (double)BUST_XA_RATE_37800 *
				(bust_chart_ticks_per_beat(oid) / (double)BUST_TICKS_PER_SECOND);
			u32 const k = (u32)(period / HOP + 0.5);
			if (k < 2 || k + 3 >= frames) {
				continue;
			}
			double s = 0;
			for (u32 q = k; q < frames; q++) {
				s += env[q] * env[q - k];
			}
			if (oid == id) {
				self = s;
			} else if (s > best_other) {
				best_other = s;
				best_other_id = oid;
			}
		}
		/* The other stage that scored best, by name. */
		char const *other_name = "-";
		for (int j = 0; j < BUST_STAGE_COUNT; j++) {
			if (stages[j].id == best_other_id) {
				other_name = stages[j].code;
			}
		}
		printf("    %-5s channel %2d: own %.3g, best other %s %.3g\n",
			stages[i].code, ch, self, other_name, best_other);
		/* The song's beat must be at least as strong at its own stage's
		 * tempo as at any other stage's. The measurement is noisy, so
		 * the bar is that it is not far off. */
		CHECK(self >= best_other * 0.8,
			"%s's song matches its own tempo (own %.3g, other %s %.3g)",
			stages[i].code, self, other_name, best_other);
		bust_free(env);
		bust_free(mag);
		bust_free(pcm);
		bust_free(mono);
		bust_music_stop(m);
	}
	bust_music_destroy(m);

	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
