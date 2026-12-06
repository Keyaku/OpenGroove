/* test_smooth_props.c — SMOOTH STAGE MOTION (app/scene.h smooth_props): a stage's scripted objects, stepped once a game frame
 * (two ticks) as the original does, are drawn half-way on the frame's tick and whole on the next, so they move every tick;
 * off, they move on the frames' ticks only. ROBO's robots and HAM's figure, the dancers hidden, at a fixed camera. */
#include <math.h>
#include <string.h>

#include "../src/app/battle_setup.h"
#include "../src/app/stage_behaviours.h"
#include "../src/game/chart.h"
#include "../src/script/content.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

static u32 prev[512 * 256];

/* the ticks (of 200, from tick 600) whose picture differs from the tick before: on even ticks, on odd ones */
static void run(bust_assets *const as, bust_renderer *const r, int const forced_stage, int const tier, bool const smooth, f32 const *const cam, int *const even, int *const odd)
{
	static bust_battle_state b;
	static bust_battle_setup s;
	static bust_scene sc;
	bust_battle_start(&b, as, 7, 0, 1, forced_stage);
	bust_scene_init(&sc);
	bust_setup_init(&s, as, r, &sc);
	if (cam) {
		s.have_cam_override = true; memcpy(s.cam_override, cam, sizeof s.cam_override);
	}
	bust_setup_load_round(&s, &b);
	sc.dancers_hidden = true;
	sc.smooth_props = smooth;
	*even = *odd = 0;
	for (int t = 0; t < 800; t++) {
		bust_battle_tick(&b);
		bust_stage_behaviours_tick(&s, &b, r, tier);
		if (t < 600) {
			continue;
		}
		bust_setup_step_camera(&s, 0);
		bust_gfx_begin(r, 0);
		bust_scene_render(&sc, r);
		bust_gfx_end(r);
		u32 const *const px = bust_gfx_pixels(r);
		if (t > 600 && memcmp(px, prev, sizeof prev)) {
			if (b.clock.tick & 1) {
				(*odd)++;
			} else {
				(*even)++;
			}
		}
		memcpy(prev, px, sizeof prev);
	}
	bust_setup_free(&s);
}

