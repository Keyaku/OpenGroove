/*
 * d_80029fb0_lights.c - the three-light state animator (EXE 0x8002a314-0x8002ae9c).
 *
 * Three "lights" (index i = 0..2) each own three independently timed blends:
 *
 *   A  colour word     4 bytes (RGB + pad) lerped with the byte-triple blend 0x8004ab30
 *   B  colour matrix   32-byte libgte MATRIX; only the 3 rotation rows (+0..+0x11) are lerped
 *   C  direction euler 3 SVECTORs (8 bytes each); lerped per axis modulo 4096 (full turn)
 *
 * and the per-frame result is
 *
 *   dir_matrix[i]   = RotMatrix(C.out[0]) with row 1 overwritten by -row 0 and row 2
 *                     replaced by row 0 of RotMatrix(C.out[2])   (see light_anim_update)
 *   colour_matrix[i]= B.out
 *   back_colour[i]  = A.out
 *
 * Light 0 is written to the render context at the pointer stored at 0x80097a2c (+0x20/+0x40/+0x60); lights 1
 * and 2 are written to the four objects at 0x800693e8/0x800693ec (light 1) and
 * 0x800693f0/0x800693f4 (light 2) (pointers read from those addresses), at +0x4400/+0x4420/+0x4440, the latter two only when
 * their pointer is non-null.  The three outputs map onto the GTE light-direction matrix,
 * light-colour matrix and back colour (the consumers are not in this range).
 *
 * Nothing here is a skeleton root matrix (0x8002a388 is not a "3-root s5 binder").
 */
#include "types.h"

/* -------------------------------------------------------------------- types */

/* SVECTOR and MATRIX (libgte layouts) come from types.h. */

/* Output block for one light: this is also the layout at ctx+0x20 and at obj+0x4400. */
typedef struct {
	MATRIX dir_matrix;	/* +0x00 light directions (rows) */
	MATRIX colour_matrix;	/* +0x20 light colours */
	u32 back_colour;	/* +0x40 RGB bytes + pad */
} LightSet;

#define LIGHT_COUNT 3

/* ------------------------------------------------------------------ globals */

/* Per-light state arrays.  Interval 0 = blend idle. */
#define LIGHT_INTERVAL_EULER(i)		MEMS32(0x80069268u + (i) * 4)	/* C: frames */
#define LIGHT_INTERVAL_MATRIX(i)	MEMS32(0x80069278u + (i) * 4)	/* B: frames */
#define LIGHT_INTERVAL_COLOUR(i)	MEMS32(0x80069298u + (i) * 4)	/* A: frames */
#define LIGHT_CURSOR_EULER(i)		MEMS32(0x80069350u + (i) * 4)
#define LIGHT_CURSOR_MATRIX(i)		MEMS32(0x80069360u + (i) * 4)
#define LIGHT_CURSOR_COLOUR(i)		MEMS32(0x80069380u + (i) * 4)

#define LIGHT_COLOUR_CUR(i)	((u8 *)(uintptr_t)(0x80069370u + (i) * 4))
#define LIGHT_COLOUR_TGT(i)	((u8 *)(uintptr_t)(0x80069288u + (i) * 4))
#define LIGHT_MATRIX_CUR(i)	((MATRIX *)(uintptr_t)(0x800692f0u + (i) * 0x20))
#define LIGHT_MATRIX_TGT(i)	((MATRIX *)(uintptr_t)(0x80069208u + (i) * 0x20))
#define LIGHT_EULER_CUR(i)	((SVECTOR *)(uintptr_t)(0x800692a8u + (i) * 0x18))	/* 3 vectors */
#define LIGHT_EULER_TGT(i)	((SVECTOR *)(uintptr_t)(0x800691c0u + (i) * 0x18))	/* 3 vectors */

#define FRAME_DT		MEMS32(0x80077540u)	/* per-frame time step the cursors integrate */
#define RENDER_CTX		MEM32(0x80097a2cu)	/* active render context pointer */
#define DANCER_SLOTS		MEM32(0x800693e8u)
#define DANCER_SLOT_P1_COMP		MEM32(0x800693ecu)	/* optional (may be null) */
#define DANCER_SLOT_P2		MEM32(0x800693f0u)
#define DANCER_SLOT_P2_COMP		MEM32(0x800693f4u)	/* optional (may be null) */

#define LIGHT_CTX_OFFSET	0x20	/* LightSet inside the render context */
#define LIGHT_OBJ_OFFSET	0x4400	/* LightSet inside each light object */
#define BLEND_ONE		0x1000	/* 12-bit fixed point 1.0 */

/* ------------------------------------------------------------------ callees */

/* 0x8001dfac libgte RotMatrix: SVECTOR (4096 = 1 turn) -> rotation part of MATRIX. */
extern void RotMatrix(const SVECTOR *r, MATRIX *m);
/* 0x8004ab30 GTE weighted blend of two byte-triples: out = (a*w0 + b*w1) >> 12 per byte. */
extern void gte_blend_rgb(const u8 *a, const u8 *b, s32 w0, s32 w1, u8 *out);

