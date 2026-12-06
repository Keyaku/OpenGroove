/*
 * a_800156c4_fx.c - per-dancer billboard effects, kinds 1-6 and 0x66 (0x80019f20-0x8001ba88).
 *
 * Range 0x800156c4-0x8001ba88, slice "fx".  The effect state lives inside the dancer's
 * CharStruct: ten 0x4c-byte records at CH_FX_BASE (0x4444) -- eight particles (slots 0..7,
 * or control + 1..8 for the burst kinds, see below) -- then eight 8-byte sprite cells at +0x46f0,
 * and the control words at +0x4730..+0x4748.  fx_start selects a kind and runs its init;
 * fx_dispatch runs once per frame per dancer (called from render_driver 0x80031138).  Kinds 7 and 8
 * (and the shared ring draw 0x8001cd48) are in b_8001be08_fx.c.
 *
 * Kinds (CharStruct+0x4730; role names are inferred from the code shape, see the docs):
 *   1  fx_orbit        8 sprites circling above the dancer's head, rising and fading
 *   2  fx_rise         8 sparkles rising and spreading from the dancer's feet, variant 0
 *   0x66 (as 2)        same engine with variant 7 (sprite frames from the cell table)
 *   3  fx_flash        one fading flash sprite at the dancer
 *   4  fx_ring_pulse   ring colour fade in/out   (init in fx_burst_init, update fx_ring_fade)
 *   5  fx_ring_pulse2  ring colour fade + spark phase (update fx_ring_fade2 -> 0x8001ca64)
 *   6  fx_burst4       4 sparks flying out and fading (fx_spark_angles with N = 4)
 *   7, 8               b_8001be08_fx.c
 *
 * Billboard calls: the sprite atlas record table is the TexEntry table at 0x8005904c; the
 * CLUT id is fx_tex[1].clut plus a row offset (0x180 etc.) and the tpage fx_tex[0].tpage.
 * Ghidra shows those two loads as the constant 0 (the table is zero in the EXE image), so
 * every billboard call here follows the disassembly.  Details:
 * .claude/docs/decomp/a_800156c4.md.
 */
#include "types.h"

/* ---- globals / callees ---------------------------------------------------- */
#define frame_dt         MEMS32(0x80077540)	/* ticks since the previous frame (1..2) */
#define ot_head           MEM32(0x8007753c)	/* current ordering table */
#define game_paused      MEM8(0x800674fc)	/* nonzero freezes the integrators */
#define stage_ctx    MEM32(0x80097a2c)
#define stage_id         (*(volatile u8 *)(uintptr_t)stage_ctx)
#define STAGE_SPECIAL    11
#define view_matrix      ((MATRIX *)(uintptr_t)0x80061410)
#define cam_matrix       ((const MATRIX *)(uintptr_t)0x80061440)
#define fx_tex           ((const TexEntry *)(uintptr_t)0x8005904c)	/* tpage from [0], clut from [1] */
#define fx_clut_cycle    ((const s32 *)(uintptr_t)0x80051c30)		/* 6 palette rows used by fx_orbit's odd sprites: 8,9,10,11,10,9 */
#define voice_state(h)   MEMS16(0x80077598u + (u32)(h) * 8u)		/* SFX voice table, stride 8; -1 = voice finished */

extern s32 rand_(void);
extern s32 fn_80049f70(s32 angle);		/* sin, 4096 = 1.0 */
extern s32 fn_8004a040(s32 angle);		/* cos */
extern void billboard_draw(u32 r, u32 g, u32 b, const s16 *pos, s32 u, s32 v, u32 clut, s32 w, s32 h,
			   u32 tpage, s32 size, s32 blend, u32 ot);		/* 0x80036030 */
extern void fn_80036288(u32 r, u32 g, u32 b, const s16 *pos, s32 u, s32 v, u32 clut, s32 w, s32 h,
			u32 tpage, s32 size, s32 blend, u32 ot);		/* horizontally mirrored billboard_draw */
extern void fn_80034fc8(void);			/* per-frame sound/sequence tick */
extern s32 fn_80035204(u16 id, s16 a, s16 b, s16 c);	/* start SFX `id`; returns a voice handle */
extern void set_rot_matrix(const MATRIX *m);
extern void set_trans_matrix(const MATRIX *m);
extern s32 vec3_dot_s16(const s32 a[3], const s32 b[3]);	/* 0x80019da4 */
extern void vec3_scale_down(const s32 v[3], s32 out[3]);	/* 0x80019e58 */
extern void fx_burst5_update(void *ch);		/* 0x8001be08, kind 7 */
extern void fx_burst8_update(void *ch);		/* 0x8001c19c, kind 8 */
extern void fx_spark_init(void *ch, s32 last);	/* 0x8001c6e8 */
extern void fx_spark_fade(void *ch, s32 last);	/* 0x8001ca64 */
extern void fx_ring_draw(void *ch);		/* 0x8001cd48 */

