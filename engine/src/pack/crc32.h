/* crc32.h — CRC-32 (zlib/PNG/pack) and Adler-32 (zlib). */
#ifndef BUST_PACK_CRC32_H
#define BUST_PACK_CRC32_H

#include "../util/bust_a_groove.h"

/* The CRC-32 of `n` bytes, continuing from `crc` (start with 0). */
u32 bust_crc32(u32 crc, void const *data, size_t n);

/* The Adler-32 of `n` bytes, continuing from `adler` (start with 1). */
u32 bust_adler32(u32 adler, void const *data, size_t n);

#endif
