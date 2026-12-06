/* zip.h — reading a .zip archive (a mod delivered as one file, .claude/docs/engine/CONTENT.md "Mods").
 *
 * The engine's own reader over the central directory: stored and deflated entries (pack/inflate.h), each checked against
 * its CRC-32. Not read: ZIP64, encryption, other methods, multi-disk archives.
 */
#ifndef BUST_PACK_ZIP_H
#define BUST_PACK_ZIP_H

#include "../util/bust_a_groove.h"

/* An entry's bytes, by its name in the archive (plain parts separated by /); false stops the read as a failure. */
typedef bool (*bust_zip_put)(void *user, char const *name, u8 const *data, size_t n);

/* Reads the archive at `zip`, handing each file to `put`. An entry whose name is not a plain relative path (absolute, a
 * drive, a `.` or `..` part, a backslash, a control character) fails the whole archive before anything is handed out, as
 * does one over 256 MiB or a total over 1 GiB. When every file is under one top directory, that directory is dropped from
 * the names (`top` gets it, "" otherwise). Returns the files handed out, or -1 with the reason in `err`. */
int bust_zip_read(char const *zip, bust_zip_put put, void *user, char *top, size_t top_size, char *err, size_t err_size);

/* Writing an archive: the files added one by one (deflated when that is smaller, else stored), then finished (the
 * directory written, the file closed, the writer freed). bust_zip_add fails on a name that is not a plain relative path. */
typedef struct bust_zip_writer bust_zip_writer;
bust_zip_writer *bust_zip_create(char const *path);
bool bust_zip_add(bust_zip_writer *z, char const *name, u8 const *data, size_t n);
bool bust_zip_finish(bust_zip_writer *z);

#endif
