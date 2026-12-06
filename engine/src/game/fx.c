/* fx.c — the spark-burst effects, a port of fx_burst_init / fx_spark_angles / fx_burst4_update (a_800156c4_fx.c) and
 * fx_burst5_update / fx_burst8_update / fx_spark_init / fx_spark_fade (b_8001be08_fx.c). The record fields keep the b_ file's
 * names (alpha = shade, spin = size, spawn_delay = blend). */
#include "fx.h"

#include <string.h>

#include "../util/math.h"

#define RISE(i) (fx->rise[i])
#define KIND(f) ((f)->rec[9].fading)
#define STAGE(f) ((f)->rec[9].spin)
#define COUNT(f) ((f)->rec[9].spawn_delay)
#define RING_PHASE(f) ((f)->rec[0].spawn_delay)
#define SPAWN_TIMER(f) ((f)->rec[1].f3c)
#define STAGE_TIMER(f) ((f)->rec[1].f38)
#define GLOW(f) ((f)->rec[1].b)
#define GLOW_PHASE(f) ((f)->rec[1].angle_spin)
#define GLOW_SCALE(f) ((f)->rec[1].spin)
#define STAGE2_TIMER(f) ((f)->rec[2].f38)
#define LAST_ALPHA(f) ((f)->rec[8].alpha)

static s32 const angles_diag[4] = { 0x200, 0x600, 0xa00, 0xe00 };
static s32 const angles_axis[4] = { 0x000, 0x400, 0x800, 0xc00 };
static s32 const angles_fifth[5] = { 0x333, 0x666, 0x999, 0xccc, 0xfff };

/* The PSX trig: 4096 = 1.0, 4096 = one turn (the EXE's rounded sine table). */
static s32 sin4096(s32 const a) { return bust_sin(a); }
static s32 cos4096(s32 const a) { return bust_cos(a); }

static s32 origin_x(bust_fx const *fx);

bool bust_fx_ring_get(bust_fx const *const fx, bust_fx_ring *const out)
{
	s32 const kind = KIND(fx);
	if (kind < 4 || kind > 8) {
		return false;
	}
	out->x = origin_x(fx); out->y = fx->root[1]; out->z = fx->root[2];
	out->radius = fx->rec[0].radius;
	out->r = fx->rec[0].alpha; out->g = fx->rec[0].g; out->b = fx->rec[0].b;
	return true;
}

void bust_fx_stop(bust_fx *const fx) { KIND(fx) = 0; }
bool bust_fx_active(bust_fx const *const fx) { return fx->rec[9].fading != 0; }

static s32 origin_x(bust_fx const *const fx)
{
	s32 x = fx->root[0], step = fx->special_stage ? 0x20 : 0x100;
	if (fx->couple == 1) {
		x -= step;
	} else if (fx->couple == 2) {
		x += step;
	}
	return x;
}

/* fx_spark_angles (0x8001b57c): seeds sparks 1..n of a burst. */
static void spark_angles(bust_fx *const fx, int n, bust_rng *const rng)
{
	s32 const r1 = bust_rand(rng) % 4, r2 = bust_rand(rng) % 4, r3 = bust_rand(rng) % 4, r4 = bust_rand(rng) % 4;
	s32 work[4], work2[4];
	for (int i = 1; i < n + 1; i++) {
		bust_fx_rec *const p = &fx->rec[i];
		p->alpha = 0x80;
		p->spin = KIND(fx) == 8 ? 0xa0 : 0x80;
		p->angle_spin = (0x4000 - bust_rand(rng)) >> 7;
		p->spawn_delay = bust_rand(rng) % 10;
		if (n == 4) {
			p->radius = 0x348;
			for (int k = 0; k < 4; k++) {
				work[k] = angles_diag[k];
			}
			work[r1] = angles_diag[r2];
			work[r2] = angles_diag[r1];
			p->angle = work[i - 1];
		} else if (i < 5) {
			p->radius = KIND(fx) == 7 ? 0x348 : 0x488;
			for (int k = 0; k < 4; k++) {
				work[k] = angles_axis[k];
			}
			work[r1] = angles_axis[r2];
			work[r2] = angles_axis[r1];
			p->angle = work[i - 1];
		} else {
			p->radius = KIND(fx) == 7 ? 0x488 : 0x528;
			for (int k = 0; k < 4; k++) {
				work2[k] = angles_diag[k];
			}
			work2[r3] = angles_diag[r4];
			work2[r4] = angles_diag[r3];
			p->angle = work2[i - 5];
		}
	}
}

