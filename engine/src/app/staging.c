/* staging.c — see staging.h. */
#include "staging.h"

#include <string.h>

void bust_staging_open(bust_staging *const g, bust_settings *const live)
{
	bust_staging_release(g);
	g->live = live;
	g->opened = bust_settings_clone(live);
	g->staged = bust_settings_clone(live);
}

void bust_staging_release(bust_staging *const g)
{
	bust_settings_destroy(g->opened);
	bust_settings_destroy(g->staged);
	bust_settings_destroy(g->previous);
	memset(g, 0, sizeof *g);
}

bool bust_staging_pending(bust_staging const *const g)
{
	return g->opened && g->staged && !bust_settings_system_equal(g->opened, g->staged);
}

/* A change that can leave the player without a picture: another renderer (the window is rebuilt), or a display mode set
 * (FULLSCREEN entered or left, its size or its rate changed). A window's or a borderless window's size, shape and frame cap
 * are the desktop's own modes and cannot: they are kept without a question, as the dither, the vsync, the filter... */
static bool loses_display(bust_settings const *const a, bust_settings const *const b)
{
	int aw = 0, ah = 0, bw = 0, bh = 0;
	bust_settings_window_size(a, &aw, &ah);
	bust_settings_window_size(b, &bw, &bh);
	bool const fa = bust_settings_window_type(a) == BUST_WINDOW_TYPE_FULLSCREEN, fb = bust_settings_window_type(b) == BUST_WINDOW_TYPE_FULLSCREEN;
	if (bust_settings_renderer(a) != bust_settings_renderer(b) || fa != fb) {
		return true;
	}
	return fa && (aw != bw || ah != bh || bust_settings_render_rate(a) != bust_settings_render_rate(b)
		|| bust_settings_display_aspect(a) != bust_settings_display_aspect(b));
}

static void opened_is(bust_staging *const g, bust_settings const *const s)
{
	bust_settings_destroy(g->opened);
	g->opened = bust_settings_clone(s);
}

bool bust_staging_apply(bust_staging *const g)
{
	if (!g->staged) {
		return false;
	}
	bool const ask = loses_display(g->live, g->staged);
	if (ask) {
		bust_settings_destroy(g->previous);
		g->previous = bust_settings_clone(g->live);
	}
	bust_settings_copy_system(g->live, g->staged);
	if (!ask) {
		bust_settings_commit_held(g->live);   /* the page's APPLY: the console's changes for the run are the settings now */
		opened_is(g, g->staged);
	}
	return ask;
}

void bust_staging_keep(bust_staging *const g)
{
	bust_settings_commit_held(g->live);
	opened_is(g, g->live);
	bust_settings_destroy(g->previous);
	g->previous = NULL;
}

void bust_staging_revert(bust_staging *const g)
{
	if (g->previous) {
		bust_settings_copy_system(g->live, g->previous);
		bust_settings_copy_system(g->staged, g->previous);
	}
	bust_settings_destroy(g->previous);
	g->previous = NULL;
}

void bust_staging_discard(bust_staging *const g)
{
	if (g->opened) {
		bust_settings_copy_system(g->live, g->opened);
	}
}