/* ------------------------------------------------------------------ helpers */

/*
 * 0x8002a314 gte_lerp_s16x3 - out[k] = (a[k]*w0 + b[k]*w1) >> 12 for k = 0..2.
 *
 * GTE sequence: IR0 = w0, IR1..3 = a[0..2], GPF (sf=1) -> MAC = IR*IR0 >> 12;
 * IR0 = w1, IR1..3 = b[0..2], GPL (sf=1) -> MAC = ((MAC << 12) + IR*IR0) >> 12;
 * the three MAC values are stored as s16 (truncated, no saturation).
 */
static void gte_gpf(s32 ir0, const s16 *ir, s32 *mac)
{
	int k;
	for (k = 0; k < 3; k++)
		mac[k] = (s32)(((long long)ir[k] * ir0) >> 12);
}

static void gte_gpl(s32 ir0, const s16 *ir, s32 *mac)
{
	int k;
	for (k = 0; k < 3; k++)
		mac[k] = (s32)((((long long)mac[k] << 12) + (long long)ir[k] * ir0) >> 12);
}

void gte_lerp_s16x3(const s16 *a, const s16 *b, s32 w0, s32 w1, s16 *out)
{
	s32 mac[3];
	int k;

	gte_gpf(w0, a, mac);
	gte_gpl(w1, b, mac);
	for (k = 0; k < 3; k++)
		out[k] = (s16)mac[k];
}

/* Signed difference of two 4096-per-turn angles, wrapped to [-2048, 2047]. */
static s32 angle_delta(s16 target, s16 cur)
{
	return ((s32)((u32)(s32)(target - cur) << 20)) >> 20;
}

/* ---------------------------------------------------------------- functions */

/*
 * 0x8002a388 light_anim_update - advance the three lights' blends one frame and
 * publish the results.  Called once from scene_lights_set() (below) and, per frame, by
 * overlay code (the per-frame caller is in an overlay, inferred).
 *
 * The three output arrays live on the stack; for the matrix lerp case the
 * MATRIX translation part (+0x12..+0x1f) is NOT written and therefore carries
 * stack garbage into the published block (preserved, as in the disassembly).
 */
