/* template.h — the drawn stand-ins for the disc's art (.claude/docs/engine/CONTENT.md "Fallbacks"): flat rectangles with a fill and
 * a stroke and the built-in 5 x 7 font, so a screen whose art is missing still has a layout; and the label table
 * (engine/scripts/data/labels.bdat, .claude/docs/engine/LANGUAGES.md): the text of each text-bearing image of the disc. */
#ifndef BUST_APP_TEMPLATE_H
#define BUST_APP_TEMPLATE_H

#include "../gfx/gfx.h"

/* The palette of the templates. */
#define BUST_TPL_BACK    0x000a0e1cu
#define BUST_TPL_BAND    0x00101830u
#define BUST_TPL_PLATE   0x00182440u
#define BUST_TPL_PLATE_ON 0x00283c68u
#define BUST_TPL_STROKE  0x004060a0u
#define BUST_TPL_GOLD    0x00ffd600u
#define BUST_TPL_RED     0x00ff3030u
#define BUST_TPL_TEXT    0x00e8e8f0u
#define BUST_TPL_DIM     0x00606878u

/* The text of label `id` (labels.bdat), through the translation; the id itself when the table lacks it. */
char const *bust_label(char const *id);
/* The same, `word` (translated) when the table lacks the label. */
char const *bust_label_or(char const *id, char const *word);
/* The table's text as written, not translated; the id itself without the row. */
char const *bust_label_raw(char const *id);
/* The table's text as written, not translated (text the disc draws the same in every language); `word` without the row. */
char const *bust_label_disc(char const *id, char const *word);

/* Text in the built-in font, each pixel `scale` wide and high (a glyph cell is 6 x 8 scale); its width. */
void bust_tpl_text(bust_renderer *r, int x, int y, char const *text, int scale, u32 rgb);
int bust_tpl_text_width(char const *text, int scale);
/* Text centred on cx, narrowed to scale 1 when it is wider than `room` (0: no limit). */
void bust_tpl_text_centred(bust_renderer *r, int cx, int y, char const *text, int scale, u32 rgb, int room);
/* A filled rectangle of the template screens: a flat polygon at depth 0 while the frame is open (over the backdrop, in the
 * order drawn, the layer's polygons among them), a rectangle after its end (gfx.h bust_gfx_draw_rect, over the frame). */
void bust_tpl_rect(bust_renderer *r, int x, int y, int w, int h, u32 rgb);
/* A rectangle with a fill and a stroke `thick` px wide inside it (thick 0: none). */
void bust_tpl_frame(bust_renderer *r, int x, int y, int w, int h, u32 fill, u32 stroke, int thick);
/* The screen's back: generated TV static (four frames of grey noise, a texel a console unit, a new one every second pass). */
/* The static's clock: the menus' game frames (main.c ui_ticks), set each pass. */
void bust_tpl_set_clock(u32 frames);
void bust_tpl_backdrop(bust_renderer *r, int w, int h);
/* Forgets the backdrop's static textures of renderer r (before it goes away). */
void bust_tpl_release(bust_renderer *r);
/* A card in place of a dancer's picture (no disc art): a frame in `stroke`, a gradient from the code's own colour and a
 * silhouette; dimmed for a dancer not open yet. */
void bust_tpl_card(bust_renderer *r, int x, int y, int w, int h, char const *code, u32 stroke, bool dim);
/* A pill: a w x h rect with half-disc ends, in rgb (the art's pill plates without the art). */
void bust_tpl_pill(bust_renderer *r, int x, int y, int w, int h, u32 rgb);
/* The header band across the top with its title (centred on the 512-wide frame's middle). */
void bust_tpl_header(bust_renderer *r, int w, char const *title);
/* As bust_tpl_header, the band moved dx right (a screen's slide in and out). */
void bust_tpl_header_at(bust_renderer *r, int w, int dx, char const *title);

#endif
