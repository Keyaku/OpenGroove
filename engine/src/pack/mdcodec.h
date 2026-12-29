/* mdcodec.h — a movie's MDEC frames, coded smaller and given back bit for bit.
 *
 * A version 2 frame (format/mdec.h) spends ten bits on every block's DC value, and codes each block's AC coefficients
 * with one fixed table of (run, level) codes, whatever the picture and whatever the frame before held. The coder reads
 * a frame's codes back into its blocks' quantised coefficients and codes those with an adaptive binary range coder:
 *
 *   a block the same as the frame before's   one decision
 *   the DC                                   its distance from a prediction: the blocks to the left and above (the
 *                                            gradient's median), or the frame before's value moved by how that
 *                                            prediction changed, whichever served those two neighbours better
 *   the AC coefficients, in zig-zag order    after each one, whether the block ends; then, a position at a time,
 *                                            whether it is zero; then the sign and the size. Each decision's
 *                                            probability is kept by position and by what the two neighbours and the
 *                                            frame before hold at that position
 *
 * Everything is integer arithmetic on the frames before, so a decoder on any machine follows the encoder exactly. A
 * frame's bytes come back from its coefficients because the stream is the shortest one for them: the table's code
 * wherever it has one, the escape elsewhere, the end code `0111111111` after the last block, zeros to the frame's
 * length. A frame that is not that (another version, a code the table does not hold, an escape where the table has a
 * code, a level of zero) is refused, and its caller keeps its bytes as they are. What follows the last block is coded
 * as it is when it is not the end code and zeros. */
#ifndef BUST_PACK_MDCODEC_H
#define BUST_PACK_MDCODEC_H

#include "../util/bust_a_groove.h"

typedef struct bust_mdc bust_mdc;

/* A coder's state, for one stream's encoding or decoding. NULL without memory. */
bust_mdc *bust_mdc_new(void);
void bust_mdc_free(bust_mdc *c);

/* The stream's next frame: its `size` bytes as the movie's chunks carry them (the 8-byte header, the codes), of a
 * picture width x height. False, and nothing coded, when the frame is one the coder refuses (above) or memory ran
 * out. */
bool bust_mdc_encode_frame(bust_mdc *c, u8 const *frame, size_t size, int width, int height);
/* The stream of the frames encoded (a bust_alloc buffer, its length in *size); NULL without memory. The coder is
 * done with. */
u8 *bust_mdc_encode_end(bust_mdc *c, size_t *size);
/* The same for the frames encoded since the start or the part before, and the coder goes on: the frames after make the
 * next part, coded from what the coder holds of every frame before. A movie read a piece at a time is coded so (five
 * bytes a part more than one stream). */
u8 *bust_mdc_encode_part(bust_mdc *c, size_t *size);

/* A stream's frames again, in order; `data` stays the caller's and must outlive the decoding. Called again on the same
 * coder, it goes on with the next part of a stream made in parts (bust_mdc_encode_part), which must come in order. */
void bust_mdc_decode_begin(bust_mdc *c, u8 const *data, size_t size);
/* The next frame's `size` bytes into out, with the picture's size its encoder was given. False on a damaged stream
 * (a frame that does not fit its length, a value out of range) or without memory. */
bool bust_mdc_decode_frame(bust_mdc *c, int width, int height, u8 *out, size_t size);

#endif
