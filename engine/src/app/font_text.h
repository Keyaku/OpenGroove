/* font_text.h — text in the engine's open fonts (.claude/docs/engine/FONTS.md "The fallback fonts"): the font files fetched at
 * build time (tools/fetch_fonts.sh, beside the program in <program dir>/fonts) read by the engine's own reader
 * (format/font.h). A string is drawn once at the frame's real resolution into a texture (cached) and placed as one quad in
 * console units; the renderer's alpha is all or nothing, so the text is hard-edged at that resolution, with an outline for
 * a busy background. Without the files nothing is drawn and the callers fall back to the built-in font. */
#ifndef BUST_APP_FONT_TEXT_H
#define BUST_APP_FONT_TEXT_H

#include "../gfx/gfx.h"
#include "../util/bust_a_groove.h"

typedef enum {
	BUST_TF_DISPLAY = 0,   /* Chango: titles, headers, names */
	BUST_TF_SMALL,         /* Rubik Mono One: small messages */
	BUST_TF_PIXEL,         /* Press Start 2P: system text, credits */
	BUST_TF_JAPANESE,      /* DotGothic16: the port's text in Japanese (LANGUAGES.md "Japanese") */
	BUST_TF_COUNT
} bust_typeface;

/* Where the font files are (a directory holding Chango-Regular.ttf ...); $BUST_FONTS wins over it. */
void bust_font_text_set_dir(char const *dir);
/* Whether the face's file loads. */
bool bust_font_text_available(bust_typeface face);
/* The face's font (format/font.h; NULL when its file does not load): for a drawing of its own (the debug console's box). */
struct bust_font const *bust_font_text_face(bust_typeface face);
/* The text's width and height in console units at `size` units to the em (UTF-8; 0 without the face). */
int bust_font_text_width(bust_renderer const *r, bust_typeface face, char const *text, int size);
/* Draws the text with its top-left corner at (x, y) in console units, `size` units to the em, in `rgb` with a `outline`
 * outline about one console unit wide (outline 0xff000000: none). False (nothing drawn) without the face. */
bool bust_font_text_draw(bust_renderer *r, bust_typeface face, char const *text, int x, int y, int size, u32 rgb, u32 outline);
/* The same, centred on x. */
bool bust_font_text_draw_centred(bust_renderer *r, bust_typeface face, char const *text, int cx, int y, int size, u32 rgb, u32 outline);
/* Whether `s` holds a character only the Japanese face draws (kana, kanji, the full-width forms: U+3000 and up). */
bool bust_text_is_cjk(char const *s);
/* Forgets the cached textures of renderer r (before it goes away) and the loaded faces. */
void bust_font_text_release(bust_renderer *r);

#endif
