/* assets.h — disc navigation + logical asset lookup.
 *
 * The engine reads the original disc tree directly. `bust_assets` holds the
 * root of the extracted-or-raw disc directory and resolves logical names
 * (character code, stage code) to the concrete files.
 *
 * Disc layout (EU, PAL):
 *   BIN1 (DBI)              UI/index containers
 *   DFS1 (DFS, BPE)       title, mode select, view, sound banks
 *   PLAYER1E/P_<CODE>A1.DFS player 0's character textures (TIM) + node map overlay
 *   PLAYER1E/P_<CODE>B1.DFS player 1's copy of the same dancer (NOT costume B)
 *   PLAYER2/P_<CODE>A2.DFS  player 0's mesh (entry0) + animation (entry1)
 *   PLAYER2/P_<CODE>B2.DFS  player 1's copy
 *   PLAYER3E / PLAYER4      the same four files per dancer (A3/B3, A4/B4) for
 *                           costume B (see game/roster.h)
 *   STAGEE/ST_<CODE>.DFS    stage: DBI_W3, SEDT (audio), TIMs, camera path
 *   XA/DANCEXA*.XA          music streams
 *   STR (STR)               cutscene movies
 */
#ifndef BUST_FORMAT_ASSETS_H
#define BUST_FORMAT_ASSETS_H

#include "../pack/pack.h"
#include "../util/bust_a_groove.h"
#include "audio.h"
#include "formats.h"
#include "texture.h"

typedef struct bust_assets bust_assets;

/* Opens the game's assets from a disc tree (the legacy containers: this is the
 * packer's source and the tests' oracle). */
bust_assets *bust_assets_open(char const *disc_root);
/* The disc tree's directory ("" for a pack alone). */
char const *bust_assets_root(bust_assets const *a);

/* Opens them from an asset pack, which is how the game runs
 * (.claude/docs/engine/DISTRIBUTION.md). The pack is read through `io`, so a platform can
 * back it with whatever it has; `bust_assets_open_pack_file` is the file case. */
struct bust_pack;
bust_assets *bust_assets_open_pack_file(char const *pack_path);
/* Both: every file and archive is looked up in the unpacked tree first and in the pack when the tree does not have it
 * (so the unpacked files can be tested while the pack format evolves). Either may be NULL / empty. */
bust_assets *bust_assets_open_both(char const *disc_root, char const *pack_path);
bust_assets *bust_assets_open_pack(struct bust_pack *pack);   /* takes ownership */
struct bust_pack *bust_assets_pack(bust_assets *a);          /* the pack, or NULL on a disc */
/* A pack's files of raw CD sectors (a movie: pack/cdsector.h) come back with their EDC and ECC as on the disc. Off by
 * default: the players read the data alone, and the sums are the unpacking's cost. bustpack's verify and unpack turn
 * it on. */
void bust_assets_set_exact(bust_assets *a, bool exact);

void bust_assets_close(bust_assets *a);

/* Raw file access; returns NULL when the path is absent. */
u8 const *bust_assets_file(bust_assets *a, char const *rel_path, size_t *size_out);
/* Gives back the whole files bust_assets_file read (the disc's executable, read for its tables: 336 KB): the next read of
 * one reads it again. For the end of a load, when no caller holds a file's bytes (a load's readers copy what they take). */
void bust_assets_drop_files(bust_assets *a);
/* Closes every archive opened so far (the cache holds at most 192): a tool walking the whole disc (bustpack) calls it after
 * each one. Archives handed out before are invalid after it. */
void bust_assets_drop_archives(bust_assets *a);
/* The archives opened so far (a mark), and closing the ones opened after a mark: a loader whose archives nobody keeps a
 * pointer into (the front end's art: decoded into textures and sounds at load) gives their bytes back; a later open of the
 * same file reads it again. An archive kept (bust_archive_keep) stays open. */
int bust_assets_mark(bust_assets const *a);
void bust_assets_release_since(bust_assets *a, int mark);
/* The same file read without the cache (a movie: megabytes read once): the buffer is the caller's to free with bust_free;
 * NULL when neither the tree nor the pack has it. */
u8 *bust_assets_read(bust_assets *a, char const *rel_path, size_t *size_out);
/* A movie's file for its player: as bust_assets_read, or (`*entry` true) the pack's entry as it is stored, for
 * bust_str_open_entry, which does not wait for the frames' decoding. */
