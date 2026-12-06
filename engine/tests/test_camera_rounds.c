/* test_camera_rounds.c — the camera director across battles: a battle, then a new one on the same stage loaded through the
 * same setup, must replay the same camera from its start (the main loop's path when the player quits and starts again). */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../src/app/battle.h"
#include "../src/app/battle_setup.h"
#include "../src/format/assets.h"
#include "../src/game/roster.h"
#include "../src/script/content.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)

enum { TICKS = 900 };

static void run(bust_battle_state *const b, bust_battle_setup *st, vec3 *const eye)
{
	for (int t = 0; t < TICKS; t++) {
		bust_battle_set_pad(b, 0);
		bust_battle_tick(b);
		bust_setup_step_camera(st, 1);
		eye[t] = st->placement.eye;
	}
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
	static vec3 first[TICKS], second[TICKS];
	bust_scene_init(&sc);
	bust_setup_init(&st, a, r, &sc);
	for (int round = 0; round < 2; round++) {
		bust_battle_free(&b);
		bust_battle_start(&b, a, 7, 0, 1, 0);
		CHECK(bust_setup_load_round(&st, &b), "round %d loads", round + 1);
		run(&b, &st, round ? second : first);
	}
	int moved = 0, differ = 0;
	for (int t = 1; t < TICKS; t++) {
		if (second[t].x != second[t - 1].x || second[t].y != second[t - 1].y || second[t].z != second[t - 1].z) {
			moved++;
		}
		if (fabsf(first[t].x - second[t].x) > 1.0f || fabsf(first[t].y - second[t].y) > 1.0f || fabsf(first[t].z - second[t].z) > 1.0f) {
			differ++;
		}
	}
	printf("  the second battle's camera moved on %d of %d ticks; %d ticks differ from the first's\n", moved, TICKS - 1, differ);
	CHECK(moved > TICKS / 4, "the second battle's camera moves");
	CHECK(differ == 0, "the second battle replays the first's camera");

	/* The result shot: the director reads the result's gate bit and the dancers' clips a game frame late, together
	 * (the original writes both after its camera), so on the bit's first frame the winner's clip is the result's: the
	 * shot's test of the dancer's result clip (KITY's 0x4d, on her knees: the target lowered) sees it. */
	{
		int const kity = bust_roster_id("KITY");
		bust_battle_free(&b);
		bust_battle_start(&b, a, 7, kity >= 0 ? kity : 0, 1, 0);
		CHECK(bust_setup_load_round(&st, &b) && st.camdir_ok, "KITY's round loads with its camera director");
		int edge = -1, seen = -1, playing = -1, before = -1;
		u32 prev_gate = 0;
		for (int t = 0; t < 12000; t++) {
			if (edge >= 0) {
				break;
			}
			b.autoplay = BUST_AUTO_BEST;
			int const clip0 = b.dancer[b.human].clip;
			bust_battle_tick(&b);
			bust_setup_pose_dancers(&st, &b);
			bust_setup_step_camera(&st, 1);
			if ((st.cenv.beat_gate & 0x100) && !(prev_gate & 0x100) && st.camdir.who >= 0) {
				edge = t; seen = st.cenv.dancer[st.camdir.who].clip; playing = b.dancer[st.camdir.who].clip; before = clip0;
			}
			prev_gate = st.cenv.beat_gate;
		}
		printf("  the result shot at tick %d: the director sees clip %d, the winner plays %d\n", edge, seen, playing);
		CHECK(edge > 0, "the round reaches its result shot");
		CHECK(seen == playing && seen >= 0x4d && seen <= 0x4f, "the result shot sees the winner's result clip (%d, playing %d, %d before)", seen, playing, before);
	}

	/* The Dance View's sections (0x8009dd5c, 0x8009de0c, 0x8009de8c): mirrored (flags 5) for port 1, the generic ones only
	 * on the special stage, the stage's own always. */
	int special = -1, plain = -1;
	for (int id = 0; id < 16; id++) {
		if (!bust_content_stage(id)) {
			continue;
		}
		if (bust_stage_camera_special(id)) {
			if (special < 0) {
				special = id;
			}
		} else if (plain < 0) {
			plain = id;
		}
	}
	CHECK(special >= 0 && plain >= 0, "a special stage and a plain one (%d, %d)", special, plain);
	for (int k = 0; k < 2 && special >= 0 && plain >= 0; k++) {
		int const stage = k ? special : plain;
		bust_battle_free(&b);
		bust_battle_start(&b, a, 7, 0, 1, stage);
		if (!bust_setup_load_round(&st, &b) || !st.camdir_ok) {
			CHECK(false, "stage %d loads with its camera director", stage); continue;
		}
		bust_stage_def const *const sd = bust_content_stage(stage);
		for (int port = 0; port < 2; port++) {
			b.ctx.active_player = port;
			int last = -1;
			bust_setup_dview_camera(&st, 1, &last);
			int const want = port && k ? 5 : 1;
			CHECK((int)st.camdir.flags == want, "stage %d, port %d: a generic section's flags %u, want %d", stage, port, st.camdir.flags, want);
			if (sd && sd->dview_cameras.count > 0) {
				bust_setup_dview_camera(&st, 22, &last);
				CHECK((int)st.camdir.flags == (port ? 5 : 1), "stage %d, port %d: the stage's own section's flags %u", stage, port, st.camdir.flags);
			}
		}
	}
	bust_setup_free(&st);
	bust_battle_free(&b);
	bust_gfx_destroy(r);
	bust_assets_close(a);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
