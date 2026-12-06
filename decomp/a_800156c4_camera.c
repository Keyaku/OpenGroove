/*
 * a_800156c4_camera.c - the battle camera (0x80016ba0-0x8001980c).
 *
 * Range 0x800156c4-0x8001ba88, slice "camera".  The camera state lives in a block of
 * globals at 0x800613xx-0x800614xx: an eye vector, a target vector, a roll scalar, the
 * angle triple derived from them, and the CAMERA MATRIX + VIEW matrix built from those
 * every frame by camera_matrix_build.  A mode word (cam_mode) selects which driver
 * writes the eye/target each frame:
 *
 *   0 CAM_IDLE    nothing; eye/target keep their last values
 *   1 CAM_PATH    camera_path_update  - plays a stage camera-path section (set by camera_script_start)
 *   2 CAM_FOLLOW  camera_follow_update- score-driven / dancer-follow camera (state 1 or 2)
 *   3 CAM_TABLE   camera_path_drive   - EXE-baked camera-cut table at 0x80051590
 *   4 CAM_BLEND   camera_blend_update - timed blend between two stored poses
 *
 * camera_director (0x80018634) is the per-frame entry: it starts scripts on beat-gate
 * edges and then runs the active driver and camera_matrix_build.
 *
 * Verified against the disassembly.  Ghidra misreads several places (the VIEW
 * row scaling and VIEW.t.x scaling of camera_matrix_build, the camera-path table
 * pointers of camera_director, the bit tests of the timeline); this file follows the disassembly.  Details:
 * .claude/docs/decomp/a_800156c4.md.
 */
#include "types.h"

/* ---- camera state ---------------------------------------------------------- */
#define cam_eye          (*(VECTOR *)(uintptr_t)0x80061470)	/* eye position (world units); .pad = w, unused */
#define cam_target       (*(VECTOR *)(uintptr_t)0x800613f0)	/* look-at target */
#define cam_roll         MEMS32(0x80061490)			/* roll angle (4096 = 360 deg), fed to the z rotation */
#define cam_angles       ((volatile s16 *)(uintptr_t)0x80061468)	/* s16[3] {-pitch, 0x400 - yaw, 0x800} for RotMatrix */
#define cam_matrix       (*(MATRIX *)(uintptr_t)0x80061440)	/* camera matrix (rows = right, up, forward; T = -R*eye) */
#define view_matrix      (*(MATRIX *)(uintptr_t)0x80061410)	/* VIEW: camera matrix with row 0 and T.x scaled by 0x1806/4096 */
#define cam_mode         MEM32(0x80061460)			/* CAM_* */
#define gte_h         MEM32(0x80077538)			/* camera-path rate/H word (path flags & 0xfff, default 0x180) fed to SetGeomScreen */
#define frame_dt         MEMS32(0x80077540)			/* ticks since the previous frame */
#define game_paused      MEM8(0x800674fc)			/* nonzero freezes the effect/camera integrators */
#define scene_kind       MEM16(0x800615b8)			/* 3/4 = non-battle presentations (see e_8002f628_dancer_anim.c) */
#define active_player    (*(volatile s8 *)(uintptr_t)0x80068782)	/* turn / AI selector byte */
#define beat_gate        MEM32(0x8006875c)			/* BG_* bits */
#define music_clock      MEMS32(0x80097ac0)			/* tick counter */
#define stage_ctx    MEM32(0x80097a2c)			/* StageCtx * */
#define stage_id         (*(volatile u8 *)(uintptr_t)stage_ctx)
#define STAGE_SPECIAL    11
#define stage_index_ptr  (*(u32 **)(uintptr_t)(stage_ctx + 0x68))	/* StageCtx.index_ptr: camera sections of the stage's DFS */
#define cam_cut_table    ((const u32 *const *)(uintptr_t)(*(u32 *)(uintptr_t)(MEM32(0x800615a0) + 4)))	/* generic path table: *(0x800615a0) = {u32 count (21); u32 *paths} */

/* camera-path player (mode 1) */
#define cam_path_section MEM32(0x800613e8)	/* u16 * current section, 0 = none */
#define cam_path_phase   MEM32(0x800613b0)	/* 12.12 position: index = phase >> 12, frac = phase & 0xfff */
#define cam_path_rate    MEMS32(0x800613b4)	/* phase units per tick */
#define cam_off          ((volatile s32 *)(uintptr_t)0x800613b8)	/* s32[3] offset added to eye/target (flags 1,2) */
#define cam_flags        MEM32(0x800613c4)	/* bit 2 = mirror x; low bits 1 = add offset, 2 = add offset + extra target y */
#define cam_extra_y      MEMS32(0x800613c8)	/* extra target.y for flags & 3 == 2 */

/* follow camera (mode 2) */
#define cam_follow_state MEMS32(0x80061400)	/* 1 = score/duel camera, 2 = dancer follow */
#define cam_shake        MEMS32(0x80061404)	/* shake amplitude (ticks left), > 0 shakes */
#define cam_follow_t     MEMS32(0x800613cc)	/* ticks since the follow camera started */
#define cam_smooth_score MEMS32(0x8006137c)	/* smoothed score difference (+-0x1000) */
#define cam_side         (*(volatile s8 *)(uintptr_t)0x800613ac)	/* player index followed; -1 = none */
#define cam_def_eye      (*(VECTOR *)(uintptr_t)0x80061388)	/* eased-toward ("default") eye of the duel camera */
#define cam_def_target   (*(VECTOR *)(uintptr_t)0x80061398)

/* cut table camera (mode 3) */
#define cam_row          MEM32(0x80061464)	/* row of the table at CAM_TABLE_ADDR */
#define cam_first        MEMS32(0x800613d0)
#define cam_step         MEMS32(0x800613d4)
#define cam_step_left    MEMS32(0x80061308)	/* ticks left in the current step */
#define cam_step_len     MEMS32(0x8006130c)	/* length of the current step */
#define cam_vel          ((volatile s32 *)(uintptr_t)0x80061318)	/* s32[3] eye velocity */

/* blend camera (mode 4) */
#define cam_blend_to_eye (*(VECTOR *)(uintptr_t)0x80061328)
#define cam_blend_to_tgt (*(VECTOR *)(uintptr_t)0x80061338)
#define cam_blend_fr_eye (*(VECTOR *)(uintptr_t)0x80061348)
#define cam_blend_fr_tgt (*(VECTOR *)(uintptr_t)0x80061358)
#define cam_blend_t      MEMS32(0x80061368)
#define cam_blend_len    MEMS32(0x8006136c)

