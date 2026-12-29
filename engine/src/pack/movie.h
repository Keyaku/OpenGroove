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
 * Unpacking gives every byte back. A file the coder gains nothing on (no frame taken) is the packed form alone.
 *
 * That entry is unpacked whole. The chunked entry is the same content in runs of BUST_MOVIE_CHUNK sectors (a second of
 * the movie), for a player that holds a few runs at a time and reads the next from the pack as it plays (the entry is
 * stored, not deflated; format/str.h):
 *
 *   "MOV2", u32 the sectors, u32 the sectors a chunk (the last one's are what is left), u32 the chunks,
 *     u32 the longest chunk's bytes, u32 the longest packed form's
 *   a chunk's index, 12 bytes each: u32 its offset from the entry's start, u32 its length, u32 its bytes' CRC-32
 *   the chunks: u32 the packed form's length, u32 its deflated length, u32 the stream part's length;
 *     the chunk's sectors' packed form, deflated; the part of the frames' stream
 *
 * The frames' stream is one coder's, cut into parts (mdcodec.h bust_mdc_encode_part): a chunk's part holds the frames
 * whose first sector is in the chunk, coded from every frame before, so the chunks are unpacked in order from the first
 * and cost five bytes each beside the whole stream. A frame's later sectors may lie in the next chunk. Without the coder
 * (a pack made quickly) no part is there and the forms hold every byte. */
#ifndef BUST_PACK_MOVIE_H
#define BUST_PACK_MOVIE_H

#include "../util/bust_a_groove.h"

/* `sectors` raw sectors as a movie's entry (a bust_alloc buffer, its length in *size): the form above, or the packed
 * form alone. NULL without memory. */
u8 *bust_movie_pack(u8 const *raw, u32 sectors, size_t *size);

/* The chunked entry of `sectors` raw sectors in chunks of `per` (BUST_MOVIE_CHUNK for a pack; a bust_alloc buffer, its
 * length in *size), the frames through their coder when `coded`. NULL without memory or without sectors. */
u8 *bust_movie_pack_chunks(u8 const *raw, u32 sectors, u32 per, bool coded, size_t *size);

/* Whether the bytes are any of the three (a packed form, the whole entry, the chunked one). */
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

/* A chunked entry read a chunk at a time, by a player's thread: nothing is allocated after the start. */
enum {
	BUST_MOVIE_CHUNK = 150,       /* the sectors a chunk when packing: a second of a movie */
	BUST_MOVIE_PER_MAX = 1200,    /* the most a reader takes */
	BUST_MOVIE_HEAD = 24,
	BUST_MOVIE_INDEX = 12,
};
typedef struct { u32 sectors, per, chunks, longest, form; } bust_movie_head;
/* The entry's first BUST_MOVIE_HEAD bytes: false when they are not a chunked entry's. */
bool bust_movie_head_read(u8 const *data, size_t size, bust_movie_head *h);
typedef struct bust_movie_stream bust_movie_stream;
/* A reader from the header and the index after it (chunks x BUST_MOVIE_INDEX bytes, copied); `entry_size` bounds the
 * chunks' places, `sums` as bust_cds_unpack's. NULL without memory or on an index that lies. */
bust_movie_stream *bust_movie_stream_new(bust_movie_head const *h, u8 const *index, u64 entry_size, bool sums);
/* Chunk k's place in the entry. */
bool bust_movie_stream_place(bust_movie_stream const *s, u32 k, u32 *offset, u32 *length);
/* The next chunk's sectors (the first, then each after the one before) from its `length` bytes into out, which holds a
 * chunk's sectors; *sectors their count. False on a damaged chunk, and from then on. */
bool bust_movie_stream_next(bust_movie_stream *s, u8 const *chunk, size_t length, u8 *out, u32 *sectors);
void bust_movie_stream_free(bust_movie_stream *s);

#endif
