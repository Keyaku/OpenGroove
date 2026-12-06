/* camdir.c — the battle camera director; see camdir.h and decomp/a_800156c4_camera.c. */
#include "camdir.h"

#include <math.h>
#include <string.h>

#include "../script/content.h"
#include "../util/math.h"
#include "region.h"

#define CUT_ROWS_ADDR 0x80051590u
enum { CUT_ROW_SIZE = 194 };
#define SIN_ADDR 0x80051cc8u
#define TL_ADDR 0x80051b00u
#define NEUTRAL_EYE_ADDR 0x80051ae0u
#define NEUTRAL_TARGET_ADDR 0x80051af0u

static s32 sin_at(bust_camdir const *const c, u32 const a) { return c->sin_table[a & 0xfff]; }
static s32 cos_at(bust_camdir const *const c, u32 const a) { return c->sin_table[(a & 0xfff) + 0x400]; }

/* vec_lerp32: out = (a * wa + b * wb) >> 12 per component. */
static void lerp3(s32 const a[3], s32 const b[3], s32 const wa, s32 const wb, s32 out[3])
{
	/* the GTE: lwc2 loads each word into a 16-bit IR, GPF then GPL (sf = 1) floor each product, IR clamps the sum */
	for (int i = 0; i < 3; i++) {
		s32 const m = ((s32)(s16)a[i] * wa >> 12) + ((s32)(s16)b[i] * wb >> 12);
		out[i] = m < -0x8000 ? -0x8000 : m > 0x7fff ? 0x7fff : m;
	}
}

/* vec_normalize16 (0x8004a740): a unit vector scaled to 4096 through the GTE; the zero vector stays zero. */
static void normalize16(s16 const in[3], s16 out[3]) { bust_vector_normal_s(in, out); }

/* The sections are raw little-endian bytes. */
static u32 sec_count(u8 const *const s) { return rd16(s); }

bool bust_camdir_load(bust_camdir *const c, bust_exe const *const exe)
{
	memset(c, 0, sizeof(*c));
	if (!exe || !bust_exe_has(exe, SIN_ADDR, 2 * BUST_CAM_SIN_ENTRIES)) {
		return false;
	}
	for (int i = 0; i < BUST_CAM_SIN_ENTRIES; i++) {
		c->sin_table[i] = bust_exe_s16(exe, SIN_ADDR + 2u * (u32)i);
	}
	for (int i = 0; i < BUST_CAM_TL_ENTRIES; i++) {
		c->tl_tab[i] = bust_exe_u16(exe, TL_ADDR + 2u * (u32)i);
	}
	c->cut_row_count = 7;
	for (int r = 0; r < c->cut_row_count && r < BUST_CAM_MAX_CUT_ROWS; r++) {
		for (int k = 0; k < CUT_ROW_SIZE; k++) {
			c->cut_rows[r][k] = bust_exe_u8(exe, CUT_ROWS_ADDR + (u32)(r * CUT_ROW_SIZE + k));
		}
	}
	for (int i = 0; i < 3; i++) {
		c->neutral_eye[i] = (s32)bust_exe_u32(exe, NEUTRAL_EYE_ADDR + 4u * (u32)i);
		c->neutral_target[i] = (s32)bust_exe_u32(exe, NEUTRAL_TARGET_ADDR + 4u * (u32)i);
	}
	return true;
}

/* ── camera_path_fetch (0x80016f14) ─────────────────────────────────────────── */

void bust_camdir_path_fetch(bust_camdir *const c, u8 const *const sec, int const idx)
{
	u32 flags = rd16(sec + 2);
	u32 const mode = flags >> 14;
	c->gte_h = (int)(flags & 0xfff);
	if (c->gte_h == 0) {
		c->gte_h = 0x180;
	}
	u8 const *p;
	if ((mode & 1) == 0) {
		for (int i = 0; i < 3; i++) {
			c->target[i] = (s16)rd16(sec + 4 + 2 * i);
		}
		p = sec + 10;
	} else {
		p = sec + 4;
	}
	switch (mode) {
	case 0:
		p += idx * 6;
		for (int i = 0; i < 3; i++) {
			c->eye[i] = (s16)rd16(p + 2 * i);
		}
		c->roll = 0;
		break;
	case 1:
		p += idx * 12;
		for (int i = 0; i < 3; i++) {
			c->eye[i] = (s16)rd16(p + 2 * i); c->target[i] = (s16)rd16(p + 6 + 2 * i);
		}
		c->roll = 0;
		break;
	case 2:
		p += idx * 8;
		for (int i = 0; i < 3; i++) {
			c->eye[i] = (s16)rd16(p + 2 * i);
		}
		c->roll = (s16)rd16(p + 6);
		break;
	default:
		p += idx * 14;
		for (int i = 0; i < 3; i++) {
			c->eye[i] = (s16)rd16(p + 2 * i); c->target[i] = (s16)rd16(p + 6 + 2 * i);
		}
		c->roll = (s16)rd16(p + 12);
		break;
	}
}

