/* lang.h — the disc's language (the PAL release carries E, F, G, I and S).
 *
 * One process-wide choice, made at start from the settings (a change applies at the next start). The code names the English
 * files (STAGEE/, PLAYER1E/, PLAYER3E/, DFS1/<name>_E.DFS|BPE); the assets layer maps each such path to the chosen language's
 * file (`bust_lang_path`). The EXE's per-language tables are indexed by `bust_lang()` (.claude/docs/engine/LANGUAGES.md). */
#ifndef BUST_FORMAT_LANG_H
#define BUST_FORMAT_LANG_H

#include "../util/bust_a_groove.h"

enum { BUST_LANGS = 5 };
/* The language choices (the settings' LANGUAGE): the disc's five, then Japanese, the port's own text in Japanese over the
 * disc's English files (.claude/docs/engine/LANGUAGES.md "Japanese"). */
enum {
	BUST_LANG_JAPANESE = 5,
	BUST_LANG_CHOICES = 6,
};

int bust_lang(void);                 /* the disc's: 0 E, 1 F, 2 G, 3 I, 4 S */
void bust_lang_set(int lang);        /* the disc's language (out of range reads as 0); the text's follows it, but Japanese stays */
char bust_lang_letter(void);
/* A choice (0..BUST_LANG_CHOICES-1): the disc's language and the text's (Japanese: the disc's English). */
void bust_lang_choose(int choice);
int bust_lang_text(void);            /* the text's language: a choice, BUST_LANG_JAPANESE or the disc's */
char bust_lang_text_letter(void);    /* E F G I S, or J */
char const *bust_lang_name(int choice);   /* the choice's own name: the disc's five in the menu font's codes, Japanese in UTF-8 */

/* `path` with its English locale letter replaced by the chosen language's; `buf` when it changed, else `path`. */
char const *bust_lang_path(char *buf, size_t n, char const *path);

/* An English name (a directory when it ends in '/') and an unlocalised edition's name for it. */
typedef struct { char const *english, *name; } bust_path_alias;
/* An unlocalised edition (set by game/region.c from the edition record): its files carry no locale letter, bust_lang_path
 * maps the English names through `alias` and upper-cases the rest (the EXE's own paths are lower case). NULL: the locale
 * letters. */
void bust_lang_set_unlocalised(bust_path_alias const *alias, int count);

#endif
