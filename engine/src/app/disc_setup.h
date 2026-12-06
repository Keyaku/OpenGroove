/* disc_setup.h — the player's own disc made into the game's pack, and the window that asks for it (.claude/docs/engine/DISTRIBUTION.md
 * "The first start"). Imported packs live in one directory, one per edition (<data dir>/packs/<boot file>.bustpak); the one
 * played is remembered as a named disc is. The window: a disc image dropped on it or picked with BROWSE (the system's file
 * dialog), or a pack already imported picked from its list; an import extracts the image, names its edition, asks before
 * replacing that edition's pack, and packs it with a progress bar. A first start is three steps: the disc, the language
 * (the system's offered first), and how the pack is made (smaller, or sooner). */
#ifndef BUST_APP_DISC_SETUP_H
#define BUST_APP_DISC_SETUP_H

#include "../util/bust_a_groove.h"

enum { BUST_PACKS_MAX = 8 };

typedef struct {
	char path[1024];
	int region;           /* bust_region, BUST_REGION_COUNT when no edition's boot file is in it */
	int content_version;  /* the content scripts' version it carries, -1 none */
	bool current;         /* made by an engine of this content version */
	u64 size;
} bust_pack_info;

/* The packs' directory, with a trailing slash (BUST_PACKS_DIR wins over <data dir>/packs/). */
char const *bust_packs_dir(void);
/* An edition's pack path in the packs' directory: <dir><boot file>.bustpak. */
void bust_pack_path_for(int region, char *out, size_t n);
/* The facts of a pack file; false when it is no pack. */
bool bust_pack_info_read(char const *path, bust_pack_info *out);
/* The packs in the directory, by edition (at most max); the count. */
int bust_packs_scan(bust_pack_info *out, int max);
/* The edition a disc tree is (its boot file at the root), BUST_REGION_COUNT when none. */
int bust_disc_tree_region(char const *tree);
/* An edition's pack as this version makes it, in bytes: the smaller one, or the quick one (BUST_DISC_PACK_QUICK); 0 for
 * no edition. The first start shows it before the choice. */
u64 bust_disc_pack_bytes(int region, bool quick);

/* The import's questions and progress, all optional. `replace`: an edition already imported (`existing`); true packs it
 * again, false keeps the existing one (its path is the result). `options`: asked once a pack is going to be made, for
 * the disc's edition (`region`), for its flags (disc_pack.h BUST_DISC_PACK_*; none without the question); false gives
 * the import up. `progress`: the step's text and how far (done of total, 0 of 0 while unknown). */
typedef struct {
	bool (*replace)(void *user, bust_pack_info const *existing);
	void (*progress)(void *user, char const *step, int done, int total);
	bool (*options)(void *user, int region, unsigned *flags);
	void *user;
} bust_import_ui;

typedef enum { BUST_IMPORT_PACKED, BUST_IMPORT_KEPT, BUST_IMPORT_FAILED, BUST_IMPORT_CANCELLED } bust_import_result;

/* Makes the pack of a disc image (a .cue, raw .bin or cooked .iso) or tree: extracted to a scratch tree in the packs'
 * directory, its edition read, packed to that edition's path (written aside and renamed over, so a failure keeps the old
 * one), the scratch tree removed. The pack's path in `out`; on failure the reason in `err`. */
bust_import_result bust_disc_import(char const *image, bust_import_ui const *ui, char *out, size_t n, char *err, size_t en);

typedef enum { BUST_SETUP_CLOSED, BUST_SETUP_PICKED, BUST_SETUP_IMPORTED } bust_setup_result;

/* The window: the pack chosen (PICKED) or made (IMPORTED: the import loaded the disc's content in this process, so the
 * caller starts the program again on it) in `out`, or CLOSED. `change`: opened from SYSTEM's CHANGE DISC (its heading, and
 * Esc goes back to the game; the welcome and Esc quits otherwise). `exe_dir`: where the open fonts are looked for.
 * The window's language list starts at `settings_path`'s language (English without the file); a language chosen is saved
 * there. */
bust_setup_result bust_disc_setup_run(char const *exe_dir, char const *settings_path, bool change, char *out, size_t n);

#endif
