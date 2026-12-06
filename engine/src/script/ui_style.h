/* ui_style.h — a list's style: a Lua module styles/<name>.lua with a function a widget (heading, choices, button, slider, pick,
 * value, legend), each called with a row and drawing it through bust.ui (script/api_list.h). What a module leaves out, or
 * answers `false` for, is the plain list's. The cursor, the scrolling and the rows' own targets are C's.
 *
 * A row's drawing is kept: its function is called when the row's fields or one of bust.ui's answers to it change, and the row
 * is drawn from what was kept otherwise. (.claude/docs/engine/MENUS.md "Styles", "Kept rows") */
#ifndef BUST_SCRIPT_UI_STYLE_H
#define BUST_SCRIPT_UI_STYLE_H

#include "../app/list_draw.h"

typedef struct lua_State lua_State;
void bust_ui_api_install(lua_State *L);

/* Whether the module `name` is there and has not failed (a failure is reported once). */
bool bust_style_ready(char const *name);
/* Draws the row with the style; false when the plain list is to draw it. */
bool bust_style_row(char const *name, bust_lst_row const *row);
/* The module's `gap`, lines added between its rows, in *gap; false when it names none. */
bool bust_style_gap(char const *name, int *gap);
/* The module's `units(page)`: 2 when the page's settings take two lines (the name, its value under it), else 1 (also
 * without the function). `page` holds span, dx (the look's text margin), label_w, label_w1, value_w, slide_w. */
int bust_style_units(char const *name, int span, int dx, int label_w, int label_w1, int value_w, int slide_w);
/* Forgets a failure and the rows' kept drawings (the mods changed). */
void bust_style_reset(void);
/* Checks every row drawn from its kept drawing against its function's, a difference failing the style (the tests; without
 * this call BUST_STRICT_DATA says). */
void bust_style_set_check(bool on);

#endif
