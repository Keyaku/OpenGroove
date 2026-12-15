/* xacodec.h — an XA-ADPCM sound sector's sound, coded smaller and given back bit for bit.
 *
 * A Mode 2 Form 2 sound sector holds 18 sound groups of 128 bytes: 8 parameter bytes (written twice), then 112 bytes
 * that interleave eight sound units of 28 four-bit samples (format/xa.h). A unit's parameter byte names one of four
 * fixed two-tap filters and a range (a shift); each sample is a 4-bit correction to that filter's prediction. The
 * corrections look like noise to a byte-oriented coder (DEFLATE leaves a song at about three quarters of its size),
 * but they are not: the signal they decode to can be predicted better than the format's fixed filter does, and so can
 * the correction itself.
 *
 * The coder decodes the samples as it goes, as a player would. For each sample two adaptive filters, one after the
 * other, predict the next one. The first reads eight of the channel's last samples and, under stereo, eight of the
 * other channel's: for the right channel the left's from four samples after the one being coded to three before it
 * (the left's unit of the pair is decoded first, so its later samples are known), for the left the right's last ones.
 * The second predicts what the first leaves: from its last 32 errors and, for the right channel, eight of the left's
 * around the same time. The distance from the ADPCM filter's own prediction to the two filters' sum, in the unit's
 * steps, tells which corrections are likely. The correction is then coded by an adaptive range coder under that
 * distance (in half steps) and the filters' recent error. The parameter bytes are coded the same way under the
 * channel's last ones. Everything is integer arithmetic on the bytes before, so a decoder on any machine follows the
 * encoder exactly.
 *
 * Two versions of the model: 4 is the one above; 3, what packs were made with before it, has the first filter alone
 * with four of the other channel's samples and none of the left's later ones. A stream is decoded by the version it
 * was coded with (BUST_XAC_VERSION is what is coded now).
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

enum {
	BUST_XAC_VERSION = 4,
	BUST_XAC_OWN = 8, BUST_XAC_CROSS = 8, BUST_XAC_TAPS = BUST_XAC_OWN + BUST_XAC_CROSS,
	BUST_XAC_ERRS = 32, BUST_XAC_ERRS_CROSS = 8, BUST_XAC_TAPS2 = BUST_XAC_ERRS + BUST_XAC_ERRS_CROSS,
	BUST_XAC_CONTEXTS = 64 * 8 + 16 + 256,
};

typedef struct { u16 c[16]; u16 total; } bust_xac_freq;

/* The model's state: what the encoder and the decoder both hold after the same bytes. */
typedef struct {
	/* the tables, one after another: a correction, by the predicted distance and the filters' recent error; a parameter
	 * byte's range under the last range; its other half under both */
	bust_xac_freq nib[BUST_XAC_CONTEXTS];
	s32 w[2][BUST_XAC_TAPS];             /* the first filter's weights (16 fraction bits), a channel each */
	s32 w2[2][BUST_XAC_TAPS2];           /* the second's */
	s16 ws[2][BUST_XAC_TAPS];            /* version 4 predicts with the weights' upper bits (12 fraction bits) */
	s16 ws2[2][BUST_XAC_TAPS2];
	s64 energy[2], energy2[2];           /* version 4: the squares of hist and of errs, summed */
	s16 hist[2][BUST_XAC_OWN];           /* a channel's last samples, the newest first */
	s16 errs[2][BUST_XAC_ERRS];          /* the first filter's last errors, the newest first */
	s32 dev[2];                          /* the prediction's recent absolute error (8 fraction bits) */
	s16 left[4 + 28];                    /* the left's unit of the pair being coded, after the four samples before it */
	s16 left_errs[4 + 28];               /* and the first filter's errors on them */
	u8 last_par[2];
	u8 version;                          /* 3 or 4 */
} bust_xac_model;

/* A starting model for the streams of the parts of `sound`: what the model holds on average over stretches of it. It is
 * trained on one stretch in four (BUST_XAC_TRAIN_RUN sectors of every BUST_XAC_TRAIN_EVERY such, each from a blank
 * model): what the streams then take is within a thousandth of a model trained on all of it. `version`: the model's
 * (BUST_XAC_VERSION for a new pack). False without memory. */
bool bust_xac_train(u8 const *sound, u32 sectors, u8 const *stereo, int version, bust_xac_model *m);

/* The same in steps, for a caller that runs the stretches on several threads: the stretches of `sectors` sectors, a
 * stretch's first sector and length, a stretch's counts and sums, and the model from every stretch's. */
enum {
	BUST_XAC_TRAIN_RUN = 64,
	BUST_XAC_TRAIN_EVERY = 4,
};
typedef struct {
	u32 count[BUST_XAC_CONTEXTS][16];
	s64 wsum[2][BUST_XAC_TAPS], w2sum[2][BUST_XAC_TAPS2], dsum[2], units[2];
	int version;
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
bool bust_xac_train_part(u8 const *sound, u32 sectors, u8 const *stereo, int version, bust_xac_stats *t);
void bust_xac_train_finish(bust_xac_stats const *parts, u32 n, bust_xac_model *m);
/* A starting model's stored form, little-endian: every table's counts, then a channel's weights and error after the
 * other's (version 3: twelve weights of the first filter; version 4: sixteen, then the second filter's forty).
 * bust_xac_model_bytes: a version's length (0: not a version); BUST_XAC_MODEL_BYTES holds any. Reading checks what the
 * coder relies on (false: not a model). */
enum {
	BUST_XAC_MODEL_BYTES_3 = BUST_XAC_CONTEXTS * 32 + 2 * (12 + 1) * 4,
	BUST_XAC_MODEL_BYTES = BUST_XAC_CONTEXTS * 32 + 2 * (BUST_XAC_TAPS + 1 + BUST_XAC_TAPS2) * 4,
};
static inline size_t bust_xac_model_bytes(int version)
{
	return version == 4 ? (size_t)BUST_XAC_MODEL_BYTES : version == 3 ? (size_t)BUST_XAC_MODEL_BYTES_3 : 0;
}
void bust_xac_model_write(bust_xac_model const *m, u8 *out);
bool bust_xac_model_read(bust_xac_model *m, u8 const *in, int version);

/* `sectors` sectors' sound (BUST_XAC_SECTOR bytes each) coded as one stream from the model `start` (NULL: a blank one
 * of BUST_XAC_VERSION; bust_xac_blank gives a blank one of another version);
 * stereo[i]: sector i is stereo (its coding byte's bit 0). A bust_alloc buffer, its length in *size; NULL without
 * memory. */
void bust_xac_blank(bust_xac_model *m, int version);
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