static void spark_init(bust_fx *fx, int last, bust_rng *rng);

/* the orbit's anchor: the head point when given, else the root raised by the rest pose's head height */
static void orbit_anchor(bust_fx const *const fx, s32 a[3])
{
	if (fx->has_head) {
		memcpy(a, fx->head, sizeof fx->head); return;
	}
	a[0] = fx->root[0]; a[1] = fx->root[1] + BUST_FX_HEAD_Y; a[2] = fx->root[2];
}

void bust_fx_start(bust_fx *const fx, int const kind, s32 const root[3], s32 const intensity, int const couple, bool const special_stage, bust_rng *const rng)
{
	/* fx_start writes only the fields each init names: the records keep the last effect's other words (the real game's
	 * captures; record 1's stage timer +0x38 among them, which fx_burst_init does not clear) */
	if ((kind < 1 || kind > 8) && kind != 0x66) {
		KIND(fx) = 0; return;
	}
	KIND(fx) = kind;
	fx->cue = 0;
	fx->cue_wait = 0;
	memcpy(fx->root, root, sizeof(fx->root));
	fx->couple = couple;
	fx->special_stage = special_stage;
	fx->intensity = intensity;
	if (kind == 1) {
		/* fx_orbit_init (0x8001a918): eight sprites on the head-top anchor; the timer +0x4740 is kept */
		s32 a[3];
		orbit_anchor(fx, a);
		for (int i = 0; i < 8; i++) {
			memset(&fx->rise[i], 0, sizeof(fx->rise[i]));
			memcpy(fx->rise[i].pos, a, sizeof a);
			fx->rise[i].shade = 0x80;
			fx->rise[i].radius = 200;
			fx->rise[i].index = i;
			fx->rise[i].size = (i & 1) == 0 ? 0x14 : 0x28;
			fx->rise[i].angle = i << 9;
		}
		return;
	}
	if (kind == 2 || kind == 0x66) {
		/* fx_rise_init (0x8001a1fc): variant 0 (kind 2) or 7 (kind 0x66) */
		fx->rise_variant = kind == 2 ? 0 : 7;
		for (int i = 0; i < 8; i++) {
			fx->rise[i].shade = 0x80; fx->rise[i].index = i; fx->rise[i].size = 0x28;
			fx->rise[i].radius = fx->rise[i].age = fx->rise[i].tick = fx->rise[i].blend = 0;
			fx->rise[i].pos[1] = 0;   /* CH_FLOOR_Y */
			fx->rise[i].frame = bust_rand(rng) % 8;
			fx->rise[i].angle = (i & 1) == 0 ? 0x1000 : 0;
		}
		fx->rise_first = fx->rise_count = fx->rise_timer = 0;
		return;
	}
	if (kind == 3) {
		/* fx_flash_init: slot 0 is the flash */
		fx->rec[0].alpha = 0xff;
		fx->rec[0].spin = 0x14;
		fx->rec[0].spawn_delay = 2;   /* the blend argument */
		return;
	}
	if (kind == 4) {
		fx->rec[0].f3c = 0;
	} else if (kind == 5) {
		spark_init(fx, 5, rng);
	} else {
		spark_angles(fx, kind == 6 ? 4 : 8, rng);
	}
	fx->rec[0].radius = fx->intensity * (kind == 4 ? 300 : kind == 5 ? 400 : kind == 6 ? 500 : 600);
	/* the ring's colour and phase, the spark timer, two live sparks */
	fx->rec[0].alpha = fx->rec[0].g = fx->rec[0].b = 0;
	RING_PHASE(fx) = 0;
	fx->rec[0].f38 = 0;   /* FX_PART(0)->age; the stage timer (record 1's) is left as it was */
	SPAWN_TIMER(fx) = 0;
	COUNT(fx) = 2;
	STAGE(fx) = 0;
}

