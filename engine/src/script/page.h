/* page.h — the settings pages from the menu files (engine/scripts/data/menus/<name>.bdat, script/menu.h): a list of rows
 * the player walks and changes in place (app/option_page.h).
 *
 * A page is a [menu] section (title = TEXT, look = NAME (app/look.h), back = false | TEXT), an optional [look] section of its
 * own layout values, and in order its
 *   [header] label = TEXT                                         a section's heading (not selectable)
 *   [rows] heading = TEXT, rows = NAME ...                        the engine's own settings by name (app/options.h), under a
 *                                                                 heading: their labels and values are the engine's
 *   [row] label = TEXT, option = NAME, choices = A B ...           a setting (app/page_values.h) and its values' labels
 *   [row] label = TEXT, option = NAME, range = LO HI STEP, unit = TEXT   a plain number on a slider, shown with the unit
 *   [row] label = TEXT, option = NAME, action = ACTION             a pick: the setting's own list of values, the confirm acts on it
 *   [row] label = TEXT, action = ACTION, confirm = TITLE LINE LINE an action; with confirm it asks NO / YES first
 *   [row] label = BACK, action = back                             the page's own BACK (else the engine adds one, last)
 *   [legend] play = TEXT, stop = TEXT                              a line that tells a pick's buttons while the cursor is on one
 * with, on any of them, visible = <condition> (not listed when false) and gap = N (lines left above it, none
 * above the first in view), and on a [row] available = <condition> (script/menu.h; dimmed and skipped when false).
 *
 * A look that draws the rows on plates has the row's label in two parts: badge = TEXT on the short plate at the left (or its
 * picture, badge_art = U V W H in the look's badge sheet) and text = TEXT on the plate beside it; the label stays the plain
 * list's and the help's key. A slider's line takes colour = R G B.
 *   [tab] label = TEXT                                            what follows is under this tab (L1 / R1 switch); without a
 *                                                                 label, what follows is under every tab
 * `script = MODULE` on a setting's [row]: the Lua module returns a table of functions, each given the value and each optional:
 * listed (false: no row), locked (a text: why it cannot change now), text (the value's text), changed.
 * Menus extended by the engine or a mod (script/menu.h bust_menu_files): their rows follow, under a tab of the mod's name when
 * the page has tabs and the extension names none; a [tab] of a label the page has goes on with it.
 * A text may be an id of data/text.bdat's `settings.` ones.
 * Actions: unlock_all, calibrate, play_song, play_sfx, reset (the page's settings to their defaults, but a row's with
 * `reset = false`; `reset = N` is the value it takes instead), back. */
#ifndef BUST_SCRIPT_PAGE_H
#define BUST_SCRIPT_PAGE_H

#include "../game/roster.h"
#include "../util/bust_a_groove.h"

struct bust_assets;
struct bust_archive;

enum {
	BUST_PAGE_ROWS = 64,
	BUST_PAGE_CHOICES = 8,
	BUST_PAGE_TEXT = 40,
	BUST_PAGE_TABS = 8,
};

typedef enum { BUST_PAGE_HEADER = 0, BUST_PAGE_OPTION, BUST_PAGE_ACTION, BUST_PAGE_LEGEND, BUST_PAGE_TAB } bust_page_row_kind;

typedef struct {
	u8 kind;                                   /* bust_page_row_kind */
	bool listed;                               /* OPTION: of a [rows] section: its label, text and place are the engine's */
	bool keep, resets;                         /* OPTION: `reset = false`; `reset = N` */
	s32 reset;                                 /* N */
	s16 setting;                               /* OPTION: its row in app/options.h, -1 for another's (the page sets it) */
	char why[96];                              /* what `script` says of it (the page sets it) */
	char const *lock;                          /* why it cannot change now, a key of help.bdat's `lock` texts or the text itself (the page sets it); NULL */
	bool enabled;
	bool marked;                               /* drawn with the list's mark (the page's current choice) */
	bool needed;                               /* OPTION: a shader in force needs its value: a star after the label (the page sets it) */
	bool choice;                               /* ACTION: one of a set, the marked one in force: a tap on it selected runs it */
	u8 field;                                  /* ACTION: its value is a text the player types, drawn in a box as typed (the page sets it): 1, 2 while typed into */
	char label[BUST_PAGE_TEXT];
	char value[BUST_PAGE_TEXT];                /* ACTION: a text at the value's place (the page sets it); empty none */
	char option[64];                           /* OPTION: the setting's name; with a dot a mod's own (script/mod_settings.h) */
	char script[48];                           /* OPTION: the module asked about the row (bust_page_script_*); empty none */
	char choices[BUST_PAGE_CHOICES][16];       /* OPTION: its values' labels */
	int choice_count;
	bool slider;                               /* OPTION: a number between lo and hi in steps, in place of the choices */
	int lo, hi, step;
	char unit[8];
	bool pick;                                 /* OPTION: the values are the setting's own list, the confirm runs `action` on it */
	char badge[16], text[BUST_PAGE_TEXT];      /* on plates: the label's two parts (empty text: the label) */
	s16 badge_art[4];                          /* on plates: the badge as a picture, u v w h (w 0: the text) */
	u32 colour;                                /* a slider's line, 0xRRGGBB */
	int gap;                                   /* lines left above the row */
	char play[16], stop[16];                   /* LEGEND */
	char action[16];                           /* ACTION, or a pick's: its name */
	char help[24];                             /* the help box's key for the row, when not its label (two rows of one label) */
	char confirm[3][BUST_PAGE_TEXT];           /* ACTION: the question (the title) and up to two lines under it (empty: none) */
} bust_page_row;

typedef struct { bool all_unlocked; } bust_page_ctx;

/* The rows of the page `name` (at most BUST_PAGE_ROWS) and its title; -1 when there is no such page, 0 (and a message) when it
 * is wrong. */
int bust_script_page_rows(char const *name, bust_page_ctx const *ctx, bust_page_row *rows, char *title, int title_size);

/* scripts/data/story_order.bdat: each dancer's place (by dancer id, the rows naming a code the roster has), the spread and
 * the custom stages' weight for Story's WEIGHTED order; false (and the values left as they were) without a readable file. */
bool bust_script_story_order(f32 place[BUST_ROSTER_MAX], f32 *spread, f32 *custom_weight);

/* scripts/assets/art/<set>.bdat [art] `key` (the edition's art set: ja.bdat, then intl.bdat for a key it lacks): the archive
 * into archive[n] and up to `max` entries; the entry count, 0 for a key no file has or a picture the set lacks (`none`). */
int bust_art_entries(char const *key, char *archive, size_t n, u32 *entries, int max);
/* Entry `i` of `key` (bust_art_entries), into archive[n]; false when there is no such entry. */
bool bust_art_entry(char const *key, int i, char *archive, size_t n, u32 *entry);
/* The archive of `key` from the assets and its entry `i` into *entry; NULL without them. */
struct bust_archive *bust_art_archive(struct bust_assets *a, char const *key, int i, u32 *entry);
/* The art set's [art] `key` as numbers (a cut: palette row, x, y, w, h); the count read, 0 without it. */
int bust_art_ints(char const *key, int *out, int max);

/* scripts/data/text.bdat [text: id text]: the engine's own words by id, as written (English; the draw paths translate
 * them, translate.h). The id itself, reported once, when the table lacks it. The pointer stays valid. */
char const *bust_text(char const *id);

/* scripts/data/menus/help.bdat: the description of row `key` on screen `screen` (else the screen's "*"); false when there is none. */
bool bust_script_help(char const *screen, char const *key, char *out, int out_size);

#endif
