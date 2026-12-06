/*
 * overlay_stage_common.c - the shape shared by the 12 stage overlays (ST_<CODE>.DFS entry 0, a DBI_ blob), reconstructed from
 * FRIE (stage id 2: setup 0x801e469c, per-frame 0x801e3584).  The other eleven differ in tables and prop code but not in
 * this skeleton (.claude/docs/decomp/overlay_stages.md).
 *
 * Install: the payload (file +0xc, `copy` bytes) lands at 0x801e1828 (first payload word is the stage tag 0x26 + stage_id;
 * code from 0x801e182c) and `zero` bytes after it are cleared.  The EXE reaches the overlay through two 12-entry tables
 * indexed by stage id: setup at 0x8005901c, per-frame at 0x80056dd0.  Floor and sky art are drawn here, not by the EXE's
 * stage_draw (0x80037af8), which only calls the per-stage hook.
 *
 * Floor tile maps, prop lists and the sky quads are per-stage code (.claude/docs/decomp/overlay_stages.md lists the entries);
 * tools/stage/emu_floor.py recovers the floor by running the setup function.
 */
#include "psx.h"

typedef struct { s16 m[3][3]; s32 t[3]; } MATRIX_;      /* 0x20 bytes, PsyQ MATRIX layout */
typedef struct { s16 x, y, z, pad; } SVECTOR_;          /* 8 bytes */

/* A light set: exactly the arguments of scene_lights_set (0x8002ad70).  0xb4 bytes.  FRIE has four, back to back:
 * 0x801e470c (tier 0), 0x801e47c0 (tier 1), 0x801e4874 (tier 2 / reset), 0x801e4928 (beat alternative). */
typedef struct {
	u32 colour[3];          /* back colours 0x00rrggbb: FRIE set0 989090 b4b4b4 b4b4b4, set1 706868 808080 808080, set2 606060 6c6c6c 6c6c6c */
	MATRIX_ colour_matrix[3];
	SVECTOR_ euler[9];      /* three lights x (3 SVECTORs, stride 0x18); the middle one is unused by light_anim_update */
} LightSet;

#define score_tier        MEM8(0x8006876c)
#define score_tier_prev   MEM8(0x80097a28)     /* previous-frame copy of score_tier, written by stage_draw after the hook */
#define frame_dt          MEMS16(0x80077540)
#define game_ticks        MEM32(0x80077534)
#define clear_bg          MEM32(0x800615c8)    /* DRAWENV.isbg word: 0x01 | background rgb<<8 (also names the clear colour) */

extern void scene_lights_set(const u32 *colours, const MATRIX_ *matrices, const SVECTOR_ *eulers);   /* 0x8002ad70 */
extern void light_anim_update(void);                                                             /* 0x8002a388 */
extern void byte_blend(const u32 *a, const u32 *b, s32 t0, s32 t1, u32 *out);                    /* 0x8004ab30 */

/* overlay BSS (FRIE addresses; every stage has the same four words at different offsets) */
static s16 sky_pitch_cur, sky_pitch_tgt;     /* 0x801e4b88 / 0x801e4b8c */
static s16 sky_unused;                       /* 0x801e4b84 */
static u32 progress;                         /* 0x801e4b80: 0..0x2000, +frame_dt*0x10 per frame */
static u32 clear_colour[3];                  /* 0x801e4b74 / 78 / 7c: background rgb at progress 0, 0x1000, 0x2000 (set by setup) */

extern const LightSet *stage_light_set[4];
extern void floor_build(void);               /* FRIE 0x801e32d8: double-buffered grid of POLY_FT4 */
extern void floor_draw(void);                /* FRIE 0x801e198c */
extern void props_init(void);                /* FRIE 0x801e1c8c: prop WorkCels */
extern void props_frame(void);               /* FRIE 0x801e2068 */
extern void sky_draw(void);                  /* FRIE inline in 0x801e3584: camera yaw -> panorama quads */

/* setup (EXE tables 0x8005901c): FRIE 0x801e469c. */
u32 stage_overlay_setup(void)
{
	u32 r;

	scene_lights_set(stage_light_set[0]->colour, stage_light_set[0]->colour_matrix, stage_light_set[0]->euler);
	r = 0;
	floor_build();
	sky_pitch_cur = 0;
	sky_pitch_tgt = 0;
	props_init();
	sky_unused = 0;
	progress = 0;
	return r;
}

/* Per-frame (EXE table 0x80056dd0): FRIE 0x801e3584. */
void stage_overlay_frame(void)
{
	floor_draw();
	/* sky camera sway: tier 1: -(sin(game_ticks & 0x7f) + 0x1000) >> 4, tier 2: >> 5 (sine table 0x80051cc8 indexed by
	 * (game_ticks & 0x7f) * 0x20 entries) */
	if (score_tier == 1 || score_tier == 2) {
		/* sky_pitch_tgt = -((sin + 0x1000) >> (score_tier == 1 ? 4 : 5)); */
	}
	sky_pitch_cur += (sky_pitch_tgt - sky_pitch_cur) >> 3;
	sky_draw();                      /* camera yaw atan2(cam.z, cam.x); 14 projected vertices + 6 FT4 quads per half, two halves */
	props_frame();

	/* The light set follows the score tier: on a tier change every light blends (60 ticks, interval word 0x3c for the colour
	 * and the matrix blend, cursors reset) towards set 1 (tier 1) or set 2 (otherwise), light_anim_update() interpolates. */
	if (score_tier != score_tier_prev) {
		/* copy colour/matrix/euler targets of stage_light_set[score_tier == 1 ? 1 : 2] into light_*_tgt, intervals = 0x3c */
	}
	light_anim_update();

	/* background colour: progress ramps with the tier (tier 1 caps at 0x1000, tier >= 2 at 0x2000) and blends the three
	 * clear colours; the result is stored with the draw-env "clear" flag in the low byte. */
	if (score_tier == 1) {
		progress += (u32)frame_dt * 0x10;
		if (progress > 0x1000)
			progress = 0x1000;
	}
	if (score_tier > 1) {
		progress += (u32)frame_dt * 0x10;
		if (progress > 0x2000)
			progress = 0x2000;
	}
	{
		u32 out;
		if (progress <= 0x1000)
			byte_blend(&clear_colour[0], &clear_colour[1], 0x1000 - progress, progress, &out);
		else
			byte_blend(&clear_colour[1], &clear_colour[2], 0x2000 - progress, progress - 0x1000, &out);
		clear_bg = out << 8 | 1;
	}
}
