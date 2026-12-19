/* translate.h — the port's own text in the disc's language.
 *
 * The disc's strings (the EXE's tables, the label art) are the language's already (.claude/docs/engine/LANGUAGES.md); this is for the
 * text the port adds: its lists, values, dialogs. The code keeps its English text; the draw sites pass it through `bust_tr`,
 * which returns the language's text from `scripts/lang/<f|g|i|s>.txt`, or the English text itself when there is none
 * (English, a missing file, a string not translated). One text file per language, `KEY=TEXT` per line, `#` comments, the key the
 * exact English text, the text as a translator writes it (UTF-8, any case, accents as usual): `bust_tr_load` converts it to the
 * font's upper case with the disc's accent codes (acute `}` after the letter, diaeresis `~`, grave `` ` ``; circumflex, tilde and
 * cedilla have no code and become the plain letter). Loaded once at start into a hash table: a lookup is one hash and one compare, no allocation. */
#ifndef BUST_APP_TRANSLATE_H
#define BUST_APP_TRANSLATE_H

#include "../util/bust_a_groove.h"

/* Loads <scripts_dir>/lang/<letter>.txt for the running language (nothing for English). Returns the number of entries. */
int bust_tr_load(char const *scripts_dir);
/* The language's text for `s`, else `s` (valid as long as `s` and the loaded table). */
char const *bust_tr(char const *s);
/* The language's text for `s` without the accent codes, for a face that has none (the notices' 5 x 7 one draws a code as
 * its character): the plain letters. Japanese comes as it is. The text lives in one of four buffers used in turn. */
char const *bust_tr_plain(char const *s);
/* A sentence (the help box's, the disc window's) in the language as its translator wrote it (lang/<letter>_text.txt: mixed
 * case, UTF-8 accents, drawn by app/ui_font.h), else `s`. */
char const *bust_tr_sentence(char const *s);
/* A sentence by its id (lang/<letter>_text.txt `ID=TEXT`: the Tutorial's and the manual's, whose long texts would make poor
 * keys), else `english`, the text the source or its data file holds. */
char const *bust_tr_id(char const *id, char const *english);
/* The engine's word `id` (data/text.bdat, bust_text) translated: for the draw sites that are not a list, a dialog or the bar. */
char const *bust_tr_text(char const *id);
/* Starts recording every string looked up that has no translation (a template for translators); bust_tr_dump writes
 * them as `KEY=` lines (or `KEY=KEY`) to the file. */
void bust_tr_record(bool on);
bool bust_tr_dump(char const *path);
void bust_tr_free(void);
/* The language changed (bust_lang): the running table is set aside (its texts stay valid until bust_tr_free) and the new
 * language's is loaded; the count of entries read. */
int bust_tr_reload(char const *scripts_dir);

#endif
