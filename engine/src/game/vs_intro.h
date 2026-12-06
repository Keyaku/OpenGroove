/* vs_intro.h — the versus select's intro (SELECT2P.DBI, state 0: sub-states `0x8009d6e8`, `0x8009d750`, `0x8009d81c`,
 * `0x8009d978`, `0x8009db90`; .claude/docs/decomp/overlay_select.md "The versus select's frames over time").
 *
 * 0: the full-screen noise fades in (0x800a3500 += 0x20 dt to 0x400; brightness 0x800a3502 = sin >> 5).
 * 1: the header slides in from x 512 (0x800a3488).
 * 2: the cells fly in a column pair at a time: column k's top cell from the left, the bottom row's mirror cell 13 - k
 *    from the right, k = 6 .. 1 (0x800a3519; the cells' x at 0x800a3498 + 4 c).
 * 3: the last pair, the two name groups (0x800a348c from the left, 0x800a3494 from the right) and the stage group
 *    (0x800a3492, from below) slide in.
 * 4: sound 0x103, then a decaying shake (amplitude 18 - 4 a cycle; 0x800a34d0 / d2) with a sway (0x800a34ea).
 * Then the choosing state. Integer arithmetic as the overlay's; dt is the vsync count, 1.
 */
#ifndef BUST_GAME_VS_INTRO_H
#define BUST_GAME_VS_INTRO_H

#include "../script/layout.h"
#include "../util/bust_a_groove.h"
#include "region.h"
#include "scoring.h"

enum { BUST_VS_INTRO_DONE = 5 };
/* The confirmed state (state 2, sub-states 0x800a32e8): the shake again (`0x8009e088`, then the music's fade), the cells and
 * the groups leave (`0x8009e4c4`, `0x8009e908`), the header leaves (`0x8009ec64`), the picture tube collapses (`0x8009ef78`,
 * `0x8009f298`), the dancers are committed and the music's fade is waited for (`0x8009f5c4`). */
enum {
	BUST_VS_EXIT_SHAKE = 6, BUST_VS_EXIT_PAIRS, BUST_VS_EXIT_LAST, BUST_VS_EXIT_HEADER, BUST_VS_EXIT_TUBE_V, BUST_VS_EXIT_TUBE_H,
	BUST_VS_EXIT_WAIT, BUST_VS_EXIT_DONE
};
/* The trace's wait from the music fade's start to the next mode (as the 1P select's). */
enum {
	BUST_VS_EXIT_TICKS = 82,
	BUST_VS_CELLS = 14,
};

typedef struct {
	int sub, draw_sub;       /* 0x800a350f (BUST_VS_INTRO_DONE: the choosing state) and the sub-state that ran this tick */
	s16 fade, bright;        /* 0x800a3500, 0x800a3502 */
	s16 phase;               /* 0x800a3504 */
	s16 header_x;            /* 0x800a3488 */
	s16 names_l_x, names_r_x;/* 0x800a348c, 0x800a3494 (the name groups' x; their y 0x800a348e = 139) */
	s16 stage_y;             /* 0x800a3492 (the stage group's y; its x 0x800a3490 = 179) */
	s16 cell_x[BUST_VS_CELLS];   /* 0x800a3498 + 4 c (the cells' y: 49 top row, 91 bottom row) */
	int col;                 /* 0x800a3519: the column pair flying in */
	s16 shake_x, shake_y;    /* 0x800a34d0, 0x800a34d2 */
	s16 dir, amp;            /* 0x800a34e6, 0x800a34e8 */
	s16 sway_phase, sway;    /* 0x800a34ec, 0x800a34ea */
	bool slam_played;        /* 0x800a351b: sound 0x103 has started */
	s16 tube;                /* 0x800a3500 in the exit: the collapse's angle (this tick's, before the wrap) */
	bool fade_now;           /* the exit's shake ended this tick: the caller starts the music's 0x50-tick fade */
	int exit_ticks;          /* ticks since the fade began */
	bool leaving;            /* 0x800a351a: the screen is being left without a choice */
	s16 leave_fade;          /* 0x800a3506: += 0x20 dt to 0x400 while leaving; everything's brightness is cos(leave_fade) >> 5 */
	int noise;               /* 0x800a3514: the noise palette, alternating every tick */
	int noise_u, noise_v;
	bust_rng rng;            /* the noise's texel origin */
	s32 (*rand)(void *user); /* the game's rand() for the shake's direction; NULL uses `rng` (a test pins it) */
	void *rand_user;
} bust_vs_intro;

void bust_vs_intro_init(bust_vs_intro *s, u32 seed);
/* One tick; returns a sound cue to play (0x103 as the shake begins) or 0. */
int bust_vs_intro_step(bust_vs_intro *s, int dt);
static inline bool bust_vs_intro_done(bust_vs_intro const *s) { return s->sub >= BUST_VS_INTRO_DONE; }
/* Leave without a choice (the wrapper `0x8009d298`: Start with Select held to the title, the song's end to the menu; the
 * port's Triangle with both ports unlocked too): the screen fades to black over 32 ticks. */
static inline void bust_vs_leave(bust_vs_intro *s) { s->leaving = true; }
static inline bool bust_vs_left(bust_vs_intro const *s) { return s->leaving && s->leave_fade >= 0x400; }
/* Both players are ready (phases 2 + 2): the confirmed state begins. */
static inline void bust_vs_exit_start(bust_vs_intro *s) { s->sub = BUST_VS_EXIT_SHAKE; s->phase = 0; }
static inline bool bust_vs_exiting(bust_vs_intro const *s) { return s->sub >= BUST_VS_EXIT_SHAKE; }
static inline bool bust_vs_exit_done(bust_vs_intro const *s) { return s->sub >= BUST_VS_EXIT_DONE; }

/* The idle origins (the init table 0x800a3290) and the cells' final x. */
/* scripts/data/layout [versus] */
#define BUST_VS_NAMES_L_X ((s16)bust_lay_i("versus.names_x", 0))
#define BUST_VS_NAMES_R_X ((s16)bust_lay_i("versus.names_x", 1))
#define BUST_VS_NAMES_Y bust_lay_i("versus.names_y", 0)
#define BUST_VS_STAGE_X bust_lay_i("versus.stage", 0)
#define BUST_VS_STAGE_Y ((s16)bust_lay_i("versus.stage", 1))
static inline int bust_vs_cell_home_x(int c) { return bust_lay_i("versus.cell_x", 0) + bust_lay_i("versus.cell_x", 1) * (c % 7); }
/* NTSC-U draws the rows at 51 and 89 (its 240 lines; 0x800a0674 run on its idle versus select, tools/overlay/layout_dump.py),
 * + 8 centred: 10 and 6 lower than PAL's (51 / 93 without the centring is the init table's origin, not the rows) */
static inline int bust_vs_cell_y(int c) { return bust_lay_i("versus.cell_y", c < 7 ? 0 : 1); }
/* The cell's sway multiplier (c - 7 for the top row, c - 6 for the bottom one: the grid fans out). */
static inline int bust_vs_cell_sway(int c) { return c - 7 + (c >= 7); }

#endif
