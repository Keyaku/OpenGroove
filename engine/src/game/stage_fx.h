/* stage_fx.h — the stage overlays' background colour, driven by the score tier (.claude/docs/decomp/overlay_stages.md,
 * decomp/overlay_stage_common.c, `tools/stage/stage_clear_colours.py`).
 *
 * The tier is 0 / 1 / 2 as the leading score crosses 15000 / 44999 (`score_tier`, `0x8006876c`). Two behaviours
 * (data/stages): clear_fade (FRIE's per-frame function) ramps `progress` by `step` a tick (tier 1 up to cap[0], tier 2
 * up to cap[1]) and blends the stage's three clear_colours with it (colour 0 -> 1 below cap[0], 1 -> 2 above); clear_tier
 * (KAPO's) sets `colour` once the tier reaches `tier`. Every other stage leaves the draw environment's clear at black.
 * Colours are 0x00RRGGBB.
 */
#ifndef BUST_GAME_STAGE_FX_H
#define BUST_GAME_STAGE_FX_H

#include "../util/bust_a_groove.h"

typedef struct {
	u32 progress;      /* 0..cap[1] (clear_fade) */
	int stage;         /* the stage the parameters are read for, -1 none */
	bool fade, at_tier;
	u32 colour[3];     /* clear_fade: libgpu order 0x00BBGGRR */
	s32 step, cap[2];
	int tier;          /* clear_tier */
	u32 tier_colour;
} bust_stage_fx;

void bust_stage_fx_init(bust_stage_fx *fx);
/* The tier for a leading score. */
int bust_stage_tier(s32 lead_score);
/* One game tick (`frame_dt` = 1) at tier `tier` on stage `stage_id` (the roster index; a new stage reads its behaviours). */
void bust_stage_fx_tick(bust_stage_fx *fx, int stage_id, int tier);
/* The clear colour, 0x00RRGGBB. */
u32 bust_stage_fx_clear(bust_stage_fx *fx, int stage_id, int tier);

#endif
