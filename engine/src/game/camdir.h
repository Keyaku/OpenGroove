/* camdir.h — the battle camera director (decomp a_800156c4_camera.c, 0x80016ba0..0x8001980c).
 *
 * A port of the original's camera: a mode word picks the driver that writes the eye, the target and the roll each game
 * frame — a camera-path section (`PATH`), the score-driven duel camera or a dancer-follow camera (`FOLLOW`), a camera-cut
 * table row (`TABLE`) or a timed blend (`BLEND`) — and `bust_camdir_frame` (camera_director) starts them from the beat
 * gate: the intro path, the blend to the neutral pose, the follow camera, a cut for the turn player on each level change,
 * the winner's shot, and the solo timeline. All numbers are the original's (world units, 4096 = a turn, 12-bit
 * fractions); the tables come from the EXE (sine table 0x80051cc8, cut rows 0x80051590, timeline 0x80051b00,
 * poses 0x80051ae0 / 0x80051af0). The camera runs once per GAME frame (`frame_dt` = 2 ticks of 20 ms in a battle).
 *
 * Camera-path sections are raw little-endian bytes: `{u16 count; u16 flags}` then records (.claude/docs/decomp/a_800156c4.md).
 * Section `flags & 0xfff` is the projection distance H for the shot (`gte_h`, 0 -> 0x180).
 * See .claude/docs/mechanics/Camera.md.
 */
#ifndef BUST_GAME_CAMDIR_H
#define BUST_GAME_CAMDIR_H

#include "../util/bust_a_groove.h"
#include "exe.h"

typedef enum { BUST_CAM_IDLE = 0, BUST_CAM_PATH, BUST_CAM_FOLLOW, BUST_CAM_TABLE, BUST_CAM_BLEND } bust_cam_mode;

enum {
	BUST_CAM_SIN_ENTRIES = 0x1400,
	BUST_CAM_TL_ENTRIES = 0xa2,
	BUST_CAM_MAX_CUT_ROWS = 8,
};

/* The offset block of a path script ({s32 x, y, z; u32 flags}: 1 add the offset, 2 add it and the extra target y, 4 mirror x). */
typedef struct {
	s32 v[3];
	u32 flags;
} bust_cam_offset;

/* One dancer as the director reads it (the original's CharStruct). */
typedef struct {
	int kind;             /* CH_KIND: the roster index */
	bool flag5;           /* CharStruct + 5: the CPU's dancer (the result shot frames the human when it wins) */
	bool giant_slot;      /* flag 5 as the special stage's tests read it: flag5, or the giant where the port picks it */
	bool couple;          /* a couple (data/dancers `couple`): the focus is the midpoint with the partner */
	bool special;         /* the special dancer (`special`, with giant_slot) */
	int result_clip;      /* the result shot's clip (`result_shot`), -1 none */
	int result_swap;      /* 0: the second pair, no swap; 1: swap far; 2: swap far and both */
	int side;             /* 0 / 1 */
	s32 root[4];          /* CH_ROOT_POS: the dancer's world position (+ the extra word) */
	s32 partner_root[3];  /* a couple's secondary struct */
	s32 aim_y;            /* CH_AIM_Y: the camera's aim height (the root node's height) */
	s32 cam_x;            /* CH_CAM_X: the dancer's home x */
	s32 floor_y;          /* CH_FLOOR_Y */
	int clip;             /* CH_CLIP_INDEX */
	s32 head_y[2];        /* the world y of the two head nodes (node + 0x58) */
} bust_camdir_dancer;

/* The dancer's traits from its kind (data/dancers couple, special, result_shot). */
void bust_camdir_dancer_traits(bust_camdir_dancer *d);

