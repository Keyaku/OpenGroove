/* deflate.h — DEFLATE (RFC 1951) and zlib (RFC 1950) compression, for the
 * packer. LZ77 with hash chains and lazy matching, then per block the
 * cheapest of stored, fixed-Huffman and dynamic-Huffman coding. An input of
 * 2 MB or more is compressed in parts of 1 MB on the machine's processors.
 * Deterministic: the same input always gives the same bytes on any machine,
 * so a pack is reproducible. */
#ifndef BUST_PACK_DEFLATE_H
#define BUST_PACK_DEFLATE_H

#include "../util/bust_a_groove.h"

/* Compresses `n` bytes to a raw DEFLATE stream. The buffer is the caller's to
 * free with `bust_free`; NULL on allocation failure. */
u8 *bust_deflate(u8 const *src, size_t n, size_t *out_len);

/* The same inside a zlib wrapper (header, stream, Adler-32). */
u8 *bust_zlib_compress(u8 const *src, size_t n, size_t *out_len);

#endif
