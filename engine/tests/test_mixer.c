/* test_mixer.c — the audio mix (app/mixer.h).
 *
 *   - a long voice keeps its pitch: after 1.4 M output frames the read
 *     position is still output frames x step (a float position drifts by
 *     whole frames and plays the opening movie's sound at a moving pitch);
 *   - the music is a continuous stream: the mix in uneven block sizes equals
 *     the linear interpolation of the song at j x step, frame for frame (an
 *     integer callback position would play every block's first
 *     frame as a constant: the menu and battle songs would come out as a buzz);
 *   - the slots: a clip on a slot replaces the one there, a stop cuts it, so
 *     the looping ambience pair never accumulates.
 *
 * The music part needs the disc tree (argv[1]); the rest runs without it.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/app/mixer.h"
#include "../src/format/music.h"
#include "../src/util/bust_a_groove.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

enum { RATE = 44100 };

static s16 *copy_of(s16 const *const pcm, size_t const n)
{
	s16 *const c = malloc(n * sizeof(s16));
	if (c) {
		memcpy(c, pcm, n * sizeof(s16));
	}
	return c;
}

/* A movie-length stereo voice at 37.8 kHz, mixed in 1024-frame blocks. */
static void test_long_voice(void)
{
	u32 const frames = 1524096;   /* the opening movie's sound */
	s16 *const pcm = calloc((size_t)frames * 2, sizeof(s16));
	if (!pcm) {
		return;
	}
	bust_mixer m;
	bust_mixer_init(&m, RATE);
	s16 const *old = bust_mixer_play(&m, BUST_MIXER_SLOT_MOVIE, pcm, frames, 37800, true, -1, 128, 128);
	CHECK(old == NULL, "a fresh voice displaces nothing");
	s16 out[1024 * 2];
	f64 const step = 37800.0 / RATE;
	u32 mixed = 0;
	f64 worst = 0.0;
	while (bust_mixer_active(&m, BUST_MIXER_SLOT_MOVIE) && mixed < 3000000) {
		bust_mixer_mix(&m, out, 1024);
		mixed += 1024;
		bust_voice const *const v = &m.voices[0];
		if (v->active) {
			f64 const err = fabs(v->pos - (f64)mixed * step);
			if (err > worst) {
				worst = err;
			}
		}
	}
	u32 const expect = (u32)ceil((f64)frames / step);
	printf("  long voice: position error %.6f frames, ended after %u output frames (expected %u)\n",
		worst, mixed, expect);
	CHECK(worst < 0.01, "the read position keeps the step (error %.6f frames)", worst);
	CHECK(mixed >= expect && mixed < expect + 1024, "the voice lasts its length at its pitch");
	bust_mixer_free(&m);
}

/* The slots: replace, stop, and the movie slot. */
static void test_slots(void)
{
	s16 clip[4000];
	for (int i = 0; i < 4000; i++) {
		clip[i] = (s16)((i % 100) * 100);
	}
	bust_mixer m;
	bust_mixer_init(&m, RATE);
	free(bust_mixer_play(&m, 0x15, copy_of(clip, 4000), 4000, 22050, false, 100, 64, 0));
	free(bust_mixer_play(&m, 0x16, copy_of(clip, 4000), 4000, 22050, false, 100, 0, 64));
	s16 out[512 * 2];
	for (int k = 0; k < 40; k++) {
		bust_mixer_mix(&m, out, 512);
	}
	CHECK(bust_mixer_active(&m, 0x15) == 1 && bust_mixer_active(&m, 0x16) == 1,
		"the looping pair still plays after 20000 frames (a loop)");
	/* The next battle starts the pair again: still one voice per slot. */
	free(bust_mixer_play(&m, 0x15, copy_of(clip, 4000), 4000, 22050, false, 100, 64, 0));
	free(bust_mixer_play(&m, 0x16, copy_of(clip, 4000), 4000, 22050, false, 100, 0, 64));
	CHECK(bust_mixer_active(&m, -2) == 2, "a replay replaces the pair (%d voices)", bust_mixer_active(&m, -2));
	bust_mixer_stop_slot(&m, 0x15);
	bust_mixer_stop_slot(&m, 0x16);
	bust_mixer_mix(&m, out, 512);
	bool silent = true;
	for (int i = 0; i < 512 * 2; i++) {
		if (out[i]) {
			silent = false;
		}
	}
	CHECK(bust_mixer_active(&m, -2) == 0 && silent, "a stop cuts the loops");
	/* A movie's sound on its slot, cut by the skip. */
	free(bust_mixer_play(&m, BUST_MIXER_SLOT_MOVIE, copy_of(clip, 4000), 2000, 37800, true, -1, 128, 128));
	bust_mixer_mix(&m, out, 64);
	CHECK(bust_mixer_active(&m, BUST_MIXER_SLOT_MOVIE) == 1, "the movie's sound plays");
	bust_mixer_stop_slot(&m, BUST_MIXER_SLOT_MOVIE);
	CHECK(bust_mixer_active(&m, -2) == 0, "the skip cuts it");
	bust_mixer_free(&m);
}

