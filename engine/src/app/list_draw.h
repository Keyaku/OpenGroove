/* list_draw.h — what a list's style (script/ui_style.h) draws with: the pieces of frontend_draw.c's lists, for the row being
 * drawn. Only valid inside bust_style_row. A texture is the disc's option art: texels and palette copy (art `option_pairs`). */
#ifndef BUST_APP_LIST_DRAW_H
#define BUST_APP_LIST_DRAW_H

#include "frontend_draw.h"

/* The row a style draws: the list's, its place (its label and value are translated already). */
typedef struct {
	bust_fe_list_row const *row;
	int index, x0, x1, y, pitch;
	int units;               /* its lines of the pitch: 2 for a value under its name */
	int label_w, label_w1;   /* the widest label of the page's rows (every tab's), fonts 2 and 1 */
	int value_w, value_w1;   /* the widest choice of the page's rows, fonts 2 and 1 */
	int slide_w, slide_w1;   /* the widest words a slider of the page shows at any step, fonts 2 and 1 */
	bool selected;
	u32 ticks;
} bust_lst_row;

bool bust_lst_has(int texels, int palette);
void bust_lst_sprite(int texels, int palette, int pal_row, int x, int y, int u, int v, int w, int h, int shade);
void bust_lst_pieces(char const *key, int x, int y);   /* the look's `key`: texels palette row, then dx dy w h u0 v0 u1 v1 each */
void bust_lst_picture(int texels, int palette, int x, int y);   /* the pick's value as the disc draws it, from its page's origin */
void bust_lst_fill(int x, int y, int w, int h, u32 rgb);
void bust_lst_pill(int x, int y, int w, int h, u32 rgb);   /* 0: the menus' own colour */
void bust_lst_section(int x, int y, int w, int shade);   /* a section's plate */
void bust_lst_text(char const *s, int x, int y, int font, int pal);
int bust_lst_width(char const *s, int font);
int bust_lst_cell(int font);   /* the font's line height */
void bust_lst_fit(char const *s, int room, int font, char *out, size_t size);
int bust_lst_icon(int icon, int x, int y);
s16 const *bust_lst_look(char const *key);   /* BUST_LOOK_VALUES numbers; NULL when neither the look nor [list] has the key */
void bust_lst_tap_choice(int k, int x0, int y0, int x1, int y1);   /* k from 0 */
void bust_lst_tap_button(u32 pad, int x0, int y0, int x1, int y1);
void bust_lst_tap_slider(int x, int w, int y0, int y1, int reach);
void bust_lst_tap_row(int x0, int y0, int x1, int y1);   /* the row's own target there, in place of the whole row */
void bust_lst_clip_x(int x0, int x1);   /* the drawings after it cut to the columns x0..x1; x1 <= x0: none */
void bust_lst_tap_swipe(int x0, int y0, int x1, int y1);   /* a sideways drag from there steps the row (BUST_HIT_SWIPE, index row + 1) */

/* What a list drew, as numbers: app/ui_record.h. */

#endif
