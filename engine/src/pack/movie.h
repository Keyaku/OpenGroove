/* movie.h — a movie's file of raw CD sectors in the pack: its packed form (cdsector.h) with the video frames' bitstreams
 * through their coder (mdcodec.h).
 *
 * A movie's video sector is a 32-byte chunk header and 2016 bytes of its frame's bitstream (format/str.h); a frame is
 * its chunks' bytes in order, cut to the length the headers give, zeros after it. The frames that are that and that
 * the coder takes go through it as one stream, in the file's order; their sectors keep the chunk header alone.
 *
 *   "MOV1", u32 the packed form's length, u32 the stream's
 *   the packed form (cdsector.h, the coded frames' sectors marked: their data after the header apart)
 *   the frames' stream (mdcodec.h)
 *
 * Unpacking gives every byte back. A file the coder gains nothing on (no frame taken) is the packed form alone. */
#ifndef BUST_PACK_MOVIE_H
#define BUST_PACK_MOVIE_H

#include "../util/bust_a_groove.h"

/* `sectors` raw sectors as a movie's entry (a bust_alloc buffer, its length in *size): the form above, or the packed
 * form alone. NULL without memory. */
u8 *bust_movie_pack(u8 const *raw, u32 sectors, size_t *size);

/* Whether the bytes are either form. */
bool bust_movie_is(u8 const *data, size_t size);

/* The raw sectors again (a bust_alloc buffer, *size bytes), or NULL when the entry is damaged. `sums` as
 * bust_cds_unpack's. */
u8 *bust_movie_unpack(u8 const *data, size_t data_size, bool sums, size_t *size);

/* The same in two steps, for a player that must not wait for the frames: first the sectors with zeros where the coded
 * frames' bitstreams go and without the sums (every other byte, the sound's sectors among them, is there), then the
 * frames a call at a time, in the file's order, which any thread may make. `*fill` is NULL when nothing is left to
 * fill (a packed form alone); `data` must outlive it. */
typedef struct bust_movie_fill bust_movie_fill;
u8 *bust_movie_unpack_begin(u8 const *data, size_t data_size, size_t *size, bust_movie_fill **fill);
/* The next coded frame's bitstream into its sectors of `sectors` (bust_movie_unpack_begin's). `*ready`: the sectors
 * from the first that are now whole. False after the last frame or on a damaged stream, with *ready every sector (a
 * damaged stream's other frames stay zeros, which no decoder takes for a frame). */
bool bust_movie_fill_next(bust_movie_fill *f, u8 *sectors, u32 *ready);
void bust_movie_fill_end(bust_movie_fill *f);

#endif