/* The menu's song through the mix, against the song read directly. */
static void test_music(char const *const disc)
{
	bust_music *ref = bust_music_create(disc);
	bust_music *const mus = bust_music_create(disc);
	if (!ref || !mus || !bust_music_play(ref, 30) || !bust_music_play(mus, 30)) {
		printf("  no XA files; the music test is skipped\n");
		bust_music_destroy(ref);
		bust_music_destroy(mus);
		return;
	}
	enum { SRC = 37800 * 3, OUT = RATE * 3 };
	s16 *src = malloc((size_t)SRC * 2 * sizeof(s16));
	s16 *out = malloc((size_t)OUT * 2 * sizeof(s16));
	if (!src || !out) {
		free(src); free(out); return;
	}
	u32 got = 0;
	while (got < SRC) {
		u32 n = bust_music_read(ref, src + got * 2, SRC - got);
		if (!n) {
			break;
		}
		got += n;
	}
	CHECK(got == SRC, "the reference read the song");

	bust_mixer m;
	bust_mixer_init(&m, RATE);
	bust_mixer_set_music(&m, mus);
	/* Uneven blocks, as a device's callback may ask. */
	static u32 const blocks[] = { 1024, 517, 3, 2048, 1, 940 };
	u32 done = 0;
	int k = 0;
	while (done < OUT) {
		u32 n = blocks[k % 6];
		if (n > OUT - done) {
			n = OUT - done;
		}
		bust_mixer_mix(&m, out + done * 2, n);
		done += n;
		k++;
	}
	/* Output frame j interpolates the song at j x step - 2 (the two frames
	 * the stream holds start empty). */
	f64 const step = 37800.0 / RATE;
	u32 compared = 0, off = 0;
	s32 worst = 0;
	for (u32 j = 4; j < OUT; j++) {
		f64 const x = (f64)j * step - 2.0;
		u32 i = (u32)x;
		if (i + 1 >= SRC) {
			break;
		}
		f64 const frac = x - (f64)i;
		for (int ch = 0; ch < 2; ch++) {
			s32 const a = src[i * 2 + ch], b = src[(i + 1) * 2 + ch];
			s32 const e = a + (s32)((f64)(b - a) * frac);
			s32 const d = abs(e - out[j * 2 + ch]);
			if (d > 2) {
				off++;
			}
			if (d > worst) {
				worst = d;
			}
		}
		compared++;
	}
	f64 const pos = bust_music_position(mus) * 37800.0;
	printf("  music: %u frames compared, %u off by more than 2 (worst %d); the player read %.0f frames for %.0f used\n",
		compared, off, worst, pos, (f64)OUT * step);
	CHECK(off <= compared / 10000, "the mix is the song resampled (%u of %u frames off)", off, compared);
	CHECK(pos >= (f64)OUT * step - 2.0 && pos <= (f64)OUT * step + BUST_MIXER_MUSIC_BLOCK + 1.0,
		"the music plays at its rate (read %.0f frames)", pos);
	free(src);
	free(out);
	bust_music_destroy(ref);
	bust_music_destroy(mus);
}

