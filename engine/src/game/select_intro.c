#include "select_intro.h"

#include "../util/math.h"
#include "intro_math.h"
#include "region.h"

void bust_sel_intro_init(bust_sel_intro *const s, u32 const seed)
{
	/* The init `0x8009ce2c` copies the eight words at 0x800a55ac to 0x801ca818: 0x200, -8, (0, -184), (326, -184), (184, 256). */
	*s = (bust_sel_intro){ 0 };
	bust_rng_seed(&s->rng, seed);
	s->band_w = (s16)bust_lay_i("select_intro.band", 0);   /* scripts/data/layout [select_intro] */
	/* NTSC-U's words (0x800a5334): 0x200, 0, (0, -175), (326, -175), (184, 240); its y values + 8 (240 lines, centred) */
	s16 const *const st = bust_layv("select_intro.start");
	s->list_x[0] = st[0]; s->list_y[0] = st[1];
	s->list_x[1] = st[2]; s->list_y[1] = st[3];
	s->centre_x = st[4];  s->centre_y = st[5];
	s->amp = (s16)bust_lay_i("select_intro.amp", 0);
	s->dir = bust_intro_dir(bust_rand(&s->rng));
	s->noise = 1;
	s->tv_angle[0] = s->tv_angle[1] = 0x400;   /* 0x801ca850 is at 0x400 when the intro has faded in */
	s->tv_draw_angle[0] = s->tv_draw_angle[1] = 0x400;
	s->curtain[1] = BUST_SEL_BODY_H;   /* the second side is shut in the 1P select (0x801ca84e = 223 on the real game) */
}

static s32 next_rand(bust_sel_intro *const s) { return s->rand ? s->rand(s->rand_user) : bust_rand(&s->rng); }


/* The decaying shake of `0x8009e4a0` / `0x8009e858`: true when its amplitude has reached 0. */
static bool shake_step(bust_sel_intro *const s, int const dt)
{
	bool done = false;
	s->phase = (s16)(s->phase + dt * 0x400);
	if (s->phase > 0xfff) {
		s->phase = 0;
		s->dir = bust_intro_dir(next_rand(s));
		s->amp = (s16)(s->amp - 4);
		if (s->amp <= 0) {
			s->amp = 0; s->phase = 0; done = true;
		}
	}
	s32 a = s->amp, sp = bust_sin(s->phase);
	s->shake_x = (s16)(s8)((u32)(bust_sin(s->dir) * sp * a) >> 24);
	s->sway_phase = (s16)(s->sway_phase + dt * 0x200);
	s->shake_y = (s16)(s8)((u32)(bust_cos(s->dir) * sp * a) >> 24);
	if (s->sway_phase > 0x7ff) {
		s->sway_phase = 0;
	}
	s32 const sw = bust_sin(s->sway_phase);
	s->sway[0] = (s16)((u32)(sw * a) >> 11);
	s->sway[1] = bust_fx12(bust_sin(s->sway_phase + 0x800) * a);
	s->sway[2] = bust_fx12(sw * a);
	return done;
}

void bust_sel_intro_step(bust_sel_intro *const s, int const dt)
{
	/* The per-frame wrapper `0x8009d314`: the noise palette toggles every frame, the exit fade runs once the screen is being
	 * left (0x801ca838 += 0x20 dt * 0x801ca870, to 0x400), then the sub-state. */
	s->noise ^= 1;
	if (s->leaving) {
		s->exit_fade = (s16)(s->exit_fade + dt * 0x20);
		if (s->exit_fade >= 0x400) {
			s->exit_fade = 0x400;
		}
	}
	s32 const r = next_rand(s);
	s->noise_u = (r & 127) & 0xfe;
	s->noise_v = next_rand(s) & 127;
	s->draw_sub = s->sub;
	switch (s->sub) {
	case 0:   /* 0x8009d4ec */
		s->fade = (s16)(s->fade + dt * 0x20);
		if (s->fade > 0x3ff) {
			s->fade = 0x400; s->sub = 1;
		}
		break;
	case 1:   /* 0x8009d7c0 */
		s->phase = (s16)(s->phase + dt * 0x30);
		if (s->phase > 0x3ff) {
			s->phase = 0x400;
		}
		s->band_w = bust_fx12(s->band_w * 0x1000 - bust_sin(s->phase) * dt * 0x30);
		if (s->band_w <= 0) {
			s->band_w = 0; s->phase = 0; s->sub = 2;
		}
		break;
	case 2: { /* 0x8009dcc4 */
		s->phase = (s16)(s->phase + dt * 0x30);
		if (s->phase > 0x3ff) {
			s->phase = 0x400;
		}
		s32 const k = bust_sin(s->phase) * dt * 0x30;
		s->centre_y = bust_fx12(s->centre_y * 0x1000 - k);
		s->list_y[1] = bust_fx12(s->list_y[0] * 0x1000 + k);
		if (s->list_y[1] >= BUST_SEL_TOP) {
			s->list_y[1] = BUST_SEL_TOP; s->centre_y = BUST_SEL_TOP; s->phase = 0; s->sub = 3;
		}
		s->list_y[0] = s->list_y[1];
		break;
	}
	case 3:   /* 0x8009e4a0 */
		if (shake_step(s, dt)) {
			s->sub = BUST_SEL_INTRO_DONE;
		}
		break;
	default:
		break;
	}
}

