/* test_mixer.c — the audio mix (app/mixer.h).
 *
 *   - a long voice keeps its pitch: after 1.4 M output frames the read
 *     position is still output frames x step (a float position drifts by
 *     whole frames and plays the opening movie's sound at a moving pitch);
 *   - a voice's samples are the exact interpolation's, cut towards the
 *     earlier sample, within one step of a 16-bit sample, at every pair of
 *     rates the game meets;
 *   - the music is a continuous stream: the mix in uneven block sizes equals
 *     the linear interpolation of the song at j x step, frame for frame (an
 *     integer callback position would play every block's first
 *     frame as a constant: the menu and battle songs would come out as a buzz);
 *   - the slots: a clip on a slot replaces the one there, a stop cuts it, so
 *     the looping ambience pair never accumulates.
 *   - a voice on a clip's SPU-ADPCM blocks mixes the frames a voice on the clip decoded whole does, once and looping,
 *     at every step.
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

/* A voice's read position in source frames. */
static f64 pos_of(bust_voice const *const v)
{
	return (f64)v->pos + (f64)v->frac / 4294967296.0;
}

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
			f64 const err = fabs(pos_of(v) - (f64)mixed * step);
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

/* A voice of noise (full-scale jumps from one sample to the next) at each pair of rates: output frame j is the sample at
 * j x rate / device rate, interpolated exactly (in integers: the position's fraction is a count of 1 / device rate) and
 * cut towards the earlier sample, within one step. */
static void test_exact(void)
{
	static u32 const rates[][2] = { { 37800, 44100 }, { 37800, 48000 }, { 22050, 44100 }, { 11025, 48000 }, { 44100, 48000 },
		{ 48000, 44100 }, { 18900, 44100 }, { 44100, 44100 }, { 8000, 48000 }, { 44100, 22050 } };
	enum { FRAMES = 40000 };
	s16 *const src = malloc((size_t)FRAMES * sizeof(s16));
	if (!src) {
		return;
	}
	u32 seed = 0x1234567u;
	for (int i = 0; i < FRAMES; i++) {
		seed = seed * 1664525u + 1013904223u;
		src[i] = (s16)(seed >> 16);
	}
	for (size_t r = 0; r < sizeof rates / sizeof rates[0]; r++) {
		u32 const rate = rates[r][0], dev = rates[r][1];
		bust_mixer m;
		bust_mixer_init(&m, dev);
		free(bust_mixer_play(&m, 3, copy_of(src, FRAMES), FRAMES, rate, false, -1, 128, 128));
		s32 worst = 0;
		u32 compared = 0;
		for (u64 j = 0; ; j++) {
			u64 const at = j * rate;
			u32 const i = (u32)(at / dev);
			if (i + 1 >= FRAMES) {
				break;
			}
			s16 out[2];
			bust_mixer_mix(&m, out, 1);
			s64 const a = src[i], b = src[i + 1];
			s32 const e = (s32)(a + (b - a) * (s64)(at % dev) / (s64)dev);
			s32 const d = abs(e - out[0]);
			worst = d > worst ? d : worst;
			compared++;
		}
		CHECK(worst <= 1 && compared > 1000, "%u Hz on a %u Hz device: the exact interpolation within a step (worst %d over %u frames)",
			(unsigned)rate, (unsigned)dev, worst, (unsigned)compared);
		bust_mixer_free(&m);
	}
	free(src);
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
	free(bust_mixer_play(&m, 5, copy_of(one, 8), 8, RATE, false, -1, 128, 128));
	s16 out[2];
	bust_mixer_mix(&m, out, 1);
	CHECK(out[0] == 4300, "an effect at SFX 43 (%d)", out[0]);
	bust_mixer_stop_slot(&m, 5);
	free(bust_mixer_play(&m, BUST_MIXER_SLOT_MOVIE, copy_of(one, 8), 4, RATE, true, -1, 128, 128));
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
	free(bust_mixer_play(&m, 5, copy_of(one, 8), 8, RATE, false, -1, 128, 128));
	s16 out[2];
	bust_mixer_set_hold(&m, BUST_MIXER_HOLD_DUCK, 25);
	bust_mixer_mix(&m, out, 1);
	CHECK(out[0] == 2500, "DUCK 25: the voice at a quarter (%d)", out[0]);
	bust_mixer_set_hold(&m, BUST_MIXER_HOLD_FREEZE, 25);
	f64 const pos = pos_of(&m.voices[0]);
	bust_mixer_mix(&m, out, 1);
	CHECK(out[0] == 0 && pos_of(&m.voices[0]) == pos, "FREEZE: silent, the position kept (%d)", out[0]);
	free(bust_mixer_play(&m, 6, copy_of(one, 8), 8, RATE, false, -1, 128, 128));
	bust_mixer_mix(&m, out, 1);
	CHECK(out[0] == 10000, "a cue under the hold plays (%d)", out[0]);
	bust_mixer_stop_slot(&m, 6);
	bust_mixer_set_hold(&m, BUST_MIXER_HOLD_NONE, 0);
	bust_mixer_mix(&m, out, 1);
	CHECK(out[0] == 10000 && pos_of(&m.voices[0]) > pos, "the hold ended: the voice goes on (%d)", out[0]);
	bust_mixer_free(&m);
}

