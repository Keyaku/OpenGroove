/*
 * b_8001be08_fx.c - per-dancer "spark burst" screen effects (effect kinds 7 and 8).
 *
 * Range 0x8001be08-0x80022204, slice "fx".  All five functions are reached from
 * 0x80019fcc (the per-dancer effect dispatcher, called by render_driver 0x80031138),
 * which switches on the effect kind word at obj+0x4730:
 *   kind 7 -> fx_burst5_update (0x8001be08), kind 8 -> fx_burst8_update (0x8001c19c),
 * and then always calls fx_ring_draw (0x8001cd48).
 * `obj` is the per-dancer WorkCel-side object (.claude/docs/formats/Animations.md "per-player anim struct";
 * obj+0x36f4/8/c is the dancer's world position, obj+0x4744 an SVECTOR used by the ring).
 * Role of the effect (a ring of sparks around the dancer plus a glow disc): not known,
 * judged from the code shape only; see .claude/docs/decomp/b_8001be08.md.
 */
#include "types.h"

/* ---- globals ------------------------------------------------------------ */
#define frame_dt          MEMS32(0x80077540)   /* frame delta in ticks (1 per 20 ms at 50 Hz, 2 at the 25 fps pace) */
#define ot_head            MEM32(0x8007753c)    /* current ordering table */
#define prim_pool         MEM32(0x80056d9c)    /* next free primitive address */
#define stage_ctx MEM32(0x80097a2c)    /* pointer to a byte; value 0x0b selects the narrow/shifted variant */
#define ring_points       ((volatile s32 *)(uintptr_t)0x800614a0u) /* 16 x {x, y, pad, pad} (stride 16) */
#define kyotu_tim_tbl     0x8005904cu          /* sprite-atlas record: u0 +0x0e, v0 +0x0f, tpage +0x16, clut +0xa4 */

/* Local constant tables copied from .rodata by fx_spark_init (0x80010194, 0x800101a4, 0x800101b4). */
static const s32 fx_angles_diag[4]   = { 0x200, 0x600, 0xa00, 0xe00 };          /* 0x80010194: 45-degree odd multiples */
static const s32 fx_angles_axis[4]   = { 0x000, 0x400, 0x800, 0xc00 };          /* 0x800101a4: 90-degree steps */
static const s32 fx_angles_fifth[5]  = { 0x333, 0x666, 0x999, 0xccc, 0xfff };   /* 0x800101b4: fifths of 4096 */

/*
 * One effect record, stride 0x4c.  The block at obj+0x4444 is an array of ten
 * of them: slot 0 is the ring colour/size record, slots 1..8 are sparks and
 * slot 9 is the effect control record.  Several scalars of the block live in
 * fields that slots 1 and 2 do not use in the same stage (overlays, by offset).
 */
typedef struct FxRec {
	s32 x;            /* +0x00 screen-space x (low 16 bits used) */
	s32 y;            /* +0x04 */
	u8  unk08[0x18];  /* +0x08..+0x1f never touched by these functions */
	s32 alpha;        /* +0x20 spark brightness 0..0x80 (slot 0: ring R) */
	s32 g;            /* +0x24 (slot 0: ring G) */
	s32 b;            /* +0x28 (slot 0: ring B; slot 1: glow brightness) */
	s32 radius;       /* +0x2c distance from the dancer (slot 0: ring scale) */
	s32 angle;        /* +0x30 base angle, 4096 per turn */
	s32 angle_spin;   /* +0x34 added to angle; never written here (slot 1: glow phase) */
	s32 f38;          /* +0x38 slot 1: stage timer; slot 2: stage-2 timer */
	s32 f3c;          /* +0x3c slot 1: spawn timer */
	s32 fading;       /* +0x40 0 = fading in, 1 = fading out (slot 9: effect kind, 0 = off) */
	s32 spin;         /* +0x44 sprite rotation/scale argument (slot 1: glow scale; slot 9: stage) */
	s32 spawn_delay;  /* +0x48 ticks before the NEXT spark appears (slot 0: ring phase; slot 9: spark count) */
} FxRec;

