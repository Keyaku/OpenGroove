/* mixer.h — the audio mix: the sound voices and the music, resampled to the
 * device's rate and summed.
 *
 * Portable and lock-free by itself: the platform calls `bust_mixer_mix` from
 * its audio thread and every other function under the same lock.
 *
 * Resampling is linear interpolation at `step = source rate / device rate`,
 * in integers alone. A read position is a whole source frame and a fraction
 * of 32 bits, and the step is in the same units (2^-32 of a frame): the
 * precision is the same at any position (a float position loses the step's
 * fraction past 2^20 source frames, and a long voice, the opening movie's
 * 1.5 M frames, then plays at a pitch that moves with its position), a pitch
 * is off by at most 2^-33 of itself, and a processor without a floating-point
 * unit of the width computes nothing in software for each output sample.
 *
 * The music is pulled from the player as a stream: the interpolation's two
 * frames and its phase carry from one mix call to the next, so a block
 * boundary is not a discontinuity and the music plays at exactly its rate.
 */
#ifndef BUST_APP_MIXER_H
#define BUST_APP_MIXER_H

#include "../format/formats.h"
#include "../util/bust_a_groove.h"

struct bust_music;

/* the SPU's 24 voices (both dancers' claps on a beat, the crowd's two loops and the rest need more than 16) */
enum { BUST_MIXER_VOICES = 24 };
/* The music is read from the player in blocks this size, so the player's
 * position runs at most one block ahead of the mix. */
enum { BUST_MIXER_MUSIC_BLOCK = 64 };

/* A mix is made a block of this many frames at a time, into three sums (left, right a frame): the voices that play on,
 * the ones a DUCK hold lowers, and a movie's sound. */
enum { BUST_MIXER_BLOCK = 256 };
enum { BUST_MIXER_SUM_FRONT, BUST_MIXER_SUM_BEHIND, BUST_MIXER_SUM_MOVIE, BUST_MIXER_SUMS };

/* The music's speed is in 2^-24 of its own. */
enum { BUST_MIXER_SPEED_ONE = 1 << 24 };

/* The voice slot of a movie's sound: cut when the movie stops. */
enum { BUST_MIXER_SLOT_MOVIE = 0x100 };
/* The voice of the selects' pointer moves (each cuts the last). */
enum { BUST_MIXER_SLOT_HOVER = 0x101 };

/* A sound read as it plays, for a voice that holds none of it (a movie's): up to `frames` stereo frames into out; fewer
 * when its next ones are not there yet (silence plays meanwhile), `*end` set once the last was given. Called from the
 * mix, under the mixer's lock. */
typedef u32 (*bust_mixer_stream_fn)(void *user, s16 *out, u32 frames, bool *end);

/* A source read in blocks as it plays (the music, a voice's stream): the two source frames around the read position,
 * and the block read with the next frame of it to use. The position runs at most one block ahead of the mix. */
typedef struct {
	s16 a[2], b[2];
	s16 buf[BUST_MIXER_MUSIC_BLOCK * 2];
	u32 n, pos;
	bool end;       /* the source gave its last frame */
	bool drained;   /* and the frame after it, silence, is the one being read towards */
	bool dry;       /* a voice's stream gave nothing in this mix, and is asked again in the next */
} bust_pulled;

/* One voice: a PCM buffer being played, a clip's SPU-ADPCM blocks decoded as the read position reaches them, or the
 * mixer's stream. */
typedef struct {
	s16 *pcm;       /* owned by the mixer; NULL for a voice on ADPCM blocks */
	u8 *vag;        /* the blocks, owned by the mixer; NULL for a voice on samples */
	vag_stream st;  /* the blocks' reader, one frame past `b`, */
	vag_stream loop_st;   /* and the reader as it stood at the loop's start */
	u32 read;       /* the frame `st` gives next */
	s16 a, b;       /* a voice on blocks: frame `pos` and the one played after it */
	u32 frames;
	u32 rate;
	u32 pos;        /* the read position: the source frame, */
	u32 frac;       /* and how far past it, in 2^-32 of a frame */
	u64 step;       /* source frames per output frame, in 2^-32 of a frame: rate / device rate */
	int vol_l, vol_r;   /* 0..128 */
	s32 loop_start; /* the frame a looping voice restarts at, -1 plays once */
	int slot;       /* the original's voice slot, or -1: a new clip on a slot cuts the old one */
	bool stereo;    /* `pcm` is interleaved left / right */
	bool pulled;    /* the voice plays the mixer's stream (bust_mixer_play_stream) */
	bool active;
	u32 started;    /* the mixer's play count when it started: the oldest is stolen first */
	bool behind;    /* playing when a hold began: the hold ducks or freezes it (bust_mixer_set_hold) */
} bust_voice;

