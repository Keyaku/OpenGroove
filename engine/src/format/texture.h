/* texture.h — a decoded texture, and the legacy TIM reader that makes one.
 *
 * A texture is an index plane (4 or 8 bits per texel) plus a bank of palette
 * rows of RGB555 colours, or a direct RGBA plane. The renderer draws from this
 * form; where it comes from is separate: `bust_tim_decode` reads the console's
 * TIM (the packer's side), and the pack reads the same values from PNGs
 * (`pack/texture_png.h`).
 */
#ifndef BUST_FORMAT_TEXTURE_H
#define BUST_FORMAT_TEXTURE_H

#include "../util/bust_a_groove.h"

typedef struct {
	u32 id;
	u32 w, h;
	bool direct;        /* true: 16bpp direct colour plane */
	u8  *index;         /* 4/8bpp index plane, w*h bytes (NULL when direct) */
	u8  *rgba;          /* 16bpp direct plane, w*h*4 bytes (NULL when indexed) */
	u32 clut_count;     /* number of CLUT rows */
	u16 *clut;          /* clut_count * 256 RGB555 entries */
} bust_texture;

/* Decodes a TIM image. False when it is not a readable TIM. The buffers are
 * the caller's (free with bust_texture_free). */
bool bust_tim_decode(void const *tim, size_t tim_size, bust_texture *out);

void bust_texture_free(bust_texture *t);

#endif