void light_anim_update(void)
{
	u32 colour_out[LIGHT_COUNT];
	MATRIX colour_matrix_out[LIGHT_COUNT];
	SVECTOR euler_out[LIGHT_COUNT][3];
	MATRIX dir_matrix[LIGHT_COUNT];
	MATRIX tmp;
	int i;

	for (i = 0; i < LIGHT_COUNT; i++) {
		u8 *cur_col = LIGHT_COLOUR_CUR(i);
		MATRIX *cur_mat = LIGHT_MATRIX_CUR(i);
		const MATRIX *tgt_mat = LIGHT_MATRIX_TGT(i);
		SVECTOR *cur_eul = LIGHT_EULER_CUR(i);
		const SVECTOR *tgt_eul = LIGHT_EULER_TGT(i);
		s32 t;
		int k;

		/* --- A: colour word ------------------------------------------- */
		if (LIGHT_INTERVAL_COLOUR(i) == 0) {
			colour_out[i] = *(u32 *)cur_col;
		} else {
			LIGHT_CURSOR_COLOUR(i) += FRAME_DT;
			if (LIGHT_CURSOR_COLOUR(i) < LIGHT_INTERVAL_COLOUR(i)) {
				t = (LIGHT_CURSOR_COLOUR(i) * BLEND_ONE) / LIGHT_INTERVAL_COLOUR(i);
				gte_blend_rgb(cur_col, LIGHT_COLOUR_TGT(i), BLEND_ONE - t, t, (u8 *)&colour_out[i]);
			} else {
				*(u32 *)cur_col = *(const u32 *)LIGHT_COLOUR_TGT(i);
				colour_out[i] = *(u32 *)cur_col;
				LIGHT_INTERVAL_COLOUR(i) = 0;
			}
		}

		/* --- B: colour matrix ----------------------------------------- */
		if (LIGHT_INTERVAL_MATRIX(i) == 0) {
			colour_matrix_out[i] = *cur_mat;
		} else {
			LIGHT_CURSOR_MATRIX(i) += FRAME_DT;
			if (LIGHT_CURSOR_MATRIX(i) < LIGHT_INTERVAL_MATRIX(i)) {
				s32 w1 = (LIGHT_CURSOR_MATRIX(i) * BLEND_ONE) / LIGHT_INTERVAL_MATRIX(i);
				s32 w0 = BLEND_ONE - w1;
				/* three rows of 3 s16: bytes +0, +6, +0xc */
				gte_lerp_s16x3(&cur_mat->m[0][0], &tgt_mat->m[0][0], w0, w1, &colour_matrix_out[i].m[0][0]);
				gte_lerp_s16x3(&cur_mat->m[1][0], &tgt_mat->m[1][0], w0, w1, &colour_matrix_out[i].m[1][0]);
				gte_lerp_s16x3(&cur_mat->m[2][0], &tgt_mat->m[2][0], w0, w1, &colour_matrix_out[i].m[2][0]);
			} else {
				*cur_mat = *tgt_mat;
				colour_matrix_out[i] = *cur_mat;
				LIGHT_INTERVAL_MATRIX(i) = 0;
			}
		}

		/* --- C: direction euler --------------------------------------- */
		if (LIGHT_INTERVAL_EULER(i) == 0) {
			for (k = 0; k < 3; k++)
				euler_out[i][k] = cur_eul[k];
		} else {
			LIGHT_CURSOR_EULER(i) += FRAME_DT;
			if (LIGHT_CURSOR_EULER(i) < LIGHT_INTERVAL_EULER(i)) {
				/*
				 * QUIRK: the blend fraction is taken from the MATRIX
				 * blend's cursor and interval (B), not from this blend's own.
				 * If B's interval is 0 this is a divide by zero (MIPS `div`
				 * does not trap; the quotient is then undefined).
				 */
				s32 frac = (LIGHT_CURSOR_MATRIX(i) * BLEND_ONE) / LIGHT_INTERVAL_MATRIX(i);
				for (k = 0; k < 3; k++) {
					s16 d0 = (s16)(((u32)angle_delta(tgt_eul[k].vx, cur_eul[k].vx) * frac) >> 12);
					s16 d1 = (s16)(((u32)angle_delta(tgt_eul[k].vy, cur_eul[k].vy) * frac) >> 12);
					s16 d2 = (s16)(((u32)angle_delta(tgt_eul[k].vz, cur_eul[k].vz) * frac) >> 12);
					euler_out[i][k].vx = (s16)(cur_eul[k].vx + d0);
					euler_out[i][k].vy = (s16)(cur_eul[k].vy + d1);
					euler_out[i][k].vz = (s16)(cur_eul[k].vz + d2);
				}
			} else {
				for (k = 0; k < 3; k++) {
					cur_eul[k] = tgt_eul[k];
					euler_out[i][k] = cur_eul[k];
				}
				LIGHT_INTERVAL_EULER(i) = 0;
			}
		}

		/*
		 * Direction matrix: row 0 from the first euler; row 1 is then OVERWRITTEN
		 * with the negation of row 0 (so the pair is anti-parallel; euler vector 1
		 * is never used); row 2 is row 0 of RotMatrix(third euler).
		 */
		RotMatrix(&euler_out[i][0], &dir_matrix[i]);
		for (k = 0; k < 3; k++)
			dir_matrix[i].m[1][k] = -dir_matrix[i].m[0][k];
		RotMatrix(&euler_out[i][2], &tmp);
		for (k = 0; k < 3; k++)
			dir_matrix[i].m[2][k] = tmp.m[0][k];
	}

	/* Publish.  Light 0 -> render context; lights 1, 2 -> light objects. */
	{
		LightSet *ctx_set = (LightSet *)(uintptr_t)(RENDER_CTX + LIGHT_CTX_OFFSET);
		u32 objs[4];
		int n;

		ctx_set->back_colour = colour_out[0];
		ctx_set->colour_matrix = colour_matrix_out[0];
		ctx_set->dir_matrix = dir_matrix[0];

		objs[0] = DANCER_SLOTS;
		objs[1] = DANCER_SLOT_P1_COMP;
		objs[2] = DANCER_SLOT_P2;
		objs[3] = DANCER_SLOT_P2_COMP;
		for (n = 0; n < 4; n++) {
			int light = 1 + (n >> 1);
			LightSet *set;

			if ((n & 1) && objs[n] == 0)	/* only the optional "B" objects are null-tested */
				continue;
			set = (LightSet *)(uintptr_t)(objs[n] + LIGHT_OBJ_OFFSET);
			set->back_colour = colour_out[light];
			set->colour_matrix = colour_matrix_out[light];
			set->dir_matrix = dir_matrix[light];
		}
	}
}

/*
 * 0x8002ad70 scene_lights_set - install a fresh light set and
 * run one update.
 *
 * colours:  3 words   -> current colour of lights 0..2
 * matrices: 3 MATRIX  -> current colour matrix of lights 0..2
 * eulers:   9 SVECTOR -> current direction eulers (3 per light)
 * All three blend intervals are cleared first, so the targets (0x80069288,
 * 0x80069208, 0x800691c0) and the intervals are set separately by the caller
 * (stage-overlay setup, inferred).
 */
void scene_lights_set(const u32 *colours, const MATRIX *matrices, const SVECTOR *eulers)
{
	int i;

	for (i = 0; i < LIGHT_COUNT; i++) {
		LIGHT_INTERVAL_COLOUR(i) = 0;
		LIGHT_INTERVAL_MATRIX(i) = 0;
		LIGHT_INTERVAL_EULER(i) = 0;
	}
	for (i = 0; i < LIGHT_COUNT; i++)
		*(u32 *)LIGHT_COLOUR_CUR(i) = colours[i];
	for (i = 0; i < LIGHT_COUNT; i++)
		*LIGHT_MATRIX_CUR(i) = matrices[i];
	for (i = 0; i < 3 * LIGHT_COUNT; i++)
		LIGHT_EULER_CUR(0)[i] = eulers[i];
	light_anim_update();
}
