/* pack.h — the asset pack (`.bustpak`): one file of named, checksummed,
 * optionally deflated entries. The format is specified in
 * .claude/docs/engine/DISTRIBUTION.md.
 *
 * The reader keeps only the table of contents in memory and fetches an entry
 * (seek, read, inflate, CRC check) when asked. The writer streams: each entry
 * goes to the file as it is added, so a pack of any size needs only the memory
 * of its largest entry. Entries are sorted by name in the table, so the same
 * set of assets always gives the same file.
 */
#ifndef BUST_PACK_PACK_H
#define BUST_PACK_PACK_H

#include "../util/bust_a_groove.h"

typedef enum {
	BUST_PACK_PNG = 1,
	BUST_PACK_FLAC = 2,
	BUST_PACK_DATA = 3
} bust_pack_kind;

/* ── reading ───────────────────────────────────────────────────────────────── */

typedef struct bust_pack bust_pack;

/* Where a pack's bytes come from. The default is a file, but a platform can
 * supply its own: a packaged asset, a memory-mapped file, a
 * network stream. Only random-access reads are needed. */
typedef struct {
	void *user;
	/* Reads `n` bytes at `offset` into `buf`; returns the bytes read (`n` on
	 * success, fewer at the end of the data or on an error). */
	size_t (*read_at)(void *user, u64 offset, void *buf, size_t n);
	/* Releases `user`; may be NULL. */
	void (*close)(void *user);
	u64 size;              /* the total length */
} bust_io;

/* Opens a pack over an I/O source (which it then owns: `close` is called when
 * the pack is closed, or at once if the open fails). */
bust_pack *bust_pack_open_io(bust_io const *io);

/* Opens a pack and reads its table. NULL when the file is missing, is not a
 * pack, or its table fails its checksum. */
bust_pack *bust_pack_open(char const *path);
void bust_pack_close(bust_pack *p);

u32 bust_pack_count(bust_pack const *p);
/* The checksum of the table of contents (every entry's name, size and checksum): the same for the same pack's bytes. */
u32 bust_pack_fingerprint(bust_pack const *p);
char const *bust_pack_name(bust_pack const *p, u32 index);
int bust_pack_kind_at(bust_pack const *p, u32 index);
u64 bust_pack_size_at(bust_pack const *p, u32 index);   /* the raw size */

/* The index of an entry by name (binary search), or -1. */
int bust_pack_find(bust_pack const *p, char const *name);

/* The raw bytes of an entry (inflated if needed, checksum verified). The buffer
 * is the caller's to free with `bust_free`; NULL when the entry is missing or
 * damaged. `*size` (may be NULL) receives the length. */
u8 *bust_pack_get(bust_pack const *p, char const *name, size_t *size);
/* An entry as text: bust_pack_get with a NUL after its bytes (not counted in `*size`). */
char *bust_pack_get_text(bust_pack const *p, char const *name, size_t *size);
/* A stored (not deflated) entry's place in the pack, for reading it in parts (bust_pack_read_at): false when the entry is
 * missing or deflated. The parts are not checked against the entry's checksum (the caller checks its own). */
bool bust_pack_stored_range(bust_pack const *p, char const *name, u64 *offset, u64 *size);
size_t bust_pack_read_at(bust_pack const *p, u64 offset, void *buf, size_t n);
/* Asks the system to read a range of the pack into its cache in the background (Linux and Android; nothing elsewhere or
 * on a caller's own reader): a later bust_pack_read_at of it does not wait for the drive. */
void bust_pack_read_ahead(bust_pack const *p, u64 offset, u64 n);
/* Reads ahead every entry whose name starts with prefix (from another thread: the round loader's) into a store that
 * bust_pack_get hands out once; returns the count read. Thread-safe with bust_pack_get. _drop frees what was not taken. */
int bust_pack_prefetch(bust_pack const *p, char const *prefix);
void bust_pack_prefetch_drop(bust_pack const *p);

/* ── writing ───────────────────────────────────────────────────────────────── */

typedef struct bust_pack_writer bust_pack_writer;

bust_pack_writer *bust_pack_writer_create(char const *path);

/* Adds an entry. `deflate` compresses it (for data that is not already
 * compressed). False on a duplicate name or a write error. */
bool bust_pack_writer_add(bust_pack_writer *w, char const *name, int kind,
	u8 const *data, size_t size, bool deflate);

/* Writes the table and the header and closes the file. */
bool bust_pack_writer_finish(bust_pack_writer *w);

#endif