/* Records idx and idx + 1 interpolated by `frac` (1/0x1000 towards idx + 1); the roll only for the path player. */
static void path_sample(bust_camdir *const c, u8 const *const sec, int const idx, s32 const frac, bool const lerp_roll)
{
	bust_camdir_path_fetch(c, sec, idx);
	if (frac == 0) {
		return;
	}
	s32 eye0[3], tgt0[3], roll0 = c->roll;
	memcpy(eye0, c->eye, sizeof(eye0));
	memcpy(tgt0, c->target, sizeof(tgt0));
	bust_camdir_path_fetch(c, sec, idx + 1);
	lerp3(eye0, c->eye, 0x1000 - frac, frac, c->eye);
	lerp3(tgt0, c->target, 0x1000 - frac, frac, c->target);
	if (lerp_roll) {
		c->roll = (s32)(((s64)roll0 * (0x1000 - frac) + (s64)c->roll * frac) >> 12);
	}
}

/* ── camera_path_update (0x800170c8) ────────────────────────────────────────── */

void bust_camdir_path_start(bust_camdir *const c, u8 const *const section, s32 const duration, bust_cam_offset const *const off)
{
	c->mode = BUST_CAM_PATH;
	c->phase = 0;
	if (duration < 1) {
		c->rate = BUST_BY_REGION((duration * -6) / 5, -duration);   /* NTSC-U: no 6/5 (0x8001705c) */
	} else {
		c->rate = (s32)((sec_count(section) << 12) / (u32)duration);
	}
	for (int i = 0; i < 3; i++) {
		c->off[i] = off->v[i];
	}
	c->flags = off->flags;
	c->section = section;
}

void bust_camdir_path_update(bust_camdir *const c, s32 const dt)
{
	if (c->section) {
		u8 const *const sec = c->section;
		u32 const frac = c->phase & 0xfff, idx = c->phase >> 12, count = sec_count(sec);
		if (frac == 0 || count - 1 <= idx) {
			bust_camdir_path_fetch(c, sec, (int)idx);
		} else {
			path_sample(c, sec, (int)idx, (s32)frac, true);
		}
		c->phase += (u32)(c->rate * dt);
		if (count <= (c->phase >> 12)) {
			c->mode = BUST_CAM_IDLE;
			c->section = NULL;
		}
	}
	if (c->flags) {
		if (c->flags & 4) {
			c->eye[0] = -c->eye[0]; c->target[0] = -c->target[0];
		}
		if ((c->flags & 3) == 1) {
			for (int i = 0; i < 3; i++) {
				c->eye[i] += c->off[i]; c->target[i] += c->off[i];
			}
		} else if ((c->flags & 3) == 2) {
			for (int i = 0; i < 3; i++) {
				c->eye[i] += c->off[i];
			}
			c->target[0] += c->off[0];
			c->target[2] += c->off[2];
			c->target[1] += c->off[1] + c->extra_y;
		}
	}
}

void bust_camdir_dancer_traits(bust_camdir_dancer *d)
{
	bust_char_def const *const cd = bust_content_character_id(d->kind);
	d->couple = cd && cd->couple.on;
	d->special = cd && cd->special.on;
	d->result_clip = cd ? cd->result_shot.clip : -1;
	d->result_swap = cd ? cd->result_shot.swap : 0;
}

/* ── dancer helpers ─────────────────────────────────────────────────────────── */

static bool special_dancer(bust_camdir_dancer const *d) { return d->special && d->giant_slot; }

