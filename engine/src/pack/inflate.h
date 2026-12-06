/* inflate.h — DEFLATE (RFC 1951) and zlib (RFC 1950) decompression.
 *
 * The engine's own implementation, so the engine reads PNG and the pack's compressed
 * entries with no third-party library. A canonical-code decoder: the codes of
 * ten bits or fewer are read by one table lookup from a 64-bit bit buffer, the
 * longer ones bit by bit.
 */
#ifndef BUST_PACK_INFLATE_H
#define BUST_PACK_INFLATE_H

#include "../util/bust_a_groove.h"

/* Inflates a raw DEFLATE stream into `dst` (capacity `cap`). On success
 * returns true and sets `*out_len` to the bytes written and `*used` (may be
 * NULL) to the input bytes consumed. False on corrupt input or when the
 * output does not fit. */
bool bust_inflate(u8 const *src, size_t n, u8 *dst, size_t cap, size_t *out_len, size_t *used);

/* A zlib stream: the 2-byte header, the deflate data, the Adler-32 (checked). */
bool bust_zlib_decompress(u8 const *src, size_t n, u8 *dst, size_t cap, size_t *out_len);

#endif
