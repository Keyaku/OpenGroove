/* light.h — the dancers' lighting: the GTE's NCDS arithmetic on a stage's light state.
 *
 * Checked on the real game (.claude/docs/Rendering.md, "The light pass on the real game"): a lit vertex colour is
 *   ir  = clamp(LLM . n >> 12, 0, 0x7fff)
 *   c   = clamp((BK * 16 * 4096 + LCM . ir) >> 12, 0, 0x7fff)
 *   rgb = clamp(base * c >> 12, 0, 255)             (no fog: FC = 0, IR0 = 0 in the sampled calls)
 * with LLM the node's light matrix = (L x R_node) >> 12 (L the scene direction matrix, R_node the node's composed pure rotation),
 * LCM the colour matrix and BK the back colour (bytes, scaled << 4 in the GTE). A textured polygon is modulated by rgb / 128.
 * Each stage starts with a light set per dancer (light 1 for player 1, light 2 for player 2); `light_anim_update` animates them
 * in the original, and `bust_light_anim` below does the same. */
#ifndef BUST_MODEL_LIGHT_H
#define BUST_MODEL_LIGHT_H

#include <stdbool.h>

#include "../util/bust_a_groove.h"

typedef struct {
	s16 dir[3][3];   /* the scene direction matrix L (4096 = 1.0) */
	s16 lcm[3][3];   /* the colour matrix */
	u8 bk[3];        /* the back colour, bytes */
} bust_light;

/* One light of a stage's initial set, as the overlay's scene_lights_set arguments give it. */
typedef struct {
	s16 lcm[9];
	u8 bk[3];
	int has_dir;     /* 1: `dir` is the matrix; 0: it is built from the two euler triples */
	s16 e0[3], e2[3];
	s16 dir[9];
} bust_stage_light;

typedef struct {
	char const *code;
	bust_stage_light light[2];   /* lights 1 and 2 */
	bust_stage_light stage;      /* light 0, the stage context's (the floor's and the stage mesh's NCDS light) */
} bust_stage_light_set;

enum { BUST_STAGE_LIGHT_STAGES = 12 };

/* light_anim_update (EXE 0x8002a388, decomp/d_80029fb0_lights.c): each light blends its back colour, colour matrix and
 * direction eulers from a current value to a target over an interval of `frame_dt` units (2 per game frame in a battle).
 * Lights 1 and 2 (the dancers') are the `out` pair; light 0 (the stage context's: it lights the floor tiles) is kept as the third
 * slot and published to `l0`; the overlays' retargets, HEAT's flicker and KERY's spin move it as they move the other two. */
typedef struct {
	u8 bk[3];
	s16 lcm[9];
	s16 e0[3], e2[3];
} bust_light_key;

typedef struct {
	bool on;                     /* false: the stage's light is fixed (HIRO's matrix form) */
	bust_light_key cur[3], tgt[3];   /* [2] = light 0 */
	s32 int_col[3], int_mat[3], int_eul[3];
	s32 cur_col[3], cur_mat[3], cur_eul[3];
	bust_light l0;               /* light 0's published state (valid after init, rewritten by each step) */
	bool has_l0;
	char const *code;            /* the stage */
	int tier_prev;               /* score_tier_prev (0x80097a28) */
	bool prop_prev;              /* FRIE: the copy of 0x801e5cf0 (0x801e4b84) */
	u8 heat_count;               /* HEAT's flicker counter (0x801e5836) */
} bust_light_anim;

/* A stage overlay's light retarget (content: extract/extract_lights.c; .claude/docs/Rendering.md "Who animates the lights"). */
enum { BUST_LR_COLOUR = 1, BUST_LR_MATRIX = 2, BUST_LR_EULER = 4 };
typedef enum {
	BUST_LR_TIER1,        /* the tier changed and is 1 */
	BUST_LR_TIER_NOT1,    /* the tier changed and is not 1 */
	BUST_LR_TIER2_EARLY,  /* the tier changed to 2 with the song's beat counter (0x80068498) under the record's `beat` */
	BUST_LR_TIER2_LATE,   /* ... at or over it */
	BUST_LR_FLICKER_A,    /* HEAT: the matrix blend of light 1 is idle, the counter is even */
	BUST_LR_FLICKER_B,    /* ... odd */
	BUST_LR_PROP          /* FRIE: the prop-driven word 0x801e5cf0 changed (node 0x13 took off) */
} bust_light_trigger;
typedef struct {
	char const *code;
	bust_light_trigger trigger;
	int blends;           /* BUST_LR_* */
	s32 interval;
	bust_light_key key[3];   /* lights 1, 2 and 0 (the engine's order) */
	int nkeys;               /* 3 when light 0's key is present (2: light 0 is left as it is) */
	s32 beat;                /* BUST_LR_TIER2_EARLY: the beat count the early set is under (KAPO's slti 0xa1 at 0x801e2f88) */
} bust_light_retarget;

