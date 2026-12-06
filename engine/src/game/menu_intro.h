/* menu_intro.h — the main menu's intro (ADVER.DBI mode 10, state 0 `0x8009de44`: sub-states `0x8009de84`, `0x8009e0e8`,
 * `0x8009e1b0`, `0x8009e290`; .claude/docs/mechanics/FrontEnd.md "The main menu on the real game").
 *
 * 0: the full-screen noise fades in (0x801a44f0 += 0x20 dt to 0x400; brightness sin >> 5).
 * 1: the header slides in from x 512 (0x801a44c8).
 * 2: the rows drop in from above (their y origin 0x801a44ce, -24 to 208; row i at y = origin - 144 + 36 i).
 * 3: a shake (0x801a44d0 / d2, multiplier 8 - (0x801a44e2 >> 12)) and a sway (0x801a44d4 / d6, amplitude 16 - 4 a cycle).
 * Then the idle state. dt is 0x801a44de, the vsync count (1).
 */
#ifndef BUST_GAME_MENU_INTRO_H
#define BUST_GAME_MENU_INTRO_H

#include "../script/layout.h"
#include "../util/bust_a_groove.h"
#include "region.h"
#include "scoring.h"

enum { BUST_MENU_INTRO_DONE = 4 };
/* The idle layout (0x8009e1b0, 0x8009f8a4, 0x8009d6f4). NTSC-U draws on 240 lines and the frame is 256, so its ys are
 * placed 8 lower: the rows' end 0xb8 + 8, the first row 64 + 8 and 30 apart (36 on PAL; the rows' origin is the last row
 * minus four pitches), the header 0 + 8 against PAL's -8 (the band is drawn at header y - 8, so the offset is 16). */
#define BUST_MENU_ROWS_END ((s16)bust_lay_i("menu.rows_end", 0))   /* scripts/data/layout ([menu]) */
#define BUST_MENU_ROW0_Y bust_lay_i("menu.row0_y", 0)
#define BUST_MENU_ROW_PITCH bust_lay_i("menu.row_pitch", 0)
#define BUST_MENU_HEADER_DY bust_lay_i("menu.header_dy", 0)
/* After the confirm (state 1 sub-state 1 `0x8009e5cc`, then the leaving state `0x8009e66c`): the wait for sound 0x100, the
 * rows rise away, the header leaves, the noise collapses as a picture tube switching off (vertically, then to a dot), the wait
 * for the music's fade. */
enum {
	BUST_MENU_WAIT_SOUND = 5, BUST_MENU_LEAVE_ROWS, BUST_MENU_LEAVE_HEADER, BUST_MENU_LEAVE_TUBE_V, BUST_MENU_LEAVE_TUBE_H,
	BUST_MENU_LEAVE_WAIT, BUST_MENU_LEAVE_DONE
};
/* The trace: the confirm's 0x100 frees its voice 49 ticks after it starts (the sample is 47 ticks). */
enum { BUST_MENU_SOUND_TICKS = 49 };

typedef struct {
	int sub, draw_sub;       /* 0x801a44dc (BUST_MENU_INTRO_DONE: the idle state) and the sub-state that ran this tick */
	s16 fade;                /* 0x801a44f0 */
	s16 header_x;            /* 0x801a44c8 (its y 0x801a44ca = -8) */
	s16 rows_y;              /* 0x801a44ce */
	s16 phase;               /* 0x801a44d8 */
	s16 shake_x, shake_y;    /* 0x801a44d0 / d2 */
	s16 sway_x, sway_y;      /* 0x801a44d4 / d6 */
	s16 dir;                 /* 0x801a44e0 */
	u16 count;               /* 0x801a44e2: the shake's multiplier is 8 - (count >> 12) */
	s16 sway_phase;          /* 0x801a44e4 */
	s16 amp;                 /* 0x801a44e6 */
	int frame;               /* 0x801a44ea: 0..3; bit 1 picks the noise's palette (noise1 when set) */
	int noise_u, noise_v;    /* the noise's texel origin (the port draws one rand() pair a tick) */
	s16 tube;                /* 0x801a44f0 in the leave: the collapse's angle this tick (0x400..0x800) */
	int wait_ticks;          /* ticks in BUST_MENU_WAIT_SOUND, then since the music's fade began */
	bool fade_now;           /* the leave began this tick: the caller starts the music's 0x50-tick fade */
	bust_rng rng;
	s32 (*rand)(void *user); /* the game's rand() for the shake's direction; NULL uses `rng` (a test pins it) */
	void *rand_user;
} bust_menu_intro;

void bust_menu_intro_init(bust_menu_intro *s, u32 seed);
void bust_menu_intro_step(bust_menu_intro *s, int dt);
static inline bool bust_menu_intro_done(bust_menu_intro const *s) { return s->sub >= BUST_MENU_INTRO_DONE; }
/* The confirm (`0x8009e52c`): sound 0x100 is played by the caller; the menu waits for it, then leaves. */
static inline void bust_menu_confirm(bust_menu_intro *s) { s->sub = BUST_MENU_WAIT_SOUND; s->wait_ticks = 0; }
static inline bool bust_menu_leaving(bust_menu_intro const *s) { return s->sub >= BUST_MENU_WAIT_SOUND; }
/* `wait` ticks after the fade began (the time the music's fade takes and its stop), the next screen. */
static inline bool bust_menu_left(bust_menu_intro const *s, int wait) { return s->sub >= BUST_MENU_LEAVE_WAIT && s->wait_ticks >= wait; }
/* The noise's brightness this tick (the fade-in, then 128) and its palette (0 noise0, 1 noise1). */
static inline int bust_menu_noise_shade(bust_menu_intro const *s);
static inline int bust_menu_noise_palette(bust_menu_intro const *s) { return (s->frame & 2) != 0; }

#include "../util/math.h"
static inline int bust_menu_noise_shade(bust_menu_intro const *s) { return s->draw_sub == 0 ? bust_sin(s->fade) >> 5 : 0x80; }

#endif
