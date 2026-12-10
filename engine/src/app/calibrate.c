/* calibrate.c — see calibrate.h. */
#include "calibrate.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../game/cue.h"
#include "../script/layout.h"
#include "../script/page.h"

enum { ROW_SLIDER, ROW_APPLY, ROW_DISCARD, ROWS };

static int clamp_delay(int const ms)
{
	return ms < BUST_BT_DELAY_MIN ? BUST_BT_DELAY_MIN : ms > BUST_BT_DELAY_MAX ? BUST_BT_DELAY_MAX : ms;
}

void bust_calibrate_close(bust_calibrate *const c)
{
	bust_free(c->clap);
	c->clap = NULL;
	c->open = false;
}

void bust_calibrate_open(bust_calibrate *const c, bust_settings *const s, bust_sfx const *const sfx, double const now)
{
	bust_calibrate_close(c);
	memset(c, 0, sizeof *c);
	c->clap = bust_sfx_cue_clip(sfx, BUST_CUE_CLAP, &c->clap_frames, &c->clap_rate, &c->clap_volume);
	c->settings = s;
	c->value = bust_settings_bt_delay(s);
	c->start = now + 0.5;   /* the screen first */
	c->open = true;
}

static void leave(bust_calibrate *const c, bool const keep)
{
	if (keep) {
		bust_settings_set_bt_delay(c->settings, c->value);
	}
	bust_calibrate_close(c);
}

bool bust_calibrate_input(bust_calibrate *const c, u32 const buttons)
{
	if (!c->open) {
		return false;
	}
	c->cue = 0;
	int const side = (buttons & BUST_PAD_RIGHT) ? 1 : (buttons & BUST_PAD_LEFT) ? -1 : 0;
	if (buttons & (BUST_PAD_BACK | BUST_PAD_TRIANGLE)) {
		leave(c, false);
		c->cue = bust_fe_leave_cue();
		return true;
	}
	if (buttons & (BUST_PAD_UP | BUST_PAD_DOWN)) {
		c->cursor = (c->cursor + ((buttons & BUST_PAD_DOWN) ? 1 : ROWS - 1)) % ROWS;
		c->cue = BUST_FE_SEL_CUE_MOVE;
		return true;
	}
	if (side && c->cursor == ROW_SLIDER) {   /* no cue: the clap is what is listened to */
		c->value = clamp_delay(c->value + side * BUST_CALIBRATE_STEP);
		return true;
	}
	if ((buttons & (BUST_PAD_CROSS | BUST_PAD_START)) && c->cursor != ROW_SLIDER) {
		leave(c, c->cursor == ROW_APPLY);
		c->cue = BUST_FE_SEL_CUE_CONFIRM;
		return true;
	}
	return false;
}

bool bust_calibrate_point(bust_calibrate *const c, int const row)
{
	if (!c->open || row < 0 || row >= ROWS) {
		return false;
	}
	c->cursor = row;
	return true;
}

void bust_calibrate_slide(bust_calibrate *const c, int const permille)
{
	if (!c->open || permille < 0) {
		return;
	}
	int const span = BUST_BT_DELAY_MAX - BUST_BT_DELAY_MIN;
	int const v = (span * permille / 1000 + BUST_CALIBRATE_STEP / 2) / BUST_CALIBRATE_STEP * BUST_CALIBRATE_STEP;
	c->cursor = ROW_SLIDER;
	c->value = clamp_delay(BUST_BT_DELAY_MIN + v);
}

bool bust_calibrate_due(bust_calibrate *const c, double const now, double const output, double const picture, double *const wait)
{
	for (;;) {
		/* the line drawn at `middle` is seen a picture's latency later; the clap is heard then when it is mixed this long before */
		double const middle = c->start + ((double)c->next + BUST_CALIBRATE_GREEN) * BUST_CALIBRATE_PERIOD;
		double const at = middle + picture - output - c->value / 1000.0;
		if (now < at - BUST_CALIBRATE_LEAD) {
			return false;
		}
		c->next++;
		if (now <= at + 0.02) {
			*wait = at > now ? at - now : 0.0;
			return true;
		}
	}
}

void bust_calibrate_tick(bust_calibrate *const c, bust_platform *const p, double const now)
{
	double wait;
	if (!c->open || !bust_calibrate_due(c, now, bust_platform_output_latency(p), bust_platform_video_latency(p), &wait)) {
		return;
	}
	if (!c->clap || !c->clap_rate) {
		return;
	}
	u32 const silence = (u32)(wait * c->clap_rate), n = silence + c->clap_frames;
	s16 *const pcm = bust_calloc(n, sizeof(s16));
	if (!pcm) {
		return;
	}
	memcpy(pcm + silence, c->clap, (size_t)c->clap_frames * sizeof(s16));
	bust_platform_play(p, pcm, n, c->clap_rate, c->clap_volume);   /* the mixer takes a copy */
	bust_free(pcm);
}

double bust_calibrate_line(bust_calibrate const *const c, double const now)
{
	double const t = (now - c->start) / BUST_CALIBRATE_PERIOD;
	return t < 0.0 ? 0.0 : t - floor(t);
}

void bust_calibrate_draw_art(bust_calibrate const *const c, bust_renderer *const r, bust_fe_art const *const art, u32 const ticks, double const now)
{
	if (!c->open) {
		return;
	}
	char value[16];
	snprintf(value, sizeof value, "%d MS", c->value);
	int const at = (c->value - BUST_BT_DELAY_MIN) * 1000 / (BUST_BT_DELAY_MAX - BUST_BT_DELAY_MIN);
	bust_fe_widget const slider = { .kind = BUST_FE_WIDGET_SLIDER, .permille = at };
	bust_fe_list_row const rows[ROWS] = {
		{ bust_text("calibrate.delay"), value, true, false, false, &slider, false },
		{ bust_text("calibrate.apply"), NULL, true, false, false, 0, false },
		{ bust_text("calibrate.discard"), NULL, true, false, false, 0, false },
	};
	if (!bust_fe_draw_list(art, r, ticks, bust_text("calibrate.title"), rows, ROWS, c->cursor)) {
		return;
	}
	/* practice's beat bar (its colours and size, app/practice_screen.c) under the rows, the green round its middle */
	s16 const *const br = bust_layv("practice.bar"), *const cb = bust_layv("calibrate.bar");
	int const bw = br[3], bh = br[4], x = bust_gfx_width(r) / 2 - bw / 2, y = bust_gfx_view_bottom(r) - cb[0];
	int const green = (int)(bw * BUST_CALIBRATE_GREEN) - cb[1] / 2, line = (int)((bw - 2) * bust_calibrate_line(c, now));
	bust_gfx_tile(r, x, y, bw, bh, 0x808080u, 0, BUST_BLEND_SUBTRACTIVE);
	bust_gfx_tile(r, x + green, y, cb[1], bh, 0x00a825u, 0, BUST_BLEND_OPAQUE);
	bust_gfx_tile(r, x + line, y, 2, bh, 0xffffffu, 0, BUST_BLEND_OPAQUE);
	bust_gfx_tile(r, x, y, bw + 2, 2, 0xffff00u, 0, BUST_BLEND_OPAQUE);
	bust_gfx_tile(r, x, y + bh, bw + 2, 2, 0xffff00u, 0, BUST_BLEND_OPAQUE);
	bust_gfx_tile(r, x, y, 2, bh + 2, 0xffff00u, 0, BUST_BLEND_OPAQUE);
	bust_gfx_tile(r, x + bw, y, 2, bh + 2, 0xffff00u, 0, BUST_BLEND_OPAQUE);
}