/* ---- effect record layout ------------------------------------------------- */

/* One effect record, stride 0x4c, ten of them from CH_FX_BASE.  Names follow the particle kinds. */
typedef struct FxPart {
	s32 pos[3];	/* +0x00 world x,y,z (billboard takes the low 16 bits) */
	s32 pad0c[5];	/* +0x0c */
	s32 shade;	/* +0x20 brightness 0..0xff, drives r=g=b of the sprite */
	s32 f24;	/* +0x24 */
	s32 f28;	/* +0x28 */
	s32 radius;	/* +0x2c distance from the anchor */
	s32 angle;	/* +0x30 4096 = 360 deg */
	s32 frame;	/* +0x34 sprite cell / animation frame (burst kinds: angle jitter) */
	s32 age;	/* +0x38 ticks alive (burst kinds: shade-in progress) */
	s32 tick;	/* +0x3c frame-advance / spawn timer */
	s32 index;	/* +0x40 particle number */
	s32 size;	/* +0x44 sprite size argument of billboard_draw (0x100 = 1.0 at distance 0x...) */
	s32 blend;	/* +0x48 semi-transparency argument: 0 = opaque, n >= 1 = mode n-1; burst kinds: spawn delay */
} FxPart;		/* 0x4c */

/* Sprite cell: texture window of one frame (u,v bytes, w,h pixels), 8 cells at CharStruct+0x46f0. */
typedef struct FxCell {
	u16 u, v;
	s16 w, h;
} FxCell;

#define FX_PART(ch, i)   ((FxPart *)((u8 *)(ch) + CH_FX_BASE + (u32)(i) * 0x4c))
#define FX_CELLS(ch)     ((FxCell *)((u8 *)(ch) + 0x46f0))
#define FX_KIND(ch)      CH_PTR(ch, s32, 0x4730)	/* 0 = none */
#define FX_FIRST(ch)     CH_PTR(ch, s32, 0x4734)	/* first live particle (kind 2/0x66) / ring stage (kinds 4+) */
#define FX_COUNT(ch)     CH_PTR(ch, s32, 0x4738)	/* particles activated so far */
#define FX_VARIANT(ch)   CH_PTR(ch, s32, 0x473c)	/* kind 2: 0 or 7 (selects the cell/CLUT set); kind 4..8: set by init */
#define FX_TIMER(ch)     CH_PTR(ch, s32, 0x4740)
#define FX_ANCHOR(ch)    ((s16 *)((u8 *)(ch) + 0x4744))	/* s16[3] burst anchor x,y,z */
#define FX_VOICE(ch)     CH_PTR(ch, u16, 0x474c)	/* SFX voice handle (kind 1) */
#define FX_VOICE_ON(ch)  CH_PTR(ch, u8, 0x474e)
#define FX_SFX_DONE(ch)  CH_PTR(ch, u8, 0x474f)
#define CH_FX_INTENSITY  0x43bc	/* s32 scales the kind 4-8 duration limit (inferred: enthusiasm/combo level) */

/* ring control record = slot 0 (fields shared with b_8001be08_fx.c: r +0x20, g +0x24, b +0x28, scale +0x2c) */
#define RING_R(ch)       FX_PART(ch, 0)->shade
#define RING_G(ch)       FX_PART(ch, 0)->f24
#define RING_B(ch)       FX_PART(ch, 0)->f28
#define RING_LIMIT(ch)   FX_PART(ch, 0)->radius
#define RING_TICK(ch)    FX_PART(ch, 0)->tick
#define RING_PHASE(ch)   FX_PART(ch, 0)->blend

/* One billboard from the effect atlas: CLUT = fx_tex[1].clut + clut_off, tpage = fx_tex[0].tpage. */
static void fx_sprite(u32 shade, const s16 *pos, s32 u, s32 v, u32 clut_off, s32 w, s32 h, s32 size, s32 blend, int flipped)
{
	u32 clut = (fx_tex[1].clut + clut_off) & 0xffff;

	if (flipped)
		fn_80036288(shade, shade, shade, pos, (s8)u, (s8)v, clut, w, h, fx_tex[0].tpage, size, blend, ot_head);
	else
		billboard_draw(shade, shade, shade, pos, (s8)u, (s8)v, clut, w, h, fx_tex[0].tpage, size, blend, ot_head);
}

/* ---- start / stop / dispatch --------------------------------------------- */

/*
 * 0x80019f20 fx_start - start effect `kind` on a dancer: kind word, then the kind's init.
 * 1 -> fx_orbit_init, 2 -> variant 0 + fx_rise_init, 3 -> fx_flash_init, 4..8 -> fx_burst_init,
 * 0x66 -> variant 7 + fx_rise_init.  Other kinds only set the kind word.
 */