static void spark_position(bust_fx const *const fx, bust_fx_rec const *const s, s32 const ox, s32 *const x, s32 *const y)
{
	s32 const a = s->angle + s->angle_spin;
	*x = ((cos4096(a) * s->radius) >> 12) + ox;
	*y = ((sin4096(a) * s->radius) >> 12) + fx->root[1];
}

static int add_sprite(bust_fx const *const fx, bust_fx_sprite *const out, int n, s32 const bright, s32 const x, s32 const y, s32 const scale)
{
	out[n] = (bust_fx_sprite){ x, y, fx->root[2], bright, scale, BUST_FX_CELL_U, BUST_FX_CELL_V, BUST_FX_CELL_W, BUST_FX_CELL_H, BUST_FX_CLUT_ROW, 2, { 0, 0, 0 }, 0 };
	return n + 1;
}

/* fx_spark_init (0x8001c6e8): re-seeds sparks 1..last for the burst's second half. */
static void spark_init(bust_fx *const fx, int const last, bust_rng *const rng)
{
	s32 work[6] = { 0 }, work2[4] = { 0, 0, 0, 0 };
	s32 const a = bust_rand(rng) % 4, b = bust_rand(rng) % 4, c = bust_rand(rng) % 4, d = bust_rand(rng) % 4;
	for (int i = 1; i <= last; i++) {
		bust_fx_rec *const s = &fx->rec[i];
		s32 delay;
		if (last == 5) {
			work[i - 1] = angles_fifth[i - 1];
			work[a] = angles_fifth[b];
			work[b] = angles_fifth[a];
			s->radius = 0x280;
			s->angle = work[i - 1];
			delay = bust_rand(rng) % 10 + 2;
		} else if (i < 5) {
			s->radius = 0x280;
			work[i - 1] = angles_axis[i - 1];
			work[a] = angles_axis[b];
			work[b] = angles_axis[a];
			s->angle = work[i - 1];
			delay = bust_rand(rng) % 10;
		} else {
			s->radius = 0x320;
			work2[i - 5] = angles_diag[i - 5];
			work2[c] = angles_diag[d];
			work2[d] = angles_diag[c];
			s->angle = work2[i - 5];
			delay = bust_rand(rng) % 10;
		}
		s->spawn_delay = delay;
		s->alpha = 0;
		s->spin = 0;
		s->fading = 0;
	}
	SPAWN_TIMER(fx) = 0;
	COUNT(fx) = 2;
}

/* fx_spark_fade (0x8001ca64): sparks fade in, then out; the last one out ends the effect. */
static int spark_fade(bust_fx *const fx, int const last, s32 const dt, bust_fx_sprite *const out, int n)
{
	s32 const ox = origin_x(fx);
	/* fx_spawn_step */
	SPAWN_TIMER(fx) += dt;
	if (fx->rec[COUNT(fx)].spawn_delay < SPAWN_TIMER(fx)) {
		COUNT(fx) += 1;
		SPAWN_TIMER(fx) = 0;
		if (COUNT(fx) > last + 1) {
			COUNT(fx) = last + 1;
		}
	}
	for (int k = 1; k < COUNT(fx); k++) {
		bust_fx_rec *const s = &fx->rec[k];
		if (s->fading == 0) {
			s->spin += dt * 4;
			s->alpha += dt * 8;
			if (s->alpha > 0x80) {
				s->alpha = 0x80; s->fading = 1;
			}
		} else {
			s->spin -= dt * 4;
			s->alpha -= dt * 8;
			if (s->alpha < 0) {
				s->alpha = 0;
				if (k == last) {
					KIND(fx) = 0;
				}
			}
		}
		s32 x, y;
		spark_position(fx, s, ox, &x, &y);
		n = add_sprite(fx, out, n, s->alpha, x, y, s->spin);
	}
	return n;
}