/* director */
#define cam_intro        MEM32(0x80061408)	/* 0 = start blend, 1 = blending, 2 = running */
#define cam_gate_prev    MEM32(0x800613a8)	/* previous beat_gate */
#define cam_who          MEMS32(0x80061370)	/* player index whose "attack" is framed; -1 none */
#define tl_idx           MEM16(0x80061374)	/* music timeline step */
#define tl_last_pick     (*(volatile s8 *)(uintptr_t)0x80061376)
#define tl_wait_start    MEM8(0x80061377)
#define tl_free_cam      MEM8(0x80061378)	/* 1 in 1 of 4 songs: random orbit camera near the end */
#define tl_wait_zero     MEM8(0x80061379)
#define cam_saved_eye    (*(VECTOR *)(uintptr_t)0x80061430)	/* pose saved when the intro blend ends; camera_reset_default restores it */
#define cam_saved_target (*(VECTOR *)(uintptr_t)0x80061480)
#define beat_times       ((const s16 *)(uintptr_t)0x800684b0)	/* s16 per-beat time table (b_8001be08_beat.c) */
#define tl_tab           ((const u16 *)(uintptr_t)0x80051b00)	/* u16 music-clock thresholds, 0x82 steps (+0x20 for lengths) */
#define sin_table          ((const s16 *)(uintptr_t)0x80051cc8)	/* sin(a) = tab[a & 0xfff], cos(a) = tab[(a & 0xfff) + 0x400] */

#define player_slot(p)   (*(void **)(uintptr_t)(0x800693e8u + (u32)(p) * 8u))	/* CharStruct * for player p */
#define player_flags(p)  MEM16(0x800687b6u + (u32)(p) * 20u)	/* PlayerState.flags */
#define dancer_follow_radius(p) MEMS32(0x80069434u + (u32)(p) * 0x88u)	/* DancerCtrl.follow_radius */

/* camera-script offset block passed to camera_path_update / filled by camera_focus_point */
typedef struct CamOffset {
	s32 v[3];	/* offset added to eye and target (flags & 3) */
	u32 flags;	/* 1 = add offset, 2 = add offset and extra y, 4 = mirror x */
} CamOffset;

enum { CAM_IDLE, CAM_PATH, CAM_FOLLOW, CAM_TABLE, CAM_BLEND };

/* one step of a row of the EXE camera-cut table at 0x80051590 (row = 194 bytes) */
typedef struct CamCutStep {
	u16 duration;	/* +0 ticks */
	u16 roll;	/* +2 */
	s16 pos[3];	/* +4 eye target */
	u16 pad;	/* +10 */
} CamCutStep;
typedef struct CamCutRow {
	u16 count;		/* +0 steps used (<= 16) */
	CamCutStep step[16];	/* +2 */
} CamCutRow;
#define cam_cut_rows ((const CamCutRow *)(uintptr_t)0x80051590)

/* ---- callees (other ranges) -------------------------------------------------- */
extern s32 rand_(void);									/* 0x80050250 */
extern void vec_lerp32(const s32 *a, const s32 *b, s32 wa, s32 wb, s32 *out);	/* 0x8004a920 */
extern void vec_normalize16(const s16 *in, s16 *out);					/* 0x8004a740 */
extern s16 atan2_fix(s32 y, s32 x);							/* 0x8004c5b0 */
extern u32 fn_8004a5e0(u32 v);								/* integer square root */
extern void fn_8004bbb0(const s16 *angles, MATRIX *out);				/* libgte RotMatrix(&SVECTOR, &MATRIX) */
extern void fn_8004c410(s32 angle, MATRIX *m);						/* libgte RotMatrixZ-style roll applied to m */
extern void fn_8004ae20(const MATRIX *m, const VECTOR *v, VECTOR *out);		/* libgte ApplyMatrixLV: out = R * v */
extern void fn_8004afe0(MATRIX *m, const VECTOR *t);					/* libgte TransMatrix: m->t = *t */
extern void fn_8004af80(const MATRIX *m, const s16 *v, s16 *out);			/* libgte ApplyMatrixSV: out = R * v */
extern void fn_8001dfac(const s16 *euler, MATRIX *out);				/* libgte RotMatrix */
extern void clip_sample_root(void *ch, u16 clip_id, const u32 *clip, s32 out[3], s32 frame);	/* 0x80015e44 */

/* ---- helpers ------------------------------------------------------------------ */

static int is_special_dancer(void *ch)	/* kind 11 and CH_FLAG5 set */
{
	return CH_PTR(ch, s8, CH_KIND) == 11 && CH_PTR(ch, s8, CH_FLAG5) != 0;
}

/*
 * 0x80016ba0 camera_focus_point - the point the camera frames for a dancer.  Kind 10
 * (couple/tag): the midpoint of the dancer and the secondary char struct of its side
 * (second word of the 0x800693e8 slot of CH_SIDE); out[0..2] only.  Otherwise the
 * root position and the extra word, out[0..3].
 */
void camera_focus_point(void *ch, s32 *out)
{
	if (CH_PTR(ch, s8, CH_KIND) == 10) {
		void *other = *(void **)(uintptr_t)(0x800693ecu + (u32)CH_PTR(ch, u8, CH_SIDE) * 8u);

		for (int i = 0; i < 3; i++)
			out[i] = (CH_PTR(ch, s32, CH_ROOT_POS + 4 * i) + CH_PTR(other, s32, CH_ROOT_POS + 4 * i)) >> 1;
		return;
	}
	for (int i = 0; i < 4; i++)
		out[i] = CH_PTR(ch, s32, CH_ROOT_POS + 4 * i);
}

/*
 * 0x80016c3c camera_angles_update - angle triple for a look-at `target`:
 * pitch = atan2(dy, hypot(dx, dz)), yaw = atan2(dz, dx); stored as {-pitch, 0x400 - yaw, 0x800}.
 */
void camera_angles_update(const s32 *target)
{
	s32 dx = target[0] - cam_eye.vx;
	s32 dz = target[2] - cam_eye.vz;
	s32 dy = target[1] - cam_eye.vy;
	u32 d = fn_8004a5e0((u32)(dx * dx + dz * dz));

	cam_angles[0] = (s16)-atan2_fix(dy, (s32)d);
	cam_angles[1] = (s16)(0x400 - atan2_fix(dz, dx));
	cam_angles[2] = 0x800;
}