void fx_start(void *ch, s32 kind)
{
	extern void fx_flash_init(void *ch), fx_orbit_init(void *ch), fx_burst_init(void *ch), fx_rise_init(void *ch);

	FX_KIND(ch) = kind;
	if (kind == 3) {
		fx_flash_init(ch);
		return;
	}
	if (kind < 4) {
		if (kind == 1) {
			fx_orbit_init(ch);
			return;
		}
		if (kind != 2)
			return;
		FX_VARIANT(ch) = 0;
	} else {
		if (kind < 9) {
			fx_burst_init(ch);
			return;
		}
		if (kind != 0x66)
			return;
		FX_VARIANT(ch) = 7;
	}
	FX_TIMER(ch) = 0;
	fx_rise_init(ch);
}

/* 0x8001a1f4 fx_stop - clear the effect kind. */
void fx_stop(void *ch)
{
	FX_KIND(ch) = 0;
}

/*
 * 0x80019fcc fx_dispatch - per-frame effect update + draw for one dancer.  Loads VIEW as the
 * GTE rotation/translation (the billboards project through it), then by kind:
 *   1 fx_orbit_update   2/0x66 loop fx_rise_particle over [first, count) then count = timer / 6 (max 8)
 *   3 fx_flash_update   4 fx_ring_fade   5 fx_ring_fade2   6 fx_burst4_update   7/8 b_8001be08_fx.c
 * Kinds 4..8 then draw the ring (fx_ring_draw).
 */
void fx_dispatch(void *ch)
{
	extern void fx_orbit_update(void *ch), fx_flash_update(void *ch), fx_ring_fade(void *ch);
	extern void fx_ring_fade2(void *ch), fx_burst4_update(void *ch), fx_rise_particle(void *ch, s32 i);
	s32 kind = FX_KIND(ch);

	if (kind == 0)
		return;
	fn_80034fc8();
	set_rot_matrix(view_matrix);
	set_trans_matrix(view_matrix);
	switch (kind) {
	case 1:
		fx_orbit_update(ch);
		return;
	case 2:
	case 0x66:
		for (s32 i = FX_FIRST(ch); i < FX_COUNT(ch); i++)
			fx_rise_particle(ch, i);
		if (game_paused == 0) {
			FX_TIMER(ch) += frame_dt;
			FX_COUNT(ch) = FX_TIMER(ch) / 6;
		}
		if (FX_COUNT(ch) >= 9)
			FX_COUNT(ch) = 8;
		return;
	case 3:
		fx_flash_update(ch);
		return;
	case 4:
		fx_ring_fade(ch);
		break;
	case 5:
		fx_ring_fade2(ch);
		break;
	case 6:
		fx_burst4_update(ch);
		break;
	case 7:
		fx_burst5_update(ch);
		break;
	case 8:
		fx_burst8_update(ch);
		break;
	default:
		return;
	}
	fx_ring_draw(ch);
}

/* ---- kind 2 / 0x66: rising sparkles ----------------------------------------- */

/*
 * 0x8001a1fc fx_rise_init - variant 0: one sprite cell (u 0x60, v 0x40, 0x20 x 0x18) and the
 * SFX-pending flag cleared.  Variant 7: cells 0-2 at u = 0x18/0x30/0x48 (v 0x48, 0x18 x 0x18),
 * cell 3 (0,0x58), cells 4-5 (u 0/0x18, v 0x60, 0x18 x 0x20), cell 6 (0x48,0x60, 0x10 x 0x20),
 * cell 7 (0,0x70, 0x18 x 0x18).  Then the 8 particles: shade 0x80, y = CH_FLOOR_Y, radius/age/tick
 * 0, index i, size 0x28, blend 0, random frame 0..7, angle 0x1000 for even i and 0 for odd.
 */
void fx_rise_init(void *ch)
{
	FxCell *cells = FX_CELLS(ch);

	if (FX_VARIANT(ch) == 0) {
		cells[0] = (FxCell){ 0x60, 0x40, 0x20, 0x18 };
		FX_SFX_DONE(ch) = 0;
	} else {
		for (int k = 0; k < 3; k++)
			cells[k] = (FxCell){ (u16)(0x18 + 0x18 * k), 0x48, 0x18, 0x18 };
		cells[3] = (FxCell){ 0, 0x58, 0x18, 0x18 };
		cells[4] = (FxCell){ 0, 0x60, 0x18, 0x20 };
		cells[5] = (FxCell){ 0x18, 0x60, 0x18, 0x20 };
		cells[6] = (FxCell){ 0x48, 0x60, 0x10, 0x20 };
		cells[7] = (FxCell){ 0, 0x70, 0x18, 0x18 };
	}
	for (s32 i = 0; i < 8; i++) {
		FxPart *p = FX_PART(ch, i);

		p->shade = 0x80;
		p->radius = 0;
		p->age = 0;
		p->tick = 0;
		p->index = i;
		p->size = 0x28;
		p->blend = 0;
		p->pos[1] = CH_PTR(ch, s32, CH_FLOOR_Y);
		p->frame = rand_() % 8;
		p->angle = (i & 1) == 0 ? 0x1000 : 0;
	}
	FX_FIRST(ch) = 0;
	FX_COUNT(ch) = 0;
	FX_TIMER(ch) = 0;
}