/* scene_lights_set: install the stage's initial set, blends idle. */
void bust_light_anim_init(bust_light_anim *a, char const *code);
/* The same from the stage's second set when `alt` and the stage has one (bust_light_for_stage_alt). */
void bust_light_anim_init_alt(bust_light_anim *a, char const *code, bool alt);
/* A retarget: light `side` (0 = light 1, 1 = light 2, 2 = light 0) aims the `blends` (BUST_LR_*) at `k` over `interval`,
 * their cursors reset. */
void bust_light_anim_retarget(bust_light_anim *a, int side, bust_light_key const *k, int blends, s32 interval);
/* One game frame of the stage overlay's light code: KERY's spin, the retargets, then light_anim_update with `dt`
 * (2 in a battle). `tier` is score_tier, `beat` the song's beat counter. Writes both dancers' light state. */
void bust_light_anim_frame(bust_light_anim *a, int tier, s32 beat, s32 dt, bust_light out[2]);
/* FRIE's prop-driven word (0x801e5cf0): a change from the last frame's value fires the third set. */
void bust_light_anim_prop(bust_light_anim *a, bool word);
/* One update: advance the cursors by `dt` and write both dancers' light state (the `dir` / `lcm` / `bk` of `out`). */
void bust_light_anim_step(bust_light_anim *a, s32 dt, bust_light out[2]);

/* The stage's own light (light 0) on stage `code`, its initial state; false for an unknown code or an empty entry. */
bool bust_stage_light0(char const *code, bust_light *out);

/* The state for dancer `side` (0 = light 1, 1 = light 2) on stage `code`; false for an unknown code. */
bool bust_light_for_stage(char const *code, int side, bust_light *out);
/* The same from the stage's second set ([lights_alt]) when `alt` and the stage has one: ROBO's setup takes it when dancer
 * slot 0 is the CPU, or in practice and Dance View when the active player is port 1 (0x801e58e8..0x801e5980). */
bool bust_light_for_stage_alt(char const *code, bool alt, int side, bust_light *out);

/* LLM = (L x R) >> 12 for a node whose composed pure rotation is R (3 x 3, rows). */
void bust_light_node_matrix(bust_light const *l, f32 const R[3][3], s16 llm[3][3]);

/* One normal record (nx, ny, nz in 4096 units) with its base colour through NCDS. */
void bust_light_ncd(s16 const llm[3][3], bust_light const *l, s32 nx, s32 ny, s32 nz, u8 const base[3], u8 out[3]);
/* The shiny form: MVMVA with the light matrix (lm = 1), `sqr` SQRs (sf = 1, lm = 1), then CDP. sqr 0 is NCDS. */
void bust_light_ncd_sqr(s16 const llm[3][3], bust_light const *l, s32 nx, s32 ny, s32 nz, int sqr, u8 const base[3], u8 out[3]);
/* The port's SOFT light model (not the original's): each light's dot product wrapped past the terminator, ((d + 1) / 2)^2 in
 * 4.12 (half Lambert) up to 1.0 and the original's term past it (a normal longer than 1.0: the shiny records), so a term
 * is never under the original's; then as bust_light_ncd_sqr: the record's squarings, the colour matrix, the back colour,
 * where a negative entry of the colour matrix (a light that takes colour away) multiplies the original's term, not the
 * wrapped one. No channel of the result is under bust_light_ncd_sqr's. */
void bust_light_ncd_soft(s16 const llm[3][3], bust_light const *l, s32 nx, s32 ny, s32 nz, int sqr, u8 const base[3], u8 out[3]);

/* The two models on a colour in one word, r | g << 8 | b << 16 (the array forms above are these): for a loop over a
 * mesh's records. `narrow`: the channels' sums in 32 bits, for a light bust_light_narrow passed. */

/* A light's term before the squarings: the low 32 bits of its row's products with the normal, >> 12. */
static inline s32 bust_light_dot(s16 const row[3], s32 const nx, s32 const ny, s32 const nz)
{
	return (s32)(u32)((s64)row[0] * nx + (s64)row[1] * ny + (s64)row[2] * nz) >> 12;
}

static inline s32 bust_light_ir(s32 const v)
{
	return v < 0 ? 0 : v > 0x7fff ? 0x7fff : v;
}

