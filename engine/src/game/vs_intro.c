#include "vs_intro.h"

#include "../util/math.h"
#include "intro_math.h"
#include "region.h"

static s32 next_rand(bust_vs_intro *const s) { return s->rand ? s->rand(s->rand_user) : bust_rand(&s->rng); }
static int st_w(void) { return bust_lay_i("vs_intro.start", 0); }   /* the header's travel: its start x, and as far out on the left */

void bust_vs_intro_init(bust_vs_intro *const s, u32 const seed)
{
	s32 (*r)(void *) = s->rand;
	void *const ru = s->rand_user;
	*s = (bust_vs_intro){ 0 };
	s->rand = r;
	s->rand_user = ru;
	bust_rng_seed(&s->rng, seed);
	/* The start of the intro on the real game (the dump at its first frames): the header off to the right, the name
	 * groups off both sides, the stage group below, the top row's cells at -56, the bottom row's at 516. */
	s16 const *const st = bust_layv("vs_intro.start");   /* scripts/data/layout [vs_intro] */
	s->header_x = st[0];
	s->names_l_x = st[1];
	s->names_r_x = st[2];
	s->stage_y = st[3];
	for (int c = 0; c < BUST_VS_CELLS; c++) {
		s->cell_x[c] = c < 7 ? st[4] : st[5];
	}
	s->col = 6;
	s->amp = (s16)bust_lay_i("vs_intro.amp", 0);
	s->dir = bust_intro_dir(next_rand(s));
	s->bright = 0;
}

/* A column pair's flight (0x8009d81c / 0x8009d978): the top cell `col` right, its mirror 13 - col left; true when home. */
static bool fly(bust_vs_intro *const s, s32 const v)
{
	int const k = s->col;
	s->cell_x[k] = bust_fx12(s->cell_x[k] * 0x1000 + v);
	s->cell_x[13 - k] = bust_fx12(s->cell_x[13 - k] * 0x1000 - v);
	if (s->cell_x[k] >= bust_vs_cell_home_x(k)) {
		s->cell_x[k] = (s16)bust_vs_cell_home_x(k);
		s->cell_x[13 - k] = (s16)bust_vs_cell_home_x(6 - k);
		return true;
	}
	return false;
}

/* The decaying shake of `0x8009db90` / `0x8009e088`: true when its amplitude has reached 0 (it is reset to 18). */
static bool shake(bust_vs_intro *const s, int const dt)
{
	bool done = false;
	s32 a = s->amp;
	s->phase = (s16)(s->phase + dt * 0x400);
	if ((u16)s->phase > 0xfff) {
		s->phase = 0;
		s->dir = bust_intro_dir(next_rand(s));
		s->amp = (s16)(s->amp - dt * 4);
		a = s->amp;
		if (a < 1) {
			a = 0; s->amp = (s16)bust_lay_i("vs_intro.amp", 0); s->phase = 0; done = true;
		}
	}
	s32 const sp = bust_sin(s->phase);
	s->shake_x = (s16)(s8)((u32)(bust_sin(s->dir) * sp * a) >> 24);
	s->sway_phase = (s16)(s->sway_phase + dt * 0x200);
	s->shake_y = (s16)(s8)((u32)(bust_cos(s->dir) * sp * a) >> 24);
	if (s->sway_phase > 0x7ff) {
		s->sway_phase = 0;
	}
	s->sway = bust_fx12(bust_sin(s->sway_phase) * a);
	return done;
}