/*
 * 0x8001a3b8 fx_rise_particle - update (unless paused) and draw particle i of kind 2/0x66.
 * Update: age/tick += dt; the frame advances every 9 ticks (wraps at 8); size += 2*dt (variant 0)
 * or 4*dt; the angle turns 100/tick (even i down, odd i up, wrapping at 0x1000); radius += 0x10*dt;
 * after age 0x1e the particle goes semi-transparent (blend 2) and shade -= 8*dt, and when shade
 * hits 0 the first-live index moves past it; position = root + (sin, rising y, -cos) * radius.
 * When FX_FIRST reaches 8 the effect ends.  Draw: variant 0 = cell 0 (plus the SFX 0x20 once);
 * variant 7 = cell[frame]; a second additive layer (CLUT row 0x340, blend 3, shade = index/2)
 * is drawn once age > 0x18.
 */
void fx_rise_particle(void *ch, s32 i)
{
	FxPart *p = FX_PART(ch, i);
	s16 pos[3];
	s32 variant = FX_VARIANT(ch);
	const FxCell *cell;

	if (game_paused == 0) {
		p->age += frame_dt;
		p->tick += frame_dt;
		if (p->tick > 8)
			p->frame++;
		if (p->frame == 8) {
			p->frame = 0;
			p->tick = 0;
		}
		p->size += variant == 0 ? frame_dt << 1 : frame_dt << 2;
		if ((p->index & 1) == 0) {
			p->angle += frame_dt * -100;
			if (p->angle < 0)
				p->angle += 0x1000;
		} else {
			p->angle += frame_dt * 100;
			if (p->angle > 0x1000)
				p->angle -= 0x1000;
		}
		p->radius += frame_dt * 0x10;
		if (p->age > 0x1e) {
			p->blend = 2;
			p->shade += frame_dt * -8;
		}
		if (p->shade < 0) {
			p->shade = 0;
			FX_FIRST(ch) = p->index + 1;
		}
		p->pos[0] = ((fn_80049f70(p->angle) * p->radius) >> 12) + CH_PTR(ch, s32, CH_ROOT_POS);
		p->pos[1] += frame_dt * 0x20;
		p->pos[2] = CH_PTR(ch, s32, CH_ROOT_POS + 8) - ((fn_8004a040(p->angle) * p->radius) >> 12);
	}
	if (FX_FIRST(ch) == 8)
		FX_KIND(ch) = 0;

	pos[0] = (s16)p->pos[0];
	pos[1] = (s16)p->pos[1];
	pos[2] = (s16)p->pos[2];
	cell = variant == 0 ? &FX_CELLS(ch)[0] : &FX_CELLS(ch)[p->frame];
	fx_sprite((u8)p->shade, pos, cell->u, cell->v, (u32)variant * 0x40, cell->w, cell->h, p->size, p->blend, 0);
	if (p->age > 0x18)
		fx_sprite((p->index / 2) & 0xff, pos, cell->u, cell->v, 0x340, cell->w, cell->h, p->size, 3, 0);
	if (variant == 0 && FX_SFX_DONE(ch) == 0) {
		fn_80035204(0x20, -1, -1, -1);
		FX_SFX_DONE(ch) = 1;
	}
}

/* ---- kind 1: orbiting sprites ------------------------------------------------ */

/* Position 2 units along the head node's local Y axis from its world translation (node = id): the top of the head. */
static void fx_head_top(void *ch, u32 id, s32 out[3])
{
	const MATRIX *w = (const MATRIX *)((u8 *)ch + CH_NODES + id * 0x100 + 0x2c);

	out[0] = w->t[0] + w->m[0][1] * 2;
	out[1] = w->t[1] + w->m[1][1] * 2;
	out[2] = w->t[2] + w->m[2][1] * 2;
}

/*
 * 0x8001a918 fx_orbit_init - cells 0-2: u = 0x28/0x38/0x48, v = 0x38, 0x10 x 0x10.  Eight
 * particles at the head top: shade 0x80, angle i * 0x200, radius 200, age/tick/frame/blend 0,
 * index i, size 0x14 (even) / 0x28 (odd).  SFX voice and flag cleared.
 */