#ifndef BUST_NTSC_U
/*
 * 0x80016cf4 camera_matrix_build - build the camera matrix and VIEW from eye/target/roll.
 * (The seed/docs address 0x80016cf0 is the delay slot of the previous function's return.)
 *   cam_matrix = RotMatrix(angles) then roll about z; T = R * (-eye)
 *   VIEW = cam_matrix, then row 0 of the rotation scaled by 0x1806/4096 (the 1.5x X stretch,
 *   rows 1 and 2 by 0x1000 = identity), and VIEW.t[0] = VIEW.t[0] * 0x1806 / 4096 (truncating).
 */
#else
/*
 * 0x80016cf4 camera_matrix_build - build the camera matrix and VIEW from eye/target/roll.
 * (The seed/docs address 0x80016cf0 is the delay slot of the previous function's return.)
 *   cam_matrix = RotMatrix(angles) then roll about z; T = R * (-eye)
 *   VIEW = cam_matrix, then row 0 of the rotation scaled by 0x199a/4096 (the 1.6x X stretch,
 *   rows 1 and 2 by 0x1000 = identity), and VIEW.t[0] = VIEW.t[0] * 0x199a / 4096 (truncating).
 * NTSC: the X stretch is 0x199a (1.6; PAL 0x1806, 1.5015), and the matrix copy is a call to the
 * struct-copy helper (NTSC-U address 0x8001e0a8) where PAL inlines it (same effect).
 */
#endif
void camera_matrix_build(void)
{
	VECTOR neg_eye, t;
#ifndef BUST_NTSC_U
	static const s32 row_scale[3] = { 0x1806, 0x1000, 0x1000 };
#else
	static const s32 row_scale[3] = { 0x199a, 0x1000, 0x1000 };
#endif

	neg_eye.vx = -cam_eye.vx;
	neg_eye.vy = -cam_eye.vy;
	neg_eye.vz = -cam_eye.vz;
	fn_8004bbb0((const s16 *)cam_angles, &cam_matrix);
	fn_8004c410(cam_roll, &cam_matrix);
	fn_8004ae20(&cam_matrix, &neg_eye, &t);
	fn_8004afe0(&cam_matrix, &t);

	view_matrix = cam_matrix;
	for (int r = 0; r < 3; r++)
		for (int c = 0; c < 3; c++)
			view_matrix.m[r][c] = (s16)((cam_matrix.m[r][c] * row_scale[r]) >> 12);
#ifndef BUST_NTSC_U
	view_matrix.t[0] = view_matrix.t[0] * 0x1806 / 0x1000;
#else
	view_matrix.t[0] = view_matrix.t[0] * 0x199a / 0x1000;
#endif
}

/*
 * 0x80016f14 camera_path_fetch - read record `idx` of a camera-path section into the
 * eye (cam_eye), target (cam_target) and roll (cam_roll).
 * Section: {u16 count; u16 flags} then records.  mode = flags >> 14:
 *   0: header has target s16[3] at +4, records 3 x s16 {eye}         (6 B)
 *   1: records 6 x s16 {eye, target}                                 (12 B)
 *   2: header target, records 4 x s16 {eye, roll}                    (8 B)
 *   3: records 7 x s16 {eye, target, roll}                           (14 B)
 * Modes 0/2 keep a fixed target from the header (at +4,+6,+8; records then start at +10);
 * modes 1/3 records start at +4.  Roll is 0 for modes 0 and 1.  flags & 0xfff sets
 * gte_h (0 -> 0x180).
 */
void camera_path_fetch(const u16 *sec, s32 idx)
{
	u32 flags = sec[1];
	u32 mode = flags >> 14;
	const s16 *p;

	gte_h = flags & 0xfff;
	if (gte_h == 0)
		gte_h = 0x180;
	if ((mode & 1) == 0) {
		cam_target.vx = (s16)sec[2];
		cam_target.vy = (s16)sec[3];
		cam_target.vz = (s16)sec[4];
		p = (const s16 *)sec + 5;
	} else {
		p = (const s16 *)sec + 2;
	}
	switch (mode) {
	case 0:
		p += idx * 3;
		cam_eye.vx = p[0]; cam_eye.vy = p[1]; cam_eye.vz = p[2];
		cam_roll = 0;
		break;
	case 1:
		p += idx * 6;
		cam_eye.vx = p[0]; cam_eye.vy = p[1]; cam_eye.vz = p[2];
		cam_target.vx = p[3]; cam_target.vy = p[4]; cam_target.vz = p[5];
		cam_roll = 0;
		break;
	case 2:
		p += idx * 4;
		cam_eye.vx = p[0]; cam_eye.vy = p[1]; cam_eye.vz = p[2];
		cam_roll = p[3];
		break;
	default:
		p += idx * 7;
		cam_eye.vx = p[0]; cam_eye.vy = p[1]; cam_eye.vz = p[2];
		cam_target.vx = p[3]; cam_target.vy = p[4]; cam_target.vz = p[5];
		cam_roll = p[6];
		break;
	}
}

/*
 * Fetch records idx and idx+1 of a section and interpolate eye and target (frac in 1/0x1000
 * toward idx+1).  The roll is interpolated only by the path player (lerp_roll); the duel camera
 * leaves the roll of record idx+1 in place.
 */
static void camera_path_sample(const u16 *sec, s32 idx, s32 frac, int lerp_roll)
{
	VECTOR eye0, tgt0;
	s32 roll0;

	camera_path_fetch(sec, idx);
	if (frac == 0)
		return;
	eye0 = cam_eye;
	tgt0 = cam_target;
	roll0 = cam_roll;
	camera_path_fetch(sec, idx + 1);
	vec_lerp32(&eye0.vx, &cam_eye.vx, 0x1000 - frac, frac, &cam_eye.vx);
	vec_lerp32(&tgt0.vx, &cam_target.vx, 0x1000 - frac, frac, &cam_target.vx);
	if (lerp_roll)
		cam_roll = (s32)(roll0 * (0x1000 - frac) + cam_roll * frac) >> 12;
}