u8 *bust_assets_read_movie(bust_assets *a, char const *rel_path, size_t *size_out, bool *entry);
/* A movie's file as a source of reads, for a player that reads it as it plays (bust_str_open_stream, which takes the
 * source): the tree's file, or the pack's entry when it is stored (a chunked one, pack/movie.h). False when neither is
 * there: an older pack's entry is deflated, and is read whole (bust_assets_read_movie). */
bool bust_assets_movie_io(bust_assets *a, char const *rel_path, bust_io *io);
/* Reads a file or an archive ahead, from another thread (the round loader's), so its later open reads memory: a pack's
 * entries go to the pack's read-ahead store (bust_pack_prefetch), an unpacked tree's file is read once into the system's
 * cache. Touches nothing of the assets' own state. */
void bust_assets_prefetch(bust_assets *a, char const *rel_path);

/* ── Archives ──────────────────────────────────────────────────────────────── */

/* An archive is one of the disc's DFS files: a numbered list of entries. What
 * an entry is decides how the engine reads it: a texture (an image), a bank of
 * sounds, or raw bytes for everything else (meshes, animation, camera paths,
 * which keep their legacy encoding until their own schemas exist). The same
 * calls work over a disc tree and over a pack, and give identical results. */
typedef struct bust_archive bust_archive;

typedef enum {
	BUST_ENTRY_RAW = 0,
	BUST_ENTRY_TEXTURE,
	BUST_ENTRY_SOUNDS
} bust_entry_kind;

/* The kind the packer and the disc reader both give a DFS entry's bytes. */
bust_entry_kind bust_entry_classify(u8 const *data, u32 size);

/* The archive at a disc-relative path (e.g. "STAGEE/ST_FRIE.DFS"), or NULL.
 * Archives are cached inside `bust_assets` and live as long as it does, so
 * pointers into their raw entries stay valid. */
bust_archive *bust_assets_archive(bust_assets *a, char const *rel_path);
/* The archive's keep count: a holder of pointers into its entries (a mesh, clips, a stage) keeps it, and gives it back when it
 * lets them go. bust_assets_release_since leaves a kept archive open (and cached), so a holder that outlives the round that
 * opened its archive still reads valid memory; it is closed by a later release once nothing keeps it. bust_assets_close and
 * bust_assets_drop_archives close everything. */
void bust_archive_keep(bust_archive *ar);
void bust_archive_unkeep(bust_archive *ar);

u32 bust_archive_count(bust_archive const *ar);
/* The archive was read from a disc tree: its entries are then decoded from its own bytes alone, so two threads may
 * each read an archive of their own at once. */
bool bust_archive_from_tree(bust_archive const *ar);
bust_entry_kind bust_archive_kind(bust_archive const *ar, u32 index);

/* An entry's bytes as the legacy codecs expect them: valid for RAW entries
 * (NULL for textures and sounds in a pack, which have no legacy bytes). */
u8 const *bust_archive_raw(bust_archive *ar, u32 index, size_t *size);

/* A TIM's flags word and its image block's VRAM rectangle (x, w in halfwords; y, h in lines), parsed from its bytes. */
bool bust_tim_place(u8 const *tim, size_t size, u32 *flags, u16 rect[4]);

/* The same for an archive entry: parsed from the bytes of a disc tree's entry or a pack's RAW entry; a pack's TEXTURE
 * entry has them in the archive index (a pack without them: false). */
bool bust_archive_tim_place(bust_archive *ar, u32 index, u32 *flags, u16 rect[4]);

/* A TEXTURE entry as a texture; the caller owns the buffers (bust_texture_free,
 * or hand it to the renderer). */
bool bust_archive_texture(bust_archive *ar, u32 index, bust_texture *out);

/* A replacement for a texture entry (the mods' art, script/mod_files.h): given the archive's path, the entry and the decoded
 * original, fills `out` and returns true to use it instead. */
typedef bool (*bust_texture_hook)(char const *archive_path, u32 index, bust_texture const *orig, bust_texture *out);
void bust_assets_set_texture_hook(bust_texture_hook hook);

/* A SOUNDS entry as a bank of clips; free with bust_sound_bank_free. */
bool bust_archive_sounds(bust_archive *ar, u32 index, bust_sound_bank *out);

/* Path of a character resource, e.g. bust_assets_char_path(a, "FRIE", 'A', 2).
 * `player` is 1..4 (the PLAYERn tree), `variant` 'A'/'B', `which` 1 or 2
 * (the A1/A2 or B1/B2 file suffix). */
char const *bust_assets_char_path(bust_assets const *a, char const *code, char variant,
	int which, int player);
char const *bust_assets_stage_path(bust_assets const *a, char const *code);

#endif
