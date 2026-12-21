/* packs.h — the game data packs a player has: the folders they are looked for in, and what each one is.
 *
 * A pack (`.bustpak`; `.obb` on Android, the same file under the name its expansion files take) dropped in a packs'
 * folder is found by the scan: no import, no file browser. The folders: <data dir>/packs/ (BUST_PACKS_DIR over it), then
 * the ones the platform adds in BUST_PACKS_EXTRA (Android: the app's OBB directory; iOS: Documents/), then the one the
 * player chose (a desktop's path, Android's document tree). The scan reads a
 * pack's header, its table of contents (checked against the header's checksum) and two small data entries; it runs
 * nothing a pack holds, follows no link out of the folder and takes regular files only. .claude/docs/engine/DISTRIBUTION.md
 * "The packs' folders". */
#ifndef BUST_APP_PACKS_H
#define BUST_APP_PACKS_H

#include "../util/bust_a_groove.h"

enum {
	BUST_PACKS_MAX = 8,       /* the disc window's list */
	BUST_PACKS_LISTED = 16,   /* GAME DATA's table */
	BUST_PACK_DIRS = 4,
};

/* Where a pack's content comes from, as far as the pack tells. */
typedef enum {
	BUST_PACK_UNKNOWN,    /* a disc's data, but not a pack this engine's version makes of a known disc */
	BUST_PACK_ORIGINAL,   /* the pack this engine's version makes of a disc it knows (its fingerprint) */
	BUST_PACK_MODDED,     /* a disc's data with a mod in it (`mod/` entries) */
	BUST_PACK_MOD,        /* a mod alone: no disc's boot file */
} bust_pack_origin;

/* Where a pack was found. */
typedef enum {
	BUST_PACK_PLACE_OWN,      /* the packs' directory or a folder of the platform's: what an import wrote, what the app keeps */
	BUST_PACK_PLACE_FOLDER,   /* the folder the player chose */
} bust_pack_place;

typedef struct {
	char path[1024];
	int region;           /* bust_region, BUST_REGION_COUNT when no edition's boot file is in it */
	int content_version;  /* the content scripts' version it carries, -1 none */
	bool current;         /* made by an engine of this content version */
	u64 size;
	u32 fingerprint;      /* bust_pack_fingerprint */
	u8 origin;            /* bust_pack_origin */
	u8 place;             /* bust_pack_place */
	bool fair;            /* MODDED, MOD: its mod's files are texts and textures alone (script/mod_files.h) */
	bool loaded;          /* the one the game runs from (bust_packs_set_loaded) */
} bust_pack_info;

/* The packs' directory, with a trailing slash (BUST_PACKS_DIR wins over <data dir>/packs/). */
char const *bust_packs_dir(void);
/* Every folder looked in, each with a trailing slash, the packs' directory first; the count. A folder named in
 * BUST_PACKS_EXTRA (separated by ':', by ';' on Windows) that is not an absolute path is left out. */
int bust_packs_dirs(char dirs[BUST_PACK_DIRS][1100]);
/* An edition's pack path in the packs' directory: <dir><boot file>.bustpak. */
void bust_pack_path_for(int region, char *out, size_t n);
/* The facts of a pack file; false when it is no pack. */
bool bust_pack_info_read(char const *path, bust_pack_info *out);
/* The packs in the packs' directory, by edition (at most max); the count. */
int bust_packs_scan(bust_pack_info *out, int max);
/* The packs in every folder, then the chosen folder's: the app's own first, then by edition, this engine's version
 * first, then by path. A file reached twice is listed once, and so are two files of one content (one edition, content
 * version, table of contents and size: a copy), the first found kept. At most max; the count. */
int bust_packs_scan_all(bust_pack_info *out, int max);
/* The folder the player chose on a desktop, "" none: BUST_PACKS_FOLDER, else what <data dir>/packs_folder holds.
 * Android's is the system's (platform/android.h bust_android_packs_folder). */
char const *bust_packs_folder(void);
/* Keeps `path` as the chosen folder (NULL or "": none). */
bool bust_packs_folder_set(char const *path);
/* The packs the chosen folder holds, the copies of the app's own counted too. */
int bust_packs_folder_count(void);
/* The pack the game runs from (NULL none): its row is `loaded`. */
void bust_packs_set_loaded(char const *path);
/* The pack to start from when none is named or remembered and there is no disc window to ask (a phone): of every
 * folder's packs with a disc's data, this engine's version before another, in the scan's order. False when there is none. */
bool bust_packs_pick(char *out, size_t n);
/* Writes `path` as the disc the next start plays (<data dir>/last_disc). */
bool bust_packs_remember(char const *path);
/* Whether a remembered or named path is a pack's (a pack's suffix, or one of Android's chosen folder: "saf:NAME"). */
bool bust_pack_path_is(char const *path);
/* A pack's path as the engine opens it: itself, or for "saf:NAME" (a pack in the folder the player chose on Android,
 * reached through the system) a path to a descriptor opened for it and kept. False when it cannot be opened. */
bool bust_pack_path_open(char const *path, char *out, size_t n);
/* An origin's word for a table: "ORIGINAL", "UNKNOWN", "MODDED", "MOD". */
char const *bust_pack_origin_name(int origin);

#endif
