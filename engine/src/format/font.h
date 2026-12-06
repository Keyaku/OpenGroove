/* font.h — an OpenType font reader and glyph rasteriser (.claude/docs/engine/FONTS.md "The reader").
 *
 * The engine's own code (no third-party library), from the OpenType specification: the sfnt container, `head`, `maxp`,
 * `hhea`, `hmtx`, `cmap` (formats 4, 6 and 12), TrueType outlines (`loca` / `glyf`, simple and composite glyphs), CFF
 * outlines (`.otf`: Type 2 charstrings, name- or CID-keyed; font_cff.c) and kerning from GPOS pair adjustment (the 'kern'
 * feature; font_gpos.c), else the legacy `kern` table (format 0). CFF2, collections (.ttc), variations and hinting are not
 * read: such a font is refused with the reason, or draws its default instance unhinted.
 *
 * A font file is untrusted input: every offset is checked against the file, and a malformed glyph draws as nothing.
 * The rasteriser fills the outline with the nonzero rule into 8-bit coverage, by the exact area each edge covers in a pixel
 * (curves flattened to within 1/32 pixel).
 */
#ifndef BUST_FORMAT_FONT_H
#define BUST_FORMAT_FONT_H

#include <stdbool.h>
#include <stddef.h>

#include "../util/bust_a_groove.h"

typedef struct bust_font bust_font;

/* A font from a file's bytes (copied; the caller may free them). NULL with the reason in err. */
bust_font *bust_font_open(u8 const *data, size_t size, char *err, size_t es);
/* A font from a file. */
bust_font *bust_font_load(char const *path, char *err, size_t es);
void bust_font_close(bust_font *f);

/* The design metrics, in font units: units per em, the ascender (above the baseline, positive), the descender (below,
 * negative) and the line gap (hhea). */
typedef struct { int units_per_em, ascender, descender, line_gap, glyph_count; } bust_font_metrics;
bust_font_metrics bust_font_get_metrics(bust_font const *f);

/* The glyph of a Unicode code point, 0 (.notdef) when the font has none. */
int bust_font_glyph(bust_font const *f, u32 codepoint);
/* The advance width and left side bearing of a glyph, in font units. */
int bust_font_advance(bust_font const *f, int glyph);
/* The kerning between two glyphs in font units: GPOS pair adjustment when the font has a 'kern' feature, else the `kern`
 * table (0 without either). */
int bust_font_kerning(bust_font const *f, int left, int right);

/* One glyph drawn: coverage 0..255, `w` x `h`, row by row; (left, top) is the bitmap's top-left corner relative to the pen
 * on the baseline, in pixels, y down (top is usually negative). Empty glyphs (a space) have w = h = 0. */
typedef struct { int w, h, left, top; u8 *pixels; } bust_font_bitmap;

/* Draws a glyph at `px_per_em` pixels to the em, its outline shifted right by `shift_x` pixels (0..1, for sub-pixel
 * placement). False for a glyph the font cannot draw (out of range, malformed, or an outline type it does not read). */
bool bust_font_render(bust_font const *f, int glyph, f32 px_per_em, f32 shift_x, bust_font_bitmap *out);
void bust_font_bitmap_free(bust_font_bitmap *b);

/* The glyph's outline as straight edges in pixels, y down, relative to the pen (curves flattened as the rasteriser does):
 * `count` edges of 4 floats (x0, y0, x1, y1) into `edges` (allocated, bust_free). For tests and measurements. */
bool bust_font_edges(bust_font const *f, int glyph, f32 px_per_em, f32 **edges, int *count);

#endif
