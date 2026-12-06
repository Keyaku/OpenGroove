/* audio.h — the engine's audio output.
 *
 * Two sources:
 *  - SFX: the VAB/VAG banks inside the character and stage DFS containers.
 *    VAG bodies are SPU-ADPCM (16-byte blocks). The playback rate comes from
 *    the VAB's tone table (per-VAG centre note), a per-file constant would
 *    be wrong:
 *        rate = round(44100 * 2 ** ((60 - centre) / 12))
 *  - Music: the XA streams on the disc, played by music.h.
 */
#ifndef BUST_FORMAT_AUDIO_H
#define BUST_FORMAT_AUDIO_H

#include "formats.h"

/* Decodes a whole DFS entry that holds a SEDT audio bank into named clips.
 * `bank_out` receives an array of {name, pcm, frames, rate}. */
typedef enum { BUST_SOUND_PCM = 0, BUST_SOUND_VAG, BUST_SOUND_FLAC } bust_sound_src;

typedef struct {
	char name[32];
	s16 *pcm;         /* resident samples, or NULL: the clip is kept as `src` and decoded when played (bust_sound_samples) */
	u32 frames;
	u32 rate;
	s32 loop_start;   /* the sample a looping clip restarts at (VAG flags 4 / 3), -1 plays once */
	u8 *src;          /* the clip as stored: SPU-ADPCM blocks (the disc's VAG, 3.5 times smaller than the samples) or a pack's FLAC */
	u32 src_size;
	u8 src_kind;      /* bust_sound_src */
} bust_sound;

/* The clip's `frames` samples: its resident PCM, or its source decoded into a new buffer left in *owned (bust_free it after
 * use; *owned is NULL when nothing was decoded). NULL when the source does not decode. */
s16 const *bust_sound_samples(bust_sound const *s, s16 **owned);

/* A cue of a sound bank: the original's cue id (SfxEntry.cue, the third table
 * of a SEDT bank: one 8-byte record {u16 cue, u16 params, u32 extra} per VAB
 * program) resolved to the clip it plays. `rate` is the clip's playback rate
 * at the cue's default note, `volume` the default 0..127. */
typedef struct {
	u16 cue;
	int sound;       /* index into `sounds`, or -1 when the program has no tone for the note */
	u32 rate;
	int volume;
	int bank;        /* which bank of the SEDT the cue's table belongs to */
	int gain;        /* the VAB's master volume x the program's volume x the tone's, 0..127^3 (BUST_SOUND_GAIN_FULL) */
	u8 pan_tone;     /* the tone's pan and the program's, 0..127 (64 the centre) */
	u8 pan_prog;
} bust_sound_cue;

enum { BUST_SOUND_GAIN_FULL = 127 * 127 * 127 };

typedef struct {
	bust_sound *sounds;
	int count;
	bust_sound_cue *cues;
	int cue_count;
} bust_sound_bank;

/* Decodes every VAB in a SEDT bank. `out` is filled with newly allocated
 * buffers; free with bust_sound_bank_free. */
bool bust_sound_decode_sedt(bust_sound_bank *out, u8 const *data, size_t size);
void bust_sound_bank_free(bust_sound_bank *b);

#endif
