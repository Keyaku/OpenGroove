/* stage_anim.h — the stage overlays' palette cycling (.claude/docs/decomp/overlay_stages.md, tools/stage/extract_palette_cycle.py).
 *
 * The stage overlays animate VRAM with MoveImage: a source CLUT row (often from a palette-only TIM) is copied over a "live"
 * row the faces use, every `step` overlay frames, cycling through a few sources (neon signs, water, lights). The overlay's
 * per-frame function runs once per game frame (2 ticks of 20 ms). The schedules are content: a custom stage's own [cycler] /
 * [texel_moves] sections (the disc stages' copies are behaviours); they hold archive entry indices and row numbers only.
 *
 * Some cyclers fire only from score tier 2 (`trigger`), `after` frames after the tier is reached.
 */
#ifndef BUST_MODEL_STAGE_ANIM_H
#define BUST_MODEL_STAGE_ANIM_H

#include "../gfx/gfx.h"
#include "stage.h"

enum { BUST_ANIM_MAX_SRC = 64 };   /* ROBO's live row alternates two pairs of rows every 32 moves: a 64-source cycle */

typedef struct {
	u8 res, row;          /* the source's archive entry and its CLUT row */
} bust_anim_src;

typedef struct {
	u8 dst_res, dst_row;  /* the live row's archive entry and row */
	u8 rows;              /* CLUT rows copied at once (1 for every cycler seen) */
	u8 trigger_tier;      /* 0: from the start, 2: once the score tier reaches 2 */
	u16 first, step;      /* the first move's frame and the frames between moves; step 0: use `delta` */
	u16 after;            /* frames after the trigger */
	u8 nsrc;
	bust_anim_src src[BUST_ANIM_MAX_SRC];
	u16 delta[BUST_ANIM_MAX_SRC];   /* with step 0: the frames from move k to move k + 1 (cyclic) */
} bust_clut_cycler;

/* A texel move: a rect of one TIM's image copied to another place in it (sprite-frame swaps). Coordinates are in
 * halfwords across (`pxscale` pixels each: 4 for a 4bpp TIM, 2 for 8bpp) and rows down, relative to the image. */
typedef struct {
	u8 res;               /* the TIM's archive entry */
	u8 pxscale;
	u8 sx, sy, dx, dy, w, h;
	u16 frame;            /* the frame within the period at which the move happens */
	u16 period;           /* the cycle length in frames (0: once) */
} bust_texel_move;

typedef struct {
	bust_clut_cycler const *cyc;
	int count;
	/* The palette rows of every source, copied at load (16 entries each). */
	u16 (*rows)[16];
	int rows_count;
	int row_of[64][BUST_ANIM_MAX_SRC];   /* per cycler, per source: the index of its first row in `rows` */
	bust_texel_move const *texel;
	int texel_count;
	int tier_frame;       /* the frame the tier 2 was reached, -1 not yet */
	bool clut_held;       /* the CLUT cyclers stopped: a stage script copies the rows itself (clut_cyclers) */
	int last_frame;
} bust_stage_anim;

/* The texel moves of a stage (by roster code), or 0. */
int bust_stage_texel_for(char const *code, bust_texel_move const **out);
/* The cyclers of a stage (by roster code), or 0. */
int bust_stage_anim_for(char const *code, bust_clut_cycler const **out);
/* Reads the source rows from the stage's archive. `st` must be loaded. */
bool bust_stage_anim_init(bust_stage_anim *a, char const *code, bust_stage *st);
void bust_stage_anim_free(bust_stage_anim *a);
/* The textures its texel moves copy blocks within, kept in memory (gfx.h bust_gfx_texture_keep): called as the round is
 * set up, behind its loading page, so no move in play waits for a read back from the GPU. */
void bust_stage_anim_keep(bust_stage_anim const *a, bust_stage const *st, bust_renderer *r);
/* One game frame (`frame` counts from the round's start): applies every due move to the stage's textures. */
void bust_stage_anim_frame(bust_stage_anim *a, bust_stage const *st, bust_renderer *r, int frame, int tier);

#endif
