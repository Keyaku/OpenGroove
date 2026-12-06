/* test_round_reset.c — a retry without the load (bust_setup_reset_round): after a round has played, the reset round must
 * replay what a round loaded afresh plays, tick for tick: the dancers' poses and clips, the camera, the lights, the
 * stage's textures (its palette cycling and texel moves, the scripts' writes, the blinks) and the drawn frame. */
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "../src/app/battle.h"
#include "../src/app/battle_setup.h"
#include "../src/app/stage_behaviours.h"
#include "../src/format/assets.h"
#include "../src/model/stage_anim.h"

static double ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (f64)t.tv_sec * 1e3 + (f64)t.tv_nsec / 1e6; }

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)

enum {
	TICKS = 1600,
	DRAW_EVERY = 100,
};

static u64 fnv(u64 h, void const *const p, size_t const n)
{
	u8 const *const b = (u8 const *)p;
	for (size_t i = 0; i < n; i++) {
		h ^= b[i]; h *= 0x100000001b3uLL;
	}
	return h;
}

static u64 tex_hash(u64 h, bust_renderer *const r, u32 id)
{
	bust_texture const *t = id ? bust_gfx_texture(r, id) : NULL;
	if (!t) {
		return h;
	}
	if (t->index) {
		h = fnv(h, t->index, (size_t)t->w * t->h);
	}
	if (t->clut) {
		h = fnv(h, t->clut, (size_t)t->clut_count * 256 * sizeof(u16));
	}
	return h;
}

enum { PARTS = 6 };
static u64 part[PARTS];
static u64 state_hash(bust_battle_setup const *const st, bust_scene *const sc, bust_renderer *const r, bool const draw)
{
	u64 h = 0xcbf29ce484222325uLL;
	memset(part, 0, sizeof part);
	for (int i = 0; i < sc->actor_count; i++) {
		bust_actor const *const a = &sc->actors[i];
		h = fnv(h, a->pose, (size_t)a->mesh.node_count * sizeof a->pose[0]);
		h = fnv(h, &a->clip, sizeof a->clip);
		h = fnv(h, &a->keyframe, sizeof a->keyframe);
		h = tex_hash(h, r, a->texture);
		h = tex_hash(h, r, a->texture2);
		bust_actor const *const c = &sc->companion[i];
		if (c->mesh.node_count) {
			h = fnv(h, c->pose, (size_t)c->mesh.node_count * sizeof c->pose[0]);
		}
		part[i] = h;
	}
	h = fnv(h, &st->placement.eye, sizeof st->placement.eye);
	h = fnv(h, &st->placement.target, sizeof st->placement.target);
	part[2] = h;
	h = fnv(h, sc->light, sizeof sc->light);
	h = fnv(h, &sc->stage_light, sizeof sc->stage_light);
	part[3] = h;
	for (int i = 0; i < st->stage.tim_count; i++) {
		h = tex_hash(h, r, st->stage.tim_texture[i]);
	}
	part[4] = h;
	if (draw) {
		bust_gfx_begin(r, 0);
		bust_scene_render(sc, r);
		bust_gfx_end(r);
		h = fnv(h, bust_gfx_pixels(r), (size_t)bust_gfx_width(r) * bust_gfx_height(r) * sizeof(u32));
	}
	return h;
}

/* The main loop's tick of a battle (main.c), the tier stepping 0..3 so the tier-triggered cycles run. */
static void run(bust_battle_state *const b, bust_battle_setup *const st, bust_scene *const sc, bust_renderer *const r, u64 *const out, u64 (*parts_out)[PARTS])
{
	for (int t = 0; t < TICKS; t++) {
		bust_setup_pose_dancers(st, b);
		bust_battle_set_pad(b, 0);
		bust_battle_tick(b);
		int const tier = (t / 400) & 3;
		bust_stage_anim_frame(&st->anim, &st->stage, r, (int)(b->clock.tick / 2), tier);
		sc->pano.ticks = b->clock.tick;
		sc->tier = tier;
		bust_stage_behaviours_tick(st, b, r, tier);
		bust_setup_step_camera(st, 1);
		out[t] = state_hash(st, sc, r, t % DRAW_EVERY == 0);
		if (parts_out) {
			memcpy(parts_out[t], part, sizeof part);
		}
	}
}

static int first_diff(u64 const *const x, u64 const *const y)
{
	for (int t = 0; t < TICKS; t++) {
		if (x[t] != y[t]) {
			return t;
		}
	}
	return -1;
}

