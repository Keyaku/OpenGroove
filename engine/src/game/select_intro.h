/* select_intro.h — the 1P dancer select's intro (SELECT.DBI, state 0: sub-states `0x8009d4ec`, `0x8009d7c0`, `0x8009dcc4`,
 * `0x8009e4a0`; .claude/docs/decomp/overlay_select.md "The intro").
 *
 * 0: a full-screen noise sprite fades in (0x801ca850 += 0x20 * dt to 0x400; brightness sin >> 5).
 * 1: the header is drawn; the noise's top band (y 0, 33 high) narrows from 512 to 0 from the right, the rest stays.
 * 2: the two name lists slide down from y -184 and the centre column up from y 256 to y 33; noise fills the gaps.
 * 3: the whole screen shakes four times, decaying (amplitude 16 - 4 per cycle), and the sway words bounce.
 * Then the select's choosing state starts. All integer arithmetic is the overlay's; dt is the vsync count (1 on the real
 * game: the select advances once per vsync, 50 Hz on this PAL disc; read in pcsx-redux with tools/trace/select_intro_probe.lua).
 */
#ifndef BUST_GAME_SELECT_INTRO_H
#define BUST_GAME_SELECT_INTRO_H

#include "../script/layout.h"
#include "../util/bust_a_groove.h"
#include "region.h"
#include "scoring.h"

enum { BUST_SEL_INTRO_DONE = 4 };

/* The body's geometry (.claude/docs/decomp/ntsc.md): the band above it, the noise below it, the curtains' travel. */
/* scripts/data/layout [select] (NTSC-U's own: 0x8009d7c0, 0x8009dcc4, 0x8009eb58, 0x8009f2b4, 0x800a09f0, 0x8009ced4,
 * 0x8009e858, 0x800a4450) */
#define BUST_SEL_TOP ((s16)bust_lay_i("select.body_top", 0))      /* the body's top y, the band's height */
#define BUST_SEL_FILL_H ((s16)bust_lay_i("select.fill_h", 0))     /* the noise's height from the body's top to the frame's bottom */
#define BUST_SEL_BODY_H ((s16)bust_lay_i("select.body_h", 0))     /* the curtains' travel and the art's rows under them */

typedef struct {
	int sub;                 /* 0x801ca82a: 0..3, BUST_SEL_INTRO_DONE when the choosing state has begun */
	int draw_sub;            /* the sub-state that ran this frame (it draws with its own layout even on the frame it advances) */
	s16 fade;                /* 0x801ca850 */
	s16 band_w;              /* 0x801ca818: the top noise band's width (sub-state 1) */
	s16 phase;               /* 0x801ca82c */
	s16 list_x[2], list_y[2];/* 0x801ca81c/1e, 0x801ca820/22: the two name lists' view origins */
	s16 centre_x, centre_y;  /* 0x801ca824/26: the centre column's (the portrait's) */
	s16 shake_x, shake_y;    /* 0x801ca80c/0e: added to every sprite */
	s16 amp;                 /* 0x801ca834 */
	s16 dir;                 /* 0x801ca830: the shake's direction, (rand >> 13) * 0x400 + 0x200 */
	s16 sway_phase;          /* 0x801ca832 */
	s16 sway[3];             /* 0x801ca840/42/44 */
	s16 exit_fade;           /* 0x801ca838: 0 until the screen is left (the brightness is cos(exit_fade) >> 5) */
	bool leaving;            /* 0x801ca870: the screen is being left without a choice (the fade runs 0x20 a tick to 0x400) */
	int noise;               /* 0x801ca86e - 1: which noise palette (0 noise0, 1 noise1), alternating every frame */
	int noise_u, noise_v;    /* the noise's texel origin, 0..126 (even) and 0..127: the overlay draws a rand() per sprite, the port one per frame */
	/* The choosing state's confirm (`0x8009e738` / `0x8009e858` / `0x8009ea9c`): the curtains 0x801ca84c / 4e (0 open .. 223 shut;
	 * the second side's starts shut), the view modes 0x801ca866 / 67 (1: the curtain closes 8 px per tick), the sub-state. */
	s16 curtain[2];
	s8 view[2];              /* -1 opens a curtain 8 px per tick (the port's Free Play opponent side) */
	int confirm;             /* BUST_SEL_CF_*: the confirm's and the confirmed state's (`0x8009eb08`) steps */
	int draw_confirm;        /* the step that ran this tick (it draws with its own layout) */
	s16 tube;                /* the collapse's angle this tick (0x801ca850 before its wrap) */
	int exit_ticks;          /* ticks since the confirmed state began (the music's 0x50-tick fade, `0x8003cc0c`) */
	bool slam_played;        /* 0x801ca86b: sound 0x102 has started */
	int slam_ticks;          /* ticks since it started */
	/* The side modes 0x801ca85e[p] (`0x800a56b0`: 0x800a09f0 / 0d8c / 1168 / 14d4) and their angles 0x801ca850[p]: the static
	 * behind a portrait switches off as a TV does while the portrait slides out and fades back in once it rests */
	u8 tv_mode[2];
	s16 tv_angle[2];
	u8 tv_draw_mode[2];      /* the mode that drew this tick, at its angle */
	s16 tv_draw_angle[2];
	u8 tv_rest[2];           /* the port's: ticks the portrait has rested with the static off (it comes back after
	                          * BUST_SEL_TV_REST of them: a quick run of moves does not bring it half in between) */
	bool tv_hold;            /* the port's quick select: that wait is taken (the PS1 look's select has none, as the original) */
	bool tv_quick;           /* the port's: the switch-off at the quick slide's pace (0x20 / 0x60 / 0x80 a tick become
	                          * 0x39 / 0xab / 0x100), so it still ends before the quick slide's new dancer rests */
	bust_rng rng;
	s32 (*rand)(void *user); /* the game's rand(); NULL uses `rng` (a test pins it) */
	void *rand_user;
} bust_sel_intro;

