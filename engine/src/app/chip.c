/* chip.c — the machine's graphics chip as the application drives it (chip.h). */
#include "chip.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../util/pace.h"
#include "../util/sect.h"

bool bust_chip_one_set(void)
{
	char const *const e = getenv("BUST_FIXED_SET");
	if (e && (*e == '0' || *e == '1')) {
		return *e == '1';
	}
	bust_ff_machine const *const chip = bust_ff_machine_chip();
	return chip && chip->one_set;
}

bust_ff *bust_chip_open(bust_platform *const plat, bust_renderer *const r, char const *const title, int const w, int const h)
{
	bust_ff_machine const *const chip = bust_ff_machine_chip();
	char const *const re = getenv("BUST_RENDERER");
	if (!chip || (re && !strcmp(re, "software")) || !bust_platform_open_bare(plat, title, w, h)) {
		return NULL;
	}
	bust_ff *ff = NULL;
	bust_ff_driver d;
	if (chip->open(&d)) {
		ff = bust_ff_create(&d);
		if (!ff && d.close) {
			d.close(d.self);
		}
	}
	if (!ff) {
		bust_warnf("%s does not start; drawing in software\n", chip->name);
		bust_platform_close(plat);
		return NULL;
	}
	bust_gfx_attach_ff(r, ff);
	bust_log("renderer: %s (the fixed-function pipeline)", chip->name);
	return ff;
}

/* A chip whose screen has a fixed rate and counts its blanks (bust_ff_caps.screen_hz), with VSYNC on: the screen's
 * blanks are the passes' clock, in the place of the platform's deadlines (bust_platform.blank_paced). The two are a
 * little apart (a 59.94 Hz screen under a 60 Hz deadline), and a picture goes up at a blank whatever the deadline says.
 * A pass is `q` blanks (the screen's rate over the draws'), and a picture's passes (those begun since the picture
 * before was handed over) share a slot of q blanks each: the picture goes up at a blank, a slot after the one before
 * it at the soonest, so one drawn every other pass keeps its two blanks whatever part of them its work takes. A slot's
 * first pass begins a slot after the blank the slot before began at (the anchor), the second at once after it, and each
 * one after (a pass that showed nothing) a pass's blanks later (util/pace.h bust_pace_slot_begin). The game's clock is
 * read as of the blank a slot begins at (bust_platform_blank_at): its passes share that blank's ticks, the first
 * taking them all.
 * Where the driver puts a finished frame up by itself (bust_ff_queue) the loop does not wait for the picture's blank:
 * the wait is the next slot's, before its first pass. A slot that runs past its blanks then costs one late picture and
 * no more: the next slot begins at once, as of the blank that passed, and its picture and the ones after go up a blank
 * after the one their slots end before, which is a blank to spare for the next slot that runs over. A driver that
 * cannot is waited for (bust_ff_show comes back at the picture's blank), and the next slot begins at that blank. */
static u32 g_passes;   /* the passes begun since the last picture was handed over */
static u32 g_slot;     /* the blanks that picture's slot was */
static u32 g_anchor;   /* the blank the slot begun last began at */
static u32 g_blank;    /* the last blank the loop waited for, and its time */
static u64 g_blank_us;
static u32 g_up;       /* the blank the last picture counted went up at (shows_up) */
enum { HANDED = 8 };
static u32 g_handed[HANDED], g_handed_n;   /* the slots of the pictures handed over and not counted yet, and of the last one counted */
static u32 g_counted_slot;

static bool blank_paced(bust_ff const *const chip, bust_platform const *const plat)
{
	return chip && plat->vsync && !plat->lock_to_game_rate && bust_ff_capabilities(chip).screen_hz;
}

static int pass_blanks(bust_ff const *const chip, bust_platform const *const plat)
{
	int const hz = bust_ff_capabilities(chip).screen_hz, rate = plat->render_rate;
	int const q = rate > 0 ? (hz + rate / 2) / rate : 1;
	return q < 1 ? 1 : q;
}

