/* test_chip_scene — a round's frames through a chip that transforms meshes (gfx/ff.h, gfx/mesh_chip.h: the path a
 * machine with such a chip takes, scene.c to the driver), against the same frames given as polygons. A driver that
 * records stands for the chip (chip_rec.h). The faces the chip's frame still gets as runs are the polygons' own, to the
 * corner; every other polygon (a dancer's face, a floor's tile, a shadow's piece) lies among the triangles the chip is
 * asked to draw, within the pixel and a half the coprocessor's integers and the chip's fractions are apart, under the
 * same texture, palette row, blend and mask bit. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/app/battle_setup.h"
#include "../src/game/chart.h"
#include "../src/game/roster.h"
#include "../src/gfx/ff.h"
#include "../src/script/content.h"
#include "chip_rec.h"

enum { W = 512, H = 256, TRIS = 32768, FACES = 16384, TICKS = 2, LEAST = 400 };

static int failures;

#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

static int const tick_at[TICKS] = { 350, 700 };

/* A frame as the driver was given it. */
typedef struct {
	drawn_tri *tri;
	run_face *face;
	int tris, faces, draws, joint_draws, masked_draws;
} frame_rec;

static int skipped_all;   /* the points the rounds' frames left unprojected */

static bool state_same(bust_ff_state const *const a, bust_ff_state const *const b)
{
	return a->texture == b->texture && a->row == b->row && a->blend == b->blend && a->mask == b->mask;
}

/* The round's frames at the ticks, as the driver gets them: `mesh` with the chip's transform, else polygons alone. */
static bool round_frames(bust_assets *const as, char const *const stage, char const *const dancer, bool const mesh, frame_rec out[TICKS])
{
	static bust_battle_state b;
	static bust_battle_setup s;
	static bust_scene scn;
	chip_rec c;
	memset(&c, 0, sizeof c);
	c.tri = calloc(TRIS, sizeof *c.tri);
	c.face = calloc(FACES, sizeof *c.face);
	c.tri_room = TRIS;
	c.face_room = FACES;
	bust_ff_driver d = { .self = &c, .begin = rec_begin, .run = rec_run, .end = rec_end };
	if (mesh) {
		d.chip_mem = rec_mem; d.chip_mem_free = rec_mem_free;
		d.mesh_view = rec_view; d.mesh_node = rec_node; d.mesh_joints = rec_joints; d.mesh_draw = rec_draw;
	}
	bust_ff *const ff = bust_ff_create(&d);
	bust_renderer *const r = bust_gfx_create(W, H);
	bool ok = c.tri && c.face && ff && r;
	if (ok) {
		bust_gfx_attach_ff(r, ff);
		bust_gfx_set_view(r, 512, 256);
		bust_gfx_set_depth_mode(r, BUST_DEPTH_SORT);
		bust_battle_start(&b, as, 7, bust_roster_id(dancer), 1, bust_chart_stage_of(stage));
		bust_scene_init(&scn);
		bust_setup_init(&s, as, r, &scn);
		ok = bust_setup_load_round(&s, &b);
	}
	if (ok) {
		CHECK(bust_gfx_mesh_layers(r) == mesh, "%s: the renderer makes layers with the chip's transform alone", stage);
		b.autoplay = 1;
		scn.gpu_mesh = true;
		int at = 0;
		for (int t = 1; t <= tick_at[TICKS - 1]; t++) {
			bust_battle_tick(&b);
			bust_setup_pose_dancers(&s, &b);
			bust_setup_step_camera(&s, 1);
			if (t != tick_at[at]) {
				continue;
			}
			for (int pass = 0; pass < 2; pass++) {   /* the second: the meshes are made, the frame follows one like it */
				c.tris = c.faces = c.draws = c.joint_draws = c.masked_draws = 0;
				bust_gfx_begin(r, 0);
				bust_scene_render(&scn, r);
				bust_setup_draw_attacks(&s, r, &b);
				bust_gfx_end(r);
			}
			if (!mesh) {
				/* the processor's transform with no node skipped gives the driver the same faces, in the same order */
				int const faces = c.faces, skipped = bust_gfx_mesh_skipped(r);
				run_face *const with = calloc((size_t)faces + 1, sizeof *with);
				memcpy(with, c.face, (size_t)faces * sizeof *with);
				bust_gfx_set_mesh_skip(r, false);
				c.faces = 0;
				bust_gfx_begin(r, 0);
				bust_scene_render(&scn, r);
				bust_setup_draw_attacks(&s, r, &b);
				bust_gfx_end(r);
				bust_gfx_set_mesh_skip(r, true);
				int differ = c.faces != faces;
				for (int i = 0; i < faces && i < c.faces; i++) {
					differ += with[i].nverts != c.face[i].nverts || !state_same(&with[i].state, &c.face[i].state)
						|| memcmp(with[i].x, c.face[i].x, sizeof with[i].x) != 0 || memcmp(with[i].y, c.face[i].y, sizeof with[i].y) != 0;
				}
				CHECK(differ == 0 && bust_gfx_mesh_skipped(r) == 0, "%s tick %d: the faces are the same with the nodes off the screen skipped (%d differ of %d and %d)",
					stage, t, differ, faces, c.faces);
				skipped_all += skipped;
				printf("  %s tick %d: %d points of the nodes off the screen not projected\n", stage, t, skipped);
				free(with);
			}
			frame_rec *const o = &out[at++];
			CHECK(c.tris < TRIS && c.faces < FACES, "%s tick %d: the frame fits the record (%d triangles, %d faces)", stage, t, c.tris, c.faces);
			o->tri = calloc((size_t)c.tris + 1, sizeof *o->tri);
			o->face = calloc((size_t)c.faces + 1, sizeof *o->face);
			memcpy(o->tri, c.tri, (size_t)c.tris * sizeof *o->tri);
			memcpy(o->face, c.face, (size_t)c.faces * sizeof *o->face);
			o->tris = c.tris; o->faces = c.faces; o->draws = c.draws; o->joint_draws = c.joint_draws; o->masked_draws = c.masked_draws;
		}
		bust_setup_free(&s);
		bust_scene_free(&scn);
	}
	bust_gfx_attach_ff(r, NULL);   /* the meshes laid out for the chip go with its pipeline */
	CHECK(!ok || c.mems == 0, "%s: the chip's memory given back when its pipeline is detached (%d)", stage, c.mems);
	bust_gfx_destroy(r);
	bust_ff_destroy(ff);
	free(c.tri);
	free(c.face);
	return ok;
}

