/* discimg.h — the ISO 9660 file system of a PlayStation disc image (.claude/docs/formats/DiscImage.md).
 *
 * Reads a .cue sheet (its first data track's .bin), a raw .bin (2352-byte sectors) or a cooked .iso (2048-byte user
 * data). A file with Mode 2 Form 2 sectors (the XA music, the STR movies) is extracted as its raw 2352-byte sectors,
 * the layout the engine's XA and STR readers take; a cooked image has lost those sectors' last 276 bytes, so such a
 * file cannot be extracted from it. Tool-side: bustpack links it, the game does not. */
#ifndef BUST_FORMAT_DISCIMG_H
#define BUST_FORMAT_DISCIMG_H

#include <stdio.h>

#include "../util/bust_a_groove.h"

typedef struct bust_discimg bust_discimg;

/* Opens IMAGE (.cue, .bin or .iso; or "fd:N", an open descriptor its owner keeps, read through a copy: a document a
 * platform hands over without a path, POSIX); on failure returns NULL with the reason in err. */
bust_discimg *bust_discimg_open(char const *image, char *err, size_t err_size);
void bust_discimg_close(bust_discimg *d);
/* A file for reading: a path, or "fd:N" as bust_discimg_open takes it. */
FILE *bust_discimg_fopen(char const *path);

/* True when the image holds whole 2352-byte sectors (a .bin), false for a cooked .iso. */
bool bust_discimg_is_raw(bust_discimg const *d);

/* Called for each file as it is written: its path relative to the output root. */
typedef void (*bust_discimg_file_fn)(void *user, char const *rel_path);

typedef struct {
	int files;            /* written */
	int skipped_locale;   /* the other locales' trees, left out */
	int skipped_xa;       /* Form 2 files a cooked image cannot give */
	u64 bytes;
} bust_discimg_stats;

/* Whether the image's root directory holds a file of that name (its ISO 9660 name without the ";1"). */
bool bust_discimg_has_root_file(bust_discimg *d, char const *name);
/* A root directory file's bytes (exact name, the ";1" left out), at most `cap`: how many were read, 0 when there is no such file
 * or a read failed. */
u32 bust_discimg_read_root_file(bust_discimg *d, char const *name, u8 *buf, u32 cap);

/* Writes the disc's files under OUT_DIR, keeping the disc's directory names (the ";1" version suffix dropped).
 * Every language's trees are written (E F G I S); DUMMY.BIN (padding) is skipped. Returns false on a read or write error (the reason on log). */
bool bust_discimg_extract(bust_discimg *d, char const *out_dir, FILE *log, bust_discimg_file_fn cb, void *user,
	bust_discimg_stats *stats);

#endif