int bust_vs_intro_step(bust_vs_intro *const s, int const dt)
{
	int cue = 0;
	s->fade_now = false;
	if (s->sub >= BUST_VS_EXIT_PAIRS) {
		s->exit_ticks += dt;
	}
	if (s->leaving) {
		s->leave_fade = (s16)(s->leave_fade + dt * 0x20);
		if (s->leave_fade >= 0x400) {
			s->leave_fade = 0x400;
		}
	}
	s->noise ^= 1;
	s->noise_u = (bust_rand(&s->rng) & 127) & 0xfe;
	s->noise_v = bust_rand(&s->rng) & 127;
	s->draw_sub = s->sub;
	switch (s->sub) {
	case 0: {   /* 0x8009d6e8 */
		s->fade = (s16)(s->fade + dt * 0x20);
		s32 a = s->fade;
		if (a >= 0x400) {
			a = 0x400; s->fade = 0; s->sub = 1;
		}
		s->bright = (s16)(bust_sin(a) >> 5);
		break;
	}
	case 1:     /* 0x8009d750 */
		s->phase = (s16)(s->phase + dt * 0x30);
		if (s->phase > 0x3ff) {
			s->phase = 0x400;
		}
		s->header_x = bust_fx12(s->header_x * 0x1000 - bust_sin(s->phase) * dt * 0x30);
		if (s->header_x < 1) {
			s->header_x = 0; s->phase = 0; s->sub = 2;
		}
		break;
	case 2:     /* 0x8009d81c */
	case 3: {   /* 0x8009d978 */
		s->phase = (s16)(s->phase + dt * 0x100);
		if (s->phase > 0x3ff) {
			s->phase = 0x400;
		}
		s32 const v = (bust_cos(s->phase) * -0x40 + 0x60000) * dt;
		if (s->sub == 2) {
			int const k = s->col;
			if (fly(s, v)) {
				s->col--;
				s->phase = 0;
				if (k < 2) {
					s->sub = 3;
				}
			}
		} else {
			fly(s, v);
			s->names_r_x = bust_fx12(s->names_r_x * 0x1000 - v);
			s->names_l_x = bust_fx12(s->names_l_x * 0x1000 + v);
			s->stage_y = bust_fx12(s->stage_y * 0x1000 - v);
			if (s->names_l_x > bust_lay_i("vs_intro.snap", 0)) {
				int const k = s->col;
				s->cell_x[k] = (s16)bust_vs_cell_home_x(k);
				s->cell_x[13 - k] = (s16)bust_vs_cell_home_x(6 - k);
				s->col = 0;
				s->phase = 0;
				s->sub = 4;
				s->names_l_x = BUST_VS_NAMES_L_X;
				s->stage_y = BUST_VS_STAGE_Y;
				s->names_r_x = BUST_VS_NAMES_R_X;
			}
		}
		break;
	}
	case 4:     /* 0x8009db90 */
	case BUST_VS_EXIT_SHAKE:   /* 0x8009e088: the same, and the music's fade when it ends */
		if (!s->slam_played) {
			cue = 0x103; s->slam_played = true;
		}
		if (shake(s, dt)) {
			if (s->sub == 4) {
				s->slam_played = false; s->sub = BUST_VS_INTRO_DONE;
			} else {
				s->sub = BUST_VS_EXIT_PAIRS; s->fade_now = true; s->exit_ticks = 0;
			}
		}
		break;
	case BUST_VS_EXIT_PAIRS: {   /* 0x8009e4c4: pair k leaves, cells k / k + 7 left, 6 - k / 13 - k right; the groups leave */
		s->phase = (s16)(s->phase + (dt << 6));
		if (s->phase > 0x3ff) {
			s->phase = 0x400;
		}
		s32 const v = (bust_cos(s->phase) * -0x40 + 0x58000) * dt;
		int const k = s->col;
		s->cell_x[k] = bust_fx12(s->cell_x[k] * 0x1000 - v);
		s->cell_x[k + 7] = bust_fx12(s->cell_x[k + 7] * 0x1000 - v);
		s->cell_x[6 - k] = bust_fx12(s->cell_x[6 - k] * 0x1000 + v);
		s->cell_x[13 - k] = bust_fx12(s->cell_x[13 - k] * 0x1000 + v);
		s->names_l_x = bust_fx12(s->names_l_x * 0x1000 - v);
		s->stage_y = bust_fx12(s->stage_y * 0x1000 + v);
		s->names_r_x = bust_fx12(s->names_r_x * 0x1000 + v);
		s16 const *const lv = bust_layv("vs_intro.leave"), *const cl = bust_layv("vs_intro.cells_leave");
		if (s->names_l_x < lv[0]) {
			s->names_l_x = lv[1]; s->stage_y = lv[3]; s->names_r_x = lv[2];
		}
		if (s->cell_x[k] < cl[0]) {   /* only the top row snaps: the bottom one overshoots, as on the real game */
			s->cell_x[k] = cl[1];
			s->cell_x[6 - k] = cl[2];
			s->col = k + 1;
			s->phase = 0;
			if (s->col > 2) {
				s->col = 3; s->sub = BUST_VS_EXIT_LAST;
			}
		}
		break;
	}
	case BUST_VS_EXIT_LAST: {    /* 0x8009e908: the middle column, cell 3 left and cell 10 right */
		s->phase = (s16)(s->phase + (dt << 6));
		if (s->phase > 0x3ff) {
			s->phase = 0x400;
		}
		s32 const v = (0x58000 - (bust_cos(s->phase) << 6)) * dt;
		int const k = s->col;
		s->cell_x[k] = bust_fx12(s->cell_x[k] * 0x1000 - v);
		s->cell_x[k + 7] = bust_fx12(s->cell_x[k + 7] * 0x1000 + v);
		s16 const *const cl = bust_layv("vs_intro.cells_leave");
		if (s->cell_x[k] < cl[0]) {
			s->cell_x[k] = cl[1];
			s->cell_x[k + 7] = cl[2];
			s->phase = 0;
			s->col = 0;
			s->sub = BUST_VS_EXIT_HEADER;
		}
		break;
	}
	case BUST_VS_EXIT_HEADER:    /* 0x8009ec64 */
		s->phase = (s16)(s->phase + dt * 0x30);
		if (s->phase > 0x3ff) {
			s->phase = 0x400;
		}
		s->header_x = bust_fx12(s->header_x * 0x1000 - bust_sin(s->phase) * dt * 0x30);
		if (s->header_x <= -st_w()) {
			s->header_x = (s16)-st_w(); s->phase = 0; s->sub = BUST_VS_EXIT_TUBE_V;
		}
		break;
	case BUST_VS_EXIT_TUBE_V:    /* 0x8009ef78 */
	case BUST_VS_EXIT_TUBE_H: {  /* 0x8009f298 */
		s->fade = (s16)(s->fade + dt * 0x60);
		s32 a = s->fade;
		if (a >= 0x400) {
			a = 0x400; s->fade = 0; s->sub++;
		}
		s->tube = (s16)a;
		break;
	}
	case BUST_VS_EXIT_WAIT:      /* 0x8009f5c4 */
		if (s->exit_ticks >= BUST_VS_EXIT_TICKS) {
			s->sub = BUST_VS_EXIT_DONE;
		}
		break;
	default:
		break;
	}
	return cue;
}
