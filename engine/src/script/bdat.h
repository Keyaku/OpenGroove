/* bdat.h — the engine's data files (.bdat, .claude/docs/engine/CONTENT.md): line-based text, `#` comments, sections of
 * `key = values` lines or tables of rows under named columns.
 *
 *   [dancer]
 *   code = FRIE
 *   announce = 0x2020 0x2021
 *
 *   [rig: node first_child next_sibling matrix_from rest_from]
 *   0   1  -1   0   0
 *
 * Values are integers (decimal, 0x hex, negative), bare words or "quoted strings", separated by spaces or tabs. A file is
 * parsed whole into one buffer and an array of tokens; the getters read from it, nothing is allocated per value. Errors
 * (a parse error, or a reader's with bdat_fail) name the file and the line. */
#ifndef BUST_SCRIPT_BDAT_H
#define BUST_SCRIPT_BDAT_H

#include "../util/bust_a_groove.h"

typedef struct bdat bdat;

/* Parses `text` (n bytes; copied) as the file `name`. NULL on a parse error, with the message in err. */
bdat *bdat_parse(char const *text, size_t n, char const *name, char *err, size_t err_size);
/* Reads and parses the file at path. NULL when it is missing (err empty) or does not parse (err set). */
bdat *bdat_load(char const *path, char *err, size_t err_size);
void bdat_free(bdat *f);

/* The section's index by name (its first, when several share it), or -1. */
int bdat_section(bdat const *f, char const *name);
/* The next section named `name` after section `after` (-1: the first), or -1: for repeated sections ([retarget] ...). */
int bdat_section_next(bdat const *f, int after, char const *name);
/* A table section's column count (0 for a key = values section), and a column's index by name (-1 when absent). */
int bdat_columns(bdat const *f, int sec);
int bdat_column(bdat const *f, int sec, char const *name);
bool bdat_column_name(bdat const *f, int sec, int col, char *out, size_t n);

/* key = values: whether the key is there; its integers into out (at most max), the count, or -1 when the key is absent or
 * a value is not an integer; its first value as text (a word or a string), false when absent. */
bool bdat_has(bdat const *f, int sec, char const *key);
int bdat_ints(bdat const *f, int sec, char const *key, s64 *out, int max);
s64 bdat_int(bdat const *f, int sec, char const *key, s64 fallback);
bool bdat_text(bdat const *f, int sec, char const *key, char *out, size_t n);
/* The key's value `i` (0 the first) as text; false when absent. */
bool bdat_text_at(bdat const *f, int sec, char const *key, int i, char *out, size_t n);
/* The key's value count (-1 when absent). */
int bdat_count(bdat const *f, int sec, char const *key);
/* A key = values section's lines in order: their count, line i's key, and its integers (as bdat_ints). */
int bdat_keys(bdat const *f, int sec);
bool bdat_key_name(bdat const *f, int sec, int i, char *out, size_t n);
int bdat_key_ints(bdat const *f, int sec, int i, s64 *out, int max);

/* A table's rows: the count, and row i's integers into out (at most max): the count read, or -1 when a value is not an
 * integer. A row's line, for messages. */
int bdat_rows(bdat const *f, int sec);
int bdat_row_ints(bdat const *f, int sec, int row, s64 *out, int max);
int bdat_row_line(bdat const *f, int sec, int row);
/* Row i's value in column c as text (a word, a string or a number as written); false when out of range. */
bool bdat_row_text(bdat const *f, int sec, int row, int col, char *out, size_t n);
/* The key's line (0 when absent), for messages. */
int bdat_key_line(bdat const *f, int sec, char const *key);

/* Every value, as written: the sections in file order and their names; a key line's value count, and a key line's or a
 * row's value j as BDAT_INT (num set), BDAT_WORD or BDAT_STRING (a quoted string; out set to the text in both cases), or
 * BDAT_NONE when out of range. An item's (a key line's or a row's) line, for messages. */
enum { BDAT_NONE, BDAT_INT, BDAT_WORD, BDAT_STRING };
int bdat_sections(bdat const *f);
bool bdat_section_name(bdat const *f, int sec, char *out, size_t n);
int bdat_key_count(bdat const *f, int sec, int i);
int bdat_key_value(bdat const *f, int sec, int i, int j, s64 *num, char *out, size_t n);
int bdat_row_value(bdat const *f, int sec, int row, int col, s64 *num, char *out, size_t n);
int bdat_item_line(bdat const *f, int sec, int i);

/* A reader's error: "<file>:<line>: <message>" into err (the first one kept; later ones dropped). */
void bdat_fail(bdat const *f, int line, char *err, size_t err_size, char const *msg);

#endif