void bust_sel_intro_init(bust_sel_intro *s, u32 seed);
/* One frame of `dt` vsyncs (the overlay's per-frame order: the noise toggle, then the sub-state). */
void bust_sel_intro_step(bust_sel_intro *s, int dt);
static inline bool bust_sel_intro_done(bust_sel_intro const *s) { return s->sub >= BUST_SEL_INTRO_DONE; }

/* Leave without a choice (the wrapper `0x8009d314`: Start with Select held goes to the title, the song's end to the menu;
 * the port's Triangle too): the whole screen fades to black over 32 ticks. */
static inline void bust_sel_leave(bust_sel_intro *s) { s->leaving = true; }
static inline bool bust_sel_left(bust_sel_intro const *s) { return s->leaving && s->exit_fade >= 0x400; }

/* The confirm on a bright slot (`0x8009e738`): the shake re-armed, player 1's curtain starts closing. */
void bust_sel_confirm(bust_sel_intro *s);
/* The port's Free Play: the second side's curtain opens on the opponent's pick, shuts again on a back, and shuts with
 * player 1's at the confirm (`bust_sel_confirm` closes both). */
static inline void bust_sel_side_open(bust_sel_intro *s, bool open) { s->view[1] = (s8)(open ? -1 : 1); }
/* One tick of the confirm (curtain, then `0x8009e858` / `0x8009ea9c`); returns a sound cue to play (0x102 when the curtain
 * shuts) or 0. The voice wait ends BUST_SEL_SLAM_TICKS after 0x102 starts (the real game freed its voice slot 50 ticks after; the
 * port has no select bank yet, so the length is the traced one). */
int bust_sel_confirm_step(bust_sel_intro *s, int dt);
enum { BUST_SEL_SLAM_TICKS = 50 };
/* The confirm's steps: the curtain and the shake (`0x8009e858`), the voice wait (`0x8009ea9c`), then the confirmed state's
 * sub-states (`0x800a560c`): the columns slide out (`0x8009eb48`), the header slides out (`0x8009f2a4`), the noise collapses
 * like a picture tube switching off (`0x8009f7c0`: `0x8009f800` then `0x8009fb2c`), the dancer is committed (`0x8009fe64`),
 * the wait for the music's fade (`0x8009fed0`). */
enum {
	BUST_SEL_CF_NONE, BUST_SEL_CF_CURTAIN, BUST_SEL_CF_VOICE, BUST_SEL_CF_COLUMNS, BUST_SEL_CF_HEADER, BUST_SEL_CF_TUBE_V,
	BUST_SEL_CF_TUBE_H, BUST_SEL_CF_WAIT, BUST_SEL_CF_DONE
};
/* The trace's wait from the confirmed state's start to the next mode: the music fade (0x50 ticks) and its stop. */
enum { BUST_SEL_EXIT_TICKS = 82 };
static inline bool bust_sel_confirm_done(bust_sel_intro const *s) { return s->confirm >= BUST_SEL_CF_DONE; }

/* The noise sprites to draw this frame (under everything else), in console coordinates. */
typedef struct { s16 x, y, w, h; } bust_sel_rect;
typedef struct {
	int count;
	bust_sel_rect r[3];
	int shade;               /* 0..128 */
	int u, v;                /* the texel origin inside the 128 x 128 texture window */
	int noise;               /* the palette, as `bust_sel_intro.noise` */
} bust_sel_noise;
void bust_sel_intro_noise(bust_sel_intro const *s, bust_sel_noise *out);
/* One tick of side p's static (0x800a09f0..0x800a14d4): `sliding_out` the portrait's slide is in its out half (0x801ca85c[p]
 * 2), `resting` it is at rest (1). Mode 0 fades the static in (0x20 a tick to 0x400, shade sin >> 5); a slide out with the
 * shade above 0x20 starts mode 1, the picture's height falling to one line about the panel's middle (0x60 a tick, brightening
 * to 255), then mode 2, that line's width falling to one texel (0x80 a tick, at 255); mode 3 draws nothing until the portrait
 * rests, then mode 0 again. A dimmer static skips straight to mode 3. */
/* The port's wait before a side's static fades back in: the original's half slide (0x400 / 0x60, 11 ticks) of rest. */
enum { BUST_SEL_TV_REST = 11 };
void bust_sel_side_step(bust_sel_intro *s, int p, bool sliding_out, bool resting, int dt);
/* Side p's static this tick inside its panel (`panel_w` wide, `fill_h` high, `curtain` its curtain): false when nothing is
 * drawn; the rect is relative to the panel's top left, `shade` 0..255. */
bool bust_sel_side_rect(bust_sel_intro const *s, int p, int panel_w, int fill_h, int curtain, bust_sel_rect *r, int *shade);
/* What is drawn this frame: the header (intro sub-states 1.., until the confirmed state's header slide ends), the select's
 * body (intro 2.., until its columns have slid out), and player 1's side mode `0x800a0864` (the left noise and the frames:
 * not in the confirmed state). */
static inline bool bust_sel_intro_header(bust_sel_intro const *s) { return s->sub >= 1 && s->draw_confirm <= BUST_SEL_CF_HEADER; }
static inline bool bust_sel_intro_body(bust_sel_intro const *s) { return s->sub >= 2 && s->draw_confirm <= BUST_SEL_CF_COLUMNS; }
static inline bool bust_sel_side_mode(bust_sel_intro const *s) { return s->sub >= 2 && s->draw_confirm < BUST_SEL_CF_COLUMNS; }

#endif
