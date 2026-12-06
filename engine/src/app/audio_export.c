/* audio_export.c — see audio_export.h. */
#include "audio_export.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../format/xa.h"
#include "paths.h"

enum { SILENCE_LEVEL = 4 };            /* |sample| at or below this is silence */
#define SILENCE_SECONDS 1.0        /* a run this long splits a channel into tracks */
#define MIN_TRACK_SECONDS 2.0

bool bust_wav_write(char const *const path, s16 const *const pcm, u32 const frames, u32 const rate)
{
	FILE *const f = fopen(path, "wb");
	if (!f) {
		return false;
	}
	u32 const bytes = frames * 2 * 2;
	u8 h[44];
	memcpy(h, "RIFF", 4); wr32(h + 4, 36 + bytes);
	memcpy(h + 8, "WAVEfmt ", 8); wr32(h + 16, 16);
	wr16(h + 20, 1); wr16(h + 22, 2);
	wr32(h + 24, rate); wr32(h + 28, rate * 4);
	wr16(h + 32, 4); wr16(h + 34, 16);
	memcpy(h + 36, "data", 4); wr32(h + 40, bytes);
	bool ok = fwrite(h, 1, 44, f) == 44;
	/* The samples go out little-endian whatever the host is. */
	for (u32 i = 0; i < frames * 2; i++) {
		if (!ok) {
			break;
		}
		u8 b[2];
		wr16(b, (u16)pcm[i]);
		ok = fwrite(b, 1, 2, f) == 2;
	}
	return fclose(f) == 0 && ok;
}

typedef struct {
	s16 *pcm;       /* stereo frames */
	u32 frames, cap;
} channel_buf;

static bool append(channel_buf *const c, s16 const *const pcm, u32 const frames)
{
	if (c->frames + frames > c->cap) {
		u32 cap = c->cap ? c->cap * 2 : 1u << 20;
		while (cap < c->frames + frames) {
			cap *= 2;
		}
		s16 *const n = bust_realloc(c->pcm, (size_t)cap * 2 * sizeof(s16));
		if (!n) {
			return false;
		}
		c->pcm = n;
		c->cap = cap;
	}
	memcpy(c->pcm + (size_t)c->frames * 2, pcm, (size_t)frames * 2 * sizeof(s16));
	c->frames += frames;
	return true;
}

static bool silent(s16 const *const p)
{
	return p[0] <= SILENCE_LEVEL && p[0] >= -SILENCE_LEVEL
		&& p[1] <= SILENCE_LEVEL && p[1] >= -SILENCE_LEVEL;
}

/* The song table's entry for a (file, channel), or -1. */
static int song_for(int file, int const channel)
{
	for (int i = 0; i < BUST_XA_SONGS; i++) {
		if (bust_xa_song_of(i) && bust_xa_song_of(i)->file == file && bust_xa_song_of(i)->channel == channel) {
			return i;
		}
	}
	return -1;
}

typedef struct {
	char const *outdir;
	bust_xa_track_fn cb;
	void *user;
} runner;