/* camera_focus_point (0x80016ba0). */
static void focus_point(bust_camdir_dancer const *d, s32 out[4])
{
	if (d->couple) {
		for (int i = 0; i < 3; i++) {
			out[i] = (d->root[i] + d->partner_root[i]) >> 1;
		}
		out[3] = 0;
		return;
	}
	for (int i = 0; i < 4; i++) {
		out[i] = d->root[i];
	}
}

/* ── camera_follow_update (0x8001746c) ──────────────────────────────────────── */

void bust_camdir_follow_start(bust_camdir *const c, int const state, int const side)
{
	c->mode = BUST_CAM_FOLLOW;
	c->follow_t = 0;
	c->follow_state = state;
	if (state == 1) {
		memcpy(c->eye, c->def_eye, sizeof(c->eye));
		memcpy(c->target, c->def_target, sizeof(c->target));
	}
	c->side = side;
}

void bust_camdir_follow_update(bust_camdir *const c, bust_camdir_env const *const env)
{
	if (c->follow_t + env->dt >= 0) {
		c->follow_t += env->dt;
	}
	bust_camdir_dancer const *const p0 = &env->dancer[0], *const p1 = &env->dancer[1];
	if (c->follow_state == 1) {
		s32 d = env->score[1] - env->score[0];
		if (env->rest_on) {
			/* the port's: both small dancers from above (the generic shot below is level with the ground, among the buildings) */
			/* it swings round the dancers' middle toward the leader's side, by the score's lead up to 0x3000 (an eighth of a
			 * turn there): both stay in view, the leader the nearer */
			if (d < -0x3000) {
				d = -0x3000;
			} else if (d > 0x3000) {
				d = 0x3000;
			}
			u32 const turn = (u32)((d < 0 ? -d : d) * 0x200 / 0x3000);
			s32 const back = env->rest_eye[2] - env->rest_target[2], sx = (back * sin_at(c, turn)) >> 12;
			s32 eye[3], tgt[3];
			memcpy(tgt, env->rest_target, sizeof tgt);
			eye[0] = tgt[0] + (d < 0 ? -sx : sx);
			eye[1] = env->rest_eye[1];
			eye[2] = tgt[2] + ((back * cos_at(c, turn)) >> 12);
			c->roll = 0;
			for (int i = 0; i < 3; i++) {
				c->eye[i] += (eye[i] - c->eye[i]) >> 3;
				c->target[i] += (tgt[i] - c->target[i]) >> 3;
			}
		} else if (env->special_stage && (special_dancer(p0) || special_dancer(p1))) {
			u8 const *const sec = env->stage_path ? env->stage_path(env->user, 1) : NULL;
			if (sec) {
				if (d < -0x1000) {
					d = -0x1000;
				} else if (d > 0x1000) {
					d = 0x1000;
				}
				d -= c->smooth_score;
				c->smooth_score += d / 8;
				s32 const sh = special_dancer(p0) ? -c->smooth_score : c->smooth_score;
				u32 const pos = (sec_count(sec) - 1) * (u32)(sh + 0x1000);
				path_sample(c, sec, (int)(pos >> 13), (s32)((pos >> 1) & 0xfff), false);
				if (special_dancer(p0)) {
					c->eye[0] = -c->eye[0]; c->target[0] = -c->target[0];
				}
			}
		} else {
			if (d < -0x3000) {
				d = -0x3000;
			} else if (d > 0x3000) {
				d = 0x3000;
			}
			s32 const a = d < 0 ? -d : d;
			if (a < 0x1001) {
				u32 const u = (u32)(a / 5) & 0xfff;
				c->def_eye[0] = ((sin_at(c, u) * 0x4b0) / 0x1000) * -4;
				c->def_eye[1] = ((0x1000 - cos_at(c, u)) / 16 + 0xbc) * 4;
				c->def_eye[2] = ((cos_at(c, (u32)(a / 7) & 0xfff) * 1000) / 0x1000) << 2;
				c->def_target[0] = 0; c->def_target[1] = 0x2f0; c->def_target[2] = 0;
			} else if (a < 0x2001) {
				s32 const b = a - 0x1000;
				c->def_eye[0] = (sin_at(c, (u32)(b / 5) & 0xfff) / 8 - 0x475) * 4;
				c->def_eye[1] = (sin_at(c, (u32)(b / 6) & 0xfff) / 32 + 0x16c) * 4;
				c->def_eye[2] = 0x9bc;
				c->def_target[0] = -(b >> 4); c->def_target[1] = 0x2f0; c->def_target[2] = 0;
			} else if (a < 0x3001) {
				s32 const b = a - 0x2000;
				s32 const s = sin_at(c, (u32)(b / 5) & 0xfff);
				bust_camdir_dancer const *const who = d < 1 ? p0 : p1;
				s32 const tx = d < 1 ? who->cam_x : -who->cam_x;
				s32 const ty = who->aim_y;
				c->def_eye[0] = ((s16)(s / 12) - 0x28f) * 4;
				c->def_eye[1] = (0x1da - (s16)(s / 10)) * 4;
				c->def_eye[2] = 0x9bc;
				c->def_target[0] = (tx * b + (0x1000 - b) * -0x100) >> 12;
				c->def_target[2] = 0;
				c->def_target[1] = (((b >> 4) + 0x2f0) * (0x1000 - b) + ty * b) >> 12;
			}
			if (0 < d) {
				c->def_eye[0] = -c->def_eye[0]; c->def_target[0] = -c->def_target[0];
			}
			if ((env->flags[0] & 0x88) || (env->flags[1] & 0x88)) {
				c->def_eye[0] = 0; c->def_eye[1] = 0x2f0; c->def_eye[2] = 4000;
				c->def_target[0] = 0; c->def_target[1] = 0x2f0; c->def_target[2] = 0;
			}
			c->roll = 0;
			for (int i = 0; i < 3; i++) {
				c->eye[i] += (c->def_eye[i] - c->eye[i]) >> 3;
				c->target[i] += (c->def_target[i] - c->target[i]) >> 3;
			}
		}
		if (c->shake > 0) {
			s32 const amp = c->shake;
			s32 const dx = (sin_at(c, (u32)(amp * 0x1e1)) * amp) / 0xc00;
			s32 const dy = (sin_at(c, (u32)(amp * 0x14d)) * amp) / 0x600;
			s32 dz = sin_at(c, (u32)(amp * 0xf9)) * amp;
			c->eye[0] += dx; c->target[0] += dx;
			c->eye[1] += dy; c->target[1] += dy;
			c->shake = amp - env->dt;
			dz /= 0xc00;
			c->eye[2] += dz; c->target[2] += dz;
		}
	} else if (c->follow_state == 2) {
		s32 t = c->follow_t << 4, tmp[4];
		if (t > 0x800) {
			t = 0x800;
		}
		c->eye[0] = c->side == 0 ? -0x140 : 0x140;
		c->eye[1] = 0x2f0;
		c->eye[2] = 4000;
		focus_point(&env->dancer[c->side == 1 ? 1 : 0], tmp);
		lerp3(c->eye, tmp, 0x1000 - t, t, c->eye);
		memcpy(c->target, tmp, sizeof(c->target));
	}
}