void bust_sel_confirm(bust_sel_intro *const s)
{
	s->amp = (s16)bust_lay_i("select_intro.amp", 0);
	s->dir = bust_intro_dir(next_rand(s));
	s->phase = 0;
	s->sway_phase = 0;
	s->view[0] = 1;
	if (s->curtain[1] < BUST_SEL_BODY_H) {
		s->view[1] = 1;
	}
	s->confirm = 1;
}

int bust_sel_confirm_step(bust_sel_intro *const s, int const dt)
{
	int cue = 0;
	/* 0x800a4450 runs before the sub-state: the curtains move first */
	for (int i = 0; i < 2; i++) {
		s->curtain[i] = (s16)(s->curtain[i] + s->view[i] * dt * 8);
		if (s->curtain[i] >= BUST_SEL_BODY_H) {
			s->curtain[i] = BUST_SEL_BODY_H;
		}
		if (s->curtain[i] < 0) {
			s->curtain[i] = 0;
		}
	}
	if (s->slam_played) {
		s->slam_ticks += dt;
	}
	if (s->confirm >= BUST_SEL_CF_COLUMNS) {
		s->exit_ticks += dt;
	}
	s->draw_confirm = s->confirm;
	switch (s->confirm) {
	case BUST_SEL_CF_CURTAIN:
		if (s->curtain[0] >= BUST_SEL_BODY_H) {
			if (!s->slam_played) {
				s->slam_played = true; s->slam_ticks = 0; cue = 0x102;
			}
			if (shake_step(s, dt)) {
				s->confirm = BUST_SEL_CF_VOICE;
			}
		}
		break;
	case BUST_SEL_CF_VOICE:
		if (s->slam_ticks >= BUST_SEL_SLAM_TICKS) {
			s->phase = 0x400; s->confirm = BUST_SEL_CF_COLUMNS; s->exit_ticks = 0;
		}
		break;
	case BUST_SEL_CF_COLUMNS: {   /* 0x8009eb48 */
		s->phase = (s16)(s->phase + (dt << 6));
		s32 a = s->phase;
		if (a >= 0x800) {
			a = 0x800; s->phase = 0x400; s->confirm = BUST_SEL_CF_HEADER;
		}
		int const cw = bust_lay_i("select_intro.noise", 0);   /* the side columns' width */
		s32 sn = bust_sin(a), w = cw * sn >> 12;
		s->list_x[0] = (s16)(w - cw);
		s->list_x[1] = (s16)(0x200 - w);
		s->centre_y = (s16)(0x100 - (BUST_SEL_FILL_H * sn >> 12));
		break;
	}
	case BUST_SEL_CF_HEADER:      /* 0x8009f2a4 */
		s->phase = (s16)(s->phase + (dt << 5));
		if (s->phase >= 0x800) {
			s->fade = 0x400; s->phase = 0; s->tube = 0; s->confirm = BUST_SEL_CF_TUBE_V;
		}
		s->band_w = (s16)((bust_sin(s->phase) >> 3) - 0x200);   /* the header's x (0x801ca818) */
		break;
	case BUST_SEL_CF_TUBE_V:      /* 0x8009f800 */
	case BUST_SEL_CF_TUBE_H: {    /* 0x8009fb2c */
		s->fade = (s16)(s->fade + dt * 0x60);
		s32 a = s->fade;
		if (a >= 0x800) {
			a = 0x800; s->fade = 0x400; s->confirm++;
		}
		s->tube = (s16)a;
		if (s->confirm == BUST_SEL_CF_WAIT) {
			s->fade = 0;
		}
		break;
	}
	case BUST_SEL_CF_WAIT:        /* 0x8009fe64, 0x8009fed0 */
		if (s->exit_ticks >= BUST_SEL_EXIT_TICKS) {
			s->confirm = BUST_SEL_CF_DONE;
		}
		break;
	default:
		break;
	}
	return cue;
}

