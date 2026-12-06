/* test_music_file.c — songs played from files (format/music.h bust_music_play_file): a 16-bit PCM WAVE and a FLAC written
 * here at other rates and channel counts play resampled to 37800 stereo, with their duration and end. No disc needed. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <sys/stat.h>

#include "../src/format/music.h"
#include "../src/pack/flac.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)

static void w16(u8 *const p, u16 const v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }
static void w32(u8 *const p, u32 const v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24); }

static bool write_file(char const *const path, void const *data, size_t const n)
{
	FILE *const f = fopen(path, "wb");
	if (!f) {
		return false;
	}
	bool const ok = fwrite(data, 1, n, f) == n;
	return fclose(f) == 0 && ok;
}

/* reads the whole song; the frames and the peak of the left channel */
static u32 drain(bust_music *const m, int *const peak)
{
	static s16 buf[4096 * 2];
	u32 total = 0;
	*peak = 0;
	for (int guard = 0; guard < 100000; guard++) {
		u32 const got = bust_music_read(m, buf, 4096);
		for (u32 i = 0; i < got; i++) {
			if (abs(buf[2 * i]) > *peak) {
				*peak = abs(buf[2 * i]);
			}
		}
		total += got;
		if (!got && bust_music_finished(m)) {
			break;
		}
	}
	return total;
}

int main(void)
{
	mkdir("build", 0700);
	bust_music *const m = bust_music_create("");
	CHECK(m != NULL, "a player");
	printf("test: a 44100 Hz stereo WAVE\n");
	enum { RATE = 44100, N = RATE };
	static u8 wav[44 + N * 4];
	memcpy(wav, "RIFF", 4); w32(wav + 4, 36 + N * 4); memcpy(wav + 8, "WAVEfmt ", 8); w32(wav + 16, 16); w16(wav + 20, 1); w16(wav + 22, 2);
	w32(wav + 24, RATE); w32(wav + 28, RATE * 4); w16(wav + 32, 4); w16(wav + 34, 16); memcpy(wav + 36, "data", 4); w32(wav + 40, N * 4);
	for (int i = 0; i < N; i++) {
		s16 v = (s16)lround(8000 * sin(2 * M_PI * 440 * i / RATE));
		w16(wav + 44 + 4 * i, (u16)v); w16(wav + 46 + 4 * i, (u16)(s16)-v);
	}
	CHECK(write_file("build/test_song.wav", wav, sizeof wav), "the WAVE writes");
	CHECK(bust_music_play_file(m, "build/test_song.wav"), "it plays");
	CHECK(fabs(bust_music_duration(m) - 1.0) < 0.001, "one second long (%.4f)", bust_music_duration(m));
	int peak;
	u32 frames = drain(m, &peak);
	CHECK(frames >= 37790 && frames <= 37800 && peak > 7500 && peak <= 8000, "37800 frames at 37800 Hz (%u), the tone kept (peak %d)", frames, peak);
	CHECK(bust_music_finished(m), "and it ends");

	printf("test: a 22050 Hz mono FLAC\n");
	static s16 mono[22050];
	for (int i = 0; i < 22050; i++) {
		mono[i] = (s16)lround(5000 * sin(2 * M_PI * 220 * i / 22050.0));
	}
	size_t flen = 0;
	u8 *flac = bust_flac_encode(mono, 22050, 1, 22050, &flen);
	CHECK(flac && write_file("build/test_song.flac", flac, flen), "the FLAC writes");
	bust_free(flac);
	CHECK(bust_music_play_file(m, "build/test_song.flac"), "it plays");
	frames = drain(m, &peak);
	CHECK(frames >= 37790 && frames <= 37800 && peak > 4700 && peak <= 5000, "resampled to 37800 (%u, peak %d)", frames, peak);

	printf("test: an unreadable file\n");
	CHECK(write_file("build/test_song.bad", "RIFF....WAVEjunk", 16), "a junk file");
	CHECK(!bust_music_play_file(m, "build/test_song.bad") && !bust_music_play_file(m, "build/no_such_song.wav"), "refused");
	bust_music_destroy(m);
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