void bust_camdir_beat_timeline(bust_camdir *const c, s32 beat16)
{
	if (beat16 < 16 * 4) {
		beat16 = 16 * 23;   /* no usable tempo: about 130 beats a minute at 50 ticks a second */
	}
	for (int i = 0; i < BUST_CAM_TL_ENTRIES; i++) {
		s64 const t = ((s64)beat16 * 4 + (s64)beat16 * i / 4) / 16;   /* four beats in, then a quarter beat a step */
		c->tl_tab[i] = (u16)(t > 0xffff ? 0xffff : t);
	}
}

/* ── camera_path_drive (0x80017f80): a row of the EXE cut table ─────────────── */

void bust_camdir_table_start(bust_camdir *const c, int const row_plus1, int const side)
{
	c->mode = BUST_CAM_TABLE;
	c->row = (u32)(row_plus1 - 1);
	c->first = 1;
	c->step = 0;
	c->step_left = 0;
	c->vel[0] = c->vel[1] = c->vel[2] = 0;
	c->side = side;
}

static void table_update(bust_camdir *const c, bust_camdir_env const *const env)
{
	if (c->row >= (u32)c->cut_row_count) {
		return;
	}
	u8 const *const row = c->cut_rows[c->row];
	u32 const count = rd16(row);
	c->step_left -= env->dt;
	if (c->step_left < 1) {
		c->step++;
		if ((s32)count <= c->step) {
			c->step = 0;
		}
		c->step_left = rd16(row + 2 + 12 * (u32)c->step);
		c->step_len = c->step_left;
	}
	u8 const *const st = row + 2 + 12 * (u32)c->step;
	s32 const pos[3] = { (s16)rd16(st + 4), (s16)rd16(st + 6), (s16)rd16(st + 8) };
	if (c->first == 0) {
		s16 diff[3], dir[3];
		for (int i = 0; i < 3; i++) {
			diff[i] = (s16)((pos[i] - (s16)c->eye[i]) + (s16)c->vel[i] * -8);
		}
		normalize16(diff, dir);
		for (int i = 0; i < 3; i++) {
			c->vel[i] += dir[i] >> 8; c->eye[i] += c->vel[i];
		}
		s32 const droll = ((s32)((rd16(st + 2) - (u32)c->roll) << 20)) >> 20;   /* sign-extended 12 bits */
		if (c->step_len > 0) {
			c->roll += ((droll / 16) * (c->step_len - c->step_left)) / c->step_len;
		}
	} else {
		for (int i = 0; i < 3; i++) {
			c->eye[i] = pos[i];
		}
		c->first = 0;
		c->roll = rd16(st + 2);
	}
	s32 focus[4];
	focus_point(&env->dancer[c->side != 1 ? 0 : 1], focus);
	memcpy(c->target, focus, sizeof(c->target));
}

