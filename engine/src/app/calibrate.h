/* calibrate.h — the calibration of a Bluetooth output's SOUND DELAY (the SOUND page's CALIBRATE).
 *
 * Practice's beat bar with its line travelling through, and the dancers' clap each time the line is in the middle of the green: sent to
 * the mixer ahead of that moment by the output's measured latency and the delay on the slider, so it is heard in the green
 * when the slider says what the output really takes. The slider moves the next clap at once; APPLY keeps the value, DISCARD
 * and BACK leave the setting as it was. */
#ifndef BUST_APP_CALIBRATE_H
#define BUST_APP_CALIBRATE_H

#include "../format/sfx.h"
#include "../platform/sdl.h"
#include "frontend_draw.h"
#include "settings.h"

#define BUST_CALIBRATE_PERIOD 1.5     /* the line's way through the bar, seconds */
#define BUST_CALIBRATE_GREEN 0.75     /* the green's middle, of the bar */
enum { BUST_CALIBRATE_STEP = 5 };         /* the slider's step, ms */
#define BUST_CALIBRATE_LEAD 0.06      /* a clap goes to the mixer at most this long before its moment, silence in front */

typedef struct {
	bool open;
	int value;        /* the slider's, ms: the setting takes it at APPLY */
	int cursor;       /* 0 the slider, 1 APPLY, 2 DISCARD */
	double start;     /* when the first line entered the bar, seconds of the caller's clock */
	long next;        /* the pass whose clap is next */
	int cue;          /* the last input's menu cue, 0 none */
	bust_settings *settings;
	s16 *clap;        /* the dancers' clap (BUST_CUE_CLAP, the disc's or the engine's own without one); NULL none */
	u32 clap_frames, clap_rate;
	int clap_volume;
} bust_calibrate;

/* `sfx`: the player whose banks hold the clap. `c` is zeroed or was opened before. */
void bust_calibrate_open(bust_calibrate *c, bust_settings *s, bust_sfx const *sfx, double now);
void bust_calibrate_close(bust_calibrate *c);
/* Feeds a button press; true when it was used. */
bool bust_calibrate_input(bust_calibrate *c, u32 buttons);
/* The pointer on a row, and on the slider (bust_fe_list_slider_at). */
bool bust_calibrate_point(bust_calibrate *c, int row);
void bust_calibrate_slide(bust_calibrate *c, int permille);

/* Whether pass c->next's clap is due at `now`, given what the output and the picture take (seconds): then its place (the
 * silence to put in front of it, in seconds) is in *wait and the next pass's is up. A clap whose moment went by by more than
 * 20 ms (the slider moved up) is left out. */
bool bust_calibrate_due(bust_calibrate *c, double now, double output, double picture, double *wait);
/* The claps due, played. */
void bust_calibrate_tick(bust_calibrate *c, bust_platform *p, double now);
/* The line's place at `now`, 0..1 of the bar. */
double bust_calibrate_line(bust_calibrate const *c, double now);

void bust_calibrate_draw_art(bust_calibrate const *c, bust_renderer *r, bust_fe_art const *art, u32 ticks, double now);

#endif