#ifndef BUST_NTSC_U
/*
 * 0x800170c8 camera_path_update - mode 1.  section != 0: start playing it (mode = CAM_PATH,
 * phase 0; duration > 0: rate = (count << 12) / duration, else rate = duration * -6 / 5;
 * offset block copied to cam_off/cam_flags).  section == 0: per-frame update: sample the
 * section at phase, advance phase by rate * dt, end the script (mode 0) when phase reaches
 * count, apply the offset flags, and recompute the angles.
 * Samples with frac == 0 or on the last record use a single fetch (no lerp).
 */
#else
/*
 * 0x800170c8 camera_path_update - mode 1.  section != 0: start playing it (mode = CAM_PATH,
 * phase 0; duration > 0: rate = (count << 12) / duration, else rate = -duration;
 * offset block copied to cam_off/cam_flags).  section == 0: per-frame update: sample the
 * section at phase, advance phase by rate * dt, end the script (mode 0) when phase reaches
 * count, apply the offset flags, and recompute the angles.
 * Samples with frac == 0 or on the last record use a single fetch (no lerp).
 */
#endif
void camera_path_update(const u16 *section, s32 duration, const CamOffset *offset)
{
	if (section != 0) {
		cam_mode = CAM_PATH;
		cam_path_phase = 0;
		if (duration < 1)
#ifndef BUST_NTSC_U
			cam_path_rate = (duration * -6) / 5;
#else
			cam_path_rate = -duration;	/* NTSC: PAL scales by 6/5 (duration * -6 / 5) */
#endif
		else
			cam_path_rate = (s32)((u32)section[0] << 12) / duration;
		cam_off[0] = offset->v[0];
		cam_off[1] = offset->v[1];
		cam_off[2] = offset->v[2];
		cam_flags = offset->flags;
		cam_path_section = (u32)(uintptr_t)section;
		return;
	}

	{
		const u16 *sec = (const u16 *)(uintptr_t)cam_path_section;
		u32 frac = cam_path_phase & 0xfff;
		u32 idx = cam_path_phase >> 12;

		if (frac == 0 || (u32)sec[0] - 1 <= idx)
			camera_path_fetch(sec, (s32)idx);
		else
			camera_path_sample(sec, (s32)idx, (s32)frac, 1);
		cam_path_phase += (u32)(cam_path_rate * frame_dt);
		if ((u32)sec[0] <= cam_path_phase >> 12) {
			cam_mode = CAM_IDLE;
			cam_path_section = 0;
		}
	}
	if (cam_flags != 0) {
		if (cam_flags & 4) {
			cam_eye.vx = -cam_eye.vx;
			cam_target.vx = -cam_target.vx;
		}
		if ((cam_flags & 3) == 1) {
			cam_eye.vx += cam_off[0]; cam_eye.vy += cam_off[1]; cam_eye.vz += cam_off[2];
			cam_target.vx += cam_off[0]; cam_target.vy += cam_off[1]; cam_target.vz += cam_off[2];
		} else if ((cam_flags & 3) == 2) {
			cam_eye.vx += cam_off[0]; cam_eye.vy += cam_off[1]; cam_eye.vz += cam_off[2];
			cam_target.vx += cam_off[0];
			cam_target.vz += cam_off[2];
			cam_target.vy += cam_off[1] + cam_extra_y;
		}
	}
	camera_angles_update(&cam_target.vx);
}

/*
 * 0x8001746c camera_follow_update - mode 2.  state != 0: start (mode = CAM_FOLLOW, timer 0,
 * state = `state`; for state 1 the eye/target start at the eased-toward pose cam_def_*).
 * state == 0: per-frame update for the active state:
 *   state 1  score camera.  d = score[1] - score[0].
 *     stage 11 duel (a special dancer): d clamped to +-0x1000 and low-passed (cam_smooth_score += (d - s) / 8);
 *       the stage's index_ptr[1] camera section is sampled at ((count - 1) * (s + 0x1000)) >> 13 with a
 *       12-bit fraction; x is negated when player 0 is the special dancer.
 *     otherwise d is clamped to +-0x3000 and the target pose is computed from |d| in three
 *       segments (0..0x1000, ..0x2000, ..0x3000) from the sine table; sign of d mirrors x;
 *       a windup/attack flag (0x88) in either PlayerState resets to the neutral pose;
 *       eye/target then ease toward that pose by 1/8 per tick.
 *     then the shake offset (cam_shake > 0) is added to eye and target.
 *   state 2  dancer follow: eye starts at +-0x140 beside the followed dancer and lerps (cam_follow_t * 16, max 0x800)
 *     toward the dancer's focus point, which is also the target.
 */