/* ── camera_blend_update (0x80018348) ───────────────────────────────────────── */

void bust_camdir_blend_start(bust_camdir *const c, s32 const duration, s32 const to_eye[3], s32 const to_target[3])
{
	c->mode = BUST_CAM_BLEND;
	c->blend_t = 0;
	memcpy(c->blend_from_eye, c->eye, sizeof(c->eye));
	memcpy(c->blend_from_tgt, c->target, sizeof(c->target));
	memcpy(c->blend_to_eye, to_eye, sizeof(c->eye));
	memcpy(c->blend_to_tgt, to_target, sizeof(c->target));
	c->blend_len = duration;
}

static void blend_update(bust_camdir *const c, s32 const dt)
{
	c->blend_t += dt;
	if (c->blend_len <= c->blend_t) {
		c->blend_t = c->blend_len;
		c->mode = BUST_CAM_IDLE;
	}
	s32 const w = (s32)(((s64)c->blend_t << 12) / c->blend_len);
	lerp3(c->blend_to_eye, c->blend_from_eye, w, 0x1000 - w, c->eye);
	lerp3(c->blend_to_tgt, c->blend_from_tgt, w, 0x1000 - w, c->target);
}

/* camera_reset_default (0x800184f4). */
void bust_camdir_reset_default(bust_camdir *const c)
{
	c->mode = BUST_CAM_IDLE;
	c->section = NULL;
	c->follow_state = 0;
	c->row = 0xffffffffu;
	memcpy(c->eye, c->saved_eye, sizeof(c->eye));
	memcpy(c->target, c->saved_target, sizeof(c->target));
	c->roll = 0;
}

static bust_cam_offset const zero_offset;

/* camera_init (0x8001980c). */
void bust_camdir_start(bust_camdir *const c, bust_camdir_env const *const env)
{
	c->saved_eye[0] = 0; c->saved_eye[1] = 0x2f0; c->saved_eye[2] = 4000;
	c->saved_target[0] = 0; c->saved_target[1] = 0x2f0; c->saved_target[2] = 0;
	bust_camdir_reset_default(c);
	bust_cam_offset off = zero_offset;
	bust_cam_offset const *offp = &zero_offset;
	if (env->special_stage &&
	    (special_dancer(&env->dancer[0]) || ((env->scene_kind - 3) >= 0 && (env->scene_kind - 3) < 2 && env->dancer[0].kind == -1))) {
		off.flags = 4;
		offp = &off;
	}
	u8 const *const sec = env->stage_path ? env->stage_path(env->user, 0) : NULL;
	if (sec) {
		bust_camdir_path_start(c, sec, BUST_BY_REGION(0xfa, 0x12c), offp);   /* 250 / 300 ticks: 5 s */
	}
	c->smooth_score = 0;
	c->side = -1;
	c->shake = 0;
	c->gate_prev = 0;
	c->intro = 0;
}