void bust_sel_intro_noise(bust_sel_intro const *const s, bust_sel_noise *const out)
{
	*out = (bust_sel_noise){ 0 };
	out->u = s->noise_u;
	out->v = s->noise_v;
	out->noise = s->noise;
	s32 const shade = bust_cos(s->exit_fade) >> 5;
	out->shade = shade;
	if (s->sub >= BUST_SEL_INTRO_DONE) {
		/* the confirmed state (0x8009eb48 / 0x8009f2a4 / 0x8009f800 / 0x8009fb2c) */
		s32 w = 0;
		switch (s->draw_confirm) {
		case BUST_SEL_CF_COLUMNS:
			w = -s->list_x[0];   /* 185 - (185 sin >> 12) */
			s16 const *const nz = bust_layv("select_intro.noise");   /* columns' width, the right one's x, the list's width */
			out->r[out->count++] = (bust_sel_rect){ (s16)(s->list_x[0] + nz[0]), BUST_SEL_TOP, (s16)w, BUST_SEL_FILL_H };
			out->r[out->count++] = (bust_sel_rect){ nz[1], BUST_SEL_TOP, (s16)w, BUST_SEL_FILL_H };
			if (s->centre_y > BUST_SEL_TOP) {
				out->r[out->count++] = (bust_sel_rect){ nz[0], BUST_SEL_TOP, nz[2], (s16)(s->centre_y - BUST_SEL_TOP) };
			}
			break;
		case BUST_SEL_CF_HEADER:
			if (s->band_w < 0) {
				out->r[out->count++] = (bust_sel_rect){ (s16)(0x200 + s->band_w), 0, (s16)-s->band_w, BUST_SEL_TOP };
			}
			out->r[out->count++] = (bust_sel_rect){ 0, BUST_SEL_TOP, 0x200, BUST_SEL_FILL_H };
			break;
		case BUST_SEL_CF_TUBE_V: {
			s32 h = (255 * bust_sin(s->tube) >> 12) + 1;
			out->shade = (bust_cos(s->exit_fade) * (0x80 + (bust_sin(s->tube - 0x400) * 0x7f >> 12))) >> 12;
			out->r[out->count++] = (bust_sel_rect){ 0, (s16)(bust_lay_i("select_intro.tube", 0) + ((0x100 - h) >> 1)), 0x200, (s16)h };
			break;
		}
		case BUST_SEL_CF_TUBE_H: {   /* the line shrinks to a dot at (255, 119), at full brightness */
			s32 const lw = (511 * bust_sin(s->tube) >> 12) + 1;
			out->shade = (bust_cos(s->exit_fade) * 0xff) >> 12;
			out->r[out->count++] = (bust_sel_rect){ (s16)((0x200 - lw) >> 1), (s16)bust_lay_i("select_intro.tube", 1), (s16)lw, 1 };
			break;
		}
		default:
			break;
		}
		return;
	}
	switch (s->draw_sub) {
	case 0:
		out->shade = (bust_cos(s->exit_fade) * (bust_sin(s->fade) >> 5)) >> 12;
		out->r[out->count++] = (bust_sel_rect){ 0, 0, 0x200, 0x100 };
		break;
	case 1:
		if (s->band_w > 0) {
			out->r[out->count++] = (bust_sel_rect){ 0, 0, s->band_w, BUST_SEL_TOP };
		}
		out->r[out->count++] = (bust_sel_rect){ 0, BUST_SEL_TOP, 0x200, BUST_SEL_FILL_H };
		break;
	case 2:
		for (int i = 0; i < 2; i++) {
			if (BUST_SEL_TOP - s->list_y[i] > 0) {
				out->r[out->count++] = (bust_sel_rect){ s->list_x[i], (s16)(s->list_y[i] + BUST_SEL_FILL_H), (s16)bust_lay_i("select_intro.noise", 0), (s16)(BUST_SEL_TOP - s->list_y[i]) };
			}
		}
		if (s->centre_y - BUST_SEL_TOP > 0) {
			out->r[out->count++] = (bust_sel_rect){ s->centre_x, BUST_SEL_TOP, (s16)bust_lay_i("select_intro.noise", 3), (s16)(s->centre_y - BUST_SEL_TOP) };
		}
		break;
	default:
		break;
	}
}