#define FX_BLOCK(obj)   ((volatile FxRec *)((u8 *)(obj) + 0x4444))
#define FX_KIND(blk)    ((blk)[9].fading)       /* obj+0x4730: 7, 8 ... 0 ends the effect */
#define FX_STAGE(blk)   ((blk)[9].spin)         /* obj+0x4734 */
#define FX_COUNT(blk)   ((blk)[9].spawn_delay)  /* obj+0x4738: slots 1..count-1 are live */
#define FX_RING_PHASE(blk) ((blk)[0].spawn_delay)
#define FX_SPAWN_TIMER(blk) ((blk)[1].f3c)      /* obj+0x44cc */
#define FX_STAGE_TIMER(blk) ((blk)[1].f38)      /* obj+0x44c8 */
#define FX_GLOW(blk)    ((blk)[1].b)            /* obj+0x44b8 */
#define FX_GLOW_PHASE(blk) ((blk)[1].angle_spin)/* obj+0x44c4 */
#define FX_GLOW_SCALE(blk) ((blk)[1].spin)      /* obj+0x44d4 */
#define FX_STAGE2_TIMER(blk) ((blk)[2].f38)     /* obj+0x4514 */
#define FX_LAST_ALPHA(blk) ((blk)[8].alpha)     /* obj+0x46c4 */

/* sprite frame parameters: slot 9 bytes +0,+2 and halfwords +4,+6 (obj+0x46f0..0x46f6) */
#define FX_SPR_U(blk)   (*(volatile u8 *)((u8 *)&(blk)[9] + 0))
#define FX_SPR_V(blk)   (*(volatile u8 *)((u8 *)&(blk)[9] + 2))
#define FX_SPR_W(blk)   (*(volatile s16 *)((u8 *)&(blk)[9] + 4))
#define FX_SPR_H(blk)   (*(volatile s16 *)((u8 *)&(blk)[9] + 6))

#define OBJ_S32(obj, off)  (*(volatile s32 *)((u8 *)(obj) + (off)))
#define OBJ_U32(obj, off)  (*(volatile u32 *)((u8 *)(obj) + (off)))
#define OBJ_U8(obj, off)   (*(volatile u8 *)((u8 *)(obj) + (off)))
#define OBJ_POS_X(obj)     OBJ_S32(obj, 0x36f4)
#define OBJ_POS_Y(obj)     OBJ_S32(obj, 0x36f8)
#define OBJ_POS_Z(obj)     OBJ_S32(obj, 0x36fc)

/* PolyG3 as laid out by libgpu (28 bytes). */
typedef struct PolyG3 {
	u32 tag;                 /* +0x00 */
	u8  r0, g0, b0, code;    /* +0x04 */
	s16 x0, y0;              /* +0x08 */
	u8  r1, g1, b1, pad1;    /* +0x0c */
	s16 x1, y1;              /* +0x10 */
	u8  r2, g2, b2, pad2;    /* +0x14 */
	s16 x2, y2;              /* +0x18 */
} PolyG3;

/* ---- callees in other ranges --------------------------------------------- */
extern int  rand_(void);                                                     /* 0x80050250 */
extern s32  fn_8004a040(s32 angle);   /* fixed-point (4096 = 1.0) trig of the angle: the X component of the unit vector */
extern s32  fn_80049f70(s32 angle);   /* the Y component */
extern s32  rot_trans_pers(void *vec, s16 *sxy, s32 *p, s32 *flag);          /* 0x8004b5d0; returns depth */
extern void billboard_draw(u32 r, u32 g, u32 b, const s16 *pos, s32 u0, s32 v0, u32 clut,
			   s32 w, s32 h, u32 tpage, s32 scale, s32 semi_trans, u32 ot); /* 0x80036030 */
extern void fn_8004fc00(void *prim);                  /* libgpu SetPolyG3 (sets the tag length and code) */
extern void fn_8004fb60(void *prim, s32 on);          /* libgpu SetSemiTrans */
extern u32  fn_8004fac0(s32 tp, s32 abr, s32 x, s32 y); /* libgpu GetTPage */
extern void fn_8004fd40(void *prim, s32 dfe, s32 dtd, u32 tpage); /* libgpu SetDrawMode */