/* director_intro: the blend to the start pose. */
static void director_intro(bust_camdir *const c, bust_camdir_env const *const env)
{
	c->intro = 1;
	s32 eye[3], tgt[3];
	if (env->rest_on) {
		memcpy(eye, env->rest_eye, sizeof eye);
		memcpy(tgt, env->rest_target, sizeof tgt);
		bust_camdir_blend_start(c, 0x1e, eye, tgt);
		return;
	}
	if (env->special_stage) {
		if (special_dancer(&env->dancer[0]) || special_dancer(&env->dancer[1])) {
			s32 keep_eye[3], keep_tgt[3];
			memcpy(keep_eye, c->eye, sizeof(keep_eye));
			memcpy(keep_tgt, c->target, sizeof(keep_tgt));
			u8 const *const sec = env->stage_path ? env->stage_path(env->user, 1) : NULL;
			if (sec) {
				bust_camdir_path_fetch(c, sec, (int)(sec_count(sec) >> 1));
				if (special_dancer(&env->dancer[0])) {
					c->eye[0] = -c->eye[0]; c->target[0] = -c->target[0];
				}
				c->roll = 0;
				memcpy(eye, c->eye, sizeof(eye));
				memcpy(tgt, c->target, sizeof(tgt));
				memcpy(c->eye, keep_eye, sizeof(keep_eye));
				memcpy(c->target, keep_tgt, sizeof(keep_tgt));
				bust_camdir_blend_start(c, 0x1e, eye, tgt);
				return;
			}
		}
		if ((env->scene_kind - 3) >= 0 && (env->scene_kind - 3) < 2) {
			eye[0] = -0x754; eye[1] = 0x5d7; eye[2] = -0x1a5;
			tgt[0] = -0xd; tgt[1] = -0x20c; tgt[2] = -0xd7d;
			if (env->active_player != 0) {
				eye[0] = 0x754; tgt[0] = 0xd;
			}
			bust_camdir_blend_start(c, 0x1e, eye, tgt);
			return;
		}
	}
	bust_camdir_blend_start(c, 0x1e, c->neutral_eye, c->neutral_target);
}

/* camera_script_start with the offset block of a dancer's focus point. */
static void script_start(bust_camdir *const c, u8 const *const path, s32 const duration, bust_cam_offset const *const off)
{
	if (path) {
		bust_camdir_path_start(c, path, duration, off);
	}
}

static bool presentation(bust_camdir_env const *const env) { return env->scene_kind - 3 >= 0 && env->scene_kind - 3 < 2; }

/* ── camera_director (0x80018634) ───────────────────────────────────────────── */

