#include "stage_fx.h"

#include <string.h>

#include "../script/content.h"
#include "roster.h"

static u32 pack(u32 const libgpu)   /* 0x00BBGGRR -> 0x00RRGGBB */
{
	return ((libgpu & 0xff) << 16) | (libgpu & 0xff00) | ((libgpu >> 16) & 0xff);
}

static u32 blend(u32 const a, u32 const b, u32 const w0, u32 const w1)
{
	u32 out = 0;
	for (int k = 0; k < 3; k++) {
		u32 const ca = (a >> (8 * k)) & 0xff, cb = (b >> (8 * k)) & 0xff;
		out |= (((ca * w0 + cb * w1) >> 12) & 0xff) << (8 * k);
	}
	return out;
}

void bust_stage_fx_init(bust_stage_fx *const fx) { memset(fx, 0, sizeof *fx); fx->stage = -1; }

/* The stage's behaviours, read once per stage (a new stage starts the fade over). */
static void setup(bust_stage_fx *const fx, int const stage_id)
{
	if (fx->stage == stage_id) {
		return;
	}
	bust_stage_fx_init(fx);
	fx->stage = stage_id;
	char const *code = bust_stage_code(stage_id);
	if (!code[0]) {
		return;
	}
	int n = 0;
	u16 const *c = bust_content_table16(code, "clear_colours", &n);
	if (bust_stage_has_module(code, BUST_MOD_CLEAR_FADE) && c && n >= 6) {
		fx->fade = true;
		for (int k = 0; k < 3; k++) {
			fx->colour[k] = (u32)c[2 * k] | ((u32)c[2 * k + 1] << 16);
		}
		fx->step = bust_stage_module_param(code, BUST_MOD_CLEAR_FADE, "step", 0x10);
		s32 cap[2] = { 0x1000, 0x2000 };
		bust_stage_module_params(code, BUST_MOD_CLEAR_FADE, "cap", cap, 2);
		fx->cap[0] = cap[0]; fx->cap[1] = cap[1];
	}
	if (bust_stage_has_module(code, BUST_MOD_CLEAR_TIER)) {
		fx->at_tier = true;
		fx->tier = (int)bust_stage_module_param(code, BUST_MOD_CLEAR_TIER, "tier", 2);
		fx->tier_colour = (u32)bust_stage_module_param(code, BUST_MOD_CLEAR_TIER, "colour", 0);
	}
}

int bust_stage_tier(s32 const lead_score)
{
	if (lead_score > 44999) {
		return 2;
	}
	if (lead_score >= 15000) {
		return 1;
	}
	return 0;
}

void bust_stage_fx_tick(bust_stage_fx *const fx, int const stage_id, int const tier)
{
	setup(fx, stage_id);
	if (!fx->fade) {
		return;
	}
	if (tier == 1) {
		fx->progress += (u32)fx->step;
		if (fx->progress > (u32)fx->cap[0]) {
			fx->progress = (u32)fx->cap[0];
		}
	} else if (tier > 1) {
		fx->progress += (u32)fx->step;
		if (fx->progress > (u32)fx->cap[1]) {
			fx->progress = (u32)fx->cap[1];
		}
	}
}

u32 bust_stage_fx_clear(bust_stage_fx *const fx, int const stage_id, int const tier)
{
	setup(fx, stage_id);
	if (fx->fade) {
		u32 p = fx->progress, c0 = (u32)fx->cap[0], c1 = (u32)fx->cap[1], c;
		if (p <= c0) {
			c = blend(fx->colour[0], fx->colour[1], c0 - p, p);
		} else {
			c = blend(fx->colour[1], fx->colour[2], c1 - p, p - c0);
		}
		return pack(c);
	}
	if (fx->at_tier && tier >= fx->tier) {
		return fx->tier_colour;
	}
	return 0;
}