void fx_orbit_init(void *ch)
{
	FxCell *cells = FX_CELLS(ch);
	s32 top[3];

	for (int k = 0; k < 3; k++)
		cells[k] = (FxCell){ (u16)(0x28 + 0x10 * k), 0x38, 0x10, 0x10 };
	for (s32 i = 0; i < 8; i++) {
		FxPart *p = FX_PART(ch, i);

		fx_head_top(ch, CH_PTR(ch, u8, CH_HEAD_NODE_A), top);
		p->pos[0] = top[0];
		p->pos[1] = top[1];
		p->pos[2] = top[2];
		p->shade = 0x80;
		p->angle = i << 9;
		p->radius = 200;
		p->age = 0;
		p->tick = 0;
		p->index = i;
		p->blend = 0;
		p->frame = 0;
		p->size = (i & 1) == 0 ? 0x14 : 0x28;
	}
	CH_PTR(ch, u16, 0x474c) = 0;
	FX_VOICE_ON(ch) = 0;
}

/*
 * 0x8001aa2c fx_orbit_update - update and draw kind 1 for all 8 particles.
 * Update (unless paused; a zero frame_dt is forced to 2 first, as in the original): age/tick += dt;
 * angle += 0x16*dt (wraps at 0x1000); radius += 4*dt; even particles: size += 2*dt, frame = (age/8)&1;
 * odd particles: size drifts +4*dt / -2*dt on a 0x1a-tick square wave, the frame advances every 11 ticks
 * (0..5 cycle); after age 0x50 blend = 2 and shade -= 4*dt (clamped at 0).  Position = head-top anchor
 * + (sin, 0, -cos) * radius (anchor y).  Draw: each particle's apparent movement is normalised and
 * dotted with the camera matrix row 0 (screen right); a negative dot draws the mirrored sprite.
 * Even particles use cells[frame] with CLUT row 0x180 and play SFX 0xe (re-armed when the voice ends);
 * odd particles use cell 2 with CLUT row from fx_clut_cycle[frame].  A second layer (CLUT 0x340,
 * blend 3) is drawn once age > 0x18.  The effect ends when particle 7's shade reaches 0.
 */
void fx_orbit_update(void *ch)
{
	s32 anchor[3];
	s32 dots[8] = { 0 };	/* uninitialised while paused in the original; 0 selects the normal sprite */
	s32 right[3];

	fx_head_top(ch, CH_PTR(ch, u8, CH_HEAD_NODE_A), anchor);
	FX_TIMER(ch) += frame_dt;
	right[0] = cam_matrix->m[0][0];
	right[1] = cam_matrix->m[0][1];
	right[2] = cam_matrix->m[0][2];
	if (game_paused == 0) {
		for (s32 i = 0; i < 8; i++) {
			FxPart *p = FX_PART(ch, i);
			s32 old[3], delta[3], norm[3];

			if (frame_dt == 0)
				frame_dt = 2;
			p->age += frame_dt;
			p->tick += frame_dt;
			old[0] = p->pos[0];
			old[1] = p->pos[1];
			old[2] = p->pos[2];
			p->angle += frame_dt * 0x16;
			if (p->angle > 0x1000)
				p->angle -= 0x1000;
			p->radius += frame_dt * 4;
			if ((p->index & 1) == 0) {
				p->size += frame_dt * 2;
				p->frame = (p->age / 8) & 1;
			} else {
				if ((p->age / 0x1a & 1) == 0)
					p->size += frame_dt * 4;
				else
					p->size += frame_dt * -2;
				if (p->tick > 10) {
					p->tick = 0;
					p->frame++;
				}
				if (p->frame > 5)
					p->frame = 0;
			}
			if (p->age > 0x50) {
				p->blend = 2;
				p->shade += frame_dt * -4;
			}
			if (p->shade < 0)
				p->shade = 0;
			p->pos[0] = ((fn_80049f70(p->angle) * p->radius) >> 12) + anchor[0];
			p->pos[2] = anchor[2] - ((fn_8004a040(p->angle) * p->radius) >> 12);
			p->pos[1] = anchor[1];
			delta[0] = old[0] - p->pos[0];
			delta[1] = old[1] - p->pos[1];
			delta[2] = old[2] - p->pos[2];
			vec3_scale_down(delta, norm);
			dots[i] = vec3_dot_s16(norm, right);
		}
	}
	set_rot_matrix(view_matrix);
	set_trans_matrix(view_matrix);
	for (s32 i = 0; i < 8; i++) {
		FxPart *p = FX_PART(ch, i);
		s16 pos[3];

		pos[0] = (s16)p->pos[0];
		pos[1] = (s16)p->pos[1];
		pos[2] = (s16)p->pos[2];
		if ((p->index & 1) == 0) {
			const FxCell *c = &FX_CELLS(ch)[p->frame];

			fx_sprite((u8)p->shade, pos, c->u, c->v, 0x180, c->w, c->h, p->size, p->blend, dots[i] < 0);
			if (p->age > 0x18)
				fx_sprite((u8)p->shade, pos, c->u, c->v, 0x340, c->w, c->h, p->size, 3, dots[i] < 0);
			if (FX_VOICE_ON(ch) == 0) {
				FX_VOICE(ch) = (u16)fn_80035204(0xe, -1, -1, -1);
				FX_VOICE_ON(ch) = 1;
			}
			if (voice_state(FX_VOICE(ch)) == -1)
				FX_VOICE_ON(ch) = 0;
		} else {
			const FxCell *c = &FX_CELLS(ch)[2];

			fx_sprite((u8)p->shade, pos, c->u, c->v, (u32)fx_clut_cycle[p->frame] * 0x40, c->w, c->h, p->size, p->blend, 0);
			if (p->age > 0x18)
				fx_sprite((u8)p->shade, pos, c->u, c->v, 0x340, c->w, c->h, p->size, 3, 0);
		}
	}
	if (FX_PART(ch, 7)->shade == 0)
		FX_KIND(ch) = 0;
}