void camera_follow_update(s32 state)
{
	VECTOR tmp;
	const s32 *aim;

	if (state != 0) {
		cam_mode = CAM_FOLLOW;
		cam_follow_t = 0;
		cam_follow_state = state;
		if (state == 1) {
			cam_eye = cam_def_eye;
			cam_target = cam_def_target;
		}
		return;
	}

	if (cam_follow_t + frame_dt >= 0)
		cam_follow_t += frame_dt;
	if (cam_follow_state == 1) {
		s32 d = MEMS32(0x8006879c) - MEMS32(0x80068798);	/* score[1] - score[0] */
		void *p0 = player_slot(0), *p1 = player_slot(1);
		s32 sh;

		if (stage_id == STAGE_SPECIAL && (is_special_dancer(p0) || is_special_dancer(p1))) {
			const u16 *sec = (const u16 *)(uintptr_t)stage_index_ptr[1];
			u32 pos;

			if (d < -0x1000)
				d = -0x1000;
			else if (d > 0x1000)
				d = 0x1000;
			d -= cam_smooth_score;
			cam_smooth_score += d / 8;
			sh = cam_smooth_score;
			if (is_special_dancer(p0))
				sh = -cam_smooth_score;
			pos = (u32)(sec[0] - 1) * (u32)(sh + 0x1000);
			camera_path_sample(sec, (s32)(pos >> 13), (s32)((pos >> 1) & 0xfff), 0);
			if (is_special_dancer(p0)) {
				cam_eye.vx = -cam_eye.vx;
				cam_target.vx = -cam_target.vx;
			}
		} else {
			s32 a;

			if (d < -0x3000)
				d = -0x3000;
			else if (d > 0x3000)
				d = 0x3000;
			a = d < 0 ? -d : d;
			if (a < 0x1001) {
				u32 u = (u32)(a / 5) & 0xfff;

				cam_def_eye.vx = ((sin_table[u] * 0x4b0) / 0x1000) * -4;
				cam_def_eye.vy = ((0x1000 - (s32)sin_table[u + 0x400]) / 16 + 0xbc) * 4;
				cam_def_eye.vz = ((sin_table[((u32)(a / 7) & 0xfff) + 0x400] * 1000) / 0x1000) << 2;
				cam_def_target.vx = 0;
				cam_def_target.vy = 0x2f0;
				cam_def_target.vz = 0;
			} else if (a < 0x2001) {
				s32 b = a - 0x1000;

				cam_def_eye.vx = (sin_table[(u32)(b / 5) & 0xfff] / 8 - 0x475) * 4;
				cam_def_eye.vy = (sin_table[(u32)(b / 6) & 0xfff] / 32 + 0x16c) * 4;
				cam_def_eye.vz = 0x9bc;
				cam_def_target.vx = -(b >> 4);
				cam_def_target.vy = 0x2f0;
				cam_def_target.vz = 0;
			} else if (a < 0x3001) {
				s32 b = a - 0x2000;
				s32 s = sin_table[(u32)(b / 5) & 0xfff];
				void *who = d < 1 ? p0 : p1;
				s32 tx = d < 1 ? CH_PTR(who, s32, CH_CAM_X) : -CH_PTR(who, s32, CH_CAM_X);
				s32 ty = CH_PTR(who, s32, CH_AIM_Y);

				cam_def_eye.vx = ((s16)(s / 12) - 0x28f) * 4;
				cam_def_eye.vy = (0x1da - (s16)(s / 10)) * 4;
				cam_def_eye.vz = 0x9bc;
				cam_def_target.vx = (tx * b + (0x1000 - b) * -0x100) >> 12;
				cam_def_target.vz = 0;
				cam_def_target.vy = (((b >> 4) + 0x2f0) * (0x1000 - b) + ty * b) >> 12;
			}
			if (0 < d) {
				cam_def_eye.vx = -cam_def_eye.vx;
				cam_def_target.vx = -cam_def_target.vx;
			}
			if ((player_flags(0) & 0x88) != 0 || (player_flags(1) & 0x88) != 0) {
				cam_def_eye.vx = 0;
				cam_def_eye.vy = 0x2f0;
				cam_def_eye.vz = 4000;
				cam_def_target.vx = 0;
				cam_def_target.vy = 0x2f0;
				cam_def_target.vz = 0;
			}
			cam_roll = 0;
			cam_eye.vx += (cam_def_eye.vx - cam_eye.vx) >> 3;
			cam_eye.vy += (cam_def_eye.vy - cam_eye.vy) >> 3;
			cam_eye.vz += (cam_def_eye.vz - cam_eye.vz) >> 3;
			cam_target.vx += (cam_def_target.vx - cam_target.vx) >> 3;
			cam_target.vy += (cam_def_target.vy - cam_target.vy) >> 3;
			cam_target.vz += (cam_def_target.vz - cam_target.vz) >> 3;
		}
		if (cam_shake > 0) {
			s32 amp = cam_shake;
			s32 dx = (sin_table[(u32)(amp * 0x1e1) & 0xfff] * amp) / 0xc00;
			s32 dy = (sin_table[(u32)(amp * 0x14d) & 0xfff] * amp) / 0x600;
			s32 dz = sin_table[(u32)(amp * 0xf9) & 0xfff] * amp;

			cam_eye.vx += dx; cam_target.vx += dx;
			cam_eye.vy += dy; cam_target.vy += dy;
			cam_shake = amp - frame_dt;
			dz /= 0xc00;
			cam_eye.vz += dz; cam_target.vz += dz;
		}
		aim = &cam_target.vx;
	} else if (cam_follow_state == 2) {
		s32 t = cam_follow_t << 4;

		if (t > 0x800)
			t = 0x800;
		cam_eye.vx = cam_side == 0 ? -0x140 : 0x140;
		cam_eye.vy = 0x2f0;
		cam_eye.vz = 4000;
		camera_focus_point(player_slot(cam_side), &tmp.vx);
		vec_lerp32(&cam_eye.vx, &tmp.vx, 0x1000 - t, t, &cam_eye.vx);
		aim = &tmp.vx;
	} else {
		return;
	}
	camera_angles_update(aim);
}

/*
 * 0x80017f80 camera_path_drive - mode 3: follow row (row_plus1 - 1) of the EXE camera-cut
 * table.  Start (row_plus1 != 0): mode 3, step 0, velocity 0.  Per frame: when the step's
 * countdown ends, advance to the next step (wrapping); then either snap to the first step's
 * position (first frame) or accelerate toward the step position:
 *   v += (normalize16(target - eye - 8 * v)) >> 8;  eye += v     (s16 arithmetic for the difference)
 * and approach the step's roll along the shortest 12-bit angular difference over the step's length.
 * The camera then looks at the focus point of the dancer selected by cam_side (1 -> player 1, else player 0).
 */
void camera_path_drive(s32 row_plus1)
{
	void *who;
	s32 focus[4];
	const CamCutRow *row;

	if (row_plus1 != 0) {
		cam_mode = CAM_TABLE;
		cam_row = (u32)(row_plus1 - 1);
		cam_first = 1;
		cam_step = 0;
		cam_step_left = 0;
		cam_vel[2] = 0;
		cam_vel[1] = 0;
		cam_vel[0] = 0;
	}
	row = &cam_cut_rows[cam_row];
	cam_step_left -= frame_dt;
	if (cam_step_left < 1) {
		cam_step++;
		if (row->count <= cam_step)
			cam_step = 0;
		cam_step_left = row->step[cam_step].duration;
		cam_step_len = cam_step_left;
	}
	if (cam_first == 0) {
		const CamCutStep *st = &row->step[cam_step];
		s16 diff[3], dir[3];
		s32 droll;

		diff[0] = (s16)((st->pos[0] - (s16)cam_eye.vx) + (s16)cam_vel[0] * -8);
		diff[1] = (s16)((st->pos[1] - (s16)cam_eye.vy) + (s16)cam_vel[1] * -8);
		diff[2] = (s16)((st->pos[2] - (s16)cam_eye.vz) + (s16)cam_vel[2] * -8);
		vec_normalize16(diff, dir);
		cam_vel[0] += dir[0] >> 8;
		cam_vel[1] += dir[1] >> 8;
		cam_vel[2] += dir[2] >> 8;
		cam_eye.vx += cam_vel[0];
		cam_eye.vy += cam_vel[1];
		cam_eye.vz += cam_vel[2];
		droll = (s32)((u32)(st->roll - (u32)cam_roll) << 20) >> 20;	/* sign-extend 12 bits */
		cam_roll += ((droll / 16) * (cam_step_len - cam_step_left)) / cam_step_len;
	} else {
		const CamCutStep *st = &row->step[cam_step];

		cam_eye.vx = st->pos[0];
		cam_eye.vy = st->pos[1];
		cam_eye.vz = st->pos[2];
		cam_first = 0;
		cam_roll = st->roll;
	}
	who = cam_side != 1 ? player_slot(0) : player_slot(1);
	camera_focus_point(who, focus);
	camera_angles_update(focus);
}

