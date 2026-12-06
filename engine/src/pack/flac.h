/* flac.h — FLAC reading and writing (16-bit, one or two channels).
 *
 * The pack stores the music, the movie soundtracks and the sound-effect clips
 * as FLAC: lossless, universally playable, and about half the size of the
 * PCM. The reader decodes every subframe type (constant, verbatim, fixed,
 * LPC) and every stereo mode, and checks each frame's CRC-16, so it reads
 * files made by other encoders too. The writer makes fixed-predictor frames
 * with an optimised Rice partitioning and picks the stereo mode per frame.
 */
#ifndef BUST_PACK_FLAC_H
#define BUST_PACK_FLAC_H

#include "../util/bust_a_groove.h"

typedef struct {
	s16 *pcm;           /* interleaved, frames * channels samples; free with bust_free */
	u32 frames;
	int channels;
	u32 rate;
} bust_flac_audio;

bool bust_flac_decode(u8 const *data, size_t n, bust_flac_audio *out);

/* Encodes interleaved 16-bit PCM. The buffer is the caller's to free with
 * `bust_free`. */
u8 *bust_flac_encode(s16 const *pcm, u32 frames, int channels, u32 rate, size_t *out_len);

#endif