/* ---- kind 3: single flash ----------------------------------------------------- */

/*
 * 0x8001b244 fx_flash_init - cell 0: u 0, v 0x48, 0x10 x 0x10.  Slot 0 = the flash: at the dancer
 * (x, y, z of CH_ROOT_POS), shade 0xff, size 0x14, blend 2.
 */
void fx_flash_init(void *ch)
{
	FxPart *p = FX_PART(ch, 0);

	FX_CELLS(ch)[0] = (FxCell){ 0, 0x48, 0x10, 0x10 };
	p->pos[0] = CH_PTR(ch, s32, CH_ROOT_POS);
	p->pos[1] = CH_PTR(ch, s32, CH_ROOT_POS + 4);
	p->shade = 0xff;
	p->size = 0x14;
	p->blend = 2;
	p->pos[2] = CH_PTR(ch, s32, CH_ROOT_POS + 8);
}

/*
 * 0x8001b294 fx_flash_update - unless paused: size += 0x32*dt, shade -= 0x10*dt; at shade < 0 the
 * effect ends.  Draws the flash with CLUT row 0x300.
 */
void fx_flash_update(void *ch)
{
	FxPart *p = FX_PART(ch, 0);
	const FxCell *c = &FX_CELLS(ch)[0];
	s16 pos[3];

	if (game_paused == 0) {
		p->size += frame_dt * 0x32;
		p->shade += frame_dt * -0x10;
		if (p->shade < 0) {
			p->shade = 0;
			FX_KIND(ch) = 0;
		}
	}
	pos[0] = (s16)p->pos[0];
	pos[1] = (s16)p->pos[1];
	pos[2] = (s16)p->pos[2];
	fx_sprite((u8)p->shade, pos, c->u, c->v, 0x300, c->w, c->h, p->size, p->blend, 0);
}

/* ---- kinds 4..8: ring + sparks ---------------------------------------------------- */

/*
 * 0x8001b390 fx_burst_init - init for kinds 4..8 (called from fx_start).  By kind:
 *   4: ring tick = 0, limit = intensity * 300
 *   5: limit = intensity * 400, fx_spark_init(ch, 5)
 *   6: limit = intensity * 500, fx_spark_angles(ch, 4)
 *   7/8: limit = intensity * 600, fx_spark_angles(ch, 8)
 * Then common state: sprite cell 0 = (u 0x58, v 0x60, 0x30 x 0x30), ring r/g/b, phase, spark timer
 * = 0, count = 2, stage = 0, anchor = dancer position, shifted in x by -/+0x20 (stage 11) or -/+0x100 for the
 * kind-10 left/right couple characters (CharStruct word 0 == 0x000a0000 / 0x010a0000).
 */
void fx_burst_init(void *ch)
{
	extern void fx_spark_angles(void *ch, s32 n);
	s32 kind = FX_KIND(ch);
	u32 id = CH_PTR(ch, u32, 0) & 0xffff0000u;
	s32 shift;

	switch (kind) {
	case 4:
		FX_PART(ch, 0)->tick = 0;
		RING_LIMIT(ch) = CH_PTR(ch, s32, CH_FX_INTENSITY) * 300;
		break;
	case 5:
		RING_LIMIT(ch) = CH_PTR(ch, s32, CH_FX_INTENSITY) * 400;
		fx_spark_init(ch, 5);
		break;
	case 6:
		RING_LIMIT(ch) = CH_PTR(ch, s32, CH_FX_INTENSITY) * 500;
		fx_spark_angles(ch, 4);
		break;
	case 7:
	case 8:
		RING_LIMIT(ch) = CH_PTR(ch, s32, CH_FX_INTENSITY) * 600;
		fx_spark_angles(ch, 8);
		break;
	default:
		break;
	}
	FX_CELLS(ch)[0] = (FxCell){ 0x58, 0x60, 0x30, 0x30 };
	RING_R(ch) = 0;
	RING_G(ch) = 0;
	RING_B(ch) = 0;
	RING_PHASE(ch) = 0;
	FX_PART(ch, 0)->age = 0;
	FX_PART(ch, 1)->tick = 0;
	FX_COUNT(ch) = 2;
	FX_FIRST(ch) = 0;
	FX_ANCHOR(ch)[0] = (s16)CH_PTR(ch, s32, CH_ROOT_POS);
	FX_ANCHOR(ch)[1] = (s16)CH_PTR(ch, s32, CH_ROOT_POS + 4);
	FX_ANCHOR(ch)[2] = (s16)CH_PTR(ch, s32, CH_ROOT_POS + 8);
	if (id == 0x000a0000u)
		shift = stage_id == STAGE_SPECIAL ? -0x20 : -0x100;
	else if (id == 0x010a0000u)
		shift = stage_id == STAGE_SPECIAL ? 0x20 : 0x100;
	else
		return;
	FX_ANCHOR(ch)[0] = (s16)(CH_PTR(ch, s32, CH_ROOT_POS) + shift);
}