int main(int const argc, char **const argv)
{
	if (argc < 2 || !argv[1][0]) {
		printf("no disc tree; skipped\nOK\n"); return 0;
	}
	bust_assets *const as = bust_assets_open(argv[1]);
	if (!as || !bust_content_ensure_default(as)) {
		printf("no content; skipped\nOK\n"); return 0;
	}
	bust_renderer *const r = bust_gfx_create(512, 256);
	printf("test: SMOOTH STAGE MOTION\n");
	static f32 const ham_cam[6] = { 0, -1500, 1500, 0, 0, -5917 };
	struct { char const *name; char const *code; int tier; f32 const *cam; } const st[] = { { "ROBO's robots", "ROBO", 1, NULL }, { "HAM's figure", "HAM", 0, ham_cam }, { "SYOW's puppet", "SYOW", 0, NULL } };
	{
		/* a posed node's world read back through two views of a moving camera is one pose (its bits differ), and the next
		 * key's pose is another: the change test that paces HAM's figure beside its stack, posed on the ticks between */
		mat4 const w = mat_mul(mat_translate(737.78f, 1208.55f, -5847.38f), mat_rotate_ps1(0x123, 0x456, 0x789));
		mat4 const w2 = mat_mul(mat_translate(709.60f, 1209.53f, -5845.93f), mat_rotate_ps1(0x123, 0x460, 0x789));
		int differ = 0;
		bool same = true;
		for (int k = 0; k < 64; k++) {
			mat4 const va = mat_mul(mat_translate(3.0f * (f32)k, 752.0f, 4000.0f - 7.0f * (f32)k), mat_rotate_ps1(0x40, (s16)(0x10 * k), 0));
			mat4 const vb = mat_mul(mat_translate(3.0f * (f32)k + 1.5f, 751.0f, 3996.0f - 7.0f * (f32)k), mat_rotate_ps1(0x41, (s16)(0x10 * k + 5), 0));
			mat4 const ra = mat_mul(mat_invert(va), mat_mul(va, w)), rb = mat_mul(mat_invert(vb), mat_mul(vb, w));
			differ += memcmp(&ra, &rb, sizeof ra) != 0;
			same = same && bust_scene_world_same(&ra, &rb) && bust_scene_world_same(&ra, &w);
			same = same && !bust_scene_world_same(&ra, &w2);
		}
		CHECK(differ > 0, "a world read back through two views differs in its bits (%d of 64)", differ);
		CHECK(same, "and is one pose; the next key's is another");
	}
	{
		/* KERY's ring at the spin's cap: a wall 5973 units out turned 22.5 degrees about y in a game frame (a 2330-unit
		 * step) is drawn on its arc half-way, not left to jump; a jump without a turn over 2000 units is a spawn */
		mat4 const a = bust_scene_turn_y(0, v3(5973, 300, 0)), b = bust_scene_turn_y(0x100, v3(5973, 300, 0));
		mat4 h;
		bool const ok = bust_scene_stage_node_between(&a, &b, 0.5f, &h);
		f32 const rad = sqrtf(h.m[0][3] * h.m[0][3] + h.m[2][3] * h.m[2][3]), deg = atan2f(-h.m[2][3], h.m[0][3]) * 57.2957795f;
		f32 const yaw = atan2f(h.m[0][2], h.m[0][0]) * 57.2957795f;
		printf("  a wall 5973 units out turned 22.5 degrees, half-way: radius %.1f, at %.2f degrees, facing %.2f, y %.1f\n", rad, deg, yaw, h.m[1][3]);
		CHECK(ok && fabsf(rad - 5973.0f) < 2.0f && fabsf(deg - 11.25f) < 0.05f && fabsf(yaw - 11.25f) < 0.05f && fabsf(h.m[1][3] - 300.0f) < 0.5f,
			"a turned node is drawn on its arc");
		mat4 c = a, j;
		c.m[0][3] += 2500.0f;
		CHECK(!bust_scene_stage_node_between(&a, &c, 0.5f, &j), "a 2500-unit jump without a turn is a spawn");
		c.m[0][3] = a.m[0][3] + 300.0f;
		CHECK(bust_scene_stage_node_between(&a, &c, 0.5f, &j) && fabsf(j.m[0][3] - a.m[0][3] - 150.0f) < 0.01f, "a short slide is blended");
	}
	{   /* a node far from the origin (as HAM's bins, 4500 units out) that turns 1.3 degrees in place and stretches 0.04 % along
		 * x, so b a^-1 is 0.0008 from a rotation: its blend stays on its place and ends on b (the turn taken from the whole
		 * linear part put the turn's axis far off: 27 units off here, the bins up to 90 between ticks) */
		f32 const th = 1.3f / 57.2957795f, c = cosf(th), sn = sinf(th), px[3] = { 700.0f, 950.0f, -4400.0f };
		f32 const D[3][3] = { { 1.0004f, 0, 0 }, { 0, c, -sn }, { 0, sn, c } };   /* the turn about x times the stretch along x */
		mat4 a = mat_identity(), b = mat_identity();
		for (int i = 0; i < 3; i++) {
			a.m[i][i] = 0.375f;
			a.m[i][3] = px[i];
			for (int j = 0; j < 3; j++) {
				b.m[i][j] = D[i][j] * 0.375f;
			}
			b.m[i][3] = px[i];   /* in place */
		}
		f32 worst = 0.0f, end = 0.0f;
		for (int k = 1; k <= 99; k++) {
			mat4 h;
			if (!bust_scene_stage_node_between(&a, &b, (f32)k / 100.0f, &h)) {
				worst = 1e9f; break;
			}
			f32 const dx = h.m[0][3] - px[0], dy = h.m[1][3] - px[1], dz = h.m[2][3] - px[2];
			worst = fmaxf(worst, sqrtf(dx * dx + dy * dy + dz * dz));
			if (k == 99) {
				for (int i = 0; i < 3; i++) {
					for (int j = 0; j < 3; j++) {
						end = fmaxf(end, fabsf(h.m[i][j] - b.m[i][j]));
					}
				}
			}
		}
		printf("  a node turning and stretching in place: strays %.3f units at most, 0.99 of the way %.5f from b\n", worst, end);
		CHECK(worst < 0.5f && end < 0.002f, "a node turning and stretching in place stays on its place");
	}
	for (int k = 0; k < 3; k++) {
		int e0, o0, e1, o1;
		int const sid = bust_chart_stage_of(st[k].code);
		run(as, r, sid, st[k].tier, false, st[k].cam, &e0, &o0);
		run(as, r, sid, st[k].tier, true, st[k].cam, &e1, &o1);
		printf("  %s: off %d even / %d odd ticks change, on %d / %d\n", st[k].name, e0, o0, e1, o1);
		CHECK(e1 > 30 && o1 > 30, "%s move on every tick", st[k].name);
		if (k == 0) {
			CHECK(o0 == 0 && o1 > 50, "ROBO's robots: the console's frames off, every tick on");
		}
	}
	bust_gfx_destroy(r);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
