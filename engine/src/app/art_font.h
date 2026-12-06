/* art_font.h — fonts cut from the menus' own lettering (.claude/docs/mechanics/FrontEnd.md "The menu label sheets' lettering").
 *
 * Two styles: HEADER (the screens' titles: MODE SELECT, CHARACTER SELECT, OPTION, SOUND, GAME; 18 rows) and ROW (the main
 * menu's entries: 1 / 2 PLAYER GAME, PRACTICE, DANCE VIEW, OPTIONS; 17 rows). Each letter of those words is cut from its
 * label sheet at load (nothing from the disc is stored): its fill (HEADER index 4, ROW indices 1..3) is one blob, and the
 * outline pixels round it go to it (HEADER: to the nearest letter only, the neighbours' outlines touch; ROW: the outline is 2
 * pixels at the sides and 1 above and below and neighbours share theirs, so a letter takes the outline within that reach of
 * its fill in the row or column, and its corners: each keeps its whole border and none of a neighbour's rounded corner). The letters are copied
 * into one indexed atlas with MODESEL.DFS entry 4's palette rows (the three sheets' indices 0..4 are the same colours), and
 * each is drawn with the spacing measured in the words (the overlap of neighbouring letters and the space). */
#ifndef BUST_APP_ART_FONT_H
#define BUST_APP_ART_FONT_H

#include "../format/assets.h"
#include "../gfx/gfx.h"
#include "../util/bust_a_groove.h"

/* MENU: the one font the menus use: the HEADER letters (cut and built) with the ROW style's own 1 and
 * 2, and two palette rows more that draw it in the main menu rows' colours (BUST_ART_FONT_PAL_ROW / _ROW_SEL). */
typedef enum { BUST_ART_FONT_HEADER = 0, BUST_ART_FONT_ROW, BUST_ART_FONT_MENU } bust_art_font_style;
enum {
	BUST_ART_FONT_PAL_TITLE = 1,      /* the headers' colours */
	BUST_ART_FONT_PAL_ROW_SEL = 11,   /* the menu rows' (palette row 6, the cursor's) */
	BUST_ART_FONT_PAL_ROW = 12,       /* the menu rows' (palette row 7) */
};

typedef struct { u16 u, v, w, h; bool on; u8 from, at, nbrs; } bust_art_glyph;   /* from / at: the source word and its letter it was cut from; nbrs: the letters beside it there */

typedef struct {
	u32 tex;                    /* the atlas (0: not built) */
	int height;                 /* the cells' height */
	int overlap;                /* how many columns a letter's box overlaps the next one's */
	int space;                  /* a space's advance */
	bust_art_glyph glyph[128];  /* by character */
	int dropped;                /* opaque source pixels no letter took (0 when every word was cut whole) */
	int words_cut;              /* the source words whose blobs matched their letters */
	/* where each source word's letters sat (the left of each letter's box in its window), for tests */
	struct { int n; char ch[12]; s16 x[12]; } src[8];
} bust_art_font;

/* The fonts as files for the toolset: <dir>/fonts/header.png and row.png (RGBA, the letters in the style's palette row) with
 * header.txt and row.txt (height, overlap, space, the palette rows' first five colours, each glyph's rectangle). The content
 * extraction writes them (script/content.c); the engine loads them, and anyone may edit, replace or extend them. */
bool bust_art_font_extract(bust_assets *a, char const *dir);
/* Loads a font written by bust_art_font_extract (each pixel the nearest of the palette row's colours); false without it. */
bool bust_art_font_load(bust_art_font *f, bust_renderer *r, char const *dir, bust_art_font_style style);
/* Cuts the style's letters from the disc and uploads the atlas (the extraction's step, and the fallback without the files);
 * false without the sheets. */
bool bust_art_font_build(bust_art_font *f, bust_assets *a, bust_renderer *r, bust_art_font_style style);
void bust_art_font_free(bust_art_font *f, bust_renderer *r);
/* Whether every character of s (a space included) has a letter. */
bool bust_art_font_covers(bust_art_font const *f, char const *s);
/* The text's width in pixels (the letters that exist). */
int bust_art_font_width(bust_art_font const *f, char const *s);

#endif
