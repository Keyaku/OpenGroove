/* texels.h — the kinds of texel a texture holds where, kept beside a GPU back end's copy of it (gfx_vk.c, gfx_gl.c), so
 * that a polygon of the painter's order can be drawn by the kinds it spans (VULKAN.md "The painter's order through the
 * depth buffer"). */
#ifndef BUST_GFX_TEXELS_H
#define BUST_GFX_TEXELS_H

#include "../format/texture.h"
#include "../util/bust_a_groove.h"

/* The kinds: transparent (never drawn), opaque, with the STP bit (blended by a blended polygon). */
enum {
	BUST_TEXELS_CLEAR = 1,
	BUST_TEXELS_OPAQUE = 2,
	BUST_TEXELS_STP = 4,
	BUST_TEXELS_ALL = BUST_TEXELS_CLEAR | BUST_TEXELS_OPAQUE | BUST_TEXELS_STP,
};

/* By cells of 4 x 4 texels. For each palette row the entries that are transparent, then the ones with the STP bit
 * (`trans`: four u64 each, eight a row). While no index is over 15 (4-bit art, with a palette row a polygon), a u16 a
 * cell: the entries its texels use. Else (`wide`: 8-bit art, with a row or two) a byte a cell and row: the kinds
 * themselves, as a direct texture's cells16. `ver`: the back end's count of changes when these last changed. */
typedef struct {
	bool wide;
	u16 *cells16;
	u8 *kinds;
	int kind_rows, trans_rows;   /* the rows `kinds` and `trans` were made for */
	u64 *trans;
	u32 ver;
	bool scaled;                 /* some cell holds a scaled plane's new texels' kinds (bust_texels_cells) */
} bust_texels;

void bust_texels_free(bust_texels *k);

/* The rows' transparent and STP entries from the palette. A change takes the next number of *count as k->ver: a
 * palette animated among colours of one kind is none. */
void bust_texels_palette(bust_texels *k, bust_texture const *t, int rows, u32 *count);

/* The cells the texels x, y, w, h of a tw x th texture touch, from its index plane (all of them the first time, or once
 * an index over 15 turns up) or a direct texture's alpha (0 transparent, 254 the STP bit, else opaque). `scale`: what the
 * back end holds the plane at (1 as it is). A scaled plane's cell holds the kinds of its new texels, which may be a
 * neighbour's (upscale.h), read from what the back end is being sent: the part or the plane gfx.c holds, the texels
 * themselves where they go up repeated (a stand-in, bust_texture.real unset: a sixteenth of the reading at 4X). Called
 * beside each upload, with the texture as it is uploaded. */
void bust_texels_cells(bust_texels *k, bust_texture const *t, int tw, int th, int rows, int scale, int x, int y, int w, int h, u32 *count);

/* Whether a new palette leaves every entry of the rows its kind: the cells of 8-bit art hold their texels' kinds under
 * the palette as it was, so one that changes them needs the plane again. */
bool bust_texels_palette_keeps(bust_texels const *k, bust_texture const *t, int rows);

/* The kinds a tw x th texture (mode 1 indexed, 2 direct) holds in u0..u1, v0..v1 under palette row `row`; every kind
 * when it cannot tell. Texels past an edge wrap, as the shaders' do: the cells on the other side (a box grown by a scaled
 * texture's margin at the sheet's edge asks for a strip of the far edge, not for the whole sheet). */
int bust_texels_of(bust_texels const *k, int mode, int tw, int th, int rows, int row, int u0, int v0, int u1, int v1);

/* A back end's memo of bust_texels_of's answers: a frame's polygons ask for the same boxes frame after frame (a floor's
 * tiles, a panel's quads), and an answer holds until the texture's kinds change (its `ver`). One entry a slot, the last
 * asked. */
enum { BUST_TEXELS_MEMO = 256 };
typedef struct { u32 id, ver; s16 box[4]; u16 row, tw, th, rows; u8 mode, kinds; } bust_texels_memo_entry;
typedef struct { bust_texels_memo_entry e[BUST_TEXELS_MEMO]; } bust_texels_memo;

/* bust_texels_of for the texture `id` (not 0), through the memo. */
int bust_texels_memo_of(bust_texels_memo *m, u32 id, bust_texels const *k, int mode, int tw, int th, int rows, int row, int u0, int v0, int u1, int v1);

#endif
