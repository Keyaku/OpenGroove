/* game_import.h — the player's own game data imported into the place the engine reads it from (the Android app's OBB):
 * a pack copied as it is, or a disc image extracted and packed (app/disc_pack.h), on a thread of its own, the progress
 * readable each frame. .claude/docs/engine/ANDROID.md "Importing the game data". */
#ifndef BUST_APP_GAME_IMPORT_H
#define BUST_APP_GAME_IMPORT_H

#include "../util/bust_a_groove.h"

typedef enum {
	BUST_IMPORT_PHASE_IDLE = 0,
	BUST_IMPORT_PHASE_CHECKING,     /* what the file is, the free space */
	BUST_IMPORT_PHASE_COPYING,      /* a pack, copied (done / total: MB) */
	BUST_IMPORT_PHASE_EXTRACTING,   /* an image's files to the work directory */
	BUST_IMPORT_PHASE_PACKING,      /* the archives packed (done / total) */
	BUST_IMPORT_PHASE_DONE,         /* the pack is in place */
	BUST_IMPORT_PHASE_FAILED        /* nothing changed; the reason's text id (data/text.bdat) */
} bust_import_phase;

/* The source that names a prepared package's own pack (app/bundled_pack.h). */
#define BUST_IMPORT_BUNDLED "bundled:"

/* Starts the import of `source` (a path, "fd:N" for an open descriptor: format/discimg.h, or BUST_IMPORT_BUNDLED; `fd` >= 0
 * is a descriptor it owns, closed at the end) named
 * `name` (the picked file's name, for its kind: a .cue is refused) into `dest` (the pack's final path, replaced only
 * when the new one is whole), working in the directory `work` (the image's temporary files, removed). False when one
 * runs already. */
bool bust_import_start(char const *source, int fd, char const *name, char const *dest, char const *work);
/* The import's phase now, its progress (done of total) and, when it failed, the reason's text id. */
bust_import_phase bust_import_status(int *done, int *total, char const **reason);
/* A descriptor handed over and not used (an import not started) closed. */
void bust_import_close_fd(int fd);
/* The finished import's state is forgotten (back to IDLE). */
void bust_import_reset(void);

#endif