/*
 * 0x80018348 camera_blend_update - mode 4.  duration != 0: start a blend from the current
 * eye/target to (to_eye, to_target) over `duration` ticks.  duration == 0: per-frame update;
 * the blend finishes (mode 0) at cam_blend_len.  The 4-word poses include the w word.
 */
void camera_blend_update(s32 duration, const VECTOR *to_eye, const VECTOR *to_target)
{
	if (duration == 0) {
		s32 w;

		cam_blend_t += frame_dt;
		if (cam_blend_len <= cam_blend_t) {
			cam_blend_t = cam_blend_len;
			cam_mode = CAM_IDLE;
		}
		w = (cam_blend_t << 12) / cam_blend_len;
		vec_lerp32(&cam_blend_to_eye.vx, &cam_blend_fr_eye.vx, w, 0x1000 - w, &cam_eye.vx);
		vec_lerp32(&cam_blend_to_tgt.vx, &cam_blend_fr_tgt.vx, w, 0x1000 - w, &cam_target.vx);
		camera_angles_update(&cam_target.vx);
		return;
	}
	cam_mode = CAM_BLEND;
	cam_blend_t = 0;
	cam_blend_fr_eye = cam_eye;
	cam_blend_fr_tgt = cam_target;
	cam_blend_to_eye = *to_eye;
	cam_blend_to_tgt = *to_target;
	cam_blend_len = duration;
}

/* 0x800184f4 camera_reset_default - mode 0, restore the pose saved at the end of the intro blend. */
void camera_reset_default(void)
{
	cam_mode = CAM_IDLE;
	cam_path_section = 0;
	cam_follow_state = 0;
	cam_row = 0xffffffffu;
	cam_eye = cam_saved_eye;
	cam_target = cam_saved_target;
	camera_angles_update(&cam_target.vx);
	cam_roll = 0;
}

/* 0x8001859c camera_script_start - tail call of camera_path_update (play a path section). */
void camera_script_start(const u16 *section, s32 duration, const CamOffset *offset)
{
	camera_path_update(section, duration, offset);
}

/* 0x800185bc camera_follow_start - camera_follow_update(state), then remember the followed player (-1 none). */
void camera_follow_start(s32 state, s32 unused, s32 side)
{
	camera_follow_update(state);
	cam_side = (s8)side;
}

/* 0x800185e8 camera_table_start - camera_path_drive(row_plus1), then remember the followed player. */
void camera_table_start(s32 row_plus1, s32 side)
{
	camera_path_drive(row_plus1);
	cam_side = (s8)side;
}

/* 0x80018614 camera_blend_start - tail call of camera_blend_update. */
void camera_blend_start(s32 duration, const VECTOR *to_eye, const VECTOR *to_target)
{
	camera_blend_update(duration, to_eye, to_target);
}

/* Pick the camera-path section index `i` of the generic table (21 sections, StageCtx-independent). */
static const u16 *cut_path(u32 i)
{
	return (const u16 *)(uintptr_t)cam_cut_table[i];
}

/* Section `i` of the stage's own table (stage 11). */
static const u16 *stage_path(u32 i)
{
	return (const u16 *)(uintptr_t)stage_index_ptr[i];
}

/* Fixed-pose helpers for the director. */
static void director_intro(void)
{
	static const s32 neutral_eye[4] = { 0, 752, 4000, 0 };	/* 0x80051ae0 */
	static const s32 neutral_tgt[4] = { 0, 752, 0, 0 };	/* 0x80051af0 */
	s32 eye[4], tgt[4];
	void *p0 = player_slot(0), *p1 = player_slot(1);

	cam_intro = 1;
	if (stage_id == STAGE_SPECIAL) {
		if (is_special_dancer(p0) || is_special_dancer(p1)) {
			VECTOR keep_eye = cam_eye, keep_tgt = cam_target;
			const u16 *sec = stage_path(1);

			camera_path_fetch(sec, sec[0] >> 1);
			if (is_special_dancer(p0)) {
				cam_eye.vx = -cam_eye.vx;
				cam_target.vx = -cam_target.vx;
			}
			cam_roll = 0;
			eye[0] = cam_eye.vx; eye[1] = cam_eye.vy; eye[2] = cam_eye.vz; eye[3] = cam_eye.pad;
			tgt[0] = cam_target.vx; tgt[1] = cam_target.vy; tgt[2] = cam_target.vz; tgt[3] = cam_target.pad;
			cam_eye = keep_eye;
			cam_target = keep_tgt;
			camera_blend_start(0x1e, (const VECTOR *)eye, (const VECTOR *)tgt);
			return;
		}
		if ((u32)(scene_kind - 3) < 2u) {
			eye[0] = -0x754; eye[1] = 0x5d7; eye[2] = -0x1a5;
			tgt[0] = -0xd;   tgt[1] = -0x20c; tgt[2] = -0xd7d;
			if (active_player != 0) {
				eye[0] = 0x754;
				tgt[0] = 0xd;
			}
			camera_blend_start(0x1e, (const VECTOR *)eye, (const VECTOR *)tgt);
			return;
		}
	}
	camera_blend_start(0x1e, (const VECTOR *)neutral_eye, (const VECTOR *)neutral_tgt);
}

