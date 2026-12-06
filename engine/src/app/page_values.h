/* page_values.h — the settings a page's rows name (`option = NAME` in scripts/data/menus/<page>.bdat): the names
 * of one namespace, each with its value as a number. The settings (options.h), the save slot's mods (game/mods.h), the chosen shader's parameters and
 * the sound tests' picks are all read and set through it. */
#ifndef BUST_APP_PAGE_VALUES_H
#define BUST_APP_PAGE_VALUES_H

#include "../game/mods.h"
#include "../game/rebind.h"
#include "../script/content.h"
#include "settings.h"

/* The shared settings (NULL: their rows have no value). */
void bust_page_values_set_settings(bust_settings *s);
bust_settings *bust_page_values_settings(void);
/* The slot's face buttons, which CONTROLS changes (NULL: none). */
void bust_page_values_set_rebind(bust_rebind *r);
bust_rebind *bust_page_values_rebind(void);
/* The key bindings the pages edit: the slot's own when one is loaded (what the game reads: main.c keys_map), else the
 * settings'. bust_page_values_put_input replaces them. */
void bust_page_values_set_input(bust_input_map *map);
bust_input_map const *bust_page_values_input(void);
void bust_page_values_put_input(bust_input_map const *map);

/* How many values `name` takes from 0 up: what a row of choices steps through; 0 for a name that is unknown or has no
 * value now. A setting that is a plain number (a volume, a delay) has the row's own range instead (script/page.h) and
 * counts 0. */
int bust_page_value_count(char const *name);
/* Its value, or `none` when it has none now (a plain number may well be below 0). */
int bust_page_value_get(bust_mods const *mods, char const *name, int none);
void bust_page_value_set(bust_mods *mods, char const *name, int v);

/* The sound tests' picks, `test_song` and `test_sfx` (with the disc's lists: the condition disc_options): value `v`'s
 * text, NULL for another setting; and the song's label as the disc draws it, its sprites (their count, 0 without). */
char const *bust_page_value_text(char const *name, int v);
int bust_page_value_art(char const *name, int v, bust_opt_prim const **sprites);

#endif
