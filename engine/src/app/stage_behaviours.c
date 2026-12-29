/* stage_behaviours.c — see stage_behaviours.h. */
#include "stage_behaviours.h"

#include <math.h>
#include <string.h>

#include "../game/beat.h"
#include "../script/stage_script.h"
#include "../util/sect.h"

void bust_stage_behaviours_init(bust_battle_setup *const s, bust_battle_state *const b)
{
	/* A round starts from what the last one left: the stage scripts' pose overrides, the blended lights and the panorama's
	 * run, all of the last stage (a Dance View after another stage's round drew its dancer through that stage's pose
	 * matrices, under its lights and sky). As a first round has them: none. */
	bust_scene *const sc = s->scene;
	sc->pose_op_count = 0;
	sc->pose_mat_count = 0;
	sc->pose_tick = sc->pose_update_tick = 0;
	memset(sc->light_prev, 0, sizeof sc->light_prev);
	memset(sc->light_cur, 0, sizeof sc->light_cur);
	memset(&sc->stage_light_prev, 0, sizeof sc->stage_light_prev);
	memset(&sc->stage_light_cur, 0, sizeof sc->stage_light_cur);
	sc->light_tick = 0;
	sc->light_pairs = 0;
	memset(&sc->pano, 0, sizeof sc->pano);
	s->stage_wind = false;
	for (int p = 0; p < 2; p++) {
		s->dancer_offset[p] = s->dancer_offset_prev[p] = v3(0, 0, 0); s->dancer_offset_tick[p] = 0;
	}
	bust_stage_scripts_init(s, b);
}

/* FNV-1a over the scripts' pose ops and matrices: whether a hook changed them */
static u32 poses_hash(bust_scene const *const sc)
{
	u32 h = 2166136261u;
	u8 const *p = (u8 const *)sc->pose_ops;
	for (size_t i = 0; i < (size_t)sc->pose_op_count * sizeof sc->pose_ops[0]; i++) {
		h = (h ^ p[i]) * 16777619u;
	}
	p = (u8 const *)sc->pose_mats;
	for (size_t i = 0; i < (size_t)sc->pose_mat_count * sizeof sc->pose_mats[0]; i++) {
		h = (h ^ p[i]) * 16777619u;
	}
	return h ^ (u32)sc->pose_op_count;
}

/* An animated .glb set: its nodes' worlds at `tick` (a tick count, fractional when drawn between ticks), looping
 * (.claude/docs/engine/STAGES.md "Animated sets"). */
void bust_stage_world_at(bust_battle_setup *const s, f64 const tick)
{
	bust_scene *const sc = s->scene;
	bust_stage const *const st = s->stage_loaded ? &s->stage : NULL;
	sc->stage_world_on = st && st->clip.local && st->clip.nodes == st->mesh.node_count;
	if (sc->stage_world_on) {
		f64 const t = fmod(tick / BUST_TICK_HZ, (f64)st->clip.duration) * st->clip.fps;
		int const k0 = (int)t, k1 = k0 + 1 < st->clip.keys ? k0 + 1 : k0;
		f32 const u = (f32)(t - k0);
		for (int n = 0; n < st->mesh.node_count; n++) {
			mat4 const *const a = &st->clip.local[(size_t)k0 * (size_t)st->clip.nodes + (size_t)n], *const c = &st->clip.local[(size_t)k1 * (size_t)st->clip.nodes + (size_t)n];
			mat4 l;
			for (int r = 0; r < 4; r++) {
				for (int q = 0; q < 4; q++) {
					l.m[r][q] = a->m[r][q] + (c->m[r][q] - a->m[r][q]) * u;
				}
			}
			int const p = st->mesh.nodes[n].parent;
			sc->stage_world[n] = p >= 0 && p < n ? mat_mul(sc->stage_world[p], l) : l;   /* parents come first (depth-first order) */
		}
	}
}

void bust_stage_behaviours_tick(bust_battle_setup *const s, bust_battle_state *const b, bust_renderer *const r, int const tier)
{
	bust_scene *const sc = s->scene;
	bool const frame = (b->clock.tick & 1) == 0;
	BUST_SECT("stage world", bust_stage_world_at(s, (f64)b->clock.tick));
	/* the poses' last change (scene.h smooth_props): every frame's, and a tick hook's that poses again between frames */
	u32 const before = poses_hash(sc);
	BUST_SECT("scripts' tick", bust_stage_scripts_run(s, b, r, tier, BUST_STAGE_HOOK_TICK));
	if (frame) {
		BUST_SECT("scripts' frame", bust_stage_scripts_run(s, b, r, tier, BUST_STAGE_HOOK_FRAME));
	}
	if (frame) {
		bust_stage_scripts_run(s, b, r, tier, BUST_STAGE_HOOK_BEFORE_LIGHTS);
	}
	if (sc->light_on && frame) {
		BUST_SECT("lights", bust_light_anim_frame(&s->lights, tier, b->ctx.beat_counter, 2, sc->light));
	}
	if (frame) {
		bust_stage_scripts_run(s, b, r, tier, BUST_STAGE_HOOK_AFTER_LIGHTS);
	}
	if (sc->stage_light_on) {
		sc->stage_light = s->lights.l0;
	}
	if (frame) {
		bust_scene_note_lights(sc, b->clock.tick);
	}
	if (frame || poses_hash(sc) != before) {
		sc->pose_update_tick = b->clock.tick;
	}
	sc->pose_tick = b->clock.tick;
}
