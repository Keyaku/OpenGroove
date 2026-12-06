/* look.h — how a list screen's rows are drawn (frontend_draw.h bust_fe_draw_list_look), as data.
 *
 * A look is a set of layout values (script/layout.h): each `key` is asked of the page's own [look] section, then of the
 * layout's [look_<name>] section, then of [list], the menus' plain list, which every screen that names no look has. A
 * new look is a section in scripts/data/layout, a page's variation of one a section in its own file
 * (.claude/docs/engine/MENUS.md "Looks"). */
#ifndef BUST_APP_LOOK_H
#define BUST_APP_LOOK_H

#include "../util/bust_a_groove.h"

enum {
	BUST_LOOK_KEYS = 24,
	BUST_LOOK_VALUES = 40,
};

typedef struct bust_look {
	char name[24];   /* the layout's [look_<name>]; empty: [list] alone */
	char style[24];  /* the Lua module that draws the rows (script/ui_style.h); empty: the plain list */
	int count;       /* the page's own keys */
	struct { char key[16]; s16 v[BUST_LOOK_VALUES]; } own[BUST_LOOK_KEYS];
} bust_look;

/* A look by its name alone (no page's keys). */
void bust_look_named(bust_look *l, char const *name);
/* The look of the menu file `menu` (scripts/data/menus/<menu>.bdat): its [menu] look = NAME, style = NAME and [look] section,
 * then its extensions' (script/menu.h bust_menu_files), each in place of the ones before it. */
void bust_look_of_menu(bust_look *l, char const *menu);

/* The numbers of `key`, zeros past its own. A NULL look is [list]'s. `key` is one [list] has. */
s16 const *bust_look_v(bust_look const *l, char const *key);
/* As bust_look_v for a key only some looks have: NULL where this one lacks it; *n (may be NULL) the count. */
s16 const *bust_look_opt(bust_look const *l, char const *key, int *n);

#endif
