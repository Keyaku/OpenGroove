/* settings_console.h — the SYSTEM page's settings from the debug console (app/console.h `system`). */
#ifndef BUST_APP_SETTINGS_CONSOLE_H
#define BUST_APP_SETTINGS_CONSOLE_H

#include "settings.h"

/* The debug console's `system` (app/console.h): with no row, every SYSTEM row the page shows and its value, one a line; with
 * a row (its name, the text key's last part: lighting, renderer, display_aspect ...; or the one row it begins), its value;
 * with a value too, the row set to it on the live settings as APPLY would (the value as the page writes it, case and
 * punctuation aside; next / prev step it). Writes the answer to `out`; 1 changed, 0 shown, -1 refused. */
int bust_settings_console(bust_settings *s, char const *row, char const *value, char *out, size_t n);
/* A SYSTEM row's value by its text as the page writes it in English, case and punctuation aside ("refined", "ps1 (wobble)"):
 * whether the row has it now, and the row stepped to it (1 changed, 0 already so, -1 no such value or the row locked
 * here; the row as it was then). The console's `system ROW VALUE` and a shader's requirements (app/shaders.h) both. */
bool bust_settings_row_is(bust_settings const *s, int row, char const *value);
bool bust_settings_row_locked(bust_settings const *s, int row);
int bust_settings_row_set(bust_settings *s, int row, char const *value);
/* The console's completion: with no row, the SYSTEM rows' names; with one, its values as `system` takes them (lower case,
 * '_' for spaces: ps1_original, 16:9, vulkan), then next and prev. Returns the count (at most max). */
int bust_settings_console_names(bust_settings const *s, char const *row, char (*names)[48], int max);

#endif