/* The shared spark loop of the first stage of kinds 7 and 8. */
static int burst_stage0(bust_fx *const fx, s32 dt, s32 const radius_step, s32 const spin_step, int const max_count, bust_fx_sprite *const out, int n)
{
	s32 const ox = origin_x(fx);
	for (int k = 1; k < COUNT(fx); k++) {
		bust_fx_rec *const s = &fx->rec[k];
		s->radius -= dt * radius_step;
		if (s->radius < 0) {
			s->radius = 0;
		}
		s->alpha -= dt * 3;
		if (s->alpha < 0) {
			s->alpha = 0;
			if (LAST_ALPHA(fx) == 0) {
				STAGE(fx) = 1;
			}
			STAGE_TIMER(fx) = 0;
		}
		s->spin -= dt * spin_step;
		if (s->spin < 0) {
			s->spin = 0;
		}
		s32 x, y;
		spark_position(fx, s, ox, &x, &y);
		n = add_sprite(fx, out, n, s->alpha, x, y, s->spin);
	}
	SPAWN_TIMER(fx) += dt;
	if (fx->rec[COUNT(fx)].spawn_delay < SPAWN_TIMER(fx)) {
		COUNT(fx) += 1;
		SPAWN_TIMER(fx) = 0;
		if (COUNT(fx) >= max_count) {
			COUNT(fx) = max_count - 1;
		}
	}
	return n;
}

