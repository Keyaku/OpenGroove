/* loading_page.h — the battle's loading page (loading_page_build in loading_screen_step, EXE 0x8003af7c; layout read from
 * the page's packets in a mode-14 RAM dump): both dancers' name art, their names, the centre label, two gradient bars,
 * the letterbox tiles, the bottom label, and "STAGE n" in ladder rounds. Shown before the round, with the music held. */
#ifndef BUST_APP_LOADING_PAGE_H
#define BUST_APP_LOADING_PAGE_H

#include "../format/assets.h"
#include "../gfx/gfx.h"
#include "ascifont.h"

enum { BUST_LOADING_PAGE_FRAMES = 250 };   /* game frames on screen (the real load takes about 5 s) */

typedef struct {
	bool active;
	bool shown;              /* a frame of it was drawn: the round is built behind it from then on (main.c draw_loading) */
	int frames;              /* game frames left */
	u32 art[2], name[2], label[2];
	int art_w[2], art_h[2], name_w[2], name_h[2];
	int dancer[2];           /* dancer ids (13 shifts its name) */
	int round;               /* the ladder round (0-based), -1 outside the ladder */
	int announce;            /* the announcer's step (0x80097a6c): 0..3 playing, 4 done */
	bool plain;              /* the port's plain page (ANNOUNCE BATTLERS off): NOW LOADING... alone */
	bool tpl;                /* the template page (no page art: no disc content): the two names, "vs." between them */
	/* "STAGE n" from the EXE (lp->word[0] = 0: the layout's and the label table's): the language's word (0x80055824[language])
	 * and the text row's columns of the word and of the round string (0x80059b84 / 0x80059b8c[language]) */
	char word[24];
	int word_col, num_col;
} bust_loading_page;

enum {
	BUST_LOADING_VERSUS_CUE = 0x20f0,   /* the announcer's line between the two names */
	BUST_LOADING_ANNOUNCER_SLOT = 0x17,
};

/* The announcer (loading_screen_step's sequence 0x80097a6c): player 1's name cue, then the versus line, then player 2's
 * name cue (its second, or its first when it is dancer 11 or 12 and not player 1's), each once the previous one has ended.
 * `busy` is whether the previous cue still plays. Returns the cue to start now, or -1; a dancer without content cues ends
 * the sequence. */
int bust_loading_page_announce(bust_loading_page *lp, bool busy);

/* Whether the page may close: the announcer is done (the original's loader also waits out its ~5 s load, which the port's
 * load, done before the page opens, does not need). */
bool bust_loading_page_done(bust_loading_page const *lp);

/* Reads the page's word and columns for the region and language in force, where the executable is being read anyway (the
 * start, a language change): the page's own opening then reads no file for them. */
void bust_loading_page_words(bust_assets *a);

/* Loads the two dancers' page textures from their texture DFS (entry 0 the name art, 1 the name, 2 the labels: the centre
 * label in player 1's file, the bottom label in player 2's) and starts the page. */
bool bust_loading_page_open(bust_loading_page *lp, bust_assets *a, bust_renderer *r, char const *tex_path_p1,
	char const *tex_path_p2, int dancer_p1, int dancer_p2, int round);
/* The plain page: black, NOW LOADING... at the bottom left, no announcer (done at once: it stays while the round loads). */
void bust_loading_page_open_plain(bust_loading_page *lp);
void bust_loading_page_close(bust_loading_page *lp, bust_renderer *r);
/* An opened page without its art becomes the template page: "<P1>", "vs.", "<P2>" centred
 * over the static. `hold` (ANNOUNCE BATTLERS on): it stays 2 s, longer only while the round still loads; off: only while
 * the round loads. */
void bust_loading_page_template(bust_loading_page *lp, bool hold);
/* The template page's words in the built-in font when the font files are missing, after the frame's polygons (end_frame):
 * the built-in font's rects would be covered by them. */
void bust_loading_page_draw_text(bust_loading_page const *lp, bust_renderer *r);
/* Draws the page inside a gfx frame (`font` for "STAGE n"; NULL leaves it out). */
void bust_loading_page_draw(bust_loading_page const *lp, bust_renderer *r, bust_ascifont const *font);

#endif