/* True when a channel's sum stays within 32 bits under this light: the sizes of its three products (a term is 0..0x7fff)
 * and of the back colour sum under 2^31, so the kernels' `narrow` form makes the same numbers (a 32-bit processor makes
 * a 64-bit sum in several instructions a product). */
static inline bool bust_light_narrow(bust_light const *const l)
{
	for (int j = 0; j < 3; j++) {
		u32 most = (u32)l->bk[j] << 16;
		for (int k = 0; k < 3; k++) {
			most += (u32)(l->lcm[j][k] < 0 ? -l->lcm[j][k] : l->lcm[j][k]) * 0x7fffu;
		}
		if (most > 0x7fffffffu) {
			return false;
		}
	}
	return true;
}

/* CDP's channel j: the back colour and the colour matrix's row on the three terms, then the base's byte. */
static inline u32 bust_light_channel(bust_light const *const l, int const j, s32 const t0, s32 const t1, s32 const t2, u32 const rgb, bool const narrow)
{
	s32 t12;
	if (narrow) {
		t12 = (l->lcm[j][0] * t0 + l->lcm[j][1] * t1 + l->lcm[j][2] * t2 + ((s32)l->bk[j] << 16)) >> 12;
	} else {
		t12 = (s32)(((s64)l->lcm[j][0] * t0 + (s64)l->lcm[j][1] * t1 + (s64)l->lcm[j][2] * t2 + ((s64)l->bk[j] << 16)) >> 12);
	}
	u32 const c = (u32)bust_light_ir(t12);
	u32 const v = (((rgb >> (8 * j)) & 0xff) * c) >> 12;
	return (v > 255 ? 255 : v) << (8 * j);
}

static inline u32 bust_light_sqr_rgb(s16 const llm[3][3], bust_light const *const l, s32 const nx, s32 const ny, s32 const nz, int const sqr, u32 const rgb,
	bool const narrow)
{
	s32 i0 = bust_light_ir(bust_light_dot(llm[0], nx, ny, nz)), i1 = bust_light_ir(bust_light_dot(llm[1], nx, ny, nz)),
		i2 = bust_light_ir(bust_light_dot(llm[2], nx, ny, nz));
	for (int k = 0; k < sqr; k++) {
		i0 = bust_light_ir((i0 * i0) >> 12); i1 = bust_light_ir((i1 * i1) >> 12); i2 = bust_light_ir((i2 * i2) >> 12);
	}
	return bust_light_channel(l, 0, i0, i1, i2, rgb, narrow) | bust_light_channel(l, 1, i0, i1, i2, rgb, narrow) | bust_light_channel(l, 2, i0, i1, i2, rgb, narrow);
}

static inline u32 bust_light_soft_rgb(s16 const llm[3][3], bust_light const *const l, s32 const nx, s32 const ny, s32 const nz, int const sqr, u32 const rgb,
	bool const narrow)
{
	s32 ir[3], io[3];   /* each light's term: wrapped, and the original's */
	for (int i = 0; i < 3; i++) {
		/* the wrap up to a term of 1.0, the original's term past it (a normal longer than 1.0: the shiny records'
		 * highlights), so a term is never under the original's */
		s32 const dot = bust_light_dot(llm[i], nx, ny, nz);
		s32 const d = dot < -0x1000 ? -0x1000 : dot > 0x7fff ? 0x7fff : dot;
		s32 const h = ((d > 0x1000 ? 0x1000 : d) + 0x1000) >> 1;   /* 0 facing away .. 1.0 facing the light */
		s32 const w = (h * h) >> 12;
		ir[i] = w > d ? w : d;
		io[i] = d < 0 ? 0 : d;
	}
	for (int k = 0; k < sqr; k++) {
		for (int i = 0; i < 3; i++) {
			ir[i] = bust_light_ir((ir[i] * ir[i]) >> 12);
			io[i] = bust_light_ir((io[i] * io[i]) >> 12);
		}
	}
	u32 out = 0;
	for (int j = 0; j < 3; j++) {
		/* a light that takes colour away (a negative entry of the colour matrix: KAPO's stage) keeps the original's term:
		 * wrapped, it would darken past the original's own edge. So no channel is under the original's. */
		s16 const *const row = l->lcm[j];
		out |= bust_light_channel(l, j, row[0] > 0 ? ir[0] : io[0], row[1] > 0 ? ir[1] : io[1], row[2] > 0 ? ir[2] : io[2], rgb, narrow);
	}
	return out;
}

#endif