/* Every voice busy: the oldest one-shot is taken, never a loop (the crowd) or the clap just started. */
static void test_steal(void)
{
	bust_mixer m;
	bust_mixer_init(&m, 44100);
	free(bust_mixer_play(&m, -1, calloc(1000, 2), 1000, 22050, false, 0, 100, 100));   /* a loop */
	for (int i = 1; i < BUST_MIXER_VOICES; i++) {
		free(bust_mixer_play(&m, -1, calloc(1000, 2), 1000, 22050, false, -1, 100, 100));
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

/* Blocks with every filter and shift, the loop's start flagged at block `loop_block` (-1: none; then the last block ends
 * and repeats) and an end block after them. */
static u8 *make_vag(u32 const blocks, int const loop_block, u32 *const size)
{
	u8 *const v = malloc(((size_t)blocks + 1) * 16);
	u32 seed = 0x1234567;
	for (u32 b = 0; b < blocks; b++) {
		u8 *const blk = v + (size_t)b * 16;
		blk[0] = (u8)(((b % 5) << 4) | (b * 7 % 14));
		blk[1] = (int)b == loop_block ? 4 : 0;
		if (b == blocks - 1 && loop_block >= 0) {
			blk[1] = 3;
		}
		for (int i = 2; i < 16; i++) {
			seed = seed * 1664525u + 1013904223u;
			blk[i] = (u8)(seed >> 24);
		}
	}
	memset(v + (size_t)blocks * 16, 0, 16);
	v[(size_t)blocks * 16 + 1] = 7;
	*size = (blocks + 1) * 16;
	return v;
}

static void test_vag_voice(void)
{
	static int const loops[] = { -1, 0, 3, 10 };
	static u32 const rates[] = { 8000, 11025, 22050, 44100, 48000, 131072 };
	enum { BLOCKS = 12, OUT = 4096 };
	for (size_t li = 0; li < sizeof loops / sizeof loops[0]; li++) {
		u32 size;
		u8 *const vag = make_vag(BLOCKS, loops[li], &size);
		s16 whole[BLOCKS * 28 + 28];
		s32 loop;
		u32 const frames = vag_decode_loop(vag, size, whole, BLOCKS * 28 + 28, &loop);
		CHECK(frames == BLOCKS * 28 && loop == (loops[li] < 0 ? -1 : loops[li] * 28), "the clip: %u frames, loop %d", frames, loop);
		vag_stream st;
		vag_stream_open(&st, vag, size);
		u32 same = 0;
		s16 smp;
		while (same < frames && vag_stream_next(&st, &smp) && smp == whole[same]) {
			same++;
		}
		CHECK(same == frames && !vag_stream_next(&st, &smp), "the stream gives the decode's %u samples and ends (%u)", frames, same);
		for (size_t ri = 0; ri < sizeof rates / sizeof rates[0]; ri++) {
			bust_mixer a, b;
			bust_mixer_init(&a, RATE);
			bust_mixer_init(&b, RATE);
			free(bust_mixer_play(&a, 4, copy_of(whole, frames), frames, rates[ri], false, loop, 100, 37));
			u8 *const blocks = malloc(size);
			memcpy(blocks, vag, size);
			free(bust_mixer_play_vag(&b, 4, blocks, size, frames, rates[ri], loop, 100, 37));
			static s16 oa[OUT * 2], ob[OUT * 2];
			u32 done = 0, diff = 0;
			for (u32 n = 1; done < OUT; n = n * 3 % 61 + 1) {   /* uneven calls */
				u32 const k = done + n > OUT ? OUT - done : n;
				bust_mixer_mix(&a, oa + done * 2, k);
				bust_mixer_mix(&b, ob + done * 2, k);
				done += k;
			}
			for (u32 i = 0; i < OUT * 2; i++) {
				diff += oa[i] != ob[i];
			}
			CHECK(diff == 0 && a.voices[0].active == b.voices[0].active && (!a.voices[0].active || a.voices[0].pos == b.voices[0].pos),
				"loop %d at %u Hz: the voice on blocks mixes the decoded clip's frames (%u differ; active %d / %d, at %u / %u)",
				loops[li], rates[ri], diff, a.voices[0].active, b.voices[0].active, a.voices[0].pos, b.voices[0].pos);
			if (loop >= 0) {   /* a new clip on the slot takes the voice: the blocks come back to be freed */
				void *const old = bust_mixer_play(&b, 4, copy_of(whole, frames), frames, rates[ri], false, -1, 100, 100);
				CHECK(old == (void *)blocks && !b.voices[0].vag, "the voice's blocks are handed back when a clip of samples replaces them");
				free(old);
			}
			bust_mixer_free(&a);
			bust_mixer_free(&b);
		}
		free(vag);
	}
}

/* A stream's reader over a stereo buffer: `piece` frames a call at most, nothing at all on the calls `starve` marks
 * (every one of `starve` calls gives its frames, the others none), the end said with the last frames or on the call
 * after them (`late`). */
typedef struct {
	s16 const *pcm;
	u32 frames, at, piece, starve, calls;
	bool late;
} stream_src;

static u32 stream_read(void *const user, s16 *const out, u32 const frames, bool *const end)
{
	stream_src *const t = user;
	t->calls++;
	if (t->starve && t->calls % t->starve) {
		return 0;
	}
	u32 n = t->frames - t->at < frames ? t->frames - t->at : frames;
	n = n < t->piece ? n : t->piece;
	memcpy(out, t->pcm + (size_t)t->at * 2, (size_t)n * 2 * sizeof(s16));
	t->at += n;
	*end = t->at == t->frames && (!t->late || n == 0);
	return n;
}

/* A voice on a stream (bust_mixer_play_stream) beside a voice on the same frames in a buffer: the stream's voice reads
 * two frames before it plays the first, so it is the buffer's with two frames of silence before it, sample for sample,
 * at every rate; it ends with its stream, and a stream with nothing to give yet plays silence and loses no frame. */
static void test_stream_voice(void)
{
	static u32 const rates[][2] = { { 37800, 44100 }, { 37800, 48000 }, { 18900, 44100 }, { 44100, 44100 }, { 48000, 22050 } };
	enum { FRAMES = 30000, LEAD = 2 };
	s16 *const src = malloc((size_t)(FRAMES + LEAD) * 2 * sizeof(s16));
	if (!src) {
		return;
	}
	u32 seed = 0x2468aceu;
	memset(src, 0, (size_t)LEAD * 2 * sizeof(s16));
	for (int i = LEAD * 2; i < (FRAMES + LEAD) * 2; i++) {
		seed = seed * 1664525u + 1013904223u;
		src[i] = (s16)((seed >> 16) | 1);   /* never zero: a silence in the output is the mixer's */
	}
	for (size_t r = 0; r < sizeof rates / sizeof rates[0]; r++) {
		for (int late = 0; late < 2; late++) {
			u32 const rate = rates[r][0], dev = rates[r][1];
			bust_mixer a, b;
			bust_mixer_init(&a, dev);
			bust_mixer_init(&b, dev);
			stream_src t = { src + LEAD * 2, FRAMES, 0, 1 + (u32)r * 17, 0, 0, late != 0 };
			free(bust_mixer_play(&a, BUST_MIXER_SLOT_MOVIE, copy_of(src, (FRAMES + LEAD) * 2), FRAMES + LEAD, rate, true, -1, 128, 100));
			CHECK(bust_mixer_play_stream(&b, BUST_MIXER_SLOT_MOVIE, stream_read, &t, rate, 128, 100) == NULL, "a stream's voice held no buffer");
			u32 differ = 0, mixed = 0;
			/* to the buffer's last frame but one: the buffer's voice holds its last frame for a frame's time more */
			while (a.voices[0].active && a.voices[0].pos + 2 < FRAMES + LEAD) {
				s16 oa[2 * 61], ob[2 * 61];
				u32 const n = 1 + mixed % 61;
				bust_mixer_mix(&a, oa, n);
				bust_mixer_mix(&b, ob, n);
				for (u32 k = 0; k < n * 2 && a.voices[0].pos + 2 < FRAMES + LEAD; k++) {
					differ += oa[k] != ob[k];
				}
				mixed += n;
			}
			CHECK(differ == 0 && mixed > 10000, "%u Hz on %u Hz: the stream's voice mixes the buffer's samples (%u differ of %u frames)",
				(unsigned)rate, (unsigned)dev, (unsigned)differ, (unsigned)mixed);
			s16 tail[2 * 256];
			bust_mixer_mix(&b, tail, 256);
			CHECK(bust_mixer_active(&b, BUST_MIXER_SLOT_MOVIE) == 0 && t.at == FRAMES, "the voice ends with its stream (%u of %u read)", (unsigned)t.at, (unsigned)FRAMES);
			u32 const calls = t.calls;
			bust_mixer_mix(&b, tail, 256);
			CHECK(t.calls == calls && tail[510] == 0 && tail[511] == 0, "and the stream is not read again");
			bust_mixer_free(&a);
			bust_mixer_free(&b);
		}
	}
	/* a stream that gives nothing on two calls of three: at the device's own rate each frame is mixed as it is, so the
	 * output without its silences is the stream's frames */
	{
		bust_mixer m;
		bust_mixer_init(&m, RATE);
		stream_src t = { src + LEAD * 2, 2000, 0, 7, 3, 0, false };
		(void)bust_mixer_play_stream(&m, BUST_MIXER_SLOT_MOVIE, stream_read, &t, RATE, 128, 128);
		u32 got = 0, wrong = 0;
		for (int j = 0; j < 40000 && bust_mixer_active(&m, BUST_MIXER_SLOT_MOVIE); j++) {
			s16 o[2];
			bust_mixer_mix(&m, o, 1);
			if (o[0] || o[1]) {
				wrong += got >= 2000 || o[0] != t.pcm[got * 2] || o[1] != t.pcm[got * 2 + 1];
				got++;
			}
		}
		CHECK(got == 2000 && wrong == 0, "a stream that starves loses no frame (%u of 2000, %u wrong)", (unsigned)got, (unsigned)wrong);
		/* a stopped slot's stream is not read; a second stream takes the first's place */
		stream_src u = { src + LEAD * 2, 2000, 0, 64, 0, 0, false }, v = u;
		(void)bust_mixer_play_stream(&m, BUST_MIXER_SLOT_MOVIE, stream_read, &u, RATE, 128, 128);
		s16 o[2 * 64];
		bust_mixer_mix(&m, o, 64);
		(void)bust_mixer_play_stream(&m, 5, stream_read, &v, RATE, 128, 128);
		u32 const before = u.calls;
		bust_mixer_mix(&m, o, 64);
		CHECK(u.calls == before && v.calls > 0 && bust_mixer_active(&m, BUST_MIXER_SLOT_MOVIE) == 0 && bust_mixer_active(&m, 5) == 1,
			"a second stream takes the first's place");
		bust_mixer_stop_slot(&m, 5);
		u32 const stopped = v.calls;
		bust_mixer_mix(&m, o, 64);
		CHECK(v.calls == stopped && o[0] == 0 && o[127] == 0, "a stopped slot's stream is not read");
		bust_mixer_free(&m);
	}
	free(src);
}

int main(int const argc, char **const argv)
{
	test_stream_voice();
	test_vag_voice();
	test_hold();
	test_steal();
	char const *const disc = argc > 1 ? argv[1] : ".";
	test_long_voice();
	test_exact();
	test_slots();
	test_gains();
	test_music(disc);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