static int run_xa(char const *const disc, FILE *const man, runner const *const rn)
{
	char path[1200];

	int written = 0;
	u32 const gap = (u32)(SILENCE_SECONDS * BUST_XA_RATE_37800);
	u32 const min_len = (u32)(MIN_TRACK_SECONDS * BUST_XA_RATE_37800);
	for (int file = 0; file < 5; file++) {
		snprintf(path, sizeof(path), "%s/XA/DANCEXA%d.XA", disc, file + 1);
		FILE *const probe = fopen(path, "rb");
		if (!probe) {   /* the Japanese disc has four files */
			if (!file) {
				return -1;
			}
			break;
		}
		fclose(probe);
		blob whole;
		if (!blob_read_file(&whole, path)) {
			return -1;
		}
		u8 *const data = whole.data;
		long const size = (long)whole.size;

		channel_buf chan[BUST_XA_CHANNELS];
		memset(chan, 0, sizeof(chan));
		bust_xa_decoder dec;
		bust_xa_decoder_init(&dec);
		s16 tmp[4032 * 2];
		for (long s = 0; s < size / 2352; s++) {
			u8 const *const sec = data + (size_t)s * 2352;
			int ch = sec[17] & 7;
			u32 const n = bust_xa_decode_sector(&dec, sec, tmp, 4032);
			if (n) {
				append(&chan[ch], tmp, n);
			}
		}
		bust_free(data);

		for (int ch = 0; ch < BUST_XA_CHANNELS; ch++) {
			s16 const *const pcm = chan[ch].pcm;
			u32 const frames = chan[ch].frames;
			/* What the channel holds, for the manifest: its length, how much
			 * of it is sound, and where the last sound is. */
			u32 loud = 0, last = 0;
			for (u32 k = 0; k < frames; k++) {
				if (!silent(pcm + (size_t)k * 2)) {
					loud++; last = k;
				}
			}
			if (man) {
				fprintf(man, "# XA %d channel %d: %.1f s decoded, %.1f s of sound, last sound at %.1f s\n",
					file + 1, ch, (double)frames / BUST_XA_RATE_37800, (double)loud / BUST_XA_RATE_37800,
					(double)last / BUST_XA_RATE_37800);
			}
			/* Split at runs of silence of at least `gap` frames. */
			u32 start = 0, track = 0;
			u32 i = 0;
			while (i < frames) {
				/* The track runs until a long silence. */
				u32 j = i, last_sound = i;
				while (j < frames) {
					if (!silent(pcm + (size_t)j * 2)) {
						last_sound = j;
					} else if (j - last_sound >= gap) {
						break;
					}
					j++;
				}
				start = i;
				u32 const end = last_sound + 1 > frames ? frames : last_sound + 1;
				if (end - start >= min_len) {
					int const song = song_for(file, ch);
					char name[64];
					if (song >= 0 && track == 0) {
						snprintf(name, sizeof(name), "song%02d", song);
					} else {
						snprintf(name, sizeof(name), "extra_xa%d_ch%d_t%u", file + 1, ch, track);
					}
					rn->cb(rn->user, name, pcm + (size_t)start * 2, end - start, BUST_XA_RATE_37800);
					if (man) {
						fprintf(man, "%s, %d, %d, %u, %.1f, %.1f, %s\n", name, file + 1, ch, track,
							(double)start / BUST_XA_RATE_37800, (double)(end - start) / BUST_XA_RATE_37800,
							(song >= 0 && track == 0) ? "song" : "extra");
					}
					written++;
					track++;
				}
				/* Skip the silence. */
				i = j;
				while (i < frames && silent(pcm + (size_t)i * 2)) {
					i++;
				}
			}
			bust_free(chan[ch].pcm);
		}
	}
	return written;
}

static void write_wav_track(void *const user, char const *const name, s16 const *const pcm, u32 const frames, u32 const rate)
{
	runner const *rn = (runner const *)user;
	char path[1300];
	snprintf(path, sizeof(path), "%s/music/%s.wav", rn->outdir, name);
	bust_wav_write(path, pcm, frames, rate);
}

int bust_audio_for_each_xa_track(char const *const disc, bust_xa_track_fn const cb, void *user)
{
	runner rn = { NULL, cb, user };
	return run_xa(disc, NULL, &rn);
}

int bust_audio_export_xa(char const *const disc, char const *outdir)
{
	char path[1200];
	snprintf(path, sizeof(path), "%s/music", outdir);
	if (!bust_make_dirs(path)) {
		return -1;
	}
	snprintf(path, sizeof(path), "%s/music/manifest.txt", outdir);
	FILE *const man = fopen(path, "w");
	if (!man) {
		return -1;
	}
	fprintf(man, "# name, XA file, channel, track, start (s), length (s), song-table index or extra\n");
	runner rn = { outdir, write_wav_track, &rn };
	rn.user = &rn;
	int const n = run_xa(disc, man, &rn);
	fclose(man);
	return n;
}