void bust_sel_side_step(bust_sel_intro *const s, int const p, bool const sliding_out, bool const resting, int const dt)
{
	s32 a = s->tv_angle[p];
	switch (s->tv_mode[p]) {
	case 0: {   /* 0x800a09f0 */
		a += (s->tv_quick ? 0x39 : 0x20) * dt;
		if (a >= 0x400) {
			a = 0x400;
		}
		s->tv_draw_mode[p] = 0; s->tv_draw_angle[p] = (s16)a;
		s32 const shade = (bust_cos(s->exit_fade) * (bust_sin(a) >> 5)) >> 12;
		if (sliding_out) {
			if (shade < 0x21) {
				a = 0; s->tv_mode[p] = 3;
			} else {
				s->tv_mode[p] = 1;
			}
		}
		break;
	}
	case 1:     /* 0x800a0d8c */
		a += (s->tv_quick ? 0xab : 0x60) * dt;
		s->tv_draw_mode[p] = 1; s->tv_draw_angle[p] = (s16)(a >= 0x800 ? 0x800 : a);
		if (a >= 0x800) {
			a = 0x400; s->tv_mode[p] = 2;
		}
		break;
	case 2:     /* 0x800a1168: the angle is read back after its wrap, so the last tick draws the one-texel width */
		a += (s->tv_quick ? 0x100 : 0x80) * dt;
		if (a >= 0x800) {
			a = 0; s->tv_mode[p] = 3;
		}
		s->tv_draw_mode[p] = 2; s->tv_draw_angle[p] = (s16)a;
		break;
	default:    /* 0x800a14d4: back as soon as the portrait rests; the port's waits for it to have rested a while */
		s->tv_draw_mode[p] = 3;
		if (!resting) {
			s->tv_rest[p] = 0;
		} else if (s->tv_rest[p] < BUST_SEL_TV_REST) {
			s->tv_rest[p] = (u8)(s->tv_rest[p] + dt);
		}
		if (resting && (!s->tv_hold || s->tv_rest[p] >= BUST_SEL_TV_REST)) {
			s->tv_mode[p] = 0; s->tv_rest[p] = 0;
		}
		break;
	}
	s->tv_angle[p] = (s16)a;
}

bool bust_sel_side_rect(bust_sel_intro const *const s, int const p, int const panel_w, int const fill_h, int const curtain, bust_sel_rect *const r, int *const shade)
{
	s32 const a = s->tv_draw_angle[p], ex = bust_cos(s->exit_fade), mid = fill_h >> 1;
	switch (s->tv_draw_mode[p]) {
	case 0:
		*shade = (ex * (bust_sin(a) >> 5)) >> 12;
		*r = (bust_sel_rect){ 0, (s16)curtain, (s16)panel_w, (s16)(fill_h - curtain) };
		return fill_h - curtain > 0;
	case 1: {   /* h = sin(a) x 111 >> 11 + 1, centred in the 223 rows, cut at the curtain */
		s32 h = ((bust_sin(a) * (fill_h - 1)) >> 12) + 1, y = (fill_h - h) >> 1;
		if (y < curtain) {
			h -= curtain - y; y = curtain;
		}
		*shade = (ex * (((bust_sin(a - 0x400) * 0x7f) >> 12) + 0x80)) >> 12;
		*r = (bust_sel_rect){ 0, (s16)y, (s16)panel_w, (s16)h };
		return h > 0;
	}
	case 2: {   /* w = sin(a) x 23 >> 9 + 1, one row at the middle (0x6f) */
		s32 const w = ((bust_sin(a) * (panel_w - 1)) >> 12) + 1;
		*shade = (ex * 0xff) >> 12;
		*r = (bust_sel_rect){ (s16)((panel_w - w) >> 1), (s16)mid, (s16)w, 1 };
		return mid - curtain > 0;
	}
	default:
		return false;
	}
}
