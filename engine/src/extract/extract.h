/* extract.h — the content extractor: a disc tree and its EXE in, the content root's files out (.claude/docs/engine/CONTENT.md
 * "Extraction"). It reads the disc through `assets` and the EXE's tables, runs the overlays' own code in src/emu for what
 * they build in code (extract_*.c), and writes text files; it holds no state and makes no registry. The engine runs it
 * when a root is missing or old, the pack tool to carry a root. */
#ifndef BUST_EXTRACT_H
#define BUST_EXTRACT_H

#include "../format/assets.h"
#include "../format/xa.h"
#include "../game/exe.h"

/* The extracted content's format version: raised when the extractors' output changes, so an older root is extracted
 * again. */
enum { BUST_CONTENT_VERSION = 97 };

/* Writes the content root `dir` from the disc: what every language shares, and the current language's part; false if
 * the EXE is missing or a file cannot be written. */
bool bust_content_extract(bust_assets *assets, char const *dir);
/* Its two parts: the root's shared files, and one language's directory (bust_content_language_dir). */
bool bust_content_extract_shared(bust_assets *assets, char const *dir);
bool bust_content_extract_language(bust_assets *assets, char const *lang_dir);

/* The edition's XA song table from its EXE (0x80059c40, bust_edition xa_songs words of seconds; song i in file i / 8,
 * channel i % 8), at most `max`; -1 when the EXE lacks it. The extractor writes it as music.bdat. */
int bust_content_read_songs(bust_exe const *e, bust_xa_song *out, int max);

#endif