/*
 * 0x8001b57c fx_spark_angles - seed sparks 1..n (n = 4 or 8) of a burst.  For each spark: shade 0x80,
 * size 0x80 (0xa0 in kind 8), frame jitter (0x4000 - rand()) >> 7, spawn delay rand() % 10.
 * Angle/radius tables (EXE words at 0x80010194 {0x200,0x600,0xa00,0xe00} and 0x800101a4
 * {0,0x400,0x800,0xc00}): the working table is a copy of the source with entries r1 and r2 replaced
 * by the source's r2 and r1 (the "swap" reads the source table, so repeats are possible).
 *   n == 4 : radius 0x348 (all), angles from the diagonal table, swap (r1,r2)
 *   n == 8 : sparks 1..4: axis table (swap r1,r2), radius 0x488 (0x348 if kind 7);
 *            sparks 5..8: diagonal table (swap r3,r4), radius 0x528 (0x488 if kind 7)
 */
void fx_spark_angles(void *ch, s32 n)
{
	static const s32 diag[4] = { 0x200, 0x600, 0xa00, 0xe00 };
	static const s32 axis[4] = { 0x000, 0x400, 0x800, 0xc00 };
	s32 r1 = rand_() % 4;
	s32 r2 = rand_() % 4;
	s32 r3 = rand_() % 4;
	s32 r4 = rand_() % 4;
	s32 work[4], work2[4];

	for (s32 i = 1; i < n + 1; i++) {
		FxPart *p = FX_PART(ch, i);

		p->shade = 0x80;
		p->size = FX_KIND(ch) == 8 ? 0xa0 : 0x80;
		p->frame = (0x4000 - rand_()) >> 7;
		p->blend = rand_() % 10;
		if (n == 4) {
			p->radius = 0x348;
			for (int k = 0; k < 4; k++)
				work[k] = diag[k];
			work[r1] = diag[r2];
			work[r2] = diag[r1];
			p->angle = work[i - 1];
		} else if (i < 5) {
			p->radius = FX_KIND(ch) == 7 ? 0x348 : 0x488;
			for (int k = 0; k < 4; k++)
				work[k] = axis[k];
			work[r1] = axis[r2];
			work[r2] = axis[r1];
			p->angle = work[i - 1];
		} else {
			p->radius = FX_KIND(ch) == 7 ? 0x488 : 0x528;
			for (int k = 0; k < 4; k++)
				work2[k] = diag[k];
			work2[r3] = diag[r4];
			work2[r4] = diag[r3];
			p->angle = work2[i - 5];
		}
	}
}

/*
 * 0x8001b8d4 fx_ring_fade (kind 4) - phase 0: ring g += 2*dt (max 0x10), ring r += 0x20*dt (max 0xff)
 * and at 0xff switch to phase 1.  Phase 1: every 5th tick ring g -= dt (min 0), ring r -= 4*dt; at r < 0
 * the effect ends.
 */
void fx_ring_fade(void *ch)
{
	if (RING_PHASE(ch) == 0) {
		RING_G(ch) += frame_dt * 2;
		if (RING_G(ch) > 0x10)
			RING_G(ch) = 0x10;
		RING_R(ch) += frame_dt * 0x20;
		if (RING_R(ch) > 0xff) {
			RING_R(ch) = 0xff;
			RING_PHASE(ch) = 1;
		}
		return;
	}
	RING_TICK(ch) += frame_dt;
	if (RING_TICK(ch) > 4) {
		RING_G(ch) -= frame_dt;
		if (RING_G(ch) < 0)
			RING_G(ch) = 0;
		RING_TICK(ch) = 0;
	}
	RING_R(ch) += frame_dt * -4;
	if (RING_R(ch) < 0) {
		RING_R(ch) = 0;
		RING_PHASE(ch) = 0;
		FX_KIND(ch) = 0;
	}
}