/* What the director reads each frame. */
typedef struct {
	u32 beat_gate;        /* BG_* bits: the turn level in bits 2-3, 0x100 the result shot, 0x200 the solo timeline */
	s32 music_clock;
	s32 dt;               /* ticks since the last frame */
	s32 score[2];
	u16 flags[2];         /* PlayerState.flags: 0x200 PF_AHEAD, 0x88 wind-up / attack */
	int scene_kind;       /* 3 / 4: a presentation (practice, dance view): no beat-driven cuts */
	int stage_id;
	bool special_stage;   /* the stage's camera = special (data/stages): the EXE's stage-11 rules */
	/* The port's: the resting shot of a special stage's round with no special dancer (two small dancers on their markers,
	 * which the original never plays: its versus has no such stage), from above and in front of them. */
	bool rest_on;
	s32 rest_eye[3], rest_target[3];
	int active_player;
	s32 beat_t0, beat_t16;   /* beat_times[0], [16] */
	bust_camdir_dancer dancer[2];
	/* callbacks */
	void *user;
	s32 (*rand)(void *user);                                      /* the game's rand() */
	u8 const *(*cut_path)(void *user, int i);                     /* the generic section table (21 sections) */
	u8 const *(*stage_path)(void *user, int i);                   /* the stage's own table (section 0 = the intro, stage 11: more) */
	/* clip_sample_root(ch, clip, frame): the clip's root translation at the first (0) or last (1) frame */
	void (*clip_root)(void *user, int player, int last, s32 out[3]);
} bust_camdir_env;

typedef struct {
	s32 eye[3], target[3], roll;
	int gte_h;
	bust_cam_mode mode;
	/* PATH */
	u8 const *section;
	u32 phase;
	s32 rate;
	s32 off[3];
	u32 flags;
	s32 extra_y;
	/* FOLLOW */
	s32 follow_state, shake, follow_t, smooth_score;
	int side;
	s32 def_eye[3], def_target[3];
	/* BLEND */
	s32 blend_t, blend_len, blend_from_eye[3], blend_from_tgt[3], blend_to_eye[3], blend_to_tgt[3];
	/* TABLE */
	u32 row;
	s32 first, step, step_left, step_len, vel[3];
	/* director */
	int intro;            /* 0 start blend, 1 blending, 2 running */
	u32 gate_prev;
	int who;
	u16 tl_idx;
	s8 tl_last_pick;
	u8 tl_wait_start, tl_free_cam, tl_wait_zero;
	s32 saved_eye[3], saved_target[3];
	/* tables read from the EXE */
	s16 sin_table[BUST_CAM_SIN_ENTRIES];
	u16 tl_tab[BUST_CAM_TL_ENTRIES];
	bool tl_from_beats;   /* no timeline in the rules: the setup times one on the round's beats (bust_camdir_beat_timeline) */
	u8 cut_rows[BUST_CAM_MAX_CUT_ROWS][194];
	int cut_row_count;
	s32 neutral_eye[3], neutral_target[3];
} bust_camdir;

/* Reads the tables from the EXE and resets the state (camera_init is `bust_camdir_start`). */
bool bust_camdir_load(bust_camdir *c, bust_exe const *exe);
/* camera_init: the default pose, then the stage's intro path (section 0, 250 ticks). */
void bust_camdir_start(bust_camdir *c, bust_camdir_env const *env);
/* camera_director: one game frame. */
void bust_camdir_frame(bust_camdir *c, bust_camdir_env const *env);

/* The drivers, exposed for the tests. */
void bust_camdir_path_fetch(bust_camdir *c, u8 const *section, int idx);
void bust_camdir_path_start(bust_camdir *c, u8 const *section, s32 duration, bust_cam_offset const *off);
void bust_camdir_path_update(bust_camdir *c, s32 dt);
void bust_camdir_follow_start(bust_camdir *c, int state, int side);
void bust_camdir_follow_update(bust_camdir *c, bust_camdir_env const *env);
void bust_camdir_blend_start(bust_camdir *c, s32 duration, s32 const to_eye[3], s32 const to_target[3]);
void bust_camdir_reset_default(bust_camdir *c);
/* camera_table_start: follow row `row_plus1 - 1` of the EXE cut table (the original's director never starts it). */
void bust_camdir_table_start(bust_camdir *c, int row_plus1, int side);
/* The finale's timeline without the rules' one: a quarter-beat grid at `beat` ticks a beat (x 16, fixed point), its first step
 * four beats in, a new section every 32 steps (two bars) as the original's. */
void bust_camdir_beat_timeline(bust_camdir *c, s32 beat16);

#endif