/* A run's face of the chip's frame among the polygons': the first unused one of its state with the same corners. */
static bool face_take(frame_rec *const p, run_face const *const f)
{
	for (int i = 0; i < p->faces; i++) {
		run_face *const q = &p->face[i];
		bool same = !q->used && q->nverts == f->nverts && state_same(&q->state, &f->state);
		for (int k = 0; k < f->nverts && same; k++) {
			same = fabsf(q->x[k] - f->x[k]) < 0.01f && fabsf(q->y[k] - f->y[k]) < 0.01f;
		}
		if (same) {
			q->used = true;
			return true;
		}
	}
	return false;
}

/* Whether a triangle's corners are at the polygon's, a different one each (the corners taken, a bit each; 0: not): every
 * way of pairing them is tried, since the corners of a small polygon lie within each other's reach. */
static u32 tri_on(drawn_tri const *const t, run_face const *const f, int const k, u32 const taken)
{
	if (k == 3) {
		return taken;
	}
	for (int j = 0; j < f->nverts; j++) {
		if (!(taken & 1u << j) && fabsf(t->x[k] - f->x[j]) <= 1.5f && fabsf(t->y[k] - f->y[j]) <= 1.5f) {
			u32 const all = tri_on(t, f, k + 1, taken | 1u << j);
			if (all) {
				return all;
			}
		}
	}
	return 0;
}

/* The polygon's corners that triangles of the chip's frame cover, under the polygon's state. A bit a corner. */
static u32 face_covered(frame_rec const *const c, run_face const *const f, bool *const masked, bool *const writes)
{
	u32 covered = 0;
	u32 const all = (1u << f->nverts) - 1;
	for (int i = 0; i < c->tris && covered != all; i++) {
		drawn_tri const *const t = &c->tri[i];
		if (state_same(&t->state, &f->state) && tri_on(t, f, 0, 0)) {
			/* every corner of the polygon one of the triangle's is at: two of a thin polygon's may be at the same one */
			for (int j = 0; j < f->nverts; j++) {
				for (int k = 0; k < 3; k++) {
					if (fabsf(t->x[k] - f->x[j]) <= 1.5f && fabsf(t->y[k] - f->y[j]) <= 1.5f) {
						covered |= 1u << j;
					}
				}
			}
			*masked = t->state.mask;
			*writes = (t->flags & BUST_FF_MESH_WRITE) != 0;
		}
	}
	return covered;
}

