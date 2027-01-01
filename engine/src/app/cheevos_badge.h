/* cheevos_badge.h — the achievements' pictures (RetroAchievements' badges, 64 x 64 PNGs on the site's image server), for the
 * notices. Once a set is loaded its badges are fetched, two at a time, and kept as the files they came as in the cache
 * directory (app/paths.h bust_cache_dir, `badges/`); a run that finds them there asks for none. What could not be fetched
 * is left out of this run: a notice without its badge is drawn without one.
 * .claude/docs/engine/RETROACHIEVEMENTS.md "The badges". */
#ifndef BUST_APP_CHEEVOS_BADGE_H
#define BUST_APP_CHEEVOS_BADGE_H

#include "../cheevos/cheevos_http.h"

enum { BUST_CHEEVOS_BADGE_MOST = 256 };   /* the largest side read */

typedef struct bust_cheevos_badges bust_cheevos_badges;

/* `http` outlives the requests it was given: close it first, then these. `host`: a test's server, whose plain http:// is
 * taken as well as https (NULL none). NULL without memory. */
bust_cheevos_badges *bust_cheevos_badges_open(bust_cheevos_http *http, char const *user_agent, char const *host);
void bust_cheevos_badges_close(bust_cheevos_badges *b);

/* The picture `name` (the server's: letters, digits, `_` and `-`) at `url`, fetched in a later pass unless it is kept. */
void bust_cheevos_badges_want(bust_cheevos_badges *b, char const *name, char const *url);
/* What was wanted is asked for, while fewer than two requests are out. */
void bust_cheevos_badges_pass(bust_cheevos_badges *b);

/* The kept picture as RGBA, w x h (the caller's to free with bust_free); `grey`: without its colours, for an achievement
 * not earned. NULL when it is not kept or cannot be read. */
u8 *bust_cheevos_badge_read(char const *name, bool grey, int *w, int *h);

#endif
