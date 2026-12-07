/* disc_pack.h — the game's pack built from the player's own disc: bustpack's pack and obb commands and the Android
 * import. A disc is a tree (the DFS directories, BIN1, STR, XA, the boot file) or an image (.cue, raw .bin, cooked .iso:
 * format/discimg.h), extracted to a temporary tree first. The pack holds the player's game content: never in the
 * repository. */
#ifndef BUST_APP_DISC_PACK_H
#define BUST_APP_DISC_PACK_H

#include "../util/bust_a_groove.h"

/* The disc's directories a pack holds: every language's archive trees, the plain files' (BIN1, the movies' STR, the
 * songs' XA) and the editions' boot files. */
extern char const *const bust_disc_dfs_dirs[];
extern int const bust_disc_dfs_dir_count;
extern char const *const bust_disc_file_dirs[];
extern int const bust_disc_file_dir_count;
extern char const *const bust_disc_root_files[];
extern int const bust_disc_root_file_count;

/* The names in a directory ending in `suffix` (NULL: every name but the dot ones), sorted; free with
 * bust_disc_free_names. */
char **bust_disc_list_dir(char const *path, char const *suffix, int *count);
void bust_disc_free_names(char **names, int n);

/* A pack's progress: the step it is at, and how far the whole work is (done of total, by the steps' shares of the
 * time). */
typedef enum { BUST_DISC_STEP_ARCHIVES, BUST_DISC_STEP_MOVIES, BUST_DISC_STEP_SONGS, BUST_DISC_STEP_CONTENT, BUST_DISC_STEP_COUNT } bust_disc_step;
typedef void (*bust_disc_progress)(void *user, bust_disc_step step, int done, int total);

/* Packs the disc tree `disc` into `out` (the format: .claude/docs/engine/DISTRIBUTION.md), the content scripts extracted with it.
 * BUST_DISC_PACK_FLAC adds the songs as FLAC. BUST_DISC_PACK_QUICK leaves the songs' sound and the movies' frames out of
 * their coders (deflated packed forms): a pack about a quarter larger, made in a fraction of the time, that plays the
 * same. 0 when the pack is whole, 1 when something failed (logged). */
enum { BUST_DISC_PACK_FLAC = 1, BUST_DISC_PACK_QUICK = 2 };
int bust_disc_pack(char const *disc, char const *out, unsigned flags, bust_disc_progress progress, void *user);

/* An image's files extracted to a tree of their own, removed exactly by bust_disc_tree_remove. */
typedef struct bust_disc_tree bust_disc_tree;
/* The edition an open image is (game/region.h bust_region), by its serial: SYSTEM.CNF's BOOT line naming exactly one edition's
 * executable (bust_region_from_system_cnf), which the root holds; -1 for any other disc. */
struct bust_discimg;
int bust_disc_identify(struct bust_discimg *d);
/* Extracts an image into `out` (t, when given, records the files written); an image bust_disc_identify refuses is not
 * extracted. */
bool bust_disc_extract(char const *image, char const *out, bust_disc_tree *t);
/* `disc` as a tree: a directory as it is (*t NULL), an image extracted to `out`.tree (*t records it); NULL on failure. */
char const *bust_disc_resolve(char const *disc, char const *out, bust_disc_tree **t);
void bust_disc_tree_remove(bust_disc_tree *t);

#endif