/*
 * 0x80018634 camera_director - per-frame camera entry.
 *
 * 1. Intro: once, with the camera idle, blend (30 ticks) to a start pose; when it ends
 *    save that pose (camera_reset_default restores it) and start the follow camera.
 * 2. In presentation scenes (scene_kind 3/4) skip the beat-driven logic.
 * 3. Gate level change ((beat_gate >> 2) & 3 differs from the last frame):
 *      0 -> follow camera (state 1);
 *      1 / 2 -> play a camera-path section chosen at random for the turn player
 *      (player 0 / player 1), duration = beat_times[16] - beat_times[0].
 * 4. beat_gate bit 0x100 rising: the "result" shot.  Picks the player whose PlayerState has
 *    PF_AHEAD; frames them with one of the generic sections (selected by their clip for a few
 *    special clips), or resets the camera when nobody is ahead.
 * 5. beat_gate bit 0x200 (solo section): a timeline over the music clock (tl_tab); every 32
 *    steps a random section is played; near the end (steps 0x71..0x80) in 1 of 4 songs a
 *    random orbiting camera around the soloist is used instead.
 * 6. Run the active driver and rebuild the matrices.
 */
void camera_director(void)
{
	CamOffset off;
	u32 gate;
	u32 lvl;
	u32 prev_lvl;

	if (cam_intro == 0 && cam_mode == CAM_IDLE)
		director_intro();
	if (cam_intro == 1 && cam_mode == CAM_IDLE) {
		cam_intro = 2;
		cam_saved_eye = cam_eye;
		cam_saved_target = cam_target;
		if ((u32)(scene_kind - 3) >= 2u) {
			cam_def_eye = cam_eye;
			cam_def_target = cam_target;
			camera_follow_start(1, 0, -1);
		}
	}
	if ((u32)(scene_kind - 3) < 2u)
		goto dispatch;

	gate = beat_gate;
	lvl = (gate >> 2) & 3;
	prev_lvl = (cam_gate_prev >> 2) & 3;
	if (prev_lvl != lvl) {
		s32 duration = (s32)beat_times[16] - (s32)beat_times[0];

		if (lvl == 0) {
			camera_follow_start(1, 0, -1);
		} else {
			int player = lvl == 1 ? 0 : 1;
			void *ch = player_slot(player);
			const u16 *path;

			camera_focus_point(ch, (s32 *)&off);
			/* the test is flag 5 != 0 (Ghidra shows == 0; the real game's cut offsets on stage 11 confirm != 0) */
			if ((stage_id != STAGE_SPECIAL || CH_PTR(ch, s8, CH_FLAG5) != 0) && cam_mode == CAM_FOLLOW)
				off.v[1] = CH_PTR(ch, s32, CH_AIM_Y);
			if (stage_id == STAGE_SPECIAL) {
				if (is_special_dancer(ch)) {
					off.flags = 1;
					path = stage_path(2 + (u32)(rand_() % 5));
				} else {
					off.flags = player == 0 ? 1 : 5;
					path = stage_path(7 + (u32)(rand_() % 5));
				}
			} else {
				off.flags = player == 0 ? 1 : 5;
				path = cut_path(13 + (u32)(rand_() % 8));
			}
			camera_script_start(path, duration, &off);
		}
	}

	if ((gate & 0x100) != 0 && (cam_gate_prev & 0x100) == 0) {
		dancer_follow_radius(0) = 0x7fffffff;	/* DancerCtrl.follow_radius: disable the pull-back */
		dancer_follow_radius(1) = 0x7fffffff;
		if ((player_flags(0) & 0x200) != 0)	/* PF_AHEAD */
			cam_who = 0;
		else if ((player_flags(1) & 0x200) != 0)
			cam_who = 1;
		else
			cam_who = -1;
		if (cam_who < 0) {
			camera_reset_default();
		} else {
			void *ch = player_slot(cam_who);
			void *other = player_slot(cam_who ^ 1);
			const u16 *path;

			if (CH_PTR(ch, s8, CH_FLAG5) == 0 || CH_PTR(other, s8, CH_FLAG5) != 0) {
				u32 sel;
				int swap_far = 0, swap_both = 0;

				camera_focus_point(ch, (s32 *)&off);
				if (stage_id != STAGE_SPECIAL)
					off.v[1] = CH_PTR(ch, s32, CH_AIM_Y);
				off.flags = 2;
				cam_extra_y = 0;
				sel = (u32)(rand_() % 3);
				if (stage_id != STAGE_SPECIAL) {
					s8 kind = CH_PTR(ch, s8, CH_KIND);
					s32 clip = CH_PTR(ch, s32, CH_CLIP_INDEX);

					if (kind == 0 && clip == 0x4f) {
						swap_far = swap_both = 1;
						sel = (u32)(rand_() & 1);
					} else if ((kind == 10 && clip == 0x4e) || (kind == 1 && clip == 0x4f) ||
						   (kind == 7 && clip == 0x4d)) {
						swap_far = 1;
						sel = (u32)(rand_() & 1) << 1;
					} else if (kind == 3 && clip == 0x4f) {
						sel = (u32)(rand_() & 1) << 1;
					}
					{
						s32 end[3], start[3];
						u16 *frames = CH_PTR(ch, u16 *, CH_CLIP_FRAMES);
						u32 **clips = CH_PTR(ch, u32 **, CH_CLIP_TABLE);
						s32 ci = CH_PTR(ch, s32, CH_CLIP_INDEX);

						clip_sample_root(ch, (u16)ci, clips[ci], end, frames[ci] - 1);
						if (swap_far)
							cam_extra_y = end[1] - CH_PTR(ch, s32, CH_AIM_Y);
						if (swap_both) {
							clip_sample_root(ch, (u16)ci, clips[ci], start, 0);
							off.v[0] += end[0] - start[0];
							off.v[2] += end[2] - start[2];
						}
					}
				}
				path = cut_path(sel);
			} else {
				camera_focus_point(other, (s32 *)&off);
				if (stage_id != STAGE_SPECIAL)
					off.v[1] = CH_PTR(other, s32, CH_AIM_Y);
				off.flags = 1;
				path = cut_path(3 + (u32)(rand_() % 3));
			}
			camera_script_start(path, -0x800, &off);
		}
	}

	if ((gate & 0x200) != 0) {
		if ((cam_gate_prev & 0x200) == 0) {
			tl_idx = 0;
			tl_last_pick = -1;
			tl_wait_start = 0;
			tl_free_cam = (rand_() & 3) == 0;
			tl_wait_zero = 0;
		} else {
			u32 prev_idx = tl_idx;

			if (tl_wait_start == 0) {
				if (music_clock < 0x5d)
					tl_wait_start = 1;
			} else {
				int search = 1;

				if (prev_idx == 0 && cam_who != 0) {
					if (tl_wait_zero == 0) {
						if (music_clock > 0x5c)
							tl_wait_zero = 1;
						search = 0;
					} else {
						tl_wait_zero = 0;
						tl_idx = (u16)(tl_idx + 1);
					}
				} else if (tl_wait_zero != 0) {
					tl_wait_zero = 0;
					tl_idx = (u16)(tl_idx + 1);
				}
				if (search) {
					for (;;) {
						if (music_clock < (s32)tl_tab[tl_idx])
							break;
						if (tl_idx >= 0x81)
							break;
						tl_idx = (u16)(tl_idx + 1);
					}
				}
			}

			if (tl_free_cam != 0) {
				u32 idx = tl_idx;

				if ((prev_idx != idx && idx - 0x71 < 0x10) || idx - 0x7d < 4) {
					/* random orbit around the soloist at a random height */
					void *ch = player_slot(cam_who);
					s16 rot[4], vec[4];
					MATRIX rm;
					s32 y;

					camera_reset_default();
					rot[0] = (s16)((rand_() & 0x3ff) - 0x200);
					rot[1] = (s16)rand_();
					rot[2] = 0;
					fn_8001dfac(rot, &rm);
					vec[0] = 0;
					vec[1] = 0;
					vec[2] = stage_id == STAGE_SPECIAL ? (s16)((rand_() & 0x1ff) + 500)
									   : (s16)((rand_() & 0xfff) + 1000);
					fn_8004af80(&rm, vec, vec);
					switch (rand_() % 3) {
					case 0:  y = CH_PTR(ch, s32, CH_FLOOR_Y) + CH_PTR(ch, s32, CH_AIM_Y); break;
					case 1:  y = *(s32 *)((u8 *)ch + CH_PTR(ch, u8, CH_HEAD_NODE_A) * 0x100 + 0x58); break;
					default: y = *(s32 *)((u8 *)ch + CH_PTR(ch, u8, CH_HEAD_NODE_B) * 0x100 + 0x58); break;
					}
					camera_focus_point(ch, &cam_target.vx);
					cam_target.vy = y;
					cam_eye.vx = cam_target.vx + vec[0];
					cam_eye.vy = y + vec[1];
					cam_eye.vz = cam_target.vz + vec[2];
					camera_angles_update(&cam_target.vx);
					goto store_gate;
				}
			}
			if (prev_idx != tl_idx && ((tl_idx - 1) & 0x1f) == 0) {
				void *ch = player_slot(cam_who);
				const u16 *path;
				s32 dur;

				camera_focus_point(ch, (s32 *)&off);
				if (tl_last_pick < 0 && stage_id != STAGE_SPECIAL)
					off.v[1] = CH_PTR(ch, s32, CH_AIM_Y);
				off.flags = 1;
				if (tl_idx < 0x81) {
					u32 pick;

					dur = (s32)tl_tab[tl_idx + 0x1f] - (s32)tl_tab[tl_idx - 1];
					if (tl_last_pick < 0) {
						pick = (u32)(rand_() % (stage_id == STAGE_SPECIAL ? 5 : 7));
					} else {
						pick = (u32)(rand_() % (stage_id == STAGE_SPECIAL ? 4 : 6));
						if ((u32)tl_last_pick <= pick)
							pick++;
					}
					if (stage_id == STAGE_SPECIAL) {
						if (cam_who != 0)
							off.flags = 5;
						path = stage_path(12 + pick);
					} else {
						path = cut_path(6 + pick);
					}
					camera_script_start(path, dur, &off);
					tl_last_pick = (s8)pick;
				} else {
					camera_script_start(cut_path(10), -0x800, &off);
				}
			}
		}
	}
store_gate:
	cam_gate_prev = beat_gate;
dispatch:
	if (cam_mode == CAM_FOLLOW)
		camera_follow_update(0);
	else if (cam_mode == CAM_PATH)
		camera_path_update(0, 0, (const CamOffset *)(uintptr_t)0x800544e8);
	else if (cam_mode == CAM_TABLE)
		camera_path_drive(0);
	else if (cam_mode == CAM_BLEND)
		camera_blend_update(0, 0, 0);
	camera_matrix_build();
}

