#include "menu_intro.h"

#include "intro_math.h"

static s32 next_rand(bust_menu_intro *const s) { return s->rand ? s->rand(s->rand_user) : bust_rand(&s->rng); }

void bust_menu_intro_init(bust_menu_intro *const s, u32 const seed)
{
	s32 (*r)(void *) = s->rand;
	void *const ru = s->rand_user;
	*s = (bust_menu_intro){ 0 };
	s->rand = r;
	s->rand_user = ru;
	bust_rng_seed(&s->rng, seed);
	/* the init's values (0x801a44c8, +6; the amplitude): scripts/data/layout [menu_intro] */
	s->header_x = (s16)bust_lay_i("menu_intro.header", 0);
	s->rows_y = (s16)bust_lay_i("menu_intro.rows", 0);
	s->amp = (s16)bust_lay_i("menu_intro.amp", 0);
	s->dir = bust_intro_dir(next_rand(s));
}

void bust_menu_intro_step(bust_menu_intro *const s, int const dt)
{
	/* the per-frame update `0x8009d96c`: the frame counter (0..3), then the state */
	s->frame = (s->frame + 1) & 3;
	s->fade_now = false;
	if (s->sub >= BUST_MENU_WAIT_SOUND) {
		s->wait_ticks += dt;
	}
	s->noise_u = (bust_rand(&s->rng) & 127) & 0xfe;
	s->noise_v = bust_rand(&s->rng) & 127;
	s->draw_sub = s->sub;
	switch (s->sub) {
	case 0:     /* 0x8009de84 */
		s->fade = (s16)(s->fade + dt * 0x20);
		if (s->fade > 0x3ff) {
			s->fade = 0x400; s->sub = 1;
		}
		break;
	case 1:     /* 0x8009e0e8 */
		s->phase = (s16)(s->phase + dt * 0x30);
		if (s->phase > 0x3ff) {
			s->phase = 0x400;
		}
		s->header_x = bust_fx12(s->header_x * 0x1000 - bust_sin(s->phase) * dt * 0x30);
		if (s->header_x <= 0) {
			s->header_x = 0; s->phase = 0; s->sub = 2;
		}
		break;
	case 2:     /* 0x8009e1b0 */
		s->phase = (s16)(s->phase + dt * 0x30);
		if (s->phase > 0x3ff) {
			s->phase = 0x400;
		}
		s->rows_y = bust_fx12(s->rows_y * 0x1000 + bust_sin(s->phase) * dt * 0x30);
		if (s->rows_y >= BUST_MENU_ROWS_END) {
			s->rows_y = BUST_MENU_ROWS_END; s->phase = 0; s->sub = 3;
		}
		break;
	case 3: {   /* 0x8009e290 */
		s->count = (u16)(s->count + (dt << 10));
		s->phase = (s16)(s->phase + (dt << 10));
		if (s->phase >= 0x1000) {
			s->phase = 0;
			s->dir = bust_intro_dir(next_rand(s));
		}
		s32 const k = 8 - ((s16)s->count >> 12);
		s32 const sp = bust_sin(s->phase) * k;
		s->shake_x = (s16)((bust_sin(s->dir) * sp) >> 24);
		s->shake_y = (s16)((bust_cos(s->dir) * sp) >> 24);
		s->sway_phase = (s16)(s->sway_phase + (dt << 9));
		if (s->sway_phase >= 0x800) {
			s->sway_phase = 0;
			s->amp = (s16)(s->amp - 4);
			if (s->amp <= 0) {
				s->amp = 0; s->phase = 0; s->sub = BUST_MENU_INTRO_DONE;
			}
		}
		s32 const sw = bust_sin(s->sway_phase) * s->amp;
		s->sway_x = (s16)((u32)sw >> 11);
		s->sway_y = bust_fx12(sw);
		break;
	}
	case BUST_MENU_WAIT_SOUND:   /* 0x8009e5cc: the confirm's sound, then the music's fade and the leaving state */
		if (s->wait_ticks >= BUST_MENU_SOUND_TICKS) {
			s->sub = BUST_MENU_LEAVE_ROWS; s->phase = 0; s->fade_now = true; s->wait_ticks = 0;
		}
		break;
	case BUST_MENU_LEAVE_ROWS:   /* 0x8009e6ac: the rows rise away */
		s->phase = (s16)(s->phase + dt * 0x18);
		if (s->phase > 0x3ff) {
			s->phase = 0x400;
		}
		s->rows_y = bust_fx12(s->rows_y * 0x1000 - bust_sin(s->phase) * dt * 0x30);
		if (s->rows_y < bust_lay_i("menu_intro.rows", 1)) {
			s->rows_y = (s16)bust_lay_i("menu_intro.rows", 2); s->phase = 0; s->sub = BUST_MENU_LEAVE_HEADER;
		}
		break;
	case BUST_MENU_LEAVE_HEADER: /* the header leaves to the left */
		s->phase = (s16)(s->phase + dt * 0x30);
		if (s->phase > 0x3ff) {
			s->phase = 0x400;
		}
		s->header_x = bust_fx12(s->header_x * 0x1000 - bust_sin(s->phase) * dt * 0x30);
		if (s->header_x <= bust_lay_i("menu_intro.header", 1)) {
			s->header_x = (s16)bust_lay_i("menu_intro.header", 1); s->phase = 0; s->fade = 0x400; s->sub = BUST_MENU_LEAVE_TUBE_V;
		}
		break;
	case BUST_MENU_LEAVE_TUBE_V: /* 0x801a44f0 += 0x60, the noise collapses vertically */
	case BUST_MENU_LEAVE_TUBE_H: { /* += 0x70, the line shrinks to a dot */
		s->fade = (s16)(s->fade + dt * (s->sub == BUST_MENU_LEAVE_TUBE_V ? 0x60 : BUST_BY_REGION(0x70, 0x60)));
		s32 a = s->fade;
		if (a >= 0x800) {
			a = 0x800; s->fade = s->sub == BUST_MENU_LEAVE_TUBE_V ? 0x400 : 0; s->sub++;
		}
		s->tube = (s16)a;
		break;
	}
	default:
		break;
	}
}