void bust_camdir_frame(bust_camdir *const c, bust_camdir_env const *const env)
{
	if (c->intro == 0 && c->mode == BUST_CAM_IDLE) {
		director_intro(c, env);
	}
	if (c->intro == 1 && c->mode == BUST_CAM_IDLE) {
		c->intro = 2;
		memcpy(c->saved_eye, c->eye, sizeof(c->eye));
		memcpy(c->saved_target, c->target, sizeof(c->target));
		if (!presentation(env)) {
			memcpy(c->def_eye, c->eye, sizeof(c->eye));
			memcpy(c->def_target, c->target, sizeof(c->target));
			bust_camdir_follow_start(c, 1, -1);
		}
	}
	if (!presentation(env)) {
		u32 const gate = env->beat_gate;
		u32 const lvl = (gate >> 2) & 3, prev_lvl = (c->gate_prev >> 2) & 3;
		bool const special_stage = env->special_stage;
		if (prev_lvl != lvl) {
			s32 const duration = env->beat_t16 - env->beat_t0;
			if (lvl == 0) {
				bust_camdir_follow_start(c, 1, -1);
			} else {
				int const player = lvl == 1 ? 0 : 1;
				bust_camdir_dancer const *const ch = &env->dancer[player];
				bust_cam_offset off;
				s32 fp[4];
				focus_point(ch, fp);
				memcpy(off.v, fp, sizeof(off.v));
				/* stage 11: only the flagged dancer's offset takes the aim height (0x80018c6c; the real game's cut offsets) */
				if ((!special_stage || ch->giant_slot) && c->mode == BUST_CAM_FOLLOW) {
					off.v[1] = ch->aim_y;
				}
				u8 const *path;
				if (special_stage) {
					if (special_dancer(ch)) {
						off.flags = 1;
						path = env->stage_path ? env->stage_path(env->user, 2 + (env->rand(env->user) % 5)) : NULL;
					} else {
						off.flags = player == 0 ? 1 : 5;
						path = env->stage_path ? env->stage_path(env->user, 7 + (env->rand(env->user) % 5)) : NULL;
					}
				} else {
					off.flags = player == 0 ? 1 : 5;
					path = env->cut_path ? env->cut_path(env->user, 13 + (env->rand(env->user) % 8)) : NULL;
				}
				script_start(c, path, duration, &off);
			}
		}
		if ((gate & 0x100) && !(c->gate_prev & 0x100)) {
			/* the result shot: the winner is framed (the follow radius pull-back is the dancers' business) */
			c->who = (env->flags[0] & 0x200) ? 0 : (env->flags[1] & 0x200) ? 1 : -1;
			if (c->who < 0) {
				bust_camdir_reset_default(c);
			} else {
				bust_camdir_dancer const *const ch = &env->dancer[c->who], *const other = &env->dancer[c->who ^ 1];
				bust_cam_offset off;
				u8 const *path;
				s32 fp[4];
				if (!ch->flag5 || other->flag5) {
					bool swap_far = false, swap_both = false;
					focus_point(ch, fp);
					memcpy(off.v, fp, sizeof(off.v));
					/* the port's: a giant that wins (the original's is the CPU's, never framed) is framed as a dancer of its size */
					if (!special_stage || special_dancer(ch)) {
						off.v[1] = ch->aim_y;
					}
					off.flags = 2;
					c->extra_y = 0;
					u32 sel = (u32)(env->rand(env->user) % 3);
					if (!special_stage) {
						bool const shot = ch->result_clip >= 0 && ch->clip == ch->result_clip;   /* the dancer's result_shot */
						if (shot && ch->result_swap == 2) {
							swap_far = swap_both = true;
							sel = (u32)(env->rand(env->user) & 1);
						} else if (shot && ch->result_swap == 1) {
							swap_far = true;
							sel = (u32)(env->rand(env->user) & 1) << 1;
						} else if (shot) {
							sel = (u32)(env->rand(env->user) & 1) << 1;
						}
						if (env->clip_root && (swap_far || swap_both)) {
							s32 end[3], start[3];
							env->clip_root(env->user, c->who, 1, end);
							if (swap_far) {
								c->extra_y = end[1] - ch->aim_y;
							}
							if (swap_both) {
								env->clip_root(env->user, c->who, 0, start);
								off.v[0] += end[0] - start[0];
								off.v[2] += end[2] - start[2];
							}
						}
					}
					path = env->cut_path ? env->cut_path(env->user, (int)sel) : NULL;
				} else {
					focus_point(other, fp);
					memcpy(off.v, fp, sizeof(off.v));
					if (!special_stage || special_dancer(other)) {
						off.v[1] = other->aim_y;
					}
					off.flags = 1;
					path = env->cut_path ? env->cut_path(env->user, 3 + (env->rand(env->user) % 3)) : NULL;
				}
				script_start(c, path, -0x800, &off);
			}
		}
		if (gate & 0x200) {
			if (!(c->gate_prev & 0x200)) {
				c->tl_idx = 0;
				c->tl_last_pick = -1;
				c->tl_wait_start = 0;
				c->tl_free_cam = (env->rand(env->user) & 3) == 0;
				c->tl_wait_zero = 0;
			} else {
				u32 const prev_idx = c->tl_idx;
				if (c->tl_wait_start == 0) {
					if (env->music_clock < 0x5d) {
						c->tl_wait_start = 1;
					}
				} else {
					bool search = true;
					if (prev_idx == 0 && c->who != 0) {
						if (c->tl_wait_zero == 0) {
							if (env->music_clock > 0x5c) {
								c->tl_wait_zero = 1;
							}
							search = false;
						} else {
							c->tl_wait_zero = 0;
							c->tl_idx = (u16)(c->tl_idx + 1);
						}
					} else if (c->tl_wait_zero != 0) {
						c->tl_wait_zero = 0;
						c->tl_idx = (u16)(c->tl_idx + 1);
					}
					if (search) {
						for (;;) {
							if (env->music_clock < (s32)c->tl_tab[c->tl_idx]) {
								break;
							}
							if (c->tl_idx >= 0x81) {
								break;
							}
							c->tl_idx = (u16)(c->tl_idx + 1);
						}
					}
				}
				bool done_orbit = false;
				if (c->tl_free_cam && c->who >= 0) {
					u32 const idx = c->tl_idx;
					if ((prev_idx != idx && idx - 0x71 < 0x10) || idx - 0x7d < 4) {
						/* a random orbit around the soloist at a random height */
						bust_camdir_dancer const *const ch = &env->dancer[c->who];
						bust_camdir_reset_default(c);
						s32 const rx = (env->rand(env->user) & 0x3ff) - 0x200;
						s32 const ry = (s16)env->rand(env->user);
						u32 const dist = special_stage ? (u32)((env->rand(env->user) & 0x1ff) + 500) : (u32)((env->rand(env->user) & 0xfff) + 1000);
						s32 y;
						switch (env->rand(env->user) % 3) {
						case 0: y = ch->floor_y + ch->aim_y; break;
						case 1: y = ch->head_y[0]; break;
						default: y = ch->head_y[1]; break;
						}
						/* RotMatrix (0x8001dfac) of { rx, ry, 0 } applied to the s16 vector (0, 0, dist) (0x8004af80, the GTE's
						 * shift by 12): column 2 of the matrix times dist */
						s16 rot[3] = { (s16)rx, (s16)ry, 0 }, m[3][3];
						bust_rot_matrix_gte(rot, m);
						s32 const vx = (s16)((m[0][2] * (s32)(s16)dist) >> 12);
						s32 const vy = (s16)((m[1][2] * (s32)(s16)dist) >> 12);
						s32 const vz = (s16)((m[2][2] * (s32)(s16)dist) >> 12);
						s32 fp[4];
						focus_point(ch, fp);
						c->target[0] = fp[0]; c->target[1] = y; c->target[2] = fp[2];
						c->eye[0] = c->target[0] + vx;
						c->eye[1] = y + vy;
						c->eye[2] = c->target[2] + vz;
						done_orbit = true;
					}
				}
				if (!done_orbit && prev_idx != c->tl_idx && ((c->tl_idx - 1u) & 0x1f) == 0 && c->who >= 0) {
					bust_camdir_dancer const *const ch = &env->dancer[c->who];
					bust_cam_offset off;
					s32 fp[4];
					focus_point(ch, fp);
					memcpy(off.v, fp, sizeof(off.v));
					if (c->tl_last_pick < 0 && !special_stage) {
						off.v[1] = ch->aim_y;
					}
					off.flags = 1;
					if (c->tl_idx < 0x81) {
						s32 const dur = (s32)c->tl_tab[c->tl_idx + 0x1f] - (s32)c->tl_tab[c->tl_idx - 1];
						u32 pick;
						if (c->tl_last_pick < 0) {
							pick = (u32)(env->rand(env->user) % (special_stage ? 5 : 7));
						} else {
							pick = (u32)(env->rand(env->user) % (special_stage ? 4 : 6));
							if ((u32)c->tl_last_pick <= pick) {
								pick++;
							}
						}
						u8 const *path;
						if (special_stage) {
							if (c->who != 0) {
								off.flags = 5;
							}
							path = env->stage_path ? env->stage_path(env->user, 12 + (int)pick) : NULL;
						} else {
							path = env->cut_path ? env->cut_path(env->user, 6 + (int)pick) : NULL;
						}
						script_start(c, path, dur, &off);
						c->tl_last_pick = (s8)pick;
					} else {
						script_start(c, env->cut_path ? env->cut_path(env->user, 10) : NULL, -0x800, &off);
					}
				}
			}
		}
		c->gate_prev = gate;
	}
	if (c->mode == BUST_CAM_FOLLOW) {
		bust_camdir_follow_update(c, env);
	} else if (c->mode == BUST_CAM_PATH) {
		bust_camdir_path_update(c, env->dt);
	} else if (c->mode == BUST_CAM_TABLE) {
		table_update(c, env);
	} else if (c->mode == BUST_CAM_BLEND) {
		blend_update(c, env->dt);
	}
}
