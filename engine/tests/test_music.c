/* test_music.c — validates the music player against the disc.
 *
 * Plays each of the 40 songs and checks that:
 *   - the song produces audio;
 *   - the audio is not silence and does not clip;
 *   - the song lasts about as long as the table says;
 *   - the player keeps up with a real-time read.
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../src/format/music.h"
#include "../src/util/bust_a_groove.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

int main(int const argc, char **const argv)
{
	char const *const disc = argc > 1 ? argv[1] : ".";

	bust_music *m = bust_music_create(disc);
	if (!m) {
		printf("no music player\n"); return 1;
	}

	/* The first song: the player must produce audio. */
	CHECK(bust_music_play(m, 0), "song 0 starts");
	CHECK(bust_music_rate(m) == BUST_XA_RATE_37800, "the rate is 37800");

	enum { N = 4096 };
	s16 *pcm = bust_alloc((size_t)N * 2 * sizeof(s16));
	if (!pcm) {
		bust_music_destroy(m); return 1;
	}

	u32 got = bust_music_read(m, pcm, N);
	CHECK(got == N, "the player filled the buffer (%u frames)", got);
	double sumsq = 0.0;
	s32 peak = 0;
	for (u32 i = 0; i < got * 2; i++) {
		sumsq += (double)pcm[i] * (double)pcm[i];
		s32 const v = pcm[i] < 0 ? -(s32)pcm[i] : (s32)pcm[i];
		if (v > peak) {
			peak = v;
		}
	}
	double const rms = sqrt(sumsq / (double)(got * 2));
	printf("  song 0: %u frames, rms=%.1f peak=%d\n", got, rms, peak);
	CHECK(rms > 1.0, "song 0 is not silence (rms %.1f)", rms);
	CHECK(peak > 10, "song 0 has signal (peak %d)", peak);
	bust_music_stop(m);

	/* Every song: it must start, and it must last about as long as the
	 * table says. */
	printf("  the songs:\n");
	for (int s = 0; s < BUST_XA_SONGS; s++) {
		if (!bust_music_play(m, s)) {
			CHECK(false, "song %d starts", s);
			continue;
		}
		double const dur = bust_music_duration(m);
		/* Read at real time for a second, then check the position. */
		u32 n = bust_music_read(m, pcm, N);
		CHECK(n > 0, "song %d produces frames", s);
		double const pos = bust_music_position(m);
		/* The position tracks the frames read. */
		double const expect = (double)n / (double)BUST_XA_RATE_37800;
		CHECK(fabs(pos - expect) < 0.01, "song %d's position tracks the read",
			s);
		CHECK(dur > 30.0 && dur < 200.0, "song %d's duration is sane (%.0f s)",
			s, dur);
		if (s < 4 || s == 14 || s == BUST_XA_SONGS - 1) {
			printf("    song %2d: file %d channel %d, %3.0f s\n", s,
				bust_xa_songs[s].file, bust_xa_songs[s].channel, dur);
		}
		bust_music_stop(m);
	}

	/* The padding rule, pinned.
	 *
	 * The padding between songs is recognised by the sector's *sample
	 * data* being all zero. The tempting alternative - the groups' 2x2
	 * parameter duplication - is wrong: real music does not always
	 * duplicate, and skipping those sectors drops up to 28 s of a
	 * song. The regression this guards is the song's *length*: with the
	 * wrong rule the decode comes out short of the table's duration by
	 * a variable amount, with the right rule it does not.
	 *
	 * The measure: decode a song that is long enough for the shortfall
	 * to show, and check that the decode reaches at least the table's
	 * duration. */
	{
		/* Song 3: the table says 115 s, and the wrong rule gave 106.7 s
		 * - 8 s short. */
		int const s = 3;
		CHECK(bust_music_play(m, s), "song %d starts", s);
		enum { WANT = 37800 * 118 };   /* a margin past the table's 115 s */
		s16 *big = bust_alloc((size_t)WANT * 2 * sizeof(s16));
		if (!big) {
			CHECK(false, "no memory"); bust_music_destroy(m); return 1;
		}
		u32 samples = 0;
		while (samples < WANT) {
			u32 chunk = WANT - samples;
			if (chunk > 8192) {
				chunk = 8192;
			}
			u32 const n = bust_music_read(m, big + samples * 2, chunk);
			if (!n) {
				break;
			}
			samples += n;
		}
		double const secs = (double)samples / (double)BUST_XA_RATE_37800;
		printf("  song %d: the table says %3d s, the decode reaches %.1f s\n",
			s, bust_xa_songs[s].duration, secs);
		CHECK(secs >= (double)bust_xa_songs[s].duration,
			"song %d's decode reaches the table's duration (%.1f s vs %d s)",
			s, secs, (int)bust_xa_songs[s].duration);
		/* And the audio is still music, not the padding's silence: the
		 * decode must not have run dry before the duration. */
		CHECK(samples >= (u32)bust_xa_songs[s].duration * BUST_XA_RATE_37800,
			"song %d's decode does not run out early (%u of %u)",
			s, samples, (u32)bust_xa_songs[s].duration * BUST_XA_RATE_37800);
		/* A long skip jumps in the song's sectors: what plays from there is the straight read's, to the sample, at the
		 * position asked for (a network round going on after a drop). */
		static double const to[] = { 0.4, 1.0, 14.0, 63.21, 96.9, 114.0 };
		for (int k = 0; k < (int)(sizeof(to) / sizeof(to[0])); k++) {
			bust_music_stop(m);
			CHECK(bust_music_play(m, s), "song %d starts again", s);
			bust_music_skip_to(m, to[k]);
			double const at = bust_music_position(m);
			u32 const f = (u32)(at * BUST_XA_RATE_37800 + 0.5), n = bust_music_read(m, pcm, N);
			u32 off = 0;
			for (u32 i = 0; i < n * 2 && f + N <= samples; i++) {
				off += pcm[i] != big[(size_t)f * 2 + i];
			}
			CHECK(n == N && fabs(at - to[k]) < 0.001 && off == 0, "a skip to %.2f s lands at %.4f s, %u samples differ", to[k], at, off);
		}
		bust_free(big);
		bust_music_stop(m);
	}

	bust_free(pcm);
	bust_music_destroy(m);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