#ifndef BUST_NTSC_U
/*
 * 0x8001980c camera_init - set the default pose (eye (0,0x2f0,4000), target (0,0x2f0,0)),
 * reset the camera and start the stage's intro path (section 0 of the stage's table,
 * 250 ticks).  In stage 11 with a special dancer (or a presentation scene with kind -1) the
 * path is mirrored (offset flags 4).  Resets the director's state.
 */
#else
/*
 * 0x8001980c camera_init - set the default pose (eye (0,0x2f0,4000), target (0,0x2f0,0)),
 * reset the camera and start the stage's intro path (section 0 of the stage's table,
 * 300 ticks; NTSC, PAL 250).  In stage 11 with a special dancer (or a presentation scene with kind -1) the
 * path is mirrored (offset flags 4).  Resets the director's state.
 */
#endif
void camera_init(void)
{
	CamOffset off;
	const CamOffset *offp = (const CamOffset *)(uintptr_t)0x800544e8;	/* zero block */

	cam_saved_eye.vx = 0;
	cam_saved_eye.vy = 0x2f0;
	cam_saved_eye.vz = 4000;
	cam_saved_target.vx = 0;
	cam_saved_target.vy = 0x2f0;
	cam_saved_target.vz = 0;
	camera_reset_default();
	if (stage_id == STAGE_SPECIAL &&
	    (is_special_dancer(player_slot(0)) ||
	     ((u32)(scene_kind - 3) < 2u && CH_PTR(player_slot(0), s8, CH_KIND) == -1))) {
		off.flags = 4;	/* v[] left uninitialised in the original; unused with flags & 3 == 0 */
		offp = &off;
	}
#ifndef BUST_NTSC_U
	camera_path_update((const u16 *)(uintptr_t)stage_index_ptr[0], 0xfa, offp);
#else
	camera_path_update((const u16 *)(uintptr_t)stage_index_ptr[0], 0x12c, offp);	/* NTSC: PAL 0xfa */
#endif
	cam_smooth_score = 0;
	cam_side = -1;
	cam_shake = 0;
	cam_gate_prev = 0;
	cam_intro = 0;
}
