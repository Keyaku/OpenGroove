/* staging.h — settings changed on a page and not yet in force: the rows that wait for APPLY (options.h bust_option_stages)
 * are edited on `staged` and reach the settings (`live`) together.
 *
 * `opened` is what the page began with, or what was last kept: APPLY is offered while `staged` differs from it, and DISCARD
 * goes back to it. A change that can lose the picture is kept only once the player says so: `previous` holds the settings
 * it replaced until then. */
#ifndef BUST_APP_STAGING_H
#define BUST_APP_STAGING_H

#include "settings.h"

typedef struct {
	bust_settings *live, *opened, *staged, *previous;   /* `staged` NULL: no row of the page waits */
} bust_staging;

void bust_staging_open(bust_staging *g, bust_settings *live);
void bust_staging_release(bust_staging *g);
bool bust_staging_pending(bust_staging const *g);
/* The staged rows into the settings; true when the change can lose the picture and waits for _keep or _revert. */
bool bust_staging_apply(bust_staging *g);
void bust_staging_keep(bust_staging *g);
void bust_staging_revert(bust_staging *g);
/* The settings as `opened` has them. */
void bust_staging_discard(bust_staging *g);

#endif