int main(int const argc, char **const argv)
{
	bust_assets *const a = bust_assets_open(argc > 1 ? argv[1] : ".");
	if (!a) {
		printf("no disc; skipped\nOK\n"); return 0;
	}
	bust_renderer *const r = bust_gfx_create(512, 256);
	static bust_scene sc;
	static bust_battle_state b;
	static bust_battle_setup st;
	static u64 played[TICKS], loaded[TICKS], reset[TICKS];
	static u64 lp[TICKS][PARTS], rp[TICKS][PARTS];
	bust_scene_init(&sc);
	bust_setup_init(&st, a, r, &sc);
	for (int stage = 0; stage < BUST_STAGE_COUNT; stage++) {
		bust_battle_free(&b);
		bust_battle_start(&b, a, 7, 0, 1, stage);
		if (!bust_setup_load_round(&st, &b)) {
			printf("  stage %d: does not load; skipped\n", stage); continue;
		}
		run(&b, &st, &sc, r, played, NULL);
		/* the retry: the round loaded again (the battle's rand() goes on across a restart: both retries start from
		 * the same stream) */
		bust_rng const rng = b.ctx.rng;
		bust_battle_restart(&b);
		double t0 = ms();
		bust_setup_load_round(&st, &b);
		double const load_ms = ms() - t0;
		run(&b, &st, &sc, r, loaded, lp);
		/* the retry now: the round reset over what is loaded */
		b.ctx.rng = rng;
		bust_battle_restart(&b);
		u32 tex_before = 0;
		for (u32 id = 1; bust_gfx_texture(r, id) || id < 512; id++) {
			if (bust_gfx_texture(r, id)) {
				tex_before = id;
			}
		}
		t0 = ms();
		bust_setup_reset_round(&st, &b);
		double const reset_ms = ms() - t0;
		u32 tex_after = 0;
		for (u32 id = 1; bust_gfx_texture(r, id) || id < 512; id++) {
			if (bust_gfx_texture(r, id)) {
				tex_after = id;
			}
		}
		run(&b, &st, &sc, r, reset, rp);
		int const d = first_diff(loaded, reset);
		printf("  stage %d (%s): the reset round %s (load %.1f ms, reset %.2f ms)\n", stage, bust_stage_code(stage),
			d < 0 ? "replays the loaded one" : "differs", load_ms, reset_ms);
		if (d >= 0) {
			printf("    tick %d differs in:", d);
			for (int k = 0; k < PARTS; k++) {
				if (lp[d][k] != rp[d][k]) {
					printf(" %s", (char const *[]){ "dancer 1", "dancer 2", "camera", "lights", "stage textures", "frame" }[k]);
				}
			}
			printf("\n");
		}
		CHECK(d < 0, "stage %d: the reset round differs from a loaded one from tick %d", stage, d);
		CHECK(tex_after == tex_before, "stage %d: the reset uploaded textures (last id %u, was %u)", stage, tex_after, tex_before);
	}
	/* practice's RETRY: a new practice battle, the same dancer and stage, over what is loaded */
	for (int pass = 0; pass < 1; pass++) {
		bust_battle_free(&b);
		bust_battle_start_practice(&b, a, 7, 2, 0);
		CHECK(bust_setup_load_round(&st, &b), "the practice loads");
		sc.actor_count = 1;
		run(&b, &st, &sc, r, played, NULL);
		bust_battle_free(&b);
		bust_battle_start_practice(&b, a, 7, 2, 0);
		bust_setup_load_round(&st, &b);
		sc.actor_count = 1;
		run(&b, &st, &sc, r, loaded, lp);
		bust_battle_free(&b);
		bust_battle_start_practice(&b, a, 7, 2, 0);
		u32 before = 0, after = 0;
		for (u32 id = 1; bust_gfx_texture(r, id) || id < 512; id++) {
			if (bust_gfx_texture(r, id)) {
				before = id;
			}
		}
		bust_setup_reset_round(&st, &b);
		for (u32 id = 1; bust_gfx_texture(r, id) || id < 512; id++) {
			if (bust_gfx_texture(r, id)) {
				after = id;
			}
		}
		run(&b, &st, &sc, r, reset, rp);
		int const d = first_diff(loaded, reset);
		printf("  practice: the reset round %s\n", d < 0 ? "replays the loaded one" : "differs");
		CHECK(d < 0, "practice: the reset round differs from a loaded one from tick %d", d);
		CHECK(after == before, "practice: the reset loaded the round again");
	}
	bust_setup_free(&st);
	bust_battle_free(&b);
	bust_gfx_destroy(r);
	bust_assets_close(a);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
