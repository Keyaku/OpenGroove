/* texture_png.h — a texture as PNG images, and back.
 *
 * An indexed texture is two images: the index plane as an 8-bit grayscale PNG
 * (the indices exactly), and the palette bank as an RGBA PNG, 256 wide, one row
 * per CLUT row. Each RGB555 colour is stored as its 8-bit expansion (bit
 * replication: reversible by taking the top five bits), a fully transparent
 * texel (colour 0, semi-transparency bit clear) as alpha 0, and a colour with
 * the semi-transparency bit as alpha 254 (opaque is 255). A direct texture is
 * one RGBA PNG whose alpha follows the same rule. Nothing the renderer reads is
 * lost: `bust_texture_decode(bust_texture_encode(t))` equals `t`.
 */
#ifndef BUST_PACK_TEXTURE_PNG_H
#define BUST_PACK_TEXTURE_PNG_H

#include "../format/texture.h"

typedef struct {
	u8 *main_png; size_t main_len;   /* the index plane, or the RGBA image */
	u8 *pal_png; size_t pal_len;     /* the palette bank; NULL for a direct texture */
} bust_texture_pngs;

/* Encodes a texture. Free the buffers with bust_free. */
bool bust_texture_encode(bust_texture const *t, bust_texture_pngs *out);

/* Decodes a texture from its PNGs (`pal_png` NULL for a direct texture). */
bool bust_texture_decode(u8 const *main_png, size_t main_len, u8 const *pal_png, size_t pal_len,
	bust_texture *out);

#endif