static void round_check(bust_assets *const as, char const *const stage, char const *const dancer)
{
	frame_rec poly[TICKS], chip[TICKS];
	memset(poly, 0, sizeof poly);
	memset(chip, 0, sizeof chip);
	if (!round_frames(as, stage, dancer, false, poly) || !round_frames(as, stage, dancer, true, chip)) {
		printf("  %s: no round, skipped\n", stage);
		return;
	}
	for (int k = 0; k < TICKS; k++) {
		frame_rec *const p = &poly[k], *const c = &chip[k];
		CHECK(p->tris == 0 && p->draws == 0, "%s tick %d: polygons alone without the chip's transform", stage, tick_at[k]);
		int strays = 0;
		for (int i = 0; i < c->faces; i++) {
			strays += !face_take(p, &c->face[i]);
		}
		CHECK(strays == 0, "%s tick %d: a run's face of the chip's frame is a polygon of the other (%d of %d are not)", stage, tick_at[k], strays, c->faces);
		int meshed = 0, missed = 0, depth = 0, layer = 0, masked = 0;
		for (int i = 0; i < p->faces; i++) {
			run_face const *const f = &p->face[i];
			if (f->used) {
				continue;
			}
			meshed++;
			bool mask = false, writes = false;
			if (face_covered(c, f, &mask, &writes) != (1u << f->nverts) - 1) {
				missed++;
				if (getenv("BUST_TEST_FACES")) {   /* which: its state and its corners */
					printf("    texture %u row %u blend %d mask %d:", (unsigned)f->state.texture, (unsigned)f->state.row, f->state.blend, f->state.mask);
					for (int j = 0; j < f->nverts; j++) {
						printf(" %.0f,%.0f", (double)f->x[j], (double)f->y[j]);
					}
					printf("\n");
				}
				continue;
			}
			depth += writes;
			layer += !writes && !mask;
			masked += mask;
		}
		CHECK(missed == 0, "%s tick %d: a polygon the chip's frame lacks as a run is among its triangles (%d of %d are not)", stage, tick_at[k], missed, meshed);
		CHECK(depth >= LEAST && layer > 0 && masked > 0 && c->masked_draws > 0 && c->joint_draws > 0,
			"%s tick %d: the dancers' faces under the depth, the floor's tiles and the shadows' pieces as layers: %d, %d, %d (%d masked draws, %d of joints)",
			stage, tick_at[k], depth, layer, masked, c->masked_draws, c->joint_draws);
		printf("  %s tick %d: %d polygons, %d of them runs of the chip's frame; %d in its %d triangles (%d draws): %d under the depth, %d tiles, %d shadow pieces\n",
			stage, tick_at[k], p->faces, c->faces, meshed, c->tris, c->draws, depth, layer, masked);
		free(p->tri); free(p->face); free(c->tri); free(c->face);
	}
}

int main(int const argc, char **const argv)
{
	if (argc < 2 || !argv[1][0]) {
		printf("test_chip_scene: no disc tree, skipped\n"); return 0;
	}
	bust_assets *const as = bust_assets_open(argv[1]);
	if (!as || !bust_content_ensure_default(as)) {
		printf("test_chip_scene: no content, skipped\n"); return 0;
	}
	static char const *const stage[] = { "FRIE", "KAPO", "GAS" };
	static char const *const dancer[] = { "FRIE", "HEAT", "KITY" };
	for (size_t k = 0; k < sizeof stage / sizeof stage[0]; k++) {
		round_check(as, stage[k], dancer[k]);
	}
	CHECK(skipped_all > 0, "a node off the screen is skipped in some frame");
	bust_assets_close(as);
	if (failures) {
		printf("%d failure(s)\n", failures);
		return 1;
	}
	printf("test_chip_scene: ok\n");
	return 0;
}