void bust_chip_pace(bust_ff *const chip, bust_platform *const plat)
{
	plat->blank_paced = blank_paced(chip, plat);
	u32 now = 0;
	if (!plat->blank_paced || !bust_ff_blank(chip, false, &now)) {
		return;
	}
	u32 const pass = ++g_passes;
	u32 const begin = bust_pace_slot_begin(g_anchor, g_slot, pass, (u32)pass_blanks(chip, plat));
	bool waited = false;
	while ((s32)(now - begin) < 0 && bust_ff_blank(chip, true, &now)) {
		waited = true;
	}
	u64 const us = bust_platform_micros();
	if (waited) {
		g_blank = now;
		g_blank_us = us;
		bust_platform_blank_at(us);
		plat->blank_slept = true;
	}
	if (pass > 1) {
		return;
	}
	g_anchor = now;
	if (!waited) {   /* the slot's blank has passed: the clock as of it */
		u64 const period = 1000000u / bust_ff_capabilities(chip).screen_hz;
		bust_platform_blank_at(bust_pace_blank_time(g_blank_us, now - g_blank, period, us));
	}
}

/* BUST_SECT (util/sect.h): every 600 shows, how many of them came one, two, three, four and more of the screen's blanks
 * after the show before: a picture that missed its blank is counted here, where a part's mean time over a second hides
 * one long pass. A show that came after the `due` blanks is logged with the parts' time since the show before, unless
 * the one before was (its line's printing is in this one's time). */
static void shows_count(u32 const blanks, u32 const due)
{
	static u32 shows, by[5];
	static bool said;
	char what[96];
	bool const late = blanks > due && !said;
	if (late) {
		snprintf(what, sizeof what, "a show %u blanks after the one before, of %u due, tag %u", (unsigned)blanks, (unsigned)due, (unsigned)bust_sect_tag);
	}
	bust_sect_stretch(late ? what : NULL);
	said = late;
	by[blanks < 1 ? 0 : blanks > 5 ? 4 : blanks - 1]++;
	if (++shows < 600) {
		return;
	}
	bust_log("sect: %u shows, by the blanks since the one before: %u of 1, %u of 2, %u of 3, %u of 4, %u of more, tag %u", (unsigned)shows, (unsigned)by[0],
		(unsigned)by[1], (unsigned)by[2], (unsigned)by[3], (unsigned)by[4], (unsigned)bust_sect_tag);
	shows = 0;
	memset(by, 0, sizeof by);
}

/* BUST_SECT: the pictures that went up since the last call, each by the blanks since the one before it. A picture is
 * due its slot's blanks after the one before, or that one's slot's when it was the longer (a picture goes up as soon as
 * it is finished, the next one's slot beginning where its own ended). `slot`: the one of the picture handed over now. */
static void shows_up(bust_ff *const chip, u32 const slot)
{
	u32 at[HANDED];
	int const n = bust_ff_shows(chip, at, HANDED);
	for (int i = 0; i < n; i++) {
		u32 const own = g_handed_n ? g_handed[0] : slot;
		if (g_handed_n) {
			memmove(g_handed, g_handed + 1, --g_handed_n * sizeof *g_handed);
		}
		shows_count(at[i] - g_up, own > g_counted_slot ? own : g_counted_slot);
		g_up = at[i];
		g_counted_slot = own;
	}
	if (g_handed_n < HANDED) {
		g_handed[g_handed_n++] = slot;
	}
}

void bust_chip_show(bust_ff *const chip, bust_platform *const plat)
{
	bust_ff_caps const caps = bust_ff_capabilities(chip);
	bust_platform_present_bare(plat, caps.screen_w, caps.screen_h);
	bool const paced = blank_paced(chip, plat);
	int const blanks = paced ? (int)(g_passes ? g_passes : 1) * pass_blanks(chip, plat) : plat->vsync != 0;
	g_passes = 0;
	g_slot = paced ? (u32)blanks : 0;
	if (!paced || !bust_ff_queue(chip, blanks)) {
		u32 before = 0, after = 0;
		bool const counted = bust_ff_blank(chip, false, &before);
		bust_ff_show(chip, blanks);
		if (blanks > 0) {   /* the show came back at a blank */
			u64 const us = bust_platform_micros();
			bust_platform_blank_at(us);
			if (counted && bust_ff_blank(chip, false, &after)) {
				g_blank = after;
				g_blank_us = us;
				plat->blank_slept = plat->blank_slept || after != before;
			}
		}
	}
	if (bust_sect_on) {
		shows_up(chip, (u32)blanks);
	}
	bust_ff_set_picture(chip, plat->pic_x, plat->pic_y, plat->pic_w, plat->pic_h);
}
