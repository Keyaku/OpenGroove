/* mixer.h — the audio mix: the sound voices and the music, resampled to the
 * device's rate and summed.
 *
 * Portable and lock-free by itself: the platform calls `bust_mixer_mix` from
 * its audio thread and every other function under the same lock.
 *
 * Resampling is linear interpolation at `step = source rate / device rate`.
 * The read positions are doubles: a float position loses the step's fraction
 * once it passes 2^20 source frames (ulp 0.125 against a step of 0.857), and
 * a long voice (the opening movie's 1.5 M frames) then plays at a pitch that
 * moves with its position.
 *
 * The music is pulled from the player as a stream: the interpolation's two
 * frames and its phase carry from one mix call to the next, so a block
 * boundary is not a discontinuity and the music plays at exactly its rate.
 */
#ifndef BUST_APP_MIXER_H
#define BUST_APP_MIXER_H

#include "../util/bust_a_groove.h"

struct bust_music;

/* the SPU's 24 voices (both dancers' claps on a beat, the crowd's two loops and the rest need more than 16) */
enum { BUST_MIXER_VOICES = 24 };
/* The music is read from the player in blocks this size, so the player's
 * position runs at most one block ahead of the mix. */
enum { BUST_MIXER_MUSIC_BLOCK = 64 };

/* The voice slot of a movie's sound: cut when the movie stops. */
enum { BUST_MIXER_SLOT_MOVIE = 0x100 };
/* The voice of the selects' pointer moves (each cuts the last). */
enum { BUST_MIXER_SLOT_HOVER = 0x101 };

/* One voice: a PCM buffer being played. */
typedef struct {
	s16 *pcm;       /* owned by the mixer */
	u32 frames;
	u32 rate;
	f64 pos;        /* the read position in source frames */
	f64 step;       /* source frames per output frame: rate / device rate */
	int vol_l, vol_r;   /* 0..128 */
	s32 loop_start; /* the frame a looping voice restarts at, -1 plays once */
	int slot;       /* the original's voice slot, or -1: a new clip on a slot cuts the old one */
	bool stereo;    /* `pcm` is interleaved left / right */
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
	/* The music's interpolation: the two source frames around the read
	 * position and the position's fraction past `music_a`. */
	s16 music_a[2], music_b[2];
	f64 music_phase;
	f64 music_speed;            /* the share of its own speed the music plays at: 1, or near it (netplay: game/netpace.h) */
	/* The block read from the player and the next frame of it to use. */
	s16 music_buf[BUST_MIXER_MUSIC_BLOCK * 2];
	u32 music_buf_n, music_buf_pos;
} bust_mixer;

void bust_mixer_init(bust_mixer *m, u32 device_rate);
/* Frees every voice's buffer. */
void bust_mixer_free(bust_mixer *m);

/* Starts a voice on `pcm` (malloc'd; the mixer takes it). A voice already on
 * `slot` (>= 0) is replaced, else a free one is used, else the oldest is
 * stolen. Returns the buffer the voice held before, for the caller to free
 * outside its lock (NULL if none). */
s16 *bust_mixer_play(bust_mixer *m, int slot, s16 *pcm, u32 frames, u32 rate, bool stereo,
	s32 loop_start, int vol_l, int vol_r);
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