void fx_spark_init(u8 *obj, s32 last);
void fx_spark_fade(u8 *obj, s32 last);

/* The same mirror shift every spark routine applies: obj word 0 high half 0x000a / 0x010a
 * moves the burst centre left / right (by 0x20 when *stage_ctx == 0x0b, else 0x100). */
static s32 fx_origin_x(u8 *obj)
{
	s32 x = OBJ_POS_X(obj);
	u32 mode_hi = OBJ_U32(obj, 0) & 0xffff0000u;
	u32 step = (*(volatile u8 *)(uintptr_t)stage_ctx == 0x0b) ? 0x20u : 0x100u;

	if (mode_hi == 0x000a0000u)
		x -= (s32)step;
	else if (mode_hi == 0x010a0000u)
		x += (s32)step;
	return x;
}

/* Place spark k on its circle: angle = angle + angle_spin, offset = trig * radius >> 12. */
static void fx_spark_position(u8 *obj, volatile FxRec *s, s32 origin_x)
{
	s32 a = s->angle + s->angle_spin;

	s->x = ((fn_8004a040(a) * s->radius) >> 12) + origin_x;
	s->y = ((fn_80049f70(s->angle + s->angle_spin) * s->radius) >> 12) + OBJ_POS_Y(obj);
}

/* Draw one spark (or the centre glow) as a billboard: grey level = bright, rotation/scale arg = scale. */
static void fx_draw_sprite(u8 *obj, s32 bright, s16 x, s16 y, s32 scale)
{
	volatile FxRec *blk = FX_BLOCK(obj);
	s16 pos[3];
	const volatile u8 *tab = (const volatile u8 *)(uintptr_t)kyotu_tim_tbl;

	pos[0] = x;
	pos[1] = y;
	pos[2] = (s16)OBJ_POS_Z(obj);
	billboard_draw((u8)bright, (u8)bright, (u8)bright, pos,
		       (u8)(tab[0x0e] + FX_SPR_U(blk)),
		       (u8)(tab[0x0f] + FX_SPR_V(blk)),
		       (u16)(*(const volatile u16 *)(tab + 0xa4) + 0x180),
		       FX_SPR_W(blk), FX_SPR_H(blk),
		       *(const volatile u16 *)(tab + 0x16),
		       scale, 2, ot_head);
}

/* Advance the spawn timer and open the next spark slot when its delay has elapsed. */
static void fx_spawn_step(volatile FxRec *blk, s32 max_count)
{
	FX_SPAWN_TIMER(blk) += frame_dt;
	if (blk[FX_COUNT(blk)].spawn_delay < FX_SPAWN_TIMER(blk)) {
		FX_COUNT(blk) = FX_COUNT(blk) + 1;
		FX_SPAWN_TIMER(blk) = 0;
		if (FX_COUNT(blk) > max_count)
			FX_COUNT(blk) = max_count;
	}
}

