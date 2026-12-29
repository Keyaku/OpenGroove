/* menu.h — the menu lists from the menu files (engine/scripts/data/menus/<name>.bdat; .claude/docs/engine/MENUS.md "The list component",
 * .claude/docs/engine/CONTENT.md step 5).
 *
 * A list is a [menu] section (title = TEXT, back = false | TEXT) and its [row] sections in order: action = <name>,
 * label = TEXT, menu = <list>, page = <page>, available = <condition>, visible = <condition>. The actions: ladder, versus,
 * practice, dance_view, option (the "options" list, with the original's OPTION art), menu (the list `menu`), page (the
 * settings page `page`, app/option_page.h), back, sound, game, saves, pc_settings, controls, network (netplay's NETWORK
 * screen, app/netplay.h), and script (the Lua module
 * `script = <module>` returns a function called with ctx when the row is chosen, answering with an action name or
 * `{ menu = "<list>" }`; ctx: two_pads, any_cleared, has_rows(name)). The original five draw their art unless the row has a
 * label; any other row needs one. A condition is [not] two_pads | any_cleared | all_unlocked | disc_options (the disc's option screen was extracted) | retroachievements (built with RetroAchievements) | tells_bluetooth (the system tells whether the sound goes to a Bluetooth output) | bluetooth (it does now) |
 * network (the build's sockets carry netplay's links) | shaders (the machine draws with a renderer that takes shader effects) |
 * has_rows <list>; a row that
 * is not visible is left out, one not available is dimmed. A BACK row is added, last, only where the list asks for one
 * (back = TEXT: its label); a submenu's BACK is otherwise its bottom bar's button. */
#ifndef BUST_SCRIPT_MENU_H
#define BUST_SCRIPT_MENU_H

#include "../game/frontend.h"
#include "bdat.h"

/* The data file <engine scripts>/data/<name>.bdat (read once), or NULL when there is none; bust_menu_file reads
 * menus/<name>. */
bdat const *bust_data_file(char const *name);
/* The same under scripts/assets/ (the pictures' manifests: icons/icons, icons/pads, art/<set>):
 * assets/<name>.bdat, a mod's assets/ copy first. */
bdat const *bust_asset_file(char const *name);
bdat const *bust_menu_file(char const *name);
/* A settings page's files: menus/<name>.bdat, then what extends it, menus/extend/<name>.bdat of the engine and of every enabled
 * mod (none replaces another's), the mod that wins last. `mod` is the mod's name, NULL for the engine's. Their count. */
enum { BUST_MENU_FILES = 18 };
typedef struct { bdat const *f; char const *mod; } bust_menu_source;
int bust_menu_files(char const *name, bust_menu_source out[BUST_MENU_FILES]);
/* Drops every file read so far (the mods changed): what bust_menu_file and the like returned is gone. */
void bust_menu_files_reset(void);
/* A row's condition `key` in section `sec`: true when absent; false (and *ok false, with a message) when it is not one. */
bool bust_menu_condition(bdat const *f, int sec, char const *key, bust_fe_menu_ctx const *menu, bool all_unlocked, bool *ok);

/* The rows of the list `name` for `ctx` (a bust_fe_menu_source); -1 when there is no such list, 0 (and a message) when it is
 * wrong. */
int bust_script_menu_rows(void *user, char const *name, bust_fe_menu_ctx const *ctx, bust_fe_row *rows, int max, char *title);

/* BUST_FE_ACT_* for an action name, -1 when unknown. */
int bust_script_menu_action(char const *name);

/* Runs a BUST_FE_ACT_SCRIPT row's function: the action it answers with (and `target`, BUST_FE_NAME_MAX, for a list), or -1. */
int bust_script_menu_run(bust_fe_row const *row, bust_fe_menu_ctx const *ctx, char *target);

/* Makes the front end take its menu rows from the scripts. */
void bust_script_menu_install(void);

/* What the conditions tells_bluetooth and bluetooth answer (platform/sdl.h bust_platform_tells_bluetooth, _bluetooth). */
void bust_menu_set_bluetooth(bool told, bool now);
/* As set: bit 0 told, bit 1 now. */
int bust_menu_bluetooth_state(void);
/* What the condition shaders answers (true until told): false on a machine of one graphics set, whose chip takes none
 * (app/settings.h bust_settings_set_fixed_set). */
void bust_menu_set_shaders(bool can);

#endif