/* A prompt's hold over what was playing (the port's Esc prompts): DUCK lowers the music and the voices playing when it began
 * to `duck` percent (REALLY QUIT? on the menus), FREEZE stops them where they are (the round end's prompt: the music is not
 * read, so the song's position, and the battle's clock with it, stand still). Voices started under a hold (the prompt's
 * cues) play as usual. */
enum { BUST_MIXER_HOLD_NONE = 0, BUST_MIXER_HOLD_DUCK, BUST_MIXER_HOLD_FREEZE };

typedef struct {
	u32 rate;                   /* the device's rate */
	bust_voice voices[BUST_MIXER_VOICES];
	u32 next_voice;   /* the play count (bust_voice.started) */
	struct bust_music *music;   /* not owned */
	int music_volume;           /* 0..128 */
	int music_gain, sfx_gain;   /* the SOUND page's MUSIC and SFX volumes, 0..100 (the movies take neither) */
	bool hush;                  /* silent output (MUTE IN BACKGROUND), the movies included; the voices still advance */
	bool mono;                  /* both channels get the mean */
	int hold;                   /* BUST_MIXER_HOLD_* */
	int duck;                   /* DUCK's level, percent */
	/* The music's interpolation: the frames around the read position and the position's fraction past the first. */
	bust_pulled music_in;
	u32 music_phase;            /* in 2^-32 of a source frame */
	u32 music_speed;            /* the share of its own speed the music plays at, BUST_MIXER_SPEED_ONE or near it (netplay:
	                             * game/netpace.h); 0 holds the song where it is */
	/* The stream one voice plays (bust_mixer_play_stream): its reader, and its frames as the music's. */
	bust_mixer_stream_fn stream;
	void *stream_user;
	bust_pulled stream_in;
	s32 sum[BUST_MIXER_SUMS][BUST_MIXER_BLOCK * 2];   /* the block being mixed */
} bust_mixer;

void bust_mixer_init(bust_mixer *m, u32 device_rate);
/* Frees every voice's buffer. */
void bust_mixer_free(bust_mixer *m);

/* Starts a voice on `pcm` (malloc'd; the mixer takes it). A voice already on
 * `slot` (>= 0) is replaced, else a free one is used, else the oldest is
 * stolen. Returns the buffer the voice held before, for the caller to free
 * outside its lock (NULL if none). */
void *bust_mixer_play(bust_mixer *m, int slot, s16 *pcm, u32 frames, u32 rate, bool stereo,
	s32 loop_start, int vol_l, int vol_r);
/* The same on a mono clip's SPU-ADPCM blocks (`vag`, malloc'd, `size` bytes holding `frames` samples): the voice decodes
 * a block when its read position reaches it, and mixes the samples a voice on the whole clip decoded would. */
void *bust_mixer_play_vag(bust_mixer *m, int slot, u8 *vag, u32 size, u32 frames, u32 rate,
	s32 loop_start, int vol_l, int vol_r);
/* The same on a stream of stereo frames at `rate`, read as the voice plays (one stream at a time: a second one takes
 * the first's place). The voice ends with the stream, or when its slot is stopped; `read` is not called after either. */
void *bust_mixer_play_stream(bust_mixer *m, int slot, bust_mixer_stream_fn read, void *user, u32 rate, int vol_l, int vol_r);
void bust_mixer_set_slot_volume(bust_mixer *m, int slot, int vol_l, int vol_r);
void bust_mixer_stop_slot(bust_mixer *m, int slot);
/* Stops every sound voice (not a movie's), as the original's key-off of all voices (0x80034f84). */
void bust_mixer_stop_voices(bust_mixer *m);
/* The number of active voices (on `slot`, or on any slot for -2). */
int bust_mixer_active(bust_mixer const *m, int slot);

/* Starts, changes or ends (BUST_MIXER_HOLD_NONE) a hold; `duck` is DUCK's level in percent. */
void bust_mixer_set_hold(bust_mixer *m, int hold, int duck);

/* Sets the music player mixed in (NULL: none); the interpolation restarts. */
void bust_mixer_set_music(bust_mixer *m, struct bust_music *music);

/* Mixes `frames` stereo frames into `out`. The music player is read here,
 * so the caller holds the lock its hook takes. */
void bust_mixer_mix(bust_mixer *m, s16 *out, u32 frames);

#endif
