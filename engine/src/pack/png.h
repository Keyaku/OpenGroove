/* png.h — PNG reading and writing (8-bit, non-interlaced).
 *
 * The pack stores index planes as 8-bit grayscale PNGs and palettes and direct
 * textures as RGBA PNGs, so any image tool opens them. The reader takes
 * grayscale (1 channel), RGB (3) and RGBA (4) at 8 bits per channel and checks
 * every chunk's CRC; the writer chooses each row's filter by the smallest sum
 * of absolute values and compresses with `deflate.h`.
 */
#ifndef BUST_PACK_PNG_H
#define BUST_PACK_PNG_H

#include "../util/bust_a_groove.h"

typedef struct {
	u32 width, height;
	int channels;        /* 1, 3 or 4 */
	u8 *pixels;          /* width * height * channels, rows top to bottom; free with bust_free */
} bust_image;

/* Decodes a PNG. False on anything it does not read (other depths, palettes,
 * interlacing) and on corruption. */
bool bust_png_decode(u8 const *data, size_t n, bust_image *out);

/* Encodes an image. The buffer is the caller's to free with `bust_free`. */
u8 *bust_png_encode(u8 const *pixels, u32 width, u32 height, int channels, size_t *out_len);

#endif
