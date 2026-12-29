/* packs_page.h — SYSTEM's GAME DATA page: the packs found in the packs' folders as a table, and the way to more.
 *
 * A settings page built by the engine (option_page.h bust_option_page_rows), as SHADERS is. IMPORTED PACKS: a row per
 * pack of the app's own folders (packs.h bust_packs_scan_all): its edition and content version (the list's star after
 * it when the version is this engine's), where its content comes from as the value (ORIGINAL, UNKNOWN, MODDED, MOD), the
 * list's mark on the one being played; Confirm on another asks, then the game starts again on it. PACKS FOLDER: FOLDER,
 * the folder the player chose (NOT SET: Confirm asks the system for one), FORGET THE FOLDER, and its packs under
 * ORIGINAL and MODS, a copy of an imported pack left out. Then IMPORT GAME DATA (the disc window on a desktop, the
 * system's file browser on a phone). .claude/docs/engine/SETTINGS.md "GAME DATA". */
#ifndef BUST_APP_PACKS_PAGE_H
#define BUST_APP_PACKS_PAGE_H

#include "../script/page.h"

#define BUST_PACKS_PAGE "game_data"

typedef enum { BUST_PACKS_ASK_NONE, BUST_PACKS_ASK_PLAY, BUST_PACKS_ASK_IMPORT, BUST_PACKS_ASK_FOLDER, BUST_PACKS_ASK_FORGET } bust_packs_ask;

/* The page's rows, counted (the folders are read again). */
int bust_packs_page_rows(bust_page_row *rows, int max, char *title, int title_size);
/* A row's action (`gd_<n>`, `gd_import`, `gd_folder`, `gd_forget`); false when it is not the page's. */
bool bust_packs_page_run(char const *action);
/* What a confirmed row asked of the game, once: the pack to start again on (its path in `path`), the import, the
 * folder to choose, the folder forgotten. */
bust_packs_ask bust_packs_page_take(char *path, size_t n);
/* The help of the row with this key: the pack's file, size and what its marks mean; the folder's path. False when
 * the key is not the page's. */
bool bust_packs_page_help(char const *key, char *text, int size);
/* What the rows are read from, folded into `h`: the page is read again when it changes. */
u32 bust_packs_page_fold(u32 h);
/* What the system allows: an import from the page (IMPORT GAME DATA listed), the program started again by itself on a
 * chosen pack (else the question says the game closes), packs brought by the system's file manager and no folder to
 * choose (iOS), a desktop (the import is the disc window's; the help names the game's own folder), a folder of packs
 * to choose or the file manager's (false: no PACKS FOLDER rows, on a machine without a dialog for it). */
void bust_packs_page_set_system(bool imports, bool restarts, bool files_app, bool desktop, bool folder);
/* The chosen folder as shown ("" none): FOLDER's value. */
void bust_packs_page_set_folder(char const *name);

#endif