/* 0x8001be08 - effect kind 7: five-spark burst (angles = fifths of a turn). */
void fx_burst5_update(u8 *obj)
{
	volatile FxRec *blk = FX_BLOCK(obj);
	s32 origin_x = fx_origin_x(obj);
	s32 k;

	/* ring colour: only the G channel is driven; up to 0xff, then down at 3/tick */
	if (FX_RING_PHASE(blk) == 0) {
		blk[0].g += frame_dt * 0x10;
		if (blk[0].g > 0xff) {
			blk[0].g = 0xff;
			FX_RING_PHASE(blk) = 1;
		}
	} else {
		blk[0].g -= frame_dt * 3;
		if (blk[0].g < 0)
			blk[0].g = 0;
	}

	if (FX_STAGE(blk) == 0) {
		for (k = 1; k < FX_COUNT(blk); k++) {
			volatile FxRec *s = &blk[k];

			s->radius -= frame_dt * 0x28;
			if (s->radius < 0)
				s->radius = 0;
			s->alpha -= frame_dt * 3;
			if (s->alpha < 0) {
				s->alpha = 0;
				if (FX_LAST_ALPHA(blk) == 0)
					FX_STAGE(blk) = 1;
				FX_STAGE_TIMER(blk) = 0;
			}
			s->spin -= frame_dt * 3;
			if (s->spin < 0)
				s->spin = 0;
			fx_spark_position(obj, s, origin_x);
			fx_draw_sprite(obj, s->alpha, (s16)s->x, (s16)s->y, s->spin);
		}
		/* the original loop leaves the timer update outside the loop */
		FX_SPAWN_TIMER(blk) += frame_dt;
		if (blk[FX_COUNT(blk)].spawn_delay < FX_SPAWN_TIMER(blk)) {
			FX_COUNT(blk) = FX_COUNT(blk) + 1;
			FX_SPAWN_TIMER(blk) = 0;
			if (FX_COUNT(blk) >= 10)
				FX_COUNT(blk) = 9;
		}
	}
	if (FX_STAGE(blk) == 1) {
		if (FX_STAGE_TIMER(blk) == 0)
			fx_spark_init(obj, 5);
		fx_spark_fade(obj, 5);
		FX_STAGE_TIMER(blk) += frame_dt;
	}
}

/* 0x8001c19c - effect kind 8: eight-spark burst plus a growing/shrinking centre glow. */
void fx_burst8_update(u8 *obj)
{
	volatile FxRec *blk = FX_BLOCK(obj);
	s32 origin_x = fx_origin_x(obj);
	s32 k;

	/* ring colour: R and G fade up together (G decides the phase), then down at 6/tick */
	if (FX_RING_PHASE(blk) == 0) {
		blk[0].alpha += frame_dt * 0x10;
		if (blk[0].alpha > 0xff)
			blk[0].alpha = 0xff;
		blk[0].g += frame_dt * 0x10;
		if (blk[0].g > 0xff) {
			blk[0].g = 0xff;
			FX_RING_PHASE(blk) = 1;
		}
	} else {
		blk[0].alpha -= frame_dt * 6;
		if (blk[0].alpha < 0)
			blk[0].alpha = 0;
		blk[0].g -= frame_dt * 6;
		if (blk[0].g < 0)
			blk[0].g = 0;
	}

	if (FX_STAGE(blk) == 0) {
		for (k = 1; k < FX_COUNT(blk); k++) {
			volatile FxRec *s = &blk[k];

			s->radius -= frame_dt * 0x30;
			if (s->radius < 0)
				s->radius = 0;
			s->alpha -= frame_dt * 3;
			if (s->alpha < 0) {
				s->alpha = 0;
				if (FX_LAST_ALPHA(blk) == 0)
					FX_STAGE(blk) = 1;
				FX_STAGE_TIMER(blk) = 0;
			}
			s->spin -= frame_dt * 4;
			if (s->spin < 0)
				s->spin = 0;
			fx_spark_position(obj, s, origin_x);
			fx_draw_sprite(obj, s->alpha, (s16)s->x, (s16)s->y, s->spin);
		}
		FX_SPAWN_TIMER(blk) += frame_dt;
		if (blk[FX_COUNT(blk)].spawn_delay < FX_SPAWN_TIMER(blk)) {
			FX_COUNT(blk) = FX_COUNT(blk) + 1;
			FX_SPAWN_TIMER(blk) = 0;
			if (FX_COUNT(blk) >= 10)
				FX_COUNT(blk) = 9;
		}
	}
	if (FX_STAGE(blk) == 1) {
		if (FX_STAGE_TIMER(blk) == 0) {          /* entering the stage: reset the glow */
			FX_GLOW(blk) = 0;
			FX_GLOW_SCALE(blk) = 0;
			FX_GLOW_PHASE(blk) = 0;
		}
		if (FX_GLOW_PHASE(blk) == 0) {           /* grow */
			FX_GLOW(blk) += frame_dt * 8;
			if (FX_GLOW(blk) > 0x80) {
				FX_GLOW(blk) = 0x80;
				FX_GLOW_PHASE(blk) = 1;
			}
			FX_GLOW_SCALE(blk) += frame_dt * 0x20;
		} else {                                  /* shrink; at zero the 8 sparks are re-seeded */
			FX_GLOW_SCALE(blk) -= frame_dt * 0x20;
			FX_GLOW(blk) -= frame_dt * 8;
			if (FX_GLOW(blk) < 0) {
				FX_GLOW(blk) = 0;
				FX_STAGE2_TIMER(blk) = 0;
				FX_STAGE(blk) = 2;
			}
		}
		FX_STAGE_TIMER(blk) += frame_dt;
		fx_draw_sprite(obj, FX_GLOW(blk), (s16)origin_x, (s16)OBJ_POS_Y(obj), FX_GLOW_SCALE(blk));
	}
	if (FX_STAGE(blk) == 2) {
		if (FX_STAGE2_TIMER(blk) == 0)
			fx_spark_init(obj, 8);
		fx_spark_fade(obj, 8);
		FX_STAGE2_TIMER(blk) += frame_dt;
	}
}