int bust_fx_frame(bust_fx *const fx, s32 dt, bust_rng *const rng, bust_fx_sprite out[BUST_FX_SPRITES])
{
	int n = 0;
	s32 const kind = KIND(fx);
	if (kind == 0) {
		return 0;
	}
	if (kind == 1) {
		/* fx_orbit_update (0x8001aa2c) */
		static u8 const clut_cycle[6] = { 8, 9, 10, 11, 10, 9 };
		s32 a[3];
		orbit_anchor(fx, a);
		s32 const ax = a[0], ay = a[1], az = a[2];
		fx->rise_timer += dt;
		if (dt == 0) {
			dt = 2;
		}
		fx->cue = 0;
		if (fx->cue_wait <= 0) {
			fx->cue = BUST_FX_ORBIT_CUE; fx->cue_wait = BUST_FX_ORBIT_CUE_TICKS;
		} else {
			fx->cue_wait -= dt;
		}
		for (int i = 0; i < 8; i++) {
			RISE(i).age += dt;
			RISE(i).tick += dt;
			RISE(i).angle += dt * 0x16;
			if (RISE(i).angle > 0x1000) {
				RISE(i).angle -= 0x1000;
			}
			RISE(i).radius += dt * 4;
			if ((RISE(i).index & 1) == 0) {
				RISE(i).size += dt * 2;
				RISE(i).frame = (RISE(i).age / 8) & 1;
			} else {
				RISE(i).size += ((RISE(i).age / 0x1a & 1) == 0) ? dt * 4 : dt * -2;
				if (RISE(i).tick > 10) {
					RISE(i).tick = 0; RISE(i).frame++;
				}
				if (RISE(i).frame > 5) {
					RISE(i).frame = 0;
				}
			}
			if (RISE(i).age > 0x50) {
				RISE(i).blend = 2; RISE(i).shade -= dt * 4;
			}
			if (RISE(i).shade < 0) {
				RISE(i).shade = 0;
			}
			s32 const old[3] = { RISE(i).pos[0], RISE(i).pos[1], RISE(i).pos[2] };
			RISE(i).pos[0] = ((sin4096(RISE(i).angle) * RISE(i).radius) >> 12) + ax;
			RISE(i).pos[2] = az - ((cos4096(RISE(i).angle) * RISE(i).radius) >> 12);
			RISE(i).pos[1] = ay;
			bool const even = (RISE(i).index & 1) == 0;
			s16 mv[3] = { 0, 0, 0 };
			if (even) {
				for (int k = 0; k < 3; k++) {
					mv[k] = (s16)(old[k] - RISE(i).pos[k]);
				}
			}
			u8 const u = even ? (u8)(0x28 + 0x10 * RISE(i).frame) : 0x48;
			u8 const row = even ? 6 : clut_cycle[RISE(i).frame];
			out[n++] = (bust_fx_sprite){ RISE(i).pos[0], RISE(i).pos[1], RISE(i).pos[2], RISE(i).shade, RISE(i).size, u, 0x38, 0x10, 0x10, row, (u8)RISE(i).blend, { mv[0], mv[1], mv[2] }, 1 };
			if (RISE(i).age > 0x18) {
				out[n++] = (bust_fx_sprite){ RISE(i).pos[0], RISE(i).pos[1], RISE(i).pos[2], RISE(i).shade, RISE(i).size, u, 0x38, 0x10, 0x10, 13, 3, { mv[0], mv[1], mv[2] }, 1 };
			}
		}
		if (fx->rise[7].shade == 0) {
			KIND(fx) = 0;
		}
		return n;
	}
	if (kind == 3) {
		/* fx_flash_update: grows by 0x32 and fades by 0x10 a frame; row 12 (0x300), additive */
		bust_fx_rec *const p = &fx->rec[0];
		p->spin += dt * 0x32;
		p->alpha -= dt * 0x10;
		if (p->alpha < 0) {
			p->alpha = 0; KIND(fx) = 0;
		}
		out[0] = (bust_fx_sprite){ fx->root[0], fx->root[1], fx->root[2], p->alpha, p->spin, 0, 0x48, 0x10, 0x10, 12, 2, { 0, 0, 0 }, 1 };
		return 1;
	}
	if (kind == 2 || kind == 0x66) {
		/* fx_rise_particle (0x8001a3b8) for [first, count), then count = timer / 6; variant 7 draws the cell of its frame */
		static u8 const cells7[8][4] = { { 0x18, 0x48, 0x18, 0x18 }, { 0x30, 0x48, 0x18, 0x18 }, { 0x48, 0x48, 0x18, 0x18 },
			{ 0, 0x58, 0x18, 0x18 }, { 0, 0x60, 0x18, 0x20 }, { 0x18, 0x60, 0x18, 0x20 }, { 0x48, 0x60, 0x10, 0x20 }, { 0, 0x70, 0x18, 0x18 } };
		for (int i = fx->rise_first; i < fx->rise_count; i++) {
			RISE(i).age += dt;
			RISE(i).tick += dt;
			if (RISE(i).tick > 8) {
				RISE(i).frame++;
			}
			if (RISE(i).frame == 8) {
				RISE(i).frame = 0; RISE(i).tick = 0;
			}
			RISE(i).size += fx->rise_variant == 0 ? dt << 1 : dt << 2;
			if ((RISE(i).index & 1) == 0) {
				RISE(i).angle -= dt * 100;
				if (RISE(i).angle < 0) {
					RISE(i).angle += 0x1000;
				}
			} else {
				RISE(i).angle += dt * 100;
				if (RISE(i).angle > 0x1000) {
					RISE(i).angle -= 0x1000;
				}
			}
			RISE(i).radius += dt * 0x10;
			if (RISE(i).age > 0x1e) {
				RISE(i).blend = 2; RISE(i).shade -= dt * 8;
			}
			if (RISE(i).shade < 0) {
				RISE(i).shade = 0; fx->rise_first = RISE(i).index + 1;
			}
			RISE(i).pos[0] = ((sin4096(RISE(i).angle) * RISE(i).radius) >> 12) + fx->root[0];
			RISE(i).pos[1] += dt * 0x20;
			RISE(i).pos[2] = fx->root[2] - ((cos4096(RISE(i).angle) * RISE(i).radius) >> 12);
			if (fx->rise_first == 8) {
				KIND(fx) = 0;
			}
			/* the main layer (opaque until it fades, then additive), the extra layer once age > 0x18 */
			static u8 const cell0[4] = { 0x60, 0x40, 0x20, 0x18 };
			u8 const *const c = fx->rise_variant == 0 ? cell0 : cells7[RISE(i).frame & 7];
			out[n++] = (bust_fx_sprite){ RISE(i).pos[0], RISE(i).pos[1], RISE(i).pos[2], RISE(i).shade, RISE(i).size, c[0], c[1], c[2], c[3], (u8)fx->rise_variant, (u8)RISE(i).blend, { 0, 0, 0 }, 1 };
			if (RISE(i).age > 0x18) {
				out[n++] = (bust_fx_sprite){ RISE(i).pos[0], RISE(i).pos[1], RISE(i).pos[2], (RISE(i).index / 2) & 0xff, RISE(i).size, c[0], c[1], c[2], c[3], 13, 3, { 0, 0, 0 }, 1 };
			}
			if (n > BUST_FX_SPRITES - 2) {
				break;
			}
		}
		fx->rise_timer += dt;
		fx->rise_count = fx->rise_timer / 6;
		if (fx->rise_count >= 9) {
			fx->rise_count = 8;
		}
		return n;
	}
	if (kind == 4) {
		/* fx_ring_fade: the ring alone */
		bust_fx_rec *const r0 = &fx->rec[0];
		if (RING_PHASE(fx) == 0) {
			r0->g += dt * 2;
			if (r0->g > 0x10) {
				r0->g = 0x10;
			}
			r0->alpha += dt * 0x20;
			if (r0->alpha > 0xff) {
				r0->alpha = 0xff; RING_PHASE(fx) = 1;
			}
		} else {
			r0->f3c += dt;
			if (r0->f3c > 4) {
				r0->g -= dt;
				if (r0->g < 0) {
					r0->g = 0;
				}
				r0->f3c = 0;
			}
			r0->alpha -= dt * 4;
			if (r0->alpha < 0) {
				r0->alpha = 0; RING_PHASE(fx) = 0; KIND(fx) = 0;
			}
		}
		return 0;
	}
	if (kind == 5) {
		/* fx_ring_fade2, then the five sparks' fade */
		bust_fx_rec *const r0 = &fx->rec[0];
		if (RING_PHASE(fx) == 0) {
			r0->alpha += dt * 0x18;
			if (r0->alpha > 0xff) {
				r0->alpha = 0xff;
			}
			r0->b += dt * 0x18;
			if (r0->b > 0xff) {
				r0->b = 0xff; RING_PHASE(fx) = 1;
			}
		} else {
			r0->alpha -= dt * 4;
			if (r0->alpha < 0) {
				r0->alpha = 0;
			}
			r0->b -= dt * 4;
			if (r0->b < 0) {
				r0->b = 0; RING_PHASE(fx) = 0;
			}
		}
		return spark_fade(fx, 5, dt, out, 0);
	}
	if (kind == 6) {
		/* fx_burst4_update */
		s32 const bx = origin_x(fx);
		if (RING_PHASE(fx) == 0) {
			fx->rec[0].g += dt * 6;
			if (fx->rec[0].g > 0x40) {
				fx->rec[0].g = 0x40;
			}
			fx->rec[0].b += dt * 0x18;
			if (fx->rec[0].b > 0xff) {
				fx->rec[0].b = 0xff; RING_PHASE(fx) = 1;
			}
		} else {
			fx->rec[0].g -= dt;
			if (fx->rec[0].g < 0) {
				fx->rec[0].g = 0;
			}
			fx->rec[0].b -= dt * 3;
			if (fx->rec[0].b < 0) {
				fx->rec[0].b = 0; RING_PHASE(fx) = 0; KIND(fx) = 0;
			}
		}
		for (int i = 1; i < COUNT(fx); i++) {
			bust_fx_rec *const p = &fx->rec[i];
			p->radius -= dt * 0x18;
			if (p->radius < 0) {
				p->radius = 0;
			}
			p->alpha -= dt * 3;
			if (p->alpha < 0) {
				p->alpha = 0;
			}
			p->spin -= dt * 4;
			if (p->spin < 0) {
				p->spin = 0;
			}
			s32 const x = ((cos4096(p->angle + p->angle_spin) * p->radius) >> 12) + bx;
			s32 const y = ((sin4096(p->angle + p->angle_spin) * p->radius) >> 12) + fx->root[1];
			n = add_sprite(fx, out, n, p->alpha, x, y, p->spin);
		}
		SPAWN_TIMER(fx) += dt;
		if (fx->rec[COUNT(fx)].spawn_delay < SPAWN_TIMER(fx)) {
			COUNT(fx) += 1;
			SPAWN_TIMER(fx) = 0;
			if (COUNT(fx) > 5) {
				COUNT(fx) = 5;
			}
		}
		return n;
	}
	if (kind == 7) {
		/* fx_burst5_update: the ring's green runs up then down (not drawn) */
		if (RING_PHASE(fx) == 0) {
			fx->rec[0].g += dt * 0x10;
			if (fx->rec[0].g > 0xff) {
				fx->rec[0].g = 0xff; RING_PHASE(fx) = 1;
			}
		} else {
			fx->rec[0].g -= dt * 3;
			if (fx->rec[0].g < 0) {
				fx->rec[0].g = 0;
			}
		}
		if (STAGE(fx) == 0) {
			n = burst_stage0(fx, dt, 0x28, 3, 10, out, n);
		}
		if (STAGE(fx) == 1) {
			if (STAGE_TIMER(fx) == 0) {
				spark_init(fx, 5, rng);
			}
			n = spark_fade(fx, 5, dt, out, n);
			STAGE_TIMER(fx) += dt;
		}
		return n;
	}
	/* kind 8: fx_burst8_update */
	if (RING_PHASE(fx) == 0) {
		fx->rec[0].alpha += dt * 0x10;
		if (fx->rec[0].alpha > 0xff) {
			fx->rec[0].alpha = 0xff;
		}
		fx->rec[0].g += dt * 0x10;
		if (fx->rec[0].g > 0xff) {
			fx->rec[0].g = 0xff; RING_PHASE(fx) = 1;
		}
	} else {
		fx->rec[0].alpha -= dt * 6;
		if (fx->rec[0].alpha < 0) {
			fx->rec[0].alpha = 0;
		}
		fx->rec[0].g -= dt * 6;
		if (fx->rec[0].g < 0) {
			fx->rec[0].g = 0;
		}
	}
	if (STAGE(fx) == 0) {
		n = burst_stage0(fx, dt, 0x30, 4, 10, out, n);
	}
	if (STAGE(fx) == 1) {
		if (STAGE_TIMER(fx) == 0) {
			GLOW(fx) = 0; GLOW_SCALE(fx) = 0; GLOW_PHASE(fx) = 0;
		}
		if (GLOW_PHASE(fx) == 0) {
			GLOW(fx) += dt * 8;
			if (GLOW(fx) > 0x80) {
				GLOW(fx) = 0x80; GLOW_PHASE(fx) = 1;
			}
			GLOW_SCALE(fx) += dt * 0x20;
		} else {
			GLOW_SCALE(fx) -= dt * 0x20;
			GLOW(fx) -= dt * 8;
			if (GLOW(fx) < 0) {
				GLOW(fx) = 0; STAGE2_TIMER(fx) = 0; STAGE(fx) = 2;
			}
		}
		STAGE_TIMER(fx) += dt;
		n = add_sprite(fx, out, n, GLOW(fx), origin_x(fx), fx->root[1], GLOW_SCALE(fx));
	}
	if (STAGE(fx) == 2) {
		if (STAGE2_TIMER(fx) == 0) {
			spark_init(fx, 8, rng);
		}
		n = spark_fade(fx, 8, dt, out, n);
		STAGE2_TIMER(fx) += dt;
	}
	return n;
}
