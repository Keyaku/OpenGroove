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

/* What draws a texture (bust_texture.scene): a part of the 3D scene, or the 2D layer's lettering (a font's glyphs, a
 * sheet of words: gfx.h bust_gfx_lettering). */
enum { BUST_SCENE_NONE = 0, BUST_SCENE_STAGE, BUST_SCENE_DANCER, BUST_SCENE_EFFECT, BUST_SCENE_TEXT };

typedef struct {
	u32 id;
	u32 w, h;
	bool direct;        /* true: 16bpp direct colour plane */
	u8  *index;         /* 4/8bpp index plane, w*h bytes (NULL when direct) */
	u8  *rgba;          /* 16bpp direct plane, w*h*4 bytes (NULL when indexed) */
	u8  *nib;           /* in place of `index`, where the renderer holds the plane for a chip that reads four bits a texel
	                     * (gfx.c tex_pack): two texels a byte, the left one in the low bits, rows of bust_texture_nib_row
	                     * bytes */
	bool plain;         /* a direct plane whose every texel is drawn with its STP bit clear (alpha 255: a movie's picture), said
	                     * by who made it: the plane is not read to find that out */
	u32 clut_count;     /* number of CLUT rows */
	u16 *clut;          /* clut_count * 256 RGB555 entries */
	u8 scene;           /* BUST_SCENE_*: what draws it (0: the 2D layer's other art); TEXTURE UPSCALING scales by it */
	u8 scale;           /* the GPU back ends hold its plane at this many times its size (gfx.c sets it; 0 or 1 as it is) */
	u8 method;          /* by this upscale.h method (gfx.c sets it with the scale) */
	u8 *scaled;         /* that plane (its stand-in, the texels repeated, until gfx.c's threads have made it), held a while after its
	                     * last use and while it has live cells (gfx.c tex_scaled) */
	bool classed;       /* its scaled plane holds each new texel's blend above its index (upscale.h ADAPTIVE; gfx.c sets it) */
	/* gfx.c's, for the scaled plane, which is made off the drawing thread once its texels' rows are known (gfx.c up_*) */
	u32 serial;         /* the scaled plane's identity: a work queued under another is dropped */
	u16 dirty[4];       /* the cells x0, y0 to x1, y1 (the end past the last) whose rows changed since they were scaled; x1 0: none */
	u8 writes;          /* its blocks written, counted: a plane scaled from an older count is stale */
	bool pending;       /* a work of it is queued or being run */
	bool real;          /* the back end holds its scaled plane, not the stand-in (its texels repeated): the dirty cells alone are
	                     * scaled again */
	u8 const *patch;    /* while gfx.c sends a part of the scaled plane that it does not hold whole: the part's new texels, rows of
	                     * patch_at[2] * scale (gpu_draw.c bust_gpu_scaled_part) */
	s16 patch_at[4];    /* the part's first texel and its size in texels; it wraps past the texture's edges */
	u32 dump;           /* BUST_TEX_DUMP: its number there + 1 */
	bool live;          /* some cell of it is live (row_cells BUST_TEX_CELL_LIVE) */
	u32 *row_cells;     /* for each cell of 4 x 4 texels (rows of (w + 3) / 4), the palette rows it has been drawn with, bit r for
	                     * row r (rows past 30 as 30), and BUST_TEX_CELL_LIVE where a block was written into it while the texture
	                     * was up (a blink, a stage's texel animation); NULL while unknown. The scaler compares a cell's colours
	                     * in those rows, and leaves a live cell's texels as they are. */
} bust_texture;

#define BUST_TEX_CELL_LIVE 0x80000000u

/* A row of a four-bit plane `w` texels wide, in bytes: whole runs of 16, what a chip reads a row by. */
static inline size_t bust_texture_nib_row(u32 const w) { return ((size_t)w + 31) / 32 * 16; }

/* Decodes a TIM image. False when it is not a readable TIM. The buffers are
 * the caller's (free with bust_texture_free). */
bool bust_tim_decode(void const *tim, size_t tim_size, bust_texture *out);

/* Cuts an indexed texture down to the rectangle x, y, w, h of it. False (the texture as it was) when the rectangle is not
 * inside it, without memory, or for a direct texture. */
bool bust_texture_crop(bust_texture *t, u32 x, u32 y, u32 w, u32 h);

void bust_texture_free(bust_texture *t);

#endif