/*
 * 0x8001c6e8 - seed sparks 1..last: angle from a shuffled table, radius, spawn delay.
 * last == 5: all sparks use the fifths table, radius 0x280, delay rand()%10 + 2.
 * last == 8: sparks 1..4 use the axis table (radius 0x280), sparks 5..8 the diagonal
 * table (radius 0x320); delay rand()%10.  The "shuffle" is the original's partial
 * swap, which reads the source tables, not the working copy (so it can duplicate
 * entries): P[i] = T[i]; P[a] = T[b]; P[b] = T[a] with a, b = rand()%4.
 */
void fx_spark_init(u8 *obj, s32 last)
{
	volatile FxRec *blk = FX_BLOCK(obj);
	s32 work[6] = { 0 };             /* P (sp+0x48): the original indexes it up to [4] for last == 5 */
	s32 work2[4] = { 0, 0, 0, 0 };   /* Q (sp+0x60) */
	s32 a = rand_() % 4;
	s32 b = rand_() % 4;
	s32 c = rand_() % 4;
	s32 d = rand_() % 4;
	s32 i;

	for (i = 1; i <= last; i++) {
		volatile FxRec *s = &blk[i];
		s32 delay;

		if (last == 5) {
			work[i - 1] = fx_angles_fifth[i - 1];
			work[a] = fx_angles_fifth[b];
			work[b] = fx_angles_fifth[a];
			s->radius = 0x280;
			s->angle = work[i - 1];
			delay = rand_() % 10 + 2;
		} else if (i < 5) {
			s->radius = 0x280;
			work[i - 1] = fx_angles_axis[i - 1];
			work[a] = fx_angles_axis[b];
			work[b] = fx_angles_axis[a];
			s->angle = work[i - 1];
			delay = rand_() % 10;
		} else {
			s->radius = 0x320;
			work2[i - 5] = fx_angles_diag[i - 5];
			work2[c] = fx_angles_diag[d];
			work2[d] = fx_angles_diag[c];
			s->angle = work2[i - 5];
			delay = rand_() % 10;
		}
		s->spawn_delay = delay;
		s->alpha = 0;
		s->spin = 0;
		s->fading = 0;
	}
	FX_SPAWN_TIMER(blk) = 0;
	FX_COUNT(blk) = 2;
}

/*
 * 0x8001ca64 - tail phase shared by both kinds: sparks 1..count-1 fade in (+8/tick to 0x80),
 * then out; when spark `last` has faded out completely the effect kind is cleared (effect over).
 */
