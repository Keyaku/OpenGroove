/* font_int.h — the font reader's internals shared by font.c (the container, metrics, TrueType outlines, the rasteriser),
 * font_cff.c (CFF outlines) and font_gpos.c (GPOS kerning). Not part of the engine's interface: use font.h. */
#ifndef BUST_FORMAT_FONT_INT_H
#define BUST_FORMAT_FONT_INT_H

#include <pthread.h>
#include <stdio.h>

#include "font.h"

/* A CFF INDEX: `count` objects; object i spans data + off[i] .. data + off[i + 1] (offsets 1-based in the file, read
 * from `offs`, `offsize` bytes each); `end` is the first byte after it. Absolute file offsets. */
typedef struct { u32 count, offsize, offs, data, end; } font_cff_index;

struct bust_font {
	u8 *data;
	u32 size;
	u32 glyf, glyf_len, loca, loca_len, hmtx, hmtx_len, kern, kern_len;
	u32 cmap;                /* the chosen cmap subtable (0: none) */
	u32 cmap_len;
	int cmap_format;
	int units_per_em, loca_long, glyph_count, n_hmetrics, ascender, descender, line_gap;
	bool truetype;           /* glyf outlines */
	/* A large glyf table left in the file (bust_font_load): `data` is the file's other tables, a glyph's outline is read
	 * at its first use and kept, and glyf is 0 (an outline's place counts from the table's start). */
	FILE *glyf_file;         /* NULL: the outlines are in `data` */
	u32 glyf_at;             /* the table's place in the file */
	u8 **glyf_held;          /* [glyph_count]: a glyph's outline once read */
	pthread_mutex_t glyf_mu; /* the file's place and glyf_held, between threads */
	/* CFF outlines (font_cff.c) */
	bool cff;
	u32 cff_end;                 /* the CFF table's end */
	font_cff_index charstrings, gsubrs;
	int fd_count;                /* 1 for a name-keyed font; a CID font's FDArray count */
	font_cff_index *fd_subrs;    /* each font DICT's local subroutines (count 0: none) */
	u32 fdselect;                /* a CID font's FDSelect (0: none) */
	int fdselect_format;
	/* GPOS kerning (font_gpos.c): the 'kern' feature's lookups, by index into the lookup list */
	u32 gpos, gpos_len, gpos_lookups;
	u16 *kern_lookups;
	int kern_lookup_count;
};

/* off .. off + n lies in the file */
static inline bool font_in(bust_font const *f, u32 off, u32 n) { return off <= f->size && n <= f->size - off; }

/* {a, b, c, d, e, f}: x' = a x + c y + e, y' = b x + d y + f (font units to pixels, y down) */
typedef struct { f32 a, b, c, d, e, f; } font_xform;

/* An outline as straight edges (x0, y0, x1, y1 in pixels); horizontal edges are dropped. */
typedef struct { f32 *e; int n, cap; bool bad; } font_edges;
void font_edge(font_edges *E, f32 x0, f32 y0, f32 x1, f32 y1);
void font_cubic(font_edges *E, f32 x0, f32 y0, f32 x1, f32 y1, f32 x2, f32 y2, f32 x3, f32 y3);

/* font_cff.c: reads the CFF table (false: malformed or a kind it does not read, reason in *why); a glyph's outline */
bool font_cff_open(bust_font *f, u32 off, u32 len, char const **why);
bool font_cff_edges(bust_font const *f, int glyph, font_xform m, font_edges *E);
void font_cff_free(bust_font *f);

/* font_gpos.c: the GPOS table's 'kern' lookups (a font without them keeps kern_lookup_count 0); a pair's kerning */
void font_gpos_open(bust_font *f, u32 off, u32 len);
bool font_gpos_kerning(bust_font const *f, int left, int right, int *value);
void font_gpos_free(bust_font *f);

#endif