/* The SOUND page's SFX volume scales the sound effects, not a movie's sound. */
static void test_gains(void)
{
	static s16 const one[8] = { 10000, 10000, 10000, 10000, 10000, 10000, 10000, 10000 };
	bust_mixer m;
	bust_mixer_init(&m, RATE);
	m.sfx_gain = 43;
	bust_mixer_play(&m, 5, copy_of(one, 8), 8, RATE, false, -1, 128, 128);
	s16 out[2];
	bust_mixer_mix(&m, out, 1);
	CHECK(out[0] == 4300, "an effect at SFX 43 (%d)", out[0]);
	bust_mixer_stop_slot(&m, 5);
	bust_mixer_play(&m, BUST_MIXER_SLOT_MOVIE, copy_of(one, 8), 4, RATE, true, -1, 128, 128);
	bust_mixer_mix(&m, out, 1);
	CHECK(out[0] == 10000, "a movie's sound is not scaled (%d)", out[0]);
	bust_mixer_free(&m);
}

/* A prompt's hold: DUCK lowers the voices playing when it began, FREEZE stops them in place; a voice started under the hold
 * (the prompt's cue) plays at its level; the end of the hold gives the old ones back. */
static void test_hold(void)
{
	static s16 const one[8] = { 10000, 10000, 10000, 10000, 10000, 10000, 10000, 10000 };
	bust_mixer m;
	bust_mixer_init(&m, RATE);
	bust_mixer_play(&m, 5, copy_of(one, 8), 8, RATE, false, -1, 128, 128);
	s16 out[2];
	bust_mixer_set_hold(&m, BUST_MIXER_HOLD_DUCK, 25);
	bust_mixer_mix(&m, out, 1);
	CHECK(out[0] == 2500, "DUCK 25: the voice at a quarter (%d)", out[0]);
	bust_mixer_set_hold(&m, BUST_MIXER_HOLD_FREEZE, 25);
	f64 const pos = m.voices[0].pos;
	bust_mixer_mix(&m, out, 1);
	CHECK(out[0] == 0 && m.voices[0].pos == pos, "FREEZE: silent, the position kept (%d)", out[0]);
	bust_mixer_play(&m, 6, copy_of(one, 8), 8, RATE, false, -1, 128, 128);
	bust_mixer_mix(&m, out, 1);
	CHECK(out[0] == 10000, "a cue under the hold plays (%d)", out[0]);
	bust_mixer_stop_slot(&m, 6);
	bust_mixer_set_hold(&m, BUST_MIXER_HOLD_NONE, 0);
	bust_mixer_mix(&m, out, 1);
	CHECK(out[0] == 10000 && m.voices[0].pos > pos, "the hold ended: the voice goes on (%d)", out[0]);
	bust_mixer_free(&m);
}

/* Every voice busy: the oldest one-shot is taken, never a loop (the crowd) or the clap just started. */
static void test_steal(void)
{
	bust_mixer m;
	bust_mixer_init(&m, 44100);
	bust_mixer_play(&m, -1, calloc(1000, 2), 1000, 22050, false, 0, 100, 100);   /* a loop */
	for (int i = 1; i < BUST_MIXER_VOICES; i++) {
		bust_mixer_play(&m, -1, calloc(1000, 2), 1000, 22050, false, -1, 100, 100);
	}
	s16 *old = bust_mixer_play(&m, -1, calloc(1000, 2), 1000, 22050, false, -1, 100, 100);
	free(old);
	CHECK(m.voices[0].loop_start == 0 && m.voices[0].active, "the loop kept");
	CHECK(m.voices[1].started == (u32)BUST_MIXER_VOICES, "the oldest one-shot taken (%u)", m.voices[1].started);
	old = bust_mixer_play(&m, -1, calloc(1000, 2), 1000, 22050, false, -1, 100, 100);
	free(old);
	CHECK(m.voices[2].started == (u32)BUST_MIXER_VOICES + 1 && m.voices[1].started == (u32)BUST_MIXER_VOICES, "then the next oldest, not the one just started");
	bust_mixer_free(&m);
}

int main(int const argc, char **const argv)
{
	test_hold();
	test_steal();
	char const *const disc = argc > 1 ? argv[1] : ".";
	test_long_voice();
	test_slots();
	test_gains();
	test_music(disc);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