void fx_spark_fade(u8 *obj, s32 last)
{
	volatile FxRec *blk = FX_BLOCK(obj);
	s32 origin_x = fx_origin_x(obj);
	s32 k;

	fx_spawn_step(blk, last + 1);
	for (k = 1; k < FX_COUNT(blk); k++) {
		volatile FxRec *s = &blk[k];

		if (s->fading == 0) {
			s->spin += frame_dt * 4;
			s->alpha += frame_dt * 8;
			if (s->alpha > 0x80) {
				s->alpha = 0x80;
				s->fading = 1;
			}
		} else {
			s->spin -= frame_dt * 4;
			s->alpha -= frame_dt * 8;
			if (s->alpha < 0) {
				s->alpha = 0;
				if (k == last)
					FX_KIND(blk) = 0;
			}
		}
		fx_spark_position(obj, s, origin_x);
		fx_draw_sprite(obj, s->alpha, (s16)s->x, (s16)s->y, s->spin);
	}
}

/* Add a primitive to the OT at `depth` (libgpu addPrim); the +0x10 / -0x150 slot offset is the original's. */
static void fx_add_prim(u32 *prim, s32 depth, int near_variant)
{
	u32 slot_addr = ot_head + (u32)depth * 4u + (near_variant ? (u32)-0x150 : 0x10u);
	volatile u32 *slot = (volatile u32 *)(uintptr_t)slot_addr;

	*prim = (*prim & 0xff000000u) | (*slot & 0x00ffffffu);
	*slot = (*slot & 0xff000000u) | ((u32)(uintptr_t)prim & 0x00ffffffu);
}

/*
 * 0x8001cd48 - draw the effect's ring: a 16-triangle gouraud fan (centre colour = slot 0 RGB,
 * rim black), semi-transparent, followed by a draw-mode packet, depth-sorted by the centre's depth.
 */
void fx_ring_draw(u8 *obj)
{
	volatile FxRec *blk = FX_BLOCK(obj);
	s16 sxy[2];
	s32 p[1];
	s32 flag;
	s32 depth;
	s32 scale;
	s32 i;
	int near_variant;

	depth = rot_trans_pers(obj + 0x4744, sxy, p, &flag);
	if (!((u32)(depth - 0x60) < 0x1000u && flag >= 0))
		return;

	near_variant = (*(volatile u8 *)(uintptr_t)stage_ctx == 0x0b) && OBJ_U8(obj, 5) == 0;
	scale = blk[0].radius / depth;
	for (i = 0; i < 16; i++) {
		s32 c = (fn_8004a040(i << 8) * scale) >> 12;

		ring_points[i * 4 + 0] = ((c << 9) / 320) + sxy[0];   /* x is squeezed by 512/320 */
		ring_points[i * 4 + 1] = ((fn_80049f70(i << 8) * scale) >> 12) + sxy[1];
	}
	for (i = 0; i < 16; i++) {
		u32 addr = prim_pool;
		PolyG3 *prim = (PolyG3 *)(uintptr_t)addr;

		prim_pool = addr + 0x1c;
		fn_8004fc00(prim);
		fn_8004fb60(prim, 1);
		prim->r0 = (u8)blk[0].alpha;
		prim->g0 = (u8)blk[0].g;
		prim->b0 = (u8)blk[0].b;
		prim->r1 = prim->g1 = prim->b1 = 0;
		prim->r2 = prim->g2 = prim->b2 = 0;
		prim->x0 = sxy[0];
		prim->y0 = sxy[1];
		prim->x1 = (s16)ring_points[i * 4 + 0];
		prim->y1 = (s16)ring_points[i * 4 + 1];
		prim->x2 = (s16)ring_points[(i + 1) * 4 + 0];
		prim->y2 = (s16)ring_points[(i + 1) * 4 + 1];
		if (i + 1 == 16) {                       /* wrap to the first point */
			prim->x2 = (s16)ring_points[0];
			prim->y2 = (s16)ring_points[1];
		}
		fx_add_prim((u32 *)prim, depth, near_variant);
	}
	{
		u32 addr = prim_pool;
		u32 *dr_mode = (u32 *)(uintptr_t)addr;

		prim_pool = addr + 8;
		fn_8004fd40(dr_mode, 1, 1, fn_8004fac0(0, 1, 0, 0) & 0xffff);
		fx_add_prim(dr_mode, depth, near_variant);
	}
}
