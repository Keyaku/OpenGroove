/* manual_screen.h — the in-game manual (EXTRA > MANUAL): a booklet.
 *
 * Sections are tabs under the title (L1 / R1, or a click or a tap on one), each a run of pages turned with Left / Right, a
 * swipe across the page or the two arrows beside the page's number; a page slides out as the next slides in. BACK closes
 * it. The content is scripts/data/manual.bdat: titles, paragraphs, buttons drawn in the icon set in force, and figures
 * drawn from the player's disc (the move bar, the gauge, the attack icons), and the dancers' cards (portrait and name from
 * the disc) each with a few lines about them. The text is the port's own.
 *
 * See .claude/docs/engine/MENUS.md "The manual".
 */
#ifndef BUST_APP_MANUAL_SCREEN_H
#define BUST_APP_MANUAL_SCREEN_H

#include "../game/frontend.h"
#include "../gfx/gfx.h"
#include "frontend_draw.h"
#include "hud_art.h"

enum {
	BUST_MANUAL_TABS_MAX = 8,
	BUST_MANUAL_SLIDE = 10,   /* ticks a page turn takes */
};

typedef struct {
	bool open;
	int tab, page;
	int from_tab, from_page;   /* the page sliding out */
	int slide;                 /* ticks of the turn left, 0 at rest */
	int slide_dir;             /* 1: the new page comes in from the right */
	int cue;                   /* the last input's menu cue, 0 none */
} bust_manual;

/* Opens the manual at its first page (the content is read on the first use; false when the data file has none). */
bool bust_manual_open(bust_manual *m);
/* Feeds the buttons pressed (BUST_PAD_*); true when one was used. BACK closes (m->open false). */
bool bust_manual_input(bust_manual *m, u32 pressed);
/* Opens section `tab` at its first page (a click or a tap on its tab); true when it changed. */
bool bust_manual_tab(bust_manual *m, int tab);
/* `ticks` game ticks passed: the page turn's slide. */
void bust_manual_tick(bust_manual *m, int ticks);
/* Draws it over the menus' noise: the list's title, tabs and bar, then the page. `fe` gives the save's record (which
 * dancers are open). */
void bust_manual_draw(bust_manual const *m, bust_renderer *r, bust_fe_art const *art, bust_hud_art const *hud, bust_frontend const *fe, u32 ticks);

/* The content, for the checks: the sections, a section's pages, and the lines a page's blocks take in the language set
 * against the lines the page has (tests/test_manual.c: no page runs past the frame). */
int bust_manual_tabs(void);
int bust_manual_pages(int tab);
int bust_manual_page_height(int tab, int page);
int bust_manual_page_room(void);
/* Block `i` of a page: its kind's name, English text and the text's id in the languages' sentence files (false past the
 * page's blocks). */
bool bust_manual_block(int tab, int page, int i, char const **kind, char const **text, char const **id);
/* A dancer's notes beside its card (scripts/assets/lore/dancers.bdat, read with the disc's other assets: a mod's copy
 * wins) in the running language, else its English, into out; false when there are none. */
bool bust_manual_dancer_notes(char const *code, char *out, size_t n);
/* The width a `key` block's button (its name in the data file: up, circle, attack, start, ...) is drawn at in the icon set
 * in force, 0 for a name that is none: for checking that every set draws every button the manual names. */
int bust_manual_button_width(bust_hud_art const *hud, char const *name);
/* Forgets the content read (a mod change, a test). */
void bust_manual_reset(void);

#endif
