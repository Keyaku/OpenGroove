/* xacodec.h — an XA-ADPCM sound sector's sound, coded smaller and given back bit for bit.
 *
 * A Mode 2 Form 2 sound sector holds 18 sound groups of 128 bytes: 8 parameter bytes (written twice), then 112 bytes
 * that interleave eight sound units of 28 four-bit samples (format/xa.h). A unit's parameter byte names one of four
 * fixed two-tap filters and a range (a shift); each sample is a 4-bit correction to that filter's prediction. The
 * corrections look like noise to a byte-oriented coder (DEFLATE leaves a song at about three quarters of its size),
 * but they are not: the signal they decode to can be predicted better than the format's fixed filter does, and so can
 * the correction itself.
 *
 * The coder decodes the samples as it goes, as a player would. For each sample an adaptive filter (eight of the
 * channel's last samples; under stereo four of the other channel's too, the left's at the same time for the right)
 * predicts the next one; the distance from the ADPCM filter's own prediction to that one, in the unit's steps, tells
 * which corrections are likely. The correction is then coded by an adaptive range coder under that distance (in half
 * steps) and the filter's recent error. The parameter bytes are coded the same way under the channel's last ones.
 * Everything is integer arithmetic on the bytes before, so a decoder on any machine follows the encoder exactly.
 *
 * What is coded of a sector: each group's eight live parameter bytes (the group's bytes 4..11) and its 112 sound
 * bytes, 120 bytes a group in that order, 2160 a sector.
 *
 * A stream's model starts blank, or from a model trained on the whole sound the stream is a part of: a song is coded
 * in chunks a player can start from, and a blank model's first seconds cost a chunk a third of what the coder saves.
 * The trained model (its tables and filters, BUST_XAC_MODEL_BYTES written) is stored once beside the chunks. */
#ifndef BUST_PACK_XACODEC_H
#define BUST_PACK_XACODEC_H

#include "../util/bust_a_groove.h"

enum {
	BUST_XAC_GROUP = 120,
	BUST_XAC_SECTOR = 18 * BUST_XAC_GROUP,
};

enum { BUST_XAC_OWN = 8, BUST_XAC_CROSS = 4, BUST_XAC_TAPS = BUST_XAC_OWN + BUST_XAC_CROSS };

typedef struct { u16 c[16]; u16 total; } bust_xac_freq;

/* The model's state: what the encoder and the decoder both hold after the same bytes. */
typedef struct {
	/* the tables, one after another: a correction, by the predicted distance and the filter's recent error; a parameter
	 * byte's range under the last range; its other half under both */
	bust_xac_freq nib[64 * 8 + 16 + 256];
	s32 w[2][BUST_XAC_TAPS];             /* the adaptive filters' weights (16 fraction bits), a channel each */
	s32 hist[2][BUST_XAC_OWN];           /* a channel's last samples, the newest first */
	s32 dev[2];                          /* the filters' recent absolute error (8 fraction bits) */
	s32 left[4 + 28];                    /* the left's unit of the pair being coded, after the four samples before it */
	u8 last_par[2];
} bust_xac_model;

/* A starting model for the streams of the parts of `sound`: what the model holds on average over stretches of it. It is
 * trained on one stretch in four (BUST_XAC_TRAIN_RUN sectors of every BUST_XAC_TRAIN_EVERY such, each from a blank
 * model): what the streams then take is within a thousandth of a model trained on all of it. False without memory. */
bool bust_xac_train(u8 const *sound, u32 sectors, u8 const *stereo, bust_xac_model *m);

/* The same in steps, for a caller that runs the stretches on several threads: the stretches of `sectors` sectors, a
 * stretch's first sector and length, a stretch's counts and sums, and the model from every stretch's. */
enum {
	BUST_XAC_TRAIN_RUN = 64,
	BUST_XAC_TRAIN_EVERY = 4,
};
typedef struct {
	u32 count[64 * 8 + 16 + 256][16];
	s64 wsum[2][BUST_XAC_TAPS], dsum[2], units[2];
} bust_xac_stats;
static inline u32 bust_xac_train_parts(u32 sectors)
{
	u32 const span = BUST_XAC_TRAIN_RUN * BUST_XAC_TRAIN_EVERY;
	return (sectors + span - 1) / span;
}
static inline void bust_xac_train_span(u32 sectors, u32 part, u32 *first, u32 *n)
{
	*first = part * BUST_XAC_TRAIN_RUN * BUST_XAC_TRAIN_EVERY;
	*n = sectors - *first < BUST_XAC_TRAIN_RUN ? sectors - *first : BUST_XAC_TRAIN_RUN;
}
bool bust_xac_train_part(u8 const *sound, u32 sectors, u8 const *stereo, bust_xac_stats *t);
void bust_xac_train_finish(bust_xac_stats const *parts, u32 n, bust_xac_model *m);
/* A starting model's stored form, little-endian: every table's counts, the weights and the errors. Reading checks
 * what the coder relies on (false: not a model). */
enum { BUST_XAC_MODEL_BYTES = (64 * 8 + 16 + 256) * 32 + 2 * (BUST_XAC_TAPS + 1) * 4 };
void bust_xac_model_write(bust_xac_model const *m, u8 *out);
bool bust_xac_model_read(bust_xac_model *m, u8 const *in);

/* `sectors` sectors' sound (BUST_XAC_SECTOR bytes each) coded as one stream from the model `start` (NULL: blank);
 * stereo[i]: sector i is stereo (its coding byte's bit 0). A bust_alloc buffer, its length in *size; NULL without
 * memory. */
u8 *bust_xac_encode(u8 const *sound, u32 sectors, u8 const *stereo, bust_xac_model const *start, size_t *size);

/* A stream decoded a sector at a time (a player's thread: no allocation). */
typedef struct {
	bust_xac_model m;
	u8 const *in, *end;
	u32 range, code;
} bust_xac_decoder;

void bust_xac_decode_begin(bust_xac_decoder *d, u8 const *data, size_t size, bust_xac_model const *start);
/* The next sector's sound into out (BUST_XAC_SECTOR bytes); the caller knows how many the stream holds. False before
 * bust_xac_decode_begin. */
bool bust_xac_decode_sector(bust_xac_decoder *d, bool stereo, u8 *out);

#endif