/*
 * 0x8001b9ac fx_ring_fade2 (kind 5) - phase 0: ring r += 0x18*dt (max 0xff), ring b += 0x18*dt, at b = 0xff
 * switch to phase 1.  Phase 1: r and b -= 4*dt; at b < 0 back to phase 0 (the effect itself is ended by
 * fx_spark_fade).  Then fx_spark_fade(ch, 5).
 */
void fx_ring_fade2(void *ch)
{
	if (RING_PHASE(ch) == 0) {
		RING_R(ch) += frame_dt * 0x18;
		if (RING_R(ch) > 0xff)
			RING_R(ch) = 0xff;
		RING_B(ch) += frame_dt * 0x18;
		if (RING_B(ch) > 0xff) {
			RING_B(ch) = 0xff;
			RING_PHASE(ch) = 1;
		}
	} else {
		RING_R(ch) += frame_dt * -4;
		if (RING_R(ch) < 0)
			RING_R(ch) = 0;
		RING_B(ch) += frame_dt * -4;
		if (RING_B(ch) < 0) {
			RING_B(ch) = 0;
			RING_PHASE(ch) = 0;
		}
	}
	fx_spark_fade(ch, 5);
}

/*
 * 0x8001ba88 fx_burst4_update (kind 6) - four sparks flying out from the anchor and fading.
 * The anchor x is shifted by -/+0x20 (stage 11) or -/+0x100 for the couple characters exactly as in
 * fx_burst_init.  Ring phase 0: ring g += 6*dt (max 0x40), ring b += 0x18*dt, at 0xff -> phase 1.
 * Phase 1: g -= dt, b -= 3*dt; at b < 0 phase 0 and the effect ends.  Sparks 1..count-1 (count starts
 * at 2): radius -= 0x18*dt, shade -= 3*dt, size -= 4*dt (each min 0); position = anchor + (cos, sin) *
 * radius in the screen plane at angle + frame-jitter; drawn with CLUT row 0x180, blend 2.  A spark is
 * added whenever the spark timer exceeds the next spark's spawn delay (max 5 sparks).
 */
void fx_burst4_update(void *ch)
{
	s32 base_x = CH_PTR(ch, s32, CH_ROOT_POS);
	u32 id = CH_PTR(ch, u32, 0) & 0xffff0000u;
	const FxCell *c = &FX_CELLS(ch)[0];

	if (id == 0x000a0000u)
		base_x -= stage_id == STAGE_SPECIAL ? 0x20 : 0x100;
	else if (id == 0x010a0000u)
		base_x += stage_id == STAGE_SPECIAL ? 0x20 : 0x100;

	if (RING_PHASE(ch) == 0) {
		FX_PART(ch, 0)->f24 += frame_dt * 6;
		if (FX_PART(ch, 0)->f24 > 0x40)
			FX_PART(ch, 0)->f24 = 0x40;
		RING_B(ch) += frame_dt * 0x18;
		if (RING_B(ch) > 0xff) {
			RING_B(ch) = 0xff;
			RING_PHASE(ch) = 1;
		}
	} else {
		FX_PART(ch, 0)->f24 -= frame_dt;
		if (FX_PART(ch, 0)->f24 < 0)
			FX_PART(ch, 0)->f24 = 0;
		RING_B(ch) += frame_dt * -3;
		if (RING_B(ch) < 0) {
			RING_B(ch) = 0;
			RING_PHASE(ch) = 0;
			FX_KIND(ch) = 0;
		}
	}
	for (s32 i = 1; i < FX_COUNT(ch); i++) {
		FxPart *p = FX_PART(ch, i);
		s16 pos[3];

		p->radius += frame_dt * -0x18;
		if (p->radius < 0)
			p->radius = 0;
		p->shade += frame_dt * -3;
		if (p->shade < 0)
			p->shade = 0;
		p->size += frame_dt * -4;
		if (p->size < 0)
			p->size = 0;
		p->pos[0] = ((fn_8004a040(p->angle + p->frame) * p->radius) >> 12) + base_x;
		p->pos[1] = ((fn_80049f70(p->angle + p->frame) * p->radius) >> 12) + CH_PTR(ch, s32, CH_ROOT_POS + 4);
		pos[0] = (s16)p->pos[0];
		pos[1] = (s16)p->pos[1];
		pos[2] = (s16)CH_PTR(ch, s32, CH_ROOT_POS + 8);
		fx_sprite((u8)p->shade, pos, c->u, c->v, 0x180, c->w, c->h, p->size, 2, 0);
	}
	FX_PART(ch, 1)->tick += frame_dt;
	if (FX_PART(ch, FX_COUNT(ch))->blend < FX_PART(ch, 1)->tick) {	/* spawn delay of the next spark */
		FX_COUNT(ch)++;
		FX_PART(ch, 1)->tick = 0;
		if (FX_COUNT(ch) > 5)
			FX_COUNT(ch) = 5;
	}
}
