/* dance_view.h — the Dance View (modes 23 / 24), the original's menu screen (VIEW.DBI hook 0x8009d348, .claude/docs/decomp/overlay_view.md).
 *
 * The dancer plays a route of up to 15 moves picked from the 66-entry menu (or one of 64 presets), each for its beat count at
 * the chosen speed, looping; the right column picks the preset, the speed and the camera (a path section or a random one), and
 * the last row hands the pad to a free orbit camera (left / right yaw, up / down pitch, R1 / R2 distance). Triangle hides the
 * menu, Cross skips to the next move, the Start button leaves (the original leaves through the EXE's pause menu).
 * The art is DFS1/DAN_VIEW.DFS (button icons) and the UI font (DFS1/ASCIFONT.DFS); the text is English.
 */
#ifndef BUST_APP_DANCE_VIEW_H
#define BUST_APP_DANCE_VIEW_H

#include "ascifont.h"
#include "battle.h"
#include "battle_setup.h"

enum {
	BUST_DVIEW_SLOTS = 15,
	BUST_DVIEW_ROWS = 19,
	BUST_DVIEW_DISTANCE_START = 0xdac,
};

/* Held buttons the free camera reads beyond the matcher's (the original's R1 / R2). */
#define BUST_DVIEW_R1 0x10000u
#define BUST_DVIEW_R2 0x20000u

typedef struct {
	bool active;
	s16 slot[BUST_DVIEW_SLOTS];   /* menu entry per route step, -1 empty (0x801da7a0) */
	int row;            /* 0..14 the steps, 15 preset, 16 speed, 17 camera, 18 the free camera (0x801da7c0) */
	bool menu;          /* shown (0x801da7c8) */
	bool free_cam;      /* the orbit camera has the pad (0x801da791) */
	int speed;          /* 4..0x3c, default 0x1e (0x801da7be) */
	int preset;         /* 0..0x40 (0x801da7ca) */
	int cam;            /* the camera row: 0 default, 1.. path sections, last = random (0x801da7cc) */
	int cam_last;       /* the random pick shown last (0x801da7d0) */
	int cam_extra;      /* the stage's own sections: 10 in stage 11 (0x801da7d4) */
	bool own_cams;      /* no camera director (a content-less build): the rows are the port's own shots (BUST_DVIEW_OWN_SHOTS) */
	int own_shot;       /* the shot playing (0-based), RANDOM's pick */
	int own_t;          /* ticks into it */
	int cur;            /* the step playing (0x801da7c4) */
	bool first;         /* the idle has not started (0x801da790) */
	s16 yaw, pitch;     /* the orbit, 4096 = a turn (0x801da792 / 94) */
	int dist;           /* 2000..6000 (0x801da796) */
	u8 hold[BUST_DVIEW_ROWS];   /* the repeat counters of up / down / left / right, in ticks (0x801da7d8..) */
	u32 prev;           /* the buttons held last frame */
	u32 seen;           /* the buttons held on the ticks since the last game frame (bust_dview_step) */
	int wheel;          /* the pointer's wheel notches not yet applied to the chosen row (bust_dview_wheel) */
	bust_ascifont font;
	u32 ui;             /* DAN_VIEW.DFS entry 1: the button icons */
} bust_dance_view;

void bust_dview_load(bust_dance_view *v, bust_assets *a, bust_renderer *r);
void bust_dview_free(bust_dance_view *v, bust_renderer *r);
void bust_dview_start(bust_dance_view *v, bust_battle_state *b, bust_battle_setup *s);

/* One game frame (2 ticks) with the held buttons. Returns true when the player leaves. */
bool bust_dview_tick(bust_dance_view *v, u32 held, bust_battle_state *b, bust_battle_setup *s);
/* One tick of the game's clock (a vblank), as a battle's pass counts them: the game frame's menu and move player on the
 * even ticks (the original's hook runs once a game frame, two vblanks), the clock and the dancer's placement every tick.
 * A button held on a tick between two game frames reaches the next one. Returns true when the player leaves. */
bool bust_dview_step(bust_dance_view *v, u32 held, bust_battle_state *b, bust_battle_setup *s);
/* The pointer's wheel, `notches` positive for the next value: on the menu every notch is a step of the chosen row's value at
 * the next game frame (none is lost, however fast it turns); under the free camera, the distance. */
void bust_dview_wheel(bust_dance_view *v, int notches);

/* In the free camera: puts the camera on its orbit around the dancer; with the port's own rows (`own_cams`, a row above 0),
 * on that row's shot. */
void bust_dview_camera(bust_dance_view const *v, bust_battle_setup *s);
/* Whether bust_dview_camera places the camera this frame (the free camera, or one of the port's own shots). */
bool bust_dview_places_camera(bust_dance_view const *v);
/* The port's own camera rows without a director: fixed shots about the dancer and a slow orbit; RANDOM changes shot every
 * BUST_DVIEW_OWN_TICKS. */
enum {
	BUST_DVIEW_OWN_SHOTS = 9,
	BUST_DVIEW_OWN_TICKS = 400,
};

/* The menu over the finished scene (inside the frame). */
void bust_dview_draw(bust_dance_view const *v, bust_renderer *r);

#endif
